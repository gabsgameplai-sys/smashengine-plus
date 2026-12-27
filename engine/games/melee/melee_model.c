// melee_model.c — see melee_model.h. Render-side: libm allowed, never linked into the sim.
#include "melee_model.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gen/melee_data.h"
#include "melee_anim.h"
#include "melee_dat.h"
#include "melee_fighters.h"
#include "melee_game.h"
#include "melee_hair.h"
#include "melee_script.h"
#include "melee_specials.h"
#include "melee_skel.h"
#include "melee_stage.h"
#include "sm_hit.h"
#include "sm_lock.h"
#include "sm_script.h"

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1e3 + (f64)ts.tv_nsec * 1e-6;
}

static void dat_free(MeleeDat *d)
{
    for (u32 i = 0; i < d->nroots; i++) free(d->root_names[i]);
    free(d->root_names);
    free(d->roots);
    memset(d, 0, sizeof *d);
}

static bool load_dat(DataArena *a, const char *file, MeleeDat *d)
{
    u32 size;
    u8 *buf = melee_read_file(file, &size);
    if (!buf) return false;
    bool ok = melee_dat_load(a, buf, size, d);
    free(buf);
    return ok;
}

static DataAddr root_suffix(const MeleeDat *d, const char *suffix, const char *not_containing)
{
    size_t ls = strlen(suffix);
    for (u32 i = 0; i < d->nroots; i++) {
        const char *nm = d->root_names[i];
        size_t n = strlen(nm);
        if (n >= ls && !strcmp(nm + n - ls, suffix) && (!not_containing || !strstr(nm, not_containing))) return d->roots[i];
    }
    return 0;
}

static bool in_arena(const DataArena *a, DataAddr v, u32 n) { return v >= a->base && v - a->base <= a->used && a->used - (v - a->base) >= n; }
static u32 R32(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_u32(data_ptr(a, v)) : 0; }
static u16 R16(const DataArena *a, DataAddr v) { return in_arena(a, v, 2) ? be_u16(data_ptr(a, v)) : 0; }
static u8 R8(const DataArena *a, DataAddr v) { return in_arena(a, v, 1) ? *data_ptr(a, v) : 0; }

// --- costumes -----------------------------------------------------------------------------------

// Each fighter kind's costume files, in costume order (ref: melee src/melee/ft/kinds/*:
// ft*_Init_CostumeStrings; "PlCaRe." takes the locale's extension, .usd on a US disc, lbfile.c:
// lbFileGetFullName). Mr. Game & Watch's four costumes share PlGwNr.dat (his colours are material
// changes, not imported).
static const char *const kCostumes[][6] = {
    { "Nr", "Ye", "Bk", "Bu", "Gr" },           // mario
    { "Nr", "Or", "La", "Gr" },                 // fox
    { "Nr", "Gy", "Re.usd", "Wh", "Gr", "Bu" }, // captain
    { "Nr", "Bk", "Re", "Bu", "Gr" },           // donkey
    { "Nr", "Ye", "Bu", "Re", "Gr", "Wh" },     // kirby
    { "Nr", "Re", "Bu", "Bk" },                 // koopa
    { "Nr", "Re", "Bu", "Bk", "Wh" },           // link
    { "Nr", "Re", "Bu", "Gr", "Wh" },           // seak
    { "Nr", "Ye", "Bu", "Gr" },                 // ness
    { "Nr", "Ye", "Wh", "Bu", "Gr" },           // peach
    { "Nr", "Gr", "Or", "Re" },                 // popo
    { "Nr", "Ye", "Aq", "Wh" },                 // nana
    { "Nr", "Re", "Bu", "Gr" },                 // pikachu
    { "Nr", "Pi", "Bk", "Gr", "La" },           // samus
    { "Nr", "Re", "Bu", "Ye", "Pi", "Aq" },     // yoshi
    { "Nr", "Re", "Bu", "Gr", "Ye" },           // purin
    { "Nr", "Re", "Bu", "Gr" },                 // mewtwo
    { "Nr", "Wh", "Aq", "Pi" },                 // luigi
    { "Nr", "Re", "Gr", "Bk", "Wh" },           // mars
    { "Nr", "Re", "Bu", "Gr", "Wh" },           // zelda
    { "Nr", "Re", "Bu", "Wh", "Bk" },           // clink
    { "Nr", "Re", "Bu", "Gr", "Bk" },           // drmario
    { "Nr", "Re", "Bu", "Gr" },                 // falco
    { "Nr", "Re", "Bu", "Gr" },                 // pichu
    { "Nr", "Nr", "Nr", "Nr" },                 // gamewatch
    { "Nr", "Re", "Bu", "Gr", "La" },           // ganon
    { "Nr", "Re", "Bu", "Gr", "Ye" },           // emblem
    { "Nr" }, { "Nr" }, { "Nr" }, { "Nr" }, { "Nr" }, { "Nr" },   // gkoopa boy girl sandbag masterhand crazyhand
};

s32 melee_costume_count(s32 kind)
{
    if (kind < 0 || kind >= SM_ARRAY_COUNT(kCostumes)) return 0;
    s32 n = 0;
    while (n < 6 && kCostumes[kind][n]) n++;
    return n;
}

// The two-letter code of Pl<Xx>.dat.
static void kind_code(s32 kind, char out[3])
{
    const char *f = kMeleeFighters[kind].file;
    out[0] = f[2], out[1] = f[3], out[2] = 0;
}

bool melee_action_name_ok(const DataArena *a, DataAddr name)
{
    if (!in_arena(a, name, 4)) return false;
    const char *s = (const char *)data_ptr(a, name);
    if (!strncmp(s, "Ply", 3)) return true;
    size_t avail = a->used - (name - a->base), n = 0;
    while (n < avail && n < 256 && s[n] >= 0x20 && s[n] < 0x7F) n++;
    return n < avail && !s[n] && n >= 9 && !strcmp(s + n - 9, "_figatree");
}

u32 melee_action_count(const DataArena *a, DataAddr tab)
{
    u32 na = 0;
    for (; na < 1024; na++) {
        DataAddr e = tab + na * 0x18, nm = R32(a, e);
        if (!in_arena(a, e, 0x18)) break;
        if (!nm || melee_action_name_ok(a, nm)) continue;
        // an empty name ends the table (vanilla's trailing entries), unless a named one follows
        // within a few (tolerance kept from the mod-pack loader; vanilla tables end at the first empty name)
        bool more = false;
        if (in_arena(a, nm, 1) && !*data_ptr(a, nm))
            for (u32 k = 1; k <= 8 && !more; k++) {
                DataAddr e2 = tab + (na + k) * 0x18, n2 = R32(a, e2);
                if (!in_arena(a, e2, 0x18)) break;
                more = n2 && in_arena(a, n2, 1) && *data_ptr(a, n2) && melee_action_name_ok(a, n2);
            }
        if (!more) break;
    }
    return na;
}

bool melee_costume_file(s32 kind, s32 costume, char *out, size_t n)
{
    if (costume < 0 || costume >= melee_costume_count(kind)) return false;
    char code[3];
    kind_code(kind, code);
    const char *suf = kCostumes[kind][costume];
    snprintf(out, n, strchr(suf, '.') ? "Pl%s%s" : "Pl%s%s.dat", code, suf);
    return true;
}

// Each kind's switchable-model defaults (its OnLoad's ftParts_80074A4C calls; the models it
// doesn't set stay -1, ftParts_800749CC). Costume-dependent ones follow the costume.
// ref: melee src/melee/ft/kinds/*/ *.c OnLoad (ftCo, ftFx, ...), ftPichu OnLoad, ftPeach OnLoad
static void model_defaults(s32 kind, s32 costume, s8 *d)
{
    for (int i = 0; i < MELEE_MODELS_MAX; i++) d[i] = -1;
    const char *nm = kind >= 0 && kind < SM_ARRAY_COUNT(kMeleeFighters) ? kMeleeFighters[kind].name : "";
#define SET(...) do { const s8 v_[] = { __VA_ARGS__ }; for (u32 i_ = 0; i_ < sizeof v_; i_++) d[i_] = v_[i_]; } while (0)
    if (!strcmp(nm, "gamewatch")) SET(0, -1, 0, 0, -1, -1, -1, -1, -1, -1, -1);
    else if (!strcmp(nm, "emblem")) SET(0, 0, -1);
    else if (!strcmp(nm, "ganon") || !strcmp(nm, "seak")) SET(0, -1);
    else if (!strcmp(nm, "link") || !strcmp(nm, "clink")) SET(0, 0, 0);
    else if (!strcmp(nm, "kirby") || !strcmp(nm, "mars") || !strcmp(nm, "nana") || !strcmp(nm, "popo") ||
             !strcmp(nm, "pikachu") || !strcmp(nm, "zelda"))
        SET(0, 0);
    else if (!strcmp(nm, "pichu")) {
        SET(0, -1, -1, -1);
        if (costume >= 1 && costume <= 3) d[costume] = 0;
    } else if (!strcmp(nm, "peach")) {
        if (costume == 1) SET(0, -1, 0, -1, 0, 0, -1);
        else SET(0, 0, 0, -1, 0, -1, 0);
    } else if (!strcmp(nm, "girl") || !strcmp(nm, "sandbag") || !strcmp(nm, "masterhand") || !strcmp(nm, "crazyhand")) {
        if (!strcmp(nm, "girl")) SET(0);
    } else {
        SET(0);
    }
#undef SET
}

// --- PlCo.dat: the parts tables the demo motions' node maps need --------------------------------

// The disc's PlCo.dat, loaded on first use and kept for the process (a few hundred KB). Under Melee's
// lock domain: fighter loads may run on importer threads.
typedef struct PlCo { DataArena a; DataAddr pdata; } PlCo;
static PlCo s_plco;
static bool s_plco_ok;

static const PlCo *plco(void)
{
    sm_lock(SM_GAME_MELEE);
    if (!s_plco_ok) {
        PlCo *p = &s_plco;
        data_arena_init(&p->a, 1u << 20);
        MeleeDat d;
        if (load_dat(&p->a, "PlCo.dat", &d)) {
            p->pdata = melee_dat_root(&d, "ftLoadCommonData");
            dat_free(&d);
        }
        if (p->pdata) s_plco_ok = true;
        else data_arena_free(&p->a);
    }
    sm_unlock(SM_GAME_MELEE);
    return s_plco_ok ? &s_plco : NULL;
}

// --- script events ------------------------------------------------------------------------------

static void ev_push(MeleePartTimeline *t, u32 *cap, MeleePartEvent e)
{
    if (t->n >= 1024) return;
    if (t->n == *cap) {
        *cap = *cap ? *cap * 2 : 8;
        t->ev = realloc(t->ev, sizeof *t->ev * *cap);
    }
    t->ev[t->n++] = e;
}

static f32 fbits(u32 u)
{
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

// Walk a translated script on the animation clock, collecting the model and texture commands
// (ref: ftaction.c: 1F ftAction_80071D40, 20 _80071D94, 21 _80071DCC, 28 _800726F4).
static void timeline_build(const Script *s, MeleePartTimeline *t)
{
    memset(t, 0, sizeof *t);
    if (!s) return;
    u32 cap = 0, pc = 0, sp = 0, lsp = 0, ret[8], loop_pc[8];
    s32 loop_n[8];
    f32 frame = 0.0F;
    for (int steps = 0; steps < 4096 && pc < s->nwords && frame < 2000.0F; steps++) {
        u32 w = s->words[pc], op = SM_SCRIPT_OP(w), n = SM_SCRIPT_NARGS(w);
        const u32 *a = &s->words[pc + 1];
        if (pc + 1 + n > s->nwords) break;
        u32 next = pc + 1 + n;
        switch (op) {
        case SOP_END: return;
        case SOP_WAIT_REL: frame += fbits(a[0]); break;
        case SOP_WAIT_ABS: if (fbits(a[0]) > frame) frame = fbits(a[0]); break;
        case SOP_WAIT_LOOP: return;
        case SOP_LOOP_BEGIN:
            if (lsp < 8) loop_pc[lsp] = next, loop_n[lsp] = (s32)a[0], lsp++;
            break;
        case SOP_LOOP_END:
            if (lsp) {
                s32 *c = &loop_n[lsp - 1];
                if (*c == 0 || --*c > 0) next = loop_pc[lsp - 1];   // 0: forever (bounded by the frame cap)
                else lsp--;
            }
            break;
        case SOP_CALL:
            if (sp < 8) ret[sp++] = next;
            next = a[0];
            break;
        case SOP_RETURN:
            if (!sp) return;
            next = ret[--sp];
            break;
        case SOP_GOTO: next = a[0]; break;
        case SOP_GAME:
            if (n >= 3 && a[0] == MELEE_SOP_VISIBILITY && a[1] == 2) {   // 25: the fighter hidden (ref: ftaction.c:ftAction_80071FA0)
                ev_push(t, &cap, (MeleePartEvent){ frame, MELEE_PEV_HIDE, (s8)(a[2] != 0), 0 });
            } else if (n >= 2 && a[0] == MELEE_SOP_COSMETIC) {
                u32 raw = a[1], c = raw >> 26;
                if (c == 0x1F) {   // set_dobj_flags: idx s7 (bits 25..19), value s19
                    s32 idx = (s32)(raw << 6) >> 25, val = (s32)(raw << 13) >> 13;
                    ev_push(t, &cap, (MeleePartEvent){ frame, MELEE_PEV_MODEL, (s8)idx, (s16)val });
                } else if (c == 0x20) {
                    ev_push(t, &cap, (MeleePartEvent){ frame, MELEE_PEV_REVERT, 0, 0 });
                } else if (c == 0x21) {
                    ev_push(t, &cap, (MeleePartEvent){ frame, MELEE_PEV_REMOVE, 0, 0 });
                } else if (c == 0x28) {   // set_tex_anim: b bit 25, idx s7 (24..18), idx2 s7 (17..11), frame s11
                    s32 idx = (s32)(raw << 7) >> 25, idx2 = (s32)(raw << 14) >> 25, f = (s32)(raw << 21) >> 21;
                    ev_push(t, &cap, (MeleePartEvent){ frame, MELEE_PEV_TEX, (s8)idx, (s16)f });
                    if (raw & (1u << 25)) ev_push(t, &cap, (MeleePartEvent){ frame, MELEE_PEV_TEX, (s8)idx2, (s16)f });
                }
            }
            break;
        default: break;
        }
        pc = next;
    }
}

// --- fighters -----------------------------------------------------------------------------------

void melee_fighter_model_free(MeleeFighterModel *m)
{
    melee_hair_desc_free(m->hair);
    melee_hair_desc_free(m->pose_hair);
    rm_free(&m->rm);
    hsd_model_close(&m->hsd);
    free(m->dobj_part);
    free(m->dobj_hidden);
    free(m->dobj_outline);
    free(m->out_dobj);
    free(m->var_dobj);
    free(m->joint_part);
    free(m->part_joint);
    for (s32 i = 0; i < m->nactions; i++) free(m->timeline[i].ev);
    free(m->timeline);
    for (int i = 0; i < MELEE_DEMO_COUNT; i++) free(m->demo_timeline[i].ev);
    for (s32 i = 0; m->act_clip && i < m->nactions; i++)
        if (m->act_clip[i]) {
            const Clip *c = m->act_clip[i];
            for (u16 k = 0; k < c->ntracks; k++) free((void *)c->tracks[k].seg);
            free((void *)c->tracks);
            free((void *)c->name);
            free((void *)c);
        }
    for (s32 i = 0; m->act_vis && i < m->nactions; i++) {
        for (u32 k = 0; k < m->act_nvis[i]; k++) free((void *)m->act_vis[i][k].seg);
        free(m->act_vis[i]);
    }
    free(m->act_vis);
    free(m->act_nvis);
    free(m->act_clip);
    free(m->act_bad);
    free(m->act_name);
    free(m->act_aj);
    for (int i = 0; i < MELEE_DEMO_COUNT; i++)
        if (m->demo[i]) {
            const Clip *c = m->demo[i];
            for (u16 k = 0; k < c->ntracks; k++) free((void *)c->tracks[k].seg);
            free((void *)c->tracks);
            free((void *)c->name);
            free((void *)c);
        }
    memset(m, 0, sizeof *m);
}

// FtPartsDesc lookups (ref: ftparts.c:ftParts_8007487C, dobjlist.h FtPartsVisLookup / TempS).
static void load_vis(MeleeFighterModel *m, const DataArena *a, DataAddr x8, s32 vis)
{
    u32 nmod = R32(a, x8);
    DataAddr vt = R32(a, x8 + 4);
    if (nmod > MELEE_MODELS_MAX) nmod = MELEE_MODELS_MAX;
    m->nmodels = nmod;
    u32 cap = 0, nvd = 0;
    for (int k = 0; k < 4; k++) {
        DataAddr look = vt ? R32(a, vt + 16u * (u32)vis + 4u * (u32)k) : 0;
        if (!look && vt) look = R32(a, vt + 4u * (u32)k);
        if (!look) continue;
        for (u32 i = 0; i < nmod; i++) {
            u32 nv = R32(a, look + 8 * i);
            DataAddr ts = R32(a, look + 8 * i + 4);
            if (nv > 8) nv = 8;
            if (k == 0) m->nvar[i] = (u8)nv;
            for (u32 j = 0; j < nv; j++) {
                u32 n = R32(a, ts + 8 * j);
                DataAddr idx = R32(a, ts + 8 * j + 4);
                if (n > 256) n = 256;
                if (k == 0) {
                    m->var_first[i][j] = (u16)nvd;
                    m->var_n[i][j] = (u16)n;
                }
                for (u32 q = 0; q < n; q++) {
                    u8 d = R8(a, idx + q);
                    if (d >= m->hsd.ndobj) continue;
                    if (k == 1 || k == 3) m->dobj_hidden[d] = 1;
                    if (k == 0) {
                        if (nvd == cap) {
                            cap = cap ? cap * 2 : 64;
                            m->var_dobj = realloc(m->var_dobj, sizeof *m->var_dobj * cap);
                        }
                        m->var_dobj[nvd++] = d;
                    }
                }
                if (k == 0) m->var_n[i][j] = (u16)(nvd - m->var_first[i][j]);
            }
        }
    }
}

// The optional-part bit of part j in a kind's Fighter_804D6540 row (ref: ftparts.c:ftParts_8007506C).
static u32 opt_part_bit(const DataArena *a, DataAddr opt, u32 j)
{
    s32 nopt = in_arena(a, opt, 8) ? Fighter_804D6540_t_x4(data_ptr(a, opt)) : 0;
    DataAddr e0 = nopt > 0 ? Fighter_804D6540_t_x0_v(data_ptr(a, opt)) : 0;
    for (s32 i = 0; i < nopt && i < 32; i++)
        if (R8(a, e0 + (u32)i * Fighter_804D6540_x0_t_SIZE) == j) return 1u << i;
    return 0;
}

// Joint <-> part: the model's joints in depth-first order take the part indices that aren't optional
// (ref: ftparts.c:ftParts_SetupParts, which skips an index for each optional part). `keep`: the optional parts (bits of
// Fighter_804D6540's list) the model has joints for (Kirby's parts hats: ftKb_SpecialN_800EF040 adds them).
static void load_joint_parts(MeleeFighterModel *m, s32 kind, u32 keep)
{
    u32 n = m->hsd.tree.n;
    const PlCo *co = kind >= 0 ? plco() : NULL;
    DataAddr opt = 0;
    if (co) {
        DataAddr opt_tab = R32(&co->a, co->pdata + 5 * 4);
        opt = opt_tab ? R32(&co->a, opt_tab + 4 * (u32)kind) : 0;
    }
    m->joint_part = malloc(sizeof *m->joint_part * (n ? n : 1));
    u32 p = 0;
    for (u32 j = 0; j < n; j++) {
        while (opt && p < 256 && (opt_part_bit(&co->a, opt, p) & ~keep)) p++;
        m->joint_part[j] = (u16)p++;
    }
    m->nparts = p;
    m->part_joint = malloc(sizeof *m->part_joint * (p ? p : 1));
    for (u32 q = 0; q < p; q++) m->part_joint[q] = -1;
    for (u32 j = 0; j < n; j++) m->part_joint[m->joint_part[j]] = (s16)j;
}

void melee_model_world_from_parts(const MeleeFighterModel *m, const RmMtx34 *sim, u32 nsim, RmMtx34 *world)
{
    for (u32 j = 0; j < m->hsd.tree.n; j++) {
        u32 p = m->joint_part ? m->joint_part[j] : j;
        world[j] = sim[p < nsim ? p : 0];
    }
}

// A fighter model from named files (melee_fighter_model_load gives the disc's files for (kind, costume)).
typedef struct MeleeFighterFiles {
    s32 kind;                      // the fighter's row in PlCo.dat's per-kind tables
    s32 like;                      // the kind (kMeleeFighters) whose per-kind rules apply: the switchable-model
                                   // defaults, the damage face, Mr. Game & Watch's outline. Stored as m->kind.
    s32 costume;                   // stored as m->costume
    s32 vis;                       // the costume's row in ftData's visibility and costume-TObj tables
    const char *pl_file, *ftdata_root;                     // "PlMr.dat", "ftDataMario"
    const char *costume_file, *joint_root, *matanim_root;  // "PlMrNr.dat"; NULL roots: the archive's *_joint / *_matanim_joint
    const char *demo_file, *demo_root;                     // "GmRstMMr.dat", "ftDemoResultMotionFileMario"; NULL: no demo motions
    const char *aj_file;                                   // "PlMrAJ.dat"; NULL: pl_file's name with "AJ" before ".dat"
    // Kirby's parts hats (ftKb_LoadHatParts): the hat file and root whose KirbyHatStruct stands in for ftData.x8 (the visibility
    // lookups and the costume TObjs: ftParts_8007487C((FtPartsDesc *)hat), ftAnim_80070200(&hat->desc.vis_table)) and whose
    // hat_dynamics[1] names the optional parts the costume's joint tree has. NULL: none.
    const char *hat_file, *hat_root;
} MeleeFighterFiles;
static bool load_files(MeleeFighterModel *m, const MeleeFighterFiles *f, char *err, size_t errlen);

// The demo motions: ftData.x14 entries cut out of GmRstM<Xx>.dat's demo root (ref: ftdata.c:
// ftData_80085B98, ftdemo.c:ftDemo_SetArchiveData, gm_1601.c:gm_80160438's file table).
static void load_demo(MeleeFighterModel *m, DataArena *a, DataAddr fd, const MeleeFighterFiles *f)
{
    s32 kind = f->kind;
    const char *file = f->demo_file, *root = f->demo_root;
    if (!file || !root) return;
    u32 size;
    u8 *buf = melee_read_file(file, &size);
    const PlCo *co = buf && size >= 0x20 ? plco() : NULL;
    if (!co) {
        free(buf);
        return;
    }
    MeleeDat d;
    DataArena tmp;
    data_arena_init(&tmp, size + 64);
    bool ok = melee_dat_load(&tmp, buf, size, &d);
    DataAddr r = ok ? melee_dat_root(&d, root) : 0;
    u32 roff = r ? r - d.data : 0;
    if (ok) dat_free(&d);
    data_arena_free(&tmp);
    if (!r) {
        free(buf);
        return;
    }
    const u8 *base = buf + 0x20 + roff;
    u32 avail = size - 0x20 - roff;
    DataAddr tab = R32(a, fd + 0x14);
    const DataArena *ca = &co->a;
    const u8 *pd = data_ptr(ca, co->pdata);
    // the kind's rows of PlCo's per-kind tables
    DataAddr parts = R32(ca, be_u32(pd + 4 * 4) + 4 * (u32)kind);
    DataAddr opt_tab = be_u32(pd + 5 * 4);
    DataAddr opt = opt_tab ? R32(ca, opt_tab + 4 * (u32)kind) : 0;
    if (!parts || !in_arena(ca, parts, 8)) {
        free(buf);
        return;
    }
    u32 parts_num = FighterPartsTable_parts_num(data_ptr(ca, parts));
    for (int i = 0; i < MELEE_DEMO_COUNT && tab; i++) {
        DataAddr e = tab + (u32)i * 0x18;
        u32 off = R32(a, e + 4), sz = R32(a, e + 8), flags = R32(a, e + 0x10);
        if (!R32(a, e) || !sz || off + sz > avail) continue;
        u16 map[SM_MAX_BONES];
        u32 nmap = melee_anim_node_map(ca, opt, parts_num, flags, map, SM_MAX_BONES);
        m->demo[i] = melee_clip_load_mapped(a, base, off, sz, map, nmap, NULL);
    }
    free(buf);
}

// Mr. Game & Watch's outline shell (his body's, his articles'): drawn without updating Z, its colour lerped to the outline
// colour by that colour's alpha (ref: ftMaterial_800BF6BC; itmaterial.c's xDCF.b4 path for an article)
static void gw_outline_draw(RmDraw *d, const u8 outline[4])
{
    d->flags &= ~(u32)RM_ZWRITE;
    if (d->nstages == 0 || d->nstages >= RM_STAGES) return;
    u32 prev = d->nstages - 1u;
    RmStage *s = &d->stage[d->nstages++];
    memset(s, 0, sizeof *s);
    s->map = -1;
    s->cin[0] = (u8)(RM_IN_STAGEC + prev), s->cin[1] = RM_IN_KC, s->cin[2] = RM_IN_KA, s->cin[3] = RM_IN_ZERO;
    s->ain[0] = s->ain[1] = s->ain[2] = RM_IN_ZERO, s->ain[3] = (u8)(RM_IN_STAGEA + prev);
    s->cclamp = s->aclamp = 1;
    memcpy(s->k, outline, 4);
}

bool melee_fighter_model_load(MeleeFighterModel *m, s32 kind, s32 costume, char *err, size_t errlen)
{
    if (kind < 0 || kind >= SM_ARRAY_COUNT(kMeleeFighters)) {
        memset(m, 0, sizeof *m);
        snprintf(err, errlen, "bad fighter kind %d", (int)kind);
        return false;
    }
    if (costume < 0 || costume >= melee_costume_count(kind)) costume = 0;
    const char *nm = kMeleeFighters[kind].name;
    char code[3], file[32], demo_file[32], demo_root[64];
    kind_code(kind, code);
    melee_costume_file(kind, costume, file, sizeof file);
    snprintf(demo_file, sizeof demo_file, "GmRstM%s.dat", !strcmp(nm, "popo") || !strcmp(nm, "nana") ? "Pn" : code);
    snprintf(demo_root, sizeof demo_root, "ftDemoResultMotionFile%s", kMeleeFighters[kind].root + 6);
    MeleeFighterFiles f = { kind, kind, costume, costume, kMeleeFighters[kind].file, kMeleeFighters[kind].root,
                            file, NULL, NULL, demo_file, demo_root, NULL, NULL, NULL };
    return load_files(m, &f, err, errlen);
}

// Kirby's parts hats' costume files (ftKb_Init_803CB3E8, by his costume: Nr Ye Bu Re Gr Wh; Mr. Game & Watch's has one)
bool melee_kb_copy_model_load(MeleeFighterModel *m, s32 hat, s32 costume, char *err, size_t errlen)
{
    static const struct { s32 kind; const char *code, *hat_file, *hat_root; } kParts[] = {
        { MELEE_FT_DONKEY, "Dk", "PlKbCpDk.dat", "ftDataKirbyCopyDonkey" }, { MELEE_FT_PURIN, "Pr", "PlKbCpPr.dat", "ftDataKirbyCopyPurin" },
        { MELEE_FT_MEWTWO, "Mt", "PlKbCpMt.dat", "ftDataKirbyCopyMewtwo" }, { MELEE_FT_FALCO, "Fc", "PlKbCpFc.dat", "ftDataKirbyCopyFalco" },
        { MELEE_FT_GAMEWATCH, "Gw", "PlKbCpGw.dat", "ftDataKirbyCopyGamewatch" },
    };
    static const char *const kCos[6] = { "Nr", "Ye", "Bu", "Re", "Gr", "Wh" };
    memset(m, 0, sizeof *m);
    for (u32 i = 0; i < SM_ARRAY_COUNT(kParts); i++) {
        if (kParts[i].kind != hat) continue;
        s32 c = costume >= 0 && costume < 6 && hat != MELEE_FT_GAMEWATCH ? costume : 0;
        char file[32], joint[64], matanim[64];
        snprintf(file, sizeof file, "PlKb%sCp%s.dat", kCos[c], kParts[i].code);
        snprintf(joint, sizeof joint, "PlyKirby%s%s_Share_joint", kParts[i].code, c ? kCos[c] : "");
        snprintf(matanim, sizeof matanim, "PlyKirby%s%s_Share_matanim_joint", kParts[i].code, c ? kCos[c] : "");
        MeleeFighterFiles f = { MELEE_FT_KIRBY, MELEE_FT_KIRBY, costume, c, kMeleeFighters[MELEE_FT_KIRBY].file,
                                kMeleeFighters[MELEE_FT_KIRBY].root, file, joint, matanim, NULL, NULL, NULL, kParts[i].hat_file,
                                kParts[i].hat_root };
        return load_files(m, &f, err, errlen);
    }
    snprintf(err, errlen, "hat %d is no parts hat", (int)hat);
    return false;
}

static bool load_files(MeleeFighterModel *m, const MeleeFighterFiles *f, char *err, size_t errlen)
{
    memset(m, 0, sizeof *m);
    f64 t0 = now_ms();
    s32 like = f->like >= 0 && f->like < SM_ARRAY_COUNT(kMeleeFighters) ? f->like : -1;
    s32 costume = f->costume, vis = f->vis >= 0 ? f->vis : 0;
    m->kind = like;
    m->costume = costume;
    rm_init(&m->rm);
    DataArena *a = calloc(1, sizeof *a);
    data_arena_init(a, 24u << 20);
    MeleeDat pl, cd;
    memset(&cd, 0, sizeof cd);
    if (!load_dat(a, f->pl_file, &pl)) {
        snprintf(err, errlen, "%s unreadable (is the disc open?)", f->pl_file);
        data_arena_free(a);
        free(a);
        return false;
    }
    DataAddr fd = melee_dat_root(&pl, f->ftdata_root);
    dat_free(&pl);
    const char *file = f->costume_file;
    if (!fd || !load_dat(a, file, &cd)) {
        snprintf(err, errlen, "%s: %s", fd ? file : f->pl_file, fd ? "unreadable" : "no ftData root");
        data_arena_free(a);
        free(a);
        return false;
    }
    // The costume's joint tree and material animation: the archive's *_joint / *_matanim_joint (a vanilla costume file has one of each).
    DataAddr joint = f->joint_root ? melee_dat_root(&cd, f->joint_root) : 0;
    DataAddr matanim = f->matanim_root ? melee_dat_root(&cd, f->matanim_root) : 0;
    if (!joint) joint = root_suffix(&cd, "_joint", "matanim");
    if (!matanim) matanim = root_suffix(&cd, "_matanim_joint", NULL);
    dat_free(&cd);
    if (!joint || !hsd_model_open(&m->hsd, a, joint, matanim)) {
        snprintf(err, errlen, "%s: no joint tree", file);
        data_arena_free(a);
        free(a);
        return false;
    }
    HsdModel *h = &m->hsd;
    m->skel.njoints = (u16)h->tree.n;
    m->skel.parent = h->tree.parent;
    m->skel.rest_translate = h->tree.t;
    m->skel.rest_rotate = h->tree.r;
    m->skel.rest_scale = h->tree.s;
    m->skel.flags = h->tree.flags;
    m->model_scale = ftCo_DatAttrs_model_scaling(data_ptr(a, ftData_x0_v(data_ptr(a, fd))));
    DataAddr hat = 0;
    if (f->hat_file) {
        MeleeDat hd;
        if (load_dat(a, f->hat_file, &hd)) {
            hat = melee_dat_root(&hd, f->hat_root);
            dat_free(&hd);
        }
        if (!hat) {
            snprintf(err, errlen, "%s: no %s", f->hat_file, f->hat_root);
            hsd_model_close(&m->hsd);
            data_arena_free(a);
            free(a);
            return false;
        }
    }
    load_joint_parts(m, f->kind, hat ? R32(a, hat + 0x10) : 0);
    {   // the wide rule's neck (as the sim's MeleeChar.neck): the parts table's FtPart_NeckN, as this model's joint, else the skeleton's shape
        s32 neckn = -1;
        const PlCo *co = f->kind >= 0 ? plco() : NULL;
        const DataAddr tab = co ? R32(&co->a, co->pdata + 4 * 4) : 0, pt = tab ? R32(&co->a, tab + 4 * (u32)f->kind) : 0;
        if (pt) {
            const DataAddr pj = R32(&co->a, pt + 4) + 34;   // FighterPartsTable.part_to_joint[FtPart_NeckN]: a part
            const u32 j = pj > 34 && in_arena(&co->a, pj, 1) ? *(const u8 *)data_ptr(&co->a, pj) : 0xFF;
            if (j != 0xFF && j < m->nparts) neckn = m->part_joint[j];
        }
        MeleeSkelInfo si = { 0 };
        si.skel = &m->skel;
        m->neck = (s16)mskel_find_neck(&si, neckn);
    }

    m->dobj_part = malloc(sizeof *m->dobj_part * (h->ndobj ? h->ndobj : 1));
    m->dobj_hidden = calloc(h->ndobj ? h->ndobj : 1, 1);
    m->dobj_outline = calloc(h->ndobj ? h->ndobj : 1, 1);
    // Mr. Game & Watch (ref: ftgamewatch.c:ftGw_Init_OnLoad): every material's diffuse is his
    // costume's colour (ftGameWatchAttributes.x4, ftData.ext_attr), and items[10] is a visibility
    // lookup of an outline shell (FtPartsVis.xC[4]) that ftDrawCommon_80080E18 draws in the camera's
    // first fighter pass without updating Z, its colour lerped to the outline colour by its alpha
    // (ftMaterial_800BF6BC), before the body, which then covers all but the rim.
    // Kirby with Mr. Game & Watch's hat (ref: ftkirby.c:ftKb_SpecialN_800F14B4) has the same shell: the hat's hat_dynamics[3] is
    // the outline lookup (x5AC.xC[4]), and hat_dynamics[4] + 4 the diffuse those DObjs get (ftKb_SpecialN_800F1420), + 8 the
    // outline colour (x610_color_rgba[1]). Without it the shell, drawn as a plain mesh, covered him in white.
    u8 outline[4] = { 0, 0, 0, 0 };
    bool gw = like >= 0 && !strcmp(kMeleeFighters[like].name, "gamewatch");
    bool kb_gw = hat && f->hat_root && !strcmp(f->hat_root, "ftDataKirbyCopyGamewatch");
    if (gw || kb_gw) {
        DataAddr look = 0, pd = 0;
        if (gw) {
            DataAddr ext = R32(a, fd + 0x4);
            if (ext && in_arena(a, ext, 0x18)) {
                memcpy(h->dif, data_ptr(a, ext + 4 + 4u * (u32)((costume < 4 ? costume : vis) & 3)), 4);
                h->dif_override = true;
                memcpy(outline, data_ptr(a, ext + 0x14), 4);
            }
            DataAddr items = R32(a, fd + 0x48);
            look = items ? R32(a, items + 4 * 10) : 0;
            pd = R32(a, fd + 0x8);
        } else {
            DataAddr blk = R32(a, hat + 0xC + 4 * 4);
            if (blk && in_arena(a, blk, 0xC)) {
                memcpy(h->dif, data_ptr(a, blk + 4), 4);
                h->dif_override = true;
                h->dif_only = m->dobj_outline;   // (filled below, before any material is read)
                memcpy(outline, data_ptr(a, blk + 8), 4);
            }
            look = R32(a, hat + 0xC + 4 * 3);
            pd = hat;   // (ftParts_8007487C((FtPartsDesc *)hat))
        }
        u32 nmod = pd ? R32(a, pd) : 0;
        u32 nout = 0, cap = 0;
        for (u32 i = 0; look && i < nmod && i < MELEE_MODELS_MAX; i++) {
            u32 nv = R32(a, look + 8 * i);
            DataAddr ts = R32(a, look + 8 * i + 4);
            m->out_nvar[i] = (u8)(nv < 8 ? nv : 8);
            for (u32 j = 0; j < nv && j < 8; j++) {
                u32 n = R32(a, ts + 8 * j);
                DataAddr idx = R32(a, ts + 8 * j + 4);
                m->out_first[i][j] = (u16)nout;
                for (u32 q = 0; q < n && q < 256; q++) {
                    u8 d = R8(a, idx + q);
                    if (d >= h->ndobj) continue;
                    m->dobj_outline[d] = 1;
                    if (nout == cap) {
                        cap = cap ? cap * 2 : 64;
                        m->out_dobj = realloc(m->out_dobj, sizeof *m->out_dobj * cap);
                    }
                    m->out_dobj[nout++] = d;
                }
                m->out_n[i][j] = (u16)(nout - m->out_first[i][j]);
            }
        }
    }
    for (u32 i = 0; i < h->ndobj; i++) {
        m->dobj_part[i] = hsd_model_dobj(h, i, &m->rm, 0.0F, NULL);
        if (!m->dobj_outline[i] || m->dobj_part[i] < 0) continue;
        const RmPart *p = &m->rm.p[m->dobj_part[i]];
        for (u32 k = p->first_draw; k < p->first_draw + p->ndraws; k++) gw_outline_draw(&m->rm.d[k], outline);
    }
    DataAddr x8 = hat ? hat : R32(a, fd + 0x8);
    if (x8) load_vis(m, a, x8, vis);
    model_defaults(like, vis, m->model_default);
    {
        // ftData_OnKnockbackEnter per kind: Fighter_OnKnockbackEnter(gobj, 1), Mewtwo 2, none for these
        const char *nm = like >= 0 ? kMeleeFighters[like].name : "";
        m->dmg_tobj = !strcmp(nm, "mewtwo") ? 2 : 1;
        static const char *const kNone[] = { "captain", "samus", "gamewatch", "masterhand", "crazyhand", "boy", "girl" };
        for (int q = 0; q < SM_ARRAY_COUNT(kNone); q++)
            if (!strcmp(nm, kNone[q])) m->dmg_tobj = -1;
    }

    // Actions and their cosmetic events (the action table as the sim reads it, melee_game.c; the
    // table ends at the first entry not naming an animation).
    DataAddr tab = R32(a, fd + 0xC);
    s32 na = (s32)melee_action_count(a, tab);
    m->nactions = na;
    m->hair = melee_hair_desc_load(a, fd, na);   // the chains the sim leaves to the render (melee_hair.h)
    // ... and every chain, for the demo poses: Bowser's only for now. Every fighter's chains settle as plausibly (Fox's tail, Marth's
    // cape), but the select screen's hand-curated crops (data/css/portrait_bake.toml zoom / offset) were set on the old silhouettes:
    // Marth's missed his head once his cape hung (research/ui/portrait_css_todo.md). Another fighter joins with its crop checked.
    static const char *const kSettle[] = { "koopa" };
    for (u32 q = 0; like >= 0 && q < SM_ARRAY_COUNT(kSettle); q++)
        if (!strcmp(kMeleeFighters[like].name, kSettle[q])) m->pose_hair = melee_hair_desc_load_pose(a, fd);
    m->timeline = calloc((size_t)na + 1, sizeof *m->timeline);
    m->act_name = calloc((size_t)na + 1, sizeof *m->act_name);
    m->act_aj = calloc((size_t)na + 1, sizeof *m->act_aj);
    m->act_clip = calloc((size_t)na + 1, sizeof *m->act_clip);
    m->act_bad = calloc((size_t)na + 1, 1);
    m->act_vis = calloc((size_t)na + 1, sizeof *m->act_vis);
    m->act_nvis = calloc((size_t)na + 1, sizeof *m->act_nvis);
    m->plco_kind = f->kind;
    if (f->aj_file) snprintf(m->aj_file, sizeof m->aj_file, "%s", f->aj_file);
    else {
        size_t pl = strlen(f->pl_file);
        snprintf(m->aj_file, sizeof m->aj_file, "%.*sAJ.dat", (int)(pl > 4 ? pl - 4 : pl), f->pl_file);
    }
    for (s32 i = 0; i < na; i++) {   // the animations' names and places (melee_action_clip decodes them)
        DataAddr e = tab + (u32)i * 0x18, nm = R32(a, e);
        u32 sz = R32(a, e + 8);
        if (!nm || !sz || !melee_action_name_ok(a, nm)) continue;
        const char *s = (const char *)data_ptr(a, nm), *b = strstr(s, "_ACTION_");
        b = b ? b + 8 : s;
        const char *t = strstr(b, "_figatree");
        size_t n = t ? (size_t)(t - b) : strlen(b);
        if (!n) continue;
        snprintf(m->act_name[i], sizeof m->act_name[i], "%.*s", (int)(n < 47 ? n : 47), b);
        m->act_aj[i][0] = R32(a, e + 4), m->act_aj[i][1] = sz, m->act_aj[i][2] = R32(a, e + 0x10);
    }
    for (s32 i = 0; i < na; i++) {
        DataAddr e = tab + (u32)i * 0x18, sc = R32(a, e + 0xC);
        if (!sc) continue;
        const Script *s = melee_script_translate(a, sc, "", NULL);
        timeline_build(s, &m->timeline[i]);
        if (s) melee_script_free(s);
    }
    // the demo motions' scripts (ftData.x14 rows' +0xC: the eyes and models their poses set)
    DataAddr dtab = R32(a, fd + 0x14);
    for (int i = 0; dtab && i < MELEE_DEMO_COUNT; i++) {
        DataAddr sc = R32(a, dtab + (u32)i * 0x18 + 0xC);
        if (!sc || !R32(a, dtab + (u32)i * 0x18)) continue;
        const Script *s = melee_script_translate(a, sc, "", NULL);
        timeline_build(s, &m->demo_timeline[i]);
        if (s) melee_script_free(s);
    }

    // Costume TObjs (ref: ftanim.c:ftAnim_80070200) and a variant part per frame the scripts use.
    DataAddr ct = x8 ? R32(a, x8 + 0xC) : 0;
    u32 nct = x8 ? R32(a, x8 + 0x8) : 0;
    DataAddr list = ct ? R32(a, ct + 4u * (u32)vis) : 0;
    if (!list && ct) list = R32(a, ct);
    if (nct > MELEE_COSTUME_TOBJS) nct = MELEE_COSTUME_TOBJS;
    m->ntexobj = list ? nct : 0;
    f32 *tf = malloc(sizeof *tf * (h->ntobj ? h->ntobj : 1));
    for (u32 c = 0; c < m->ntexobj; c++) {
        u32 tobj = R16(a, list + 2 * c);
        m->tex_dobj[c] = -1;
        for (u32 i = 0; i < h->ndobj; i++) {
            u32 t1 = i + 1 < h->ndobj ? h->dtobj0[i + 1] : h->ntobj;
            if (tobj >= h->dtobj0[i] && tobj < t1) m->tex_dobj[c] = (s32)i;
        }
        for (int k = 0; k < MELEE_TEX_FRAMES; k++) m->tex_frame[c][k] = -1, m->tex_part[c][k] = -1;
        if (m->tex_dobj[c] < 0) continue;
        s32 nf = 0;
        if ((s32)c == 0 || (s32)c == m->dmg_tobj) m->tex_frame[c][nf++] = 3;   // the damage face (below)
        for (s32 i = 0; i < na + MELEE_DEMO_COUNT; i++)
            for (u16 k = 0; k < (i < na ? m->timeline[i].n : m->demo_timeline[i - na].n); k++) {
                const MeleePartEvent *ev = i < na ? &m->timeline[i].ev[k] : &m->demo_timeline[i - na].ev[k];
                if (ev->kind != MELEE_PEV_TEX || ev->a != (s8)c || ev->b == 0) continue;
                bool seen = false;
                for (s32 q = 0; q < nf; q++) seen |= m->tex_frame[c][q] == ev->b;
                if (!seen && nf < MELEE_TEX_FRAMES) m->tex_frame[c][nf++] = ev->b;
            }
        for (s32 q = 0; q < nf; q++) {
            for (u32 i = 0; i < h->ntobj; i++) tf[i] = -1.0F;
            tf[tobj] = (f32)m->tex_frame[c][q];
            m->tex_part[c][q] = hsd_model_dobj(h, (u32)m->tex_dobj[c], &m->rm, 0.0F, tf);
        }
    }
    free(tf);
    // Fighters take the stage's fog (it stays set through the fighters' GX links, ground.c:Ground_801C1E2C)
    for (u32 k = 0; k < m->rm.nd; k++) m->rm.d[k].flags |= RM_FOG;

    load_demo(m, a, fd, f);

    // Rest bounds of what the default state draws (framing the menus' cameras).
    {
        Mat43 *pal = malloc(sizeof *pal * (h->skin.nslots ? h->skin.nslots : 1));
        hsd_model_palette(h, h->tree.world, pal);
        MeleePartState ps;
        melee_parts_default(m, &ps);
        u32 *parts = malloc(sizeof *parts * (h->ndobj + 1));
        u32 np = melee_model_parts(m, &ps, parts);
        m->rest_min = (Vec3){ 1e30F, 1e30F, 1e30F };
        m->rest_max = (Vec3){ -1e30F, -1e30F, -1e30F };
        for (u32 i = 0; i < np; i++) {
            const RmPart *p = &m->rm.p[parts[i]];
            for (u32 d = p->first_draw; d < p->first_draw + p->ndraws; d++)
                for (u32 v = m->rm.d[d].first; v < m->rm.d[d].first + m->rm.d[d].count; v++) {
                    const RmVertex *x = &m->rm.v[v];
                    if (x->bone >= h->skin.nslots) continue;
                    Vec3 q = mat43_apply(&pal[x->bone], (Vec3){ x->pos[0], x->pos[1], x->pos[2] });
                    f32 *mn = &m->rest_min.x, *mx = &m->rest_max.x, qq[3] = { q.x, q.y, q.z };
                    for (int c = 0; c < 3; c++) {
                        if (qq[c] < mn[c]) mn[c] = qq[c];
                        if (qq[c] > mx[c]) mx[c] = qq[c];
                    }
                }
        }
        if (m->rest_min.x > m->rest_max.x) m->rest_min = m->rest_max = (Vec3){ 0, 0, 0 };
        free(parts);
        free(pal);
    }

    // The arena is only needed while importing: the model keeps its own copies.
    h->a = NULL;
    data_arena_free(a);
    free(a);
    m->load_ms = (f32)(now_ms() - t0);
    return true;
}

_Static_assert(MELEE_MODELS_MAX == MELEE_FT_MODELS, "the sim's model selection (MeleeExt.model_idx) covers every model");

void melee_parts_default(const MeleeFighterModel *m, MeleePartState *st)
{
    memset(st, 0, sizeof *st);
    for (int i = 0; i < MELEE_MODELS_MAX; i++) st->model[i] = m->model_default[i];
}

void melee_parts_at(const MeleeFighterModel *m, s32 action, f32 frame, MeleePartState *st)
{
    melee_parts_at_over(m, action, frame, NULL, st);
}

static void timeline_apply(const MeleePartTimeline *t, const s8 *def, f32 frame, MeleePartState *st);

void melee_parts_at_over(const MeleeFighterModel *m, s32 action, f32 frame, const s8 *over, MeleePartState *st)
{
    s8 def[MELEE_MODELS_MAX];
    for (int i = 0; i < MELEE_MODELS_MAX; i++) def[i] = over && over[i] >= -1 ? over[i] : m->model_default[i];
    // ref: ftparts.c:ftParts_80074A8C (idx = prev at a motion change; command 20 reverts to it)
    memset(st, 0, sizeof *st);
    for (int i = 0; i < MELEE_MODELS_MAX; i++) st->model[i] = def[i];
    if (action < 0 || action >= m->nactions) return;
    timeline_apply(&m->timeline[action], def, frame, st);
}

void melee_parts_demo_at(const MeleeFighterModel *m, s32 demo, f32 frame, MeleePartState *st)
{
    memset(st, 0, sizeof *st);
    for (int i = 0; i < MELEE_MODELS_MAX; i++) st->model[i] = m->model_default[i];
    if (demo < 0 || demo >= MELEE_DEMO_COUNT) return;
    timeline_apply(&m->demo_timeline[demo], m->model_default, frame, st);
}

static void timeline_apply(const MeleePartTimeline *t, const s8 *def, f32 frame, MeleePartState *st)
{
    for (u16 i = 0; i < t->n; i++) {
        const MeleePartEvent *e = &t->ev[i];
        if (e->frame > frame + 1e-3F) break;
        switch (e->kind) {
        case MELEE_PEV_MODEL:
            if (e->a >= 0 && e->a < MELEE_MODELS_MAX) st->model[(int)e->a] = (s8)e->b;
            break;
        case MELEE_PEV_REVERT: for (int k = 0; k < MELEE_MODELS_MAX; k++) st->model[k] = def[k]; break;
        case MELEE_PEV_REMOVE: for (int k = 0; k < MELEE_MODELS_MAX; k++) st->model[k] = -1; break;
        case MELEE_PEV_TEX:
            if (e->a >= 0 && e->a < MELEE_COSTUME_TOBJS) st->tex[(int)e->a] = e->b;
            break;
        case MELEE_PEV_HIDE: st->hidden = (u8)e->a; break;
        default: break;
        }
    }
}

void melee_vis_reset(const MeleeFighterModel *m, u8 *hidden)
{
    for (u32 j = 0; j < m->hsd.tree.n; j++) hidden[j] = (m->hsd.tree.flags[j] & (1u << 4)) != 0;   // JOBJ_HIDDEN
}

void melee_vis_apply(const MeleeFighterModel *m, s32 action, f32 frame, u8 *hidden)
{
    if (!m->act_vis || action < 0 || action >= m->nactions) return;
    u32 n = m->hsd.tree.n;
    for (u32 i = 0; i < m->act_nvis[action]; i++) {
        const AnimTrack *tr = &m->act_vis[action][i];
        if (tr->joint >= n) continue;
        u8 h = anim_track_eval(tr, frame) <= 0.5F;
        u32 end = tr->joint + 1;
        if (tr->channel == MELEE_CH_VIS_BRANCH)
            while (end < n && m->hsd.tree.parent[end] >= (s16)tr->joint) end++;   // the subtree: depth-first order
        for (u32 j = tr->joint; j < end; j++) hidden[j] = h;
    }
}

u32 melee_model_parts(const MeleeFighterModel *m, const MeleePartState *st, u32 *parts)
{
    const HsdModel *h = &m->hsd;
    u8 show[512];
    u32 nd = h->ndobj < 512 ? h->ndobj : 512;
    for (u32 i = 0; i < nd; i++) show[i] = !m->dobj_hidden[i];
    u8 vis_off[512];
    for (u32 i = 0; i < nd; i++) vis_off[i] = st->jhidden && m->hsd.djoint[i] >= 0 && (u32)m->hsd.djoint[i] < m->hsd.tree.n && st->jhidden[m->hsd.djoint[i]];
    for (u32 i = 0; i < m->nmodels; i++)
        for (u32 j = 0; j < m->nvar[i]; j++)
            for (u32 k = 0; k < m->var_n[i][j]; k++) show[m->var_dobj[m->var_first[i][j] + k]] = 0;
    for (u32 i = 0; i < m->nmodels; i++) {
        s32 j = st->model[i];
        if (j < 0 || j >= m->nvar[i]) continue;
        for (u32 k = 0; k < m->var_n[i][j]; k++) show[m->var_dobj[m->var_first[i][j] + k]] = 1;
    }
    u32 n = 0;
    // Mr. Game & Watch's outline shell first (ftDrawCommon_80080E18's first pass: set 4 shown, each
    // model's selected variant as for the body); the normal draw hides it (ftDrawCommon_800805C8)
    for (u32 i = 0; i < m->nmodels && m->out_dobj; i++) {
        s32 j = st->model[i];
        if (j < 0 || j >= m->out_nvar[i]) continue;
        for (u32 k = 0; k < m->out_n[i][j]; k++) {
            s32 p = m->dobj_part[m->out_dobj[m->out_first[i][j] + k]];
            if (p >= 0) parts[n++] = (u32)p;
        }
    }
    for (u32 i = 0; i < nd; i++) {
        if (!show[i] || vis_off[i] || m->dobj_outline[i]) continue;
        s32 p = m->dobj_part[i];
        for (u32 c = 0; c < m->ntexobj; c++) {
            if (m->tex_dobj[c] != (s32)i || st->tex[c] == 0) continue;
            for (int q = 0; q < MELEE_TEX_FRAMES; q++)
                if (m->tex_frame[c][q] == st->tex[c] && m->tex_part[c][q] >= 0) p = m->tex_part[c][q];
        }
        if (p >= 0) parts[n++] = (u32)p;
    }
    return n;
}

void melee_model_palette(const MeleeFighterModel *m, const RmMtx34 *world, Mat43 *pal) { hsd_model_palette(&m->hsd, world, pal); }

f32 melee_demo_length(const MeleeFighterModel *m, s32 demo)
{
    return demo >= 0 && demo < MELEE_DEMO_COUNT && m->demo[demo] ? m->demo[demo]->length : 0.0F;
}

static f32 s_wide_k = 1.0F;
void melee_model_set_wide(f32 k) { s_wide_k = k; }
// (this thread's poses unstretched whatever the menus' rule: the decal tee's build, suitdraw.c, fits its picture on the unstretched model)
static _Thread_local bool s_wide_off;
void melee_model_wide_off_this_thread(bool off) { s_wide_off = off; }
#define WIDE_K (s_wide_off ? 1.0F : s_wide_k)

bool melee_demo_pose(const MeleeFighterModel *m, s32 demo, f32 time, Vec3 pos, f32 rot_y, f32 scale, RmMtx34 *world)
{
    return melee_clip_pose(m, demo >= 0 && demo < MELEE_DEMO_COUNT ? m->demo[demo] : NULL, time, pos, rot_y, scale, world);
}

// Whether the sub-archive at action i's place in the AJ file's bytes names its animation (an entry that indexes another
// file, the results' and intros', doesn't): "<name>_figatree" after a '_' (vanilla's "Ply<Name>5K_Share_ACTION_"), or a
// string's start.
static bool action_named(const MeleeFighterModel *m, s32 i, const u8 *aj, u32 size)
{
    u32 off = m->act_aj[i][0], sz = m->act_aj[i][1];
    if (off + sz > size || off + sz <= off) return false;
    const char *want = m->act_name[i];
    size_t lw = strlen(want);
    for (u32 k = off; k + lw + 9 <= off + sz; k++)
        if (!memcmp(aj + k, want, lw) && !memcmp(aj + k + lw, "_figatree", 9) && (k == off || aj[k - 1] == '_' || !aj[k - 1])) return true;
    return false;
}

void melee_actions_check(MeleeFighterModel *m)
{
    if (m->acts_checked || !m->act_name) return;
    u32 size = 0;
    u8 *aj = melee_read_file(m->aj_file, &size);
    if (!aj) return;   // (not checked: asked again)
    for (s32 i = 0; i < m->nactions; i++)
        if (m->act_name[i][0] && !m->act_clip[i] && !action_named(m, i, aj, size)) m->act_bad[i] = 1;
    free(aj);
    m->acts_checked = true;
}

const Clip *melee_action_clip(MeleeFighterModel *m, s32 action)
{
    if (action < 0 || action >= m->nactions || !m->act_name || !m->act_name[action][0] || m->act_bad[action]) return NULL;
    if (m->act_clip[action]) return m->act_clip[action];
    u32 size = 0;
    u8 *aj = melee_read_file(m->aj_file, &size);
    const PlCo *co = aj ? plco() : NULL;
    u32 off = m->act_aj[action][0], sz = m->act_aj[action][1], flags = m->act_aj[action][2];
    const Clip *c = NULL;
    if (aj && co && action_named(m, action, aj, size)) {
        const DataArena *ca = &co->a;
        const u8 *pd = data_ptr(ca, co->pdata);
        DataAddr parts = R32(ca, be_u32(pd + 4 * 4) + 4 * (u32)m->plco_kind);
        DataAddr opt_tab = be_u32(pd + 5 * 4);
        DataAddr opt = opt_tab ? R32(ca, opt_tab + 4 * (u32)m->plco_kind) : 0;
        if (parts && in_arena(ca, parts, 8)) {
            u16 map[SM_MAX_BONES];
            u32 nmap = melee_anim_node_map(ca, opt, FighterPartsTable_parts_num(data_ptr(ca, parts)), flags, map, SM_MAX_BONES);
            DataArena tmp;
            data_arena_init(&tmp, sz + 1024);
            MeleeClipInfo info = { .want_vis = true };
            c = melee_clip_load_mapped(&tmp, aj, off, sz, map, nmap, &info);
            data_arena_free(&tmp);
            if (c) m->act_vis[action] = info.vis, m->act_nvis[action] = info.nvis;
            else free(info.vis);
        }
    }
    if (c) m->act_clip[action] = c;
    else if (aj && co) m->act_bad[action] = 1;   // (an unreadable file: asked again)
    free(aj);
    return c;
}

#define MELEE_POSE_SETTLE 90   // frames the chains of a still pose are stepped (melee_hair_settle)
bool melee_clip_pose(const MeleeFighterModel *m, const Clip *c, f32 time, Vec3 pos, f32 rot_y, f32 scale, RmMtx34 *world)
{
    u32 n = m->skel.njoints;
    if (n > SM_MAX_BONES) n = SM_MAX_BONES;
    BonePose b[SM_MAX_BONES];
    for (u32 j = 0; j < n; j++) {
        memset(&b[j], 0, sizeof b[j]);
        b[j].t = m->skel.rest_translate[j];
        b[j].s = m->skel.rest_scale[j];
        b[j].r[0] = m->skel.rest_rotate[j].x, b[j].r[1] = m->skel.rest_rotate[j].y, b[j].r[2] = m->skel.rest_rotate[j].z;
        b[j].flags = (m->skel.flags[j] & MELEE_JOBJ_CLASSICAL_SCALE) ? MELEE_BONE_CLASSICAL : 0;
    }
    if (c) {
        f32 t = time;
        if (c->length > 0.0F) {
            if (c->loops) t = fmodf(t, c->length);
            else if (t > c->length) t = c->length;
        }
        bool classical = (c->game_flags & 1) != 0;
        for (u16 i = 0; i < c->ntracks; i++) {
            const AnimTrack *tr = &c->tracks[i];
            // a track's joint is a part index (melee_anim_node_map)
            s32 jj = m->part_joint ? (tr->joint < m->nparts ? m->part_joint[tr->joint] : -1) : (s32)tr->joint;
            if (jj < 0 || (u32)jj >= n) continue;
            BonePose *bp = &b[jj];
            if (classical) bp->flags |= MELEE_BONE_CLASSICAL;
            else bp->flags &= ~(u32)MELEE_BONE_CLASSICAL;
            f32 v = anim_track_eval(tr, t);
            switch (tr->channel) {
            case SM_CH_ROT_X: bp->r[0] = v; break;
            case SM_CH_ROT_Y: bp->r[1] = v; break;
            case SM_CH_ROT_Z: bp->r[2] = v; break;
            case SM_CH_TRA_X: bp->t.x = v; break;
            case SM_CH_TRA_Y: bp->t.y = v; break;
            case SM_CH_TRA_Z: bp->t.z = v; break;
            case SM_CH_SCA_X: bp->s.x = fabsf(v) < 1e-3F ? 1e-3F : v; break;
            case SM_CH_SCA_Y: bp->s.y = fabsf(v) < 1e-3F ? 1e-3F : v; break;
            case SM_CH_SCA_Z: bp->s.z = fabsf(v) < 1e-3F ? 1e-3F : v; break;
            default: break;
            }
        }
    }
    // TopN: position, facing, model scale (ref: fighter.c:Fighter_UpdateModelScale).
    f32 s = m->model_scale * scale;
    b[0].t = pos;
    b[0].r[0] = 0.0F, b[0].r[1] = rot_y, b[0].r[2] = 0.0F;
    b[0].s = (Vec3){ s, s, s };
    MeleeMtx w[SM_MAX_BONES];
    Skeleton sk = m->skel;
    sk.njoints = (u16)n;
    // a motion's hair, tails and capes as the game's dynamics hang them (ref: ftdynamics.c ftCo_8009E0A8 runs on the results
    // and select screens' fighters too): settled against this frame's pose, which is held still (melee_hair.h)
    if (c && m->pose_hair) melee_hair_settle(m->pose_hair, &sk, b, MELEE_POSE_SETTLE);
    mskel_world_all(&sk, b, w);
    mskel_wide_all(sk.parent, m->neck, w, n, WIDE_K, pos.x, pos.z);   // (the wide rule's menu poses: melee_model_set_wide)
    for (u32 j = 0; j < n; j++) memcpy(world[j].m, w[j].m, sizeof w[j].m);
    for (u32 j = n; j < m->skel.njoints; j++) world[j] = world[0];
    return c != NULL;
}

// --- stages: melee_stagegfx.c ---------------------------------------------------------------------

// Bake a model's current pose (its tree's world matrices) into the vertices from v0 on: every
// vertex to the tree's root space, palette slot 0.
static void bake_rest(const HsdModel *h, RmModel *rm, u32 v0)
{
    Mat43 *pal = malloc(sizeof *pal * (h->skin.nslots ? h->skin.nslots : 1));
    hsd_model_palette(h, h->tree.world, pal);
    for (u32 v = v0; v < rm->nv; v++) {
        RmVertex *x = &rm->v[v];
        if (x->bone >= h->skin.nslots) continue;
        const Mat43 *M = &pal[x->bone];
        Vec3 p = mat43_apply(M, (Vec3){ x->pos[0], x->pos[1], x->pos[2] });
        x->pos[0] = p.x, x->pos[1] = p.y, x->pos[2] = p.z;
        f32 n[3] = { x->nrm[0], x->nrm[1], x->nrm[2] }, o[3];
        for (int r = 0; r < 3; r++) o[r] = M->m[0][r] * n[0] + M->m[1][r] * n[1] + M->m[2][r] * n[2];
        f32 l = sqrtf(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
        if (l > 1e-9F)
            for (int r = 0; r < 3; r++) x->nrm[r] = (s8)lrintf(o[r] / l * 127.0F);
        x->bone = 0;
    }
    free(pal);
}

// --- items -------------------------------------------------------------------------------------

void melee_item_model_free(MeleeItemModel *m)
{
    rm_free(&m->rm);
    free(m->parts);
    if (m->animated) {
        hsd_anim_free(m->anim);
        hsd_pose_free(&m->pose);
        hsd_pose_free(&m->facepose);
        free(m->bt), free(m->br), free(m->bs), free(m->bhidden);
        hsd_model_close(&m->hsd);
        free(m->dobj_part);
        free(m->slot);
        free(m->mat);
        free(m->mat_part);
        free(m->drole);
        free(m->dlisted);
    }
    memset(m, 0, sizeof *m);
}

bool melee_item_model_load_joint(MeleeItemModel *m, const DataArena *a, DataAddr joint, char *err, size_t errlen);

bool melee_item_model_load(MeleeItemModel *m, const DataArena *a, DataAddr article, char *err, size_t errlen)
{
    DataAddr md = R32(a, article + 0x10);                     // Article.x10_modelDesc
    DataAddr joint = md ? R32(a, md) : 0;                     // ItemModelDesc.x0_joint
    return melee_item_model_load_joint(m, a, joint, err, errlen);
}

// A model from a joint tree (an article's, or one a special attribute names: Sheik's chain links). `hide` (may be NULL): per DObj
// (the tree's depth-first order, as ftParts_80075650 lists them), nonzero leaves it out.
// `root_t`: the root's translation in the baked rest pose (0: at the origin).
static bool item_model_load_joint_vis(MeleeItemModel *m, const DataArena *a, DataAddr joint, const u8 *hide, u32 nhide, Vec3 root_t,
                                      DataAddr matanim, f32 mframe, char *err, size_t errlen);
bool melee_item_model_load_joint(MeleeItemModel *m, const DataArena *a, DataAddr joint, char *err, size_t errlen)
{
    return item_model_load_joint_vis(m, a, joint, NULL, 0, v3(0.0F, 0.0F, 0.0F), 0, 0.0F, err, errlen);
}
static bool item_model_load_joint_at(MeleeItemModel *m, const DataArena *a, DataAddr joint, Vec3 root_t, char *err, size_t errlen)
{
    return item_model_load_joint_vis(m, a, joint, NULL, 0, root_t, 0, 0.0F, err, errlen);
}

bool melee_static_model_load(MeleeItemModel *m, const DataArena *a, DataAddr joint, DataAddr matanim, f32 frame, char *err, size_t errlen)
{
    return item_model_load_joint_vis(m, a, joint, NULL, 0, v3(0.0F, 0.0F, 0.0F), matanim, frame, err, errlen);
}

static bool item_model_load_joint_vis(MeleeItemModel *m, const DataArena *a, DataAddr joint, const u8 *hide, u32 nhide, Vec3 root_t,
                                      DataAddr matanim, f32 mframe, char *err, size_t errlen)
{
    DataAddr article = joint;
    memset(m, 0, sizeof *m);
    f64 t0 = now_ms();
    rm_init(&m->rm);
    HsdModel h;
    if (!joint || !hsd_model_open(&h, a, joint, matanim)) {
        snprintf(err, errlen, "article %08x: no model", (unsigned)article);
        return false;
    }
    // The root joint's SRT is the item's own (MeleeItem.rot, .scale and the position: the sim's
    // melee_item_point), so the rest pose is taken with the root at identity.
    h.tree.t[0] = root_t;
    h.tree.r[0] = (Vec3){ 0, 0, 0 };
    h.tree.s[0] = (Vec3){ 1, 1, 1 };
    hsd_tree_world(&h.tree);
    u32 cap = 0;
    for (u32 i = 0; i < h.ndobj; i++) {
        if (h.tree.flags[h.djoint[i]] & (1u << 4)) continue;   // JOBJ_HIDDEN
        if (hide && i < nhide && hide[i]) continue;
        s32 p = hsd_model_dobj(&h, i, &m->rm, mframe, NULL);
        if (p < 0) continue;
        if (m->nparts == cap) {
            cap = cap ? cap * 2 : 8;
            m->parts = realloc(m->parts, sizeof *m->parts * cap);
        }
        m->parts[m->nparts++] = (u32)p;
    }
    bake_rest(&h, &m->rm, 0);
    for (u32 k = 0; k < m->rm.nd; k++) m->rm.d[k].flags |= RM_FOG;   // items draw in the fog too (GX link 6)
    m->st = h.st;
    hsd_model_close(&h);
    m->load_ms = (f32)(now_ms() - t0);
    if (!m->nparts) {
        snprintf(err, errlen, "article %08x: no model parts", (unsigned)article);
        return false;
    }
    return true;
}

// The hat files (ftKb_Init_803CA9D0). `parts`: the hat is meshes added to his own bones (ftKb_LoadHatParts: Donkey Kong, Jigglypuff,
// Mewtwo, Falco, Mr. Game & Watch; their costume files: melee_kb_copy_model_load) rather than a joint tree on his joint 6.
static const struct { s32 kind; const char *file, *root; bool parts; } kKbHatFiles[] = {
    { MELEE_FT_MARIO, "PlKbCpMr.dat", "ftDataKirbyCopyMario", false }, { MELEE_FT_DRMARIO, "PlKbCpDr.dat", "ftDataKirbyCopyDrmario", false },
    { MELEE_FT_LUIGI, "PlKbCpLg.dat", "ftDataKirbyCopyLuigi", false }, { MELEE_FT_FOX, "PlKbCpFx.dat", "ftDataKirbyCopyFox", false },
    { MELEE_FT_PIKACHU, "PlKbCpPk.dat", "ftDataKirbyCopyPikachu", false }, { MELEE_FT_PICHU, "PlKbCpPc.dat", "ftDataKirbyCopyPichu", false },
    { MELEE_FT_SAMUS, "PlKbCpSs.dat", "ftDataKirbyCopySamus", false }, { MELEE_FT_MARS, "PlKbCpMs.dat", "ftDataKirbyCopyMars", false },
    { MELEE_FT_EMBLEM, "PlKbCpFe.dat", "ftDataKirbyCopyEmblem", false }, { MELEE_FT_CAPTAIN, "PlKbCpCa.dat", "ftDataKirbyCopyCaptain", false },
    { MELEE_FT_GANON, "PlKbCpGn.dat", "ftDataKirbyCopyGanon", false }, { MELEE_FT_ZELDA, "PlKbCpZd.dat", "ftDataKirbyCopyZelda", false },
    { MELEE_FT_FALCO, "PlKbCpFc.dat", "ftDataKirbyCopyFalco", true }, { MELEE_FT_DONKEY, "PlKbCpDk.dat", "ftDataKirbyCopyDonkey", true },
    { MELEE_FT_PURIN, "PlKbCpPr.dat", "ftDataKirbyCopyPurin", true }, { MELEE_FT_MEWTWO, "PlKbCpMt.dat", "ftDataKirbyCopyMewtwo", true },
    { MELEE_FT_GAMEWATCH, "PlKbCpGw.dat", "ftDataKirbyCopyGamewatch", true },
    { MELEE_FT_LINK, "PlKbCpLk.dat", "ftDataKirbyCopyLink", false }, { MELEE_FT_CLINK, "PlKbCpCl.dat", "ftDataKirbyCopyClink", false },
    { MELEE_FT_PEACH, "PlKbCpPe.dat", "ftDataKirbyCopyPeach", false }, { MELEE_FT_KOOPA, "PlKbCpKp.dat", "ftDataKirbyCopyKoopa", false },
    { MELEE_FT_YOSHI, "PlKbCpYs.dat", "ftDataKirbyCopyYoshi", false }, { MELEE_FT_POPO, "PlKbCpPp.dat", "ftDataKirbyCopyPopo", false },
    { MELEE_FT_NESS, "PlKbCpNs.dat", "ftDataKirbyCopyNess", false }, { MELEE_FT_SEAK, "PlKbCpSk.dat", "ftDataKirbyCopySeak", false },
};

// The DObjs a jobj hat never draws (ref: ftparts.c:ftParts_8007487C, ftParts_80074D7C, ftParts_80074CA0): those in lists 1 .. 3 of
// the costume-0 row of `desc` (FtPartsDesc: model_num, vis_table[costume][4] of FtPartsVisLookup) that list 0 does not name.
static void kb_hat_hidden(const DataArena *a, DataAddr desc, u8 *hide, u32 n)
{
    u32 nmod = R32(a, desc);
    DataAddr vt = R32(a, desc + 4);
    if (!vt || nmod > 11) return;
    u8 shown[64];
    memset(shown, 0, sizeof shown);
    for (u32 k = 0; k < 4; k++) {
        DataAddr look = R32(a, vt + 4 * k);
        if (!look) continue;
        for (u32 i = 0; i < nmod; i++) {
            u32 nv = R32(a, look + 8 * i);
            DataAddr ts = R32(a, look + 8 * i + 4);
            for (u32 j = 0; j < nv && j < 16; j++) {
                u32 cnt = R32(a, ts + 8 * j);
                DataAddr idx = R32(a, ts + 8 * j + 4);
                for (u32 q = 0; q < cnt && q < 64; q++) {
                    u8 d = R8(a, idx + q);
                    if (d >= n || d >= sizeof shown) continue;
                    if (k == 0) shown[d] = 1;
                    else hide[d] = 1;
                }
            }
        }
    }
    for (u32 d = 0; d < n && d < sizeof shown; d++)
        if (shown[d]) hide[d] = 0;
}

bool melee_kb_parts_hat(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kKbHatFiles); i++)
        if (kKbHatFiles[i].kind == kind) return kKbHatFiles[i].parts;
    return false;
}

bool melee_item_model_load_held(MeleeItemModel *m, const DataArena *a, DataAddr article, char *err, size_t errlen)
{
    // A held article hangs by its attach bone (it_802742F4 / lb_8000C2F8): the rest pose with the root sat back by the bone's offset
    DataAddr md = article ? R32(a, article + 0x10) : 0;   // Article.x10_modelDesc
    if (!md) {
        memset(m, 0, sizeof *m);
        snprintf(err, errlen, "article %08x: no model", (unsigned)article);
        return false;
    }
    return item_model_load_joint_at(m, a, R32(a, md), melee_article_attach_back(a, article), err, errlen);
}

bool melee_kb_hat_model_load(MeleeItemModel *m, s32 kind, s32 what, char *err, size_t errlen)
{
    memset(m, 0, sizeof *m);
    // The hat file's props (KirbyHatStruct.hat_dynamics[]): Marth's and Roy's sword (ftKb_SpecialNMs_8010B2FC's accessory,
    // hat_dynamics[0]) and the blaster guns (the articles ftKb_SpecialN_800F16D0 registers: Fox's hat_dynamics[1], Falco's [4])
    u32 off = 0;
    if (what == MELEE_KB_HAT_SWORD && (kind == MELEE_FT_MARS || kind == MELEE_FT_EMBLEM)) off = 0xC;
    else if (what == MELEE_KB_HAT_GUN && kind == MELEE_FT_FOX) off = 0x10;
    else if (what == MELEE_KB_HAT_GUN && kind == MELEE_FT_FALCO) off = 0x1C;
    else if (what == MELEE_KB_HAT_EGG && kind == MELEE_FT_YOSHI) off = 0xC;   // ftKb_SpecialNYs_801093A0: hat_dynamics[0]
    else if (what != MELEE_KB_HAT_MODEL) {
        snprintf(err, errlen, "no prop %d for hat %d", (int)what, (int)kind);
        return false;
    }
    for (u32 i = 0; i < SM_ARRAY_COUNT(kKbHatFiles); i++) {
        if (kKbHatFiles[i].kind != kind) continue;
        if (what == MELEE_KB_HAT_MODEL && kKbHatFiles[i].parts) {
            snprintf(err, errlen, "%s: its hat is parts of his body (melee_kb_copy_model_load)", kKbHatFiles[i].file);
            return false;
        }
        DataArena a;
        data_arena_init(&a, 4u << 20);
        MeleeDat d;
        bool ok = load_dat(&a, kKbHatFiles[i].file, &d);
        DataAddr root = ok ? melee_dat_root(&d, kKbHatFiles[i].root) : 0;
        if (ok) dat_free(&d);
        bool r = false;
        if (!root) snprintf(err, errlen, "%s: no hat root", kKbHatFiles[i].file);
        else if (what == MELEE_KB_HAT_MODEL) {
            // The hat's FtPartsDesc (KirbyHatStruct.desc): its DObj lists 1 .. 3 (low-poly, metal and spare meshes) start hidden
            // and the draw shows list 0 again (ftKb_LoadHat: ftParts_8007487C with costume 0; ftDrawCommon_80080460 ->
            // ftKb_UnkIntBoolFunc0 -> ftParts_80074CA0 for list 0). Drawing them all put the shiny metal shell over Pikachu's,
            // Pichu's, Marth's, Roy's and Zelda's hats.
            u8 hide[64];
            memset(hide, 0, sizeof hide);
            kb_hat_hidden(&a, root + 4, hide, sizeof hide);
            r = item_model_load_joint_vis(m, &a, R32(&a, root), hide, sizeof hide, v3(0.0F, 0.0F, 0.0F), 0, 0.0F, err, errlen);   // KirbyHatStruct.hat_joint
        } else if (what == MELEE_KB_HAT_SWORD || what == MELEE_KB_HAT_EGG) {
            r = melee_item_model_load_joint(m, &a, R32(&a, root + off), err, errlen);
        } else {
            r = melee_item_model_load_held(m, &a, R32(&a, root + off), err, errlen);
        }
        data_arena_free(&a);
        return r;
    }
    snprintf(err, errlen, "no hat model for kind %d", (int)kind);
    return false;
}

// The results screen's held props. ref: ftdemo.c:ftDemo_CreateFighter calls on_create_fighter[mode]: modes 0 and 1 (Win1, Win2:
// ft_0BEC.c ftCo_800BECB0, ftCo_800BED88) give Fox his blaster (it_802AE994 on FtPart_RThumbNb, scaled by it_8026BAE8 to his
// x34_scale.y * model_scaling), mode 2 (Win3: ftCo_800BEF04) gives Ness his bat (it_802AD590 on FtPart_RThumbNb, 0.8 of that). The item is
// made once and lives on. When it shows is the game's results screen's (Dolphin frames, the probe's demo anim frames): Fox's blaster is in
// his hand in Win1 to frame 90 (holstered: gone from 91, the item still there) and through Win2; Ness's bat through Win3. Their wait motions
// are not reached in 190 frames of the results screen; ours keep what the win ends with (Win1Wait none, Win2Wait and Win3Wait the prop).
// Dr. Mario's pills (mode 1: two itDrMarioPill_802C09C4 in item motion states 4 / 5 from his position, not on a bone) are not here.
static const struct { s32 kind, item; f32 scale; struct { s8 demo; s16 to; } show[3]; } kDemoProps[] = {
    { MELEE_FT_FOX, 1, 1.0F, { { MELEE_DEMO_WIN1, 91 }, { MELEE_DEMO_WIN2, -1 }, { MELEE_DEMO_WIN2_WAIT, -1 } } },
    { MELEE_FT_NESS, 9, 0.8F, { { MELEE_DEMO_WIN3, -1 }, { MELEE_DEMO_WIN3_WAIT, -1 }, { -1, 0 } } },
};

bool melee_demo_prop(s32 kind, s32 demo, f32 frame, s32 *part, f32 *scale)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kDemoProps); i++) {
        if (kDemoProps[i].kind != kind) continue;
        for (int k = 0; k < 3; k++)
            if (demo >= 0 && kDemoProps[i].show[k].demo == demo && (kDemoProps[i].show[k].to < 0 || frame < (f32)kDemoProps[i].show[k].to)) {
                *part = 49;   // FtPart_RThumbNb
                *scale = kDemoProps[i].scale;
                return true;
            }
    }
    return false;
}

s32 melee_ftpart_joint(const MeleeFighterModel *m, s32 ftpart)
{
    // ftParts_GetBoneIndex: PlCo's FighterPartsTable of the fighter's row maps the FtPart to its part (the sim's joint index, melee_game.c
    // part_joint), then the model's joint of that part
    const PlCo *co = plco();
    if (!co || ftpart < 0 || m->plco_kind < 0) return -1;
    const DataArena *ca = &co->a;
    const u8 *pd = data_ptr(ca, co->pdata);
    DataAddr parts = R32(ca, be_u32(pd + 4 * 4) + 4 * (u32)m->plco_kind);
    if (!parts || !in_arena(ca, parts, 8)) return -1;
    DataAddr map = FighterPartsTable_part_to_joint_v(data_ptr(ca, parts));
    if (!in_arena(ca, map + (u32)ftpart, 1)) return -1;
    u8 j = be_u8(data_ptr(ca, map + (u32)ftpart));
    if (j == 0xFF || j >= m->nparts) return -1;
    return m->part_joint[j];
}

bool melee_demo_prop_model_load(MeleeItemModel *m, s32 kind, char *err, size_t errlen)
{
    memset(m, 0, sizeof *m);
    for (u32 i = 0; i < SM_ARRAY_COUNT(kDemoProps); i++) {
        if (kDemoProps[i].kind != kind || kind < 0 || kind >= (s32)SM_ARRAY_COUNT(kMeleeFighters)) continue;
        DataArena a;
        data_arena_init(&a, 4u << 20);
        MeleeDat d;
        bool ok = load_dat(&a, kMeleeFighters[kind].file, &d);
        DataAddr fd = ok ? melee_dat_root(&d, kMeleeFighters[kind].root) : 0;
        if (ok) dat_free(&d);
        DataAddr items = fd ? R32(&a, fd + 0x48) : 0;   // ftData.x48_items
        DataAddr art = items ? R32(&a, items + 4 * (u32)kDemoProps[i].item) : 0;
        bool r = art && melee_item_model_load_held(m, &a, art, err, errlen);
        if (!art) snprintf(err, errlen, "%s: no article %d", kMeleeFighters[kind].file, kDemoProps[i].item);
        data_arena_free(&a);
        return r;
    }
    snprintf(err, errlen, "no results prop for kind %d", (int)kind);
    return false;
}

void melee_gw_item_tint(const DataArena *a, DataAddr ext_attr, DataAddr special, s32 costume, MeleeItemTint *t)
{
    memset(t, 0, sizeof *t);
    t->dif[3] = 255;
    if (ext_attr && in_arena(a, ext_attr, 0x18)) {   // ftGameWatchAttributes: x4 the four costumes' colours, x14 the outline's
        memcpy(t->dif, data_ptr(a, ext_attr + 4 + 4u * (u32)(costume & 3)), 4);
        memcpy(t->outline, data_ptr(a, ext_attr + 0x14), 4);
    }
    t->vars = special && in_arena(a, special, 4) ? R32(a, special) : 0;
    if (t->vars && !in_arena(a, t->vars, 0x10)) t->vars = 0;
}

// Kirby's Chef sausages (It_Kind_Kirby_GameWatchChef, hat_dynamics[5] of his Game & Watch hat file): the copy's colours are the hat's
// own (ftKb_SpecialN_800F14B4: hat_dynamics[4] + 4 the diffuse, + 8 the outline), the same black body and grey rim as his own
void melee_kb_gw_item_tint(const DataArena *a, DataAddr special, MeleeItemTint *t)
{
    static u8 dif[4], outline[4];
    static bool tried;
    if (!tried) {
        tried = true;
        DataArena ha;
        data_arena_init(&ha, 4u << 20);
        MeleeDat d;
        DataAddr root = load_dat(&ha, "PlKbCpGw.dat", &d) ? melee_dat_root(&d, "ftDataKirbyCopyGamewatch") : 0;
        DataAddr blk = root ? R32(&ha, root + 0xC + 4 * 4) : 0;
        if (blk && in_arena(&ha, blk, 0xC)) {
            memcpy(dif, data_ptr(&ha, blk + 4), 4);
            memcpy(outline, data_ptr(&ha, blk + 8), 4);
        }
        if (root) dat_free(&d);
        data_arena_free(&ha);
    }
    memset(t, 0, sizeof *t);
    memcpy(t->dif, dif, 4);
    memcpy(t->outline, outline, 4);
    t->vars = special && in_arena(a, special, 4) ? R32(a, special) : 0;
    if (t->vars && !in_arena(a, t->vars, 0x10)) t->vars = 0;
}

// The tint's joint lists as a role per DObj (MeleeItemModel.drole / dlisted): a listed joint and everything under it
// (HSD_JObjClearFlagsAll / SetFlagsAll: it_80272A18 / it_80272A3C act on the subtree)
static void gw_item_roles(MeleeItemModel *m, const DataArena *a, const MeleeItemTint *t)
{
    HsdModel *h = &m->hsd;
    u32 nd = h->ndobj ? h->ndobj : 1, nj = h->tree.n;
    m->drole = calloc(nd, 1);
    m->dlisted = malloc(sizeof *m->dlisted * nd);
    for (u32 d = 0; d < nd; d++) m->dlisted[d] = -1;
    if (!t->vars) return;
    for (u32 list = 0; list < 2; list++) {
        u32 n = be_u16(data_ptr(a, t->vars + 8u * list));
        DataAddr idx = R32(a, t->vars + 8u * list + 4);
        if (!idx || !in_arena(a, idx, n)) continue;
        for (u32 q = 0; q < n && q < 64; q++) {
            u32 j = *data_ptr(a, idx + q);   // the dynamic bone table's order: the tree's depth-first order
            if (j == 0 || j >= nj) continue;
            for (u32 d = 0; d < h->ndobj; d++) {
                s32 dj = h->djoint[d];
                while (dj > 0 && (u32)dj != j) dj = h->tree.parent[dj];
                if (dj > 0 && (u32)dj == j) m->drole[d] = (u8)(list + 1), m->dlisted[d] = (s16)j;
            }
        }
    }
}

bool melee_item_model_load_anim(MeleeItemModel *m, const DataArena *a, DataAddr article, u32 nstates, const MeleeItemTint *tint,
                                char *err, size_t errlen)
{
    memset(m, 0, sizeof *m);
    f64 t0 = now_ms();
    rm_init(&m->rm);
    DataAddr md = R32(a, article + 0x10);
    DataAddr joint = md ? R32(a, md) : 0;
    DataAddr states = R32(a, article + 0xC);                  // Article.xC_itemStates
    u32 ns = nstates < 10 ? nstates : 10;
    DataAddr aj[10] = { 0 }, mj[10] = { 0 };
    for (u32 i = 0; states && i < ns; i++) {                  // ItemStateDesc: x0 anim joint, x4 matanim joint
        aj[i] = R32(a, states + i * 16u);
        mj[i] = R32(a, states + i * 16u + 4u);
    }
    if (!joint || !hsd_model_open(&m->hsd, a, joint, ns ? mj[0] : 0)) {
        snprintf(err, errlen, "article %08x: no model", (unsigned)article);
        return false;
    }
    m->animated = true;
    HsdModel *h = &m->hsd;
    if (tint) {
        h->dif_override = true;
        memcpy(h->dif, tint->dif, 4);
        memcpy(m->outline, tint->outline, 4);
    }
    // the root's own SRT is the item's (as melee_item_model_load)
    h->tree.t[0] = (Vec3){ 0, 0, 0 };
    h->tree.r[0] = (Vec3){ 0, 0, 0 };
    h->tree.s[0] = (Vec3){ 1, 1, 1 };
    hsd_tree_world(&h->tree);
    m->nstates = ns;
    {   // the attach bone: a first-child chain down from the root (no dynamic-bone table), else the table's entry
        // (Item_802682F0: bones[i] is the i-th joint in depth-first order, the tree's own order; the Cape's)
        u32 id = R32(a, md + 8);
        m->attach_joint = id < h->tree.n ? (s32)id : 0;
    }
    m->anim = hsd_anim_compile(h, &m->rm, joint, aj, mj, NULL, ns);
    m->dobj_part = malloc(sizeof *m->dobj_part * (h->ndobj ? h->ndobj : 1));
    m->mat = calloc(h->ndobj ? h->ndobj : 1, sizeof *m->mat);
    m->mat_part = calloc(h->ndobj ? h->ndobj : 1, sizeof *m->mat_part);
    m->slot = calloc(h->tree.n ? h->tree.n : 1, sizeof *m->slot);
    hsd_pose_init(&m->pose, h->tree.n);
    hsd_pose_init(&m->facepose, h->tree.n);
    m->bt = calloc(h->tree.n + 1, sizeof *m->bt), m->br = calloc(h->tree.n + 1, sizeof *m->br);
    m->bs = calloc(h->tree.n + 1, sizeof *m->bs), m->bhidden = calloc(h->tree.n + 1, 1);
    if (tint) gw_item_roles(m, a, tint);
    for (u32 i = 0; i < h->ndobj; i++) {
        u32 d0 = m->rm.nd;
        s32 p = hsd_model_dobj(h, i, &m->rm, 0.0F, NULL);
        m->dobj_part[i] = p;
        for (u32 d = d0; d < m->rm.nd; d++) {
            m->rm.d[d].flags |= RM_FOG;   // items draw in the fog too (GX link 6)
            if (m->drole && m->drole[i] == 2) gw_outline_draw(&m->rm.d[d], m->outline);
        }
        if (p >= 0) m->nparts++;
    }
    m->parts = malloc(sizeof *m->parts * (m->nparts ? m->nparts : 1));
    m->st = h->st;
    m->load_ms = (f32)(now_ms() - t0);
    if (!m->nparts) {
        snprintf(err, errlen, "article %08x: no model parts", (unsigned)article);
        return false;
    }
    return true;
}

bool melee_item_model_load_joint_anim(MeleeItemModel *m, const DataArena *a, DataAddr joint, DataAddr anim_joint, DataAddr matanim_joint,
                                      char *err, size_t errlen)
{
    DataAddr aj[1] = { anim_joint }, mj[1] = { matanim_joint };
    return melee_joint_model_load_sets(m, a, joint, aj, mj, NULL, 1, false, err, errlen);
}

bool melee_joint_model_load_sets(MeleeItemModel *m, const DataArena *a, DataAddr joint, const DataAddr *aj, const DataAddr *mj,
                                 const u8 *loops, u32 nsets, bool keep_root, char *err, size_t errlen)
{
    memset(m, 0, sizeof *m);
    f64 t0 = now_ms();
    rm_init(&m->rm);
    if (!joint || !hsd_model_open(&m->hsd, a, joint, nsets ? mj[0] : 0)) {
        snprintf(err, errlen, "joint %08x: no model", (unsigned)joint);
        return false;
    }
    m->animated = true;
    HsdModel *h = &m->hsd;
    if (!keep_root) {
        h->tree.t[0] = (Vec3){ 0, 0, 0 };
        h->tree.r[0] = (Vec3){ 0, 0, 0 };
        h->tree.s[0] = (Vec3){ 1, 1, 1 };
    }
    hsd_tree_world(&h->tree);
    m->nstates = nsets;
    m->attach_joint = 0;
    m->anim = hsd_anim_compile(h, &m->rm, joint, aj, mj, loops, nsets);
    m->dobj_part = malloc(sizeof *m->dobj_part * (h->ndobj ? h->ndobj : 1));
    m->mat = calloc(h->ndobj ? h->ndobj : 1, sizeof *m->mat);
    m->mat_part = calloc(h->ndobj ? h->ndobj : 1, sizeof *m->mat_part);
    m->slot = calloc(h->tree.n ? h->tree.n : 1, sizeof *m->slot);
    hsd_pose_init(&m->pose, h->tree.n);
    hsd_pose_init(&m->facepose, h->tree.n);
    m->bt = calloc(h->tree.n + 1, sizeof *m->bt), m->br = calloc(h->tree.n + 1, sizeof *m->br);
    m->bs = calloc(h->tree.n + 1, sizeof *m->bs), m->bhidden = calloc(h->tree.n + 1, 1);
    for (u32 i = 0; i < h->ndobj; i++) {
        u32 d0 = m->rm.nd;
        s32 p = hsd_model_dobj(h, i, &m->rm, 0.0F, NULL);
        m->dobj_part[i] = p;
        for (u32 d = d0; d < m->rm.nd; d++) m->rm.d[d].flags |= RM_FOG;
        if (p >= 0) m->nparts++;
    }
    m->parts = malloc(sizeof *m->parts * (m->nparts ? m->nparts : 1));
    m->st = h->st;
    m->load_ms = (f32)(now_ms() - t0);
    if (!m->nparts) {
        snprintf(err, errlen, "joint %08x: no model parts", (unsigned)joint);
        return false;
    }
    return true;
}

// HSD's billboards (displayfunc.c mkBillBoardMtx and friends) on a world matrix: turned in eye space (view: world -> eye,
// rigid), then back to world. The same turn as the effects' model joints (melee_vfx.c), which keep their own copy.
static void melee_billboard(const f32 view[3][4], u32 mode, RmMtx34 *m)
{
    f32 e[3][4];
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++)
            e[r][c] = view[r][0] * m->m[0][c] + view[r][1] * m->m[1][c] + view[r][2] * m->m[2][c] + (c == 3 ? view[r][3] : 0.0F);
    f32 sx = sqrtf(e[0][0] * e[0][0] + e[1][0] * e[1][0] + e[2][0] * e[2][0]);
    f32 sy = sqrtf(e[0][1] * e[0][1] + e[1][1] * e[1][1] + e[2][1] * e[2][1]);
    f32 sz = sqrtf(e[0][2] * e[0][2] + e[1][2] * e[1][2] + e[2][2] * e[2][2]);
    Vec3 ax, ay, az;
    if (mode == 0x800) {   // RBILLBOARD: screen-aligned, only its Z rotation kept
        f32 ang = atan2f(e[1][0], e[0][0]);
        ax = (Vec3){ cosf(ang), sinf(ang), 0 }, ay = (Vec3){ -sinf(ang), cosf(ang), 0 }, az = (Vec3){ 0, 0, 1 };
    } else if (mode == 0x400) {   // VBILLBOARD: its y axis kept, facing the eye about it
        f32 d = sy ? sy : 1.0F;
        ay = (Vec3){ e[0][1] / d, e[1][1] / d, e[2][1] / d };
        ax = (Vec3){ ay.y, -ay.x, 0 };
        f32 l = sqrtf(ax.x * ax.x + ax.y * ax.y + ax.z * ax.z);
        if (l > 0) ax.x /= l, ax.y /= l, ax.z /= l;
        az = (Vec3){ ax.y * ay.z - ax.z * ay.y, ax.z * ay.x - ax.x * ay.z, ax.x * ay.y - ax.y * ay.x };
    } else {   // BILLBOARD: its y axis's screen direction kept, facing the eye
        ax = (Vec3){ e[1][1], -e[0][1], 0 };
        f32 l = sqrtf(ax.x * ax.x + ax.y * ax.y);
        if (l > 0) ax.x /= l, ax.y /= l;
        else ax = (Vec3){ 1, 0, 0 };
        az = (Vec3){ 0, 0, 1 };
        ay = (Vec3){ az.y * ax.z - az.z * ax.y, az.z * ax.x - az.x * ax.z, az.x * ax.y - az.y * ax.x };
    }
    f32 b[3][4] = { { ax.x * sx, ay.x * sy, az.x * sz, e[0][3] }, { ax.y * sx, ay.y * sy, az.y * sz, e[1][3] },
                    { ax.z * sx, ay.z * sy, az.z * sz, e[2][3] } };
    // back to world: view is rigid, so its inverse is the transpose of the rotation and -R^T t
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) {
            f32 t = c == 3 ? b[0][3] - view[0][3] : b[0][c];
            f32 u = c == 3 ? b[1][3] - view[1][3] : b[1][c];
            f32 v = c == 3 ? b[2][3] - view[2][3] : b[2][c];
            m->m[r][c] = view[0][r] * t + view[1][r] * u + view[2][r] * v;
        }
}

s32 melee_item_model_grandchild(const MeleeItemModel *m)
{
    const HsdTree *t = &m->hsd.tree;
    s32 child = -1, grand = -1;
    for (u32 j = 1; j < t->n && child < 0; j++)
        if (t->parent[j] == 0) child = (s32)j;
    for (u32 j = 1; child >= 0 && j < t->n && grand < 0; j++)
        if (t->parent[j] == child) grand = (s32)j;
    return grand;
}

u32 melee_item_model_pose(MeleeItemModel *m, s32 desc, f32 frame, f32 face, const f32 (*attach)[4], Mat43 *pal,
                          u32 *parts)
{
    HsdModel *h = &m->hsd;
    s32 set = desc >= 0 && (u32)desc < m->nstates ? desc : -1;
    for (u32 j = 0; j < h->tree.n; j++) m->slot[j] = (HsdAnimSlot){ (s16)set, -1, 3, 0.0F, 0.0F, 1.0F };
    HsdJointBase base = { m->bt, m->br, m->bs, m->bhidden };
    HsdAnimSlot fslot = { 0, -1, 3, 0.0F, 0.0F, 1.0F };
    bool faced = face >= 0.0F && m->nstates > 0;
    if (faced) {   // the face: animation 0 at its frame, then left in the joints
        for (u32 j = 0; j < h->tree.n; j++) m->slot[j] = fslot;
        hsd_anim_pose(h, m->anim, m->slot, NULL, face, &m->facepose);
        for (u32 j = 0; j < h->tree.n; j++) {
            m->bt[j] = m->facepose.t[j], m->br[j] = m->facepose.r[j], m->bs[j] = m->facepose.s[j];
            m->bhidden[j] = m->facepose.hidden[j];
        }
        for (u32 j = 0; j < h->tree.n; j++) m->slot[j] = (HsdAnimSlot){ (s16)set, -1, 3, 0.0F, 0.0F, 1.0F };
    }
    hsd_anim_pose(h, m->anim, m->slot, faced ? &base : NULL, frame, &m->pose);
    if (m->scale_joint > 0 && (u32)m->scale_joint < h->tree.n)
        m->pose.s[m->scale_joint] = (Vec3){ m->scale_value, m->scale_value, m->scale_value };
    if (m->roty_joint > 0 && (u32)m->roty_joint < h->tree.n) m->pose.r[m->roty_joint].y = m->roty_value;
    if (m->grand_t_mode) {
        s32 g = melee_item_model_grandchild(m);
        if (g > 0 && (u32)g < h->tree.n) {
            Vec3 *t = &m->pose.t[g];
            if (m->grand_t_mode == 1) *t = m->grand_t;
            else *t = (Vec3){ -t->x * m->grand_t.x, -t->y * m->grand_t.y, -t->z * m->grand_t.z };
        }
    }
    if (m->child_rot_on || m->child_hidden) {
        s32 child = -1;
        for (u32 j = 1; j < h->tree.n && child < 0; j++)
            if (h->tree.parent[j] == 0) child = (s32)j;
        if (child > 0 && m->child_rot_on) m->pose.r[child] = m->child_rot;
        if (child > 0 && m->child_hidden) m->pose.hidden[child] = 1;
    }
    if (m->unhide_all)
        for (u32 j = 0; j < h->tree.n; j++) m->pose.hidden[j] = 0;
    s32 aj = attach && m->attach_joint > 0 ? m->attach_joint : -1;
    if (aj >= 0) {   // the bone's own SRT is replaced by the constraint: it is the identity here, the part's matrix after
        m->pose.t[aj] = (Vec3){ 0, 0, 0 };
        m->pose.r[aj] = (Vec3){ 0, 0, 0 };
        m->pose.s[aj] = (Vec3){ 1, 1, 1 };
    }
    hsd_pose_world(h, &m->pose, (Vec3){ 0, 0, 0 }, 1.0F);
    if (aj >= 0) {
        u32 nsub = hsd_anim_subtree(m->anim, (u32)aj);
        for (u32 j = (u32)aj; j < (u32)aj + nsub && j < h->tree.n; j++) {
            RmMtx34 o = m->pose.world[j], r;
            for (int i = 0; i < 3; i++)
                for (int c = 0; c < 4; c++)
                    r.m[i][c] = attach[i][0] * o.m[0][c] + attach[i][1] * o.m[1][c] + attach[i][2] * o.m[2][c] + (c == 3 ? attach[i][3] : 0.0F);
            m->pose.world[j] = r;
        }
    }
    m->bb_applied = false;
    if (m->bb_view && aj >= 0) {   // an attached item: its billboard joints (the Charge Shot's ball) turn to the eye in world space
        f32 vw[3][4];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) vw[r][c] = m->bb_view[c * 4 + r];
        u32 nsub = hsd_anim_subtree(m->anim, (u32)aj);
        for (u32 j = (u32)aj; j < (u32)aj + nsub && j < h->tree.n; j++)
            if (h->tree.flags[j] & 0xE00u) melee_billboard(vw, h->tree.flags[j] & 0xE00u, &m->pose.world[j]);
    }
    if (m->bb_view && aj < 0) {
        bool any = false;
        for (u32 j = 0; j < h->tree.n; j++) any |= (h->tree.flags[j] & 0xE00u) != 0;
        if (any) {   // the joints in world space, the billboards turned to the eye (the root joint-by-joint: children follow)
            f32 vw[3][4];   // view: world -> eye as 3x4 (the 4x4 is column-major)
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++) vw[r][c] = m->bb_view[c * 4 + r];
            for (u32 j = 0; j < h->tree.n; j++) {
                RmMtx34 w;
                for (int r = 0; r < 3; r++)
                    for (int c = 0; c < 4; c++)
                        w.m[r][c] = m->bb_root[r][0] * m->pose.world[j].m[0][c] + m->bb_root[r][1] * m->pose.world[j].m[1][c] +
                                    m->bb_root[r][2] * m->pose.world[j].m[2][c] + (c == 3 ? m->bb_root[r][3] : 0.0F);
                u32 mode = h->tree.flags[j] & 0xE00u;
                if (mode) melee_billboard(vw, mode, &w);
                m->pose.world[j] = w;
            }
            m->bb_applied = true;
        }
    }
    hsd_model_palette(h, m->pose.world, pal);
    u32 n = 0;
    m->nmat = 0;
    // Mr. Game & Watch's articles (MeleeItemTint): the shell first, each listed joint shown when its parent is (it_8026EBC8's
    // test); then the rest with the shell hidden and the body's listed joints shown the same way
    for (int pass = m->drole ? 0 : 1; pass < 2; pass++)
        for (u32 d = 0; d < h->ndobj; d++) {
            s32 part = m->dobj_part[d];
            if (part < 0) continue;
            u8 role = m->drole ? m->drole[d] : 0;
            if ((pass == 0) != (role == 2)) continue;
            if (role) {
                s32 pj = h->tree.parent[m->dlisted[d]];
                if (pj >= 0 && m->pose.hidden[pj]) continue;
            } else if (m->pose.hidden[h->djoint[d]]) {
                continue;
            }
            parts[n++] = (u32)part;
            RmDraw tmpl;
            bool got = hsd_anim_material(h, m->anim, d, &m->slot[h->djoint[d]], frame, NULL, &tmpl);
            if (!got && faced) got = hsd_anim_material(h, m->anim, d, &fslot, face, NULL, &tmpl);
            if (got) {
                tmpl.flags |= RM_FOG;
                if (role == 2) gw_outline_draw(&tmpl, m->outline);
                m->mat_part[m->nmat] = (u32)part;
                m->mat[m->nmat++] = tmpl;
            }
        }
    return n;
}

// --- UI art -------------------------------------------------------------------------------------

// The CSS icon order's hud index per FighterKind (ref: mn/forward.h CSSIconHud; mncharsel.c icons[]).
s32 melee_hud_index(s32 kind)
{
    static const struct { const char *name; s8 hud; } k[] = {
        { "captain", 0x00 }, { "donkey", 0x01 }, { "fox", 0x02 }, { "gamewatch", 0x03 }, { "kirby", 0x04 },
        { "koopa", 0x05 }, { "link", 0x06 }, { "luigi", 0x07 }, { "mario", 0x08 }, { "mars", 0x09 },
        { "mewtwo", 0x0A }, { "ness", 0x0B }, { "peach", 0x0C }, { "pikachu", 0x0D }, { "popo", 0x0E },
        { "purin", 0x0F }, { "samus", 0x10 }, { "yoshi", 0x11 }, { "zelda", 0x12 }, { "falco", 0x13 },
        { "clink", 0x14 }, { "drmario", 0x15 }, { "emblem", 0x16 }, { "pichu", 0x17 }, { "ganon", 0x18 },
    };
    if (kind < 0 || kind >= SM_ARRAY_COUNT(kMeleeFighters)) return -1;
    for (int i = 0; i < SM_ARRAY_COUNT(k); i++)
        if (!strcmp(k[i].name, kMeleeFighters[kind].name)) return k[i].hud;
    return -1;
}

// ICONJOINT_* per hud index (ref: mn/types.h CSSIconJointId).
static s32 icon_joint(s32 hud)
{
    static const s8 kj[25] = { 0x16, 0x15, 0x17, 0x21, 0x1A, 0x12, 0x1D, 0x11, 0x10, 0x22, 0x20, 0x18, 0x13,
                               0x1E, 0x19, 0x1F, 0x1B, 0x14, 0x1C, 0x08, 0x0A, 0x04, 0x0E, 0x0C, 0x06 };
    return hud >= 0 && hud < 25 ? kj[hud] : -1;
}

// Cached menu archives (render-side; loaded once).
typedef struct MenuDat { bool tried, ok; DataArena a; MeleeDat d; } MenuDat;
static MenuDat s_mnslchr, s_ifall, s_mnslmap;

static MenuDat *menu_dat(MenuDat *md, const char *file)
{
    if (!md->tried) {
        md->tried = true;
        u32 size;
        u8 *buf = melee_read_file(file, &size);
        if (buf) {
            data_arena_init(&md->a, size + 256);
            md->ok = melee_dat_load(&md->a, buf, size, &md->d);
            free(buf);
        }
    }
    return md->ok ? md : NULL;
}

// The menu model (MnSelectChrDataTable.models.menu, a StaticModelDesc at +0x40; ref: mncharsel.c
// MnSelectChrDataTable). MnSlChr.usd on a US disc (mncharsel.c: the .usd unless the saved
// language is Japanese).
static bool css_menu(MenuDat **md, DataAddr *joint, DataAddr *matanim)
{
    *md = menu_dat(&s_mnslchr, "MnSlChr.usd");
    if (!*md) *md = menu_dat(&s_mnslchr, "MnSlChr.dat");
    if (!*md) return false;
    DataAddr t = melee_dat_root(&(*md)->d, "MnSelectChrDataTable");
    *joint = R32(&(*md)->a, t + 0x40);
    *matanim = R32(&(*md)->a, t + 0x48);
    return *joint != 0;
}

bool melee_portrait_load(s32 kind, s32 costume, RmImage *out)
{
    memset(out, 0, sizeof *out);
    if (costume < 0 || costume >= melee_costume_count(kind)) costume = 0;   // as the model loader does
    s32 hud = melee_hud_index(kind);
    MenuDat *md;
    DataAddr joint, matanim;
    if (hud < 0 || !css_menu(&md, &joint, &matanim)) return false;
    // Door 0's costume joint (mnCharSel_803F0DFC.doors[0].costume_joint = 0x33), frame hud + 30 * costume.
    return hsd_joint_image(&md->a, joint, matanim, 0x33, -1, (f32)(hud + 30 * costume), out);
}

bool melee_css_icon_load(s32 kind, RmImage *out)
{
    memset(out, 0, sizeof *out);
    s32 j = icon_joint(melee_hud_index(kind));
    MenuDat *md;
    DataAddr joint, matanim;
    if (j < 0 || !css_menu(&md, &joint, &matanim)) return false;
    return hsd_joint_image(&md->a, joint, matanim, (u32)j, 1, 0.0F, out);
}

// The stage select's icons (MnSlMap, claim melee.art.stage-icons). Each stage's entry in
// mnstagesel.c:mnStageSel_803F06D0 carries its icon number x9, which picks the model and TexAnim frame
// (ref: mnStageSel_Scene_Enter's icon setup):
//   x9 < 0x16  icon_stacked (models +0x40): two icons a model, even x9 on the root's child->next (joint 2),
//              odd x9 on its child (joint 1), frame x9 / 2 + 2;
//   0x16, 0x17 icon_large (+0x00), joint 1, frame x9 - 0x14;
//   0x18..0x1C icon_special (+0x20), joint 1, frame x9 - 0x16;
//   Random     icon_random (+0x10), joint 0, frame 2.
// Each icon joint has two DObjs: the frame (0) and the picture (1). The stage select has no per-stage
// preview picture (its stage_preview model is the series emblem over a tile grid), so the preview is the icon.
bool melee_stage_select_art(const char *stage, s32 which, RmImage *out)
{
    // engine stage name -> x9 (mnStageSel_803F06D0 by its stkind: kongo 0x05, story 0x08, izumi 0x02,
    // pstadium 0x03, pura 0x17, oldpupupu 0x1C, battle 0x1F, last 0x20, corneria 0x07, garden 0x0C)
    static const struct { const char *name; u8 x9; } kIcon[] = {
        { "kongo", 0x02 }, { "story", 0x08 }, { "izumi", 0x0A }, { "pstadium", 0x0E },
        { "pura", 0x0F },  { "battle", 0x18 }, { "last", 0x19 }, { "oldpupupu", 0x1A }, { "corneria", 0x0C }, { "garden", 0x03 },
    };
    (void)which;
    memset(out, 0, sizeof *out);
    s32 x9 = -1;
    for (u32 i = 0; stage && i < SM_ARRAY_COUNT(kIcon); i++)
        if (!strcmp(kIcon[i].name, stage)) x9 = kIcon[i].x9;
    if (stage && x9 < 0) return false;
    MenuDat *md = menu_dat(&s_mnslmap, "MnSlMap.usd");   // the .usd on a US disc, as MnSlChr
    if (!md) md = menu_dat(&s_mnslmap, "MnSlMap.dat");
    if (!md) return false;
    DataAddr t = melee_dat_root(&md->d, "MnSelectStageDataTable");
    if (!t) return false;
    u32 model, joint;
    f32 frame;
    if (x9 < 0) model = 0x10, joint = 0, frame = 2.0F;
    else if (x9 < 0x16) model = 0x40, joint = (x9 & 1) ? 1 : 2, frame = (f32)(x9 / 2 + 2);
    else if (x9 < 0x18) model = 0x00, joint = 1, frame = (f32)(x9 - 0x14);
    else model = 0x20, joint = 1, frame = (f32)(x9 - 0x16);
    // MnSelectStageDataTable.models at +0x10: StaticModelDesc { joint, animjoint, matanim_joint, shapeanim_joint }
    DataAddr m = t + 0x10 + model;
    DataAddr jr = R32(&md->a, m), ma = R32(&md->a, m + 0x8);
    return jr && hsd_joint_image(&md->a, jr, ma, joint, 1, frame, out);
}

bool melee_tag_load(s32 frame, s32 part, RmImage *out, f32 box[4])
{
    memset(out, 0, sizeof *out);
    if (part < 0 || part > 1 || frame < 0 || frame > 30) return false;
    MenuDat *md = menu_dat(&s_ifall, "IfAll.usd");
    if (!md) md = menu_dat(&s_ifall, "IfAll.dat");
    if (!md) return false;
    // ref: ifnametag.c:un_802FCBA0: ScInfPnm_scene_models[0] (joint, anims[0], matanims[0], shapeanims[0])
    DataAddr sm = melee_dat_root(&md->d, "ScInfPnm_scene_models");
    DataAddr desc = sm ? R32(&md->a, sm) : 0;
    DataAddr joint = desc ? R32(&md->a, desc) : 0, mats = desc ? R32(&md->a, desc + 0x8) : 0;
    DataAddr mat0 = mats ? R32(&md->a, mats) : 0;
    HsdModel m;
    if (!joint || !hsd_model_open(&m, &md->a, joint, mat0)) return false;
    bool ok = false;
    RmModel rm;
    rm_init(&rm);
    // the part-th DObj that has a texture
    s32 k = -1;
    for (u32 i = 0; i < m.ndobj && !ok; i++) {
        rm_free(&rm), rm_init(&rm);
        if (hsd_model_dobj(&m, i, &rm, (f32)frame, NULL) < 0 || !rm.nd || rm.d[0].tex[0] < 0 || rm.nv < 6) continue;
        if (++k != part) continue;
        const RmDraw *d = &rm.d[0];
        const RmTexture *t = &rm.t[d->tex[0]];
        // the colour: the material's (the first stage's constant: (0, 0, 0, KONST) then times the texture, ifnametag's TEV)
        const u8 *kc = d->nstages ? d->stage[0].k : (const u8[4]){ 255, 255, 255, 255 };
        // the quad's corners and their texture coordinates (texels)
        f32 x0 = 1e30F, x1 = -1e30F, y0 = 1e30F, y1 = -1e30F;
        for (u32 v = 0; v < rm.nv; v++) {
            x0 = fminf(x0, rm.v[v].pos[0]), x1 = fmaxf(x1, rm.v[v].pos[0]);
            y0 = fminf(y0, rm.v[v].pos[1]), y1 = fmaxf(y1, rm.v[v].pos[1]);
        }
        f32 uv[3][2] = { { 0 } };   // top-left, top-right, bottom-left
        const f32 cx[3] = { x0, x1, x0 }, cy[3] = { y1, y1, y0 };
        for (int c = 0; c < 3; c++) {
            f32 best = 1e30F;
            for (u32 v = 0; v < rm.nv; v++) {
                const f32 dx = rm.v[v].pos[0] - cx[c], dy = rm.v[v].pos[1] - cy[c], d2 = dx * dx + dy * dy;
                if (d2 < best) best = d2, uv[c][0] = rm.v[v].uv0[0] * (f32)t->w, uv[c][1] = rm.v[v].uv0[1] * (f32)t->h;
            }
        }
        const f32 ax = uv[1][0] - uv[0][0], ay = uv[1][1] - uv[0][1], bx = uv[2][0] - uv[0][0], by = uv[2][1] - uv[0][1];
        const u32 w = (u32)(sqrtf(ax * ax + ay * ay) + 0.5F), h = (u32)(sqrtf(bx * bx + by * by) + 0.5F);
        if (!w || !h || w > 1024 || h > 1024 || !t->rgba) continue;
        out->rgba = malloc((size_t)w * h * 4);
        if (!out->rgba) break;
        out->w = (u16)w, out->h = (u16)h;
        for (u32 py = 0; py < h; py++)
            for (u32 px = 0; px < w; px++) {
                const f32 fx = ((f32)px + 0.5F) / (f32)w, fy = ((f32)py + 0.5F) / (f32)h;
                s32 tu = (s32)floorf(uv[0][0] + ax * fx + bx * fy), tv = (s32)floorf(uv[0][1] + ay * fx + by * fy);
                tu = tu < 0 ? 0 : tu >= (s32)t->w ? (s32)t->w - 1 : tu;
                tv = tv < 0 ? 0 : tv >= (s32)t->h ? (s32)t->h - 1 : tv;
                const u8 *src = t->rgba + ((size_t)tv * t->w + (size_t)tu) * 4;
                u8 *dst = out->rgba + ((size_t)py * w + px) * 4;
                for (int c = 0; c < 4; c++) dst[c] = (u8)(((u32)src[c] * kc[c] + 127u) / 255u);
            }
        if (box) {   // (the DObj's joint's translation up from the root's: ScInfPnm's joint 1)
            const s32 j = m.djoint[i];
            const f32 tx = j > 0 ? m.tree.t[j].x : 0.0F, ty = j > 0 ? m.tree.t[j].y : 0.0F;
            box[0] = x0 + tx, box[1] = y0 + ty, box[2] = x1 + tx, box[3] = y1 + ty;
        }
        ok = true;
    }
    rm_free(&rm);
    hsd_model_close(&m);
    return ok;
}

bool melee_emblem_load(s32 kind, RmImage *out)
{
    memset(out, 0, sizeof *out);
    MenuDat *md = menu_dat(&s_ifall, "IfAll.usd");
    if (!md) md = menu_dat(&s_ifall, "IfAll.dat");
    // ref: ifstatus.c:ifStatus_802F61FC: the emblem's texture animation at the hud index (gm_80168B34) + 0.5; a transformed Zelda
    // keeps Zelda's (0x12), Nana shows Popo's, the rest without one (Master Hand, Giga Bowser, the wireframes) CKind_Boy's (26)
    s32 hud = melee_hud_index(kind);
    if (hud < 0 && kind >= 0 && kind < SM_ARRAY_COUNT(kMeleeFighters)) {
        const char *nm = kMeleeFighters[kind].name;
        hud = !strcmp(nm, "seak") ? 0x12 : !strcmp(nm, "nana") ? 0x0E : 26;
    }
    if (!md || hud < 0) return false;
    DataAddr sm = melee_dat_root(&md->d, "DmgMrk_scene_models");
    DataAddr desc = sm ? R32(&md->a, sm) : 0;
    DataAddr joint = desc ? R32(&md->a, desc) : 0, mats = desc ? R32(&md->a, desc + 0x8) : 0;
    DataAddr mat0 = mats ? R32(&md->a, mats) : 0;
    return joint && hsd_joint_image(&md->a, joint, mat0, 1, -1, (f32)hud + 0.5F, out);
}

bool melee_stock_icon_load(s32 kind, s32 costume, RmImage *out)
{
    memset(out, 0, sizeof *out);
    if (costume < 0 || costume >= melee_costume_count(kind)) costume = 0;
    MenuDat *md = menu_dat(&s_ifall, "IfAll.usd");
    if (!md) md = menu_dat(&s_ifall, "IfAll.dat");
    // ref: gm_1601.c:gm_80168B34: hud index + 30 * costume; Sheik (a transformed Zelda) 0x19,
    // Nana as Popo
    s32 hud = melee_hud_index(kind);
    if (kind >= 0 && kind < SM_ARRAY_COUNT(kMeleeFighters)) {
        if (!strcmp(kMeleeFighters[kind].name, "seak")) hud = 0x19;
        else if (!strcmp(kMeleeFighters[kind].name, "nana")) hud = 0x0E;
    }
    if (!md || hud < 0) return false;
    f32 frame = (f32)(hud + 30 * costume);
    DataAddr sm = melee_dat_root(&md->d, "Stc_scemdls");
    DataAddr desc = R32(&md->a, sm);   // DynamicModelDesc* [0]
    DataAddr joint = R32(&md->a, desc), mats = R32(&md->a, desc + 0x8);
    DataAddr mat0 = mats ? R32(&md->a, mats) : 0;
    return joint && hsd_joint_image(&md->a, joint, mat0, 1, -1, frame, out);
}
