// Four passes over the lifted code. The last three run last, after the ordinary -O2 pipeline
// (and after localize_fp).
//
// GuestRegisters: a guest register is written to g_regs when something can
// read it there: a call, a return, memory of unknown origin. The lift writes
// it at every change. The compiler drops a write that is dead on every path;
// here one that is dead on some of them moves down to the others. No path
// gets more writes than it had, and guest memory is never touched.
//
// GuestAddresses: one host address for all the fields of a guest object.
//
// The lift computes a guest address in 32 bits, where it may wrap around, so
// each field takes an ADD and a load indexed by its result:
//     add w9, w8, #0x24        becomes, once     add x9, x21, w8, uxtw
//     ldr w0, [x21, w9, uxtw]  for each field    ldr w0, [x9, #0x24]
// The two differ only for addresses that do wrap. Those leave the 4 GB of the
// guest by less than 64 KB, where xbox_memory_layout.c maps the other end of
// the guest's memory once more (guest_edges.h): they reach the same bytes.
//
// The accesses themselves, their order and width stay. Those to the guest's
// stack, which belongs to one thread, stop being volatile here, where nothing
// removes or moves them any more: neighbours then share an LDP or STP.
//
// FastEntries: between lifted routines two machine registers hold what each
// of them would otherwise work out again: x28 the thread's g_regs, x27 the
// host address of the guest's memory. sub_X.r is the routine and expects
// both. sub_X stays callable from anywhere: it loads them, calls sub_X.r and
// puts the caller's own values back. Other code keeps x27 and x28 as the ABI
// says, so they survive every call out of the lifted code. Routines written
// in C have no .r of their own: fast_entry.py adds one that jumps to them.
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/SmallSet.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/Analysis/BranchProbabilityInfo.h"
#include "llvm/Analysis/CFG.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InlineAsm.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/PatternMatch.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Passes/PassPlugin.h"
#include "llvm/Transforms/Utils/BasicBlockUtils.h"
#include "llvm/Transforms/Utils/Local.h"
#include "llvm/Transforms/Utils/ModuleUtils.h"
#include "llvm/Transforms/Utils/PromoteMemToReg.h"
#include "llvm/TargetParser/Triple.h"
#include <cstddef>
#define SANDS_REGS_DEFINE
#include "regs.h"

using namespace llvm;
using namespace llvm::PatternMatch;

namespace {
// GuestVectors, before everything else: the XMM registers a lifted routine
// uses are variables of its own. They are read from g_regs where it begins and
// after each call that may change them, and written back before such a call and
// where it returns. In g_regs itself a register written lane by lane was never
// a value the compiler could keep: it went through memory between two
// instructions of the guest.
struct GuestVectors : PassInfoMixin<GuestVectors> {
    enum { Xmm = offsetof(SandsRegs, g_xmm), Mmx = offsetof(SandsRegs, g_mm) };
    const GlobalVariable *regs = nullptr;
    const DataLayout *dl = nullptr;
    DenseMap<const Function *, bool> known;

    // The place in g_regs a pointer names; -1: not g_regs, -2: a variable place in it.
    int64_t place(const Value *p) const
    {
        int64_t sum = 0;
        bool fixed = true;
        while (true) {
            if (auto *gep = dyn_cast<GEPOperator>(p)) {
                APInt k(dl->getIndexTypeSizeInBits(gep->getType()), 0);
                if (!gep->accumulateConstantOffset(*dl, k)) fixed = false;
                sum += k.getSExtValue();
                p = gep->getPointerOperand();
            } else if (auto *in = dyn_cast<IntrinsicInst>(p); in && in->getIntrinsicID() == Intrinsic::threadlocal_address) {
                p = in->getArgOperand(0);
            } else break;
        }
        return p != regs ? -1 : fixed ? sum : -2;
    }

    // A helper of the same file that neither has g_regs nor calls anything that may.
    bool apart(const Function *f)
    {
        if (!f) return false;
        if (f->isIntrinsic()) return true;
        auto it = known.find(f);
        if (it != known.end()) return it->second;
        if (f->isDeclaration())
            return known[f] = StringSwitch<bool>(f->getName()).Cases("sqrtf", "sqrt", "fabs", "fabsf", "floor", true).Cases("ceil", "rint", "nearbyint", true)
                                  .Cases("memcpy", "memset", "memmove", "ldexp", "fmod", true).Cases("sin", "cos", "tan", "atan2", "log2", "exp2", true).Default(false);
        known[f] = false;                                   // recursion
        if (!f->hasLocalLinkage()) return false;
        for (const Instruction &i : instructions(*f)) {
            for (const Value *v : i.operands()) if (v == regs) return false;
            if (auto *call = dyn_cast<CallBase>(&i)) if (!apart(call->getCalledFunction())) return false;
        }
        return known[f] = true;
    }

    bool routine(Function &f)
    {
        struct Use { Instruction *at; unsigned operand; unsigned k, inside; };
        SmallVector<Use, 64> uses;
        SmallVector<Instruction *, 32> syncs, ends;
        bool written[8] = {}, touched[8] = {};
        for (Instruction &i : instructions(f)) {
            if (isa<GetElementPtrInst>(i)) continue;
            if (isa<ReturnInst>(i)) { ends.push_back(&i); continue; }
            auto *call = dyn_cast<CallBase>(&i);
            if (call && (call->isMustTailCall() || call->hasFnAttr(Attribute::ReturnsTwice))) return false;
            if (call && !isa<CallInst>(call)) return false;
            if (call && !isa<IntrinsicInst>(call) && !apart(call->getCalledFunction())) syncs.push_back(&i);
            for (unsigned n = 0; n < i.getNumOperands(); n++) {
                Value *v = i.getOperand(n);
                if (!v->getType()->isPointerTy()) continue;
                int64_t at = place(v);
                if (at == -1) continue;
                if (at == -2) return false;
                if (at < Xmm || at >= Mmx) {
                    if (auto *m = dyn_cast<MemIntrinsic>(&i); m && at < Mmx) return false;
                    continue;
                }
                uint64_t size = 0;
                bool writes = false;
                if (auto *load = dyn_cast<LoadInst>(&i)) size = dl->getTypeStoreSize(load->getType());
                else if (auto *store = dyn_cast<StoreInst>(&i)) {
                    if (n != StoreInst::getPointerOperandIndex()) return false;
                    size = dl->getTypeStoreSize(store->getValueOperand()->getType()); writes = true;
                } else if (auto *m = dyn_cast<MemIntrinsic>(&i)) {
                    auto *length = dyn_cast<ConstantInt>(m->getLength());
                    if (!length || n > 1) return false;
                    size = length->getZExtValue(); writes = n == 0;
                } else return false;                        // its address goes elsewhere
                unsigned k = unsigned(at - Xmm) / 16, inside = unsigned(at - Xmm) % 16;
                if (inside + size > 16) return false;
                uses.push_back({&i, n, k, inside});
                touched[k] = true;
                written[k] |= writes;
            }
        }
        if (uses.empty()) return false;
        IRBuilder<> entry(&*f.getEntryBlock().getFirstInsertionPt());
        Type *type = FixedVectorType::get(entry.getFloatTy(), 4);
        AllocaInst *own[8] = {};
        for (unsigned k = 0; k < 8; k++)
            if (touched[k]) { own[k] = entry.CreateAlloca(type); own[k]->setAlignment(Align(16)); }
        Value *file = entry.CreateThreadLocalAddress(const_cast<GlobalVariable *>(regs));
        auto copy = [&](IRBuilder<> &b, unsigned k, bool out) {
            Value *there = b.CreateConstInBoundsGEP1_64(b.getInt8Ty(), file, Xmm + 16 * k);
            if (out) b.CreateAlignedStore(b.CreateAlignedLoad(type, own[k], Align(16)), there, Align(16));
            else b.CreateAlignedStore(b.CreateAlignedLoad(type, there, Align(16)), own[k], Align(16));
        };
        for (const Use &u : uses) {
            IRBuilder<> b(u.at);
            u.at->setOperand(u.operand, u.inside ? b.CreateConstInBoundsGEP1_64(b.getInt8Ty(), own[u.k], u.inside) : (Value *)own[u.k]);
        }
        for (unsigned k = 0; k < 8; k++) if (touched[k]) copy(entry, k, false);
        for (Instruction *i : syncs) {
            IRBuilder<> before(i), after(i->getNextNode());
            for (unsigned k = 0; k < 8; k++) {
                if (written[k]) copy(before, k, true);
                if (touched[k]) copy(after, k, false);
            }
        }
        for (Instruction *i : ends) {
            IRBuilder<> before(i);
            for (unsigned k = 0; k < 8; k++) if (written[k]) copy(before, k, true);
        }
        return true;
    }

    PreservedAnalyses run(Module &m, ModuleAnalysisManager &)
    {
        regs = m.getNamedGlobal("g_regs");
        dl = &m.getDataLayout();
        if (!regs) return PreservedAnalyses::all();
        bool changed = false;
        for (Function &f : m)
            if (!f.isDeclaration() && f.getName().starts_with("sub_") && !f.hasFnAttribute(Attribute::Naked) && !f.hasFnAttribute(Attribute::OptimizeNone))
                changed |= routine(f);
        return changed ? PreservedAnalyses::none() : PreservedAnalyses::all();
    }
};

struct GuestRegisters : PassInfoMixin<GuestRegisters> {
    enum { FpStack = offsetof(SandsRegs, g_fp_stack), Xmm = offsetof(SandsRegs, g_xmm), Mmx = offsetof(SandsRegs, g_mm) };

    // A register, or a part of one that the function always uses as a whole.
    struct Field { unsigned at, size; Type *type; bool whole = true; };
    // What an instruction does to the fields.
    enum Effect { Nothing, Uses, Reads, Writes };

    const DataLayout *dl;
    const GlobalVariable *regs, *offset;

    // Where in g_regs a pointer leads. -1: with an index into the array at `at`.
    bool inRegs(const Value *p, uint64_t &at, bool &indexed) const
    {
        int64_t sum = 0;
        indexed = false;
        while (true) {
            if (auto *gep = dyn_cast<GEPOperator>(p)) {
                APInt k(dl->getIndexTypeSizeInBits(gep->getType()), 0);
                SmallMapVector<Value *, APInt, 4> variable;
                if (!gep->collectOffset(*dl, k.getBitWidth(), variable, k)) return false;
                sum += k.getSExtValue();
                indexed |= !variable.empty();
                p = gep->getPointerOperand();
            } else if (auto *call = dyn_cast<IntrinsicInst>(p); call && call->getIntrinsicID() == Intrinsic::threadlocal_address) {
                p = call->getArgOperand(0);
            } else break;
        }
        at = sum;
        return p == regs;
    }

    // Memory that cannot be the register file: the guest's (guest.h), the
    // function's own, or another variable.
    bool elsewhere(const Value *p) const
    {
        const Value *obj = getUnderlyingObject(p, 0);
        if (auto *call = dyn_cast<IntrinsicInst>(obj); call && call->getIntrinsicID() == Intrinsic::threadlocal_address)
            obj = call->getArgOperand(0);
        if (isa<AllocaInst>(obj)) return true;
        if (auto *g = dyn_cast<GlobalVariable>(obj)) return g != regs;
        const Value *base;
        return match(obj, m_IntToPtr(m_c_Add(m_Load(m_Specific(offset)), m_Value()))) ||
               (match(obj, m_IntToPtr(m_Value(base))) && match(base, m_Load(m_Specific(offset))));
    }

    PreservedAnalyses run(Function &f, FunctionAnalysisManager &am)
    {
        dl = &f.getDataLayout();
        regs = f.getParent()->getNamedGlobal("g_regs");
        offset = f.getParent()->getNamedGlobal("g_xbox_mem_offset");
        if (!regs || !offset || f.hasFnAttribute(Attribute::ReturnsTwice)) return PreservedAnalyses::all();

        MapVector<std::pair<uint64_t, uint64_t>, Field> found;
        DenseMap<Instruction *, unsigned> exact;            // plain accesses to one field
        SmallPtrSet<Instruction *, 32> sync;                // may use any of them
        SmallVector<std::pair<uint64_t, uint64_t>, 8> other; // bytes used in another way
        for (Instruction &i : instructions(f)) {
            if (isa<ReturnInst>(i) || isa<ResumeInst>(i)) { sync.insert(&i); continue; }
            if (i.isTerminator() && !isa<BranchInst>(i) && !isa<SwitchInst>(i) && !isa<UnreachableInst>(i))
                return PreservedAnalyses::all();
            if (!i.mayReadOrWriteMemory()) continue;
            if (auto *call = dyn_cast<CallBase>(&i)) {
                if (call->hasFnAttr(Attribute::ReturnsTwice)) return PreservedAnalyses::all();
                if (auto *in = dyn_cast<IntrinsicInst>(call)) {
                    if (in->isAssumeLikeIntrinsic()) continue;
                    if (auto *m = dyn_cast<MemIntrinsic>(in)) {
                        auto *t = dyn_cast<MemTransferInst>(m);
                        if (elsewhere(m->getRawDest()) && (!t || elsewhere(t->getRawSource()))) continue;
                    }
                }
                sync.insert(&i);
                continue;
            }
            const Value *p = getLoadStorePointerOperand(&i);
            if (!p) {
                if (auto *x = dyn_cast<AtomicCmpXchgInst>(&i)) p = x->getPointerOperand();
                else if (auto *x = dyn_cast<AtomicRMWInst>(&i)) p = x->getPointerOperand();
            }
            if (!p) { sync.insert(&i); continue; }
            uint64_t at;
            bool indexed;
            if (!inRegs(p, at, indexed)) {
                if (!elsewhere(p)) sync.insert(&i);
                continue;
            }
            if (indexed) {
                // Every index the lift uses stays inside its array.
                if (at >= FpStack && at < Xmm) other.push_back({FpStack, Xmm});
                else if (at >= Xmm && at < Mmx) other.push_back({Xmm, Mmx});
                else return PreservedAnalyses::all();
                continue;
            }
            Type *type = getLoadStoreType(&i);
            uint64_t size = type->isScalableTy() ? 0 : dl->getTypeStoreSize(type).getFixedValue();
            bool plain = isa<LoadInst>(i) ? cast<LoadInst>(i).isSimple() : isa<StoreInst>(i) && cast<StoreInst>(i).isSimple();
            if (!size || at + size > sizeof(SandsRegs)) return PreservedAnalyses::all();
            if (!plain || !type->isSingleValueType() || type->isPointerTy()) { other.push_back({at, at + size}); continue; }
            auto &field = found.insert({{at, size}, Field{unsigned(at), unsigned(size), type}}).first->second;
            field.whole &= field.type == type;
            exact[&i] = 0;
        }

        SmallVector<Field, 16> fields;
        DenseMap<std::pair<uint64_t, uint64_t>, unsigned> number;
        for (auto &[key, field] : found) {
            for (auto &[again, unused] : found)
                if (again != key && again.first < key.first + key.second && key.first < again.first + again.second) field.whole = false;
            for (auto [lo, hi] : other)
                if (lo < key.first + key.second && key.first < hi) field.whole = false;
            if (!field.whole) continue;
            number[key] = fields.size();
            fields.push_back(field);
        }
        if (fields.empty()) return PreservedAnalyses::all();

        const unsigned n = fields.size();
        SmallVector<BasicBlock *, 64> blocks;
        for (BasicBlock &b : f) blocks.push_back(&b);
        // A field is `late` where its value is known here and not yet written.
        DenseMap<BasicBlock *, BitVector> stores, keeps, lateIn, lateOut, forced;
        SmallVector<std::pair<Instruction *, unsigned>, 64> accesses;
        for (BasicBlock *b : blocks) {
            BitVector gen(n), pass(n, true);
            for (Instruction &i : *b) {
                if (sync.contains(&i)) { gen.reset(); pass.reset(); }
                if (!exact.contains(&i)) continue;
                uint64_t at = 0;
                bool indexed;
                inRegs(getLoadStorePointerOperand(&i), at, indexed);
                auto it = number.find({at, dl->getTypeStoreSize(getLoadStoreType(&i)).getFixedValue()});
                if (it == number.end()) continue;
                accesses.push_back({&i, it->second});
                if (isa<StoreInst>(i)) gen.set(it->second);
            }
            stores[b] = gen; keeps[b] = pass; forced[b] = BitVector(n);
        }
        auto &bpi = am.getResult<BranchProbabilityAnalysis>(f);
        auto &dt = am.getResult<DominatorTreeAnalysis>(f);
        while (true) {
            for (BasicBlock *b : blocks) { lateIn[b] = BitVector(n, true); lateOut[b] = BitVector(n, true); }
            for (bool again = true; again;) {
                again = false;
                for (BasicBlock *b : blocks) {
                    BitVector in(n, b != &f.getEntryBlock() && !pred_empty(b));
                    for (BasicBlock *p : predecessors(b)) if (dt.isReachableFromEntry(p)) in &= lateOut[p];
                    BitVector out = in;
                    out &= keeps[b]; out |= stores[b]; out.reset(forced[b]);
                    if (in != lateIn[b] || out != lateOut[b]) { lateIn[b] = in; lateOut[b] = out; again = true; }
                }
            }
            // A write needed on one of several ways out: a block of its own if
            // that way is the rarer one, else before the branch.
            bool more = false;
            for (BasicBlock *b : blocks) {
                if (succ_size(b) < 2) continue;
                for (BasicBlock *s : successors(b)) {
                    BitVector need = lateOut[b];
                    need.reset(lateIn[s]);
                    if (need.any() && bpi.getEdgeProbability(b, s) > BranchProbability(1, 2)) { forced[b] |= need; more = true; }
                }
            }
            if (!more) break;
        }

        // Values live in stack slots, promoted to SSA at the end.
        IRBuilder<> entry(&*f.getEntryBlock().getFirstInsertionPt());
        SmallVector<AllocaInst *, 16> slots;
        for (const Field &field : fields) slots.push_back(entry.CreateAlloca(field.type));
        Value *file = nullptr;
        auto write = [&](unsigned k, Instruction *before) {
            if (!file) file = entry.CreateThreadLocalAddress(const_cast<GlobalVariable *>(regs));
            IRBuilder<> b(before);
            b.CreateAlignedStore(b.CreateLoad(fields[k].type, slots[k]), b.CreateConstInBoundsGEP1_64(b.getInt8Ty(), file, fields[k].at),
                                 commonAlignment(Align(16), fields[k].at));
        };
        DenseMap<Instruction *, unsigned> field;
        for (auto [i, k] : accesses) field[i] = k;
        SmallVector<Instruction *, 64> gone;
        for (BasicBlock *b : blocks) {
            if (!dt.isReachableFromEntry(b)) continue;
            BitVector late = lateIn[b];
            for (Instruction &i : *b) {
                if (sync.contains(&i)) {
                    for (unsigned k : late.set_bits()) write(k, &i);
                    late.reset();
                }
                auto it = field.find(&i);
                if (it == field.end()) continue;
                IRBuilder<> at(&i);
                if (auto *store = dyn_cast<StoreInst>(&i)) {
                    at.CreateStore(store->getValueOperand(), slots[it->second]);
                    late.set(it->second);
                    gone.push_back(&i);
                } else if (late[it->second]) {
                    i.replaceAllUsesWith(at.CreateLoad(i.getType(), slots[it->second]));
                    gone.push_back(&i);
                }
            }
            BitVector now = late;
            now &= forced[b];
            for (unsigned k : now.set_bits()) write(k, b->getTerminator());
        }
        for (Instruction *i : gone) i->eraseFromParent();
        for (BasicBlock *b : blocks) {
            if (!dt.isReachableFromEntry(b)) continue;
            SmallSetVector<BasicBlock *, 4> ways(succ_begin(b), succ_end(b));
            for (BasicBlock *s : ways) {
                BitVector need = lateOut[b];
                need.reset(lateIn[s]);
                if (need.none()) continue;
                Instruction *before = b->getTerminator();
                // All of a switch's ways to the same block share the new one.
                if (ways.size() > 1)
                    before = SplitKnownCriticalEdge(before, GetSuccessorNumber(b, s),
                        CriticalEdgeSplittingOptions(&dt).setMergeIdenticalEdges())->getTerminator();
                for (unsigned k : need.set_bits()) write(k, before);
            }
        }
        PromoteMemToReg(slots, dt);
        return PreservedAnalyses::none();
    }
};

struct Access { Instruction *at; unsigned operand; int64_t offset; };

struct GuestAddresses : PassInfoMixin<GuestAddresses> {
    // What an A64 load or store of this size can add by itself.
    static bool encodes(int64_t k, uint64_t size)
    {
        if (k >= -256 && k < 256) return true;
        return k > 0 && isPowerOf2_64(size) && size <= 16 && k % int64_t(size) == 0 && k / int64_t(size) < 4096;
    }

    // The guest's stack pointer as the function found it, or as a call left it.
    static bool stack(const Value *reg, const DataLayout &dl)
    {
        auto *load = dyn_cast<LoadInst>(reg);
        if (!load) return false;
        int64_t at = 0;
        const Value *from = GetPointerBaseWithConstantOffset(load->getPointerOperand(), at, dl);
        if (auto *tls = dyn_cast<IntrinsicInst>(from))
            if (tls->getIntrinsicID() == Intrinsic::threadlocal_address) from = tls->getArgOperand(0);
        return from->getName() == "g_regs" && at == offsetof(SandsRegs, g_esp);
    }

    PreservedAnalyses run(Function &f, FunctionAnalysisManager &am)
    {
        const DataLayout &dl = f.getDataLayout();
        const GlobalVariable *offset = f.getParent()->getNamedGlobal("g_xbox_mem_offset");
        if (!offset) return PreservedAnalyses::all();
        MapVector<std::pair<Value *, Value *>, SmallVector<Access, 8>> objects;
        for (Instruction &i : instructions(f)) {
            unsigned operand;
            Type *type;
            if (auto *load = dyn_cast<LoadInst>(&i)) {
                operand = LoadInst::getPointerOperandIndex();
                type = load->getType();
            } else if (auto *store = dyn_cast<StoreInst>(&i)) {
                operand = StoreInst::getPointerOperandIndex();
                type = store->getValueOperand()->getType();
            } else continue;
            if (i.isAtomic() || type->isScalableTy()) continue;
            Value *base, *guest, *reg;
            const APInt *c;
            if (!match(i.getOperand(operand), m_IntToPtr(m_c_Add(m_ZExt(m_Value(guest)), m_Value(base)))) ||
                !match(base, m_Load(m_Specific(offset))) || !guest->getType()->isIntegerTy(32))
                continue;
            int64_t k = 0;
            if (match(guest, m_Add(m_Value(reg), m_APInt(c))) || match(guest, m_DisjointOr(m_Value(reg), m_APInt(c))))
                k = c->getSExtValue();
            else
                reg = guest;
            if (isa<Constant>(reg) || !encodes(k, dl.getTypeStoreSize(type))) continue;
            objects[{base, reg}].push_back({&i, operand, k});
        }

        DominatorTree &dt = am.getResult<DominatorTreeAnalysis>(f);
        SmallVector<WeakTrackingVH, 32> dead;
        bool changed = false;
        for (auto &[key, uses] : objects) {
            if (stack(key.second, dl))
                for (const Access &u : uses) {
                    u.at->setMetadata("sands.stack", MDNode::get(f.getContext(), {})); // for test_guest_addr.py
                    if (auto *load = dyn_cast<LoadInst>(u.at)) load->setVolatile(false);
                    else cast<StoreInst>(u.at)->setVolatile(false);
                    changed = true;
                }
            // One ADD replaces one for each different offset.
            SmallSet<int64_t, 8> offsets;
            for (const Access &u : uses) if (u.offset) offsets.insert(u.offset);
            if (offsets.size() < 2) continue;
            BasicBlock *block = uses[0].at->getParent();
            for (const Access &u : uses) block = dt.findNearestCommonDominator(block, u.at->getParent());
            Instruction *before = block->getTerminator();
            for (const Access &u : uses)
                if (u.at->getParent() == block && u.at->comesBefore(before)) before = u.at;
            IRBuilder<> b(before);
            Value *object = b.CreateAdd(key.first, b.CreateZExt(key.second, dl.getIntPtrType(f.getContext())), "guest");
            for (const Access &u : uses) {
                b.SetInsertPoint(u.at);
                Value *old = u.at->getOperand(u.operand);
                Value *at = u.offset ? b.CreateAdd(object, ConstantInt::getSigned(object->getType(), u.offset)) : object;
                u.at->setOperand(u.operand, b.CreateIntToPtr(at, old->getType()));
                dead.push_back(old);
            }
            changed = true;
        }
        for (WeakTrackingVH &v : dead)
            if (v) RecursivelyDeleteTriviallyDeadInstructions(v);
        if (!changed) return PreservedAnalyses::all();
        PreservedAnalyses kept;
        kept.preserveSet<CFGAnalyses>();
        return kept;
    }
};

struct FastEntries : PassInfoMixin<FastEntries> {
    static bool guest(const Function &f)
    {
        StringRef n = f.getName();
        if (!n.consume_front("sub_") || n.size() < 8 || !all_of(n.take_front(8), [](char c) { return isHexDigit(c); })) return false;
        n = n.drop_front(8);
        return (n.empty() || n == "_gen") && f.hasExternalLinkage() && !f.isVarArg() && f.arg_empty() &&
               f.getReturnType()->isVoidTy();
    }

    // icalls.py; with .r they answer with sub_X.r in place of sub_X.
    static bool lookup(const Function &f)
    {
        StringRef n = f.getName();
        n.consume_back(".r");
        return n == "sands_icall" || n == "sands_itail";
    }

    // sub_X: sands_enter (fast_entry.py) calls the routine whose address is in x16.
    static void enter(Function &from, const Function &to)
    {
        IRBuilder<> b(BasicBlock::Create(from.getContext(), "", &from));
        std::string r = to.getName().str();
        b.CreateCall(InlineAsm::get(FunctionType::get(b.getVoidTy(), false),
                                    "adrp x16, " + r + "\n\tadd x16, x16, :lo12:" + r + "\n\tb sands_enter", "", true));
        b.CreateUnreachable();
    }

    // The profile knows an indirect call's targets by the hashes of their names. That of sub_X
    // now fits two functions, as the compiler leaves out what follows a dot, and which one it
    // took for the order of the code was up to the sorting of the C++ library. It is sub_X.r.
    static void profiled(Module &m, const SmallSetVector<Function *, 32> &fast)
    {
        LLVMContext &c = m.getContext();
        DenseMap<uint64_t, uint64_t> names;
        auto hash = [](StringRef name) { return GlobalValue::getGUIDAssumingExternalLinkage(name); };
        for (Function *f : fast) names[hash(f->getName().drop_back(2))] = hash(f->getName());
        for (Function &f : m)
            for (Instruction &i : instructions(f)) {
                auto *call = dyn_cast<CallBase>(&i);
                MDNode *seen = call && call->isIndirectCall() ? call->getMetadata(LLVMContext::MD_prof) : nullptr;
                auto *kind = seen && seen->getNumOperands() > 4 ? dyn_cast<MDString>(seen->getOperand(0)) : nullptr;
                if (!kind || kind->getString() != "VP") continue;
                SmallVector<Metadata *, 16> now(seen->operands());
                for (unsigned k = 3; k + 1 < now.size(); k += 2)
                    if (auto *name = mdconst::dyn_extract<ConstantInt>(now[k]))
                        if (auto at = names.find(name->getZExtValue()); at != names.end())
                            now[k] = ConstantAsMetadata::get(ConstantInt::get(name->getType(), at->second));
                call->setMetadata(LLVMContext::MD_prof, MDNode::get(c, now));
            }
    }

    PreservedAnalyses run(Module &m, ModuleAnalysisManager &)
    {
        GlobalVariable *regs = m.getNamedGlobal("g_regs"), *offset = m.getNamedGlobal("g_xbox_mem_offset");
        if (!regs || !offset || !Triple(m.getTargetTriple()).isAArch64()) return PreservedAnalyses::all();
        SmallSetVector<Function *, 32> fast;
        for (Function &f : m)
            if (!f.isDeclaration() && guest(f)) fast.insert(&f);
        if (fast.empty()) return PreservedAnalyses::all();

        auto quick = [&](const Use &u) {
            auto *user = dyn_cast<Instruction>(u.getUser());
            if (!user || !fast.contains(user->getFunction())) return false;
            if (auto *cmp = dyn_cast<ICmpInst>(user)) { // an indirect call's target, guessed from the profile
                auto *from = dyn_cast<CallInst>(cmp->getOperand(1 - u.getOperandNo()));
                return from && from->getCalledFunction() && lookup(*from->getCalledFunction());
            }
            auto *call = dyn_cast<CallBase>(user);
            return call && call->isCallee(&u);
        };
        SmallVector<GlobalValue *, 64> used;
        for (Function *f : fast) {
            std::string name = f->getName().str();
            f->setName(name + ".r");
            auto *slow = Function::Create(f->getFunctionType(), f->getLinkage(), name, m);
            for (Attribute::AttrKind a : {Attribute::Cold, Attribute::Naked, Attribute::NoInline, Attribute::NoUnwind}) slow->addFnAttr(a);
            slow->setDSOLocal(f->isDSOLocal());
            f->replaceUsesWithIf(slow, [&](Use &u) { return !quick(u); });
            enter(*slow, *f);
            used.push_back(f); // the assembler's text does not count as a use
        }
        appendToCompilerUsed(m, used);
        SmallVector<Function *, 32> others;
        for (Function &f : m)
            if (f.isDeclaration() && (guest(f) || lookup(f))) others.push_back(&f);
        for (Function *f : others) {
            if (none_of(f->uses(), quick)) continue;
            auto *r = Function::Create(f->getFunctionType(), f->getLinkage(), f->getName() + ".r", m);
            r->setAttributes(f->getAttributes());
            r->setDSOLocal(f->isDSOLocal());
            f->replaceUsesWithIf(r, quick);
        }

        LLVMContext &c = m.getContext();
        for (Function *f : fast) {
            StringRef features = f->getFnAttribute("target-features").getValueAsString();
            f->addFnAttr("target-features", (features + (features.empty() ? "" : ",") + "+reserve-x27,+reserve-x28").str());
            IRBuilder<> b(&*f->getEntryBlock().getFirstInsertionPt());
            auto held = [&](const char *name) {
                Metadata *reg = MDNode::get(c, MDString::get(c, name));
                return b.CreateIntrinsic(Intrinsic::read_register, {b.getInt64Ty()}, {MetadataAsValue::get(c, reg)});
            };
            Value *memory = held("x27"), *file = b.CreateIntToPtr(held("x28"), regs->getType());
            for (Instruction &i : make_early_inc_range(instructions(*f))) {
                if (auto *load = dyn_cast<LoadInst>(&i); load && load->getPointerOperand() == offset && load->isSimple()) {
                    load->replaceAllUsesWith(memory);
                    load->eraseFromParent();
                } else if (auto *in = dyn_cast<IntrinsicInst>(&i);
                           in && in->getIntrinsicID() == Intrinsic::threadlocal_address && in->getArgOperand(0) == regs) {
                    in->replaceAllUsesWith(file);
                    in->eraseFromParent();
                }
            }
        }
        profiled(m, fast);
        return PreservedAnalyses::none();
    }
};
}

extern "C" LLVM_ATTRIBUTE_WEAK PassPluginLibraryInfo llvmGetPassPluginInfo() {
    return {LLVM_PLUGIN_API_VERSION, "sands-guest-addr", LLVM_VERSION_STRING, [](PassBuilder &pb) {
        pb.registerPipelineStartEPCallback([](ModulePassManager &m, OptimizationLevel level) {
            if (level != OptimizationLevel::O0 && !getenv("SANDS_NO_VECTORS")) m.addPass(GuestVectors());
        });
        // For test_guest_addr.py: what the other passes do to code that has had this one.
        if (getenv("SANDS_ONLY_VECTORS")) return;
        pb.registerOptimizerLastEPCallback([](ModulePassManager &m, OptimizationLevel, ThinOrFullLTOPhase) {
            FunctionPassManager fpm;
            fpm.addPass(GuestRegisters());
            fpm.addPass(GuestAddresses());
            m.addPass(createModuleToFunctionPassAdaptor(std::move(fpm)));
            m.addPass(FastEntries());
        });
    }};
}
