// mods.c — installing mods by drag & drop (see mods.h).
#include "shell.h"
#include "mods.h"
#include "sm_path.h"   // sm_data_dir
#include <stdio.h>
#include <string.h>

const Mod kMods[] = {
    { "project_rex", "PROJECT REX",
      "PROJECT REX — BLOQUEADO",
      "PROJECT REX — DESBLOQUEADO",
      "BAIXE O PROJECT REX E SOLTE O ARQUIVO AQUI" },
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

// Drop `path` onto the mods screen. When its stem names a known mod, copy it into data/mods/<id>.zip.
bool mods_drop_file(const char *path, char *err, size_t errlen)
{
    if (!path || !path[0]) { if (err && errlen) snprintf(err, errlen, "no file"); return false; }
    // the file's name, lowercased, without its directory and extension
    char name[260];
    {
        const char *base = strrchr(path, '/');
        const char *b2 = strrchr(path, '\\');
        base = (b2 > base) ? b2 : base;
        base = base ? base + 1 : path;
        s32 i = 0;
        while (base[i] && i < (s32)sizeof name - 1) {
            char c = base[i];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            name[i++] = c;
        }
        name[i] = 0;
        char *dot = strrchr(name, '.');
        if (dot) *dot = 0;
    }
    s32 found = -1;
    for (s32 i = 0; i < MOD_COUNT; i++)
        if (strcmp(name, kMods[i].id) == 0) { found = i; break; }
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
