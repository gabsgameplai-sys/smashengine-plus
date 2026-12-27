// vicfxindex.c — see vicfxindex.h. The shared part (the lists, the rows, the extraction, the index reader) and Melee's
// collector; another game's collector goes in vicfxindex_<game>.c and its entry in vicfx_collector.
#include "vicfxindex.h"

#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "melee_dat.h"
#include "melee_fighters.h"
#include "melee_game.h"
#include "melee_script.h"
#include "sm_cache.h"
#include "sm_lock.h"
#include "sm_path.h"
#include "sm_script.h"
#include "victoryx.h"

const char *const kVicFxKindNames[VICFX_KINDS] = { "effect", "effect_stop", "prop", "prop_hide", "part", "part_revert", "part_remove",
                                                    "face", "vis", "trail", "colour", "marker" };

// --- the lists -------------------------------------------------------------------------------------------------------

void vicfx_list_free(VicFxList *l)
{
    free(l->ev);
    memset(l, 0, sizeof *l);
}

VicFxEv *vicfx_list_add(VicFxList *l, const char *motion, f32 frame, u8 kind)
{
    if (l->n == l->cap) {
        u32 cap = l->cap ? l->cap * 2 : 64;
        VicFxEv *e = realloc(l->ev, sizeof *e * cap);
        if (!e) return NULL;
        l->ev = e, l->cap = cap;
    }
    VicFxEv *e = &l->ev[l->n++];
    memset(e, 0, sizeof *e);
    snprintf(e->motion, sizeof e->motion, "%s", motion);
    e->frame = frame < 0.0F ? 0.0F : frame;
    e->kind = kind;
    e->id = -1, e->bone = -1, e->scale = 1.0F;
    return e;
}

void vicfx_list_mark(VicFxList *l, const char *motion)
{
    for (u32 i = 0; i < l->n; i++)
        if (!strcmp(l->ev[i].motion, motion)) return;
    vicfx_list_add(l, motion, 0.0F, VICFX_MARKER);
}

// --- rows --------------------------------------------------------------------------------------------------------------

size_t vicfx_row_text(const char *fighter, s32 gkind, const VicFxEv *e, char *out, size_t n)
{
    char raw[VICFX_RAW * 9 + 2] = "-";
    for (u32 i = 0; i < e->nraw && i < VICFX_RAW; i++) {
        size_t l = i ? strlen(raw) : 0;
        snprintf(raw + l, sizeof raw - l, "%s%08x", i ? "," : "", (unsigned)e->raw[i]);
    }
    int k = snprintf(out, n, "%s\t%d\t%s\t%.3f\t%s\t%d\t%s\t%d\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%u\t%u\t%d\t%d\t%s", fighter, (int)gkind, e->motion,
                     (double)e->frame, e->kind < VICFX_KINDS ? kVicFxKindNames[e->kind] : "marker", (int)e->id, e->name[0] ? e->name : "-",
                     (int)e->bone, (double)e->off[0], (double)e->off[1], (double)e->off[2], (double)e->rot[0], (double)e->rot[1], (double)e->rot[2],
                     (double)e->scale, (unsigned)e->follow, (unsigned)e->end, (int)e->a, (int)e->b, raw);
    return k < 0 ? 0 : (size_t)k;
}

static char *field(char **p)
{
    char *s = *p;
    if (!s) return NULL;
    char *tab = strchr(s, '\t');
    if (tab) *tab = 0, *p = tab + 1;
    else *p = NULL;
    return s;
}

bool vicfx_row_parse(const char *line, char *fighter, size_t fn, s32 *gkind, VicFxEv *e)
{
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", line);
    size_t l = strlen(buf);
    while (l && (buf[l - 1] == '\n' || buf[l - 1] == '\r')) buf[--l] = 0;
    if (!l || buf[0] == '#') return false;
    char *c = buf, *f0 = field(&c), *fk = field(&c), *f[19];
    for (int i = 0; i < 19; i++) f[i] = i ? field(&c) : f0;
    if (!fk || !f[18] || !f[0][0] || !f[1][0]) return false;
    memset(e, 0, sizeof *e);
    snprintf(fighter, fn, "%s", f[0]);
    *gkind = (s32)strtol(fk, NULL, 10);
    snprintf(e->motion, sizeof e->motion, "%s", f[1]);
    e->frame = strtof(f[2], NULL);
    e->kind = VICFX_MARKER;
    for (u8 k = 0; k < VICFX_KINDS; k++)
        if (!strcmp(f[3], kVicFxKindNames[k])) e->kind = k;
    e->id = (s32)strtol(f[4], NULL, 10);
    if (strcmp(f[5], "-")) snprintf(e->name, sizeof e->name, "%s", f[5]);
    e->bone = (s32)strtol(f[6], NULL, 10);
    for (int k = 0; k < 3; k++) e->off[k] = strtof(f[7 + k], NULL), e->rot[k] = strtof(f[10 + k], NULL);
    e->scale = strtof(f[13], NULL);
    e->follow = (u8)strtoul(f[14], NULL, 10), e->end = (u8)strtoul(f[15], NULL, 10);
    e->a = (s32)strtol(f[16], NULL, 10), e->b = (s32)strtol(f[17], NULL, 10);
    for (char *p = f[18]; strcmp(f[18], "-") && *p && e->nraw < VICFX_RAW;) {
        char *end;
        unsigned long v = strtoul(p, &end, 16);
        if (end == p) break;
        e->raw[e->nraw++] = (u32)v;
        p = *end == ',' ? end + 1 : end;
    }
    return true;
}

// --- Melee: the demo motions of ftData.x14 (Pl<Xx>.dat), as vic_collect_melee reads their sounds -----------------------

typedef struct MeleeFxWalk {
    VicFxList *out;
    const char *motion;
    u32 unknown[64];   // cosmetic opcodes seen and not listed (the log's)
} MeleeFxWalk;

static void melee_dat_free(MeleeDat *d)
{
    for (u32 i = 0; i < d->nroots; i++) free(d->root_names[i]);
    free(d->root_names);
    free(d->roots);
    memset(d, 0, sizeof *d);
}

static bool arena_has(const DataArena *a, DataAddr v, u32 n) { return v >= a->base && v + n <= a->base + a->used; }

static VicFxEv *raw_ev(MeleeFxWalk *w, f32 frame, u8 kind, const u32 *r, u32 nr)
{
    VicFxEv *e = vicfx_list_add(w->out, w->motion, frame, kind);
    if (!e) return NULL;
    for (u32 i = 0; i < nr && i < VICFX_RAW; i++) e->raw[e->nraw++] = r[i];
    return e;
}

static u32 melee_fx_op(void *user, f32 frame, const u32 *args, u32 nargs)
{
    MeleeFxWalk *w = user;
    if (nargs < 1) return SM_SOP_NEXT;
    if (args[0] == MELEE_SOP_VISIBILITY && nargs >= 3) {   // 23 held item / 24 article / 25 the fighter (ftAction_80071F34 ..)
        VicFxEv *e = vicfx_list_add(w->out, w->motion, frame, VICFX_VIS);
        if (e) e->a = (s32)args[1], e->b = (s32)args[2];
        return SM_SOP_NEXT;
    }
    if (args[0] == MELEE_SOP_SWORD_ITEM && nargs >= 4) {   // 2D: a held sword item's length (a match's item; none in the demo rows)
        if (w->unknown[0x2D]++ == 0 && getenv("SM_VICFX_DUMP")) fprintf(stderr, "vicfx: %s 2D sword item\n", w->motion);
        return SM_SOP_NEXT;
    }
    if (args[0] == MELEE_SOP_PART_ANIM && nargs >= 4) {    // 29: a part's own animation (ftAnim_ApplyPartAnim)
        VicFxEv *e = vicfx_list_add(w->out, w->motion, frame, VICFX_PART);
        if (e) e->a = 100 + (s32)args[1], e->b = (s32)args[2], e->id = -1;   // (a >= 100: a part animation, not a model switch)
        return SM_SOP_NEXT;
    }
    if (args[0] != MELEE_SOP_COSMETIC || nargs < 2) return SM_SOP_NEXT;
    const u32 *r = args + 1;
    const u32 nr = nargs - 1, op = r[0] >> 26;
    if (getenv("SM_VICFX_DUMP")) {
        fprintf(stderr, "vicfx:   %-10s f%6.1f op %02X", w->motion, (double)frame, (unsigned)op);
        for (u32 i = 0; i < nr && i < 6; i++) fprintf(stderr, " %08x", (unsigned)r[i]);
        fprintf(stderr, "\n");
    }
    switch (op) {
    case 0x0A: {   // ref: ftaction.c:ftAction_80071028 (ftCo_8009F834): the bone, offset, random range, the id's spawn kind
        if (nr < 5) break;
        VicFxEv *e = raw_ev(w, frame, VICFX_EFFECT, r, nr);
        if (!e) break;
        e->bone = (s32)((r[0] >> 18) & 0xFF);
        e->id = (s32)(r[1] >> 16);
        e->off[0] = 0.003906F * (f32)(s16)(r[2] >> 16), e->off[1] = 0.003906F * (f32)(s16)(r[2] & 0xFFFF), e->off[2] = 0.003906F * (f32)(s16)(r[3] >> 16);
        e->end = (r[0] >> 16) & 1 ? VICFX_END_CHANGE : VICFX_END_LIFE;
        e->follow = VICFX_FOLLOW_GAME;   // (on the joint or at its point by the id: melee_vfx.c script_gfx)
        e->a = (s32)((r[0] >> 17) & 1);  // the common bone table
        break;
    }
    case 0x1F: {   // ref: ftAction_80071D40 -> ftParts_80074B0C (set_dobj_flags: idx s7, value s19; as melee_model.c)
        VicFxEv *e = raw_ev(w, frame, VICFX_PART, r, 1);
        if (e) e->a = (s32)(r[0] << 6) >> 25, e->b = (s32)(r[0] << 13) >> 13;
        break;
    }
    case 0x20: raw_ev(w, frame, VICFX_PART_REVERT, r, 1); break;   // ref: ftAction_80071D94 -> ftParts_80074A8C
    case 0x21: raw_ev(w, frame, VICFX_PART_REMOVE, r, 1); break;   // ref: ftAction_80071DCC -> ftParts_80074ACC
    case 0x28: {   // ref: ftAction_800726F4 -> ftAnim_800704F0 (set_tex_anim: b bit 25, idx s7, idx2 s7, frame s11)
        s32 idx = (s32)(r[0] << 7) >> 25, idx2 = (s32)(r[0] << 14) >> 25, f = (s32)(r[0] << 21) >> 21;
        VicFxEv *e = raw_ev(w, frame, VICFX_FACE, r, 1);
        if (e) e->a = idx, e->b = f;
        if (r[0] & (1u << 25)) {
            e = raw_ev(w, frame, VICFX_FACE, r, 1);
            if (e) e->a = idx2, e->b = f;
        }
        break;
    }
    case 0x2E: {   // ref: ftAction_80072A5C -> ftCo_800BFFD0 (a colour animation: id, argument)
        VicFxEv *e = raw_ev(w, frame, VICFX_COLOUR, r, nr);
        if (e) e->id = (s32)((r[0] >> 18) & 0xFF), e->a = (s32)(r[0] & 0x3FFFF);
        break;
    }
    case 0x2F: {   // ref: ftAction_80072ABC -> ftCo_800C0200 (the colour animation ended)
        VicFxEv *e = raw_ev(w, frame, VICFX_COLOUR, r, nr);
        if (e) e->id = -1, e->a = (s32)(r[0] & 0x3FFFFFF);
        break;
    }
    case 0x31: {   // ref: ftAction_80072B3C (x2100: the sword trail, ftafterimage.c)
        VicFxEv *e = raw_ev(w, frame, VICFX_TRAIL, r, nr);
        if (e) e->a = (s32)(r[0] & 0xFF), e->b = (r[0] & 0xFF) != 0xFF;
        break;
    }
    case 0x11: case 0x12: case 0x26: case 0x27: break;   // sounds: victoryx.c
    case 0x36: case 0x37: break;                           // footsteps and landings: the floor's, none on a select screen
    case 0x2B: case 0x2C: break;                           // rumble
    default:
        w->unknown[op]++;
        break;
    }
    return SM_SOP_NEXT;
}

// MELEE_DEMO_* (melee_model.h) rows of ftData.x14 by the pose names (models.c bake_demo; ref: ftdemo.c)
static const struct { s32 row; const char *motion; } kMeleeFxRows[] = {
    { 8, "wait" }, { 7, "selected" }, { 0, "win1" }, { 1, "win1_wait" }, { 2, "win2" }, { 3, "win2_wait" },
    { 5, "win3" }, { 6, "win3_wait" }, { 9, "lose" },
};

s32 vicfx_collect_melee(s32 kind, const char *fid, VicFxList *out, FILE *log)
{
    (void)fid;
    if (kind < 0 || kind >= (s32)(sizeof kMeleeFighters / sizeof kMeleeFighters[0])) return -1;
    u32 size = 0;
    u8 *buf = melee_read_file(kMeleeFighters[kind].file, &size);
    if (!buf) return -1;
    DataArena a;
    data_arena_init(&a, size + 64);
    MeleeDat d;
    s32 found = -1;
    if (melee_dat_load(&a, buf, size, &d)) {
        DataAddr fd = melee_dat_root(&d, kMeleeFighters[kind].root);
        if (fd && arena_has(&a, fd, 0x50)) {
            found = 0;
            DataAddr tab = be_u32(data_ptr(&a, fd) + 0x14);
            MeleeFxWalk w;
            memset(&w, 0, sizeof w);
            w.out = out;
            for (u32 i = 0; tab && i < sizeof kMeleeFxRows / sizeof kMeleeFxRows[0]; i++) {
                DataAddr e = tab + (u32)kMeleeFxRows[i].row * 0x18;
                if (!arena_has(&a, e, 0x18) || !be_u32(data_ptr(&a, e)) || !be_u32(data_ptr(&a, e + 8))) continue;   // (no such motion)
                DataAddr sc = be_u32(data_ptr(&a, e + 0xC));
                MeleeScriptDiag diag;
                memset(&diag, 0, sizeof diag);
                const Script *s = sc && arena_has(&a, sc, 4) ? melee_script_translate(&a, sc, kMeleeFxRows[i].motion, &diag) : NULL;
                w.motion = kMeleeFxRows[i].motion;
                vic_walk(s, 900.0F, melee_fx_op, &w);
                if (s) melee_script_free(s);
                vicfx_list_mark(out, kMeleeFxRows[i].motion);
                found++;
            }
            for (u32 op = 0; log && op < 64; op++)
                if (w.unknown[op]) fprintf(log, "victory fx: melee %s: command %02X x%u not listed\n", kMeleeFighters[kind].name, (unsigned)op, (unsigned)w.unknown[op]);
        } else if (log) fprintf(log, "victory fx: melee %s: no %s\n", kMeleeFighters[kind].file, kMeleeFighters[kind].root);
        melee_dat_free(&d);
    }
    data_arena_free(&a);
    free(buf);
    return found;
}

// --- the extraction --------------------------------------------------------------------------------------------------

VicFxCollect vicfx_collector(s32 game)
{
    switch (game) {
    case MGAME_MELEE: return vicfx_collect_melee;
    case MGAME_ULTIMATE: return vicfx_collect_ult;
    case MGAME_BRAWL: return vicfx_collect_brawl;

    case MGAME_SSB64: return vicfx_collect_ssb64;

    case MGAME_SM4SH: return vicfx_collect_sm4sh;
    // SSB64, Brawl, Smash 4, Ultimate: their agents' (docs/ui/victory_fx.md "The backend interface")
    default: return NULL;
    }
}

bool vicfx_index_path(s32 game, char *out, size_t n)
{
    if (game < 0 || game >= MGAME_COUNT) return false;
    char rel[96], d[1100];
    snprintf(rel, sizeof rel, "%s/victory_fx", kManifestGameKeys[game]);
    if (!sm_cache_path(d, sizeof d, rel)) return false;
    snprintf(out, n, "%s/index.tsv", d);
    return true;
}

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;

s32 vicfx_extract_game(s32 game, const char *only, FILE *log)
{
    char ip[1200], tmp[1300], dir[1200];
    VicFxCollect fn = vicfx_collector(game);
    if (!fn || !gamedata_is_open(game) || !vicfx_index_path(game, ip, sizeof ip)) return -1;
    snprintf(dir, sizeof dir, "%s", ip);
    char *sl = strrchr(dir, '/');
    if (sl) *sl = 0;
    if (!sm_cache_mkdirs(dir)) return -1;
    pthread_mutex_lock(&s_mu);
    static Manifest man;
    static SessionContent content;
    char mpath[1200], err[256];
    snprintf(mpath, sizeof mpath, "%s/fighters.toml", sm_data_dir());
    sm_lock(fsession_sm_game(game));
    bool loaded = !manifest_load(&man, mpath, err, sizeof err) && !session_content_load(&content, &man, 1u << game, err, sizeof err);
    sm_unlock(fsession_sm_game(game));
    if (!loaded) {
        if (log) fprintf(log, "victory fx: %s: no roster (%s)\n", kManifestGameKeys[game], err);
        pthread_mutex_unlock(&s_mu);
        return -1;
    }
    s32 ok = -1;
    snprintf(tmp, sizeof tmp, "%s.tmp", ip);
    FILE *f = fopen(tmp, "w");
    if (f) {
        ok = 0;
        fprintf(f, "%s %d %s\n", VICFX_INDEX_MAGIC, VICFX_INDEX_VERSION, kManifestGameKeys[game]);
        fprintf(f, "# fighter\tgkind\tmotion\tframe\tkind\tid\tname\tbone\tox\toy\toz\trx\try\trz\tscale\tfollow\tend\ta\tb\traw\n");
        if (only) {   // the other fighters' rows as they were
            FILE *old = fopen(ip, "r");
            char line[2048];
            size_t ol = strlen(only);
            while (old && fgets(line, sizeof line, old))
                if (line[0] != '#' && !(!strncmp(line, only, ol) && line[ol] == '\t')) fputs(line, f);
            if (old) fclose(old);
        }
        for (s32 i = 0; i < content.nroster; i++) {
            const SessionFighter *sf = &content.roster[i];
            if (sf->game != game || sf->fighter < 0 || !sf->avail) continue;
            const char *fid = man.f[sf->fighter].id;
            if (only && strcmp(only, fid)) continue;
            bool seen = false;
            for (s32 k = 0; k < i && !seen; k++) seen = content.roster[k].game == game && content.roster[k].fighter == sf->fighter;
            if (seen) continue;
            VicFxList l;
            memset(&l, 0, sizeof l);
            if (getenv("SM_VICFX_DUMP")) fprintf(stderr, "vicfx: %s %s\n", kManifestGameKeys[game], fid);
            sm_lock(fsession_sm_game(game));
            s32 found = fn(sf->kind, fid, &l, log);
            sm_unlock(fsession_sm_game(game));
            if (found < 0 && log) fprintf(log, "victory fx: %s %s: its data can't be read\n", kManifestGameKeys[game], fid);
            u32 shown = 0;
            for (u32 k = 0; k < l.n; k++) {
                char row[1024];
                vicfx_row_text(fid, sf->kind, &l.ev[k], row, sizeof row);
                fprintf(f, "%s\n", row);
                shown += l.ev[k].kind != VICFX_MARKER;
            }
            if (shown) ok++;
            vicfx_list_free(&l);
        }
        fclose(f);
        if (sm_cache_rename(tmp, ip)) ok = -1;
    }
    session_content_free(&content);
    pthread_mutex_unlock(&s_mu);
    return ok;
}

// --- reading -----------------------------------------------------------------------------------------------------------

void vicfx_table_init(VicFxTable *t) { memset(t, 0, sizeof *t); }

void vicfx_table_free(VicFxTable *t)
{
    free(t->set);
    free(t->ev);
    memset(t, 0, sizeof *t);
}

static VicFxSet *fx_set_for(VicFxTable *t, s32 game, const char *fighter, const char *motion)
{
    for (s32 i = t->n - 1; i >= 0; i--)
        if (t->set[i].game == game && !strcmp(t->set[i].fighter, fighter) && !strcmp(t->set[i].motion, motion)) return &t->set[i];
    if (t->n == t->cap) {
        s32 cap = t->cap ? t->cap * 2 : 256;
        VicFxSet *s = realloc(t->set, sizeof *s * (size_t)cap);
        if (!s) return NULL;
        t->set = s, t->cap = cap;
    }
    VicFxSet *s = &t->set[t->n++];
    memset(s, 0, sizeof *s);
    s->game = (u8)game;
    snprintf(s->fighter, sizeof s->fighter, "%s", fighter);
    snprintf(s->motion, sizeof s->motion, "%s", motion);
    s->first = t->nev;
    return s;
}

static bool fx_add(VicFxTable *t, VicFxSet *s, const VicFxEv *e)
{
    if (t->nev + s->n + 2 > t->evcap) {
        s32 cap = (t->evcap ? t->evcap * 2 : 1024) + s->n + 2;
        VicFxEv *ev = realloc(t->ev, sizeof *ev * (size_t)cap);
        if (!ev) return false;
        t->ev = ev, t->evcap = cap;
    }
    if (s->first + s->n != t->nev) {   // (the set's rows aren't together: move them to the end)
        memmove(&t->ev[t->nev], &t->ev[s->first], sizeof *t->ev * (size_t)s->n);
        s->first = t->nev;
        t->nev += s->n;
    }
    s32 k = s->n;   // by frame (a stable insert)
    while (k > 0 && t->ev[s->first + k - 1].frame > e->frame) k--;
    memmove(&t->ev[s->first + k + 1], &t->ev[s->first + k], sizeof *t->ev * (size_t)(s->n - k));
    t->ev[s->first + k] = *e;
    s->n++;
    t->nev++;
    return true;
}

int vicfx_table_parse(VicFxTable *t, s32 game, const char *text, size_t len)
{
    if (game < 0 || game > 31) return -1;
    char head[64];
    snprintf(head, sizeof head, "%s %d ", VICFX_INDEX_MAGIC, VICFX_INDEX_VERSION);
    if (len < strlen(head) || strncmp(text, head, strlen(head))) return -1;
    s32 w = 0;   // (this game's earlier sets dropped; their events stay unreferenced)
    for (s32 i = 0; i < t->n; i++)
        if (t->set[i].game != game) t->set[w++] = t->set[i];
    t->n = w;
    t->loaded |= 1u << game;
    s32 before = t->n;
    const char *p = text, *end = text + len;
    char line[1024], fighter[48];
    s32 gkind = -1;
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        size_t n = (size_t)((eol ? eol : end) - p);
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, p, n);
        line[n] = 0;
        p = eol ? eol + 1 : end;
        VicFxEv e;
        if (!vicfx_row_parse(line, fighter, sizeof fighter, &gkind, &e)) continue;
        VicFxSet *s = fx_set_for(t, game, fighter, e.motion);
        if (!s) break;
        s->kind = gkind;
        if (e.kind != VICFX_MARKER) fx_add(t, s, &e);
    }
    return t->n - before;
}

int vicfx_table_load(VicFxTable *t, s32 game, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = n > 0 ? malloc((size_t)n + 1) : NULL;
    size_t got = buf ? fread(buf, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!buf) return -1;
    buf[got] = 0;
    int r = vicfx_table_parse(t, game, buf, got);
    free(buf);
    return r < 0 ? -1 : 1;
}

const VicFxSet *vicfx_table_find(const VicFxTable *t, s32 game, const char *fighter, const char *motion)
{
    for (s32 i = 0; t && fighter && motion && i < t->n; i++)
        if (t->set[i].game == game && !strcmp(t->set[i].fighter, fighter) && !strcmp(t->set[i].motion, motion)) return &t->set[i];
    return NULL;
}

const VicFxSet *vicfx_table_find_kind(const VicFxTable *t, s32 game, s32 kind, const char *motion)
{
    for (s32 i = 0; t && motion && i < t->n; i++)
        if (t->set[i].game == game && t->set[i].kind == kind && !strcmp(t->set[i].motion, motion)) return &t->set[i];
    return NULL;
}
