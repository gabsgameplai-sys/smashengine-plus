// brawl_art_yoshi.c — Yoshi's egg (wnYoshiTamago, weapon kind 60; claims brawl.yoshi.egg-article.*): the Egg Throw's, made in his hand (his
// SpecialHi script's Generate Article 1) and thrown by Article Event 02, and the Egg Lay's, the shell that surrounds the laid fighter
// (ftYoshiTransactor::activeArticle 0x80A1239C: made in status 0x118, held on the victim's node, no action or motion of its own).
// The class is sora_melee.rel's (wnYoshiTamago::activate / shoot / notifyEventLink / notifyEventCollisionAttackCheck, 0x80A157AC ..);
// the flight and the burst are its action scripts' (the moveset's article 1: tools/brawltool ISO articles yoshi 1). Its constants
// (IC-Basic 24000 / 24001 the frames of the flight and of the burst, 4000 the spin, 4001 gravity, 4002 the fall limit) are the
// article's data. Hooks from brawl_article.c: start, move, stage, the status change, the hit and Article Event 02.
#include <string.h>

#include "brawl_article_int.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

// the fighter's own constants (kYoshiParams, the Egg Throw's block: word 32): the egg leaves 5 ahead of and 18 above him, at
// 1.25 + 0.09 per frame B was held, 58 degrees up, turned back by up to 32 for a full stick (kicks in over 0.8 of it, under 4 none)
static f32 yp(World *w, Entity *o, int k) { return brawl_ic_basic_f(w, o, 4036 + k); }

// ref: wnYoshiTamago::activate (0x80A157AC), ftYoshiTransactor::activeArticle (0x80A1239C / 0x80A1213C): in his hand (node 305's place), or,
// made in the laying (status 0x118), a shell with no place of its own on the fighter it holds (the trace's owner is that fighter)
void brawl_yoshi_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    (void)from;
    *motion0 = *status0 = -1;
    const BrawlChar *c = brawl_char(w, owner);
    if (brawl_cext(owner)->status == 0x118) {
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        s8 vi = brawl_cext(owner)->catch_victim;
        if (vi >= 0) a->art.credit = vi;
        brawl_art(a)->shell = 1;
        return;
    }
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    s16 b = brawl_node(c, 305);
    if (b >= 0 && (u32)b < nb) a->posture.pos = a->posture.pos_prev = v3(m[b].m[3][0], m[b].m[3][1], m[b].m[3][2]);
}

// ref: m95:a67c (Article Event 02 for Yoshi) -> wnYoshiTamago::shoot (0x80A15988): placed 5 ahead of and 18 above the fighter, flying along
// angle (1.0123 up from forward, turned by the stick's x: |x| / 0.8 of 32 degrees, away from its side, nothing under 4) at speed
// 1.25 + 0.09 x (the frames B was held, RA-Basic 0); gravity 0.07 and a fall limit 2.5 (the data), then action 0
void brawl_yoshi_eject(World *w, Entity *owner, u32 index)
{
    if (index != 1) return;
    Entity *a = brawl_owner_article(w, owner, 1);
    if (!a || brawl_art(a)->shell || brawl_art(a)->status >= 0) return;
    BrawlArtExt *x = brawl_art(a);
    const BrawlExt *xo = brawl_cext(owner);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 lr = (f32)owner->posture.facing;
    f32 sc = brawl_char(w, owner)->model_scale;
    a->posture.pos = v3(owner->posture.pos.x + lr * (yp(w, owner, 11) * sc), owner->posture.pos.y + yp(w, owner, 12) * sc, 0.0F);
    a->posture.pos_prev = a->posture.pos;
    f32 f31 = sm_absf(xo->pad.stick[0]) / yp(w, owner, 5);
    if (f31 > 1.0F) f31 = 1.0F;
    f31 *= yp(w, owner, 6);
    if (f31 < yp(w, owner, 7)) f31 = 0.0F;
    f32 f0 = xo->pad.stick[0] < 0.0F ? -1.0F : 1.0F;
    f32 ang = lr == 1.0F ? yp(w, owner, 8) - f31 * f0 : 3.1415927F - yp(w, owner, 8) - f31 * f0;
    f32 spd = yp(w, owner, 9) + (f32)xo->ra_int[0] * yp(w, owner, 10);
    f32 s, co;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &s, &co);
    x->speed[0] = spd * co;
    x->speed[1] = spd * s;
    x->accel[0] = 0.0F;
    x->accel[1] = d && d->npf > 1 ? -d->pf[1] : 0.0F;
    x->mo.limit[1] = d && d->npf > 2 ? d->pf[2] : 0.0F;
    // the rotation energy (wnYoshiTamago::shoot): z speed 57.29578 x 0.01 x IC 4000 x the launch angle, opposite the facing, turned over
    // when the throw goes against it (kept for the model's draw only: RA-Float 1). Degrees a tick: 0.01 x 100 x 2.13 = 2.1, not times 57.3 (the game's
    // egg turns about 85 degrees over its 41 flight ticks; the earlier x57.3 spun it 122 degrees a tick; claim brawl.yoshi.egg-spin)
    f32 spin = d && d->npf > 0 && d->pf[0] != 0.0F ? 0.01F * d->pf[0] * ang : 0.0F;
    spin *= (lr < 0.0F ? 1.0F : -1.0F) * ((co < 0.0F) != (lr < 0.0F) ? -1.0F : 1.0F);
    x->ra_float[1] = spin;
    x->detached = 1;   // (out of his hand: the action's exit script's Remove Article 1 no longer reaches it)
    brawl_art_change_status(w, a, 0);
    // (the action's concurrent loop first runs in the egg's own fix position, after its fighter's: the entry's run of it here is not the
    // game's, the probe's life reads 41 on the throw's frame)
    x->la_int[4]++;
}

// ref: wnYoshiTamago's motion energy (soKineticEnergyNormal: gravity as its y acceleration, the fall limit as its y limit, x constant):
// only in action 0 (the flight); the held egg and the burst stand still
bool brawl_yoshi_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    (void)w;
    if (x->status != 0) return true;
    x->speed[1] += x->accel[1];
    f32 lim = x->mo.limit[1];
    if (lim > 0.0F && x->speed[1] < -lim) x->speed[1] = -lim;
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// The burst: the egg stops where it is
void brawl_yoshi_status(World *w, Entity *a, s32 status)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (status == 1) {
        x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
        x->ground = x->stage;   // (the trace's "ground": it burst on the stage)
    }
}

// ref: wnYoshiTamago::notifyEventCollisionAttackCheck (0x80A15DEC): a hit (a fighter or a shield) bursts the egg (action 1) instead of
// taking it away; in the burst it goes on to hit what its burst reaches
void brawl_yoshi_hit(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status == 0) {
        brawl_art_change_status(w, a, 1);
        // (the burst's hitbox is up in the frame of the hit: the new motion's first step now)
        if (a->scripts[0].script) script_step(w, a, &a->scripts[0], x->rate, x->frame);
        brawl_art_place_hitboxes(w, a);
    }
    x->hit = 0;
}

// The egg's map contact (Ground.isTouch(255), requirement 0x0C of its flight's Change Action 1): a circle of radius kEggR against floors,
// ceilings and walls, swept over its move; the probe's egg bursts with its centre 4.65 over a floor at 0.64 (the radius and the 0.01
// every ground shape is pushed out by; divergence brawl.yoshi.egg-shape: the walls and ceilings use the same radius, untraced)
static const f32 kEggR = 4.0F;
void brawl_yoshi_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    x->ground = 0;   // (the trace's "ground" is set on the frame it bursts on the stage only)
    if (x->status != 0) return;
    static const Vec2 kOut[SM_LINE_KIND_COUNT] = { { 0.0F, 1.0F }, { 0.0F, -1.0F }, { 1.0F, 0.0F }, { -1.0F, 0.0F } };
    for (s32 k = 0; k < SM_LINE_KIND_COUNT && !x->stage; k++) {
        Vec2 from = { a->posture.pos_prev.x - kEggR * kOut[k].x, a->posture.pos_prev.y - kEggR * kOut[k].y };
        Vec2 to = { a->posture.pos.x - kEggR * kOut[k].x, a->posture.pos.y - kEggR * kOut[k].y }, at;
        s32 line;
        if (!env_line_sweep(w, (u8)k, from, to, &at, &line)) continue;
        x->stage = 1;
        if (kOut[k].x != 0.0F) a->posture.pos.x = at.x + (kEggR + 0.01F) * kOut[k].x;
        else a->posture.pos.y = at.y + (kEggR + 0.01F) * kOut[k].y;
    }
}

// --- the Yoshi Bomb's stars (wnYoshiStar, kind 59; the moveset's article 0: tools/brawltool ISO articles yoshi 0) -----------------------
// Two are made by SpecialLwLanding's first frame, 8 either side of him and 1.0 (IC 4001 .. the data) above his feet, the first to the
// right: they fly out at 0.8 and 0.48 up, slowing by 0.02 and 0.03 a frame, with a 4% hitbox for 17 frames (the action's script), and
// the first frame's floor shape (the egg's 4.0) lifts them to 4.65. Claim brawl.yoshi.star.
void brawl_yoshi_star_start(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    int existing = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *b = &w->entities[i];
        if (brawl_is_article(b) && b != a && brawl_cart(b)->code == BRAWL_ARTC_STAR && !brawl_cart(b)->remove) existing++;
    }
    f32 dir = existing == 0 ? 1.0F : -1.0F;
    f32 vx = d && d->npf > 0 ? d->pf[0] : 0.0F, ax = d && d->npf > 1 ? d->pf[1] : 0.0F, vy = d && d->npf > 2 ? d->pf[2] : 0.0F;
    f32 oy = d && d->npf > 3 ? d->pf[3] : 0.0F, ay = d && d->npf > 4 ? d->pf[4] : 0.0F;
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + dir * 8.0F, owner->posture.pos.y + oy, 0.0F);
    a->posture.facing = dir > 0.0F ? 1 : -1;
    x->speed[0] = dir * vx, x->speed[1] = vy;
    x->accel[0] = dir * ax, x->accel[1] = -ay;
}

void brawl_yoshi_star_stage(World *w, Entity *a)
{
    f32 d;
    brawl_art(a)->ground = 0;   // (the trace's "ground": it stood on the floor this frame)
    s32 line = env_floor_below(w, (Vec2){ a->posture.pos.x, a->posture.pos.y }, &d);
    if (line < 0) return;
    f32 floor_y = a->posture.pos.y + d;   // (the distance is floor less point: negative below)
    if (-d < kEggR) {
        a->posture.pos.y = floor_y + kEggR + 0.01F;
        brawl_art(a)->ground = 1;
    }
}
