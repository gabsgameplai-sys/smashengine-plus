// iofault.c — a test-only library that makes chosen files "go away" while a program runs, as an unplugged drive or a
// deleted folder does (tools/test_app_missing_data.py; FRONTEND "Game files and cache files going missing").
//
// Loaded with DYLD_INSERT_LIBRARIES (macOS) or LD_PRELOAD (Linux). It wraps the C library's file calls the engine makes
// (fopen, open, fread, pread, read, stat, opendir, ...). While the trigger is on, a path containing one of
// $IOFAULT_MATCH's comma-separated parts can't be opened or looked up (ENOENT), and a file opened from such a path before
// the trigger reads nothing (EIO), as a disconnected drive's open files do. The trigger is $IOFAULT_TRIGGER: a file
// whose existence turns it on (the test creates it when the run reaches the point it wants), or unset: on from the start.
// Nothing else changes. Not part of the app or any shipped build.
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define MAXFD 4096
#define MAXF 1024

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static bool s_fd_bad[MAXFD];     // fds opened from a matching path
static FILE *s_files[MAXF];      // FILEs opened from a matching path
static int s_nfiles;
static int s_said;

#ifdef __APPLE__
#define REAL(f) f
#define WRAP(f) iofault_##f
#else
#include <dlfcn.h>
#define WRAP(f) f
#endif

static bool matches(const char *path)
{
    const char *m = getenv("IOFAULT_MATCH");
    if (!path || !m || !*m) return false;
    char part[1024];
    while (*m) {
        const char *c = strchr(m, ',');
        size_t n = c ? (size_t)(c - m) : strlen(m);
        if (n && n < sizeof part) {
            memcpy(part, m, n);
            part[n] = 0;
            if (strstr(path, part)) return true;
        }
        if (!c) break;
        m = c + 1;
    }
    return false;
}

#ifdef __APPLE__
static int real_access(const char *p, int mode) { return access(p, mode); }
#else
static int real_access(const char *p, int mode)
{
    static int (*f)(const char *, int);
    if (!f) f = (int (*)(const char *, int))dlsym(RTLD_NEXT, "access");
    return f(p, mode);
}
#endif

static bool active(void)
{
    const char *t = getenv("IOFAULT_TRIGGER");
    bool on = !t || !*t || real_access(t, F_OK) == 0;
    if (on && !s_said) {
        s_said = 1;
        fprintf(stderr, "iofault: on (%s)\n", getenv("IOFAULT_MATCH") ? getenv("IOFAULT_MATCH") : "");
    }
    return on;
}

static bool gone(const char *path) { return matches(path) && active(); }

static void note_fd(int fd, const char *path)
{
    if (fd >= 0 && fd < MAXFD) s_fd_bad[fd] = matches(path);
}

static bool fd_gone(int fd) { return fd >= 0 && fd < MAXFD && s_fd_bad[fd] && active(); }

static void note_file(FILE *f, const char *path)
{
    if (!f) return;
    pthread_mutex_lock(&s_mu);
    bool m = matches(path);
    int slot = -1;
    for (int i = 0; i < s_nfiles; i++)
        if (s_files[i] == f || (!s_files[i] && slot < 0)) slot = i;
    if (m) {
        if (slot < 0 && s_nfiles < MAXF) slot = s_nfiles++;
        if (slot >= 0) s_files[slot] = f;
    } else if (slot >= 0 && s_files[slot] == f) s_files[slot] = NULL;
    pthread_mutex_unlock(&s_mu);
}

static bool file_gone(FILE *f)
{
    bool m = false;
    pthread_mutex_lock(&s_mu);
    for (int i = 0; i < s_nfiles && !m; i++) m = s_files[i] == f;
    pthread_mutex_unlock(&s_mu);
    return m && active();
}

static void forget_file(FILE *f)
{
    pthread_mutex_lock(&s_mu);
    for (int i = 0; i < s_nfiles; i++)
        if (s_files[i] == f) s_files[i] = NULL;
    pthread_mutex_unlock(&s_mu);
}

#ifndef __APPLE__
#define REAL(f) (*real_##f)
#define DECL_REAL(ret, f, ...)                                                                                                     \
    static ret (*real_##f)(__VA_ARGS__);                                                                                           \
    __attribute__((constructor)) static void init_##f(void) { real_##f = (ret(*)(__VA_ARGS__))dlsym(RTLD_NEXT, #f); }
DECL_REAL(FILE *, fopen, const char *, const char *)
DECL_REAL(int, open, const char *, int, ...)
DECL_REAL(int, openat, int, const char *, int, ...)
DECL_REAL(size_t, fread, void *, size_t, size_t, FILE *)
DECL_REAL(ssize_t, read, int, void *, size_t)
DECL_REAL(ssize_t, pread, int, void *, size_t, off_t)
DECL_REAL(int, stat, const char *, struct stat *)
DECL_REAL(int, lstat, const char *, struct stat *)
DECL_REAL(int, access, const char *, int)
DECL_REAL(DIR *, opendir, const char *)
DECL_REAL(int, fclose, FILE *)
DECL_REAL(int, close, int)
#endif

FILE *WRAP(fopen)(const char *path, const char *mode)
{
    if (gone(path)) {
        errno = ENOENT;
        return NULL;
    }
    FILE *f = REAL(fopen)(path, mode);
    note_file(f, path);
    if (f) note_fd(fileno(f), path);
    return f;
}

int WRAP(open)(const char *path, int flags, ...)
{
    mode_t m = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        m = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (gone(path)) {
        errno = ENOENT;
        return -1;
    }
    int fd = REAL(open)(path, flags, m);
    note_fd(fd, path);
    return fd;
}

int WRAP(openat)(int dir, const char *path, int flags, ...)
{
    mode_t m = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        m = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (gone(path)) {
        errno = ENOENT;
        return -1;
    }
    int fd = REAL(openat)(dir, path, flags, m);
    note_fd(fd, path);
    return fd;
}

size_t WRAP(fread)(void *buf, size_t sz, size_t n, FILE *f)
{
    if (file_gone(f)) {
        errno = EIO;
        return 0;
    }
    return REAL(fread)(buf, sz, n, f);
}

ssize_t WRAP(read)(int fd, void *buf, size_t n)
{
    if (fd_gone(fd)) {
        errno = EIO;
        return -1;
    }
    return REAL(read)(fd, buf, n);
}

ssize_t WRAP(pread)(int fd, void *buf, size_t n, off_t off)
{
    if (fd_gone(fd)) {
        errno = EIO;
        return -1;
    }
    return REAL(pread)(fd, buf, n, off);
}

int WRAP(stat)(const char *path, struct stat *st)
{
    if (gone(path)) {
        errno = ENOENT;
        return -1;
    }
    return REAL(stat)(path, st);
}

int WRAP(lstat)(const char *path, struct stat *st)
{
    if (gone(path)) {
        errno = ENOENT;
        return -1;
    }
    return REAL(lstat)(path, st);
}

int WRAP(access)(const char *path, int mode)
{
    if (gone(path)) {
        errno = ENOENT;
        return -1;
    }
    return real_access(path, mode);
}

DIR *WRAP(opendir)(const char *path)
{
    if (gone(path)) {
        errno = ENOENT;
        return NULL;
    }
    return REAL(opendir)(path);
}

int WRAP(fclose)(FILE *f)
{
    if (f) {
        int fd = fileno(f);
        if (fd >= 0 && fd < MAXFD) s_fd_bad[fd] = false;
        forget_file(f);
    }
    return REAL(fclose)(f);
}

int WRAP(close)(int fd)
{
    if (fd >= 0 && fd < MAXFD) s_fd_bad[fd] = false;
    return REAL(close)(fd);
}

#ifdef __APPLE__
#define INTERPOSE(f)                                                                                                               \
    __attribute__((used)) static struct {                                                                                          \
        const void *replacement, *replacee;                                                                                        \
    } interpose_##f __attribute__((section("__DATA,__interpose"))) = { (const void *)iofault_##f, (const void *)f };
INTERPOSE(fopen)
INTERPOSE(open)
INTERPOSE(openat)
INTERPOSE(fread)
INTERPOSE(read)
INTERPOSE(pread)
INTERPOSE(stat)
INTERPOSE(lstat)
INTERPOSE(access)
INTERPOSE(opendir)
INTERPOSE(fclose)
INTERPOSE(close)
#endif
