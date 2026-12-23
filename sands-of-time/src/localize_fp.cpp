// Run after the ordinary -O2 pipeline. In particular InstCombine and the
// inliner have already chosen the operand order of every fadd and fmul.
// Only forward register bytes. Never combine, widen or remove guest accesses.
#include <optional>
#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InlineAsm.h"
#include "llvm/IR/PatternMatch.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Passes/PassPlugin.h"
#define SANDS_REGS_DEFINE
#include "regs.h"

using namespace llvm;
using namespace llvm::PatternMatch;

namespace {
constexpr unsigned Stack = offsetof(SandsRegs, g_fp_stack);
constexpr unsigned StackEnd = Stack + sizeof(SandsRegs::g_fp_stack);
constexpr unsigned Base = sizeof(SandsRegs);

// A fixed byte range in g_regs, or slot (origin + offset) mod 8 of the
// circular x87 stack. Distinct origins may alias, as may a fixed slot and a
// dynamic slot. Base is the (separate) g_xbox_mem_offset variable.
struct Location {
    unsigned offset, size;
    Value *origin = nullptr;

    bool overlaps(Location b) const {
        if (origin != b.origin) {
            Location fixed = origin ? b : *this;
            return fixed.origin || (fixed.offset < StackEnd && fixed.offset + fixed.size > Stack);
        }
        return offset < b.offset + b.size && b.offset < offset + size;
    }

    bool contains(Location b) const {
        return origin == b.origin && offset <= b.offset && offset + size >= b.offset + b.size;
    }
};

// All defined accesses to g_fp_stack have an index in [0,7]. Two indices
// with equal low three bits therefore refer to exactly the same double.
Location slot(Value *index) {
    uint64_t delta = 0;
    Value *v;
    uint64_t n;
    while (true) {
        if (match(index, m_ZExt(m_Value(v))) || match(index, m_SExt(m_Value(v))) ||
            match(index, m_And(m_Value(v), m_SpecificInt(7)))) {
            if (v->getType()->getIntegerBitWidth() < 3) break;
        } else if (match(index, m_Add(m_Value(v), m_ConstantInt(n)))) {
            delta += n;
        } else if (match(index, m_Xor(m_Value(v), m_SpecificInt(4)))) {
            delta += 4;
        } else break;
        index = v;
    }
    return {Stack + 8u * unsigned(delta & 7), 8, index};
}

struct Entry {
    Location loc;
    Value *bits;
};
using Cache = SmallVector<Entry, 16>;

// Read bits at a known little-endian offset. The lifter frequently stores
// the low XMM lane as a zero-extended i64 and reloads it as float.
Value *readBits(Entry e, Location loc, LoadInst *load) {
    auto *type = load->getType();
    if (e.bits->getType() == type) return e.bits;
    IRBuilder<> ir(load);
    Value *bits = ir.CreateBitCast(e.bits, ir.getIntNTy(e.loc.size * 8));
    if (loc.offset != e.loc.offset)
        bits = ir.CreateLShr(bits, (loc.offset - e.loc.offset) * 8);
    return ir.CreateBitCast(ir.CreateTrunc(bits, ir.getIntNTy(loc.size * 8)), type);
}

bool isRegs(Value *p, Value *regs) {
    return p == regs || match(p, m_Intrinsic<Intrinsic::threadlocal_address>(m_Specific(regs)));
}

// No location means an opaque access or call (publish everything).
// Zero bytes means an access proven independent of the register cache.
std::optional<Location> location(Instruction &i, const DataLayout &dl) {
    constexpr Location independent{0, 0};
    auto *load = dyn_cast<LoadInst>(&i);
    auto *store = dyn_cast<StoreInst>(&i);
    if (!load && !store) {
        // guest.h puts two assumptions before every guest access. They read
        // and write nothing (only LLVM's own model says they might).
        if (isa<AssumeInst>(i) ||
            (isa<IntrinsicInst>(i) && (!i.mayReadOrWriteMemory() || i.isLifetimeStartOrEnd())))
            return independent;
        // The slow path of recomp_fp_round24 calls only libm, using a
        // private alloca for the frexp exponent.
        if (auto *call = dyn_cast<CallInst>(&i)) {
            auto *fn = call->getCalledFunction();
            if (fn && fn->isDeclaration() && call->arg_size() == 2 &&
                (fn->getName() == "ldexp" ||
                 (fn->getName() == "frexp" && isa<AllocaInst>(call->getArgOperand(1)))))
                return independent;
        }
        return std::nullopt;
    }
    Value *ptr = load ? load->getPointerOperand() : store->getPointerOperand();
    auto *base = i.getModule()->getGlobalVariable("g_xbox_mem_offset");
    auto *regs = i.getModule()->getGlobalVariable("g_regs");
    Value *obj = getUnderlyingObject(ptr);
    bool vol = load ? load->isVolatile() : store->isVolatile();
    // Volatile MEM/SMEM in this lift use inttoptr(base + guest VA).
    // No claim of disjointness between any two guest pointers.
    if (vol && !i.isAtomic() && base &&
        match(obj, m_IntToPtr(m_c_Add(m_Load(m_Specific(base)), m_Value()))))
        return independent;
    if (isa<AllocaInst>(obj)) return independent;

    Type *type = load ? load->getType() : store->getValueOperand()->getType();
    if (!i.isAtomic() && !vol && !type->isScalableTy() &&
        (type->isIntOrIntVectorTy() || type->isFPOrFPVectorTy()) &&
        dl.getTypeSizeInBits(type) == dl.getTypeStoreSizeInBits(type)) {
        unsigned size = dl.getTypeStoreSize(type);
        if (load && ptr == base)
            return Location{Base, size};
        if (obj == regs) {
            int64_t off;
            if (isRegs(GetPointerBaseWithConstantOffset(ptr, off, dl), regs) &&
                off >= 0 && off + size <= Base)
                return Location{unsigned(off), size};
            auto *gep = dyn_cast<GetElementPtrInst>(ptr);
            if (gep && type->isDoubleTy() && gep->getNumIndices() == 2 &&
                match(gep->getOperand(1), m_Zero()) &&
                gep->getSourceElementType() == ArrayType::get(type, 8) &&
                isRegs(GetPointerBaseWithConstantOffset(gep->getPointerOperand(), off, dl), regs) &&
                off == Stack)
                return slot(gep->getOperand(2));
        }
    }
    return std::nullopt;
}

// AArch64 normally selects FADD/FMUL in IR order for the audited functions.
// Freeze that choice even if a forwarded register now enables a commutative
// fold (e.g. multiply by lane). No new arithmetic, FP flags or contraction.
void pinOperands(Function &f) {
    for (auto &bb : f) {
        // SLP can leave duplicate lane computations for SelectionDAG to
        // coalesce. Share only identical opcodes and ordered operand pairs.
        DenseMap<std::pair<unsigned, std::pair<Value *, Value *>>, Value *> seen;
        for (auto &i : make_early_inc_range(bb)) {
            if (i.getOpcode() != Instruction::FAdd && i.getOpcode() != Instruction::FMul)
                continue;
            auto *type = i.getType();
            std::string op = i.getOpcode() == Instruction::FAdd ? "fadd " : "fmul ";
            if (type->isFloatTy())
                op += "${0:s}, ${1:s}, ${2:s}";
            else if (type->isDoubleTy())
                op += "${0:d}, ${1:d}, ${2:d}";
            else if (type == FixedVectorType::get(Type::getFloatTy(f.getContext()), 2))
                op += "${0}.2s, ${1}.2s, ${2}.2s";
            else if (type == FixedVectorType::get(Type::getFloatTy(f.getContext()), 4))
                op += "${0}.4s, ${1}.4s, ${2}.4s";
            else
                report_fatal_error("Unexpected Sands FP instruction");
            auto *sig = FunctionType::get(type, {type, type}, false);
            auto *insn = InlineAsm::get(sig, op, "=w,w,w", false);
            auto *a = i.getOperand(0), *b = i.getOperand(1);
            auto &result = seen[{i.getOpcode(), {a, b}}];
            if (!result) result = IRBuilder<>(&i).CreateCall(sig, insn, {a, b});
            i.replaceAllUsesWith(result);
            i.eraseFromParent();
        }
    }
}

// Merge the values of an x87 slot when a conditional operation (such
// as the unsigned fixup after FILD) changed its value on just one path.
// Only do this for exact matches on every edge, never at a loop header.
Cache incoming(BasicBlock *bb, const DenseMap<BasicBlock *, Cache> &out) {
    if (pred_empty(bb)) return {};
    for (auto *pred : predecessors(bb))
        if (!out.count(pred)) return {};
    Cache cache;
    for (Entry e : out.find(*pred_begin(bb))->second) {
        SmallVector<Value *, 4> inputs;
        bool same = true;
        for (auto *pred : predecessors(bb)) {
            const Cache &other = out.find(pred)->second;
            auto x = llvm::find_if(other, [&](Entry x) {
                return x.loc.contains(e.loc) && e.loc.contains(x.loc);
            });
            if (x == other.end() || x->bits->getType() != e.bits->getType()) {
                inputs.clear();
                break;
            }
            inputs.push_back(x->bits);
            same &= x->bits == e.bits;
        }
        if (inputs.empty()) continue;
        if (!same) {
            if (!e.loc.origin) continue;
            auto *phi = PHINode::Create(e.bits->getType(), inputs.size(), "", bb->begin());
            unsigned n = 0;
            for (auto *pred : predecessors(bb)) phi->addIncoming(inputs[n++], pred);
            e.bits = phi;
        }
        cache.push_back(e);
    }
    return cache;
}

// Forward loads first, then walk backwards. A store can disappear only
// when ALL successors overwrite every byte before any possible observation.
// Starting empty on backedges is conservative in both directions.
bool forward(Function &f) {
    bool changed = false;
    DenseMap<BasicBlock *, Cache> out;
    for (BasicBlock *bb : ReversePostOrderTraversal<Function *>(&f)) {
        Cache cache = incoming(bb, out);
        for (auto &i : make_early_inc_range(*bb)) {
            if (auto *phi = dyn_cast<PHINode>(&i)) {
                // Inlined rounding rejoins with the same TOP after forwarding.
                if (phi->getType()->isIntegerTy()) {
                    if (auto *v = phi->hasConstantValue(); v && !isa<UndefValue>(v)) {
                        phi->replaceAllUsesWith(v);
                        changed = true;
                    }
                }
            }
            if (!i.mayReadOrWriteMemory() && !isa<CallBase>(i)) continue;
            auto loc = location(i, f.getDataLayout());
            if (!loc) {
                cache.clear();
            } else if (loc->size) {
                if (auto *load = dyn_cast<LoadInst>(&i)) {
                    auto e = llvm::find_if(cache, [&](Entry e) { return e.loc.contains(*loc); });
                    if (e == cache.end()) {
                        cache.push_back({*loc, load});
                    } else if (load->getType()->isDoubleTy() &&
                               llvm::any_of(load->users(), [](User *u) { return isa<FPTruncInst>(u); })) {
                        // An x87 FLD followed by FST can become a raw float
                        // copy if the backend sees fptrunc(fpext(x)). That
                        // loses the quiet bit for sNaN. Retain the reload.
                        continue;
                    } else {
                        load->replaceAllUsesWith(readBits(*e, *loc, load));
                        load->eraseFromParent();
                        changed = true;
                    }
                } else {
                    llvm::erase_if(cache, [&](Entry e) { return e.loc.overlaps(*loc); });
                    cache.push_back({*loc, cast<StoreInst>(i).getValueOperand()});
                }
            }
        }
        out[bb] = std::move(cache);
    }
    return changed;
}

bool dropStores(Function &f) {
    bool changed = false;
    using Ranges = SmallVector<Location, 16>;
    DenseMap<BasicBlock *, Ranges> overwritten;
    for (BasicBlock *bb : post_order(&f)) {
        Ranges dead;
        bool first = true;
        for (auto *succ : successors(bb)) {
            auto p = overwritten.find(succ);
            if (p == overwritten.end()) {
                dead.clear();
                break;
            }
            if (first) {
                dead = p->second;
                first = false;
            } else {
                llvm::erase_if(dead, [&](Location l) {
                    return !llvm::any_of(p->second, [&](Location x) { return x.contains(l); });
                });
            }
        }
        for (auto &i : make_early_inc_range(llvm::reverse(*bb))) {
            if (!i.mayReadOrWriteMemory() && !isa<CallBase>(i)) continue;
            auto loc = location(i, f.getDataLayout());
            if (!loc) {
                dead.clear();
            } else if (!loc->size) {
                // A fatal fault prints the integer registers. Preserve their
                // publication at volatile accesses even on that path.
                if (i.isVolatile())
                    llvm::erase_if(dead, [](Location l) { return l.offset < offsetof(SandsRegs, g_fp_top); });
            } else {
                if (isa<LoadInst>(i)) {
                    llvm::erase_if(dead, [&](Location l) { return l.overlaps(*loc); });
                } else if (llvm::any_of(dead, [&](Location l) { return l.contains(*loc); })) {
                    i.eraseFromParent();
                    changed = true;
                } else {
                    dead.push_back(*loc);
                }
            }
        }
        overwritten[bb] = std::move(dead);
    }
    return changed;
}

struct Localize : PassInfoMixin<Localize> {
    PreservedAnalyses run(Function &f, FunctionAnalysisManager &) {
        static constexpr StringRef names[] = {
#include SANDS_FP_NAMES
        };
        if (!llvm::binary_search(names, f.getName()) ||
            !f.getParent()->getTargetTriple().isAArch64() || !f.getDataLayout().isLittleEndian())
            return PreservedAnalyses::all();
        // Nonlocal re-entry and computed jumps require a different dataflow
        // model. Opaque calls (including indirect calls) are barriers.
        for (auto &bb : f) {
            if (bb.isEHPad() || isa<IndirectBrInst, CallBrInst, InvokeInst>(bb.getTerminator()))
                return PreservedAnalyses::all();
            for (auto &i : bb)
                if (auto *c = dyn_cast<CallInst>(&i); c && c->canReturnTwice())
                    return PreservedAnalyses::all();
        }
        bool changed = forward(f);
        changed |= dropStores(f);
        if (changed) pinOperands(f);
        return PreservedAnalyses::none();
    }
};
}

extern "C" LLVM_ATTRIBUTE_WEAK PassPluginLibraryInfo llvmGetPassPluginInfo() {
    return {LLVM_PLUGIN_API_VERSION, "sands-localize-fp", LLVM_VERSION_STRING, [](PassBuilder &pb) {
        pb.registerOptimizerLastEPCallback([](ModulePassManager &m, OptimizationLevel, ThinOrFullLTOPhase) {
            m.addPass(createModuleToFunctionPassAdaptor(Localize()));
        });
    }};
}
