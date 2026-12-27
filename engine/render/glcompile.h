// glcompile.h — the GL backend's programs linked off the main thread and kept as binaries (docs/sdl_gpu_port.md "The shader
// job"; research/perf/shader_bg.md). GL only: nothing outside engine/render includes it.
//
// A second context sharing the main one's objects (gfx_gl.c makes it, with a hidden window of its own to be current on) is current
// on a thread of this module's. A job compiles a fragment stage, links it with a vertex shader object the caller made on the main
// context (shader and program objects are shared), sets the program's sampler units, and finishes (glFinish), so the main thread can
// bind the program at once. Before compiling, the program's binary is looked for in the import cache (game "gpu", kind "glbin"; GL
// 4.1 / ARB_get_program_binary), keyed by the stages' whole text and the driver (GL_VENDOR, GL_RENDERER, GL_VERSION) and
// GLC_VERSION: a binary the driver refuses (a driver update under the same strings) is compiled again and replaced. A compiled program's
// binary is stored.
//
// Without the second context (a driver that refuses one, $SM_GL_COMPILE_THREAD=0) the same steps run on the calling thread
// (glc_link_now), so the binary cache still saves a warm machine's compiles.
//
// Two queues: a job asked for now (a match's, a hover's) goes before every warm-ahead one (the shader job's); the thread runs at
// low priority either way.
#pragma once
#include <stdbool.h>

#include "gl_api.h"
#include "sm_types.h"

#define GLC_VERSION 1   // bump when what is stored changes

// The sampler units a job sets on its program after the link (name, unit): the caller's convention.
typedef struct GlcUnit { const char *name; s32 unit; } GlcUnit;

// gfx_gl.c: the worker's context and window (made on the main thread right after the main context; NULL: none).
void glc_set_context(void *window, void *context);
// Stop the thread (its queued jobs are dropped) and release the context: before the main context goes.
void glc_shutdown(void);
bool glc_threaded(void);   // the thread exists (or will on first use)

typedef struct GlcJob GlcJob;
// vs: a compiled vertex shader object (the caller keeps it alive until the job ends); vs_text its whole source as compiled (for the
// key); fs_text the fragment stage's source without the prelude (gfx_gl_shader adds it, as for any stage). keep: the program is the
// caller's when done (else it is deleted after its binary is stored: a warm-ahead). now: the front queue. units: copied.
GlcJob *glc_submit(GLuint vs, const char *vs_text, const char *fs_text, const char *what, const GlcUnit *units, u32 nunits, bool keep, bool now);
// 0 running, 1 done (*prog the program, 0 if not kept), -1 failed (logged). The job is freed by the poll that ends it.
// *ms: the job's time on the thread; *hit: its binary was in the cache.
int glc_poll(GlcJob *j, GLuint *prog, f64 *ms, bool *hit);
// The same steps on the calling thread (no second context): the program, or 0.
GLuint glc_link_now(GLuint vs, const char *vs_text, const char *fs_text, const char *what, const GlcUnit *units, u32 nunits, bool *hit);
// The driver's identity the binaries key on (vendor | renderer | version), for other caches' keys. "" before a context.
const char *glc_driver_string(void);
bool glc_keeps_builds(void);   // a program built ahead survives to the next run (binaries kept, or the driver's own disk cache)
