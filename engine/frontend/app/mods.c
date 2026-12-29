// mods.c — installing mods by drag & drop (see mods.h).
#include "shell.h"
#include "mods.h"
#include "sm_path.h"   // sm_data_dir
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

const Mod kMods[] = {
    { "project_rex", "PROJECT REX",
      "PROJECT REX — BLOQUEADO",
      "PROJECT REX — DESBLOQUEADO",
      "BAIXE O PROJECT REX E SOLTE A PASTA OU O ARQUIVO AQUI" },
};
const s32 MOD_COUNT = (s32)(sizeof kMods / sizeof kMods[0]);

static void mod_dir(const char *id, char *out, size_t n)
{
    snprintf(out, n, "%s/mods/%s", sm_data_dir(), id);
}

bool mod_installed(const char *id)
{
    char path[512];
    mod_dir(id, path, sizeof path);
    SDL_PathInfo pi;
    // installed when the mod's folder exists (and is a directory)
    return SDL_GetPathInfo(path, &pi) && pi.type == SDL_PATHTYPE_DIRECTORY;
}

// Normalise a name for matching: lowercase, drop spaces/hyphens/underscores,
// strip the extension. "Project REX", "project-rex", "project_rex" all match "project_rex".
static void normalize_name(const char *name, char *out, size_t n)
{
    size_t j = 0;
    for (size_t i = 0; name[i] && j < n - 1; i++) {
        char c = name[i];
        if (c == ' ' || c == '-' || c == '_') continue;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        out[j++] = c;
    }
    out[j] = 0;
    char *dot = strrchr(out, '.');
    if (dot) *dot = 0;
}

static bool path_is_dir(const char *path)
{
    SDL_PathInfo pi;
    return SDL_GetPathInfo(path, &pi) && pi.type == SDL_PATHTYPE_DIRECTORY;
}

static bool path_is_file(const char *path)
{
    SDL_PathInfo pi;
    return SDL_GetPathInfo(path, &pi) && pi.type == SDL_PATHTYPE_FILE;
}

static bool copy_file(const char *src, const char *dst)
{
    FILE *in = fopen(src, "rb");
    if (!in) return false;
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return false; }
    bool ok = true;
    u8 buf[65536];
    size_t r;
    while ((r = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, r, out) != r) { ok = false; break; }
    fclose(in);
    fclose(out);
    return ok;
}

// Recursively copy directory `src` into `dst` (dst is created if needed).
static bool copy_dir(const char *src, const char *dst)
{
    SDL_CreateDirectory(dst);
    DIR *d = opendir(src);
    if (!d) return false;
    bool ok = true;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char sp[1024], dp[1024];
        snprintf(sp, sizeof sp, "%s/%s", src, e->d_name);
        snprintf(dp, sizeof dp, "%s/%s", dst, e->d_name);
        if (path_is_dir(sp)) {
            if (!copy_dir(sp, dp)) { ok = false; break; }
        } else if (path_is_file(sp)) {
            if (!copy_file(sp, dp)) { ok = false; break; }
        }
    }
    closedir(d);
    return ok;
}

// Find which known mod id matches `name` (normalized). Returns index or -1.
static s32 find_mod_by_name(const char *name)
{
    char norm[260];
    normalize_name(name, norm, sizeof norm);
    for (s32 i = 0; i < MOD_COUNT; i++) {
        char kn[64];
        normalize_name(kMods[i].id, kn, sizeof kn);
        if (strcmp(norm, kn) == 0) return i;
    }
    return -1;
}

// Install a single file whose stem matches a known mod id.
static bool install_mod_file(const char *path, char *err, size_t errlen)
{
    char base[260];
    {
        const char *b = strrchr(path, '/');
        const char *b2 = strrchr(path, '\\');
        b = (b2 > b) ? b2 : b;
        b = b ? b + 1 : path;
        snprintf(base, sizeof base, "%s", b);
    }
    s32 found = find_mod_by_name(base);
    if (found < 0) { if (err && errlen) snprintf(err, errlen, "%s: not a mod file", path); return false; }
    char dst[512];
    mod_dir(kMods[found].id, dst, sizeof dst);
    SDL_CreateDirectory(dst);
    char out[1024];
    snprintf(out, sizeof out, "%s/%s", dst, base);
    if (!copy_file(path, out)) { if (err && errlen) snprintf(err, errlen, "%s: could not write", out); return false; }
    return true;
}

// Drop `path` onto the mods screen. When its name (file or folder) names a known mod, it is copied
// into data/mods/<id>/ and the mod unlocks. Folders are copied recursively.
bool mods_drop_file(const char *path, char *err, size_t errlen)
{
    if (!path || !path[0]) { if (err && errlen) snprintf(err, errlen, "no file"); return false; }

    // base name of the dropped item
    char base[260];
    {
        const char *b = strrchr(path, '/');
        const char *b2 = strrchr(path, '\\');
        b = (b2 > b) ? b2 : b;
        b = b ? b + 1 : path;
        snprintf(base, sizeof base, "%s", b);
    }
    s32 found = find_mod_by_name(base);
    if (found < 0) { if (err && errlen) snprintf(err, errlen, "%s: not a mod", path); return false; }

    char dst[512];
    mod_dir(kMods[found].id, dst, sizeof dst);
    SDL_CreateDirectory(dst);

    bool ok;
    if (path_is_dir(path)) {
        ok = copy_dir(path, dst);
        if (!ok && err && errlen) snprintf(err, errlen, "%s: could not copy", path);
    } else {
        char out[1024];
        snprintf(out, sizeof out, "%s/%s", dst, base);
        ok = copy_file(path, out);
        if (!ok && err && errlen) snprintf(err, errlen, "%s: could not write", out);
    }
    return ok;
}
