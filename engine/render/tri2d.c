// tri2d.c — see tri2d.h. The shared shader body, the dispatch, and the GL half (tri2d_gpu.c is the gpu one).
#include "tri2d.h"

#include <stddef.h>

#include "drawlog.h"
#include "gfx.h"
#include "gfx_gl.h"
#include "mesh.h"

const char *const tri2d_glsl =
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
    "    gl_Position = vec4(a_pos, 0.0, 1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "uniform sampler2D u_tex;\n"
    "in vec2 v_uv;\n"
    "in vec4 v_mul;\n"
    "in vec4 v_add;\n"
    "out vec4 o_col;\n"
    "void main() { o_col = clamp(texture(u_tex, v_uv) * v_mul + v_add, 0.0, 1.0); }\n"
    "#endif\n";

static struct { GLuint prog, vao, vbo; GLint u_tex; bool failed; } s_gl;

static bool gl_init(void)
{
    if (s_gl.prog) return true;
    if (s_gl.failed) return false;
    s_gl.prog = gfx_gl_program(tri2d_glsl, "tri2d");
    if (!s_gl.prog) { s_gl.failed = true; return false; }
    s_gl.u_tex = glGetUniformLocation(s_gl.prog, "u_tex");
    glGenVertexArrays(1, &s_gl.vao);
    glGenBuffers(1, &s_gl.vbo);
    glBindVertexArray(s_gl.vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_gl.vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Tri2dVert), (const void *)offsetof(Tri2dVert, x));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Tri2dVert), (const void *)offsetof(Tri2dVert, u));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Tri2dVert), (const void *)offsetof(Tri2dVert, mul));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(Tri2dVert), (const void *)offsetof(Tri2dVert, add));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

void tri2d_draw(const MeshImage *tex, const Tri2dVert *v, u32 n, Tri2dBlend blend)
{
    if (!tex || !v || n < 3) return;
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) { tri2d_gpu_draw(tex, v, n, blend); return; }
#endif
    if (!gl_init()) return;
    glBindBuffer(GL_ARRAY_BUFFER, s_gl.vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * (GLsizeiptr)sizeof *v, v, GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    gfx_gl_overlay_state();
    if (blend == TRI2D_ADD) glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(s_gl.prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mesh_image_gl(tex));
    glUniform1i(s_gl.u_tex, 0);
    glBindVertexArray(s_gl.vao);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)n);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    if (blend == TRI2D_ADD) gfx_gl_overlay_state();   // (back to the overlay's blend for whoever draws next)
    drawlog_draw("tri2d", n, NULL, NULL, NULL);
}

void tri2d_warm(void)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) { tri2d_gpu_warm(); return; }
#endif
    gl_init();
}

void tri2d_shutdown(void)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) { tri2d_gpu_shutdown(); return; }
#endif
    if (s_gl.vbo) glDeleteBuffers(1, &s_gl.vbo);
    if (s_gl.vao) glDeleteVertexArrays(1, &s_gl.vao);
    if (s_gl.prog) glDeleteProgram(s_gl.prog);
    s_gl.vbo = s_gl.vao = s_gl.prog = 0;
    s_gl.failed = false;
}
