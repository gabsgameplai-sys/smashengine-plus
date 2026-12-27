// brawl_art_zelda.c — Zelda's Din's Fire (wnZeldaDein, weapon kind 41, article 0; wnZeldaDeinS, kind 42, article 1), on the article framework of
// brawl_article.c. SpecialS makes the fire (SpecialSStart's frame 12, RA-Bit 17) in front of her hand; it flies on while she holds B (status 0, Move),
// steered by her stick, until the special's end sets it to status 1 (Tame, a few frames held still) or it meets the stage, when it makes its burst
// (10 0E; the burst takes the fire's growth counter) and goes. The burst's hitbox (the moveset's script: frames 2..3) is powered and sized by that
// counter. The classes are ft_zelda.rel's (m104; wnZeldaDeinStatusUniqProcessMove::execStatus 0x810829B4, ...Tame 0x81082D28 / 0x81082DBC,
// wnZeldaDeinSStatusUniqProcessBang::execFixPosCounter 0x81084D18). Constants: the article struct's block (brawl_article.c art_param_layout 41 / 42).
// Claims brawl.zelda.dein, brawl.zelda.bang; divergence brawl.zelda.dein-origin (the fire's starting place is a fit).
#include "brawl_article_int.h"

#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum { DEIN_MOVE = 0, DEIN_TAME = 1 };
// the fire's place relative to the fighter when it is made (the probe: ground (9.4116, 15.2833) ahead and up, air (7.58, 12.98)); fitted
static const f32 kOriginGround[2] = { 9.4116F, 15.2833F }, kOriginAir[2] = { 7.58F, 12.98F };

bool brawl_zelda_code(u8 code) { return code == BRAWL_ARTC_ZDEIN || code == BRAWL_ARTC_ZBANG; }

// The burst's contacts reach its hitbox's size (the script's x the posture scale: brawl_zelda_fixpos) x the posture scale squared: the xreflect
// matrix's cells at scale 1.735 meet a hurt part 2.95 sizes away and miss one at 3.13 (s^2 = 3.01), and reflectors, absorbers, shields and counters
// take it at that reach too. The hit module's scaling of a weapon's attack is unread: a fit (claim brawl.zelda.bang, divergence brawl.zelda.bang-reach)
f32 brawl_zelda_reach_scale(const Entity *atk)
{
    if (!brawl_is_article(atk) || brawl_cart(atk)->code != BRAWL_ARTC_ZBANG || brawl_cart(atk)->ra_float[3] <= 0.0F) return 1.0F;
    return brawl_cart(atk)->ra_float[3] * brawl_cart(atk)->ra_float[3];
}

static f32 pf(const BrawlArticleDef *d, u32 k) { return d && k < d->npf ? d->pf[k] : 0.0F; }
static Entity *owner_of(World *w, Entity *a) { Entity *o = world_entity(w, a->art.spawner); return o && o->kind == SM_KIND_FIGHTER ? o : NULL; }

// ref: wnZeldaDein::activate / wnZeldaDeinS::activate: the fire starts at her hand, flying at the constants' IC 4005 (0.5) along her facing; the
// burst at the fire's place with the fire's growth counter (RA-Float 1) and the lifetime of its first constant
void brawl_zelda_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    a->posture.facing = owner->posture.facing;
    if (x->code == BRAWL_ARTC_ZDEIN) {
        const f32 *o = owner->situation == SM_AIR ? kOriginAir : kOriginGround;
        f32 lr = (f32)owner->posture.facing;
        a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + lr * o[0], owner->posture.pos.y + o[1], 0.0F);
        x->ra_float[2] = 0.0F;
        x->ra_float[3] = pf(d, 5);
        x->speed[0] = lr * x->ra_float[3];
        x->speed[1] = 0.0F;
    } else if (from) {
        a->posture.pos = a->posture.pos_prev = from->posture.pos;
        a->posture.facing = from->posture.facing;
        x->ra_float[0] = pf(d, 0);
        x->ra_float[1] = brawl_cart(from)->ra_float[1];
        x->ra_float[2] = 0.0F;
    }
    x->visible = 1;
    *motion0 = 0;
    *status0 = 0;
}

// ref: wnZeldaDeinStatusUniqProcessTame::initStatus (0x81082D28): the held frames of the burst's cue
void brawl_zelda_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_ZDEIN && status == DEIN_TAME) {
        // (the probe's burst comes the same number of frames after either entry: the fighter's script sets the status from its own phase, after the
        // article's step, so the count of the script's thread, which our entry steps at once, starts one frame late then; claim brawl.zelda.tame-entry)
        const Entity *o = owner_of(w, a);
        x->ra_float[0] = pf(brawl_art_def(w, a), 11) + (o && brawl_cext(o)->status == 0x118 ? 1.0F : 0.0F);
    }
}

// ref: wnZeldaDeinStatusUniqProcessMove::execStatus (0x810829B4): the stick of her who made it turns the heading (past the dead zone, x the turn per
// stick, mirrored by her facing, within the limit); it accelerates to its top speed; the model grows with the counter
void brawl_zelda_act(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_ZDEIN) return;
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->status == DEIN_TAME) {
        x->speed[0] = x->speed[1] = 0.0F;
        return;
    }
    if (x->status != DEIN_MOVE) return;
    const Entity *o = owner_of(w, a);
    f32 lr = o ? (f32)o->posture.facing : (f32)a->posture.facing, sy = o ? brawl_cext(o)->pad.stick[1] : 0.0F;
    f32 ang = x->ra_float[2];
    if (sm_absf(sy) > pf(d, 8)) {
        f32 e = ang + lr * (pf(d, 9) * sy);
        ang = sm_absf(e) > pf(d, 10) ? (e > 0.0F ? pf(d, 10) : -pf(d, 10)) : e;
        x->ra_float[2] = ang;
    }
    f32 sp = x->ra_float[3] + pf(d, 6);
    if (sp > pf(d, 7)) sp = pf(d, 7);
    x->ra_float[3] = sp;
    f32 s, c;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX((lr > 0.0F ? 0.0F : 3.1415927F) + ang), &s, &c);
    x->speed[0] = sp * c;
    x->speed[1] = sp * s;
}

bool brawl_zelda_move(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_ZDEIN && x->code != BRAWL_ARTC_ZBANG) return false;
    if (x->code == BRAWL_ARTC_ZBANG) x->speed[0] = x->speed[1] = 0.0F;
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// ref: wnZeldaDeinSStatusUniqProcessBang::execFixPosCounter (0x81084D18): the burst's growth (RA-Float 1: the fire's counter) sets its scale and, while its
// hitbox is out, its power (the constants' 7 + 0.15 a counter step, as an int) and its size (the script's size, kept in RA-Float 2, times the scale)
void brawl_zelda_fixpos(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code != BRAWL_ARTC_ZBANG) return;
    f32 t = x->ra_float[1];
    f32 scale = pf(d, 1) + t * ((pf(d, 2) - pf(d, 1)) / pf(d, 0));
    x->ra_float[3] = scale;
    Hitbox *hb = &a->hit.hb[0];
    if (hb->state == SM_HB_OFF) return;
    // (the burst's attack is shieldable, reflectable and absorbable as the probe shows; the moveset's special-flags word does not say so: the class sets them)
    hb->game |= 1u << 22;
    hb->flags |= SM_HBF_REFLECTABLE | SM_HBF_ABSORBABLE;
    hb->damage = (f32)(s32)(pf(d, 3) + pf(d, 4) * t);
    if (x->ra_float[2] == 0.0F) x->ra_float[2] = hb->radius;
    hb->radius = x->ra_float[2] * scale;
}

// The fire's stage test (requirement 0x0C, any contact): a ball of radius 2.82 (the probe: it stops with its centre 3.46 over Final Destination's floor at 0.64, the rest of the
// step kept along the floor, and goes on to Tame in the same update, its speed gone the next). Walls and the ceiling are tested the same way and are
// not traced (claim brawl.zelda.dein-stage, unverified for them)
void brawl_zelda_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    if (x->code != BRAWL_ARTC_ZDEIN || x->status != DEIN_MOVE) return;
    const f32 r = 2.82F;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, at;
    s32 line;
    if (x->speed[1] <= 0.0F && env_line_sweep(w, SM_LINE_FLOOR, from, (Vec2){ a->posture.pos.x, a->posture.pos.y - r }, &at, &line)) {
        a->posture.pos.y = at.y + r;
        x->stage = 1;
    } else if (x->speed[1] > 0.0F && env_line_sweep(w, SM_LINE_CEIL, from, (Vec2){ a->posture.pos.x, a->posture.pos.y + r }, &at, &line)) {
        a->posture.pos.y = at.y - r;
        x->stage = 1;
    } else if (x->speed[0] != 0.0F &&
               env_line_sweep(w, x->speed[0] < 0.0F ? SM_LINE_LWALL : SM_LINE_RWALL, from,
                              (Vec2){ a->posture.pos.x + (x->speed[0] < 0.0F ? -r : r), a->posture.pos.y }, &at, &line)) {
        a->posture.pos.x = at.x + (x->speed[0] < 0.0F ? r : -r);
        x->stage = 1;
    }
}

// 10 0E on the fire (Tame's last frame: the burst is made at its place; the fire then ends itself with 0C 08)
bool brawl_zelda_event(World *w, Entity *a, u32 ev, const u32 *pr, u32 np)
{
    (void)pr;
    (void)np;
    if (brawl_art(a)->code != BRAWL_ARTC_ZDEIN || ((ev >> 16) & 0xFF) != 0x0E) return false;
    Entity *o = owner_of(w, a);
    if (o) brawl_art_make(w, o, 1, a);
    return true;
}

// ref: wnZeldaDeinSStatusUniqProcessBang::execFixPosCounter: the burst's posture scale (1.0 to 1.9 over the growth counter RA-Float 1) is what its effect
// is made at (the probe's ecNew scl 1.165 / 1.735 at the counters of sp_zelda_dins / _hold); the fire's own effect stays at scale 1 (no ecSetScl rows).
// False for any other article.
bool brawl_zelda_fx_scale(const World *w, const Entity *a, f32 *scale)
{
    if (!brawl_is_article(a)) return false;
    const BrawlArtExt *x = brawl_cart(a);
    if (x->code != BRAWL_ARTC_ZDEIN && x->code != BRAWL_ARTC_ZBANG) return false;
    const BrawlArticleDef *d = brawl_art_def(w, a);
    // (the burst's constants: frames, scale from, scale to; the fire's start one word later, after its lifetime)
    u32 k = x->code == BRAWL_ARTC_ZDEIN ? 1 : 0;
    if (!d || d->npf < k + 3 || d->pf[k] <= 0.0F) return false;
    f32 t = x->ra_float[1];
    if (t > d->pf[k]) t = d->pf[k];
    if (t < 0.0F) t = 0.0F;
    *scale = d->pf[k + 1] + t * ((d->pf[k + 2] - d->pf[k + 1]) / d->pf[k]);
    return true;
}
