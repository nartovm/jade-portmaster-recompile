// CodeAhead: asks for the next lines of a routine's code before the processor gets there.
//
// A Cortex-A35 runs in order and fetches code only as it needs it. The game's
// routines are many and long, so most of what one of them runs has left the L2
// cache since the last time, and every 64 bytes cost a trip to memory. A routine
// now asks for its lines as it goes, a few ahead, and the trips overlap.
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/CodeGen/MachineBlockFrequencyInfo.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/Passes.h"
#include "llvm/CodeGen/TargetInstrInfo.h"
#include "llvm/CodeGen/TargetPassConfig.h"
#include "llvm/CodeGen/TargetSubtargetInfo.h"
#include "llvm/Config/llvm-config.h"
#include "llvm/IR/Function.h"
#include "llvm/Passes/PassPlugin.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Target/RegisterTargetPassConfigCallback.h"
#include "llvm/Target/TargetMachine.h"
#include <cstdlib>
using namespace llvm;

namespace {
unsigned setting(const char *name, unsigned fallback)
{
    const char *v = getenv(name);
    return v && *v ? (unsigned)strtoul(v, nullptr, 0) : fallback;
}

struct CodeAhead : MachineFunctionPass {
    static char ID;
    CodeAhead() : MachineFunctionPass(ID) {}
    StringRef getPassName() const override { return "Fetch code ahead"; }
    void getAnalysisUsage(AnalysisUsage &au) const override
    {
        au.addRequired<MachineBlockFrequencyInfoWrapperPass>();
        au.setPreservesCFG();
        MachineFunctionPass::getAnalysisUsage(au);
    }

    bool runOnMachineFunction(MachineFunction &mf) override
    {
        const unsigned ahead = setting("SANDS_AHEAD_LINES", 6), kind = setting("SANDS_AHEAD_KIND", 2 /* pldl2keep */);
        // The threads together replace the L2 cache about 150 times a frame. What
        // runs more often stays there. The training made some 16000 frames.
        const uint64_t busiest = setting("SANDS_AHEAD_CALLS", 5000000);
        auto calls = mf.getFunction().getEntryCount();
        if (!ahead || !calls || !calls->getCount() || calls->getCount() > busiest) return false;
        const TargetInstrInfo &tii = *mf.getSubtarget().getInstrInfo();
        static unsigned prfm;
        if (!prfm)
            for (unsigned op = 0; op < tii.getNumOpcodes(); op++)
                if (tii.getName(op) == "PRFMl") prfm = op;
        if (!prfm) return false;
        const auto &freq = getAnalysis<MachineBlockFrequencyInfoWrapperPass>().getMBFI();
        const double once = (double)freq.getEntryFreq().getFrequency();
        auto share = [&](const MachineBasicBlock &b) { return (double)freq.getBlockFreq(&b).getFrequency() / once; };

        auto placed = [](const MachineBasicBlock &b, unsigned at) { // where a block starts, fillers counted
            const unsigned to = alignTo(at, b.getAlignment()), most = b.getMaxBytesForAlignment();
            return most && to - at > most ? at : to;
        };

        // The parts that most calls run, in bytes from the routine's first
        // instruction and without the requests.
        SmallVector<std::pair<unsigned, unsigned>, 64> used;
        unsigned size = 0;
        for (const MachineBasicBlock &b : mf) {
            const unsigned from = size = placed(b, size);
            for (const MachineInstr &i : b) size += tii.getInstSizeInBytes(i);
            if (size > from && share(b) >= 0.3) used.push_back({from, size});
        }
        auto wanted = [&](unsigned from, unsigned to) {
            return any_of(used, [&](const std::pair<unsigned, unsigned> &u) { return from < u.second && to > u.first; });
        };

        // Lines and places count the requests already in the code. The routine
        // may start inside a line, so its last instruction can be one line further.
        DenseSet<unsigned> asked;
        unsigned at = 0, count = 0; double run = 0;
        for (MachineBasicBlock &b : mf) {
            const double s = share(b);
            const bool straight = s >= 0.3 && s <= 3;
            at = placed(b, at);
            for (auto i = b.begin(); i != b.end(); ++i) {
                const unsigned bytes = tii.getInstSizeInBytes(*i);
                if (straight && bytes && !i->isTerminator() && !i->isBundledWithPred())
                    for (unsigned l = at / 64 + 1, last = at / 64 + ahead; l <= last; l++) {
                        const unsigned shift = 4 * (count + 1), line = std::min(l * 64, size + shift - 4);
                        if (line <= (l - 1) * 64 || line < at + 64 || asked.contains(l) || !wanted(line - shift, line - shift + 64)) continue;
                        asked.insert(l);
                        BuildMI(b, i, DebugLoc(), tii.get(prfm)).addImm(kind).addImm((int)(line - at) / 4);
                        at += 4; count++; run += s;
                    }
                at += bytes;
            }
        }
        if (getenv("SANDS_AHEAD_REPORT"))
            errs() << "[AHEAD] " << mf.getName() << " calls " << calls->getCount() << " lines " << size / 64 + 1 << " asked "
                   << count << " per call " << (unsigned)(run + .5) << '\n';
        return count != 0;
    }
};
char CodeAhead::ID;

RegisterTargetPassConfigCallback add([](TargetMachine &tm, PassManagerBase &, TargetPassConfig *config) {
    if (tm.getTargetTriple().isAArch64()) config->insertPass(&MachineBlockPlacementID, new CodeAhead);
});
}

extern "C" LLVM_ATTRIBUTE_WEAK PassPluginLibraryInfo llvmGetPassPluginInfo()
{
    return {LLVM_PLUGIN_API_VERSION, "sands-code-ahead", LLVM_VERSION_STRING, [](PassBuilder &) {}};
}
