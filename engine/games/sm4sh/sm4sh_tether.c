// sm4sh_tether.c — the tether grabs and the air tether (Link, Toon Link, Samus, Zero Suit Samus, Lucas; the air tether also Yoshi and
// Olimar's). In the game the hook is an article whose code (the clawshot / hookshot / grapple / whip / rope articles over native rope
// physics) carries the end of the rope; the grab's and the Z-air's boxes are on the owner's ThrowN (joint 26), which follows the hook
// head while the rope is out, and the held fighter follows ThrowN as the rope is reeled in. None of the articles is made here: the
// fighter carries the head's place (Sm4shExt.teth_*) and this file plays the article's part (for Zero Suit Samus's whip, Samus's beam and
// Lucas's snake from the article's own animation, sm4sh_tether_load), fitted to the Cemu recordings
// tests/sm4sh/tether_* and sp_*_z_* (claims sm4sh.tether.*, divergence sm4sh.tether.articles).
// ref: msc script_1032 .. 1037 (Catch, CatchPull), the tether fighters' own Catch / CatchDash / CatchTurn lines (link.mscsb 2388 .. 2405:
// only article calls), script_54 (the air group's air catch), scripts 123 .. 146 (AirLasso 0xF1 .. 0xF5).
#include "sm4sh_game.h"
#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_status.h"
#include "sm4sh_anim.h"
#include "sm4sh_fs.h"
#include "sm4sh_motion.h"
#include "sm_assets.h"
#include "sm_xhit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// --- the data ------------------------------------------------------------------------------------------------------------------
// The head's place by the grab motion's frame (the recorded hook article's place, forward of the fighter and above its feet), from
// the article's first frame through the frames of the boxes on joint 26.
typedef struct {
    u8 f0, n;
    const f32 (*p)[2];
} TethPath;

// The reel of the pull (CatchPull / CatchDashPull). A fighter whose hook flies (a head path): the head comes back from the catch's place toward
// `hold` (forward of the fighter) in (its distance - hold) / `reel` ticks, where CatchWait's ThrowN takes the held fighter. One whose rope is
// an anchored article (Samus's beam, Lucas's snake; no head path): the held fighter is reeled from where it was caught to ThrowN in `pull` ticks.
typedef struct {
    const char *fighter;
    TethPath path[3];   // Catch, CatchDash, CatchTurn
    f32 reel, hold;
    u8 pull, pull_dash;   // (the anchored rope's pull, from Catch / CatchTurn and from CatchDash)
    u8 keep_motion;     // the pull goes on with the grab's motion (Lucas: CatchPull at Catch's frame 11 on, tether_lucas_grab 405)
    u8 z_back;          // the head's boxes' offsets z backward (Toon Link: sp_toonlink_z_hit catches at Catch frame 14, Link's forward z at 13)
    const char *art, *art_joint;   // a head that is a joint of the article's own animation (not NULL: `path` unused; sm4sh_tether_load)
    // ... and, for Catch (and CatchTurn) and for CatchDash, fitted (claim sm4sh.tether.article-head): the reel's ticks by the head's place at the
    // catch ((head - art_hold) / art_reel; at most `pull` / `pull_dash`: the anchored pull's), and where from the grabber the held fighter is on
    // the reel's last tick
    f32 art_reel[2], art_hold[2], art_end;
    u8 no_arm;          // a head with a table (no article joint) whose grab box takes no forearm either (Toon Link's hookshot; sm4sh_tether_art_box)
} TethDef;

// Link: sp_link_z_miss (Catch, the clawshot head: kind 92), tether_link_dash (CatchDash: caught at its first box frame), tether_link_pivot
// (CatchTurn, from its frame 5)
static const f32 kLinkCatch[][2] = {
    { -2.75F, 7.76F }, { -0.91F, 11.81F }, { 5.34F, 10.71F }, { 10.11F, 7.48F }, { 10.11F, 7.48F }, { 10.11F, 7.48F }, { 13.94F, 7.39F },
    { 16.86F, 7.53F }, { 19.87F, 7.43F }, { 22.85F, 7.45F }, { 25.76F, 7.44F }, { 28.74F, 7.51F }, { 31.08F, 7.46F },
};
static const f32 kLinkDash[][2] = {
    { -2.35F, 6.73F }, { -1.42F, 6.51F }, { 3.91F, 9.58F }, { 13.53F, 9.95F }, { 10.86F, 9.00F }, { 10.58F, 8.32F }, { 9.44F, 7.90F },
    { 13.37F, 7.91F },
};
static const f32 kLinkTurn[][2] = {
    { -5.09F, 5.20F }, { -4.35F, 5.78F }, { -2.05F, 6.18F }, { 1.78F, 6.01F }, { 6.37F, 8.63F }, { 8.00F, 9.34F }, { 8.70F, 8.89F },
    { 8.89F, 8.61F }, { 8.92F, 8.07F }, { 12.78F, 7.98F }, { 15.47F, 8.05F }, { 18.27F, 7.98F }, { 20.89F, 8.02F }, { 23.65F, 8.01F },
    { 26.19F, 8.04F }, { 28.77F, 8.03F },
};

// Toon Link: sp_toonlink_z_miss (Catch, the hookshot head: kind 210); the reel from tether_toonlink_grab (the catch at frame 13, head 13.19, 4 ticks)
// and sp_toonlink_z_hit (frame 14, 16.97, 7 ticks)
static const f32 kToonCatch[][2] = {
    { -3.13F, 4.04F }, { -0.07F, 2.74F }, { 6.73F, 4.93F }, { 7.26F, 6.37F }, { 7.35F, 7.27F }, { 6.81F, 7.69F }, { 6.27F, 7.90F }, { 9.75F, 7.91F },
    { 13.19F, 7.85F }, { 16.97F, 7.91F }, { 20.41F, 7.87F }, { 24.06F, 7.88F }, { 25.32F, 7.80F },
};

// ... and the hook's way back after its boxes (presentation: the chain drawn to it, models.c), Catch frames 18 .. 63 of sp_toonlink_z_miss: it
// drops at its reach's end, then the reel brings it over his head back to his hand (S4P-G1, playtest 2026-12-20: the chain was gone after frame 17)
static const f32 kToonCatchBack[][2] = {
    { 24.17F, 7.55F }, { 23.22F, 7.14F }, { 22.43F, 6.66F }, { 21.77F, 6.13F }, { 21.21F, 5.55F }, { 20.74F, 4.90F }, { 20.35F, 4.21F }, { 20.02F, 3.47F },
    { 19.74F, 2.69F }, { 19.51F, 1.88F }, { 19.31F, 1.04F }, { 19.14F, 0.19F }, { 18.93F, 0.85F }, { 18.90F, 1.01F }, { 18.80F, 1.34F }, { 18.67F, 1.56F },
    { 18.56F, 1.52F }, { 18.43F, 1.42F }, { 18.30F, 1.34F }, { 18.20F, 1.24F }, { 18.14F, 1.11F }, { 18.10F, 0.98F }, { 17.22F, 0.40F }, { 15.03F, 1.45F },
    { 12.97F, 4.27F }, { 10.77F, 7.34F }, { 8.32F, 10.11F }, { 5.93F, 12.59F }, { 3.76F, 14.68F }, { 1.50F, 16.70F }, { -1.15F, 18.23F }, { -4.00F, 18.41F },
    { -6.26F, 17.22F }, { -8.36F, 14.96F }, { -9.69F, 10.94F }, { -7.65F, 8.57F }, { -7.65F, 7.67F }, { -6.98F, 6.11F }, { -5.33F, 5.42F }, { -4.52F, 4.79F },
    { -2.87F, 4.38F }, { -0.76F, 3.97F }, { 0.64F, 3.70F }, { 1.97F, 3.42F }, { 2.74F, 3.18F }, { 2.57F, 1.99F },
};

// tether_toonlink_dash (CatchDash: caught at frame 15, past the table)
static const f32 kToonDash[][2] = {
    { -2.53F, 3.65F }, { 2.91F, 3.03F }, { 7.47F, 5.50F }, { 7.71F, 6.85F }, { 7.55F, 7.51F }, { 6.75F, 7.83F }, { 6.70F, 7.93F }, { 7.27F, 7.96F },
    { 10.76F, 8.26F },
};

#define PATH(f, a) { (f), (u8)(sizeof(a) / sizeof((a)[0])), (a) }
static const TethDef kTethers[] = {
    { "link", { PATH(6, kLinkCatch), PATH(6, kLinkDash), PATH(5, kLinkTurn) }, 1.3F, 9.46F, 0, 0, 0, 0, NULL, NULL, { 0.0F, 0.0F }, { 0.0F, 0.0F }, 0.0F },
    { "toonlink", { PATH(5, kToonCatch), PATH(6, kToonDash), { 0, 0, NULL } }, 1.26F, 8.15F, 0, 0, 0, 0, NULL, NULL, { 0.0F, 0.0F }, { 0.0F, 0.0F }, 0.0F, 1 },
    // tether_samus_grab: the catch 409, CatchWait 411, Fox 60 -> 58.81 -> 56.45 -> 54.33; tether_samus_dash: 375 .. 377. Her grab box rides the beam's
    // tip, its GBeamTipN (claim sm4sh.tether.article-head: tether_samus_reach_*)
    { "samus", { { 0, 0, NULL }, { 0, 0, NULL }, { 0, 0, NULL } }, 0.0F, 0.0F, 2, 2, 0, 0, "gbeam", "GBeamTipN", { 3.4F, 3.4F }, { 9.5F, 9.5F }, 20.1F },
    // tether_szerosuit_dash: the catch 359, CatchWait 361, CatchDash's motion on through the pull (nrm_szerosuit_grab: CatchPull one tick at Catch's frame 15).
    // Her grab box rides the whip's tip, its AttachN (claim sm4sh.tether.article-head: tether_szerosuit_reach_*, _dash_far / _mid)
    { "szerosuit", { { 0, 0, NULL }, { 0, 0, NULL }, { 0, 0, NULL } }, 0.0F, 0.0F, 1, 2, 1, 0, "whip", "AttachN", { 2.1F, 2.5F }, { 8.73F, 7.4F }, 16.6F },
    // tether_lucas_grab: the catch 405, CatchWait 409; tether_lucas_dash: 376 .. 381. His grab box rides the snake's head, its JointN9 (claim
    // sm4sh.tether.article-head: the dash grab's catch at CatchDash frame 15, not 13); his reel is always the anchored pull
    { "lucas", { { 0, 0, NULL }, { 0, 0, NULL }, { 0, 0, NULL } }, 0.0F, 0.0F, 4, 5, 1, 0, "himohebi", "JointN9", { 0.0F, 0.0F }, { 0.0F, 0.0F }, 0.0F },
};

static const TethDef *teth_def(const World *w, const Entity *e)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    if (!c || !c->base.name) return NULL;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kTethers); i++)
        if (!strcmp(kTethers[i].fighter, c->base.name)) return &kTethers[i];
    return NULL;
}

// A grab box on ThrowN while an article's head carries it (Zero Suit Samus's whip, Samus's beam, Lucas's snake): it takes no forearm (claim sm4sh.tether.article-head).
// Toon Link's hookshot head neither (tether_toonlink_grab, tether_toonlink_dash, sp_toonlink_z_hit: with the forearm the sim caught Fox's arm 2 to 4 ticks
// early); Link's clawshot does take it (tether_link_grab 412; claim sm4sh.tether.arm-grab)
bool sm4sh_tether_art_box(const World *w, const Entity *e, s16 bone)
{
    const TethDef *d = teth_def(w, e);
    const Sm4shChar *c = sm4sh_char(w, e);
    const s32 st = sm4sh_cext(e)->status;
    return d && (d->art || d->no_arm) && bone >= 0 && bone == c->throw_node && (st == S4ST_CATCH || st == S4ST_CATCH_DASH || st == S4ST_CATCH_TURN);
}

bool sm4sh_tether_z_back(const World *w, const Entity *e)
{
    const TethDef *d = teth_def(w, e);
    return d && d->z_back;
}

bool sm4sh_tether_keep_motion(const World *w, const Entity *e)
{
    const TethDef *d = teth_def(w, e);
    return d && d->keep_motion && sm4sh_cext(e)->teth_n > 0;
}

// The head's path of a grab status: the def's recorded table, or the one the char derived from its article's animation (`tmp` holds it).
static const TethPath *grab_path(const World *w, const Entity *e, const TethDef *d, s32 status, TethPath *tmp)
{
    s32 k;
    switch (status) {
    case S4ST_CATCH: k = 0; break;
    case S4ST_CATCH_DASH: k = 1; break;
    case S4ST_CATCH_TURN: k = 2; break;
    default: return NULL;
    }
    if (!d->art) return &d->path[k];
    const Sm4shChar *c = sm4sh_char(w, e);
    *tmp = (TethPath){ 0, c->teth_nhead[k], (const f32 (*)[2])c->teth_head[k] };
    return tmp;
}

// The head's place in a grab motion at `frame`: the table's row (the frames between two rows take the earlier; past the table, none).
static bool path_at(const TethPath *p, f32 frame, f32 *dx, f32 *dy)
{
    if (!p || !p->n) return false;
    s32 i = (s32)(frame + 0.001F) - (s32)p->f0;
    if (i < 0 || i >= (s32)p->n) return false;
    *dx = p->p[i][0];
    *dy = p->p[i][1];
    return true;
}

static Vec3 place(const Entity *e, f32 dx, f32 dy)
{
    return v3(e->posture.pos.x + dx * (f32)e->posture.facing, e->posture.pos.y + dy, e->posture.pos.z);
}

// --- the head ------------------------------------------------------------------------------------------------------------------
bool sm4sh_tether_head(const World *w, const Entity *e, Vec3 *out)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->status != S4ST_CATCH && x->status != S4ST_CATCH_DASH && x->status != S4ST_CATCH_TURN && x->status != S4ST_CATCH_PULL &&
        x->status != S4ST_CATCH_DASH_PULL)
        return false;
    const TethDef *d = teth_def(w, e);
    if (!d) return false;
    f32 dx, dy;
    TethPath tp;
    if (x->status == S4ST_CATCH_PULL || x->status == S4ST_CATCH_DASH_PULL) {
        if (!x->teth_n) return false;
        // the reel: from the catch's place back toward the hold, a share a tick (claim sm4sh.tether.reel)
        f32 k = (f32)x->teth_k / (f32)x->teth_n;
        dx = x->teth_d0 + (x->teth_d1 - x->teth_d0) * k;
        dy = x->teth_y0 + (x->teth_y1 - x->teth_y0) * k;
    } else if (!path_at(grab_path(w, e, d, x->status, &tp), x->frame, &dx, &dy)) {
        return false;
    }
    *out = place(e, dx, dy);
    return true;
}

// The head as drawn (presentation only): sm4sh_tether_head, and past Toon Link's Catch table the hook's way back (kToonCatchBack), so the chain
// stays out until it is home. The sim's grab box never reads these frames.
// Toon Link's air grab (AirLasso 0xF1, sp_toonlink_z_air 314 .. 345): the hook is shot at its frame 10 and its box runs out level with the hand,
// 6.49 ahead and 5.58 up, 3.5 a frame to 28.49 (frames 10 .. 17, boxed to 19); the game's chain stays out at that reach, the fighter falling
// with it, to the status's end (Cemu frames 326 .. 344; the playtest of 2026-12-28: "the hookshot doesn't come out if he grabs in the air").
// Presentation only: the box is the sim's own (the motion's script).
#define TOON_AIR_SHOT 10
#define TOON_AIR_X0 6.49F
#define TOON_AIR_DX 3.5F
#define TOON_AIR_REACH 28.49F
#define TOON_AIR_Y 5.58F

bool sm4sh_tether_head_shown(const World *w, const Entity *e, Vec3 *out)
{
    if (sm4sh_tether_head(w, e, out)) return true;
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const Sm4shExt *x = sm4sh_cext(e);
    const TethDef *d = teth_def(w, e);
    if (d && x->status == S4ST_AIR_LASSO && !strcmp(d->fighter, "toonlink")) {
        if (x->frame < (f32)TOON_AIR_SHOT) return false;
        f32 dx = TOON_AIR_X0 + TOON_AIR_DX * (x->frame - (f32)TOON_AIR_SHOT);
        *out = place(e, dx < TOON_AIR_REACH ? dx : TOON_AIR_REACH, TOON_AIR_Y);
        return true;
    }
    if (!d || x->status != S4ST_CATCH || strcmp(d->fighter, "toonlink")) return false;
    const TethPath back = PATH((u8)(d->path[0].f0 + d->path[0].n), kToonCatchBack);
    f32 dx, dy;
    if (!path_at(&back, x->frame, &dx, &dy)) return false;
    *out = place(e, dx, dy);
    return true;
}

// A head that is a joint of the article's animation (Zero Suit Samus's whip, Samus's beam, Lucas's snake; claim sm4sh.tether.article-head): its place by the
// grab motion's frame, from the article's skeleton and its animations named as the grab motions, at load. The article stays where it was made
// (its root at the fighter's place as the grab began: the recorded whip item stands still while CatchDash slides her 30 forward,
// tether_szerosuit_dash 344 .. 358), so the fighter's own root motion (TransN) is taken off; CatchTurn's animation is laid out facing the way the
// fighter turns from, so its forward is reversed.
// ref: fighter/szerosuit/script/animcmd/body/game.bin Catch / CatchDash / CatchTurn (GENERATE_ARTICLE(2), its motion 20 / 24 / 28,
// Grab_Collision(0, 26, 3, ..) on ThrowN from frame 15 / 15 / 16 to 24); fighter/szerosuit/motion/whip/main.pac
// (FitSZerosuitWhipMainE00Catch / CatchDash / CatchTurn.omo), model/whip/c00/model.vbn (AttachN, the joint before the tip). Samus's the same with
// GENERATE_ARTICLE(7) (gbeam: GBeamTipN; Grab_Collision(0, 26, 4, ..) from frame 15 / 15 / 16 to 25 / 25 / 27), Lucas's with GENERATE_ARTICLE(4)
// (himohebi: JointN9, the snake's head; Grab_Collision(0, 26, 2.8, ..) from frame 11).
void sm4sh_tether_load(MatchAssets *a, Sm4shChar *c, Sm4shFs *fs)
{
    memset(c->teth_nhead, 0, sizeof c->teth_nhead);
    const TethDef *d = NULL;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kTethers) && c->base.name; i++)
        if (kTethers[i].art && !strcmp(kTethers[i].fighter, c->base.name)) d = &kTethers[i];
    if (!d) return;
    char path[256];
    u32 nv = 0, np = 0;
    snprintf(path, sizeof path, "fighter/%s/model/%s/c00/model.vbn", c->base.name, d->art);
    u8 *vb = sm4sh_fs_read(fs, path, &nv);
    snprintf(path, sizeof path, "fighter/%s/motion/%s/main.pac", c->base.name, d->art);
    u8 *pb = sm4sh_fs_read(fs, path, &np);
    Sm4shSkeleton sk;
    Sm4shPack pk;
    const bool have_sk = vb && sm4sh_skeleton_load(vb, nv, &sk);
    const bool have_pk = pb && sm4sh_pack_parse(pb, np, &pk);
    const s32 jt = have_sk ? sm4sh_skeleton_find(&sk, d->art_joint) : -1;
    const f32 size = c->nfp > SM4SH_FP_SIZE && c->fp[SM4SH_FP_SIZE] > 0.0F ? c->fp[SM4SH_FP_SIZE] : 1.0F;
    static const char *const kAnim[3] = { "Catch", "CatchDash", "CatchTurn" };
    for (u32 k = 0; k < 3 && have_pk && jt >= 0 && sk.nbones <= SM_MAX_BONES; k++) {
        const Clip *cl = NULL;
        for (u32 i = 0; i < pk.n && !cl; i++) {
            char nm[64];
            if (sm4sh_anim_name(pk.e[i].name, nm, sizeof nm) && !strcmp(nm, kAnim[k]))
                cl = sm4sh_clip_load(pk.e[i].data, pk.e[i].size, &sk, nm, false, NULL);
        }
        if (!cl) continue;
        // her root motion in the same grab motion (S4M_CATCH + k)
        const u32 m = S4M_CATCH + k;
        const Clip *body = m < c->nmotions && c->motions[m].clip ? a->clips[c->motions[m].clip] : NULL;
        const AnimTrack *tz = body && c->trans >= 0 ? anim_find_track(body, (u16)c->trans, SM_CH_TRA_Z) : NULL;
        u32 n = 0;
        for (; n < SM4SH_TETH_FRAMES && (f32)n <= cl->length; n++) {
            BonePose b[SM_MAX_BONES];
            Mat43 wm[SM_MAX_BONES], root;
            memset(&root, 0, sizeof root);
            root.m[0][2] = -1.0F, root.m[1][1] = 1.0F, root.m[2][0] = 1.0F;   // (model z forward, as a fighter facing right)
            anim_pose_rest(&sk.core, b);
            anim_pose_apply(cl, (f32)n, b, (u16)sk.nbones);
            sm4sh_pose_chain(&sk.core, b, &root, wm);
            f32 fwd = wm[jt].m[3][0] - (tz ? anim_track_eval(tz, (f32)n) - anim_track_eval(tz, 0.0F) : 0.0F);
            if (k == 2) fwd = -fwd;
            c->teth_head[k][n][0] = fwd * size;
            c->teth_head[k][n][1] = wm[jt].m[3][1] * size;
        }
        c->teth_nhead[k] = (u8)n;
        sm4sh_clip_free(cl);
    }
    if (have_pk) sm4sh_pack_free(&pk);
    if (have_sk) sm4sh_skeleton_free(&sk);
    free(vb);
    free(pb);
}

// An article head's reel (claim sm4sh.tether.article-head): the held fighter stands HOLD_FOLLOW ahead of the reel's place a tick behind it (the
// common hold's follow); a long reel draws it in evenly, to art_end from the grabber on the reel's last tick, where CatchWait's own pull takes over.
#define HOLD_FOLLOW 1.35F

// The held fighter's RotN, forward of the grabber and above her feet.
static bool rot_place(const World *w, const Entity *e, const Entity *v, f32 *dx, f32 *dy)
{
    const Sm4shChar *vc = sm4sh_char(w, v);
    s16 rot = vc->joint_std[2];
    Mat43 m[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world(w, v, m);
    if (rot < 0 || (u32)rot >= nb) return false;
    *dx = (m[rot].m[3][0] - e->posture.pos.x) * (f32)e->posture.facing;
    *dy = m[rot].m[3][1] - e->posture.pos.y;
    return true;
}

// The grab caught a fighter (sm4sh_grab_phase, before the status changes): the head's place now starts the reel; its length in ticks is
// the distance to the hold over the reel's step (claim sm4sh.tether.reel).
void sm4sh_tether_catch(World *w, Entity *e, Entity *v)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->teth_n = x->teth_k = 0;
    const TethDef *d = teth_def(w, e);
    if (!d) return;
    const f32 lr = (f32)e->posture.facing;
    f32 dx, dy;
    s32 ni;
    TethPath tp;
    const bool table = path_at(grab_path(w, e, d, x->status, &tp), x->frame, &dx, &dy);
    if (!table && !rot_place(w, e, v, &dx, &dy)) return;   // (an anchored rope, or a head past its table: from the held fighter's RotN, which the hold follows)
    if (d->art && table) {   // (an article's head: the reel's length by the head's place; a short one is the anchored pull below)
        const s32 k = x->status == S4ST_CATCH_DASH;
        ni = d->art_reel[k] > 0.0F ? (s32)((dx - d->art_hold[k]) / d->art_reel[k] + 0.5F) : 0;
        if (ni > (k ? d->pull_dash : d->pull)) {
            const f32 d0 = (v->posture.pos.x - e->posture.pos.x) * lr, step = (d0 - d->art_end) / (f32)(ni - 1);
            x->teth_y1 = dy;
            dx = d0 - HOLD_FOLLOW - step;
            x->teth_d1 = dx - step * (f32)ni;
            goto reel;
        }
        if (!rot_place(w, e, v, &dx, &dy)) return;
    }
    if (d->reel > 0.0F) {   // (a flying head: the reel's length by its distance, to the hold)
        ni = (s32)((dx - d->hold) / d->reel + 0.5F);
        x->teth_d1 = d->hold;
        x->teth_y1 = dy;
    } else {   // (an anchored rope: a fixed count, to ThrowN as placed this tick; an article's head stands there now, so its body's ThrowN)
        Vec3 t = x->throw_joint;
        if (d->art) {
            const Sm4shChar *c = sm4sh_char(w, e);
            Mat43 m[SM_MAX_BONES];
            const u32 nb = sm4sh_pose_world(w, e, m);
            if (c->throw_node >= 0 && (u32)c->throw_node < nb) t = v3(m[c->throw_node].m[3][0], m[c->throw_node].m[3][1], m[c->throw_node].m[3][2]);
        }
        x->teth_d1 = (t.x - e->posture.pos.x) * lr;
        x->teth_y1 = t.y - e->posture.pos.y;
        ni = x->status == S4ST_CATCH_DASH ? d->pull_dash : d->pull;
    }
reel:
    if (ni < 1) return;   // (a catch at the hand: the common one-tick pull)
    x->teth_n = (u8)(ni > 60 ? 60 : ni);
    x->teth_d0 = dx;
    x->teth_y0 = dy;
    // (the hold this tick: the head where the catch found it; ThrowN was placed before the catch)
    x->throw_joint = place(e, dx, dy);
}

// CatchPull's main for a tether fighter (the article's reel ends it; the common one goes to CatchWait at once): true while it reels.
bool sm4sh_tether_pull_main(World *w, Entity *e)
{
    (void)w;
    Sm4shExt *x = sm4sh_ext(e);
    if (!x->teth_n || x->teth_k >= x->teth_n) return false;
    return ++x->teth_k < x->teth_n;
}

// The ticks the hold's timer has run when CatchWait starts: it counts from the catch, so a tether's reel spends it (tether_link_grab: the
// catch 412, CatchWait 420, the cut 502; the common pull's one tick is the timer's first count). Clears the reel.
s32 sm4sh_tether_pull_spent(Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    s32 n = x->teth_n > 1 ? x->teth_n - 1 : 0;
    x->teth_n = x->teth_k = 0;
    return n;
}

// --- the air tether ------------------------------------------------------------------------------------------------------------------
// ref: msc script_54 (the air catch), 123 .. 127 (AirLasso 0xF1: kinetic 0x13, AirCatch 0x91; the motion's end -> Fall, a ledge found while the
// status flag 0xD is up -> 0xF2), 128 .. 131 (0xF2, AirCatchPose 0x92: one frame), 132 .. 137 (AirLassoHang 0xF3, AirCatchHang 0x93: the hang's
// frames, int 0x11000003), 138 .. 141 (AirLassoRewind 0xF4, AirCatchHit 0x94 -> CliffWait). The ledge search (GroundModule, script_100), the rope
// that holds the fighter and the reel are the article's native code: fitted per fighter to tests/sm4sh/tether_*_air_* (claims sm4sh.tether.air-*).
enum { M_AIR_CATCH = 0x91, M_AIR_CATCH_POSE = 0x92, M_AIR_CATCH_HANG = 0x93, M_AIR_CATCH_HIT = 0x94 };
enum { FP_HAS_TETHER = 0x11F };   // fighter_param 287: the air catch (msc script_54: sys 0x16 6 0x1300011F)

typedef struct {
    const char *fighter;
    f32 box[4];               // the ledge search: the corner forward x0 .. x1 and above the feet y0 .. y1 (claim sm4sh.tether.air-search)
    u8 s0, s1;                // the search's frames of AirLasso (the motion script's flag 0xD, a frame later; claim sm4sh.tether.air-search)
    s16 jump_from, jump_to;   // AirCatch's frame skip (0: none). Link's 21 -> 33 of tether_link_air_high 485 is not taken: sp_link_z_air plays 21 .. 32
                              // (its second box at 21), and what decides it is the article's (divergence sm4sh.tether.air-skip)
    f32 hang_rate;            // AirCatchHang's frame rate over its own (Link's plays at 1.5 by its script: tether_link_air_level 481 ..)
    u16 hang, rewind;         // the hang's and the rewind's frames
    f32 px, py, len, grav, keep;   // the rope: its pivot off the ledge's corner (outward, up), length, the fall a frame, the speed kept
    f32 slack;                // > 0: the rope's length is the reach's (the pivot to the fighter as the ledge is found) plus this, not `len`
    f32 rw_speed, rw_end;     // a rewind by the distance: (the distance to CliffWait's place - rw_end) / rw_speed frames, at least 1 (0: `rewind`)
} TethAirDef;

static const TethAirDef kTethAir[] = {
    // tether_link_air_level (the ledge at frame 0, 14.3 ahead, 0.6 under the feet), tether_link_air_high (13 under: none)
    { "link", { 0.0F, 30.0F, -8.0F, 12.0F }, 1, 5, 0, 0, 1.0F, 101, 10, 1.0F, -2.0F, 28.5F, 0.3F, 0.97F, 0.0F, 0.0F, 0.0F },
    // tether_samus_air_level (the ledge at frame 1, 9.6 ahead, 1.2 under the feet; hang 180, rewind 7), _high (18 under: none)
    { "samus", { 0.0F, 30.0F, -8.0F, 12.0F }, 1, 5, 0, 0, 1.0F, 181, 8, 1.0F, -2.0F, 23.5F, 0.25F, 0.9F, 0.0F, 0.0F, 0.0F },
    // tether_szerosuit_air_level (the ledge at frame 1, 14.0 ahead, 0.9 under the feet; hang 100, rewind 8), _high (21 under: none)
    { "szerosuit", { 0.0F, 30.0F, -8.0F, 12.0F }, 1, 5, 0, 0, 1.0F, 101, 9, 1.0F, -2.0F, 24.5F, 0.4F, 0.95F, 0.0F, 0.0F, 0.0F },
    // tether_toonlink_air_high (the ledge at frame 1, 9.6 ahead, 16.3 under the feet: his search reaches deeper; hang 180, the rewind 10 from
    // 18.2 under CliffWait's place), tether_toonlink_air_level (the ledge 1.5 under; the rewind one frame from 4.6 under)
    { "toonlink", { 0.0F, 30.0F, -18.0F, 12.0F }, 1, 5, 0, 0, 1.0F, 181, 11, 1.0F, 2.0F, 19.5F, 0.1F, 0.9F, 10.0F, 1.27F, 6.0F },
    // tether_lucas_air_level (the ledge at frame 6, 9.8 ahead, 5.3 over the feet), tether_lucas_air_high (11 under: none)
    { "lucas", { 0.0F, 30.0F, -8.0F, 12.0F }, 6, 6, 0, 0, 1.0F, 181, 9, 1.7F, -2.0F, 10.0F, 0.4F, 0.9F, 0.0F, 0.0F, 0.0F },
};

static const TethAirDef *air_def(const World *w, const Entity *e)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    if (!c || !c->base.name) return NULL;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kTethAir); i++)
        if (!strcmp(kTethAir[i].fighter, c->base.name)) return &kTethAir[i];
    return NULL;
}

// ref: msc script_54: in the air, the catch command, a fighter with a tether (fighter_param 287) -> AirLasso
bool sm4sh_tether_air_check(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->situation != SM_AIR || !(x->pad.cmd & S4_CMD_CATCH) || sm4sh_fp(w, e, FP_HAS_TETHER) == 0.0F || !air_def(w, e)) return false;
    x->next_status = S4ST_AIR_LASSO;
    sm4sh_pad_clear_commands(e);
    return true;
}

// The ledge the hook finds: a corner the fighter faces inside the search box, the nearest.
static bool air_search(World *w, Entity *e, const TethAirDef *d)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Stage *st = world_stage(w);
    if (!st) return false;
    const s32 lr = e->posture.facing;
    s32 best = -1;
    Vec2 bp = { 0.0F, 0.0F };
    f32 bd = 0.0F;
    for (s32 i = 0; i < st->nlines; i++) {
        Vec2 p;
        if (!sm4sh_cliff_corner(w, i, lr, &p)) continue;
        f32 fx = (p.x - e->posture.pos.x) * (f32)lr, fy = p.y - e->posture.pos.y;
        if (fx < d->box[0] || fx > d->box[1] || fy < d->box[2] || fy > d->box[3]) continue;
        // another game's fighter on it (research/crossgame.md §1.5): the hook doesn't take a held ledge (the plain catch's xg_ledge_catch is
        // never asked on this path: Link's hookshot hung him on the ledge an Ultimate climber held, both on it; XG-LEDGE)
        if (xg_ledge_taken(w, e, i, lr)) continue;
        f32 dd = fx * fx + fy * fy;
        if (best < 0 || dd < bd) best = i, bp = p, bd = dd;
    }
    if (best < 0) return false;
    x->cliff_line = best;
    x->cliff_pos = bp;
    x->cliff_lr = (s8)lr;
    return true;
}

// The rope's pivot: off the held ledge's corner, outward (away from the stage, which the fighter faces) and up.
static Vec2 pivot(const Entity *e, const TethAirDef *d)
{
    const Sm4shExt *x = sm4sh_cext(e);
    return (Vec2){ x->cliff_pos.x - d->px * (f32)x->cliff_lr, x->cliff_pos.y + d->py };
}

// Where CliffWait holds the fighter at this ledge (the rewind's end).
static Vec2 wait_place(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    s32 m0 = x->motion;
    f32 f0 = x->frame;
    s8 lr0 = (s8)e->posture.facing;
    x->motion = S4M_CLIFF_WAIT, x->frame = 0.0F;
    e->posture.facing = x->cliff_lr;
    Vec2 t = sm4sh_cliff_target(w, e);
    x->motion = m0, x->frame = f0;
    e->posture.facing = lr0;
    return t;
}

bool sm4sh_tether_enter(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    const TethAirDef *d = air_def(w, e);
    switch (status) {
    case S4ST_AIR_LASSO:   // ref: msc script_123 (pre: the air, kinetic 0x13), 125 (AirCatch from frame 0)
        sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
        sm4sh_change_motion(w, e, M_AIR_CATCH, 0.0F, 1.0F);
        return true;
    case S4ST_AIR_LASSO_REACH: {   // ref: msc script_128 / 129: AirCatchPose for its one frame, the fall going on
        sm4sh_change_motion(w, e, M_AIR_CATCH_POSE, 0.0F, 0.0F);   // (held: the game's frame is the article's, 95 .. 170 in the recordings)
        x->teth_d1 = d ? d->len : 10.0F;   // (the rope's length for the hang)
        if (d && d->slack > 0.0F) {   // (Toon Link's rope is paid out to the reach: hung 18 under the ledge from 1.5, 31.8 from 16.3)
            Vec2 P = pivot(e, d);
            f32 dx = e->posture.pos.x - P.x, dy = e->posture.pos.y - P.y;
            x->teth_d1 = sm_sqrtf(dx * dx + dy * dy) + d->slack;
        }
        return true;
    }
    case S4ST_AIR_LASSO_HANG: {   // ref: msc script_132 / 134: kinetic 0x58 (the rope's: the stop energy carries it here), AirCatchHang
        f32 s[2];
        sm4sh_sum_speed(e, s);
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        Sm4shEnergy *st = &x->en[S4_KE_STOP];
        st->speed[0] = x->teth_v[0] = s[0];
        st->speed[1] = x->teth_v[1] = s[1];
        st->brake[0] = st->brake[1] = 0.0F;
        st->stable[0] = st->stable[1] = 0.0F;
        st->limit[0] = st->limit[1] = -1.0F;
        sm4sh_change_motion(w, e, M_AIR_CATCH_HANG, 0.0F, d ? d->hang_rate : 1.0F);
        x->teth_t = d ? d->hang : 100;
        return true;
    }
    case S4ST_AIR_LASSO_REWIND:   // ref: msc script_138 / 139: AirCatchHit, the reel up to the ledge
        sm4sh_change_motion(w, e, M_AIR_CATCH_HIT, 0.0F, 0.9F);
        x->teth_t = d ? d->rewind : 9;
        if (d && d->rw_speed > 0.0F) {   // (the reel ends near the ledge: Toon Link's from where the hang left him)
            Vec2 t = wait_place(w, e);
            f32 dx = t.x - e->posture.pos.x, dy = t.y - e->posture.pos.y;
            s32 n = (s32)((sm_sqrtf(dx * dx + dy * dy) - d->rw_end) / d->rw_speed + 0.5F);
            x->teth_t = (u16)((n < 1 ? 1 : n) + 1);
        }
        return true;
    default:
        return false;
    }
}

bool sm4sh_tether_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const TethAirDef *d = air_def(w, e);
    switch (x->status) {
    case S4ST_AIR_LASSO_HANG: {
        // the rope (claim sm4sh.tether.air-hang): the fall a frame and the speed kept, then back onto the circle of the rope's length about
        // the pivot with the outward speed dropped; the move is the stop energy's, so the stage's walls stop it as any move
        if (!d) return true;
        Vec2 P = pivot(e, d);
        f32 vx = x->teth_v[0] * d->keep, vy = (x->teth_v[1] - d->grav) * d->keep;
        f32 nx = e->posture.pos.x + vx, ny = e->posture.pos.y + vy;
        f32 dx = nx - P.x, dy = ny - P.y, r2 = dx * dx + dy * dy;
        const f32 len = x->teth_d1;
        if (r2 > len * len) {
            f32 r = sm_sqrtf(r2), ux = dx / r, uy = dy / r;
            nx = P.x + ux * len, ny = P.y + uy * len;
            f32 out = vx * ux + vy * uy;
            if (out > 0.0F) vx -= out * ux, vy -= out * uy;
        }
        x->teth_v[0] = vx, x->teth_v[1] = vy;
        x->en[S4_KE_STOP].speed[0] = nx - e->posture.pos.x;
        x->en[S4_KE_STOP].speed[1] = ny - e->posture.pos.y;
        return true;
    }
    case S4ST_AIR_LASSO_REWIND: {
        // the reel (claim sm4sh.tether.air-rewind): a straight line to CliffWait's place over the rewind's frames
        Vec2 t = wait_place(w, e);
        f32 n = (f32)(x->teth_t + 1);
        x->en[S4_KE_STOP].speed[0] = (t.x - e->posture.pos.x) / n;
        x->en[S4_KE_STOP].speed[1] = (t.y - e->posture.pos.y) / n;
        return true;
    }
    case S4ST_AIR_LASSO: case S4ST_AIR_LASSO_REACH:
        return true;
    default:
        return false;
    }
}

bool sm4sh_tether_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const TethAirDef *d = air_def(w, e);
    switch (x->status) {
    case S4ST_AIR_LASSO:   // ref: msc script_126
        if (e->situation == SM_GROUND) { x->next_status = S4ST_LANDING; return true; }
        // (the search in the frames the motion script's flag 0xD is up, a frame behind it: Link's 0 .. 4 search 1 .. 5, tether_link_air_level 479 ..
        // 480; Lucas's one frame 7 searched at 6, tether_lucas_air_level 483)
        if (d && x->status_frame >= d->s0 && x->status_frame <= d->s1 && air_search(w, e, d)) { x->next_status = S4ST_AIR_LASSO_REACH; return true; }
        if (x->motion_ended) { x->next_status = S4ST_FALL; return true; }
        // the hook back with nothing: AirCatch goes on from a later frame (tether_link_air_high 485: 20 -> 33)
        if (d && d->jump_from > 0 && x->frame >= (f32)d->jump_from && x->frame < (f32)d->jump_to) {
            sm4sh_change_motion_inherit(w, e, M_AIR_CATCH, (f32)d->jump_to, 1.0F);
            sm4sh_hit_clear_attacks(e);   // (the boxes of the frames skipped go with them: none from 485)
        }
        return true;
    case S4ST_AIR_LASSO_REACH:   // ref: msc script_130 (the hang is the article's link event, the next frame: tether_link_air_level 480 .. 481)
        if (x->status_frame >= 1) x->next_status = S4ST_AIR_LASSO_HANG;
        return true;
    case S4ST_AIR_LASSO_HANG:   // ref: msc script_135: the hang's frames out -> the rewind
        if (x->teth_t > 0) x->teth_t--;
        if (!x->teth_t) x->next_status = S4ST_AIR_LASSO_REWIND;
        // ... or a press of attack, special or jump (sys 0xE 0x2710 buttons 0 .. 2) or the stick's jump flick (global 24's 0x100000) reels him up
        // at once: X 32 ticks into Toon Link's hang, AirLassoRewind on that tick, tether_toonlink_air_cancel 500 (playtest 2026-12-20: he could not
        // act before the ledge; S4P-G1, claim sm4sh.tether.air-hang-cancel). The stick held down past common 26 drops him (script_135's last test,
        // with its flag 0x21000013): not recorded, not made
        else if (x->status_frame > 0 && (((x->pad.button & ~x->pad.button_prev) & 0x7) || (x->pad.cmd & S4_CMD_JUMP))) x->next_status = S4ST_AIR_LASSO_REWIND;
        return true;
    case S4ST_AIR_LASSO_REWIND:   // ref: msc script_140: the reel's end -> CliffWait at the ledge
        if (x->teth_t > 0) x->teth_t--;
        // (the reel's end takes the ledge: another game's fighter that caught it meanwhile is trumped, or keeps it under an exclusive rule)
        if (!x->teth_t) x->next_status = xg_ledge_catch(w, e, x->cliff_line, x->cliff_lr) ? S4ST_CLIFF_WAIT : S4ST_FALL;
        return true;
    default:
        return false;
    }
}
