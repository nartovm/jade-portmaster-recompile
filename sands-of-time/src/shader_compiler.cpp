// Host-only translation: GLSL from the observed program, optimized SPIR-V.
// Port fork of upstream port/render/shader_compiler.cpp adding compile-stage
// timing logs, SANDS_SPV_VALIDATE=0, SANDS_VS_FAST_OPT={0,1,2}, and SANDS_PS_FAST_OPT={0,1} for A/B
// testing on Cortex-A35 / Mali-G31.
#include "shader_compiler.h"
#include "prune.h"
#include <glslang/Public/ShaderLang.h>
#include <glslang/Public/ResourceLimits.h>
#include <SPIRV/GlslangToSpv.h>
#include <spirv-tools/optimizer.hpp>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <vector>

namespace {
std::filesystem::path cache_directory;
std::mutex cache_mutex;
constexpr uint32_t base_cache_version = 1; // glslang 16.0.0 + its known_good SPIRV-Tools.
struct Header { uint32_t magic, version, kind, input_bytes, output_bytes; };

using Clock = std::chrono::steady_clock;
double ms_since(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

int env_int(const char *name, int fallback) {
    const char *v = std::getenv(name);
    return (v && *v) ? std::atoi(v) : fallback;
}

uint32_t cache_version_for(uint32_t kind, int opt_mode) {
    if (kind == 1 && opt_mode > 0) return 10u + static_cast<uint32_t>(opt_mode);
    if (kind == 2 && opt_mode) return 21;
    return base_cache_version;
}

std::filesystem::path cache_path(const void *input, size_t bytes, uint32_t kind, uint32_t version) {
    uint64_t hash = 14695981039346656037ull;
    const auto *p = static_cast<const unsigned char *>(input);
    for (size_t i = 0; i < bytes; ++i) hash = (hash ^ p[i]) * 1099511628211ull;
    char name[64];
    std::snprintf(name, sizeof name, "translated-v%u-%u-%016llx.spv",
                  version, kind, (unsigned long long)hash);
    std::lock_guard<std::mutex> guard(cache_mutex);
    return cache_directory.empty() ? std::filesystem::path{} : cache_directory / name;
}

bool load(const void *input, size_t bytes, uint32_t kind, uint32_t version,
          std::vector<uint32_t> &output, double *validate_ms) {
    if (validate_ms) *validate_ms = 0.0;
    if (bytes > 4 * 1024 * 1024) return false;
    const auto path = cache_path(input, bytes, kind, version);
    if (path.empty()) return false;
    std::ifstream file(path, std::ios::binary);
    Header h{};
    file.read(reinterpret_cast<char *>(&h), sizeof h);
    if (!file || h.magic != 0x52535453 || h.version != version || h.kind != kind ||
        h.input_bytes != bytes || h.output_bytes < 20 || h.output_bytes % 4 ||
        h.output_bytes > 16 * 1024 * 1024) return false;
    std::vector<char> saved(bytes);
    file.read(saved.data(), bytes);
    if (!file || std::memcmp(saved.data(), input, bytes)) return false;
    output.resize(h.output_bytes / 4);
    file.read(reinterpret_cast<char *>(output.data()), h.output_bytes);
    if (!file || file.peek() != EOF || output[0] != 0x07230203) return false;
    static const int do_validate = env_int("SANDS_SPV_VALIDATE", 0);
    if (!do_validate) return true;
    auto t0 = Clock::now();
    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_0);
    bool ok = validator.Validate(output);
    auto t1 = Clock::now();
    if (validate_ms) *validate_ms = ms_since(t0, t1);
    return ok;
}

void save(const void *input, size_t bytes, uint32_t kind, uint32_t version,
          const std::vector<uint32_t> &output) {
    static std::atomic<uint64_t> serial{0};
    auto path = cache_path(input, bytes, kind, version), temporary = path;
    if (path.empty()) return;
    temporary += "." + std::to_string(Clock::now().time_since_epoch().count()) +
                 "." + std::to_string(serial++) + ".tmp";
    Header h{0x52535453, version, kind, (uint32_t)bytes, (uint32_t)(output.size() * 4)};
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) return;
        file.write(reinterpret_cast<const char *>(&h), sizeof h);
        file.write(static_cast<const char *>(input), bytes);
        file.write(reinterpret_cast<const char *>(output.data()), h.output_bytes);
        file.close();
        if (!file) { std::error_code ec; std::filesystem::remove(temporary, ec); return; }
    }
    std::error_code ec;
    std::filesystem::rename(temporary, path, ec);
    if (ec) std::filesystem::remove(temporary, ec);
}

uint32_t *copy_out(const std::vector<uint32_t> &code, size_t *bytes) {
    *bytes = code.size() * 4;
    auto *result = static_cast<uint32_t *>(std::malloc(*bytes));
    if (result) std::memcpy(result, code.data(), *bytes); else *bytes = 0;
    return result;
}

bool optimize(const uint32_t *input, size_t count, std::vector<uint32_t> &output,
              bool freeze, int fast_opt, bool pruned = false) {
    if (!freeze && fast_opt >= 2) {
        output.assign(input, input + count);
        return true;
    }
    // Specialized pixel programs: cut what cannot run first (prune.h). The
    // same result, 6 to 16 times sooner; anything odd takes the whole module.
    static const bool prune = env_int("SANDS_PS_PRUNE", 1) != 0;
    if (freeze && fast_opt && prune && !pruned) {
        size_t words = 0;
        std::unique_ptr<uint32_t, decltype(&std::free)> small(sands_prune(input, count, &words), &std::free);
        if (small && optimize(small.get(), words, output, true, fast_opt, true)) return true;
        std::fprintf(stderr, "[Shader translator] ps not pruned\n");
        output.clear();
    }
    spvtools::Optimizer optimizer(SPV_ENV_VULKAN_1_0);
    optimizer.SetMessageConsumer([](spv_message_level_t, const char *, const spv_position_t &, const char *text) {
        std::fprintf(stderr, "[Shader translator] %s\n", text);
    });
    if (freeze) {
        optimizer.RegisterPass(spvtools::CreateFreezeSpecConstantValuePass());
        optimizer.RegisterPass(spvtools::CreateFoldSpecConstantOpAndCompositePass());
        optimizer.RegisterPass(spvtools::CreateCCPPass());
        if (!fast_opt) optimizer.RegisterPass(spvtools::CreateSimplificationPass());
        optimizer.RegisterPass(spvtools::CreateDeadBranchElimPass());
        optimizer.RegisterPass(spvtools::CreateAggressiveDCEPass());
        if (fast_opt) {
            // Simplify only the live combiner stages. Merging their blocks
            // first exposes the constant selectors left by the first DCE.
            optimizer.RegisterPass(spvtools::CreateBlockMergePass());
            optimizer.RegisterPass(spvtools::CreateCCPPass());
            optimizer.RegisterPass(spvtools::CreateSimplificationPass());
            optimizer.RegisterPass(spvtools::CreateDeadBranchElimPass());
            optimizer.RegisterPass(spvtools::CreateAggressiveDCEPass());
            optimizer.RegisterPass(spvtools::CreateBlockMergePass());
            // Only the embedded DXC templates get here. resot_ps_specialize
            // patches uint defaults, never instructions. Validate the much
            // smaller result before either caching it or handing it to SDL.
            spvtools::OptimizerOptions opts;
            opts.set_run_validator(false);
            return optimizer.Run(input, count, &output, opts) &&
                   spvtools::SpirvTools(SPV_ENV_VULKAN_1_0).Validate(output);
        }
        optimizer.RegisterPerformancePasses();
    } else if (fast_opt == 1) {
        optimizer.RegisterPass(spvtools::CreateDeadBranchElimPass());
        optimizer.RegisterPass(spvtools::CreateSimplificationPass());
        optimizer.RegisterPass(spvtools::CreateAggressiveDCEPass());
        optimizer.RegisterPass(spvtools::CreateLocalAccessChainConvertPass());
        optimizer.RegisterPass(spvtools::CreateLocalSingleBlockLoadStoreElimPass());
        optimizer.RegisterPass(spvtools::CreateLocalSingleStoreElimPass());
        optimizer.RegisterPass(spvtools::CreateAggressiveDCEPass());
    } else {
        optimizer.RegisterPerformancePasses();
    }
    return optimizer.Run(input, count, &output);
}
} // namespace

extern "C" void resot_shader_cache_init(const char *directory) {
    std::lock_guard<std::mutex> guard(cache_mutex);
    cache_directory = directory ? directory : "";
    std::error_code ec;
    if (!cache_directory.empty()) std::filesystem::create_directories(cache_directory, ec);
    if (ec) cache_directory.clear();
}

static bool sands_glslang_ready() {
    static const bool initialized = glslang::InitializeProcess();
    return initialized;
}

// Pay the first parse (builtin symbol tables) on a spare startup worker,
// including when every speculative pipeline comes from the disk cache.
extern "C" void sands_prime_glslang() {
    if (!sands_glslang_ready()) return;
    const char *src = "#version 450\nvoid main(){gl_Position=vec4(0.0);}";
    glslang::TShader shader(EShLangVertex);
    shader.setStrings(&src, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, EShLangVertex, glslang::EShClientVulkan, 450);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    shader.parse(GetDefaultResources(), 450, false, EShMessages(EShMsgSpvRules | EShMsgVulkanRules));
}

extern "C" uint32_t *resot_compile_vertex(const char *glsl, size_t *bytes) {
    *bytes = 0;
    if (!glsl) return nullptr;
    static const int vs_fast_opt = env_int("SANDS_VS_FAST_OPT", 1);
    static const bool reuse_full = !std::getenv("SANDS_VS_FAST_OPT");
    static const int log_all = env_int("SANDS_LOG_SHADERS", 0);
    const uint32_t version = cache_version_for(1, vs_fast_opt);
    size_t length = std::strlen(glsl);
    std::vector<uint32_t> output;
    auto t_start = Clock::now();
    double val_ms = 0.0;
    if (load(glsl, length, 1, version, output, &val_ms) ||
        (reuse_full && load(glsl, length, 1, base_cache_version, output, &val_ms))) {
        double total = ms_since(t_start, Clock::now());
        if (log_all || total >= 20.0)
            std::fprintf(stderr, "[Shader translator] vs cache=hit val=%.1fms total=%.1fms bytes=%zu (opt=%d)\n",
                         val_ms, total, output.size() * 4, vs_fast_opt);
        return copy_out(output, bytes);
    }
    if (!sands_glslang_ready()) return nullptr;
    auto t_parse0 = Clock::now();
    glslang::TShader shader(EShLangVertex);
    shader.setStrings(&glsl, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, EShLangVertex, glslang::EShClientVulkan, 450);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    auto messages = EShMessages(EShMsgSpvRules | EShMsgVulkanRules);
    if (!shader.parse(GetDefaultResources(), 450, false, messages)) {
        std::fprintf(stderr, "[Shader translator] vertex parse: %s\n", shader.getInfoLog());
        return nullptr;
    }
    auto t_link0 = Clock::now();
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(messages)) {
        std::fprintf(stderr, "[Shader translator] vertex link: %s\n", program.getInfoLog());
        return nullptr;
    }
    auto t_spv0 = Clock::now();
    std::vector<uint32_t> raw;
    glslang::SpvOptions options;
    options.disableOptimizer = true;
    glslang::GlslangToSpv(*program.getIntermediate(EShLangVertex), raw, &options);
    auto t_opt0 = Clock::now();
    if (!optimize(raw.data(), raw.size(), output, false, vs_fast_opt)) return nullptr;
    auto t_done = Clock::now();
    save(glsl, length, 1, version, output);
    double total = ms_since(t_start, Clock::now());
    if (log_all || total >= 20.0)
        std::fprintf(stderr,
                     "[Shader translator] vs cache=miss parse=%.1fms link=%.1fms spv=%.1fms opt=%.1fms total=%.1fms raw=%zu out=%zu (opt=%d)\n",
                     ms_since(t_parse0, t_link0), ms_since(t_link0, t_spv0),
                     ms_since(t_spv0, t_opt0), ms_since(t_opt0, t_done),
                     total, raw.size() * 4, output.size() * 4, vs_fast_opt);
    return copy_out(output, bytes);
}

extern "C" uint32_t *resot_optimize_fragment(const uint32_t *spirv, size_t input_bytes, size_t *bytes) {
    *bytes = 0;
    if (!spirv || input_bytes < 20 || input_bytes % 4) return nullptr;
    static const bool fast = env_int("SANDS_PS_FAST_OPT", 1) != 0;
    static const bool reuse_full = !std::getenv("SANDS_PS_FAST_OPT");
    const uint32_t version = cache_version_for(2, fast);
    static const int log_all = env_int("SANDS_LOG_SHADERS", 0);
    std::vector<uint32_t> output;
    auto t_start = Clock::now();
    double val_ms = 0.0;
    if (load(spirv, input_bytes, 2, version, output, &val_ms) ||
        (reuse_full && load(spirv, input_bytes, 2, base_cache_version, output, &val_ms))) {
        double total = ms_since(t_start, Clock::now());
        if (log_all || total >= 20.0)
            std::fprintf(stderr, "[Shader translator] ps cache=hit val=%.1fms total=%.1fms bytes=%zu\n",
                         val_ms, total, output.size() * 4);
        return copy_out(output, bytes);
    }
    auto t_opt0 = Clock::now();
    if (!optimize(spirv, input_bytes / 4, output, true, fast)) return nullptr;
    auto t_done = Clock::now();
    save(spirv, input_bytes, 2, version, output);
    double total = ms_since(t_start, Clock::now());
    if (log_all || total >= 20.0)
        std::fprintf(stderr, "[Shader translator] ps cache=miss opt=%.1fms total=%.1fms bytes=%zu (opt=%d)\n",
                     ms_since(t_opt0, t_done), total, output.size() * 4, fast);
    return copy_out(output, bytes);
}
