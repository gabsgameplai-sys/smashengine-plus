// sm_path.c — see sm_path.h.
#include "sm_path.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <stdint.h>
#include <stdlib.h>
#elif defined(__linux__)
#include <unistd.h>
#endif
#if !defined(_WIN32)
#include <dirent.h>
#include <stdlib.h>
#endif

#ifndef SM_SOURCE_DIR
#define SM_SOURCE_DIR "."
#endif

const char sm_source_dir[1024] = SM_SOURCE_DIR;

bool sm_exe_dir(char *out, size_t n)
{
    char buf[4096];
#if defined(_WIN32)
    DWORD len = GetModuleFileNameA(NULL, buf, (DWORD)sizeof buf);
    if (!len || len >= sizeof buf) return false;
    buf[len] = 0;
    for (char *c = buf; *c; c++)
        if (*c == '\\') *c = '/';
#elif defined(__APPLE__)
    uint32_t len = sizeof buf;
    char raw[sizeof buf];
    if (_NSGetExecutablePath(raw, &len) != 0 || !realpath(raw, buf)) return false;
#elif defined(__linux__)
    ssize_t len = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (len <= 0) return false;
    buf[len] = 0;
#else
    (void)buf;
    return false;
#endif
    char *slash = strrchr(buf, '/');
    if (!slash) return false;
    *slash = 0;
    return snprintf(out, n, "%s", buf) < (int)n;
}

// The packaged data/ (fighters.toml in it), into dir; false when the program runs from a build tree.
static bool packaged_data(char *dir, size_t n)
{
    char exe[4096], probe[4300];
    struct stat st;
    if (!sm_exe_dir(exe, sizeof exe)) return false;
    snprintf(probe, sizeof probe, "%s/data/fighters.toml", exe);
    if (stat(probe, &st) == 0) return snprintf(dir, n, "%s/data", exe) < (int)n;
#if defined(__APPLE__)
    // a macOS app bundle (tools/ship/ship.sh mac): the programs in Contents/MacOS, data/ in Contents/Resources
    snprintf(probe, sizeof probe, "%s/../Resources/data/fighters.toml", exe);
    if (stat(probe, &st) == 0) {
        char res[4200], real[4200];
        snprintf(res, sizeof res, "%s/../Resources/data", exe);
        return snprintf(dir, n, "%s", realpath(res, real) ? real : res) < (int)n;
    }
#endif
    return false;
}

bool sm_packaged(void)
{
    char dir[4200];
    return packaged_data(dir, sizeof dir);
}

const char *sm_data_dir(void)
{
    static char dir[4200];
    if (packaged_data(dir, sizeof dir)) return dir;
    snprintf(dir, sizeof dir, "%s/data", sm_source_dir);
    return dir;
}

// --- the night pack ----------------------------------------------------------------------------------

const char *sm_night_dir(void)
{
    static char dir[4300];
    const char *env = getenv("SM_NIGHT_PACK");
    if (env && env[0] && strcmp(env, "0")) {
        snprintf(dir, sizeof dir, "%s", env);
        return dir;
    }
    const char *data = sm_data_dir();
    const char *slash = strrchr(data, '/');
    if (slash) snprintf(dir, sizeof dir, "%.*s/data_night", (int)(slash - data), data);
    else snprintf(dir, sizeof dir, "data_night");
    return dir;
}

// The files under dir (every depth, at most 16 folders down).
static s32 count_files(const char *dir, s32 depth)
{
    if (depth > 16) return 0;
    s32 n = 0;
#if defined(_WIN32)
    char pat[4400];
    snprintf(pat, sizeof pat, "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            char sub[4400];
            snprintf(sub, sizeof sub, "%s/%s", dir, fd.cFileName);
            n += count_files(sub, depth + 1);
        } else n++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    if (!d) return 0;
    for (struct dirent *e; (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char sub[4400];
        snprintf(sub, sizeof sub, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(sub, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) n += count_files(sub, depth + 1);
        else if (S_ISREG(st.st_mode)) n++;
    }
    closedir(d);
#endif
    return n;
}

s32 sm_night_pack_check(const char *dir, s32 *files)
{
    if (files) *files = 0;
    char path[4400];
    snprintf(path, sizeof path, "%s/night.toml", dir);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    // (a line `format = <n>`; everything else in the manifest is for people: its version, what it holds)
    char line[256];
    s32 format = -1;
    while (fgets(line, sizeof line, f)) {
        const char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "format", 6)) continue;
        p += 6;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '=') continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        char *end;
        long v = strtol(p, &end, 10);
        if (end != p) format = (s32)v;
        break;
    }
    fclose(f);
    if (format != SM_NIGHT_PACK_FORMAT) return -1;
    if (files) *files = count_files(dir, 0);
    return 1;
}

static s32 s_night = -1, s_night_files;   // (-1 not checked yet)

bool sm_night_pack(void)
{
    if (s_night < 0) {
        const char *env = getenv("SM_NIGHT_PACK");
        s_night = env && !strcmp(env, "0") ? 0 : sm_night_pack_check(sm_night_dir(), &s_night_files) == 1;
        if (!s_night) s_night_files = 0;
    }
    return s_night == 1;
}

s32 sm_night_pack_files(void) { return sm_night_pack() ? s_night_files : 0; }

const char *sm_night_path(const char *rel, char *out, size_t n)
{
    if (sm_night_pack()) {
        snprintf(out, n, "%s/%s", sm_night_dir(), rel);
        struct stat st;
        if (stat(out, &st) == 0) return out;
    }
    snprintf(out, n, "%s/%s", sm_data_dir(), rel);
    return out;
}
