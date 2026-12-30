// nightplaylist.c — see nightplaylist.h.
#include "nightplaylist.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "sm_path.h"

static NpPlaylist s_pl[NP_MAX_PLAYLISTS];
static s32 s_n;
static bool s_loaded;

static const char *file_path(void)
{
    static char b[1100];
    char d[1024];
    snprintf(b, sizeof b, "%s/playlists.toml", sm_night_path("victory/night", d, sizeof d));   // (the night pack's: sm_path.h)
    return b;
}

static bool quoted(const char *l, char *out, size_t n)
{
    const char *q0 = strchr(l, '"'), *q1 = q0 ? strrchr(q0 + 1, '"') : NULL;
    if (!q0 || !q1 || q1 <= q0 + 1 || (size_t)(q1 - q0 - 1) >= n) return false;
    snprintf(out, n, "%.*s", (int)(q1 - q0 - 1), q0 + 1);
    return true;
}

static void load(void)
{
    s_loaded = true;
    s_n = 0;
    memset(s_pl, 0, sizeof s_pl);
    size_t len = 0;
    char *t = (char *)SDL_LoadFile(file_path(), &len);
    if (!t) return;
    NpPlaylist *cur = NULL;
    for (char *l = t; l && *l;) {
        char *e = strchr(l, '\n');
        if (e) *e = 0;
        while (*l == ' ' || *l == '\t') l++;
        if (!strncmp(l, "[[playlist]]", 12)) {
            cur = s_n < NP_MAX_PLAYLISTS ? &s_pl[s_n++] : NULL;
            if (cur) snprintf(cur->name, sizeof cur->name, "playlist %d", (int)s_n), cur->weight = 1.0F;
        } else if (cur && !strncmp(l, "name", 4)) {
            quoted(l, cur->name, sizeof cur->name);
        } else if (cur && !strncmp(l, "weight", 6)) {
            const char *eq = strchr(l, '=');
            if (eq) cur->weight = SDL_max(0.0F, (f32)atof(eq + 1));
        } else if (cur && !strncmp(l, "pictures", 8)) {
            const char *eq = strchr(l, '=');
            if (eq) cur->pictures = SDL_clamp(atoi(eq + 1), 0, 64);
        } else if (cur && !strncmp(l, "image", 5) && cur->nimages < NP_MAX_IMAGES) {
            if (quoted(l, cur->images[cur->nimages], NIGHT_NAME_MAX)) cur->nimages++;
        } else if (cur && !strncmp(l, "jingle", 6) && cur->njingles < NP_MAX_JINGLES) {
            if (quoted(l, cur->jingles[cur->njingles], NIGHT_NAME_MAX)) cur->njingles++;
        }
        l = e ? e + 1 : NULL;
    }
    SDL_free(t);
}

s32 nightpl_count(void)
{
    if (!s_loaded) load();
    return s_n;
}
NpPlaylist *nightpl_get(s32 i)
{
    nightpl_count();
    return i >= 0 && i < s_n ? &s_pl[i] : NULL;
}
s32 nightpl_add(const char *name)
{
    if (nightpl_count() >= NP_MAX_PLAYLISTS) return -1;
    NpPlaylist *p = &s_pl[s_n];
    memset(p, 0, sizeof *p);
    snprintf(p->name, sizeof p->name, "%s", name && name[0] ? name : "new playlist");
    p->weight = 1.0F;
    return s_n++;
}
void nightpl_remove(s32 i)
{
    if (i < 0 || i >= nightpl_count()) return;
    for (s32 k = i; k + 1 < s_n; k++) s_pl[k] = s_pl[k + 1];
    memset(&s_pl[--s_n], 0, sizeof s_pl[0]);
}

void nightpl_save(void)
{
    nightpl_count();
    FILE *f = fopen(file_path(), "w");
    if (!f) {
        SDL_Log("nightplaylist: can't write %s", file_path());
        return;
    }
    fprintf(f, "# the night picture's image playlists (nightplaylist.c): one is picked per match by weight; each lists its images (none: every\n"
               "# switched-on one), the KO scenes it cycles (pictures, 0: all) and the jingles it may play (none: any)\n");
    for (s32 i = 0; i < s_n; i++) {
        const NpPlaylist *p = &s_pl[i];
        fprintf(f, "\n[[playlist]]\nname = \"%s\"\nweight = %g\npictures = %d\n", p->name, (double)p->weight, (int)p->pictures);
        for (s32 k = 0; k < p->nimages; k++) fprintf(f, "image = \"%s\"\n", p->images[k]);
        for (s32 k = 0; k < p->njingles; k++) fprintf(f, "jingle = \"%s\"\n", p->jingles[k]);
    }
    fclose(f);
    nightpool_touch();
}

bool nightpl_entry_split(const char *entry, char *file, size_t n, s32 *crop)
{
    snprintf(file, n, "%s", entry);
    char *h = strrchr(file, '#');
    if (crop) *crop = 0;
    if (!h || h[1] < '0' || h[1] > '9') return false;
    if (crop) *crop = atoi(h + 1);
    *h = 0;
    return true;
}

bool nightpl_has_image(const NpPlaylist *p, const char *name)
{
    if (!p || !p->nimages) return true;
    for (s32 k = 0; k < p->nimages; k++) {
        char f[NIGHT_NAME_MAX];
        nightpl_entry_split(p->images[k], f, sizeof f, NULL);
        if (!strcmp(f, name)) return true;
    }
    return false;
}
bool nightpl_has_jingle(const NpPlaylist *p, const char *name)
{
    if (!p || !p->njingles) return true;
    for (s32 k = 0; k < p->njingles; k++)
        if (!strcmp(p->jingles[k], name)) return true;
    return false;
}

static u32 mix32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}

static bool image_only(const char *name)   // the image's sidecar keeps it out of the "every image" lists
{
    NpImage im;
    return nightpl_image_load(name, &im) && im.only;
}
static bool image_on_list(const NpPlaylist *p)   // can this playlist show: one of its images is there and switched on
{
    static NightEntry e[NIGHT_MAX];
    const s32 n = nightpool_list(NIGHT_IMAGE, e, NIGHT_MAX);
    for (s32 i = 0; i < n; i++)
        if (e[i].on && nightpl_has_image(p, e[i].name) && (p->nimages || !image_only(e[i].name))) return true;
    return false;
}

const NpPlaylist *nightpl_pick(u32 seed, u32 match_count)
{
    static NpPlaylist implicit;
    nightpl_count();
    f32 sum = 0.0F;
    bool ok[NP_MAX_PLAYLISTS];
    for (s32 i = 0; i < s_n; i++) ok[i] = s_pl[i].weight > 0.0F && image_on_list(&s_pl[i]), sum += ok[i] ? s_pl[i].weight : 0.0F;
    if (sum <= 0.0F) {
        memset(&implicit, 0, sizeof implicit);
        snprintf(implicit.name, sizeof implicit.name, "(all images)");
        implicit.weight = 1.0F;
        return &implicit;
    }
    const u32 h = mix32(seed * 0x9E3779B1u ^ mix32(match_count + 23u) ^ mix32(nightpool_reroll_count() * 0x27D4EB2Fu + 9u) ^ 0x71A7B00Cu);
    f32 x = (f32)(h >> 8) / 16777216.0F * sum;
    for (s32 i = 0; i < s_n; i++) {
        if (!ok[i]) continue;
        if (x < s_pl[i].weight) return &s_pl[i];
        x -= s_pl[i].weight;
    }
    for (s32 i = s_n - 1; i >= 0; i--)
        if (ok[i]) return &s_pl[i];
    return &implicit;
}

typedef struct { const NpPlaylist *p; } ImgAllow;
static bool img_allow(const char *name, void *user)
{
    const NpPlaylist *p = ((ImgAllow *)user)->p;
    return nightpl_has_image(p, name) && (p->nimages || !image_only(name));
}

static u32 name_hash(const char *s)
{
    u32 h = 2166136261u;
    for (; *s; s++) h = (h ^ (u8)*s) * 16777619u;
    return h;
}

// A playlist that lists entries picks among them (a file's crops are separate entries), spreading the screen's scenes over different ones:
// a scene's entry is remembered (so a rebuilt shot keeps its picture) and a later scene skips the entries the earlier ones took.
bool nightpl_pick_image(const NpPlaylist *p, u32 seed, u32 match_count, u32 scene, char *path, size_t n, char *name, size_t nn)
{
    if (!p->nimages) {
        ImgAllow a = { p };
        if (!nightpool_pick_if(NIGHT_IMAGE, seed, match_count, scene, img_allow, &a, path, n)) return false;
        const char *b = strrchr(path, '/');
        if (name) snprintf(name, nn, "%s", b ? b + 1 : path);
        return true;
    }
    static NightEntry e[NIGHT_MAX];
    const s32 cnt = nightpool_list(NIGHT_IMAGE, e, NIGHT_MAX);
    s32 cand[NP_MAX_IMAGES], nc = 0;
    for (s32 k = 0; k < p->nimages; k++) {
        char f[NIGHT_NAME_MAX];
        nightpl_entry_split(p->images[k], f, sizeof f, NULL);
        for (s32 i = 0; i < cnt; i++)
            if (e[i].on && !strcmp(e[i].name, f)) {
                cand[nc++] = k;
                break;
            }
    }
    if (!nc) return false;
    static u32 key = 0, scenes[64];
    static s32 chosen[64], ns;
    static bool taken[NP_MAX_IMAGES];
    const u32 k2 = mix32(seed * 0x9E3779B1u ^ mix32(match_count + 11u) ^ mix32(nightpool_reroll_count() * 0x27D4EB2Fu + 5u) ^ mix32(nightpool_version() + 77u) ^
                         name_hash(p->name) ^ (u32)p->nimages * 0x85EBCA6Bu);
    if (k2 != key) key = k2, ns = 0, memset(taken, 0, sizeof taken);
    s32 pick = -1;
    for (s32 i = 0; i < ns; i++)
        if (scenes[i] == scene) pick = chosen[i];
    if (pick < 0) {
        s32 at = (s32)(mix32(key ^ mix32(scene * 0xC2B2AE35u + 13u)) % (u32)nc);
        for (s32 t = 0; t < nc && taken[cand[at]]; t++) at = (at + 1) % nc;   // (all taken: repeats)
        if (taken[cand[at]]) memset(taken, 0, sizeof taken);
        pick = cand[at];
        taken[pick] = true;
        if (ns < 64) scenes[ns] = scene, chosen[ns++] = pick;
    }
    char f[NIGHT_NAME_MAX];
    nightpl_entry_split(p->images[pick], f, sizeof f, NULL);
    snprintf(path, n, "%s/%s", nightpool_dir(NIGHT_IMAGE), f);
    if (name) snprintf(name, nn, "%s", p->images[pick]);
    return true;
}

// --- sidecars ---------------------------------------------------------------------------------------------------------------------

static void stem_of(const char *entry, char *out, size_t n)   // "EQ079.JPG#2" -> "EQ079.crop2"
{
    char f[NIGHT_NAME_MAX];
    s32 crop = 0;
    nightpl_entry_split(entry, f, sizeof f, &crop);
    char *dot = strrchr(f, '.');
    if (dot) *dot = 0;
    if (crop) snprintf(out, n, "%s.crop%d", f, (int)crop);
    else snprintf(out, n, "%s", f);
}
static void sidecar_path(const char *name, const char *suffix, char *out, size_t n)
{
    char st[NIGHT_NAME_MAX];
    stem_of(name, st, sizeof st);
    snprintf(out, n, "%s/%s%s", nightpool_dir(NIGHT_IMAGE), st, suffix);
}
void nightpl_mask_path(const char *name, char *out, size_t n) { sidecar_path(name, ".mask.png", out, n); }

bool nightpl_image_load(const char *name, NpImage *o)
{
    memset(o, 0, sizeof *o);
    o->bx = o->by = 0.5F, o->bscale = 1.0F, o->bump = true;
    char p[1400];
    sidecar_path(name, ".toml", p, sizeof p);
    size_t len = 0;
    char *t = (char *)SDL_LoadFile(p, &len);
    if (!t) return false;
    int sec = 0;   // 1 bounds, 2 camera, 3 crop
    for (char *l = t; l && *l;) {
        char *e = strchr(l, '\n');
        if (e) *e = 0;
        while (*l == ' ' || *l == '\t') l++;
        const char *eq = strchr(l, '=');
        const f32 v = eq ? (f32)atof(eq + 1) : 0.0F;
        if (*l == '[') sec = !strncmp(l, "[bounds]", 8) ? 1 : !strncmp(l, "[camera]", 8) ? 2 : !strncmp(l, "[crop]", 6) ? 3 : 0;
        else if (sec == 1 && !strncmp(l, "x", 1) && eq) o->bx = v, o->has_bounds = true;
        else if (sec == 1 && !strncmp(l, "y", 1) && eq) o->by = v, o->has_bounds = true;
        else if (sec == 1 && !strncmp(l, "scale", 5) && eq) o->bscale = SDL_clamp(v, 0.05F, 2.0F), o->has_bounds = true;
        else if (sec == 3 && !strncmp(l, "x", 1) && eq) o->cx = SDL_clamp(v, 0.0F, 1.0F), o->has_crop = true;
        else if (sec == 3 && !strncmp(l, "y", 1) && eq) o->cy = SDL_clamp(v, 0.0F, 1.0F), o->has_crop = true;
        else if (sec == 3 && !strncmp(l, "w", 1) && eq) o->cw = SDL_clamp(v, 0.05F, 1.0F), o->has_crop = true;
        else if (sec == 2 && !strncmp(l, "yaw", 3) && eq) o->yaw = v;
        else if (sec == 2 && !strncmp(l, "pitch", 5) && eq) o->pitch = v;
        else if (!strncmp(l, "only_playlists", 14)) o->only = eq && strstr(eq, "true");
        else if (!strncmp(l, "render", 6)) {
            char r[16] = "";
            if (strchr(l, '"') && strstr(l, "normal")) snprintf(r, sizeof r, "normal");
            o->bump = strcmp(r, "normal") != 0;
        }
        l = e ? e + 1 : NULL;
    }
    SDL_free(t);
    return true;
}

bool nightpl_image_save(const char *name, const NpImage *in)
{
    char p[1400];
    sidecar_path(name, ".toml", p, sizeof p);
    FILE *f = fopen(p, "w");
    if (!f) return false;
    fprintf(f, "# night picture sidecar for %s (nightplaylist.c): the fighters' bounds box (centre x y and size as fractions of the 4:3 picture),\n"
               "# the snapshot camera's offset from the shot's own (degrees) and the fighters' render (\"normal\" or \"bump\")\n"
               "render = \"%s\"\n",
            name, in->bump ? "bump" : "normal");
    if (in->only) fprintf(f, "only_playlists = true\n");
    if (in->has_bounds) fprintf(f, "\n[bounds]\nx = %g\ny = %g\nscale = %g\n", (double)in->bx, (double)in->by, (double)in->bscale);
    if (in->has_crop) fprintf(f, "\n[crop]\nx = %g\ny = %g\nw = %g\n", (double)in->cx, (double)in->cy, (double)in->cw);
    fprintf(f, "\n[camera]\nyaw = %g\npitch = %g\n", (double)in->yaw, (double)in->pitch);
    fclose(f);
    nightpool_touch();
    return true;
}
