// Q7: Dear ImGui's SDL_GPU backend (imgui_impl_sdlgpu3) against SDL 3.4.10, rendering a window into an offscreen
// texture with no platform backend and no OS window; the result is read back and counted (and saved as a PPM).
//   imgui_spike [out.ppm]
#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>
#include "imgui.h"
#include "backends/imgui_impl_sdlgpu3.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double ms() { return (double)SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency(); }

int main(int argc, char **argv)
{
    SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
    if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
    // MSL only: the backend picks its embedded MSL source (no metallib, which needs macOS 14 and a precompiled blob)
    SDL_GPUDevice *dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL, false, NULL);
    if (!dev) { fprintf(stderr, "device: %s\n", SDL_GetError()); return 1; }
    const int W = 640, H = 360;
    SDL_GPUTextureCreateInfo tci = {};
    tci.type = SDL_GPU_TEXTURETYPE_2D; tci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; tci.width = W; tci.height = H; tci.layer_count_or_depth = 1; tci.num_levels = 1;
    tci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUTexture *col = SDL_CreateGPUTexture(dev, &tci);
    tci.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT; tci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    SDL_GPUTexture *dep = SDL_CreateGPUTexture(dev, &tci);

    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)W, (float)H);
    io.DeltaTime = 1.0f / 60.0f;
    io.IniFilename = NULL;                       // never write imgui.ini
    ImGui_ImplSDLGPU3_InitInfo ii = {};
    ii.Device = dev; ii.ColorTargetFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; ii.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    double t0 = ms();
    if (!ImGui_ImplSDLGPU3_Init(&ii)) { fprintf(stderr, "ImGui_ImplSDLGPU3_Init failed\n"); return 1; }
    printf("ImGui_ImplSDLGPU3_Init: %.2f ms\n", ms() - t0);

    for (int variant = 0; variant < 2; variant++) {
        for (int frame = 0; frame < 3; frame++) {
            double f0 = ms();
            ImGui_ImplSDLGPU3_NewFrame();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(20, 20)); ImGui::SetNextWindowSize(ImVec2(300, 200));
            ImGui::Begin("SDL_GPU spike");
            ImGui::Text("frame %d, variant %d", frame, variant);
            ImGui::Button("a button");
            static float v = 0.4f; ImGui::SliderFloat("slider", &v, 0.0f, 1.0f);
            ImGui::End();
            ImGui::Render();
            ImDrawData *dd = ImGui::GetDrawData();
            SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(dev);
            double t1 = ms();
            // uploads (vertex/index buffers, and the font atlas texture the first time) are copy passes: they must be
            // recorded BEFORE the render pass begins
            ImGui_ImplSDLGPU3_PrepareDrawData(dd, cb);
            double t2 = ms();
            SDL_GPUColorTargetInfo ct = {}; ct.texture = col; ct.clear_color = SDL_FColor{ 0.1f, 0.2f, 0.3f, 1.0f }; ct.load_op = SDL_GPU_LOADOP_CLEAR; ct.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPUDepthStencilTargetInfo dt = {}; dt.texture = dep; dt.clear_depth = 1; dt.load_op = SDL_GPU_LOADOP_CLEAR; dt.store_op = SDL_GPU_STOREOP_DONT_CARE;
            dt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE; dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
            // variant 0: colour-only pass (what the backend's pipeline was made for); variant 1: the pass also has a depth target
            SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cb, &ct, 1, variant ? &dt : NULL);
            ImGui_ImplSDLGPU3_RenderDrawData(dd, cb, rp);
            SDL_EndGPURenderPass(rp);
            double t3 = ms();
            SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
            SDL_WaitForGPUFences(dev, true, &f, 1); SDL_ReleaseGPUFence(dev, f);
            printf("variant %d (%s) frame %d: build+prepare %.2f ms (prepare %.2f), render-pass encode %.2f ms, total with GPU wait %.2f ms, %d draw lists, %d verts\n",
                   variant, variant ? "pass WITH depth target" : "colour-only pass", frame, t2 - f0, t2 - t1, t3 - t2, ms() - f0, dd->CmdListsCount, dd->TotalVtxCount);
        }
        // readback
        SDL_GPUTransferBufferCreateInfo tb = { SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, (Uint32)(W * H * 4), 0 };
        SDL_GPUTransferBuffer *buf = SDL_CreateGPUTransferBuffer(dev, &tb);
        SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(dev);
        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
        SDL_GPUTextureRegion reg = {}; reg.texture = col; reg.w = W; reg.h = H; reg.d = 1;
        SDL_GPUTextureTransferInfo ti = {}; ti.transfer_buffer = buf; ti.pixels_per_row = W; ti.rows_per_layer = H;
        SDL_DownloadFromGPUTexture(cp, &reg, &ti); SDL_EndGPUCopyPass(cp);
        SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cb); SDL_WaitForGPUFences(dev, true, &f, 1); SDL_ReleaseGPUFence(dev, f);
        Uint8 *px = (Uint8 *)SDL_MapGPUTransferBuffer(dev, buf, false);
        int diff = 0; for (int i = 0; i < W * H; i++) if (px[i * 4] != 25 && px[i * 4] != 26) diff++;   // 0.1 * 255 = 25.5
        printf("  variant %d: %d of %d pixels differ from the clear colour (the ImGui window)\n", variant, diff, W * H);
        if (argc > 1 && variant == 0) {
            FILE *o = fopen(argv[1], "wb"); fprintf(o, "P6\n%d %d\n255\n", W, H);
            for (int i = 0; i < W * H; i++) fwrite(px + i * 4, 1, 3, o);
            fclose(o);
        }
        SDL_UnmapGPUTransferBuffer(dev, buf); SDL_ReleaseGPUTransferBuffer(dev, buf);
    }
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyGPUDevice(dev);
    return 0;
}
