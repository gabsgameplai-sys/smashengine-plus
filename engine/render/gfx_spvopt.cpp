// gfx_spvopt.cpp — SPIRV-Tools' optimizer behind a C function (it has only a C++ API). Used by gfx_shader.c: the
// engine's generated programs carry constant tables (`const ivec4 u_sc[12]`) and unused samplers that -O folds
// away (docs/sdl_gpu_spike.md: SPIR-V 126 KB -> 14 KB, MSL 80 -> 11 KB, Metal's compile ~90 ms cheaper).
#ifdef SM_GPU
#include <spirv-tools/optimizer.hpp>

#include <cstdlib>
#include <cstring>
#include <vector>

// Optimise `nwords` words of Vulkan 1.0 SPIR-V with the performance passes. Returns malloc'd words (count in
// *out_words) or NULL. Thread safe (a fresh optimizer per call). The validator is off: glslang's output is trusted.
extern "C" unsigned *gfx_spirv_optimize(const unsigned *spv, size_t nwords, size_t *out_words)
{
    spvtools::Optimizer opt(SPV_ENV_VULKAN_1_0);
    opt.SetMessageConsumer([](spv_message_level_t, const char *, const spv_position_t &, const char *) {});
    opt.RegisterPerformancePasses();
    std::vector<uint32_t> in(spv, spv + nwords), out;
    spvtools::OptimizerOptions o;
    o.set_run_validator(false);
    if (!opt.Run(in.data(), in.size(), &out, o)) return nullptr;
    unsigned *r = static_cast<unsigned *>(std::malloc(out.size() * 4));
    if (!r) return nullptr;
    std::memcpy(r, out.data(), out.size() * 4);
    *out_words = out.size();
    return r;
}
#endif
