// Q1: SDL_GPU device on Metal with no window and no SDL_Init at all; offscreen colour (RGBA8 / RGBA16F / RGBA32F) +
// depth; clear; read back; time a 2560x1440 readback.
#include "common.h"

static const char *fname(SDL_GPUTextureFormat f)
{
    switch (f) {
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM: return "RGBA8";
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT: return "RGBA16F";
    case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT: return "RGBA32F";
    case SDL_GPU_TEXTUREFORMAT_D16_UNORM: return "D16";
    case SDL_GPU_TEXTUREFORMAT_D24_UNORM: return "D24";
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT: return "D32F";
    case SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT: return "D24S8";
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT: return "D32FS8";
    case SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT: return "RG16F";
    case SDL_GPU_TEXTUREFORMAT_R32_FLOAT: return "R32F";
    case SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM: return "RGB10A2";
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB: return "RGBA8_SRGB";
    default: return "?";
    }
}

int main(void)
{
    double t0 = spk_ms();
    SDL_GPUDevice *d = spk_device();
    if (!d) return 1;
    printf("device create: %.1f ms, driver %s, video subsystem initialised: %s\n", spk_ms() - t0, SDL_GetGPUDeviceDriver(d),
           SDL_WasInit(SDL_INIT_VIDEO) ? "yes" : "no");
    SDL_PropertiesID pr = SDL_GetGPUDeviceProperties(d);
    printf("device name: %s\n", SDL_GetStringProperty(pr, SDL_PROP_GPU_DEVICE_NAME_STRING, "?"));
    SDL_GPUTextureFormat cfs[] = { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                                   SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT,
                                   SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM,
                                   SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB };
    SDL_GPUTextureFormat dfs[] = { SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTUREFORMAT_D24_UNORM, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                   SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT };
    for (unsigned i = 0; i < sizeof cfs / sizeof *cfs; i++)
        printf("colour %-10s target+sampler: %s\n", fname(cfs[i]),
               SDL_GPUTextureSupportsFormat(d, cfs[i], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER) ? "yes" : "NO");
    for (unsigned i = 0; i < sizeof dfs / sizeof *dfs; i++)
        printf("depth  %-10s: %s\n", fname(dfs[i]), SDL_GPUTextureSupportsFormat(d, dfs[i], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET) ? "yes" : "NO");

    SDL_GPUTextureFormat usable = SDL_GPU_TEXTUREFORMAT_INVALID;
    for (unsigned i = 0; i < sizeof dfs / sizeof *dfs && usable == SDL_GPU_TEXTUREFORMAT_INVALID; i++)
        if (SDL_GPUTextureSupportsFormat(d, dfs[i], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) usable = dfs[i];
    SDL_GPUTextureFormat tf[3] = { cfs[0], cfs[1], cfs[2] };
    int bpp[3] = { 4, 8, 16 };
    const int W = 2560, H = 1440;
    for (int k = 0; k < 3; k++) {
        double tc = spk_ms();
        SpkRT rt = spk_rt(d, W, H, tf[k], SDL_GPU_TEXTUREFORMAT_D32_FLOAT);
        double tcreate = spk_ms() - tc;
        double best = 1e9, sum = 0, clr = 0; int n = 6;
        for (int it = 0; it < n; it++) {
            // clear pass (colour 0.25/0.5/2.0/1, depth 1.0) submitted and waited, timed alone
            double a = spk_ms();
            SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(d);
            SDL_GPUColorTargetInfo ct = {0}; ct.texture = rt.col; ct.clear_color = (SDL_FColor){ 0.25f, 0.5f, 2.0f, 1.0f };
            ct.load_op = SDL_GPU_LOADOP_CLEAR; ct.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPUDepthStencilTargetInfo dt = {0}; dt.texture = rt.dep; dt.clear_depth = 1.0f; dt.load_op = SDL_GPU_LOADOP_CLEAR; dt.store_op = SDL_GPU_STOREOP_STORE;
            dt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE; dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
            SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cb, &ct, 1, &dt);
            SDL_EndGPURenderPass(rp);
            SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
            SDL_WaitForGPUFences(d, true, &f, 1); SDL_ReleaseGPUFence(d, f);
            clr += spk_ms() - a;
            double tr;
            void *px = spk_readback(d, rt.col, W, H, bpp[k], &tr);
            if (it == 0) {
                if (k == 0) { Uint8 *p = px; printf("  RGBA8 pixel(100,100) = %d %d %d %d (expect 64 128 255 255)\n", p[400 * 0 + 0], p[1], p[2], p[3]); }
                if (k == 2) { float *p = px; printf("  RGBA32F pixel = %g %g %g %g (expect 0.25 0.5 2 1)\n", p[0], p[1], p[2], p[3]); }
                if (k == 1) { Uint16 *p = px; printf("  RGBA16F raw pixel = %04x %04x %04x %04x (0x3400 0x3800 0x4000 0x3c00 = 0.25 0.5 2 1)\n", p[0], p[1], p[2], p[3]); }
            }
            free(px);
            if (it > 0) { sum += tr; if (tr < best) best = tr; }
        }
        printf("%-8s %dx%d (%.1f MB): texture create %.2f ms; clear+submit+wait %.2f ms; readback (copy pass + wait + map + memcpy) best %.2f ms, avg %.2f ms\n",
               fname(tf[k]), W, H, (double)W * H * bpp[k] / 1048576.0, tcreate, clr / n, best, sum / (n - 1));
        SDL_ReleaseGPUTexture(d, rt.col); SDL_ReleaseGPUTexture(d, rt.dep);
    }
    // the same with the combined depth-stencil the GL path uses (GL_DEPTH24_STENCIL8): what does Metal hand out
    SDL_GPUTextureFormat ds = SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
    printf("D24S8 supported: %s ; first supported depth format found: %s\n", SDL_GPUTextureSupportsFormat(d, ds, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET) ? "yes" : "no", fname(usable));
    SDL_DestroyGPUDevice(d);
    return 0;
}
