// gfx_gl.h — shared helpers for the GL backend files (ddraw_gl.c, ui_render_gl.c). Not part of
// the seam: nothing outside engine/render includes it.
#pragma once
#include "gfx.h"
#include "gl_api.h"

// Compile and link one shader body carrying both stages, split by VERTEX / FRAGMENT defines.
// Logs and returns 0 on failure (a silent GL shader failure is a black screen with no message).
GLuint gfx_gl_program(const char *src, const char *what);

// The same in parts: one stage of such a body (0 on failure, logged), and a program linked from two stages
// (the shaders stay the caller's: one vertex stage can serve several programs).
GLuint gfx_gl_shader(const char *src, GLenum stage, const char *what);
GLuint gfx_gl_link(GLuint vs, GLuint fs, const char *what);

// Per-draw overlay state: alpha blending on, depth off (set every draw; see ddraw_gl.c).
void gfx_gl_overlay_state(void);

// The framebuffer that stands for the screen: 0, or a headless run's offscreen one (gfx_set_offscreen). Code that
// returns to "the screen" binds this, never 0.
extern GLuint gfx_gl_screen_fbo;

