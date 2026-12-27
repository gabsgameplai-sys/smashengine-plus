// melee_trophy.c — see melee_trophy.h. Render-side: never linked into the sim.
#include "melee_trophy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_dat.h"
#include "melee_game.h"
#include "sm_lock.h"

#define TY_MODEL_ENTRY 0x54u   // ToyModelFile: s32 id, char archive[0x20], char symbol[0x30]
#define TY_INIT_ENTRY 0x24u    // TrophyData: s32 id, s32 x04, f32 X Y Z MS SS MD, s8 x20 x21
#define TY_TEXT_NAME 3         // SdToy: string id + 3 (the table starts with its header strings)
#define TY_TEXT_DESC 3         // SdToyExp
#define TY_TEXT_LINE_A 0x129   // SdToyExp: the first info line (id + 0x129)
#define TY_TEXT_LINE_B 0x24F   // the second (id + 0x24F)
#define TY_TEXT_BUF 2048

// --- HSD archives, read in place (the tables here carry no pointers) -----------------------------------------------------

typedef struct TyArc {
    u8 *buf;
    u32 size, dsize, nreloc;
} TyArc;

static bool arc_open(TyArc *a, const char *name)
{
    memset(a, 0, sizeof *a);
    a->buf = melee_read_file(name, &a->size);
    if (!a->buf) return false;
    if (a->size < 0x20 || be_u32(a->buf) != a->size) {
        free(a->buf);
        memset(a, 0, sizeof *a);
        return false;
    }
    a->dsize = be_u32(a->buf + 4);
    a->nreloc = be_u32(a->buf + 8);
    return true;
}
static void arc_close(TyArc *a)
{
    free(a->buf);
    memset(a, 0, sizeof *a);
}
static const u8 *arc_data(const TyArc *a) { return a->buf + 0x20; }

// A public root's offset in the data block, -1 if absent.
static s64 arc_root(const TyArc *a, const char *name)
{
    u32 npub = be_u32(a->buf + 12), next = be_u32(a->buf + 16);
    u32 pub = 0x20 + a->dsize + a->nreloc * 4, syms = pub + (npub + next) * 8;
    if (syms > a->size) return -1;
    for (u32 i = 0; i < npub; i++) {
        u32 nm = syms + be_u32(a->buf + pub + i * 8 + 4);
        if (nm < a->size && !strncmp((const char *)a->buf + nm, name, a->size - nm)) return be_u32(a->buf + pub + i * 8);
    }
    return -1;
}

// --- the tables -----------------------------------------------------------------------------------------------------------

typedef struct TyTables {
    bool tried, ok;
    u64 source;
    s32 n;                     // trophies
    TyArc model, init, text, exp;
    s64 model_us;              // tyModelFileUsTbl's offset, -1 none
    s64 init_root;
    bool us_text;              // the .usd text (the only one decoded)
} TyTables;
static TyTables s_t;

static void tables_free(void)
{
    arc_close(&s_t.model);
    arc_close(&s_t.init);
    arc_close(&s_t.text);
    arc_close(&s_t.exp);
    memset(&s_t, 0, sizeof s_t);
}

static bool tables(void)
{
    if (!melee_is_open()) return false;
    if (s_t.tried && s_t.source != melee_source()) tables_free();   // another disc opened since
    if (s_t.tried) return s_t.ok;
    s_t.tried = true;
    s_t.source = melee_source();
    sm_lock(SM_GAME_MELEE);
    bool ok = arc_open(&s_t.model, "TyDataf.dat");
    s64 root = ok ? arc_root(&s_t.model, "tyModelFileTbl") : -1;
    s64 us = ok ? arc_root(&s_t.model, "tyModelFileUsTbl") : -1;
    ok = ok && root == 0 && us > 0;
    if (ok) {
        s_t.model_us = us;
        s_t.n = (s32)(us / (s64)TY_MODEL_ENTRY);
        s_t.us_text = true;
        ok = arc_open(&s_t.init, "TyDatai.usd") || (s_t.us_text = false, arc_open(&s_t.init, "TyDatai.dat"));
        s_t.init_root = ok ? arc_root(&s_t.init, "tyInitModelTbl") : -1;
        ok = ok && s_t.init_root >= 0;
    }
    if (ok) {   // the text is optional: a disc without it still shows the models
        if (!arc_open(&s_t.text, s_t.us_text ? "SdToy.usd" : "SdToy.dat") || !arc_open(&s_t.exp, s_t.us_text ? "SdToyExp.usd" : "SdToyExp.dat")) {
            arc_close(&s_t.text);
            arc_close(&s_t.exp);
        }
    }
    sm_unlock(SM_GAME_MELEE);
    if (!ok) tables_free(), s_t.tried = true, s_t.source = melee_source();
    s_t.ok = ok;
    return ok;
}

s32 melee_trophy_count(void) { return tables() ? s_t.n : 0; }

// trophy id -> its model row (the US table's five replace the main table's where a US disc runs: Toy_8030813C)
static const u8 *model_row(s32 id)
{
    const u8 *d = arc_data(&s_t.model);
    if (s_t.us_text) {
        u32 n = (s_t.model.dsize - (u32)s_t.model_us) / TY_MODEL_ENTRY;
        for (u32 i = 0; i < n; i++) {
            const u8 *r = d + s_t.model_us + i * TY_MODEL_ENTRY;
            if (be_s32(r) == id) return r;
        }
    }
    for (s32 i = 0; i < s_t.n; i++) {
        const u8 *r = d + (u32)i * TY_MODEL_ENTRY;
        if (be_s32(r) == id) return r;
    }
    return NULL;
}

static const u8 *init_row(s32 id)
{
    const u8 *d = arc_data(&s_t.init) + s_t.init_root;
    for (u32 i = 0; (i + 1) * TY_INIT_ENTRY <= s_t.init.dsize; i++) {
        const u8 *r = d + i * TY_INIT_ENTRY;
        s32 rid = be_s32(r);
        if (rid == id) return r;
        if (rid < 0) break;
    }
    return NULL;
}

bool melee_trophy_params(s32 index, MeleeTrophyParams *p)
{
    memset(p, 0, sizeof *p);
    if (!tables() || index < 0 || index >= s_t.n) return false;
    const u8 *row = model_row(index);
    const u8 *ini = init_row(index);
    if (!row || !ini) return false;
    p->id = index;
    snprintf(p->file, sizeof p->file, "%.15s", (const char *)row + 4);
    for (int k = 0; k < 3; k++) p->pos[k] = be_f32(ini + 8 + 4 * k);
    p->scale = be_f32(ini + 0x14);
    p->stand_scale = be_f32(ini + 0x18);
    p->yaw_deg = be_f32(ini + 0x1C);
    return true;
}

// --- the game's text (HSD_SisLib strings) ---------------------------------------------------------------------------------
// A string is a run of codes ended by 0D 00: a glyph is two bytes (the page 0x20, 0x21 or 0x40, then the glyph), 03 a
// line break, 01 0C r g b a colour. Page 0x20 numbers the digits 0..9 then A..Z then a..z, with the punctuation near
// its end; the few glyphs outside that are named below (read off the game's own texts: "Pok\xC3\xA9mon", "1080 degrees",
// "Game & Watch", "Ray Mk II").

static const char *glyph(u8 page, u8 g)
{
    static char one[2];
    if (page == 0x20) {
        if (g <= 9) return one[0] = (char)('0' + g), one;
        if (g <= 0x23) return one[0] = (char)('A' + g - 0x0A), one;
        if (g <= 0x3D) return one[0] = (char)('a' + g - 0x24), one;
        switch (g) {
        case 0xE3: return " ";
        case 0xE6: return ",";
        case 0xE7: return ".";
        case 0xE9: return ":";
        case 0xEA: return ";";
        case 0xEB: return "?";
        case 0xEC: return "!";
        case 0xF0: return "/";
        case 0xF3: return "'";
        case 0xF4: return "\"";
        case 0xF5: return "(";
        case 0xF6: return ")";
        case 0xFC: return "-";
        default: return "?";
        }
    }
    if (page == 0x21) return g == 0x03 ? "%" : g == 0x05 ? "&" : "?";
    if (page == 0x40) return g == 0 ? "\xC3\xA9" : g == 1 ? "\xC2\xB0" : g == 2 ? "II" : "?";
    return "?";
}

// String `idx` of a text archive into out (UTF-8). Line breaks join with a space (a double one is a paragraph break "\n").
static bool sis_string(const TyArc *a, u32 idx, char *out, size_t cap)
{
    if (cap) out[0] = 0;
    if (!a->buf || idx >= a->nreloc || !cap) return false;
    const u8 *d = arc_data(a);
    u32 off = be_u32(d + 4 * idx);
    size_t n = 0;
    int breaks = 0;
    for (u32 i = off; i < a->dsize;) {
        u8 c = d[i];
        if (c == 0 || c == 0x0D) break;
        const char *g = NULL;
        if (c == 0x20 || c == 0x21 || c == 0x40) {
            if (i + 1 >= a->dsize) break;
            g = glyph(c, d[i + 1]);
            i += 2;
        } else if (c == 0x01) {
            i += 2 + (i + 1 < a->dsize && d[i + 1] == 0x0C ? 3 : 0);
            continue;
        } else if (c == 0x03) {
            breaks++;
            i++;
            continue;
        } else {
            i++;   // (a control this reader doesn't know: skipped)
            continue;
        }
        if (breaks) {
            if (n && out[n - 1] != ' ' && out[n - 1] != '\n' && n + 1 < cap) out[n++] = breaks > 1 ? '\n' : ' ';
            else if (breaks > 1 && n && out[n - 1] == ' ') out[n - 1] = '\n';
            breaks = 0;
        }
        size_t gl = strlen(g);
        if (n + gl >= cap) break;
        memcpy(out + n, g, gl);
        n += gl;
    }
    while (n && (out[n - 1] == ' ' || out[n - 1] == '\n')) n--;
    out[n] = 0;
    return true;
}

static void copy_utf8(char *dst, size_t cap, const char *src)
{
    if (!dst || !cap) return;
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n && ((u8)src[n] & 0xC0) == 0x80) n--;   // not inside a character
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

bool melee_trophy_info(s32 index, char *stem, size_t nstem, char *name, size_t nname, char *series, size_t nseries, char *desc,
                       size_t ndesc)
{
    if (!tables() || index < 0 || index >= s_t.n) return false;
    const u8 *row = model_row(index);
    if (!row) return false;
    if (stem) {
        char f[16];
        snprintf(f, sizeof f, "%.15s", (const char *)row + 4);
        char *dot = strrchr(f, '.');
        if (dot) *dot = 0;
        copy_utf8(stem, nstem, f);
    }
    char buf[TY_TEXT_BUF];
    bool text = s_t.us_text && s_t.text.buf && s_t.exp.buf;
    if (name) {
        buf[0] = 0;
        if (text) sis_string(&s_t.text, (u32)index + TY_TEXT_NAME, buf, sizeof buf);
        copy_utf8(name, nname, buf);
    }
    if (series) {
        char a[200] = "", b[200] = "";
        if (text) {
            sis_string(&s_t.exp, (u32)index + TY_TEXT_LINE_A, a, sizeof a);
            sis_string(&s_t.exp, (u32)index + TY_TEXT_LINE_B, b, sizeof b);
        }
        snprintf(buf, sizeof buf, "%s%s%s", a, a[0] && b[0] ? " / " : "", b);
        copy_utf8(series, nseries, buf);
    }
    if (desc) {
        buf[0] = 0;
        if (text) sis_string(&s_t.exp, (u32)index + TY_TEXT_DESC, buf, sizeof buf);
        copy_utf8(desc, ndesc, buf);
    }
    return true;
}

// --- models ---------------------------------------------------------------------------------------------------------------

static bool read_joint(const char *file, const char *symbol, DataArena *a, DataAddr *joint, DataAddr *matanim, const char *matsym,
                       char *err, size_t errlen)
{
    u32 size;
    sm_lock(SM_GAME_MELEE);
    u8 *buf = melee_read_file(file, &size);
    sm_unlock(SM_GAME_MELEE);
    if (!buf) {
        snprintf(err, errlen, "%s: not on the disc", file);
        return false;
    }
    data_arena_init(a, size + 4096);
    MeleeDat d;
    bool ok = melee_dat_load(a, buf, size, &d);
    free(buf);
    if (ok) {
        *joint = melee_dat_root(&d, symbol);
        *matanim = matsym ? melee_dat_root(&d, matsym) : 0;
        for (u32 i = 0; i < d.nroots; i++) free(d.root_names[i]);
        free(d.root_names);
        free(d.roots);
    }
    if (!ok || !*joint) {
        snprintf(err, errlen, "%s: %s", file, ok ? "no joint root" : "not an HSD archive");
        data_arena_free(a);
        return false;
    }
    return true;
}

void melee_model_bounds(const RmModel *rm, Vec3 *mn, Vec3 *mx)
{
    *mn = (Vec3){ 1e30F, 1e30F, 1e30F };
    *mx = (Vec3){ -1e30F, -1e30F, -1e30F };
    for (u32 i = 0; i < rm->nv; i++) {
        const f32 *p = rm->v[i].pos;
        if (p[0] < mn->x) mn->x = p[0];
        if (p[1] < mn->y) mn->y = p[1];
        if (p[2] < mn->z) mn->z = p[2];
        if (p[0] > mx->x) mx->x = p[0];
        if (p[1] > mx->y) mx->y = p[1];
        if (p[2] > mx->z) mx->z = p[2];
    }
    if (!rm->nv) *mn = *mx = (Vec3){ 0, 0, 0 };
}

bool melee_trophy_model_load(MeleeTrophyModel *t, s32 index, char *err, size_t errlen)
{
    memset(t, 0, sizeof *t);
    if (!melee_trophy_params(index, &t->p)) {
        snprintf(err, errlen, "no trophy %d", (int)index);
        return false;
    }
    const u8 *row = model_row(index);
    char sym[0x31];
    snprintf(sym, sizeof sym, "%.48s", (const char *)row + 0x24);
    DataArena a;
    DataAddr joint, mat;
    if (!read_joint(t->p.file, sym, &a, &joint, &mat, NULL, err, errlen)) return false;
    bool ok = melee_static_model_load(&t->im, &a, joint, 0, 0.0F, err, errlen);
    data_arena_free(&a);
    if (!ok) {
        melee_item_model_free(&t->im);
        return false;
    }
    melee_model_bounds(&t->im.rm, &t->bmin, &t->bmax);
    return true;
}

void melee_trophy_model_free(MeleeTrophyModel *t) { melee_item_model_free(&t->im); }

bool melee_trophy_stand_load(MeleeItemModel *m, char *err, size_t errlen)
{
    DataArena a;
    DataAddr joint, mat;
    if (!read_joint("TyStand.dat", "ToyStandModel_TopN_joint", &a, &joint, &mat, "ToyStandModel_TopN_ACTION_action2_matanim_joint", err,
                    errlen))
        return false;
    bool ok = melee_static_model_load(m, &a, joint, mat, 10.0F, err, errlen);   // ref: toy.c:_Toy_80307F64 (action2 at frame 10)
    data_arena_free(&a);
    if (!ok) melee_item_model_free(m);
    return ok;
}

// --- the lights -----------------------------------------------------------------------------------------------------------

u32 melee_trophy_lights(MeleeLight *out, u32 max)
{
    u32 size;
    if (!melee_is_open()) return 0;
    sm_lock(SM_GAME_MELEE);
    u8 *buf = melee_read_file("TyLight.dat", &size);
    sm_unlock(SM_GAME_MELEE);
    if (!buf) return 0;
    u32 n = 0;
    TyArc a = { buf, size, 0, 0 };
    if (size >= 0x20 && be_u32(buf) == size) {
        a.dsize = be_u32(buf + 4);
        a.nreloc = be_u32(buf + 8);
        s64 root = arc_root(&a, "ScToyLightMaster0_scene_lights");
        const u8 *d = arc_data(&a);
        for (u32 i = 0; root >= 0 && i < 16 && n < max; i++) {
            u32 ll = be_u32(d + root + 4 * i);   // the data block's own offsets (nothing is relocated here)
            if (!ll || ll + 4 > a.dsize) break;
            u32 ds = be_u32(d + ll);
            if (!ds || ds + 0x18 > a.dsize) break;
            u16 flags = (u16)(d[ds + 8] << 8 | d[ds + 9]);
            u32 type = flags & 3;
            if (type > 1 || (flags & 0x20)) continue;   // the set holds ambient and infinite lights (the others: not drawn)
            MeleeLight *l = &out[n++];
            memset(l, 0, sizeof *l);
            l->type = (u8)type;
            l->flags = flags;
            memcpy(l->col, d + ds + 12, 4);
            u32 w = be_u32(d + ds + 0x10);
            if (w && w + 16 <= a.dsize) l->pos = (Vec3){ be_f32(d + w + 4), be_f32(d + w + 8), be_f32(d + w + 12) };
            l->a[0] = l->k[0] = 1.0F;
        }
    }
    free(buf);
    return n;
}
