// brawl_model.c — see brawl_model.h. Render-side: libm allowed, never linked into the sim.
#include "brawl_model.h"
#include "sm_envonce.h"
#include "brawl_kcopy.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "brawl_anim.h"
#include "sm_lock.h"
#include "brawl_arc.h"
#include "brawl_fighter.h"
#include "brawl_entry.h"
#include "brawl_enemy.h"
#include "brawl_files.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_ground.h"
#include "brawl_hair.h"
#include "brawl_script.h"
#include "brawl_skel.h"
#include "brawl_stage.h"
#include "gen/brawl_data.h"
#include "sm_be.h"
#include "sm_hit.h"
#include "sm_script.h"

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1e3 + (f64)ts.tv_nsec * 1e-6;
}

static const BrawlFighterFiles *files_of(s32 kind)
{
    if (kind >= BRAWL_KIND_COPY) return brawl_kcopy_files(kind);   // Kirby's copy resources (hats)
    if (kind == BRAWL_KIND_NANA) kind = 0x0F;   // Nana ships in Popo's files (brawl_fighters.h)
    return brawl_fighter_by_kind(kind);
}

// A costume file's bytes (.pac, else .pcs), or NULL.
static u8 *read_costume(const BrawlFighterFiles *ff, s32 file, u32 *size, char *path, size_t pathlen)
{
    const BrawlFs *fs = brawl_fs();
    if (!fs || !ff) return NULL;
    static const char *const ext[2] = { "pac", "pcs" };
    for (int e = 0; e < 2; e++) {
        snprintf(path, pathlen, "fighter/%s/Fit%s%02d.%s", ff->dir, ff->pac, (int)file, ext[e]);
        u8 *f = brawl_fs_read(fs, path, size);
        if (f) return f;
    }
    return NULL;
}

// Mr. Game & Watch's colours are not costume files: the select screen's table lists six (files 0, 1, 4, 3, 2, 5) and
// only FitGameWatch00 exists; a colour is the frame of that file's CLR0 FitGameWatchColorAnim numbered as the costume's
// file (frames 0..5: black, red, green, navy, yellow, cyan; his sausage takes ftOwner::getFighterColor as its
// soAnimObj::setFrame, m107 wnGameWatchSausage::activate). Game frames of select-screen colours 0..5 show black, red,
// yellow, navy, green, cyan. claim brawl.gnw.colours
static bool gw_colours(const BrawlFighterFiles *ff) { return ff && ff->kind == 0x12; }

static bool costume_exists(const BrawlFighterFiles *ff, s32 file)
{
    const BrawlFs *fs = brawl_fs();
    if (!fs) return false;
    if (gw_colours(ff) && file > 0 && file < 6) file = 0;
    char path[160];
    static const char *const ext[2] = { "pac", "pcs" };
    for (int e = 0; e < 2; e++) {
        snprintf(path, sizeof path, "fighter/%s/Fit%s%02d.%s", ff->dir, ff->pac, (int)file, ext[e]);
        if (brawl_fs_exists(fs, path)) return true;
    }
    return false;
}

// The select screen's costume -> file table, read from the executable: muMenu::getFighterColorFileNo
// (0x800AF93C, BrawlFuncMap.map) is `lis r5, T@ha; ...; addi r5, r5, T@l; ...; lwz r3, 8(char*16 +
// T); ...; lbz r3, 1(r3 + costume*2)`: T holds 16 bytes per menu character kind, +8 a list of {colour,
// file number} pairs ended by colour 0x0C (BrawlCrate's "masquerade" format; claim
// brawl.art.costume-order). The menu character kinds by ftKind (the table's own order, checked by its
// costume counts: Pikachu 4, Wario 12, the Pokemon Trainer's four 5 each):
static const s8 kCharKind[0x30] = {
    0, 1, 2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,   // Mario .. Popo
    16, 17, 18, 19, 20, 21, 22, 23, 4, 24, 25, 26, 27, 28, 29, 30,   // Nana .. Fushigisou (ZSS 0x18 -> 4)
    31, 32, 33, 34, -1, 35, -1, -1, -1, 36, -1, -1, 37, -1, 38, 39,  // Dedede .. Sonic
};
#define BRAWL_CHAR_KINDS 40
static struct { bool tried, ok; u8 n[BRAWL_CHAR_KINDS]; u8 file[BRAWL_CHAR_KINDS][16]; } s_masq;

static void masq_load(void)
{
    if (s_masq.tried) return;
    s_masq.tried = true;
    const BrawlFs *fs = brawl_fs();
    if (!fs || !fs->disc) return;
    u32 size;
    u8 *dol = brawl_fs_read_dol(fs, &size);
    if (!dol || size < 0x100) {
        free(dol);
        return;
    }
    // address -> DOL bytes
#define DOL_AT(addr, n, out)                                                                                          \
    do {                                                                                                              \
        out = NULL;                                                                                                   \
        for (int s_ = 0; s_ < 18 && !out; s_++) {                                                                     \
            u32 o_ = be_u32(dol + 4 * s_), a_ = be_u32(dol + 0x48 + 4 * s_), z_ = be_u32(dol + 0x90 + 4 * s_);         \
            if (o_ && (addr) >= a_ && (u64)(addr) + (n) <= (u64)a_ + z_ && (u64)o_ + z_ <= size) out = dol + o_ + ((addr) - a_); \
        }                                                                                                             \
    } while (0)
    const u8 *fn;
    DOL_AT(0x800AF93Cu, 0x24u, fn);
    u32 hi = fn ? be_u32(fn) : 0, lo = fn ? be_u32(fn + 8) : 0;
    if ((hi >> 16) == 0x3CA0 && (lo >> 16) == 0x38A5) {
        u32 t = (hi << 16) + (u32)(s32)(s16)(lo & 0xFFFF);
        for (u32 k = 0; k < BRAWL_CHAR_KINDS; k++) {
            const u8 *e, *l;
            DOL_AT(t + 16 * k, 16u, e);
            if (!e) break;
            u32 lp = be_u32(e + 8);
            for (u32 j = 0; j < 16; j++) {
                DOL_AT(lp + 2 * j, 2u, l);
                if (!l || l[0] == 0x0C) break;
                s_masq.file[k][s_masq.n[k]++] = l[1];
            }
        }
        s_masq.ok = true;
    }
#undef DOL_AT
    free(dol);
}

// The costume files in number order (the fallback without the executable). Mod fighters may hold over a
// hundred files (their BrawlEx costume sets: 00..05, 20..25, 30..35 ...): scanned up to 99.
#define BRAWL_COSTUME_MAX 64
static s32 costume_files(const BrawlFighterFiles *ff, s32 *files, s32 max, s32 limit)
{
    s32 n = 0;
    for (s32 f = 0; f < limit && n < max; f++)
        if (costume_exists(ff, f)) files[n++] = f;
    return n;
}

// Each kind's list, kept once worked out (costume_exists opens up to 32 files a kind: on Windows, against an extracted folder on another
// drive, the select screen's count of every fighter took seconds on the main thread). Kept per open game: another disc starts over.
static struct { const void *disc; u64 source; bool known[0x100]; u8 n[0x100]; s8 file[0x100][BRAWL_COSTUME_MAX]; } s_cl;

static s32 costume_list_scan(s32 kind, s32 *files);

static s32 costume_list(s32 kind, s32 *files)
{
    const BrawlFs *fs = brawl_fs();
    if (!fs || !fs->disc || kind < 0 || kind >= 0x100) return costume_list_scan(kind, files);
    sm_lock(SM_GAME_BRAWL);
    const u64 src = brawl_fs_source(fs);
    if (s_cl.disc != (const void *)fs->disc || s_cl.source != src) memset(&s_cl, 0, sizeof s_cl), s_cl.disc = fs->disc, s_cl.source = src;
    if (!s_cl.known[kind]) {
        s32 f[BRAWL_COSTUME_MAX];
        const s32 n = costume_list_scan(kind, f);
        s_cl.n[kind] = (u8)n;
        for (s32 i = 0; i < n; i++) s_cl.file[kind][i] = (s8)f[i];
        s_cl.known[kind] = true;
    }
    const s32 n = s_cl.n[kind];
    for (s32 i = 0; i < n; i++) files[i] = s_cl.file[kind][i];
    sm_unlock(SM_GAME_BRAWL);
    return n;
}

static s32 costume_list_scan(s32 kind, s32 *files)
{
    const BrawlFighterFiles *ff = files_of(kind);
    if (!ff) return 0;
    if (ff->mod) return costume_files(ff, files, BRAWL_COSTUME_MAX, 100);
    masq_load();
    s32 ck = kind >= 0 && kind < 0x30 ? kCharKind[kind] : -1;
    if (s_masq.ok && ck >= 0 && s_masq.n[ck]) {
        s32 n = 0;
        for (u32 j = 0; j < s_masq.n[ck]; j++)
            if (costume_exists(ff, s_masq.file[ck][j])) files[n++] = s_masq.file[ck][j];
        return n;
    }
    return costume_files(ff, files, BRAWL_COSTUME_MAX, 16);
}

s32 brawl_costume_file(s32 kind, s32 costume)
{
    s32 files[BRAWL_COSTUME_MAX];
    s32 n = costume_list(kind, files);
    return costume >= 0 && costume < n ? files[costume] : -1;
}

s32 brawl_gw_colour(s32 kind, s32 costume)
{
    const s32 f = kind == 0x12 ? brawl_costume_file(kind, costume) : 0;   // (gw_colours)
    return f > 0 && f < 6 ? f : 0;
}

s32 brawl_costume_count(s32 kind)
{
    s32 files[BRAWL_COSTUME_MAX];
    return costume_list(kind, files);
}

// Every BRRES child of an ARC (one level of nested ARCs too), decompressed; owned buffers kept.
typedef struct BresList {
    BrawlBres b[160];
    s16 type[160], index[160];
    u8 group[160];
    u32 n;
    u8 *owned[256];
    u32 nowned;
    BrawlArc arcs[16];
    u32 narcs;
} BresList;

static void bres_collect(BresList *l, BrawlArc *a, int depth)
{
    for (u32 i = 0; i < a->nchildren && l->n < 160; i++) {
        u8 *own = NULL;
        u32 sz;
        const u8 *b = brawl_arc_child_bytes(a, i, &sz, &own);
        if (own && l->nowned < 256) l->owned[l->nowned++] = own;
        if (!b) continue;
        if (!memcmp(b, "bres", 4)) {
            if (brawl_bres_open(&l->b[l->n], b, sz)) {
                l->type[l->n] = a->child[i].type;
                l->index[l->n] = a->child[i].index;
                l->group[l->n] = a->child[i].group;
                l->n++;
            }
        } else if (!memcmp(b, "ARC", 3) && depth < 1 && l->narcs < 16) {
            BrawlArc *in = &l->arcs[l->narcs];
            if (brawl_arc_parse(b, sz, in)) {
                l->narcs++;
                bres_collect(l, in, depth + 1);
            }
        }
    }
}

static void bres_list_free(BresList *l)
{
    for (u32 i = 0; i < l->nowned; i++) free(l->owned[i]);
    for (u32 i = 0; i < l->narcs; i++) brawl_arc_free(&l->arcs[i]);
    memset(l, 0, sizeof *l);
}

// --- the moveset's model visibility and model-changer events ------------------------------------

static bool mv_in(const BrawlFighterData *f, DataAddr v, u32 n) { return v && brawl_moveset_contains(&f->ms, v, n); }
static u32 mv_u32(const DataArena *a, const BrawlFighterData *f, DataAddr v) { return mv_in(f, v, 4) ? be_u32(data_ptr(a, v)) : 0; }

// Data header word 1 (ref: brawllib_rs src/sakurai/fighter_data/mod.rs model_visibility; claim
// brawl.model.visibility): {references, switch count, defaults, default count}; a reference is a
// pointer to `switch count` lists {groups, count}; a group is a list {bones (s32), count}; a default
// is {switch, group}.
//
// Kirby's whole-model copies (copy >= 0: brawl_kcopy_whole_model's ordinal) take theirs from Kirby's data header +0x144 (an array of six, by the
// ordinal), in their own model's bone indices: ref m96:1c8a0 (Visibility.setData([[getData(5)+0x144]+4 * ordinal]); claim brawl.kirby.copy-model)
static void load_model_visibility(BrawlFighterModel *m, const DataArena *a, const BrawlFighterData *f, s32 copy)
{
    DataAddr mv = f->hdr[BRAWL_FTDATA_MODEL_VISIBILITY / 4];
    if (copy >= 0) {
        DataAddr tab = mv_u32(a, f, f->data + 0x144);   // (Kirby's own header word 81)
        mv = tab ? mv_u32(a, f, tab + 4 * (u32)copy) : 0;
    }
    if (!mv_in(f, mv, 16)) return;
    DataAddr refs = mv_u32(a, f, mv), defs = mv_u32(a, f, mv + 8);
    u32 nsw = mv_u32(a, f, mv + 4), ndef = mv_u32(a, f, mv + 12);
    if (!refs || nsw > 64 || ndef > 64) return;
    // The references are the valid pointers of the reference list, ending at a 0xFADEF00D sentinel or the
    // defaults next to it (Tails: two references then 0xFADEF00D; `defs` lies elsewhere in the data, so
    // the old refs..defs pointer difference read garbage references).
    u32 nref = 0;
    while (nref < 8) {
        DataAddr rp = mv_u32(a, f, refs + 4 * nref);
        if (!rp || !mv_in(f, rp, 8)) break;
        nref++;
    }
    m->vis_nref = nref;
    m->vis_nswitch = nsw;
    m->sw_first = calloc(nref * nsw + 1, sizeof *m->sw_first);
    m->sw_n = calloc(nref * nsw + 1, sizeof *m->sw_n);
    u32 ng = 0, capg = 0, nb = 0, capb = 0;
    for (u32 r = 0; r < nref; r++) {
        DataAddr sw = mv_u32(a, f, refs + 4 * r);
        for (u32 k = 0; k < nsw && sw; k++) {
            DataAddr gl = mv_u32(a, f, sw + 8 * k);
            u32 gn = mv_u32(a, f, sw + 8 * k + 4);
            if (gn > 64) gn = 0;
            m->sw_first[r * nsw + k] = ng;
            m->sw_n[r * nsw + k] = gn;
            for (u32 g = 0; g < gn; g++) {
                DataAddr bl = mv_u32(a, f, gl + 8 * g);
                u32 bn = mv_u32(a, f, gl + 8 * g + 4);
                if (bn > 256) bn = 0;
                if (ng == capg) {
                    capg = capg ? capg * 2 : 32;
                    m->grp_first = realloc(m->grp_first, sizeof *m->grp_first * capg);
                    m->grp_n = realloc(m->grp_n, sizeof *m->grp_n * capg);
                }
                m->grp_first[ng] = nb;
                m->grp_n[ng] = 0;
                for (u32 b = 0; b < bn; b++) {
                    if (!mv_in(f, bl + 4 * b, 4)) break;
                    if (nb == capb) {
                        capb = capb ? capb * 2 : 64;
                        m->grp_bone = realloc(m->grp_bone, sizeof *m->grp_bone * capb);
                    }
                    // bone ids >= 400 are the model's own index + 400 (brawl_node; Kirby, Wario)
                    s32 id = (s32)mv_u32(a, f, bl + 4 * b);
                    m->grp_bone[nb++] = (s16)(id >= 400 ? id - 400 : id);
                    m->grp_n[ng]++;
                }
                ng++;
            }
        }
    }
    // Defaults: every switch hides its other groups, then every switch shows its default group (ref:
    // BrawlCrate MoveDefModelVisibilityNode's reset, two passes over all switches). Reference r names
    // bones of the fighter's model r, 0 the main model, 1 the shadow model (costume ARC index 10; claim
    // brawl.model.visibility-ref): only reference 0 applies to the model drawn. Applying reference 1 by
    // bone id hid Ness's head (its id 3 is the shadow model's bat, the main model's HeadM). The events
    // name a switch, which is the same on every model: 0B 01 is setStatusDefault, not "reference 1".
    s32 dflt[64];
    for (u32 k = 0; k < nsw; k++) dflt[k] = -1;
    for (u32 i = 0; i < ndef; i++) {
        u32 k = mv_u32(a, f, defs + 8 * i), g = mv_u32(a, f, defs + 8 * i + 4);
        if (k < nsw) dflt[k] = (s32)g;
    }
    for (u32 k = 0; k < nsw; k++) m->vis_dflt[k] = (s8)(dflt[k] >= 0 && dflt[k] < 127 ? dflt[k] : -1);
    for (int pass = 0; pass < 2 && nref; pass++)
        for (u32 k = 0; k < nsw; k++) {
            u32 base = m->sw_first[k], gn = m->sw_n[k];
            for (u32 g = 0; g < gn; g++) {
                bool show = (s32)g == dflt[k];
                if (show != (pass == 1)) continue;
                for (u32 b = 0; b < m->grp_n[base + g]; b++) {
                    s16 bone = m->grp_bone[m->grp_first[base + g] + b];
                    if (bone >= 0 && (u32)bone < m->mdl.nbones) m->vis_rest[bone] = show;
                }
            }
        }
}

static f32 fbits(u32 w)
{
    f32 f;
    memcpy(&f, &w, 4);
    return f;
}

// Whether script word `pc` lies inside one of the n code ranges (lo, hi) an If / And / Or skips when false.
static bool in_cond(const u32 *lo, const u32 *hi, u32 n, u32 pc)
{
    for (u32 k = 0; k < n; k++)
        if (pc > lo[k] && pc < hi[k]) return true;
    return false;
}

// Walk a subaction's translated main script on the animation clock, collecting its model-changer
// events (0B00 / 0B01 reference, switch, group).

static void collect_events(BrawlFighterModel *m, const Script *sc, u32 *cap)
{
    if (!sc) return;
    u32 pc = 0, sp = 0, lsp = 0, ret[8], loop_pc[8], cond_lo[16], cond_hi[16], ncond = 0;   // (the code ranges an If / And / Or skips when false)
    s32 loop_n[8];
    bool ret_cond[8], in_call_cond = false;   // (a subroutine called from under an If is conditional throughout)
    f32 frame = 0.0F;
    for (int steps = 0; steps < 4096 && pc < sc->nwords && frame < 2000.0F; steps++) {
        u32 w = sc->words[pc], op = SM_SCRIPT_OP(w), n = SM_SCRIPT_NARGS(w);
        const u32 *a = &sc->words[pc + 1];
        if (pc + 1 + n > sc->nwords) break;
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
                if (*c == 0 || --*c > 0) next = loop_pc[lsp - 1];
                else lsp--;
            }
            break;
        case SOP_CALL:
            if (sp < 8) ret_cond[sp] = in_call_cond, in_call_cond = in_call_cond || in_cond(cond_lo, cond_hi, ncond, pc), ret[sp++] = next;
            next = a[0];
            break;
        case SOP_RETURN:
            if (!sp) return;
            next = ret[--sp];
            in_call_cond = ret_cond[sp];
            break;
        case SOP_GOTO: next = a[0]; break;
        case SOP_GAME:
            // a0 op, a1 raw event word, a2 target, then (type, value) pairs
            // (an If / And / Or: the walk takes every branch, so the events up to its false target are marked conditional; the fighter's drawn
            // state has the ones its scripts really ran (BrawlExt.vis_ev), brawl_model_parts_vis. Sonic's entrance and jumps show his yellow-eyed
            // model only `If LA-Bit 6`: taken as always, his eyes drew yellow rings over the green. Claim brawl.model.changer-cond)
            if (n >= 3 && (a[0] == BRAWL_SOP_IF || a[0] == BRAWL_SOP_AND || a[0] == BRAWL_SOP_OR) && a[2] > pc && ncond < 16) cond_lo[ncond] = pc, cond_hi[ncond++] = a[2];
            if (n >= 7 && a[0] == BRAWL_SOP_COSMETIC && ((a[1] >> 16) == 0x0B00 || (a[1] >> 16) == 0x0B01)) {
                if (m->nsubs && *cap == 0) {}
                u32 total = m->ev_first[m->nsubs - 1] + m->ev_n[m->nsubs - 1];
                if (total == *cap) {
                    *cap = *cap ? *cap * 2 : 32;
                    m->ev = realloc(m->ev, sizeof *m->ev * *cap);
                }
                m->ev[total] = (struct BrawlVisEvent){ frame, (u8)((a[1] >> 16) & 1), (u8)a[4], (u8)a[6], (u8)(in_call_cond || in_cond(cond_lo, cond_hi, ncond, pc)) };
                m->ev_n[m->nsubs - 1]++;
            }
            break;
        default: break;
        }
        pc = next;
    }
}

static const char *const kDemoAnim[BRAWL_DEMO_COUNT] = { "Win1", "Win1Wait", "Win2", "Win2Wait", "Win3", "Win3Wait",
                                                          "Lose", "Wait1", "AppealHiR", "AppealSR", "AppealLwR" };
// The taunts are found by subaction (the common numbering: up 0x1BC, side 0x1BE, down 0x1C0, each
// facing right; its left twin follows), since their animations' names vary: Mario's "AppealHi",
// Kirby's "AppealHiR". kDemoAnim names them when a moveset can't be read.
static const u32 kAppealSub[3] = { 0x1BC, 0x1BE, 0x1C0 };

// --- material animation (the eyes) ---------------------------------------------------------------
//
// Fighters animate their eyes with texture animations named after the motion, next to its CHR0 in the
// motion file (claim brawl.model.fighter-texanim): PAT0 texture swaps (Ness, Kirby, ...) or SRT0
// texture-matrix steps over an eye sheet (Mario, ...), on the eye materials; the blinks are keys of
// the wait motions' own. A motion without one shows the materials as the model has them. The costume
// file stays loaded for this (the MDL0 and the textures are read in place), and its texture keys are
// kept after the upload frees the RmModel.

struct BrawlFighterMatAnim {
    u8 *file;
    BrawlArc arc;
    BresList *bl;
    BrawlTexLib *tl;
    RmModel keys;                  // texture keys (no pixels), for brawl_mdl_material_at after the upload
    u32 n;                         // draws whose material some motion animates
    u32 *draw, *part;
    RmDraw *mat;
    BrawlFighterMats out;
    const u8 *egg_clr;             // Yoshi's shield egg's colour animation (the costume file's "...EggGuard" CLR0), NULL none
    u32 egg_bres;                  // the BRRES of `bl` it is in
};

static const char *const kTexAnimFolder[3] = { "AnmTexPat(NW4R)", "AnmTexSrt(NW4R)", "AnmClr(NW4R)" };

static void mdl_set_anims(BrawlMdl *md, const BrawlBres *b, const u8 *pat0, const u8 *srt0, const u8 *clr0)
{
    if (b) md->anm_file = *b;
    else memset(&md->anm_file, 0, sizeof md->anm_file);
    md->pat0 = pat0, md->srt0 = srt0, md->clr0 = clr0;
}

static void mat_anim_free(BrawlMdl *md, struct BrawlFighterMatAnim *a)
{
    bres_list_free(a->bl);
    free(a->bl);
    brawl_arc_free(&a->arc);
    free(a->file);
    free(a->tl);
    rm_free(&a->keys);
    free(a->draw);
    free(a->part);
    free(a->mat);
    free(a);
    // The MDL0's bytes are gone: clear its file pointers (bones, slots and draws are copies).
    md->m = NULL;
    memset(&md->file, 0, sizeof md->file);
    mdl_set_anims(md, NULL, NULL, NULL, NULL);
}

// Find the draws the motion file's motion-named texture animations reach and import the textures their
// PAT0s swap in (before the upload), keeping what evaluating them needs; else drop the costume file.
static void mat_anim_setup(BrawlFighterModel *m, struct BrawlFighterMatAnim *a)
{
    const BrawlMotionFile *mf = m->motion;
    BrawlMdl *md = &m->mdl;
    u8 *hit = calloc(md->ndraws ? md->ndraws : 1, 1);
    for (int k = 0; mf && k < 3; k++) {
        int cnt = brawl_bres_count(&mf->bres, kTexAnimFolder[k]);
        for (int i = 0; i < cnt; i++) {
            const char *name = NULL;
            u32 sz, cs;
            const u8 *f = brawl_bres_file(&mf->bres, kTexAnimFolder[k], i, &name, &sz);
            // a motion's own (Mario's "Dark" CLR0 and the Subspace cloak's SRT0 are not)
            if (!f || !name || !brawl_bres_find(&mf->bres, "AnmChr(NW4R)", name, &cs)) continue;
            mdl_set_anims(md, &mf->bres, k == 0 ? f : NULL, k == 1 ? f : NULL, k == 2 ? f : NULL);
            for (u32 d = 0; d < md->ndraws; d++)
                if (!hit[d] && md->draw[d].part >= 0 && brawl_mdl_material_animated(md, d)) hit[d] = 1, a->n++;
            if (k == 0) brawl_mdl_import_pat0_textures(md, &m->rm, a->tl);
        }
    }
    mdl_set_anims(md, NULL, NULL, NULL, NULL);
    // ref: m95:acec (ftYoshiStatusUniqProcessGuardOn::initStatus) makes an soAnimObj of the model's own type-4 file (the costume's "FitYoshi00EggGuard" CLR0)
    // and m95:aecc sets its frame to 100 x (1 - shield health / IC 3233) every frame of the guard: the egg darkens as the shield wears. claim brawl.yoshi.egg-darken
    for (u32 i = 0; i < a->bl->n && !a->egg_clr; i++) {
        u32 sz;
        const char *name = NULL;
        const u8 *f = brawl_bres_count(&a->bl->b[i], "AnmClr(NW4R)") ? brawl_bres_file(&a->bl->b[i], "AnmClr(NW4R)", 0, &name, &sz) : NULL;
        if (!f || !name || !strstr(name, "EggGuard")) continue;
        a->egg_clr = f, a->egg_bres = i;
        mdl_set_anims(md, &a->bl->b[i], NULL, NULL, f);
        for (u32 d = 0; d < md->ndraws; d++)
            if (!hit[d] && md->draw[d].part >= 0 && brawl_mdl_material_animated(md, d)) hit[d] = 1, a->n++;
        mdl_set_anims(md, NULL, NULL, NULL, NULL);
    }
    if (!a->n) {
        free(hit);
        mat_anim_free(md, a);
        return;
    }
    a->draw = malloc(sizeof *a->draw * a->n);
    a->part = malloc(sizeof *a->part * a->n);
    a->mat = malloc(sizeof *a->mat * a->n);
    u32 n = 0;
    for (u32 d = 0; d < md->ndraws; d++)
        if (hit[d]) a->draw[n++] = d;
    free(hit);
    rm_init(&a->keys);
    a->keys.nt = a->keys.capt = m->rm.nt;
    a->keys.t = calloc(m->rm.nt ? m->rm.nt : 1, sizeof *a->keys.t);
    for (u32 t = 0; t < m->rm.nt; t++) a->keys.t[t] = (RmTexture){ m->rm.t[t].w, m->rm.t[t].h, m->rm.t[t].key, NULL, 1 };
    m->mat_anim = a;
}

const BrawlFighterMats *brawl_model_materials(BrawlFighterModel *m, const char *anim, f32 frame)
{
    struct BrawlFighterMatAnim *a = m->mat_anim;
    const BrawlMotionFile *mf = m->motion;
    if (!a || !mf) return NULL;
    BrawlMdl *md = &m->mdl;
    const u8 *an[3] = { NULL, NULL, NULL };
    for (int k = 0; k < 3 && anim && anim[0]; k++) {
        u32 sz;
        an[k] = brawl_bres_find(&mf->bres, kTexAnimFolder[k], anim, &sz);
    }
    mdl_set_anims(md, &mf->bres, an[0], an[1], an[2]);
    u32 n = 0;
    for (u32 i = 0; i < a->n; i++)
        if (brawl_mdl_material_at(md, &a->keys, a->tl, a->draw[i], frame, &a->mat[n])) a->part[n++] = (u32)md->draw[a->draw[i]].part;
    mdl_set_anims(md, NULL, NULL, NULL, NULL);
    a->out = (BrawlFighterMats){ n, a->part, a->mat };
    return &a->out;
}

// Yoshi's shield egg at colour-animation frame `frame` (0 the plain egg, 100 the darkest): the parts and materials to set; NULL for a model without one
const BrawlFighterMats *brawl_model_egg_materials(BrawlFighterModel *m, f32 frame)
{
    struct BrawlFighterMatAnim *a = m->mat_anim;
    if (!a || !a->egg_clr) return NULL;
    BrawlMdl *md = &m->mdl;
    mdl_set_anims(md, &a->bl->b[a->egg_bres], NULL, NULL, a->egg_clr);
    u32 n = 0;
    for (u32 i = 0; i < a->n; i++)
        if (brawl_mdl_material_at(md, &a->keys, a->tl, a->draw[i], frame, &a->mat[n])) a->part[n++] = (u32)md->draw[a->draw[i]].part;
    mdl_set_anims(md, NULL, NULL, NULL, NULL);
    a->out = (BrawlFighterMats){ n, a->part, a->mat };
    return &a->out;
}

static bool fighter_model_load_bytes(BrawlFighterModel *m, const BrawlFs *fs, const BrawlFighterFiles *ff, s32 kind, s32 copy, s32 colour,
                                     const char *path, u8 *file, u32 size, char *err, size_t errlen);

bool brawl_fighter_model_load(BrawlFighterModel *m, s32 kind, s32 costume, char *err, size_t errlen)
{
    memset(m, 0, sizeof *m);
    const BrawlFighterFiles *ff = files_of(kind);
    if (!ff) {
        snprintf(err, errlen, "unknown fighter kind %d", (int)kind);
        return false;
    }
    if (!brawl_fs()) {
        snprintf(err, errlen, "the Brawl disc is not open");
        return false;
    }
    char path[96];
    // Kirby wearing a copy that replaces his whole model (brawl_kcopy_whole_model): the copy file's group 0 model (FitKirby<Name><costume>.pac, the costume
    // numbered as Kirby's own), with Kirby's moveset and motions (the same skeleton and material names: his eyes' pattern animations apply)
    const bool whole = kind >= BRAWL_KIND_COPY;
    s32 cf = brawl_costume_file(whole ? 0x05 : kind, costume);
    const s32 colour = !whole ? brawl_gw_colour(kind, costume) : 0;   // (his colours: frames of file 00's CLR0, gw_colours)
    u32 size;
    u8 *file = cf >= 0 ? read_costume(ff, gw_colours(ff) && !whole ? 0 : cf, &size, path, sizeof path) : NULL;
    if (!file) {
        snprintf(err, errlen, "no costume file for %s %d", ff->name, (int)costume);
        return false;
    }
    const s32 copy = whole ? brawl_kcopy_whole_model(brawl_kcopy_for_kind(kind & 0xFFF)) : -1;
    if (whole && copy < 0) {
        free(file);
        snprintf(err, errlen, "%s: not a whole-model copy", ff->name);
        return false;
    }
    bool ok = fighter_model_load_bytes(m, brawl_fs(), whole ? files_of(0x05) : ff, whole ? 0x05 : kind, copy, colour, path, file, size, err, errlen);
    m->costume = costume;
    return ok;
}

// The model in a costume file's bytes (taken over: freed here), with its moveset and motions from `fs`.
static bool fighter_model_load_bytes(BrawlFighterModel *m, const BrawlFs *fs, const BrawlFighterFiles *ff, s32 kind, s32 copy, s32 colour,
                                     const char *path, u8 *file, u32 size, char *err, size_t errlen)
{
    f64 t0 = now_ms();
    memset(m, 0, sizeof *m);
    m->kind = kind;
    m->costume = -1;
    m->transn = -1;
    m->neck = -1;
    rm_init(&m->rm);
    snprintf(m->file, sizeof m->file, "%s", path);
    BrawlArc arc;
    if (!brawl_arc_parse(file, size, &arc)) {
        free(file);
        snprintf(err, errlen, "%s: not an ARC", m->file);
        return false;
    }
    BresList *bl = calloc(1, sizeof *bl);
    bres_collect(bl, &arc, 0);
    // The model: type 2, group 0, index 0 (index 10 is the shadow model, group 1 the articles).
    s32 mi = -1;
    // (Nana: index 1 of Popo's file)
    s16 want = kind == BRAWL_KIND_NANA ? 1 : 0;
    for (u32 i = 0; i < bl->n && mi < 0; i++)
        if (bl->type[i] == 2 && bl->group[i] == 0 && bl->index[i] == want && brawl_bres_count(&bl->b[i], "3DModels(NW4R)")) mi = (s32)i;
    for (u32 i = 0; i < bl->n && mi < 0; i++)
        if (brawl_bres_count(&bl->b[i], "3DModels(NW4R)")) mi = (s32)i;
    bool ok = false;
    BrawlSkeleton bsk;
    memset(&bsk, 0, sizeof bsk);
    // The costume file stays loaded until the motion file says whether the model's materials are
    // animated (mat_anim_setup): their evaluation reads the MDL0 and the textures in place.
    struct BrawlFighterMatAnim *ma = calloc(1, sizeof *ma);
    ma->file = file;
    ma->arc = arc;
    ma->bl = bl;
    ma->tl = calloc(1, sizeof *ma->tl);
    if (mi >= 0) {
        const char *mname;
        u32 msize;
        const u8 *mdl = brawl_bres_file(&bl->b[mi], "3DModels(NW4R)", 0, &mname, &msize);
        for (u32 i = 0; i < bl->n; i++) brawl_texlib_add(ma->tl, &bl->b[i]);
        if (mdl && brawl_mdl_open(&m->mdl, &bl->b[mi], mdl, msize, err, errlen)) {
            // Mr. Game & Watch's materials take their colours from the costume file's own CLR0 (FitGameWatchColorAnim, one frame per colour): the black body (AGameWatch) and the
            // grey outline shell (the BrdXxxGameWatch materials, drawn behind the body; frame 0 is the default colour, the others his colours: gw_colours).
            // claims brawl.gnw.outline, brawl.gnw.colours
            if (kind == 0x12)
                for (u32 i = 0; i < bl->n; i++) {
                    const char *cn;
                    u32 cs;
                    const u8 *cf = brawl_bres_count(&bl->b[i], "AnmClr(NW4R)") ? brawl_bres_file(&bl->b[i], "AnmClr(NW4R)", 0, &cn, &cs) : NULL;
                    if (!cf || !cn || strcmp(cn, "FitGameWatchColorAnim")) continue;
                    mdl_set_anims(&m->mdl, &bl->b[i], NULL, NULL, cf);
                    m->mdl.clr_size = cs;
                    m->mdl.clr_frame = (f32)colour;
                    break;
                }
            ok = brawl_mdl_import(&m->mdl, &m->rm, ma->tl);
            if (ok && m->mdl.has_morph) {   // the shape-key morph's steps as models of their own (claim brawl.wario.belly-morph)
                BrawlMdlStats st = m->mdl.st;
                u32 ntn = m->mdl.ntexname;
                Vec3 bmin = m->mdl.bmin, bmax = m->mdl.bmax;
                for (u32 k = 0; k < 3; k++) {
                    m->mdl.morph_w = (f32)(k + 1) / 3.0F;
                    rm_init(&m->morph[k]);
                    if (!brawl_mdl_import(&m->mdl, &m->morph[k], ma->tl)) {
                        rm_free(&m->morph[k]);
                        break;
                    }
                    m->nmorph = k + 1;
                }
                m->mdl.morph_w = 0.0F;
                m->mdl.st = st, m->mdl.ntexname = ntn, m->mdl.bmin = bmin, m->mdl.bmax = bmax;
            }
            if (kind == 0x12) mdl_set_anims(&m->mdl, NULL, NULL, NULL, NULL);
            brawl_skeleton_load(&bl->b[mi], NULL, &bsk);
        }
    } else {
        snprintf(err, errlen, "%s: no model", m->file);
    }
    if (!ok) {
        mat_anim_free(&m->mdl, ma);
        brawl_skeleton_free(&bsk);
        brawl_fighter_model_free(m);
        return false;
    }
    u32 nd = m->mdl.ndraws, nb = m->mdl.nbones;
    m->vis_part = malloc(sizeof *m->vis_part * (nd ? nd : 1));
    m->vis_node = malloc(sizeof *m->vis_node * (nd ? nd : 1));
    m->vis_rest = malloc(nb ? nb : 1);
    for (u32 i = 0; i < nd; i++) {
        m->vis_part[i] = (u32)m->mdl.draw[i].part;
        m->vis_node[i] = m->mdl.draw[i].vis;
    }
    for (u32 i = 0; i < nb; i++) m->vis_rest[i] = (m->mdl.bone[i].flags & 0x100) != 0;
    for (int d = 0; d < BRAWL_DEMO_COUNT; d++) {
        m->demo_sub[d] = -1;
        snprintf(m->demo_anim[d], sizeof m->demo_anim[0], "%s", kDemoAnim[d]);
    }
    // The moveset: model visibility, model-changer events, the demo motions' subactions.
    {
        char mpath[160];
        snprintf(mpath, sizeof mpath, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
        u32 psize = 0;
        u8 *pac = brawl_fs_read(fs, mpath, &psize);
        DataArena ar;
        data_arena_init(&ar, psize * 2 + (1u << 20));
        BrawlFighterData fd;
        if (pac && brawl_fighter_load(&ar, pac, psize, &fd)) {
            if (kind == BRAWL_KIND_NANA && fd.sub_tab[0]) fd.use_sub = true;   // (her own copy of the scripts, as brawl_match.c reads them: claim brawl.nana.scripts)
            load_model_visibility(m, &ar, &fd, copy);
            m->nsubs = fd.nsubactions;
            m->sub_anim = calloc(m->nsubs + 1, sizeof *m->sub_anim);
            m->ev_first = calloc(m->nsubs + 1, sizeof *m->ev_first);
            m->ev_n = calloc(m->nsubs + 1, sizeof *m->ev_n);
            u32 cap = 0;
            BrawlScriptCtx ctx = { &ar, &fd.ms, NULL, NULL, "", 0 };
            for (u32 i = 0; i < m->nsubs; i++) {
                u32 total = i ? m->ev_first[i - 1] + m->ev_n[i - 1] : 0;
                m->ev_first[i] = total;
                u32 saved = m->nsubs;
                m->nsubs = i + 1;   // collect_events appends to the last subaction
                // the main thread and the others: Mario's side taunt takes his hat off (Model Changer 1) from its "other" thread (claim brawl.model.changer-threads)
                for (int th = 0; th < 4; th++) {
                    DataAddr entry = brawl_subaction_script(&ar, &fd, i, th == 0 ? 0 : th == 1 ? 3 : th == 2 ? 1 : 2);
                    BrawlScriptDiag diag;
                    memset(&diag, 0, sizeof diag);
                    const Script *sc = entry ? brawl_script_translate(&ctx, entry, "", &diag) : NULL;
                    if (sc && diag.op_count[BRAWL_SOP_COSMETIC]) collect_events(m, sc, &cap);
                    if (sc) brawl_script_free(sc);
                }
                // (by frame, stable: brawl_model_parts stops at the first event past the frame)
                for (u32 a = 1; a < m->ev_n[i]; a++)
                    for (u32 b = a; b > 0 && m->ev[m->ev_first[i] + b - 1].frame > m->ev[m->ev_first[i] + b].frame; b--) {
                        struct BrawlVisEvent t = m->ev[m->ev_first[i] + b];
                        m->ev[m->ev_first[i] + b] = m->ev[m->ev_first[i] + b - 1];
                        m->ev[m->ev_first[i] + b - 1] = t;
                    }
                m->nsubs = saved;
                const char *an = brawl_subaction_anim(&ar, &fd, i);
                snprintf(m->sub_anim[i], sizeof m->sub_anim[i], "%s", an ? an : "");
                for (int d = 0; d < BRAWL_DEMO_APPEAL_HI; d++) {
                    // Nana's results motions are her own subactions, "<name>Nana" (Popo's file: Win1Nana .. LoseNana, 0x1EC..0x1F1, her side of
                    // the pair's poses: made on his place, the two meet for the high five); Popo's plain one where she has none (Win1Wait). Claim
                    // brawl.popo.nana-demo.
                    char nana[40];
                    snprintf(nana, sizeof nana, "%sNana", kDemoAnim[d]);
                    if (kind == BRAWL_KIND_NANA && !strcmp(an, nana)) {
                        m->demo_sub[d] = (s32)i;
                        snprintf(m->demo_anim[d], sizeof m->demo_anim[0], "%s", nana);
                    } else if (m->demo_sub[d] < 0 && !strcmp(an, kDemoAnim[d])) {
                        m->demo_sub[d] = (s32)i;
                    }
                }
                for (int k = 0; k < 3; k++)
                    if (i == kAppealSub[k] && an[0]) {
                        m->demo_sub[BRAWL_DEMO_APPEAL_HI + k] = (s32)i;
                        snprintf(m->demo_anim[BRAWL_DEMO_APPEAL_HI + k], sizeof m->demo_anim[0], "%s", an);
                    }
            }
            brawl_fighter_free(&fd);
        }
        data_arena_free(&ar);
        free(pac);
    }
    // Rest bounds: the draws visible at a subaction's start.
    m->rest_min = (Vec3){ 1e30F, 1e30F, 1e30F };
    m->rest_max = (Vec3){ -1e30F, -1e30F, -1e30F };
    for (u32 i = 0; i < nd; i++) {
        const BrawlMdlDraw *dc = &m->mdl.draw[i];
        if (dc->part < 0 || (dc->vis < nb && !m->vis_rest[dc->vis]) || dc->bmin.x > dc->bmax.x) continue;
        for (int c = 0; c < 3; c++) {
            if ((&dc->bmin.x)[c] < (&m->rest_min.x)[c]) (&m->rest_min.x)[c] = (&dc->bmin.x)[c];
            if ((&dc->bmax.x)[c] > (&m->rest_max.x)[c]) (&m->rest_max.x)[c] = (&dc->bmax.x)[c];
        }
    }
    if (m->rest_min.x > m->rest_max.x) m->rest_min = m->mdl.bmin, m->rest_max = m->mdl.bmax;
    // Core skeleton (demo poses) and the motion file (VIS0, demo clips).
    if (bsk.nbones) {
        m->skel = brawl_skeleton_core(&bsk);
        m->transn = (s16)bsk.trans_n;
        char(*nm)[48] = calloc(bsk.nbones, sizeof *nm);   // (the wide rule's neck: NeckN by name, else the rest pose's shape)
        for (u32 i = 0; nm && i < bsk.nbones; i++) memcpy(nm[i], bsk.bone[i].name, sizeof nm[i]);
        m->neck = brawl_skel_find_neck(&m->skel, m->transn, nm);
        free(nm);
    }
    BrawlMotionFile *mf = calloc(1, sizeof *mf);
    if (brawl_motion_open(fs, ff, mf)) {
        m->motion = mf;
        for (int d = 0; d < BRAWL_DEMO_COUNT; d++) {
            u32 cs;
            const u8 *c = brawl_motion_chr0(mf, m->demo_anim[d], &cs);
            BrawlClipInfo info;
            if (c && bsk.nbones) m->demo[d] = brawl_clip_load(&mf->bres, c, cs, &bsk, &info);
        }
    } else {
        free(mf);
    }
    mat_anim_setup(m, ma);
    m->hair = brawl_hair_desc_load(fs, ff, &m->mdl);   // after the motion file: both read the fighter's archives
    m->bskel = malloc(sizeof *m->bskel);   // (kept: brawl_motion_clip decodes against it)
    *m->bskel = bsk;
    m->load_ms = (f32)(now_ms() - t0);
    return true;
}

void brawl_fighter_model_free(BrawlFighterModel *m)
{
    brawl_hair_desc_free(m->hair);
    if (m->mat_anim) mat_anim_free(&m->mdl, m->mat_anim);
    rm_free(&m->rm);
    for (u32 k = 0; k < m->nmorph; k++) rm_free(&m->morph[k]);
    brawl_mdl_close(&m->mdl);
    free(m->vis_part);
    free(m->vis_node);
    free(m->vis_rest);
    free(m->sw_first);
    free(m->sw_n);
    free(m->grp_first);
    free(m->grp_n);
    free(m->grp_bone);
    free(m->ev_first);
    free(m->ev_n);
    free(m->ev);
    for (int d = 0; d < BRAWL_DEMO_COUNT; d++)
        if (m->demo[d]) brawl_clip_free(m->demo[d]);
    for (s32 i = 0; m->mclip && i < brawl_model_motion_count(m); i++)
        if (m->mclip[i]) brawl_clip_free(m->mclip[i]);
    free(m->mclip);
    free(m->mbad);
    free(m->sub_anim);
    if (m->bskel) {
        brawl_skeleton_free(m->bskel);
        free(m->bskel);
    }
    if (m->motion) {
        brawl_motion_close(m->motion);
        free(m->motion);
    }
    free((void *)m->skel.parent);
    free((void *)m->skel.rest_translate);
    free((void *)m->skel.rest_rotate);
    free((void *)m->skel.rest_scale);
    memset(m, 0, sizeof *m);
}

// --- visibility ----------------------------------------------------------------------------------

static void vis_switch(const BrawlFighterModel *m, u32 ref, u32 sw, u32 grp, u8 *vis)
{
    u32 nb = m->mdl.nbones;
    if (ref >= m->vis_nref || sw >= m->vis_nswitch) return;
    u32 base = m->sw_first[ref * m->vis_nswitch + sw], gn = m->sw_n[ref * m->vis_nswitch + sw];
    // (Dedede's Jet Hammer, Model Changer switch 2 group 1: the empty group hides the hammer, which the game replaces with the rocket-hammer model of his Etc file (FitDedede_JetHammerA/B,
    // not drawn here): the plain hammer stays. Divergence brawl.dedede.jet-model)
    for (int pass = 0; pass < 2; pass++)
        for (u32 g = 0; g < gn; g++) {
            bool show = g == grp;
            if (show != (pass == 1)) continue;
            for (u32 b = 0; b < m->grp_n[base + g]; b++) {
                s16 bone = m->grp_bone[m->grp_first[base + g] + b];
                if (bone >= 0 && (u32)bone < nb) vis[bone] = show;
            }
        }
}

u32 brawl_model_parts(const BrawlFighterModel *m, s32 sub, const char *anim, f32 frame, u32 *parts)
{
    return brawl_model_parts_sw1(m, sub, anim, frame, 0, parts);
}

u32 brawl_model_parts_sw1(const BrawlFighterModel *m, s32 sub, const char *anim, f32 frame, u32 sw1, u32 *parts)
{
    return brawl_model_parts_vis(m, sub, anim, frame, sw1, NULL, parts);
}

// Whether the motion `anim`'s CHR0 carries a scale track on the bone named `bone` (F_HAS_SCALE, a
// CHR0 node flag; the node records of brawl_anim.c's reader).
static bool chr0_scales_bone(const BrawlMotionFile *mf, const char *anim, const char *bone)
{
    u32 size = 0;
    const u8 *p = mf && anim && anim[0] ? brawl_motion_chr0(mf, anim, &size) : NULL;
    if (!p || size < 0x28 || memcmp(p, "CHR0", 4)) return false;
    const u8 *end = p + size, *dict = p + be_s32(p + 0x10);
    if (dict < p || dict + 8 > end) return false;
    const u8 *slo = mf->bres.p, *shi = mf->bres.p + mf->bres.size;
    u32 n = be_u32(dict + 4);
    for (u32 i = 1; i <= n; i++) {
        const u8 *e = dict + 8 + 16 * i;
        if (e + 16 > end) break;
        const u8 *name = dict + be_s32(e + 8), *node = dict + be_s32(e + 12);
        if (name < slo || name >= shi || node < p || node + 8 > end) continue;
        if (!strcmp((const char *)name, bone)) return (be_u32(node + 4) & (1u << 22)) != 0;
    }
    return false;
}

u32 brawl_model_parts_vis(const BrawlFighterModel *m, s32 sub, const char *anim, f32 frame, u32 sw1, const u8 *vis_ev, u32 *parts)
{
    return brawl_model_parts_vis_world(m, sub, anim, frame, sw1, vis_ev, NULL, parts);
}

u32 brawl_model_parts_vis_world(const BrawlFighterModel *m, s32 sub, const char *anim, f32 frame, u32 sw1, const u8 *vis_ev,
                                const RmMtx34 *world, u32 *parts)
{
    u32 nb = m->mdl.nbones;
    const BrawlMotionFile *mf = m->motion;
    u8 visbuf[1024], *vis = nb <= sizeof visbuf ? visbuf : malloc(nb);
    memcpy(vis, m->vis_rest, nb);
    for (u32 s = 0; vis_ev && s < 8; s++)
        if (vis_ev[s]) vis_switch(m, 0, s, vis_ev[s] - 1u, vis);
    if (sw1) vis_switch(m, 0, 1, sw1 - 1, vis);
    // model-changer events up to the frame
    if (sub >= 0 && (u32)sub < m->nsubs) {
        for (u32 i = 0; i < m->ev_n[sub]; i++) {
            const struct BrawlVisEvent *e = &m->ev[m->ev_first[sub] + i];
            if (e->frame > frame) break;
            // (0B 00 and 0B 01 both set the switch; reference 0 holds the drawn model's groups. A conditional one: the scripts' own run says whether it
            // happened, vis_ev)
            if (e->sw >= m->vis_nswitch || (e->cond && vis_ev)) continue;
            u32 base = m->sw_first[e->sw], gn = m->sw_n[e->sw];
            for (int pass = 0; pass < 2; pass++)
                for (u32 g = 0; g < gn; g++) {
                    bool show = g == e->grp;
                    if (show != (pass == 1)) continue;
                    for (u32 b = 0; b < m->grp_n[base + g]; b++) {
                        s16 bone = m->grp_bone[m->grp_first[base + g] + b];
                        if (bone >= 0 && (u32)bone < nb) vis[bone] = show;
                    }
                }
        }
    }
    if (mf && anim && anim[0]) {
        u32 vs;
        const u8 *v = brawl_bres_find(&mf->bres, "AnmVis(NW4R)", anim, &vs);
        if (v) brawl_mdl_vis0_apply(&mf->bres, v, vs, &m->mdl, frame, vis);
    }
    // A ball model changer (switch 1) hides the eye nodes while the head is still drawn whole and the
    // motion then collapses the head with a scale on the neck: Tails's JumpF sets switch 1 group 1
    // (SphereM) at frame 0, its CHR0 scales NeckN to 0 from frame 3, and the eye meshes that the
    // switch hides ride the head bones (drawn at rest with it). The reference REX (0 and the 0½ revamp)
    // shows Tails's face, eyes included, in the ball's first frames and the plain ball once the head is
    // gone; hiding the eyes at frame 0 left black sockets in the face for those frames. Keep the eye
    // draws of such a model while the neck is still full size (the collapsed head takes them with it).
    // Sonic's ball shares the switch but not the neck scale (his head stays put inside the sphere): no
    // CHR0 scale track, no change.
    bool eye_follows_head = false;
    if (world && anim && anim[0]) {
        s32 neck = brawl_mdl_find_bone(&m->mdl, "NeckN");
        if (neck < 0) neck = brawl_mdl_find_bone(&m->mdl, "HeadN");
        if (neck >= 0 && (u32)neck < nb && chr0_scales_bone(mf, anim, m->mdl.bone[neck].name)) {
            const RmMtx34 *wm = &world[neck];
            f32 sx = wm->m[0][0], sy = wm->m[1][0], sz = wm->m[2][0];
            eye_follows_head = sqrtf(sx * sx + sy * sy + sz * sz) > 0.5F;
        }
    }
    u32 n = 0;
    for (u32 i = 0; i < m->mdl.ndraws; i++) {
        if ((s32)m->vis_part[i] < 0) continue;
        u32 node = m->vis_node[i];
        if (node < nb && !vis[node]) {
            if (!(eye_follows_head && !strncmp(m->mdl.draw[i].mat_name, "Eye", 3))) continue;
        }
        parts[n++] = m->vis_part[i];
    }
    if (vis != visbuf) free(vis);
    return n;
}

void brawl_model_palette(const BrawlFighterModel *m, const RmMtx34 *world, Mat43 *pal) { brawl_mdl_palette(&m->mdl, world, pal); }

// --- demo poses ----------------------------------------------------------------------------------

f32 brawl_demo_length(const BrawlFighterModel *m, s32 demo)
{
    return demo >= 0 && demo < BRAWL_DEMO_COUNT && m->demo[demo] ? m->demo[demo]->length : 0.0F;
}

// brawl_skel_pose_clip's arithmetic for skeletons past the sim's SM_MAX_BONES (models of variants), on heap buffers. Render-side only: a fighter with that many bones never reaches
// the sim (brawl_match.c refuses it).
static void pose_clip_any(const Skeleton *sk, const Clip *cl, f32 frame, s16 transn, bool keep_transn_rest,
                          const Mat43 *root, Mat43 *out)
{
    u32 n = sk->njoints;
    BonePose *b = malloc(sizeof *b * n);
    u8 *done = calloc(n, 1);
    anim_pose_rest(sk, b);
    if (cl) anim_pose_apply(cl, frame, b, (u16)n);
    if (keep_transn_rest && transn >= 0 && (u32)transn < n) b[transn].t = sk->rest_translate[transn];
    for (u32 left = n, pass = 0; left && pass < n; pass++)
        for (u32 i = 0; i < n; i++) {
            if (done[i]) continue;
            s16 p = sk->parent[i];
            if (p >= 0 && (u32)p < n && !done[p]) continue;
            Mat43 local;
            brawl_mtx_srt(&local, b[i].s, b[i].r, b[i].t);
            if (p >= 0 && (u32)p < n) mat43_mul(&out[i], &out[p], &local);
            else if (root) mat43_mul(&out[i], root, &local);
            else out[i] = local;
            done[i] = 1;
            left--;
        }
    free(done);
    free(b);
}

s32 brawl_model_motion_count(const BrawlFighterModel *m)
{
    const BrawlMotionFile *mf = m->motion;
    return mf ? brawl_bres_count(&mf->bres, "AnmChr(NW4R)") : 0;
}

const char *brawl_model_motion_name(const BrawlFighterModel *m, s32 i)
{
    const BrawlMotionFile *mf = m->motion;
    const char *nm = NULL;
    u32 sz;
    if (!mf || i < 0 || !brawl_bres_file(&mf->bres, "AnmChr(NW4R)", i, &nm, &sz)) return NULL;
    return nm;
}

const Clip *brawl_model_motion_clip(BrawlFighterModel *m, s32 i)
{
    s32 n = brawl_model_motion_count(m);
    if (i < 0 || i >= n || !m->bskel || !m->bskel->nbones) return NULL;
    if (!m->mclip) m->mclip = calloc((size_t)n, sizeof *m->mclip), m->mbad = calloc((size_t)n, 1);
    if (m->mclip[i] || m->mbad[i]) return m->mclip[i];
    const BrawlMotionFile *mf = m->motion;
    const char *nm;
    u32 cs;
    const u8 *c = brawl_bres_file(&mf->bres, "AnmChr(NW4R)", i, &nm, &cs);
    BrawlClipInfo info;
    m->mclip[i] = c ? brawl_clip_load(&mf->bres, c, cs, m->bskel, &info) : NULL;
    if (!m->mclip[i]) m->mbad[i] = 1;
    return m->mclip[i];
}

// The motion (index into the file's CHR0s) a subaction plays, -1 for none
s32 brawl_model_sub_motion(const BrawlFighterModel *m, s32 sub)
{
    if (!m->sub_anim || sub < 0 || (u32)sub >= m->nsubs || !m->sub_anim[sub][0]) return -1;
    s32 n = brawl_model_motion_count(m);
    for (s32 i = 0; i < n; i++) {
        const char *nm = brawl_model_motion_name(m, i);
        if (nm && !strcmp(nm, m->sub_anim[sub])) return i;
    }
    return -1;
}

s32 brawl_model_motion_sub(const BrawlFighterModel *m, const char *anim)
{
    for (u32 i = 0; m->sub_anim && anim && i < m->nsubs; i++)
        if (!strcmp(m->sub_anim[i], anim)) return (s32)i;
    return -1;
}

static f32 s_wide_k = 1.0F;
void brawl_model_set_wide(f32 k) { s_wide_k = k; }
// (this thread's poses unstretched whatever the menus' rule: the decal tee's build, suitdraw.c, fits its picture on the unstretched model)
static _Thread_local bool s_wide_off;
void brawl_model_wide_off_this_thread(bool off) { s_wide_off = off; }
#define WIDE_K (s_wide_off ? 1.0F : s_wide_k)

bool brawl_demo_pose(const BrawlFighterModel *m, s32 demo, f32 time, Vec3 pos, f32 rot_y, f32 scale, RmMtx34 *world,
                     s32 *sub, const char **anim, f32 *frame)
{
    if (sub) *sub = demo >= 0 && demo < BRAWL_DEMO_COUNT ? m->demo_sub[demo] : -1;
    const Clip *cl = demo >= 0 && demo < BRAWL_DEMO_COUNT ? m->demo[demo] : NULL;
    f32 t = time;
    if (cl && cl->length > 0.0F) {
        if (cl->loops) t = fmodf(t, cl->length + 1.0F);
        else if (t > cl->length) t = cl->length;
    }
    if (anim) *anim = cl ? m->demo_anim[demo] : NULL;
    if (frame) *frame = t;
    return brawl_clip_pose(m, cl, t, pos, rot_y, scale, world);
}

bool brawl_clip_pose(const BrawlFighterModel *m, const Clip *cl, f32 t, Vec3 pos, f32 rot_y, f32 scale, RmMtx34 *world)
{
    if (cl && cl->length > 0.0F) {
        if (cl->loops) t = fmodf(t, cl->length + 1.0F);
        else if (t > cl->length) t = cl->length;
    }
    u32 nb = m->mdl.nbones;
    if (!m->skel.njoints || m->skel.njoints != nb) {
        brawl_mdl_rest_world(&m->mdl, world);
        return false;
    }
    // Root: the models face +z; turned by rot_y about y, scaled, at pos.
    f32 c = cosf(rot_y) * scale, s = sinf(rot_y) * scale;
    Mat43 root = { { { c, 0, -s }, { 0, scale, 0 }, { s, 0, c }, { pos.x, pos.y, pos.z } } };
    Mat43 outbuf[SM_MAX_BONES], *out = nb <= SM_MAX_BONES ? outbuf : malloc(sizeof *out * nb);
    bool moves = true;   // victory motions move TransN; the pose keeps it at rest like the sim's
    if (nb <= SM_MAX_BONES) brawl_skel_pose_clip(&m->skel, cl, t, m->transn, moves && cl != NULL, &root, out);
    else pose_clip_any(&m->skel, cl, t, m->transn, moves && cl != NULL, &root, out);
    brawl_skel_wide(&m->skel, m->neck, out, nb, WIDE_K, pos.x, pos.z);   // (the wide rule's menu poses: brawl_model_set_wide)
    for (u32 i = 0; i < nb; i++)
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) world[i].m[r][k] = out[i].m[k][r];
    if (out != outbuf) free(out);
    return cl != NULL;
}

// --- stages --------------------------------------------------------------------------------------
//
// Render-side stage animation (brawl_stage_eval): every scenery model keeps its bones and is posed each
// frame by its own CHR0 (the one named after the model, else its first phase "<name>__1", Yoshi's
// Island's seasons), shown by its VIS0 and coloured/scrolled/swapped by its CLR0/SRT0/PAT0, all on the
// stage clock (the caller's frame: the match's tick, a pure function of the World). A model whose bones
// carry collision (a bone-bound collision object names it) keeps the pose the collision is placed with:
// the sim's moving parts are static (brawl_stage.h), so the picture must not move away from them.

typedef struct StageMdl {
    BrawlMdl md;
    BrawlTexLib *tex;              // the model's own file first, then the texture files, then the rest
    BrawlSkeleton bsk;
    Skeleton sk;
    bool have_sk;
    const Clip *clip;              // CHR0 (NULL: at rest)
    bool frozen;                   // bones carry collision: posed once, at frame 0
    bool held;                     // drawn at one frame of its animations (hold), whatever the stage clock (kStageHold)
    f32 hold;
    const u8 *vis0;
    u32 vis_size;
    u32 slot0;                     // its first palette slot in the stage's palette
    u8 *far;                       // [md.ndraws] the draw reaches past BRAWL_STAGE_FAR (a background part)
    u8 *anim_mat;                  // [md.ndraws] its material is animated
    u32 *order;                    // [md.ndraws] the draws in the game's order (draw_order)
    bool posed;                    // (frozen models) the palette slots hold the frame-0 pose
    char name[48];                 // its MDL0 name (the stage logic's poses name models: brawl_ground.h)
    const Clip *alt;               // the clip the stage logic plays instead (alt_name), NULL none loaded
    char alt_name[48];
    const u8 *own_clr0, *own_srt0; // its own colour / texture animations (md.clr0 / srt0 while no clip of the logic's has its own)
    u32 own_clr_size, own_srt_size;
    char mat_name[48];             // the clip whose colour / texture animations md.clr0 / srt0 hold now ("" its own)
    u8 rank;                       // its draws' place among the models' (stage_draw_rank)
    const BrawlBres *bres;         // the BRRES it came from (the stage's BresList: lives with the stage)
    // the sim's say over it this frame (brawl_stage_set_overrides): hidden, its own clip at a frame, a turn about z
    bool ov_on, ov_hide, ov_frame, ov_rot;
    const Clip *ov_clip;           // NULL: the rest pose
    const u8 *ov_vis0;
    u32 ov_vis_size;
    char ov_name[64];              // the clip's name ov_clip / ov_vis0 were looked up by
    f32 ov_t, ov_deg, ov_px, ov_py;
} StageMdl;

struct BrawlStageAnim {
    u8 *file;
    BrawlArc arc;
    BresList *bl;
    StageMdl *mdl;
    u32 nmdl;
    RmModel keys;                  // the textures' keys (no pixels): material evaluation looks them up
    const BrawlBres *scn_file;     // the stage's scene (SCN0), NULL none
    const u8 *scn;
    s8 *part_lset, *part_fog;      // per RmPart
    u32 nparts_total;
    // this frame
    Mat43 *pal;
    u32 npal;
    u32 *vis_parts, nvis, *vis_bg, nvisbg, *vis_all, nvisall;
    u32 *mat_part;
    RmDraw *mat;
    u32 nmat, capmat;
    BrawlStageFrame fr;
    f32 last_frame;
    bool have_last;
    f32 clock0;                    // the stage clock at the caller's frame 0 (brawl_stage_clock0)
    const u8 *scn_ov;              // the scene the stage logic lights the stage with this frame (brawl_stage_eval_pose), NULL the first
    const BrawlBres *scn_ov_file;  // the BRRES it is in (any of the stage's scene files: Lylat's warps light it from the stage's other ARC)
    f32 scn_ov_frame;
    struct BrawlAssetClips *aclips;   // an asset model's clips (brawl_asset_model_load), NULL otherwise
};
static void asset_clips_free(struct BrawlAssetClips *cl);

// Models a stage's module places itself (claim brawl.stage.models): Smashville's villagers and their
// motions (BRRES 30 on, stVillage places them); WarioWare's microgames (the instruction captions
// gr2_StgMadein00F01..F10 "moji", BRRES 11-20, and each microgame's scenery, BRRES 30 on: stMadein shows
// them while one runs; the microgames aren't simulated). Left out.
static const struct { const char *stage; s16 min_index, max_index; } kStageSkipFrom[] = {
    { "VILLAGE", 30, 0x7FFF }, { "MADEIN", 11, 20 }, { "MADEIN", 30, 0x7FFF },
};

// A model whose stage-clock animations aren't named after it (nor "<name>__1"): its module's ground plays them from the start, looping
// (grGreenhill's main ground: StgGreenhillMain__Loop, the background's floating platforms and flowers (CHR0) and the water and the
// waterfall (SRT0); claim brawl.stage.greenhill-loop). Its collision's bone isn't in the clip, so a bound model still plays it.
static const struct { const char *stage; BrawlMenuModel anims; } kStageClockAnim[] = {
    { "GREENHILL", { "StgGreenhillMain", "StgGreenhillMain__Loop", NULL, NULL, "StgGreenhillMain__Loop", NULL } },
};
static bool s_clock_anim;   // stage_add_model: the model is one of kStageClockAnim's (its clip plays though the model is bound)
static bool stage_is_named(const char *stage, const char *want) { return !strncmp(stage, want, strlen(want)); }

// A stage whose module draws a background from another file (stage/melee/STG<file>.PAC): Lylat Cruise flies through space
// (stStarfox's backgrounds STARFOX_ASTEROID, _SPACE, _CORNERIA, _BATTLESHIP, one at a time, stLoaderStageStarFox loading the next
// while the ship warps). All four are loaded; the stage's logic (brawl_gimmick.c, BRAWL_GIMMICK_STARFOX) shows one at a time
// through the pose (claim brawl.stage.lylat-cycle). The asteroid field first: its scene is the stage's until the logic names
// another.
static const struct { const char *stage, *file; } kStageExtra[] = {
    { "STARFOX_GDIFF", "STARFOX_ASTEROID" },
    { "STARFOX_GDIFF", "STARFOX_BATTLESHIP" },
    { "STARFOX_GDIFF", "STARFOX_CORNERIA" },
    { "STARFOX_GDIFF", "STARFOX_SPACE" },
};
// A stage's other ARC (child type 1 index 0) its module draws from: Lylat's warp tunnel (grStarfoxWarp1..3, its BRRES type 2 indices
// 0..2), their textures (type 3) and the scenes of the warps (type 5, three per background); its other models (the Smash taunt's
// cast) are left out.
static const struct { const char *stage; s16 max_model; } kStageArc0[] = {
    { "STARFOX_GDIFF", 2 },
};

// Models whose draws go before the stage's others (0 first, 1 next, 2 the rest): Lylat's backgrounds, then its warp tunnel
// (grStarfoxWarp1..3). The tunnel's draws and the ship's are all translucent; the game orders translucent draws by priority, then
// back to front by the node's view z (draw_order keeps the priority only), so the tunnel, far behind, goes down before the ship
// and after the background's asteroids it hides. In the model order the tunnel came after the ship and covered it whole (its
// materials don't compare depth, z mode 0x100006) and before the asteroids flying in front of it.
//
// Battlefield's sky (aStgBattleFieldSky), its sun, moon and stars (b...) and its clouds (c...) go before its distant view
// (yStgBattleFieldEnkei, the ARC's first model): the sky dome and the lake (suimen) are both in their models' opaque lists,
// blended, writing no depth, so their order is the picture, and the game's frames show the lake over the sky (claim
// brawl.render.bf-sky-order). In ARC order the sky covered the lake and the valley with the horizon's haze.
static u8 stage_draw_rank(const char *model)
{
    if (!strncmp(model, "aStgBattleField", 15) || !strncmp(model, "bStgBattleField", 15) || !strncmp(model, "cStgBattleField", 15)) return 1;
    if (strncmp(model, "StgStarfox00", 12) || !strncmp(model, "StgStarfox00ZGdiff", 18)) return 2;
    return strncmp(model, "StgStarfox00Warp0", 17) ? 0 : 1;
}

static bool stage_skip_index(const char *stage, s16 index)
{
    if (index >= 100) return true;   // 100: positions, 101: Pokemon Trainer, 110+: the Smash taunt's
    for (size_t i = 0; i < sizeof kStageSkipFrom / sizeof kStageSkipFrom[0]; i++)
        if (!strncmp(stage, kStageSkipFrom[i].stage, strlen(kStageSkipFrom[i].stage)) && index >= kStageSkipFrom[i].min_index &&
            index <= kStageSkipFrom[i].max_index)
            return true;
    return false;
}

// The collision data's bone-bound objects name their model (brawl_stage.h: object 0x6C bytes, the
// model's name at 0x2C): those models' names, NUL-separated into out (at most cap bytes).
static void bound_models(const BrawlArc *a, int depth, char *out, size_t cap, size_t *len)
{
    for (u32 i = 0; i < a->nchildren; i++) {
        u8 *own = NULL;
        u32 sz;
        const u8 *d = brawl_arc_child_bytes(a, i, &sz, &own);
        if (!d) continue;
        if (a->child[i].type == 1 && sz >= 0x28) {
            s32 np = be_s16(d), npl = be_s16(d + 2), nob = be_s16(d + 4);
            u32 po = be_u32(d + 8), plo = be_u32(d + 12), oo = be_u32(d + 16);
            if (np >= 0 && npl >= 0 && nob >= 0 && po == 0x28 && plo == po + 8u * (u32)np && oo == plo + 16u * (u32)npl &&
                oo + 0x6Cu * (u32)nob <= sz)
                for (s32 k = 0; k < nob; k++) {
                    const u8 *o = d + oo + 0x6C * (u32)k;
                    char nm[33];
                    memcpy(nm, o + 0x2C, 32);
                    nm[32] = 0;
                    size_t l = strlen(nm);
                    if (l && *len + l + 1 < cap) memcpy(out + *len, nm, l + 1), *len += l + 1;
                }
        } else if (!memcmp(d, "ARC", 3) && depth < 2) {
            BrawlArc in;
            if (brawl_arc_parse(d, sz, &in)) {
                bound_models(&in, depth + 1, out, cap, len);
                brawl_arc_free(&in);
            }
        }
        free(own);
    }
}

static bool name_in(const char *list, size_t len, const char *name)
{
    for (size_t o = 0; o < len; o += strlen(list + o) + 1)
        if (!strcmp(list + o, name)) return true;
    return false;
}

// An animation for model `name` in the model's BRRES: the one with its name, else its first phase; else, on the stages
// kStageOnePhase lists, the one phase of <name> (without a "gr2_" prefix, the stage module's grounds) in that folder, matched
// without case: Delfino Plaza names its clips apart from its models ("gr2_StgDolpicAshibaA_ashibaA2" has
// "StgDolpicAshibaa_ashibaA2__Fade" and "__Fly", the water "gr2_StgDolpic_Suimen" "StgDolpic_Suimen__Loop", the town's texture
// scroll "StgDolpic_Chikei__All", the bells' "__Rotate", the gulls' "__Fly"; claim brawl.stage.anim-names). Not everywhere: on
// other stages a model's one phase is often what its module plays at times (Green Hill's cliffs breaking, the Melee Pokemon
// Stadium's transformations, Hanenbow's ripples). A folder holding several phases of it gives none.
static const char *const kStageOnePhase[] = { "DOLPIC" };

// SM_BRAWL_HIDE's test: `name` holds one of the comma-separated words of `list`.
static bool hide_match(const char *list, const char *name)
{
    for (const char *p = list; *p;) {
        const char *e = strchr(p, ',');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        for (const char *q = name; n && *q; q++)
            if (!strncmp(q, p, n)) return true;
        if (!e) break;
        p = e + 1;
    }
    return false;
}

static bool prefix_nocase(const char *s, const char *pre, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char a = s[i], c = pre[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (a != c || !a) return false;
    }
    return true;
}

static const u8 *model_anim(const BrawlBres *b, const char *folder, const char *name, u32 *size, bool one_phase)
{
    const u8 *p = brawl_bres_find(b, folder, name, size);
    if (p) return p;
    char alt[96];
    snprintf(alt, sizeof alt, "%s__1", name);
    p = brawl_bres_find(b, folder, alt, size);
    if (p || !one_phase) return p;
    const char *base = strncmp(name, "gr2_", 4) ? name : name + 4;
    const size_t bl = strlen(base);
    const u8 *found = NULL;
    u32 fsize = 0;
    int nfound = 0;
    for (int k = 0, n = brawl_bres_count(b, folder); k < n; k++) {
        const char *an = NULL;
        u32 as = 0;
        const u8 *a = brawl_bres_file(b, folder, k, &an, &as);
        if (a && an && prefix_nocase(an, base, bl) && an[bl] == '_' && an[bl + 1] == '_') found = a, fsize = as, nfound++;
    }
    if (nfound != 1) return NULL;
    if (SM_ENV_ONCE("SM_STAGE_MODEL_LOG")) fprintf(stderr, "    %s: %s bound by its one phase\n", name, folder);   // (dev)
    *size = fsize;
    return found;
}

static void stage_mdl_pose(StageMdl *s, f32 frame, RmMtx34 *world)
{
    brawl_mdl_rest_world(&s->md, world);
    if (!s->have_sk) return;
    Mat43 out[SM_MAX_BONES];
    f32 t = s->held ? s->hold : 0.0F;
    if (s->clip && !s->frozen && !s->held) {
        f32 len = s->clip->length;
        t = s->clip->loops && len > 0.0F ? brawl_anm_frame(frame, (u32)(len + 1.0F), true) : frame > len ? len : frame;
        if (t < 0.0F) t = 0.0F;
    }
    brawl_skel_pose_clip(&s->sk, s->clip, t, -1, false, NULL, out);
    for (u32 i = 0; i < s->bsk.nbones && i < s->md.nbones; i++)
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) world[i].m[r][k] = out[i].m[k][r];
}

// A model the sim drives (StageMdl.ov_*): its own clip at the sim's frame (none: the rest pose), else as stage_mdl_pose; then
// turned by ov_deg about z around (ov_px, ov_py) in world space (a Hanenbow leaf about its stem).
static void stage_mdl_pose_ov(StageMdl *s, f32 frame, RmMtx34 *world)
{
    if (s->ov_frame) {
        brawl_mdl_rest_world(&s->md, world);
        if (s->have_sk) {
            Mat43 out[SM_MAX_BONES];
            f32 t = s->ov_t, len = s->ov_clip ? s->ov_clip->length : 0.0F;
            if (t > len) t = len;
            if (t < 0.0F) t = 0.0F;
            brawl_skel_pose_clip(&s->sk, s->ov_clip, t, -1, false, NULL, out);
            for (u32 i = 0; i < s->bsk.nbones && i < s->md.nbones; i++)
                for (int r = 0; r < 3; r++)
                    for (int k = 0; k < 4; k++) world[i].m[r][k] = out[i].m[k][r];
        }
    } else {
        stage_mdl_pose(s, frame, world);
    }
    if (!s->ov_rot) return;
    f32 a = s->ov_deg * (3.14159265F / 180.0F), c = cosf(a), sn = sinf(a);   // (render side: libm is fine here)
    for (u32 i = 0; i < s->md.nbones; i++) {
        RmMtx34 *m = &world[i];
        for (int k = 0; k < 4; k++) {
            f32 x = m->m[0][k], y = m->m[1][k];
            if (k == 3) x -= s->ov_px, y -= s->ov_py;
            m->m[0][k] = c * x - sn * y + (k == 3 ? s->ov_px : 0.0F);
            m->m[1][k] = sn * x + c * y + (k == 3 ? s->ov_py : 0.0F);
        }
    }
}

void brawl_stage_set_overrides(BrawlStageModel *m, const BrawlStageOverride *ov, u32 n)
{
    struct BrawlStageAnim *an = m ? m->anim : NULL;
    if (!an) return;
    for (u32 k = 0; k < an->nmdl; k++) {
        StageMdl *s = &an->mdl[k];
        bool was = s->ov_on;
        s->ov_on = false;
        s->md.tint_on = false;   // (a tint holds only while the sim asks for it: Green Hill's ball takes its colour clip's colours between)
        for (u32 i = 0; i < n; i++) {
            const BrawlStageOverride *o = &ov[i];
            if (!o->model || strcmp(o->model, s->md.name)) continue;
            s->ov_on = true;
            s->ov_hide = o->hide, s->ov_frame = o->have_frame, s->ov_rot = o->have_rot;
            s->ov_t = o->frame, s->ov_deg = o->rot_deg, s->ov_px = o->px, s->ov_py = o->py;
            if (o->tint && s->md.tint_mat) {
                memcpy(s->md.tint, o->tev, sizeof s->md.tint);
                s->md.tint_on = true;
            }
            s->md.tint2_on = o->tint2 && s->md.tint2_mat;
            if (s->md.tint2_on) memcpy(s->md.tint2, o->tev2, sizeof s->md.tint2);
            const char *want = o->clip ? o->clip : "";
            if (strcmp(want, s->ov_name)) {
                snprintf(s->ov_name, sizeof s->ov_name, "%s", want);
                s->ov_clip = NULL, s->ov_vis0 = NULL, s->ov_vis_size = 0;
                u32 cs;
                const u8 *c = want[0] && s->bres && s->have_sk ? brawl_bres_find(s->bres, "AnmChr(NW4R)", want, &cs) : NULL;
                BrawlClipInfo info;
                if (c) s->ov_clip = brawl_clip_load(s->bres, c, cs, &s->bsk, &info);
                if (want[0] && s->bres) s->ov_vis0 = brawl_bres_find(s->bres, "AnmVis(NW4R)", want, &s->ov_vis_size);
            }
            break;
        }
        if (s->ov_on || was) an->have_last = false;
    }
}

static const u8 *anim_of(const BrawlBres *b, const char *folder, const char *model, const char *name, u32 *size, bool one_phase)
{
    *size = 0;
    if (name) return *name ? brawl_bres_find(b, folder, name, size) : NULL;
    return model_anim(b, folder, model, size, one_phase);
}

// The order G3D draws a model's draws in (ref: ogws src/nw4r/g3d/g3d_draw.cpp:DrawResMdlDirectly, under ScnMdl's default
// RESMDL_DRAWMODE_SORT_XLU_Z): the opaque list (DrawOpa) as the bytecode has it, then the translucent list (DrawXlu)
// sorted by its entries' draw priority, lowest first (BackToFront: priority, then the node's view z). The priority sort is
// kept here (stable: equal priorities keep the bytecode order); the view-z tie break is not done (the camera isn't known
// here; claim brawl.render.xlu-order). The translucent draws write no depth as a rule, so this order is the picture.
static u32 *draw_order(const BrawlMdl *md)
{
    u32 *o = malloc(sizeof *o * (md->ndraws ? md->ndraws : 1));
    u32 n = 0;
    for (u32 d = 0; d < md->ndraws; d++)
        if (!md->draw[d].xlu) o[n++] = d;
    u32 x0 = n;
    for (u32 d = 0; d < md->ndraws; d++) {
        if (!md->draw[d].xlu) continue;
        u32 j = n++;   // insertion: after every entry of lower or equal priority
        while (j > x0 && md->draw[o[j - 1]].prio > md->draw[d].prio) o[j] = o[j - 1], j--;
        o[j] = d;
    }
    return o;
}

// One model of a BRRES (model k of bl->b[i]) into the stage: imported into m->rm (its bones in its own palette slots after
// the previous models'), posed at frame 0, its parts listed near or far. Its animations: `anims` names them (a NULL
// name: none of that kind), else the model's own name or its first phase (model_anim). `bound`: the models whose
// bones carry collision (frozen at frame 0).
static int s_add_inst;   // another copy of a model already in the stage (one model several grounds draw: Luigi's Mansion's pillars): its number

// Models a stage's module plays one clip of (all its animation kinds: bones, visibility, materials) while nothing else it runs
// moves them: `frame` >= 0 holds that frame, < 0 plays the clip on the stage clock. WarioWare's elevator room (StgMadein00E) has
// no clip of its own name, only __0 (a 60-frame loop: the room between microgames) and the microgame transitions __1..__5
// (claim brawl.stage.madein-elevator): the first phase (__1, the 120-frame ride into a microgame) left the screen black from
// about 2 s in; the game shows the room all along when no microgame runs.
typedef struct StageHold { const char *stage, *model, *clip; f32 frame; } StageHold;
static const StageHold kStageHold[] = {
    { "MADEIN", "StgMadein00E", "StgMadein00E__0", -1.0F },
};

static bool stage_hold(const char *stage, const char *model, StageHold *out)
{
    for (size_t i = 0; i < SM_ARRAY_COUNT(kStageHold); i++)
        if (!strncmp(stage, kStageHold[i].stage, strlen(kStageHold[i].stage)) && !strcmp(model, kStageHold[i].model)) {
            *out = kStageHold[i];
            return true;
        }
    return false;
}

static void stage_add_model(BrawlStageModel *m, struct BrawlStageAnim *an, BresList *bl, u32 i, int k, const BrawlMenuModel *anims,
                            const char *bound, size_t nbound, u32 *capm, u32 *cap, u32 *capbg)
{
    const char *mname;
    u32 msize;
    const u8 *mdl = brawl_bres_file(&bl->b[i], "3DModels(NW4R)", k, &mname, &msize);
    StageHold hold;
    BrawlMenuModel hold_anims;
    const bool held = !anims && mname && stage_hold(m->name, mname, &hold);
    bool one_phase = false;
    for (size_t q = 0; q < SM_ARRAY_COUNT(kStageOnePhase); q++)
        if (!strcmp(m->name, kStageOnePhase[q])) one_phase = true;
    if (held) hold_anims = (BrawlMenuModel){ mname, hold.clip, hold.clip, hold.clip, hold.clip, hold.clip }, anims = &hold_anims;
    if (an->nmdl >= *capm) {
        *capm = *capm ? *capm * 2 : 16;
        an->mdl = realloc(an->mdl, sizeof *an->mdl * *capm);
    }
    StageMdl *s = &an->mdl[an->nmdl];
    memset(s, 0, sizeof *s);
    s->bres = &bl->b[i];
    char e2[128];
    if (!mdl || !brawl_mdl_open(&s->md, &bl->b[i], mdl, msize, e2, sizeof e2)) return;
    an->nmdl++;
    BrawlMdl *md = &s->md;
    s->tex = calloc(1, sizeof *s->tex);
    brawl_texlib_add(s->tex, &bl->b[i]);
    for (u32 j = 0; j < bl->n; j++)
        if (bl->type[j] == 3) brawl_texlib_add(s->tex, &bl->b[j]);
    for (u32 j = 0; j < bl->n; j++)
        if (bl->type[j] != 3 && j != i) brawl_texlib_add(s->tex, &bl->b[j]);
    md->clr0 = anim_of(&bl->b[i], "AnmClr(NW4R)", mname, anims ? (anims->clr ? anims->clr : "") : NULL, &md->clr_size, one_phase);
    md->srt0 = anim_of(&bl->b[i], "AnmTexSrt(NW4R)", mname, anims ? (anims->srt ? anims->srt : "") : NULL, &md->srt_size, one_phase);
    md->pat0 = anim_of(&bl->b[i], "AnmTexPat(NW4R)", mname, anims ? (anims->pat ? anims->pat : "") : NULL, &md->pat_size, one_phase);
    s->vis0 = anim_of(&bl->b[i], "AnmVis(NW4R)", mname, anims ? (anims->vis ? anims->vis : "") : NULL, &s->vis_size, one_phase);
    md->clr_frame = 0.0F;
    u32 nv0 = m->rm.nv;
    brawl_mdl_import(md, &m->rm, s->tex);
    brawl_mdl_import_pat0_textures(md, &m->rm, s->tex);
    for (u32 d = 0; d < md->ndraws; d++) {
        const s32 t = md->draw[d].shadow_tex1 - 1;
        if (t < 0) continue;
        u32 j = 0;
        while (j < m->nshadow_tex && m->shadow_tex[j] != t) j++;
        if (j == m->nshadow_tex && j < SM_ARRAY_COUNT(m->shadow_tex)) m->shadow_tex[m->nshadow_tex++] = t;
    }
    // bones: the model's slots after the previous models'
    s->slot0 = m->npal;
    m->npal += md->skin.nslots ? md->skin.nslots : 1;
    for (u32 v = nv0; v < m->rm.nv; v++) m->rm.v[v].bone = (u16)(m->rm.v[v].bone + s->slot0);
    s->frozen = name_in(bound, nbound, mname);
    if (held && hold.frame < 0.0F) s->frozen = false;   // (on the clock: a bound model whose bound root the clip leaves still)
    s->held = held && hold.frame >= 0.0F, s->hold = s->held ? hold.frame : 0.0F;
    if (!strncmp(mname, "gr2_StgPlanktonAshiba", 21)) md->tint_mat = "leafA", md->tint2_mat = "leafB";   // (Hanenbow's leaves: the colour of the hits they took, the creatures' touch, brawl_gimmick.h)
    if (!strcmp(mname, "StgGreenhillMarker")) md->tint_mat = "markerBall";       // (Green Hill's post: blue, red while it spins)
    if (s_add_inst) snprintf(s->name, sizeof s->name, "%s#%d", mname, s_add_inst);
    else snprintf(s->name, sizeof s->name, "%s", mname);
    if (brawl_skeleton_load(&bl->b[i], mname, &s->bsk)) {
        if (s->bsk.nbones == md->nbones && s->bsk.nbones <= SM_MAX_BONES) {
            s->sk = brawl_skeleton_core(&s->bsk);
            s->have_sk = true;
            u32 cs;
            const u8 *c = anim_of(&bl->b[i], "AnmChr(NW4R)", mname, anims ? (anims->chr ? anims->chr : "") : NULL, &cs, one_phase);
            BrawlClipInfo info;
            if (c) s->clip = brawl_clip_load(&bl->b[i], c, cs, &s->bsk, &info);
            // a bound model with a looping animation of its own name moves its collision with it
            // (brawl_stage.h motions: Smashville's platform): it animates on the stage's clock
            if (s->frozen && s->clip && s->clip->loops && (s_clock_anim || brawl_bres_find(&bl->b[i], "AnmChr(NW4R)", mname, &cs)))
                s->frozen = false;
        } else {
            brawl_skeleton_free(&s->bsk);
        }
    }
    if (SM_ENV_ONCE("SM_STAGE_MODEL_LOG") && atoi(SM_ENV_ONCE("SM_STAGE_MODEL_LOG")) > 1)   // dev: =2 also each draw's material
        for (u32 d = 0; d < md->ndraws; d++)
            fprintf(stderr, "    model %s draw %u: material %s%s, z mode %06x, visibility bone %s (%s)\n", mname, d, brawl_mdl_material_name(md, md->draw[d].mat),
                    md->draw[d].xlu ? " (xlu)" : "", md->draw[d].pe_z & 0xFFFFFFu, md->draw[d].vis < md->nbones ? md->bone[md->draw[d].vis].name : "-",
                    md->draw[d].vis < md->nbones && (md->bone[md->draw[d].vis].flags & 0x100) ? "shown at rest" : "hidden at rest");
    s->far = calloc(md->ndraws ? md->ndraws : 1, 1);
    s->rank = stage_draw_rank(mname);
    s->anim_mat = calloc(md->ndraws ? md->ndraws : 1, 1);
    s->own_clr0 = md->clr0, s->own_srt0 = md->srt0, s->own_clr_size = md->clr_size, s->own_srt_size = md->srt_size;
    s->order = draw_order(md);
    // the frame-0 pose: bounds, the far test and the tools' baked part lists
    RmMtx34 *world = malloc(sizeof *world * (md->nbones ? md->nbones : 1));
    stage_mdl_pose(s, 0.0F, world);
    Mat43 *pal = malloc(sizeof *pal * (md->skin.nslots ? md->skin.nslots : 1));
    brawl_mdl_palette(md, world, pal);
    u8 *vis = malloc(md->nbones ? md->nbones : 1);
    for (u32 b = 0; b < md->nbones; b++) vis[b] = (md->bone[b].flags & 0x100) != 0;
    if (s->vis0) brawl_mdl_vis0_apply(&bl->b[i], s->vis0, s->vis_size, md, s->hold, vis);
    for (u32 o = 0; o < md->ndraws; o++) {
        const u32 d = s->order[o];
        const BrawlMdlDraw *dc = &md->draw[d];
        s->anim_mat[d] = brawl_mdl_material_animated(md, d);
        if (dc->part < 0) continue;
        f32 far = 0.0F;
        const RmPart *pt = &m->rm.p[dc->part];
        Vec3 dlo = { 1e30F, 1e30F, 1e30F }, dhi = { -1e30F, -1e30F, -1e30F };   // (the log's bounds of this draw at rest)
        for (u32 q = 0; q < pt->ndraws; q++) {
            const RmDraw *rd = &m->rm.d[pt->first_draw + q];
            for (u32 v = rd->first; v < rd->first + rd->count; v++) {
                const RmVertex *x = &m->rm.v[v];
                u32 sl = (u32)x->bone - s->slot0;
                Vec3 wp = mat43_apply(&pal[sl < md->skin.nslots ? sl : 0], (Vec3){ x->pos[0], x->pos[1], x->pos[2] });
                const f32 *pw = &wp.x;
                for (int c = 0; c < 3; c++) {
                    if (pw[c] < (&dlo.x)[c]) (&dlo.x)[c] = pw[c];
                    if (pw[c] > (&dhi.x)[c]) (&dhi.x)[c] = pw[c];
                    f32 a = fabsf(pw[c]);
                    if (a > far) far = a;
                    if (pw[c] < (&m->rm.bmin.x)[c]) (&m->rm.bmin.x)[c] = pw[c];
                    if (pw[c] > (&m->rm.bmax.x)[c]) (&m->rm.bmax.x)[c] = pw[c];
                }
            }
        }
        s->far[d] = far > BRAWL_STAGE_FAR;
        if (SM_ENV_ONCE("SM_STAGE_MODEL_LOG") && atoi(SM_ENV_ONCE("SM_STAGE_MODEL_LOG")) > 1)
            fprintf(stderr, "    model %s draw %u: at rest (%.1f %.1f %.1f)..(%.1f %.1f %.1f)\n", mname, d, (double)dlo.x, (double)dlo.y, (double)dlo.z,
                    (double)dhi.x, (double)dhi.y, (double)dhi.z);
        if (dc->vis < md->nbones && !vis[dc->vis]) continue;
        u32 *n = s->far[d] ? &m->nbg : &m->nparts, **arr = s->far[d] ? &m->bg : &m->parts, *cp = s->far[d] ? capbg : cap;
        if (*n >= *cp) {
            *cp = *cp ? *cp * 2 : 64;
            *arr = realloc(*arr, sizeof **arr * *cp);
        }
        (*arr)[(*n)++] = (u32)dc->part;
    }
    const BrawlMdlStats *st = &md->st;
    m->st.shapes += st->shapes, m->st.draws += st->draws, m->st.verts += st->verts, m->st.tris += st->tris;
    m->st.textures += st->textures, m->st.tex_missing += st->tex_missing, m->st.bad_prims += st->bad_prims;
    m->st.bad_attrs += st->bad_attrs, m->st.tev_stages += st->tev_stages, m->st.stage_overflow += st->stage_overflow;
    m->st.tev_swap += st->tev_swap, m->st.tev_compare += st->tev_compare, m->st.tev_ind += st->tev_ind;
    m->st.map_overflow += st->map_overflow, m->st.uv_overflow += st->uv_overflow, m->st.pe_approx += st->pe_approx;
    m->st.shp_rigid += st->shp_rigid, m->st.shp_weighted += st->shp_weighted;
    m->nmodels++;
    free(vis);
    free(pal);
    free(world);
}

// The stage's per-part tables once its models are in: each part's light set and fog, the textures' keys.
static void stage_finish(BrawlStageModel *m, struct BrawlStageAnim *an)
{
    // per part: its material's light set and fog
    an->nparts_total = m->rm.np;
    an->part_lset = malloc(m->rm.np ? m->rm.np : 1);
    an->part_fog = malloc(m->rm.np ? m->rm.np : 1);
    memset(an->part_lset, -1, m->rm.np ? m->rm.np : 1);
    memset(an->part_fog, -1, m->rm.np ? m->rm.np : 1);
    for (u32 k = 0; k < an->nmdl; k++)
        for (u32 d = 0; d < an->mdl[k].md.ndraws; d++) {
            const BrawlMdlDraw *dc = &an->mdl[k].md.draw[d];
            if (dc->part >= 0 && (u32)dc->part < m->rm.np) an->part_lset[dc->part] = dc->lset, an->part_fog[dc->part] = dc->fog;
        }
    // texture keys (no pixels), for evaluating animated materials after the upload freed rm
    rm_init(&an->keys);
    an->keys.nt = an->keys.capt = m->rm.nt;
    an->keys.t = calloc(m->rm.nt ? m->rm.nt : 1, sizeof *an->keys.t);
    for (u32 t = 0; t < m->rm.nt; t++) an->keys.t[t] = (RmTexture){ m->rm.t[t].w, m->rm.t[t].h, m->rm.t[t].key, NULL, 1 };
}

bool brawl_stage_model_load(BrawlStageModel *m, const char *name, char *err, size_t errlen)
{
    f64 t0 = now_ms();
    memset(m, 0, sizeof *m);
    snprintf(m->name, sizeof m->name, "%s", name);
    rm_init(&m->rm);
    const BrawlFs *fs = brawl_fs();
    if (!fs) {
        snprintf(err, errlen, "the Brawl disc is not open");
        return false;
    }
    char path[160];
    brawl_stage_path(name, path, sizeof path);
    u32 size;
    u8 *file = brawl_fs_read(fs, path, &size);
    if (!file) {
        snprintf(err, errlen, "no %s", path);
        return false;
    }
    struct BrawlStageAnim *an = calloc(1, sizeof *an);
    m->anim = an;
    an->file = file;
    an->clock0 = (f32)brawl_stage_clock0(name);
    if (!brawl_arc_parse(file, size, &an->arc)) {
        snprintf(err, errlen, "%s: not an ARC", path);
        brawl_stage_model_free(m);
        return false;
    }
    char bound[2048];
    size_t nbound = 0;
    bound_models(&an->arc, 0, bound, sizeof bound, &nbound);
    // The stage's own ARC (child type 1 index 1: its models, textures, scene); Lylat Cruise's other
    // ARC (index 0) holds the warp tunnel and the taunt's cast, which its module shows at times.
    an->bl = calloc(1, sizeof *an->bl);
    for (u32 i = 0; i < an->arc.nchildren && !an->bl->n; i++) {
        if (an->arc.child[i].type != 1 || an->arc.child[i].index != 1) continue;
        u8 *own = NULL;
        u32 sz;
        const u8 *d = brawl_arc_child_bytes(&an->arc, i, &sz, &own);
        if (own && an->bl->nowned < 256) an->bl->owned[an->bl->nowned++] = own;
        if (d && !memcmp(d, "ARC", 3) && an->bl->narcs < 16 && brawl_arc_parse(d, sz, &an->bl->arcs[an->bl->narcs])) {
            BrawlArc *in = &an->bl->arcs[an->bl->narcs++];
            bres_collect(an->bl, in, 1);
        }
    }
    if (!an->bl->n) bres_collect(an->bl, &an->arc, 0);
    // A background its module loads from a file of its own (child type 1 index 1: models, textures, scene), its BRRES after
    // the stage's own (its scene the first when the stage has none)
    for (size_t q = 0; q < SM_ARRAY_COUNT(kStageExtra); q++) {
        if (strcmp(name, kStageExtra[q].stage)) continue;
        char xp[160];
        brawl_stage_path(kStageExtra[q].file, xp, sizeof xp);
        u32 xs = 0;
        u8 *xf = brawl_fs_read(fs, xp, &xs);
        BresList *l = an->bl;
        if (!xf || l->nowned >= 256 || l->narcs >= 15) {
            free(xf);
            continue;
        }
        l->owned[l->nowned++] = xf;
        BrawlArc *top = &l->arcs[l->narcs];
        if (!brawl_arc_parse(xf, xs, top)) continue;
        l->narcs++;
        for (u32 i = 0; i < top->nchildren; i++) {
            if (top->child[i].type != 1 || top->child[i].index != 1) continue;
            u8 *own = NULL;
            u32 sz;
            const u8 *d = brawl_arc_child_bytes(top, i, &sz, &own);
            if (own && l->nowned < 256) l->owned[l->nowned++] = own;
            if (d && !memcmp(d, "ARC", 3) && l->narcs < 16 && brawl_arc_parse(d, sz, &l->arcs[l->narcs])) bres_collect(l, &l->arcs[l->narcs++], 1);
        }
    }
    for (size_t q = 0; q < SM_ARRAY_COUNT(kStageArc0); q++) {
        if (strcmp(name, kStageArc0[q].stage)) continue;
        BresList *l = an->bl;
        for (u32 i = 0; i < an->arc.nchildren; i++) {
            if (an->arc.child[i].type != 1 || an->arc.child[i].index != 0) continue;
            u8 *own = NULL;
            u32 sz;
            const u8 *d = brawl_arc_child_bytes(&an->arc, i, &sz, &own);
            if (own && l->nowned < 256) l->owned[l->nowned++] = own;
            if (!d || memcmp(d, "ARC", 3) || l->narcs >= 16 || !brawl_arc_parse(d, sz, &l->arcs[l->narcs])) continue;
            u32 from = l->n;
            bres_collect(l, &l->arcs[l->narcs++], 1);
            u32 keep = from;   // (only the warps' models, the textures and the scenes)
            for (u32 k = from; k < l->n; k++) {
                if (!(l->type[k] == 3 || l->type[k] == 5 || (l->type[k] == 2 && l->index[k] <= kStageArc0[q].max_model))) continue;
                l->b[keep] = l->b[k], l->type[keep] = l->type[k], l->index[keep] = l->index[k], l->group[keep] = l->group[k];
                keep++;
            }
            l->n = keep;
        }
    }
    BresList *bl = an->bl;
    // the scene: the first SCN0 of a scene BRRES (type 5)
    for (u32 i = 0; i < bl->n && !an->scn; i++) {
        if (bl->type[i] != 5) continue;
        u32 ss;
        const u8 *s = brawl_bres_file(&bl->b[i], "AnmScn(NW4R)", 0, NULL, &ss);
        if (s && ss >= 0x44 && !memcmp(s, "SCN0", 4)) an->scn = s, an->scn_file = &bl->b[i];
    }
    if (SM_ENV_ONCE("SM_STAGE_MODEL_LOG")) {   // dev: every BRRES of the stage's ARC (type, index, skipped) with its models and animations
        static const char *const kFolders[] = { "3DModels(NW4R)", "AnmChr(NW4R)", "AnmClr(NW4R)", "AnmTexSrt(NW4R)", "AnmTexPat(NW4R)",
                                                "AnmVis(NW4R)", "AnmScn(NW4R)" };
        for (u32 i = 0; i < bl->n; i++) {
            fprintf(stderr, "stage %s: bres type %d index %d%s\n", name, bl->type[i], bl->index[i],
                    bl->type[i] == 2 && stage_skip_index(name, bl->index[i]) ? " (skipped)" : "");
            for (size_t f = 0; f < SM_ARRAY_COUNT(kFolders); f++)
                for (int k = 0, nk = brawl_bres_count(&bl->b[i], kFolders[f]); k < nk; k++) {
                    const char *fn = NULL;
                    u32 fs2 = 0;
                    const u8 *p = brawl_bres_file(&bl->b[i], kFolders[f], k, &fn, &fs2);
                    // frames: CHR0/CLR0/SRT0/PAT0/VIS0 v4 keep the frame count at +0x1C (u16) and the loop flag at +0x1E
                    u32 frames = p && fs2 > 0x24 && f > 0 && f < 6 ? ((u32)p[0x1C] << 8 | p[0x1D]) : 0;
                    if (frames) fprintf(stderr, "    %-16s %s (%u frames, loop %u)\n", kFolders[f], fn ? fn : "?", frames, (u32)p[0x23]);
                    else fprintf(stderr, "    %-16s %s\n", kFolders[f], fn ? fn : "?");
                }
        }
    }
    u32 cap = 0, capbg = 0, capm = 0;
    for (u32 i = 0; i < bl->n; i++) {
        if (bl->type[i] != 2 || stage_skip_index(name, bl->index[i])) continue;
        int nm = brawl_bres_count(&bl->b[i], "3DModels(NW4R)");
        for (int k = 0; k < nm; k++) {
            const char *mn = NULL;
            u32 ms;
            brawl_bres_file(&bl->b[i], "3DModels(NW4R)", k, &mn, &ms);
            const BrawlMenuModel *own = NULL;
            for (size_t q = 0; mn && q < SM_ARRAY_COUNT(kStageClockAnim); q++)
                if (stage_is_named(name, kStageClockAnim[q].stage) && !strcmp(mn, kStageClockAnim[q].anims.model)) own = &kStageClockAnim[q].anims;
            s_clock_anim = own != NULL;
            stage_add_model(m, an, bl, i, k, own, bound, nbound, &capm, &cap, &capbg);
            s_clock_anim = false;
        }
    }
    // Green Hill: the three runners each run their own copy of the path model (grGreenhillGuestLine N, S, T): "StgGreenhillRunPosition#1", "#2"
    if (!strcmp(name, "GREENHILL")) {
        for (u32 i = 0; i < bl->n; i++) {
            if (bl->type[i] != 2) continue;
            int nm = brawl_bres_count(&bl->b[i], "3DModels(NW4R)");
            for (int k = 0; k < nm; k++) {
                const char *mn;
                u32 ms;
                if (!brawl_bres_file(&bl->b[i], "3DModels(NW4R)", k, &mn, &ms) || strcmp(mn, "StgGreenhillRunPosition")) continue;
                for (s_add_inst = 1; s_add_inst <= 2; s_add_inst++) stage_add_model(m, an, bl, i, k, NULL, bound, nbound, &capm, &cap, &capbg);
                s_add_inst = 0;
            }
        }
    }
    // Luigi's Mansion: four grounds (the pillars, brawl_gimmick.c) each draw their own copy of one model: "StgManshon00Pillar#1" .. "#3"
    if (!strcmp(name, "MANSION")) {
        for (u32 i = 0; i < bl->n; i++) {
            if (bl->type[i] != 2) continue;
            int nm = brawl_bres_count(&bl->b[i], "3DModels(NW4R)");
            for (int k = 0; k < nm; k++) {
                const char *mn;
                u32 ms;
                if (!brawl_bres_file(&bl->b[i], "3DModels(NW4R)", k, &mn, &ms) || strcmp(mn, "StgManshon00Pillar")) continue;
                for (s_add_inst = 1; s_add_inst <= 3; s_add_inst++) stage_add_model(m, an, bl, i, k, NULL, bound, nbound, &capm, &cap, &capbg);
                s_add_inst = 0;
            }
        }
    }
    // Hanenbow: eight creature grounds (grPlanktonHanenbou) and sixteen water rings (grPlanktonHamon), each drawing its own copy:
    // "gr2_StgPlanktonHanenbou#1" .. "#7", "gr2_StgPlanktonHamon#1" .. "#15" (brawl_gimmick.c brawl_gimmick_pose_plankton)
    if (!strcmp(name, "PLANKTON")) {
        static const struct { const char *model; int copies; } kCopy[] = { { "gr2_StgPlanktonHanenbou", 7 }, { "gr2_StgPlanktonHamon", 15 } };
        for (u32 i = 0; i < bl->n; i++) {
            if (bl->type[i] != 2) continue;
            int nm = brawl_bres_count(&bl->b[i], "3DModels(NW4R)");
            for (int k = 0; k < nm; k++) {
                const char *mn;
                u32 ms;
                if (!brawl_bres_file(&bl->b[i], "3DModels(NW4R)", k, &mn, &ms)) continue;
                for (size_t q = 0; q < SM_ARRAY_COUNT(kCopy); q++) {
                    if (strcmp(mn, kCopy[q].model)) continue;
                    for (s_add_inst = 1; s_add_inst <= kCopy[q].copies; s_add_inst++) stage_add_model(m, an, bl, i, k, NULL, bound, nbound, &capm, &cap, &capbg);
                    s_add_inst = 0;
                }
            }
        }
    }
    stage_finish(m, an);
    m->load_ms = (f32)(now_ms() - t0);
    if (!m->nmodels) {
        snprintf(err, errlen, "%s: no stage models", path);
        brawl_stage_model_free(m);
        return false;
    }
    return true;
}

bool brawl_menu_scene_load(BrawlStageModel *m, const char *path, s32 index, const BrawlMenuModel *models, u32 n, s32 scn_index,
                           char *err, size_t errlen)
{
    f64 t0 = now_ms();
    memset(m, 0, sizeof *m);
    snprintf(m->name, sizeof m->name, "%s", path);
    rm_init(&m->rm);
    const BrawlFs *fs = brawl_fs();
    if (!fs) {
        snprintf(err, errlen, "the Brawl disc is not open");
        return false;
    }
    u32 size;
    u8 *file = brawl_fs_read(fs, path, &size);
    if (!file) {
        snprintf(err, errlen, "no %s", path);
        return false;
    }
    struct BrawlStageAnim *an = calloc(1, sizeof *an);
    m->anim = an;
    an->file = file;
    if (brawl_is_compressed(file, size)) {   // (the menus' archives are compressed whole)
        u32 raw_size;
        u8 *raw = brawl_decompress(file, size, &raw_size);
        if (raw) free(file), an->file = file = raw, size = raw_size;
    }
    if (!brawl_arc_parse(file, size, &an->arc)) {
        snprintf(err, errlen, "%s: not an ARC", path);
        brawl_stage_model_free(m);
        return false;
    }
    // the archive's own BRRES children (not a nested ARC's: those number their children afresh)
    an->bl = calloc(1, sizeof *an->bl);
    bres_collect(an->bl, &an->arc, 1);
    BresList *bl = an->bl;
    const s32 mtype = index & BRAWL_MENU_MODELDATA ? 2 : 1;
    index &= ~BRAWL_MENU_MODELDATA;
    s32 mi = -1;
    for (u32 i = 0; i < bl->n; i++) {
        if (bl->type[i] == mtype && bl->index[i] == index && mi < 0) mi = (s32)i;
        if (bl->type[i] != 1) continue;
        if (bl->index[i] == scn_index && !an->scn) {
            u32 ss;
            const u8 *sc = brawl_bres_file(&bl->b[i], "AnmScn(NW4R)", 0, NULL, &ss);
            if (sc && ss >= 0x44 && !memcmp(sc, "SCN0", 4)) an->scn = sc, an->scn_file = &bl->b[i];
        }
    }
    if (mi < 0) {
        snprintf(err, errlen, "%s: no BRRES %d", path, (int)index);
        brawl_stage_model_free(m);
        return false;
    }
    u32 cap = 0, capbg = 0, capm = 0;
    int nm = brawl_bres_count(&bl->b[mi], "3DModels(NW4R)");
    for (u32 q = 0; q < n; q++)
        for (int k = 0; k < nm; k++) {
            const char *mname;
            u32 msize;
            if (brawl_bres_file(&bl->b[mi], "3DModels(NW4R)", k, &mname, &msize) && !strcmp(mname, models[q].model))
                stage_add_model(m, an, bl, (u32)mi, k, &models[q], "", 0, &capm, &cap, &capbg);
        }
    stage_finish(m, an);
    m->load_ms = (f32)(now_ms() - t0);
    if (m->nmodels != n) {
        snprintf(err, errlen, "%s: %u of its %u models", path, m->nmodels, n);
        brawl_stage_model_free(m);
        return false;
    }
    return true;
}

static void push_u32(u32 **a, u32 *n, u32 v, u32 cap)
{
    (void)cap;
    (*a)[(*n)++] = v;
}

// The stage logic's pose of model `s` (brawl_ground.h), NULL none.
static const BrawlGrPoseModel *pose_of(const BrawlGrPose *pose, const StageMdl *s)
{
    for (u32 i = 0; pose && i < pose->n; i++) {
        const char *nm = pose->m[i].model;
        size_t l = strlen(nm);
        if (l && nm[l - 1] == '*' ? !strncmp(nm, s->name, l - 1) : !strcmp(nm, s->name)) return &pose->m[i];
    }
    return NULL;
}

// A model posed by the clip the stage logic names (loaded on first use; a held, non-looping frame).
static bool stage_mdl_pose_alt(StageMdl *s, const BrawlGrPoseModel *pm, RmMtx34 *world)
{
    if (!s->have_sk) return false;
    if (strcmp(s->alt_name, pm->clip)) {
        if (s->alt) brawl_clip_free(s->alt);
        s->alt = NULL;
        snprintf(s->alt_name, sizeof s->alt_name, "%s", pm->clip);
        u32 cs;
        const u8 *c = brawl_bres_find(&s->md.file, "AnmChr(NW4R)", pm->clip, &cs);
        BrawlClipInfo info;
        if (c) s->alt = brawl_clip_load(&s->md.file, c, cs, &s->bsk, &info);
    }
    if (!s->alt) return false;
    brawl_mdl_rest_world(&s->md, world);
    Mat43 out[SM_MAX_BONES];
    f32 t = pm->clip_frame < 0.0F ? 0.0F : pm->clip_frame > s->alt->length ? s->alt->length : pm->clip_frame;
    brawl_skel_pose_clip(&s->sk, s->alt, t, -1, false, NULL, out);
    for (u32 i = 0; i < s->bsk.nbones && i < s->md.nbones; i++)
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) world[i].m[r][k] = out[i].m[k][r];
    return true;
}

// The colour and texture animations of the clip the stage logic names, where the model's file has a CLR0 / SRT0 of that name (Lylat's
// ship: StgStarfox00ZGdiffCorneria, ...BattleShip, ...Warp beside their CHR0s), else its own; the draws they animate are found again.
static void stage_mdl_mat_clip(StageMdl *s, const char *clip)
{
    if (!strcmp(s->mat_name, clip)) return;
    snprintf(s->mat_name, sizeof s->mat_name, "%s", clip);
    BrawlMdl *md = &s->md;
    u32 cs = 0, ss = 0;
    const u8 *c = clip[0] ? brawl_bres_find(&md->file, "AnmClr(NW4R)", clip, &cs) : NULL;
    const u8 *t = clip[0] ? brawl_bres_find(&md->file, "AnmTexSrt(NW4R)", clip, &ss) : NULL;
    md->clr0 = c ? c : s->own_clr0, md->clr_size = c ? cs : s->own_clr_size;
    md->srt0 = t ? t : s->own_srt0, md->srt_size = t ? ss : s->own_srt_size;
    for (u32 d = 0; d < md->ndraws; d++) s->anim_mat[d] = brawl_mdl_material_animated(md, d);
}

static s32 mdl_bone(const StageMdl *s, const char *name)
{
    for (u32 b = 0; b < s->bsk.nbones && s->have_sk; b++)
        if (!strcmp(s->bsk.bone[b].name, name)) return (s32)b;
    return -1;
}

const BrawlStageFrame *brawl_stage_eval(BrawlStageModel *m, f32 frame) { return brawl_stage_eval_pose(m, frame, NULL); }

const BrawlStageFrame *brawl_stage_eval_pose(BrawlStageModel *m, f32 frame, const BrawlGrPose *pose)
{
    struct BrawlStageAnim *an = m ? m->anim : NULL;
    if (!an) return NULL;
    frame += an->clock0;   // the stage's own clock (the sim's, for its moving collision)
    if (!an->pal) {
        an->npal = m->npal;
        an->pal = malloc(sizeof *an->pal * (m->npal ? m->npal : 1));
        for (u32 i = 0; i < m->npal; i++) an->pal[i] = (Mat43){ { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
        an->vis_parts = malloc(sizeof *an->vis_parts * (an->nparts_total ? an->nparts_total : 1));
        an->vis_bg = malloc(sizeof *an->vis_bg * (an->nparts_total ? an->nparts_total : 1));
        an->vis_all = malloc(sizeof *an->vis_all * (an->nparts_total ? an->nparts_total : 1));
    }
    if (!pose && an->have_last && an->last_frame == frame) return &an->fr;
    an->have_last = !pose;
    an->last_frame = frame;
    an->nvis = an->nvisbg = an->nvisall = an->nmat = 0;
    // the scene the logic names (Delfino Plaza's leg), at its frame
    an->scn_ov = NULL;
    if (pose && pose->scene[0] && an->scn_file) {
        for (u32 i = 0; i < an->bl->n && !an->scn_ov; i++) {   // (the stage's scene file first, then every other one)
            const BrawlBres *sf = i == 0 ? an->scn_file : &an->bl->b[i - 1];
            if (i > 0 && (an->bl->type[i - 1] != 5 || sf == an->scn_file)) continue;
            u32 ss;
            const u8 *sc = brawl_bres_find(sf, "AnmScn(NW4R)", pose->scene, &ss);
            if (sc && ss >= 0x44 && !memcmp(sc, "SCN0", 4)) an->scn_ov = sc, an->scn_ov_file = sf, an->scn_ov_frame = pose->scene_frame;
        }
    }
    const char *hide = SM_ENV_ONCE("SM_BRAWL_HIDE");   // debugging: leave out the materials whose name has this (several: comma-separated)
    static RmMtx34 world[4096];
    u8 vis[4096];
    for (u32 kk = 0; kk < 3 * an->nmdl; kk++) {   // (three times over: the models by their rank, stage_draw_rank)
        StageMdl *s = &an->mdl[kk % an->nmdl];
        BrawlMdl *md = &s->md;
        if (md->nbones > 4096 || kk / an->nmdl != s->rank) continue;
        // (the gimmicks' overrides first, brawl_gimmick.h; one that only tints leaves the pose to the stage's)
        const BrawlGrPoseModel *pm = s->ov_on && (s->ov_hide || s->ov_frame || s->ov_rot) ? NULL : pose_of(pose, s);
        if ((s->ov_on && s->ov_hide) || (pm && pm->hidden)) {
            s->posed = false;
            continue;
        }
        if (s->mat_name[0] && !(pm && pm->clip[0] && pm->mat_frame_set)) stage_mdl_mat_clip(s, "");   // (back to its own)
        if (s->ov_on && (s->ov_frame || s->ov_rot)) {
            stage_mdl_pose_ov(s, frame, world);
            brawl_mdl_palette(md, world, &an->pal[s->slot0]);
            s->posed = false;   // (a frozen model poses again once the sim lets go of it)
        } else if (pm) {
            if (!pm->clip[0] || !stage_mdl_pose_alt(s, pm, world)) stage_mdl_pose(s, frame, world);
            if (pm->clip[0] && pm->mat_frame_set) stage_mdl_mat_clip(s, pm->clip);
            if (pm->scale != 0.0F && pm->scale != 1.0F)
                for (u32 i = 0; i < md->nbones; i++)
                    for (int r = 0; r < 3; r++)
                        for (int c = 0; c < 4; c++) world[i].m[r][c] *= pm->scale;
            if (pm->scale_y != 0.0F && pm->scale_y != 1.0F)   // (taller or flatter about the origin: Luigi's Mansion's rooms rising on their rebuild)
                for (u32 i = 0; i < md->nbones; i++)
                    for (int c = 0; c < 4; c++) world[i].m[1][c] *= pm->scale_y;
            if (pm->rot_y != 0.0F || pm->rot_z != 0.0F) {   // (Hanenbow's creatures along their flight; render side: libm is fine here)
                f32 a = pm->rot_z * (3.14159265F / 180.0F), b = pm->rot_y * (3.14159265F / 180.0F);
                f32 ca = cosf(a), sa = sinf(a), cb = cosf(b), sb = sinf(b);
                const f32 R[3][3] = { { ca * cb, -sa, ca * sb }, { sa * cb, ca, sa * sb }, { -sb, 0.0F, cb } };
                for (u32 i = 0; i < md->nbones; i++) {
                    RmMtx34 o;
                    for (int r = 0; r < 3; r++)
                        for (int c = 0; c < 4; c++) o.m[r][c] = R[r][0] * world[i].m[0][c] + R[r][1] * world[i].m[1][c] + R[r][2] * world[i].m[2][c];
                    world[i] = o;
                }
            }
            // placed at another model's bone as posed this frame (the props the town carries)
            if (pm->follow_model[0]) {
                for (u32 q = 0; q < an->nmdl; q++) {
                    StageMdl *ld = &an->mdl[q];
                    s32 b = strcmp(ld->name, pm->follow_model) ? -1 : mdl_bone(ld, pm->follow_bone);
                    if (b < 0 || ld->md.nbones > 4096) continue;
                    static RmMtx34 lw[4096];
                    const BrawlGrPoseModel *lp = pose_of(pose, ld);
                    if (!lp || !lp->clip[0] || !stage_mdl_pose_alt(ld, lp, lw)) stage_mdl_pose(ld, frame, lw);
                    RmMtx34 L = lw[b];
                    if (lp && lp->scale != 0.0F && lp->scale != 1.0F)
                        for (int r = 0; r < 3; r++)
                            for (int c = 0; c < 4; c++) L.m[r][c] *= lp->scale;
                    for (u32 i = 0; i < md->nbones; i++) {
                        RmMtx34 o;
                        for (int r = 0; r < 3; r++) {
                            for (int c = 0; c < 4; c++)
                                o.m[r][c] = L.m[r][0] * world[i].m[0][c] + L.m[r][1] * world[i].m[1][c] + L.m[r][2] * world[i].m[2][c] + (c == 3 ? L.m[r][3] : 0.0F);
                        }
                        world[i] = o;
                    }
                    break;
                }
            }
            for (u32 i = 0; i < md->nbones; i++) world[i].m[0][3] += pm->offset.x, world[i].m[1][3] += pm->offset.y, world[i].m[2][3] += pm->offset.z;
            brawl_mdl_palette(md, world, &an->pal[s->slot0]);
            s->posed = false;
        } else if (!s->frozen || !s->posed) {
            stage_mdl_pose(s, frame, world);
            brawl_mdl_palette(md, world, &an->pal[s->slot0]);
            s->posed = true;
        }
        for (u32 b = 0; b < md->nbones; b++) vis[b] = (md->bone[b].flags & 0x100) != 0;
        if (s->ov_on && s->ov_frame) {
            if (s->ov_vis0) {   // (held at the clip's end: the sim's frame runs on past it)
                f32 vt = s->ov_t, vlen = s->ov_clip ? s->ov_clip->length : (f32)be_u16(s->ov_vis0 + 0x1C);
                brawl_mdl_vis0_apply(&md->file, s->ov_vis0, s->ov_vis_size, md, vt > vlen ? vlen : vt, vis);
            }
        } else if (s->vis0) {
            brawl_mdl_vis0_apply(&md->file, s->vis0, s->vis_size, md, pm && pm->clip[0] ? pm->clip_frame : s->held ? s->hold : s->frozen ? 0.0F : frame, vis);
        }
        for (u32 h = 0; pose && h < pose->nhide; h++) {
            s32 b = mdl_bone(s, pose->hide_bone[h]);
            if (b >= 0 && (u32)b < md->nbones) vis[b] = 0;
        }
        f32 mframe = pm && pm->mat_frame_set ? pm->mat_frame : s->held ? s->hold : frame;
        for (u32 o = 0; o < md->ndraws; o++) {
            const u32 d = s->order ? s->order[o] : o;
            const BrawlMdlDraw *dc = &md->draw[d];
            if (dc->part < 0 || (dc->vis < md->nbones && !vis[dc->vis])) continue;
            if (hide && hide_match(hide, brawl_mdl_material_name(md, dc->mat))) continue;
            if (s->far[d]) push_u32(&an->vis_bg, &an->nvisbg, (u32)dc->part, 0);
            else push_u32(&an->vis_parts, &an->nvis, (u32)dc->part, 0);
            push_u32(&an->vis_all, &an->nvisall, (u32)dc->part, 0);
            if (!s->anim_mat[d]) continue;
            if (an->nmat >= an->capmat) {
                an->capmat = an->capmat ? an->capmat * 2 : 32;
                an->mat = realloc(an->mat, sizeof *an->mat * an->capmat);
                an->mat_part = realloc(an->mat_part, sizeof *an->mat_part * an->capmat);
            }
            if (brawl_mdl_material_at(md, &an->keys, s->tex, d, mframe, &an->mat[an->nmat])) an->mat_part[an->nmat++] = (u32)dc->part;
        }
    }
    BrawlStageFrame *f = &an->fr;
    f->pal = an->pal;
    f->npal = an->npal;
    f->parts = an->vis_parts, f->nparts = an->nvis;
    f->bg = an->vis_bg, f->nbg = an->nvisbg;
    f->all = an->vis_all, f->nall = an->nvisall;
    f->part_lset = an->part_lset, f->part_fog = an->part_fog;
    f->nmat = an->nmat, f->mat_part = an->mat_part, f->mat = an->mat;
    f->scene = an->scn != NULL;
    return f;
}

// --- the scene (SCN0; ref: ogws g3d_resanmscn.h, g3d_reslightset.h, g3d_resanmlight.h/.cpp,
// g3d_resanmamblight.h, g3d_resanmfog.h; Brawl's stages are revision 4: the info block at 0x30) ------

static const u8 *scn_entry(const BrawlBres *f, const u8 *scn, u32 arr_off, u32 count_off, u32 esize, u32 i)
{
    u32 info = be_u32(scn + 8) >= 5 ? 0x34 : 0x30;
    if (i >= be_u16(scn + info + count_off)) return NULL;
    s32 o = be_s32(scn + arr_off);
    const u8 *e = scn + o + esize * i;
    return o && e >= f->p && e + esize <= f->p + f->size ? e : NULL;
}

static f32 scn_frame(const u8 *scn, f32 frame)
{
    u32 info = be_u32(scn + 8) >= 5 ? 0x34 : 0x30;
    return brawl_anm_frame(frame, be_u16(scn + info), be_u32(scn + info + 4) != 0);
}

static const char *scn_name(const BrawlBres *f, const u8 *base, s32 off)
{
    const u8 *p = base + off;
    return off && p > f->p && p < f->p + f->size ? (const char *)p : "";
}

static void col3(u32 c, f32 *o)
{
    o[0] = (f32)(c >> 24) / 255.0F, o[1] = (f32)((c >> 16) & 255) / 255.0F, o[2] = (f32)((c >> 8) & 255) / 255.0F;
}

// GXInitLightDistAttn / GXInitLightSpot (the GX SDK's formulas, as melee_stagegfx.c has them)
static void gx_dist_attn(f32 ref_dist, f32 ref_br, u32 func, f32 *k)
{
    k[0] = 1.0F, k[1] = 0.0F, k[2] = 0.0F;
    if (ref_dist < 0.0F || ref_br <= 0.0F || ref_br >= 1.0F) return;
    switch (func) {
    case 1: k[1] = (1.0F - ref_br) / (ref_br * ref_dist); break;
    case 2: k[1] = 0.5F * (1.0F - ref_br) / (ref_br * ref_dist), k[2] = 0.5F * (1.0F - ref_br) / (ref_br * ref_dist * ref_dist); break;
    case 3: k[2] = (1.0F - ref_br) / (ref_br * ref_dist * ref_dist); break;
    default: break;
    }
}

static void gx_spot(f32 cutoff, u32 func, f32 *a)
{
    a[0] = 1.0F, a[1] = 0.0F, a[2] = 0.0F;
    if (cutoff <= 0.0F || cutoff > 90.0F) return;
    f32 cr = cosf(cutoff * 3.14159265F / 180.0F), d;
    switch (func) {
    case 1: a[0] = -1000.0F * cr, a[1] = 1000.0F; break;
    case 2: a[0] = -cr / (1.0F - cr), a[1] = 1.0F / (1.0F - cr); break;
    case 3: a[0] = 0.0F, a[1] = -cr / (1.0F - cr), a[2] = 1.0F / (1.0F - cr); break;
    case 4: d = (1.0F - cr) * (1.0F - cr); a[0] = cr * (cr - 2.0F) / d, a[1] = 2.0F / d, a[2] = -1.0F / d; break;
    case 5: d = (1.0F - cr) * (1.0F - cr); a[0] = -4.0F * cr / d, a[1] = 4.0F * (1.0F + cr) / d, a[2] = -4.0F / d; break;
    case 6: d = (1.0F - cr) * (1.0F - cr); a[0] = 1.0F - 2.0F * cr * cr / d, a[1] = 4.0F * cr / d, a[2] = -2.0F / d; break;
    default: break;
    }
}

// Light `l` of the scene (ResAnmLight::GetAnmResult) at frame t; false when disabled.
static bool scn_light(const BrawlBres *f, const u8 *scn, const u8 *e, f32 t, BrawlLight *o)
{
    u32 fl = be_u32(e + 0x1C);
    bool en = (fl & 4) != 0;
    if (!(fl & (1u << 23))) {   // the enable flag is animated: a bit a frame
        s32 off = be_s32(e + 0x20);
        const u8 *bits = off ? e + 0x20 + off : NULL;
        u32 fi = (u32)t;
        if (bits && bits + 4 * (fi / 32 + 1) <= f->p + f->size) en = (be_u32(bits + 4 * (fi / 32)) & (0x80000000u >> (fi % 32))) != 0;
    }
    if (!en) return false;
    (void)scn;
    memset(o, 0, sizeof *o);
    u32 type = fl & 3;
    Vec3 pos = { brawl_anm_value(f, e + 0x24, (fl & (1u << 19)) != 0, t), brawl_anm_value(f, e + 0x28, (fl & (1u << 20)) != 0, t),
                 brawl_anm_value(f, e + 0x2C, (fl & (1u << 21)) != 0, t) };
    Vec3 aim = { brawl_anm_value(f, e + 0x34, (fl & (1u << 24)) != 0, t), brawl_anm_value(f, e + 0x38, (fl & (1u << 25)) != 0, t),
                 brawl_anm_value(f, e + 0x3C, (fl & (1u << 26)) != 0, t) };
    col3(brawl_anm_color(f, e + 0x30, (fl & (1u << 22)) != 0, t), o->col);
    Vec3 d = { aim.x - pos.x, aim.y - pos.y, aim.z - pos.z };
    f32 l = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    d = l > 1e-9F ? (Vec3){ d.x / l, d.y / l, d.z / l } : (Vec3){ 0, -1, 0 };
    o->a[0] = 1.0F, o->k[0] = 1.0F;
    if (type == 1) {   // directional: from its position toward its aim
        o->type = BRAWL_LIGHT_INFINITE;
        o->pos = (Vec3){ -d.x, -d.y, -d.z };
    } else {
        o->type = type == 2 ? BRAWL_LIGHT_SPOT : BRAWL_LIGHT_POINT;
        o->pos = pos;
        o->dir = d;
        gx_dist_attn(brawl_anm_value(f, e + 0x44, (fl & (1u << 28)) != 0, t), brawl_anm_value(f, e + 0x48, (fl & (1u << 29)) != 0, t),
                     be_u32(e + 0x40), o->k);
        if (type == 2) gx_spot(brawl_anm_value(f, e + 0x50, (fl & (1u << 27)) != 0, t), be_u32(e + 0x4C), o->a);
    }
    o->spec = (fl & 8) != 0;
    if (o->spec) {
        col3(brawl_anm_color(f, e + 0x54, (fl & (1u << 30)) != 0, t), o->spec_col);
        o->shininess = brawl_anm_value(f, e + 0x58, (fl & (1u << 31)) != 0, t);
    }
    return true;
}

static const u8 *scn_find(const BrawlBres *f, const u8 *scn, u32 arr_off, u32 count_off, u32 esize, const char *name)
{
    for (u32 i = 0;; i++) {
        const u8 *e = scn_entry(f, scn, arr_off, count_off, esize, i);
        if (!e) return NULL;
        if (!strcmp(scn_name(f, e, be_s32(e + 8)), name)) return e;
    }
}

bool brawl_scn_lights(const BrawlBres *f, const u8 *scn, f32 frame, s32 set, BrawlLightSet *out)
{
    memset(out, 0, sizeof *out);
    out->amb[0] = out->amb[1] = out->amb[2] = 1.0F;
    if (!f || !scn || set < 0) return false;
    const u8 *ls = scn_entry(f, scn, 0x14, 8, 0x4C, (u32)set);
    if (!ls) return false;
    f32 t = scn_frame(scn, frame);
    s32 ao = be_s32(ls + 0x14);
    if (ao) {
        const u8 *amb = scn_find(f, scn, 0x18, 10, 0x1C, scn_name(f, ls, ao));
        if (amb) {
            u32 fl = be_u32(amb + 0x14);
            col3(brawl_anm_color(f, amb + 0x18, (fl & 0x80000000u) != 0, t), out->amb);
            out->have_amb = true;
        }
    }
    u32 n = ls[0x1A];
    for (u32 k = 0; k < n && k < 8; k++) {
        s32 no = be_s32(ls + 0x1C + 4 * k);
        if (!no) continue;
        const u8 *le = scn_find(f, scn, 0x1C, 12, 0x5C, scn_name(f, ls + 0x1C, no));
        if (le && out->n < BRAWL_MAX_LIGHTS && scn_light(f, scn, le, t, &out->l[out->n])) out->n++;
    }
    return true;
}

bool brawl_scn_fog(const BrawlBres *f, const u8 *scn, f32 frame, s32 fog, BrawlFog *out)
{
    memset(out, 0, sizeof *out);
    if (!f || !scn || fog < 0) return false;
    const u8 *e = scn_entry(f, scn, 0x20, 14, 0x28, (u32)fog);
    if (!e) return false;
    f32 t = scn_frame(scn, frame);
    u32 fl = be_u32(e + 0x14);
    out->type = be_u32(e + 0x18);
    out->start = brawl_anm_value(f, e + 0x1C, (fl & (1u << 29)) != 0, t);
    out->end = brawl_anm_value(f, e + 0x20, (fl & (1u << 30)) != 0, t);
    col3(brawl_anm_color(f, e + 0x24, (fl & (1u << 31)) != 0, t), out->col);
    return out->type != 0;
}

bool brawl_stage_lights(const BrawlStageModel *m, f32 frame, s32 set, BrawlLightSet *out)
{
    const struct BrawlStageAnim *an = m ? m->anim : NULL;
    if (!an || !an->scn) {
        memset(out, 0, sizeof *out);
        out->amb[0] = out->amb[1] = out->amb[2] = 1.0F;
        return false;
    }
    // (a scene override, BrawlStageAnim.scn_ov, plays at its own frame)
    return brawl_scn_lights(an->scn_ov ? an->scn_ov_file : an->scn_file, an->scn_ov ? an->scn_ov : an->scn, an->scn_ov ? an->scn_ov_frame : frame + an->clock0, set, out);
}

bool brawl_stage_fog(const BrawlStageModel *m, f32 frame, s32 fog, BrawlFog *out)
{
    const struct BrawlStageAnim *an = m ? m->anim : NULL;
    if (!an || !an->scn) {
        memset(out, 0, sizeof *out);
        return false;
    }
    return brawl_scn_fog(an->scn_ov ? an->scn_ov_file : an->scn_file, an->scn_ov ? an->scn_ov : an->scn, an->scn_ov ? an->scn_ov_frame : frame + an->clock0, fog, out);
}

// --- scene cameras (SCN0 ResAnmCamera; ref: ogws g3d_resanmcamera.h/.cpp GetAnmResult, g3d_camera.cpp UpdateCameraMtx) ----

u32 brawl_scn_frames(const u8 *scn, bool *loop)
{
    u32 info = be_u32(scn + 8) >= 5 ? 0x34 : 0x30;
    if (loop) *loop = be_u32(scn + info + 4) != 0;
    return be_u16(scn + info);
}

u32 brawl_scn_camera_count(const BrawlBres *f, const u8 *scn)
{
    u32 info = be_u32(scn + 8) >= 5 ? 0x34 : 0x30;
    (void)f;
    return be_u16(scn + info + 0x10);
}

const char *brawl_scn_camera_name(const BrawlBres *f, const u8 *scn, u32 i)
{
    const u8 *e = scn_entry(f, scn, 0x24, 0x10, 0x5C, i);
    return e ? scn_name(f, e, be_s32(e + 8)) : NULL;
}

bool brawl_scn_camera(const BrawlBres *f, const u8 *scn, u32 i, f32 frame, BrawlSceneCamera *o)
{
    memset(o, 0, sizeof *o);
    const u8 *e = scn_entry(f, scn, 0x24, 0x10, 0x5C, i);
    if (!e) return false;
    f32 t = scn_frame(scn, frame);
    u32 fl = be_u32(e + 0x18);
#define CV(off, bit) brawl_anm_value(f, e + (off), (fl & (1u << (bit))) != 0, t)
    o->aim = (fl & 1) != 0;
    o->ortho = be_u32(e + 0x14) != 0;   // GXProjectionType: 0 perspective? (GX_PERSPECTIVE = 0), GX_ORTHOGRAPHIC = 1
    o->pos = (Vec3){ CV(0x20, 17), CV(0x24, 18), CV(0x28, 19) };
    o->aspect = CV(0x2C, 20), o->znear = CV(0x30, 21), o->zfar = CV(0x34, 22);
    o->fovy = CV(0x54, 23);
    o->ortho_height = CV(0x58, 24);
    f32(*m)[4] = o->view;
    Vec3 p = o->pos;
    if (o->aim) {
        Vec3 aim = { CV(0x44, 25), CV(0x48, 26), CV(0x4C, 27) };
        f32 twist = CV(0x50, 28);
        o->target = aim;
        o->twist = twist;
        Vec3 back = { p.x - aim.x, p.y - aim.y, p.z - aim.z };
        if (back.x == 0.0F && back.z == 0.0F) {
            memset(m, 0, 12 * sizeof(f32));
            m[0][0] = 1.0F, m[0][3] = -p.x;
            if (back.y <= 0.0F) m[1][2] = 1.0F, m[1][3] = -p.z, m[2][1] = -1.0F, m[2][3] = p.y;
            else m[1][2] = -1.0F, m[1][3] = p.z, m[2][1] = 1.0F, m[2][3] = -p.y;
        } else {
            Vec3 r = { back.z, 0.0F, -back.x };
            f32 bl = sqrtf(back.x * back.x + back.y * back.y + back.z * back.z), rl = sqrtf(r.x * r.x + r.z * r.z);
            back = (Vec3){ back.x / bl, back.y / bl, back.z / bl };
            r = (Vec3){ r.x / rl, 0.0F, r.z / rl };
            Vec3 u = { back.y * r.z - back.z * r.y, back.z * r.x - back.x * r.z, back.x * r.y - back.y * r.x };
            f32 rad = twist * 3.14159265F / 180.0F, st = sinf(rad), ct = cosf(rad);
            Vec3 right = { st * u.x + ct * r.x, st * u.y, st * u.z + ct * r.z };
            Vec3 up = { ct * u.x - st * r.x, ct * u.y, ct * u.z - st * r.z };
            const Vec3 rows[3] = { right, up, back };
            for (int k = 0; k < 3; k++)
                m[k][0] = (&rows[k].x)[0], m[k][1] = (&rows[k].x)[1], m[k][2] = (&rows[k].x)[2],
                m[k][3] = -(p.x * rows[k].x + p.y * rows[k].y + p.z * rows[k].z);
        }
    } else {
        Vec3 rot = { CV(0x38, 29), CV(0x3C, 30), CV(0x40, 31) };
        o->target = rot;   // (degrees)
        const f32 d2r = 3.14159265F / 180.0F;
        f32 sx = sinf(rot.x * d2r), cx = cosf(rot.x * d2r), sy = sinf(rot.y * d2r), cy = cosf(rot.y * d2r);
        f32 sz = sinf(rot.z * d2r), cz = cosf(rot.z * d2r);
        const Vec3 rows[3] = { { sx * sy * sz + cy * cz, cx * sz, sx * cy * sz - sy * cz },
                               { sx * sy * cz - cy * sz, cx * cz, sx * cy * cz + sy * sz },
                               { cx * sy, -sx, cx * cy } };
        for (int k = 0; k < 3; k++)
            m[k][0] = rows[k].x, m[k][1] = rows[k].y, m[k][2] = rows[k].z,
            m[k][3] = -(p.x * rows[k].x + p.y * rows[k].y + p.z * rows[k].z);
    }
#undef CV
    return true;
}

// A camera entry (0x5C bytes, revision 4; the menus' scenes hold their values in place): position 0x20, aspect 0x2C,
// near 0x30, far 0x34, rotation 0x38, aim 0x44, twist 0x50, vertical field of view 0x54 (degrees), ortho height 0x58.
bool brawl_stage_camera(const BrawlStageModel *m, s32 cam, BrawlSceneCamera *out)
{
    memset(out, 0, sizeof *out);
    const struct BrawlStageAnim *an = m ? m->anim : NULL;
    if (!an || !an->scn || cam < 0) return false;
    const u8 *e = scn_entry(an->scn_file, an->scn, 0x24, 16, 0x5C, (u32)cam);
    if (!e) return false;
    out->pos = (Vec3){ be_f32(e + 0x20), be_f32(e + 0x24), be_f32(e + 0x28) };
    out->aspect = be_f32(e + 0x2C);
    out->znear = be_f32(e + 0x30);
    out->zfar = be_f32(e + 0x34);
    out->aim = true;
    out->target = (Vec3){ be_f32(e + 0x44), be_f32(e + 0x48), be_f32(e + 0x4C) };
    out->twist = be_f32(e + 0x50);
    out->fovy = be_f32(e + 0x54);
    return out->fovy > 0.0F && out->zfar > out->znear;
}

u32 brawl_menu_model_eval(BrawlStageModel *m, u32 k, const BrawlMenuFrames *f, Mat43 *pal, u32 *parts, u32 *mat_part, RmDraw *mat,
                          u32 capmat, u32 *nmat)
{
    *nmat = 0;
    struct BrawlStageAnim *an = m ? m->anim : NULL;
    if (!an || k >= an->nmdl) return 0;
    StageMdl *s = &an->mdl[k];
    BrawlMdl *md = &s->md;
    if (md->nbones > 512) return 0;
    RmMtx34 world[512];
    u8 vis[512];
    stage_mdl_pose(s, f->chr, world);
    brawl_mdl_palette(md, world, &pal[s->slot0]);
    for (u32 b = 0; b < md->nbones; b++) vis[b] = (md->bone[b].flags & 0x100) != 0;
    if (s->vis0) brawl_mdl_vis0_apply(&md->file, s->vis0, s->vis_size, md, f->vis, vis);
    md->split_frames = true, md->pat_frame = f->pat, md->srt_frame = f->srt;
    u32 n = 0;
    for (u32 o = 0; o < md->ndraws; o++) {
        const u32 d = s->order ? s->order[o] : o;
        const BrawlMdlDraw *dc = &md->draw[d];
        if (dc->part < 0 || (dc->vis < md->nbones && !vis[dc->vis])) continue;
        parts[n++] = (u32)dc->part;
        if (s->anim_mat[d] && *nmat < capmat && brawl_mdl_material_at(md, &an->keys, s->tex, d, f->clr, &mat[*nmat])) mat_part[(*nmat)++] = (u32)dc->part;
    }
    md->split_frames = false;
    return n;
}

bool brawl_menu_model_node(BrawlStageModel *m, u32 k, const char *bone, f32 chr, Mat43 *out)
{
    struct BrawlStageAnim *an = m ? m->anim : NULL;
    if (!an || k >= an->nmdl) return false;
    StageMdl *s = &an->mdl[k];
    s32 b = mdl_bone(s, bone);
    if (b < 0 || s->md.nbones > 512) return false;
    RmMtx34 world[512];
    stage_mdl_pose(s, chr, world);
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) out->m[c][r] = world[b].m[r][c];
    return true;
}

bool brawl_stage_model_set_texture(BrawlStageModel *m, const char *tex, const RmImage *im)
{
    struct BrawlStageAnim *an = m ? m->anim : NULL;
    if (!an || !im || !im->rgba || !m->rm.t) return false;
    bool done = false;
    for (u32 k = 0; k < an->nmdl; k++) {
        const BrawlMdl *md = &an->mdl[k].md;
        for (u32 t = 0; t < md->ntexname && t < m->rm.nt; t++) {
            if (strcmp(md->texname[t], tex)) continue;
            RmTexture *rt = &m->rm.t[t];
            u8 *px = malloc((size_t)im->w * im->h * 4);
            if (!px) return done;
            memcpy(px, im->rgba, (size_t)im->w * im->h * 4);
            free(rt->rgba);
            rt->rgba = px, rt->w = (u16)im->w, rt->h = (u16)im->h, rt->levels = 1;   // (the file's levels went with its image)
            if (t < an->keys.nt) an->keys.t[t].w = rt->w, an->keys.t[t].h = rt->h;
            done = true;
        }
    }
    return done;
}

void brawl_stage_model_free(BrawlStageModel *m)
{
    rm_free(&m->rm);
    free(m->parts);
    free(m->bg);
    struct BrawlStageAnim *an = m->anim;
    if (an) {
        for (u32 k = 0; k < an->nmdl; k++) {
            StageMdl *s = &an->mdl[k];
            if (s->clip) brawl_clip_free(s->clip);
            if (s->alt) brawl_clip_free(s->alt);
            if (s->have_sk) {
                free((void *)s->sk.parent);
                free((void *)s->sk.rest_translate);
                free((void *)s->sk.rest_rotate);
                free((void *)s->sk.rest_scale);
                brawl_skeleton_free(&s->bsk);
            }
            free(s->tex);
            free(s->far);
            free(s->order);
            free(s->anim_mat);
            brawl_mdl_close(&s->md);
        }
        free(an->mdl);
        if (an->bl) bres_list_free(an->bl);
        free(an->bl);
        brawl_arc_free(&an->arc);
        free(an->file);
        free(an->keys.t);
        free(an->part_lset);
        free(an->part_fog);
        free(an->pal);
        free(an->vis_parts);
        free(an->vis_bg);
        free(an->vis_all);
        free(an->mat);
        free(an->mat_part);
        asset_clips_free(an->aclips);
        free(an);
    }
    memset(m, 0, sizeof *m);
}

const char *brawl_stage_part_name(const BrawlStageModel *m, u32 part)
{
    const struct BrawlStageAnim *an = m ? m->anim : NULL;
    for (u32 k = 0; an && k < an->nmdl; k++)
        for (u32 d = 0; d < an->mdl[k].md.ndraws; d++)
            if (an->mdl[k].md.draw[d].part == (s32)part) return brawl_mdl_material_name(&an->mdl[k].md, an->mdl[k].md.draw[d].mat);
    return "";
}

// The CPU copy of the model can go once uploaded (the animation keeps what it needs).
void brawl_stage_model_drop_rm(BrawlStageModel *m) { rm_free(&m->rm); }

// --- UI art --------------------------------------------------------------------------------------

// The menus' fighter ids by ftKind: MenSelchrFaceB<id>0.brres / texture number id * 10 + costume + 1,
// InfStc and InfFace the same number, MenSelchrChrFace id + 1. Read off the files' own contents
// (contact sheets of every id; claim brawl.art.menu-id): ftKind 0..15 keep their number (Nana, 16,
// shares the Ice Climbers' 15), Marth 17 .. Ganondorf 20 and Meta Knight 22 .. R.O.B. 35 are one
// lower, Wario is 37 (his costumes 6..11 continue as 377..382), Jigglypuff 36, Toon Link 40, Wolf
// 43, Snake 45, Sonic 46. Giga Bowser and Wario-Man have none.
static const s16 kMenuId[][2] = {
    { 0x00, 0 }, { 0x01, 1 }, { 0x02, 2 }, { 0x03, 3 }, { 0x04, 4 }, { 0x05, 5 }, { 0x06, 6 }, { 0x07, 7 },
    { 0x08, 8 }, { 0x09, 9 }, { 0x0A, 10 }, { 0x0B, 11 }, { 0x0C, 12 }, { 0x0D, 13 }, { 0x0E, 14 }, { 0x0F, 15 },
    { 0x10, 15 }, { 0x11, 16 }, { 0x12, 17 }, { 0x13, 18 }, { 0x14, 19 }, { 0x15, 37 }, { 0x16, 21 }, { 0x17, 22 },
    { 0x18, 23 }, { 0x19, 24 }, { 0x1A, 25 }, { 0x1B, 26 }, { 0x1C, 27 }, { 0x1D, 28 }, { 0x1E, 29 }, { 0x1F, 30 },
    { 0x20, 31 }, { 0x21, 32 }, { 0x22, 33 }, { 0x23, 34 }, { 0x25, 36 }, { 0x29, 40 }, { 0x2C, 43 }, { 0x2E, 45 },
    { 0x2F, 46 },
};

s32 brawl_menu_id(s32 kind)
{
    for (size_t i = 0; i < sizeof kMenuId / sizeof kMenuId[0]; i++)
        if (kMenuId[i][0] == kind) return kMenuId[i][1];
    const BrawlFighterFiles *ff = brawl_fighter_by_kind(kind);
    return ff && ff->mod ? ff->menu_id : -1;
}

static bool image_from_file(const char *path, const char *tex, RmImage *out)
{
    memset(out, 0, sizeof *out);
    const BrawlFs *fs = brawl_fs();
    if (!fs) return false;
    u32 size;
    u8 *f = brawl_fs_read(fs, path, &size);
    if (!f) return false;
    bool ok = false;
    BrawlArc arc;
    BrawlTexLib *tl = calloc(1, sizeof *tl);
    BresList *bl = calloc(1, sizeof *bl);
    if (!memcmp(f, "bres", 4)) {
        BrawlBres b;
        if (brawl_bres_open(&b, f, size)) {
            brawl_texlib_add(tl, &b);
            ok = brawl_texlib_image(tl, tex, NULL, out);
        }
    } else if (brawl_arc_parse(f, size, &arc)) {
        bres_collect(bl, &arc, 0);
        for (u32 i = 0; i < bl->n; i++) brawl_texlib_add(tl, &bl->b[i]);
        ok = brawl_texlib_image(tl, tex, NULL, out);
        bres_list_free(bl);
        brawl_arc_free(&arc);
    }
    free(bl);
    free(tl);
    free(f);
    return ok;
}

// As image_from_file, but if the texture is not named `tex` decode the BRRES's first texture
// (Project REX's portrait files for some added fighters carry a donor's texture name).
static bool image_from_file_loose(const char *path, const char *tex, RmImage *out)
{
    if (image_from_file(path, tex, out)) return true;
    memset(out, 0, sizeof *out);
    const BrawlFs *fs = brawl_fs();
    if (!fs) return false;
    u32 size;
    u8 *f = brawl_fs_read(fs, path, &size);
    if (!f) return false;
    bool ok = false;
    BrawlBres b;
    if (brawl_bres_open(&b, f, size)) {
        BrawlTexLib *tl = calloc(1, sizeof *tl);
        brawl_texlib_add(tl, &b);
        int n = brawl_bres_count(&b, "Textures(NW4R)");
        for (int i = 0; i < n && !ok; i++) {
            const char *nm = "";
            if (brawl_bres_file(&b, "Textures(NW4R)", i, &nm, NULL) && nm)
                ok = brawl_texlib_image(tl, nm, nm, out);
        }
        free(tl);
    }
    free(f);
    return ok;
}

struct BrawlMenuFile {
    u8 *file;
    BrawlBres *b;
    u32 n, cap;
    u8 **owned;
    u32 nowned, cap_owned;
    BrawlArc *arcs;
    u32 narcs, cap_arcs;
};

static void menu_collect(BrawlMenuFile *f, const BrawlArc *a, int depth)
{
    for (u32 i = 0; i < a->nchildren; i++) {
        u8 *own = NULL;
        u32 sz;
        const u8 *b = brawl_arc_child_bytes(a, i, &sz, &own);
        if (own) {
            if (f->nowned == f->cap_owned) f->owned = realloc(f->owned, sizeof *f->owned * (f->cap_owned = f->cap_owned ? 2 * f->cap_owned : 16));
            f->owned[f->nowned++] = own;
        }
        if (!b || sz < 4) continue;
        if (!memcmp(b, "bres", 4)) {
            if (f->n == f->cap) f->b = realloc(f->b, sizeof *f->b * (f->cap = f->cap ? 2 * f->cap : 32));
            if (brawl_bres_open(&f->b[f->n], b, sz)) f->n++;
        } else if (!memcmp(b, "ARC", 3) && depth < 2) {
            BrawlArc *in = malloc(sizeof *in);
            if (in && brawl_arc_parse(b, sz, in)) {
                menu_collect(f, in, depth + 1);
                if (f->narcs == f->cap_arcs) f->arcs = realloc(f->arcs, sizeof *f->arcs * (f->cap_arcs = f->cap_arcs ? 2 * f->cap_arcs : 8));
                f->arcs[f->narcs++] = *in;
            }
            free(in);
        }
    }
}

BrawlMenuFile *brawl_menu_file_open(const BrawlFs *fs, const char *path)
{
    if (!fs) return NULL;
    u32 size;
    u8 *d = brawl_fs_read(fs, path, &size);
    if (!d) return NULL;
    BrawlMenuFile *f = calloc(1, sizeof *f);
    f->file = d;
    BrawlArc arc;
    if (size >= 4 && !memcmp(d, "bres", 4)) {
        f->b = calloc(1, sizeof *f->b);
        f->cap = 1;
        if (brawl_bres_open(&f->b[0], d, size)) f->n = 1;
    } else if (brawl_arc_parse(d, size, &arc)) {
        menu_collect(f, &arc, 0);
        if (f->narcs == f->cap_arcs) f->arcs = realloc(f->arcs, sizeof *f->arcs * (f->cap_arcs = f->cap_arcs ? 2 * f->cap_arcs : 8));
        f->arcs[f->narcs++] = arc;
    }
    if (!f->n) {
        brawl_menu_file_close(f);
        return NULL;
    }
    return f;
}

bool brawl_menu_file_image(const BrawlMenuFile *f, const char *tex, RmImage *out)
{
    memset(out, 0, sizeof *out);
    if (!f) return false;
    for (u32 i = 0; i < f->n; i++) {
        u32 ts = 0, ps = 0;
        const u8 *t = brawl_bres_find(&f->b[i], "Textures(NW4R)", tex, &ts);
        if (!t) continue;
        const u8 *p = brawl_bres_find(&f->b[i], "Palettes(NW4R)", tex, &ps);
        for (u32 k = 0; !p && k < f->n; k++) p = brawl_bres_find(&f->b[k], "Palettes(NW4R)", tex, &ps);
        return brawl_tex0_decode(t, ts, p, ps, out);
    }
    return false;
}

void brawl_menu_file_close(BrawlMenuFile *f)
{
    if (!f) return;
    for (u32 i = 0; i < f->nowned; i++) free(f->owned[i]);
    for (u32 i = 0; i < f->narcs; i++) brawl_arc_free(&f->arcs[i]);
    free(f->owned);
    free(f->arcs);
    free(f->b);
    free(f->file);
    free(f);
}

bool brawl_portrait_load(s32 kind, s32 costume, RmImage *out)
{
    s32 id = brawl_menu_id(kind);
    char path[128], tex[48];
    if (id < 0) return false;
    snprintf(path, sizeof path, "menu/common/char_bust_tex/MenSelchrFaceB%02d0.brres", (int)id);
    snprintf(tex, sizeof tex, "MenSelchrFaceB.%03d", (int)(id * 10 + costume + 1));
    return image_from_file(path, tex, out);
}

bool brawl_css_icon_load(s32 kind, RmImage *out)
{
    s32 id = brawl_menu_id(kind);
    char tex[48];
    if (id < 0) return false;
    const bool mod = brawl_fighter_by_kind(kind) && brawl_fighter_by_kind(kind)->mod;
    snprintf(tex, sizeof tex, "MenSelchrChrFace.%03d", (int)id + 1);
    if (!mod) return image_from_file("menu2/sc_selcharacter_en.pac", tex, out);
    // (Project REX replaces the menus' texture archive with its own menu2/sc_selcharacter.pac, which holds the
    // added fighters' icons next to the vanilla ones)
    static const char *const kFiles[2] = { "menu2/sc_selcharacter.pac", "menu2/sc_selcharacter_en.pac" };
    for (int f = 0; f < 2; f++) {
        if (image_from_file(kFiles[f], tex, out)) return true;
        char alt[48];
        snprintf(alt, sizeof alt, "MenSelchrChrFace.%04d", (int)id + 1);
        if (image_from_file(kFiles[f], alt, out)) return true;
        snprintf(alt, sizeof alt, "MenSelchrChrFace.%03d", (int)id * 10 + 1);
        if (image_from_file(kFiles[f], alt, out)) return true;
        rm_image_free(out);
        memset(out, 0, sizeof *out);
    }
    return false;
}

// The stage select's menu id of a stage by its disc name: the number of its MenSelmapPrevbase /
// MenSelmapIcon / MenSelmapFrontStname textures in menu2/sc_selmap_en.pac (claim brawl.art.stage-select).
static s32 stage_menu_id(const char *stage)
{
    static const struct { const char *name; s32 id; } kMenu[] = {
        { "BATTLEFIELD", 1 }, { "FINAL", 2 }, { "CRAYON", 13 }, { "STARFOX_GDIFF", 15 }, { "STADIUM_en", 16 },
        { "MADEIN_en", 22 }, { "VILLAGE_00_en", 27 }, { "DXPSTADIUM_en", 59 },
        { "NORFAIR", 11 }, { "GREENHILL", 29 }, { "PLANKTON", 31 }, { "DOLPIC", 3 }, { "MANSION", 4 }, { "PICTCHAT_en", 30 },
    };
    for (size_t i = 0; i < sizeof kMenu / sizeof *kMenu; i++)
        if (!strcmp(stage, kMenu[i].name)) return kMenu[i].id;
    return -1;
}

bool brawl_stage_select_art(const char *stage, s32 which, RmImage *out)
{
    memset(out, 0, sizeof *out);
    // Random has no art of its own in sc_selmap (a 16x24 "?" and a 16x16 shadow): the caller's fallback draws it.
    s32 id = stage ? stage_menu_id(stage) : -1;
    if (id < 0) return false;
    static const char *const kTex[2] = { "MenSelmapPrevbase", "MenSelmapIcon" };   // STAGE_ART_PREVIEW, _ICON
    s32 first = which == STAGE_ART_ICON ? 1 : 0;
    for (s32 k = 0; k < 2; k++) {
        char tex[48];
        snprintf(tex, sizeof tex, "%s.%02d", kTex[(first + k) & 1], (int)id);
        if (image_from_file("menu2/sc_selmap_en.pac", tex, out)) return true;
        rm_image_free(out);
        memset(out, 0, sizeof *out);
    }
    return false;
}

bool brawl_stock_icon_load(s32 kind, s32 costume, RmImage *out)
{
    s32 id = brawl_menu_id(kind);
    char tex[48];
    if (id < 0) return false;
    const bool mod = brawl_fighter_by_kind(kind) && brawl_fighter_by_kind(kind)->mod;
    snprintf(tex, sizeof tex, "InfStc.%03d", (int)(id * 10 + costume + 1));
    if (!mod) return image_from_file("menu2/sc_selcharacter_en.pac", tex, out);
    // (Project REX's added fighters' stock icons live in menu/common/StockFaceTex.brres with the BrawlEx
    // select-id spacing: InfStc<id*50+costume+1>, four digits)
    int n50 = id * 50 + (int)costume + 1;
    snprintf(tex, sizeof tex, "InfStc.%04d", n50);
    if (image_from_file("menu/common/StockFaceTex.brres", tex, out)) return true;
    if (costume != 0) {
        n50 = id * 50 + 1;
        snprintf(tex, sizeof tex, "InfStc.%04d", n50);
        if (image_from_file("menu/common/StockFaceTex.brres", tex, out)) return true;
    }
    // (the older three-digit ids only exist up to id 99; past that id * 10 collides with four-digit names in the
    // vanilla archive, e.g. Daisy's id 103 asked for InfStc.1031 and got a blank texture)
    if (id < 100) {
        snprintf(tex, sizeof tex, "InfStc.%03d", (int)(id * 10 + costume + 1));
        static const char *const kFiles[2] = { "menu2/sc_selcharacter.pac", "menu2/sc_selcharacter_en.pac" };
        for (int f = 0; f < 2; f++) {
            if (image_from_file(kFiles[f], tex, out)) return true;
            char alt[48];
            snprintf(alt, sizeof alt, "InfStc.%04d", (int)(id * 10 + costume));
            if (image_from_file(kFiles[f], alt, out)) return true;
            rm_image_free(out);
            memset(out, 0, sizeof *out);
        }
    }
    // (a pack may omit some added fighters' stock icons: use their select-screen icon rather than a blank stock)
    return brawl_css_icon_load(kind, out);
}

bool brawl_hud_face_load(s32 kind, s32 costume, RmImage *out)
{
    s32 id = brawl_menu_id(kind);
    char path[128], tex[48];
    if (id < 0) return false;
    const BrawlFighterFiles *ff = brawl_fighter_by_kind(kind);
    if (ff && ff->mod) {
        // Project REX names its added fighters' portraits with the BrawlEx select-id spacing:
        // info/portrite/InfFace<id*50+costume+1>.brres / texture InfFace.<4 digits> (menu id 94, costume 0 -> 4701).
        int n50 = id * 50 + (int)costume + 1;
        snprintf(path, sizeof path, "info/portrite/InfFace%04d.brres", n50);
        snprintf(tex, sizeof tex, "InfFace.%04d", n50);
        if (image_from_file_loose(path, tex, out)) return true;
        if (costume != 0) {
            n50 = id * 50 + 1;
            snprintf(path, sizeof path, "info/portrite/InfFace%04d.brres", n50);
            snprintf(tex, sizeof tex, "InfFace.%04d", n50);
            if (image_from_file_loose(path, tex, out)) return true;
        }
        // (other packs name the portraits the vanilla way: info/portrite/InfFace<id*10+c+1>.brres,
        // a four-digit zero-padded number, or "<id><costume+1>"; these may carry a donor's texture name)
        int n = id * 10 + (int)costume + 1;
        snprintf(path, sizeof path, "info/portrite/InfFace%03d.brres", n);
        snprintf(tex, sizeof tex, "InfFace.%03d", n);
        if (image_from_file_loose(path, tex, out)) return true;
        snprintf(path, sizeof path, "info/portrite/InfFace%04d.brres", n);
        snprintf(tex, sizeof tex, "InfFace.%04d", n);
        if (image_from_file_loose(path, tex, out)) return true;
        snprintf(path, sizeof path, "info/portrite/InfFace%04d.brres", id * 10 + (int)costume);
        snprintf(tex, sizeof tex, "InfFace.%04d", id * 10 + (int)costume);
        if (image_from_file_loose(path, tex, out)) return true;
        snprintf(path, sizeof path, "info/portrite/InfFace%d%02d.brres", (int)id, (int)costume + 1);
        snprintf(tex, sizeof tex, "InfFace%d%02d", (int)id, (int)costume + 1);
        if (image_from_file_loose(path, tex, out)) return true;
        memset(out, 0, sizeof *out);
        return false;
    }
    snprintf(path, sizeof path, "info/portrite/InfFace%03d.brres", (int)(id * 10 + costume + 1));
    snprintf(tex, sizeof tex, "InfFace.%03d", (int)(id * 10 + costume + 1));
    return image_from_file(path, tex, out);
}

// --- article models (Mario's fireball, Cape, F.L.U.D.D. and water; claim brawl.art.draw) -----------------

// An entrance prop's model (brawl_entry.h): the Fit<Pac>Entry.pac's own model (type 2 index 0) or, with `etc_group`, the model of that group of the fighter's
// Etc file; its textures from the Entry file's texture BRRES (type 3) and the model's own; its two clips (type 4 index 0 EntryL, 1 EntryR; Peach's files are per
// costume, 00 is read) on the model's skeleton. Claim brawl.entry.prop.
static bool brawl_entry_model_load(BrawlArticleModel *m, s32 kind)
{
    const BrawlFs *fs = brawl_fs();
    const BrawlFighterFiles *ff = files_of(kind);
    const BrawlEntryDef *def = brawl_entry_def(kind);
    if (!fs || !ff || !def) return false;
    char path[160];
    snprintf(path, sizeof path, "fighter/%s/Fit%sEntry%s.pac", ff->dir, ff->pac, kind == 0x0C ? "00" : "");
    u32 fn;
    u8 *file = brawl_fs_read(fs, path, &fn);
    BrawlArc arc;
    memset(&arc, 0, sizeof arc);
    if (!file || !brawl_arc_parse(file, fn, &arc)) {
        free(file);
        return false;
    }
    BrawlTexLib *tl = calloc(1, sizeof *tl);
    u8 *own[8] = { 0 };
    u32 nown = 0;
    BrawlBres model, anim[2];
    memset(&model, 0, sizeof model);
    bool have_model = false, have_anim[2] = { false, false };
    u32 ntex = 0;   // texture BRRES found
    for (u32 i = 0; i < arc.nchildren; i++) {
        const BrawlArcChild *ch = &arc.child[i];
        if (ch->type != 2 && ch->type != 3 && ch->type != 4) continue;
        if (ch->type == 2 && ch->index != 0) continue;   // (index 10: the shadow's model)
        if (ch->type == 4 && (ch->index < 0 || ch->index > 1)) continue;
        u32 sz;
        u8 *owned;
        const u8 *b = brawl_arc_child_bytes(&arc, i, &sz, &owned);
        BrawlBres br;
        if (!b || !brawl_bres_open(&br, b, sz) || nown >= 8) {
            free(owned);
            continue;
        }
        if (ch->type == 4) {   // (kept with the model: the VIS0 is read per frame)
            if (m->entry_own[ch->index]) {
                free(owned);
                continue;
            }
            if (!owned) {   // (an uncompressed child points into the file, freed below: the VIS0 read every frame needs its own copy)
                owned = malloc(sz);
                if (!owned || (memcpy(owned, b, sz), !brawl_bres_open(&br, owned, sz))) {
                    free(owned);
                    continue;
                }
            }
            m->entry_own[ch->index] = owned;
            anim[ch->index] = br, have_anim[ch->index] = true;
            continue;
        }
        own[nown++] = owned;
        if (ch->type == 3) brawl_texlib_add(tl, &br), ntex++;
        else model = br, have_model = true, brawl_texlib_add(tl, &br);
    }
    BrawlArtFiles af;
    memset(&af, 0, sizeof af);
    if (def->etc_group >= 0) {
        // (def->costume: a group of the costume file, its first model; Snake's own model, group 0, whose index 10 is the shadow's)
        if (def->costume ? brawl_art_files_open_costume(fs, ff, def->etc_group | 1 << 8, &af) : brawl_art_files_open(fs, ff, def->etc_group, &af)) {
            model = af.model, have_model = true, brawl_texlib_add(tl, &af.model);
            // (the textures sit in the group's own type 3 BRRES beside the model's, as an article's: brawl_article_model_load)
            for (u32 i = 0; i < af.etc.nchildren && nown < 8; i++) {
                const BrawlArcChild *ch = &af.etc.child[i];
                if ((ch->group != (def->etc_group & 255) && !(def->costume && ch->group == 0)) || ch->type != 3) continue;   // (a costume group without textures: group 0's, Meta Knight's mantle)
                u32 sz;
                u8 *owned;
                const u8 *b = brawl_arc_child_bytes(&af.etc, i, &sz, &owned);
                BrawlBres br;
                if (b && brawl_bres_open(&br, b, sz)) own[nown++] = owned, brawl_texlib_add(tl, &br), ntex++;
                else free(owned);
            }
            // (none there nor in the Entry file: Peach's parasol keeps its textures in the costume file's group, as her own parasol article does;
            // the white parasol of the entrance was this. Costume 00's, the prop is loaded per kind)
            if (!ntex) {
                snprintf(path, sizeof path, "fighter/%s/Fit%s00.pac", ff->dir, ff->pac);
                u32 cn;
                u8 *cfile = brawl_fs_read(fs, path, &cn);
                BrawlArc carc;
                memset(&carc, 0, sizeof carc);
                if (cfile && brawl_arc_parse(cfile, cn, &carc)) {
                    for (u32 i = 0; i < carc.nchildren && nown < 8; i++) {
                        const BrawlArcChild *ch = &carc.child[i];
                        if (ch->group != (def->etc_group & 255) || ch->type != 3) continue;
                        u32 sz;
                        u8 *owned;
                        const u8 *b = brawl_arc_child_bytes(&carc, i, &sz, &owned);
                        if (b && !owned && (owned = malloc(sz)) != NULL) memcpy(owned, b, sz), b = owned;   // (the costume file is freed below)
                        BrawlBres br;
                        if (b && owned && brawl_bres_open(&br, b, sz)) own[nown++] = owned, brawl_texlib_add(tl, &br), ntex++;
                        else free(owned);
                    }
                }
                brawl_arc_free(&carc);
                free(cfile);
            }
        } else {
            have_model = false;
        }
    }
    bool ok = false;
    const char *mname = NULL;
    u32 msize = 0;
    const u8 *mdl = have_model ? brawl_bres_file(&model, "3DModels(NW4R)", 0, &mname, &msize) : NULL;
    char err[96] = "";
    ok = mdl && brawl_mdl_open(&m->mdl, &model, mdl, msize, err, sizeof err) && brawl_mdl_import(&m->mdl, &m->rm, tl);
    if (ok) {
        BrawlSkeleton bsk;
        if (brawl_skeleton_load(&model, NULL, &bsk)) {
            m->skel = brawl_skeleton_core(&bsk);
            m->transn = (s16)bsk.trans_n;
            for (int k = 0; k < 2; k++) {
                const char *cn;
                u32 csz;
                const u8 *chr = have_anim[k] ? brawl_bres_file(&anim[k], "AnmChr(NW4R)", 0, &cn, &csz) : NULL;
                const Clip *cl = chr ? brawl_clip_load(&anim[k], chr, csz, &bsk, NULL) : NULL;
                if (k == 0) m->chr = cl;
                else m->chr_r = cl;
                if (have_anim[k]) {
                    m->entry_bres[k] = anim[k];
                    m->entry_vis[k] = brawl_bres_file(&anim[k], "AnmVis(NW4R)", 0, &cn, &m->entry_vis_size[k]);
                }
            }
            brawl_skeleton_free(&bsk);
        }
        u32 nd = m->mdl.ndraws, nb = m->mdl.nbones;
        m->part = malloc(sizeof *m->part * (nd ? nd : 1));
        m->node = malloc(sizeof *m->node * (nd ? nd : 1));
        m->vis_rest = malloc(nb ? nb : 1);
        for (u32 i = 0; i < nd; i++) m->part[i] = (u32)m->mdl.draw[i].part, m->node[i] = m->mdl.draw[i].vis;
        for (u32 i = 0; i < nb; i++) m->vis_rest[i] = (m->mdl.bone[i].flags & 0x100) != 0;
        m->mdl.m = NULL;   // (the MDL0's bytes go with the files)
        memset(&m->mdl.file, 0, sizeof m->mdl.file);
        if (SM_ENV_ONCE("SM_ARTMODEL_LOG")) {
            fprintf(stderr, "entrymodel: kind %d %s: %u draws, %u bones, clips %d/%d, frames %.0f/%.0f\n", (int)kind, mname ? mname : "?", nd, nb, m->chr != NULL,
                    m->chr_r != NULL, m->chr ? (double)m->chr->length : 0.0, m->chr_r ? (double)m->chr_r->length : 0.0);
            for (u32 i = 0; i < nb; i++) fprintf(stderr, "entrymodel: bone %u %s parent %d\n", i, m->mdl.bone[i].name, (int)m->mdl.bone[i].parent);
        }
    }
    free(tl);
    for (u32 i = 0; i < nown; i++) free(own[i]);
    brawl_art_files_close(&af);
    brawl_arc_free(&arc);
    free(file);
    if (!ok) {
        brawl_article_model_free(m);
        return false;
    }
    return true;
}

// --- the results screen's props (claim brawl.art.result-props) ---------------------------------------------------------------------------
// Which demo motion shows which: the Result files' clip names (WpnToonLinkTaktJ02Win1 / J02Win1Wait, WpnToonLinkPigJ02Win2 / Win2Wait / Win3,
// WpnMetaknightMantleJ02Win1 / Win2), the demo subactions' article commands (Diddy Kong's Win1 makes two of article 0, Fox's Win1 and Win2 one;
// Fox's Win1 shows it from 3 and hides it at 87, Meta Knight's Win1 shows his article 1 at 0 and hides it at 75, his Win2 shows it at 39) and the
// game's results screen in Dolphin (the hands: Diddy Kong's guns one in each hand through Win1Wait, Toon Link's baton in his left; Fox's blaster
// back in its holster between frames 80 and 92 of Win2 as of Win1). Diddy Kong's gun model holds three barrels: the frames show the flared one
// (Tutu1M), not the plain (Tutu2M) or the burst one (BrktutuM).
static const BrawlResultProp kResultProps[] = {
    { 0x06, BRAWL_RESULT_SRC_COSTUME, 1, -1, { "RHaveN", NULL }, { NULL, NULL }, { { BRAWL_DEMO_WIN1, -1, 3, 87, 0 }, { BRAWL_DEMO_WIN2, -1, 0, 87, 0 }, { -1, 0, 0, 0, 0 } } },
    { 0x16, BRAWL_RESULT_SRC_COSTUME, 1, 1, { NULL, NULL }, { NULL, NULL }, { { BRAWL_DEMO_WIN1, 0, 0, 75, 0 }, { BRAWL_DEMO_WIN2, 1, 39, -1, 0 }, { -1, 0, 0, 0, 0 } } },
    { 0x1B, BRAWL_RESULT_SRC_RESULT, 0, -1, { "LHaveN", "RHaveN" }, { "WpnDiddyGun_BrktutuM", "WpnDiddyGun_Tutu2M" }, { { BRAWL_DEMO_WIN1, -1, 0, -1, 0 }, { BRAWL_DEMO_WIN1_WAIT, -1, 0, -1, 0 }, { -1, 0, 0, 0, 0 } } },
    { 0x29, BRAWL_RESULT_SRC_RESULT, 0, 0, { NULL, NULL }, { NULL, NULL }, { { BRAWL_DEMO_WIN1, 0, 0, -1, 0 }, { BRAWL_DEMO_WIN1_WAIT, 1, 0, -1, 0 }, { -1, 0, 0, 0, 0 } } },
    { 0x29, BRAWL_RESULT_SRC_RESULT, 1, 1, { NULL, NULL }, { NULL, NULL },
      { { BRAWL_DEMO_WIN2, 0, 0, -1, 0 }, { BRAWL_DEMO_WIN2_WAIT, 1, 0, -1, 0 }, { BRAWL_DEMO_WIN3, 2, 0, -1, 0 }, { -1, 0, 0, 0, 0 } } },
    // The game's code makes these (no script row does), each laid out from TopN by its clips; the frames show each through the motions
    // its clips name. Wario's bike (ItmWarioBike, J02Win2 / J02Win2Wait), from Win2's first frame through Win2Wait.
    { 0x15, BRAWL_RESULT_SRC_RESULT, 0, 0, { NULL, NULL }, { NULL, NULL }, { { BRAWL_DEMO_WIN2, 0, 0, -1, 0 }, { BRAWL_DEMO_WIN2_WAIT, 1, 0, -1, 0 }, { -1, 0, 0, 0, 0 } }, "bike" },
    // Olimar's Pikmin, one model (several Pikmin) per win: group 0 Win1 (red, yellow), 1 Win2 (blue, purple, white), 2 Win3; each group's
    // second model (WpnPikminWin<N>Spy) is the cloaked copy, not drawn here. Win1Wait / Win3Wait have no clip: the Pikmin stay as the
    // win's clip ends (the game's frames: they keep standing beside him; their idle sway there is not reproduced).
    { 0x19, BRAWL_RESULT_SRC_RESULT, 0, 0, { NULL, NULL }, { NULL, NULL }, { { BRAWL_DEMO_WIN1, 0, 0, -1, 0 }, { BRAWL_DEMO_WIN1_WAIT, 0, 0, -1, 1 }, { -1, 0, 0, 0, 0 } }, "pikmin_win1" },
    { 0x19, BRAWL_RESULT_SRC_RESULT, 1, 1, { NULL, NULL }, { NULL, NULL }, { { BRAWL_DEMO_WIN2, 0, 0, -1, 0 }, { BRAWL_DEMO_WIN2_WAIT, 1, 0, -1, 0 }, { -1, 0, 0, 0, 0 } }, "pikmin_win2" },
    { 0x19, BRAWL_RESULT_SRC_RESULT, 2, 2, { NULL, NULL }, { NULL, NULL }, { { BRAWL_DEMO_WIN3, 0, 0, -1, 0 }, { BRAWL_DEMO_WIN3_WAIT, 0, 0, -1, 1 }, { -1, 0, 0, 0, 0 } }, "pikmin_win3" },
    // Lucas's needle (J02Win1): he pulls it from the ground, it flies up and is gone by frame 66 (Win1's flash at 60).
    { 0x1A, BRAWL_RESULT_SRC_RESULT, 0, 0, { NULL, NULL }, { NULL, NULL }, { { BRAWL_DEMO_WIN1, 0, 0, 66, 0 }, { -1, 0, 0, 0, 0 } } },
    // King Dedede's Waddle Dee (WpnDededeWaddledeeWin2 / Win2Wait), from Win2's first frame through Win2Wait.
    { 0x20, BRAWL_RESULT_SRC_RESULT, 0, 0, { NULL, NULL }, { NULL, NULL }, { { BRAWL_DEMO_WIN2, 0, 0, -1, 0 }, { BRAWL_DEMO_WIN2_WAIT, 1, 0, -1, 0 }, { -1, 0, 0, 0, 0 } } },
    // Sonic's Chaos Emerald (J02Win2 / J02Win2Wait), in his hand from Win2's start through Win2Wait.
    { 0x2F, BRAWL_RESULT_SRC_RESULT, 0, 0, { NULL, NULL }, { NULL, NULL }, { { BRAWL_DEMO_WIN2, 0, 0, -1, 0 }, { BRAWL_DEMO_WIN2_WAIT, 1, 0, -1, 0 }, { -1, 0, 0, 0, 0 } } },
};

const BrawlResultProp *brawl_result_props(s32 kind, u32 *n)
{
    *n = 0;
    const BrawlResultProp *first = NULL;
    for (size_t i = 0; i < SM_ARRAY_COUNT(kResultProps); i++)
        if (kResultProps[i].kind == kind) {
            if (!first) first = &kResultProps[i];
            (*n)++;
        }
    return first;
}

// One BRRES child of an ARC (type, group, index; index -1 any), copied when it is read in place (the ARC's file is freed after). NULL none.
static u8 *arc_child_copy(const BrawlArc *arc, int type, int group, int index, BrawlBres *out)
{
    for (u32 i = 0; i < arc->nchildren; i++) {
        const BrawlArcChild *ch = &arc->child[i];
        if (ch->type != type || ch->group != group || (index >= 0 && ch->index != index)) continue;
        u32 sz;
        u8 *owned;
        const u8 *b = brawl_arc_child_bytes(arc, i, &sz, &owned);
        if (b && !owned && (owned = malloc(sz)) != NULL) memcpy(owned, b, sz);
        if (owned && brawl_bres_open(out, owned, sz)) return owned;
        free(owned);
    }
    return NULL;
}

static u8 *read_arc(const BrawlFs *fs, const char *path, BrawlArc *arc)
{
    u32 n;
    u8 *file = brawl_fs_read(fs, path, &n);
    memset(arc, 0, sizeof *arc);
    if (file && brawl_arc_parse(file, n, arc)) return file;
    free(file);
    return NULL;
}

// Prop `i` of `kind`: its model (the Result file's or the costume 00 file's group), the textures of that group, else of the costume's body (group 0:
// Meta Knight's mantle and Fox's blaster have none of their own), and its clips (chrs[], by index).
static bool brawl_result_model_load(BrawlArticleModel *m, s32 kind, u32 i)
{
    const BrawlFs *fs = brawl_fs();
    const BrawlFighterFiles *ff = files_of(kind);
    u32 np;
    const BrawlResultProp *p = brawl_result_props(kind, &np);
    if (!fs || !ff || !p || i >= np) return false;
    p += i;
    char rpath[160], cpath[160];
    snprintf(rpath, sizeof rpath, "fighter/%s/Fit%sResult.pac", ff->dir, ff->pac);
    snprintf(cpath, sizeof cpath, "fighter/%s/Fit%s00.pac", ff->dir, ff->pac);
    BrawlArc rarc, carc;
    u8 *rfile = read_arc(fs, rpath, &rarc), *cfile = read_arc(fs, cpath, &carc);
    const BrawlArc *marc = p->src == BRAWL_RESULT_SRC_RESULT ? (rfile ? &rarc : NULL) : (cfile ? &carc : NULL);
    BrawlTexLib *tl = calloc(1, sizeof *tl);
    u8 *own[3] = { 0 };
    BrawlBres model, tex;
    bool ok = false;
    if (marc && tl && (own[0] = arc_child_copy(marc, 2, p->group, 0, &model)) != NULL) {
        brawl_texlib_add(tl, &model);
        if ((own[1] = arc_child_copy(marc, 3, p->group, -1, &tex)) != NULL) brawl_texlib_add(tl, &tex);
        if (cfile && (own[2] = arc_child_copy(&carc, 3, 0, -1, &tex)) != NULL) brawl_texlib_add(tl, &tex);
        const char *mname = NULL;
        u32 msize = 0;
        const u8 *mdl = brawl_bres_file(&model, "3DModels(NW4R)", 0, &mname, &msize);
        char err[96] = "";
        ok = mdl && brawl_mdl_open(&m->mdl, &model, mdl, msize, err, sizeof err) && brawl_mdl_import(&m->mdl, &m->rm, tl);
        BrawlSkeleton bsk;
        if (ok && brawl_skeleton_load(&model, NULL, &bsk)) {
            m->skel = brawl_skeleton_core(&bsk);
            m->transn = (s16)bsk.trans_n;
            for (u32 k = 0; rfile && p->clip_group >= 0 && k < BRAWL_ART_MOTIONS; k++) {
                BrawlBres ab;
                u8 *ao = arc_child_copy(&rarc, 4, p->clip_group, (int)k, &ab);
                const char *cn;
                u32 csz;
                const u8 *chr = ao && brawl_bres_count(&ab, "AnmChr(NW4R)") > 0 ? brawl_bres_file(&ab, "AnmChr(NW4R)", 0, &cn, &csz) : NULL;
                if (chr) m->chrs[k] = brawl_clip_load(&ab, chr, csz, &bsk, NULL);
                free(ao);
            }
            brawl_skeleton_free(&bsk);
        } else {
            ok = false;
        }
        if (ok) {
            u32 nd = m->mdl.ndraws, nb = m->mdl.nbones;
            m->part = malloc(sizeof *m->part * (nd ? nd : 1));
            m->node = malloc(sizeof *m->node * (nd ? nd : 1));
            m->vis_rest = malloc(nb ? nb : 1);
            for (u32 d = 0; d < nd; d++) m->part[d] = (u32)m->mdl.draw[d].part, m->node[d] = m->mdl.draw[d].vis;
            for (u32 b = 0; b < nb; b++) m->vis_rest[b] = (m->mdl.bone[b].flags & 0x100) != 0;
            for (int h = 0; h < 2; h++) {
                s32 b = p->hide[h] ? brawl_mdl_find_bone(&m->mdl, p->hide[h]) : -1;
                if (b >= 0 && (u32)b < nb) m->vis_rest[b] = 0;
            }
            m->mdl.m = NULL;   // (the MDL0's bytes go with the files)
            memset(&m->mdl.file, 0, sizeof m->mdl.file);
            if (SM_ENV_ONCE("SM_ARTMODEL_LOG")) {
                fprintf(stderr, "resultmodel: kind %d prop %u %s: %u draws, %u bones, clips", (int)kind, i, mname ? mname : "?", nd, nb);
                for (u32 k = 0; k < BRAWL_ART_MOTIONS; k++)
                    if (m->chrs[k]) fprintf(stderr, " %u:%.0f", k, (double)m->chrs[k]->length);
                fputc('\n', stderr);
                for (u32 b = 0; b < nb; b++)
                    fprintf(stderr, "resultmodel: bone %u %s parent %d t(%.2f %.2f %.2f)\n", b, m->mdl.bone[b].name, (int)m->mdl.bone[b].parent,
                            (double)m->mdl.bone[b].t.x, (double)m->mdl.bone[b].t.y, (double)m->mdl.bone[b].t.z);
            }
        }
    }
    free(tl);
    for (int k = 0; k < 3; k++) free(own[k]);
    brawl_arc_free(&rarc);
    brawl_arc_free(&carc);
    free(rfile);
    free(cfile);
    if (!ok) {
        brawl_article_model_free(m);
        return false;
    }
    return true;
}

bool brawl_article_model_load(BrawlArticleModel *m, s32 kind, s32 group, bool costume)
{
    memset(m, 0, sizeof *m);
    rm_init(&m->rm);
    const s32 colour = group >= 0 ? (group >> BRAWL_ART_COLOUR_SHIFT) & 15 : 0;   // (Mr. Game & Watch's colour, BRAWL_ART_COLOUR_SHIFT)
    if (group >= 0) group &= (1 << BRAWL_ART_COLOUR_SHIFT) - 1;
    if ((group & 255) == BRAWL_ART_GROUP_ENTRY) return brawl_entry_model_load(m, kind);
    if ((group & 255) == BRAWL_ART_GROUP_RESULT) return brawl_result_model_load(m, kind, (u32)group >> 8);
    const BrawlFs *fs = brawl_fs();
    const BrawlFighterFiles *ff = files_of(kind);
    BrawlArtFiles af;
    if (!fs || !ff || group < 0) return false;
    if (!(costume ? brawl_art_files_open_costume(fs, ff, group, &af) : brawl_art_files_open(fs, ff, group, &af))) return false;
    group &= 255;   // (the model's index rides above: brawl_art_files_open)
    const bool is_flower = group == BRAWL_ART_GROUP_FLOWER;
    // (an item's own file: its children are group 0. Peach's uncommon items too: their groups were left out, so their textures were searched in a group the
    // file does not have and her costume's group 0 was taken instead)
    if (group == BRAWL_ART_GROUP_ITEM || group == BRAWL_ART_GROUP_ITEM2 || group == BRAWL_ART_GROUP_FLOWER || group == BRAWL_ART_GROUP_ITEM_FOOD || group == BRAWL_ART_GROUP_ITEM_SATURN ||
        group == BRAWL_ART_GROUP_ITEM_BOMBHEI || group == BRAWL_ART_GROUP_ITEM_SWORD) group = 0;
    BrawlTexLib *tl = calloc(1, sizeof *tl);
    brawl_texlib_add(tl, &af.model);
    // the textures sit in the group's own BRRES (type 3) beside the model's: every BRRES of the ARC is searched
    for (u32 i = 0; i < af.etc.nchildren; i++) {
        const BrawlArcChild *ch = &af.etc.child[i];
        if (ch->group != group || ch->type != 3) continue;
        u32 sz;
        u8 *owned;
        const u8 *b = brawl_arc_child_bytes(&af.etc, i, &sz, &owned);
        BrawlBres br;
        if (b && brawl_bres_open(&br, b, sz)) {
            brawl_texlib_add(tl, &br);
            m->own[m->nown++] = owned;   // (read in place while the model imports)
            if (m->nown == 4) break;
        } else {
            free(owned);
        }
    }
    // a costume group with no textures of its own takes the costume's body textures (group 0): Pit's bow (FitPit00.pac group 1: the
    // WpnPitYumi_buki material samples the blades' texture of his body's set; it drew white without it). claim brawl.pit.bow-model;
    // Meta Knight's mantle too, claim brawl.metaknight.mantle
    for (u32 i = 0; costume && !m->nown && i < af.etc.nchildren && m->nown < 4; i++) {
        const BrawlArcChild *ch = &af.etc.child[i];
        if (ch->group != 0 || ch->type != 3) continue;
        u32 sz;
        u8 *owned;
        const u8 *b = brawl_arc_child_bytes(&af.etc, i, &sz, &owned);
        BrawlBres br;
        if (b && brawl_bres_open(&br, b, sz)) {
            brawl_texlib_add(tl, &br);
            m->own[m->nown++] = owned;
        } else {
            free(owned);
        }
    }
    // a group with no textures of its own (Zero Suit Samus's armor: its pieces' textures are in costume 00's group 3)
    u8 *cfile = NULL;
    BrawlArc carc;
    memset(&carc, 0, sizeof carc);
    if (!m->nown && !costume) {
        char path[160];
        snprintf(path, sizeof path, "fighter/%s/Fit%s00.pac", ff->dir, ff->pac);
        u32 cn;
        cfile = brawl_fs_read(fs, path, &cn);
        if (cfile && brawl_arc_parse(cfile, cn, &carc)) {
            for (u32 i = 0; i < carc.nchildren && m->nown < 4; i++) {
                const BrawlArcChild *ch = &carc.child[i];
                if (ch->group != group || ch->type != 3) continue;
                u32 sz;
                u8 *owned;
                const u8 *b = brawl_arc_child_bytes(&carc, i, &sz, &owned);
                BrawlBres br;
                if (b && brawl_bres_open(&br, b, sz)) {
                    brawl_texlib_add(tl, &br);
                    m->own[m->nown++] = owned;
                } else {
                    free(owned);
                }
            }
        }
    }
    const char *mname;
    u32 msize;
    const u8 *mdl = brawl_bres_file(&af.model, "3DModels(NW4R)", 0, &mname, &msize);
    char err[96] = "";
    if (SM_ENV_ONCE("SM_ARTMODEL_LOG")) {
        static const char *fold[] = { "AnmChr(NW4R)", "AnmClr(NW4R)", "AnmTexSrt(NW4R)", "AnmTexPat(NW4R)", "AnmVis(NW4R)", "AnmShp(NW4R)" };
        fprintf(stderr, "artmodel: kind %d group %d model %s\n", (int)kind, (int)group, mname ? mname : "?");
        for (u32 i = 0; i < af.etc.nchildren; i++) {
            const BrawlArcChild *ch = &af.etc.child[i];
            if (ch->group != group) continue;
            u32 sz;
            u8 *owned;
            const u8 *b = brawl_arc_child_bytes(&af.etc, i, &sz, &owned);
            BrawlBres br;
            fprintf(stderr, "  etc child %u type %d size %u", i, (int)ch->type, sz);
            if (b && brawl_bres_open(&br, b, sz)) {
                static const char *fold2[] = { "AnmChr(NW4R)", "AnmClr(NW4R)", "AnmTexSrt(NW4R)", "AnmTexPat(NW4R)", "AnmVis(NW4R)", "3DModels(NW4R)", "Textures(NW4R)" };
                for (u32 f = 0; f < 7; f++) fprintf(stderr, " %s=%d", fold2[f], brawl_bres_count(&br, fold2[f]));
            }
            fputc('\n', stderr);
            free(owned);
        }
        for (u32 f = 0; f < 6; f++)
            for (int k = 0, n = brawl_bres_count(&af.model, fold[f]); k < n; k++) {
                u32 s2 = 0;
                const char *nm;
                const u8 *d = brawl_bres_file(&af.model, fold[f], k, &nm, &s2);
                fprintf(stderr, "  %s %s size %u frames %u\n", fold[f], nm, s2, d && s2 > 0x1E ? (unsigned)(d[0x1C] << 8 | d[0x1D]) : 0u);
            }
    }
    // Mr. Game & Watch's props (the hammer, the Judge's panel, the food...) are coloured by the same colour CLR0 as he is (his costume file's type-4 child of group 0:
    // the black body and the grey outline shell). claim brawl.gnw.outline
    u8 *clr_owned = NULL;
    BrawlBres clr_bres;
    const u8 *gclr = NULL;
    u32 gclr_sz = 0;
    if (kind == 0x12)
        for (u32 i = 0; i < af.etc.nchildren && !gclr; i++) {
            const BrawlArcChild *ch = &af.etc.child[i];
            if (ch->group != 0 || ch->type != 4) continue;
            u32 sz;
            u8 *owned;
            const u8 *b = brawl_arc_child_bytes(&af.etc, i, &sz, &owned);
            const char *cn;
            if (b && brawl_bres_open(&clr_bres, b, sz) && brawl_bres_count(&clr_bres, "AnmClr(NW4R)")) {
                gclr = brawl_bres_file(&clr_bres, "AnmClr(NW4R)", 0, &cn, &gclr_sz);
                if (gclr && cn && !strcmp(cn, "FitGameWatchColorAnim")) {
                    clr_owned = owned;
                    break;
                }
                gclr = NULL;
            }
            free(owned);
        }
    bool ok = mdl && brawl_mdl_open(&m->mdl, &af.model, mdl, msize, err, sizeof err);
    if (ok && gclr) {
        mdl_set_anims(&m->mdl, &clr_bres, NULL, NULL, gclr);
        m->mdl.clr_size = gclr_sz;
        m->mdl.clr_frame = (f32)colour;
    }
    ok = ok && brawl_mdl_import(&m->mdl, &m->rm, tl);
    if (ok && SM_ENV_ONCE("SM_ARTMODEL_LOG"))   // each draw's GX blend / z mode words (brawl_mdl0.h BrawlMdlDraw.pe_blend) and stage program
        for (u32 d = 0; d < m->mdl.ndraws; d++) {
            if (m->mdl.draw[d].part >= 0 && (u32)m->mdl.draw[d].part < m->rm.np) {
                const RmDraw *rd = &m->rm.d[m->rm.p[m->mdl.draw[d].part].first_draw];
                fprintf(stderr, "  artstages %u chan %u nstages %u tex %d wrap %u,%u amb %u,%u,%u,%u flags %x\n", d, rd->chan, rd->nstages, (int)rd->tex[0], rd->wrap[0][0], rd->wrap[0][1], rd->amb[0], rd->amb[1], rd->amb[2], rd->amb[3], (unsigned)rd->flags);
                for (u32 q = 0; q < rd->nstages; q++) {
                    const RmStage *sg = &rd->stage[q];
                    fprintf(stderr, "    stage %u c %u,%u,%u,%u a %u,%u,%u,%u op %u/%u bias %u/%u scale %u/%u map %d k %u,%u,%u,%u\n", q, sg->cin[0], sg->cin[1], sg->cin[2], sg->cin[3], sg->ain[0], sg->ain[1],
                            sg->ain[2], sg->ain[3], sg->cop, sg->aop, sg->cbias, sg->abias, sg->cscale, sg->ascale, sg->map, sg->k[0], sg->k[1], sg->k[2], sg->k[3]);
                }
            }
            fprintf(stderr, "  artdraw %u %s: blend %s%06x%s z %06x layer %u\n", d, m->mdl.draw[d].mat_name, (m->mdl.draw[d].pe_blend >> 24) ? "" : "unset ", m->mdl.draw[d].pe_blend & 0xFFFFFF,
                    (m->mdl.draw[d].pe_blend & 0x800) ? " SUBTRACT" : "", m->mdl.draw[d].pe_z & 0xFFFFFF, m->rm.np > (u32)m->mdl.draw[d].part && m->mdl.draw[d].part >= 0 ? (u32)m->rm.d[m->rm.p[m->mdl.draw[d].part].first_draw].layer : 99u);
        }
    if (gclr) mdl_set_anims(&m->mdl, NULL, NULL, NULL, NULL);
    // the article's first CHR0 (the Pokemon Trainer's ball opens by it), for brawl_article_model_pose
    if (ok && af.have_anim && brawl_bres_count(&af.anim, "AnmChr(NW4R)") > 0) {
        BrawlSkeleton bsk;
        if (brawl_skeleton_load(&af.model, NULL, &bsk)) {
            m->skel = brawl_skeleton_core(&bsk);
            m->transn = (s16)bsk.trans_n;
            const char *cn;
            u32 csz;
            const u8 *chr = brawl_bres_file(&af.anim, "AnmChr(NW4R)", 0, &cn, &csz);
            m->chr = chr ? brawl_clip_load(&af.anim, chr, csz, &bsk, NULL) : NULL;
            brawl_skeleton_free(&bsk);
        }
    }
    // a costume group's one animation file per motion (Kirby's Ivysaur hat, FitKirbyPokeFushigisou00.pac group 100: motions 0..5, which his Bullet Seed's
    // subactions start with Set Anchored Article SubAction 10 k), for brawl_article_model_pose_motion. (That hat only: a skeleton set here would turn the other
    // articles' rest-pose fallbacks of brawl_article_model_pose into poses.) Claim brawl.kirby.copy-ivysaur-hat
    if (ok && costume && !af.have_anim && kind == (BRAWL_KIND_COPY | 0x1F) && group == 100) {
        BrawlSkeleton bsk;
        bool have_sk = false;
        for (u32 k = 0; k < BRAWL_ART_MOTIONS; k++) {
            const char *cn;
            u32 csz;
            const u8 *chr = af.have_anims[k] && brawl_bres_count(&af.anims[k], "AnmChr(NW4R)") > 0 ? brawl_bres_file(&af.anims[k], "AnmChr(NW4R)", 0, &cn, &csz) : NULL;
            if (!chr) continue;
            if (!have_sk) {
                if (!brawl_skeleton_load(&af.model, NULL, &bsk)) break;
                have_sk = true;
                m->skel = brawl_skeleton_core(&bsk);
                m->transn = (s16)bsk.trans_n;
            }
            m->chrs[k] = brawl_clip_load(&af.anims[k], chr, csz, &bsk, NULL);
        }
        if (have_sk) brawl_skeleton_free(&bsk);
    }
    free(clr_owned);
    // The Rip Stick flower's stalk and leaves hang on a ph2ndary chain (the item file's Havok child, rigid bodies named for its Z nodes): render-side secondary motion,
    // brawl_hair.h. Claim brawl.flower.sway
    if (ok && is_flower)
        for (u32 i = 0; i < af.etc.nchildren && !m->hair; i++) {
            const BrawlArcChild *ch = &af.etc.child[i];
            if (ch->type != 1) continue;
            u32 sz;
            u8 *owned;
            const u8 *b = brawl_arc_child_bytes(&af.etc, i, &sz, &owned);
            if (b) m->hair = brawl_hair_desc_load_havok(b, sz, &m->mdl);
            free(owned);
        }
    // the motion file's material animations (ref: the article's AnmClr / AnmTexSrt / AnmTexPat beside its AnmChr: F.L.U.D.D.'s water), claim brawl.art.material-anim
    const u8 *clr = NULL, *srt = NULL, *pat = NULL;
    u32 clr_sz = 0, srt_sz = 0, pat_sz = 0;
    if (ok && af.have_anim) {
        const char *nm;
        clr = brawl_bres_file(&af.anim, "AnmClr(NW4R)", 0, &nm, &clr_sz);
        srt = brawl_bres_file(&af.anim, "AnmTexSrt(NW4R)", 0, &nm, &srt_sz);
        pat = brawl_bres_file(&af.anim, "AnmTexPat(NW4R)", 0, &nm, &pat_sz);
    }
    const bool animated = ok && (clr || srt || pat);
    if (animated) {
        m->mdl.clr0 = clr, m->mdl.clr_size = clr_sz, m->mdl.srt0 = srt, m->mdl.srt_size = srt_sz, m->mdl.pat0 = pat, m->mdl.pat_size = pat_sz;
        m->mdl.anm_file = af.anim;
        brawl_mdl_import_pat0_textures(&m->mdl, &m->rm, tl);
        m->tl = tl;
        m->af = malloc(sizeof *m->af);
        *m->af = af;   // (the buffers move with it)
    } else {
        free(tl);
        for (u32 i = 0; i < m->nown; i++) free(m->own[i]);
        m->nown = 0;
    }
    brawl_arc_free(&carc);
    free(cfile);
    if (ok) {
        u32 nd = m->mdl.ndraws, nb = m->mdl.nbones;
        m->part = malloc(sizeof *m->part * (nd ? nd : 1));
        m->node = malloc(sizeof *m->node * (nd ? nd : 1));
        m->vis_rest = malloc(nb ? nb : 1);
        for (u32 i = 0; i < nd; i++) m->part[i] = (u32)m->mdl.draw[i].part, m->node[i] = m->mdl.draw[i].vis;
        for (u32 i = 0; i < nb; i++) m->vis_rest[i] = (m->mdl.bone[i].flags & 0x100) != 0;
        // the MDL0's bytes go with the files: bones, slots and draws are copies (an animated model keeps them: its materials are rebuilt per frame)
        if (!animated) {
            m->mdl.m = NULL;
            memset(&m->mdl.file, 0, sizeof m->mdl.file);
        } else {
            m->anim_draw = malloc(sizeof *m->anim_draw * (nd ? nd : 1));
            for (u32 i = 0; i < nd; i++)
                if (brawl_mdl_material_animated(&m->mdl, i)) m->anim_draw[m->nanim++] = i;
        }
        if (SM_ENV_ONCE("SM_ARTMODEL_LOG")) {
            fprintf(stderr, "artmodel: %u draws, animated %d, %u with a material animation\n", nd, (int)animated, m->nanim);
            for (u32 i = 0; i < m->mdl.nbones; i++) fprintf(stderr, "artmodel: bone %u %s bb %u parent %d bind at (%.2f %.2f %.2f) x (%.2f %.2f %.2f) y (%.2f %.2f %.2f)\n", i,
                                                           m->mdl.bone[i].name, (unsigned)m->mdl.bone[i].bbmode, (int)m->mdl.bone[i].parent, (double)m->mdl.bone[i].bind.m[0][3],
                                                           (double)m->mdl.bone[i].bind.m[1][3], (double)m->mdl.bone[i].bind.m[2][3], (double)m->mdl.bone[i].bind.m[0][0],
                                                           (double)m->mdl.bone[i].bind.m[1][0], (double)m->mdl.bone[i].bind.m[2][0], (double)m->mdl.bone[i].bind.m[0][1],
                                                           (double)m->mdl.bone[i].bind.m[1][1], (double)m->mdl.bone[i].bind.m[2][1]);
            fprintf(stderr, "artmodel: bounds (%.2f %.2f %.2f)-(%.2f %.2f %.2f)\n", (double)m->mdl.bmin.x, (double)m->mdl.bmin.y, (double)m->mdl.bmin.z,
                    (double)m->mdl.bmax.x, (double)m->mdl.bmax.y, (double)m->mdl.bmax.z);
        }
    }
    if (!animated) brawl_art_files_close(&af);
    if (!ok) {
        brawl_article_model_free(m);
        return false;
    }
    return true;
}

u32 brawl_article_model_materials(BrawlArticleModel *m, f32 frame, u32 *part, RmDraw *mat, u32 cap)
{
    u32 n = 0;
    for (u32 k = 0; m->af && k < m->nanim && n < cap; k++) {
        u32 d = m->anim_draw[k];
        if ((s32)m->part[d] < 0) continue;
        if (brawl_mdl_material_at(&m->mdl, &m->rm, m->tl, d, frame, &mat[n])) part[n++] = m->part[d];
    }
    return n;
}

u32 brawl_article_model_parts(const BrawlArticleModel *m, u32 *parts)
{
    u32 n = 0, nb = m->mdl.nbones;
    for (u32 i = 0; i < m->mdl.ndraws; i++) {
        if ((s32)m->part[i] < 0) continue;
        if (m->node[i] < nb && !m->vis_rest[m->node[i]]) continue;
        parts[n++] = m->part[i];
    }
    return n;
}

// An entrance prop's visible parts at clip frame `frame` (the clip's VIS0 over the model's rest flags).
u32 brawl_article_model_parts_entry(const BrawlArticleModel *m, bool right, f32 frame, u32 *parts)
{
    u32 nb = m->mdl.nbones, n = 0;
    int k = right && m->entry_vis[1] ? 1 : (!right && m->entry_vis[0] ? 0 : -1);
    if (k < 0) return brawl_article_model_parts(m, parts);
    u8 vis[SM_MAX_BONES];
    if (nb > SM_MAX_BONES) return brawl_article_model_parts(m, parts);
    memcpy(vis, m->vis_rest, nb);
    brawl_mdl_vis0_apply(&m->entry_bres[k], m->entry_vis[k], m->entry_vis_size[k], &m->mdl, frame, vis);
    for (u32 i = 0; i < m->mdl.ndraws; i++) {
        if ((s32)m->part[i] < 0) continue;
        if (m->node[i] < nb && !vis[m->node[i]]) continue;
        parts[n++] = m->part[i];
    }
    return n;
}

// The same for a model with numbered nodes (Mr. Game & Watch's Judge panel: nodes No0M .. No9M hold one digit each, GripM the frame; claim
// brawl.gnw.panel): only the node of number `sel` is drawn, the frame as at rest.
u32 brawl_article_model_parts_set(const BrawlArticleModel *m, u32 *parts, s32 sel)
{
    u32 n = 0, nb = m->mdl.nbones;
    for (u32 i = 0; i < m->mdl.ndraws; i++) {
        if ((s32)m->part[i] < 0) continue;
        if (m->node[i] < nb && !m->vis_rest[m->node[i]]) continue;
        const char *mn = m->node[i] < nb ? m->mdl.bone[m->node[i]].name : "";
        if (mn[0] == 'N' && mn[1] == 'o' && mn[2] >= '0' && mn[2] <= '9' && mn[3] == 'M' && mn[2] - '0' != sel) continue;
        parts[n++] = m->part[i];
    }
    return n;
}

void brawl_article_model_palette(const BrawlArticleModel *m, const RmMtx34 *world, Mat43 *pal) { brawl_mdl_palette(&m->mdl, world, pal); }

// The model's bones at `frame` of its first animation (the rest pose without one) under `root` (a model-to-world placement), TransN kept at rest
static bool article_pose_clip_set(const BrawlArticleModel *m, const Clip *cl, bool keep_transn, f32 frame, const Mat43 *root, const BrawlNodeSet *set, u32 nset,
                                  RmMtx34 *world)
{
    u32 nb = m->mdl.nbones;
    if (!m->skel.njoints || m->skel.njoints != nb || nb > SM_MAX_BONES) return false;
    Mat43 out[SM_MAX_BONES];
    if (cl && cl->length > 0.0F && frame > cl->length) frame = cl->length;
    brawl_skel_pose_clip_set(&m->skel, cl, frame, m->transn, keep_transn, set, nset, root, out);
    for (u32 i = 0; i < nb; i++)
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) world[i].m[r][k] = out[i].m[k][r];
    return true;
}

static bool article_pose_clip(const BrawlArticleModel *m, const Clip *cl, bool keep_transn, f32 frame, const Mat43 *root, RmMtx34 *world)
{
    u32 nb = m->mdl.nbones;
    if (!m->skel.njoints || m->skel.njoints != nb || nb > SM_MAX_BONES) return false;
    Mat43 out[SM_MAX_BONES];
    if (cl && cl->length > 0.0F && frame > cl->length) frame = cl->length;
    brawl_skel_pose_clip(&m->skel, cl, frame, m->transn, keep_transn, root, out);
    for (u32 i = 0; i < nb; i++)
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) world[i].m[r][k] = out[i].m[k][r];
    return true;
}

bool brawl_article_model_pose(const BrawlArticleModel *m, f32 frame, const Mat43 *root, RmMtx34 *world)
{
    return article_pose_clip(m, m->chr, m->chr != NULL, frame, root, world);
}

bool brawl_article_model_pose_entry(const BrawlArticleModel *m, bool right, f32 frame, const Mat43 *root, RmMtx34 *world)
{
    return article_pose_clip(m, right && m->chr_r ? m->chr_r : m->chr, false, frame, root, world);   // (TransN's track moves the prop: the clip carries its flight)   // (TransN's track moves the prop: the clip carries its flight)
}

bool brawl_article_model_pose_motion(const BrawlArticleModel *m, u32 motion, f32 frame, const Mat43 *root, RmMtx34 *world)
{
    if (motion >= BRAWL_ART_MOTIONS || !m->chrs[motion]) return false;
    return article_pose_clip(m, m->chrs[motion], true, frame, root, world);
}

void brawl_article_model_free(BrawlArticleModel *m)
{
    for (u32 k = 0; k < BRAWL_ART_MOTIONS; k++)
        if (m->chrs[k]) brawl_clip_free(m->chrs[k]);
    if (m->chr) brawl_clip_free(m->chr);
    if (m->chr_r) brawl_clip_free(m->chr_r);
    free(m->entry_own[0]);
    free(m->entry_own[1]);
    free((void *)m->skel.parent);
    free((void *)m->skel.rest_translate);
    free((void *)m->skel.rest_rotate);
    free((void *)m->skel.rest_scale);
    brawl_hair_desc_free(m->hair);
    m->hair = NULL;
    rm_free(&m->rm);
    brawl_mdl_close(&m->mdl);
    if (m->af) {
        brawl_art_files_close(m->af);
        free(m->af);
        free(m->tl);
        for (u32 i = 0; i < m->nown; i++) free(m->own[i]);
        free(m->anim_draw);
    }
    free(m->part);
    free(m->node);
    free(m->vis_rest);
    memset(m, 0, sizeof *m);
}

// --- the Subspace Emissary's enemies (brawl_enemy.h): the model of adventure_common.arc's `Enm<Name>Brres` ---------------------------------------------------------

// One of the Primid Brres's small models (the type-2 child of `group`: the Sword Primid's beam sword is group 10, the weapons' models 11..14, found as 10 + the
// descriptor's model word) at rest, with its own motion where the model file holds one (`spin`: the first CHR0 of the model's file; NULL none). false when the group
// has no model or it fails to import. ref: m41:3091c (setGroupNo(model + 10) then constructInstance)
static bool enemy_part_model(BrawlArticleModel *dst, const BrawlArc *brr, s32 group, BrawlTexLib *tl, const Clip **spin)
{
    *spin = NULL;
    rm_init(&dst->rm);
    for (u32 c = 0; c < brr->nchildren; c++) {
        if (brr->child[c].type != 2 || brr->child[c].group != group) continue;
        u32 sz, hsz;
        u8 *owned = NULL;
        const u8 *b = brawl_arc_child_bytes(brr, c, &sz, &owned);
        BrawlBres hb;
        const char *hn;
        const u8 *hm = b && brawl_bres_open(&hb, b, sz) ? brawl_bres_file(&hb, "3DModels(NW4R)", 0, &hn, &hsz) : NULL;
        char herr[96] = "";
        bool ok = false;
        if (hm && brawl_mdl_open(&dst->mdl, &hb, hm, hsz, herr, sizeof herr) && brawl_mdl_import(&dst->mdl, &dst->rm, tl)) {
            BrawlSkeleton hs;
            if (brawl_skeleton_load(&hb, NULL, &hs)) {
                dst->skel = brawl_skeleton_core(&hs);
                dst->transn = (s16)hs.trans_n;
                const char *cn;
                u32 csz;
                const u8 *chr = brawl_bres_file(&hb, "AnmChr(NW4R)", 0, &cn, &csz);
                if (chr) *spin = brawl_clip_load(&hb, chr, csz, &hs, NULL);
                // else the group's own motion files (type 4 children of the same group: the boomerang's 0 WpnPrimBoomerangBoomerangRot, its spin, and 1 ...Stop): motion 0,
                // the one the weapon plays in flight (the Have proc's changeMotion(0): m41:4198c -> vf1b0(0, 1); claim brawl.enemy.weapon-model)
                for (u32 k = 0; !*spin && k < brr->nchildren; k++) {
                    if (brr->child[k].type != 4 || brr->child[k].group != group || brr->child[k].index != 0) continue;
                    u32 msz;
                    u8 *mown = NULL;
                    const u8 *mb = brawl_arc_child_bytes(brr, k, &msz, &mown);
                    BrawlBres mbr;
                    const u8 *mchr = mb && brawl_bres_open(&mbr, mb, msz) ? brawl_bres_file(&mbr, "AnmChr(NW4R)", 0, &cn, &csz) : NULL;
                    if (mchr) *spin = brawl_clip_load(&mbr, mchr, csz, &hs, NULL);
                    free(mown);
                }
                brawl_skeleton_free(&hs);
            }
            u32 nd = dst->mdl.ndraws, nb = dst->mdl.nbones;
            dst->part = malloc(sizeof *dst->part * (nd ? nd : 1));
            dst->node = malloc(sizeof *dst->node * (nd ? nd : 1));
            dst->vis_rest = malloc(nb ? nb : 1);
            for (u32 i = 0; i < nd; i++) dst->part[i] = (u32)dst->mdl.draw[i].part, dst->node[i] = dst->mdl.draw[i].vis;
            for (u32 i = 0; i < nb; i++) dst->vis_rest[i] = (dst->mdl.bone[i].flags & 0x100) != 0;
            dst->mdl.m = NULL;
            memset(&dst->mdl.file, 0, sizeof dst->mdl.file);
            ok = true;
        } else {
            memset(&dst->mdl, 0, sizeof dst->mdl);
        }
        free(owned);
        return ok;
    }
    return false;
}

bool brawl_enemy_model_load(BrawlEnemyModel *m, s32 kind, const BrawlEnemyData *d)
{
    memset(m, 0, sizeof *m);
    m->held_bone = -1;
    BrawlArticleModel *am = &m->am;
    rm_init(&am->rm);
    const BrawlFs *fs = brawl_fs();
    if (!fs || !d) return false;
    kind = brawl_enemy_base_kind(kind);   // (a placement variant: its kind's model)
    BrawlEnemyHome home;
    bool have_home = brawl_enemy_home_open(fs, kind, &home);
    BrawlArc brr;
    memset(&brr, 0, sizeof brr);
    u8 *own_brr = NULL;
    bool ok = false;
    // a kind whose module plays material loops of its own (Tabuu's CollarAnime / UvAnime: claim brawl.tabuu.material-anim) rebuilds its animated materials each
    // frame: its archive's bytes (BrawlArc.buf, the parse's own copy), texture library and CPU model are kept (the materials' textures are found by their places
    // in those bytes)
    const bool mat_loops = brawl_enemy_sub(d, "UvAnime") >= 0 || brawl_enemy_sub(d, "CollarAnime") >= 0;
    if (have_home) {
        int ib = brawl_arc_find(home.home, 1, 2 * kind + 1);
        u32 bsz = 0;
        const u8 *bb = ib >= 0 ? brawl_arc_child_bytes(home.home, (u32)ib, &bsz, &own_brr) : NULL;
        if (bb && brawl_arc_parse(bb, bsz, &brr)) ok = true;
    }
    BrawlTexLib *tl = calloc(1, sizeof *tl);
    u8 *own[8] = { 0 };
    u32 nown = 0;
    BrawlBres model;
    memset(&model, 0, sizeof model);
    bool have_model = false;
    for (u32 i = 0; ok && i < brr.nchildren; i++) {
        const BrawlArcChild *ch = &brr.child[i];
        if (ch->type != 2 && ch->type != 3) continue;
        u32 sz;
        u8 *owned;
        const u8 *b = brawl_arc_child_bytes(&brr, i, &sz, &owned);
        BrawlBres br;
        if (!b || !brawl_bres_open(&br, b, sz) || nown >= 8) {
            free(owned);
            continue;
        }
        own[nown++] = owned;
        brawl_texlib_add(tl, &br);
        if (ch->type == 2 && !have_model) model = br, have_model = true;
    }
    const char *mname = NULL;
    u32 msize = 0;
    const u8 *mdl = have_model ? brawl_bres_file(&model, "3DModels(NW4R)", 0, &mname, &msize) : NULL;
    char err[96] = "";
    ok = ok && mdl && brawl_mdl_open(&am->mdl, &model, mdl, msize, err, sizeof err);
    // The variant's look: the Metal Primid's and the Fire Primid's material colours are the Brres's CLR0 motions "EnmPrimMetalAnime" / "EnmPrimFireAnime" (the
    // subaction slots of those names: colour animations of EnmPrim_Body and EnmPrim_Teashi, not CHR0s), applied at their first frame (inferred from the names: no
    // script plays them, so the module does by the kind). claim brawl.enemy.variant-look
    // Tabuu's (kind 58) colours: his CLR0 "EnmTabooCollarAnime" (a subaction slot with only a colour animation) at its first frame. Without it the materials' colour
    // registers stay 0 and his body, drawn additively, is invisible (inferred: no script plays it, the module does; its SRT0 "UvAnime" scroll is not run). claim brawl.tabuu.look
    const char *look = kind == 28 ? "MetalAnime" : kind == 33 ? "FireAnime" : kind == 58 ? "CollarAnime" : NULL;
    s32 look_sub = look ? brawl_enemy_sub(d, look) : -1;
    u8 *look_own = NULL;
    for (u32 c = 0; ok && look_sub >= 0 && c < brr.nchildren; c++) {
        if (brr.child[c].type != 4 || brr.child[c].index != look_sub) continue;
        u32 sz, csz;
        const char *cn;
        const u8 *b = brawl_arc_child_bytes(&brr, c, &sz, &look_own);
        BrawlBres lb;
        const u8 *clr = b && brawl_bres_open(&lb, b, sz) ? brawl_bres_file(&lb, "AnmClr(NW4R)", 0, &cn, &csz) : NULL;
        if (clr) am->mdl.clr0 = clr, am->mdl.clr_size = csz, am->mdl.clr_frame = 0.0F, am->mdl.anm_file = lb;
        break;
    }
    ok = ok && brawl_mdl_import(&am->mdl, &am->rm, tl);
    am->mdl.clr0 = NULL, am->mdl.clr_size = 0;
    memset(&am->mdl.anm_file, 0, sizeof am->mdl.anm_file);
    free(look_own);
    // the material loops (claim brawl.tabuu.material-anim): the CLR0 of the look slot and the SRT0 of the "UvAnime" slot, read in their own files (owned copies)
    const s32 loop_sub[2] = { mat_loops ? look_sub : -1, mat_loops ? brawl_enemy_sub(d, "UvAnime") : -1 };
    for (u32 q = 0; q < 2; q++)
        for (u32 c = 0; ok && loop_sub[q] >= 0 && c < brr.nchildren; c++) {
            if (brr.child[c].type != 4 || brr.child[c].index != loop_sub[q]) continue;
            u32 sz, asz;
            const char *an;
            u8 *lo = NULL;
            const u8 *b = brawl_arc_child_bytes(&brr, c, &sz, &lo);
            u8 *cp = b ? malloc(sz) : NULL;
            if (cp) memcpy(cp, b, sz);
            free(lo);
            BrawlBres lb;
            const u8 *an_p = cp && brawl_bres_open(&lb, cp, sz) ? brawl_bres_file(&lb, q ? "AnmTexSrt(NW4R)" : "AnmClr(NW4R)", 0, &an, &asz) : NULL;
            if (!an_p) {
                free(cp);
                break;
            }
            m->mat_own[1 + q] = cp;
            if (q) m->loop_srt = an_p, m->loop_srt_bres = lb;
            else m->loop_clr = an_p, m->loop_clr_bres = lb;
            break;
        }
    // The Sword Primid's beam sword: the Brres's group 10 model (WpnPrimBeamSword) on bone 19, the bone its sword blows ride (its Sword* subactions' 06 19 hitboxes:
    // offsets along the bone's +y). Which group and bone are inferred from the names and the blows (the module attaches it by the kind; not lifted).
    m->held_bone = -1;
    if (ok && kind == 35) {
        const Clip *none;
        if (enemy_part_model(&m->held, &brr, 10, tl, &none)) m->held_bone = 19;
        if (none) brawl_clip_free(none);
    }
    // The weapons' models (groups 10 + each valid descriptor's model word; none for a descriptor without one: the flames are effects only)
    for (u32 k = 0; ok && k < BEN_WPNS; k++) {
        const BrawlEnemyWpn *wp = &d->wpn[k];
        if (!wp->valid || wp->model <= 0 || wp->model > 8) continue;
        m->wpn_ok[k] = enemy_part_model(&m->wpn[k], &brr, 10 + wp->model, tl, &m->wpn_clip[k]);
    }
    if (ok) {
        BrawlSkeleton bsk;
        if (brawl_skeleton_load(&model, NULL, &bsk)) {
            am->skel = brawl_skeleton_core(&bsk);
            am->transn = (s16)bsk.trans_n;
            m->nsub = d->nsub < 128 ? d->nsub : 128;
            for (u32 c = 0; c < brr.nchildren; c++) {
                if (brr.child[c].type != 4) continue;
                u32 sz;
                u8 *owned;
                const u8 *b = brawl_arc_child_bytes(&brr, c, &sz, &owned);
                BrawlBres br;
                if (b && brawl_bres_open(&br, b, sz)) {
                    const char *cn;
                    u32 csz;
                    const u8 *chr = brawl_bres_file(&br, "AnmChr(NW4R)", 0, &cn, &csz);
                    for (u32 i = 0; chr && i < m->nsub; i++)
                        if (!m->clip[i] && d->sub[i].clip == brr.child[c].index) {
                            m->clip[i] = brawl_clip_load(&br, chr, csz, &bsk, NULL);
                            m->moves[i] = (d->sub[i].flags & 4) != 0;
                        }
                    // the motion file's VIS0 (and its CLR0 for a kind with material loops), kept (a copy of the file: the archive's bytes go at the end of the
                    // load) for the subactions that play it
                    if (brawl_bres_count(&br, "AnmVis(NW4R)") > 0 || (mat_loops && brawl_bres_count(&br, "AnmClr(NW4R)") > 0)) {
                        u8 *cp = NULL;
                        for (u32 i = 0; i < m->nsub; i++) {
                            if (m->vis[i] || d->sub[i].clip != brr.child[c].index) continue;
                            if (!cp && (cp = malloc(sz)) != NULL) memcpy(cp, b, sz);
                            BrawlBres vb;
                            u32 vsz, csz;
                            const char *vn;
                            const u8 *vis = cp && brawl_bres_open(&vb, cp, sz) ? brawl_bres_file(&vb, "AnmVis(NW4R)", 0, &vn, &vsz) : NULL;
                            const u8 *mclr = cp && mat_loops ? brawl_bres_file(&vb, "AnmClr(NW4R)", 0, &vn, &csz) : NULL;
                            if (!vis && !mclr) continue;
                            m->vis[i] = vis, m->vis_size[i] = vis ? vsz : 0, m->vis_bres[i] = vb;
                            if (mclr) m->clr[i] = mclr, m->clr_bres[i] = vb;
                            if (!m->vis_own[i]) m->vis_own[i] = cp, cp = NULL;   // (the first subaction owns the copy; the others share it)
                        }
                        free(cp);
                    }
                }
                free(owned);
            }
            brawl_skeleton_free(&bsk);
        }
        u32 nd = am->mdl.ndraws, nb = am->mdl.nbones;
        am->part = malloc(sizeof *am->part * (nd ? nd : 1));
        am->node = malloc(sizeof *am->node * (nd ? nd : 1));
        am->vis_rest = malloc(nb ? nb : 1);
        for (u32 i = 0; i < nd; i++) am->part[i] = (u32)am->mdl.draw[i].part, am->node[i] = am->mdl.draw[i].vis;
        for (u32 i = 0; i < nb; i++) am->vis_rest[i] = (am->mdl.bone[i].flags & 0x100) != 0;
        // the parts whose material an animation names (the loops' or any subaction's CLR0); none: the MDL0's bytes go with the files
        am->mdl.clr0 = m->loop_clr, am->mdl.srt0 = m->loop_srt, am->mdl.anm_file = m->loop_clr_bres, am->mdl.anm_more[0] = m->loop_srt_bres;
        m->anim_draw = mat_loops ? malloc(sizeof *m->anim_draw * (nd ? nd : 1)) : NULL;
        for (u32 i = 0; m->anim_draw && i < nd; i++) {
            bool an = brawl_mdl_material_animated(&am->mdl, i);
            for (u32 s = 0; !an && s < m->nsub; s++) {
                if (!m->clr[s]) continue;
                am->mdl.clr0b = m->clr[s], am->mdl.anm_more[1] = m->clr_bres[s];
                an = brawl_mdl_material_animated(&am->mdl, i);
            }
            if (an) m->anim_draw[m->nanim++] = i;
        }
        am->mdl.clr0b = NULL;
        memset(&am->mdl.anm_more[1], 0, sizeof am->mdl.anm_more[1]);
        if (!m->nanim) {
            am->mdl.m = NULL;   // (the MDL0's bytes go with the files)
            memset(&am->mdl.file, 0, sizeof am->mdl.file);
        }
    }
    if (ok && m->nanim) {   // (kept: the archive's copy, the children it unpacked, the texture library and the CPU model)
        m->keep_rm = true, m->tl = tl, tl = NULL;
        m->mat_own[0] = brr.buf, brr.buf = NULL;
        for (u32 i = 0; i < nown; i++) m->kept[m->nkept++] = own[i];
        nown = 0;
    }
    free(tl);
    for (u32 i = 0; i < nown; i++) free(own[i]);
    free(own_brr);
    brawl_arc_free(&brr);
    if (have_home) brawl_enemy_home_close(&home);
    if (!ok) {
        brawl_enemy_model_free(m);
        return false;
    }
    return true;
}

bool brawl_enemy_model_pose(const BrawlEnemyModel *m, s32 sub, f32 frame, const Mat43 *root, const BrawlNodeSet *set, u32 nset, RmMtx34 *world)
{
    const Clip *cl = sub >= 0 && (u32)sub < m->nsub ? m->clip[sub] : NULL;
    return article_pose_clip_set(&m->am, cl, sub >= 0 && (u32)sub < m->nsub && m->moves[sub], frame, root, set, nset, world);
}

bool brawl_enemy_wpn_pose(const BrawlEnemyModel *m, u32 k, f32 frame, const Mat43 *root, RmMtx34 *world)
{
    if (k >= BEN_WPNS || !m->wpn_ok[k]) return false;
    return article_pose_clip(&m->wpn[k], m->wpn_clip[k], false, frame, root, world);
}

u32 brawl_enemy_model_materials(BrawlEnemyModel *m, s32 sub, f32 frame, f32 clock, u32 *part, RmDraw *mat, u32 cap)
{
    BrawlMdl *md = &m->am.mdl;
    if (!m->nanim) return 0;
    // the loops on the clock (the SRT0 at its own frame: split_frames), the subaction's motion CLR0 at its motion frame over them
    md->clr0 = m->loop_clr, md->anm_file = m->loop_clr_bres;
    md->srt0 = m->loop_srt, md->anm_more[0] = m->loop_srt_bres;
    md->split_frames = true, md->srt_frame = clock, md->pat_frame = 0.0F;
    const bool own = sub >= 0 && (u32)sub < m->nsub && m->clr[sub];
    md->clr0b = own ? m->clr[sub] : NULL, md->clrb_frame = frame;
    if (own) md->anm_more[1] = m->clr_bres[sub];
    else memset(&md->anm_more[1], 0, sizeof md->anm_more[1]);
    u32 n = 0;
    for (u32 k = 0; k < m->nanim && n < cap; k++) {
        u32 d = m->anim_draw[k];
        if ((s32)m->am.part[d] < 0) continue;
        if (brawl_mdl_material_at(md, &m->am.rm, m->tl, d, clock, &mat[n])) part[n++] = m->am.part[d];
    }
    return n;
}

u32 brawl_enemy_model_parts(const BrawlEnemyModel *m, s32 sub, f32 frame, u32 *parts)
{
    const BrawlArticleModel *am = &m->am;
    u32 nb = am->mdl.nbones, n = 0;
    if (sub < 0 || (u32)sub >= m->nsub || !m->vis[sub] || nb > SM_MAX_BONES) return brawl_article_model_parts(am, parts);
    u8 vis[SM_MAX_BONES];
    memcpy(vis, am->vis_rest, nb);
    brawl_mdl_vis0_apply(&m->vis_bres[sub], m->vis[sub], m->vis_size[sub], &am->mdl, frame, vis);
    for (u32 i = 0; i < am->mdl.ndraws; i++) {
        if ((s32)am->part[i] < 0) continue;
        if (am->node[i] < nb && !vis[am->node[i]]) continue;
        parts[n++] = am->part[i];
    }
    return n;
}

void brawl_enemy_model_free(BrawlEnemyModel *m)
{
    for (u32 i = 0; i < 128; i++) free(m->vis_own[i]);
    free(m->anim_draw);
    free(m->tl);
    for (u32 i = 0; i < m->nkept; i++) free(m->kept[i]);
    for (u32 i = 0; i < 128; i++)
        if (m->clip[i]) brawl_clip_free(m->clip[i]);
    brawl_article_model_free(&m->am);
    if (m->held_bone >= 0) brawl_article_model_free(&m->held);
    for (u32 k = 0; k < BEN_WPNS; k++) {
        if (m->wpn_clip[k]) brawl_clip_free(m->wpn_clip[k]);
        if (m->wpn_ok[k]) brawl_article_model_free(&m->wpn[k]);
    }
    for (u32 i = 0; i < 3; i++) free(m->mat_own[i]);   // (after the model: its MDL0 lives in the first)
    memset(m, 0, sizeof *m);
}

// --- asset models (brawl_asset_model_load; the asset browser, research/assets.md) ------------------------------------

typedef struct BrawlAssetClip { u16 bres; char name[48]; f32 frames; bool loops; } BrawlAssetClip;
struct BrawlAssetClips {
    BrawlAssetClip *c;
    u32 n;
    s32 cur;                       // the clip playing (-1: the model's own animation)
};

static void asset_clips_free(struct BrawlAssetClips *cl)
{
    if (cl) free(cl->c);
    free(cl);
}

// One element of an ARC child path, "<type>.<index>" or "<type>.<index>~<n>" (the n-th child with that type and index,
// counting only children that hold data: redirect entries reuse another child's and are skipped). -1 if absent.
static int arc_path_child(const BrawlArc *a, const char *el)
{
    int t = 0, ix = 0, nth = 0;
    if (sscanf(el, "%d.%d~%d", &t, &ix, &nth) < 2) return -1;
    for (u32 i = 0; i < a->nchildren; i++) {
        const BrawlArcChild *c = &a->child[i];
        if (c->redirect >= 0 || c->type != t || c->index != ix) continue;
        if (nth-- == 0) return (int)i;
    }
    return -1;
}

// CHR0 header (brawl_anim.h): frames at 0x1C (u16), the loop policy at 0x20.
static void clip_add(struct BrawlAssetClips *cl, u32 *cap, u16 bres, const char *name, const u8 *chr0, u32 size)
{
    if (!chr0 || size < 0x24 || memcmp(chr0, "CHR0", 4)) return;
    if (cl->n >= *cap) {
        *cap = *cap ? *cap * 2 : 32;
        cl->c = realloc(cl->c, sizeof *cl->c * *cap);
    }
    BrawlAssetClip *c = &cl->c[cl->n++];
    c->bres = bres;
    snprintf(c->name, sizeof c->name, "%s", name ? name : "");
    u16 frames = be_u16(chr0 + 0x1C);
    c->frames = frames > 0 ? (f32)(frames - 1) : 0.0F;   // Clip.length: numFrame - 1 (brawl_anim.h)
    c->loops = be_u32(chr0 + 0x20) == 1;
}

bool brawl_asset_model_load(BrawlStageModel *m, const char *path, const char *arcpath, const char *model, char *err, size_t errlen)
{
    f64 t0 = now_ms();
    memset(m, 0, sizeof *m);
    snprintf(m->name, sizeof m->name, "%s", model);
    rm_init(&m->rm);
    const BrawlFs *fs = brawl_fs();
    if (!fs) {
        snprintf(err, errlen, "the Brawl disc is not open");
        return false;
    }
    u32 size;
    u8 *file = brawl_fs_read(fs, path, &size);
    if (!file) {
        snprintf(err, errlen, "no %s", path);
        return false;
    }
    struct BrawlStageAnim *an = calloc(1, sizeof *an);
    m->anim = an;
    an->file = file;
    an->bl = calloc(1, sizeof *an->bl);
    if (!brawl_arc_parse(file, size, &an->arc)) {
        snprintf(err, errlen, "%s: not an ARC", path);
        brawl_stage_model_free(m);
        return false;
    }
    // down the child path to the BRRES (each nested ARC kept in the list's arcs, its bytes in owned)
    const BrawlArc *cur = &an->arc;
    int child = -1;
    char el[24];
    for (const char *p = arcpath; p && *p;) {
        const char *slash = strchr(p, '/');
        size_t l = slash ? (size_t)(slash - p) : strlen(p);
        if (l >= sizeof el) l = sizeof el - 1;
        memcpy(el, p, l), el[l] = 0;
        p = slash ? slash + 1 : NULL;
        child = arc_path_child(cur, el);
        if (child < 0) {
            snprintf(err, errlen, "%s: no child %s", path, el);
            brawl_stage_model_free(m);
            return false;
        }
        if (!p) break;   // the last element: the BRRES itself
        u8 *own = NULL;
        u32 sz;
        const u8 *d = brawl_arc_child_bytes(cur, (u32)child, &sz, &own);
        if (own && an->bl->nowned < 256) an->bl->owned[an->bl->nowned++] = own;
        if (!d || memcmp(d, "ARC", 3) || an->bl->narcs >= 8 || !brawl_arc_parse(d, sz, &an->bl->arcs[an->bl->narcs])) {
            snprintf(err, errlen, "%s: %s is not an ARC", path, el);
            brawl_stage_model_free(m);
            return false;
        }
        cur = &an->bl->arcs[an->bl->narcs++];
    }
    // every BRRES of that ARC (textures, sibling animations), in child order: the target is the j-th
    BresList *bl = an->bl;
    s32 j = -1;
    for (u32 i = 0; i < cur->nchildren && bl->n < 160; i++) {
        u8 *own = NULL;
        u32 sz;
        const u8 *b = brawl_arc_child_bytes(cur, i, &sz, &own);
        if (own && bl->nowned < 256) bl->owned[bl->nowned++] = own;
        if (!b || memcmp(b, "bres", 4) || !brawl_bres_open(&bl->b[bl->n], b, sz)) continue;
        if ((int)i == child) j = (s32)bl->n;
        bl->type[bl->n] = cur->child[i].type, bl->index[bl->n] = cur->child[i].index, bl->group[bl->n] = cur->child[i].group;
        bl->n++;
    }
    int k = -1, nm = j >= 0 ? brawl_bres_count(&bl->b[j], "3DModels(NW4R)") : 0;
    for (int q = 0; q < nm && k < 0; q++) {
        const char *mn;
        u32 ms;
        if (brawl_bres_file(&bl->b[j], "3DModels(NW4R)", q, &mn, &ms) && mn && !strcmp(mn, model)) k = q;
    }
    if (k < 0) {
        snprintf(err, errlen, "%s %s: no model %s", path, arcpath, model);
        brawl_stage_model_free(m);
        return false;
    }
    u32 cap = 0, capbg = 0, capm = 0;
    stage_add_model(m, an, bl, (u32)j, k, NULL, "", 0, &capm, &cap, &capbg);
    stage_finish(m, an);
    if (!m->nmodels) {
        snprintf(err, errlen, "%s %s: model %s does not open", path, arcpath, model);
        brawl_stage_model_free(m);
        return false;
    }
    // its clips: the BRRES's own CHR0s, then those of the ARC's animation BRRES (type 4: an enemy's or item's motions)
    struct BrawlAssetClips *cl = calloc(1, sizeof *cl);
    cl->cur = -1;
    an->aclips = cl;
    u32 ccap = 0;
    for (u32 pass = 0; pass < 2; pass++)
        for (u32 b = 0; b < bl->n; b++) {
            if (pass == 0 ? (s32)b != j : bl->type[b] != 4 || (s32)b == j) continue;
            int nc = brawl_bres_count(&bl->b[b], "AnmChr(NW4R)");
            for (int q = 0; q < nc; q++) {
                const char *cn;
                u32 cs;
                const u8 *c = brawl_bres_file(&bl->b[b], "AnmChr(NW4R)", q, &cn, &cs);
                clip_add(cl, &ccap, (u16)b, cn, c, cs);
            }
        }
    m->load_ms = (f32)(now_ms() - t0);
    return true;
}

u32 brawl_asset_model_clip_count(const BrawlStageModel *m)
{
    return m && m->anim && m->anim->aclips ? m->anim->aclips->n : 0;
}

bool brawl_asset_model_clip_info(const BrawlStageModel *m, u32 k, const char **name, f32 *frames, bool *loops)
{
    if (k >= brawl_asset_model_clip_count(m)) return false;
    const BrawlAssetClip *c = &m->anim->aclips->c[k];
    if (name) *name = c->name;
    if (frames) *frames = c->frames;
    if (loops) *loops = c->loops;
    return true;
}

bool brawl_asset_model_set_clip(BrawlStageModel *m, s32 k)
{
    struct BrawlStageAnim *an = m ? m->anim : NULL;
    if (!an || !an->aclips || !an->nmdl) return false;
    struct BrawlAssetClips *cl = an->aclips;
    if (k >= (s32)cl->n) return false;
    if (k == cl->cur) return true;
    StageMdl *s = &an->mdl[0];
    if (!s->have_sk) return false;
    const Clip *c = NULL;
    BrawlClipInfo info;
    u32 cs;
    if (k >= 0) {
        const u8 *chr = brawl_bres_find(&an->bl->b[cl->c[k].bres], "AnmChr(NW4R)", cl->c[k].name, &cs);
        c = chr ? brawl_clip_load(&an->bl->b[cl->c[k].bres], chr, cs, &s->bsk, &info) : NULL;
        if (!c) return false;
    } else {
        const u8 *chr = model_anim(&s->md.file, "AnmChr(NW4R)", s->md.name, &cs, false);
        c = chr ? brawl_clip_load(&s->md.file, chr, cs, &s->bsk, &info) : NULL;
    }
    if (s->clip) brawl_clip_free(s->clip);
    s->clip = c;
    s->frozen = false;
    s->posed = false;
    an->have_last = false;
    cl->cur = k;
    return true;
}

const BrawlMdl *brawl_asset_model_mdl(const BrawlStageModel *m)
{
    return m && m->anim && m->anim->nmdl ? &m->anim->mdl[0].md : NULL;
}
