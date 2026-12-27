// Q4: pipeline creation on worker threads while the main thread keeps rendering, and WHEN the Metal driver really pays
// for a pipeline (creation call, or first use in an encoder).
//   pipes <cachedir>      cachedir: the MSL files `chain` wrote (trivial + tev00 .. tev07 *.msl)
//   env SPK_NONCE=n       makes every shader unique to Metal's on-disk caches (n new = cold; same n again = warm)
//
// The main thread renders 400 small draws per frame (submitted and fenced each frame) throughout.
//   A  baseline                                          C  baseline again
//   B  8 distinct (fragment shader, pipeline) pairs built on the MAIN thread; each is then drawn once (first use)
//   D  8 more built by 4 worker threads (2 each) while the main thread renders; E: the main thread then draws with each
//   F  8 more built by the workers, each ALSO drawn once on the worker (pre-warm); G: the main thread then draws with each
#define main chain_main
#include "chain.c"
#undef main

typedef struct { double ms[8192]; int n; } Frames;
static double pct(double *v, int n, double p)
{
    for (int i = 1; i < n; i++) { double x = v[i]; int j = i - 1; while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; } v[j + 1] = x; }
    return v[(int)((n - 1) * p)];
}
static void report(const char *name, Frames *f, double wall)
{
    static double tmp[8192]; double sum = 0, mx = 0; int n = f->n; memcpy(tmp, f->ms, sizeof(double) * (size_t)n);
    for (int i = 0; i < n; i++) { sum += f->ms[i]; if (f->ms[i] > mx) mx = f->ms[i]; }
    int over = 0; for (int i = 0; i < n; i++) if (f->ms[i] > 16.7) over++;
    printf("  frames %-28s n=%4d mean %.2f p50 %.2f p99 %.2f max %.2f ms; frames > 16.7 ms: %d; wall %.0f ms\n", name, n, sum / n, pct(tmp, n, 0.5), pct(tmp, n, 0.99), mx, over, wall);
}

static struct {
    SDL_GPUDevice *d; SDL_GPUTexture *tex2d, *texf, *tex3d; SDL_GPUSampler *smp, *smpn; SDL_GPUBuffer *vb, *vbm;
    SDL_GPUGraphicsPipeline *draw_pipe;
} G;

// one mesh-vertex-layout draw (3 vertices, all 12 fragment samplers + 2 vertex samplers bound) into a small private target
static double draw_mesh(SDL_GPUGraphicsPipeline *p, int nfs)
{
    double t0 = spk_ms();
    SpkRT rt = spk_rt(G.d, 64, 64, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_D32_FLOAT);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(G.d);
    SDL_GPUColorTargetInfo ct = {0}; ct.texture = rt.col; ct.load_op = SDL_GPU_LOADOP_CLEAR; ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo dt = {0}; dt.texture = rt.dep; dt.clear_depth = 1; dt.load_op = SDL_GPU_LOADOP_CLEAR; dt.store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cb, &ct, 1, &dt);
    SDL_BindGPUGraphicsPipeline(rp, p);
    SDL_GPUBufferBinding bb = { G.vbm, 0 }; SDL_BindGPUVertexBuffers(rp, 0, &bb, 1);
    SDL_GPUTextureSamplerBinding vs[2] = { { G.texf, G.smpn }, { G.texf, G.smpn } };
    SDL_BindGPUVertexSamplers(rp, 0, vs, 2);
    SDL_GPUTextureSamplerBinding fs[16];
    for (int i = 0; i < nfs; i++) fs[i] = (SDL_GPUTextureSamplerBinding){ i == 11 ? G.tex3d : G.tex2d, G.smp };
    SDL_BindGPUFragmentSamplers(rp, 0, fs, (Uint32)nfs);
    static const char zero[4096];
    SDL_PushGPUVertexUniformData(cb, 0, zero, 4096);
    SDL_PushGPUFragmentUniformData(cb, 0, zero, 4096);
    SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
    SDL_EndGPURenderPass(rp);
    SDL_GPUFence *fe = SDL_SubmitGPUCommandBufferAndAcquireFence(cb); SDL_WaitForGPUFences(G.d, true, &fe, 1); SDL_ReleaseGPUFence(G.d, fe);
    SDL_ReleaseGPUTexture(G.d, rt.col); SDL_ReleaseGPUTexture(G.d, rt.dep);
    return spk_ms() - t0;
}

typedef struct {
    SDL_GPUShader *vs; char *msl[8]; SDL_ShaderCross_GraphicsShaderResourceInfo ri; int nfs, prewarm;
    int first, count; double t_shader[8], t_pipe[8], t_warm[8], t_total; SDL_GPUGraphicsPipeline *pipe[8];
} Job;

static int worker(void *arg)
{
    Job *j = arg;
    double t0 = spk_ms();
    for (int i = j->first; i < j->first + j->count; i++) {
        SDL_GPUShader *fs = spk_msl_shader(G.d, j->msl[i], 1, &j->ri, &j->t_shader[i]);
        if (!fs) continue;
        j->pipe[i] = make_pipeline(G.d, j->vs, fs, 1, &j->t_pipe[i]);
        if (j->prewarm) j->t_warm[i] = draw_mesh(j->pipe[i], j->nfs);
    }
    j->t_total = spk_ms() - t0;
    return 0;
}

static Frames F[6];
static Frames *fr;
static SpkRT RT;

static void frame(void)
{
    SDL_GPUDevice *d = G.d;
    double f0 = spk_ms();
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(d);
    SDL_GPUColorTargetInfo ct = {0}; ct.texture = RT.col; ct.clear_color = (SDL_FColor){ 0.1f, 0.1f, 0.2f, 1 }; ct.load_op = SDL_GPU_LOADOP_CLEAR; ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo dt = {0}; dt.texture = RT.dep; dt.clear_depth = 1; dt.load_op = SDL_GPU_LOADOP_CLEAR; dt.store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cb, &ct, 1, &dt);
    SDL_BindGPUGraphicsPipeline(rp, G.draw_pipe);
    SDL_GPUBufferBinding bb = { G.vb, 0 }; SDL_BindGPUVertexBuffers(rp, 0, &bb, 1);
    SDL_GPUTextureSamplerBinding sb = { G.tex2d, G.smpn }; SDL_BindGPUFragmentSamplers(rp, 0, &sb, 1);
    for (int q = 0; q < 400; q++) { float tint[4] = { 1, (float)q / 400, 1, 1 }; SDL_PushGPUFragmentUniformData(cb, 0, tint, 16); SDL_DrawGPUPrimitives(rp, 6, 1, 0, 0); }
    SDL_EndGPURenderPass(rp);
    SDL_GPUFence *fe = SDL_SubmitGPUCommandBufferAndAcquireFence(cb); SDL_WaitForGPUFences(d, true, &fe, 1); SDL_ReleaseGPUFence(d, fe);
    if (fr->n < 8191) fr->ms[fr->n++] = spk_ms() - f0;
}

static SDL_GPUTexture *mktex(SDL_GPUTextureType type, SDL_GPUTextureFormat fmt, int d3)
{
    SDL_GPUTextureCreateInfo tci = {0}; tci.type = type; tci.format = fmt; tci.width = 4; tci.height = 4;
    tci.layer_count_or_depth = (Uint32)d3; tci.num_levels = 1; tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    return SDL_CreateGPUTexture(G.d, &tci);
}

static SDL_GPUBuffer *mkvb(const void *data, Uint32 size)
{
    SDL_GPUBufferCreateInfo bci = { SDL_GPU_BUFFERUSAGE_VERTEX, size, 0 };
    SDL_GPUBuffer *b = SDL_CreateGPUBuffer(G.d, &bci);
    SDL_GPUTransferBufferCreateInfo tbi = { SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, size, 0 };
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(G.d, &tbi);
    void *m = SDL_MapGPUTransferBuffer(G.d, tb, false); memcpy(m, data, size); SDL_UnmapGPUTransferBuffer(G.d, tb);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(G.d); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
    SDL_GPUTransferBufferLocation src = { tb, 0 }; SDL_GPUBufferRegion dst = { b, 0, size }; SDL_UploadToGPUBuffer(cp, &src, &dst, false);
    SDL_EndGPUCopyPass(cp); SDL_SubmitGPUCommandBuffer(cb);
    SDL_ReleaseGPUTransferBuffer(G.d, tb);
    return b;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    const char *cache = argv[1];
    G.d = spk_device();
    SDL_GPUDevice *d = G.d;
    SDL_ShaderCross_Init();
    Stage tv = get_stage("trivial", kTrivVert, 0, 0, cache), tf = get_stage("trivial", kTrivFrag, 1, 0, cache);
    SDL_GPUShader *tvs = spk_msl_shader(d, tv.msl, 0, &tv.ri, NULL), *tfs = spk_msl_shader(d, tf.msl, 1, &tf.ri, NULL);
    G.draw_pipe = make_pipeline(d, tvs, tfs, 0, NULL);
    Stage mv = get_stage("tev02", NULL, 0, 1, cache);
    SDL_GPUShader *mvs = spk_msl_shader(d, mv.msl, 0, &mv.ri, NULL);
    const char *names[6] = { "tev00", "tev02", "tev03", "tev04", "tev05", "tev07" };
    const char *nonce = getenv("SPK_NONCE") ? getenv("SPK_NONCE") : "x";
    char *msl[3][8];
    SDL_ShaderCross_GraphicsShaderResourceInfo fri = {0};
    for (int set = 0; set < 3; set++)
        for (int i = 0; i < 8; i++) {
            Stage f = get_stage(names[i % 6], NULL, 1, 1, cache);
            char tag[64]; snprintf(tag, sizeof tag, "set %d variant %d nonce %s", set, i, nonce);
            msl[set][i] = perturb(f.msl, tag);
            fri = f.ri;
        }
    int nfs = (int)fri.num_samplers;
    RT = spk_rt(d, 1280, 720, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_D32_FLOAT);
    G.tex2d = mktex(SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1);
    G.texf = mktex(SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, 1);
    G.tex3d = mktex(SDL_GPU_TEXTURETYPE_3D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 4);
    SDL_GPUSamplerCreateInfo sci = {0}; sci.min_filter = sci.mag_filter = SDL_GPU_FILTER_LINEAR; sci.address_mode_u = sci.address_mode_v = sci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    G.smp = SDL_CreateGPUSampler(d, &sci);
    sci.min_filter = sci.mag_filter = SDL_GPU_FILTER_NEAREST; G.smpn = SDL_CreateGPUSampler(d, &sci);
    float quad[24] = { -0.1f, -0.1f, 0, 0,  0.1f, -0.1f, 1, 0,  0.1f, 0.1f, 1, 1,  -0.1f, -0.1f, 0, 0,  0.1f, 0.1f, 1, 1,  -0.1f, 0.1f, 0, 1 };
    G.vb = mkvb(quad, sizeof quad);
    static float mv3[3 * 14];   // three RmVertex (56 B): positions only, a_bone 0, the rest 0
    memset(mv3, 0, sizeof mv3);
    mv3[14] = 1; mv3[28 + 1] = 1;   // (0,0,0) (1,0,0) (0,1,0)
    G.vbm = mkvb(mv3, sizeof mv3);

    for (int i = 0; i < 30; i++) { fr = &F[0]; frame(); } F[0].n = 0;
    double w0 = spk_ms();
    fr = &F[0]; while (F[0].n < 300) frame();
    report("A baseline", &F[0], spk_ms() - w0);

    printf("  B: 8 on the main thread (one frame after each)\n");
    w0 = spk_ms();
    double tsum_s = 0, tsum_p = 0, tsum_u = 0;
    fr = &F[1];
    for (int i = 0; i < 8; i++) {
        double ts, tp;
        SDL_GPUShader *fs = spk_msl_shader(d, msl[0][i], 1, &fri, &ts);
        SDL_GPUGraphicsPipeline *p = make_pipeline(d, mvs, fs, 1, &tp);
        double tu = draw_mesh(p, nfs), tu2 = draw_mesh(p, nfs);
        tsum_s += ts; tsum_p += tp; tsum_u += tu;
        printf("    main #%d: SDL_CreateGPUShader %.1f ms, SDL_CreateGPUGraphicsPipeline %.2f ms, first draw+submit+wait %.2f ms (second %.2f)\n", i, ts, tp, tu, tu2);
        frame();
    }
    printf("  B wall %.0f ms: shader %.0f + pipeline %.1f + first-use %.1f; worst main frame during B %.1f ms\n", spk_ms() - w0, tsum_s, tsum_p, tsum_u,
           ({ double m = 0; for (int i = 0; i < F[1].n; i++) if (F[1].ms[i] > m) m = F[1].ms[i]; m; }));
    fr = &F[2]; while (F[2].n < 300) frame();
    report("C baseline", &F[2], 0);

    const int NW = getenv("SPK_WORKERS") ? atoi(getenv("SPK_WORKERS")) : 4;   // 1, 2, 4 or 8 worker threads
    const int per = 8 / NW;
    for (int mode = 0; mode < 2; mode++) {
        Job jobs[8]; memset(jobs, 0, sizeof jobs);
        for (int t = 0; t < NW; t++) {
            jobs[t].vs = mvs; jobs[t].ri = fri; jobs[t].nfs = nfs; jobs[t].prewarm = mode; jobs[t].first = t * per; jobs[t].count = per;
            for (int i = 0; i < 8; i++) jobs[t].msl[i] = msl[1 + mode][i];
        }
        SDL_Thread *th[8];
        fr = &F[3 + mode * 2];
        w0 = spk_ms();
        for (int t = 0; t < NW; t++) th[t] = SDL_CreateThread(worker, "pipe-worker", &jobs[t]);
        for (;;) {
            frame();
            int alive = 0; for (int t = 0; t < NW; t++) if (SDL_GetThreadState(th[t]) != SDL_THREAD_COMPLETE) alive = 1;
            if (!alive) break;
        }
        double wall = spk_ms() - w0;
        for (int t = 0; t < NW; t++) SDL_WaitThread(th[t], NULL);
        char nm[64]; snprintf(nm, sizeof nm, "%s %d threads", mode ? "F create+prewarm" : "D create", NW);
        printf("  %s: 8 pipelines\n", nm);
        report(nm, fr, wall);
        double sh = 0, pp = 0;
        for (int t = 0; t < NW; t++) for (int i = t * per; i < t * per + per; i++) { sh += jobs[t].t_shader[i]; pp += jobs[t].t_pipe[i]; }
        printf("    per-call averages on the workers: SDL_CreateGPUShader %.0f ms, SDL_CreateGPUGraphicsPipeline %.1f ms\n", sh / 8, pp / 8);
        fr = &F[4 + mode * 2]; double worst = 0, sum = 0;
        for (int i = 0; i < 8; i++) { double t = draw_mesh(jobs[i / per].pipe[i], nfs); sum += t; if (t > worst) worst = t; }
        printf("  %s: main thread's first draw with each of the 8: sum %.1f ms, worst %.1f ms\n", mode ? "G" : "E", sum, worst);
    }
    SDL_DestroyGPUDevice(d);
    return 0;
}
