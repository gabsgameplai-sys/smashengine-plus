// nightpool.c — see nightpool.h.
#include "nightpool.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "sm_path.h"

static u32 s_version = 1;
static const SongLib *s_lib;
static char s_play_ref[NIGHT_NAME_MAX], s_play_path[1300];
static u32 s_reroll;   // nightpool_reroll's count (0 in live play)
static const char *const kSub[NIGHT_KINDS] = { "images", "jingles" };

const char *nightpool_kind_name(s32 kind) { return kind == NIGHT_IMAGE ? "image" : kind == NIGHT_JINGLE ? "jingle" : "?"; }
u32 nightpool_version(void) { return s_version; }
void nightpool_touch(void) { s_version++; }

static const char *root(void)
{
    static char b[1024];
    sm_night_path("victory/night", b, sizeof b);   // (the night pack's: sm_path.h)
    return b;
}

const char *nightpool_dir(s32 kind)
{
    static char b[NIGHT_KINDS][1024];
    if (kind < 0 || kind >= NIGHT_KINDS) return "";
    snprintf(b[kind], sizeof b[kind], "%s/%s", root(), kSub[kind]);
    return b[kind];   // (made by nightpool_import only: a shipped app's data/ has neither folder and is never written)
}

static bool ext_is(const char *name, const char *const *exts)
{
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    for (; *exts; exts++)
        if (!SDL_strcasecmp(dot + 1, *exts)) return true;
    return false;
}
static const char *const kImageExt[] = { "png", "jpg", "jpeg", "bmp", "tga", NULL };
static bool is_mask_name(const char *name) { const size_t n = strlen(name); return n > 9 && !SDL_strcasecmp(name + n - 9, ".mask.png"); }
static const char *const kJingleExt[] = { "wav", "mp3", "ogg", "opus", NULL };

static s32 kind_of(const char *name)
{
    return ext_is(name, kImageExt) && !is_mask_name(name) ? NIGHT_IMAGE : ext_is(name, kJingleExt) ? NIGHT_JINGLE : -1;
}

// night.toml: `off = "<kind>/<file>"` lines (the switched-off files).
static char *off_text(void)
{
    char p[1100];
    snprintf(p, sizeof p, "%s/night.toml", root());
    size_t n = 0;
    return (char *)SDL_LoadFile(p, &n);
}

static bool is_off(const char *text, s32 kind, const char *name)
{
    if (!text) return false;
    char want[NIGHT_NAME_MAX + 32];
    snprintf(want, sizeof want, "off = \"%s/%s\"", kSub[kind], name);
    for (const char *l = text; l && *l;) {
        const char *e = strchr(l, '\n');
        const size_t len = e ? (size_t)(e - l) : strlen(l);
        if (len == strlen(want) && !strncmp(l, want, len)) return true;
        l = e ? e + 1 : NULL;
    }
    return false;
}

static int cmp_entry(const void *a, const void *b) { return strcmp(((const NightEntry *)a)->name, ((const NightEntry *)b)->name); }

s32 nightpool_list(s32 kind, NightEntry *out, s32 max)
{
    if (kind < 0 || kind >= NIGHT_KINDS) return 0;
    int n = 0;
    char **names = SDL_GlobDirectory(nightpool_dir(kind), "*", 0, &n);
    char *off = off_text();
    s32 k = 0;
    for (int i = 0; names && i < n && k < max; i++) {
        if (kind_of(names[i]) != kind || strlen(names[i]) >= NIGHT_NAME_MAX) continue;
        snprintf(out[k].name, sizeof out[k].name, "%s", names[i]);
        out[k].on = !is_off(off, kind, names[i]);
        k++;
    }
    SDL_free(off);
    SDL_free(names);
    qsort(out, (size_t)k, sizeof *out, cmp_entry);
    return k;
}

static u32 mix32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}

void nightpool_reroll(void) { s_reroll++, s_version++; }

u32 nightpool_reroll_count(void) { return s_reroll; }

bool nightpool_pick(s32 kind, u32 session_seed, u32 match_count, u32 scene, char *out, size_t n)
{
    return nightpool_pick_if(kind, session_seed, match_count, scene, NULL, NULL, out, n);
}

bool nightpool_pick_if(s32 kind, u32 session_seed, u32 match_count, u32 scene, bool (*allow)(const char *name, void *user), void *user, char *out, size_t n)
{
    static NightEntry e[NIGHT_MAX];
    const s32 cnt = nightpool_list(kind, e, NIGHT_MAX);
    s32 on[NIGHT_MAX], non = 0;
    for (s32 i = 0; i < cnt; i++)
        if (e[i].on && (!allow || allow(e[i].name, user))) on[non++] = i;
    if (!non) return false;
    const u32 h = mix32(session_seed * 0x9E3779B1u ^ mix32(match_count + 1u) ^ (u32)(kind + 1) * 0x85EBCA6Bu ^ mix32(scene * 0xC2B2AE35u + 7u) ^
                        mix32(s_reroll * 0x27D4EB2Fu + 3u));
    snprintf(out, n, "%s/%s", nightpool_dir(kind), e[on[h % (u32)non]].name);
    return true;
}

void nightpool_set_songlib(const SongLib *lib) { s_lib = lib; }
const SongLib *nightpool_songlib(void) { return s_lib; }
bool nightpool_song_art_path(const char *ref, char *path, size_t n)
{
    const SongLibSong *so = nightpool_jingle_song(ref);
    if (!so || !so->art[0]) return false;
    theme_lib_path(s_lib->dir, so->art, path, n);   // (the night pack's copy when the content folder lacks it)
    return true;
}
bool nightpool_is_song_ref(const char *ref) { return !strncmp(ref, "song:", 5) && ref[5]; }
const SongLibSong *nightpool_jingle_song(const char *ref) { return s_lib && nightpool_is_song_ref(ref) ? theme_songlib_song(s_lib, ref + 5) : NULL; }

bool nightpool_jingle_path(const char *ref, char *path, size_t n)
{
    if (nightpool_is_song_ref(ref)) {
        const SongLibSong *so = nightpool_jingle_song(ref);
        if (!so || !so->file[0]) return false;
        theme_lib_path(s_lib->dir, so->file, path, n);   // (the night pack's copy when the content folder lacks it)
    } else {
        if (!ref[0] || strchr(ref, '/')) return false;
        snprintf(path, n, "%s/%s", nightpool_dir(NIGHT_JINGLE), ref);
    }
    SDL_PathInfo pi;
    return SDL_GetPathInfo(path, &pi) && pi.type == SDL_PATHTYPE_FILE;
}

bool nightpool_pick_jingle_if(u32 session_seed, u32 match_count, bool (*allow)(const char *ref, void *user), bool (*named)(const char *ref, void *user),
                              void *user, char *ref, size_t nref, char *path, size_t npath)
{
    static NightEntry e[NIGHT_MAX];
    static char cand[NIGHT_MAX + SONGLIB_MAX][NIGHT_NAME_MAX];
    s32 non = 0;
    const s32 cnt = nightpool_list(NIGHT_JINGLE, e, NIGHT_MAX);
    for (s32 i = 0; i < cnt; i++)
        if (e[i].on && (!allow || allow(e[i].name, user))) snprintf(cand[non++], NIGHT_NAME_MAX, "%s", e[i].name);
    for (s32 i = 0; s_lib && named && i < s_lib->nsongs; i++) {
        char r[NIGHT_NAME_MAX];
        snprintf(r, sizeof r, "song:%s", s_lib->songs[i].id);
        char p[1300];
        if (named(r, user) && (!allow || allow(r, user)) && nightpool_jingle_path(r, p, sizeof p)) snprintf(cand[non++], NIGHT_NAME_MAX, "%s", r);
    }
    if (!non) return false;
    // (the same draw as nightpool_pick_if's: with no library song named, the same file as before)
    const u32 h = mix32(session_seed * 0x9E3779B1u ^ mix32(match_count + 1u) ^ (u32)(NIGHT_JINGLE + 1) * 0x85EBCA6Bu ^ mix32(0u * 0xC2B2AE35u + 7u) ^
                        mix32(s_reroll * 0x27D4EB2Fu + 3u));
    const char *pick = cand[h % (u32)non];
    snprintf(ref, nref, "%s", pick);
    return nightpool_jingle_path(pick, path, npath);
}

void nightpool_jingle_set(const char *ref, const char *path)
{
    snprintf(s_play_ref, sizeof s_play_ref, "%s", ref ? ref : "");
    snprintf(s_play_path, sizeof s_play_path, "%s", path ? path : "");
}
bool nightpool_jingle_ref(char *ref, size_t nref, char *path, size_t npath)
{
    if (!s_play_ref[0]) return false;
    snprintf(ref, nref, "%s", s_play_ref);
    snprintf(path, npath, "%s", s_play_path);
    return true;
}

bool nightpool_import(const char *path, s32 *kind, char *err, size_t errlen)
{
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    const s32 k = kind_of(base);
    if (k < 0) return snprintf(err, errlen, "%s: not an image (png, jpg, bmp, tga) or a jingle (wav, mp3, ogg, opus)", base), false;
    size_t len = 0;
    void *b = SDL_LoadFile(path, &len);
    if (!b) return snprintf(err, errlen, "can't read %s", path), false;
    char dst[1300];
    SDL_CreateDirectory(nightpool_dir(k));
    snprintf(dst, sizeof dst, "%s/%s", nightpool_dir(k), base);
    const bool ok = SDL_SaveFile(dst, b, len);
    SDL_free(b);
    if (!ok) return snprintf(err, errlen, "can't write %s", dst), false;
    if (kind) *kind = k;
    s_version++;
    return true;
}

bool nightpool_remove(s32 kind, const char *name)
{
    if (kind < 0 || kind >= NIGHT_KINDS || !name[0] || strchr(name, '/')) return false;
    char p[1300];
    snprintf(p, sizeof p, "%s/%s", nightpool_dir(kind), name);
    const bool ok = SDL_RemovePath(p);
    nightpool_set_on(kind, name, true);   // (no stale switch left behind)
    s_version++;
    return ok;
}

void nightpool_set_on(s32 kind, const char *name, bool on)
{
    if (kind < 0 || kind >= NIGHT_KINDS) return;
    char *old = off_text();
    char line[NIGHT_NAME_MAX + 32];
    snprintf(line, sizeof line, "off = \"%s/%s\"", kSub[kind], name);
    // the file again without this file's line, then the line when it's switched off
    size_t cap = (old ? strlen(old) : 0) + sizeof line + 128, used = 0;
    char *t = malloc(cap);
    if (!t) {
        SDL_free(old);
        return;
    }
    used += (size_t)snprintf(t, cap, "# the night victory screen's pool: the files switched off (nightpool.c)\n");
    for (const char *l = old; l && *l;) {
        const char *e = strchr(l, '\n');
        const size_t len = e ? (size_t)(e - l) : strlen(l);
        if (len && l[0] != '#' && !(len == strlen(line) && !strncmp(l, line, len)) && used + len + 2 < cap) memcpy(t + used, l, len), used += len, t[used++] = '\n';
        l = e ? e + 1 : NULL;
    }
    if (!on && used + strlen(line) + 2 < cap) used += (size_t)snprintf(t + used, cap - used, "%s\n", line);
    char p[1100];
    snprintf(p, sizeof p, "%s/night.toml", root());
    SDL_SaveFile(p, t, used);
    free(t);
    SDL_free(old);
    s_version++;
}
