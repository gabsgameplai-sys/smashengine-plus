// brawl_art_rob.c — R.O.B.'s weapons on the framework of brawl_article.c: the Robo Beam (wnRobotBeam, weapon kind 46, article 1; ft_robot.rel, module 120;
// wnRobotBeam::activate 0x80AAF674, ::notifyEventAnimCmd 0x80AAF954, ::notifyEventCollisionAttackCheck 0x80AAFD58, ftRobotTransactor::activeArticle 0x80AADB50),
// read with tools/brawl_lift.py and checked against the Dolphin probe (tests/brawl/sp_rob_beam*). Constants: the article struct's block (brawl_article.c
// art_param_layout 46) and R.O.B.'s own (kRobotParams). Claims brawl.rob.beam, brawl.rob.params.
#include "brawl_article_int.h"

#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_sound.h"
#include "brawl_status.h"

bool brawl_rob_code(u8 code) { return code == BRAWL_ARTC_RBEAM || code == BRAWL_ARTC_RGYROH || code == BRAWL_ARTC_RGYROT || code == BRAWL_ARTC_RGYRO; }

static f32 pf(const BrawlArticleDef *d, u32 k) { return d && k < d->npf ? d->pf[k] : 0.0F; }
static s32 pint(const BrawlArticleDef *d, u32 k) { return d && k < d->npi ? d->pi[k] : 0; }

static void gyro_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0);
static bool gyro_move(World *w, Entity *a);
static void gyro_stage(World *w, Entity *a);

// ref: ftRobotTransactor::activeArticle (0x80AADB50) + wnRobotBeam::activate (0x80AAF674): made on the head node (IC 24000, 77: Head1N) at its own offset
// (0, IC 4008, IC 4007) on the ground, (0, IC 4010, IC 4009) in the air, flying along the facing at the aim angle (RA-Float 4, positive down) at the
// constants' speed, or the field after it when LA-Float 19 (the charge) has reached IC 4006: the Super Robo Beam (LA-Bit 3 of the article).
void brawl_rob_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    BrawlExt *xo = brawl_ext(owner);
    if (x->code == BRAWL_ARTC_RGYROH || x->code == BRAWL_ARTC_RGYROT) {
        // the Gyro's two models (SpecialLwStart's Generate Article 0 and 2): held on the fighter's nodes by the model, no body of their own (the probe: position 0; the
        // first one keeps the fighter's lr, the second has none)
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.facing = x->code == BRAWL_ARTC_RGYROH ? owner->posture.facing : 0;
        x->visible = 1;
        *motion0 = -1;
        *status0 = 0;
        return;
    }
    if (x->code == BRAWL_ARTC_RGYRO) {
        gyro_start(w, owner, a, motion0, status0);
        return;
    }
    bool super = xo->la_float[19] >= brawl_ic_basic_f(w, owner, 4006);
    bool air = owner->situation == SM_AIR;
    s32 node = brawl_ic_basic_i(w, owner, 24000);
    if (node >= 400 && brawl_char(w, owner)->base.kind == 0x05) node -= 400;   // (Kirby's copy: his constant names his node, 400 + the index)
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    Vec3 off = v3(0.0F, brawl_ic_basic_f(w, owner, air ? 4010 : 4008), brawl_ic_basic_f(w, owner, air ? 4009 : 4007));
    Vec3 p = owner->posture.pos;
    if (node >= 0 && (u32)node < nb) p = mat43_apply(&m[node], off);
    a->posture.pos = a->posture.pos_prev = v3(p.x, p.y, 0.0F);
    a->posture.facing = owner->posture.facing;
    f32 heading = -xo->ra_float[4];
    if (heading < 0.0F) heading += 360.0F;
    f32 s, c;
    brawl_sincos_rad(0.017453292F * heading, &s, &c);
    f32 sp = super ? pf(d, 3) : pf(d, 2);
    x->speed[0] = (f32)owner->posture.facing * (sp * c);
    x->speed[1] = sp * s;
    x->accel[0] = x->accel[1] = 0.0F;
    x->la_bit = (u32)(super ? 1u << 3 : 0u);
    x->la_int[3] = x->la_int[4] = pint(d, super ? 2 : 0);   // (Int_Init_Life, 15 frames, the Super Beam's 60: its loop counts it down; a reflect restarts it at Init x the life multiplier)
    x->la_int[7] = 0;            // the steps it has taken
    *motion0 = -1;               // (its action's entry script picks the motion by LA-Bit 3)
    *status0 = 0;
}

// The beam's step: its energy's speed. (The probe's beam is 1% short of it, 0.99 of the speed, while it is inside a box round the stage (x from about -115
// to somewhere past 50, y under about 30 on Final Destination; a beam leaving to the right at x 97 never is): the cause is not known, divergence
// brawl.rob.beam-step.)
bool brawl_rob_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_RGYROH || x->code == BRAWL_ARTC_RGYROT) return true;   // (no body)
    if (x->code == BRAWL_ARTC_RGYRO) return gyro_move(w, a);
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// ref: the beam's ground shape (Ground.setTestCollStopStatus; a ball of 1.0 round it, fitted: it stops 1.0 off the floor): the first line of any kind its
// step reaches stops it there (the rest of the step is lost: the probe), the touch normal kept for the 0C 06 its script raises (requirement 0x0C)
void brawl_rob_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_RGYROH || x->code == BRAWL_ARTC_RGYROT) return;
    if (x->code == BRAWL_ARTC_RGYRO) {
        gyro_stage(w, a);
        return;
    }
    const f32 r = 1.0F;
    x->stage = 0;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y };
    f32 vx = a->posture.pos.x - from.x, vy = a->posture.pos.y - from.y;
    f32 best = 2.0F;
    Vec2 bat = { 0, 0 };
    s32 bline = -1, bkind = -1;
    for (s32 k = 0; k < SM_LINE_KIND_COUNT; k++) {
        static const Vec2 kOut[SM_LINE_KIND_COUNT] = { { 0.0F, 1.0F }, { 0.0F, -1.0F }, { 1.0F, 0.0F }, { -1.0F, 0.0F } };
        if (vx * kOut[k].x + vy * kOut[k].y >= 0.0F) continue;   // (only a line it moves into)
        Vec2 to = { a->posture.pos.x - r * kOut[k].x, a->posture.pos.y - r * kOut[k].y }, at;
        s32 line;
        if (!env_line_sweep(w, (u8)k, from, to, &at, &line)) continue;
        f32 len = sm_absf(vx) + sm_absf(vy);
        f32 t = len > 0.0F ? (sm_absf(at.x - from.x) + sm_absf(at.y - from.y)) / len : 0.0F;
        if (t >= best) continue;
        best = t, bat = at, bline = line, bkind = k;
    }
    x->ground = 0;
    if (bline < 0) return;
    x->ground = 1;
    static const Vec2 kOut2[SM_LINE_KIND_COUNT] = { { 0.0F, 1.0F }, { 0.0F, -1.0F }, { 1.0F, 0.0F }, { -1.0F, 0.0F } };
    a->posture.pos.x = bat.x + r * kOut2[bkind].x;
    a->posture.pos.y = bat.y + r * kOut2[bkind].y;
    Vec2 n = kOut2[bkind];
    f32 dist;
    env_line_project(w, bline, (Vec2){ a->posture.pos.x, a->posture.pos.y }, &dist, &n);
    x->touch_n[0] = n.x, x->touch_n[1] = n.y;
    x->stage = 1;
}

// ref: wnRobotBeam::notifyEventAnimCmd (0x80AAF954), event 6 (the surface it touched): a head-on touch (the speed past 45 degrees of the normal's
// opposite: the angle between the speed and the normal beyond 90 + IC-data 45) ends it, so does a bounce with the life under the data's second int; else
// it is mirrored about the surface (v - 2 n (n.v)) and turned round if its x speed changed sides
void brawl_rob_bounce(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 vx = x->speed[0], vy = x->speed[1], nx = x->touch_n[0], ny = x->touch_n[1];
    f32 len = sm_sqrtf(vx * vx + vy * vy);
    f32 dot = vx * nx + vy * ny;
    f32 ang = 0.0F;   // Vec2f::angle: the angle between the two (radians)
    if (len > 0.0F) {
        f32 cs = dot / len;   // (the normal is a unit vector)
        if (cs > 1.0F) cs = 1.0F;
        if (cs < -1.0F) cs = -1.0F;
        ang = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(sm_sqrtf(1.0F - cs * cs), cs));
    }
    if (ang - 1.5707964F > 0.017453292F * pf(d, 0)) {
        x->remove = 1;
        return;
    }
    if (x->la_int[4] - pint(d, 1) <= 0) {
        brawl_art_change_status(w, a, 1);
        return;
    }
    f32 e1 = nx * vx + ny * vy;
    f32 e2 = ny * 2.0F * e1, e3 = nx * 2.0F * e1;
    x->speed[0] = vx - e3;
    x->speed[1] = vy - e2;
    if (x->speed[0] * (f32)a->posture.facing < 0.0F) a->posture.facing = -a->posture.facing;
}

// --- the Gyro (an item: itRobotGyroCustomizer, itemKind 87; the probe's weapon kind 1087) ------------------------------------------------------------------
// Its states in the probe: 5 the throw (the flight: a hitbox of 4% on its node, 1.5 above it), 4 the spin on the floor (5%, size 5, up to 192 frames), 12 the
// spin's end (2%, size 3.8, 120 of its 220 frames), 6 its last frame. The constants are fitted to the probe's flights (tests/brawl/sp_rob_gyro_*; claim
// brawl.rob.gyro): gravity 0.051 a frame, the x speed brakes by 0.0025 a frame in the air, a bounce halves both speeds (and turns the vertical one), under 0.1
// of vertical speed it stops bouncing, a spin on the floor brakes by 0.03; a hit sends it back by -0.12 x its x speed and 0.12 x its y speed + 1.25.

enum { GY_HELD = 2, GY_FLY = 5, GY_ROLL = 4, GY_SPIN = 12, GY_END = 6 };
static const f32 kGyGrav = 0.051F, kGyDrag = 0.0025F, kGyFloorDrag = 0.03F, kGyBounce = 0.2F, kGySpent = 0.3F;

// la_float[0] the charge (LA-Float 0 of the item: itRobotGyroCustomizer::onAction), la_int[1] the frames in the state, la_int[2] the frames the state's
// spin lasts, la_int[3] it has hit someone (it lands into its end), la_float[1] the step of this frame (its power)

static void gyro_boxes(World *w, Entity *a, s32 st)
{
    for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
    const u32 fl = SM_HBF_GROUND | SM_HBF_AIR | SM_HBF_CLANK | SM_HBF_DIRECT;
    // (the probe's hit flags: clank, shieldable, reflectable and, from the floor, direct)
    if (st == GY_FLY) brawl_art_hitbox(w, a, 0, 4.0F, 361, 50.0F, 55.0F, 0.0F, 3.0F, v3(0.0F, 1.5F, 0.0F), fl & ~(u32)SM_HBF_DIRECT, 0, 2);
    else if (st == GY_ROLL) brawl_art_hitbox(w, a, 0, 5.0F, 60, 50.0F, 8.0F, 0.0F, 5.0F, v3(0.0F, 0.0F, 0.0F), fl, 0, 2);
    else if (st == GY_SPIN) brawl_art_hitbox(w, a, 0, 2.0F, 60, 50.0F, 3.0F, 0.0F, 3.8F, v3(0.0F, 0.0F, 0.0F), fl, 0, 2);
    if (st == GY_ROLL || st == GY_SPIN) a->hit.hb[0].bone = 5;   // (the model's node 5, on the spin's wobble)
}

static void gyro_enter(World *w, Entity *a, s32 st)
{
    BrawlArtExt *x = brawl_art(a);
    x->status = st;
    x->motion = st == GY_FLY ? 3 : st == GY_ROLL ? 6 : st == GY_SPIN ? 7 : st == GY_HELD ? 1 : 5;
    x->frame = 0.0F;
    x->la_int[1] = 0;
    x->ground = st == GY_ROLL || st == GY_SPIN;
    x->atk_mul = 1.0F;
    gyro_boxes(w, a, st);
    // the item motions' own smoke (11 00 node -1, as Link's bomb and Peach's turnip): ef_common[34] EraseSmoke where the end motion begins (probe
    // sp_rob_gyro*: the tick its state becomes 6); claim brawl.rob.gyro-fx
    if (st == GY_END) brawl_art_effect(w, a, 34u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
}

static void gyro_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    a->posture.facing = owner->posture.facing;
    a->situation = SM_AIR;
    x->visible = 1;
    x->la_int[3] = 0;
    *motion0 = -1;
    *status0 = -1;
}

// the item's place after its hitbox: the box rides the item (node 5 of its model: 2.9 over the floor spot)
static bool gyro_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->la_int[9] = 0;
    if (x->status == GY_FLY) {
        // (the Gyro item, itKind 87 of ItmParam: gravity f[7], x friction f[34], fall limit f[8]; the k constants are the fits they replaced)
        const f32 drag = brawl_itm_f(w, 87, BIF_FRICTION, kGyDrag), grav = brawl_itm_f(w, 87, BIF_GRAVITY, kGyGrav), term = brawl_itm_f(w, 87, BIF_FALL, 1.8F);
        f32 vx = x->speed[0];
        if (vx > drag) vx -= drag;
        else if (vx < -drag) vx += drag;
        else vx = 0.0F;
        x->speed[0] = vx;
        x->speed[1] -= grav;
        if (x->speed[1] < -term) x->speed[1] = -term;   // (its terminal speed: the probe's long fall off the stage, gyro_th_b: a constant 1.8 a tick from tick 761)
        a->posture.pos.x += x->speed[0];
        a->posture.pos.y += x->speed[1];
        a->posture.pos.z = 0.0F;
        x->la_float[1] = sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]);
        // ref: the thrown item's power (fitted, claim brawl.rob.gyro-power): 0.9 + 0.02 per frame of charge + half the step it makes
        x->atk_mul = 0.5F * x->la_float[1] + 0.9F + 0.02F * x->la_float[0];
    } else if (x->status == GY_ROLL) {
        f32 vx = x->speed[0];
        if (vx > kGyFloorDrag) vx -= kGyFloorDrag;
        else if (vx < -kGyFloorDrag) vx += kGyFloorDrag;
        else vx = 0.0F;
        x->speed[0] = vx;
        a->posture.pos.x += vx;
        if (++x->la_int[1] >= x->la_int[2]) gyro_enter(w, a, GY_SPIN);
    } else if (x->status == GY_SPIN) {
        x->la_int[1]++;
        if (x->la_int[1] >= 120) for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
        if (x->la_int[1] >= 220) gyro_enter(w, a, GY_END);
    } else if (x->status == GY_END) {
        brawl_sound_play(w, a, BSND_ITEM_VANISH);   // (snd_se_item_Item_vanish the tick after the end motion began: sndModPlay 8111 of the item)
        brawl_art_remove(w, a);
    }
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// ref: the floor under the item (the item's floor test): the first floor its step crosses puts it on it. The speeds are then halved and the vertical one turned;
// when what is left (half the speed it met the floor with) is under kGyBounce it stays: into the spin's end at once when it came down faster than kGySpent (0.3:
// the probe's hit Gyros land at 0.3008 and over, the others at 0.2987 and under), else into the spin on the floor, which lasts floor(602.27 x the x step of the landing frame - 30.8) frames while it still rolls (that step from 0.19) and
// floor(1.67 x the charge - 18 + 0.4) otherwise (all fitted to the probe: claim brawl.rob.gyro-land)
static void gyro_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    if (x->status != GY_FLY) return;
    const Stage *st = world_stage(w);
    if (st && (a->posture.pos.x < st->blast.left || a->posture.pos.x > st->blast.right || a->posture.pos.y < st->blast.bottom)) {   // (not the top: an item flies on above it, the probe's up throw at y 600+)
        gyro_enter(w, a, GY_END);   // (out of the blast zone it ends like any end: state 6 with its smoke, gone the tick after: probe gyro_th_b tick 785)
        return;
    }
    if (x->speed[1] > 0.0F) return;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, to = { a->posture.pos.x, a->posture.pos.y }, at;
    s32 line;
    if (!env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) return;
    a->posture.pos.y = at.y + 0.01F;   // (the floor and the 0.01 the fighters keep over it)
    x->stage = 1;
    x->la_int[9] = 1;   // (the speeds it met the floor with: a hit this tick sends it off them, brawl_rob_gyro_resolve)
    x->la_float[2] = x->speed[0];
    x->la_float[3] = x->speed[1];
    f32 vy = x->speed[1];
    f32 step = sm_absf(x->speed[0]);
    x->speed[0] *= 0.5F;
    f32 left = 0.5F * sm_sqrtf(step * step + vy * vy);
    // every floor contact makes the item landing sound (8114, sndModPlay by itKineticModuleImpl::updateGroundFlag; its volume rides the speed, unmodelled) and a
    // bounce that keeps it in the air a BoundSmoke as well (ef_common[51]; probe sp_rob_gyro_*, claim brawl.rob.gyro-fx)
    brawl_sound_play(w, a, BSND_ITEM_LANDING);
    if (left >= kGyBounce) {
        brawl_art_effect(w, a, 51u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
        x->speed[1] = -0.5F * vy;
        return;
    }
    x->speed[1] = 0.0F;
    if (x->la_int[10]) {   // (a Gyro a fighter threw ends where it stops: sp_rob_gyro_throw_*, state 6 on the last landing)
        gyro_enter(w, a, GY_END);
        return;
    }
    if (sm_absf(vy) >= kGySpent) {
        gyro_enter(w, a, GY_SPIN);
        return;
    }
    f32 d = step >= 0.19F ? 602.27F * step - 30.8F : 1.67F * x->la_float[0] - 18.0F + 0.4F;
    gyro_enter(w, a, GY_ROLL);
    x->la_int[2] = d > 0.0F ? (s32)d : 0;
}

// After its hits (Resolve): a thrown Gyro that struck goes back off its victim (fitted from the probe: vx x -0.12, vy x 0.12 + 1.25), spent: it lands into its end
void brawl_rob_gyro_resolve(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_RGYRO || x->status != GY_FLY || !x->connected) return;
    // (a hit in the tick it met the floor goes off the speeds it came with: the probe's Fox-thrown Gyro that hits R.O.B. on the floor, gyro_pick4 tick 743)
    f32 vx = x->la_int[9] ? x->la_float[2] : x->speed[0], vy = x->la_int[9] ? x->la_float[3] : x->speed[1];
    x->speed[0] = -0.12F * vx;
    x->speed[1] = 0.12F * vy + 1.25F;
    x->connected = 0;
}

s32 brawl_rob_gyro_count(World *w, const Entity *owner)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *a = &w->entities[i];
        if (brawl_is_article(a) && brawl_cart(a)->code == BRAWL_ARTC_RGYRO && !brawl_cart(a)->remove && article_owner((World *)w, a) == owner) n++;
    }
    return n;
}

// ref: SpecialGyro::execFixPos (0x81092BFC): createBaseItem(87) at the throw node (162, ThrowN) with the offset (lr x IC 4050, IC 4051, 0), thrown along the facing at
// IC 4048 + LA-Float 20 x IC 4049; the charge goes with the item
void brawl_rob_gyro_make(World *w, Entity *owner)
{
    BrawlExt *xo = brawl_ext(owner);
    Entity *a = brawl_art_make(w, owner, 4, NULL);
    if (!a) return;
    BrawlArtExt *x = brawl_art(a);
    f32 lr = (f32)owner->posture.facing;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    Vec3 p = owner->posture.pos;
    Vec3 off = v3(lr * brawl_ic_basic_f(w, owner, 4050), brawl_ic_basic_f(w, owner, 4051), 0.0F);
    if (nb > 162) p = mat43_apply(&m[162], off);
    a->posture.pos = a->posture.pos_prev = v3(p.x, p.y, 0.0F);
    a->posture.facing = owner->posture.facing;
    x->la_float[0] = xo->la_float[20];
    x->speed[0] = lr * (brawl_ic_basic_f(w, owner, 4048) + xo->la_float[20] * brawl_ic_basic_f(w, owner, 4049));
    x->speed[1] = 0.0F;
    x->detached = 1;
    gyro_enter(w, a, GY_FLY);
}

// --- the Gyro in another fighter's hand (claims brawl.rob.gyro-pickup, brawl.rob.gyro-throw) ---------------------------------------------------------------------
// A Gyro lying (rolling, state 4, or in its spin's end, 12) is a light item any fighter takes up: the probe's Fox at 12.44 in front of it takes it (Item_Pickup_Light,
// 0x96, the item to state 2, motion 1, owner Fox: sp_rob_gyro_pickup*) and at 13.63 jabs: the item's own pick-up area is narrower than the banana's 18.3. It rides his
// RHaveN while held, and goes off as a state 5 flight (the same gravity and drag as R.O.B.'s throw) at the speed of Fox's throw: 2.6 at 17 degrees forward and
// back, 3.64 at 11 degrees for the smash throw, 4.1 straight up, down at 1.75 (it bounces off the floor under him).

bool brawl_gyro_catchable(const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    return x->code == BRAWL_ARTC_RGYRO && !x->remove && (x->status == GY_ROLL || x->status == GY_SPIN);
}

// Whether a Gyro at `p` is in the pick-up area of `e`: 2 under his feet to 14 over, 13.0 in front (fitted between 12.44 taken and 13.63 not), none behind
bool brawl_gyro_reach(const Entity *e, Vec3 p, f32 *dx_out)
{
    f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
    f32 dx = (p.x - e->posture.pos.x) * lr, dy = p.y - e->posture.pos.y;
    if (dx < -3.0F || dx > 13.0F || dy < -2.0F || dy > 14.0F) return false;
    *dx_out = dx;
    return true;
}

// 1F 00 Pickup Item: the Gyro `a` is `e`'s
void brawl_gyro_take(World *w, Entity *e, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    article_hand_over(w, a, e);
    for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
    x->speed[0] = x->speed[1] = 0.0F;
    x->detached = 0;
    x->connected = 0;
    x->la_int[8] = 1;   // (taken: its place is the hand's from the next tick on)
    x->la_int[2] = 1;
    a->situation = SM_AIR;
    gyro_enter(w, a, GY_HELD);
    x->ground = 0;
}

static Entity *gyro_held(World *w, const Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (brawl_is_article(a) && brawl_cart(a)->code == BRAWL_ARTC_RGYRO && !brawl_cart(a)->remove && brawl_cart(a)->status == GY_HELD && article_owner(w, a) == e) return a;
    }
    return NULL;
}

// ItemManage.getHaveItemInfo: a Gyro in his hand (item kind 87)
bool brawl_gyro_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait)
{
    if (!gyro_held(w, e)) return false;
    *kind = 87;
    *wait_kind = 5;   // (Fox's wait with it is motion 5, as with the turnip: probe gyro_pick4)
    *trait = 8;
    return true;
}

// After this update's pose: the held Gyro on his RHaveN
void brawl_gyro_late(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_RGYRO || (x->status != GY_HELD && !(x->status == GY_FLY && x->la_int[3] == 2))) return;
    if (x->la_int[3] == 2) x->la_int[3] = 0;
    if (x->la_int[2]) {   // (taken in this frame)
        x->la_int[2] = 0;
        return;
    }
    Entity *o = article_owner(w, a);
    Mat43 m[SM_MAX_BONES];
    if (!o) return;
    s32 hn = brawl_have_node(w, o, brawl_skel_pose(w, o, m));
    if (hn >= 0) a->posture.pos = v3(m[hn].m[3][0], m[hn].m[3][1] - (x->status == GY_FLY ? 4.929F : 0.0F), m[hn].m[3][2]);   // (the throw's tick: the item stands upright with its grip, 4.929 over its own origin, in the hand: probe gyro_th_b)
}

// 1F 0E Throw Item at the event's offset from the thrower
void brawl_gyro_throw_item(World *w, Entity *e, f32 ox, f32 oy, bool placed)
{
    Entity *a = gyro_held(w, e);
    if (!a) return;
    BrawlArtExt *x = brawl_art(a);
    f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
    s32 mot = brawl_ext(e)->motion;
    // ref: ftValueAccesser::getVariableFloatCore cases 29..31 (IC-Basic 1029..1031): the thrower's item throw table row of the motion (speed, angle) scaled by the
    // Gyro's f[1] (1.0; x by its square, y by it, as every light item): Fox's rows are the speeds of his recorded throws (claim brawl.rob.gyro-throw). The ground down
    // throws drop it at his feet at 1.749 down (not the row's 4.62), the air down throw sends it past its fall limit (the limit holds from its first step). The stick's
    // air throws (13 degrees) come out a float step under the recorded speed: the hit's damage is one ulp off (sp_rob_gyro_throw_air_f).
    f32 vx = 0.0F, vy = 0.0F, row[3], s = brawl_itm_f(w, 87, BIF_THROW_SCALE, 1.0F);
    if (mot == 258 || mot == 262) vy = -1.749F;
    else if (mot == 267 || mot == 271) vy = -brawl_itm_f(w, 87, BIF_FALL, 1.8F) - 0.2F;
    else if (brawl_item_throw_row(w, mot, row)) {
        f32 sn, cs;
        brawl_sincos_rad(0.017453292F * row[1], &sn, &cs);
        vx = row[0] * cs * s * s;
        vy = row[0] * sn * s;
    }
    {
        Mat43 hm[SM_MAX_BONES];
        s32 hn = brawl_have_node(w, e, brawl_skel_pose(w, e, hm));
        brawl_item_throw_fx(w, e, mot, hn);
        brawl_sound_play(w, e, BSND_ITEM_THROW);
    }
    bool drop = mot == 258 || mot == 262;   // (the ground down throws let it go at his feet)
    a->posture.pos = v3(e->posture.pos.x + lr * ox, e->posture.pos.y + oy, 0.0F);
    if (drop) a->posture.pos = v3(e->posture.pos.x, e->posture.pos.y + 0.108F, 0.0F);
    a->posture.pos_prev = a->posture.pos;
    a->posture.facing = e->posture.facing;
    x->speed[0] = lr * vx;
    x->speed[1] = vy;
    x->detached = 1;
    x->la_int[8] = 0;
    x->la_float[0] = 0.0F;
    a->situation = SM_AIR;
    gyro_enter(w, a, GY_FLY);
    x->la_int[10] = 1;   // (thrown from a hand: its last landing ends it)
    if (placed) x->la_int[3] = 2;   // (an event that places it on his hand node: the throw's own update has it there, brawl_gyro_late)
}
