// vmask.c — see vmask.h.
#include "vmask.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_cache.h"

#ifndef _WIN32
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#else
#include <process.h>   // getpid
#endif

void vmask_free(VMaskFile *f)
{
    if (!f) return;
    free(f->data);
    memset(f, 0, sizeof *f);
}

static bool fail(char *err, size_t n, const char *msg)
{
    if (err && n) snprintf(err, n, "%s", msg);
    return false;
}

#ifndef _WIN32
// ffmpeg's directory: $SM_FFMPEG's, else the first PATH directory with an executable ffmpeg, else Homebrew's and
// /usr/local's (an app started outside a shell has neither on its PATH).
static bool find_tool(const char *name, char *out, size_t n)
{
    const char *env = getenv("SM_FFMPEG");
    if (env && *env) {
        const char *slash = strrchr(env, '/');
        if (!slash) return false;
        snprintf(out, n, "%.*s/%s", (int)(slash - env), env, name);
        return access(out, X_OK) == 0;
    }
    const char *path = getenv("PATH");
    char dirs[4096];
    snprintf(dirs, sizeof dirs, "%s:/opt/homebrew/bin:/usr/local/bin:/usr/bin", path ? path : "");
    for (char *save = NULL, *d = strtok_r(dirs, ":", &save); d; d = strtok_r(NULL, ":", &save)) {
        if (!*d) continue;
        snprintf(out, n, "%s/%s", d, name);
        if (access(out, X_OK) == 0) return true;
    }
    return false;
}

// Run argv with its stdout on a pipe; *pid set. -1 on failure.
static int spawn_reader(char *const argv[], pid_t *pid)
{
    int fd[2];
    if (pipe(fd)) return -1;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fd[1], 1);
    posix_spawn_file_actions_addclose(&fa, fd[0]);
    posix_spawn_file_actions_addclose(&fa, fd[1]);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", 0, 0);   // (never reads our stdin)
    int rc = posix_spawn(pid, argv[0], &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(fd[1]);
    if (rc) {
        close(fd[0]);
        return -1;
    }
    return fd[0];
}

static int reap(pid_t pid)
{
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) {}
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static size_t read_full(int fd, u8 *buf, size_t n)
{
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, buf + got, n - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    return got;
}

// ffprobe's facts about the first video stream.
static bool probe(const char *ffprobe, const char *path, u32 *w, u32 *h, u32 *num, u32 *den, f64 *dur)
{
    char *argv[] = { (char *)ffprobe, "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height,r_frame_rate:format=duration",
                     "-of", "default=noprint_wrappers=1", (char *)path, NULL };
    pid_t pid;
    int fd = spawn_reader(argv, &pid);
    if (fd < 0) return false;
    char buf[2048];
    size_t n = read_full(fd, (u8 *)buf, sizeof buf - 1);
    buf[n] = 0;
    close(fd);
    bool ok = reap(pid) == 0;
    *w = *h = *num = *den = 0;
    *dur = 0;
    for (char *save = NULL, *l = strtok_r(buf, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        unsigned a, b;
        double d;
        if (sscanf(l, "width=%u", &a) == 1) *w = a;
        else if (sscanf(l, "height=%u", &a) == 1) *h = a;
        else if (sscanf(l, "r_frame_rate=%u/%u", &a, &b) == 2) *num = a, *den = b;
        else if (sscanf(l, "duration=%lf", &d) == 1) *dur = d;
    }
    return ok && *w && *h && *num && *den;
}
#endif

bool vmask_decode(const char *path, VMaskFile *out, VMaskProgress progress, void *user, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
#ifdef _WIN32
    (void)path, (void)progress, (void)user;
    return fail(err, errlen, "videomask: decoding needs ffmpeg's CLI (not wired on Windows yet)");
#else
    char ffmpeg[1024], ffprobe[1024];
    if (!find_tool("ffmpeg", ffmpeg, sizeof ffmpeg) || !find_tool("ffprobe", ffprobe, sizeof ffprobe))
        return fail(err, errlen, "videomask: ffmpeg / ffprobe not found ($SM_FFMPEG, PATH, /opt/homebrew/bin)");
    struct stat st;
    if (stat(path, &st) || !S_ISREG(st.st_mode)) return fail(err, errlen, "videomask: the video isn't a readable file");
    u32 vw, vh, num, den;
    f64 dur;
    if (!probe(ffprobe, path, &vw, &vh, &num, &den, &dur)) return fail(err, errlen, "videomask: ffprobe found no video stream in the file");
    if ((u64)num > (u64)den * 120u) return fail(err, errlen, "videomask: frame rate over 120");
    u32 w = VMASK_W, h = (u32)((u64)VMASK_W * vh / vw + 1) & ~1u;
    if (h < 16) h = 16;
    if (h > 256) h = 256;
    char vf[160];
    snprintf(vf, sizeof vf, "fps=%u/%u,scale=%u:%u:flags=area,format=gray", (unsigned)num, (unsigned)den, (unsigned)w, (unsigned)h);
    char *argv[] = { ffmpeg, "-nostdin", "-v", "error", "-i", (char *)path, "-map", "0:v:0", "-an", "-sn", "-vf", vf, "-f", "rawvideo", "-pix_fmt", "gray", "-", NULL };
    pid_t pid;
    int fd = spawn_reader(argv, &pid);
    if (fd < 0) return fail(err, errlen, "videomask: ffmpeg couldn't be started");
    u32 stride = (w * h + 7) / 8, total = dur > 0 ? (u32)(dur * num / den + 0.5) : 0, cap = total ? total + 8 : 1024, n = 0;
    u8 *bits = malloc((size_t)cap * stride), *grey = malloc((size_t)w * h);
    bool ok = bits && grey;
    while (ok && read_full(fd, grey, (size_t)w * h) == (size_t)w * h) {
        if (n >= VMASK_MAX_FRAMES) {
            ok = false;
            break;
        }
        if (n == cap) {
            cap *= 2;
            u8 *nb = realloc(bits, (size_t)cap * stride);
            if (!nb) {
                ok = false;
                break;
            }
            bits = nb;
        }
        u8 *f = bits + (size_t)n * stride;
        memset(f, 0, stride);
        for (u32 i = 0; i < w * h; i++)
            if (grey[i] >= VMASK_THRESHOLD) f[i >> 3] |= (u8)(1u << (i & 7));
        n++;
        if (progress && (n % 300) == 0) progress(user, n, total);
    }
    close(fd);
    int rc = reap(pid);
    free(grey);
    if (!ok || rc != 0 || !n) {
        free(bits);
        return fail(err, errlen, !ok ? "videomask: out of memory or over the length cap" : "videomask: ffmpeg couldn't decode the video");
    }
    if (progress) progress(user, n, n);
    out->data = bits;
    out->m = (VMask){ w, h, num, den, n, stride, 0, bits };
    out->m.hash = vmask_hash(&out->m);
    return true;
#endif
}

// --- the cache file ---------------------------------------------------------------------------------------------------

static void put32(u8 *p, u32 v) { p[0] = (u8)v, p[1] = (u8)(v >> 8), p[2] = (u8)(v >> 16), p[3] = (u8)(v >> 24); }
static void put64(u8 *p, u64 v) { put32(p, (u32)v), put32(p + 4, (u32)(v >> 32)); }
static u32 get32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u64 get64(const u8 *p) { return (u64)get32(p) | (u64)get32(p + 4) << 32; }
#define HDR 48

bool vmask_save(const VMaskFile *f, const char *path)
{
    u8 h[HDR];
    memcpy(h, "SMVM", 4);
    put32(h + 4, VMASK_FORMAT);
    put32(h + 8, f->m.w), put32(h + 12, f->m.h), put32(h + 16, f->m.fps_num), put32(h + 20, f->m.fps_den);
    put32(h + 24, f->m.nframes), put32(h + 28, VMASK_THRESHOLD);
    put64(h + 32, f->key), put64(h + 40, f->m.hash);
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.%ld.tmp", path, (long)getpid());
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return false;
    size_t nb = (size_t)f->m.nframes * f->m.stride;
    bool ok = fwrite(h, 1, HDR, fp) == HDR && fwrite(f->data, 1, nb, fp) == nb;
    ok &= fclose(fp) == 0;
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok) remove(tmp);
    return ok;
}

bool vmask_load(VMaskFile *f, const char *path, u64 key)
{
    memset(f, 0, sizeof *f);
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    u8 h[HDR];
    bool ok = fread(h, 1, HDR, fp) == HDR && !memcmp(h, "SMVM", 4) && get32(h + 4) == VMASK_FORMAT && get64(h + 32) == key &&
              get32(h + 28) == VMASK_THRESHOLD;
    VMask m = { get32(h + 8), get32(h + 12), get32(h + 16), get32(h + 20), get32(h + 24), 0, 0, NULL };
    ok = ok && m.w && m.h && m.w <= 1024 && m.h <= 1024 && m.nframes && m.nframes <= VMASK_MAX_FRAMES && m.fps_num && m.fps_den;
    m.stride = (m.w * m.h + 7) / 8;
    size_t nb = ok ? (size_t)m.nframes * m.stride : 0;
    u8 *bits = ok ? malloc(nb) : NULL;
    ok = ok && bits && fread(bits, 1, nb, fp) == nb;
    fclose(fp);
    if (ok) {
        m.bits = bits;
        m.hash = vmask_hash(&m);
        ok = m.hash == get64(h + 40);   // (damaged: rebuilt)
    }
    if (!ok) {
        free(bits);
        return false;
    }
    f->m = m;
    f->data = bits;
    f->key = key;
    return true;
}

bool vmask_prepare(const char *path, VMaskFile *out, VMaskProgress progress, void *user, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    u64 fp = sm_cache_fingerprint_content(path);
    if (!fp) return fail(err, errlen, "videomask: the video isn't a readable file");
    u32 settings[3] = { VMASK_W, VMASK_THRESHOLD, VMASK_FORMAT };
    u64 key = sm_hash64(settings, sizeof settings, fp);
    char dir[1024], file[1024];
    bool cache = sm_cache_path(dir, sizeof dir, "videomask") != NULL && sm_cache_mkdirs(dir);
    if (cache) {
        snprintf(file, sizeof file, "%s/%016llx.smvm", dir, (unsigned long long)key);
        if (vmask_load(out, file, key)) {
            snprintf(out->cache_path, sizeof out->cache_path, "%s", file);
            out->from_cache = true;
            return true;
        }
    }
    if (!vmask_decode(path, out, progress, user, err, errlen)) return false;
    out->key = key;
    if (cache) {
        snprintf(out->cache_path, sizeof out->cache_path, "%s", file);
        if (!vmask_save(out, file)) fprintf(stderr, "videomask: couldn't write %s (the mask is used anyway)\n", file);
    }
    return true;
}
