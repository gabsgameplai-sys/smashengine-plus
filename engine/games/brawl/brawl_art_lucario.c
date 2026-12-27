// brawl_art_lucario.c — Lucario's Aura Sphere (wnLucarioAuraBall, weapon kind 99, article 0), on the article framework of brawl_article.c.
//
// SpecialN makes the ball (SpecialNStart's frame 0: ftLucarioTransactor::activeArticle -> wnLucarioAuraBall::activate 0x80AA9430) between his hands, in its
// Start status (0, one motion of 13 frames), the hold sets it to Charge (1: LA-Basic 5 counts the charge frames up to the last level, LA-Basic 6 is the level
// = frames / IC 24001 of the fighter, at most IC 24000) and the next B press shoots it (Article Event 02: ftLucarioTransactor::shootArticle 0x80AA5C20 ->
// wnLucarioAuraBall::shoot 0x80AA9CC4, which also kicks the fighter back: set_recoil 0x80AA6268, brawl_ft_lucario.c). Shoot (2) picks the subaction of
// the level (2 + level: the hitbox's damage 10..25, the knockback and the size), flies along its motion energy (speed IC 4001 + charge share x (IC 4002 - IC 4001)
// along the angle IC 4000) with a random wobble (flicker_move 0x80AAB790), and ends at its life IC 24000, on the stage (requirement 0x0C) or on a hit. Every status
// sets the attack multiplier to the aura at the time it was made x 0.75 (Attack.setPowerMul). The classes are ft_lucario.rel's / sora_melee.rel's
// (wnLucarioAuraBallStatusUniqProcess{Start,Charge,Shoot}). The charge and its constants are the fighter's own (IC 24000 = 7 levels, IC 24001 = 12 frames
// each) and the common data's aura ball block (0x91ACF160 + 0x7C in the dump: 7, 0.15, 0.2, 0.06, 12, 0.75, 1.0, 0.8). Claims brawl.lucario.ball*.
#include "brawl_article_int.h"

#include <stdio.h>
#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

enum { BALL_START = 0, BALL_CHARGE = 1, BALL_SHOOT = 2 };

// the game's LA-Float indexes of the ball, kept in ra_float (the article has eight LA floats): 1, 2 the path's place, 3, 4 the wobble's offset, 5 its heading,
// 6 its strength, 7 the strength's change, 8 its scale of the strength, 9 the aura, 10 the fighter's scale; 11, 12 its motion energy's speed
#define LAF(x, n) ((x)->ra_float[(n) - 1])
// the ints: LA-Basic 5 the charge frames, 6 the level, 7 the wobble's counter (la_int)
#define BALL_POWMUL 0.75F   // the common data block's +0x14
#define BALL_SCALE_B 1.0F   // +0x18
#define BALL_SCALE_A 0.8F   // +0x1C

bool brawl_lucario_code(u8 code) { return code == BRAWL_ARTC_LBALL || code == BRAWL_ARTC_LQIG; }

static f32 pf(const BrawlArticleDef *d, u32 k) { return d && k < d->npf ? d->pf[k] : 0.0F; }
static Entity *owner_of(World *w, Entity *a) { Entity *o = world_entity(w, a->art.spawner); return o && o->kind == SM_KIND_FIGHTER ? o : NULL; }

// the charge level of the frames counted: frames / IC 24001, within 0..IC 24000 (wnLucarioAuraBall::getChargeLevel 0x80AAA418)
static s32 level_of(World *w, Entity *owner, s32 frames)
{
    s32 step = brawl_ic_basic_i(w, owner, 24001), top = brawl_ic_basic_i(w, owner, 24000);
    if (step <= 0) return 0;
    s32 l = frames / step;
    return l < 0 ? 0 : l > top ? top : l;
}

// ref: wnLucarioAuraBall::updateNodeSRT (0x80AAA6B8): while it is held (Start, Charge) it stands between the fighter's hands (nodes 31 and 53)
static void hands(World *w, Entity *a)
{
    Entity *o = owner_of(w, a);
    if (!o) return;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, o, m);
    // (Kirby's copy: the ball stands on his bone 59, ThrowN, the probe's ball to 1e-4; claim brawl.kirby.copy-lucario-ball)
    bool kb = brawl_char(w, o)->base.kind == 0x05;
    if (nb <= (kb ? 59u : 53u)) return;
    Vec3 p = mat43_apply(&m[kb ? 59 : 31], v3(0.0F, 0.0F, 0.0F)), q = mat43_apply(&m[kb ? 59 : 53], v3(0.0F, 0.0F, 0.0F));
    a->posture.pos = v3((p.x + q.x) * 0.5F, (p.y + q.y) * 0.5F, (p.z + q.z) * 0.5F);
}

// the scale (Posture.setScale: wnLucarioAuraBall::activate, setEffectScale 0x80AAA4E8)
static void set_scale(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Entity *o = owner_of(w, a);
    if (!o) return;
    s32 lv = level_of(w, o, x->la_int[5]);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 e = LAF(x, 10) * (1.0F / pf(d, 6) * (BALL_SCALE_A + pf(d, 7 + (u32)lv) * (LAF(x, 9) * BALL_SCALE_B)));
    x->scale = e;
}

// The ball in his hands (not one already shot: that is out of the article manager), NULL if none
Entity *brawl_lucario_ball(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_LBALL || brawl_cart(a)->detached || brawl_cart(a)->remove) continue;
        if (world_entity(w, a->art.spawner) == owner) return a;
    }
    return NULL;
}

// The Force Palm's burst (wnLucarioQigong, article 1: three hitboxes in a row, 2 frames; its action script ends it): made at the fighter's place 13 ahead and 7 (on
// the ground) or 11 (in the air) up (the probe: sp_lucario_palm, _palm_air, _palm_grab; claim brawl.lucario.qigong)
static void qigong_start(Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    f32 lr = (f32)owner->posture.facing;
    a->posture.facing = owner->posture.facing;
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + lr * 13.0F, owner->posture.pos.y + (owner->situation == SM_AIR ? 11.0F : 7.0F), 0.0F);
    x->visible = 1;
    x->atk_mul = brawl_cext(owner)->la_float[19];
    *motion0 = -1;
    *status0 = 0;
}

// ref: wnLucarioAuraBall::activate (0x80AA9430)
void brawl_lucario_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlExt *fx = brawl_cext(owner);
    if (x->code == BRAWL_ARTC_LQIG) {
        qigong_start(owner, a, motion0, status0);
        return;
    }
    bool saved = (fx->la_bit[1] >> (61 - 32)) & 1;   // LA-Bit 61: a charge put away (ftLucarioTransactor::loadAuraBallStatus)
    x->la_int[5] = saved ? fx->la_int[64] : 0;
    x->la_int[9] = 33;
    LAF(x, 9) = fx->la_float[19];
    LAF(x, 10) = 1.0F;
    a->posture.facing = owner->posture.facing;
    x->visible = 1;
    x->atk_mul = 1.0F;
    hands(w, a);
    set_scale(w, a);
    // ref: wnLucarioAuraBall::activate (0x80AA9430) asks for ef_lucario 7 (PtcLucarioHadoudan, the ball itself: a model and a particle) on the article; it
    // lives as long as the ball does (probe sp_lucario_sphere_max: ecNew 236, ecEnd 497, the ball's own end). Claim brawl.lucario.ball-effect
    brawl_art_effect(w, a, (34u << 16) | 7u, 0, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, true, false);
    *motion0 = 0;
    *status0 = 0;
}

// ref: wnLucarioAuraBallStatusUniqProcessStart::initStatus (0x80AAB0A8), Shoot::initStatus (flicker_move_init 0x80AAB5F4)
void brawl_lucario_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_LBALL) return;
    Entity *o = owner_of(w, a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!o) return;
    if (status == BALL_START) x->la_int[6] = level_of(w, o, x->la_int[5]);
    if (status == BALL_SHOOT) {
        // the wobble: counter IC 24001, heading 90 degrees, strength IC 4003, the scale of it by the charge share (getChargeRate: frames / (step x top))
        x->la_int[7] = d && d->npi > 1 ? d->pi[1] : 0;
        LAF(x, 5) = 1.5707964F;
        LAF(x, 6) = pf(d, 3);
        LAF(x, 7) = 0.0F;
        s32 step = brawl_ic_basic_i(w, o, 24001), top = brawl_ic_basic_i(w, o, 24000);
        f32 rate = (f32)x->la_int[5] / (f32)(step * top);
        rate = rate < 0.0F ? 0.0F : rate > 1.0F ? 1.0F : rate;
        LAF(x, 8) = (pf(d, 4) + rate * (pf(d, 5) - pf(d, 4))) * ((0.5F + 0.5F * rate) * (0.7F + 1.9F * 0.0F));
    }
}

// ref: wnLucarioAuraBallStatusUniqProcess{Start,Charge,Shoot}::execStatus (0x80AAB11C, 0x80AAB1C0, 0x80AAB334)
void brawl_lucario_act(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_LQIG) {
        // the burst's hitboxes (element 21) take his Aura as his own do (probe: 9 x 0.7 x 1.05 at 0 percent, 9 x 1.0632 x 1.05 at 90; claim brawl.lucario.qigong)
        Entity *o = owner_of(w, a);
        if (o) x->atk_mul = brawl_cext(o)->la_float[19];
        return;
    }
    if (x->code != BRAWL_ARTC_LBALL) return;
    Entity *o = owner_of(w, a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!o || !d) return;
    if (x->status == BALL_CHARGE) {
        if (level_of(w, o, x->la_int[5]) < brawl_ic_basic_i(w, o, 24000)) {
            x->la_int[5]++;
            x->la_int[6] = level_of(w, o, x->la_int[5]);
            set_scale(w, a);
        }
    }
    // (a reflector's attack multiplier, which the game keeps apart from setPowerMul (setAttackPowerMulPattern), stays on it: the probe's ball back from Pit's
    // Mirror Shield deals 8.269 x 1.5 = 12.403; claim brawl.lucario.ball-reflect)
    if (x->status == BALL_START || x->status == BALL_CHARGE || x->status == BALL_SHOOT) x->atk_mul = LAF(x, 9) * BALL_POWMUL * a->art.dmg_mul;
    if (x->status != BALL_SHOOT) return;
    // flicker_move (0x80AAB790)
    const s32 period = d->npi > 1 ? d->pi[1] : 1;
    if (++x->la_int[7] >= period) {
        x->la_int[7] = 0;
        LAF(x, 5) += 0.7853982F * (2.0F * brawl_randf(w, o, "lucario_flicker") - 1.0F);
        LAF(x, 7) = -LAF(x, 6) / (0.5F * (f32)period);
    }
    LAF(x, 6) += LAF(x, 7);
    f32 s, c;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(LAF(x, 5)), &s, &c);
    LAF(x, 3) += LAF(x, 8) * (LAF(x, 6) * c);
    LAF(x, 4) += LAF(x, 8) * (LAF(x, 6) * s);
    // move_auraball (0x80AAB9EC)
    LAF(x, 1) += LAF(x, 11) * LAF(x, 10);
    LAF(x, 2) += LAF(x, 12) * LAF(x, 10);
    a->posture.pos.x = LAF(x, 1) + LAF(x, 3) * LAF(x, 10);
    a->posture.pos.y = LAF(x, 2) + LAF(x, 4) * LAF(x, 10);
}

// ref: wnLucarioAuraBall::updateNodeSRT (0x80AAA6B8): the held ball follows the hands of the pose the fighter has after this frame's movement (and before
// his status changes in the collide phase: the shot ball leaves from where the last tick left it); the shot one sets its place in its own update
bool brawl_lucario_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_LQIG) return true;   // (it stands where it was made)
    if (x->code != BRAWL_ARTC_LBALL) return false;
    if (x->status == BALL_START || x->status == BALL_CHARGE) hands(w, a);
    return true;
}

// ref: ftLucarioTransactor::shootArticle (0x80AA5D60) -> wnLucarioAuraBall::shoot (0x80AA9CC4): from the hands' place along the angle IC 4000 at the
// speed IC 4001 .. IC 4002 by the charge, then Shoot; the fighter's recoil (set_recoil) by the level
void brawl_lucario_shoot(World *w, Entity *owner, u32 index)
{
    if (brawl_char(w, owner)->base.kind != 0x21 || index != 0) return;
    Entity *a = brawl_lucario_ball(w, owner);
    if (!a || brawl_art(a)->status == BALL_SHOOT) return;
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    const BrawlExt *fx = brawl_cext(owner);
    LAF(x, 1) = a->posture.pos.x;
    LAF(x, 2) = a->posture.pos.y;
    a->posture.facing = owner->posture.facing;
    f32 lr = (f32)owner->posture.facing;
    s32 step = brawl_ic_basic_i(w, owner, 24001), top = brawl_ic_basic_i(w, owner, 24000);
    f32 rate = (f32)x->la_int[5] / (f32)(step * top);
    rate = rate < 0.0F ? 0.0F : rate > 1.0F ? 1.0F : rate;
    f32 sp = pf(d, 1) + rate * (pf(d, 2) - pf(d, 1));
    f32 s, c;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(pf(d, 0)), &s, &c);
    LAF(x, 11) = lr * (sp * c);
    LAF(x, 12) = sp * s;
    LAF(x, 10) = 1.0F;   // (the fighter's Posture.getScale)
    LAF(x, 9) = fx->la_float[19];
    x->detached = 1;
    brawl_art_change_status(w, a, BALL_SHOOT);
    // (the game's status change is a request the ball takes in its own update: its life, counted down by the action's loop, shows IC 24000 the tick it
    // is shot and falls from the next; our change runs the action's entry and its loop in the fighter's tick, a count early)
    x->la_int[3] = x->la_int[4] = (d && d->npi ? d->pi[0] : 0) + 1;
    set_scale(w, a);
    brawl_lucario_recoil(w, owner, level_of(w, owner, x->la_int[5]));
}

// The shot ball meeting the stage: requirement 0x0C, any line kind (its Shoot action then ends it; the probe's sp_lucario_sphere_wall into Final
// Destination's slanted underside, _side into the wall under the edge: gone the tick after). Its ground shape is the article's own rhombus (the
// struct's collision data: top 2, bottom -2, half width 2), scaled by the ball's scale (0.5 uncharged: the corners 1.0 out, which the probe's two
// contacts bound to 0.45 .. 1.36). Each line kind meets its corner's path over the tick: a floor the bottom, a ceiling the top, a wall the side
// facing it. Claims brawl.lucario.ball-stage, brawl.art.ground-shape
void brawl_lucario_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    if (x->code != BRAWL_ARTC_LBALL || x->status != BALL_SHOOT) return;
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 top = 2.0F, bottom = -2.0F, half = 2.0F;   // (the data's values, should a def lack them)
    if (d && d->gshape_n) top = d->gshape[0], bottom = d->gshape[1], half = d->gshape[2];
    const Vec2 corner[SM_LINE_KIND_COUNT] = { { 0.0F, bottom * x->scale }, { 0.0F, top * x->scale }, { -half * x->scale, 0.0F }, { half * x->scale, 0.0F } };
    for (s32 k = 0; k < SM_LINE_KIND_COUNT && !x->stage; k++) {
        Vec2 from = { a->posture.pos_prev.x + corner[k].x, a->posture.pos_prev.y + corner[k].y };
        Vec2 to = { a->posture.pos.x + corner[k].x, a->posture.pos.y + corner[k].y }, at;
        s32 line;
        if (env_line_sweep(w, (u8)k, from, to, &at, &line)) x->stage = 1;
    }
}
