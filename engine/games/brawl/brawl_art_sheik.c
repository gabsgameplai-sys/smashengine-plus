// brawl_art_sheik.c — Sheik's articles on the framework of brawl_article.c: the needles (wnSheikNeedle, weapon kind 68, article 0; Move 0, Drop 1,
// Stay 2, Jump 3), the needle she holds (wnSheikNeedleHave, 69, article 1: a model on her hand, no motion of its own), the Chain (wnSheikIronWire,
// 70, article 2) and the Vanish's smoke (wnSheikFusin, 71, article 3). The classes are ft_sheik.rel's (module 104; wnSheikNeedle::activate
// 0x80A4B220, ...AttackCheck 0x80A4B508, StatusUniqProcessMove / Drop / Stay / Jump at 0x80A4BF4C..0x80A4CBC4; ftSheikTransactor::activeArticle
// 0x80A47130 places the needle), read with tools/brawl_lift.py and checked against the Dolphin probe (tests/brawl/sp_sheik_*). Constants: the
// article struct's block (brawl_article.c art_param_layout 68). Claims brawl.sheik.needle, brawl.sheik.needle-hit; divergence brawl.sheik.needle-step.
#include "brawl_article_int.h"

#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum { NDL_MOVE = 0, NDL_DROP = 1, NDL_STAY = 2, NDL_JUMP = 3 };

bool brawl_sheik_code(u8 code) { return code == BRAWL_ARTC_SNEEDLE || code == BRAWL_ARTC_SHAVE || code == BRAWL_ARTC_SWIRE || code == BRAWL_ARTC_SFUSIN; }

static f32 pf(const BrawlArticleDef *d, u32 k) { return d && k < d->npf ? d->pf[k] : 0.0F; }
static u32 draw(World *w, Entity *a, const char *purpose, u32 range) { return rng_gameplay(w, entity_index(w, a), purpose, range); }

// ref: the static tables of wnSheikNeedleStatusUniqProcessDrop / Jump::initStatus (0x80ADE4F8.., 0x80ADE570..): a draw of eight picks
static const f32 kSpeedUp[8] = { 2.0F, 2.1F, 2.2F, 2.3F, 2.4F, 2.5F, 2.6F, 2.7F };           // |first y speed| of a drop and of a jump
static const f32 kBrake[8] = { 0.1F, 0.12F, 0.14F, 0.18F, 0.2F, 0.22F, 0.24F, 0.26F };       // the pull down (the energy's acceleration)
static const f32 kSide[8] = { 0.0F, 0.2F, 0.4F, 0.6F, 0.8F, 1.0F, 1.2F, 1.4F };               // a jump's side speed (x a random sign)

// ref: ftSheikTransactor::activeArticle (0x80A47130) + wnSheikNeedle::activate (0x80A4B220): the needle starts ahead of her (IC 4000 on the
// ground, IC 4002 in the air) and up (IC 4001 / 4003 plus a draw of nine: -1 + 0.25 x n, doubled in the air); flying along her facing on the
// ground, 45 degrees down in the air, at the constants' speed; made while RA-Bit 18 is up (she was hit) it drops
void brawl_sheik_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    (void)from;
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    a->posture.facing = owner->posture.facing;
    *motion0 = x->code == BRAWL_ARTC_SNEEDLE ? -1 : 0;   // (a needle: its action's own Change Subaction starts the motion and its effect once; the Vanish's smoke has its blast in motion 0)
    *status0 = 0;
    x->visible = 1;
    if (x->code != BRAWL_ARTC_SNEEDLE) {
        // (the held needle sits on her hand's node, the Chain on her hand, the smoke at her: their own places are the model's; no motion of their own)
        if (x->code == BRAWL_ARTC_SFUSIN) a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y + 5.0F, 0.0F);   // (the smoke: 5 above her, the probe)
        if (x->code == BRAWL_ARTC_SWIRE) {   // (the Chain: no place of its own either, no action until the fighter's script shoots it)
            a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
            a->posture.facing = owner->posture.facing;
            *status0 = -1;
        }
        if (x->code == BRAWL_ARTC_SHAVE) {   // (the held needle is on her hand's node: its own place and facing stay 0)
            a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
            a->posture.facing = 0;
        }
        return;
    }
    bool air = owner->situation == SM_AIR;
    f32 lr = (f32)owner->posture.facing;
    f32 t = -1.0F + 0.25F * (f32)draw(w, a, air ? "needle_pos_a" : "needle_pos_g", 9);
    f32 ox = brawl_ic_basic_f(w, owner, air ? 4002 : 4000), oy = air ? brawl_ic_basic_f(w, owner, 4003) + 2.0F * t : brawl_ic_basic_f(w, owner, 4001) + t;
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, 0.0F);
    f32 ang = 1.5707964F + lr * (air ? 2.3561945F : 1.5707964F), s, c;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &s, &c);
    x->speed[0] = -pf(d, 1) * c;
    x->speed[1] = pf(d, 1) * s;
    x->accel[0] = x->accel[1] = 0.0F;
    x->ra_int[0] = air;   // (the situation it was made in: its first step)
    x->la_float[7] = 0.0F;     // the steps taken
    if (brawl_ext(owner)->ra_bit[0] & (1u << 18)) *status0 = NDL_DROP;
}

// ref: wnSheikNeedleStatusUniqProcessDrop::initStatus (0x80A4C1D0), ...Jump::initStatus (0x80A4C764): a drop rises at |a draw of -2.0..-2.7| pulled down
// by a draw of -0.1..-0.26 a frame; a jump the same, with a side speed and its place moved by that first step at once
void brawl_sheik_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_SWIRE && status >= 0) x->frame = 1.0F;   // (the Chain has no motion of its own: the probe's frame is 1 from its first action)
    if (x->code != BRAWL_ARTC_SNEEDLE) return;
    x->ground = status == NDL_STAY;
    if (status == NDL_MOVE) return;
    if (status == NDL_STAY) {
        x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
        return;
    }
    if (status == NDL_DROP) {
        (void)draw(w, a, "needle_drop_sign", 2);
        (void)draw(w, a, "needle_drop_spin", 8);
        (void)draw(w, a, "needle_drop_e1", 8);
        x->accel[1] = -kBrake[draw(w, a, "needle_drop_brake", 8)];
        x->speed[0] = 0.0F;
        x->speed[1] = kSpeedUp[draw(w, a, "needle_drop_up", 8)];
    } else if (status == NDL_JUMP) {
        (void)draw(w, a, "needle_jump_sign1", 2);
        (void)draw(w, a, "needle_jump_spin", 8);
        f32 sgn = draw(w, a, "needle_jump_sign2", 2) == 0 ? 1.0F : -1.0F;
        f32 sx = kSide[draw(w, a, "needle_jump_side", 8)] * sgn;
        (void)draw(w, a, "needle_jump_e2", 8);
        x->accel[1] = -kBrake[draw(w, a, "needle_jump_brake", 8)];
        f32 up = kSpeedUp[draw(w, a, "needle_jump_up", 8)];
        x->speed[0] = sx;
        x->speed[1] = up;
        a->posture.pos.x += sx;
        a->posture.pos.y += up;
    }
    x->accel[0] = 0.0F;
}

// The needle's step: in flight 0.99 of its speed (the first step 0.97 of it, and a little back from the hand; fitted, divergence
// brawl.sheik.needle-step); a drop and a jump pull their speed by the acceleration first, then move
bool brawl_sheik_move(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_SWIRE) {   // (its model has no motion of its own: the probe's frame is 0 before the shot and 1 after)
        x->frame = x->status < 0 ? 0.0F : 1.0F;
        return true;
    }
    if (x->code == BRAWL_ARTC_SHAVE || x->code == BRAWL_ARTC_SFUSIN) return true;
    if (x->code != BRAWL_ARTC_SNEEDLE) return false;
    // (the first step after it was made is a little off its speed: 0.08 back from the hand and a little in y; fitted, divergence brawl.sheik.needle-step)
    bool first = x->la_float[7] == 0.0F;
    f32 lr = (f32)a->posture.facing;
    f32 ex = first ? -lr * (x->ra_int[0] ? 0.07F : 0.08F) : 0.0F;
    f32 ey = !first ? 0.0F : x->status == NDL_DROP ? -0.045F : x->ra_int[0] ? 0.014F : -0.02F;
    x->la_float[7] = 1.0F;
    if (x->status == NDL_MOVE) {
        a->posture.pos.x += x->speed[0] * 0.99F + ex;
        a->posture.pos.y += x->speed[1] * 0.99F + ey;
    } else if (x->status == NDL_DROP || x->status == NDL_JUMP) {
        x->speed[0] += x->accel[0];
        x->speed[1] += x->accel[1];
        a->posture.pos.x += x->speed[0] + ex;
        a->posture.pos.y += x->speed[1] + ey;
    }
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// ref: the Move / Drop / Jump execFixPos (0x80A4BF4C, 0x80A4C484, 0x80A4CB4C): Ground.isTouch(255) (any contact, a ball of 1.0 round it): a flying
// needle becomes a Stay with a draw of five at nothing, else a Jump; a drop becomes a jump; a jump stays
void brawl_sheik_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    if (x->code != BRAWL_ARTC_SNEEDLE || x->status == NDL_STAY) return;
    const f32 r = 1.02F;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, at;
    s32 line;
    bool hit = false;
    Vec2 to = { a->posture.pos.x, a->posture.pos.y };
    f32 vy = to.y - from.y, vx = to.x - from.x;
    {
        if (vy <= 0.0F && env_line_sweep(w, SM_LINE_FLOOR, from, (Vec2){ to.x, to.y - r }, &at, &line)) {
            // (stopped where its bottom meets the floor, the step's rest along the way kept)
            f32 k = vy != 0.0F ? (at.y - (from.y - r)) / vy : 0.0F;
            a->posture.pos.y = at.y + r;
            a->posture.pos.x = from.x + vx * (k < 0.0F ? 0.0F : k > 1.0F ? 1.0F : k);
            hit = true;
        } else if (vy > 0.0F && env_line_sweep(w, SM_LINE_CEIL, from, (Vec2){ to.x, to.y + r }, &at, &line)) {
            a->posture.pos.y = at.y - r;
            hit = true;
        } else if (vx != 0.0F && env_line_sweep(w, vx < 0.0F ? SM_LINE_LWALL : SM_LINE_RWALL, from, (Vec2){ to.x + (vx < 0.0F ? -r : r), to.y }, &at, &line)) {
            a->posture.pos.x = at.x + (vx < 0.0F ? r : -r);
            hit = true;
        }
    }
    if (!hit) return;
    x->stage = 1;
    x->la_float[6] = 1.0F;   // (the new action's loops ran with the change: not again in this frame)
    if (x->status == NDL_MOVE) brawl_art_change_status(w, a, draw(w, a, "needle_touch", 5) == 0 ? NDL_STAY : NDL_JUMP);
    else if (x->status == NDL_DROP) brawl_art_change_status(w, a, NDL_JUMP);
    else brawl_art_change_status(w, a, NDL_STAY);
    x->la_float[7] = 1.0F;
}

// ref: wnSheikNeedle::notifyEventCollisionAttackCheck (0x80A4B508): a hit on a fighter: a draw of three at nothing turns it into a jump, else it
// goes. True if it goes on (the caller doesn't remove it)
bool brawl_sheik_hit(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_SNEEDLE) return false;
    if (draw(w, a, "needle_hit", 3) != 0) return false;
    x->hit = 0;
    brawl_art_change_status(w, a, NDL_JUMP);
    x->la_float[7] = 1.0F;
    return true;
}
