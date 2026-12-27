// brawl_ft_snake.c — Snake's specials (brawl_uniq.h): Hand Grenade (0x112 start, 0x122..0x12C the hold statuses, 0x12D the throw),
// Remote Missile (0x11F), Cypher (0x116 / 0x117 / 0x118), C4 (0x11B..0x11D). The classes are ft_snake.rel's (module 122 in our dumps:
// ftSnakeStatusUniqProcessGrenade, CypherHang, NikitaOperation; named from the live vtables). His weapons are in brawl_art_snake.c.
// Read with tools/brawl_lift.py, checked against the Dolphin probe (tests/brawl/sp_snake_*). Claims brawl.snake.*.
#include "brawl_uniq.h"

#include "brawl_article.h"
#include "brawl_fighter.h"
#include "brawl_kirby_copy.h"
#include "brawl_math.h"
#include "brawl_status.h"
#include "sm_hit.h"

enum { SN_C4_START = 0x11A, SN_CYPHER_HANG = 0x117, SN_HOLD_FIRST = 0x122, SN_HOLD_LAST = 0x12C, SN_THROW = 0x12D, SN_NIKITA = 0x11F };

// ref: ftSnakeStatusUniqProcessGrenade::initStatus (0x80AC55B0): RA-Basic 1..11 are the hold statuses the scripts move among by
// stick and ground (Change Action Status RA-Basic n: wait 0x122, walk 0x123, back walk 0x125, ... air 0x12B), then
// ftStatusUniqProcessShoot::initShoot_Common (0x80888864) picks the motion (the lifted code, claim brawl.snake.hold-walk):
//   wait / landing (RA-Basic 1, 11): ItemLegsWait (0x150, 336) from its start, with an upper-body animation over it (Motion.
//     addPartialAnimChr 309, SpecialNHold 476) added only if none is playing (so it runs on through walking and dashing);
//   walk / back walk (2, 3): the ordinary walk's speed and motion code with IC 3067..3069 and the ItemLegs walk motions
//     (brawl_status.c brawl_shoot_walk_init);
//   air (8, 9): the partial animation is dropped and SpecialAirNHold (482) takes over at the frame and rate it had;
//   brake, dash and jump squat (4, 5, 6, 7, 10): the status script's own motion.
// exitShoot_Common keeps the partial animation's frame and rate in RA-Float 6 / 7 across a change within the set.
static bool in_hold_set(const BrawlExt *x, s32 st)
{
    for (int i = 1; i <= 11; i++)
        if (x->ra_int[i] == st) return true;
    return false;
}

static void hold_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    // The controller's log is emptied on entering a hold status: the probe's dash back that ends 3 and 9 frames after the stick came
    // off goes to the wait and stays there, where the wait's own walk terms (bufferable, option byte 1) would replay the logged stick
    // (claim brawl.snake.hold-log; fitted: the lifted checkTransition clears the log only for a controller-reading term)
    x->log_count = -1;
    static const s32 kTable[11] = { 0x122, 0x123, 0x125, 0x124, 0x126, 0x127, 0x128, 0x12B, 0x12A, 0x129, 0x12C };
    for (int i = 0; i < 11; i++) x->ra_int[1 + i] = kTable[i];
    const BrawlChar *c = brawl_char(w, e);
    bool prev_in_set = in_hold_set(x, x->prev_status);
    if (status == x->ra_int[6] || status == x->ra_int[7]) x->la_int[71] = (s32)w->tick;   // (when the dash began: throw_init)
    if (status == x->ra_int[1] || status == x->ra_int[11]) {
        f32 rate = 1.0F, frame = 0.0F;
        if (x->prev_status == x->ra_int[8] || x->prev_status == x->ra_int[9]) rate = x->rate, frame = x->frame;
        brawl_change_motion(w, e, 336, 0.0F, 1.0F);
        if (!x->ppart) {
            const BrawlKcopy *kc = brawl_kirby_copy(e);
            s32 upm = kc ? brawl_kcopy_motion(kc, 476) : 476;   // (Kirby's copy: his SpecialNHold, 607)
            const BrawlSub *up = c->nsubs > (u32)upm ? &c->subs[upm] : NULL;   // SpecialNHold: the upper body's animation (looping)
            f32 pend = up && up->clip ? world_clip(w, up->clip)->length : 0.0F;
            x->ppart = pend > 0.0F;
            x->pmotion = upm, x->pframe = frame, x->prate = rate, x->pend = pend, x->ploop = 1, x->pbone = c->bone_ref[9];
        }
    } else if (brawl_shoot_walk_init(w, e, status)) {
        // (the walk's motion is the ItemLegs one; the upper body goes on)
    } else if (status == x->ra_int[8] || status == x->ra_int[9]) {
        f32 frame = 0.0F, rate = 1.0F;
        if (prev_in_set && x->ra_float[6] != -1.0F) frame = x->ra_float[6], rate = x->ra_float[7];
        x->ppart = 0;
        brawl_change_motion(w, e, 482, frame, rate);
    }
}

// ref: ftStatusUniqProcessShoot::execShoot_Common (0x8088931c): the walks; in the brakes (RA-Basic 4, 5) the animation runs at
// rate 1 once the fighter has stopped (the summed speed's x at most 0.001)
static void hold_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (brawl_shoot_walk_exec(w, e, status)) return;
    if (status == x->ra_int[4] || status == x->ra_int[5]) {
        f32 sx = 0.0F;
        for (int i = 0; i < BRAWL_KE_COUNT; i++)
            if ((x->en_on >> i) & 1) sx += x->en[i].speed[0];
        if (sm_absf(sx) <= 0.001F) x->rate = 1.0F;
    }
}

// A throw with the stick forward or back (past IC 4000 / 4001, the far throw's and the lob's) from a hold status begins with a dash's
// worth of speed in that direction, which the ground's stop energy brakes (the probe: stop speed +-1.1 = IC 3005 at the throw's first
// frame, falling by 0.1084 = 2 x IC 3004 a frame; the hold's walking and dashing are the claim brawl.snake.hold-moves's gap)
static void throw_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->prev_status < SN_HOLD_FIRST || x->prev_status > SN_HOLD_LAST || e->situation != SM_GROUND) return;
    // a dash this very tick (the stick flick and the release together: the status script's dash term is tried before the throw's in
    // our order, the game's throw comes first): it never happened, its control energy goes
    if ((x->prev_status == x->ra_int[6] || x->prev_status == x->ra_int[7]) && x->la_int[71] == (s32)w->tick) {
        x->en_on &= ~(1u << BRAWL_KE_CONTROL);
        x->en[BRAWL_KE_CONTROL].speed[0] = 0.0F;
    }
    f32 sx = x->pad.stick[0] * (f32)e->posture.facing;
    f32 dir = sx >= brawl_ic_basic_f(w, e, 4000) ? 1.0F : sx <= brawl_ic_basic_f(w, e, 4001) ? -1.0F : 0.0F;
    if (dir != 0.0F) brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, dir * (f32)e->posture.facing * brawl_ic_basic_f(w, e, 3005), 0.0F);
}

// ref: ftSnakeStatusUniqProcessNikitaOperation::execStatus (m122:14314): the aim. The stick (smoothed: RA-Float 4 / 5 follow it at
// RA-Float 6 = 0.5 a frame) picks the pose: the 2nd animation (SpecialSOperation, a frame per degree of the aim angle,
// atan2(y, x x lr)) at weight |stick| over SpecialSStart's last frame at weight 1 - |stick| (Motion.setWeightRate / set2ndRate
// move them to those values over this frame's step)
static void nikita_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->motion2 < 0) return;
    f32 px = x->ra_float[4], py = x->ra_float[5], k = x->ra_float[6];
    f32 nx = px + (x->pad.stick[0] - px) * k, ny = py + (x->pad.stick[1] - py) * k;
    f32 q = nx * nx + ny * ny, mag = q <= 1.17549435e-38F ? 0.0F : sm_sqrtf(q);
    if (mag > 1.0F) mag = 1.0F;
    x->weight_rate = (1.0F - mag) - x->weight;
    f32 ang = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(ny, nx * (f32)e->posture.facing)) * (180.0F / BRAWL_PI);
    if (ang > 360.0F) ang -= 360.0F;
    else if (ang < 0.0F) ang += 360.0F;
    x->rate2 = ang - x->frame2;
    x->ra_float[4] = nx;
    x->ra_float[5] = ny;
}

// ref: ftSnakeStatusUniqProcessCypherHang::initStatus (m122:13eb4, 0x8107ca60): the Cypher's block (the article's floats: 1.0, 0.05,
// 1.25, 1.5, 0.001, 1, 1.5) drives him: gravity from the summed speed's y (not below -1.0) accelerating UP by 0.05 to 1.25 (braking 1.5),
// control (drift) from the summed speed's x with acceleration 0.001 and speed 1 / limit 1.5; the motion and stop energies off
static void hang_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    if (c->narticles <= 3) return;
    const BrawlArticleDef *d = &c->art[3];
    if (d->npf < 7) return;
    f32 s[2] = { 0, 0 };
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if ((x->en_on >> i) & 1) s[0] += x->en[i].speed[0], s[1] += x->en[i].speed[1];
    f32 sy = s[1] < -d->pf[0] ? -d->pf[0] : s[1];
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sy);
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    g->accel[1] = d->pf[1];
    g->stable[1] = d->pf[2];
    g->brake[1] = d->pf[3];
    brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, s[0], 0.0F);
    BrawlEnergy *k = &x->en[BRAWL_KE_CONTROL];
    x->ctrl_mul = d->pf[4];
    k->stable[0] = d->pf[5];
    k->limit[0] = d->pf[6];
    x->en_on &= ~((1u << BRAWL_KE_MOTION) | (1u << BRAWL_KE_STOP));
}

// ref: ftSnakeFighter::notifyEventCollisionSearch (m122:dc1c, 0x810767C8): in SpecialLwStart (0x11A) an opponent in the script's Inert
// Collision sphere (radius 6 at 10 up and 6 forward of him) sets RA-Bit 16, which the status's end script reads to slap the C4 on him
// (SpecialLwEnemy, 0x12F) instead of putting it down
static void c4_search(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!x->inert_on) return;
    f32 lr = (f32)e->posture.facing;
    Vec3 c = v3(e->posture.pos.x + x->inert_off.z * lr, e->posture.pos.y + x->inert_off.y, e->posture.pos.z - x->inert_off.x * lr);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f == e || f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_BRAWL) continue;
        const HitBody *body = &f->hit.body;
        if (body->state >= 2 || body->timed >= 2) continue;
        for (u32 j = 0; j < body->nhurt && j < SM_HURTBOXES; j++) {
            const Hurtbox *hu = &f->hit.hurt[j];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state == SM_HURT_INTANGIBLE) continue;
            if (hit_test_capsules(c, c, x->inert_size, hu->wa, hu->wb, hu->radius)) {
                x->ra_bit[0] |= 1u << 16;
                return;
            }
        }
    }
}

static bool snake_exec(World *w, Entity *e, s32 status)
{
    if (status == SN_C4_START) c4_search(w, e);
    if (status == SN_NIKITA) nikita_exec(w, e);
    if (status >= SN_HOLD_FIRST && status <= SN_HOLD_LAST) hold_exec(w, e, status);
    return true;
}

static bool snake_init(World *w, Entity *e, s32 status)
{
    if (status >= SN_HOLD_FIRST && status <= SN_HOLD_LAST) hold_init(w, e, status);
    else brawl_ext(e)->ppart = 0;   // (the upper body's hold animation goes with the hold)
    if (status == SN_THROW) throw_init(w, e);
    if (status == SN_CYPHER_HANG) hang_init(w, e);
    return true;
}

// ref: ftStatusUniqProcessShoot::exitStatus (0x80889c38): into another status of the set the partial animation's frame and rate are
// kept (RA-Float 6 / 7; -1 for none) and it is dropped for the air ones; out of the set it is dropped
static bool snake_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    if (status < SN_HOLD_FIRST || status > SN_HOLD_LAST) return false;
    if (in_hold_set(x, next)) {
        x->ra_float[6] = x->ppart ? x->pframe : -1.0F;
        if (x->ppart) x->ra_float[7] = x->prate;
        if (next == x->ra_int[8] || next == x->ra_int[9]) x->ppart = 0;
    } else {
        x->ra_bit[0] |= 1u << 10;
        x->ppart = 0;
    }
    return false;
}

const BrawlUniq kBrawlUniqSnake = { .kind = 0x2E, .init = snake_init, .exec = snake_exec, .exit = snake_exit };
