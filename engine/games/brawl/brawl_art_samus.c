// brawl_art_samus.c — Samus's weapons (wnSamusCShot, wnSamusBomb, wnSamusMissile, wnSamusSuperMissile; ft_samus.rel / sora_melee.rel), on the
// article framework of brawl_article.c. The articles' statuses and motions are the moveset's (PSA: brawl_article.c runs them); what is native
// here is each class's activate / toShoot, its energies, its uniq process (initStatus, execFixPos) and its map contact. Read with
// tools/brawl_lift.py from a RAM dump (docs/porting/brawl.md step 4); probe scenarios tests/brawl/sp_samus_*. Claims brawl.samus.*.
//
// Article indexes (the game's list; claim brawl.samus.articles): 0 the Charge Shot (wn kind 83), 1 the Bomb (84), 2 the homing Missile (85),
// 6 the Super Missile (89), 7 the Grapple Beam (brawl_article.c); 3..5 are the Final Smash's.
#include "brawl_article_int.h"

#include <stdio.h>
#include <string.h>

#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "brawl_uniq.h"
#include "sm_env.h"

bool brawl_samus_code(u8 c) { return c >= BRAWL_ARTC_SCSHOT && c <= BRAWL_ARTC_SSMISSILE; }

static f32 pf(const BrawlArticleDef *d, u32 k) { return d && k < d->npf ? d->pf[k] : 0.0F; }
static s32 pint(const BrawlArticleDef *d, u32 k) { return d && k < d->npi ? d->pi[k] : 0; }

static f32 vlen(f32 a, f32 b)
{
    f32 s = a * a + b * b;
    return s <= 1.17549435e-38F ? 0.0F : s * brawl_rsqrtf(s);
}

// The owner's node in the world (the pose of this update) plus an offset in the node's own axes.
static bool owner_node(World *w, Entity *o, s32 node, Vec3 off, Vec3 *out)
{
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, o, m);
    if (node < 0 || (u32)node >= nb) return false;
    *out = mat43_apply(&m[node], off);
    return true;
}

// --- energies -------------------------------------------------------------------------------------------------------------------
// The articles' energies as in brawl_art_pk.c: id 0 a soKineticEnergyNormal (the "motion"), id 2 a wnKineticEnergyGravity (x->gy: speed,
// acceleration, fall limit).
static void energy_update(BrawlArtExt *x)
{
    if (x->en_on & 1u) brawl_energy_normal_update(&x->mo);
    if (x->en_on & 4u) {
        f32 v = x->gy[0] + x->gy[1];
        if (v < 0.0F && x->gy[2] > 0.0F && sm_absf(v) > sm_absf(x->gy[2])) v = -x->gy[2];
        x->gy[0] = v;
    }
}

static void energy_sync(Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->speed[0] = (x->en_on & 1u) ? x->mo.speed[0] : 0.0F;
    x->speed[1] = (x->en_on & 1u) ? x->mo.speed[1] : 0.0F;
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
}

static void advance(Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    f32 dx = (x->en_on & 1u) ? x->mo.speed[0] : 0.0F, dy = ((x->en_on & 1u) ? x->mo.speed[1] : 0.0F) + ((x->en_on & 4u) ? x->gy[0] : 0.0F);
    a->posture.pos.x += dx;
    a->posture.pos.y += dy;
    energy_sync(a);
}

// --- map contact ------------------------------------------------------------------------------------------------------------------

// A circle of radius r moving from pos_prev to pos against the stage: pushed out of what it crosses; the floor's normal is kept.
static bool circle_sweep(World *w, Entity *a, f32 r, bool *floor)
{
    BrawlArtExt *x = brawl_art(a);
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, to = { a->posture.pos.x, a->posture.pos.y }, at;
    s32 line;
    bool any = false;
    if (floor) *floor = false;
    x->touch_n[0] = 0.0F, x->touch_n[1] = 1.0F;
    if (to.y < from.y && env_line_sweep(w, SM_LINE_FLOOR, (Vec2){ from.x, from.y - r }, (Vec2){ to.x, to.y - r }, &at, &line)) {
        a->posture.pos.y = at.y + r + 0.01F;
        any = true;
        if (floor) *floor = true;
        Vec2 n = { 0.0F, 1.0F };
        f32 dist;
        if (env_line_project(w, line, (Vec2){ a->posture.pos.x, a->posture.pos.y - r }, &dist, &n)) x->touch_n[0] = n.x, x->touch_n[1] = n.y;
    }
    if (to.y > from.y && env_line_sweep(w, SM_LINE_CEIL, (Vec2){ from.x, from.y + r }, (Vec2){ to.x, to.y + r }, &at, &line)) {
        a->posture.pos.y = at.y - r - 0.01F;
        any = true;
        x->touch_n[0] = 0.0F, x->touch_n[1] = -1.0F;
    }
    if (to.x > from.x && env_line_sweep(w, SM_LINE_LWALL, (Vec2){ from.x + r, from.y }, (Vec2){ to.x + r, to.y }, &at, &line)) {
        a->posture.pos.x = at.x - r - 0.01F;
        any = true;
        x->touch_n[0] = -1.0F, x->touch_n[1] = 0.0F;
    }
    if (to.x < from.x && env_line_sweep(w, SM_LINE_RWALL, (Vec2){ from.x - r, from.y }, (Vec2){ to.x - r, to.y }, &at, &line)) {
        a->posture.pos.x = at.x + r + 0.01F;
        any = true;
        x->touch_n[0] = 1.0F, x->touch_n[1] = 0.0F;
    }
    return any;
}

// --- start (Weapon::activate and the owner's activeArticle / toShoot) ---------------------------------------------------------

void brawl_samus_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    (void)w;
    *motion0 = 0;
    *status0 = 0;
    x->scale = 1.0F;
    x->detached = x->code != BRAWL_ARTC_SCSHOT;
    memset(&x->mo, 0, sizeof x->mo);
    x->mo.limit[0] = x->mo.limit[1] = -1.0F;
    x->mo.stable[0] = x->mo.stable[1] = -1.0F;
    x->gy[0] = x->gy[1] = x->gy[2] = 0.0F;
    x->en_on = 0;
    switch (x->code) {
    case BRAWL_ARTC_SCSHOT:
        // ref: wnSamusCShot::activate (0x80A09FF0): LA-Float 1 (the charge) 0, LA-Basic 6 (the effect) 0; no body until it is shot (the probe:
        // position and lr 0), held on the arm cannon by a model constraint
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.facing = 0;
        x->la_float[1] = 0.0F;
        x->la_int[6] = 0;
        x->la_int[7] = 0;
        break;
    case BRAWL_ARTC_SBOMB: {
        // ref: wnSamusBomb::activate (0x809F3AE4) and toShoot (0x809F4004): the motion energy at rest, the weapon gravity's speed the
        // constants' +0x18 (0.5, up) with an acceleration of -pf 1 and the fall limit pf 2; made on the owner's node 0 (the probe: 2 over it)
        Vec3 p = owner->posture.pos;
        owner_node(w, owner, 0, v3(0.0F, 0.0F, 0.0F), &p);
        a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y + 2.0F, 0.0F);
        a->posture.facing = owner->posture.facing;
        x->gy[0] = pf(d, 3);
        x->gy[1] = -pf(d, 1);
        x->gy[2] = pf(d, 2);
        x->en_on = 1u | 4u;
        break;
    }
    case BRAWL_ARTC_SMISSILE:
    case BRAWL_ARTC_SSMISSILE: {
        // ref: wnSamusMissile::toShoot (0x809F83F0): the node 0's place plus the offset times lr; its heading LA-Float 1 (0 facing right, pi left)
        // (the arm cannon's node 43 with the offset of the data header's word 23 (a bone, then -7.266, -0.08, 0.08), and 1.0 ahead of it: the
        // probe's place to 1e-4 over the ground and air, homing and super; claim brawl.samus.missile-place)
        Vec3 p = owner->posture.pos;
        owner_node(w, owner, 43, v3(-7.265999794F, -0.07999999821F, 0.07999999821F), &p);
        f32 lr = (f32)owner->posture.facing;
        a->posture.pos = a->posture.pos_prev = v3(p.x + lr * 1.0F, p.y, 0.0F);
        a->posture.facing = owner->posture.facing;
        x->la_float[1] = lr > 0.0F ? 0.0F : BRAWL_PI;
        break;
    }
    default:
        break;
    }
    energy_sync(a);
}

// The Charge Shot leaves the arm cannon (ref: wnSamusCShot::toShoot 0x80A0A44C): the node's place, the owner's lr, the status by the charge
// (0..6 -> 1..7, more -> 8); LA-Float 1 is the charge over its top.
void brawl_samus_shoot(World *w, Entity *owner, u32 index, s32 charge, s32 top)
{
    Entity *a = brawl_owner_article(w, owner, index);
    if (!a || !brawl_samus_code(brawl_art(a)->code) || brawl_art(a)->code != BRAWL_ARTC_SCSHOT) return;
    BrawlArtExt *x = brawl_art(a);
    Vec3 p = owner->posture.pos;
    // (LA-Basic 7 is the owner's ftKind, 3 for Samus: the offset -8 on the node, the probe's place to 1e-3)
    // (Kirby's copy: the cannon is on his right hand's end, bone 39 RHandE, at its origin; the probe's shot to 1e-6; claim brawl.kirby.copy-samus-cannon)
    if (brawl_char(w, owner)->base.kind == 0x05) owner_node(w, owner, 39, v3(0.0F, 0.0F, 0.0F), &p);
    else owner_node(w, owner, 43, v3(-8.0F, 0.0F, 0.0F), &p);
    a->posture.pos = a->posture.pos_prev = v3(p.x, p.y, 0.0F);
    a->posture.facing = owner->posture.facing;
    x->detached = 1;
    x->la_float[1] = top > 0 ? (f32)charge / (f32)top : 0.0F;
    brawl_art_change_status(w, a, charge <= 6 ? charge + 1 : 8);
    // (the loop that counts the life down ran once in the status change and runs again in this frame's fix position: the probe's shot counts
    // its life from the next frame, 70 of them, so the first of the two is not taken off)
    x->la_int[5] = pint(brawl_art_def(w, a), 0);
}

// Samus's article status changes (after the common bookkeeping, before the entry script runs)
void brawl_samus_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    Entity *o = article_owner(w, a);
    f32 lr = (f32)a->posture.facing;
    // ref: wnSamusCShotStatusUniqProcess::initStatus (0x80A0AA6C) asks for ef_samus 3 (the shot's glow) on the article when it is made: the one
    // effect lasts through the hold and the flight (claim brawl.samus.charge-effects); the Super Missile's script asks for its trail twice (the
    // game's trace has two requests)
    if (x->code == BRAWL_ARTC_SCSHOT && status == 0)
        brawl_art_effect(w, a, (4u << 16) | 3u, 0, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, true, false);
    if (x->code == BRAWL_ARTC_SSMISSILE && status == 0)
        brawl_art_effect(w, a, (4u << 16) | 7u, 0, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, true, true);
    switch (x->code) {
    case BRAWL_ARTC_SCSHOT:
        if (status == 0) {
            x->la_int[5] = pint(d, 0);   // ref: wnSamusCShotStatusUniqProcess::initStatus (0x80A0A964): LA-Basic 5 the life
        } else if (status >= 1 && status <= 8) {
            // the speed from the charge (pf 1 .. pf 2) along the constants' angle (pf 0), the lr's; nothing else moves it
            f32 sp = pf(d, 1) + x->la_float[1] * (pf(d, 2) - pf(d, 1)), s, c;
            brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(pf(d, 0)), &s, &c);
            memset(&x->mo, 0, sizeof x->mo);
            x->mo.speed[0] = lr * (sp * c);
            x->mo.speed[1] = sp * s;
            x->mo.stable[0] = x->mo.stable[1] = x->mo.limit[0] = x->mo.limit[1] = 3.4028235e+38F;
            x->en_on = 1u;
            energy_sync(a);
        }
        break;
    case BRAWL_ARTC_SMISSILE:
        if (status == 0) {
            // ref: wnSamusMissileStatusUniqProcess::initStatus (0x809F8C30): the motion energy at pf 0 x lr, LA-Basic 6 (the homing frame) 0, 5 the life
            memset(&x->mo, 0, sizeof x->mo);
            x->mo.speed[0] = pf(d, 0) * lr;
            x->mo.limit[0] = x->mo.limit[1] = x->mo.stable[0] = x->mo.stable[1] = -1.0F;
            x->en_on = 1u;
            x->la_int[6] = 0;
            x->la_int[5] = pint(d, 1);
            energy_sync(a);
        } else {
            x->en_on = 0;
            energy_sync(a);
        }
        break;
    case BRAWL_ARTC_SSMISSILE:
        if (status == 0) {
            // ref: wnSamusSuperMissileStatusUniqProcess::initStatus (0x809FB17C): the motion energy at pf 0 x lr, its stable speed pf 2 x lr
            memset(&x->mo, 0, sizeof x->mo);
            x->mo.speed[0] = pf(d, 0) * lr;
            x->mo.stable[0] = pf(d, 2) * lr;
            x->mo.stable[1] = 0.0F;
            x->mo.limit[0] = x->mo.limit[1] = -1.0F;
            x->en_on = 1u;
            x->la_int[6] = 0;
            x->la_int[5] = pint(d, 1);
            energy_sync(a);
        } else {
            x->en_on = 0;
            energy_sync(a);
        }
        break;
    case BRAWL_ARTC_SBOMB:
        if (status == 0) {
            x->la_int[5] = pint(d, 0);   // ref: wnSamusBombStatusUniqProcess::initStatus (0x809F6570): LA-Basic 5 the timer
        } else {
            x->en_on = 0;   // the blast: the energies off, no body, no ground
            x->ground = 0;
            x->touch_floor = 0;
            energy_sync(a);
        }
        break;
    default:
        break;
    }
    (void)o;
}

// --- per frame -----------------------------------------------------------------------------------------------------------------

// The target of a homing missile (ref: ftManager::searchNearFighter 0x80817414): the nearest fighter of another team, alive, ahead of the
// missile's x (by its lr), by the squared distance to its HipN.
static bool homing_target(World *w, Entity *a, Vec2 *out)
{
    f32 lr = (f32)a->posture.facing, best = 3.4028235e+38F;
    bool found = false;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *v = &w->entities[i];
        if (v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_BRAWL || i == a->art.credit) continue;
        if (brawl_cext(v)->sit_special == 5) continue;
        const BrawlChar *c = brawl_char(w, v);
        Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose(w, (Entity *)v, m);
        if (c->hipn < 0 || (u32)c->hipn >= nb) continue;
        Vec3 hp = mat43_apply(&m[c->hipn], v3(0.0F, 0.0F, 0.0F));
        if (lr < 0.0F && !(hp.x <= a->posture.pos.x)) continue;
        if (lr > 0.0F && !(hp.x >= a->posture.pos.x)) continue;
        f32 dx = hp.x - a->posture.pos.x, dy = hp.y - a->posture.pos.y, d2 = dx * dx + dy * dy;
        if (d2 < best) best = d2, *out = (Vec2){ hp.x, hp.y }, found = true;
    }
    return found;
}

// ref: wnSamusMissileStatusUniqProcess::execFixPosCounter (0x809F8E00): for the first pf-int-2 frames (LA-Basic 6 counts) the heading
// (LA-Float 1, radians) turns toward the nearest fighter by pf 3 a frame (the sign by which side of the heading the target is on), kept within
// pf 4 of the facing, unless it is already within pf 5 of it, and the speed is pf 0 along the heading; after that the speed is cut by pf 1
// each frame while it is over pf 2.
static void missile_fixpos(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->status != 0) return;
    if (x->la_int[6] <= pint(d, 2)) {
        f32 lr = (f32)a->posture.facing, f31 = x->la_float[1];
        f32 vx = x->mo.speed[0], vy = x->mo.speed[1], l = vlen(vx, vy);
        Vec2 dir = { 1.0F, 0.0F };
        if (l > 0.0F) {
            f32 r = brawl_rsqrtf(vx * vx + vy * vy);
            dir = (Vec2){ vx * r, vy * r };
        }
        Vec2 tgt;
        if (!homing_target(w, a, &tgt)) tgt = (Vec2){ a->posture.pos.x + dir.x, a->posture.pos.y + dir.y };
        Vec2 to = { tgt.x - a->posture.pos.x, tgt.y - a->posture.pos.y };
        f32 tl = to.x * to.x + to.y * to.y;
        if (tl > 1.17549435e-38F) {
            f32 r = brawl_rsqrtf(tl);
            to.x *= r, to.y *= r;
        }
        f32 dot = dir.x * to.x + dir.y * to.y;
        dot = dot > 1.0F ? 1.0F : dot < -1.0F ? -1.0F : dot;
        f32 ang = brawl_acosf(dot);
        if (!(ang < pf(d, 5))) {
            f32 dy = to.y - dir.y;
            if (dy > 0.001F) f31 -= pf(d, 3) * lr;
            else if (dy < 0.001F) f31 += pf(d, 3) * lr;
            if (lr > 0.0F) {
                if (sm_absf(f31) > pf(d, 4)) f31 = f31 > 0.0F ? pf(d, 4) : -pf(d, 4);
            } else {
                f32 g = f31 - BRAWL_PI;
                if (sm_absf(g) > pf(d, 4)) f31 = BRAWL_PI + (g > 0.0F ? pf(d, 4) : -pf(d, 4));
            }
            x->la_float[1] = f31;
        }
        f32 s, c;
        brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(-x->la_float[1]), &s, &c);
        x->mo.speed[0] = pf(d, 0) * c;
        x->mo.speed[1] = pf(d, 0) * s;
        x->la_int[6]++;
    } else {
        f32 l = vlen(x->mo.speed[0], x->mo.speed[1]);
        if (l > pf(d, 2)) {
            x->mo.speed[0] *= pf(d, 1);
            x->mo.speed[1] *= pf(d, 1);
        }
    }
    energy_sync(a);
}

// ref: wnSamusSuperMissileStatusUniqProcess::execFixPosCounter (0x809FB358): LA-Basic 6 counts the frames to pf-int-2 (10); on the last the
// motion energy's acceleration becomes pf 1 along the heading (the speed has no cap but its stable value, which does not brake)
static void smissile_fixpos(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    (void)w;
    if (x->status != 0) return;
    if (x->la_int[6] <= pint(d, 2)) {
        if (x->la_int[6] == pint(d, 2)) {
            f32 l = vlen(x->mo.speed[0], x->mo.speed[1]);
            if (l > 1e-05F) {
                f32 r = brawl_rsqrtf(x->mo.speed[0] * x->mo.speed[0] + x->mo.speed[1] * x->mo.speed[1]);
                x->mo.accel[0] = x->mo.speed[0] * r * pf(d, 1);
                x->mo.accel[1] = x->mo.speed[1] * r * pf(d, 1);
            }
        }
        x->la_int[6]++;
    }
}

bool brawl_samus_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    (void)w;
    a->posture.pos_prev = a->posture.pos;
    switch (x->code) {
    case BRAWL_ARTC_SCSHOT:
        if (x->status >= 1) {
            energy_update(x);
            advance(a);
        }
        return true;
    case BRAWL_ARTC_SMISSILE:
    case BRAWL_ARTC_SSMISSILE:
    case BRAWL_ARTC_SBOMB:
        energy_update(x);
        advance(a);
        return true;
    default:
        return false;
    }
}

// ref: wnSamusBomb::notifyEventAnimCmd (0x809F4220, type 6: the ground module's touch): its speed (the motion energy's x, the weapon
// gravity's y) slower than pf 5 (0.2) on the ground stops it; else it is mirrored in the touched surface's normal and kept pf 4 (0.6) of
// it (x on the motion energy, y on the gravity), unless the mirrored direction runs along the surface. Claim brawl.samus.bomb-bounce.
static void bomb_bounce(Entity *a, const BrawlArticleDef *d)
{
    BrawlArtExt *x = brawl_art(a);
    f32 vx = x->mo.speed[0], vy = x->gy[0] + x->mo.speed[1];
    if (vlen(vx, vy) < pf(d, 5)) {
        if (x->touch_floor) {
            x->mo.speed[0] = x->mo.speed[1] = 0.0F;
            x->gy[0] = 0.0F;
            x->en_on &= ~4u;
        }
        return;
    }
    f32 nx = x->touch_n[0], ny = x->touch_n[1], dot = nx * vx + ny * vy;
    f32 rx = vx - nx * 2.0F * dot, ry = vy - ny * 2.0F * dot;
    f32 l = vlen(rx, ry);
    f32 ux = l > 0.0F ? rx / l : 0.0F, uy = l > 0.0F ? ry / l : 0.0F;
    if (sm_absf(nx * ux + ny * uy) > 0.0001F) {
        x->mo.speed[0] = rx * pf(d, 4);
        x->mo.speed[1] = 0.0F;
        x->gy[0] = ry * pf(d, 4);
    }
}

// The map: requirement 0x0C (the touch) and the position pushed out by the shape's radius
void brawl_samus_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    bool floor = false;
    x->stage = 0;
    switch (x->code) {
    case BRAWL_ARTC_SCSHOT:
        if (x->status >= 1) x->stage = circle_sweep(w, a, pf(d, 7), &floor);
        break;
    case BRAWL_ARTC_SMISSILE:
        if (x->status == 0) x->stage = circle_sweep(w, a, pf(d, 6), &floor);
        break;
    case BRAWL_ARTC_SSMISSILE:
        if (x->status == 0) x->stage = circle_sweep(w, a, pf(d, 3), &floor);
        break;
    case BRAWL_ARTC_SBOMB:
        if (x->status == 0) {
            x->stage = circle_sweep(w, a, pf(d, 6), &floor);
            x->touch_floor = floor;
            x->ground = floor;
            if (x->stage) bomb_bounce(a, d);
        }
        break;
    default:
        break;
    }
}

// The uniq process's fix position (before the article's scripts)
void brawl_samus_fixpos(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    switch (x->code) {
    case BRAWL_ARTC_SMISSILE: missile_fixpos(w, a); break;
    case BRAWL_ARTC_SSMISSILE: smissile_fixpos(w, a); break;
    default: break;
    }
}

// ref: Weapon::notifyEventCollisionAttack (0x808E537C, the shield kind), wnSamusSuperMissile::notifyEventCollisionAttackCheck (0x809FAC58),
// Weapon::hop (0x808E5828) and wnSamusSuperMissile::hop (0x809FAEDC): a Super Missile flying straight (status 0) that meets a shield part
// glancingly goes on, its speed mirrored in the direction from the part's centre to the contact, instead of bursting. The contact is the
// hitbox's sweep start pushed its radius along the sweep (the probe's Ike counter contact, xr_samus_smissile__ike_counter 335); the hop
// needs that direction within 135 degrees of the attack's motion (Vec2f::angle, compared here by its cosine). The speed alone turns; the
// acceleration follows the new heading from the next fix position (LA-Basic 6 held at its limit, as the reflect does). Neither part data
// flag (soCollisionShieldModuleImpl::isHop / isNoHop) is read: the caller asks only for a counter's sphere (a guard's part let the probe's
// missile burst at a contact this rule calls glancing; the guard's contact point is not this one either). Claim brawl.samus.smissile-hop.
bool brawl_samus_hop(World *w, Entity *a, const Hitbox *hb, Vec3 from, Vec3 centre)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code != BRAWL_ARTC_SSMISSILE || x->status != 0) return false;
    f32 mx = hb->pos.x - from.x, my = hb->pos.y - from.y, ml = vlen(mx, my);
    Vec2 c = { from.x, from.y };
    if (ml > 1e-05F) c.x += mx / ml * hb->radius, c.y += my / ml * hb->radius;
    f32 nx = c.x - centre.x, ny = c.y - centre.y, nl = vlen(nx, ny);
    if (!(nl > 1e-05F) || !(ml > 1e-05F)) return false;
    nx /= nl, ny /= nl;
    if (!((nx * mx + ny * my) / ml > -0.70710678F)) return false;   // (57.29578 * angle < 135)
    f32 dot = x->mo.speed[0] * nx + x->mo.speed[1] * ny;          // soKineticModuleImpl::reflectSpeed
    x->mo.speed[0] -= 2.0F * dot * nx;
    x->mo.speed[1] -= 2.0F * dot * ny;
    if (vlen(x->mo.speed[0], x->mo.speed[1]) > 1e-05F) x->la_float[1] = -brawl_atan2_fidx(x->mo.speed[1], x->mo.speed[0]) * (BRAWL_PI / 128.0F);
    if (x->la_int[6] > pint(d, 2)) x->la_int[6] = pint(d, 2);
    energy_sync(a);
    return true;
}

static void bomb_search(World *w, Entity *a);

// A hit ends the Charge Shot (the common rule: x->hit); a missile or a bomb that hit or met a shield goes off (status 1), and the blast
// that hits is spent (Weapon::notifyEventCollisionAttackCheck: the weapon goes). The bomb's search (below) comes after its attacks, so a
// blast that hits something has gone before it can throw its owner (the probe: a Bomb that bursts on Fox next to Samus doesn't hop her).
void brawl_samus_resolve(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_SBOMB && x->status == 1 && !x->hit && !x->remove) bomb_search(w, a);
    if (x->code == BRAWL_ARTC_SCSHOT || !x->hit || x->status != 0) return;
    x->hit = 0;
    brawl_art_change_status(w, a, 1);
    // (a status entered while the frame resolves runs the motion's first step now, as a fighter's does: the blast is gone a tick on)
    if (a->scripts[0].script) script_step(w, a, &a->scripts[0], x->rate, x->frame);
    if (!x->remove && a->scripts[BRAWL_ART_GFX_THREAD].script) script_step(w, a, &a->scripts[BRAWL_ART_GFX_THREAD], x->rate, x->frame);
    // (and its sound: the blast's subaction 1 plays 79 / 81 on that frame, the probe's sndModPlay of the missile's own module at the hit's tick)
    if (a->scripts[BRAWL_ART_SFX_THREAD].script) script_step(w, a, &a->scripts[BRAWL_ART_SFX_THREAD], x->rate, x->frame);
    brawl_art_place_hitboxes(w, a);
}

// ref: wnSamusBomb::notifyEventCollisionSearch (0x809F45F4), the blast's Inert Collision (06 10, size 7.38 on the bomb): when it touches the fighter
// that made the bomb (its founder), the fighter is told (Link event 2104: brawl_samus_bomb_jump). Once.
static void bomb_search(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Entity *vic = article_owner(w, a);
    // (the Inert Collision lives for the blast's first frame only: the script ends it one frame on (06 13), so a fighter that falls into the
    // blast later isn't thrown: the probe's second blast in sp_samus_bomb_relay)
    if (x->la_int[10] || x->frame >= 1.0F || !vic || vic->kind != SM_KIND_FIGHTER) return;
    const HitBody *body = &vic->hit.body;
    if (body->state >= 2 || body->timed >= 2) return;
    // In the air morph (0x11E) the standing-pose capsules of the log are not what the search tests: the probe throws her when the blast is
    // within 8.15 of her position (a sweep of 8 hop heights in sp_samus_bomb_two / sp_samus_bomb_spam: thrown at 8.14, not at 8.16), so the
    // morph is a sphere about her origin (claim brawl.samus.bomb-morph-reach)
    if (brawl_ext(vic)->status == 0x11E) {
        Vec3 d = { vic->posture.pos.x - a->posture.pos.x, vic->posture.pos.y - a->posture.pos.y, 0.0F };
        if (d.x * d.x + d.y * d.y > 8.15F * 8.15F) return;
        x->la_int[10] = 1;
        brawl_samus_bomb_jump(w, vic, a->posture.pos);
        return;
    }
    for (u32 j = 0; j < body->nhurt && j < SM_HURTBOXES; j++) {
        const Hurtbox *hu = &vic->hit.hurt[j];
        if (hu->state == SM_HURT_NONE) break;
        if (hu->state == SM_HURT_INTANGIBLE || !hit_test_capsules(a->posture.pos, a->posture.pos, 7.38F, hu->wa, hu->wb, hu->radius)) continue;
        x->la_int[10] = 1;
        brawl_samus_bomb_jump(w, vic, a->posture.pos);
        return;
    }
}

// ref: Weapon::reflect (0x808E56CC) then wnSamusMissile::reflect (0x809F881C) / wnSamusSuperMissile::reflect (0x809FAD30): the motion energy's x
// (its speed, acceleration and stable speed) turns round and is scaled by the reflector's speed multiplier; the missile's heading follows its
// speed and its homing stops (LA-Basic 6 past the homing frames); the Super Missile's counter is held at its limit
void brawl_samus_reflect(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 m = a->art.speed_mul;
    x->mo.speed[0] = -x->mo.speed[0] * m;
    x->mo.accel[0] = -x->mo.accel[0] * m;
    if (x->mo.stable[0] > 0.0F || x->mo.stable[0] < 0.0F) x->mo.stable[0] = -x->mo.stable[0];
    (void)d;
    if (vlen(x->mo.speed[0], x->mo.speed[1]) > 1e-05F) x->la_float[1] = -brawl_atan2_fidx(x->mo.speed[1], x->mo.speed[0]) * (BRAWL_PI / 128.0F);
    if (x->code == BRAWL_ARTC_SMISSILE) x->la_int[6] = pint(d, 2) + 1;
    if (x->code == BRAWL_ARTC_SSMISSILE && x->la_int[6] > pint(d, 2)) x->la_int[6] = pint(d, 2);
    energy_sync(a);
}
