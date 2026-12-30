// ddraw_gl.c — debug draw, GL 3.3 / GLES 3.0 half (slosh src/ddraw_gl.c).
//
// One program, two attributes, no texture, no depth. The VAO records the vertex format once;
// the buffer (the larger of the two batches' size) is orphaned and refilled per draw (GL_DYNAMIC_DRAW + a full-size glBufferData(NULL)
// tells the driver the old contents are dead instead of stalling on the previous frame).
#include "ddraw.h"
#include "gfx_gl.h"

static struct { GLuint prog, vao, vbo; GLint u_vp; } s_gl;


bool ddraw_gl_init(void)
{
    if (!gfx_gl_guard("ddraw")) return false;
    s_gl.prog = gfx_gl_program(ddraw_glsl, "ddraw");
    if (!s_gl.prog) return false;
    s_gl.u_vp = glGetUniformLocation(s_gl.prog, "u_vp");
    glGenVertexArrays(1, &s_gl.vao);
    glGenBuffers(1, &s_gl.vbo);
    glBindVertexArray(s_gl.vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_gl.vbo);
    glBufferData(GL_ARRAY_BUFFER, DDRAW_MAX_TRI_VERTS * (GLsizeiptr)sizeof(DDrawVert), NULL, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(DDrawVert), (const void *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(DDrawVert), (const void *)8);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

void ddraw_gl_shutdown(void)
{
    if (s_gl.vbo) glDeleteBuffers(1, &s_gl.vbo);
    if (s_gl.vao) glDeleteVertexArrays(1, &s_gl.vao);
    if (s_gl.prog) glDeleteProgram(s_gl.prog);
    s_gl.vbo = s_gl.vao = s_gl.prog = 0;
}

void ddraw_gl_draw(const DDrawVert *v, s32 count, const f32 vp[16], bool tris)
{
    if (!s_gl.prog) return;   // (init failed or the gpu backend is selected)
    glBindBuffer(GL_ARRAY_BUFFER, s_gl.vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)count * (GLsizeiptr)sizeof(DDrawVert), v, GL_STREAM_DRAW);   // (this draw's size: ui_render_gl.c)
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    // State is per draw: this context is shared with passes (ImGui, later the mesh pass) that
    // want other state, and inherited GL state is the bug that appears once a second pass exists.
    gfx_gl_overlay_state();
    glUseProgram(s_gl.prog);
    glUniformMatrix4fv(s_gl.u_vp, 1, GL_FALSE, vp);
    glBindVertexArray(s_gl.vao);
    glDrawArrays(tris ? GL_TRIANGLES : GL_LINES, 0, (GLsizei)count);
    glBindVertexArray(0);
    glUseProgram(0);
}
