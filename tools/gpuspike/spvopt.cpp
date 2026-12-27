// SPIRV-Tools optimizer behind a C function (the optimizer has only a C++ API). The spike uses it to see how much
// -O (constant folding of the TEV program's `const ivec4 u_so[12]` tables, dead-code and inlining) shrinks the SPIR-V
// and what that does to the MSL and to Metal's own compile time.
#include <spirv-tools/optimizer.hpp>
#include <vector>
#include <cstdlib>
#include <cstring>

extern "C" unsigned *spk_spirv_opt(const unsigned *spv, size_t nwords, int level, size_t *out_words)
{
    spvtools::Optimizer opt(SPV_ENV_VULKAN_1_0);
    opt.SetMessageConsumer([](spv_message_level_t, const char *, const spv_position_t &, const char *) {});
    if (level == 2) opt.RegisterSizePasses(); else opt.RegisterPerformancePasses();
    std::vector<uint32_t> in(spv, spv + nwords), out;
    spvtools::OptimizerOptions o;
    o.set_run_validator(false);
    if (!opt.Run(in.data(), in.size(), &out, o)) return nullptr;
    unsigned *r = (unsigned *)malloc(out.size() * 4);
    memcpy(r, out.data(), out.size() * 4);
    *out_words = out.size();
    return r;
}
