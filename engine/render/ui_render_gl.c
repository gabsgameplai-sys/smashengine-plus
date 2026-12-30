// ui_render_gl.c — draw-list rasterizer, GL 3.3 / GLES 3.0 half (slosh src/ui_render_gl.c).
// Deliberately ddraw_gl.c with GL_TRIANGLES and a scale+offset uniform instead of a camera.
#include "gfx_gl.h"
#include "ui_render.h"

#define UI_GL_VERTS 131072

static struct { GLuint prog, vao, vbo; GLint u_xform; } s_gl;


bool ui_render_gl_init(void)
{
    if (!gfx_gl_guard("ui_render")) return false;
    s_gl.prog = gfx_gl_program(ui_render_glsl, "ui_render");
    if (!s_gl.prog) return false;
    s_gl.u_xform = glGetUniformLocation(s_gl.prog, "u_xform");
    glGenVertexArrays(1, &s_gl.vao);
    glGenBuffers(1, &s_gl.vbo);
    glBindVertexArray(s_gl.vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_gl.vbo);
    glBufferData(GL_ARRAY_BUFFER, UI_GL_VERTS * (GLsizeiptr)sizeof(UiVert), NULL, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(UiVert), (const void *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(UiVert), (const void *)8);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

void ui_render_gl_shutdown(void)
{
    if (s_gl.vbo) glDeleteBuffers(1, &s_gl.vbo);
    if (s_gl.vao) glDeleteVertexArrays(1, &s_gl.vao);
    if (s_gl.prog) glDeleteProgram(s_gl.prog);
    s_gl.vbo = s_gl.vao = s_gl.prog = 0;
}

void ui_render_gl_draw(const UiVert *v, s32 count, const f32 xform[4])
{
    if (!s_gl.prog) return;   // (init failed or the gpu backend is selected)
    if (count > UI_GL_VERTS) count = UI_GL_VERTS;
    glBindBuffer(GL_ARRAY_BUFFER, s_gl.vbo);
    // (a fresh store of this draw's size: orphaning the whole UI_GL_VERTS buffer each call made the driver find 1.5 MB a draw, and the
    // select screen draws a few hundred times a frame)
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)count * (GLsizeiptr)sizeof(UiVert), v, GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    gfx_gl_overlay_state();
    glUseProgram(s_gl.prog);
    glUniform4fv(s_gl.u_xform, 1, xform);
    glBindVertexArray(s_gl.vao);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)count);
    glBindVertexArray(0);
    glUseProgram(0);
}
