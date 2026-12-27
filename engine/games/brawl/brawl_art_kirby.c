// brawl_art_kirby.c — Kirby's star (wnKirbyStarMissile, weapon kind 8, his article 2): the star a spat (or swallowed) fighter flies in, on the article
// framework of brawl_article.c. The moveset has no article struct for it (its data are the paramKirbyStarmissile section: 4.0 and 0.13 the spit's speed and
// its brake, 1.309 rad and 2.8 and 0.17 the swallow's angle, speed and brake; claim brawl.kirby.star), so the class here is all code: it is made by
// Kirby's Spit (SpecialNSpit) and Swallow (SpecialNDrink) with the victim linked to it (brawl_swallow.c: Swallowed_Thrown_Star holds the victim on its
// place). The probe: spit, x speed 4 braking by 0.13 a frame along the facing for IC 3391 (30) frames; swallow, 2.8 braking by 0.17 along 75 degrees
// up and backwards for IC 3392 (10) frames; its hitbox (12 damage, angle 70, size 2) is the same.
#include "brawl_article_int.h"

#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"
#include "brawl_uniq.h"

enum { KB_N_DRINK = 0x127, KB_N_SPIT = 0x128 };

bool brawl_kirby_code(u8 code) { return code == BRAWL_ARTC_KSTAR || code == BRAWL_ARTC_KCUTTER; }

// The star's constants (the section's floats; see above)
static const f32 kSpitSpeed = 4.0F, kSpitBrake = 0.13F, kSwallowAngle = 1.309F, kSwallowSpeed = 2.8F, kSwallowBrake = 0.17F;
// ... and the let-go ability's (the probe's item 8 of sp_kirby_copy_mario_taunt: x 0.67 a frame, y 2.67 less 0.1 a frame, 48 frames)
static const f32 kLoseSpeedX = 0.67F, kLoseSpeedY = 2.67F, kLoseBrake = 0.1F, kLoseScale = 1.2F;   // (paramKirbyStarmissile +0x28, +0x2c, +0x30, +0x38)
static const s32 kLoseLife = 48;
// The beam's constants (the probe): 19.04 ahead, speed 6, brake 0.31, life 23
static const f32 kBeamAhead = 19.04F, kBeamSpeed = 6.0F, kBeamBrake = 0.31F;
static const s32 kBeamLife = 23;

// Where it comes out: the probe's first place, 7 over Kirby's position and, spat, 7 in front of him (a swallowed one comes out over his middle)
static const f32 kStarUp = 7.0F, kStarAhead = 7.0F;

// ref: wnKirbyStarMissile::activate: made by Kirby's Spit / Drink at the hand-over frame
void brawl_kirby_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_KCUTTER) {
        // ref: wnKirbyFinalCutter::activate: made at the landing, 19.04 ahead of Kirby on the floor, still for its first frame (the probe's speed 0), then
        // 6 along his facing braking by 0.31 a frame for 23 frames (claim brawl.kirby.cutter-beam)
        a->posture.facing = owner->posture.facing;
        a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + (f32)owner->posture.facing * kBeamAhead, owner->posture.pos.y, 0.0F);
        x->speed[0] = x->speed[1] = 0.0F;
        x->la_int[3] = x->la_int[4] = kBeamLife;   // (Int_Init_Life too: a reflect restarts the life at it x the reflector's life multiplier, 11 for Fox's)
        x->la_int[5] = 0;
        x->ground = 1;
        x->visible = 1;
        *motion0 = 0;
        *status0 = 0;
        return;
    }
    if (brawl_cext(owner)->status != KB_N_DRINK && brawl_cext(owner)->status != KB_N_SPIT) {
        // ref: m96:b8a4 / m96:27e3c (activate, kind 2): the star of a copy ability let go (m96:d5c4 on a taunt or a hit): IC 4009 (3) over
        // Kirby's node 0 (his place, scaled), forward at the section's +0x28 (0.67) and up at the action's control energy (+0x2c, 2.67) braking by
        // 0.1 a frame, for its +0x48 frames (48); straight into status 1 (no hitbox; the model spins on node 1). The probe: sp_kirby_copy_mario_taunt's
        // item 8 (claim brawl.kirby.copy-star). (LA-Basic 75, the star's kind, is not kept: any star made outside the Spit and the Drink is this one)
        f32 lr = (f32)owner->posture.facing;
        a->posture.facing = owner->posture.facing;
        a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y + brawl_ic_basic_f(w, owner, 4009) * (brawl_cext(owner)->post_scale != 0.0F ? brawl_cext(owner)->post_scale : 1.0F), 0.0F);
        x->speed[0] = lr * kLoseSpeedX;
        x->speed[1] = 0.0F;
        x->la_float[2] = kLoseSpeedY;   // (the rise is the control energy's, apart from the motion energy's speed: the probe's vel is x alone)
        x->la_int[0] = kLoseLife;
        x->ra_int[0] = 2;
        x->scale = kLoseScale;   // (Posture.setScale(+0x38): drawn 1.2 times)
        *motion0 = 1;   // (the probe's motion kind 1)
        *status0 = 1;
        x->visible = 1;
        return;
    }
    bool swallow = brawl_cext(owner)->status == KB_N_DRINK;
    // the star's damage rises with the fighter in it (measured off 35 fighters' swallows and one spit, tests/brawl/sp_kirby_copy_*; the rule behind is not known: claim
    // brawl.kirby.star-damage); 12 (Fox's) for a fighter not measured
    {
        static const struct { s8 kind; u8 dmg; } kStar[] = {
            { 0x00, 15 }, { 0x01, 18 }, { 0x02, 16 }, { 0x03, 17 }, { 0x04, 16 }, { 0x06, 12 }, { 0x07, 12 }, { 0x08, 15 }, { 0x09, 16 }, { 0x0A, 14 }, { 0x0B, 18 },
            { 0x0C, 14 }, { 0x0D, 13 }, { 0x0E, 13 }, { 0x0F, 14 }, { 0x10, 14 }, { 0x11, 13 }, { 0x12, 11 }, { 0x13, 12 }, { 0x14, 17 }, { 0x15, 16 }, { 0x16, 12 },
            { 0x17, 14 }, { 0x18, 12 }, { 0x19, 13 }, { 0x1A, 14 }, { 0x1B, 14 }, { 0x20, 18 }, { 0x21, 15 }, { 0x22, 16 }, { 0x23, 16 }, { 0x25, 9 }, { 0x29, 14 },
            { 0x2C, 16 }, { 0x2E, 17 }, { 0x2F, 15 },
        };
        s32 vi = brawl_cext(owner)->catch_victim;
        if (vi >= 0 && vi < w->nentities && w->entities[vi].kind == SM_KIND_FIGHTER && w->entities[vi].game == SM_GAME_BRAWL) {
            s32 vk = brawl_char(w, &w->entities[vi])->base.kind;
            for (u32 i = 0; i < SM_ARRAY_COUNT(kStar); i++)
                if (kStar[i].kind == vk) x->la_float[4] = (f32)kStar[i].dmg;
        }
    }
    f32 lr = (f32)owner->posture.facing;
    a->posture.facing = owner->posture.facing;
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + (swallow ? 0.0F : lr * kStarAhead), owner->posture.pos.y + kStarUp, 0.0F);
    f32 s, c;
    if (swallow) {
        brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(kSwallowAngle * (180.0F / 3.14159265F)), &s, &c);
        x->la_float[0] = kSwallowSpeed;
        x->la_float[1] = -lr * c;   // (backwards)
        x->la_float[2] = s;
        x->la_float[3] = kSwallowBrake;
        x->la_int[0] = (s32)brawl_ic_basic_f(w, owner, 3392);
    } else {
        x->la_float[0] = kSpitSpeed;
        x->la_float[1] = lr;
        x->la_float[2] = 0.0F;
        x->la_float[3] = kSpitBrake;
        x->la_int[0] = (s32)brawl_ic_basic_f(w, owner, 3391);
    }
    x->speed[0] = x->la_float[0] * x->la_float[1];
    x->speed[1] = x->la_float[0] * x->la_float[2];
    x->ra_int[0] = swallow;
    *motion0 = 0;
    *status0 = 0;
    x->visible = 1;
}

// The star's step: the speed brakes along its direction, then it moves; the life counts down and ends it
void brawl_kirby_act(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_KCUTTER) {
        // the first update sets the speed, the following brake it toward rest; the second update shrinks and strengthens the hitbox
        f32 lr = (f32)a->posture.facing;
        if (x->la_int[5] == 0) {
            x->speed[0] = lr * kBeamSpeed;
        } else {
            f32 v = x->speed[0] * lr - kBeamBrake;
            x->speed[0] = (v > 0.0F ? v : 0.0F) * lr;
        }
        if (x->la_int[5] == 1) {
            Hitbox *hb = &a->hit.hb[0];
            hb->damage = 6.0F;
            hb->radius = 3.84F;
            hb->angle = 361;
            hb->kbg = 30.0F;
            hb->bkb = 60.0F;
            hb->wkb = 0.0F;
        }
        x->la_int[5]++;
        if (--x->la_int[4] <= 0) x->remove = 1;
        return;
    }
    if (x->code != BRAWL_ARTC_KSTAR) return;
    if (x->ra_int[0] == 2) {   // (the let-go ability's star: its y speed brakes, no floor)
        x->la_float[2] -= kLoseBrake;
        if (--x->la_int[0] <= 0) x->remove = 1;
        return;
    }
    f32 m =x->la_float[0] - x->la_float[3];
    x->la_float[0] = m > 0.0F ? m : 0.0F;
    x->speed[0] = x->la_float[0] * x->la_float[1];
    x->speed[1] = x->la_float[0] * x->la_float[2];
    if (--x->la_int[0] <= 0) x->remove = 1;
}

bool brawl_kirby_move(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_KSTAR && x->code != BRAWL_ARTC_KCUTTER) return false;
    a->posture.pos.x += x->speed[0];
    f32 rise = x->code == BRAWL_ARTC_KSTAR && x->ra_int[0] == 2 ? x->la_float[2] : 0.0F;   // (the let-go star's control energy)
    a->posture.pos.y += x->speed[1] + rise;
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// The star's action 0 (made by the fixed status change after the start): its hitbox, 12 damage at 70 with 70 growth and 70 base, size 2 on its own
// frame (the probe's hitbox bone is 1: the article's top node)
void brawl_kirby_status(World *w, Entity *a, s32 status)
{
    if (status != 0) return;
    if (brawl_art(a)->code == BRAWL_ARTC_KCUTTER) {
        // 5 damage at 70 (100 growth, set knockback 120, fire), size 5, 5.6 up and behind the beam
        brawl_art_hitbox(w, a, 0, 5.0F, 70, 100.0F, 0.0F, 120.0F, 5.0F, v3(0.0F, 5.6F, -5.6F), SM_HBF_GROUND | SM_HBF_AIR | SM_HBF_REFLECTABLE | SM_HBF_ABSORBABLE, 1u << 22, 2);
        a->hit.hb[0].bone = 1;
        return;
    }
    brawl_art_hitbox(w, a, 0, brawl_art(a)->la_float[4] > 0.0F ? brawl_art(a)->la_float[4] : 12.0F, 70, 70.0F, 70.0F, 0.0F, 2.0F, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND | SM_HBF_AIR | SM_HBF_CLANK | SM_HBF_REFLECTABLE, 1u << 22, 0);
    a->hit.hb[0].bone = 1;
}

// --- the Olimar ability's Pikmin (wnKirbyPikmin, weapon kind 150; claim brawl.kirby.copy-pikmin) --------------------------------------------------------------
// Kirby's SpecialN (status 0x1A5, his own moveset's action and subaction 734; the air one, 735, makes nothing) generates article 13, which the Olimar
// transactor starts (ftPikminTransactor::activeArticle 0x80A6B5E4 for article 13): the colour from getPikminVariation with Kirby's pikminPullOutParam
// weights (as Olimar's: 1 1 1 0.5 0.4; LA-Basic 64 / 65 of Kirby), Kirby's RA-Float 4 = the param's rate (+4), and wnKirbyPikmin::activate IC 4242 (3)
// ahead of him on his feet, still (status 0). Its action 0 plays the pluck (subaction 0, 4 frames) and hangs it on Kirby's node 440 (RHaveN) with
// subaction 1; Kirby's subaction frame 23 shoots it (10 09 13: ftPikminTransactor::shootArticle 0x80A6B7A4 -> wnKirbyPikmin::shoot): status 1 at IC 4244
// (9) ahead and IC 4245 (1) up, the motion energy from the colour's record (Kirby's data header word 92 +0x70, 28 bytes: gravity, fall limit, x speed,
// its limit, y speed, the landing's brake and its limit), the colour's hitbox in its subaction 2 (2 / 3 damage). Action 1 goes to 2 on the ground
// (notifyEventChangeStatus(2): only the x speed, braking by the record's +0x14), whose script ends it.
enum { KPIK_WAIT = 0, KPIK_FLY = 1, KPIK_LAND = 2 };
#define KPIK_RADIUS 2.0F   // (the floor test's: its hitbox size; not seen in the probe, which never lands one)

s32 brawl_kpik_variation(World *w, Entity *o)
{
    // ref: ftPikminTransactor::getPikminVariation (0x80A6B864) with Kirby's pikminPullOutParam (+8: the weights, the same as Olimar's)
    static const f32 kW[5] = { 1.0F, 1.0F, 1.0F, 0.5F, 0.4F };
    BrawlExt *xo = brawl_ext(o);
    f32 v[5], total = 0.0F;
    for (int i = 0; i < 5; i++) {
        v[i] = i == xo->la_int[64] ? 0.0F : i == xo->la_int[65] ? kW[i] * 0.5F : kW[i];
        total += v[i];
    }
    s32 r = xo->la_int[64];
    if (total > 0.0F) {
        f32 t = brawl_randf(w, o, "kirby_pikmin_variation");
        f32 pick = total * t;
        if (pick == 0.0F) pick = pick * t + 1e-07F;
        f32 acc = 0.0F;
        for (r = 0;; r++) {
            if (r >= 5) {
                r = (s32)rng_gameplay(w, entity_index(w, o), "kirby_pikmin_variation_any", 5);
                break;
            }
            if (pick <= acc + v[r]) break;
            acc += v[r];
        }
    }
    xo->la_int[65] = xo->la_int[64];
    xo->la_int[64] = r;
    return r;
}

void brawl_kpik_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    brawl_ext(owner)->ra_float[4] = 1.0F;   // (the pull-out param's rate: Kirby's subaction's Frame Speed Modifier RA-Float 4)
    x->la_int[5] = (s32)x->ftype - (BRAWL_KC_ART_PIKMIN - 13);   // the colour (the def is art[BRAWL_KC_ART_PIKMIN + colour])
    x->ra_float[0] = 1.0F;   // (activate's rate: its subaction 0's Frame Speed Modifier RA-Float 0)
    f32 lr = (f32)owner->posture.facing;
    a->posture.facing = owner->posture.facing;
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + lr * brawl_ic_basic_f(w, owner, 4242), owner->posture.pos.y + brawl_ic_basic_f(w, owner, 4243), 0.0F);
    x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = x->gspeed = 0.0F;
    x->ground = 0;
    *motion0 = -1;
    *status0 = KPIK_WAIT;
}

void brawl_kpik_shoot(World *w, Entity *owner, u32 index)
{
    Entity *a = brawl_owner_article(w, owner, index);
    if (!a || brawl_cart(a)->code != BRAWL_ARTC_KPIKMIN) return;
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 lr = (f32)owner->posture.facing;
    brawl_art_change_status(w, a, KPIK_FLY);
    a->posture.facing = owner->posture.facing;
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + lr * brawl_ic_basic_f(w, owner, 4244), owner->posture.pos.y + brawl_ic_basic_f(w, owner, 4245), 0.0F);
    const f32 *t = d && d->npf >= 7 ? d->pf : NULL;
    x->speed[0] = t ? t[2] * lr : 0.0F;
    x->speed[1] = t ? t[4] : 0.0F;
    x->accel[1] = t ? -t[0] : 0.0F;
    x->gspeed = t ? t[1] : 0.0F;   // the fall limit
    x->detached = 1;   // (shot: no longer the article Kirby's exit script removes, Remove Article 13, nor the next pluck's)
}

void brawl_kpik_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_KPIKMIN || status != KPIK_LAND) return;
    const BrawlArticleDef *d = brawl_art_def(w, a);
    x->speed[1] = x->accel[1] = 0.0F;
    x->accel[0] = d && d->npf >= 7 ? d->pf[5] : 0.0F;   // (the brake, against the x speed)
}

bool brawl_kpik_move(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_KPIKMIN) return false;
    if (x->status == KPIK_FLY) {
        x->speed[1] += x->accel[1];
        if (x->speed[1] < -x->gspeed) x->speed[1] = -x->gspeed;
        if (x->speed[1] > x->gspeed) x->speed[1] = x->gspeed;   // (the limit holds both ways: the probe's yellow Pikmin, 1.6 less 0.07, flies up at 1.5)
    } else if (x->status == KPIK_LAND) {
        f32 s = sm_absf(x->speed[0]) - x->accel[0];
        x->speed[0] = s > 0.0F ? (x->speed[0] < 0.0F ? -s : s) : 0.0F;
    }
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// The floor under it in flight (requirement 0x03: action 1 goes to 2)
void brawl_kpik_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_KPIKMIN || x->status != KPIK_FLY || x->speed[1] > 0.0F) return;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, at;
    s32 line;
    if (env_line_sweep(w, SM_LINE_FLOOR, from, (Vec2){ a->posture.pos.x, a->posture.pos.y - KPIK_RADIUS }, &at, &line)) {
        a->posture.pos.y = at.y + KPIK_RADIUS;
        x->ground = 1;
    }
}
