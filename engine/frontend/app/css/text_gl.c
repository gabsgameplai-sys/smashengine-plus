// text_gl.c — text.c's GL half: the atlas texture (R8), the quad program and the draw of a flush, as text.c drew them itself
// before the SDL_GPU port (text_gpu.c is the other half; the glyph packing, the quad batch and the mode sort stay in text.c).
#include <stdlib.h>

#include "css_int.h"
#include "gfx_gl.h"
#include "text_int.h"

static struct {
    GLuint tex, prog, vao, vbo;
    GLuint dst_tex, dst_fbo;         // a copy of the target for the modes that read it (overlay, soft light, difference)
    s32 dst_w, dst_h;
} G;

void tx_gl_atlas_clear(void)
{
    u8 *z = calloc(TX_ATLAS, TX_ATLAS);
    glBindTexture(GL_TEXTURE_2D, G.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, TX_ATLAS, TX_ATLAS, 0, GL_RED, GL_UNSIGNED_BYTE, z);
    glBindTexture(GL_TEXTURE_2D, 0);
    free(z);
}

bool tx_gl_init(void)
{
    if (!gfx_gl_guard("text")) return false;
    glGenTextures(1, &G.tex);
    glBindTexture(GL_TEXTURE_2D, G.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    G.prog = gfx_gl_program(tx_glsl, "css text");
    glGenVertexArrays(1, &G.vao);
    glGenBuffers(1, &G.vbo);
    glBindVertexArray(G.vao);
    glBindBuffer(GL_ARRAY_BUFFER, G.vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(TVert), (void *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(TVert), (void *)(2 * sizeof(f32)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(TVert), (void *)(4 * sizeof(f32)));
    glBindVertexArray(0);
    return G.prog != 0;
}

void tx_gl_atlas_write(s32 x, s32 y, s32 w, s32 h, const u8 *px)
{
    glBindTexture(GL_TEXTURE_2D, G.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RED, GL_UNSIGNED_BYTE, px);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
}

// A copy of the bound target (for the modes that read what is under the text), at its size.
static void copy_dst(s32 W, s32 H)
{
    GLint draw, read;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    if (W != G.dst_w || H != G.dst_h || !G.dst_tex) {
        if (!G.dst_tex) glGenTextures(1, &G.dst_tex), glGenFramebuffers(1, &G.dst_fbo);
        glBindTexture(GL_TEXTURE_2D, G.dst_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, G.dst_fbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, G.dst_tex, 0);
        G.dst_w = W, G.dst_h = H;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)draw);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, G.dst_fbo);
    glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read);
}

void tx_gl_draw(const TVert *src, s32 nq, const s32 count[], f32 W, f32 H)
{
    static GLuint lp;   // (the uniforms' locations, looked up once a program: this runs at every flush of the select screen's text)
    static GLint l_xf, l_tex, l_dst, l_mode;
    if (lp != G.prog) {
        lp = G.prog;
        l_xf = glGetUniformLocation(G.prog, "u_xf"), l_tex = glGetUniformLocation(G.prog, "u_tex");
        l_dst = glGetUniformLocation(G.prog, "u_dst"), l_mode = glGetUniformLocation(G.prog, "u_mode");
    }
    glUseProgram(G.prog);
    glUniform4f(l_xf, 2.0F / W, -2.0F / H, -1.0F, 1.0F);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, G.tex);
    glUniform1i(l_tex, 0);
    glUniform1i(l_dst, 1);
    glUniform1i(l_mode, CSS_LOOK_BLEND_NORMAL);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(G.vao);
    glBindBuffer(GL_ARRAY_BUFFER, G.vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)nq * 6 * sizeof(TVert)), src, GL_STREAM_DRAW);
    for (s32 m = 0, first = 0; m < CSS_LOOK_BLEND_COUNT; first += count[m], m++) {
        if (!count[m]) continue;
        if (m >= CSS_LOOK_BLEND_OVERLAY) {   // what is under the text so far, for the shader to read
            copy_dst((s32)W, (s32)H);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, G.dst_tex);
            glActiveTexture(GL_TEXTURE0);
        }
        if (m != CSS_LOOK_BLEND_NORMAL) glUniform1i(l_mode, m);
        switch (m) {
        case CSS_LOOK_BLEND_NORMAL: break;
        case CSS_LOOK_BLEND_ADD: glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
        case CSS_LOOK_BLEND_MULTIPLY: glBlendFuncSeparate(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
        case CSS_LOOK_BLEND_SCREEN: glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
        default: glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
        }
        glDrawArrays(GL_TRIANGLES, first * 6, count[m] * 6);
    }
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
}
