// glcompile.c — GL programs linked on a shared context's thread, their binaries in the import cache (glcompile.h).
#include "glcompile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gfx_gl.h"
#include "sm_cache.h"

#ifndef GL_PROGRAM_BINARY_RETRIEVABLE_HINT
#define GL_PROGRAM_BINARY_RETRIEVABLE_HINT 0x8257
#endif
#ifndef GL_PROGRAM_BINARY_LENGTH
#define GL_PROGRAM_BINARY_LENGTH 0x8741
#endif
#ifndef GL_NUM_PROGRAM_BINARY_FORMATS
#define GL_NUM_PROGRAM_BINARY_FORMATS 0x87FE
#endif

// GL 4.1 / ARB_get_program_binary, loaded on their own (a driver without them keeps the rest working: no binaries then)
typedef void (*PfnGetProgramBinary)(GLuint, GLsizei, GLsizei *, GLenum *, void *);
typedef void (*PfnProgramBinary)(GLuint, GLenum, const void *, GLsizei);
typedef void (*PfnProgramParameteri)(GLuint, GLenum, GLint);

struct GlcJob {
    GLuint vs;
    char *vs_text, *fs_text, *what;
    GlcUnit *units;
    u32 nunits;
    bool keep, now, hit;
    SDL_AtomicInt state;   // 0 queued/running, 1 done, -1 failed
    GLuint prog;
    f64 ms;
    GlcJob *next;
};

static struct {
    SDL_Window *win;
    SDL_GLContext ctx;
    bool tried, ok, quit;
    SDL_Thread *thr;
    SDL_Mutex *mu;
    SDL_Condition *cv;
    GlcJob *head[2], *tail[2];   // [0] now, [1] ahead
    bool bin;                    // binaries usable
    PfnGetProgramBinary get_bin;
    PfnProgramBinary put_bin;
    PfnProgramParameteri param;
    char driver[384];
    u64 driver_hash;
} G;

const char *glc_driver_string(void) { return G.driver; }

void glc_set_context(void *window, void *context)
{
    G.win = window, G.ctx = context;
    const char *v = (const char *)glGetString(GL_VENDOR), *r = (const char *)glGetString(GL_RENDERER), *ver = (const char *)glGetString(GL_VERSION);
    snprintf(G.driver, sizeof G.driver, "%s | %s | %s", v ? v : "?", r ? r : "?", ver ? ver : "?");
    G.driver_hash = sm_hash64(G.driver, strlen(G.driver), 0x676C635F64727672ull);
#ifdef SM_GL_DIRECT
    G.get_bin = (PfnGetProgramBinary)glGetProgramBinary, G.put_bin = (PfnProgramBinary)glProgramBinary, G.param = (PfnProgramParameteri)glProgramParameteri;
#else
    G.get_bin = (PfnGetProgramBinary)SDL_GL_GetProcAddress("glGetProgramBinary");
    G.put_bin = (PfnProgramBinary)SDL_GL_GetProcAddress("glProgramBinary");
    G.param = (PfnProgramParameteri)SDL_GL_GetProcAddress("glProgramParameteri");
#endif
    GLint nf = 0;
    if (G.get_bin && G.put_bin && G.param) glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &nf);
    while (glGetError() != GL_NO_ERROR) {}
    const char *e = SDL_getenv("SM_GL_BINARY");
    G.bin = nf > 0 && !(e && e[0] == '0');
    const char *t = SDL_getenv("SM_GL_COMPILE_THREAD");
    if (t && t[0] == '0') G.ctx = NULL;
    SDL_Log("gfx: GL programs: %s, binaries %s (%d formats)", G.ctx ? "linked on a shared context's thread" : "linked on the main thread",
            G.bin ? "kept in the import cache" : "not kept", (int)nf);
}

static bool start(void);
bool glc_threaded(void) { return start(); }
// A program built ahead is found again later: our binaries, or Mesa's own shader disk cache (on by default).
bool glc_keeps_builds(void) { return G.bin || strstr(G.driver, "Mesa") != NULL; }

// ---- the cache ----

static u64 prog_key(const char *vs_text, const char *fs_text)
{
    u64 h = sm_hash64(GFX_GLSL_PRELUDE, strlen(GFX_GLSL_PRELUDE), 0x676C62696E000000ull | GLC_VERSION);
    h = sm_hash64(vs_text, strlen(vs_text), h);
    h = sm_hash64(fs_text, strlen(fs_text), h);
    return sm_cache_mix(h, G.driver_hash);
}

static void bin_key(SmCacheKey *k, char *item, size_t n, u64 key)
{
    snprintf(item, n, "%016llx", (unsigned long long)key);
    k->game = "gpu", k->kind = "glbin", k->item = item;
    k->source = key, k->version = GLC_VERSION;
}

static GLuint bin_load(u64 key)
{
    if (!G.bin) return 0;
    SmCacheKey k;
    char item[24];
    bin_key(&k, item, sizeof item, key);
    u8 *b = NULL;
    size_t n = 0;
    if (!sm_cache_get(&k, &b, &n)) return 0;
    GLuint p = 0;
    if (n > 8) {
        u32 fmt;
        memcpy(&fmt, b, 4);
        p = glCreateProgram();
        G.put_bin(p, fmt, b + 8, (GLsizei)(n - 8));
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) glDeleteProgram(p), p = 0;   // (refused: a new driver under the same strings; compiled again and replaced)
        while (glGetError() != GL_NO_ERROR) {}
    }
    free(b);
    return p;
}

static void bin_store(u64 key, GLuint p)
{
    if (!G.bin) return;
    GLint len = 0;
    glGetProgramiv(p, GL_PROGRAM_BINARY_LENGTH, &len);
    if (len <= 0 || len > (64 << 20)) return;
    u8 *b = malloc((size_t)len + 8);
    if (!b) return;
    GLenum fmt = 0;
    GLsizei got = 0;
    G.get_bin(p, len, &got, &fmt, b + 8);
    if (got > 0 && glGetError() == GL_NO_ERROR) {
        u32 f = (u32)fmt, z = 0;
        memcpy(b, &f, 4), memcpy(b + 4, &z, 4);
        SmCacheKey k;
        char item[24];
        bin_key(&k, item, sizeof item, key);
        sm_cache_put(&k, b, (size_t)got + 8);
    }
    free(b);
}

// ---- one job's steps (whichever thread) ----

static GLuint link_one(GLuint vs, const char *vs_text, const char *fs_text, const char *what, const GlcUnit *units, u32 nunits, bool *hit)
{
    const u64 key = prog_key(vs_text, fs_text);
    GLuint p = bin_load(key);
    *hit = p != 0;
    if (!p) {
        GLuint fs = gfx_gl_shader(fs_text, GL_FRAGMENT_SHADER, what);
        if (!fs) return 0;
        p = glCreateProgram();
        glAttachShader(p, vs);
        glAttachShader(p, fs);
        if (G.bin) G.param(p, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
        glLinkProgram(p);
        glDetachShader(p, vs);
        glDetachShader(p, fs);
        glDeleteShader(fs);
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[1024];
            GLsizei n = 0;
            glGetProgramInfoLog(p, (GLsizei)sizeof log, &n, log);
            SDL_Log("%s: program link failed: %.*s", what, (int)n, log);
            glDeleteProgram(p);
            return 0;
        }
        bin_store(key, p);
    }
    if (nunits) {
        GLint prev = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prev);
        glUseProgram(p);
        for (u32 i = 0; i < nunits; i++) {
            GLint loc = glGetUniformLocation(p, units[i].name);
            if (loc >= 0) glUniform1i(loc, units[i].unit);
        }
        glUseProgram((GLuint)prev);
    }
    return p;
}

GLuint glc_link_now(GLuint vs, const char *vs_text, const char *fs_text, const char *what, const GlcUnit *units, u32 nunits, bool *hit)
{
    bool h = false;
    GLuint p = link_one(vs, vs_text, fs_text, what, units, nunits, &h);
    if (hit) *hit = h;
    return p;
}

// ---- the thread ----

static SDL_AtomicInt s_boot;   // the thread's context: 0 not yet, 1 current, -1 refused

static int thread_main(void *u)
{
    (void)u;
    if (!SDL_GL_MakeCurrent(G.win, G.ctx)) {
        SDL_Log("gfx: GL compile thread: the shared context can't be made current (%s): programs link on the main thread", SDL_GetError());
        SDL_SetAtomicInt(&s_boot, -1);
        return 0;
    }
    SDL_SetAtomicInt(&s_boot, 1);
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    for (;;) {
        SDL_LockMutex(G.mu);
        while (!G.head[0] && !G.head[1] && !G.quit) SDL_WaitCondition(G.cv, G.mu);
        if (G.quit) {
            SDL_UnlockMutex(G.mu);
            break;
        }
        int q = G.head[0] ? 0 : 1;
        GlcJob *j = G.head[q];
        G.head[q] = j->next;
        if (!G.head[q]) G.tail[q] = NULL;
        SDL_UnlockMutex(G.mu);
        const u64 t0 = SDL_GetTicksNS();
        GLuint p = link_one(j->vs, j->vs_text, j->fs_text, j->what, j->units, j->nunits, &j->hit);
        const bool ok = p != 0;
        if (p && !j->keep) glDeleteProgram(p), p = 0;
        j->prog = p;
        glFinish();   // (the program complete before the main context binds it)
        j->ms = (f64)(SDL_GetTicksNS() - t0) * 1e-6;
        SDL_SetAtomicInt(&j->state, ok ? 1 : -1);
    }
    SDL_GL_MakeCurrent(G.win, NULL);
    return 0;
}

static bool start(void)
{
    if (G.tried) return G.ok;
    G.tried = true;
    if (!G.ctx) return false;
    G.mu = SDL_CreateMutex();
    G.cv = SDL_CreateCondition();
    SDL_SetAtomicInt(&s_boot, 0);
    G.thr = SDL_CreateThread(thread_main, "gl compile", NULL);
    for (int i = 0; G.thr && i < 2000 && !SDL_GetAtomicInt(&s_boot); i++) SDL_Delay(1);   // (its context current, or refused: once)
    G.ok = G.thr && SDL_GetAtomicInt(&s_boot) == 1;
    if (!G.ok && G.thr) SDL_WaitThread(G.thr, NULL), G.thr = NULL;
    return G.ok;
}

GlcJob *glc_submit(GLuint vs, const char *vs_text, const char *fs_text, const char *what, const GlcUnit *units, u32 nunits, bool keep, bool now)
{
    if (!start()) return NULL;
    GlcJob *j = calloc(1, sizeof *j);
    if (!j) return NULL;
    j->vs = vs, j->keep = keep, j->now = now;
    j->vs_text = strdup(vs_text), j->fs_text = strdup(fs_text), j->what = strdup(what ? what : "program");
    if (nunits) {
        j->units = calloc(nunits, sizeof *j->units);
        for (u32 i = 0; j->units && i < nunits; i++) j->units[i].name = strdup(units[i].name), j->units[i].unit = units[i].unit;
        j->nunits = j->units ? nunits : 0;
    }
    SDL_LockMutex(G.mu);
    int q = now ? 0 : 1;
    if (G.tail[q]) G.tail[q]->next = j;
    else G.head[q] = j;
    G.tail[q] = j;
    SDL_SignalCondition(G.cv);
    SDL_UnlockMutex(G.mu);
    return j;
}

static void job_free(GlcJob *j)
{
    for (u32 i = 0; i < j->nunits; i++) free((void *)j->units[i].name);
    free(j->units);
    free(j->vs_text), free(j->fs_text), free(j->what);
    free(j);
}

int glc_poll(GlcJob *j, GLuint *prog, f64 *ms, bool *hit)
{
    int s = SDL_GetAtomicInt(&j->state);
    if (!s) return 0;
    if (prog) *prog = j->prog;
    if (ms) *ms = j->ms;
    if (hit) *hit = j->hit;
    job_free(j);
    return s;
}

void glc_shutdown(void)
{
    if (G.thr) {
        SDL_LockMutex(G.mu);
        G.quit = true;
        SDL_BroadcastCondition(G.cv);
        SDL_UnlockMutex(G.mu);
        SDL_WaitThread(G.thr, NULL);
        for (int q = 0; q < 2; q++)   // (the queued ones failed: a poller still holding one frees it)
            for (GlcJob *j = G.head[q], *n; j; j = n) n = j->next, SDL_SetAtomicInt(&j->state, -1);
        SDL_DestroyCondition(G.cv);
        SDL_DestroyMutex(G.mu);
    }
    if (G.ctx) SDL_GL_DestroyContext(G.ctx);
    if (G.win) SDL_DestroyWindow(G.win);
    memset(&G, 0, sizeof G);
}
