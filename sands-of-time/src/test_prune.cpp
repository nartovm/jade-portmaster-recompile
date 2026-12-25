// prune.h against the whole templates: random programs of every size must come
// out of the same passes word for word (ids renumbered), and a broken module
// must be refused or survive. test_prune.py builds and runs this.
#include <spirv-tools/libspirv.hpp>
#include <spirv-tools/optimizer.hpp>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>
#include "prune.h"

static bool passes(const uint32_t *in, size_t n, std::vector<uint32_t> &out)
{
    spvtools::Optimizer o(SPV_ENV_VULKAN_1_0);
    o.RegisterPass(spvtools::CreateFreezeSpecConstantValuePass());
    o.RegisterPass(spvtools::CreateFoldSpecConstantOpAndCompositePass());
    o.RegisterPass(spvtools::CreateCCPPass());
    o.RegisterPass(spvtools::CreateDeadBranchElimPass());
    o.RegisterPass(spvtools::CreateAggressiveDCEPass());
    o.RegisterPass(spvtools::CreateBlockMergePass());
    o.RegisterPass(spvtools::CreateCCPPass());
    o.RegisterPass(spvtools::CreateSimplificationPass());
    o.RegisterPass(spvtools::CreateDeadBranchElimPass());
    o.RegisterPass(spvtools::CreateAggressiveDCEPass());
    o.RegisterPass(spvtools::CreateBlockMergePass());
    o.RegisterPass(spvtools::CreateCompactIdsPass());
    spvtools::OptimizerOptions options;
    options.set_run_validator(false);
    return o.Run(in, n, &out, options) && spvtools::SpirvTools(SPV_ENV_VULKAN_1_0).Validate(out);
}

int main(int argc, char **argv)
{
    int cases = 0;
    srand(7);
    for (int a = 1; a < argc; a++) {
        std::ifstream file(argv[a], std::ios::binary);
        std::vector<char> bytes((std::istreambuf_iterator<char>(file)), {});
        std::vector<uint32_t> code(bytes.size() / 4), x, y;
        memcpy(code.data(), bytes.data(), code.size() * 4);
        size_t words = 0;
        for (int round = 0; round < (code.size() > 100000 ? 8 : 24); round++, cases++) {
            std::vector<uint32_t> one = code;
            for (size_t at = 5; at < one.size(); at += one[at] >> 16)
                if ((one[at] & 65535) == 50) {                      // any program at all
                    uint32_t v = (uint32_t)rand() ^ (uint32_t)rand() << 16;
                    one[at + 3] = round % 3 == 0 ? v : round % 3 == 1 ? v & (uint32_t)rand() & (uint32_t)rand() : v & 7;
                }
            uint32_t *cut = sands_prune(one.data(), one.size(), &words);
            if (!cut || !passes(one.data(), one.size(), x) || !passes(cut, words, y) || x != y) {
                printf("%s, program %d: %s\n", argv[a], round, cut ? "differs" : "refused");
                return 1;
            }
            free(cut);
            one.resize((size_t)rand() % one.size());                // cut off, and with one word wrong
            free(sands_prune(one.data(), one.size(), &words));
            one = code;
            one[(size_t)rand() % one.size()] = (uint32_t)rand();
            free(sands_prune(one.data(), one.size(), &words));
        }
    }
    printf("prune: %d programs, the same as the whole templates\n", cases);
    return cases ? 0 : 1;
}
