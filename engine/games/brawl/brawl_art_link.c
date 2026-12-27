// brawl_art_link.c — Link's weapons (ft_link.rel / sora_melee.rel), on the article framework of brawl_article.c: the Hero's Bow and its arrow
// (wnLinkBow, kind 4; wnLinkBowArrow, 5), the Gale Boomerang (wnLinkBoomerang, 3) and the Remote Bomb (an item, kind 1085 in the probe).
//
// The weapons' statuses and motions are the moveset's (PSA: brawl_article.c runs them); what is native is each class's start (activate),
// its energies and map contact, and the few events the scripts hand to code. Read with tools/brawl_lift.py from a RAM dump (docs/porting/
// brawl.md step 4; wnLinkBowArrow* in sora_melee.rel's map). Probe scenarios: tests/brawl/sp_link_*. Claims brawl.link.* (research/brawl).
//
// Article indexes (the data header's words; claim brawl.link.articles): 0 the bow (word 44: no scripts), 1 the arrow (word 46: three actions,
// the held, the flying and the stuck arrow), 2 the boomerang (word 42), 3 and 4 the Clawshot's (words 47, 48), 6 the bomb's.
#include "sm_xhit.h"
#include "brawl_article_int.h"
#include "brawl_kirby_copy.h"

#include <string.h>

#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_fxevent.h"
#include "brawl_hit.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_sound.h"
#include "brawl_status.h"

enum { IDX_BOW = 0, IDX_ARROW = 1, IDX_BOOMERANG = 2 };

bool brawl_link_code(u8 c) { return c == BRAWL_ARTC_LBOW || c == BRAWL_ARTC_LARROW || c == BRAWL_ARTC_BOOMERANG || c == BRAWL_ARTC_BOMB; }

static f32 pf(const BrawlArticleDef *d, u32 k) { return d && k < d->npf ? d->pf[k] : 0.0F; }
static s32 pint(const BrawlArticleDef *d, u32 k) { return d && k < d->npi ? d->pi[k] : 0; }

// The game's sin, cos and atan2 here are libm's (the boomerang's flight is exact to the probe's digits); polynomials of the same accuracy
// (no libm in the sim). sincos reduces to a quarter turn and uses Taylor terms; atan2 halves the angle twice before its series.
#define LK_PI 3.14159265358979323846F
static void lk_sincos(f32 x, f32 *s, f32 *c)
{
    while (x > LK_PI) x -= 2.0F * LK_PI;
    while (x < -LK_PI) x += 2.0F * LK_PI;
    // quadrant: x = q * pi/2 + r, |r| <= pi/4
    f32 q = x >= 0.0F ? (f32)(s32)(x / (0.5F * LK_PI) + 0.5F) : -(f32)(s32)(-x / (0.5F * LK_PI) + 0.5F);
    f32 r = x - q * (0.5F * LK_PI), r2 = r * r;
    f32 sr = r * (1.0F - r2 / 6.0F * (1.0F - r2 / 20.0F * (1.0F - r2 / 42.0F * (1.0F - r2 / 72.0F * (1.0F - r2 / 110.0F)))));
    f32 cr = 1.0F - r2 / 2.0F * (1.0F - r2 / 12.0F * (1.0F - r2 / 30.0F * (1.0F - r2 / 56.0F * (1.0F - r2 / 90.0F * (1.0F - r2 / 132.0F)))));
    switch (((s32)q % 4 + 4) % 4) {
    case 0: *s = sr, *c = cr; break;
    case 1: *s = cr, *c = -sr; break;
    case 2: *s = -sr, *c = -cr; break;
    default: *s = -cr, *c = sr; break;
    }
}
static f32 lk_atan(f32 z)   // |z| <= 1
{
    f32 k = 1.0F;
    for (int i = 0; i < 2; i++) {   // atan z = 2 atan(z / (1 + sqrt(1 + z^2)))
        z = z / (1.0F + sm_sqrtf(1.0F + z * z));
        k *= 2.0F;
    }
    f32 z2 = z * z;
    return k * z * (1.0F - z2 / 3.0F * (1.0F - 3.0F * z2 / 5.0F * (1.0F - 5.0F * z2 / 7.0F * (1.0F - 7.0F * z2 / 9.0F * (1.0F - 9.0F * z2 / 11.0F)))));
}
static f32 lk_atan2(f32 y, f32 x)
{
    if (x == 0.0F && y == 0.0F) return 0.0F;
    f32 ax = x < 0.0F ? -x : x, ay = y < 0.0F ? -y : y, a;
    if (ay <= ax) a = lk_atan(ay / ax);
    else a = 0.5F * LK_PI - lk_atan(ax / ay);
    if (x < 0.0F) a = LK_PI - a;
    return y < 0.0F ? -a : a;
}

// --- the arrow (claims brawl.link.arrow.*) -------------------------------------------------------------------------------------------
// The constants (wnLinkBowArrowData: the article struct's block): int 40 (Int_Init_Life of the held and flying arrow), floats 3.0 and 10.0
// (its speed at no charge and at the full charge), 4.0 and 12.0 (its damage), int 80 (the life it has stuck in the stage), float 0.053
// (gravity); the first float (1.3) is a model size.

// ref: wnLinkBowArrow::activate (0x809EED84): status 0 (Weapon::activate, Ground.setTestCollStop(1, 0), Kinetic.enableEnergy(2)), held on
// the bow: no place of its own (the probe's position is 0) until it is shot; status 0's init (StatusUniqProcess::initStatus 0x809EFA38):
// Int_Init_Life and Life from the data
static void bomb_start(World *w, Entity *owner, Entity *a);
enum { BM_HAVE = 2, BM_THROWN = 5, BM_END = 6, BM_BOOM = 7 };
enum { BMM_HAVE = 0, BMM_BOOM = 4, BMM_END = 5, BMM_BLINK = 6 };

void brawl_link_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    *motion0 = *status0 = -1;
    if (x->code == BRAWL_ARTC_LBOW) {   // the bow in his hand: presentation only, anchored to his motion like Pit's (brawl_pit_start)
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.facing = 0;
        *motion0 = *status0 = 0;
        x->visible = 1;
        return;
    }
    if (x->code == BRAWL_ARTC_LARROW) {
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        x->la_int[3] = x->la_int[4] = pint(d, 0);
        *status0 = 0;
        *motion0 = -1;
    }
    // ref: wnLinkBoomerang::activate (m93:138b8): status 0 (Haved: constrained to the hand) and at once status 1; held, it has no place of its
    // own (the probe's position is 0, its lr 1) until it is thrown
    if (x->code == BRAWL_ARTC_BOMB) {
        bomb_start(w, owner, a);
        *status0 = BM_HAVE;
        *motion0 = BMM_HAVE;
        return;
    }
    if (x->code == BRAWL_ARTC_BOOMERANG) {
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.facing = 1;
        *status0 = 1;
        *motion0 = -1;
    }
}

// ref: ftLinkTransactor::shootArticle (0x809E948C) -> wnLinkBowArrow::toFly (0x809EEF38): the arrow is put at the place of its model's node 2
// (held on the bow, the probe's place 5.366 ahead of Link and 10.16 above his feet: ground and air alike?), flies along the data's angle
// (IC 4003) at speed lo + charge x (hi - lo) (charge = the held frames over IC 4000, RA-Float 4), its damage lo + charge x (hi - lo) in
// frames of the data's second pair (RA-Basic 0, which the action's "Change Hitbox Damage" reads), then status 1
// (StatusUniqProcess::initStatus 0x809EFA38 case 1)
static void boom_throw(World *w, Entity *owner);

void brawl_link_eject(World *w, Entity *owner, u32 index)
{
    if (index == IDX_BOOMERANG) {
        boom_throw(w, owner);
        return;
    }
    if (index != IDX_ARROW) return;
    Entity *a = brawl_owner_article(w, owner, IDX_ARROW);
    if (!a || brawl_art(a)->status != 0) return;
    BrawlArtExt *x = brawl_art(a);
    const BrawlExt *xo = brawl_cext(owner);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 lr = (f32)owner->posture.facing;
    f32 charge = xo->ra_float[4] / brawl_ic_basic_f(w, owner, 4000);
    f32 ang = brawl_ic_basic_f(w, owner, 4003);
    f32 spd = pf(d, 1) + charge * (pf(d, 2) - pf(d, 1));
    f32 s, co;
    lk_sincos(ang, &s, &co);
    bool toon = brawl_char(w, owner)->base.kind == 0x29;   // (Toon Link's bow sits lower and nearer: fitted on the probe's first arrow position, claim brawl.toonlink.arrow-place)
    bool air = toon && owner->situation == SM_AIR;   // (the air bow's pose puts the arrow nearer: the probe's single air shot, claim brawl.toonlink.arrow-place)
    a->posture.pos = v3(owner->posture.pos.x + lr * (air ? 1.9503F : toon ? 5.2972F : 5.366F),
                        owner->posture.pos.y + (air ? 5.5759F : toon ? 7.026F : 10.1627F), 0.0F);
    if (brawl_char(w, owner)->base.kind == 0x05) {
        // Kirby's copies hold the bow lower (his hand): fitted on the probe's three arrows of each (tap, full charge, air); the Link copy's full draw puts the arrow
        // 0.47 nearer (claim brawl.kirby.copy-link)
        bool kt = brawl_kirby_copy(owner) && brawl_kirby_copy(owner)->kind == 0x29, ka = owner->situation == SM_AIR;
        f32 c1 = charge > 1.0F ? 1.0F : charge;
        f32 ox = kt ? (ka ? 2.9961F : 5.5907F) : ka ? 4.0477F : 7.1007F - 0.4684F * c1;
        f32 oy = kt ? 3.9382F : ka ? 3.8919F : 3.8633F + 0.0228F * c1;
        a->posture.pos = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, 0.0F);
    }
    a->posture.pos_prev = a->posture.pos;
    a->posture.facing = owner->posture.facing;
    x->speed[0] = lr * (spd * co);
    x->speed[1] = spd * s;
    x->accel[0] = 0.0F;
    x->accel[1] = -pf(d, 5);
    x->ra_int[0] = (s32)(pf(d, 3) + charge * (pf(d, 4) - pf(d, 3)));
    x->ra_int[1] = 0;
    x->ra_int[2] = (s32)xo->ra_float[4];
    x->detached = 1;   // (shot: no longer the fighter's to remove)
    brawl_art_change_status(w, a, 1);
    // (the action's "Change Hitbox Damage 0 RA-Basic0" follows its Change Subaction, whose first step makes the hitbox: the damage is the
    // charge's; and its concurrent loop first runs in the arrow's own fix position, after its fighter's)
    if (a->scripts[0].script) script_step(w, a, &a->scripts[0], x->rate, x->frame);
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (a->hit.hb[i].state != SM_HB_OFF) a->hit.hb[i].damage = (f32)x->ra_int[0];
    brawl_art_place_hitboxes(w, a);
    x->la_int[4]++;
}

// ref: soKineticEnergyNormal as the arrow's flight sets it: the speed falls by gravity, then the position moves by it. The probe's arrow
// moves 0.99 of the speed it reports on some frames and all of it on others, and what decides is not known (not the place, the speed or
// the fighter's pose): by the frames since the shot (RA-Basic 1) and the charge it left with (the frames held, RA-Basic 2) it is
// 0.99 for the first (charge - 18) frames of the charges past 18 and from the frame of the table on (fitted on every charge 0..25, claim
// brawl.link.arrow.step, divergence brawl.link.arrow-step)
static bool arrow_slow(s32 charge, s32 age, bool toon)
{
    if (toon) {   // Toon Link's, fitted the same way on every charge the bow gives (0..42 frames and the full 60; claim brawl.toonlink.arrow-step): slow for
                  // the first kToonFirst frames and from kToonOnset on
        static const u8 kToonFirst[43] = { 0, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5,
                                           5, 5, 5, 5, 5, 6, 6 };
        static const u8 kToonOnset[43] = { 23, 23, 23, 23, 24, 24, 24, 24, 24, 25, 25, 25, 25, 25, 25, 26, 26, 26, 26, 27, 27, 27, 27, 27, 28, 28, 28, 28, 29,
                                           29, 29, 29, 30, 30, 30, 30, 31, 31, 31, 31, 32, 32, 32 };
        if (charge < 0) charge = 0;
        if (charge > 42) return age <= 7;   // (the full charge, 60)
        return age <= kToonFirst[charge] || age >= kToonOnset[charge];
    }
    static const u8 kOnset[26] = { 12, 12, 12, 12, 11, 11, 11, 11, 11, 11, 10, 10, 10, 10, 10, 9, 9, 9, 8, 8, 7, 6, 5, 4, 3, 2 };
    if (charge < 0) charge = 0;
    if (charge > 25) charge = 25;
    return age >= kOnset[charge] || (charge > 18 && age <= charge - 18);
}

static void boom_move(World *w, Entity *a);
static void bomb_move(World *w, Entity *a);
static void bomb_stage(World *w, Entity *a);

bool brawl_link_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_BOOMERANG) {
        boom_move(w, a);
        return true;
    }
    if (x->code == BRAWL_ARTC_BOMB) {
        if (!x->fresh) bomb_move(w, a);
        return true;
    }
    if (x->code != BRAWL_ARTC_LARROW) return false;
    if (x->status != 1) return true;
    x->speed[1] += x->accel[1];
    x->ra_int[1]++;
    f32 k = arrow_slow(x->ra_int[2], x->ra_int[1], brawl_char(w, article_owner(w, a))->base.kind == 0x29 || x->kc == 0x29 + 1) ? 0.99F : 1.0F;   // (Kirby's Toon Link copy's arrow steps as Toon Link's)
    a->posture.pos.x += x->speed[0] * k;
    a->posture.pos.y += x->speed[1] * k;
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// The arrow's map contact (Ground.isTouch(255), requirement 0x0C of its flight's Change Action 2): a point 0.11 round, against floors,
// ceilings and walls, swept over its move; it stops where it met the line
static const f32 kArrowR = 0.11F;
static void boom_stage(World *w, Entity *a);

void brawl_link_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    if (x->code == BRAWL_ARTC_BOOMERANG) {
        boom_stage(w, a);
        return;
    }
    if (x->code == BRAWL_ARTC_BOMB) {
        bomb_stage(w, a);
        return;
    }
    if (x->code != BRAWL_ARTC_LARROW) return;
    // (the map correction after the one that stuck it pushes it out 0.0099 more: the probe's 0.75 then 0.7599 over a floor at 0.64)
    if (x->status == 2 && !x->ra_int[3]) {
        x->ra_int[3] = 1;
        a->posture.pos.y += 0.0099F;
        x->ground = 1;   // (the probe's "ground" and situation 0 from this frame)
    }
    if (x->status != 1) return;
    static const Vec2 kOut[SM_LINE_KIND_COUNT] = { { 0.0F, 1.0F }, { 0.0F, -1.0F }, { 1.0F, 0.0F }, { -1.0F, 0.0F } };
    for (s32 k = 0; k < SM_LINE_KIND_COUNT && !x->stage; k++) {
        Vec2 from = { a->posture.pos_prev.x - kArrowR * kOut[k].x, a->posture.pos_prev.y - kArrowR * kOut[k].y };
        Vec2 to = { a->posture.pos.x - kArrowR * kOut[k].x, a->posture.pos.y - kArrowR * kOut[k].y }, at;
        s32 line;
        if (!env_line_sweep(w, (u8)k, from, to, &at, &line)) continue;
        x->stage = 1;
        a->posture.pos.x = at.x + kArrowR * kOut[k].x;
        a->posture.pos.y = at.y + kArrowR * kOut[k].y;
    }
}

// The arrow's status changes (after the common bookkeeping, before its entry script): stuck in the stage, it stops (StatusUniqProcess::
// initStatus case 2: Int_Init_Life and Life from the data's second int)
void brawl_link_status(World *w, Entity *a, s32 status)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code == BRAWL_ARTC_BOOMERANG && status == 3) {   // ref: StatusUniqProcessTurn::initStatus (m93:14c1c)
        x->accel[0] = x->accel[1] = 0.0F;
        x->la_float[1] += x->la_float[1] <= 0.0F ? LK_PI : -LK_PI;
        x->ra_int[0] = pint(d, 2);
        return;
    }
    if (x->code != BRAWL_ARTC_LARROW) return;
    if (status == 2) {
        x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
        x->la_int[3] = x->la_int[4] = pint(d, 1);
    }
}

// Requirements of the arrow's scripts: 0x3E (the stuck action's "Or !req3E" ends it when false) holds while it stays in the stage it met
bool brawl_link_requirement(World *w, Entity *a, u32 req, bool *v)
{
    (void)w;
    if (brawl_cart(a)->code != BRAWL_ARTC_LARROW) return false;
    if ((req & 0xFFFF) == 0x3E) {
        *v = brawl_cart(a)->status == 2;
        return true;
    }
    return false;
}

// The boomerang is gone (Weapon::deactivate -> the owner's notifyEventLink case 60 for an article of kind 3): LA-Bit 61, "a boomerang is out", off
void brawl_link_removed(World *w, Entity *a)
{
    Entity *o = article_owner(w, a);
    if (o && o->kind == SM_KIND_FIGHTER) brawl_ext(o)->la_bit[1] &= ~(1u << (61 - 32));
}

// ref: SpecialBow::exitStatus (0x809E98EC): Article.removeExist for the bow and its arrow: the arrow still in the bow goes; one that was shot is
// out of the fighter's hands (the probe's stuck arrow stays its 80 frames after the move ends)
void brawl_link_unlink(World *w, Entity *owner)
{
    brawl_art_remove_index(w, owner, IDX_BOW);
    brawl_art_remove_index(w, owner, IDX_ARROW);
}

// --- the boomerang (claims brawl.link.boomerang.*) ---------------------------------------------------------------------------------------
// wnLinkBoomerang (ft_link.rel, the article struct of data header word 42: statuses 1 held, 2 outbound, 3 inbound). The constants (floats
// -4.15 the ground shape's offset, 2.4 and 3.1 the speed of a throw and of a smash throw, -20 and -30 the model's turns, 0.047 the slowing
// and the inbound speed gain, 3.0 the inbound top speed, 0.3 the speed it turns at, 0.5236 the wall angle, 0.01309 the inbound steering
// per frame, 9 the catch distance; ints 140 and 170 the frames of a throw and of a smash throw, 140 the inbound steering frames, 19 the
// owner's node it flies back to: its WaistN).

enum { BOOM_NODE = 19, BOOM_NODE_TOON = 14 };   // (Toon Link's skeleton has WaistN at 14: fitted, claim brawl.toonlink.boomerang-node)

// ref: m93:a600 (ftLinkTransactor): the throw's angle from the stick: its direction (up and down only past IC 4010) within IC 4011, mirrored
// for a fighter facing left, in 0..2 pi
static f32 boom_angle(World *w, const Entity *owner)
{
    const BrawlExt *xo = brawl_cext(owner);
    f32 lr = (f32)owner->posture.facing;
    f32 f30 = 0.0F, sy = xo->pad.stick[1];
    if ((sy < 0.0F ? -sy : sy) > brawl_ic_basic_f(w, (Entity *)owner, 4010)) {
        f32 t = lk_atan2(sy, xo->pad.stick[0] * lr);
        f32 lim = brawl_ic_basic_f(w, (Entity *)owner, 4011);
        f30 = t > lim ? lim : t < -lim ? -lim : t;
    }
    if (lr == -1.0F) f30 = f30 < 0.0F ? -LK_PI - f30 : LK_PI - f30;
    if (f30 < 0.0F) f30 += 2.0F * LK_PI;
    return f30;
}

// ref: wnLinkBoomerang::toFly (m93:13a38), called by m93:a548 (Article Event 02 on article 2): it leaves the hand's place (the boomerang
// model's node 3 held out in front: 15.41 ahead of and 13.02 above Link's feet on the ground, 15.77 and 14.25 in the air), flies along the
// stick's angle at 2.4 (3.1 for a smash throw, RA-Bit 17), slowing by 0.047 along its heading
static void boom_throw(World *w, Entity *owner)
{
    Entity *a = brawl_owner_article(w, owner, IDX_BOOMERANG);
    if (!a || brawl_art(a)->status != 1) return;
    BrawlArtExt *x = brawl_art(a);
    BrawlExt *xo = brawl_ext(owner);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    bool smash = (xo->ra_bit[0] >> 17) & 1;
    f32 lr = (f32)owner->posture.facing;
    f32 ang = boom_angle(w, owner), s, co;
    lk_sincos(ang, &s, &co);
    bool air = owner->situation == SM_AIR;
    bool toon = brawl_char(w, owner)->base.kind == 0x29;   // (Toon Link's hand place: 11.83 ahead and 6.65 above his feet on the ground, 10.97 and 6.75 in the air; claim brawl.toonlink.boomerang-place)
    a->posture.pos = toon ? v3(owner->posture.pos.x + lr * (air ? 10.9665F : 11.8296F), owner->posture.pos.y + (air ? 6.7469F : 6.6532F), 0.0F)
                          : v3(owner->posture.pos.x + lr * (air ? 15.773F : 15.412F), owner->posture.pos.y + (air ? 14.248F : 13.0243F), 0.0F);
    a->posture.pos_prev = a->posture.pos;
    a->posture.facing = owner->posture.facing;
    f32 v = smash ? pf(d, 2) : pf(d, 1);
    x->speed[0] = v * co;
    x->speed[1] = v * s;
    x->accel[0] = -pf(d, 5) * co;
    x->accel[1] = -pf(d, 5) * s;
    x->la_int[5] = smash ? pint(d, 1) : pint(d, 0);
    x->la_float[1] = ang;
    x->la_bit |= 1u << 3;
    x->la_bit &= ~(1u << 4);
    xo->la_bit[1] |= 1u << (61 - 32);   // LA-Bit 61: a boomerang is out (the next throw is the empty-handed one, and exiting the move leaves it be)
    brawl_art_change_status(w, a, 2);
    if (a->scripts[0].script) script_step(w, a, &a->scripts[0], 0.0F, x->frame);
    brawl_art_place_hitboxes(w, a);
}

// The owner's node as the boomerang steers to it and is caught on it (Link.getParentModelNodeGlobalPosition)
static bool boom_target(World *w, const Entity *a, Vec3 *out)
{
    Entity *o = article_owner(w, a);
    if (!o) return false;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, o, m);
    s32 bn = brawl_char(w, o)->base.kind == 0x29 ? BOOM_NODE_TOON : BOOM_NODE;
    if (bn >= (s32)nb) return false;
    *out = v3(m[bn].m[3][0], m[bn].m[3][1], 0.0F);
    return true;
}

static f32 wrap_pi(f32 a)
{
    if (a < -LK_PI) return a + 2.0F * LK_PI;
    if (a > LK_PI) return a - 2.0F * LK_PI;
    return a;
}

// ref: soKineticEnergyNormal with the throw's slowing (outbound and held: the speed falls by the acceleration, then the position moves); the
// inbound status (StatusUniqProcessTurn::execStatus m93:14d9c) steers the heading to the owner's node by at most 0.01309 a frame for 140
// frames and sets the speed to 0.047 more than it had, at most 3.0
static void boom_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->fresh) return;
    if (x->status == 3) {
        f32 ang = x->la_float[1];
        Vec3 t;
        if (!((x->la_bit >> 4) & 1) && x->ra_int[0] > 0 && boom_target(w, a, &t)) {
            f32 want = wrap_pi(lk_atan2(t.y - a->posture.pos.y, t.x - a->posture.pos.x));
            f32 diff = wrap_pi(want - ang);
            f32 lim = pf(d, 9);
            diff = diff > lim ? lim : diff < -lim ? -lim : diff;
            ang += diff;
            x->la_float[1] = ang;
            x->ra_int[0]--;
        }
        f32 spd = sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]) + pf(d, 5);
        if (spd > pf(d, 6)) spd = pf(d, 6);
        f32 s, co;
        lk_sincos(ang, &s, &co);
        x->speed[0] = spd * co;
        x->speed[1] = spd * s;
    } else if (x->status == 2) {
        x->speed[0] += x->accel[0];
        x->speed[1] += x->accel[1];
    }
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
}

// ref: StatusUniqProcessTurn::execFixPos (m93:150d4): inbound, within 9 of the owner's node it is caught: the owner is told (Link.sendEventParents,
// event 2104), which puts him in his catch (ftLink::notifyEventLink m93:997c, from most of the ground and air statuses but the jumps'), and
// the boomerang is held again (status 1); if the owner takes no catch it goes
// Outbound its ground shape is a circle of radius 2.0 centred 4.15 under it (the data's first float; the probe's flight along a floor rides at
// 6.8 over a floor at 0.64): a line it meets sets the stage requirement and its action's 0C 06 bounces it off (boom_bounce)
static const f32 kBoomR = 2.0F;
static void boom_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->status == 2) {
        static const Vec2 kOut[SM_LINE_KIND_COUNT] = { { 0.0F, 1.0F }, { 0.0F, -1.0F }, { 1.0F, 0.0F }, { -1.0F, 0.0F } };
        f32 oy = pf(d, 0);
        for (s32 k = 0; k < SM_LINE_KIND_COUNT && !x->stage; k++) {
            Vec2 from = { a->posture.pos_prev.x - kBoomR * kOut[k].x, a->posture.pos_prev.y + oy - kBoomR * kOut[k].y };
            Vec2 to = { a->posture.pos.x - kBoomR * kOut[k].x, a->posture.pos.y + oy - kBoomR * kOut[k].y }, at;
            s32 line;
            if (!env_line_sweep(w, (u8)k, from, to, &at, &line)) continue;
            x->stage = 1;
            x->touch_n[0] = kOut[k].x, x->touch_n[1] = kOut[k].y;
            if (kOut[k].x != 0.0F) a->posture.pos.x = at.x + (kBoomR + 0.01F) * kOut[k].x;
            else a->posture.pos.y = at.y - oy + (kBoomR + 0.01F) * kOut[k].y;
        }
        return;
    }
    if (x->status != 3 || ((x->la_bit >> 4) & 1)) return;
    Vec3 t;
    Entity *o = article_owner(w, a);
    if (!o || !boom_target(w, a, &t)) return;
    f32 dx = t.x - a->posture.pos.x, dy = t.y - a->posture.pos.y;
    if (sm_sqrtf(dx * dx + dy * dy) > pf(d, 11)) return;
    if (brawl_link_catch(w, o)) brawl_art_change_status(w, a, 1);
    else x->remove = 1;
}

// ref: wnLinkBoomerang::notifyEventAnimCmd (m93:13f5c) event 6 (its outbound action's loop on a line met): head-on into a wall in front of it
// (the normal and the velocity 120 degrees apart or more: IC 4008 over a right angle) it turns back (status 3); anything else reflects the
// velocity about the surface's normal at the same speed, slowing again along the new heading
void brawl_link_bounce(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code != BRAWL_ARTC_BOOMERANG || x->status != 2) return;
    f32 nx = x->touch_n[0], ny = x->touch_n[1];
    f32 vx = x->speed[0], vy = x->speed[1];
    f32 lr = (f32)a->posture.facing;
    bool floorlike = ny != 0.0F;
    if (!floorlike && nx * -lr > 0.0F) {   // a wall in front: the normal faces back against the flight
        f32 vl = sm_sqrtf(vx * vx + vy * vy);
        f32 cs = vl > 0.0F ? (nx * vx + ny * vy) / vl : 0.0F;   // the normal is a unit vector
        f32 sn, cn;
        lk_sincos(pf(d, 8), &sn, &cn);
        if (cs <= -sn) {   // cos(angle) <= cos(pi/2 + IC 4008) = -sin(IC 4008)
            brawl_art_change_status(w, a, 3);
            return;
        }
    }
    f32 dot = nx * vx + ny * vy;
    vx -= 2.0F * nx * dot;
    vy -= 2.0F * ny * dot;
    f32 vl = sm_sqrtf(vx * vx + vy * vy);
    x->speed[0] = vx;
    x->speed[1] = vy;
    if (vl > 1e-5F) {
        x->accel[0] = -(pf(d, 5) / vl) * vx;
        x->accel[1] = -(pf(d, 5) / vl) * vy;
    }
    x->la_float[1] = lk_atan2(vy, vx);
}

// --- the Remote Bomb (claims brawl.link.bomb.*) ------------------------------------------------------------------------------------
// An item in the game (the probe's kind 1085, itKind 85; ItmLinkBomb, its statuses and params in the item files, which are not read here:
// the machine below is the probe's, as for Snake's grenade): made by SpecialLw's fix position once the pull sets RA-Bit 17 and taken
// into Link's hand (ItemManage.haveItem), where it burns for 299 frames (blinking, motion 6 at double rate, for the last 95) and goes
// off in his hand; thrown by Item_Throw's "Throw Item" it flies under gravity 0.049 and goes off the moment it meets a floor or a fighter
// (state 7: a 5% blast, radius 12, angle 70, kbg 90, bkb 40, for as many frames as its hit's hitlag, then state 6 for one frame). The
// states and motions are the grenade's numbers (2 in the hand, 5 thrown, 7 the blast, 6 its end; motions 0, 4, 5, 6).
#define BM_FUSE 299
#define BM_BLINK_AT 95    /* frames left when it starts to blink */
#define BM_GRAVITY 0.049F
#define BM_TERMINAL 2.3F   /* its fall speed at most */
#define BM_RADIUS 1.66F
#define BM_HAND_BONE 67   /* RHaveN */

// A vector length (0 for a vanishing one)
static f32 link_len(f32 x, f32 y)
{
    f32 s = x * x + y * y;
    return s <= 1.17549435e-38F ? 0.0F : sm_sqrtf(s);
}

static Entity *bomb_of(World *w, const Entity *owner, s32 status)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (brawl_is_article(a) && article_owner(w, a) == owner && brawl_cart(a)->code == BRAWL_ARTC_BOMB && !brawl_cart(a)->remove &&
            brawl_cart(a)->status == status)
            return a;
    }
    return NULL;
}

// ItemManage.haveItem's answers for the common statuses' item terms (requirements 0x1F, 0x20, IC 20009 and 21026): the bomb in his hand
// is item kind 85, its wait animation 5 (WaitItem) and its trait word 8 (the light throw)
bool brawl_link_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait)
{
    const Entity *b = bomb_of(w, e, BM_HAVE);
    if (!b) return false;   // (any fighter's: a caught bomb is his, claim brawl.item.catch)
    *kind = brawl_cart(b)->la_int[10] ? 91 : 85;   // (ItmToonLinkBomb is itKind 91)
    *wait_kind = 5;
    *trait = 8;
    return true;
}

// Link's SpecialLw fix position (m93:f750): once RA-Bit 17 is up and RA-Bit 18 not, the bomb is made and put in his hand
void brawl_link_bomb_make(World *w, Entity *owner)
{
    BrawlExt *xo = brawl_ext(owner);
    if (!((xo->ra_bit[0] >> 17) & 1) || ((xo->ra_bit[0] >> 18) & 1)) return;
    bool free_slot = true;
    for (s32 i = 0; i < w->nentities; i++) {   // Article.isGeneratable(6): one at a time
        const Entity *b = &w->entities[i];
        if (brawl_is_article(b) && article_owner(w, b) == owner && brawl_cart(b)->code == BRAWL_ARTC_BOMB && !brawl_cart(b)->remove)
            free_slot = false;
    }
    if (free_slot) brawl_art_make(w, owner, 6, NULL);
    xo->ra_bit[0] |= 1u << 18;
}

static void bomb_enter(World *w, Entity *a, int st, int mot)
{
    BrawlArtExt *x = brawl_art(a);
    brawl_art_change_status(w, a, st);
    brawl_art_change_motion(w, a, mot);
    x->rate = st == BM_BOOM ? 0.0F : 1.0F;
    // the item motions' own smoke (11 00 with node -1: ef_common[51] BoundSmoke at a blast on the floor that arrives with speed, and on the end frame of a fall at
    // terminal speed or of a drop (fitted on the traced throws, not the item's code); ef_common[34] EraseSmoke when the end begins; probe sp_link_bomb*, as Snake's grenade; claim brawl.link.bomb-fx)
    const Vec3 z = v3(0.0F, 0.0F, 0.0F);
    if (st == BM_END) {
        brawl_sound_play(w, a, BSND_ITEM_VANISH);   // (snd_se_item_Item_vanish when the end motion begins: 8111, the probe's sndModPlay of the item)
        if (x->la_int[7] && (x->la_float[0] >= BM_TERMINAL || x->la_float[0] == 0.0F)) brawl_art_effect(w, a, 51u, -1, z, z, 1.0F, false, false);
        brawl_art_effect(w, a, 34u, -1, z, z, 1.0F, false, false);
    }
}

static bool bomb_hand(World *w, Entity *a, Vec3 *out)
{
    Entity *o = article_owner(w, a);
    Mat43 m[SM_MAX_BONES];
    if (!o) return false;
    u32 nb = brawl_skel_pose(w, o, m);
    s32 hk = brawl_char(w, o)->base.kind;
    bool toon = hk == 0x29;   // (Toon Link's RHaveN is node 70; the offset is fitted on the held bomb's logged places, claim brawl.toonlink.bomb-hand)
    if (hk != 0x02 && !toon) {   // (caught by another fighter: his own RHaveN, the node itself; claim brawl.item.catch)
        s32 hb = brawl_have_node(w, o, nb);
        if (hb < 0) return false;
        *out = v3(m[hb].m[3][0], m[hb].m[3][1], m[hb].m[3][2]);
        return true;
    }
    u32 bone = toon ? 70u : (u32)BM_HAND_BONE;
    if (nb <= bone) return false;
    *out = mat43_apply(&m[bone], toon ? v3(-0.6165F, -0.0510F, -0.1589F) : v3(-0.0185F, -0.1534F, -0.0018F));
    return true;
}

static s32 owner_lr(World *w, Entity *a)
{
    const Entity *o = article_owner(w, a);
    return o ? o->posture.facing : 1;
}

// A bomb in the air can be caught by whoever stands before it (claim brawl.item.catch)
bool brawl_bomb_catchable(const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    return x->code == BRAWL_ARTC_BOMB && !x->remove && x->status == BM_THROWN;
}

// 1F 00 Pickup Item on the flying bomb `a`: it is his (owner and credit), in his hand again with the fuse and the motion it had (the probe: the fuse of a bomb caught
// at tick 281 of its 299 from the pull burns out in the catcher's hand at 535 as if never thrown; its place stays where it flew in the tick of the event)
void brawl_bomb_take(World *w, Entity *e, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    article_hand_over(w, a, e);
    x->speed[0] = x->speed[1] = 0.0F;
    x->detached = 0;
    x->la_int[9] = 0;
    brawl_art_change_status(w, a, BM_HAVE);
}

static void bomb_start(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->la_int[0] = BM_FUSE;
    x->la_int[10] = brawl_char(w, owner)->base.kind == 0x29;   // (Toon Link's bomb)
    a->posture.facing = 1;
    a->situation = SM_AIR;
    a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
    // (no pick-up sound here: the probe plays none for Link's pull, only the catch of another fighter's (notifyHaveItem, brawl_item_pickup); claims brawl.link.bomb-sound, brawl.item.catch)
}

// The blast: state 7, motion 4, its hitbox at the item
// A thrown bomb's blast is stronger the faster it goes off: its power is 4.6 + 2 x the speed (at most 2.3), times the hitbox's 5 / 5 here (the
// probe's 7.66 x 1.05 at speed 1.3497, 8.81 at 1.8955, 9.66 from 2.3 up; a dropped or held bomb goes off at the plain 5; claim
// brawl.link.bomb.power)
static f32 bomb_power_mul(f32 v, bool toon)
{
    if (v > 2.3F) v = 2.3F;
    // (Toon Link's: 1 at rest to 2.4 at the fall speed's limit, fitted on the probe's self-hits at 0 and 2.3: claim brawl.toonlink.bomb)
    return toon ? 1.0F + (v / 2.3F) * 1.3999999F : (4.6F + 2.0F * v) / 5.0F;
}

static void bomb_boom(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status == BM_HAVE) {   // going off in the hand: where the hand has it, 1.79 toward his back (the probe's blast stands there)
        Vec3 hand;
        if (bomb_hand(w, a, &hand)) a->posture.pos = v3(hand.x - (f32)owner_lr(w, a) * 1.7867F, hand.y, hand.z);
    }
    bomb_enter(w, a, BM_BOOM, BMM_BOOM);
    brawl_sound_play(w, a, 80);   // (the blast: sndModPlay 80 on the item in every bomb trace, with ItemLanding 8114 on a floor; claim brawl.link.bomb-sound)
    // the blast's effect (the item motion's 11 00: ef_common[24] PtcCommonBombA on node 3) and the camera quake the item asks for with it
    // (cmReqQuake on the same tick; its length is a guess, divergence brawl.link.fx-left). claim brawl.link.bomb-fx
    // (Toon Link's own: ef_toonlink[7] PtcToonlinkBomb at 0.9, no ef_common one; probe sp_toonlink_bomb*, claim brawl.toonlink.bomb-fx)
    if (x->la_int[10]) brawl_art_effect(w, a, (0x2Au << 16) | 7u, 3, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 0.9F, false, false);
    else brawl_art_effect(w, a, 24u, 3, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
    brawl_gfx_quake(w, a, 4);
    if (x->la_int[7] && x->la_float[0] > 0.0F) brawl_art_effect(w, a, 51u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
    x->ground = 0;
    bool toon = x->la_int[10] != 0;
    x->atk_mul = x->status == BM_BOOM && x->la_float[0] > 0.0F ? bomb_power_mul(x->la_float[0], toon) : 1.0F;
    // (Toon Link's bomb blast: 3%, kbg 70; claim brawl.toonlink.bomb)
    brawl_art_hitbox(w, a, 0, toon ? 3.0F : 5.0F, 70, toon ? 70.0F : 90.0F, 40.0F, 0.0F, 12.0F, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND | SM_HBF_AIR, (1u << 22) | ((toon ? 1u : 11u) << 9), 5);   // (the hit sound: type 11 level 0 for Link's, 1 for Toon Link's: the probe's hitbox data)
    x->la_int[2] = 0;
}

static bool bomb_touches_fighter(World *w, Entity *a, f32 r, bool founder)
{
    const Entity *fdr = world_entity(w, a->art.spawner);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f == article_owner(w, a)) continue;   // (not the thrower)
        // (another game's fighter too: its game tests its body (the bomb flew through it and went off on nothing))
        if (f->game != SM_GAME_BRAWL) {
            if (f->hit.body.state < 2 && f->hit.body.timed < 2 && xg_grab_touch_loopback(w, a, f, a->posture.pos, a->posture.pos, r)) return true;
            continue;
        }
        // (a bomb a fighter caught and threw back does not go off on the Link who made it: it bounces off him, `founder` asks for that one alone; claim brawl.item.catch)
        if ((f == fdr) != founder) continue;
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

// The frame the blast ends on still steps the item's energy: gravity, then the move (the floor's bounce carries it on; held, it drops 0.049), z gone
// A blast that hit someone on the floor leaves no bounce (the probe's end frame only drops 0.049 and is lifted out of the floor again).
static void bomb_end_step(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    // (Toon Link's blast keeps the bounce's speed after a hit: the probe's end frame is lifted 0.87 after the self-hit of a fall at the limit; claim brawl.toonlink.bomb)
    if (x->la_int[7] && x->la_int[6] && x->la_int[10] == 0) x->speed[0] = x->speed[1] = 0.0F;
    x->speed[1] -= BM_GRAVITY;
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->posture.pos.z = 0.0F;
    if (x->la_int[7]) {
        f32 fd;
        if (env_floor_below(w, (Vec2){ a->posture.pos.x, a->posture.pos.y }, &fd) >= 0 && -fd < BM_RADIUS)
            a->posture.pos.y = a->posture.pos.y + fd + BM_RADIUS + 0.01F;
    }
}

static void bomb_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    // the shield stays off his arm while he holds it (SpecialLw's Model Changer 2 -> 1 is kept by the item's Have state, restored when it leaves
    // his hand: presentation, claim brawl.link.bomb-shield)
    Entity *own = article_owner(w, a);
    if (own && own->kind == SM_KIND_FIGHTER && (brawl_char(w, own)->base.kind == 0x02 || brawl_char(w, own)->base.kind == 0x29)) {
        if (x->status == BM_HAVE) brawl_ext(own)->vis_ev[2] = 2, x->la_int[9] = 1;
        else if (x->la_int[9]) brawl_ext(own)->vis_ev[2] = 0, x->la_int[9] = 0;
    }
    if (x->status == BM_END) {
        x->remove = 1;
        return;
    }
    if (x->status == BM_BOOM && x->la_int[2] > 0) {   // frozen by its blast's hit
        if (--x->la_int[2] > 0) return;
        bomb_enter(w, a, BM_END, BMM_END);
        bomb_end_step(w, a);
        return;
    }
    if (x->status == BM_HAVE) {
        Vec3 hand;
        if (bomb_hand(w, a, &hand)) a->posture.pos = hand;
        // the burning fuse's spark on the item's node 6, asked for by its motion at frame 10 (the item motion's 11 01: ef_link[15] PtcLinkBombSpark;
        // probe sp_link_bomb* ecNew at the 10th tick after the making, ecEnd 9 ticks after the blast: it goes with the item). claim brawl.link.bomb-fx
        if (!x->la_int[8] && x->frame >= 10.0F) {
            x->la_int[8] = 1;
            // (Toon Link's: ef_toonlink[8] PtcToonlinkBombSpark; claim brawl.toonlink.bomb-fx)
            bool toon = x->la_int[10] != 0;
            brawl_art_effect(w, a, toon ? ((0x2Au << 16) | 8u) : ((3u << 16) | 15u), 6, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, true, true);
        }
    } else if (x->status == BM_THROWN) {
        x->la_int[11]++;
        x->speed[1] -= BM_GRAVITY;
        if (x->speed[1] < -BM_TERMINAL) x->speed[1] = -BM_TERMINAL;
        a->posture.pos.x += x->speed[0];
        a->posture.pos.y += x->speed[1];
        a->posture.pos.z = 0.0F;
    }
    const Stage *st = world_stage(w);
    if (st && x->status == BM_THROWN &&
        (a->posture.pos.x < st->blast.left || a->posture.pos.x > st->blast.right || a->posture.pos.y < st->blast.bottom ||
         a->posture.pos.y > st->blast.top)) {   // out of play: its end (one frame), then gone
        bomb_enter(w, a, BM_END, BMM_END);
        return;
    }
    if (x->status == BM_BOOM) {   // a blast that hit nobody lasts its one frame
        bomb_enter(w, a, BM_END, BMM_END);
        bomb_end_step(w, a);
        return;
    }
    {   // (the blinking motion is 173 frames long, Toon Link's bomb's 69)
        f32 blink_len = x->la_int[10] ? 69.0F : 173.0F;
        if (x->status == BM_HAVE && x->motion == BMM_BLINK && x->frame >= blink_len) x->frame -= blink_len;
    }
    if (--x->la_int[0] == BM_BLINK_AT) {   // the last 95 frames: the blinking motion at double rate
        brawl_art_change_motion(w, a, BMM_BLINK);
        x->rate = 2.0F;
        x->frame = 0.0F;
    }
    if (x->la_int[0] <= 0) bomb_boom(w, a);
}

// Its map contact and its fighter contact: thrown, the first floor or fighter it meets sets it off (a sphere of radius 1.66 under it; the
// floor's bounce carries on into the end frame: both kept 0.4, y reversed)
static void bomb_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    if (x->status != BM_THROWN) return;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y - BM_RADIUS }, to = { a->posture.pos.x, a->posture.pos.y - BM_RADIUS }, at;
    s32 line;
    if (x->speed[1] <= 0.0F && env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) {
        x->la_float[0] = link_len(x->speed[0], x->speed[1]);
        a->posture.pos.y = at.y + BM_RADIUS + 0.01F;
        x->speed[0] *= 0.4F;
        x->speed[1] *= -0.4F;
        x->stage = 1;
        x->la_int[7] = 1;   // (it went off on the floor)
        brawl_sound_play(w, a, BSND_ITEM_LANDING);   // (8114 with the blast, the item landing)
        bomb_boom(w, a);
        return;
    }
    // (a bomb let go inside the floor's reach, the down throw's, goes off at once and is lifted out)
    f32 fd;
    s32 fl = env_floor_below(w, (Vec2){ a->posture.pos.x, a->posture.pos.y }, &fd);
    if (x->speed[1] <= 0.0F && fl >= 0 && -fd < BM_RADIUS) {
        x->la_float[0] = link_len(x->speed[0], x->speed[1]);
        a->posture.pos.y = a->posture.pos.y + fd + BM_RADIUS + 0.01F;
        x->speed[0] *= 0.4F;
        x->speed[1] *= -0.4F;
        if (x->la_int[10] && x->la_float[0] <= 0.0F) x->speed[1] = 1.2936F;   // (Toon Link's dropped bomb is lifted 1.24 on its end frame: fitted)
        x->stage = 1;
        x->la_int[7] = 1;   // (it went off on the floor)
        brawl_sound_play(w, a, BSND_ITEM_LANDING);   // (8114 with the blast, the item landing)
        bomb_boom(w, a);
        return;
    }
    if (bomb_touches_fighter(w, a, 1.14F, false)) {
        x->la_float[0] = link_len(x->speed[0], x->speed[1]);
        bomb_boom(w, a);
        return;
    }   // (the contact radius: between 0.675 and 1.604 by the probe's throw into Fox)
    // the bomb Fox caught and threw back meets Link, who made it: it turns away, 0.2 of its speed back and 1.25 up (the probe's sp_link_bomb_catch_throw: it stands 2.3 from
    // his body at the first tick of the bounce, 3.2 the tick before; vy' = 0.2 vy + 1.25 fitted on the one bounce)
    const Entity *fdr = world_entity(w, a->art.spawner);
    if (fdr && article_owner(w, a) != fdr && (fdr->posture.pos.x - a->posture.pos.x) * x->speed[0] > 0.0F && bomb_touches_fighter(w, a, 2.8F, true)) {   // (once: it leaves him)
        x->speed[0] *= -0.2F;
        x->speed[1] = 0.2F * x->speed[1] + 1.25F;
    }
}

// Fighter::notifyThrowItem's effects: the motion (Light_Throw*, 255..288) picks a smoke from the table at [[[0x80b88268]+0x58]] (ef_common index,
// rotation about y in degrees, the smash flash's index: 12 bytes a row), requested at the fighter's origin, and a smash throw's SmashFlash on the
// item-holding hand node. Read from the dump; probe: sp_link_bomb_throw / _back / _up / _smash / _drop. claim brawl.link.throw-fx
void brawl_item_throw_fx(World *w, Entity *owner, s32 mot, s32 hand)
{
    static const struct { u8 id; s16 rot; u8 flash; } kRow[34] = {
        { 39, 0, 0 }, { 39, 0, 0 }, { 7, 0, 0 }, { 7, 0, 0 }, { 40, 0, 16 }, { 40, 0, 16 }, { 42, 0, 16 }, { 42, 0, 16 }, { 10, 0, 0 },
        { 10, 0, 0 }, { 10, 0, 0 }, { 8, 0, 0 }, { 8, 0, 0 }, { 39, 0, 16 }, { 39, 0, 16 }, { 41, 0, 16 }, { 41, 0, 16 }, { 28, 0, 0 },
        { 28, 180, 0 }, { 28, 0, 0 }, { 28, 0, 0 }, { 33, 0, 0 }, { 33, 180, 0 }, { 7, 0, 0 }, { 7, 0, 0 }, { 40, 0, 16 }, { 40, 180, 16 },
        { 42, 0, 16 }, { 42, 0, 16 }, { 33, 0, 16 }, { 39, 0, 16 }, { 39, 180, 16 }, { 41, 0, 16 }, { 41, 0, 16 },
    };
    if (mot < 255 || mot > 288) return;
    const u32 k = (u32)(mot - 255);
    brawl_art_effect(w, owner, kRow[k].id, 0, v3(0.0F, 0.0F, 0.0F), v3(0.0F, (f32)kRow[k].rot, 0.0F), 1.0F, false, false);
    if (kRow[k].flash) brawl_art_effect(w, owner, kRow[k].flash, hand,v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
}

// ref: ftItem "Throw Item" (1F 0E; the LightThrow* motions): the bomb leaves at the event's offset from Link and the speed the throw's
// motion gives (fitted on the probe's throws, claim brawl.link.bomb.throw): LightThrowF 1.2889 out and 0.5473 up, its smash version
// (LightThrowF4) 1.8523 and 0.5001, the back throw the same behind, the up throw 2.95 straight up, the down throw drops it
void brawl_link_throw_item(World *w, Entity *owner, f32 ox, f32 oy, bool placed)
{
    Entity *a = bomb_of(w, owner, BM_HAVE);
    if (!a) return;
    BrawlArtExt *x = brawl_art(a);
    s32 mot = brawl_ext(owner)->motion;
    f32 lr = (f32)owner->posture.facing;
    {   // (the hand node of whoever throws it: Link's 67, Toon Link's 70 is the effect's own; a fighter who caught it: his RHaveN)
        Mat43 hm[SM_MAX_BONES];
        s32 hn = brawl_have_node(w, owner, brawl_skel_pose(w, owner, hm));
        brawl_item_throw_fx(w, owner, mot, hn >= 0 ? hn : BM_HAND_BONE);
    }
    brawl_sound_play(w, owner, BSND_ITEM_THROW);   // (claim brawl.link.bomb-sound)
    f32 vx = 0.0F, vy = 0.0F, dir = 1.0F;   // (the back throws turn him first: his lr is already the throw's)
    bool toon = x->la_int[10] != 0;   // (Toon Link's bomb throws slower: the probe's first steps, claim brawl.toonlink.bomb)
    switch (mot) {
    case 255: case 258: case 263: case 264: case 268: vx = toon ? 1.2183F : 1.2889454F, vy = toon ? 0.5321F : 0.547322F; break;     // forward (normal)
    case 259: case 272: vx = toon ? 1.7508F : 1.852307F, vy = toon ? 0.4862F : 0.500073F; break;                                 // forward (smash)
    case 256: case 265: case 269: vx = toon ? 1.2183F : 1.2889454F, vy = toon ? 0.5321F : 0.547322F; break;                        // back (normal)
    case 260: vx = toon ? 1.7508F : 1.852307F, vy = toon ? 0.4862F : 0.500073F; break;                                           // back (smash)
    case 257: case 261: case 266: case 270: vx = 0.0F, vy = toon ? 2.8700F : 2.9520F; break;                // up
    default: break;                                                                       // down / drop
    }
    x->la_int[11] = 0;   // (ticks in flight: the render turns the ball with them)
    brawl_art_change_status(w, a, BM_THROWN);   // (the motion goes on: the probe's frame counter runs from the item's making)
    if (placed)   // 1F 01 (the up throw, no offsets): from the hand, which the probe puts 1.915 behind him, 23.04 up and 0.413 off the plane
        a->posture.pos = toon ? v3(owner->posture.pos.x, owner->posture.pos.y + 16.0F, 0.0F)
                              : v3(owner->posture.pos.x + lr * 1.9148F, owner->posture.pos.y + 23.0370F, -lr * 0.41280F);
    else
        a->posture.pos = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, 0.0F);
    a->posture.pos_prev = a->posture.pos;
    a->posture.facing = owner->posture.facing;
    x->speed[0] = lr * dir * vx;
    x->speed[1] = vy;
    x->detached = 1;
    x->atk_mul = 1.0F;
}

// The blast that hit freezes the item for its hit's hitlag frames (the probe's blast lasts as long)
void brawl_link_resolve(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_BOMB || x->status != BM_BOOM || !x->connected || x->la_int[2] > 0) return;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != SM_HEV_HIT || ev->game[BRAWL_EV_ITEM] != (s32)a->art.id + 1) continue;
        s32 victim = ev->victim;
        if (victim < 0 || victim >= w->nentities) continue;
        // (Toon Link's bomb is not frozen by the hit: its blast lasts the one frame, the probe's item hitlag stays 0; claim brawl.toonlink.bomb)
        if (x->la_int[10]) continue;
        s32 hl = brawl_hitlag(w, &w->entities[victim], ev->damage, 1.0F);
        if (hl > x->la_int[2]) x->la_int[2] = hl;
    }
    x->la_int[6] = 1;   // (it hit someone)
    x->connected = 0;
}

// The blast hurts the fighter who threw it (and his held bomb's, in his hand)
// The bomb's material animation (the red flash) belongs to the blinking motion alone; every other motion shows the rest look
f32 brawl_link_bomb_blink_frame(const BrawlArtExt *x) { return x->motion == BMM_BLINK ? x->frame : 0.0F; }

bool brawl_link_hits_owner(const BrawlArtExt *x) { return x->code == BRAWL_ARTC_BOMB && x->status == BM_BOOM; }

// Render side (claim brawl.link.bomb-held): the bomb in his hand hangs by its HaveN on the hand node, so it turns with the hand
bool brawl_link_bomb_hung(const World *w, const Entity *a, s32 *bone)
{
    const BrawlArtExt *x = brawl_cart(a);
    const Entity *o = article_owner((World *)w, (Entity *)a);
    if (x->code != BRAWL_ARTC_BOMB || x->status != BM_HAVE || !o) return false;
    s32 hk = brawl_char(w, o)->base.kind;
    if (hk != 0x02 && hk != 0x29) {   // (caught: on the holder's RHaveN)
        Mat43 hm[SM_MAX_BONES];
        s32 hn = brawl_have_node(w, o, brawl_skel_pose((World *)w, (Entity *)o, hm));
        if (hn < 0) return false;
        *bone = hn;
        return true;
    }
    *bone = hk == 0x29 ? 70 : BM_HAND_BONE;
    return true;
}

// The model is authored larger than the item (Link's body radius 3.2 against the item's 1.66; claim brawl.link.bomb-scale)
f32 brawl_link_bomb_scale(const World *w, const Entity *a)
{
    return brawl_cart(a)->la_int[10] ? 0.45F : 0.65F;   // (fitted on the game's frames: the ball against the fighter's height)
}

// Not shown while its owner is in the bow's status (0x112: charge, shot and end): neither the ball nor the fuse's spark and smoke. The game's frames of both
// fighters (tests/brawl_fx/items_link_bomb_specials, items_toonlink_bomb_specials) show it hidden from the status's first frames to its end and shown in the
// boomerang's (0x113, 0x119) and the Spin Attack's (0x114, 0x117, 0x118) statuses; claim brawl.link.bomb-hidden
bool brawl_link_bomb_visible(const World *w, const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    const Entity *o = article_owner((World *)w, (Entity *)a);
    if (x->status != BM_HAVE || !o || o->kind != SM_KIND_FIGHTER) return true;
    return brawl_cext(o)->status != 0x112;
}

// The thrown bomb turns in the air about the view axis (the game's frames of sp_link_bomb_throw: the fuse's spark goes round the ball once in about 14 ticks,
// counter-clockwise when it flies left, as a ball rolling along its path; claim brawl.link.bomb-spin). Degrees, render only
f32 brawl_link_bomb_spin(const BrawlArtExt *x, s32 facing)
{
    if (x->status != BM_THROWN) return 0.0F;
    bool left = x->speed[0] < 0.0F || (x->speed[0] == 0.0F && facing < 0);
    return (left ? 25.0F : -25.0F) * (f32)x->la_int[11];
}
