// imgarray_gl.c — see imgarray.h. GL 3.3 / GLES 3.0 (texture arrays), S3TC when the GL has it.
#include <stdlib.h>
#include <string.h>

#include "bctex.h"
#include "gfx_gl.h"
#include "imgarray.h"

#define GL_COMPRESSED_RGBA_S3TC_DXT5 0x83F3   // EXT_texture_compression_s3tc
#define MAX_MIPS 8

struct ImgArray {
    GLuint tex;
    u32 w, h, layers, levels;
    bool bc3;
    size_t bytes;
};

static struct {
    bool tried, ok, s3tc;
    GLuint prog, vao, vbo;
    GLint u_tex, u_layers, u_fx, u_tint, u_glow, u_back;
} s_ia;

#include "imgarray_glsl.h"

// The gpu backend (imgarray_gpu.c) has its own array type behind the same opaque ImgArray: every entry point dispatches first.
#ifdef SM_GPU
#define GPU_BACKEND() (!gfx_backend_is_gl())
#else
#define GPU_BACKEND() 0
#define imgarray_gpu_create(...) NULL
#define imgarray_gpu_destroy(...) ((void)0)
#define imgarray_gpu_set_layer(...) ((void)0)
#define imgarray_gpu_bytes(...) 0
#define imgarray_gpu_compressed(...) false
#define imgarray_gpu_draw(...) ((void)0)
#endif
static ImgArray *gl_create(u32 w, u32 h, u32 layers);
static void gl_destroy(ImgArray *a);
static void gl_set_layer(ImgArray *a, u32 layer, const u8 *rgba);
static void gl_draw(const ImgArray *a, const ImgArrayDraw *d);

static bool has_s3tc(void)
{
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; i++) {
        const char *e = (const char *)glGetStringi(GL_EXTENSIONS, (GLuint)i);
        if (e && (!strcmp(e, "GL_EXT_texture_compression_s3tc") || !strcmp(e, "GL_WEBGL_compressed_texture_s3tc") ||
                  !strcmp(e, "WEBGL_compressed_texture_s3tc")))
            return true;
    }
    return false;
}

static bool init(void)
{
    if (!gfx_gl_guard("imgarray")) return false;
    if (s_ia.tried) return s_ia.ok;
    s_ia.tried = true;
    s_ia.prog = gfx_gl_program(kImgArrayGLSL, "imgarray");
    if (!s_ia.prog) return false;
    s_ia.u_tex = glGetUniformLocation(s_ia.prog, "u_tex");
    s_ia.u_layers = glGetUniformLocation(s_ia.prog, "u_layers");
    s_ia.u_fx = glGetUniformLocation(s_ia.prog, "u_fx");
    s_ia.u_tint = glGetUniformLocation(s_ia.prog, "u_tint");
    s_ia.u_glow = glGetUniformLocation(s_ia.prog, "u_glow");
    s_ia.u_back = glGetUniformLocation(s_ia.prog, "u_back");
    glGenVertexArrays(1, &s_ia.vao);
    glGenBuffers(1, &s_ia.vbo);
    glBindVertexArray(s_ia.vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_ia.vbo);
    glBufferData(GL_ARRAY_BUFFER, 6 * 4 * sizeof(f32), NULL, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(f32), (const void *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(f32), (const void *)(2 * sizeof(f32)));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    s_ia.s3tc = has_s3tc() && !getenv("SM_NO_S3TC");
    s_ia.ok = true;
    return true;
}

static u32 level_dim(u32 d, u32 l)
{
    d >>= l;
    return d ? d : 1;
}

ImgArray *imgarray_create(u32 w, u32 h, u32 layers)
{
    if (GPU_BACKEND()) return imgarray_gpu_create(w, h, layers);
    return gl_create(w, h, layers);
}

static ImgArray *gl_create(u32 w, u32 h, u32 layers)
{
    if (!w || !h || !layers || !init()) return NULL;
    ImgArray *a = calloc(1, sizeof *a);
    a->w = w, a->h = h, a->layers = layers, a->bc3 = s_ia.s3tc;
    // levels down to 4 px on the short side (the layers are never drawn smaller than that)
    a->levels = 1;
    while (a->levels < MAX_MIPS && level_dim(w, a->levels) >= 4 && level_dim(h, a->levels) >= 4) a->levels++;
    glGenTextures(1, &a->tex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, a->tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (u32 l = 0; l < a->levels; l++) {
        u32 lw = level_dim(w, l), lh = level_dim(h, l);
        if (a->bc3) {
            size_t n = bc_size(BC_FMT_BC3, lw, lh) * layers;
            u8 *zero = calloc(1, n);   // transparent black blocks
            glCompressedTexImage3D(GL_TEXTURE_2D_ARRAY, (GLint)l, GL_COMPRESSED_RGBA_S3TC_DXT5, (GLsizei)lw, (GLsizei)lh, (GLsizei)layers, 0,
                                   (GLsizei)n, zero);
            free(zero);
            a->bytes += n;
        } else {
            glTexImage3D(GL_TEXTURE_2D_ARRAY, (GLint)l, GL_RGBA8, (GLsizei)lw, (GLsizei)lh, (GLsizei)layers, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            a->bytes += (size_t)lw * lh * 4 * layers;
        }
    }
    if (a->bc3 && glGetError() != GL_NO_ERROR) {
        // the extension is listed but the array format isn't taken: RGBA8 from here on
        glDeleteTextures(1, &a->tex);
        free(a);
        s_ia.s3tc = false;
        return gl_create(w, h, layers);
    }
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, (GLint)a->levels - 1);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    return a;
}

void imgarray_destroy(ImgArray *a)
{
    if (GPU_BACKEND()) return imgarray_gpu_destroy(a);
    gl_destroy(a);
}

static void gl_destroy(ImgArray *a)
{
    if (!a) return;
    glDeleteTextures(1, &a->tex);
    free(a);
}

size_t imgarray_bytes(const ImgArray *a) { return GPU_BACKEND() ? imgarray_gpu_bytes(a) : a ? a->bytes : 0; }
u32 imgarray_gl(const ImgArray *a) { return a && !GPU_BACKEND() ? a->tex : 0; }
bool imgarray_compressed(const ImgArray *a) { return GPU_BACKEND() ? imgarray_gpu_compressed(a) : a && a->bc3; }

void imgarray_set_layer(ImgArray *a, u32 layer, const u8 *rgba)
{
    if (GPU_BACKEND()) return imgarray_gpu_set_layer(a, layer, rgba);
    gl_set_layer(a, layer, rgba);
}

static void gl_set_layer(ImgArray *a, u32 layer, const u8 *rgba)
{
    if (!a || layer >= a->layers || !rgba) return;
    glBindTexture(GL_TEXTURE_2D_ARRAY, a->tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    u8 *cur = malloc((size_t)a->w * a->h * 4), *next = malloc((size_t)a->w * a->h * 4);
    u8 *blk = a->bc3 ? malloc(bc_size(BC_FMT_BC3, a->w, a->h)) : NULL;
    memcpy(cur, rgba, (size_t)a->w * a->h * 4);
    for (u32 l = 0; l < a->levels; l++) {
        u32 lw = level_dim(a->w, l), lh = level_dim(a->h, l);
        if (a->bc3) {
            bc3_encode(cur, lw, lh, blk);
            glCompressedTexSubImage3D(GL_TEXTURE_2D_ARRAY, (GLint)l, 0, 0, (GLint)layer, (GLsizei)lw, (GLsizei)lh, 1, GL_COMPRESSED_RGBA_S3TC_DXT5,
                                      (GLsizei)bc_size(BC_FMT_BC3, lw, lh), blk);
        } else {
            glTexSubImage3D(GL_TEXTURE_2D_ARRAY, (GLint)l, 0, 0, (GLint)layer, (GLsizei)lw, (GLsizei)lh, 1, GL_RGBA, GL_UNSIGNED_BYTE, cur);
        }
        if (l + 1 == a->levels) break;
        // the next level: a 2x2 box (premultiplied), an odd last row or column folded in
        u32 nw = level_dim(a->w, l + 1), nh = level_dim(a->h, l + 1);
        for (u32 y = 0; y < nh; y++)
            for (u32 x = 0; x < nw; x++)
                for (int c = 0; c < 4; c++) {
                    u32 x0 = 2 * x, y0 = 2 * y, x1 = x0 + 1 < lw ? x0 + 1 : x0, y1 = y0 + 1 < lh ? y0 + 1 : y0;
                    u32 s = cur[((size_t)y0 * lw + x0) * 4 + c] + cur[((size_t)y0 * lw + x1) * 4 + c] + cur[((size_t)y1 * lw + x0) * 4 + c] +
                            cur[((size_t)y1 * lw + x1) * 4 + c];
                    next[((size_t)y * nw + x) * 4 + c] = (u8)((s + 2) / 4);
                }
        u8 *t = cur;
        cur = next, next = t;
    }
    free(cur);
    free(next);
    free(blk);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
}

void imgarray_draw(const ImgArray *a, const ImgArrayDraw *d)
{
    if (GPU_BACKEND()) return imgarray_gpu_draw(a, d);
    gl_draw(a, d);
}

static void gl_draw(const ImgArray *a, const ImgArrayDraw *d)
{
    if (!a || !s_ia.ok) return;
    const f32 *cl = d->clip, *uv = d->uv;
    const f32 v[24] = {
        cl[0], cl[1], uv[0], uv[1], cl[2], cl[1], uv[2], uv[1], cl[2], cl[3], uv[2], uv[3],
        cl[0], cl[1], uv[0], uv[1], cl[2], cl[3], uv[2], uv[3], cl[0], cl[3], uv[0], uv[3],
    };
    glBindBuffer(GL_ARRAY_BUFFER, s_ia.vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof v, NULL, GL_DYNAMIC_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof v, v);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    gfx_gl_overlay_state();
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);   // premultiplied
    glUseProgram(s_ia.prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, a->tex);
    glUniform1i(s_ia.u_tex, 0);
    const f32 layers[4] = { d->layer_a, d->layer_b, d->mix, d->hue }, fx[4] = { d->desat, d->glow_radius, 0.0F, 0.0F };
    // straight tint and backdrop to premultiplied
    const f32 tint[4] = { d->tint[0] * d->tint[3], d->tint[1] * d->tint[3], d->tint[2] * d->tint[3], d->tint[3] };
    const f32 back[4] = { d->backdrop[0] * d->backdrop[3], d->backdrop[1] * d->backdrop[3], d->backdrop[2] * d->backdrop[3], d->backdrop[3] };
    glUniform4fv(s_ia.u_layers, 1, layers);
    glUniform4fv(s_ia.u_fx, 1, fx);
    glUniform4fv(s_ia.u_tint, 1, tint);
    glUniform4fv(s_ia.u_glow, 1, d->glow);
    glUniform4fv(s_ia.u_back, 1, back);
    glBindVertexArray(s_ia.vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glUseProgram(0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
}
