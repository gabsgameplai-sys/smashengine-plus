// brawl_art_popo.c — the Ice Climbers' articles on the framework of brawl_article.c: the Ice Shot (wnPopoIceShot, weapon kind 109, the game's article 1; the class
// is in sora_melee.rel, its kinetic transactor wnPopoIceShotKineticTransactor next to it). Claims brawl.popo.iceshot.*.
//
// ref: ftPopoTransactor::activeArticle (0x80A5063C) makes it at the climber's node 0 plus an offset (12 in front, 18 up: the probe, Popo and Nana alike) with
// wnPopoIceShot::activate (0x80A563D0): LA-Basic 5 -1, LA-Basic 6 (its hit points) IC 24001, LA-Bit 3 off, action 0. It hangs there only in name: its
// kinetic type 32 (the transactor, 0x80A57934) falls it at IC 4003 (-0.2) a frame from rest (IC 4002 its x speed, 0). The climber's "Article Event 02" (the
// move's second command, some frames on) is wnPopoIceShot::shoot (0x80A56560): LA-Basic 5 = IC 24002 + IC 24004 (its life), action 1 requested. Action 1's
// loop asks the floor each frame and sets the kinetic type to 34 (on it: x speed kept, no y, a push down slopes) or 33 (in the air: the x speed IC 4000 along
// the facing when it came from 32, gravity IC 4003 with no cap); the hitbox (3 damage at 361, 50 growth, 5 base, size 3.84) is the subaction 1's.
// processUpdate (0x80A566B4): in action 1, LA-Basic 5 counts down; below IC 24004 (190) the model's scale shrinks by IC 4005 (0.994) a frame, which lowers the ground
// shape's bottom with it (the shot rides 4 x scale over the floor), and its power drops by IC 4006 (0.992) a frame, set as an integer damage.
// updateEnergy (0x80A57E10): a wall on the side it moves toward turns it round (IC 4010: it ends if faster; each bounce costs IC 24005 life) -- walls aren't
// simulated (divergence brawl.popo.iceshot-walls). Lives ended by hits are the framework's (the bullet rules).
#include "brawl_article_int.h"

#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_skel.h"
#include "sm_player.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum { K_START = 32, K_AIR = 33, K_GROUND = 34 };   // wnPopoIceShotKineticTransactor::changeKinetic's types (kept in ra_int[0])
enum { ACT_WAIT = 0, ACT_GO = 1, ACT_END = 2 };

#define SHOT_AHEAD 12.0F   // where it is made: ftPopoTransactor::activeArticle's offset from the climber (the probe), claim brawl.popo.iceshot.make
#define SHOT_UP 18.0F
#define SHAPE_BOTTOM 4.0F  // its ground shape's bottom under the node at scale 1 (the probe: 4.65 over a floor at 0.64 + 0.01), claim brawl.popo.iceshot.shape

bool brawl_popo_code(u8 code) { return code == BRAWL_ARTC_ICESHOT || code == BRAWL_ARTC_BLIZZARD || code == BRAWL_ARTC_ROPE; }

static f32 pf(const BrawlArticleDef *d, u32 k) { return d && k < d->npf ? d->pf[k] : 0.0F; }
static s32 pi(const BrawlArticleDef *d, u32 k) { return d && k < d->npi ? d->pi[k] : 0; }

// --- the Blizzard's ice (wnPopoBlizzard, kind 101; the game's article 0 = data header word 43, which has one subaction (the hitboxes) and no actions) ---------------
// ref: ftPopo's article maker (m105:bf18 = 0x810830c4): at the climber's node 39 (the mouth's) plus (IC 4004 along the facing, IC 4005 up) it activates the weapon
// (wnPopoBlizzard::activate, m105:17e50 = 0x8108effc): Weapon::activate, motion 0, and the motion energy resets to a speed IC[4000] (2.8) along an angle drawn at
// random: A = IC[4002] + randf * (IC[4003] - IC[4002]) degrees (the weapon's own constants 45, 100), mirrored with the facing, as radians minus a quarter turn
// (f29 = 0.017453292 * (A * lr) - pi/2: (cos f29, sin f29) * speed = (the facing x sin A, -cos A) * speed: the ice flies out and down to 45 degrees up);
// its acceleration is 0 along x and IC[4001] (0.125) along y (the ice rises). The hitbox script is the article's subaction 0 (three Special Offensive Collisions
// 2 / 1 / 1 damage at frames 0 / 2 / 6, a sync timer between, the async one's end Terminate Instance at frame 9: the game's life is nine frames).
// Claims brawl.popo.blizzard.*.
#define BLZ_TWO_PI 6.2831855F
static void blizzard_start(World *w, Entity *owner, Entity *a, const BrawlArticleDef *d, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    Vec3 n = nb > 39 ? mat43_apply(&m[39], v3(0.0F, 0.0F, 0.0F)) : owner->posture.pos;
    f32 lr = owner->posture.facing < 0 ? -1.0F : 1.0F;
    a->posture.facing = owner->posture.facing;
    a->posture.pos = a->posture.pos_prev = v3(n.x + brawl_ic_basic_f(w, owner, 4004) * lr, n.y + brawl_ic_basic_f(w, owner, 4005), 0.0F);
    f32 r = brawl_randf(w, owner, "blizzard_angle");
    f32 f29 = 0.017453292F * ((pf(d, 2) + r * (pf(d, 3) - pf(d, 2))) * lr) - 1.5707964F;
    while (f29 < 0.0F) f29 += BLZ_TWO_PI;
    while (f29 > BLZ_TWO_PI) f29 -= BLZ_TWO_PI;
    f32 s, c;
    brawl_sincos_rad(f29, &s, &c);
    x->speed[0] = pf(d, 0) * c;
    x->speed[1] = pf(d, 0) * s;
    x->accel[0] = 0.0F;
    x->accel[1] = pf(d, 1);
    x->ground = 0;
    x->visible = 1;
    *motion0 = 0;
    *status0 = -1;
}

void brawl_popo_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    (void)from, (void)w;
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code == BRAWL_ARTC_BLIZZARD) {
        blizzard_start(w, owner, a, d, motion0, status0);
        return;
    }
    if (x->code == BRAWL_ARTC_ROPE) {   // the Belay's rope (wnPopoRubber): a physics rope between the climbers; the trace lists it at the origin, facing 0, its statuses 1..4 asked by the scripts
        a->posture.facing = 0;
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        x->visible = 1;
        *motion0 = -1;
        *status0 = 1;
        return;
    }
    a->posture.facing = owner->posture.facing;
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + (f32)owner->posture.facing * SHOT_AHEAD, owner->posture.pos.y + SHOT_UP, 0.0F);
    x->la_int[5] = -1;
    x->la_int[6] = pi(d, 1);
    x->la_bit &= ~(1u << 3);
    x->scale = 1.0F;
    x->ra_int[0] = K_START;
    x->speed[0] = 0.0F;
    x->speed[1] = 0.0F;
    x->accel[0] = 0.0F;
    x->accel[1] = pf(d, 3) * x->scale;
    x->ground = 0;
    x->visible = 1;
    *motion0 = 0;
    *status0 = ACT_WAIT;
}

// ref: wnPopoIceShot::shoot (0x80A56560), by the climber's 10 01
void brawl_popo_shoot(World *w, Entity *owner, u32 index)
{
    if (index != 1) return;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (!brawl_is_article(a) || article_owner(w, a) != owner || brawl_cart(a)->code != BRAWL_ARTC_ICESHOT || brawl_cart(a)->status != ACT_WAIT) continue;
        BrawlArtExt *x = brawl_art(a);
        const BrawlArticleDef *d = brawl_art_def(w, a);
        x->la_int[5] = pi(d, 2) + pi(d, 4);
        x->detached = 1;
        brawl_art_change_status(w, a, ACT_GO);
        return;
    }
}

// ref: wnPopoIceShotKineticTransactor::changeKinetic (0x80A57934), types 33 and 34 (script event 0E 00): coming from neither, the x speed is IC 4000 along the
// facing times the scale and the y speed 0; 33 then falls at IC 4003 (the speed is set, not kept), 34 keeps the x speed and has no y.
void brawl_popo_kinetic(World *w, Entity *a, s32 type)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (type != K_AIR && type != K_GROUND) return;
    if (x->ra_int[0] != K_AIR && x->ra_int[0] != K_GROUND) {
        x->speed[0] = (f32)a->posture.facing * pf(d, 0) * x->scale;
        x->speed[1] = 0.0F;
    }
    x->accel[0] = 0.0F;
    x->accel[1] = type == K_AIR ? pf(d, 3) : 0.0F;
    if (type == K_GROUND) x->speed[1] = 0.0F;
    x->ra_int[0] = type;
}

// ref: wnPopoIceShot::processUpdate (0x80A566B4)
void brawl_popo_act(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    // the rope's last status (4): the rope draws itself in, a node a frame (wnPopoRubberStatusUniqProcessCommon::execFixPos 0x81095E5C: Physics.set2ndRewind, the weapon goes with
    // the last active node; the probe: gone ten frames after status 4); claim brawl.popo.belay.rope
    if (x->code == BRAWL_ARTC_ROPE) {
        if (x->status == 4 && ++x->la_int[0] > 10) brawl_art_remove(w, a);
        // the rope pays out as far as the climbers have been apart (Physics.set2ndActiveNodeNum grows with the pull; at most the 11 links' 44): the draw's length
        // (la_float 0; brawl_article.c art_pose_ex, claim brawl.popo.rope-draw)
        Entity *ro = article_owner(w, a);
        Entity *rn = ro ? player_partner(w, ro->fighter.port) : NULL;
        if (x->status >= 1 && x->status <= 3 && ro && rn && rn != ro) {
            Mat43 pm[SM_MAX_BONES], nm[SM_MAX_BONES];
            if (brawl_skel_pose(w, ro, pm) > 39 && brawl_skel_pose(w, rn, nm) > 3) {
                Vec3 e0 = mat43_apply(&nm[3], v3(0.0F, 0.0F, 0.0F)), e1 = mat43_apply(&pm[39], v3(0.0F, 0.0F, 0.0F));
                f32 dd = sm_sqrtf((e1.x - e0.x) * (e1.x - e0.x) + (e1.y - e0.y) * (e1.y - e0.y));
                if (dd > x->la_float[0]) x->la_float[0] = dd > 44.0F ? 44.0F : dd;
            }
        }
        return;
    }
    if (x->status == ACT_END) x->ground = 0;   // (its ground shape is off from the update after the hit: the trace's "ground" stays true on the hit's own row)
    if (x->status != ACT_GO) return;
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->la_int[5] >= 0) x->la_int[5]--;
    if (x->la_int[5] < pi(d, 4)) {
        f32 was = x->scale;
        x->scale *= pf(d, 5);
        // the node hangs SHAPE_BOTTOM x scale over the ground shape's bottom, which stays: in the air too (the probe's y drops 0.024 a frame more)
        a->posture.pos.y -= SHAPE_BOTTOM * (was - x->scale);
        if (a->hit.hb[0].state != SM_HB_OFF) {
            if (x->la_float[1] == 0.0F) x->la_float[1] = a->hit.hb[0].damage * x->pow_mul;   // (Attack.getPower at the shot: the damage with the owner's staleness)
            x->la_float[1] *= pf(d, 6);
            a->hit.hb[0].damage = (f32)(s32)x->la_float[1];
            // the hit area follows the model's scale (the trace lists the hitbox's own size, brawl_trace_items divides it out again; claim brawl.popo.iceshot.scale)
            if (x->la_float[2] == 0.0F) x->la_float[2] = a->hit.hb[0].radius;
            a->hit.hb[0].radius = x->la_float[2] * x->scale;
            // late in its life the shot pushes no more: setReactionEffect / Fix / Add (0) once LA-Basic 5 is under IC 24004 - IC 24003 (the probe's shield scenario: kbg and bkb 0
            // from the 20th tick of the shrink)
            if (x->la_int[5] < pi(d, 4) - pi(d, 3)) a->hit.hb[0].kbg = a->hit.hb[0].bkb = a->hit.hb[0].wkb = 0.0F;
        }
    }
    (void)w;
}

// The energy step (wnPopoIceShotKineticTransactor::updateEnergy, then the normal energy): the speed grows by the acceleration, the position by the speed
bool brawl_popo_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_BLIZZARD) {   // the motion energy: the speed grows by the acceleration, then the position by the speed
        x->speed[0] += x->accel[0];
        x->speed[1] += x->accel[1];
        a->posture.pos.x += x->speed[0];
        a->posture.pos.y += x->speed[1];
        a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
        return true;
    }
    if (x->code != BRAWL_ARTC_ICESHOT) return false;
    const BrawlArticleDef *d = brawl_art_def(w, a);
    // ref: wnPopoIceShotKineticTransactor::updateEnergy (0x80A57E10): a wall on the side it moves toward (Ground.isTouch(4) with a speed of 0 or more, isTouch(2) with one of 0
    // or less, found by the last collision step: la_int[8]) ends it when it is as fast as IC 4010, else turns the x speed round and costs IC 24005 of its life, ending it
    // at IC 24006. NOT checked against a trace (no stage of the traced ones puts a wall in reach: divergence brawl.popo.iceshot-walls); the reach of the shape sideways
    // is assumed to be its bottom's, SHAPE_BOTTOM x scale
    if (x->la_int[8]) {
        x->la_int[8] = 0;
        if (sm_absf(x->speed[0]) >= pf(d, 10)) {
            brawl_art_change_status(w, a, ACT_END);
        } else {
            x->speed[0] = -x->speed[0];
            x->la_int[5] -= pi(d, 5);
            if (x->la_int[5] <= pi(d, 6)) brawl_art_change_status(w, a, ACT_END);
        }
    }
    if (x->la_int[7]) {   // wnPopoIceShotKineticTransactor::updateEnergy: LA-Bit 4 turns the x speed round
        x->speed[0] = -x->speed[0];
        x->la_int[7] = 0;
    }
    if (x->ra_int[0] == K_GROUND) {
        // a slope's push (IC 4007 x the floor's normal x x IC 4008 against the way it goes up, IC 4009 with it): none on a level floor
        f32 ax = 0.0F;
        if (x->ground && x->touch_n[0] != 0.0F) {
            bool same = (x->speed[0] < 0.0F) == (x->touch_n[0] < 0.0F);
            ax = x->touch_n[0] * pf(d, 7) * (same ? pf(d, 9) : pf(d, 8));
        }
        x->accel[0] = ax;
    }
    x->speed[0] += x->accel[0];
    x->speed[1] += x->accel[1];
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// The floor under its ground shape (a point SHAPE_BOTTOM x scale under the node): it stands on it, the touch normal kept for the slope's push
void brawl_popo_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_ICESHOT) return;
    x->stage = 0;
    f32 hb = SHAPE_BOTTOM * x->scale;
    if (x->status == ACT_GO && x->speed[0] != 0.0F) {   // a wall in the way it goes (the shape's side at the node's height)
        f32 sgn = x->speed[0] > 0.0F ? 1.0F : -1.0F;
        Vec2 wa = { a->posture.pos_prev.x + sgn * hb, a->posture.pos_prev.y }, wb = { a->posture.pos.x + sgn * hb, a->posture.pos.y }, wat;
        s32 wl;
        if (env_line_sweep(w, sgn > 0.0F ? SM_LINE_RWALL : SM_LINE_LWALL, wa, wb, &wat, &wl)) x->la_int[8] = 1;
    }
    Vec2 from, to, at;
    if (x->ground) {   // standing: look 1 above and below its bottom (a slope or the shape growing smaller moves it)
        from = (Vec2){ a->posture.pos.x, a->posture.pos.y - hb + 1.0F };
        to = (Vec2){ a->posture.pos.x, a->posture.pos.y - hb - 1.0F };
    } else {
        from = (Vec2){ a->posture.pos_prev.x, a->posture.pos_prev.y - hb };
        to = (Vec2){ a->posture.pos.x, a->posture.pos.y - hb };
    }
    s32 line;
    if (!env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) {
        x->ground = 0;
        return;
    }
    a->posture.pos.y = at.y + hb + 0.01F;
    Vec2 n = { 0.0F, 1.0F };
    f32 dist;
    env_line_project(w, line, (Vec2){ a->posture.pos.x, a->posture.pos.y }, &dist, &n);
    x->touch_n[0] = n.x, x->touch_n[1] = n.y;
    x->speed[1] = 0.0F;
    x->stage = 1;
    x->ground = 1;
}

// The status's entry: the end (action 2) has no energy -- it stands where it was hit (the probe: speed 0, hidden by the script, gone 5 frames on)
void brawl_popo_status(World *w, Entity *a, s32 status)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (status != ACT_END) return;
    x->speed[0] = x->speed[1] = 0.0F;
    x->accel[0] = x->accel[1] = 0.0F;
}

// ref: wnPopoIceShot::notifyEventCollisionAttack (0x80A56B78) and ...AttackCheck (0x80A56E68): in flight, a hit on a fighter ends it (action 2); a shield it is on the
// way to turns it round instead (LA-Bit 4: the next updateEnergy flips the x speed) and does not end it (LA-Bit 5); so does a reflector (log kind 3: its team
// becomes the reflector's), even when its own attack hit something in the same frame (the probe: Nana's shot turned by Pit's ring as it hits Popo's reflected
// one flies on). Its hit points run out (notifyEventOnDamage, brawl_art_detect_iceshot): it ends whatever else. Claim brawl.popo.iceshot-shield
void brawl_popo_hit(World *w, Entity *a, u32 outcome)
{
    BrawlArtExt *x = brawl_art(a);
    x->hit = 0;
    if (x->status != ACT_GO) return;
    // a shield part it flew toward (a guard, a counter's, a passive shield) turned it at the contact (LA-Bit 4, set in art_vs_fighter: the probe's shot
    // met by Marth's counter comes back at 1.5); it goes on
    bool spent = x->la_int[6] < 0;
    if (!spent && (outcome & SM_AOUT_REFLECT)) return;
    if (!spent && (outcome & SM_AOUT_SHIELD) && !(outcome & SM_AOUT_HIT)) return;
    brawl_art_change_status(w, a, ACT_END);
}
