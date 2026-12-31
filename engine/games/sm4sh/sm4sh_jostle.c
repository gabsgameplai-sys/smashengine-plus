// sm4sh_jostle.c — fighters pushing each other apart (the jostle box, the pair solve and the jostle
// energy, probe energy7), fitted to the Cemu probe's per-tick raw dumps (probes/cemu: the fighter's
// accessor +0x8C holds the solve's result: +0x10 ±0.7, +0x1C the depth target, +0x20 the overlap;
// the energy's +0x24 holds the brake) and its traces. The native code isn't read (no symbols);
// Ultimate's (engine/games/ultimate/ult_kinetic.c) has the same shape.
//
// Box (claim sm4sh.jostle.box): the forward (model z) extent of six nodes of the posed skeleton,
// fighter_param_vl group 3's rows, which follow Ultimate's jostle_map_coll_data (head with an
// offset along its x axis, right and left shoulder, right and left knee, hip): the rows' own bone
// numbers aren't VBN indices (they're the same for every fighter), so the nodes are the bones of
// those names. The extent is taken from the pose right after the motion advances (the pose the
// hurtboxes use, sm4sh_pose_local: the blend by slerp, the fall's lean), TransN's movement since the
// motion's frame 0 taken out, times the fighter's size, at least 2 either side; no front/back
// widening. Checked against the traced overlap on every contact tick of the three movement runs:
// within 0.005 (0 at whole frames), with the motion blend applied (claim sm4sh.motion.blend), and
// against the raw dumps of nrm_roy_down (the falling Fox, equal to 0.0001; S4-31).
//
// Solve (once a tick, before the fighters act, on the state the last tick left): two grounded
// fighters whose boxes overlap push apart. Energy (claim sm4sh.jostle.energy): in contact, the
// speed away from the other is sqrt(brake · overlap), brake = fighter_param_common 162 (0.045);
// the first tick out of contact shows -brake (whichever way the push went; every traced exit
// does); then 0. Depth: the pair separates in z toward ±0.5 (the fighter on the right when the
// contact began +), at most 0.4 a tick; out of contact z returns to 0 by 0.1 a tick.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

enum { CP_JOSTLE_BRAKE = 162 };
#define JOSTLE_MIN 2.0F
#define JOSTLE_DEPTH 0.5F
#define JOSTLE_SPEED_MAX 0.7F   // the push's speed limit (claim sm4sh.jostle.speed-cap; a heavy overlap, Bowser's, reaches it)
#define JOSTLE_TOP 16.0F
#define JOSTLE_HIT_IGNORE 8
#define ART_PUSH_MUL 10.0F   // an article body's push against the brake's (the hydrant's: claim sm4sh.pacman.hydrant-push)

static void quat_mat(const f32 q[4], f32 m[3][3])
{
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    m[0][0] = 1.0F - 2.0F * (y * y + z * z); m[0][1] = 2.0F * (x * y - z * w); m[0][2] = 2.0F * (x * z + y * w);
    m[1][0] = 2.0F * (x * y + z * w); m[1][1] = 1.0F - 2.0F * (x * x + z * z); m[1][2] = 2.0F * (y * z - x * w);
    m[2][0] = 2.0F * (x * z - y * w); m[2][1] = 2.0F * (y * z + x * w); m[2][2] = 1.0F - 2.0F * (x * x + y * y);
}

typedef struct { f32 r[3][3]; f32 t[3]; } Xf;   // affine (rotation · scale, translation)

// The box from the current pose (called right after the motion advances).
void sm4sh_jostle_box(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shChar *c = sm4sh_char(w, e);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    u16 n = c->skel.njoints;
    f32 mn = 0.0F, mx = 0.0F, top = 0.0F;
    bool posed = false;
    if (c->njostle && n && n <= SM_MAX_BONES && m && m->clip) {
        BonePose b[SM_MAX_BONES];
        Xf W[SM_MAX_BONES];
        // the pose the hurtboxes use (sm4sh_pose_local: the blend by slerp, a fall's lean, the captured and the turned blend
        // sources), with TransN's movement since the motion's frame 0 taken out: root motion, not pose
        if (!sm4sh_pose_local(w, e, b)) return;
        if (!x->pose_frozen && c->trans >= 0 && c->trans < (s16)n) {
            Vec3 t0 = sm4sh_trans_at(w, e, x->motion, 0.0F), tf = sm4sh_trans_at(w, e, x->motion, x->frame);
            b[c->trans].t = v3(tf.x, tf.y, t0.z);
        }
        for (u16 j = 0; j < n; j++) {
            Xf L;
            f32 q[4] = { 0.0F, 0.0F, 0.0F, 1.0F };
            if (b[j].flags & SM_BONE_QUAT) memcpy(q, b[j].r, sizeof q);
            else anim_euler_to_quat(b[j].r, q);
            anim_quat_normalize(q);
            quat_mat(q, L.r);
            f32 sc[3] = { b[j].s.x, b[j].s.y, b[j].s.z };
            for (int r = 0; r < 3; r++)
                for (int k = 0; k < 3; k++) L.r[r][k] *= sc[k];
            L.t[0] = b[j].t.x, L.t[1] = b[j].t.y, L.t[2] = b[j].t.z;
            s16 p = c->skel.parent[j];
            if (p < 0) {
                W[j] = L;
            } else {
                for (int r = 0; r < 3; r++) {
                    for (int k = 0; k < 3; k++)
                        W[j].r[r][k] = W[p].r[r][0] * L.r[0][k] + W[p].r[r][1] * L.r[1][k] + W[p].r[r][2] * L.r[2][k];
                    W[j].t[r] = W[p].r[r][0] * L.t[0] + W[p].r[r][1] * L.t[1] + W[p].r[r][2] * L.t[2] + W[p].t[r];
                }
            }
        }
        bool any = false;
        for (u32 k = 0; k < c->njostle; k++) {
            s16 j = c->jostle_node[k];
            if (j < 0 || j >= (s16)n) continue;
            const f32 *o = c->jostle_off[k];
            f32 z = W[j].t[2] + W[j].r[2][0] * o[0] + W[j].r[2][1] * o[1] + W[j].r[2][2] * o[2];
            f32 y = W[j].t[1] + W[j].r[1][0] * o[0] + W[j].r[1][1] * o[1] + W[j].r[1][2] * o[2];
            if (!any || z < mn) mn = z;
            if (!any || z > mx) mx = z;
            if (!any || y > top) top = y;
            any = true;
        }
        posed = any;
    }
    f32 size = sm4sh_fp(w, e, SM4SH_FP_SIZE);
    mn *= size;
    mx *= size;
    // the box's height: the same nodes' highest point (claim sm4sh.jostle.height), the fixed ground shape's
    // top (sm4sh_env.c kBody) without nodes. A pose wholly under the position (the ledge's hang) keeps its own top below it: the hang's
    // last pose is the box the first tick of the drop from the ledge solves with, and it reaches no one above (Peach let go of FD's ledge
    // under Fox falling past, mech_ceil_peach 373: no push; the fixed 16 pushed them apart)
    x->jtop = posed ? top * size : JOSTLE_TOP;
    if (mn > -JOSTLE_MIN) mn = -JOSTLE_MIN;
    if (mx < JOSTLE_MIN) mx = JOSTLE_MIN;
    // oriented by the model's yaw, which follows the facing a tick late (the probe's posture +0x64:
    // Mario's turn dash flips the facing on tick 450 and the yaw on 451, and the box of tick 451 is
    // the Turn pose's forward extent on the old side)
    if (x->yaw_lr >= 0) {
        x->jbox[0] = mn;
        x->jbox[1] = mx;
    } else {
        x->jbox[0] = -mx;
        x->jbox[1] = -mn;
    }
    // (a roll turns the fighter round as its script says (Reverse_Direction flips the facing, edges_roll_mario 464) but the
    // model's yaw keeps its side until the roll ends: the pose is the pre-roll one for the rest of the motion, claim
    // sm4sh.anim.roll-yaw). A back throw likewise: its script turns the thrower in the middle of the motion (Olimar's at
    // frame 7, Donkey Kong's at 15) and the model stays at the facing the throw began with until it ends (pikmin_throw_b
    // 447-486; claim sm4sh.anim.throw-yaw)
    if (x->status != S4ST_ESCAPE_F && x->status != S4ST_ESCAPE_B && !sm4sh_throwing(x->status)) x->yaw_lr = (s8)e->posture.facing;
}

static bool jostles(const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH || !((x->en_on >> S4_KE_JOSTLE) & 1) || x->j_skip) return false;
    // (the ledge statuses build their own box; the ledge is left out of the air pairs: sm4sh.jostle.air)
    if (e->situation != SM_GROUND && ((x->status >= S4ST_CLIFF_CATCH_MOVE && x->status <= S4ST_CLIFF_JUMP3) || x->status == S4ST_CLIFF_ROBBED)) return false;
    // (a fighter stepped on pushes nobody while it poses or falls from it: the short hop off it passes through its StepBack without a push,
    // mech_fs_g380 390 .. 393, and over its StepFall, mech_fs_a372_380 389; claim sm4sh.tread.jostle)
    if (x->status >= S4ST_TREAD_JUMP && x->status <= S4ST_TREAD_FALL) return false;
    // (a thrower pushes nobody and nobody pushes it until its throw's status ends, the released fighter included: over the throw census's
    // recordings (tests/sm4sh/throw_*) the thrower's jostle energy reads 0 in each of 6418 Throw / ThrowKirby ticks, the thrown fighter's in each
    // of 3730 after the release, the energy enabled throughout; claim sm4sh.jostle.throw)
    if (sm4sh_throwing(x->status)) return false;
    // (nor one on Pac-Man's trampoline or jumping off it, 0xC9 / 0xCA: Fox over Pac-Man at the same x pushes neither until his Fall,
    // sp_pacman_hi_other 499 .. 539; claim sm4sh.pacman.trampoline-other)
    if (x->status == 0xC9 || x->status == 0xCA) return false;
    return true;
}

void sm4sh_jostle_update(World *w)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) continue;
        Sm4shExt *x = sm4sh_ext(e);
        // (a victim in its hit stop keeps the last contact it computed with: its energy leaves the contact by the
        // -brake exit on the tick the stop ends; claim sm4sh.jostle.stop)
        // a hit (the attacker's stop or the victim's) takes the fighter out of the solve for its stop and HIT_IGNORE ticks after it
        // (Ultimate's hit_stop_invalid_jostle_frame, 8; claim sm4sh.jostle.hit-ignore)
        if (x->stop_attack <= 0) x->j_hit = 0;
        if (x->stop_victim <= 0) x->j_hitv = 0;
        if ((x->stop_victim > 1 && x->j_hitv == 1) || (x->stop_attack > 1 && x->j_hit)) x->j_ign = JOSTLE_HIT_IGNORE, x->j_skip = 1;   // (the solve sees the counters of the tick before: 1 is the last stop tick)
        // an article's hit takes its victim out for the stop alone (Villager running on through Fox in his flowerpot's hit stop pushes nothing,
        // nrm_murabito_dash 393 .. 396; after the stop the pair solves at once, sp_roy_lw_laser 416; claim sm4sh.jostle.article-stop)
        else if (x->stop_victim > 1 && x->j_hitv == 2) x->j_skip = 1;
        else if (x->j_ign > 0) x->j_ign--, x->j_skip = 1;
        else x->j_skip = 0;
        if (x->stop_victim > 1 && x->j_hitv) continue;   // (the victim's contact state stays as the hit left it until its stop's last tick)
        if (x->stop_victim <= 1) x->j_was = x->j_contact;
        x->j_contact = 0;
        x->j_dir = x->j_ovl = x->j_lim = 0.0F;
    }
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (!jostles(a)) continue;
        for (s32 k = i + 1; k < w->nentities; k++) {
            Entity *b = &w->entities[k];
            if (!jostles(b) || b->side != a->side) continue;   // (the two sides of a split stand on two stages)
            Sm4shExt *xa = sm4sh_ext(a), *xb = sm4sh_ext(b);
            // only bodies that overlap in height push (claim sm4sh.jostle.height: a fighter on a
            // Battlefield platform and one on the floor under it don't, platforms_jostle_mario)
            f32 ya = a->posture.pos.y, yb = b->posture.pos.y;
            bool ga = a->situation == SM_GROUND, gb = b->situation == SM_GROUND, mixed = ga != gb, airair = !ga && !gb;
            f32 lim_a = 0.0F, lim_b = 0.0F;
            if (ya + xa->jtop < yb || yb + xb->jtop < ya) continue;
            if (mixed || airair) {
                // a pair that isn't two grounded bodies (claim sm4sh.jostle.air-pair; Ultimate's ult.jostle.air-band, the pair
                // table's limits): (no band: a ground / air pair whose boxes overlap in height pushes; Ultimate's band, the higher bottom under the lower
                // box's middle, is not seen here: nrm_marth_tilts 433 starts with Fox 12.1 above Marth's feet over a box 15 high)
                if (airair) lim_a = lim_b = 0.4F;
            }
            f32 pa = a->posture.pos.x, pb = b->posture.pos.x;
            f32 ovl = pa <= pb ? (pa + xa->jbox[1]) - (pb + xb->jbox[0]) : (pb + xb->jbox[1]) - (pa + xa->jbox[0]);
            if (!(ovl > 0.0F)) continue;
            // a ground / air pair: the overlap is not weighted (S4-31: nrm_roy_down 503-509, the energy is sqrt(brake * the traced overlap) for both),
            // the push is limited to 0.15 for the grounded one (nrm_samus_dash, nrm_lucina_dash: -0.15 exactly) and 0.6 for the airborne one
            if (mixed) lim_a = ga ? 0.15F : 0.6F, lim_b = gb ? 0.15F : 0.6F;
            Entity *pair[2] = { a, b };
            for (int s = 0; s < 2; s++) {
                Entity *self = pair[s], *other = pair[1 - s];
                Sm4shExt *xs = sm4sh_ext(self);
                bool other_right = other->posture.pos.x >= self->posture.pos.x;
                // exactly level, both are pushed left; the tiebreak rule draws which one goes left
                // instead, so the pair parts (research/port_priority.md)
                if (pa == pb && sm_tiebreak_random(w)) other_right = self == pair[sm_tiebreak_swap(w, i, k, SM_TIE_PUSH)];
                xs->j_dir = other_right ? -1.0F : 1.0F;
                xs->j_ovl = ovl;
                xs->j_lim = self == a ? lim_a : lim_b;
                // the depth side is set when the contact begins and kept through it
                if (!xs->j_was) xs->j_zt = other_right ? -JOSTLE_DEPTH : JOSTLE_DEPTH;
                xs->j_contact = 1;
            }
        }
        // other games' grounded bodies (research/crossgame.md §1.6): their extent through the boundary;
        // this side's own push from the overlap (the other game pushes its own body by its own rule)
        for (s32 k = 0; k < w->nentities && a->situation == SM_GROUND; k++) {
            XJostle J;
            if (!xg_jostle_other(w, a, &w->entities[k], &J) || !xg_floor_shared(w, a, &J)) continue;
            Sm4shExt *xa = sm4sh_ext(a);
            f32 pa = a->posture.pos.x, pb = (J.lo + J.hi) * 0.5F;
            f32 ovl = pa <= pb ? (pa + xa->jbox[1]) - J.lo : J.hi - (pa + xa->jbox[0]);
            if (!(ovl > 0.0F)) continue;
            bool other_right = pb >= pa;
            xa->j_dir = other_right ? -1.0F : 1.0F;
            xa->j_ovl = ovl;
            if (!xa->j_was) xa->j_zt = other_right ? -JOSTLE_DEPTH : JOSTLE_DEPTH;
            xa->j_contact = 1;
        }
    }
    // Pac-Man's Fire Hydrant (claim sm4sh.pacman.hydrant-push): a body 5 either side of its place, up to its top, that pushes and is not pushed:
    // the overlap with the fighter's box on the side its place is, the push sqrt(brake · overlap · its factor, 10 standing, 1 launched), not
    // capped (Fox running into it and forward-smashing it, sp_pacman_lw_smash 425 .. 482, sp_pacman_lw_struck 431 .. 482: within 0.004 of every
    // tick; launched by the smash, it pushes him on through his own stop and its flight, 483 .. 496); the depth separation and the -brake exit
    // as a fighter pair's. A hit's ignore count is the fighter pair's alone: Fox, stopped by his hit on Pac-Man, is still pushed. Who stands on
    // it is not pushed.
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (a->kind != SM_KIND_FIGHTER || a->game != SM_GAME_SM4SH) continue;
        Sm4shExt *xa = sm4sh_ext(a);
        if (xa->j_skip) {   // (out of the pairs for a hit's stop and count: back in for the article alone)
            xa->j_skip = 0;
            const bool in = jostles(a);
            xa->j_skip = 1;
            if (!in || (xa->stop_victim > 1 && xa->j_hitv)) continue;
        } else if (!jostles(a)) continue;
        for (s32 k = 0; k < w->nentities; k++) {
            f32 hx, hy0, hy1, hw, mul;
            if (!sm4sh_artm_push_body(w, &w->entities[k], &hx, &hy0, &hy1, &hw, &mul)) continue;
            // (standing, factor 10, it pushes those on the ground alone: Pac-Man running off its top falls past its side unpushed, sp_pacman_lw_dsmash
            // 426; launched it pushes those in the air too: Pac-Man knocked off it, sp_pacman_lw_smash 507)
            if (mul > 1.0F && a->situation != SM_GROUND) continue;
            const f32 fy = a->posture.pos.y;
            if (!(fy < hy1 - 0.005F) || fy + xa->jtop < hy0) continue;
            const f32 fx = a->posture.pos.x;
            const bool right = fx >= hx;
            const f32 ovl = right ? (hx + hw) - (fx + xa->jbox[0]) : (fx + xa->jbox[1]) - (hx - hw);
            if (!(ovl > 0.0F)) continue;
            xa->j_zt = right ? JOSTLE_DEPTH : -JOSTLE_DEPTH;   // (the depth side follows its side: Fox past the launched one goes to -0.5, 483 .. 485)
            xa->j_dir = right ? 1.0F : -1.0F;
            xa->j_ovl = mul * ovl;
            xa->j_lim = -1.0F;   // (an article's push: not capped, sm4sh_jostle_speed)
            xa->j_contact = 1;
        }
    }
}

// XgRules.jostle_box: the box other games' bodies meet, while this fighter takes part in the solve.
bool sm4sh_xg_jostle_box(const World *w, const Entity *e, f32 *lo, f32 *hi)
{
    (void)w;
    if (!jostles(e) || e->situation != SM_GROUND || sm4sh_cext(e)->captured) return false;
    const Sm4shExt *x = sm4sh_cext(e);
    *lo = e->posture.pos.x + x->jbox[0];
    *hi = e->posture.pos.x + x->jbox[1];
    return true;
}

// The jostle energy (energy 7) and the depth separation.
// The energy's value alone: it follows the contact through a hit stop too (the normals recordings: a stopped
// fighter's energy 7 leaves -0.3149 for -0.045 and 0 when the contact ends; claim sm4sh.jostle.stop), while the
// depth separation and the push wait for the stop to end.
void sm4sh_jostle_speed(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Sm4shEnergy *en = &x->en[S4_KE_JOSTLE];
    f32 brake = sm4sh_cp(w, e, CP_JOSTLE_BRAKE);
    // (a buried fighter is held in the floor: its own push shows 0 while the other's goes on, vic_wiifit_jab_bury 438; claim sm4sh.damage.bury)
    if (x->status == S4ST_BURY || x->status == S4ST_BURY_WAIT) en->speed[0] = 0.0F;
    else if (x->j_contact) {
        f32 v = sm_sqrtf(brake * x->j_ovl);
        if (x->j_lim > 0.0F && v > x->j_lim) v = x->j_lim;
        en->speed[0] = x->j_dir * (x->j_lim < 0.0F || v <= JOSTLE_SPEED_MAX ? v : JOSTLE_SPEED_MAX);
    }
    else if (x->j_was && x->j_last > brake) en->speed[0] = -brake;   // (Fox's exit at 0.023: 0 at once)
    else en->speed[0] = 0.0F;
    x->j_last = sm_absf(en->speed[0]);
    en->speed[1] = 0.0F;
}

// A fighter whose status turned the jostle energy off (a damage status) shows the value it held through its stop, then
// leaves it by the -brake exit and 0 (the normals recordings, claim sm4sh.jostle.stop). The fighter isn't pushed by it.
void sm4sh_jostle_off_exit(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if ((x->en_on >> S4_KE_JOSTLE) & 1) return;
    Sm4shEnergy *en = &x->en[S4_KE_JOSTLE];
    f32 brake = sm4sh_cp(w, e, CP_JOSTLE_BRAKE);
    if (en->speed[0] != 0.0F) en->speed[0] = sm_absf(en->speed[0]) > brake ? -brake : 0.0F;
}

void sm4sh_jostle_energy(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_jostle_speed(w, e);
    f32 z = e->posture.pos.z, dz;
    if (x->j_contact) {
        dz = x->j_zt - z;
        if (dz > 0.4F) dz = 0.4F;
        if (dz < -0.4F) dz = -0.4F;
    } else {
        dz = z > 0.1F ? -0.1F : z < -0.1F ? 0.1F : -z;
    }
    e->posture.pos.z = z + dz;
}
