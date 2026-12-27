// vicfxindex_brawl.c — Brawl's collector of the victory / select motions' effects and objects (vicfxindex.h;
// docs/ui/victory_fx.md). The demo motions' subactions of Fit<Name>.pac (Win1 .. Lose, Wait1 by animation name, the
// taunts by the common numbering 0x1BC / 0x1BE / 0x1C0: brawl_model.c's own choice, so a row's motion is the one the body
// plays), walked on the subaction's clock over its main, gfx and other threads (the threads the match runs graphic
// commands from: brawl_psa.c for the main thread, brawl_sound.c's effect thread for the gfx one), as vic_collect_brawl
// walks them for the sounds.
//
// Rows (the decoded columns as the match's brawl_gfx_event packs the command's arguments, brawl_fxevent.h):
//   11 00 / 11 01 / 11 02 / 11 19 / 11 1A..1C  effect: id the graphic (file << 16 | EFLS index), bone the model node (300+k through
//                                              the fighter's bone references, as brawl_node does), off / rot (degrees) / scale,
//                                              a the event kind the sim emits (0x1100, 0x1101, 0x1102, 0x111A..), b its BGFX_FLAGS,
//                                              raw {command word, random offset x y z, random rotation x y z} (11 00 and the long
//                                              11 1A..1C layout; f32 bits)
//   11 15                                      effect_stop: id the graphic, a / b its two booleans
//   11 03 / 11 04                              trail on: a the trail texture type, id the glow it attaches (0 none), bone node 1, off its offset, raw {word, count,
//                                              node2, off2 x y z, flags | sides << 8 | axis << 16, radius bits}; its glow (when the
//                                              command names one) as the 0x1101 effect row the sim emits for it
//   11 05                                      trail off (b 0): a the fade frames
//   11 1E, 21 xx                               colour: the common flash script / the flash overlay (raw: the resolved arguments)
//   0B 00 / 0B 01                              part: a the switch, b the group (reference in id): models.c plays them (brawl_model_parts)
//   10 xx                                      prop (10 00 generate: id the article), prop_hide (10 03 remove), vis (10 05: a the
//                                              article, b shown)
// A parameter that is a variable (type 5) has no fighter to read here: it reads 0 (the log counts them).
#include <stdlib.h>
#include <string.h>

#include "brawl_disc.h"
#include "brawl_fighter.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_moveset.h"
#include "brawl_script.h"
#include "gen/brawl_data.h"
#include "sm_script.h"
#include "victoryx.h"
#include "vicfxindex.h"

typedef struct BFxWalk {
    VicFxList *out;
    const char *motion;
    const s16 *bone_ref;   // [10] script node 300+k
    struct { s32 node; f32 off[3]; } body[16];   // the effect body points (node -2), round robin
    u32 nbody, body_rr;
    u32 vars;              // variable parameters met (read 0)
    u32 unknown[256];      // modules met and not listed, by module (the log's)
} BFxWalk;

static u32 fbits(f32 v)
{
    u32 u;
    memcpy(&u, &v, sizeof u);
    return u;
}

// ref: brawl_psa.c pair_f / pair_i (a literal's value; a variable reads 0 with no fighter)
static f32 par_f(BFxWalk *w, u32 type, u32 value)
{
    switch (type) {
    case 1: return (f32)(s32)value / 60000.0F;
    case 3: return value ? 1.0F : 0.0F;
    case 5: w->vars++; return 0.0F;
    default: return (f32)(s32)value;
    }
}

static s32 par_i(BFxWalk *w, u32 type, u32 value)
{
    switch (type) {
    case 1: return (s32)((f32)(s32)value / 60000.0F);
    case 5: w->vars++; return 0;
    default: return (s32)value;
    }
}

// ref: brawl_game.h brawl_node (ftModelModuleImpl::getCorrectNodeId)
static s32 node_of(const BFxWalk *w, s32 node)
{
    if (node >= 400) return node - 400;
    if (node >= 300 && node < 310) return w->bone_ref ? w->bone_ref[node - 300] : -1;
    return node;
}

static VicFxEv *row(BFxWalk *w, f32 frame, u8 kind) { return vicfx_list_add(w->out, w->motion, frame, kind); }

// An effect request as brawl_gfx_event packs it (ref: brawl_psa.c brawl_gfx_event: the argument layouts of 11 00, 11 01 / 02 / 19 and
// 11 1A..1C, the 11 19 reqFollow's no-rotation flag, the material requests' id 0 that asks for nothing).
static void effect_row(BFxWalk *w, f32 frame, u32 ev, const f32 *f, const s32 *iv, u32 n)
{
    u32 code = (ev >> 16) & 0xFF;
    const bool norot = code == 0x19;
    if (norot) code = 0x01, ev = (ev & 0xFF00FFFFu) | 0x00010000u;
    if (code >= 0x1A && code <= 0x1C && (n < 1 || iv[0] == 0)) return;
    VicFxEv *e = row(w, frame, VICFX_EFFECT);
    if (!e) return;
    e->id = n >= 1 ? iv[0] : 0;
    snprintf(e->name, sizeof e->name, "%s %u", (u32)e->id >> 16 ? "own" : "common", (unsigned)((u32)e->id & 0xFFFF));
    e->bone = node_of(w, n >= 2 ? iv[1] : 0);
    for (u32 i = 0; i < 3; i++) {
        if (n >= 3 + i) e->off[i] = f[2 + i];
        if (n >= 6 + i) e->rot[i] = f[5 + i];
    }
    e->scale = n >= 9 ? f[8] : 1.0F;
    u32 flags = 0;
    e->raw[0] = ev, e->nraw = 1;
    if (code == 0x00 || n >= 16) {
        for (u32 i = 0; i < 3; i++) {
            e->raw[1 + i] = n >= 10 + i ? fbits(f[9 + i]) : 0;
            e->raw[4 + i] = n >= 13 + i ? fbits(f[12 + i]) : 0;
        }
        e->nraw = 7;
        if (n >= 16) flags = iv[15] != 0;
    } else if (n >= 10) {
        flags = iv[9] != 0;
    }
    if (norot) flags |= 16u;
    if (n >= 2 && iv[1] == -2 && w->nbody) {
        // node -2: the next of the fighter's body points, placed at its node times its offset with no follow (claim brawl.fx.body-points;
        // Captain Falcon's win1 and Lucario's win3 ask for a burst of them). As a node request that stays where it was made (an 11 00).
        const u32 k = w->body_rr++ % w->nbody;
        e->bone = node_of(w, w->body[k].node);
        for (u32 i = 0; i < 3; i++) e->off[i] += w->body[k].off[i];
        code = 0x00, ev = ev & 0xFF00FFFFu;
        e->raw[0] = ev;
        for (u32 i = e->nraw; i < 7; i++) e->raw[i] = 0;
        e->nraw = 7;
    }
    e->a = (s32)(ev >> 16), e->b = (s32)flags;
    e->follow = code == 0x01 || code == 0x02 ? VICFX_FOLLOW : VICFX_PLACED;
    e->end = flags & 1 ? VICFX_END_CHANGE : VICFX_END_LIFE;
}

static void cosmetic(BFxWalk *w, f32 frame, u32 ev, const u32 *pr, u32 np)
{
    const u32 module = ev >> 24, code = (ev >> 16) & 0xFF;
    f32 f[24];
    s32 iv[24];
    const u32 n = np < 24 ? np : 24;
    for (u32 i = 0; i < n; i++) f[i] = par_f(w, pr[2 * i], pr[2 * i + 1]), iv[i] = par_i(w, pr[2 * i], pr[2 * i + 1]);
    if (getenv("SM_VICFX_DUMP")) {
        fprintf(stderr, "vicfx:   %-10s f%6.1f %08x", w->motion, (double)frame, (unsigned)ev);
        for (u32 i = 0; i < n && i < 10; i++) fprintf(stderr, " %u:%08x", (unsigned)pr[2 * i], (unsigned)pr[2 * i + 1]);
        fprintf(stderr, "\n");
    }
    if (module == 0x11) {
        switch (code) {
        case 0x00: case 0x01: case 0x02: case 0x19: case 0x1A: case 0x1B: case 0x1C: effect_row(w, frame, ev, f, iv, n); return;
        case 0x15: {
            VicFxEv *e = row(w, frame, VICFX_EFFECT_STOP);
            if (e) e->id = n >= 1 ? iv[0] : 0, e->a = n >= 2 && iv[1] != 0, e->b = n >= 3 && iv[2] != 0, e->raw[0] = ev, e->nraw = 1;
            return;
        }
        case 0x03: case 0x04: {   // ref: brawl_psa.c brawl_gfx_event (Sword Glow: reqAfterImage's arguments)
            if (n < 11) return;
            VicFxEv *e = row(w, frame, VICFX_TRAIL);
            if (!e) return;
            e->a = iv[0], e->b = 1, e->id = n >= 20 ? iv[11] : 0;   // (id: the glow it attaches, 0 none)
            e->bone = node_of(w, iv[2]);
            for (u32 i = 0; i < 3; i++) e->off[i] = f[3 + i];
            u32 sides = 0, axis = 0, radius = 0;
            if (code == 0x04 && n >= 23) sides = (u32)iv[20], axis = (u32)iv[21], radius = fbits(f[22]);
            e->raw[0] = ev, e->raw[1] = (u32)iv[1], e->raw[2] = (u32)node_of(w, iv[6]);
            for (u32 i = 0; i < 3; i++) e->raw[3 + i] = fbits(f[7 + i]);
            e->raw[6] = (iv[10] != 0 ? 1u : 0u) | (sides & 0xFF) << 8 | (axis & 0xFF) << 16, e->raw[7] = radius, e->nraw = 8;
            e->end = iv[10] != 0 ? VICFX_END_CHANGE : VICFX_END_LIFE;
            e->follow = VICFX_FOLLOW;
            if (n >= 20 && iv[11] != 0) {   // the glow it attaches to its node, the 0x1101 the sim emits beside the trail
                VicFxEv *g = row(w, frame, VICFX_EFFECT);
                if (!g) return;
                g->id = iv[11];
                snprintf(g->name, sizeof g->name, "%s %u", (u32)g->id >> 16 ? "own" : "common", (unsigned)((u32)g->id & 0xFFFF));
                g->bone = node_of(w, iv[12]);
                for (u32 i = 0; i < 3; i++) g->off[i] = f[13 + i], g->rot[i] = f[16 + i];
                g->scale = f[19];
                g->a = 0x1101, g->b = iv[10] != 0;
                g->raw[0] = 0x11010000u, g->nraw = 1;
                g->follow = VICFX_FOLLOW, g->end = iv[10] != 0 ? VICFX_END_CHANGE : VICFX_END_LIFE;
            }
            return;
        }
        case 0x05: {
            VicFxEv *e = row(w, frame, VICFX_TRAIL);
            if (e) e->a = n >= 1 ? iv[0] : 0, e->b = 0, e->raw[0] = ev, e->nraw = 1;
            return;
        }
        case 0x1E: {
            VicFxEv *e = row(w, frame, VICFX_COLOUR);
            if (e) e->id = 0x2110, e->a = n >= 1 ? iv[0] : 0, e->raw[0] = ev, e->nraw = 1;
            return;
        }
        default: break;
        }
    } else if (module == 0x21 && code <= 0x02) {   // ref: brawl_psa.c brawl_gfx_op (the flash overlay, resolved as integers)
        VicFxEv *e = row(w, frame, VICFX_COLOUR);
        if (!e) return;
        e->id = (s32)(ev >> 16), e->raw[0] = ev, e->nraw = 1;
        for (u32 i = 0; i < n && i < 5; i++) e->raw[e->nraw++] = (u32)iv[i];
        e->a = n >= 1 ? iv[0] : 0;
        return;
    } else if (module == 0x0B && (code == 0x00 || code == 0x01) && n >= 2) {   // Model Changer (brawl_model.c collect_events)
        VicFxEv *e = row(w, frame, VICFX_PART);
        if (e) e->id = (s32)code, e->a = iv[0], e->b = iv[1], e->raw[0] = ev, e->nraw = 1;
        return;
    } else if (module == 0x0A || (module == 0x0C && code >= 0x0B)) {
        return;   // sounds and voices: victoryx_brawl.c
    }
    w->unknown[module]++;
}

static void article(BFxWalk *w, f32 frame, u32 ev, const u32 *pr, u32 np)
{
    const u32 code = (ev >> 16) & 0xFF;
    s32 iv[4] = { 0, 0, 0, 0 };
    for (u32 i = 0; i < np && i < 4; i++) iv[i] = par_i(w, pr[2 * i], pr[2 * i + 1]);
    if (getenv("SM_VICFX_DUMP")) fprintf(stderr, "vicfx:   %-10s f%6.1f %08x article %d %d\n", w->motion, (double)frame, (unsigned)ev, (int)iv[0], (int)iv[1]);
    VicFxEv *e = NULL;
    switch (code) {
    case 0x00: e = row(w, frame, VICFX_PROP); break;        // Generate Article (id[, ...])
    case 0x03: e = row(w, frame, VICFX_PROP_HIDE); break;   // Remove Article
    case 0x05:                                              // Article Visibility (id, shown)
        e = row(w, frame, VICFX_VIS);
        if (e) e->a = iv[0], e->b = iv[1] != 0;
        break;
    default: w->unknown[0x10]++; return;
    }
    if (!e) return;
    e->id = iv[0], e->raw[0] = ev, e->nraw = 1;
    for (u32 i = 0; i < np && i < 4 && e->nraw < VICFX_RAW; i++) e->raw[e->nraw++] = (u32)iv[i];
}

static u32 bfx_op(void *user, f32 frame, const u32 *a, u32 n)
{
    BFxWalk *w = user;
    if (n < 3) return SM_SOP_NEXT;
    // a Switch takes its Default, as the match's effect thread does (brawl_sound.c: the switch's value may be a gameplay draw); an If's
    // requirement has no fighter to read and falls through (the commands run, as vic_walk's other guards do)
    if (a[0] == BRAWL_SOP_CASE) {
        if (getenv("SM_VICFX_DUMP")) fprintf(stderr, "vicfx:   %-10s f%6.1f %08x case (to the default)\n", w->motion, (double)frame, (unsigned)a[1]);
        return a[2] != BRAWL_NO_TARGET ? a[2] : SM_SOP_NEXT;
    }
    const u32 *pr = a + 3;
    const u32 np = (n - 3) / 2;
    if (a[0] == BRAWL_SOP_COSMETIC) cosmetic(w, frame, a[1], pr, np);
    else if (a[0] == BRAWL_SOP_ARTICLE) article(w, frame, a[1], pr, np);
    return SM_SOP_NEXT;
}

// The demo motions as brawl_model.c finds them (its kDemoAnim, kAppealSub) by the pose names (models.c bake_demo).
static const struct { const char *anim, *motion; u32 sub; } kBrawlFxMotions[] = {
    { "Win1", "win1", 0 }, { "Win1Wait", "win1_wait", 0 }, { "Win2", "win2", 0 }, { "Win2Wait", "win2_wait", 0 },
    { "Win3", "win3", 0 }, { "Win3Wait", "win3_wait", 0 }, { "Lose", "lose", 0 }, { "Wait1", "wait", 0 },
    { NULL, "appeal_hi", 0x1BC }, { NULL, "appeal_s", 0x1BE }, { NULL, "appeal_lw", 0x1C0 },
};

s32 vicfx_collect_brawl(s32 kind, const char *fid, VicFxList *out, FILE *log)
{
    (void)fid;
    const BrawlFighterFiles *ff = NULL;
    for (int i = 0; i < BRAWL_NFIGHTERS && !ff; i++)
        if (kBrawlFighters[i].kind == kind) ff = &kBrawlFighters[i];
    const BrawlFs *fs = brawl_fs();
    if (!ff || !fs) return -1;
    char path[160];
    snprintf(path, sizeof path, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
    u32 size = 0;
    u8 *pac = brawl_fs_read(fs, path, &size);
    if (!pac) return -1;
    DataArena ar;
    data_arena_init(&ar, size * 2 + (1u << 20));
    BrawlFighterData fd;
    s32 found = -1;
    if (brawl_fighter_load(&ar, pac, size, &fd)) {
        found = 0;
        // the bone references (misc word 9; ref: brawl_match.c, ftModelModuleImpl::getCorrectNodeId)
        s16 ref[10];
        for (int i = 0; i < 10; i++) ref[i] = -1;
        DataAddr misc = fd.hdr[BRAWL_FTDATA_MISC / 4];
        if (misc && brawl_moveset_contains(&fd.ms, misc + 4 * 9, 4)) {
            DataAddr refs = be_u32(data_ptr(&ar, misc + 4 * 9));
            for (int i = 0; i < 10 && brawl_moveset_contains(&fd.ms, refs + 4 * (u32)i, 4); i++) {
                s32 id = be_s32(data_ptr(&ar, refs + 4 * (u32)i));
                ref[i] = (s16)(id >= 400 && (kind == 0x15 || kind == 0x05 || kind == 0x31) ? id - 400 : id);
            }
        }
        BFxWalk w;
        memset(&w, 0, sizeof w);
        w.out = out, w.bone_ref = ref;
        // the effect body points (misc + 4: {offset, count} of {u32 node, f32 x y z, f32 w}; ref: brawl_match.c, claim brawl.fx.body-points)
        if (misc && brawl_moveset_contains(&fd.ms, misc + 4, 8)) {
            DataAddr list = be_u32(data_ptr(&ar, misc + 4));
            u32 nb = be_u32(data_ptr(&ar, misc + 8));
            for (u32 i = 0; i < nb && i < 16 && brawl_moveset_contains(&fd.ms, list + 20 * i, 20); i++) {
                const u8 *p = data_ptr(&ar, list + 20 * i);
                w.body[w.nbody].node = be_s32(p);
                for (int c = 0; c < 3; c++) w.body[w.nbody].off[c] = be_f32(p + 4 + 4 * c);
                w.nbody++;
            }
        }
        BrawlScriptCtx ctx = { &ar, &fd.ms, NULL, NULL, "", 0 };
        for (u32 k = 0; k < sizeof kBrawlFxMotions / sizeof kBrawlFxMotions[0]; k++) {
            s32 sub = -1;
            for (u32 i = 0; i < fd.nsubactions && sub < 0; i++) {
                const char *an = brawl_subaction_anim(&ar, &fd, i);
                if (kBrawlFxMotions[k].anim ? (an && !strcmp(an, kBrawlFxMotions[k].anim)) : (i == kBrawlFxMotions[k].sub && an && an[0])) sub = (s32)i;
            }
            if (sub < 0) continue;
            w.motion = kBrawlFxMotions[k].motion;
            w.body_rr = 0;   // (a results screen's fighter is made anew: its round robin starts over)
            static const int kThreads[3] = { 0, 1, 3 };   // main, gfx, other
            for (int t = 0; t < 3; t++) {
                DataAddr entry = brawl_subaction_script(&ar, &fd, (u32)sub, kThreads[t]);
                BrawlScriptDiag diag;
                memset(&diag, 0, sizeof diag);
                const Script *sc = entry ? brawl_script_translate(&ctx, entry, w.motion, &diag) : NULL;
                vic_walk(sc, 900.0F, bfx_op, &w);
                if (sc) brawl_script_free(sc);
            }
            vicfx_list_mark(out, w.motion);
            found++;
        }
        for (u32 c = 0; log && c < 256; c++)
            if (w.unknown[c]) fprintf(log, "victory fx: brawl %s: module %02X x%u not listed\n", ff->name, (unsigned)c, (unsigned)w.unknown[c]);
        if (log && w.vars) fprintf(log, "victory fx: brawl %s: %u variable parameters read as 0\n", ff->name, (unsigned)w.vars);
        brawl_fighter_free(&fd);
    } else if (log) fprintf(log, "victory fx: brawl %s: not a moveset\n", path);
    data_arena_free(&ar);
    free(pac);
    return found;
}
