// brawl_ft_kirby.c — Kirby's specials (brawl_uniq.h): Inhale (0x112 start, the loop 0x117, the end 0x118, the swallow 0x119 / 0x11A, the
// mouthful's statuses 0x11B..0x125, the swallow 0x127 and the spit 0x128), Hammer (0x113), Final Cutter (0x114 start, 0x129 jump,
// 0x12A fall, 0x12B landing) and Stone (0x115 start, 0x12C stone, 0x12D end). Copy abilities are not simulated (a swallowed fighter
// gives Kirby nothing: claim brawl.kirby.no-copy). The classes are ft_kirby.rel's (module 96 in our dumps, ftKirbyStatusUniqProcess*),
// read with tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against the Dolphin probe (tests/brawl/sp_kirby_*). The
// constants are IC-Basic 4000+ / 24000+ (kKirbyParams, brawl_article.c; claim brawl.kirby.params).
#include "brawl_uniq.h"
#include "brawl_swallow.h"
#include "brawl_kirby_copy.h"

#include <string.h>

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_env.h"
#include "brawl_fxevent.h"
#include "brawl_fighter.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "sm_xhit.h"

enum {
    KB_N = 0x112, KB_S = 0x113, KB_HI = 0x114, KB_LW = 0x115, KB_FINAL = 0x116, KB_N_LOOP = 0x117, KB_N_END = 0x118,
    KB_N_SWALLOW_PULL = 0x119, KB_N_SWALLOW = 0x11A, KB_N_EAT = 0x11B, KB_N_EAT_AIR = 0x121, KB_N_DRINK = 0x127, KB_N_SPIT = 0x128,
    KB_HI_JUMP = 0x129, KB_HI_FALL = 0x12A, KB_HI_LAND = 0x12B, KB_LW_STONE = 0x12C, KB_LW_END = 0x12D,
};

// The landing lag Hammer and Stone leave to the Landing_Fall_Special that follows an air special (ref: the exitStatus of
// ftKirbyStatusUniqProcessHammer 0x810754F0 / StoneEnd 0x81076550 set LA-Bit 3 and LA-Float 0 from a Kirby-struct float, [[m96:af98()+4]+8];
// not lifted further: the probe's Landing_Fall_Special plays at 1.2 times, 25 frames of 30; claim brawl.kirby.fall-special-lag)
static const f32 kFallSpecialLag = 25.0F;

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static s32 sit_kind(const Entity *e) { return air(e) ? 2 : 0; }   // Situation.getKind: 0 ground, 2 air
static void la_set(BrawlExt *x, int n, bool v)
{
    if (v) x->la_bit[n / 32] |= 1u << (n % 32);
    else x->la_bit[n / 32] &= ~(1u << (n % 32));
}
static void off(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }   // "+5 &= ~128"

// soKineticModuleImpl::clearSpeedAll
static void clear_speed_all(BrawlExt *x)
{
    for (int i = 0; i < BRAWL_KE_COUNT; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
}

// The four main energies off (what the cutter's and the stone's statuses do at their start).
static void main_energies_off(BrawlExt *x)
{
    off(x, BRAWL_KE_MOTION);
    off(x, BRAWL_KE_GRAVITY);
    off(x, BRAWL_KE_CONTROL);
    off(x, BRAWL_KE_STOP);
}

// The Landing_Fall_Special after an air special plays over kFallSpecialLag frames (no landing cancel).
static void fall_special_lag(BrawlExt *x)
{
    la_set(x, 3, true);
    x->la_float[0] = kFallSpecialLag;
    x->la_float[1] = 1.0F;
}

// --- the Inhale's hold --------------------------------------------------------------------------------------------

static Entity *victim_of(World *w, Entity *e)
{
    s8 v = brawl_ext(e)->catch_victim;
    return v >= 0 && v < w->nentities && w->entities[v].kind == SM_KIND_FIGHTER && w->entities[v].game == SM_GAME_BRAWL && brawl_ext(&w->entities[v])->captured_by == entity_index(w, e)
               ? &w->entities[v] : NULL;
}

static void xlu(World *w, Entity *e, bool on)
{
    Hits *h = &e->hit;
    for (u32 i = 0; i < h->body.nhurt && i < SM_HURTBOXES; i++) h->hurt[i].state = on ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
    brawl_hit_set_body(w, e, on ? 2 : 0);
}

// The victim reached the mouth (Fighter::notifyEventLink case 20): SpecialNSwallow
void brawl_kirby_swallow_arrived(World *w, Entity *kirby)
{
    if (brawl_ext(kirby)->status == KB_N_SWALLOW_PULL) brawl_change_status(w, kirby, KB_N_SWALLOW);
}

// --- the Inhale on another game's fighter (crossgame.md §24.2) ------------------------------------------------------
// The boundary holds it (xg_capture, xg_hold_carry); it has none of the Swallowed statuses (brawl_swallow_kirby.c) that send Kirby the
// arrival in the mouth, go into the star and fall out of it. Kirby's side stands in for them, by the same rules where they are his game's:
// the pull to the mouth is Swallowed's (IC 3381..3385), then the hold point is ThrowN as for the mouthful's Swallowed_Capture (out of sight
// from the swallow's RA-Bit 25, xg_hold_hide); the spit or the swallow puts it on the star (the hold point follows the star article,
// brawl_xg_hold_point) and the star's end lets it fall. The mouthful's struggle is the boundary's grab timer (crossgame.md §12, as
// Ultimate's inhale: claim ult.xg.inhale-arrival). Claims brawl.xg.inhale-pull, brawl.xg.inhale-star.
static Entity *xg_victim(World *w, const Entity *e)
{
    s8 v = brawl_cext(e)->catch_victim;
    if (v < 0 || v >= w->nentities || w->entities[v].kind != SM_KIND_FIGHTER || entity_peer(&w->entities[v], e)) return NULL;
    return xg_held_by(w, &w->entities[v]) == entity_index(w, e) ? &w->entities[v] : NULL;
}

// Swallowed's mouth (its initStatus): IC 3381 ahead of Kirby's place, IC 3382 up, scaled by his size
static Vec2 mouth(World *w, const Entity *e)
{
    const BrawlExt *x = brawl_cext(e);
    const f32 ps = x->post_scale != 0.0F ? x->post_scale : 1.0F;
    return (Vec2){ e->posture.pos.x + icf(w, (Entity *)e, 3381) * ps * (f32)e->posture.facing, e->posture.pos.y + icf(w, (Entity *)e, 3382) * ps };
}

// The pull's start: the fighter's middle (its hold anchor, where the boundary puts the hold point) from the mouth
static void xg_pull_begin(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    Entity *v = xg_victim(w, e);
    Vec3 p;
    x->xg_pull[0] = x->xg_pull[1] = 0.0F;
    if (!v || !xg_hold_anchor_at(w, v, e, &p)) return;
    const Vec2 m = mouth(w, e);
    x->xg_pull[0] = p.x - m.x;
    x->xg_pull[1] = p.y - m.y;
}

// ref: ftStatusUniqProcessSwallowed::execStatus (0x8088E708, swallowed_exec): the offset shrinks by at most IC 3383 across and IC 3384 up a frame;
// inside IC 3385 or fully gone it has arrived, and Kirby goes on to SpecialNSwallow (Swallowed::execFixPos's link event 20)
static void xg_pull_step(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const f32 t4 = x->xg_pull[0], t5 = x->xg_pull[1];
    const f32 vx = icf(w, e, 3383), vy = icf(w, e, 3384), thr = icf(w, e, 3385);
    bool done = sm_sqrtf(t4 * t4 + t5 * t5) <= thr;
    if (!done) {
        f32 sx = t4, sy = t5;
        bool fx = true, fy = true;
        if (sm_absf(t4) > vx) sx = (t4 < 0.0F ? -1.0F : 1.0F) * vx, fx = false;
        if (sm_absf(t5) > vy) sy = (t5 < 0.0F ? -1.0F : 1.0F) * vy, fy = false;
        x->xg_pull[0] = t4 - sx;
        x->xg_pull[1] = t5 - sy;
        done = fx && fy;
    }
    if (done) brawl_kirby_swallow_arrived(w, e);
}

// The star the spat or swallowed fighter rides, NULL once it is gone
static Entity *xg_star(World *w, const Entity *e)
{
    const s32 i = (s32)brawl_cext(e)->xg_star - 1;
    if (i < 0 || i >= w->nentities) return NULL;
    Entity *a = &w->entities[i];
    return brawl_is_article(a) && article_owner(w, a) == e && !brawl_cart(a)->remove ? a : NULL;
}

bool brawl_kirby_xg_hold_point(World *w, const Entity *e, Vec3 *out)
{
    if (brawl_uniq_for(w, e) != &kBrawlUniqKirby) return false;
    const BrawlExt *x = brawl_cext(e);
    if (x->xg_star) {
        const Entity *a = xg_star(w, e);
        if (!a) return false;
        // (our own fighter's place is the star's, Swallowed_Thrown_Star's execStatus: the hold point is its middle, so the star is put under it
        // by the fighter's middle's height)
        Entity *v = xg_victim(w, e);
        const s32 vi = xg_holding(w, e);
        if (!v && vi >= 0 && vi < w->nentities) v = &w->entities[vi];
        Vec3 an;
        f32 up = 0.0F;
        if (v && xg_hold_anchor_at(w, v, e, &an)) up = an.y - v->posture.pos.y * xg_unit_ratio(w, v, e);
        *out = v3(a->posture.pos.x, a->posture.pos.y + up, 0.0F);
        return true;
    }
    if (x->status != KB_N_SWALLOW_PULL) return false;
    const Vec2 m = mouth(w, e);
    *out = v3(m.x + x->xg_pull[0], m.y + x->xg_pull[1], 0.0F);
    return true;
}

s32 brawl_kirby_xg_holding(World *w, const Entity *e)
{
    if (brawl_uniq_for(w, e) != &kBrawlUniqKirby || !brawl_cext(e)->xg_star) return -1;
    return xg_star(w, e) ? xg_holding(w, e) : -1;   // (the boundary's: his own catch bookkeeping lets go of the victim as the swallow ends)
}

// The spit's and the swallow's hit (hitAbsolute 459, brawl_throw_apply) on another game's fighter: its damage only; the star carries it off
bool brawl_kirby_xg_star_hit(World *w, const Entity *e)
{
    if (brawl_uniq_for(w, e) != &kBrawlUniqKirby) return false;
    const s32 st = brawl_cext(e)->status;
    return st == KB_N_DRINK || st == KB_N_SPIT || brawl_cext(e)->xg_star;
}

// ref: Fighter::notifyEventLink case 8 (m96:c184): a catch box that caught while Kirby is in SpecialN's start or loop (the victim not bigger than him)
// takes him to SpecialNSwallow's first status; the box's target status 208 is the victim's Swallowed
static s32 kb_catch_status(World *w, Entity *g, s32 action)
{
    if (brawl_cext(g)->status >= 0x133) return brawl_kcopy_catch_status(w, g, action);
    return action == 0xD0 ? KB_N_SWALLOW_PULL : -1;
}

// --- init / exec / exit ---------------------------------------------------------------------------------------------

static bool kb_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status >= 0x133) return brawl_kcopy_init(w, e, status);
    switch (status) {
    case KB_N:
        // ref: ftKirbyStatusUniqProcessSpecialN::initStatus (0x81076EAC): with a copy ability the status goes on at once into the ability's first one
        // (m96:1dd84), the Inhale's area off (claim brawl.kirby.copy-special-n)
        brawl_kirby_copy_special_n(w, e);
        return true;
    case KB_LW:
        // ref: ftKirbyStatusUniqProcessStoneStart::initStatus (0x81075648) -> m96:b3f8: the stone's body, LA-Basic 71, steps 1..3 on from the last
        // one, mod 5 (randi(3) + 1: never the same body twice in a row); the stone article (m96:b494 -> m96:2ab24) is made with it. The body is
        // presentation (brawl_kirby_prop), the draw is game RNG (claim brawl.kirby.stone-form)
        x->la_int[71] = (x->la_int[71] + (s32)rng_gameplay(w, entity_index(w, e), "kirby_stone", 3) + 1) % 5;
        return true;
    case KB_S:
        // ref: ftKirbyStatusUniqProcessHammer::initStatus (0x810751F4): in the air the kinetic type 0 (the air's own energies), then the
        // gravity energy reset with a rise of IC 4012 (IC 24002 == 1 would turn the control energy into a stop energy: not the case)
        if (air(e)) {
            brawl_change_kinetic(w, e, 0);
            brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4012));
            x->en_on |= 1u << BRAWL_KE_GRAVITY;
        }
        return true;
    case KB_HI:
        // ref: ftKirbyStatusUniqProcessFinalCutter::initStatus (0x810749A0): RA-Basic 2 = the situation; every energy's speed cleared and the
        // four main ones off; then the control energy (a multi-jump's drift: reset type 4) is the only one on
        x->ra_int[2] = sit_kind(e);
        clear_speed_all(x);
        main_energies_off(x);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 4, 0.0F, 0.0F);
        x->en_on |= 1u << BRAWL_KE_CONTROL;
        return true;
    case KB_HI_JUMP:
        // ref: ftKirbyStatusUniqProcessFinalCutterJump::initStatus (0x81074C14): kinetic type 19 (gravity, control and the motion energy's
        // root motion), the control energy reset as the start's. The ground cutter leaves the floor on the status's first frame.
        if (!air(e)) brawl_set_situation(w, e, SM_AIR);
        brawl_change_kinetic(w, e, 19);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 4, 0.0F, 0.0F);
        x->en_on |= 1u << BRAWL_KE_CONTROL;
        return true;
    case KB_HI_LAND:
        // ref: ftKirbyStatusUniqProcessFinalCutterLanding::initStatus (0x81074F08): every speed cleared, the main energies off
        clear_speed_all(x);
        main_energies_off(x);
        return true;
    case KB_N_SWALLOW_PULL:
        x->xg_star = 0;
        xg_pull_begin(w, e);   // (another game's fighter: its pull to the mouth is his, xg_pull_step)
        return true;
    case KB_N_SWALLOW:
        // ref: ftKirbyStatusUniqProcessSpecialNSwallow::initStatus (0x81078B04): all of his body intangible (Hit.setXluGlobal)
        xlu(w, e, true);
        return true;
    case KB_N_EAT: case KB_N_EAT_AIR:
        // ref: ftKirbyStatusUniqProcessSpecialNEat::initStatus (0x81077EB4): the body back (Hit.cancelXluGlobal)
        xlu(w, e, false);
        return true;
    case 0x11C:   // (the hop the victim's flick up asks for) gravity at +IC 4004
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4004));
        x->en_on |= 1u << BRAWL_KE_GRAVITY;
        return true;
    case 0x11E: {   // the walk with a mouthful (initWalkSpeed on 485, initWalkMotion)
        static const s32 kWalk[3] = { 485, 484, 483 };
        brawl_walk_util_init(w, e, kWalk, icf(w, e, 4002) * (x->post_scale != 0.0F ? x->post_scale : 1.0F));
        return true;
    }
    case 0x120: {
        // ref: m96:17058 (0x8107832C), the jump's take-off: the control energy from the main speed's x (times IC 3014, plus the stick times IC 3012, times
        // IC 4003, within IC 3015), the gravity energy from its y (times IC 3142) plus the jump speed (IC 3016 for a short hop, RA-Bit 6; IC 3013 times
        // IC 3454 with RA-Bit 10) times IC 4003; the stop energy goes
        f32 sum[2] = { 0.0F, 0.0F };
        for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
            if ((x->en_on >> i) & 1) sum[0] += x->en[i].speed[0], sum[1] += x->en[i].speed[1];
        f32 sx = (sum[0] * icf(w, e, 3014) + icf(w, e, 3012) * x->pad.stick[0]) * icf(w, e, 4003);
        f32 lim = icf(w, e, 3015);
        if (sm_absf(sx) > lim) sx = sx < 0.0F ? -lim : lim;
        f32 sy = (x->ra_bit[0] >> 10 & 1) ? sum[1] * icf(w, e, 3142) + icf(w, e, 3013) * icf(w, e, 3454)
                                           : (x->ra_bit[0] >> 6 & 1) ? sum[1] * icf(w, e, 3142) + icf(w, e, 3016) : sum[1] * icf(w, e, 3142) + icf(w, e, 3013);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sx, 0.0F);
        x->en_on |= 1u << BRAWL_KE_CONTROL;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sy * icf(w, e, 4003));
        x->en_on |= 1u << BRAWL_KE_GRAVITY;
        x->en[BRAWL_KE_STOP].speed[0] = x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        off(x, BRAWL_KE_STOP);
        return true;
    }
    case 0x122:   // (down through a platform) gravity at -IC 4004
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, -icf(w, e, 4004));
        x->en_on |= 1u << BRAWL_KE_GRAVITY;
        return true;
    case 0x124: case 0x125:
        // ref: SpecialNEat::initStatus idx 9, 10: the turn: Posture.reverseLr, every speed cleared
        x->rot_lr_on = 1;   // (reverseLr alone: the model stays turned the old way, the turn's animation turns it, until the next status; claim brawl.posture.rot-ylr)
        x->rot_lr = (s8)e->posture.facing;
        e->posture.facing = -e->posture.facing;
        clear_speed_all(x);
        return true;
    case KB_LW_STONE:
        // ref: ftKirbyStatusUniqProcessStoneStone::initStatus (0x81075E54): the stone is up (the model hidden), the damage lock on, the
        // damage taken so far (RA-Float 4) zero
        x->ra_float[4] = 0.0F;
        x->hidden = 1;   // (m96:14a80(1): Visibility.setWhole(0); the stone's model is the article's)
        return true;
    default: return true;
    }
}

// ref: m96:15378 (0x8107664C), the stone's energies each frame: the stop energy on at the x speed given, the gravity energy at the y
// speed given with that acceleration and stable speed too
static void stone_energies(BrawlExt *x, f32 sx, f32 sy)
{
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP], *g = &x->en[BRAWL_KE_GRAVITY];
    x->en_on |= 1u << BRAWL_KE_STOP;
    st->speed[0] = sx;
    st->accel[0] = 0.0F;
    st->limit[0] = sx;
    st->stable[0] = sx;
    x->en_on |= 1u << BRAWL_KE_GRAVITY;
    // (the game also writes sy to the energy's y acceleration and stable speed (+0x14, +0x1c) with a sign our gravity update reads as a
    // terminal speed; the probe's speed is sy every frame, so no acceleration here)
    g->speed[1] = sy;
    g->accel[0] = g->accel[1] = 0.0F;
}

static bool kb_exec(World *w, Entity *e, s32 status)
{
    if (status >= 0x133) return brawl_kcopy_exec(w, e, status);
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case KB_HI_JUMP:
        // ref: ftKirbyStatusUniqProcessFinalCutterJump::execStatus (0x81074D9C): when the cutter began in the air, the motion energy's scalar (+0x40,
        // TransN's whole speed) is the Kirby struct's float while he rises and 1 otherwise: the probe's air cutter climbs at 0.8 of the ground's
        // (claim brawl.kirby.cutter-air-rise)
        if (x->ra_int[2] == 2) {
            f32 k = x->en[BRAWL_KE_MOTION].speed[1] > 0.0F ? icf(w, e, 4013) : 1.0F;   // (IC 4013 = 0.8: [[m96:af98()+8]] reads the cutter's constants block)
            x->mo_xmul = k;
            x->mo_ymul = k;
        }
        return true;
    case 0x11E: {
        static const s32 kWalk[3] = { 485, 484, 483 };
        brawl_walk_util_exec(w, e, kWalk, icf(w, e, 4002) * (x->post_scale != 0.0F ? x->post_scale : 1.0F));   // (m96:17638)
        return true;
    }
    case KB_N_SWALLOW_PULL:
        if (xg_victim(w, e)) xg_pull_step(w, e);
        return true;
    case KB_N_SWALLOW:
        // ref: ftKirbyStatusUniqProcessSpecialNSwallow::execStatus (0x81078B98): the script's RA-Bit 25 (frame 10) hides the victim (link event 54)
        if (x->ra_bit[0] >> 25 & 1) {
            Entity *v = victim_of(w, e), *xv = xg_victim(w, e);
            if (v) brawl_ext(v)->hidden = 1;
            if (xv) xg_hold_hide(w, xv, true);
            x->ra_bit[0] &= ~(1u << 25);
        }
        return true;
    case KB_LW:
        // ref: ftKirbyStatusUniqProcessStoneStart::execStatus (0x8107577C): in the air the motion energy's x multiplier is 1
        if (air(e)) x->mo_xmul = 1.0F;
        return true;
    default: return true;
    }
}

// ref: ftKirbyStatusUniqProcessStoneStone::execMapCorrection (0x81075ED8, the collision step): in the air the stone falls at IC 4023 (the slope's
// speed on the ground, zero on a flat floor: slopes are not simulated, claim brawl.kirby.stone-slope); the energies it sets move the fighter
// on the next frame
static bool kb_fixpos(World *w, Entity *e, s32 status)
{
    if (status >= 0x133) return brawl_kcopy_fixpos(w, e, status);
    BrawlExt *x = brawl_ext(e);
    if (status == KB_N_DRINK || status == KB_N_SPIT) {
        // ref: ftKirbyStatusUniqProcessSpecialNDrink::execFixPosCounter (0x81078EF8) / SpecialNSpit::execFixPos (0x81077C90): the script's RA-Bit 21
        // (frame 7) lets the victim go: RA-Bit 22 says so; the swallow makes the star itself (Article.generate) and hits the victim (hitAbsolute 459: the
        // throw specifier's damage), then both send the link event 23 (the victim into the star, RA-Bit 16 for the swallow's: LA-Basic 75)
        if (x->ra_bit[0] >> 21 & 1) {
            x->ra_bit[0] &= ~(1u << 21);
            x->ra_bit[0] |= 1u << 22;
            if (status == KB_N_DRINK) {
                brawl_art_make(w, e, 2, NULL);
                x->throw_pend = 1;
            }
            Entity *v = victim_of(w, e), *xv = xg_victim(w, e);
            Entity *star = brawl_owner_article(w, e, 2);
            if (v && star) brawl_swallow_star(w, v, star, status == KB_N_DRINK);
            if (xv && star) {
                // another game's fighter rides the star, out of sight (brawl_kirby_xg_hold_point); the hold's timer stops as for a throw (no
                // copy ability from it: divergence brawl.kirby.xg-inhale-star)
                x->xg_star = (s16)(entity_index(w, star) + 1);
                // (our own fighter leaves the star when Swallowed_Thrown_Star's clatter runs out, IC 3391 (spit) / 3392 (swallow) less IC 3390 a
                // frame, and its exit ends the star: the star's life is that long here. The mash that shortens it is not read)
                const f32 clat = icf(w, e, status == KB_N_DRINK ? 3392 : 3391), dec = icf(w, e, 3390);
                if (dec > 0.0F) {
                    s32 n = (s32)(clat / dec);
                    if ((f32)n * dec < clat) n++;
                    brawl_art(star)->la_int[0] = n;
                }
                xg_hold_thrown(w, e, xv, XTHROW_F);
                xg_hold_hide(w, xv, true);
            }
            // ref: SpecialNDrink::execFixPosCounter, its end: m96:d3e8 setCopyAbility(the victim's kind, ...) with the sound
            if (v && status == KB_N_DRINK) brawl_kirby_copy_gain(w, e, v);
        }
        return true;
    }
    if (status == KB_LW) {
        // ref: ftKirbyStatusUniqProcessStoneStart::execFixPos (0x810759C4): on RA-Bit 19 rising the effect 0x60008 (ef_kirby 8, the stone's sparkle) is
        // requested and kept 5 units over node 400 (scaled) until the bit falls (probe: spawned at frame 2, gone 12 ticks later; claim brawl.kirby.stone-start-fx)
        bool b19 = (x->ra_bit[0] >> 19 & 1) != 0, b20 = (x->ra_bit[0] >> 20 & 1) != 0;
        if (b19 && !b20) brawl_gfx_follow(w, e, 0x60008, 400, v3(0.0F, 5.0F, 0.0F), 1.0F);
        if (b19) x->ra_bit[0] |= 1u << 20;
        else x->ra_bit[0] &= ~(1u << 20);
        return false;
    }
    if (status != KB_LW_STONE) return false;
    if (e->sm.frame == 0) return true;   // (the status's first frame has no collision step of its own)
    if (air(e)) stone_energies(x, 0.0F, -icf(w, e, 4023));
    else stone_energies(x, 0.0F, 0.0F);
    return true;
}

static bool kb_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (status >= 0x133) return brawl_kcopy_exit(w, e, status, next);
    BrawlExt *x = brawl_ext(e);
    (void)next;
    if (status >= KB_N_EAT && status <= 0x125 && !(next >= KB_N_EAT && next <= 0x125)) {
        // ref: ftKirbyStatusUniqProcessSpecialNEat::exitStatus (0x81078250): on into Drink or Spit the victim gets the link event 22 (RA-Bit 17: no more
        // clatter exit); out of the mouthful any other way the catch is cut and the victim is let go
        Entity *v = victim_of(w, e);
        if (next == KB_N_DRINK || next == KB_N_SPIT) {
            if (v) brawl_ext(v)->ra_bit[0] |= 1u << 17;
        } else if (v) {
            brawl_change_status(w, v, 0x40);
            x->catch_victim = -1;
        }
        return true;
    }
    switch (status) {
    case KB_N_SWALLOW_PULL: case KB_N_SWALLOW:
        // ref: ftKirbyStatusUniqProcessSpecialNSwallow::exitStatus (0x81078C40): on into the mouthful (0x11B, 0x121) the victim gets the event 19 (Drink ->
        // Capture); out of it any other way the catch is cut (Catch.catchCut(0, 1)) and his body is back
        if (next == KB_N_SWALLOW || next == KB_N_EAT || next == KB_N_EAT_AIR) {
            Entity *v = victim_of(w, e);
            if (v && next != KB_N_SWALLOW && brawl_ext(v)->status == 0xD1) brawl_change_status(w, v, 0xD2);
        } else {
            Entity *v = victim_of(w, e);
            if (v) brawl_change_status(w, v, v->situation == SM_GROUND ? 0 : 14);
            x->catch_victim = -1;
            xlu(w, e, false);
        }
        return true;
    case KB_LW_STONE:
        x->hidden = 0;   // (StoneEnd's Visibility.setWhole(1), however the stone is left)
        return false;
    case KB_LW: {
        // (the sparkle is killed at once, Effect.kill(handle, 1, 1): Terminate Graphic Effect with its first boolean; probe: gone the tick the status ends)
        s32 t[3] = { 0x60008, 1, 1 };
        brawl_gfx_event(w, e, 0x11150000u, NULL, t, 3);
        return false;
    }
    case KB_S:   // ref: ftKirbyStatusUniqProcessHammer::exitStatus (0x81075480)
    case KB_LW_END:   // ref: ftKirbyStatusUniqProcessStoneEnd::exitStatus (0x81076550)
        fall_special_lag(x);
        return true;
    default: return false;
    }
}

// ref: ftKirbyStatusUniqProcessStoneStone::checkDamage (0x81076498): a hit is taken as damage and hitlag while the total stays under IC 4024
static bool kb_hold(World *w, Entity *e, s32 status, f32 damage)
{
    if (status >= 0x133) return brawl_kcopy_hold(w, e, status, damage);
    BrawlExt *x = brawl_ext(e);
    if (status != KB_LW_STONE) return false;
    x->ra_float[4] += damage;
    if (x->ra_float[4] >= icf(w, e, 4024)) return false;
    // (Damage.setDamageLock: the hit adds no percent; the armor path of brawl_hit.c adds it, taken back here; the probe's Kirby stays at 0%)
    e->fighter.percent -= damage;
    return true;
}

// ref: m96:b108 (Fighter::notifyEventChangeStatus): into the KO (189) or a taunt (268) the copy ability goes
static bool kb_init_common(World *w, Entity *e, s32 status)
{
    brawl_kirby_copy_status_changed(w, e, status);
    return brawl_kcopy_init_common(w, e, status);
}

static bool kb_link_event(World *w, Entity *g, Entity *v, s32 event) { return brawl_cext(g)->status >= 0x133 && brawl_kcopy_link_event(w, g, v, event); }

static bool kb_no_attacker_stop(s32 status) { return status >= 0x133 && brawl_kcopy_no_attacker_stop(status); }

static bool kb_fixpos_pre(World *w, Entity *e, s32 status) { return status >= 0x133 && brawl_kcopy_fixpos_pre(w, e, status); }
static bool kb_exec_stop(World *w, Entity *e, s32 status) { return status >= 0x133 && brawl_kcopy_exec_stop(w, e, status); }
static void kb_attack(World *w, Entity *e, s32 status) { if (status >= 0x133) brawl_kcopy_attack(w, e, status); }
static void kb_lr_changed(World *w, Entity *e, s32 status) { if (status >= 0x133) brawl_kcopy_lr_changed(w, e, status); }
static void kb_late(World *w, Entity *e, s32 status) { if (status >= 0x133) brawl_kcopy_late(w, e, status); }

const BrawlUniq kBrawlUniqKirby = { .kind = 0x05, .init = kb_init, .exec = kb_exec, .exit = kb_exit, .fixpos = kb_fixpos, .hold = kb_hold,
                                      .catch_status = kb_catch_status, .init_common = kb_init_common, .fixpos_pre = kb_fixpos_pre,
                                      .exec_stop = kb_exec_stop, .attack = kb_attack, .lr_changed = kb_lr_changed, .late = kb_late,
                                      .kinetic = brawl_kcopy_kinetic, .energy = brawl_kcopy_energy, .update = brawl_kcopy_update,
                                      .no_attacker_stop = kb_no_attacker_stop, .countered = brawl_kcopy_countered,
                                      .counter_sphere = brawl_kcopy_counter_sphere, .link_event = kb_link_event,
                                      .inhale_event = brawl_kcopy_inhale_event, .can_catch = brawl_kcopy_can_catch };
