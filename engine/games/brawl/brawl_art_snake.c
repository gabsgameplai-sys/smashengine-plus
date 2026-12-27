// brawl_art_snake.c — Snake's weapons (wnSnake*, ft_snake.rel / sora_melee.rel), on the article framework of brawl_article.c.
//
// The weapons' statuses and motions are the moveset's (PSA: brawl_article.c runs them); what is native is each class's start
// (activate), its energies and map contact, and the few events the scripts hand to code. Read with tools/brawl_lift.py from a
// RAM dump (docs/porting/brawl.md step 4); the constants are the article struct's block (brawl_article.c art_param_layout).
// Probe scenarios: tests/brawl/sp_snake_*. Claims brawl.snake.* (research/brawl/claims.toml).
//
// Article indexes (the game's list; claim brawl.snake.articles): 0 the mine (wnSnakeMine, kind 22), 1 the mortar
// (wnSnakeTrenchMortar, 19), 2 the RPG-7 (21), 3 the Cypher (23), 4 C4 (24), 5 C4's remote (25), 6 the Nikita launcher (28);
// the list here goes on with the children weapons make: 7 the mortar's shell (20), 8 the missile (29).
#include "brawl_article_int.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"

#define MISSILE_MUZZLE 3   /* the launcher's muzzle bone (the probe's spawn point) */
#define GR_HAND_BONE 57
enum { IDX_MINE = 0, IDX_MORTAR = 1, IDX_RPG = 2, IDX_CYPHER = 3, IDX_C4 = 4, IDX_C4SW = 5, IDX_NIKITA = 6, IDX_SHELL = 7, IDX_MISSILE = 8 };

bool brawl_snake_code(u8 c) { return c >= BRAWL_ARTC_MORTAR && c <= BRAWL_ARTC_BOX; }

static bool gr_hand(World *w, Entity *a, Vec3 *out, Vec3 *off);
#define BRAWL_PI_DEG (180.0F)
static f32 pf(const BrawlArticleDef *d, u32 k) { return d && k < d->npf ? d->pf[k] : 0.0F; }
static s32 pint(const BrawlArticleDef *d, u32 k) { return d && k < d->npi ? d->pi[k] : 0; }
static Entity *owner_of(World *w, Entity *a) { return article_owner(w, a); }

// --- the Cypher (claim brawl.snake.cypher) ---------------------------------------------------------------------------------------
// wnSnakeCypher (m122:1cf08, the block pf: 1 .05 1.25 1.5 .001 1 1.5 9 8 0 .05 3.5 and the int 600): the camera Snake hangs from. In its
// status 0 it is on his raised hand (the bone it is linked to, 57; Posture.setSyncConstraintNode) while his CypherHang code lifts him
// (brawl_ft_snake.c); let go (Article Event 02: Snake's SpecialAirHiCut, or any other status he leaves SpecialAirHiHang for) it flies up:
// status 2, motion 2 with its 6% hitbox (the article's script), its motion energy accelerating 0.05 (pf[10]) up to 3.5 (pf[11]) along
// y (m122:1d0d4).
static void cypher_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    a->posture.pos_prev = a->posture.pos;
    if (x->status == 0 || x->status == 1) {
        Vec3 hand;
        if (gr_hand(w, a, &hand, NULL)) a->posture.pos = hand;
        return;
    }
    if (x->status == 2) {
        x->speed[1] += pf(d, 10);
        if (x->speed[1] > pf(d, 11)) x->speed[1] = pf(d, 11);
        a->posture.pos.x += x->speed[0];
        a->posture.pos.y += x->speed[1];
    }
}

static void cypher_eject(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->status == 2 || x->status == 3) return;
    // The model's root keeps the hand's turn: its y axis is the bone's z axis (row 2, the way the hanging camera points; the
    // probe's hitbox, 2 along the model's y, is at that tilt after the up special and upright after a cancel), x the bone's x
    Mat43 hm[SM_MAX_BONES];
    if (brawl_skel_pose(w, owner, hm) > GR_HAND_BONE) {
        const Mat43 *h = &hm[GR_HAND_BONE];
        f32 r[3][3];
        for (int i = 0; i < 3; i++) {
            r[0][i] = h->m[0][i];
            r[1][i] = h->m[2][i];
        }
        for (int k = 0; k < 2; k++) {
            f32 q = r[k][0] * r[k][0] + r[k][1] * r[k][1] + r[k][2] * r[k][2], n = q <= 1.17549435e-38F ? 0.0F : sm_sqrtf(q);
            if (n > 0.0F) for (int i = 0; i < 3; i++) r[k][i] /= n;
        }
        r[2][0] = r[0][1] * r[1][2] - r[0][2] * r[1][1];
        r[2][1] = r[0][2] * r[1][0] - r[0][0] * r[1][2];
        r[2][2] = r[0][0] * r[1][1] - r[0][1] * r[1][0];
        memcpy(x->root, r, sizeof r);
        x->root_set = 1;
    }
    brawl_art_change_status(w, a, 2);
    a->posture.pos = v3(owner->posture.pos.x - 0.328F * (f32)owner->posture.facing, owner->posture.pos.y + 27.045F, 0.0F);
    x->speed[0] = 0.0F;
    x->speed[1] = 0.0F;
    x->la_int[5] = pint(d, 0);
}

// --- C4 (claim brawl.snake.c4) ------------------------------------------------------------------------------------------------
// wnSnakeC4 (kind 24, m122:17cb4): made by the fighter's Generate Article 4 (SpecialLwStart: nothing but a name until the fighter's
// "Set Remote Article SubAction 4 1 / 2" puts it in the hand), carried on the hand bone while its action 1 / 2 (motions 3 / 2) holds,
// let go by Article Event 02 (status 0: falls, from -pf[0] at pf[1] a frame to -pf[2]), stuck by the action's term (reqC: it touched the
// map) to status 5 (motion 4); the detonation (Set Remote 4 6, the fighter's SpecialLwBlast) puts every C4 in status 6: motion 5, the
// blast hitbox (17%, angle 80) and the removal four frames on. LA-Basic 5 (the first int, 900) counts down from the release to the same blast.
// On the hand bone (57) with the model's own offset (0.1167, 0.7949 in the bone's x and y; fitted to the probe's carried C4)
static Vec3 c4_hand(World *w, Entity *a, bool *ok)
{
    Entity *o = owner_of(w, a);
    Mat43 m[SM_MAX_BONES];
    *ok = o && brawl_skel_pose(w, o, m) > GR_HAND_BONE;
    return *ok ? mat43_apply(&m[GR_HAND_BONE], v3(0.1167F, 0.7949F, 0.0F)) : v3(0.0F, 0.0F, 0.0F);
}

// Carried: on the hand, flat in z; within 1.5 of the floor below it stands on it (the probe's carried C4 is on the floor a frame before it
// is let go: its hand is 0.75 above; fitted, between 0.75 and 2.4)
static void c4_hold(World *w, Entity *a)
{
    bool ok;
    Vec3 p = c4_hand(w, a, &ok);
    if (!ok) return;
    a->posture.pos = v3(p.x, p.y, 0.0F);
    Vec2 at;
    s32 line;
    if (env_line_sweep(w, SM_LINE_FLOOR, (Vec2){ p.x, p.y }, (Vec2){ p.x, p.y - 1.5F }, &at, &line)) a->posture.pos.y = at.y;
}

// Stuck on a fighter (status 4): the place it was put, kept in the space of the bone it met (ref: m122:185e0: Link.setModelConstraintPosOrt on
// the node of the hit part)
static void c4_follow(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Entity *v = x->link >= 0 ? world_entity(w, (EntityHandle)x->link) : NULL;
    Mat43 m[SM_MAX_BONES];
    if (!v || v->kind != SM_KIND_FIGHTER || brawl_skel_pose(w, v, m) <= (u32)x->link_bone) {
        x->link = -1;   // (the fighter is gone: it drops)
        x->detached = 1;
        x->req_status = 0;
        x->gspeed = 0.0F;
        return;
    }
    a->posture.pos = mat43_apply(&m[x->link_bone], v3(x->link_off[0], x->link_off[1], x->link_off[2]));
}

// ref: wnSnakeC4 (m122:1844c / 185e0): in the slap's status (3) its inert sphere (size 3, 5 in front of the hand) meets an opponent's part: the
// first part by number in it is the one it sticks to, status 4. The place it takes on the part is the hand's, 5.94 further on and 0.21
// lower (fitted to the probe's slap on Fox's head: the C4 then keeps its place in that bone's space), in z the bone's less 0.02
// (claim brawl.snake.c4-stick, approximate)
static void c4_attach(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Entity *o = owner_of(w, a);
    bool ok;
    Vec3 h = c4_hand(w, a, &ok);
    if (!o || !ok) return;
    f32 f = (f32)o->posture.facing;
    Vec3 c = v3(h.x + 5.0F * f, h.y, 0.0F);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *v = &w->entities[i];
        if (v == o || v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_BRAWL) continue;
        const HitBody *body = &v->hit.body;
        if (body->state >= 2 || body->timed >= 2) continue;
        for (u32 j = 0; j < body->nhurt && j < SM_HURTBOXES; j++) {
            const Hurtbox *hu = &v->hit.hurt[j];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state == SM_HURT_INTANGIBLE || !hit_test_capsules(c, c, 3.0F, hu->wa, hu->wb, hu->radius)) continue;
            Mat43 m[SM_MAX_BONES], inv;
            if (brawl_skel_pose(w, v, m) <= (u32)hu->bone || !mat43_invert(&inv, &m[hu->bone])) return;
            Vec3 p = v3(h.x + 5.9445F * f, h.y - 0.2117F, m[hu->bone].m[3][2] - 0.0191F);
            Vec3 l = mat43_apply(&inv, p);
            x->link = (s32)entity_handle(w, v);
            x->link_bone = hu->bone;
            x->link_off[0] = l.x, x->link_off[1] = l.y, x->link_off[2] = l.z;
            a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);   // (the probe's stuck C4 reads 0 for the frame it sticks)
            brawl_art_change_status(w, a, 4);
            return;
        }
    }
}

static void c4_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    a->posture.pos_prev = a->posture.pos;
    if (x->code == BRAWL_ARTC_C4SW) return;
    if (x->code == BRAWL_ARTC_C4 && x->status == 6 && x->la_int[2] > 0) {   // frozen by the hit it dealt
        x->la_int[2]--;
        return;
    }
    if (x->status < 0) {   // (the hand's place, kept two updates: the release takes the older, the pose the script ran on)
        bool ok;
        Vec3 p = c4_hand(w, a, &ok);
        memcpy(x->c4h[1], x->c4h[0], sizeof x->c4h[0]);
        x->c4h[0][0] = p.x, x->c4h[0][1] = p.y, x->c4h[0][2] = p.z;
        return;
    }
    if (x->detached && x->status != 6 && x->la_int[5] > 0 && --x->la_int[5] <= 0) brawl_art_change_status(w, a, 6);
    switch (x->status) {
    case 1: case 2: case 3:
        c4_hold(w, a);
        break;
    case 4:
        c4_follow(w, a);
        break;
    case 0:
        x->gspeed -= pf(d, 1);
        if (x->gspeed < -pf(d, 2)) x->gspeed = -pf(d, 2);
        a->posture.pos.y += x->gspeed;
        break;
    case 6:   // (the blast frame is the status's first: the next moves it off the ground in the probe's flags)
        x->ground = 0;
        if (++x->la_int[1] > 4) x->remove = 1;
        break;
    default:
        break;
    }
}

// --- the Remote Missile (claim brawl.snake.missile) ------------------------------------------------------------------------------
// wnSnakeNikita (the launcher: held on his hand, no code of its own) makes wnSnakeNikitaMissile at its second motion (Generate
// Article 0). ref: m122:25fc8 (the missile's activate, 0x8108EB74): the control energy's speed ramps by P+0x04 (0.055) up to P+0x08
// (1.6) along its heading, the heading steering toward the stick's angle by at most P+0x10 degrees a frame (3; halved within P+0x14
// = 15 degrees of the stick; the speed target falls toward P+0x0C = 0.4 while it turns); LA-Basic 5 is its life 20 (P+0x38: damage
// taken subtracts), RA-Basic 0 / 1 the flight's 200 / 50 frames, and the blast is the 14% one when it has flown more than
// P+0x50 = 36 frames (RA-Bit 0). Constants: the article struct's block; the propulsion is in brawl.snake.missile.
static void missile_start(World *w, Entity *owner, Entity *a, const Entity *from)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    a->posture.facing = 0;
    Mat43 m[32];
    f32 hx = (f32)owner->posture.facing < 0.0F ? 180.0F : 0.0F;
    Vec3 p = owner->posture.pos;
    if (from) {
        u32 nb = brawl_art_pose_at(w, from, brawl_cart(from)->frame, m);
        if (nb > MISSILE_MUZZLE) p = v3(m[MISSILE_MUZZLE].m[3][0], m[MISSILE_MUZZLE].m[3][1], 0.0F);
    }
    a->posture.pos = a->posture.pos_prev = v3(p.x, p.y, 0.0F);
    x->accel[0] = hx;           // the heading (degrees, counter-clockwise from +x)
    x->speed[0] = 0.0F;
    x->founder = from ? (s32)entity_handle(w, from) : -1;
    x->ra_int[0] = pint(d, 0);  // 200 frames of steering, then 50 of coasting (RA-Basic 0 / 1)
    x->ra_int[1] = pint(d, 1) - 1;   // (fitted: the probe's missile turns to its fall one tick before the script's own count of the 50 coasting frames ends; brawl.snake.missile-coast)
    x->la_int[5] = pint(d, 2);  // its life
    x->la_int[6] = 0;
    x->la_float[3] = hx;
}

// ref: wnSnakeNikitaMissileStatusUniqProcessFly::execStatus (m122:272f0): the stick's angle steers the heading by at most pf[4] = 3
// degrees a frame (none within that of it; half within pf[5] = 15 of it); while it turns the speed falls by pf[11] = 0.06 a frame to
// pf[3] = 0.4, else it climbs by pf[1] = 0.055 to pf[2] = 1.6; then it moves along the heading. After its 200 steering frames
// (RA-Basic 0) it stops dead and falls.
static void missile_fly(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    Entity *o = owner_of(w, a);
    if (x->status == 1) {   // Fall (action 1, after RA-Basic 1's 50 coasting frames): straight down by the gravity energy (pf[13] 0.04 a frame, cap pf[14])
        x->speed[0] = 0.0F;
        x->gspeed -= pf(d, 13);
        if (x->gspeed < -pf(d, 14)) x->gspeed = -pf(d, 14);
        a->posture.pos.y += x->gspeed;
        return;
    }
    f32 heading = x->accel[0], prev = heading;
    f32 sx = o ? brawl_ext(o)->pad.stick[0] : 0.0F, sy = o ? brawl_ext(o)->pad.stick[1] : 0.0F;
    // (a missile whose fighter has left the operating status steers no more and flies on straight: the probe's, fired off the edge, goes
    // on at its heading when Snake dies four ticks later, the stick still held; tests/brawl/sp_snake_missile_right)
    if (o && brawl_ext(o)->status != 0x11F && brawl_ext(o)->status != 0x113) sx = sy = 0.0F;
    // (the first flight tick does not steer: the probe's missile, made with the stick already off the launch heading, moves its first
    // 0.055 straight along it and turns from the next; tests/brawl/sp_snake_missile_spin)
    if (x->la_int[6]++ == 0) sx = sy = 0.0F;
    if (sx != 0.0F || sy != 0.0F) {
        f32 ang = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(sy, sx)) * (180.0F / BRAWL_PI);
        if (ang < 0.0F) ang += 360.0F;
        f32 diff = ang - heading;
        if (diff != 0.0F) {
            if (diff < -180.0F) diff += 360.0F;
            else if (diff > 180.0F) diff -= 360.0F;
            f32 turn = 0.0F;
            if (sm_absf(diff) > pf(d, 4)) turn = diff < 0.0F ? -pf(d, 4) : pf(d, 4);
            if (sm_absf(diff) < pf(d, 5)) turn *= 0.5F;
            heading += turn;
            if (sm_absf(heading) >= 360.0F) heading += heading >= 0.0F ? -360.0F : 360.0F;
            x->accel[0] = heading;
        }
    }
    bool turning = heading != prev;
    f32 target = turning ? pf(d, 3) : pf(d, 2), sp = x->speed[0];
    if (x->ra_int[0] > 0) {
        if (sp < target) sp = sp + pf(d, 1) > target ? target : sp + pf(d, 1);
        else sp = sp - pf(d, 11) < target ? target : sp - pf(d, 11);
    } else {
        // after RA-Basic 0's 200 frames the steering goes on but the speed only ever falls: by 0.06 toward 0.4 on each tick it turns, and
        // on the first tick after the 200 (the probe's straight flight keeps 1.6 - 0.06 = 1.54 for its 48 coasting frames; its turning one
        // falls on to 0.4 and stays there when it stops turning: tests/brawl/sp_snake_missile_right, _dead; claim brawl.snake.missile-coast)
        bool first = !((x->la_bit >> 21) & 1);
        x->la_bit |= 1u << 21;
        if (turning || first) sp = sp - pf(d, 11) < pf(d, 3) ? pf(d, 3) : sp - pf(d, 11);
    }
    x->speed[0] = sp;
    f32 s, c;
    brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(heading), &s, &c);
    a->posture.pos.x += sp * c;
    a->posture.pos.y += sp * s;
}

// --- the Hand Grenade (claim brawl.snake.grenade) -----------------------------------------------------------------------------
// In the game a BaseItem (ItmSnakeGrenade, kind 89), made by Snake's Generate Article 13 as SpecialNStart begins and thrown by the
// throw's script (Set Ex-Anchored Article Action 13 2 -> ftSnakeTransactor::shootArticle: BaseItem::throwAttack). Its statuses and
// motions are the probe's: 2 Have (motion 1: in the hand), 5 Thrown (3), 4 resting (6), 7 the blast (4), 6 the end (5). The
// physics are read off the probe's per-tick positions (tests/brawl/sp_snake_grenade_*): gravity 0.05, air drag 0.0025 on x, a
// ground shape of radius 1.6, a bounce that keeps 0.65 of the fall and 0.7 of the run, a rest when the bounce falls under
// GR_REST_VY, friction 0.05 on the floor; the fuse 179 frames from its making; the blast 12% at 80 degrees (kbg 70, bkb 60, radius
// 20, the item's script: ItmCommonParam.pac's ItmSnakeGrenadeParam) for 9 frames, the end one more frame. Everything else about
// BaseItem (the item's status machine and param tables) is approximated: divergence brawl.snake.grenade-item.
enum { GR_HAVE = 2, GR_REST = 4, GR_THROWN = 5, GR_END = 6, GR_BOOM = 7 };
enum { GM_HAVE = 1, GM_THROWN = 3, GM_BOOM = 4, GM_END = 5, GM_REST = 6 };
#define GR_FUSE 179
#define GR_GRAVITY 0.05F
#define GR_TERMINAL 2.0F
#define GR_DRAG 0.0025F
#define GR_RADIUS 1.6F
#define GR_BOUNCE_Y 0.65F
#define GR_BOUNCE_X 0.7F
#define GR_REST_VY 0.57F
#define GR_FRICTION 0.05F
#define GR_BOOM_FRAMES 9


static void gr_enter(World *w, Entity *a, int st, int mot)
{
    BrawlArtExt *x = brawl_art(a);
    brawl_art_change_status(w, a, st);
    brawl_art_change_motion(w, a, mot);
    x->rate = st == GR_BOOM ? 0.0F : 1.0F;
}

// The item's effects (11 00 of the item motions, ItmCommonParam.pac, read off the probe's sidecar): ef_common[51] PtcCommonBoundSmoke at each floor
// bounce, ef_common[34] PtcCommonEraseSmoke when the blast's last frame ends it (node -1, scale 1)
static void gr_bound_smoke(World *w, Entity *a)
{
    brawl_art_effect(w, a, 51u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
}
static void gr_erase_smoke(World *w, Entity *a)
{
    brawl_art_effect(w, a, 34u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
}

// The owner's hand (the bone the article is linked to: 57, RHaveN; Kirby's copy his RHaveN, 40) as the pose has it now
static bool gr_hand(World *w, Entity *a, Vec3 *out, Vec3 *off)
{
    Entity *o = owner_of(w, a);
    Mat43 m[SM_MAX_BONES];
    if (!o) return false;
    u32 nb = brawl_skel_pose(w, o, m);
    u32 hb = brawl_char(w, o)->base.kind == 0x05 ? 40u : GR_HAND_BONE;
    if (nb <= hb) return false;
    *out = v3(m[hb].m[3][0], m[hb].m[3][1], m[hb].m[3][2]);
    // (BaseItem::throwAttack, and the blast in the hand, put the item a little off the bone: up 0.4932 and 1.1127 along z with
    // its own lr; the same in the probe's left- and right-facing throws and the cooked blast; fitted)
    if (off) *off = v3(0.0F, 0.4932F, 1.1127F * (f32)a->posture.facing);
    return true;
}

static void gr_boom(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    bool rest = x->status == GR_REST;
    bool flying = x->status == GR_THROWN;
    if (x->status == GR_HAVE) {   // blowing in the hand: where a throw would put it
        Vec3 hand, off;
        if (gr_hand(w, a, &hand, &off)) a->posture.pos = v3(hand.x + off.x, hand.y + off.y, hand.z + off.z);
    }
    gr_enter(w, a, GR_BOOM, GM_BOOM);
    // the blast's effect (the item motion's 11 00: ef_snake[15] PtcSnakeBombA on node 0, scale 1, with the blast's tick; tests/brawl/sp_snake_grenade_*)
    brawl_art_effect(w, a, (47u << 16) | 15u, 0, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, true);
    x->la_int[5] = rest;   // (it goes on as it was: resting, or flying on)
    x->ground = 0;
    // a blast in flight carries the throw's speed term as well: 12 + (1.0387 |v| - 0.5), the same law as the thrown hit (sp_snake_grenade_dash:
    // 12.944 at |v| 1.39; approximate, claim brawl.snake.grenade-air-blast)
    f32 add = flying ? 1.0387F * sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]) - 0.5F : 0.0F;
    brawl_art_hitbox(w, a, 0, 12.0F, 80, 70.0F, 60.0F, 0.0F, 20.0F, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND | SM_HBF_AIR, 1u << 22, 5);
    x->la_int[2] = 0;   // (the blast freezes it for its hit's hitlag frames: brawl_snake_resolve)
    x->atk_mul = (12.0F + add) / 12.0F;   // (the trace's hitbox says 12 all the same: the speed term is in the hit's power)
}

// ref: BaseItem::throwAttack (0x80998B1C) via ftSnakeTransactor::shootArticle (0x80AC5B74): the speed by the throw's motion
// (SpecialNThrowHi / AirHi: IC 4002, 4003; Lw: 4006, 4007; the rest 4004, 4005), x turned to the thrower's facing
static void gr_throw(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    s32 mot = brawl_ext(owner)->motion;
    f32 sx = brawl_ic_basic_f(w, owner, 4004), sy = brawl_ic_basic_f(w, owner, 4005);
    if (mot == 478 || mot == 484) sx = brawl_ic_basic_f(w, owner, 4002), sy = brawl_ic_basic_f(w, owner, 4003);
    else if (mot == 479 || mot == 485) sx = brawl_ic_basic_f(w, owner, 4006), sy = brawl_ic_basic_f(w, owner, 4007);
    f32 lr = (f32)owner->posture.facing;
    gr_enter(w, a, GR_THROWN, GM_THROWN);
    a->posture.facing = owner->posture.facing;
    Vec3 hand, off = v3(0.0F, 0.0F, 0.0F);
    if (gr_hand(w, a, &hand, &off)) a->posture.pos = v3(hand.x + off.x, hand.y + off.y, hand.z + off.z);
    x->la_int[3] = 1;   // (its attack sits at the hand as the pose has it on this first frame: placed with an offset back to it)
    a->posture.facing = owner->posture.facing;
    x->speed[0] = lr * sx;
    x->speed[1] = sy;
    x->la_int[1] = 0;
    // its spin (BaseItem::setupThrowAttack: ItmParam f[3..5] of kind 89, (2, 1, 22) degrees a frame; claim brawl.item.throw-spin): drawn only
    for (int i = 6; i < 12; i++) x->ra_float[i] = 0.0F;
    brawl_item_spin_throw(w, 89, x->speed[0], &x->ra_float[9]);
    // the thrown item's attack: damage 1.5 + 1.0387 x its launch speed (the probe's hits by the plain throw, |v| 1.628: 3.349 = 1.05 x
    // 3.190, and the far throw, 2.518: 4.324 = 1.05 x 4.118; two points: approximate), no knockback; the hitbox says 2 and the factor
    // is the rest
    x->atk_mul = (1.5F + 1.0387F * sm_sqrtf(sx * sx + sy * sy)) / 2.0F;
    brawl_art_hitbox(w, a, 0, 2.0F, 361, 0.0F, 0.0F, 0.0F, GR_RADIUS, v3(off.z * lr, -off.y, -off.x * lr),
                     SM_HBF_GROUND | SM_HBF_AIR | SM_HBF_FLINCHLESS, 0, 0);
}

static void gr_start(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->la_int[0] = GR_FUSE;
    a->posture.facing = -owner->posture.facing;
    a->situation = SM_AIR;
    Vec3 hand;
    a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
    (void)hand;
}


// --- Snake's cardboard box (the taunt's; claim brawl.snake.box) ---------------------------------------------------------------------
// A BaseItem the Appeal motion's scripts make with Generate Article 14 (the probe's kind 1083, item 83): the grenade's states (2 carried,
// 5 thrown with a hitbox, 4 at rest, 6 end). It rides his hand node 57 from the tick after it is made (the probe's position is the bone's
// world position to the digit: Snake's own model is under it, moved by the animation) until AppealEnd's frame 36 throws it (the fighter's
// "10 09 14"): from his hand with the speed (0.36 away from the way he faces, -0.36), the grenade's air step with the box's gravity
// 0.055 and the same drag, a floor bounce (x kept 0.9, y 0.594, fitted to one bounce) off a sphere of radius 5.49 (the floor is at 0.65: the probe rests it at 6.15),
// and it comes to rest when a bounce would be slower than 0.57 (the grenade's threshold; the probe's second bounce, 53 frames after the
// throw), then one tick of rest and one of end.
#define BX_GRAVITY 0.055F
#define BX_RADIUS 5.49F
#define BX_BOUNCE_X 0.9F
#define BX_BOUNCE_Y 0.594F
#define BX_SPEED 0.36F
enum { BM_HAVE = 1, BM_THROWN = 3, BM_END = 5 };

// ref: the Appeal motion's "10 09 14" (AppealEnd frame 36): thrown from the hand node
static void box_throw(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status != GR_HAVE) return;
    Vec3 hand;
    if (gr_hand(w, a, &hand, NULL)) a->posture.pos = hand;
    {   // (where the throw puts it: the hand node's space at (0, 5.106, 6.86), a fit to the probe's one throw, tick 435: a guess; brawl.snake.box-throw)
        Mat43 om[SM_MAX_BONES];
        if (brawl_skel_pose(w, owner, om) > GR_HAND_BONE) a->posture.pos = mat43_apply(&om[GR_HAND_BONE], v3(0.0F, 5.106F, 6.86F));
    }
    a->posture.pos_prev = a->posture.pos;
    x->detached = 1;
    gr_enter(w, a, GR_THROWN, BM_THROWN);
    f32 lr = (f32)owner->posture.facing;
    x->speed[0] = -lr * BX_SPEED;
    x->speed[1] = -BX_SPEED;
    x->la_int[1] = 0;
    // two spheres 3 either side of its middle along an axis that tumbles in the probe (-1.5, 0.79, -2.47 at the throw, +0.4, 2.6, -1.44 half way
    // through): held here at the flight's mean (-0.9, 1.6, -2.0) in the world, the model-space offset being (-wz / lr... ; divergence
    // brawl.snake.box-spin)
    f32 lr_ = lr != 0.0F ? lr : 1.0F;
    for (u32 i = 0; i < 2; i++) {
        f32 sg = i ? -1.0F : 1.0F, wx = sg * -0.9F, wy = sg * 1.6F, wz = sg * -2.0F;
        brawl_art_hitbox(w, a, i, 2.0F, 361, 100.0F, 50.0F, 0.0F, 6.0F, v3(-wz / lr_, wy, wx / lr_),
                         SM_HBF_GROUND | SM_HBF_AIR | SM_HBF_CLANK | SM_HBF_REFLECTABLE, 0, 0);
    }
}

static void box_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status == GR_END) {
        x->remove = 1;
        return;
    }
    if (x->status == GR_HAVE) {
        Vec3 hand;
        if (gr_hand(w, a, &hand, NULL)) a->posture.pos = hand;
        return;
    }
    if (x->status == GR_REST) {
        gr_enter(w, a, GR_END, BM_END);
        x->ground = 0;
        return;
    }
    // thrown: drag, gravity, the move (z stays)
    if (x->speed[0] > 0.0F) x->speed[0] = x->speed[0] > GR_DRAG ? x->speed[0] - GR_DRAG : 0.0F;
    else if (x->speed[0] < 0.0F) x->speed[0] = x->speed[0] < -GR_DRAG ? x->speed[0] + GR_DRAG : 0.0F;
    x->speed[1] -= BX_GRAVITY;
    if (x->speed[1] < -GR_TERMINAL) x->speed[1] = -GR_TERMINAL;
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
}

// Its floor contact (a sphere under it: the bounce keeps most of x)
static void box_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    if (x->status != GR_THROWN) return;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y - BX_RADIUS }, to = { a->posture.pos.x, a->posture.pos.y - BX_RADIUS }, at;
    s32 line;
    if (x->speed[1] < 0.0F && env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) {
        a->posture.pos.y = at.y + BX_RADIUS + 0.01F;
        x->speed[0] *= BX_BOUNCE_X;
        x->speed[1] = -x->speed[1] * BX_BOUNCE_Y;
        x->stage = 1;
        if (x->speed[1] >= GR_REST_VY) gr_bound_smoke(w, a);   // (the item's bounce effect, as the grenade's)
        if (x->speed[1] < GR_REST_VY) {   // too slow to bounce again (the grenade's threshold): it comes to rest, its hitboxes off
            x->speed[0] = x->speed[1] = 0.0F;
            brawl_art_change_status(w, a, GR_REST);   // (the motion goes on: the probe's frame 53)
            x->ground = 1;
            a->situation = SM_GROUND;
            hitbox_clear_all(&a->hit);
        }
    }
}

// The flight step: air drag on x, gravity (at most the terminal speed), then the move
static void gr_fly(Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->speed[0] > 0.0F) x->speed[0] = x->speed[0] > GR_DRAG ? x->speed[0] - GR_DRAG : 0.0F;
    else if (x->speed[0] < 0.0F) x->speed[0] = x->speed[0] < -GR_DRAG ? x->speed[0] + GR_DRAG : 0.0F;
    x->speed[1] -= GR_GRAVITY;
    if (x->speed[1] < -GR_TERMINAL) x->speed[1] = -GR_TERMINAL;
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->posture.pos.z = 0.0F;
}

// On the floor: friction slows its run
static void gr_slide(Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    f32 vx = x->speed[0];
    if (vx > 0.0F) vx = vx > GR_FRICTION ? vx - GR_FRICTION : 0.0F;
    else if (vx < 0.0F) vx = vx < -GR_FRICTION ? vx + GR_FRICTION : 0.0F;
    x->speed[0] = vx;
    a->posture.pos.x += vx;
}

// The energy step of a live grenade (the item's own kinetic energies), then its fuse
static void gr_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status == GR_END) {
        x->remove = 1;
        return;
    }
    if (x->connected && x->status == GR_THROWN) {
        // it hit a fighter: two frames of hitlag, then it drops back (the probe: x speed -0.12 of its own, y 1.388; one throw
        // measured: approximate)
        x->la_int[1] = 2;
        x->speed[0] = -x->speed[0] * 0.12F;
        x->speed[1] = 1.388F;
        x->connected = 0;
    }
    if (x->la_int[1] > 0) {   // its hitlag after a hit
        x->la_int[1]--;
        x->frame -= x->rate;
        a->sm.frame--;
        return;
    }
    if (x->status == GR_BOOM && x->la_int[2] > 0) {   // frozen by its blast's hit
        if (--x->la_int[2] > 0) return;
        gr_enter(w, a, GR_END, GM_END);   // (its end frame still steps the energies)
        gr_erase_smoke(w, a);
    }
    bool resting = x->status == GR_REST || ((x->status == GR_BOOM || x->status == GR_END) && x->la_int[5]);
    if (x->status == GR_HAVE) {
        Vec3 hand;
        if (gr_hand(w, a, &hand, NULL)) a->posture.pos = hand;
    } else if (resting) {
        gr_slide(a);
    } else {
        if (x->la_int[3]) {   // (the throw's own frame passed: its attack stands where the item does now)
            x->la_int[3] = 0;
            a->hit.hb[0].offset = v3(0.0F, 0.0F, 0.0F);
        }
        gr_fly(a);
        brawl_item_spin_step(&x->ra_float[6], &x->ra_float[9]);
    }
    const Stage *st = world_stage(w);
    if (st && (a->posture.pos.x < st->blast.left || a->posture.pos.x > st->blast.right || a->posture.pos.y < st->blast.bottom ||
               a->posture.pos.y > st->blast.top)) {   // out of play: its end (one frame), then gone
        gr_enter(w, a, GR_END, GM_END);
        return;
    }
    if (x->status == GR_BOOM) {   // a blast that hit nobody lasts its one frame
        gr_enter(w, a, GR_END, GM_END);
        gr_erase_smoke(w, a);
        return;
    }
    if (x->status == GR_END) return;
    if (--x->la_int[0] <= 0) gr_boom(w, a);
}

// Its map contact (a thrown grenade meets a floor: it bounces or comes to rest) and its hit on a fighter
static void gr_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    if (x->status != GR_THROWN) return;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y - GR_RADIUS }, to = { a->posture.pos.x, a->posture.pos.y - GR_RADIUS }, at;
    s32 line;
    if (x->speed[1] < 0.0F && env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) {
        a->posture.pos.y = at.y + GR_RADIUS + 0.01F;   // (the floor offset: claim brawl.env.floor-offset)
        f32 vy = -x->speed[1] * GR_BOUNCE_Y;
        x->speed[0] *= GR_BOUNCE_X;
        x->stage = 1;
        if (vy < GR_REST_VY) {
            x->speed[1] = 0.0F;
            gr_enter(w, a, GR_REST, GM_REST);
            for (int i = 6; i < 12; i++) x->ra_float[i] = 0.0F;   // (it lies still)
            x->ground = 1;
            a->situation = SM_GROUND;
            hitbox_clear_all(&a->hit);
        } else {
            x->speed[1] = vy;
            gr_bound_smoke(w, a);   // (a bounce, not the landing that comes to rest: the probe's second grenade lands silently)
        }
    }
}


// ref: wnSnakeTrenchMortarBullet::activate (0x80ABAD60): the shell starts at the mortar's muzzle, Int_Life (LA-Basic 5) 300 from
// the block's +0xC, the motion energy's x speed 0.2 (+0x34) x randaf (a draw in [-1, 1)), the gravity energy's y speed
// lerp(+0x10, +0x14, charge) (2.7 .. 5) with gravity 0.1 (+0x18) and terminal speed 2 (+0x1C), and a spin of randf x 90 degrees
// (the model only). The muzzle is 2.75 in front of Snake and 17.51 over his feet (fitted: the mortar's node, claim
// brawl.snake.shell).
static bool touches_fighter(World *w, Entity *a, f32 r, bool include_owner);

static void shell_start(World *w, Entity *owner, Entity *a, const Entity *from)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 lr = (f32)owner->posture.facing;
    a->posture.facing = owner->posture.facing;
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + lr * 2.75F, owner->posture.pos.y + 17.51F, 0.0F);
    f32 r = brawl_randf(w, owner, "shell_x");
    x->speed[0] = pf(d, 12) * (2.0F * r - 1.0F);
    x->speed[1] = 0.0F;
    // ref: ftStatusUniqProcessSmashAttack::exitStatus: the charge is RA-Float 0 of the owner's Attack_Hi4 (RA-Bit 3), the Hold's frame over its end
    const BrawlExt *ox = brawl_ext(owner);
    f32 charge = ((ox->ra_bit[0] >> 3) & 1u) ? ox->ra_float[0] : 0.0F;
    x->gspeed = (1.0F - charge) * pf(d, 3) + charge * pf(d, 4);
    x->accel[0] = 0.0F;
    x->accel[1] = -pf(d, 5);
    x->la_float[7] = pf(d, 6);
    x->la_float[6] = brawl_randf(w, owner, "shell_rot") * 90.0F;
    x->la_int[5] = pint(d, 0);
    x->la_int[7] = 0;
    x->founder = from ? (s32)entity_handle(w, from) : -1;
    // a fighter already in the shell's reach as it is made sets it off on that frame (the probe: the up smash out of a DACUS that slid past
    // Fox, misc_tech_dacus tick 281: the shell is in its explosion (status 1) on its first row and hits him on the next; claim brawl.snake.shell-spawn-touch)
    if (touches_fighter(w, a, 3.5F, false)) x->stage = 1, x->la_int[7] = 1;
}

void brawl_snake_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    switch (x->code) {
    case BRAWL_ARTC_MORTAR: case BRAWL_ARTC_RPG:
        // anchored to the owner's hand: the probe's position is 0 (the RPG-7 has no lr)
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        if (x->code == BRAWL_ARTC_RPG) a->posture.facing = 0;
        break;
    case BRAWL_ARTC_MINE:   // ref: m122:1fa10 (wnSnakeMine::activate): status 0, only the gravity energy on; no lr
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.facing = 0;
        break;
    case BRAWL_ARTC_SHELL:
        shell_start(w, owner, a, from);
        break;
    case BRAWL_ARTC_CYPHER:   // hung on his raised hand until let go (status 0), then a rising projectile (status 2)
        a->posture.facing = 0;
        {
            Vec3 hp;
            a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
            if (gr_hand(w, a, &hp, NULL)) a->posture.pos = a->posture.pos_prev = hp;
        }
        x->la_int[6] = (s32)(pf(brawl_art_def(w, a), 7) + pf(brawl_art_def(w, a), 8) / 1.5F);   // ref: m122:1cf08
        break;
    case BRAWL_ARTC_C4:   // ref: wnSnakeC4 (m122:17cb4...): made by Generate Article but not yet active: no status, no motion, no position
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        *status0 = -1;
        *motion0 = -1;
        break;
    case BRAWL_ARTC_C4SW:   // the detonator in his hand (a model only: the probe's motion reads 0x1000000)
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.facing = 0;
        *status0 = -1;
        *motion0 = 0x1000000;
        break;
    case BRAWL_ARTC_NIKITA:   // the launcher is held on his hand (bone 57): no position of its own
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        break;
    case BRAWL_ARTC_MISSILE:
        missile_start(w, owner, a, from);
        break;
    case BRAWL_ARTC_GRENADE:
        gr_start(w, owner, a);
        *status0 = GR_HAVE;
        *motion0 = GM_HAVE;
        break;
    case BRAWL_ARTC_BOX:
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        *status0 = GR_HAVE;
        *motion0 = GM_HAVE;
        break;
    default:
        break;
    }
}

// The map: the shell's ground shape is a circle of radius 3 (the probe: it lands with its centre at the floor + 3, claim
// brawl.snake.shell); a floor, ceiling or wall it meets is requirement 0x0C. The Inert Collision of its script (06 10, size 3.5)
// also meets a fighter's hurtbox (not its owner's): it explodes there too.
static bool circle_sweep(World *w, Entity *a, f32 r, bool *hit, bool *floor)
{
    *floor = false;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, to = { a->posture.pos.x, a->posture.pos.y }, at;
    s32 line;
    bool any = false;
    if (to.y < from.y && env_line_sweep(w, SM_LINE_FLOOR, (Vec2){ from.x, from.y - r }, (Vec2){ to.x, to.y - r }, &at, &line)) {
        a->posture.pos.y = at.y + r;
        any = true;
        *floor = true;
    }
    if (to.y > from.y && env_line_sweep(w, SM_LINE_CEIL, (Vec2){ from.x, from.y + r }, (Vec2){ to.x, to.y + r }, &at, &line)) {
        a->posture.pos.y = at.y - r;
        any = true;
    }
    if (to.x > from.x && env_line_sweep(w, SM_LINE_LWALL, (Vec2){ from.x + r, from.y }, (Vec2){ to.x + r, to.y }, &at, &line)) {
        a->posture.pos.x = at.x - r;
        any = true;
    }
    if (to.x < from.x && env_line_sweep(w, SM_LINE_RWALL, (Vec2){ from.x - r, from.y }, (Vec2){ to.x - r, to.y }, &at, &line)) {
        a->posture.pos.x = at.x + r;
        any = true;
    }
    *hit = any;
    return any;
}

static bool touches_fighter(World *w, Entity *a, f32 r, bool include_owner)
{
    Entity *owner = owner_of(w, a);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_BRAWL || (!include_owner && f == owner)) continue;
        const HitBody *body = &f->hit.body;
        if (body->state >= 2 || body->timed >= 2) continue;
        for (u32 j = 0; j < body->nhurt && j < SM_HURTBOXES; j++) {
            const Hurtbox *hu = &f->hit.hurt[j];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state == SM_HURT_INTANGIBLE) continue;
            if (hit_test_capsules(a->posture.pos, a->posture.pos, r, hu->wa, hu->wb, hu->radius)) return true;
        }
    }
    return false;
}

bool brawl_snake_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    switch (x->code) {
    case BRAWL_ARTC_SHELL:
        a->posture.pos_prev = a->posture.pos;
        if (x->status != 0) {   // exploding: no energy
            x->speed[0] = x->speed[1] = x->gspeed = 0.0F;
            return true;
        }
        x->gspeed += x->accel[1];
        if (x->gspeed < -x->la_float[7]) x->gspeed = -x->la_float[7];
        // ref: ...BulletStatusUniqProcessFly::execStatus (0x80ABB7D8): below speed pf[9] (1) its model turns over, the rate 10 at the start and
        // growing 10 a frame, to 180 degrees (la_float[5] the angle, [4] the rate; drawing only)
        if (x->status == 0) {
            const BrawlArticleDef *dd = brawl_art_def(w, a);
            f32 spd = sm_sqrtf(x->speed[0] * x->speed[0] + x->gspeed * x->gspeed);
            if (x->la_bit & (1u << 3)) {
                x->la_float[4] += pf(dd, 11);
                x->la_float[5] += x->la_float[4];
                if (x->la_float[5] > 180.0F) x->la_float[5] = 180.0F;
            } else if (spd < pf(dd, 9)) {
                x->la_bit |= 1u << 3;
                x->la_float[4] = pf(dd, 10);
            }
        }
        a->posture.pos.x += x->speed[0];
        a->posture.pos.y += x->gspeed;
        return true;
    case BRAWL_ARTC_GRENADE:
        gr_move(w, a);
        return true;
    case BRAWL_ARTC_BOX:
        box_move(w, a);
        return true;
    case BRAWL_ARTC_MISSILE:
        a->posture.pos_prev = a->posture.pos;
        if (x->status == 0 || x->status == 1) missile_fly(w, a);
        return true;
    case BRAWL_ARTC_CYPHER:
        cypher_move(w, a);
        return true;
    case BRAWL_ARTC_C4:
    case BRAWL_ARTC_C4SW:
        c4_move(w, a);
        return true;
    default:
        return false;
    }
}

// ref: wnSnakeMine (action 1, subaction 1): 70 frames after it is down its Inert Collision (size 4, 3.5 up) is armed; any fighter's part in
// it, as the pose of this update has it (so the placing phase asks, brawl_art_detect_items), sets it off: status 3, whose script's
// three 14% boxes are up the same frame (the first frame a box is up it hits nobody: brawl_art_collide's rule)
void brawl_snake_search(World *w, Entity *a, Entity *vic)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status != 1 || x->frame < 70.0F || x->remove) return;
    const HitBody *body = &vic->hit.body;
    if (vic->kind != SM_KIND_FIGHTER || body->state >= 2 || body->timed >= 2) return;
    Vec3 c = v3(a->posture.pos.x, a->posture.pos.y + 3.5F, a->posture.pos.z);
    for (u32 j = 0; j < body->nhurt && j < SM_HURTBOXES; j++) {
        const Hurtbox *hu = &vic->hit.hurt[j];
        if (hu->state == SM_HURT_NONE) break;
        if (hu->state == SM_HURT_INTANGIBLE || !hit_test_capsules(c, c, 4.0F, hu->wa, hu->wb, hu->radius)) continue;
        brawl_art_change_status(w, a, 3);
        if (a->scripts[0].script) script_step(w, a, &a->scripts[0], x->rate, x->frame);
        brawl_art_place_hitboxes(w, a);
        return;
    }
}

void brawl_snake_late(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Vec3 hand;
    if (x->code == BRAWL_ARTC_CYPHER && x->status <= 1 && gr_hand(w, a, &hand, NULL)) a->posture.pos = hand;
}

void brawl_snake_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    switch (x->code) {
    case BRAWL_ARTC_SHELL: {
        if (x->status != 0) return;
        bool hit, fl;
        circle_sweep(w, a, 3.0F, &hit, &fl);
        // (an explosion the map set off has its hitbox live on the tick it is up: the charged usmash's shell landing by Fox, tick 442;
        // one a fighter's touch set off meets him from the next tick, like the missile's: claim brawl.snake.hitbox-first-frame)
        x->la_int[7] = 0;
        if (hit) x->stage = 1;
        else if (touches_fighter(w, a, 3.5F, false)) x->stage = 1, x->la_int[7] = 1;
        break;
    }
    case BRAWL_ARTC_GRENADE:
        gr_stage(w, a);
        break;
    case BRAWL_ARTC_BOX:
        box_stage(w, a);
        break;
    case BRAWL_ARTC_C4:
        if (x->status == 3) {
            c4_attach(w, a);
            return;
        }
        {   // thrown or dropped (status 0): a point on the map; the action's term (reqC) sticks it
        if (x->status != 0) return;
        x->ground = 0;
        bool hit, fl;
        circle_sweep(w, a, 0.0F, &hit, &fl);
        if (fl) x->ground = 1;
        if (hit) x->stage = 1;
        }
        break;
    case BRAWL_ARTC_MISSILE: {   // a circle of radius 2 on the map, the Inert Collision's 2.5 on the fighters
        x->ground = 0;
        if (x->status != 0 && x->status != 1) return;
        bool hit, fl;
        circle_sweep(w, a, 2.0F, &hit, &fl);
        if (fl) x->ground = 1;
        // (the fighter operating it is not in its way: the probe's missile, steered round a full circle, flies through Snake's chest in
        // SpecialSOperation and goes on; his own blast on him is in the other states, brawl.snake.missile-owner)
        const Entity *mo = owner_of(w, a);
        bool operating = mo && (brawl_cext(mo)->status == 0x11F || brawl_cext(mo)->status == 0x113);
        if (hit || touches_fighter(w, a, 2.5F, !operating)) x->stage = 1;
        break;
    }
    default:
        break;
    }
}

bool brawl_snake_event(World *w, Entity *a, u32 ev, const u32 *pr, u32 np)
{
    BrawlArtExt *x = brawl_art(a);
    u32 module = ev >> 24, code = (ev >> 16) & 0xFF;
    (void)pr, (void)np;
    if (module == 0x10 && code == 0x00 && x->code == BRAWL_ARTC_NIKITA) {   // the launcher's motion 1: Generate Article 0, the missile
        Entity *o = owner_of(w, a);
        if (o) brawl_art_make(w, o, IDX_MISSILE, a);
        return true;
    }
    if (module == 0x10 && code == 0x00 && x->code == BRAWL_ARTC_MORTAR) {   // its script's Generate Article 0: the shell
        Entity *o = owner_of(w, a);
        if (o) brawl_art_make(w, o, IDX_SHELL, a);
        return true;
    }
    return false;
}

bool brawl_snake_requirement(World *w, Entity *a, u32 req, const u32 *pr, u32 np, bool *v)
{
    (void)w, (void)a, (void)req, (void)pr, (void)np, (void)v;
    return false;
}

void brawl_snake_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    (void)w;
    if (x->code == BRAWL_ARTC_SHELL && status != 0) x->speed[0] = x->speed[1] = x->gspeed = 0.0F;   // the explosion: no energy
    if (x->code == BRAWL_ARTC_MINE && status == 3) x->ground = 0;   // (the blast is off the ground in the probe's flags)
    if (x->code == BRAWL_ARTC_C4) {
        // ref: wnSnakeC4's statuses (m122:17ed8): 5 stuck (motion 4), 6 the blast (motion 5, no energy); 1 and 2 are the hand's
        if (status == 1 || status == 2 || status == 3) c4_hold(w, a);
        if (status == 5 || status == 6) x->rot_x = 90.0F * (f32)a->posture.facing;   // (lying on the map: its model's z is up; the probe's blast box is 6 under it)
        if (status == 5) brawl_art_change_motion(w, a, 4);
        if (status == 6) {
            brawl_art_change_motion(w, a, 5);
            x->speed[0] = x->speed[1] = x->gspeed = 0.0F;
            x->la_int[1] = 0;
        }
    }
    if (x->code == BRAWL_ARTC_MISSILE && status == 2) {
        // ref: wnSnakeNikitaMissile::notifyEventChangeStatus (m122:268d0): the blast is the full one (RA-Bit 0) when it has flown
        // more than pf's int 5 (36) of its 200 frames
        const BrawlArticleDef *d = brawl_art_def(w, a);
        // (one that has run out of fuel and dropped (status 1) lands as the weak 7% one: tests/brawl/sp_snake_missile_right; its blast on a
        // wall or fighter while coasting (status 0) is taken as armed: a guess)
        bool armed = pint(d, 0) - x->ra_int[0] > pint(d, 5) && x->prev_status != 1;
        if (armed) x->ra_bit |= 1u;
        else x->ra_bit &= ~1u;
        x->speed[0] = 0.0F;
    }
}

Entity *brawl_snake_pick(World *w, Entity *owner, u32 index)
{
    Entity *best = NULL;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (!brawl_is_article(a) || article_owner(w, a) != owner) continue;
        const BrawlArtExt *x = brawl_art(a);
        // (the mine too: the down smash's eject is for the mine in his hand, not one he planted before, which is older and still his article 0 —
        // the new one stayed at the origin in his hand for good, the fuzzer's obj_long_lived article kind 22, 2026-11-20)
        if ((x->code != BRAWL_ARTC_C4 && x->code != BRAWL_ARTC_MINE) || x->index != index || x->remove || x->detached) continue;
        if (!best || a->art.id > best->art.id) best = a;
    }
    return best;
}

// "10 09 index": the box is thrown (Snake's AppealEnd)
void brawl_snake_event_box(World *w, Entity *owner, u32 index)
{
    Entity *a = brawl_owner_article(w, owner, index);
    if (a && brawl_art(a)->code == BRAWL_ARTC_BOX) box_throw(w, owner, a);
}

void brawl_snake_eject(World *w, Entity *owner, u32 index, s32 arg)
{
    Entity *a = brawl_snake_pick(w, owner, index);
    if (!a) a = brawl_owner_article(w, owner, index);
    (void)arg;
    if (!a || !brawl_snake_code(brawl_art(a)->code)) return;
    BrawlArtExt *x = brawl_art(a);
    x->detached = 1;
    switch (x->code) {
    case BRAWL_ARTC_CYPHER:
        cypher_eject(w, owner, a);
        break;
    case BRAWL_ARTC_GRENADE:   // Set Ex-Anchored Article Action 13 2: thrown
        if (arg == 2 && x->status == GR_HAVE) gr_throw(w, owner, a);
        break;
    case BRAWL_ARTC_BOX:   // AppealWait's (0x133) exit script: "if article 14 exists and is held, RA-Bit 16, Article Event 02 14": a taunt cut short lets the
        // box go as AppealEnd's throw does (it rode his hand for the match before: fuzzer obj_long_lived kind 1083; claim brawl.snake.box-cut)
        if (x->status == GR_HAVE) box_throw(w, owner, a);
        break;
    case BRAWL_ARTC_C4: {   // thrown or dropped from the hand: status 0, falling from -pf[0] by gravity pf[1]
        const BrawlArticleDef *d = brawl_art_def(w, a);
        if (x->status == 4) break;   // (stuck on a fighter: the slap's event lets nothing go)
        bool pre = x->status < 1;
        if (pre) a->posture.pos = v3(x->c4h[1][0], x->c4h[1][1], x->c4h[1][2]);   // (made by the air special: never in the hand, it appears on the bone, z and all)
        a->posture.pos_prev = a->posture.pos;
        x->gspeed = pf(d, 0);
        x->la_int[5] = pint(d, 0);   // ref: m122:17cb4: LA-Basic 5 counts down to the self-blast (status 6)
        a->situation = SM_AIR;
        if (pre) brawl_art_change_status(w, a, 0);
        else x->req_status = 0;   // (let go of the hand: the status follows on the article's next update)
        break;
    }
    case BRAWL_ARTC_MINE:   // planted where Snake stands: on the floor, armed (status 1)
        a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y, 0.0F);
        a->situation = SM_GROUND;
        x->ground = 1;
        // a charged down smash's mine hits with the smash's power (claim brawl.smash.charge), kept from the moment it is planted
        x->atk_mul = brawl_cext(owner)->atk_mul_status > 0.0F ? brawl_cext(owner)->atk_mul_status : 1.0F;
        brawl_art_change_status(w, a, 1);
        break;
    default:
        break;
    }
}

bool brawl_snake_hits_owner(const BrawlArtExt *x)
{
    if (x->code == BRAWL_ARTC_GRENADE) return x->status == GR_BOOM;   // (its thrown hit can't hurt the thrower)
    // (the mortar's shell, landing at his feet, does not: the probe's usmash)
    return x->code == BRAWL_ARTC_MINE || x->code == BRAWL_ARTC_C4 || x->code == BRAWL_ARTC_MISSILE;
}

// Requirement 0x1C (Article Available): two grenades at a time; the rest are made one at a time per index
bool brawl_snake_available(const World *w, const Entity *e, u8 code)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *a = &w->entities[i];
        if (brawl_is_article(a) && brawl_cart(a)->code == code && article_owner((World *)w, a) == e && brawl_cart(a)->status != GR_END &&
            !brawl_cart(a)->remove)
            n++;
    }
    return code == BRAWL_ARTC_GRENADE ? n < 2 : true;
}

// Requirement 0x18 (index[, value]): the grenade (13, 2): it is in the hand; C4 and the others by their own states (later)
bool brawl_snake_req18(const BrawlArtExt *x, s32 value)
{
    if (x->code == BRAWL_ARTC_GRENADE || x->code == BRAWL_ARTC_BOX) return x->status == GR_HAVE;   // (the box: AppealWait's exit asks it, brawl.snake.box-cut)
    (void)value;
    return true;
}

// Resolve (after the blast met a fighter): the item freezes for the hit's hitlag frames, and the blast lasts as long (the probe: nine
// frames for the 12% blast, ten for 13.2%: the fighter's hitlag)
void brawl_snake_resolve(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_MISSILE && x->connected) x->la_bit |= 1u << 20;   // (its blast met a fighter)
    if (x->code == BRAWL_ARTC_MINE && x->status == 3 && x->connected) x->hit = 1;   // (the blast that hits is spent: the probe's mine is gone the tick it hits)
    if (x->code == BRAWL_ARTC_C4 && x->status == 6 && x->connected && x->la_int[2] <= 0) {   // (the blast that hits holds still for the hit's hitlag frames)
        for (u32 i = 0; i < w->hitlog.n; i++) {
            const HitEvent *ev = &w->hitlog.ev[i];
            if (ev->kind != SM_HEV_HIT || ev->game[BRAWL_EV_ITEM] != (s32)a->art.id + 1) continue;
            s32 victim = ev->victim;
            if (victim < 0 || victim >= w->nentities) continue;
            if (&w->entities[victim] == owner_of(w, a)) continue;   // (his own blast on him holds nothing: the probe's C4 goes on to its fourth frame)
            s32 hl = brawl_hitlag(w, &w->entities[victim], ev->damage, 1.0F) - 1;   // (the hit's own frame is not frozen)
            if (hl > x->la_int[2]) x->la_int[2] = hl;
        }
        x->connected = 0;
        return;
    }
    if (x->code != BRAWL_ARTC_GRENADE || x->status != GR_BOOM || !x->connected || x->la_int[2] > 0) return;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != SM_HEV_HIT || ev->game[BRAWL_EV_ITEM] != (s32)a->art.id + 1) continue;
        s32 victim = ev->victim;
        if (victim < 0 || victim >= w->nentities) continue;
        s32 hl = brawl_hitlag(w, &w->entities[victim], ev->damage, 1.0F);
        if (hl > x->la_int[2]) x->la_int[2] = hl;
    }
    x->connected = 0;
}

// ref: wnSnakeNikitaMissile's end (m122:27008) through the launcher (m122:22c84) to the fighter's notifyEventLink (m122:d7c8): a missile
// that is gone tells Snake, if he is in SpecialSOperation (0x11F) or its start (0x113): RA-Bit 16 when it hit a fighter (his SpecialSHit,
// 0x120) or RA-Bit 17 when it didn't (SpecialSAway, 0x121); its sticky LA-Bit 20 here is that hit
void brawl_snake_removed(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_MISSILE) return;
    Entity *o = owner_of(w, a);
    if (!o) return;
    BrawlExt *fx = brawl_ext(o);
    if (fx->status != 0x11F && fx->status != 0x113) return;
    int bit = (x->la_bit >> 20) & 1 ? 16 : 17;
    fx->ra_bit[bit / 32] |= 1u << (bit % 32);
}
