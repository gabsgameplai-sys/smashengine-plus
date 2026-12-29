// mods.c — installing mods by drag & drop (see mods.h).
#include "shell.h"
#include "mods.h"
#include "sm_path.h"   // sm_data_dir
#include <stdio.h>
#include <string.h>
#include <dirent.h>

const Mod kMods[] = {
    { "project_rex", "PROJECT REX",
      "PROJECT REX — BLOQUEADO",
      "PROJECT REX — DESBLOQUEADO",
      "BAIXE O PROJECT REX E SOLTE O ARQUIVO OU SUA PASTA AQUI" },
};
const s32 MOD_COUNT = (s32)(sizeof kMods / sizeof kMods[0]);

static void mod_path(const char *id, char *out, size_t n)
{
    snprintf(out, n, "%s/mods/%s.zip", sm_data_dir(), id);
}

bool mod_installed(const char *id)
{
    char path[512];
    mod_path(id, path, sizeof path);
    SDL_PathInfo pi;
    return SDL_GetPathInfo(path, &pi) && pi.type == SDL_PATHTYPE_FILE;
}

static bool write_file(const char *path, const void *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, len, f) == len;
    fclose(f);
    return ok;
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
    // strip extension
    char *dot = strrchr(out, '.');
    if (dot) *dot = 0;
}

// Install a single file whose stem matches a known mod id.
static bool install_mod_file(const char *path, char *err, size_t errlen)
{
    char name[260];
    {
        const char *base = strrchr(path, '/');
        const char *b2 = strrchr(path, '\\');
        base = (b2 > base) ? b2 : base;
        base = base ? base + 1 : path;
        snprintf(name, sizeof name, "%s", base);
    }
    char norm[260];
    normalize_name(name, norm, sizeof norm);
    s32 found = -1;
    for (s32 i = 0; i < MOD_COUNT; i++) {
        char kn[64];
        normalize_name(kMods[i].id, kn, sizeof kn);
        if (strcmp(norm, kn) == 0) { found = (s32)i; break; }
    }
    if (found < 0) { if (err && errlen) snprintf(err, errlen, "%s: not a mod file", path); return false; }
    char dir[512];
    snprintf(dir, sizeof dir, "%s/mods", sm_data_dir());
    SDL_CreateDirectory(dir);   // ignore failure: the folder may already exist
    char out[512];
    mod_path(kMods[found].id, out, sizeof out);
    size_t len = 0;
    void *data = SDL_LoadFile(path, &len);
    if (!data) { if (err && errlen) snprintf(err, errlen, "%s: could not read", path); return false; }
    bool ok = write_file(out, data, len);
    SDL_free(data);
    if (!ok) { if (err && errlen) snprintf(err, errlen, "%s: could not write", out); return false; }
    return true;
}

// Drop `path` onto the mods screen. When it is a file or folder whose contents name a known mod,
// copy that file into data/mods/<id>.zip and unlock the mod.
bool mods_drop_file(const char *path, char *err, size_t errlen)
{
    if (!path || !path[0]) { if (err && errlen) snprintf(err, errlen, "no file"); return false; }
    SDL_PathInfo pi;
    if (SDL_GetPathInfo(path, &pi) && pi.type == SDL_PATHTYPE_DIRECTORY) {
        // a folder: look inside for a file whose stem matches a known mod
        DIR *d = opendir(path);
        if (!d) { if (err && errlen) snprintf(err, errlen, "%s: could not open folder", path); return false; }
        struct dirent *e;
        bool installed = false;
        char first_err[256] = { 0 };
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.') continue;
            char full[1024];
            snprintf(full, sizeof full, "%s/%s", path, e->d_name);
            SDL_PathInfo ei;
            if (!SDL_GetPathInfo(full, &ei) || ei.type != SDL_PATHTYPE_FILE) continue;
            if (install_mod_file(full, first_err, sizeof first_err)) { installed = true; break; }
        }
        closedir(d);
        if (installed) return true;
        if (err && errlen) snprintf(err, errlen, "%s: no mod file inside", first_err[0] ? first_err : path);
        return false;
    }
    // a single file
    return install_mod_file(path, err, errlen);
}
