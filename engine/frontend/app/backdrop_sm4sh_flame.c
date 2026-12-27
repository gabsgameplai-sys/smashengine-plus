// backdrop_sm4sh_flame.c — Smash 4's character-select flame: the animated orange field the game draws behind the
// fighter portraits, inside the grid (backdrop.h; research/ui_backdrops.md "Smash 4").
//
// What the game draws (Cemu draw log of the character select, 1.1.7): the grid lives in the Lumen (Flash-like) movie
// ui/lumen/chara/chara.lm. Its root places the sprite "face_bg_group" at (960, 370) of the 1920x1080 screen; inside
// it "face_bg" > "anim" > "face_bg" is a 240-frame loop baked frame by frame (every placement's matrix and colour per
// frame, nothing procedural): a solid orange rectangle (1920x460), four radial gradients in other tints, each clipped
// to a vertical strip by a mask (Flash clip depth; the game uses the stencil), and twice the hex pattern added on top
// (Lumen blend mode 8). Every graphic samples atlas 1 of the movie (img-00001.nut, 1024x2048 BC4: a coverage
// channel) and takes its colour from the colour transform alone (the game's pixel shader: rgb = mult + add,
// alpha = mult.a x texture). The game plays the loop at one frame per 60 Hz frame from the screen's start;
// "face_cover" (the dark cell borders, frame "num_048" of its "anim" for the 48-slot grid) is drawn over it.
//
// Here: the movie is read from the user's opened image (sm4sh_loader_fs) and replayed by the shared Lumen player
// (lumen.h: placements, moves, removals, clip depths, colour transforms, matrices) for those sprites only, the flame's
// loop and the cover's layout frame chosen here (child_frame). The masks are axis-aligned rectangles, so they become
// scissor rectangles; the caller's stencil (`mask`) is left to the caller. The atlas's coverage channel is cached with
// the movie through sm_cache (kind "backdrop"). The viewport is the game's 1920x1080 screen scaled to cover the
// rectangle (centred, cropped); x, y are GL viewport coordinates (bottom-left origin).
//
// Two backends. GL: the program below, the masks as scissors, the caller's stencil honoured. SDL_GPU: the same triangles through
// tri2d.h (its pixel is texture x mul + add: the atlas uploaded as white with the coverage in alpha, the add's alpha 0, gives the
// game's rgb = mul + add, alpha = mul.a x coverage), each triangle cut on the CPU to its run's mask rectangle and the caller's
// rectangle (the GL scissor's integer edges), drawn into the open pass's whole target (no viewport or scissor state to lose when
// the stream ring splits the pass). The caller's stencil `mask` is not honoured there (no caller passes one).
#include "backdrop.h"
#include "lumen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "gfx_gl.h"
#include "manifest.h"
#include "mesh.h"
#include "sm_assets.h"
#include "sm_be.h"
#include "sm_cache.h"
#include "tri2d.h"

#ifdef SM_GPU
#include "gfx_gpu.h"
#endif

#ifdef SM_HAVE_SM4SH
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_nud.h"
#endif

enum { LM_SCREEN_W = 1920, LM_SCREEN_H = 1080, LM_FLAME_ATLAS = 1, LM_FPS = 60 };
#define SM4SH_FLAME_CACHE_VERSION 1u

typedef struct FlameVert { f32 x, y, u, v, cmul[4], cadd[4]; } FlameVert;
typedef struct FlameRun { u32 first, count; u16 blend; f32 clip[4]; } FlameRun;   // clip: x0, y0, x1, y1 (screen px)

struct Backdrop {
    LmMovie lm;
    u8 *data;                  // the cache payload: the movie and the atlas's coverage channel
    s32 group_child_bg, group_child_cover, flame, cover_anim, cover_frame;
    f32 group_m[6];
    s64 frame;
    u32 atlas_w, atlas_h;
    GLuint prog, vao, vbo, tex;
    GLint u_tex;
    FlameVert *v;
    u32 nv, cap_v;
    FlameRun *runs;
    u32 nruns, cap_runs;
    // SDL_GPU (tri2d.h)
    MeshImage *img;            // the atlas: white, the coverage in alpha
    Tri2dVert *tv;
    u32 ntv, cap_tv;
};

#define GROW(arr, n, cap) do { if ((n) >= (cap)) { (cap) = (cap) ? (cap) * 2 : 64; (arr) = realloc((arr), (size_t)(cap) * sizeof *(arr)); } } while (0)

// ---- the movie (lumen.h): its graphics into runs of one blend and one mask rectangle ------------------------------

static void emit_graphic(void *user, const LmMovie *lm, const LmGraphic *gr, const f32 m[6], const f32 cm[4], const f32 ca[4], u16 blend,
                         const f32 clip[4])
{
    Backdrop *bd = user;
    if (gr->atlas != LM_FLAME_ATLAS) return;   // (every graphic of these sprites samples atlas 1)
    FlameRun *run = bd->nruns ? &bd->runs[bd->nruns - 1] : NULL;
    if (!run || run->blend != blend || memcmp(run->clip, clip, sizeof run->clip)) {
        GROW(bd->runs, bd->nruns, bd->cap_runs);
        run = &bd->runs[bd->nruns++];
        run->first = bd->nv, run->count = 0, run->blend = blend;
        memcpy(run->clip, clip, sizeof run->clip);
    }
    f32 t[4 * 96];
    u32 n = lm_graphic_tris(lm, gr, m, t, 96);
    for (u32 k = 0; k < n; k++) {
        GROW(bd->v, bd->nv, bd->cap_v);
        FlameVert *v = &bd->v[bd->nv++];
        v->x = t[4 * k], v->y = t[4 * k + 1], v->u = t[4 * k + 2], v->v = t[4 * k + 3];
        memcpy(v->cmul, cm, sizeof v->cmul);
        memcpy(v->cadd, ca, sizeof v->cadd);
        run->count++;
    }
}

// The children's frames: the flame loops on the clock, the cover shows the 48-slot layout, the rest stay on frame 0.
static u32 child_frame(void *user, const LmMovie *lm, s32 sprite, u32 deflt)
{
    (void)deflt;
    const Backdrop *bd = user;
    const LmSprite *cs = lm_sprite(lm, sprite);
    if (sprite == bd->flame && cs && cs->nframes) return (u32)(bd->frame % (s64)cs->nframes);
    if (sprite == bd->cover_anim && bd->cover_frame >= 0) return (u32)bd->cover_frame;
    return 0;
}

static const char *const kFlameGlsl =
    "#ifdef VERTEX\n"
    "layout(location = 0) in vec2 a_pos;\n"
    "layout(location = 1) in vec2 a_uv;\n"
    "layout(location = 2) in vec4 a_mul;\n"
    "layout(location = 3) in vec4 a_add;\n"
    "out vec2 v_uv;\n"
    "out vec4 v_mul;\n"
    "out vec4 v_add;\n"
    "void main() {\n"
    "    v_uv = a_uv; v_mul = a_mul; v_add = a_add;\n"
    "    gl_Position = vec4(a_pos.x / 960.0 - 1.0, 1.0 - a_pos.y / 540.0, 0.0, 1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "uniform sampler2D u_tex;\n"
    "in vec2 v_uv;\n"
    "in vec4 v_mul;\n"
    "in vec4 v_add;\n"
    "out vec4 o_col;\n"
    "void main() {\n"
    "    // the game's Lumen pixel shader for its one-channel atlas: the colour from the transform, the coverage as alpha\n"
    "    float cov = texture(u_tex, v_uv).r;\n"
    "    o_col = vec4(clamp(v_mul.rgb + v_add.rgb, 0.0, 1.0), clamp(v_mul.a * cov, 0.0, 1.0));\n"
    "}\n"
    "#endif\n";

static bool gl_setup(Backdrop *bd, const u8 *cov, char *err, size_t errlen)
{
    if (!gfx_gl_guard("backdrop sm4sh:css_flame")) { snprintf(err, errlen, "the GL backend is not active"); return false; }
    bd->prog = gfx_gl_program(kFlameGlsl, "backdrop sm4sh:css_flame");
    if (!bd->prog) { snprintf(err, errlen, "shader failed (logged)"); return false; }
    bd->u_tex = glGetUniformLocation(bd->prog, "u_tex");
    glGenVertexArrays(1, &bd->vao);
    glGenBuffers(1, &bd->vbo);
    glBindVertexArray(bd->vao);
    glBindBuffer(GL_ARRAY_BUFFER, bd->vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(FlameVert), (const void *)offsetof(FlameVert, x));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(FlameVert), (const void *)offsetof(FlameVert, u));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(FlameVert), (const void *)offsetof(FlameVert, cmul));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(FlameVert), (const void *)offsetof(FlameVert, cadd));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glGenTextures(1, &bd->tex);
    glBindTexture(GL_TEXTURE_2D, bd->tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, (GLsizei)bd->atlas_w, (GLsizei)bd->atlas_h, 0, GL_RED, GL_UNSIGNED_BYTE, cov);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

// The SDL_GPU half's texture: tri2d samples RGBA (white, the coverage as alpha).
static bool gpu_setup(Backdrop *bd, const u8 *cov, char *err, size_t errlen)
{
    const size_t n = (size_t)bd->atlas_w * bd->atlas_h;
    RmImage im = { (u16)bd->atlas_w, (u16)bd->atlas_h, malloc(n * 4) };
    if (!im.rgba) { snprintf(err, errlen, "out of memory"); return false; }
    for (size_t i = 0; i < n; i++) im.rgba[4 * i] = im.rgba[4 * i + 1] = im.rgba[4 * i + 2] = 255, im.rgba[4 * i + 3] = cov[i];
    bd->img = mesh_image_upload(&im, true, false);
    free(im.rgba);
    if (!bd->img) { snprintf(err, errlen, "atlas upload failed"); return false; }
    tri2d_warm();   // (the pipelines built now, not skipped at the first draws)
    return true;
}

// ---- the cache payload: u32 movie bytes, movie, u32 w, u32 h, coverage (w x h) ----------------------------------

#ifdef SM_HAVE_SM4SH
static bool build_payload(void *user, SmWriter *out, char *err, size_t errlen)
{
    Sm4shFs *fs = user;
    u32 nlm = 0, nnut = 0;
    u8 *lmb = sm4sh_fs_read(fs, "ui/lumen/chara/chara.lm", &nlm);
    u8 *nut = sm4sh_fs_read(fs, "ui/lumen/chara/img-00001.nut", &nnut);
    bool ok = false;
    Sm4shNut tex = { 0 };
    if (!lmb || !nut) snprintf(err, errlen, "ui/lumen/chara/chara.lm or img-00001.nut missing from the image");
    else if (sm4sh_nut_parse(nut, nnut, &tex, err, errlen) && tex.ntex) {
        u8 *rgba = sm4sh_nut_decode(&tex, 0);
        if (!rgba) snprintf(err, errlen, "img-00001.nut: format not decoded");
        else {
            u32 w = tex.tex[0].width, h = tex.tex[0].height;
            sm_put_u32(out, nlm);
            sm_put_bytes(out, lmb, nlm);
            sm_put_u32(out, w);
            sm_put_u32(out, h);
            u8 *cov = malloc((size_t)w * h);
            for (size_t i = 0; i < (size_t)w * h; i++) cov[i] = rgba[i * 4];   // (BC4: the one channel)
            sm_put_bytes(out, cov, (size_t)w * h);
            free(cov);
            free(rgba);
            ok = true;
        }
        sm4sh_nut_free(&tex);
    }
    free(lmb);
    free(nut);
    return ok;
}
#endif

static void flame_destroy(Backdrop *bd)
{
    if (!bd) return;
    if (bd->vbo) glDeleteBuffers(1, &bd->vbo);
    if (bd->vao) glDeleteVertexArrays(1, &bd->vao);
    if (bd->tex) glDeleteTextures(1, &bd->tex);
    if (bd->prog) glDeleteProgram(bd->prog);
    mesh_image_destroy(bd->img);
    free(bd->tv);
    lm_free(&bd->lm);
    free(bd->data);
    free(bd->v);
    free(bd->runs);
    free(bd);
}

static Backdrop *flame_create(char *err, size_t errlen)
{
#ifndef SM_HAVE_SM4SH
    snprintf(err, errlen, "built without Smash 4");
    return NULL;
#else
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) { snprintf(err, errlen, "Smash 4's image is not open"); return NULL; }
    Backdrop *bd = calloc(1, sizeof *bd);
    SmCacheKey key = { "sm4sh", "backdrop", "css_flame", sm4sh_source(), SM4SH_FLAME_CACHE_VERSION };
    size_t len = 0;
    if (!sm_cache_get_or_build(&key, build_payload, fs, &bd->data, &len, NULL, err, errlen)) { free(bd); return NULL; }
    SmReader r = { bd->data, len, 0, false };
    u32 nlm = sm_get_u32(&r);
    const u8 *lmb = bd->data + r.pos;
    r.pos += nlm;
    bd->atlas_w = sm_get_u32(&r), bd->atlas_h = sm_get_u32(&r);
    const u8 *cov = bd->data + r.pos;
    if (r.bad || r.pos + (size_t)bd->atlas_w * bd->atlas_h > len) { snprintf(err, errlen, "bad cache payload"); flame_destroy(bd); return NULL; }
    if (!lm_load_lmb(&bd->lm, lmb, nlm, err, errlen)) { flame_destroy(bd); return NULL; }
    // the root sprite (the movie's last) > "face_bg_group" > "face_bg" > "anim" > "face_bg": the loop
    const LmMovie *lm = &bd->lm;
    s32 group = lm_child(lm, lm->root, 0, "face_bg_group", bd->group_m);
    bd->group_child_bg = lm_child(lm, group, 0, "face_bg", NULL);
    s32 anim = lm_child(lm, bd->group_child_bg, 0, "anim", NULL);
    bd->flame = lm_child(lm, anim, 0, "face_bg", NULL);
    bd->group_child_cover = lm_child(lm, group, 0, "face_cover", NULL);
    bd->cover_anim = lm_child(lm, bd->group_child_cover, 0, "anim", NULL);
    bd->cover_frame = lm_label(lm, bd->cover_anim, "num_048");
    if (group < 0 || bd->flame < 0) { snprintf(err, errlen, "chara.lm: face_bg_group / face_bg not found"); flame_destroy(bd); return NULL; }
    if (!(gfx_backend_is_gl() ? gl_setup(bd, cov, err, errlen) : gpu_setup(bd, cov, err, errlen))) { flame_destroy(bd); return NULL; }
    return bd;
#endif
}

static void flame_step(Backdrop *bd, f64 t)
{
    if (!bd) return;
    bd->frame = t > 0.0 ? (s64)floor(t * LM_FPS + 1e-6) : 0;
}

// One polygon edge's cut (Sutherland-Hodgman): the vertices of `in` on the kept side of axis `ax` (0 x, 1 y) at `lim` (keep >= lim
// when `ge`), the crossings interpolated (position and texture coordinate). Vertices are (x, y, u, v).
static u32 clip_edge(const f32 (*in)[4], u32 n, f32 (*out)[4], int ax, f32 lim, bool ge)
{
    u32 m = 0;
    for (u32 i = 0; i < n; i++) {
        const f32 *a = in[i], *b = in[(i + 1) % n];
        const f32 da = ge ? a[ax] - lim : lim - a[ax], db = ge ? b[ax] - lim : lim - b[ax];
        if (da >= 0.0F) memcpy(out[m++], a, 4 * sizeof(f32));
        if ((da >= 0.0F) != (db >= 0.0F)) {
            const f32 t = da / (da - db);
            for (int k = 0; k < 4; k++) out[m][k] = a[k] + (b[k] - a[k]) * t;
            m++;
        }
    }
    return m;
}

static void gpu_flush(Backdrop *bd, u16 blend)
{
    if (bd->ntv) tri2d_draw(bd->img, bd->tv, bd->ntv, blend == 8 ? TRI2D_ADD : TRI2D_ALPHA);
    bd->ntv = 0;
}

// The SDL_GPU half (see the top): the runs' triangles cut to their scissors, in the clip space of the pass's whole target.
static void gpu_draw(Backdrop *bd, s32 x, s32 y, s32 w, s32 h, f32 s, f32 vx, f32 vy, f32 vh)
{
#ifdef SM_GPU
    GfxDevice *dev = gfx_gpu_current();
    GfxTarget *tg = NULL;
    u32 tw = 0, th = 0;
    if (!dev || !gfx_gpu_pass_active_target(dev, &tg)) return;
    gfx_target_size(tg, &tw, &th);
    if (!tw || !th) return;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport_reset(tw, th);   // (the state a pass the stream ring splits off starts with)
    const f32 kx = 2.0F / (f32)tw, ky = 2.0F / (f32)th;
    u16 cur = 0;
    for (u32 i = 0; i < bd->nruns; i++) {
        const FlameRun *r = &bd->runs[i];
        // the scissor the GL half sets: the caller's rectangle, cut by the run's mask, on whole pixels
        f32 x0 = fmaxf((f32)x, vx + r->clip[0] * s), x1 = fminf((f32)(x + w), vx + r->clip[2] * s);
        f32 y0 = fmaxf((f32)y, vy + vh - r->clip[3] * s), y1 = fminf((f32)(y + h), vy + vh - r->clip[1] * s);
        if (x1 <= x0 || y1 <= y0) continue;
        x0 = (f32)lroundf(x0), x1 = (f32)lroundf(x1), y0 = (f32)lroundf(y0), y1 = (f32)lroundf(y1);
        if (x1 <= x0 || y1 <= y0) continue;
        if (r->blend != cur) gpu_flush(bd, cur), cur = r->blend;
        for (u32 k = 0; k + 2 < r->count; k += 3) {
            const FlameVert *fv = &bd->v[r->first + k];
            f32 pa[9][4], pb[9][4];
            for (int j = 0; j < 3; j++) pa[j][0] = vx + fv[j].x * s, pa[j][1] = vy + vh - fv[j].y * s, pa[j][2] = fv[j].u, pa[j][3] = fv[j].v;
            u32 n = clip_edge((const f32(*)[4])pa, 3, pb, 0, x0, true);
            n = clip_edge((const f32(*)[4])pb, n, pa, 0, x1, false);
            n = clip_edge((const f32(*)[4])pa, n, pb, 1, y0, true);
            n = clip_edge((const f32(*)[4])pb, n, pa, 1, y1, false);
            for (u32 j = 1; j + 1 < n; j++) {
                const u32 tri[3] = { 0, j, j + 1 };
                for (int q = 0; q < 3; q++) {
                    GROW(bd->tv, bd->ntv, bd->cap_tv);
                    Tri2dVert *o = &bd->tv[bd->ntv++];
                    const f32 *p = pa[tri[q]];
                    o->x = p[0] * kx - 1.0F, o->y = p[1] * ky - 1.0F, o->u = p[2], o->v = p[3];
                    memcpy(o->mul, fv[0].cmul, sizeof o->mul);
                    memcpy(o->add, fv[0].cadd, sizeof o->add);
                    o->add[3] = 0.0F;   // (the game's alpha is mul.a x coverage alone)
                }
            }
        }
    }
    gpu_flush(bd, cur);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
#else
    (void)bd, (void)x, (void)y, (void)w, (void)h, (void)s, (void)vx, (void)vy, (void)vh;
#endif
}

static void flame_draw(Backdrop *bd, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    if (!bd || !(bd->prog || bd->img) || w <= 0 || h <= 0) return;
    bd->nv = bd->nruns = 0;
    const LmDrawCb cb = { bd, child_frame, emit_graphic, NULL };
    // the group's children: face_bg (the flame), then face_cover (the cell borders) when the backdrop masks itself
    lm_draw(&bd->lm, bd->group_child_bg, 0, bd->group_m, NULL, NULL, 0, NULL, -1, &cb);
    // (of face_cover the game draws only its "anim", the borders: its full-size dark rectangle stays hidden)
    if (own_mask && bd->group_child_cover >= 0 && bd->cover_anim >= 0)
        lm_draw(&bd->lm, bd->group_child_cover, 0, bd->group_m, NULL, NULL, 0, NULL, bd->cover_anim, &cb);
    if (!bd->nv) return;

    // the game's 1920x1080 screen, scaled to cover the rectangle
    f32 s = fmaxf((f32)w / LM_SCREEN_W, (f32)h / LM_SCREEN_H);
    f32 vw = LM_SCREEN_W * s, vh = LM_SCREEN_H * s, vx = (f32)x + ((f32)w - vw) * 0.5F, vy = (f32)y + ((f32)h - vh) * 0.5F;
    if (!bd->prog) {
        gpu_draw(bd, x, y, w, h, s, vx, vy, vh);
        return;
    }
    GLint old_vp[4];
    glGetIntegerv(GL_VIEWPORT, old_vp);
    glViewport((GLint)lroundf(vx), (GLint)lroundf(vy), (GLsizei)lroundf(vw), (GLsizei)lroundf(vh));
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glEnable(GL_SCISSOR_TEST);
    if (mask) {
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_EQUAL, mask, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    } else glDisable(GL_STENCIL_TEST);
    glUseProgram(bd->prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, bd->tex);
    glUniform1i(bd->u_tex, 0);
    glBindVertexArray(bd->vao);
    glBindBuffer(GL_ARRAY_BUFFER, bd->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)bd->nv * (GLsizeiptr)sizeof(FlameVert), bd->v, GL_STREAM_DRAW);
    for (u32 i = 0; i < bd->nruns; i++) {
        const FlameRun *r = &bd->runs[i];
        // the scissor: the caller's rectangle, cut by the run's mask (screen px, y down -> GL pixels, y up)
        f32 x0 = fmaxf((f32)x, vx + r->clip[0] * s), x1 = fminf((f32)(x + w), vx + r->clip[2] * s);
        f32 y0 = fmaxf((f32)y, vy + vh - r->clip[3] * s), y1 = fminf((f32)(y + h), vy + vh - r->clip[1] * s);
        if (x1 <= x0 || y1 <= y0) continue;
        GLint sx0 = (GLint)lroundf(x0), sy0 = (GLint)lroundf(y0);
        glScissor(sx0, sy0, (GLsizei)(lroundf(x1) - sx0), (GLsizei)(lroundf(y1) - sy0));
        if (r->blend == 8) glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);   // Lumen "add"
        else glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glDrawArrays(GL_TRIANGLES, (GLint)r->first, (GLsizei)r->count);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    glDisable(GL_SCISSOR_TEST);
    if (mask) glDisable(GL_STENCIL_TEST);
    glViewport(old_vp[0], old_vp[1], old_vp[2], old_vp[3]);
}

const BackdropDesc backdrop_sm4sh_flame = {
    .id = "sm4sh:css_flame",
    .game = MGAME_SM4SH,
    .title = "Smash 4 character select flame",
    .create = flame_create,
    .step = flame_step,
    .draw = flame_draw,
    .destroy = flame_destroy,
};
