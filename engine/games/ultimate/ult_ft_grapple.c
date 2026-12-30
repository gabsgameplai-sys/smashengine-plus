// ult_ft_grapple.c — Samus's and Dark Samus's grapple beam as the grabber (research/ultimate/status_interpreter.md section 45a).
//
// The grab itself is the catch box of the move script riding the beam (ult_hit.c, claim ult.samus.grapple-box). What follows is the beam article's (WEAPON_SAMUS_GBEAM, PULL):
// the status code of CATCH_PULL / CATCH_DASH_PULL has no end of its own (lua2cpp_samus: a motion change and a loop that only watches for the air), the article returns the beam
// to the hand and ends the status. In the recordings that is ONE tick: CATCH_PULL / CATCH_DASH_PULL show for the catch's record and CATCH_WAIT follows (sp_samus_grapple,
// sp_samus_grapple_s30 / _s40 / _dfar / _dnear). The held fighter hangs from the beam's tip: he stays put in the catch's record, is taken to a point of the beam's way back in
// the next, and onto the throw joint of CATCH_WAIT's pose (the engine's capture link) in the one after. Claim ult.samus.grapple-pull.
#include <string.h>

#include "ult_game.h"
#include "ult_sound.h"
#include "ult_hash.h"
#include "ult_hit.h"
#include "ult_status.h"

static bool samus_kind(World *w, const Entity *e)
{
    const char *n = ult_char(w, (Entity *)e)->base.name;
    return !strcmp(n, "samus") || !strcmp(n, "samusd");
}

static bool pull_status(s32 s) { return s == UST_CATCH_PULL || s == 0x3A; }

// The pull's tick has passed: the beam is back in the hand and the grabber holds (CATCH_WAIT plays catch_pull, the status code of Samus's own CATCH_WAIT).
void ult_grapple_tick(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return;
    UltExt *x = ult_ext(e);
    if (!pull_status(x->status) || x->catch_target < 0 || x->status_frame < 1) return;
    if (!samus_kind(w, e) && strcmp(ult_char(w, e)->base.name, "luigi")) {   // (Young / Toon Link: the pull lasts while the hook is on its way back, ult_ft_hookshot.c; Luigi's pull, like Samus's, lasts one tick: sp_luigi_w53d_grab_*, claim ult.w53d.luigi-pull)
        if (x->catch_target >= w->nentities) return;
        s32 n = ult_hook_pull_ticks(w, e, ult_ext(&w->entities[x->catch_target])->throw_joint.x);
        if (n && (s32)x->status_frame >= n - 1) ult_request_status(e, UST_CATCH_WAIT);
        return;
    }
    ult_request_status(e, UST_CATCH_WAIT);
}

// The held fighter's first step: from the tick after the catch's record he is at the beam's tip, 0.7406 x the reach the box had at the catch (its distance in front of the
// grabber) + 3.535, a line through four catches (reach 19.06 -> 17.70 dash first record, 23.27 -> 20.77, 31.6 -> 26.80, 32.77 -> 27.80, each within 0.05). The step is x only (a
// held fighter on the floor); the energy's y shows the beam's droop. Returns false for the other ticks (the capture link's whole-gap step).
bool ult_grapple_step(World *w, Entity *v, const Entity *g, Vec3 vr, f32 speed[2])
{
    UltExt *xv = ult_ext(v);
    if (ult_hook_pull_step(w, v, g, speed)) return true;   // (Young / Toon Link's hookshot pull, ult_ft_hookshot.c)
    // Luigi's plunger: the first record after the catch's puts the held fighter's Rot on the plunger's place at the catch (kept in its throw_joint by ult_grapple_catch), the
    // next onto the throw joint (sp_luigi_pt_grab_f / _b / _d / _u at three stand-offs and the three grabs, sp_luigi_w53d_grab_*; claim ult.luigi.plunger-pull)
    if (!strcmp(ult_char(w, g)->base.name, "luigi") && xv->status == UST_CAPTURE_PULLED && xv->status_frame == 1) {
        speed[0] = xv->throw_joint.x - vr.x;
        speed[1] = xv->throw_joint.y - vr.y - 0.02F;
        return true;
    }
    if (!samus_kind(w, g) || xv->status != UST_CAPTURE_PULLED || xv->status_frame != 1) return false;
    const UltExt *xg = ult_cext(g);
    if (xg->status != UST_CATCH_WAIT && !pull_status(xg->status)) return false;
    f32 reach = xv->throw_joint.x;   // (the reach at the catch, kept in the held fighter's throw_joint.x: a holder's field)
    f32 tip = 0.7406F * reach + 3.535F;
    f32 lr = (f32)g->posture.facing;
    (void)vr;
    if (v->situation == SM_AIR) {
        // an airborne victim: the place that puts his Rot joint on the tip is 1.0167 further out in x (Fox's jump pose) and below the floor, so he lands in the pull (sp_samus_grapple_air1 409: x step 1.2473,
        // energy y -10.724 from y 6.9746, floor at -3.749 under the grabber's feet; one recording: claim ult.samus.grapple-air)
        f32 r = reach > 32.7669F ? 32.7669F : reach;   // (the sim's box is a record further along than the game's at this catch: 34.45 against 32.77)
        speed[0] = (g->posture.pos.x + lr * (0.7406F * r + 3.535F + 1.0167F)) - v->posture.pos.x;
        speed[1] = (g->posture.pos.y - 3.759F) - v->posture.pos.y;
        return true;
    }
    speed[0] = (g->posture.pos.x + lr * tip) - v->posture.pos.x;   // (the tip is where the fighter's place goes, not his Rot joint)
    speed[1] = 0.013057F * reach - 0.1985F;   // (the energy's y shows the beam's droop, 0.05 .. 0.23 growing with the reach; the fighter stays on the floor: s30 .. s40, dfar, dnear)
    return true;
}

// At the catch: the reach of the box (its distance in front of the grabber).
void ult_grapple_catch(World *w, Entity *g, Entity *v, Vec3 box)
{
    if (!strcmp(ult_char(w, g)->base.name, "luigi")) {   // (Luigi's plunger: where its box was at the catch, whichever box caught; claim ult.luigi.plunger-pull)
        ult_sound_luigi_catch(w, g);
        const UltGrabBox *b0 = &ult_ext(g)->grab[0];
        ult_ext(v)->throw_joint = b0->active ? b0->pos : box;
        ult_ext(v)->throw_joint.x -= (f32)g->posture.facing * 1.5F;   // (the plunger's place: the box sits 1.5 out from it, the script's z offset on `throw`)
        return;
    }
    if (!samus_kind(w, g) && !ult_hook_pull_ticks(w, g, 3.6F)) return;
    f32 reach = (box.x - g->posture.pos.x) * (f32)g->posture.facing;
    ult_ext(v)->throw_joint = v3(reach, 0.0F, 0.0F);
}

// The air lasso's hook: the fighter's hitbox (id 0, group 0 for status frames 7 .. 14, group 1 from 15) sits on the joint `throw`, which the game moves with the beam article
// (lua2cpp_samus AIR_LASSO -> status_AirLasso; the article's REACH is main code; the offset the script gives is zero). Read off sp_samus_zair 498 .. 507 and sp_samus_zair_apex /
// _run (claim ult.samus.air-lasso). Frame 7: the cannon's muzzle, 8.78 in front of the fighter and 11.04 up. Frame 8: 8.733 out along the facing plus twice the fighter's step
// of that tick in x, and in y a quadratic in the fighter's y step (-0.7019 + 0.8915 s - 0.5461 s^2: three recordings, s = -1.02, -0.64, -0.49). Frames 9 .. 13: a straight line
// at the fighter's step of frame 8 plus shoot_speed (6.1) along the facing, frozen. From frame 14 (the length at its longest, reach_length_max 50) the hook creeps: 1.673, 0.827,
// 0.557 out and 0.340, 0.277, 0.269 down in the standing-jump recording, other jumps differ by up to 0.2 a step (the rope's retraction depends on more than the fighter's step:
// the windows of apex / run). The frozen line speed is kept in the fighter's pk_line_dir (Steve's field). Dark Samus keeps the skeleton's own joint.
// `hb->pos` / `pos_prev` carry the last two places (the sweep).
bool ult_airlasso_tip(World *w, Entity *e, const Hitbox *hb, Vec3 *p)
{
    UltExt *x = ult_ext(e);
    if (x->status != 248 || x->status_frame < 7) return false;
    const UltChar *c = ult_char(w, e);
    if (strcmp(c->base.name, "samus") || hb->bone != ult_bone_find(c, ult_hash40("throw"))) return false;
    f32 lr = (f32)e->posture.facing;
    u32 f = x->status_frame;
    static const f32 kEndX[3] = { 1.673F, 0.827F, 0.557F }, kEndY[3] = { 0.340F, 0.277F, 0.269F };
    if (f == 7) {
        *p = v3(e->posture.pos.x + lr * 8.78F, e->posture.pos.y + 11.04F, -lr * 0.489F);
    } else if (f == 8) {
        f32 sx = e->posture.pos.x - e->posture.pos_prev.x, sy = e->posture.pos.y - e->posture.pos_prev.y;
        x->pk_line_dir[0] = lr * 6.1F + sx;   // (the line's speed, frozen at the fighter's step of this tick)
        x->pk_line_dir[1] = sy;
        *p = v3(hb->pos.x + lr * 8.733F + 2.0F * sx, hb->pos.y - 0.7019F + 0.8915F * sy - 0.5461F * sy * sy, -lr * 1.026F);
    } else if (f <= 13) {
        *p = v3(hb->pos.x + x->pk_line_dir[0], hb->pos.y + x->pk_line_dir[1], -lr * 1.026F);
    } else if (f <= 16) {
        s32 k = (s32)f - 14;
        *p = v3(hb->pos.x + lr * kEndX[k], hb->pos.y - kEndY[k], -lr * (f == 16 ? 1.028F : 1.034F));
    } else {
        *p = v3(hb->pos.x + (hb->pos.x - hb->pos_prev.x), hb->pos.y + (hb->pos.y - hb->pos_prev.y), -lr * 1.028F);   // (not read: the last step again)
    }
    return true;
}
