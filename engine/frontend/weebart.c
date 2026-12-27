// weebart.c — see weebart.h.
#include "weebart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "sm_cache.h"
#include "sm_filepack.h"
#include "weebcut.h"

static WeebArt s_art[WEEB_MAX];
static int s_n;
static char s_dir[512];
static const Manifest *s_mf;   // the roster: who wears a picture (weebart_set_manifest); NULL: everyone with an entry

// `key = "text"` / `key = 123` on a line: the value's text (unquoted, `\"` and `\\` undone).
static bool kv(const char *line, char *key, size_t kn, char *val, size_t vn)
{
    while (*line == ' ' || *line == '\t') line++;
    size_t k = 0;
    while (*line && *line != '=' && *line != ' ' && *line != '\t' && k + 1 < kn) key[k++] = *line++;
    key[k] = 0;
    while (*line == ' ' || *line == '\t') line++;
    if (*line != '=' || !key[0] || key[0] == '#') return false;
    line++;
    while (*line == ' ' || *line == '\t') line++;
    size_t v = 0;
    if (*line == '"') {
        for (line++; *line && *line != '"' && v + 1 < vn; line++) {
            if (*line == '\\' && line[1]) line++;
            val[v++] = *line;
        }
    } else {
        while (*line && *line != '\n' && *line != '\r' && *line != ' ' && *line != '#' && v + 1 < vn) val[v++] = *line++;
    }
    val[v] = 0;
    return true;
}

// (loose, or in the pack a shipped bundle keeps the folder's pictures in: sm_filepack.h)
static bool file_ok(const char *path)
{
    u64 size;
    return smfile_stat(path, &size, NULL) && size > 0;
}

// A relative path that stays inside the folder: no "..", not absolute.
static bool inside(const char *rel) { return rel[0] && rel[0] != '/' && !strstr(rel, ".."); }

int weebart_parse(const char *text, const char *dir, WeebArt *out, int max)
{
    int n = 0;
    WeebArt cur;
    memset(&cur, 0, sizeof cur);
    cur.face[0] = cur.face[1] = 0.5f;
    char image[CREDIT_PATH] = "", game[16] = "";
    bool open = false;
    for (const char *p = text ? text : "";; ) {
        char line[512];
        size_t l = 0;
        while (*p && *p != '\n' && l + 1 < sizeof line) line[l++] = *p++;
        line[l] = 0;
        const bool end = !*p;
        if (*p == '\n') p++;
        const bool header = !strncmp(line, "[[art]]", 7);
        if (header || end) {   // the entry before closes: it counts when its game is known, its pictures are there
            if (open && n < max && cur.fighter[0] && cur.kind[0]) {
                bool found = false;
                for (int g = 0; g < MGAME_COUNT; g++)
                    if (!strcmp(game, kManifestGameKeys[g])) cur.game = (ManifestGame)g, found = true;
                char pu[CREDIT_PATH];
                if (found && inside(image) && snprintf(pu, sizeof pu, "%s/%s", dir, image) < (int)sizeof pu && file_ok(pu)) {
                    snprintf(cur.image, sizeof cur.image, "%s", pu);
                    out[n++] = cur;
                }
            }
            memset(&cur, 0, sizeof cur);
            cur.face[0] = cur.face[1] = 0.5f;   // (no face known: the picture's centre)
            image[0] = game[0] = 0;
            open = header;
            if (end) break;
            continue;
        }
        char key[24], val[256];
        if (!open || !kv(line, key, sizeof key, val, sizeof val)) continue;
        if (!strcmp(key, "game")) snprintf(game, sizeof game, "%s", val);
        else if (!strcmp(key, "fighter")) snprintf(cur.fighter, sizeof cur.fighter, "%s", val);
        else if (!strcmp(key, "kind")) snprintf(cur.kind, sizeof cur.kind, "%s", val);
        else if (!strcmp(key, "character")) snprintf(cur.character, sizeof cur.character, "%s", val);
        else if (!strcmp(key, "tag")) snprintf(cur.tag, sizeof cur.tag, "%s", val);
        else if (!strcmp(key, "series")) snprintf(cur.series, sizeof cur.series, "%s", val);
        else if (!strcmp(key, "mal")) cur.mal = atol(val);
        else if (!strcmp(key, "costume")) cur.costume = atoi(val);
        else if (!strcmp(key, "image")) snprintf(image, sizeof image, "%s", val);
    }
    return n;
}

static int parse_faces(const char *text, WeebArt *art, int n, unsigned char src);
int weebart_parse_faces(const char *text, WeebArt *art, int n) { return parse_faces(text, art, n, 1); }
int weebart_parse_faces_fix(const char *text, WeebArt *art, int n) { return parse_faces(text, art, n, 2); }

static int parse_faces(const char *text, WeebArt *art, int n, unsigned char src)
{
    int got = 0;
    for (const char *p = text ? text : ""; *p; ) {
        char line[512];
        size_t l = 0;
        while (*p && *p != '\n' && l + 1 < sizeof line) line[l++] = *p++;
        line[l] = 0;
        while (*p && *p != '\n') p++;   // (an overlong line: its rest skipped)
        if (*p == '\n') p++;
        const char *q = line;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != '"') continue;
        char rel[CREDIT_PATH];
        size_t r = 0;
        for (q++; *q && *q != '"' && r + 1 < sizeof rel; q++) rel[r++] = *q;
        rel[r] = 0;
        if (*q != '"' || !inside(rel)) continue;
        q = strchr(q, '[');
        float b[4];
        if (!q || sscanf(q, "[ %f , %f , %f , %f ]", &b[0], &b[1], &b[2], &b[3]) != 4) continue;
        if (!(b[2] >= 0.0f && b[3] >= 0.0f && b[0] >= 0.0f && b[1] >= 0.0f && b[0] + b[2] <= 1.001f && b[1] + b[3] <= 1.001f)) continue;
        if (b[2] <= 0.0f || b[3] <= 0.0f) b[0] = b[1] = 0.5f, b[2] = b[3] = 0.0f;   // (none found: the centre)
        for (int i = 0; i < n; i++) {   // (the entries' paths are absolute: this one's ends in "/<rel>")
            const size_t il = strlen(art[i].image);
            if (il > r && art[i].image[il - r - 1] == '/' && !strcmp(art[i].image + il - r, rel)) memcpy(art[i].face, b, sizeof b), art[i].face_src = src, got++;
        }
    }
    return got;
}

int weebart_parse_cuts(const char *text, const char *dir, WeebArt *art, int n)
{
    int got = 0;
    for (const char *p = text ? text : ""; *p; ) {
        char line[1024];
        size_t l = 0;
        while (*p && *p != '\n' && l + 1 < sizeof line) line[l++] = *p++;
        line[l] = 0;
        while (*p && *p != '\n') p++;   // (an overlong line: its rest skipped)
        if (*p == '\n') p++;
        const char *q = line;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != '"') continue;
        char rel[CREDIT_PATH], cut[CREDIT_PATH];
        size_t r = 0, c = 0;
        for (q++; *q && *q != '"' && r + 1 < sizeof rel; q++) rel[r++] = *q;
        rel[r] = 0;
        if (*q != '"' || !inside(rel)) continue;
        q = strchr(q + 1, '[');   // ["cut/img/1.mask.png", 0.41]: the cut-out's path, "" none
        if (!q) continue;
        for (q++; *q == ' ' || *q == '\t'; q++) {}
        if (*q != '"') continue;
        for (q++; *q && *q != '"' && c + 1 < sizeof cut; q++) cut[c++] = *q;
        cut[c] = 0;
        if (*q != '"' || !cut[0] || !inside(cut)) continue;   // (kept whole)
        char abs_cut[CREDIT_PATH];
        if (snprintf(abs_cut, sizeof abs_cut, "%s/%s", dir, cut) >= (int)sizeof abs_cut || !file_ok(abs_cut)) continue;
        for (int i = 0; i < n; i++) {   // (the entries' paths are absolute: this one's ends in "/<rel>")
            const size_t il = strlen(art[i].image);
            if (il > r && art[i].image[il - r - 1] == '/' && !strcmp(art[i].image + il - r, rel)) snprintf(art[i].cut, sizeof art[i].cut, "%s", abs_cut), got++;
        }
    }
    return got;
}

static char *read_text(const char *path)   // (loose or packed; NUL-terminated)
{
    size_t len;
    return (char *)smfile_read(path, &len);
}

int weebart_set_dir(const char *dir)
{
    if (!dir) dir = "";
    if (!strcmp(dir, s_dir)) return s_n;
    snprintf(s_dir, sizeof s_dir, "%s", dir);
    s_n = 0;
    if (!dir[0]) return 0;
    char path[640];
    snprintf(path, sizeof path, "%s/art.toml", dir);
    char *buf = read_text(path);   // (no file: no art, no error)
    if (!buf) return 0;
    s_n = weebart_parse(buf, dir, s_art, WEEB_MAX);
    free(buf);
    snprintf(path, sizeof path, "%s/faces.toml", dir);   // (no file: every picture anchored at its centre)
    if ((buf = read_text(path))) weebart_parse_faces(buf, s_art, s_n), free(buf);
    snprintf(path, sizeof path, "%s/faces_fix.toml", dir);   // (the prop studio's hand fixes: over the detector's, kept across its re-runs)
    if ((buf = read_text(path))) weebart_parse_faces_fix(buf, s_art, s_n), free(buf);
    snprintf(path, sizeof path, "%s/cut.toml", dir);   // (no file: every picture drawn whole)
    if ((buf = read_text(path))) weebart_parse_cuts(buf, dir, s_art, s_n), free(buf);
    return s_n;
}

int weebart_count(void) { return s_n; }
const char *weebart_dir(void) { return s_dir; }

bool weebart_set_face(const WeebArt *a, const float face[4], int src)
{
    for (int i = 0; i < s_n; i++)
        if (!strcmp(s_art[i].image, a->image)) {
            memcpy(s_art[i].face, face, sizeof s_art[i].face);
            if (src >= 0) s_art[i].face_src = (unsigned char)src;
        }
    return a >= s_art && a < s_art + s_n;
}

// The entry for a costume: its own, else the fighter's at costume % (how many it has), else none.
static const WeebArt *pick_costume(const WeebArt *const *m, int nm, int costume)
{
    if (!nm) return NULL;
    for (int i = 0; i < nm; i++)
        if (m[i]->costume == costume) return m[i];
    int k = costume < 0 ? 0 : costume % nm;
    const WeebArt *best = NULL;   // (the k-th by costume index)
    for (int i = 0; i < nm; i++) {
        int below = 0;
        for (int j = 0; j < nm; j++) below += m[j]->costume < m[i]->costume;
        if (below == k) best = m[i];
    }
    return best ? best : m[0];
}

void weebart_set_manifest(const Manifest *m) { s_mf = m; }

// The manifest fighter whose picture fighter `i` wears in game g: itself when it is on the roster (playable), the fighter it is a form
// of when that one is (Nana: the Ice Climbers, whose kind is Popo; Wario-Man: Wario), else -1 (no picture: bosses, enemies, Wire Frames,
// Fighting Alloys, Sandbag, Giga Bowser).
static s32 wearer(ManifestGame g, s32 i)
{
    if (i < 0 || !s_mf) return i;
    const ManifestFighter *f = &s_mf->f[i];
    if (f->playable) return i;
    const s32 b = f->forms_of[0] ? manifest_find(s_mf, f->forms_of) : -1;
    return b >= 0 && s_mf->f[b].playable && s_mf->f[b].kind[g][0] ? b : -1;
}

const WeebArt *weebart_find(ManifestGame g, const char *id, int costume)
{
    const WeebArt *m[64];
    int nm = 0;
    if (s_mf && id && (unsigned)g < MGAME_COUNT) {
        const s32 i = manifest_find(s_mf, id), wi = wearer(g, i);
        if (i >= 0 && wi < 0) return NULL;
        if (wi >= 0) id = s_mf->f[wi].id;
    }
    for (int i = 0; id && i < s_n && nm < 64; i++)
        if (s_art[i].game == g && !strcmp(s_art[i].fighter, id)) m[nm++] = &s_art[i];
    return pick_costume(m, nm, costume);
}

const WeebArt *weebart_find_kind(const char *game_key, const char *kind, int costume)
{
    const WeebArt *m[64];
    int nm = 0;
    for (int g = 0; s_mf && game_key && kind && g < MGAME_COUNT; g++) {
        if (strcmp(kManifestGameKeys[g], game_key)) continue;
        const s32 i = manifest_find_kind(s_mf, (ManifestGame)g, kind), wi = wearer((ManifestGame)g, i);
        if (i >= 0 && wi < 0) return NULL;
        if (wi >= 0) kind = s_mf->f[wi].kind[g];
        break;
    }
    for (int i = 0; game_key && kind && i < s_n && nm < 64; i++)
        if (!strcmp(kManifestGameKeys[s_art[i].game], game_key) && !strcmp(s_art[i].kind, kind)) m[nm++] = &s_art[i];
    return pick_costume(m, nm, costume);
}

void weebart_card(const WeebArt *a, CreditCard *c)
{
    memset(c, 0, sizeof *c);
    snprintf(c->title, sizeof c->title, "%s", a->character);
    snprintf(c->image, sizeof c->image, "%s", a->image);
    if (a->series[0]) snprintf(c->lines[c->nlines++], CREDIT_LINE, "%s", a->series);
    snprintf(c->notes, sizeof c->notes, "Character picture from MyAnimeList, shown beside the fighter in the character select and on its shirt (WEEB TRASH theme).");
    if (a->mal > 0) snprintf(c->url[c->nurl++], CREDIT_URL, "https://myanimelist.net/character/%ld", a->mal);
}

unsigned long long weebart_hash(ManifestGame g)
{
    unsigned long long h = sm_cache_mix(0x57454542ull, (unsigned long long)g);
    for (int i = 0; i < s_n; i++) {
        if (s_art[i].game != g) continue;
        h = sm_cache_mix_str(h, s_art[i].fighter);
        h = sm_cache_mix(h, (unsigned long long)s_art[i].costume);
        h = sm_cache_mix_str(h, s_art[i].image);   // (a picture's file is named by its character: the name says what it is)
        for (int k = 0; k < 4; k++) h = sm_cache_mix(h, (unsigned long long)(long long)(s_art[i].face[k] * 10000.0f));   // (the decal tee's anchor)
        if (s_art[i].cut[0]) {   // (the decal tee's cut-out: cut again, it changes under the same name)
            u64 size;
            s64 mtime;   // (a packed cut-out: the loose file's size and time, kept in the pack's index, so a bake keyed on a checkout keys the same)
            h = sm_cache_mix_str(h, s_art[i].cut);
            if (smfile_stat(s_art[i].cut, &size, &mtime)) h = sm_cache_mix(sm_cache_mix(h, (unsigned long long)size), (unsigned long long)mtime);
            if (weebcut_is_mask_name(s_art[i].cut)) h = sm_cache_mix(h, WEEBCUT_VERSION);   // (a mask: the join's output, joined differently, changes too)
        }
    }
    return h;
}
