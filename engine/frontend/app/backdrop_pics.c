// backdrop_pics.c — see backdrop_pics.h.
#include "backdrop_pics.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "theme.h"

#ifdef SM_GPU
#include "gfx.h"
#include "gfx_gpu.h"
#include "gfx_gpu2d.h"
#endif

// --- the pictures ------------------------------------------------------------------------------------------------------------

static bool has_suffix(const char *s, const char *suf)
{
    const size_t a = strlen(s), n = strlen(suf);
    return a >= n && !SDL_strcasecmp(s + a - n, suf);
}

static bool is_hit_marker(const char *name)
{
    char low[256];
    size_t i = 0;
    for (; name[i] && i + 1 < sizeof low; i++) low[i] = (char)SDL_tolower((unsigned char)name[i]);
    low[i] = 0;
    return strstr(low, "hit_marker") || strstr(low, "hitmarker") || strstr(low, "hit-marker");
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static bool pic_load(BdPics *b, const char *path, s32 cols, s32 rows, s32 frames, f32 fps)
{
    if (b->n >= BDP_MAX) return false;
    SDL_Surface *sf = SDL_LoadPNG(path);
    SDL_Surface *rgba = sf ? SDL_ConvertSurface(sf, SDL_PIXELFORMAT_RGBA32) : NULL;
    SDL_DestroySurface(sf);
    if (!rgba) return false;
    const int w = rgba->w, h = rgba->h;
    u8 *px = malloc((size_t)w * (size_t)h * 4);
    if (!px) {
        SDL_DestroySurface(rgba);
        return false;
    }
    for (int y = 0; y < h; y++) memcpy(px + (size_t)y * (size_t)w * 4, (const u8 *)rgba->pixels + (size_t)y * (size_t)rgba->pitch, (size_t)w * 4);
    SDL_DestroySurface(rgba);
    RmImage im = { (u32)w, (u32)h, px };
    BdPic *p = &b->pic[b->n];
    p->img = mesh_image_upload(&im, true, false);
    free(px);
    if (!p->img) return false;
    p->cols = cols < 1 ? 1 : cols, p->rows = rows < 1 ? 1 : rows, p->frames = frames < 1 ? 1 : frames, p->fps = fps;
    p->aspect = ((f32)w / (f32)p->cols) / ((f32)h / (f32)p->rows);
    b->n++;
    return true;
}

// The folder holding the pictures: the shipped samples', the night pack's (sm_path.h), then the user's content folder's.
static bool find_dir(const char *folder, char *out, size_t n)
{
    char base[1024], nbase[1024], ubase[1024];
    const char *roots[3] = { theme_sample_dir(base, sizeof base), theme_night_dir(nbase, sizeof nbase), theme_user_dir("", ubase, sizeof ubase) };
    for (int i = 0; i < 3; i++) {
        if (!roots[i] || !roots[i][0]) continue;
        snprintf(out, n, "%s/%s/media/img", roots[i], folder);
        SDL_PathInfo info;
        if (SDL_GetPathInfo(out, &info) && info.type == SDL_PATHTYPE_DIRECTORY) return true;
    }
    return false;
}

void bdp_load(BdPics *b, const char *folder, const char *tag, bool sheets)
{
    char dir[1100];
    if (!find_dir(folder, dir, sizeof dir)) {
        SDL_Log("%s backdrop: no data/themes/%s/media/img: the ground alone", tag, folder);
        return;
    }
    int cnt = 0;
    char **names = SDL_GlobDirectory(dir, "*.png", 0, &cnt);
    if (!names) return;
    qsort(names, (size_t)cnt, sizeof *names, cmp_str);
    for (int i = 0; i < cnt; i++) {
        const char *nm = names[i];
        if (is_hit_marker(nm) || has_suffix(nm, "frog_sheet.png")) continue;   // (the hit marker is a hit effect, not rain)
        char path[1300];
        snprintf(path, sizeof path, "%s/%s", dir, nm);
        pic_load(b, path, 1, 1, 1, 0.0F);
    }
    SDL_free(names);
    if (sheets) {
        char sheet[1300], meta[1300];
        snprintf(sheet, sizeof sheet, "%s/frog_sheet.png", dir);
        snprintf(meta, sizeof meta, "%s/frog_sheet.txt", dir);
        size_t len = 0;
        char *txt = SDL_LoadFile(meta, &len);
        if (txt) {
            int cols = 0, rows = 0, frames = 0;
            float fps = 0.0F;
            if (sscanf(txt, "%d %d %d %f", &cols, &rows, &frames, &fps) == 4 && cols > 0 && rows > 0 && frames > 0 && fps > 0.0F)
                pic_load(b, sheet, cols, rows, frames, fps);
            SDL_free(txt);
        }
    }
    if (!b->n) SDL_Log("%s backdrop: %s has no pictures: the ground alone", tag, dir);
}

void bdp_free(BdPics *p)
{
    for (s32 i = 0; i < p->n; i++) mesh_image_destroy(p->pic[i].img);
    p->n = 0;
}

// --- the schedule's helpers (pure) --------------------------------------------------------------------------------------------

u64 bdp_mix64(u64 z)
{
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
f32 bdp_unit(u64 h, u32 field) { return (f32)(bdp_mix64(h + field * 0x632BE59BD9B4E019ull) >> 40) / (f32)(1u << 24); }

// The Latin pattern's steps for m pictures: a, b, a + b and a - b all nonzero mod m (so neighbouring slots one cycle apart,
// and one slot's next drop, never repeat a picture).
void bdp_pattern(s32 m, s32 *a, s32 *bb)
{
    *a = 1, *bb = 1;
    if (m < 4) return;
    for (s32 x = 1; x < m; x++)
        for (s32 y = 1; y < m; y++)
            if ((x + y) % m && ((x - y) % m + m) % m && x % m) {
                *a = x, *bb = y;
                return;
            }
}

void bdp_shuffle(s32 *p, s32 n, u64 seed)
{
    for (s32 i = 0; i < n; i++) p[i] = i;
    for (s32 i = n - 1; i > 0; i--) {
        s32 j = (s32)(bdp_mix64(seed + (u64)i) % (u64)(i + 1)), s = p[i];
        p[i] = p[j], p[j] = s;
    }
}

void bdp_emit(Tri2dVert *v, const f32 x[4], const f32 y[4], f32 aspect, const f32 uv[4], const f32 mul[4])
{
    const f32 u[4] = { uv[0], uv[2], uv[2], uv[0] }, vv[4] = { uv[1], uv[1], uv[3], uv[3] };
    Tri2dVert c[4];
    for (int i = 0; i < 4; i++) c[i] = (Tri2dVert){ x[i] / aspect, y[i], u[i], vv[i], { mul[0], mul[1], mul[2], mul[3] }, { 0, 0, 0, 0 } };
    const int idx[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) v[i] = c[idx[i]];
}

void bdp_quad(Tri2dVert *v, f32 cx, f32 cy, f32 hw, f32 hh, f32 ang, f32 flip, f32 aspect, const f32 uv[4], const f32 mul[4])
{
    // corners in screen-height units (y up), turned
    const f32 cs = cosf(ang), sn = sinf(ang);
    const f32 ox[4] = { -hw * flip, hw * flip, hw * flip, -hw * flip }, oy[4] = { hh, hh, -hh, -hh };
    f32 x[4], y[4];
    for (int i = 0; i < 4; i++) x[i] = cx + ox[i] * cs - oy[i] * sn, y[i] = cy + ox[i] * sn + oy[i] * cs;
    bdp_emit(v, x, y, aspect, uv, mul);
}

void bdp_frame_uv(const BdPic *pc, f64 t, f32 phase, f32 uv[4])
{
    uv[0] = 0, uv[1] = 0, uv[2] = 1, uv[3] = 1;
    if (pc->frames <= 1) return;
    const s32 f = (s32)floor(t * (f64)pc->fps + (f64)phase * (f64)pc->frames) % pc->frames;
    const s32 cx = f % pc->cols, cy = f / pc->cols;
    uv[0] = (f32)cx / (f32)pc->cols, uv[2] = (f32)(cx + 1) / (f32)pc->cols;
    uv[1] = (f32)cy / (f32)pc->rows, uv[3] = (f32)(cy + 1) / (f32)pc->rows;
}

// --- the shader pass ---------------------------------------------------------------------------------------------------------

struct BdShader {
#ifdef SM_GPU
    GfxProgram *prog;
    GfxVertexLayout lay;
#else
    int none;
#endif
};

#ifdef SM_GPU
BdShader *bdp_shader_create(const char *glsl, const char *name)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || gfx_backend_is_gl()) return NULL;
    BdShader *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    if (!gpu2d_compile(dev, glsl, name, &s->prog)) {
        free(s);
        return NULL;
    }
    memset(&s->lay, 0, sizeof s->lay);
    gpu2d_warm(dev, s->prog, &s->lay, GFX_PRIM_TRIANGLE_STRIP, 1u << G2D_ALPHA);
    return s;
}

bool bdp_shader_ready(const BdShader *s) { return s && s->prog; }

void bdp_shader_draw_ex(BdShader *s, f64 t, f32 aspect, s32 w, s32 h, const f32 c[4], const f32 d[4])
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !s || !s->prog || gfx_backend_is_gl()) return;
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    SDL_GPUGraphicsPipeline *pl = rp ? gpu2d_pipeline(dev, s->prog, &s->lay, GFX_PRIM_TRIANGLE_STRIP, G2D_ALPHA) : NULL;
    if (!pl) return;
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 p[4] = { (f32)fmod(t, BDP_TIME_WRAP), aspect, (f32)w, (f32)h };
    gpu2d_set(&u, s->prog, GFX_STAGE_FRAGMENT, "u_p", p, sizeof p);
    if (c) gpu2d_set(&u, s->prog, GFX_STAGE_FRAGMENT, "u_c", c, 16);
    if (d) gpu2d_set(&u, s->prog, GFX_STAGE_FRAGMENT, "u_d", d, 16);
    SDL_BindGPUGraphicsPipeline(rp, pl);
    gpu2d_push(gfx_gpu_cmdbuf(dev), s->prog, &u);
    SDL_DrawGPUPrimitives(rp, 4, 1, 0, 0);
}

void bdp_shader_draw(BdShader *s, f64 t, f32 aspect, s32 w, s32 h) { bdp_shader_draw_ex(s, t, aspect, w, h, NULL, NULL); }

void bdp_shader_destroy(BdShader *s)
{
    if (!s) return;
    GfxDevice *dev = gfx_gpu_current();
    if (dev && s->prog) gfx_program_destroy(gfx_gpu_device(dev), s->prog);
    free(s);
}
#else
BdShader *bdp_shader_create(const char *glsl, const char *name) { (void)glsl, (void)name; return NULL; }
bool bdp_shader_ready(const BdShader *s) { (void)s; return false; }
void bdp_shader_draw_ex(BdShader *s, f64 t, f32 aspect, s32 w, s32 h, const f32 c[4], const f32 d[4]) { (void)s, (void)t, (void)aspect, (void)w, (void)h, (void)c, (void)d; }
void bdp_shader_draw(BdShader *s, f64 t, f32 aspect, s32 w, s32 h) { (void)s, (void)t, (void)aspect, (void)w, (void)h; }
void bdp_shader_destroy(BdShader *s) { (void)s; }
#endif
