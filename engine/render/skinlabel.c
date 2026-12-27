// skinlabel.c — see skinlabel.h. Render-side (libm allowed), never sim code.
#include "skinlabel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_assets.h"
#include "sm_path.h"

// --- colour (Björn Ottosson's OKLab) ------------------------------------------------------------------------

static f32 s_lin[256];
static bool s_lin_ready;

static void lin_init(void)
{
    if (s_lin_ready) return;
    for (int i = 0; i < 256; i++) {
        f32 c = (f32)i / 255.0F;
        s_lin[i] = c <= 0.04045F ? c / 12.92F : powf((c + 0.055F) / 1.055F, 2.4F);
    }
    s_lin_ready = true;
}

static void lin_to_oklab(f32 r, f32 g, f32 b, f32 lab[3])
{
    f32 l = 0.4122214708F * r + 0.5363325363F * g + 0.0514459929F * b;
    f32 m = 0.2119034982F * r + 0.6806995451F * g + 0.1073969566F * b;
    f32 s = 0.0883024619F * r + 0.2817188376F * g + 0.6299787005F * b;
    l = cbrtf(l), m = cbrtf(m), s = cbrtf(s);
    lab[0] = 0.2104542553F * l + 0.7936177850F * m - 0.0040720468F * s;
    lab[1] = 1.9779984951F * l - 2.4285922050F * m + 0.4505937099F * s;
    lab[2] = 0.0259040371F * l + 0.7827717662F * m - 0.8086757660F * s;
}

static void oklab_to_lin(const f32 lab[3], f32 rgb[3])
{
    f32 l = lab[0] + 0.3963377774F * lab[1] + 0.2158037573F * lab[2];
    f32 m = lab[0] - 0.1055613458F * lab[1] - 0.0638541728F * lab[2];
    f32 s = lab[0] - 0.0894841775F * lab[1] - 1.2914855480F * lab[2];
    l = l * l * l, m = m * m * m, s = s * s * s;
    rgb[0] = 4.0767416621F * l - 3.3077115913F * m + 0.2309699292F * s;
    rgb[1] = -1.2684380046F * l + 2.6097574011F * m - 0.3413193665F * s;
    rgb[2] = -0.0041960863F * l - 0.7034186147F * m + 1.7076127010F * s;
}

static f32 to_lin(f32 c) { return c <= 0.04045F ? c / 12.92F : powf((c + 0.055F) / 1.055F, 2.4F); }
static f32 to_srgb(f32 c) { return c <= 0.0031308F ? c * 12.92F : 1.055F * powf(c > 0.0F ? c : 0.0F, 1.0F / 2.4F) - 0.055F; }

void sk_srgb8_to_oklab(const u8 rgb[3], f32 lab[3])
{
    lin_init();
    lin_to_oklab(s_lin[rgb[0]], s_lin[rgb[1]], s_lin[rgb[2]], lab);
}

void sk_srgb_to_oklab(const f32 rgb[3], f32 lab[3]) { lin_to_oklab(to_lin(rgb[0]), to_lin(rgb[1]), to_lin(rgb[2]), lab); }

void sk_oklab_to_srgb(const f32 lab[3], f32 rgb[3])
{
    f32 l[3];
    oklab_to_lin(lab, l);
    for (int k = 0; k < 3; k++) rgb[k] = l[k] < 0.0F ? l[k] * 12.92F : to_srgb(l[k]);
}

f32 sk_chroma(f32 a, f32 b) { return sqrtf(a * a + b * b); }

f32 sk_hue(f32 a, f32 b)
{
    f32 h = atan2f(b, a) * (180.0F / 3.14159265F);
    return h < 0.0F ? h + 360.0F : h;
}

f32 sk_hue_diff(f32 a, f32 b)
{
    f32 d = fmodf(a - b, 360.0F);
    if (d <= -180.0F) d += 360.0F;
    if (d > 180.0F) d -= 360.0F;
    return d;
}

static bool in_gamut(f32 L, f32 C, f32 h)
{
    f32 lab[3] = { L, C * cosf(h * 3.14159265F / 180.0F), C * sinf(h * 3.14159265F / 180.0F) }, l[3];
    oklab_to_lin(lab, l);
    for (int k = 0; k < 3; k++)
        if (l[k] < -1e-4F || l[k] > 1.0001F) return false;
    return true;
}

f32 sk_max_chroma(f32 L, f32 h)
{
    if (L <= 0.0F || L >= 1.0F) return 0.0F;
    f32 lo = 0.0F, hi = 0.5F;
    for (int i = 0; i < 18; i++) {
        f32 mid = (lo + hi) * 0.5F;
        if (in_gamut(L, mid, h)) lo = mid;
        else hi = mid;
    }
    return lo;
}

bool sk_parse_hex(const char *s, f32 lab[3])
{
    if (!s || s[0] != '#' || strlen(s) != 7) return false;
    u8 rgb[3];
    for (int k = 0; k < 3; k++) {
        u32 v = 0;
        for (int j = 0; j < 2; j++) {
            char c = s[1 + k * 2 + j];
            u32 d = c >= '0' && c <= '9' ? (u32)(c - '0') : c >= 'a' && c <= 'f' ? (u32)(c - 'a' + 10) : c >= 'A' && c <= 'F' ? (u32)(c - 'A' + 10) : 99u;
            if (d > 15) return false;
            v = v * 16 + d;
        }
        rgb[k] = (u8)v;
    }
    sk_srgb8_to_oklab(rgb, lab);
    return true;
}

// --- a TOML subset (the skins' data files) -----------------------------------------------------------------
// Comments, [table] and [[array.of.tables]] headers (dotted names), key = "string" | integer | float | true |
// false | ["array", "of", "strings"] (across lines too). Bare keys or quoted ones.

#define TV_STRS 64
typedef struct TomlVal {
    enum { TV_STR, TV_NUM, TV_BOOL, TV_LIST } type;
    char s[96];
    f64 num;
    bool b;
    s32 n;
    char list[TV_STRS][48];
} TomlVal;
// table: the current header; arr: a [[...]] entry starts (key NULL) when header lines are seen.
typedef int (*TomlFn)(void *user, const char *table, bool arr, const char *key, const TomlVal *v, char *err, size_t errlen);

static void tskip(const char **p)
{
    while (**p == ' ' || **p == '\t') (*p)++;
}

static int tfail(char *err, size_t errlen, int line, const char *msg)
{
    snprintf(err, errlen, "line %d: %s", line, msg);
    return -1;
}

// A quoted string at *p (escapes \" \\ \n \t), into out.
static bool tstr(const char **p, char *out, size_t n)
{
    if (**p != '"') return false;
    (*p)++;
    size_t k = 0;
    while (**p && **p != '"' && **p != '\n') {
        char c = *(*p)++;
        if (c == '\\' && **p) {
            c = *(*p)++;
            c = c == 'n' ? '\n' : c == 't' ? '\t' : c;
        }
        if (k + 1 < n) out[k++] = c;
    }
    out[k] = 0;
    if (**p != '"') return false;
    (*p)++;
    return true;
}

static int toml_walk_v(const char *p, TomlFn fn, void *user, char *err, size_t errlen, TomlVal *vp);

static int toml_walk(const char *p, TomlFn fn, void *user, char *err, size_t errlen)
{
    TomlVal *vp = malloc(sizeof *vp);
    int r = toml_walk_v(p, fn, user, err, errlen, vp);
    free(vp);
    return r;
}

static int toml_walk_v(const char *p, TomlFn fn, void *user, char *err, size_t errlen, TomlVal *vp)
{
    int line = 1;
    char table[64] = "";
#define v (*vp)
    while (*p) {
        tskip(&p);
        if (*p == '#' || *p == '\r' || *p == '\n' || !*p) {
            while (*p && *p != '\n') p++;
            if (*p) p++, line++;
            continue;
        }
        if (*p == '[') {
            bool arr = p[1] == '[';
            p += arr ? 2 : 1;
            size_t k = 0;
            while (*p && *p != ']' && *p != '\n')
                if (k + 1 < sizeof table) table[k++] = *p++;
                else p++;
            table[k] = 0;
            if (*p++ != ']' || (arr && *p++ != ']')) return tfail(err, errlen, line, "expected ']'");
            if (arr && fn(user, table, true, NULL, NULL, err, errlen)) return -1;
            tskip(&p);
            if (*p == '#')
                while (*p && *p != '\n') p++;
            if (*p && *p != '\n' && *p != '\r') return tfail(err, errlen, line, "junk after the header");
            continue;
        }
        char key[64];
        if (*p == '"') {
            if (!tstr(&p, key, sizeof key)) return tfail(err, errlen, line, "bad quoted key");
        } else {
            size_t k = 0;
            while ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-' || *p == '.')
                if (k + 1 < sizeof key) key[k++] = *p++;
                else p++;
            key[k] = 0;
            if (!k) return tfail(err, errlen, line, "expected a key");
        }
        tskip(&p);
        if (*p++ != '=') return tfail(err, errlen, line, "expected '='");
        tskip(&p);
        memset(&v, 0, sizeof v);
        int at = line;
        if (*p == '"') {
            v.type = TV_STR;
            if (!tstr(&p, v.s, sizeof v.s)) return tfail(err, errlen, line, "unterminated string");
        } else if (*p == '[') {
            v.type = TV_LIST;
            p++;
            for (;;) {
                while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == '#') {
                    if (*p == '#')
                        while (*p && *p != '\n') p++;
                    if (*p == '\n') line++;
                    if (*p) p++;
                }
                if (*p == ']') {
                    p++;
                    break;
                }
                if (v.n >= TV_STRS) return tfail(err, errlen, line, "list too long");
                if (!tstr(&p, v.list[v.n++], sizeof v.list[0])) return tfail(err, errlen, line, "a list holds strings");
                while (*p == ' ' || *p == '\t') p++;
                if (*p == ',') p++;
            }
        } else if (!strncmp(p, "true", 4) || !strncmp(p, "false", 5)) {
            v.type = TV_BOOL;
            v.b = *p == 't';
            p += v.b ? 4 : 5;
        } else {
            char *end;
            v.type = TV_NUM;
            v.num = strtod(p, &end);
            if (end == p) return tfail(err, errlen, line, "expected a value");
            p = end;
        }
        tskip(&p);
        if (*p == '#')
            while (*p && *p != '\n') p++;
        if (*p && *p != '\n' && *p != '\r') return tfail(err, errlen, line, "junk after the value");
        if (fn(user, table, false, key, &v, err, errlen)) {
            if (!strchr(err, ':') || strncmp(err, "line", 4)) {
                char m[200];
                snprintf(m, sizeof m, "%s", err);
                snprintf(err, errlen, "line %d: %s", at, m);
            }
            return -1;
        }
    }
#undef v
    return 0;
}

static char *read_text(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    if (b) b[n] = 0, *len = (size_t)n;
    return b;
}

// --- the taxonomy ------------------------------------------------------------------------------------------

static const char *const kClassNames[SK_NCLASSES] = { "", "skin", "alpha", "metal", "clothing", "body" };

static int tax_kv(void *user, const char *table, bool arr, const char *key, const TomlVal *v, char *err, size_t errlen)
{
    SkTaxonomy *t = user;
    if (arr) {
        snprintf(err, errlen, "no [[...]] tables here");
        return -1;
    }
    if (!table[0]) {
        if (!strcmp(key, "version") && v->type == TV_NUM && v->num == 1.0) return 0;
        snprintf(err, errlen, "unknown key %s (version = 1)", key);
        return -1;
    }
    if (!strcmp(table, "classes")) {
        u8 cls = 0;
        for (u8 c = 1; c < SK_NCLASSES; c++)
            if (!strcmp(key, kClassNames[c])) cls = c;
        if (!cls || v->type != TV_LIST) {
            snprintf(err, errlen, "[classes]: skin, alpha, metal, clothing, body = [words]");
            return -1;
        }
        for (s32 i = 0; i < v->n; i++) {
            if (t->nkw >= SK_MAX_KEYWORDS) {
                snprintf(err, errlen, "too many keywords");
                return -1;
            }
            snprintf(t->kw[t->nkw].word, sizeof t->kw[0].word, "%s", v->list[i]);
            t->kw[t->nkw].label = 0, t->kw[t->nkw].cls = cls;
            t->nkw++;
        }
        return 0;
    }
    // [group.part]
    const char *dot = strchr(table, '.');
    if (!dot || dot == table || !dot[1] || strchr(dot + 1, '.') || (size_t)(dot - table) >= sizeof t->l[0].group ||
        strlen(table) >= sizeof t->l[0].name) {
        snprintf(err, errlen, "a label table is [group.part]");
        return -1;
    }
    s32 id = 0;
    for (s32 i = 1; i < t->n; i++)
        if (!strcmp(t->l[i].name, table)) id = i;
    if (!id) {
        if (t->n >= SK_MAX_LABELS) {
            snprintf(err, errlen, "too many labels (%d)", SK_MAX_LABELS - 1);
            return -1;
        }
        id = t->n++;
        snprintf(t->l[id].name, sizeof t->l[id].name, "%s", table);
        snprintf(t->l[id].group, sizeof t->l[id].group, "%.*s", (int)(dot - table), table);
    }
    if (!strcmp(key, "identity") && v->type == TV_BOOL) {
        t->l[id].identity = v->b;
    } else if (!strcmp(key, "keywords") && v->type == TV_LIST) {
        for (s32 i = 0; i < v->n; i++) {
            if (t->nkw >= SK_MAX_KEYWORDS) {
                snprintf(err, errlen, "too many keywords");
                return -1;
            }
            snprintf(t->kw[t->nkw].word, sizeof t->kw[0].word, "%s", v->list[i]);
            t->kw[t->nkw].label = (u8)id, t->kw[t->nkw].cls = 0;
            t->nkw++;
        }
    } else {
        snprintf(err, errlen, "unknown key %s in [%s] (keywords, identity)", key, table);
        return -1;
    }
    return 0;
}

// A label table seen only as a header (no keys) still counts: headers are scanned first.
static void tax_headers(SkTaxonomy *t, const char *text)
{
    for (const char *p = text; (p = strchr(p, '[')); p++) {
        if ((p != text && p[-1] != '\n') || p[1] == '[') continue;
        const char *e = strchr(p, ']');
        if (!e || e - p - 1 >= 32) continue;
        char name[32];
        snprintf(name, sizeof name, "%.*s", (int)(e - p - 1), p + 1);
        const char *dot = strchr(name, '.');
        if (!dot || !strcmp(name, "classes") || t->n >= SK_MAX_LABELS) continue;
        bool have = false;
        for (s32 i = 1; i < t->n; i++) have |= !strcmp(t->l[i].name, name);
        if (have) continue;
        snprintf(t->l[t->n].name, sizeof t->l[0].name, "%s", name);
        snprintf(t->l[t->n].group, sizeof t->l[0].group, "%.*s", (int)(dot - name), name);
        t->n++;
    }
}

int sk_taxonomy_parse(SkTaxonomy *t, const char *text, char *err, size_t errlen)
{
    memset(t, 0, sizeof *t);
    t->n = 1;
    snprintf(t->l[0].name, sizeof t->l[0].name, "none");
    tax_headers(t, text);
    if (toml_walk(text, tax_kv, t, err, errlen)) return -1;
    t->hash = sm_hash64(text, strlen(text), 0x534B5458ull);
    if (t->n < 2) {
        snprintf(err, errlen, "no labels");
        return -1;
    }
    return 0;
}

static char s_skins_dir[1024];

void sk_set_skins_dir(const char *dir) { snprintf(s_skins_dir, sizeof s_skins_dir, "%s", dir ? dir : ""); }

const char *sk_skins_dir(void)
{
    static char def[1024];
    if (s_skins_dir[0]) return s_skins_dir;
    if (!def[0]) snprintf(def, sizeof def, "%s/skins", sm_data_dir());
    return def;
}

const SkTaxonomy *sk_taxonomy(void)
{
    static SkTaxonomy t;
    static int state;   // 0 not tried, 1 loaded, -1 failed
    if (state) return state > 0 ? &t : NULL;
    char path[1024], err[256];
    snprintf(path, sizeof path, "%s/labels.toml", sk_skins_dir());
    size_t n;
    char *text = read_text(path, &n);
    state = -1;
    if (!text) fprintf(stderr, "skinlabel: no %s\n", path);
    else if (sk_taxonomy_parse(&t, text, err, sizeof err)) fprintf(stderr, "skinlabel: %s: %s\n", path, err);
    else state = 1;
    free(text);
    return state > 0 ? &t : NULL;
}

u8 sk_label_id(const SkTaxonomy *t, const char *name)
{
    for (s32 i = 1; t && i < t->n; i++)
        if (!strcmp(t->l[i].name, name)) return (u8)i;
    return 0;
}

const char *sk_label_name(const SkTaxonomy *t, u8 id) { return t && id < t->n ? t->l[id].name : "?"; }

bool sk_label_in(const SkTaxonomy *t, u8 id, const char *group) { return t && id > 0 && id < t->n && !strcmp(t->l[id].group, group); }

void sk_label_rgb(const SkTaxonomy *t, u8 id, u8 out[3])
{
    static const struct { const char *name; u8 rgb[3]; } kC[] = {
        { "skin.skin", { 255, 168, 110 } },      { "skin.lips", { 240, 90, 120 } },     { "body.fur", { 150, 85, 30 } },
        { "body.scales", { 40, 170, 60 } },      { "body.feathers", { 230, 220, 90 } }, { "body.shell", { 20, 100, 30 } },
        { "body.hide", { 110, 150, 190 } },      { "body.main", { 235, 110, 200 } },    { "hair.hair", { 255, 225, 0 } },
        { "hair.eyebrow", { 200, 160, 0 } },     { "hair.facial", { 170, 120, 0 } },    { "eye.sclera", { 0, 230, 255 } },
        { "eye.iris", { 0, 140, 255 } },         { "eye.pupil", { 0, 60, 160 } },       { "eye.lash", { 0, 255, 200 } },
        { "eye.lid", { 120, 255, 255 } },        { "eye.gloss", { 200, 255, 255 } },    { "mouth.inside", { 220, 0, 0 } },     { "mouth.teeth", { 255, 120, 120 } },
        { "mouth.tongue", { 255, 60, 60 } },     { "clothing.top", { 40, 80, 240 } },   { "clothing.bottom", { 20, 30, 130 } },
        { "clothing.outer", { 130, 50, 220 } },  { "clothing.gloves", { 120, 210, 255 } }, { "clothing.shoes", { 90, 50, 20 } },
        { "clothing.headwear", { 255, 120, 0 } }, { "clothing.accessory", { 80, 180, 160 } }, { "armor.metal", { 170, 170, 175 } },
        { "armor.plate", { 110, 110, 120 } },    { "weapon.blade", { 90, 0, 140 } },    { "weapon.handle", { 140, 70, 160 } },
        { "weapon.gun", { 60, 0, 90 } },         { "mark.logo", { 255, 0, 255 } },      { "mark.emblem", { 255, 0, 255 } },
        { "mark.tattoo", { 200, 0, 200 } },      { "mark.text", { 255, 80, 255 } },     { "glow.emissive", { 255, 255, 255 } },
        { "glow.gem", { 240, 240, 255 } },       { "glow.light", { 255, 255, 220 } },   { "other.other", { 0, 0, 0 } },
    };
    out[0] = out[1] = out[2] = 40;
    if (!t || !id || id >= t->n) return;
    for (size_t i = 0; i < sizeof kC / sizeof kC[0]; i++)
        if (!strcmp(t->l[id].name, kC[i].name)) {
            memcpy(out, kC[i].rgb, 3);
            return;
        }
    // a label the table doesn't know (a taxonomy grown since): a colour from its name
    u64 h = sm_hash64(t->l[id].name, strlen(t->l[id].name), 0x4C424C43ull);
    out[0] = (u8)(64 + (h & 127)), out[1] = (u8)(64 + ((h >> 8) & 127)), out[2] = (u8)(64 + ((h >> 16) & 127));
}

// --- species ------------------------------------------------------------------------------------------------

const char *const kSkSpeciesNames[SK_NSPECIES] = { "human", "humanoid", "creature", "robot", "object" };

// "creature +skin body.fur": a species word, then optionally +skin / -skin and the body's label.
static int species_value(const char *s, SkSpecies *out, char *err, size_t errlen)
{
    const SkTaxonomy *t = sk_taxonomy();
    char buf[96];
    snprintf(buf, sizeof buf, "%s", s);
    memset(out, 0, sizeof *out);
    out->kind = 255;
    char *save = NULL;
    for (char *w = strtok_r(buf, " \t", &save); w; w = strtok_r(NULL, " \t", &save)) {
        bool done = false;
        for (u8 k = 0; k < SK_NSPECIES && !done; k++)
            if (!strcmp(w, kSkSpeciesNames[k])) out->kind = k, done = true;
        if (done) continue;
        if (!strcmp(w, "+skin")) out->skin = true;
        else if (!strcmp(w, "-skin")) out->skin = false;
        else if (!strncmp(w, "body.", 5) && t && sk_label_id(t, w)) out->body = sk_label_id(t, w);
        else if (!strncmp(w, "body.", 5) && !t) out->body = 0;
        else {
            snprintf(err, errlen, "\"%s\": a species is human, humanoid, creature, robot or object, then +skin and a body.* label", s);
            return -1;
        }
    }
    if (out->kind == 255) {
        snprintf(err, errlen, "\"%s\": no species word", s);
        return -1;
    }
    if (out->kind == SK_HUMAN || out->kind == SK_HUMANOID) out->skin = true;
    return 0;
}

typedef struct SpeciesQuery { const char *game, *fighter; SkSpecies *out; bool found; } SpeciesQuery;

int sk_species_value(const char *s, SkSpecies *out, char *err, size_t errlen) { return species_value(s, out, err, errlen); }

static int species_kv(void *user, const char *table, bool arr, const char *key, const TomlVal *v, char *err, size_t errlen)
{
    SpeciesQuery *q = user;
    if (arr) {
        snprintf(err, errlen, "no [[...]] tables here");
        return -1;
    }
    if (!table[0]) {
        if (!strcmp(key, "version") && v->type == TV_NUM && v->num == 1.0) return 0;
        snprintf(err, errlen, "unknown key %s (version = 1, then a [<game>] table)", key);
        return -1;
    }
    if (v->type != TV_STR) {
        snprintf(err, errlen, "%s: a species string", key);
        return -1;
    }
    SkSpecies sp;
    if (species_value(v->s, &sp, err, errlen)) return -1;
    if (!strcmp(table, q->game) && !strcmp(key, q->fighter)) *q->out = sp, q->found = true;
    return 0;
}

int sk_species_parse(const char *text, const char *game, const char *fighter, SkSpecies *out, char *err, size_t errlen)
{
    SpeciesQuery q = { game, fighter, out, false };
    if (toml_walk(text, species_kv, &q, err, errlen)) return -1;
    return q.found ? 0 : 1;
}

SkSpecies sk_species(const char *game, const char *fighter)
{
    static char *text;
    static bool tried;
    SkSpecies sp = { SK_HUMAN, true, 0 };
    if (!tried) {
        tried = true;
        char path[1024];
        snprintf(path, sizeof path, "%s/species.toml", sk_skins_dir());
        size_t n;
        text = read_text(path, &n);
        if (!text) fprintf(stderr, "skinlabel: no %s\n", path);
    }
    char err[256];
    if (text && sk_species_parse(text, game, fighter, &sp, err, sizeof err) < 0) fprintf(stderr, "skinlabel: species.toml: %s\n", err);
    return sp;
}

// --- overrides ----------------------------------------------------------------------------------------------

typedef struct OvCtx { SkOverrides *o; const SkTaxonomy *t; s32 cur; char sp[96]; bool skin_set, skin; char body[32]; } OvCtx;

static int ov_kv(void *user, const char *table, bool arr, const char *key, const TomlVal *v, char *err, size_t errlen)
{
    OvCtx *c = user;
    SkOverrides *o = c->o;
    if (arr) {
        u8 kind = !strcmp(table, "region") ? SK_OV_REGION : !strcmp(table, "mesh") ? SK_OV_MESH : !strcmp(table, "material") ? SK_OV_MATERIAL
                : !strcmp(table, "texture") ? SK_OV_TEXTURE : 255;
        if (kind == 255) {
            snprintf(err, errlen, "unknown table [[%s]] (region, mesh, material, texture)", table);
            return -1;
        }
        if (o->n >= SK_MAX_OVERRIDES) {
            snprintf(err, errlen, "too many overrides (%d)", SK_MAX_OVERRIDES);
            return -1;
        }
        c->cur = o->n++;
        memset(&o->o[c->cur], 0, sizeof o->o[0]);
        o->o[c->cur].kind = kind;
        o->o[c->cur].island = o->o[c->cur].cluster = -1;
        return 0;
    }
    if (!table[0]) {
        if (!strcmp(key, "version") && v->type == TV_NUM && v->num == 1.0) return 0;
        if (!strcmp(key, "species") && v->type == TV_STR) return snprintf(c->sp, sizeof c->sp, "%s", v->s), 0;
        if (!strcmp(key, "skin") && v->type == TV_BOOL) return c->skin_set = true, c->skin = v->b, 0;
        if (!strcmp(key, "body") && v->type == TV_STR) return snprintf(c->body, sizeof c->body, "%s", v->s), 0;
        snprintf(err, errlen, "unknown key %s (version, species, skin, body)", key);
        return -1;
    }
    if (c->cur < 0) {
        snprintf(err, errlen, "a key outside an override table");
        return -1;
    }
    SkOverride *e = &o->o[c->cur];
    if (!strcmp(key, "label") && v->type == TV_STR) {
        e->label = sk_label_id(c->t, v->s);
        if (!e->label) {
            snprintf(err, errlen, "unknown label \"%s\"", v->s);
            return -1;
        }
    } else if ((!strcmp(key, "texture") || !strcmp(key, "name")) && v->type == TV_STR) {
        snprintf(e->name, sizeof e->name, "%s", v->s);
    } else if (!strcmp(key, "island") && v->type == TV_NUM) {
        e->island = (s16)v->num;
    } else if (!strcmp(key, "cluster") && v->type == TV_NUM) {
        e->cluster = (s16)v->num;
    } else {
        snprintf(err, errlen, "unknown key %s in [[%s]] (texture/name, island, cluster, label)", key, table);
        return -1;
    }
    return 0;
}

int sk_overrides_parse(SkOverrides *o, const SkTaxonomy *t, const char *text, char *err, size_t errlen)
{
    memset(o, 0, sizeof *o);
    OvCtx c = { o, t, -1, "", false, false, "" };
    if (toml_walk(text, ov_kv, &c, err, errlen)) return -1;
    for (s32 i = 0; i < o->n; i++)
        if (!o->o[i].label || !o->o[i].name[0] || (o->o[i].kind == SK_OV_REGION && o->o[i].island < 0)) {
            snprintf(err, errlen, "override %d: needs a name (texture), a label%s", (int)i + 1, o->o[i].kind == SK_OV_REGION ? " and an island" : "");
            return -1;
        }
    if (c.sp[0]) {
        if (species_value(c.sp, &o->species, err, errlen)) return -1;
        o->has_species = true;
    }
    if (c.skin_set || c.body[0]) {
        if (!o->has_species) o->species = (SkSpecies){ SK_CREATURE, false, 0 }, o->has_species = true;
        if (c.skin_set) o->species.skin = c.skin;
        if (c.body[0] && !(o->species.body = sk_label_id(t, c.body))) {
            snprintf(err, errlen, "unknown body label \"%s\"", c.body);
            return -1;
        }
    }
    o->hash = sm_hash64(text, strlen(text), 0x534B4F56ull);
    return 0;
}

bool sk_overrides_load(SkOverrides *o, const SkTaxonomy *t, const char *game, const char *fighter)
{
    memset(o, 0, sizeof *o);
    char path[1024], err[256];
    snprintf(path, sizeof path, "%s/%s/%s.toml", sk_skins_dir(), game, fighter);
    size_t n;
    char *text = read_text(path, &n);
    if (!text) return true;
    int r = sk_overrides_parse(o, t, text, err, sizeof err);
    if (r) fprintf(stderr, "skinlabel: %s: %s\n", path, err), memset(o, 0, sizeof *o);
    free(text);
    return r == 0;
}

// --- body zones ---------------------------------------------------------------------------------------------

u8 sk_zone_of_bone(const char *bone)
{
    char b[64];
    size_t k = 0;
    for (const char *p = bone; *p && k + 1 < sizeof b; p++) b[k++] = (char)(*p >= 'A' && *p <= 'Z' ? *p + 32 : *p);
    b[k] = 0;
    static const struct { const char *w; u8 z; } kZ[] = {
        { "cape", SK_ZONE_CAPE },   { "mant", SK_ZONE_CAPE },   { "cloak", SK_ZONE_CAPE },  { "skirt", SK_ZONE_CAPE },
        { "coat", SK_ZONE_CAPE },   { "scarf", SK_ZONE_CAPE },  { "muffler", SK_ZONE_CAPE }, { "sode", SK_ZONE_ARM },
        { "ribbon", SK_ZONE_CAPE }, { "cloth", SK_ZONE_CAPE },  { "finger", SK_ZONE_HAND }, { "thumb", SK_ZONE_HAND },
        { "hand", SK_ZONE_HAND },   { "wrist", SK_ZONE_HAND },  { "have", SK_ZONE_HAND },   { "toe", SK_ZONE_FOOT },
        { "foot", SK_ZONE_FOOT },   { "ankle", SK_ZONE_FOOT },  { "heel", SK_ZONE_FOOT },   { "head", SK_ZONE_HEAD },
        { "neck", SK_ZONE_HEAD },   { "jaw", SK_ZONE_HEAD },    { "mouth", SK_ZONE_HEAD },  { "eye", SK_ZONE_HEAD },
        { "hair", SK_ZONE_HEAD },   { "mimi", SK_ZONE_HEAD },   { "nose", SK_ZONE_HEAD },   { "face", SK_ZONE_HEAD },
        { "hat", SK_ZONE_HEAD },    { "kami", SK_ZONE_HEAD },   { "hige", SK_ZONE_HEAD },   { "mayu", SK_ZONE_HEAD },
        { "tooth", SK_ZONE_HEAD },  { "tongue", SK_ZONE_HEAD }, { "brow", SK_ZONE_HEAD },   { "cheek", SK_ZONE_HEAD },
        { "helmet", SK_ZONE_HEAD }, { "ear", SK_ZONE_HEAD },    { "tail", SK_ZONE_TAIL },   { "shippo", SK_ZONE_TAIL },
        { "wing", SK_ZONE_WING },   { "hane", SK_ZONE_WING },   { "feather", SK_ZONE_WING }, { "knee", SK_ZONE_LEG },
        { "leg", SK_ZONE_LEG },     { "thigh", SK_ZONE_LEG },   { "calf", SK_ZONE_LEG },    { "shin", SK_ZONE_LEG },
        { "hiza", SK_ZONE_LEG },    { "shoulder", SK_ZONE_ARM }, { "elbow", SK_ZONE_ARM },  { "clavicle", SK_ZONE_ARM },
        { "arm", SK_ZONE_ARM },     { "hiji", SK_ZONE_ARM },    { "sword", SK_ZONE_PROP },  { "blade", SK_ZONE_PROP },
        { "weapon", SK_ZONE_PROP }, { "gun", SK_ZONE_PROP },    { "shield", SK_ZONE_PROP }, { "staff", SK_ZONE_PROP },
        { "waist", SK_ZONE_TORSO }, { "hip", SK_ZONE_TORSO },   { "bust", SK_ZONE_TORSO },  { "spine", SK_ZONE_TORSO },
        { "chest", SK_ZONE_TORSO }, { "body", SK_ZONE_TORSO },  { "belly", SK_ZONE_TORSO }, { "trans", SK_ZONE_TORSO },
        { "rot", SK_ZONE_TORSO },
    };
    for (size_t i = 0; i < sizeof kZ / sizeof kZ[0]; i++)
        if (strstr(b, kZ[i].w)) return kZ[i].z;
    return SK_ZONE_NONE;
}

// --- the labeller -------------------------------------------------------------------------------------------

// A name's words: lower case, split at non-letters, digits and case changes ("Mario_FaceN" -> mario face n,
// "OBJShape" -> obj shape).
static s32 tokens(const char *s, char (*out)[24], s32 max)
{
    s32 n = 0;
    size_t k = 0;
    char cur[24];
    if (!s) return 0;
    for (const char *p = s;; p++) {
        char c = *p;
        bool up = c >= 'A' && c <= 'Z', lo = c >= 'a' && c <= 'z';
        if (!(up || lo)) {
            if (k) {
                cur[k] = 0;
                if (n < max) snprintf(out[n++], 24, "%s", cur);
                k = 0;
            }
            if (!c) break;
            continue;
        }
        if (k && p > s) {
            char prev = p[-1];
            bool pup = prev >= 'A' && prev <= 'Z', plo = prev >= 'a' && prev <= 'z';
            bool nlo = p[1] >= 'a' && p[1] <= 'z';
            if ((up && plo) || (up && pup && nlo && k > 1)) {   // camelCase, OBJShape
                cur[k] = 0;
                if (n < max) snprintf(out[n++], 24, "%s", cur);
                k = 0;
            }
        }
        if (k + 1 < sizeof cur) cur[k++] = (char)(up ? c + 32 : c);
    }
    return n;
}

// The keyword label and the class of a draw's names: the texture's own name first, then the material's, then
// the mesh's; the first name with a label keyword gives the label (the lowest id: the taxonomy's order). A
// mesh's name ("Kirby_Eye1" is Kirby's whole body, "Mario_Ouch" an expression) says least: its keywords count
// only when the texture and the material say nothing at all.
// An eye texture's layer by the letter in its name (Ultimate's eye_<fighter>_w_col, _b_col, _g_col: the white, the
// iris and pupil drawn over it, the highlight over both): 'w', 'b', 'g', else 0.
static u8 eye_layer(const char *tex)
{
    char tok[24][24];
    s32 n = tokens(tex, tok, 24);
    bool eye = false;
    u8 letter = 0;
    for (s32 i = 0; i < n; i++) {
        if (!strcmp(tok[i], "eye") || !strcmp(tok[i], "eyes")) eye = true;
        else if (!tok[i][1] && (tok[i][0] == 'w' || tok[i][0] == 'b' || tok[i][0] == 'g')) letter = (u8)tok[i][0];
    }
    return eye ? letter : 0;
}

static void name_hints(const SkTaxonomy *t, const char *mesh, const char *mat, const char *tex, u8 *label, u8 *cls)
{
    *label = 0, *cls = 0;
    const char *src[3] = { tex, mat, mesh };
    for (int s = 0; s < 3; s++) {
        if (s == 2 && (*label || *cls)) break;
        // a texture whose own name gives its kind isn't overruled by its material's words (Pac-Man's body is
        // material "skin_boots_red" on "skin_pacman_001_col")
        if (s == 1 && *cls && !*label) break;
        char tok[24][24];
        s32 n = tokens(src[s], tok, 24);
        // a keyword that opens a name whose other words name a body part is the file's prefix, not a garment (Brawl's Captain Falcon:
        // "cap_body", "cap_face", "cap_equipment" read 99.8% headwear); its class still counts
        static const char *const kPart[] = { "body", "face", "head", "arm", "arms", "leg", "legs", "hand", "foot", "equipment", "eye", "hair", "tex" };
        bool prefix = false;
        for (s32 i = 1; i < n && !prefix; i++)
            for (size_t q = 0; q < sizeof kPart / sizeof kPart[0]; q++) prefix |= !strcmp(tok[i], kPart[q]);
        u8 lb = 0;
        for (s32 i = 0; i < n; i++)
            for (s32 k = 0; k < t->nkw; k++) {
                if (strcmp(tok[i], t->kw[k].word)) continue;
                if (t->kw[k].label && !(i == 0 && prefix) && (!lb || t->kw[k].label < lb)) lb = t->kw[k].label;
                if (t->kw[k].cls && !*cls) *cls = t->kw[k].cls;
            }
        if (lb && !*label) *label = lb;
    }
}

// Union-find.
static u32 uf_find(u32 *p, u32 x)
{
    while (p[x] != x) p[x] = p[p[x]], x = p[x];
    return x;
}
static void uf_union(u32 *p, u32 a, u32 b)
{
    a = uf_find(p, a), b = uf_find(p, b);
    if (a != b) p[a < b ? b : a] = a < b ? a : b;
}

// Rasterize a triangle (texel coordinates) into a w x h wrapping grid: fn(texel) for each texel whose centre
// it covers, and its centroid's texel always (slivers).
typedef void (*TexelFn)(void *user, u32 texel);
static void raster(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, u32 w, u32 h, TexelFn fn, void *user)
{
    if (!(x0 == x0 && y0 == y0 && x1 == x1 && y1 == y1 && x2 == x2 && y2 == y2)) return;   // NaN
    f32 mnx = fminf(x0, fminf(x1, x2)), mny = fminf(y0, fminf(y1, y2));
    if (fabsf(mnx) > 1e6F || fabsf(mny) > 1e6F) return;
    f32 sx = floorf(mnx / (f32)w) * (f32)w, sy = floorf(mny / (f32)h) * (f32)h;   // into the first repeat
    x0 -= sx, x1 -= sx, x2 -= sx, y0 -= sy, y1 -= sy, y2 -= sy;
    f32 mxx = fmaxf(x0, fmaxf(x1, x2)), mxy = fmaxf(y0, fmaxf(y1, y2));
    s32 bx0 = (s32)floorf(fminf(x0, fminf(x1, x2))), by0 = (s32)floorf(fminf(y0, fminf(y1, y2)));
    s32 bx1 = (s32)ceilf(fminf(mxx, 4.0F * (f32)w)), by1 = (s32)ceilf(fminf(mxy, 4.0F * (f32)h));
    if (bx1 - bx0 > (s32)(2 * w)) bx1 = bx0 + (s32)(2 * w);
    if (by1 - by0 > (s32)(2 * h)) by1 = by0 + (s32)(2 * h);
    f32 area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    {
        s32 cx = (s32)floorf((x0 + x1 + x2) / 3.0F), cy = (s32)floorf((y0 + y1 + y2) / 3.0F);
        u32 tx = (u32)(((cx % (s32)w) + (s32)w) % (s32)w), ty = (u32)(((cy % (s32)h) + (s32)h) % (s32)h);
        fn(user, ty * w + tx);
    }
    if (fabsf(area) < 1e-12F) return;
    f32 sgn = area > 0.0F ? 1.0F : -1.0F;
    for (s32 y = by0; y <= by1; y++)
        for (s32 x = bx0; x <= bx1; x++) {
            f32 px = (f32)x + 0.5F, py = (f32)y + 0.5F;
            f32 e0 = ((x1 - x0) * (py - y0) - (y1 - y0) * (px - x0)) * sgn;
            f32 e1 = ((x2 - x1) * (py - y1) - (y2 - y1) * (px - x1)) * sgn;
            f32 e2 = ((x0 - x2) * (py - y2) - (y0 - y2) * (px - x2)) * sgn;
            if (e0 < 0.0F || e1 < 0.0F || e2 < 0.0F) continue;
            u32 tx = (u32)(((x % (s32)w) + (s32)w) % (s32)w), ty = (u32)(((y % (s32)h) + (s32)h) % (s32)h);
            fn(user, ty * w + tx);
        }
}

void sk_raster(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, u32 w, u32 h, void (*fn)(void *user, u32 texel), void *user)
{
    raster(x0, y0, x1, y1, x2, y2, w, h, fn, user);
}

static void cover_px(void *user, u32 texel)
{
    u64 *c = user;
    c[texel / SK_COVER] |= 1ull << (texel % SK_COVER);
}

void sk_cover(const f32 *uv, u32 ntri, u64 cover[SK_COVER])
{
    memset(cover, 0, sizeof(u64) * SK_COVER);
    for (u32 i = 0; i < ntri; i++) {
        const f32 *q = uv + (size_t)i * 6;
        raster(q[0] * SK_COVER, q[1] * SK_COVER, q[2] * SK_COVER, q[3] * SK_COVER, q[4] * SK_COVER, q[5] * SK_COVER, SK_COVER,
               SK_COVER, cover_px, cover);
    }
}

f32 sk_cover_iou(const u64 a[SK_COVER], const u64 b[SK_COVER])
{
    u32 in = 0, un = 0;
    for (int i = 0; i < SK_COVER; i++) in += (u32)__builtin_popcountll(a[i] & b[i]), un += (u32)__builtin_popcountll(a[i] | b[i]);
    return un ? (f32)in / (f32)un : 1.0F;
}

// The texel's block of an image (any size) as OKLab (its linear mean), and its mean alpha (0..1).
static void sample_block(const SkImage *im, u32 x, u32 y, u32 w, u32 h, f32 lab[3], f32 *alpha)
{
    u32 x0 = (u32)((u64)x * im->w / w), x1 = (u32)((u64)(x + 1) * im->w / w);
    u32 y0 = (u32)((u64)y * im->h / h), y1 = (u32)((u64)(y + 1) * im->h / h);
    if (x0 >= im->w) x0 = im->w - 1u;
    if (y0 >= im->h) y0 = im->h - 1u;
    if (x1 <= x0) x1 = x0 + 1;
    if (y1 <= y0) y1 = y0 + 1;
    if (x1 > im->w) x1 = im->w;
    if (y1 > im->h) y1 = im->h;
    lin_init();
    f32 r = 0, g = 0, b = 0, a = 0;
    u32 n = 0;
    u32 sxs = (x1 - x0 + 3) / 4, sys = (y1 - y0 + 3) / 4;   // at most 4 x 4 samples of the block
    if (!sxs) sxs = 1;
    if (!sys) sys = 1;
    for (u32 yy = y0; yy < y1; yy += sys)
        for (u32 xx = x0; xx < x1; xx += sxs) {
            const u8 *p = im->rgba + ((size_t)yy * im->w + xx) * 4;
            r += s_lin[p[0]], g += s_lin[p[1]], b += s_lin[p[2]], a += p[3];
            n++;
        }
    if (!n) n = 1;
    lin_to_oklab(r / (f32)n, g / (f32)n, b / (f32)n, lab);
    if (alpha) *alpha = a / (255.0F * (f32)n);
}

static u8 q8(f32 v, f32 off)
{
    f32 q = (v + off) * 255.0F + 0.5F;
    return q <= 0.0F ? 0 : q >= 255.0F ? 255 : (u8)q;
}
static f32 dq8(u8 v, f32 off) { return (f32)v / 255.0F - off; }

static f32 de(const f32 a[3], const f32 b[3])
{
    f32 d0 = a[0] - b[0], d1 = a[1] - b[1], d2 = a[2] - b[2];
    return sqrtf(d0 * d0 + d1 * d1 + d2 * d2);
}

void sk_labels_init(SkLabels *out, SkSpecies sp)
{
    memset(out, 0, sizeof *out);
    out->species = sp;
    out->acc = calloc(SK_MAX_REGIONS + 1, sizeof *out->acc);
}

void sk_labels_free(SkLabels *l)
{
    for (u32 i = 0; i < l->ntex; i++) free(l->tex[i].ids), free(l->tex[i].island), free(l->tex[i].cluster), free(l->tex[i].pid);
    free(l->pend);
    free(l->tex);
    free(l->acc);
    memset(l, 0, sizeof *l);
}

static u32 cid_of(SkLabels *l, s16 costume, u8 mod)
{
    for (u32 i = 0; i < l->ncid; i++)
        if (l->cid_costume[i] == costume && l->cid_mod[i] == mod) return i;
    if (l->ncid >= SK_MAX_COSTUMES) return SK_MAX_COSTUMES - 1;
    l->cid_costume[l->ncid] = costume, l->cid_mod[l->ncid] = mod;
    if (mod) l->nmod++;
    else l->ncost++;
    return l->ncid++;
}

typedef struct RasterCtx { u32 *tri_at; u32 tri; u32 *pairs; u32 npairs, cappairs; const u32 *root; u32 *area; } RasterCtx;

static void raster_px(void *user, u32 texel)
{
    RasterCtx *c = user;
    u32 prev = c->tri_at[texel];
    c->tri_at[texel] = c->tri;
    c->area[c->root[c->tri]]++;
    if (prev != 0xFFFFFFFFu && c->root[prev] != c->root[c->tri] && c->npairs < c->cappairs) {
        u32 a = c->root[prev], b = c->root[c->tri];
        c->pairs[c->npairs * 2] = a < b ? a : b, c->pairs[c->npairs * 2 + 1] = a < b ? b : a, c->npairs++;
    }
}

static int cmp_pair(const void *a, const void *b)
{
    const u32 *x = a, *y = b;
    return x[0] != y[0] ? (x[0] < y[0] ? -1 : 1) : x[1] != y[1] ? (x[1] < y[1] ? -1 : 1) : 0;
}

// Per-region facts the label decision reads.
typedef struct RegInfo {
    u32 area;
    f32 lab0[3];
    f32 rate, de_max;
    u8 zone, kw, cls, dflags;
    u8 eyel;                       // an eye texture's layer letter (eye_layer), 0 none
    f32 prm;                       // PRM red mean, -1 none
    f32 emi;                       // the emissive map's brightest channel, mean, -1 none
    f32 share;                     // of its island
    bool is_main, main_changes;
    f32 de_main;
} RegInfo;

// A region found in one texture (an island's colour cluster), labelled with the whole fighter in view
// (sk_labels_finish).
typedef struct Pending {
    RegInfo ri;
    u8 label;                      // an override's, else 0 (decided at the end)
    u8 flags;
    u16 tex, island;
    u8 cluster;
    u32 area, ref;
    f64 acc[SK_MAX_COSTUMES][4];   // OKLab sums and texels per costume
} Pending;

// What the decision knows of the fighter beyond the region: its body (a creature's largest skin, body or alpha
// region without a keyword) and whether the region's colour follows the body's across the costumes.
typedef struct DecideCtx {
    bool have_body, is_body, follows, body_changes;
    f32 de_body;                   // from the body's colour (the reference)
    f32 share;                     // of the fighter's labelled texels
    bool drop_kw;                  // its name's keyword doesn't hold (an "eye" the colour of a creature's body)
    bool skin_match;               // an "eye" texture's skin: the colour of the fighter's skin (Villager's face)
} DecideCtx;

static u8 by_zone(const SkTaxonomy *t, u8 zone)
{
    switch (zone) {
    case SK_ZONE_HEAD: return sk_label_id(t, "clothing.headwear");
    case SK_ZONE_HAND: return sk_label_id(t, "clothing.gloves");
    case SK_ZONE_FOOT: return sk_label_id(t, "clothing.shoes");
    case SK_ZONE_LEG: return sk_label_id(t, "clothing.bottom");
    case SK_ZONE_CAPE: return sk_label_id(t, "clothing.outer");
    case SK_ZONE_TAIL:
    case SK_ZONE_WING:
    case SK_ZONE_PROP: return sk_label_id(t, "clothing.accessory");
    default: return sk_label_id(t, "clothing.top");
    }
}

static bool skin_tone(const f32 lab[3])
{
    f32 C = sk_chroma(lab[1], lab[2]), h = sk_hue(lab[1], lab[2]);
    return h >= 20.0F && h <= 100.0F && C >= 0.012F && C <= 0.17F && lab[0] >= 0.42F && lab[0] <= 0.95F;
}

static u8 decide(const SkTaxonomy *t, SkSpecies sp, const RegInfo *r, const DecideCtx *cx)
{
#define L(n) sk_label_id(t, n)
    f32 Lm = r->lab0[0], C = sk_chroma(r->lab0[1], r->lab0[2]), h = sk_hue(r->lab0[1], r->lab0[2]);
    bool skinlike = skin_tone(r->lab0);
    bool changes = r->rate >= 0.2F;
    // red to pink in the head, the same in most costumes: a mouth, gums, a tongue (Bowser's red hair changes)
    bool mouthlike = r->zone == SK_ZONE_HEAD && Lm < 0.72F && C > 0.07F && (h >= 345.0F || h <= 30.0F) && r->rate < 0.5F;
    bool human = sp.kind == SK_HUMAN || sp.kind == SK_HUMANOID, creature = sp.kind == SK_CREATURE;
    bool sss = (r->dflags & SK_DRAW_SSS) != 0;
    bool skinok = sss || (r->dflags & SK_DRAW_ANON) != 0;   // (a nameless draw: a kept skin tone is skin, as with scattering)
    u8 body = sp.body ? sp.body : L("body.main");
    // a creature's part that isn't its body: what changes across the costumes unlike the body (Banjo's shorts),
    // or keeps a colour of its own where the body changes (Donkey Kong's tie)
    bool not_body = creature && cx->have_body && !cx->is_body &&
                    ((changes && !cx->follows) || (!changes && cx->body_changes && cx->de_body > 0.15F && C > 0.05F));
    // a creature's bare skin (Donkey Kong's face, Banjo's muzzle and pads): a skin tone the costumes keep, or
    // that goes its own way where the body changes
    bool cskin = creature && sp.skin && skinlike && (r->rate < 0.35F || (cx->have_body && !cx->is_body && !cx->follows));
    // an "eye" name on a large part isn't an eye: Kirby's whole body is "EyeL6" on "melee_eye_kirby_w_col"
    if (cx->skin_match) return L("skin.skin");
    u8 kw = cx->drop_kw ? 0 : r->kw;
    if (kw && sk_label_in(t, kw, "eye") && cx->share > 0.08F) kw = 0;
    // a nameless game's "hair" word on a part away from the head that the costumes recolour isn't hair (Brawl's
    // Luigi draws his overalls with material "hair02")
    if (kw && (r->dflags & SK_DRAW_ANON) && sk_label_in(t, kw, "hair") && r->zone != SK_ZONE_HEAD && changes) kw = 0;
    if (kw) {
        if (sk_label_in(t, kw, "eye") && strcmp(t->l[kw].name, "eye.lash") && strcmp(t->l[kw].name, "eye.lid") && strcmp(t->l[kw].name, "eye.gloss")) {
            // a layered eye: the highlight layer, the iris layer (its dark middle the pupil)
            if (r->eyel == 'g' && L("eye.gloss")) return L("eye.gloss");
            if (r->eyel == 'b') return Lm < 0.25F && C < 0.05F ? L("eye.pupil") : Lm > 0.85F && C < 0.04F ? L("eye.gloss") : L("eye.iris");
            if (Lm > 0.72F && C < 0.06F) return L("eye.sclera");
            if (Lm < 0.3F) return L("eye.pupil");
            return C >= 0.04F ? L("eye.iris") : L("eye.sclera");
        }
        return kw;
    }
    if (r->emi > 0.15F) return L("glow.emissive");   // it glows here (an emissive map black here doesn't count)
    if (r->dflags & SK_DRAW_GLOW) return L("glow.emissive");   // an emission layer of its own
    u8 lab = 0;
    u8 cls = r->cls;
    if (!cls && sss) cls = SK_CLASS_SKIN;
    switch (cls) {
    case SK_CLASS_SKIN:
        if (mouthlike) lab = L("mouth.inside");
        else if (human) lab = skinlike || !changes ? L("skin.skin") : by_zone(t, r->zone);
        else if (creature) lab = cskin ? L("skin.skin") : body;   // (a creature's skin texture is its body)
        else if (sp.kind == SK_ROBOT) lab = sp.skin && skinlike && !changes ? L("skin.skin") : L("body.main");
        else lab = L("body.main");
        break;
    case SK_CLASS_ALPHA:
        if (human) lab = r->zone == SK_ZONE_HEAD ? (skinlike && !changes && skinok ? L("skin.skin") : L("hair.hair")) : by_zone(t, r->zone);
        else if (creature) lab = cskin ? L("skin.skin") : not_body ? by_zone(t, r->zone) : body;
        else lab = L("body.main");
        break;
    case SK_CLASS_METAL:
        if (r->zone == SK_ZONE_PROP) lab = L("weapon.blade");
        else lab = r->prm > 0.5F ? L("armor.metal") : L("armor.plate");
        break;
    case SK_CLASS_BODY:
        if (creature) lab = cskin ? L("skin.skin") : body;
        else if (human) lab = skinlike && !changes && skinok ? L("skin.skin") : by_zone(t, r->zone);
        else lab = L("body.main");
        break;
    default:   // clothing, or nothing said
        if (human) {
            if (skinlike && !changes && skinok) lab = L("skin.skin");
            else if (r->prm > 0.6F && !sss) lab = L("armor.metal");
            else lab = by_zone(t, r->zone);
        } else if (creature) {
            if (sp.skin && skinlike && !changes && skinok) lab = L("skin.skin");
            // a creature's clothing texture with a scattering material is its body (Mewtwo's def_mewtwo)
            else lab = (cls == SK_CLASS_CLOTHING && !sss) || not_body ? by_zone(t, r->zone) : body;
        } else {
            lab = L("body.main");
        }
        break;
    }
    // a small part that keeps its colour where the rest of its island changes: a logo or emblem
    if (!r->is_main && r->share < 0.15F && r->main_changes && r->rate <= 0.15F && r->de_main > 0.12F &&
        (sk_label_in(t, lab, "clothing") || sk_label_in(t, lab, "body") || sk_label_in(t, lab, "armor")))
        lab = L("mark.emblem");
    // a nameless human's head part that every costume keeps, not skin: hair (a white one, an eye's white); what the
    // costumes change there stays headwear
    if ((r->dflags & SK_DRAW_ANON) && human && r->zone == SK_ZONE_HEAD && !changes && lab == L("clothing.headwear"))
        lab = Lm > 0.82F && C < 0.05F ? L("eye.sclera") : L("hair.hair");
    return lab ? lab : L("other.other");
#undef L
}

// A local region (island, cluster) -> a global region id, merged with one of the same label whose colour
// across the official costumes is within 0.035 (or the nearest, once the table is nearly full).
static u8 commit_region(SkLabels *out, u8 label, u32 ref, const f64 (*acc)[4], u32 area, u16 tex, u16 island, u8 cluster, u8 zone, u8 flags)
{
    s32 best = -1;
    f32 bd = 1e9F;
    for (u32 r = 1; r <= out->nreg; r++) {
        if (out->reg[r].label != label || out->reg_ref[r] != ref) continue;
        f32 sum = 0.0F;
        u32 n = 0;
        for (u32 c = 0; c < out->ncid; c++) {
            if (out->cid_mod[c] || acc[c][3] <= 0.0 || out->acc[r][c][3] <= 0.0) continue;
            f32 a[3], b[3];
            for (int k = 0; k < 3; k++) a[k] = (f32)(acc[c][k] / acc[c][3]), b[k] = (f32)(out->acc[r][c][k] / out->acc[r][c][3]);
            sum += de(a, b), n++;
        }
        f32 d = n ? sum / (f32)n : 1.0F;
        if (d < bd) bd = d, best = (s32)r;
    }
    // The table's room: a label already present makes new regions up to `soft`; the last 40 are kept for labels not seen yet (a texture of
    // hundreds of islands early in the model, Pyra's def_flame_001b_col, used to fill the table, and her later skin textures all fell into
    // its last region, a clothing one). Past half full, close colours of a label merge more readily as it fills.
    const u32 soft = SK_MAX_REGIONS - 40;
    const f32 thr = 0.035F + (out->nreg > 128u ? 0.08F * (f32)(out->nreg - 128u) / (f32)(soft - 128u) : 0.0F);
    u32 r;
    if (best >= 0 && (bd < thr || out->nreg >= soft)) {
        r = (u32)best;
        out->reg[r].flags |= SK_REG_MERGED;
    } else if (best < 0 ? out->nreg < SK_MAX_REGIONS : out->nreg < soft) {
        r = ++out->nreg;
        memset(&out->reg[r], 0, sizeof out->reg[r]);
        out->reg[r].label = label, out->reg[r].tex = tex, out->reg[r].island = island, out->reg[r].cluster = cluster;
        out->reg[r].zone = zone, out->reg[r].flags = flags;
        out->reg_ref[r] = (u8)ref;
    } else {
        r = best >= 0 ? (u32)best : out->nreg;   // full, nothing of this label: the last one
    }
    out->reg[r].area += area;
    for (u32 c = 0; c < out->ncid; c++)
        for (int k = 0; k < 4; k++) out->acc[r][c][k] += acc[c][k];
    return (u8)r;
}

// One island's k-means: n features of dimension D -> each one's cluster (lab, 0 the largest) and the count.
// Deterministic: seeds farthest-first from the mean, fixed iterations, then clusters closer than `merge` and
// tiny ones merged into their nearest.
#define KM_MAX SK_MAX_CLUSTERS
#define KM_DIM 36
static f32 d2(const f32 *a, const f32 *b, u32 D)
{
    f32 s = 0.0F;
    for (u32 d = 0; d < D; d++) {
        f32 x = a[d] - b[d];
        s += x * x;
    }
    return s;
}

static u32 nearest(const f32 *f, const f32 *cent, u32 k, u32 D)
{
    u32 bc = 0;
    f32 bd = 1e30F;
    for (u32 c = 0; c < k; c++) {
        f32 s = d2(f, cent + c * D, D);
        if (s < bd) bd = s, bc = c;
    }
    return bc;
}

static u32 kmeans(const f32 *feat, u32 n, u32 D, u32 kmax, f32 merge, f32 *cent)
{
    if (n == 0) return 0;
    if (kmax > KM_MAX) kmax = KM_MAX;
    u32 step = n > 3000 ? n / 3000 : 1;
    u32 ns = 0;
    memset(cent, 0, sizeof(f32) * D * KM_MAX);
    for (u32 i = 0; i < n; i += step) ns++;
    for (u32 i = 0; i < n; i += step)
        for (u32 d = 0; d < D; d++) cent[d] += feat[(size_t)i * D + d] / (f32)ns;
    u32 k = 1;
    while (k < kmax) {
        f32 far = -1.0F;
        u32 at = 0;
        for (u32 i = 0; i < n; i += step) {
            f32 dmin = 1e30F;
            for (u32 c = 0; c < k; c++) {
                f32 s = d2(feat + (size_t)i * D, cent + c * D, D);
                if (s < dmin) dmin = s;
            }
            if (dmin > far) far = dmin, at = i;
        }
        if (far < merge * merge * 0.25F) break;
        memcpy(&cent[k * D], &feat[(size_t)at * D], sizeof(f32) * D);
        k++;
    }
    static _Thread_local f64 sum[KM_MAX][KM_DIM];
    u32 cnt[KM_MAX];
    for (int it = 0; it < 10; it++) {
        memset(sum, 0, sizeof sum);
        memset(cnt, 0, sizeof cnt);
        for (u32 i = 0; i < n; i += step) {
            u32 bc = nearest(feat + (size_t)i * D, cent, k, D);
            cnt[bc]++;
            for (u32 d = 0; d < D; d++) sum[bc][d] += feat[(size_t)i * D + d];
        }
        for (u32 c = 0; c < k; c++)
            if (cnt[c])
                for (u32 d = 0; d < D; d++) cent[c * D + d] = (f32)(sum[c][d] / cnt[c]);
    }
    for (;;) {
        f32 bd = 1e30F;
        u32 ba = 0, bb = 0;
        for (u32 a = 0; a < k; a++)
            for (u32 b = a + 1; b < k; b++) {
                f32 s = d2(cent + a * D, cent + b * D, D);
                if (s < bd) bd = s, ba = a, bb = b;
            }
        s32 ti = -1;
        for (u32 c = 0; c < k && k > 1; c++)
            if (cnt[c] < 16 || cnt[c] * 300 < ns) ti = (s32)c;   // (a logo of a few dozen texels stays)
        if (k > 1 && bd < merge * merge) {
            // ba, bb: the closest pair
        } else if (ti >= 0) {
            f32 nd = 1e30F;
            u32 nn = 0;
            for (u32 c = 0; c < k; c++) {
                if (c == (u32)ti) continue;
                f32 s = d2(cent + c * D, cent + (u32)ti * D, D);
                if (s < nd) nd = s, nn = c;
            }
            ba = nn < (u32)ti ? nn : (u32)ti, bb = nn < (u32)ti ? (u32)ti : nn;
        } else {
            break;
        }
        u32 na = cnt[ba], nb = cnt[bb];
        for (u32 d = 0; d < D; d++)
            cent[ba * D + d] = na + nb ? (cent[ba * D + d] * (f32)na + cent[bb * D + d] * (f32)nb) / (f32)(na + nb) : cent[ba * D + d];
        cnt[ba] = na + nb;
        for (u32 c = bb; c + 1 < k; c++) {
            memcpy(&cent[c * D], &cent[(c + 1) * D], sizeof(f32) * D);
            cnt[c] = cnt[c + 1];
        }
        k--;
    }
    // clusters by size over every feature (0 the largest)
    u32 full[KM_MAX] = { 0 };
    for (u32 i = 0; i < n; i++) full[nearest(feat + (size_t)i * D, cent, k, D)]++;
    u8 order[KM_MAX];
    for (u32 c = 0; c < k; c++) order[c] = (u8)c;
    for (u32 a = 1; a < k; a++)
        for (u32 b = a; b > 0 && full[order[b]] > full[order[b - 1]]; b--) {
            u8 x = order[b];
            order[b] = order[b - 1];
            order[b - 1] = x;
        }
    f32 tmp[KM_MAX * KM_DIM];
    for (u32 c = 0; c < k; c++) memcpy(&tmp[c * D], &cent[order[c] * D], sizeof(f32) * D);
    memcpy(cent, tmp, sizeof(f32) * D * k);
    return k;
}

bool sk_label_texture(SkLabels *out, const SkTaxonomy *t, const SkOverrides *ov, const SkTexIn *in)
{
    if (!t || !out->acc || !in->ncost || !in->img[0].w || !in->img[0].h || !in->ndraws) return false;
    u32 w = in->img[0].w, h = in->img[0].h;
    while (w > SK_MAP_MAX || h > SK_MAP_MAX) w = (w + 1) / 2, h = (h + 1) / 2;
    u32 N = w * h;
    // triangles, welded by UV position into islands
    u32 ntri = 0;
    for (u32 d = 0; d < in->ndraws; d++) ntri += in->draws[d].ntri;
    if (!ntri) return false;
    u32 *par = malloc(sizeof *par * ntri), *tdraw = malloc(sizeof *tdraw * ntri);
    const f32 **tuv = malloc(sizeof *tuv * ntri);
    u8 *tzone = malloc(ntri);
    {
        u32 i = 0;
        for (u32 d = 0; d < in->ndraws; d++)
            for (u32 k = 0; k < in->draws[d].ntri; k++, i++) {
                par[i] = i, tdraw[i] = d, tuv[i] = in->draws[d].uv + (size_t)k * 6;
                tzone[i] = in->draws[d].zone ? in->draws[d].zone[k] : (u8)SK_ZONE_NONE;
            }
    }
    u32 cap = 1;
    while (cap < ntri * 6) cap <<= 1;
    u64 *hk = malloc(sizeof *hk * cap);
    u32 *hv = malloc(sizeof *hv * cap);
    memset(hk, 0xFF, sizeof *hk * cap);
    for (u32 i = 0; i < ntri; i++)
        for (int v = 0; v < 3; v++) {
            f32 fu = tuv[i][v * 2], fv = tuv[i][v * 2 + 1];
            if (!(fabsf(fu) < 1e5F) || !(fabsf(fv) < 1e5F)) continue;
            s64 qu = (s64)lrintf(fu * 8192.0F), qv = (s64)lrintf(fv * 8192.0F);
            u64 key = ((u64)(qu & 0xFFFFFFFF) << 32) | (u64)(qv & 0xFFFFFFFF);
            if (key == ~0ull) key--;
            u64 hh = key * 0x9E3779B97F4A7C15ull;
            u32 s = (u32)(hh >> 32) & (cap - 1);
            while (hk[s] != ~0ull && hk[s] != key) s = (s + 1) & (cap - 1);
            if (hk[s] == ~0ull) hk[s] = key, hv[s] = i;
            else uf_union(par, hv[s], i);
        }
    free(hk);
    free(hv);
    u32 *root = malloc(sizeof *root * ntri);
    for (u32 i = 0; i < ntri; i++) root[i] = uf_find(par, i);
    // rasterize: the last triangle at each texel, overlaps between islands counted
    u32 *tri_at = malloc(sizeof *tri_at * N);
    memset(tri_at, 0xFF, sizeof *tri_at * N);
    u32 *area = calloc(ntri, sizeof *area);
    RasterCtx rc = { tri_at, 0, malloc(sizeof(u32) * 2 * 262144), 0, 262144, root, area };
    for (u32 i = 0; i < ntri; i++) {
        rc.tri = i;
        const f32 *q = tuv[i];
        raster(q[0] * (f32)w, q[1] * (f32)h, q[2] * (f32)w, q[3] * (f32)h, q[4] * (f32)w, q[5] * (f32)h, w, h, raster_px, &rc);
    }
    // islands overlapping by more than a third of the smaller one are one (mirrored halves, expressions)
    qsort(rc.pairs, rc.npairs, sizeof(u32) * 2, cmp_pair);
    for (u32 i = 0; i < rc.npairs;) {
        u32 j = i;
        while (j < rc.npairs && rc.pairs[j * 2] == rc.pairs[i * 2] && rc.pairs[j * 2 + 1] == rc.pairs[i * 2 + 1]) j++;
        u32 a = rc.pairs[i * 2], b = rc.pairs[i * 2 + 1], cnt = j - i;
        u32 small = area[a] < area[b] ? area[a] : area[b];
        if (cnt * 3 > small) uf_union(par, a, b);
        i = j;
    }
    free(rc.pairs);
    for (u32 i = 0; i < ntri; i++) root[i] = uf_find(par, root[i]);
    // the map; island ids in texel scan order (1..)
    out->tex = realloc(out->tex, sizeof *out->tex * (out->ntex + 1));
    SkTexMap *map = &out->tex[out->ntex];
    memset(map, 0, sizeof *map);
    snprintf(map->name, sizeof map->name, "%s", in->name);
    map->w = (u16)w, map->h = (u16)h;
    map->ids = calloc(N, 1);
    map->island = calloc(N, sizeof *map->island);
    map->cluster = calloc(N, 1);
    u32 *rid = calloc(ntri, sizeof *rid);
    u32 nisl = 0;
    for (u32 p = 0; p < N; p++) {
        if (tri_at[p] == 0xFFFFFFFFu) continue;
        u32 r = root[tri_at[p]];
        if (!rid[r]) rid[r] = nisl < 65534 ? ++nisl : nisl;
        map->island[p] = (u16)rid[r];
    }
    map->nislands = (u16)nisl;
    // the costumes: global ids, the official ones' colours per texel (quantized OKLab), the reference's alpha
    u32 cid[SK_MAX_COSTUMES], noff = 0, offi[SK_MAX_COSTUMES];
    for (u32 c = 0; c < in->ncost; c++) {
        cid[c] = cid_of(out, in->costume[c], in->mod[c]);
        if (!in->mod[c] && noff < KM_DIM / 3) offi[noff++] = c;
    }
    if (!noff) offi[noff++] = 0;
    u8 *q = malloc((size_t)N * 3 * noff);
    u8 *alpha = malloc(N);
    f32 *prm = in->prm.w ? malloc(sizeof *prm * N) : NULL;
    f32 *emi = in->emi.w ? malloc(sizeof *emi * N) : NULL;
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) {
            u32 p = y * w + x;
            if (tri_at[p] == 0xFFFFFFFFu) {   // (outside every triangle: never read)
                memset(q + (size_t)p * noff * 3, 0, noff * 3);
                alpha[p] = 0;
                if (prm) prm[p] = 0.0F;
                if (emi) emi[p] = 0.0F;
                continue;
            }
            for (u32 k = 0; k < noff; k++) {
                f32 lab[3], a = 1.0F;
                sample_block(&in->img[offi[k]], x, y, w, h, lab, k == 0 ? &a : NULL);
                u8 *o = q + ((size_t)p * noff + k) * 3;
                o[0] = q8(lab[0], 0.0F), o[1] = q8(lab[1], 0.5F), o[2] = q8(lab[2], 0.5F);
                if (k == 0) alpha[p] = q8(a, 0.0F);
            }
            if (prm) {
                const SkImage *im = &in->prm;
                u32 px = (u32)(((u64)x * 2 + 1) * im->w / (2u * w)), py = (u32)(((u64)y * 2 + 1) * im->h / (2u * h));
                prm[p] = im->rgba[((size_t)py * im->w + px) * 4] / 255.0F;
            }
            if (emi) {
                const SkImage *im = &in->emi;
                u32 px = (u32)(((u64)x * 2 + 1) * im->w / (2u * w)), py = (u32)(((u64)y * 2 + 1) * im->h / (2u * h));
                const u8 *e = im->rgba + ((size_t)py * im->w + px) * 4;
                u8 mx = e[0] > e[1] ? e[0] : e[1];
                emi[p] = (mx > e[2] ? mx : e[2]) * (e[3] / 255.0F) / 255.0F;
            }
        }
    // texels by island
    u32 *start = calloc(nisl + 2, sizeof *start), *order = malloc(sizeof *order * N);
    for (u32 p = 0; p < N; p++)
        if (map->island[p]) start[map->island[p] + 1]++;
    for (u32 i = 1; i <= nisl + 1; i++) start[i] += start[i - 1];
    {
        u32 *fill = malloc(sizeof *fill * (nisl + 2));
        memcpy(fill, start, sizeof *fill * (nisl + 2));
        for (u32 p = 0; p < N; p++)
            if (map->island[p]) order[fill[map->island[p]]++] = p;
        free(fill);
    }
    u32 D = 3 * noff;
    f32 *feat = malloc(sizeof *feat * (size_t)D * (N ? N : 1));
    f32 cent[KM_MAX * KM_DIM];
    u32 *dcount = calloc(in->ndraws, sizeof *dcount);
    u32 *isl_pid = calloc((size_t)(nisl + 1) * KM_MAX, sizeof *isl_pid);
    f64 (*cacc)[SK_MAX_COSTUMES][4] = malloc(sizeof *cacc * KM_MAX);
    u16 tex_index = (u16)out->ntex;
    u32 ref = cid[0];
    for (u32 is = 1; is <= nisl; is++) {
        u32 a0 = start[is], a1 = start[is + 1], n = a1 - a0;
        if (!n) continue;
        // features of the island's opaque texels (all of them when none is)
        u32 nv = 0;
        bool opaque_only = true;
        for (int pass = 0; pass < 2 && !nv; pass++) {
            opaque_only = pass == 0;
            for (u32 i = a0; i < a1; i++) {
                u32 p = order[i];
                if (opaque_only && alpha[p] < 50) continue;
                for (u32 k = 0; k < noff; k++) {
                    const u8 *o = q + ((size_t)p * noff + k) * 3;
                    f32 *f = feat + (size_t)nv * D + k * 3;
                    f[0] = 0.5F * dq8(o[0], 0.0F), f[1] = dq8(o[1], 0.5F), f[2] = dq8(o[2], 0.5F);
                }
                nv++;
            }
        }
        u32 kmax = n < 48 ? 1 : n < 400 ? 3 : 5;
        u32 k = kmeans(feat, nv, D, kmax, 0.05F * sqrtf((f32)noff), cent);
        if (!k) k = 1, memset(cent, 0, sizeof(f32) * D);
        // every texel of the island to its nearest centroid
        for (u32 i = a0; i < a1; i++) {
            u32 p = order[i];
            f32 fx[KM_DIM];
            for (u32 kk = 0; kk < noff; kk++) {
                const u8 *o = q + ((size_t)p * noff + kk) * 3;
                fx[kk * 3] = 0.5F * dq8(o[0], 0.0F), fx[kk * 3 + 1] = dq8(o[1], 0.5F), fx[kk * 3 + 2] = dq8(o[2], 0.5F);
            }
            map->cluster[p] = (u8)nearest(fx, cent, k, D);
        }
        // per cluster: colour sums per costume, zones, draws, PRM
        u32 zh[KM_MAX][SK_NZONES], carea[KM_MAX];
        f64 prms[KM_MAX], emis[KM_MAX];
        memset(cacc, 0, sizeof *cacc * KM_MAX);
        memset(zh, 0, sizeof zh);
        memset(carea, 0, sizeof carea);
        memset(prms, 0, sizeof prms);
        memset(emis, 0, sizeof emis);
        memset(dcount, 0, sizeof *dcount * in->ndraws);
        for (u32 i = a0; i < a1; i++) {
            u32 p = order[i], c = map->cluster[p];
            u32 tr = tri_at[p];
            dcount[tdraw[tr]]++;
            zh[c][tzone[tr]]++;
            if (opaque_only && alpha[p] < 50) continue;
            carea[c]++;
            if (prm) prms[c] += prm[p];
            if (emi) emis[c] += emi[p];
            for (u32 kk = 0; kk < noff; kk++) {
                const u8 *o = q + ((size_t)p * noff + kk) * 3;
                f64 *a = cacc[c][cid[offi[kk]]];
                a[0] += dq8(o[0], 0.0F), a[1] += dq8(o[1], 0.5F), a[2] += dq8(o[2], 0.5F), a[3] += 1.0;
            }
        }
        u32 dd = 0;
        for (u32 d = 1; d < in->ndraws; d++)
            if (dcount[d] > dcount[dd]) dd = d;
        const SkDrawIn *dr = &in->draws[dd];
        u8 kw, cls;
        name_hints(t, dr->mesh, dr->material, in->name, &kw, &cls);
        // each cluster's change across the official costumes
        RegInfo ri[KM_MAX];
        u32 tot = 0;
        for (u32 c = 0; c < k; c++) tot += carea[c];
        for (u32 c = 0; c < k; c++) {
            RegInfo *r = &ri[c];
            memset(r, 0, sizeof *r);
            r->area = carea[c];
            const f64 *av0 = cacc[c][ref];
            if (av0[3] > 0) for (int x = 0; x < 3; x++) r->lab0[x] = (f32)(av0[x] / av0[3]);
            u32 nch = 0, ncmp = 0;
            for (u32 kk = 1; kk < noff; kk++) {
                const f64 *av = cacc[c][cid[offi[kk]]];
                if (av[3] <= 0 || av0[3] <= 0) continue;
                f32 m[3] = { (f32)(av[0] / av[3]), (f32)(av[1] / av[3]), (f32)(av[2] / av[3]) };
                f32 e = de(m, r->lab0);
                ncmp++;
                if (e > SK_CHANGE_DE) nch++;
                if (e > r->de_max) r->de_max = e;
            }
            r->rate = ncmp ? (f32)nch / (f32)ncmp : 0.0F;
            u32 bz = 0;
            for (u32 z = 1; z < SK_NZONES; z++)
                if (zh[c][z] > zh[c][bz] || (bz == 0 && zh[c][z])) bz = z;
            r->zone = (u8)bz;
            r->kw = kw, r->cls = cls, r->dflags = dr->flags;
            r->eyel = eye_layer(in->name);
            r->prm = prm && carea[c] ? (f32)(prms[c] / carea[c]) : -1.0F;
            r->emi = emi && carea[c] ? (f32)(emis[c] / carea[c]) : -1.0F;
            r->share = tot ? (f32)carea[c] / (f32)tot : 1.0F;
            r->is_main = c == 0;
        }
        for (u32 c = 0; c < k; c++) {
            ri[c].main_changes = ri[0].rate >= 0.5F;
            ri[c].de_main = de(ri[c].lab0, ri[0].lab0);
        }
        // labels: the overrides (the last matching one wins), else the decision
        for (u32 c = 0; c < k; c++) {
            u8 label = 0, flags = SK_REG_AUTO;
            for (s32 o = 0; ov && o < ov->n; o++) {
                const SkOverride *e = &ov->o[o];
                bool hit = false;
                if (e->kind == SK_OV_TEXTURE) hit = !strcmp(e->name, in->name);
                else if (e->kind == SK_OV_REGION) hit = !strcmp(e->name, in->name) && e->island == (s16)is && (e->cluster < 0 || e->cluster == (s16)c);
                else if (e->kind == SK_OV_MESH) hit = dr->mesh && !strcmp(e->name, dr->mesh);
                else if (e->kind == SK_OV_MATERIAL) hit = dr->material && !strcmp(e->name, dr->material);
                if (hit) label = e->label, flags = SK_REG_OVERRIDE;
            }
            if (out->npend == out->cappend) {
                out->cappend = out->cappend ? out->cappend * 2 : 256;
                out->pend = realloc(out->pend, sizeof(Pending) * out->cappend);
            }
            Pending *pd = (Pending *)out->pend + out->npend++;
            pd->ri = ri[c];
            pd->label = label, pd->flags = flags;
            pd->tex = tex_index, pd->island = (u16)is, pd->cluster = (u8)c;
            pd->area = carea[c], pd->ref = ref;
            memcpy(pd->acc, cacc[c], sizeof pd->acc);
            isl_pid[(size_t)is * KM_MAX + c] = out->npend;
        }
    }
    free(cacc);
    free(dcount);
    // pending regions per texel; then the gutters: the covered texels' island, cluster and region spread 6 texels
    // outward
    map->pid = calloc(N, sizeof *map->pid);
    for (u32 p = 0; p < N; p++)
        if (map->island[p]) map->pid[p] = isl_pid[(size_t)map->island[p] * KM_MAX + map->cluster[p]];
    {
        u32 *nid = malloc(sizeof *nid * N);
        u16 *nis = malloc(sizeof *nis * N);
        u8 *ncl = malloc(N);
        for (int it = 0; it < 6; it++) {
            memcpy(nid, map->pid, sizeof *nid * N), memcpy(nis, map->island, sizeof *nis * N), memcpy(ncl, map->cluster, N);
            bool any = false;
            for (u32 y = 0; y < h; y++)
                for (u32 x = 0; x < w; x++) {
                    u32 p = y * w + x;
                    if (map->island[p]) continue;
                    u32 nb[4] = { y * w + (x + w - 1) % w, y * w + (x + 1) % w, ((y + h - 1) % h) * w + x, ((y + 1) % h) * w + x };
                    for (int j = 0; j < 4; j++)
                        if (map->island[nb[j]]) {
                            nid[p] = map->pid[nb[j]], nis[p] = map->island[nb[j]], ncl[p] = map->cluster[nb[j]];
                            any = true;
                            break;
                        }
                }
            memcpy(map->pid, nid, sizeof *nid * N), memcpy(map->island, nis, sizeof *nis * N), memcpy(map->cluster, ncl, N);
            if (!any) break;
        }
        free(nid), free(nis), free(ncl);
    }
    // the reference's silhouette (the swap test)
    {
        f32 *all = malloc(sizeof *all * 6 * ntri);
        for (u32 i = 0; i < ntri; i++) memcpy(all + (size_t)i * 6, tuv[i], sizeof(f32) * 6);
        sk_cover(all, ntri, map->cover);
        free(all);
    }
    // mod costumes: their colour per region (the mod profile)
    for (u32 c = 0; c < in->ncost; c++) {
        if (!in->mod[c]) continue;
        u32 g = cid[c];
        for (u32 y = 0; y < h; y += 2)
            for (u32 x = 0; x < w; x += 2) {
                u32 p = y * w + x;
                if (tri_at[p] == 0xFFFFFFFFu || !map->pid[p]) continue;
                f64 wt = alpha[p] < 50 ? 0.001 : 1.0;
                f32 lab[3];
                sample_block(&in->img[c], x, y, w, h, lab, NULL);
                f64 *a = ((Pending *)out->pend)[map->pid[p] - 1].acc[g];
                a[0] += lab[0] * wt, a[1] += lab[1] * wt, a[2] += lab[2] * wt, a[3] += wt;
            }
    }
    out->ntex++;
    free(isl_pid), free(feat), free(order), free(start), free(q), free(alpha), free(prm), free(emi);
    free(tri_at), free(area), free(rid), free(root), free(par), free(tdraw), free(tuv), free(tzone);
    return true;
}

bool sk_label_flat(SkLabels *out, const SkTaxonomy *t, const SkOverrides *ov, const SkFlatIn *in)
{
    if (!t || !out->acc || !in->ncost || !in->name) return false;
    u32 cid[SK_MAX_COSTUMES];
    for (u32 c = 0; c < in->ncost && c < SK_MAX_COSTUMES; c++) cid[c] = cid_of(out, in->costume[c], in->mod[c]);
    u32 ref = cid[0];
    // its map: one texel, island 1, cluster 0
    out->tex = realloc(out->tex, sizeof *out->tex * (out->ntex + 1));
    SkTexMap *map = &out->tex[out->ntex];
    memset(map, 0, sizeof *map);
    snprintf(map->name, sizeof map->name, "%s", in->name);
    map->w = map->h = 1;
    map->ids = calloc(1, 1);
    map->island = calloc(1, sizeof *map->island);
    map->cluster = calloc(1, 1);
    map->island[0] = 1;
    map->nislands = 1;
    map->pid = calloc(1, sizeof *map->pid);
    // its facts, as an island's only cluster
    RegInfo r;
    memset(&r, 0, sizeof r);
    r.area = in->area ? in->area : 1;
    memcpy(r.lab0, in->lab[0], sizeof r.lab0);
    u32 nch = 0, ncmp = 0;
    for (u32 c = 1; c < in->ncost; c++) {
        if (in->mod[c]) continue;
        f32 e = de(in->lab[c], r.lab0);
        ncmp++;
        if (e > SK_CHANGE_DE) nch++;
        if (e > r.de_max) r.de_max = e;
    }
    r.rate = ncmp ? (f32)nch / (f32)ncmp : 0.0F;
    r.zone = in->zone;
    name_hints(t, in->mesh, in->material, NULL, &r.kw, &r.cls);
    r.dflags = in->flags;
    r.prm = r.emi = -1.0F;
    r.share = 1.0F;
    r.is_main = true;
    r.main_changes = r.rate >= 0.5F;
    u8 label = 0, flags = SK_REG_AUTO;
    for (s32 o = 0; ov && o < ov->n; o++) {
        const SkOverride *e = &ov->o[o];
        bool hit = false;
        if (e->kind == SK_OV_TEXTURE) hit = !strcmp(e->name, in->name);
        else if (e->kind == SK_OV_REGION) hit = !strcmp(e->name, in->name) && e->island == 1 && (e->cluster < 0 || e->cluster == 0);
        else if (e->kind == SK_OV_MESH) hit = in->mesh && !strcmp(e->name, in->mesh);
        else if (e->kind == SK_OV_MATERIAL) hit = in->material && !strcmp(e->name, in->material);
        if (hit) label = e->label, flags = SK_REG_OVERRIDE;
    }
    if (out->npend == out->cappend) {
        out->cappend = out->cappend ? out->cappend * 2 : 256;
        out->pend = realloc(out->pend, sizeof(Pending) * out->cappend);
    }
    Pending *pd = (Pending *)out->pend + out->npend++;
    memset(pd, 0, sizeof *pd);
    pd->ri = r;
    pd->label = label, pd->flags = flags;
    pd->tex = (u16)out->ntex, pd->island = 1, pd->cluster = 0;
    pd->area = r.area, pd->ref = ref;
    // its colour per costume, weighted by its area (the label profiles pool regions by area)
    for (u32 c = 0; c < in->ncost && c < SK_MAX_COSTUMES; c++) {
        f64 *a = pd->acc[cid[c]];
        for (int k = 0; k < 3; k++) a[k] += (f64)in->lab[c][k] * r.area;
        a[3] += r.area;
    }
    map->pid[0] = out->npend;
    out->ntex++;
    return true;
}

// The variation of colours lab[0..n) (costumes) against lab0.
static void profile(const f32 lab0[3], const f32 (*lab)[3], u32 n, SkProfile *p)
{
    memset(p, 0, sizeof *p);
    f32 dl[SK_MAX_COSTUMES];
    u32 nd = 0;
    f32 c0 = sk_chroma(lab0[1], lab0[2]), h0 = sk_hue(lab0[1], lab0[2]);
    f32 hmin = 0.0F, hmax = 0.0F, cmin = c0, cmax = c0;
    for (u32 i = 0; i < n; i++) {
        f32 e = de(lab[i], lab0);
        f32 c = sk_chroma(lab[i][1], lab[i][2]);
        if (c < cmin) cmin = c;
        if (c > cmax) cmax = c;
        p->n++;
        if (e <= SK_CHANGE_DE) continue;
        p->changed++;
        dl[nd++] = e;
        if (c0 >= 0.03F && c >= 0.03F) {
            f32 o = sk_hue_diff(sk_hue(lab[i][1], lab[i][2]), h0);
            if (o < hmin) hmin = o;
            if (o > hmax) hmax = o;
            if (fabsf(o) > SK_EXOTIC_DEG) p->exotic++;
        } else if (c0 < 0.03F && c >= 0.06F) {
            p->exotic++;   // a neutral that took a colour
        }
    }
    for (u32 a = 1; a < nd; a++)
        for (u32 b = a; b > 0 && dl[b] < dl[b - 1]; b--) {
            f32 x = dl[b];
            dl[b] = dl[b - 1];
            dl[b - 1] = x;
        }
    f32 med = nd ? dl[nd / 2] : 0.0F, mx = nd ? dl[nd - 1] : 0.0F;
    p->hmin = (s8)lrintf(hmin * 0.5F), p->hmax = (s8)lrintf(hmax * 0.5F);
    p->de_med = (u8)fminf(255.0F, med * 256.0F + 0.5F), p->de_max = (u8)fminf(255.0F, mx * 256.0F + 0.5F);
    p->cmin = (u8)fminf(255.0F, cmin * 512.0F + 0.5F), p->cmax = (u8)fminf(255.0F, cmax * 512.0F + 0.5F);
}

// Whether a region's colour follows the body's across the official costumes: where one changes the other does
// too, by a like amount and toward a like hue (one costume may disagree).
static bool follows_body(const SkLabels *l, const Pending *p, const Pending *b)
{
    u32 n = 0, bad = 0;
    for (u32 c = 0; c < l->ncid; c++) {
        if (l->cid_mod[c] || c == p->ref || p->acc[c][3] <= 0 || b->acc[c][3] <= 0 || p->acc[p->ref][3] <= 0 || b->acc[b->ref][3] <= 0) continue;
        f32 pr[3], pc[3], br[3], bc[3];
        for (int k = 0; k < 3; k++) {
            pr[k] = (f32)(p->acc[p->ref][k] / p->acc[p->ref][3]), pc[k] = (f32)(p->acc[c][k] / p->acc[c][3]);
            br[k] = (f32)(b->acc[b->ref][k] / b->acc[b->ref][3]), bc[k] = (f32)(b->acc[c][k] / b->acc[c][3]);
        }
        f32 dp = de(pc, pr), db = de(bc, br);
        bool cp = dp > SK_CHANGE_DE, cb = db > SK_CHANGE_DE;
        n++;
        if (cp != cb || fabsf(dp - db) > 0.12F) {
            bad++;
            continue;
        }
        if (cp && sk_chroma(pc[1], pc[2]) > 0.03F && sk_chroma(bc[1], bc[2]) > 0.03F && sk_chroma(pr[1], pr[2]) > 0.03F &&
            sk_chroma(br[1], br[2]) > 0.03F) {
            f32 op = sk_hue_diff(sk_hue(pc[1], pc[2]), sk_hue(pr[1], pr[2])), ob = sk_hue_diff(sk_hue(bc[1], bc[2]), sk_hue(br[1], br[2]));
            if (fabsf(sk_hue_diff(op, ob)) > 45.0F) bad++;
        }
    }
    return bad * 7 <= n;
}

// Two pending regions' mean colour distance over the official costumes both have (1 when none).
static f32 pend_de(const SkLabels *l, const Pending *a, const Pending *b)
{
    f32 sum = 0.0F;
    u32 n = 0;
    for (u32 c = 0; c < l->ncid; c++) {
        if (l->cid_mod[c] || a->acc[c][3] <= 0.0 || b->acc[c][3] <= 0.0) continue;
        f32 x[3], y[3];
        for (int k = 0; k < 3; k++) x[k] = (f32)(a->acc[c][k] / a->acc[c][3]), y[k] = (f32)(b->acc[c][k] / b->acc[c][3]);
        sum += de(x, y), n++;
    }
    return n ? sum / (f32)n : 1.0F;
}

// Label every pending region with the fighter in view, merge them into the regions, and give the maps their ids.
static void label_pending(SkLabels *l)
{
    const SkTaxonomy *t = sk_taxonomy();
    Pending *pd = l->pend;
    u64 total = 0;
    for (u32 i = 0; i < l->npend; i++) total += pd[i].area;
    // the body: a creature's largest region of a skin, body or alpha texture without a keyword
    const Pending *body = NULL;
    for (u32 i = 0; i < l->npend; i++) {
        const RegInfo *r = &pd[i].ri;
        bool cls_ok = r->cls == SK_CLASS_SKIN || r->cls == SK_CLASS_BODY || r->cls == SK_CLASS_ALPHA ||
                      (!r->cls && (r->dflags & (SK_DRAW_SSS | SK_DRAW_ANON))) ||
                      (r->kw && t && sk_label_in(t, r->kw, "eye"));   // (Kirby's body is named an eye)
        bool kw_holds = r->kw && !(t && sk_label_in(t, r->kw, "eye") && total && (f32)pd[i].area / (f32)total > 0.08F);
        if (pd[i].label || kw_holds || !cls_ok || (r->dflags & SK_DRAW_EMISSIVE)) continue;
        if (r->dflags & SK_DRAW_ANON) {
            // nameless parts: the body is the largest colour, summed over the parts that have it in every costume (an
            // SSB64 body is many flat-coloured draws, each small)
            u64 sum = 0, best = 0;
            for (u32 j = 0; j < l->npend; j++)
                if (!pd[j].label && (pd[j].ri.dflags & SK_DRAW_ANON) && pend_de(l, &pd[i], &pd[j]) < 0.035F) sum += pd[j].area;
            if (body)
                for (u32 j = 0; j < l->npend; j++)
                    if (!pd[j].label && (pd[j].ri.dflags & SK_DRAW_ANON) && pend_de(l, body, &pd[j]) < 0.035F) best += pd[j].area;
            if (!body || sum > best) body = &pd[i];
            continue;
        }
        if (!body || pd[i].area > body->area) body = &pd[i];
    }
    // the skin: the largest skin-toned region of a skin texture, or with a scattering material, and no keyword
    const Pending *skin = NULL;
    for (u32 i = 0; i < l->npend; i++) {
        const RegInfo *r = &pd[i].ri;
        if (pd[i].label || r->kw || !skin_tone(r->lab0) || !(r->cls == SK_CLASS_SKIN || (r->dflags & (SK_DRAW_SSS | SK_DRAW_ANON)))) continue;
        if (!skin || pd[i].area > skin->area) skin = &pd[i];
    }
    u8 *gid = calloc(l->npend + 1, 1);
    for (u32 i = 0; i < l->npend; i++) {
        Pending *p = &pd[i];
        u8 label = p->label;
        if (!label && t) {
            DecideCtx cx = { false, false, false, false, 0.0F, total ? (f32)p->area / (f32)total : 0.0F, false, false };
            // a face drawn on an "eye" texture (Villager's, Isabelle's): its skin-toned part matches the skin
            if (skin && p->ri.kw && sk_label_in(t, p->ri.kw, "eye") && skin_tone(p->ri.lab0) && de(p->ri.lab0, skin->ri.lab0) < 0.1F &&
                (l->species.skin || l->species.kind <= SK_HUMANOID))
                cx.skin_match = true;
            if (body && l->species.kind == SK_CREATURE) {
                cx.have_body = true, cx.is_body = p == body;
                cx.follows = cx.is_body || follows_body(l, p, body);
                cx.body_changes = body->ri.rate >= 0.2F;
                cx.de_body = de(p->ri.lab0, body->ri.lab0);
                // an "eye" of the body's colour that changes with it: more of the body (Kirby's expressions)
                if (p->ri.kw && sk_label_in(t, p->ri.kw, "eye") && cx.de_body < 0.08F && cx.follows) cx.drop_kw = true;
            }
            label = decide(t, l->species, &p->ri, &cx);
        }
        gid[i + 1] = commit_region(l, label, p->ref, (const f64(*)[4])p->acc, p->area, p->tex, p->island, p->cluster, p->ri.zone, p->flags);
    }
    for (u32 k = 0; k < l->ntex; k++) {
        SkTexMap *m = &l->tex[k];
        if (!m->pid) continue;
        u32 n = (u32)m->w * m->h;
        for (u32 q = 0; q < n; q++) m->ids[q] = m->pid[q] <= l->npend ? gid[m->pid[q]] : 0;
        free(m->pid);
        m->pid = NULL;
    }
    free(gid);
    free(l->pend);
    l->pend = NULL, l->npend = l->cappend = 0;
}

void sk_labels_finish(SkLabels *l)
{
    if (!l->acc) return;
    label_pending(l);
    f32 (*lab)[3] = malloc(sizeof *lab * SK_MAX_COSTUMES);
    for (u32 r = 1; r <= l->nreg; r++) {
        SkRegion *g = &l->reg[r];
        u32 ref = l->reg_ref[r];
        const f64 *a0 = l->acc[r][ref];
        if (a0[3] <= 0) continue;
        for (int k = 0; k < 3; k++) g->lab[k] = (f32)(a0[k] / a0[3]);
        for (int mod = 0; mod < 2; mod++) {
            u32 n = 0;
            for (u32 c = 0; c < l->ncid; c++) {
                if (c == ref || l->cid_mod[c] != mod || l->acc[r][c][3] <= 0) continue;
                for (int k = 0; k < 3; k++) lab[n][k] = (f32)(l->acc[r][c][k] / l->acc[r][c][3]);
                n++;
            }
            profile(g->lab, (const f32(*)[3])lab, n, mod ? &g->mod : &g->off);
        }
        if (skin_tone(g->lab)) g->flags |= SK_REG_SKINLIKE;
    }
    // per label: the regions' colours pooled per costume (by area)
    static _Thread_local f64 pool[SK_MAX_COSTUMES][4];
    for (u32 lb = 1; lb < SK_MAX_LABELS; lb++) {
        SkLabelProfile *p = &l->lp[lb];
        memset(p, 0, sizeof *p);
        p->top[0] = p->top[1] = p->top[2] = -1;
        memset(pool, 0, sizeof pool);
        bool any = false;
        u32 ref = 0;
        for (u32 r = 1; r <= l->nreg; r++) {
            if (l->reg[r].label != lb) continue;
            if (!any) ref = l->reg_ref[r];
            any = true;
            p->area += l->reg[r].area;
            for (u32 c = 0; c < l->ncid; c++)
                for (int k = 0; k < 4; k++) pool[c][k] += l->acc[r][c][k];
        }
        if (!any || pool[ref][3] <= 0) continue;
        f32 lab0[3] = { (f32)(pool[ref][0] / pool[ref][3]), (f32)(pool[ref][1] / pool[ref][3]), (f32)(pool[ref][2] / pool[ref][3]) };
        f32 topd[3] = { 0, 0, 0 };
        for (int mod = 0; mod < 2; mod++) {
            u32 n = 0;
            for (u32 c = 0; c < l->ncid; c++) {
                if (c == ref || l->cid_mod[c] != mod || pool[c][3] <= 0) continue;
                for (int k = 0; k < 3; k++) lab[n][k] = (f32)(pool[c][k] / pool[c][3]);
                if (!mod) {   // the costumes differing most
                    f32 e = de(lab[n], lab0);
                    for (int s = 0; s < 3; s++)
                        if (e > topd[s]) {
                            for (int u = 2; u > s; u--) topd[u] = topd[u - 1], p->top[u] = p->top[u - 1];
                            topd[s] = e, p->top[s] = l->cid_costume[c];
                            break;
                        }
                }
                n++;
            }
            profile(lab0, (const f32(*)[3])lab, n, mod ? &p->mod : &p->off);
        }
        for (int s = 0; s < 3; s++) p->top_de[s] = (u8)fminf(255.0F, topd[s] * 256.0F + 0.5F);
    }
    free(lab);
    free(l->acc);
    l->acc = NULL;
}

void sk_region_means(const SkTexMap *map, const SkImage *img, u32 step, f64 (*sum)[4], u32 *count)
{
    if (!map->ids || !img->w || !img->h || !img->rgba) return;
    if (!step) step = 1;
    for (u32 y = 0; y < map->h; y += step)
        for (u32 x = 0; x < map->w; x += step) {
            u8 r = map->ids[(size_t)y * map->w + x];
            if (!r) continue;
            u32 px = (u32)(((u64)x * 2 + 1) * img->w / (2u * map->w)), py = (u32)(((u64)y * 2 + 1) * img->h / (2u * map->h));
            const u8 *p = img->rgba + ((size_t)py * img->w + px) * 4;
            // see-through texels count for little (a hair card's gaps), but a texture whose alpha means nothing
            // (Little Mac's skin: alpha 0 everywhere) still gets its colour
            f64 w = p[3] < 50 ? 0.001 : 1.0;
            f32 lab[3];
            sk_srgb8_to_oklab(p, lab);
            sum[r][0] += lab[0] * w, sum[r][1] += lab[1] * w, sum[r][2] += lab[2] * w, sum[r][3] += w;
            count[r]++;
        }
}

// --- serialization --------------------------------------------------------------------------------------------
// u32 format, the species, counts, the regions, the label profiles, then per texture its name, size, cover and
// its three grids run-length coded ((value, run) pairs, runs up to 65535).

#define SK_FORMAT 1

static void rle8(SmWriter *w, const u8 *p, u32 n)
{
    u32 runs = 0;
    for (u32 i = 0; i < n;) {
        u32 j = i;
        while (j < n && p[j] == p[i] && j - i < 65535) j++;
        runs++;
        i = j;
    }
    sm_put_u32(w, runs);
    for (u32 i = 0; i < n;) {
        u32 j = i;
        while (j < n && p[j] == p[i] && j - i < 65535) j++;
        sm_put_u8(w, p[i]);
        sm_put_u16(w, (u16)(j - i));
        i = j;
    }
}

static void rle16(SmWriter *w, const u16 *p, u32 n)
{
    u32 runs = 0;
    for (u32 i = 0; i < n;) {
        u32 j = i;
        while (j < n && p[j] == p[i] && j - i < 65535) j++;
        runs++;
        i = j;
    }
    sm_put_u32(w, runs);
    for (u32 i = 0; i < n;) {
        u32 j = i;
        while (j < n && p[j] == p[i] && j - i < 65535) j++;
        sm_put_u16(w, p[i]);
        sm_put_u16(w, (u16)(j - i));
        i = j;
    }
}

static bool unrle8(SmReader *r, u8 *p, u32 n)
{
    u32 runs = sm_get_u32(r), at = 0;
    for (u32 i = 0; i < runs && !r->bad; i++) {
        u8 v = sm_get_u8(r);
        u32 k = sm_get_u16(r);
        if (at + k > n) return false;
        if (p) memset(p + at, v, k);
        at += k;
    }
    return !r->bad && at == n;
}

static bool unrle16(SmReader *r, u16 *p, u32 n)
{
    u32 runs = sm_get_u32(r), at = 0;
    for (u32 i = 0; i < runs && !r->bad; i++) {
        u16 v = sm_get_u16(r);
        u32 k = sm_get_u16(r);
        if (at + k > n) return false;
        for (u32 j = 0; p && j < k; j++) p[at + j] = v;
        at += k;
    }
    return !r->bad && at == n;
}

static void put_profile(SmWriter *w, const SkProfile *p) { sm_put_bytes(w, p, sizeof *p); }
static void get_profile(SmReader *r, SkProfile *p) { sm_get_bytes(r, p, sizeof *p); }

void sk_labels_write(const SkLabels *l, SmWriter *w)
{
    sm_put_u32(w, SK_FORMAT);
    sm_put_u8(w, l->species.kind), sm_put_u8(w, l->species.skin), sm_put_u8(w, l->species.body);
    sm_put_u32(w, l->ncost), sm_put_u32(w, l->nmod);
    sm_put_u32(w, l->nreg);
    for (u32 r = 1; r <= l->nreg; r++) {
        const SkRegion *g = &l->reg[r];
        sm_put_u8(w, g->label), sm_put_u8(w, g->zone), sm_put_u16(w, g->tex), sm_put_u16(w, g->island), sm_put_u8(w, g->cluster);
        sm_put_u8(w, g->flags), sm_put_u32(w, g->area);
        for (int k = 0; k < 3; k++) sm_put_f32(w, g->lab[k]);
        put_profile(w, &g->off), put_profile(w, &g->mod);
    }
    for (u32 lb = 0; lb < SK_MAX_LABELS; lb++) {
        const SkLabelProfile *p = &l->lp[lb];
        put_profile(w, &p->off), put_profile(w, &p->mod);
        sm_put_u32(w, p->area);
        for (int s = 0; s < 3; s++) sm_put_u16(w, (u16)p->top[s]), sm_put_u8(w, p->top_de[s]);
    }
    sm_put_u32(w, l->ntex);
    for (u32 i = 0; i < l->ntex; i++) {
        const SkTexMap *m = &l->tex[i];
        sm_put_str(w, m->name);
        sm_put_u16(w, m->w), sm_put_u16(w, m->h), sm_put_u16(w, m->nislands);
        sm_put_bytes(w, m->cover, sizeof m->cover);
        u32 n = (u32)m->w * m->h;
        rle8(w, m->ids, n);
        rle16(w, m->island, n);
        rle8(w, m->cluster, n);
    }
}

bool sk_labels_read(SkLabels *l, const u8 *p, size_t n, bool full)
{
    memset(l, 0, sizeof *l);
    SmReader r = { p, n, 0, false };
    if (sm_get_u32(&r) != SK_FORMAT) return false;
    l->species.kind = sm_get_u8(&r), l->species.skin = sm_get_u8(&r) != 0, l->species.body = sm_get_u8(&r);
    l->ncost = sm_get_u32(&r), l->nmod = sm_get_u32(&r);
    l->nreg = sm_get_u32(&r);
    if (l->nreg > SK_MAX_REGIONS) return false;
    for (u32 i = 1; i <= l->nreg; i++) {
        SkRegion *g = &l->reg[i];
        g->label = sm_get_u8(&r), g->zone = sm_get_u8(&r), g->tex = sm_get_u16(&r), g->island = sm_get_u16(&r), g->cluster = sm_get_u8(&r);
        g->flags = sm_get_u8(&r), g->area = sm_get_u32(&r);
        for (int k = 0; k < 3; k++) g->lab[k] = sm_get_f32(&r);
        get_profile(&r, &g->off), get_profile(&r, &g->mod);
    }
    for (u32 lb = 0; lb < SK_MAX_LABELS; lb++) {
        SkLabelProfile *q = &l->lp[lb];
        get_profile(&r, &q->off), get_profile(&r, &q->mod);
        q->area = sm_get_u32(&r);
        for (int s = 0; s < 3; s++) q->top[s] = (s16)sm_get_u16(&r), q->top_de[s] = sm_get_u8(&r);
    }
    u32 nt = sm_get_u32(&r);
    if (r.bad || nt > 4096) return false;
    l->tex = calloc(nt ? nt : 1, sizeof *l->tex);
    for (u32 i = 0; i < nt && !r.bad; i++) {
        SkTexMap *m = &l->tex[i];
        char *s = sm_get_str(&r);
        snprintf(m->name, sizeof m->name, "%s", s ? s : "");
        free(s);
        m->w = sm_get_u16(&r), m->h = sm_get_u16(&r), m->nislands = sm_get_u16(&r);
        sm_get_bytes(&r, m->cover, sizeof m->cover);
        u32 cnt = (u32)m->w * m->h;
        m->ids = malloc(cnt ? cnt : 1);
        if (full) m->island = malloc(sizeof *m->island * (cnt ? cnt : 1)), m->cluster = malloc(cnt ? cnt : 1);
        l->ntex = i + 1;
        if (!unrle8(&r, m->ids, cnt) || !unrle16(&r, m->island, cnt) || !unrle8(&r, m->cluster, cnt)) {
            sk_labels_free(l);
            return false;
        }
    }
    if (r.bad) {
        sk_labels_free(l);
        return false;
    }
    return true;
}

// --- costume rules and the recolour ---------------------------------------------------------------------------

u64 sk_tags(const SkTaxonomy *t, const char *const *tags, s32 n, bool *has_skin, char *err, size_t errlen)
{
    u64 bits = 0;
    if (has_skin) *has_skin = false;
    if (err && errlen) err[0] = 0;
    for (s32 i = 0; i < n && t; i++) {
        const char *g = tags[i];
        size_t len = strlen(g);
        u64 got = 0;
        if (len > 2 && !strcmp(g + len - 2, ".*")) {   // "group.*"
            for (s32 k = 1; k < t->n; k++)
                if (strlen(t->l[k].group) == len - 2 && !strncmp(t->l[k].group, g, len - 2)) got |= 1ull << k;
        } else if (strchr(g, '.')) {
            u8 id = sk_label_id(t, g);
            if (id) got = 1ull << id;
        } else {
            for (s32 k = 1; k < t->n; k++)
                if (!strcmp(t->l[k].group, g)) got |= 1ull << k;
        }
        if (has_skin && (!strcmp(g, "skin") || !strcmp(g, "skin.*") || !strcmp(g, "skin.skin"))) *has_skin = true;
        if (!got && err && errlen && !err[0]) snprintf(err, errlen, "unknown costume tag \"%s\"", g);
        bits |= got;
    }
    return bits;
}

void sk_identity(f32 xf[SK_XF])
{
    static const f32 kI[SK_XF] = { 1, 0, 0, 1, 0, 0, 1, 0 };
    memcpy(xf, kI, sizeof kI);
}

void sk_apply(const f32 xf[SK_XF], const f32 in[3], f32 out[3])
{
    f32 a = in[1], b = in[2];
    out[1] = xf[0] * a + xf[1] * b + xf[4];
    out[2] = xf[2] * a + xf[3] * b + xf[5];
    out[0] = xf[6] * in[0] + xf[7];
}

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

// The transform taking a region whose mean is cur to the mean (L2, C2, h2): (a, b) turned and scaled about the
// origin where the region is chromatic (whites stay white-ish relative to it), shifted where it is neutral, and
// offset so the mean lands exactly; lightness shifted by L2 - cur.L.
static void to_target(const f32 cur[3], f32 L2, f32 C2, f32 h2, f32 xf[SK_XF])
{
    f32 C1 = sk_chroma(cur[1], cur[2]), h1 = sk_hue(cur[1], cur[2]);
    f32 rad = sk_hue_diff(h2, h1) * (3.14159265F / 180.0F);
    f32 s = C1 > 1e-4F ? clampf(C2 / C1, 0.25F, 3.0F) : 1.0F;
    f32 x = clampf((C1 - 0.01F) / 0.03F, 0.0F, 1.0F);
    f32 w = x * x * (3.0F - 2.0F * x);
    f32 cs = cosf(rad) * s, sn = sinf(rad) * s;
    f32 m00 = w * cs + (1.0F - w), m01 = -w * sn, m10 = w * sn, m11 = w * cs + (1.0F - w);
    f32 ta = C2 * cosf(h2 * (3.14159265F / 180.0F)), tb = C2 * sinf(h2 * (3.14159265F / 180.0F));
    xf[0] = m00, xf[1] = m01, xf[2] = m10, xf[3] = m11;
    xf[4] = ta - (m00 * cur[1] + m01 * cur[2]);
    xf[5] = tb - (m10 * cur[1] + m11 * cur[2]);
    xf[6] = 1.0F;
    xf[7] = L2 - cur[0];
}

static bool rule_takes(const SkTaxonomy *t, const SkLabels *l, const SkRule *r, u8 label)
{
    if (!label || label >= 64 || ((r->exclude >> label) & 1)) return false;
    if (t && label < t->n && t->l[label].identity && r->mode != SK_MODE_FORCE) return false;
    if ((r->targets >> label) & 1) return true;
    return r->skin_to_body && !l->species.skin && t && sk_label_in(t, label, "body");
}

// Where `p` allows a region's mean to go toward the rule's colour: (C2, h2) from its reference colour base.
static bool natural_target(const SkRegion *g, const SkProfile *a, const SkProfile *b, bool bold, f32 Ct, f32 ht, f32 *C2, f32 *h2)
{
    u32 changed = a->changed + (b ? b->changed : 0), exotic = a->exotic + (b ? b->exotic : 0);
    if (!changed) return false;
    f32 C0 = sk_chroma(g->lab[1], g->lab[2]), h0 = sk_hue(g->lab[1], g->lab[2]);
    f32 lo = fminf((f32)a->hmin * 2.0F, 0.0F), hi = fmaxf((f32)a->hmax * 2.0F, 0.0F);
    f32 cmin = a->cmin / 512.0F, cmax = a->cmax / 512.0F, lim = a->de_max / 256.0F;
    if (b && b->n) {
        lo = fminf(lo, (f32)b->hmin * 2.0F), hi = fmaxf(hi, (f32)b->hmax * 2.0F);
        cmin = fminf(cmin, b->cmin / 512.0F), cmax = fmaxf(cmax, b->cmax / 512.0F), lim = fmaxf(lim, b->de_max / 256.0F);
    }
    if (bold) lo -= 30.0F, hi += 30.0F, cmin *= 0.8F, cmax *= 1.3F, lim = fmaxf(lim * 1.5F, 0.08F);
    else lim = fmaxf(lim * 1.25F, 0.05F);
    f32 h;
    if (C0 >= 0.03F) {
        f32 o = sk_hue_diff(ht, h0);
        if (!(bold && exotic)) o = clampf(o, lo, hi);
        h = h0 + o;
    } else {
        h = exotic ? ht : h0;   // a neutral takes a hue only where the costumes gave it one
    }
    f32 C = clampf(Ct, cmin, cmax);
    // no further from the reference than the costumes went (shrunk toward it in hue and chroma)
    f32 tt = 1.0F;
    for (int it = 0; it < 16; it++) {
        f32 hh = h0 + sk_hue_diff(h, h0) * tt, cc = C0 + (C - C0) * tt;
        f32 da = cc * cosf(hh * 3.14159265F / 180.0F) - g->lab[1], db = cc * sinf(hh * 3.14159265F / 180.0F) - g->lab[2];
        if (sqrtf(da * da + db * db) <= lim) break;
        tt *= 0.85F;
    }
    *C2 = C0 + (C - C0) * tt;
    *h2 = C0 >= 0.03F ? h0 + sk_hue_diff(h, h0) * tt : h;
    return true;
}

u32 sk_transforms(const SkTaxonomy *t, const SkLabels *l, const f32 (*mean)[3], const u32 *count, const SkRule *rules, s32 nrules, f32 *xf)
{
    u32 changed = 0;
    for (u32 r = 0; r <= l->nreg; r++) sk_identity(xf + (size_t)r * SK_XF);
    for (u32 r = 1; r <= l->nreg; r++) {
        if (count && !count[r]) continue;
        const SkRegion *g = &l->reg[r];
        const SkRule *rule = NULL;
        for (s32 i = nrules - 1; i >= 0 && !rule; i--)
            if (rule_takes(t, l, &rules[i], g->label)) rule = &rules[i];
        if (!rule) continue;
        const f32 *cur = mean ? mean[r] : g->lab;
        f32 Lt = rule->lab[0], Ct = sk_chroma(rule->lab[1], rule->lab[2]), ht = sk_hue(rule->lab[1], rule->lab[2]);
        f32 L2 = cur[0], C2 = Ct, h2 = ht;
        if (rule->mode == SK_MODE_FORCE) {
            if (!rule->keep_shading) L2 = Lt;
        } else {
            if (!natural_target(g, &g->off, rule->mode == SK_MODE_BOLD ? &g->mod : NULL, rule->mode == SK_MODE_BOLD, Ct, ht, &C2, &h2)) continue;
            if (!rule->keep_shading) L2 = cur[0] + clampf(Lt - cur[0], -0.1F, 0.1F);
        }
        L2 = clampf(L2, 0.02F, 0.98F);
        // force, keeping the shading: where the gamut holds too little of the colour at this lightness (a pale
        // skin can't be a saturated blue), the region's mean moves toward the colour's lightness until it holds
        // 60% of its chroma, at most 0.25; every texel keeps its offset from the mean
        if (rule->mode == SK_MODE_FORCE && rule->keep_shading && sk_max_chroma(L2, h2) < 0.6F * C2) {
            f32 best = L2;
            for (int i = 1; i <= 25; i++) {
                f32 Lc = cur[0] + (Lt - cur[0]) * (f32)i / 25.0F;
                if (fabsf(Lc - cur[0]) > 0.25F) break;
                best = Lc;
                if (sk_max_chroma(Lc, h2) >= 0.6F * C2) break;
            }
            L2 = clampf(best, 0.02F, 0.98F);
        }
        f32 cap = sk_max_chroma(L2, h2) * 0.95F;
        if (C2 > cap) C2 = cap;
        to_target(cur, L2, C2, h2, xf + (size_t)r * SK_XF);
        changed++;
    }
    return changed;
}

int sk_mode_parse(const char *s)
{
    return !s ? -1 : !strcmp(s, "natural") ? SK_MODE_NATURAL : !strcmp(s, "bold") ? SK_MODE_BOLD : !strcmp(s, "force") ? SK_MODE_FORCE : -1;
}

bool sk_rule_make(const SkTaxonomy *t, const char *const *targets, s32 nt, const char *const *exclude, s32 ne, const char *color,
                  const char *mode, bool keep_shading, SkRule *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    if (err && errlen) err[0] = 0;
    int m = sk_mode_parse(mode && *mode ? mode : "natural");
    if (m < 0) {
        snprintf(err, errlen, "mode: natural, bold or force");
        return false;
    }
    if (!sk_parse_hex(color, out->lab)) {
        snprintf(err, errlen, "color: \"#rrggbb\"");
        return false;
    }
    char e2[128] = "";
    out->targets = sk_tags(t, targets, nt, &out->skin_to_body, err, errlen);
    out->exclude = sk_tags(t, exclude, ne, NULL, e2, sizeof e2);
    if (err && errlen && !err[0] && e2[0]) snprintf(err, errlen, "%s", e2);
    out->mode = (u8)m;
    out->keep_shading = keep_shading;
    return true;
}
