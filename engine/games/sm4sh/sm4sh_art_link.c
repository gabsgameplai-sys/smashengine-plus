// sm4sh_art_link.c — Link's articles (PB-W-S4-LINK): the Hero's Bow arrow (bowarrow, kind 8) and the Gale Boomerang (boomerang, kind 6).
// Both run their own MSC (fighter/link/script/msc/<w>/<w>.mscsb) on the shared article machinery of sm4sh_weapon.c; what their MSC leaves to the
// game's code is here: the floats the owner's shoot hands them (the arrow's charge and angle, the boomerang's speed and angle), where the shoot puts
// them, the flight their kinetic types run, what a hit tells the boomerang, and the catch. Every number is read off Link's vl rows or the Cemu
// recordings named at each rule (claims sm4sh.link.*).
#include <string.h>

#include "sm_xhit.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))
#define DEG 0.0174532925F

bool sm4sh_artl_is(const Sm4shWeaponDef *d) { return d && (d->art == S4ART_ARROW || d->art == S4ART_BOOMERANG); }

static f32 asf(u32 u)
{
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static u32 asu(f32 f)
{
    u32 u;
    memcpy(&u, &f, sizeof u);
    return u;
}

static Entity *owner_fighter(World *w, const Entity *e)
{
    Entity *o = article_owner(w, e);
    return o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? o : NULL;
}

// The owner's vl value (group g, column k) in the article's custom row.
static f32 owner_vl(World *w, const Entity *e, const Entity *o, u32 g, u32 k)
{
    const Sm4shChar *ch = sm4sh_char(w, o);
    if (!ch || g >= ch->nvl || !ch->vl[g].v || k >= ch->vl[g].per) return 0.0F;
    const Sm4shVlGroup *vg = &ch->vl[g];
    s32 row = sm4sh_cwext(e)->iint[5];
    if (row < 0 || row >= vg->count) row = 0;
    return sm4sh_vl(w, o, ch, g, (u32)row * vg->per + k);
}

// --- Link's and Toon Link's numbers ---------------------------------------------------------------------------------------------------------
// Toon Link's arrow, boomerang and bomb are Link's articles (their MSC files are Link's to the byte, his vl groups 12, 17 and 18 laid out as Link's,
// his bomb the same item's motions): what differs is where his shots leave, his bomb's fuse, throw and blast (S4P-G1, the recordings of S4-30:
// sp_toonlink_n_* / _s_* / _lw_*; claims sm4sh.toonlink.*). Picked by the article's kind (Link's 8 / 6 / 115, Toon Link's 208 / 206 / 119).
typedef struct {
    f32 ar_x, ar_y, ar_air_x, ar_air_y;   // the arrow's shoot place from the owner (ground, air)
    f32 bm_x, bm_y, bm_air_x, bm_air_y;   // the boomerang's
    s32 bomb_fuse;                        // the bomb's ticks from the pull to its blast
    f32 bomb_vx, bomb_vy;                 // the forward light throw's first step
    f32 bomb_damage, bomb_kbg, bomb_bkb;  // the blast's box
    f32 bomb_lit_end;                     // the lit fuse's motion's ticks before the burning one (presentation)
    f32 bomb_burn_loop;                   // the burning motion's loop
    f32 bomb_touch_r;                     // its touch of a fighter's hurtbox (Link's between 0.944 and 2.192 off: sp_link_lw_throw_hit 461 / 462;
                                          // Toon Link's between 2.454 and 3.672: sp_toonlink_lw_throw_hit 447 / 448)
    bool bomb_touch_moves;                // the blast of its touch moves on once at its speed (Toon Link's: sp_toonlink_lw_throw_hit 450, +1.1899;
                                          // Link's stays: sp_link_lw_throw_hit 464, _dash 405)
} LinkTune;
static const LinkTune kLinkTune[2] = {
    // Link: the arrow's place sp_link_n_tap / _charge / _full 317 .. 380, sp_link_n_air 331; the boomerang's sp_link_s_miss 326, _hit_near 428,
    // sp_link_s_air 340; the fuse sp_link_lw_pull 316 -> 535, lw_air 330 -> 549; the throw sp_link_lw_throw_hit 447 .. 462; the blast's knockback growth 90
    // and base 40: Link launched 58.3618 at 5 % and 62.5642 at 9.2 (sp_link_lw_pull 535, sp_link_lw_throw_up 471, solved together), Fox 58.6637
    // (sp_link_lw_throw_hit 463: 58.69 from them; claim sm4sh.link.bomb-blast)
    { 8.5314F, 9.0055F, 10.8102F, 11.6317F, 19.0922F, 8.9274F, 15.7558F, 14.3714F, 219, 1.3061F, 0.5056F, 5.0F, 90.0F, 40.0F, 66.0F, 173.0F, 1.5F, false },
    // Toon Link: the arrow 5.3427 ahead and 7.039 up (sp_toonlink_n_tap 317, _charge 345), 1.9446 and 5.536 in the air (sp_toonlink_n_air 331); the
    // boomerang 11.8335 and 6.6372 (sp_toonlink_s_miss 326), 10.8086 and 4.5682 out of the air (sp_toonlink_s_air 340); the fuse 299 (sp_toonlink_lw_pull
    // 316 -> 615, lw_air 330 -> 629); the forward throw's first step (1.1899, 0.4707) (sp_toonlink_lw_throw_hit 434); the blast 4 damage, knockback growth
    // 80 and base 40: Toon Link launched 55.7927 at 4 % and 59.2537 at 8.2 (sp_toonlink_lw_pull 615, sp_toonlink_lw_throw_up 462, solved together),
    // Fox 55.9017 (sp_toonlink_lw_throw_hit 449: 55.90 from them; claim sm4sh.toonlink.bomb)
    { 5.3427F, 7.039F, 1.9446F, 5.536F, 11.8335F, 6.6372F, 10.8086F, 4.5682F, 299, 1.1899F, 0.4707F, 4.0F, 80.0F, 40.0F, 204.0F, 174.0F, 3.0F, true },   // (the lit motion to 520)
};

static const LinkTune *tune_of(const Sm4shWeaponDef *d) { return &kLinkTune[d && (d->kind == 119 || d->kind == 206 || d->kind == 208) ? 1 : 0]; }

// --- the arrow (claims sm4sh.link.arrow-*) ----------------------------------------------------------------------------------------------------
// Its parameters (Link's vl group 18): 0 the life 40, 1 / 2 the speed at no charge / full charge (3, 10), 3 / 4 the power (4, 12), 5 the full charge's
// power factor, 6 the life stuck in the stage 80, 7 the gravity 0.053, 8 the speed factor. Its status 1 init (bowarrow.mscsb script_63) reads them with
// its instance floats 1 (the charge, 0 .. 1) and 2 (the angle in radians), which the game's code sets at the owner's shoot.
enum { AR_GRAVITY = 7 };
// The owner's neutral special row (Link's vl group 12): 0 the frames of a full charge (60), 2 the arrow's angle above the facing in degrees (2.5).
enum { AR_OWNER_GROUP = 12, AR_CHARGE_FRAMES = 0, AR_ANGLE = 2 };
// The charge counts from SpecialNStart's ON_FLAG 0x21000010 at its frame 17 (WAIT_ABS 17): a tap shoots at that frame with charge 0 (sp_link_n_tap
// 317: speed 3, power 4), B let go at the status's frame 45 is 28 / 60 (sp_link_n_charge 345: float 1 0.46667, speed 6.2667, power 7), 80 is the full
// charge (sp_link_n_full 380: speed 10, power 12)
#define AR_CHARGE_START 17.0F
// Where the shoot puts it (kLinkTune): the same place whatever the charge, the bow's nock at the shot motion's first frame (fitted)

static void arrow_shoot(World *w, Entity *e, Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shExt *ox = sm4sh_cext(o);
    f32 full = owner_vl(w, e, o, AR_OWNER_GROUP, AR_CHARGE_FRAMES);
    f32 ch = full > 0.0F ? ((f32)ox->status_frame - AR_CHARGE_START) / full : 1.0F;
    x->ifloat[1] = ch < 0.0F ? 0.0F : ch > 1.0F ? 1.0F : ch;
    x->ifloat[2] = owner_vl(w, e, o, AR_OWNER_GROUP, AR_ANGLE) * DEG;
    x->lr = (s8)o->posture.facing;
    e->posture.facing = x->lr;
    bool air = o->situation != SM_GROUND;
    const LinkTune *t = tune_of(sm4sh_weapon_def(w, e));
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + (air ? t->ar_air_x : t->ar_x) * (f32)x->lr, o->posture.pos.y + (air ? t->ar_air_y : t->ar_y), 0.0F);
    x->situation = 2;
}

// --- the boomerang (claims sm4sh.link.boomerang-*) --------------------------------------------------------------------------------------------
// Its parameters (Link's vl group 17): 2 its life once thrown 170, 4 the throw's speed 3.1, 7 the slow-down and the return's gain a tick 0.047, 8 the return's top speed 3,
// 9 the speed under which it turns back 0.3, 11 the return's turn a tick toward Link in degrees 0.75, 12 the return's homing ticks 140, 14 the
// speed factor, 15 a variant's flag (its hit does not turn it back). Its status 2 init (boomerang.mscsb script_70) reads its instance floats 1
// (the speed) and 2 (the angle), which the game's code sets at the throw.
enum { BM_LIFE = 2, BM_SPEED = 4, BM_DECEL = 7 };
// Where the throw (SpecialS1's SHOOT_ARTICLE(2) at frame 26) puts it: kLinkTune, a place on the ground and one when the throw began in the air
// (sp_link_s_air 340: he lands on that tick); fitted
// The catch: within 9 of the owner's joint 12 (WaistN) its status 3 main asks the owner to catch (script_74's sys 0x2A 3); a free owner does, in
// its status 0x15A (SpecialS2 / SpecialAirS2 by its situation), and the boomerang is held again (its status 1; sp_link_s_miss 423, s_air 446)
#define BM_PI 3.14159F   // (the MSC's own pi, script_71)
#define BM_IF_SLOW_BACK 4
#define BM_OWNER_CATCH 8   // (0x15A, from the owner's first special status 0x152)

static void boomerang_place(World *w, Entity *e, const Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    bool air = x->stand_air;
    const LinkTune *t = tune_of(sm4sh_weapon_def(w, e));
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + (air ? t->bm_air_x : t->bm_x) * (f32)x->lr, o->posture.pos.y + (air ? t->bm_air_y : t->bm_y), 0.0F);
}

static void boomerang_shoot(World *w, Entity *e, Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->ifloat[1] = sm4sh_art_param(w, e, BM_SPEED);
    x->iint[7] = (s32)sm4sh_art_param(w, e, BM_LIFE);   // (its life, instance int 7, which its MSC counts down: 169 on the throw's record, sp_link_s_miss 326)
    x->lr = (s8)o->posture.facing;
    // (its angle is a world angle: its status 2 init sets the speed (cos, sin) x float 1 with no facing (boomerang.mscsb script_70, where the arrow's
    // script_63 multiplies by its lr), and its return turns float 2 by pi and homes in world terms (script_71 / 72), so the game's code hands a throw
    // to the left pi. Playtest 2026-12-20: with 0 every left throw flew right. The stick's tilt is not recorded: divergence sm4sh.link.boomerang-tilt)
    x->ifloat[2] = x->lr < 0 ? BM_PI : 0.0F;
    // (its instance flag 4 lets its status 2 main turn it back once its speed is under column 9 (script_59): the game's code sets it, Toon Link's
    // boomerang that met no one turned back at 0.28, sp_toonlink_s_miss 389; Link's recorded throws all turned back by their hit)
    x->iflag |= 1u << BM_IF_SLOW_BACK;
    e->posture.facing = x->lr;
    boomerang_place(w, e, o);
    x->situation = 2;
}

// Whether the owner is free to catch: standing, walking, running, crouching, jumping or falling, not attacking (the common statuses the game's
// catch takes: Wait in both recordings; the others are the item-catch rule's, unrecorded)
static bool owner_can_catch(const Entity *o)
{
    s32 st = sm4sh_cext(o)->status;
    switch (st) {
    case S4ST_WAIT: case S4ST_WALK: case S4ST_WALK_BRAKE: case S4ST_DASH: case S4ST_RUN: case S4ST_RUN_BRAKE: case S4ST_TURN: case S4ST_TURN_DASH:
    case S4ST_TURN_RUN: case S4ST_SQUAT: case S4ST_SQUAT_WAIT: case S4ST_SQUAT_RV: case S4ST_LANDING: case S4ST_LANDING_LIGHT: case S4ST_JUMP:
    case S4ST_JUMP_AERIAL: case S4ST_FALL: case S4ST_FALL_AERIAL:
        return true;
    default:
        return false;
    }
}

// --- the hooks ----------------------------------------------------------------------------------------------------------------------------------

void sm4sh_artl_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    // held in the hand from its making, in the air, facing the owner's way (the arrow: sp_link_n_charge 300, ground false, facing 1; the boomerang:
    // sp_link_s_miss 304 the same)
    x->situation = 2;
    x->lr = (s8)owner->posture.facing;
    e->posture.facing = x->lr;
    x->kin = 0;
    x->stand_air = owner->situation != SM_GROUND;   // (the boomerang's throw place: made in the air, sp_link_s_air)
    (void)d;
}

void sm4sh_artl_shoot(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Entity *o = owner_fighter(w, e);
    if (!o) return;
    if (d->art == S4ART_ARROW) arrow_shoot(w, e, o);
    if (d->art == S4ART_BOOMERANG) boomerang_shoot(w, e, o);
}

// The shoot's place again once the owner stands where the tick leaves it (its landing on the throw's tick: the throw is made in the weapon's move,
// before the owner's ground correction; sp_link_s_air 340)
void sm4sh_artl_shoot_place(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Entity *o = owner_fighter(w, e);
    if (o && d->art == S4ART_BOOMERANG) boomerang_place(w, e, o);
}

// The kinetic types their statuses ask (init_settings): 0 the flight at the speed the status's init sets (the arrow's status 1, the boomerang's 2
// and 3), 2 held (the arrow's 0) or stuck where it touched the stage (its status 2)
void sm4sh_artl_kinetic(World *w, Entity *e, const Sm4shWeaponDef *d, s32 kin)
{
    (void)w;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->kin = (u8)kin;
    bool flies = d->art == S4ART_ARROW ? x->status == 1 : x->status >= 2;
    x->straight = flies;   // (its own flight: art_contact tests the floor and the blast zone of a straight one)
    // (held again after the catch, the boomerang's speed reads its last flight's: sp_link_s_miss 423 .. 435, -2.9977; the stuck arrow's 0)
    if (!flies && d->art == S4ART_ARROW) x->speed[0] = x->speed[1] = 0.0F;
}

// The flight. The shoot's tick shows it at its place with its first speed, unmoved (the arrow: sp_link_n_tap 317, the boomerang: s_miss 326);
// from the next its speed takes the tick's change and moves it (the arrow falls by column 7: 0.1309, 0.0779 .. a tick; the boomerang slows by
// column 7 along its way: 3.1, 3.053 ..; on its way back its status 3 exec sets the speed, art_move's straight step moves it).
bool sm4sh_artl_move(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    bool held = d->art == S4ART_ARROW ? x->status == 0 : x->status == 1;
    if (held) {   // in the hand: at the owner's hold joint (the arrow rides the bow's string in the game: its place there is not compared)
        Entity *o = owner_fighter(w, e);
        if (!o) {
            x->removed = 1;
            return true;
        }
        x->lr = (s8)o->posture.facing;
        e->posture.facing = x->lr;
        Vec3 p = o->posture.pos;
        if (d->hold_joint >= 0) {
            Mat43 om[SM_MAX_BONES];
            u32 nb = sm4sh_pose_world(w, o, om);
            if ((u32)d->hold_joint < nb) p = v3(om[d->hold_joint].m[3][0], om[d->hold_joint].m[3][1], om[d->hold_joint].m[3][2]);
        }
        e->posture.pos = p;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return true;
    }
    if (!x->straight) {   // stuck in the stage (the arrow's status 2): where it touched, standing from the next tick, its box gone then (sp_link_n_tap
        hitbox_clear_all(&e->hit);   // 338: ground false and the flight's box on the record of the touch, 339: ground true, no box)
        x->situation = 0;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return true;
    }
    if (x->status_frame < 1.0F && x->shoot_pending) {   // (the shoot's tick: at its place)
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return true;
    }
    if (x->status_frame >= 1.0F) {
        if (d->art == S4ART_ARROW) x->speed[1] -= sm4sh_art_param(w, e, AR_GRAVITY);
        if (d->art == S4ART_BOOMERANG && x->status == 2) {
            f32 sn, cs, a = sm4sh_art_param(w, e, BM_DECEL);
            sm4sh_sincos(x->ifloat[2], &sn, &cs);
            x->speed[0] -= cs * a, x->speed[1] -= sn * a;   // (KineticModule 0xF's (cos, sin) x -column 7, world terms as the speed: script_70)
        }
    }
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->situation = 2;
    return true;
}

// A hit: the arrow is gone at once (sp_link_n_hit_near 429: in the record of its hit, gone from the next); the boomerang flies on unstopped and its
// next main reads AttackModule 0x2726 (it hit) and turns back (sp_link_s_hit_near 431 / 432; the wind box's push on Fox, s_miss 372 / 373)
bool sm4sh_artl_resolve(World *w, Entity *e, s32 hitlag)
{
    (void)hitlag;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d) return false;
    if (d->art == S4ART_ARROW) {
        x->removed = 1;
        return true;
    }
    x->hit_any = 1;
    return true;
}

// Article_Event(article) from the owner's game script: the caught boomerang goes (SpecialS2's frame 13 sets its instance flag 6, which its status 1
// main reads: gone at sp_link_s_miss 436, 13 ticks after the catch)
void sm4sh_artl_event(World *w, Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_BOOMERANG && d->article == article) sm4sh_wext(e)->iflag |= 1u << 6;
    }
}

// Remove_Article(article) from the owner's game script: Toon Link's SpecialS2 takes the caught boomerang away at its frame 14 where Link's sends
// it the event (gone from sp_toonlink_s_air 482, 14 ticks after the catch; S4P-G1)
void sm4sh_artl_remove(World *w, Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_BOOMERANG && d->article == article) sm4sh_wext(e)->removed = 1;
    }
}

// The natives of their MSC that the shared article table (sm4sh_msc_sys_art.c) does not answer, read off the systraces of sp_link_n_* / sp_link_s_*.
bool sm4sh_artl_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    World *w = c->w;
    Entity *e = c->e;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!sm4sh_artl_is(d)) return false;
    u32 sel = n ? a[0] : 0;
    *ret = 0;
    switch (SYS(id, sel)) {
    // AttackModule 0x271A (box, power): the arrow's power from its charge (its status 1 main: 4 .. 12, the box's damage; the script's is 5)
    case SYS(0x2E, 0x271A): {
        f32 p = n >= 3 ? asf(a[2]) : 0.0F, base = e->hit.hb[0].damage;
        if (p > 0.0F && base > 0.0F) x->atk_mul = p / base;
        *ret = 1;
        return true;
    }
    // AttackModule 0x2726: whether it hit since its last main (the boomerang's turn back)
    case SYS(0x2E, 0x2726): *ret = x->hit_any; x->hit_any = 0; return true;
    // KineticModule 0x11 (energy, x, y) its speed; 0xF its acceleration (the arrow's gravity, the boomerang's slow-down: the move above); 0x15 its limit
    case SYS(0x10, 0x11): if (n >= 4) x->speed[0] = asf(a[2]), x->speed[1] = asf(a[3]); *ret = 1; return true;
    case SYS(0x10, 0xF): case SYS(0x10, 0x15): *ret = 1; return true;
    // KineticModule 0x11 3 (energy): the speed's length (the boomerang's return gains on it)
    case SYS(0x11, 3): *ret = asu(sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1])); return true;
    // KineticModule 0x11 2 (energy): the speed along its facing (the boomerang turns back under column 9)
    case SYS(0x11, 2): *ret = asu(x->speed[0] * (f32)x->lr); return true;
    // cos / sin / atan2 (radians) and a vector's length
    case SYS(0x0A, 4): case SYS(0x0A, 5): {
        f32 sn, cs;
        sm4sh_sincos(n >= 2 ? asf(a[1]) : 0.0F, &sn, &cs);
        *ret = asu(sel == 4 ? cs : sn);
        return true;
    }
    case SYS(0x0A, 3): {
        f32 vx = n >= 2 ? asf(a[1]) : 0.0F, vy = n >= 3 ? asf(a[2]) : 0.0F, vz = n >= 4 ? asf(a[3]) : 0.0F;
        *ret = asu(sm_sqrtf(vx * vx + vy * vy + vz * vz));
        return true;
    }
    // PostureModule 1 / 2 / 3 its place; 4 / 6 its rotation (the boomerang's turn on the way back: presentation), 0x14 4 set it
    case SYS(0x15, 1): *ret = asu(e->posture.pos.x); return true;
    case SYS(0x15, 2): *ret = asu(e->posture.pos.y); return true;
    case SYS(0x15, 3): *ret = asu(e->posture.pos.z); return true;
    case SYS(0x15, 4): case SYS(0x15, 6): *ret = 0; return true;
    case SYS(0x14, 4): *ret = 0; return true;
    // LinkModule 0x2A 2 (1): whether its owner is there; 0x2A 3 (1, 0x89C, ...): asks the owner to catch it (the boomerang's status 3: the owner
    // catches when free, and its status flag 0 says so)
    case SYS(0x2A, 2): *ret = owner_fighter(w, e) != NULL; return true;
    case SYS(0x2A, 3): {
        Entity *o = owner_fighter(w, e);
        x->sflag &= ~1u;
        if (o && owner_can_catch(o)) {
            x->sflag |= 1u;
            // (the owner's status changes and its main runs on the catch's tick, after the boomerang's: its motion SpecialS2 at frame 0 on that record)
            Sm4shExt *ox = sm4sh_ext(o);
            ox->mw.special = 1;   // (the catch status is the side special's: its MSC lines, sm4sh_msc_status)
            sm4sh_change_status(w, o, sm4sh_char(w, o)->msc_first + BM_OWNER_CATCH);
            sm4sh_status_main(w, o);
            if (ox->next_status >= 0) {
                s32 ns = ox->next_status;
                ox->next_status = -1;
                sm4sh_change_status(w, o, ns);
            }
            ox->motion_changed = 0;
        }
        *ret = 1;
        return true;
    }
    // 0x2B 4 / 5 / 6 (1, joint, 1): the owner's joint's place (12, WaistN: the boomerang homes on it and is caught within 9 of it)
    case SYS(0x2B, 4): case SYS(0x2B, 5): case SYS(0x2B, 6): {
        Entity *o = owner_fighter(w, e);
        if (!o) return true;
        Vec3 p = o->posture.pos;
        s16 b = n >= 3 ? sm4sh_joint_bone(sm4sh_char(w, o), (s32)a[2]) : -1;
        Mat43 om[SM_MAX_BONES];
        u32 nb = b >= 0 ? sm4sh_pose_world(w, o, om) : 0;
        if (b >= 0 && (u32)b < nb) p = v3(om[b].m[3][0], om[b].m[3][1], om[b].m[3][2]);
        *ret = asu(sel == 4 ? p.x : sel == 5 ? p.y : p.z);
        return true;
    }
    // the article's own: 9 remove (the shared table's), 0xA / 0xB / 0xC its effects and turn (presentation; the boomerang's 0xA at a stage touch)
    case SYS(0x21, 0xA): case SYS(0x21, 0xB): case SYS(0x21, 0xC): *ret = 0; return true;
    // GroundModule 0x2722 (mask): the stage touched this tick (the arrow sticks: its status 2)
    case SYS(0x1A, 0x2722): *ret = x->touch != 0; return true;
    case SYS(0x1A, 0x2719): case SYS(0x1A, 0x2710): *ret = 0; return true;
    // GroundModule 0x2728: whether the stuck arrow still stands on its floor (1 every tick of its 80, sp_link_n_tap 338 .. 417; 0 would end it)
    case SYS(0x1A, 0x2728): *ret = 1; return true;
    // the stuck arrow's effect and its fall's random spin (0x1C 0x2710, 0xA 6: presentation)
    case SYS(0x1C, 0x2710): *ret = 0; return true;
    default:
        return false;
    }
}

// --- the bomb (claims sm4sh.link.bomb-*) ----------------------------------------------------------------------------------------------------------
// An item of the item module (kind 115, numbered as the items: 1000 + n), no MSC: everything below is the game's code, fitted to sp_link_lw_pull,
// sp_link_lw_air and sp_link_lw_throw_hit. Its states are the probe's item status: 2 held, 5 thrown, 9 its touch (the blast's first tick), 7 the fuse's
// end in the hand (the same), 6 the blast's second tick; gone after it.
enum { BOMB_REST = 4, BOMB_HELD = 2, BOMB_THROWN = 5, BOMB_BLAST2 = 6, BOMB_FUSE_END = 7, BOMB_TOUCH = 9 };
// Its motions (animcmd/item/linkbomb/motion.bin): 9 the lit fuse's start (frames 0 .. 65, then 10), 10 the burning (2 frames a tick, looping on 173),
// 6 the flight, 4 the blast (its game script's box), 3 the blast's end
enum { BOMB_M_BLAST_END = 3, BOMB_M_BLAST = 4, BOMB_M_FLY = 6, BOMB_M_LIT = 9, BOMB_M_BURN = 10 };
#define BOMB_BURN_RATE 2.0F
#define BOMB_BURN_LOOP 173.0F
// The fuse (kLinkTune): the blast so many ticks after the pull, held or not
// The throw (his ItemLightThrowF's THROW_ITEM_OFFSET(12, 11, ...) at its frame 6, sp_link_lw_throw_hit 447: at (37.0042, 11.01) from Link at (25.004,
// 0.01)): its first step (kLinkTune: Link's (1.3061, 0.5056)), then 0.049 less up a tick (448 .. 462)
#define BOMB_GRAVITY 0.049F
#define BOMB_FLOOR_MORE 4.2F
#define BOMB_FALL_MAX 2.3F   // (its fall's limit: sp_link_lw_throw_up4 478 .., _back 457)
#define BOMB_REST_Y 1.66F        // (a dropped bomb at rest on the floor: 1.66 over it, item_link_bomb_zdrop 377, 403)
#define BOMB_BOUNCE_K 0.4F
#define BOMB_ITEM_KIND 115        // (item linkbomb: its landing sound's row, sm4sh_item_land_se)
#define BOMB_BOUNCE_MIN 0.1F      // (the third touch's 0.067 is no bounce: at rest, 403)
// Its touch: its flight's search box (size 1.5, its Search_Collision's) meeting a fighter's hurtbox (unscaled) blasts it on the next tick, where it has
// moved to (sp_link_lw_throw_hit: Fox's head 1.13 off at 462, the blast at 463 and its hit at once)
// The blast's box is its motion 4's script's (size 12, angle 70) with the power the game's code gives it (kLinkTune: Link's 5 damage)

static Entity *bomb_of(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_LBOMB && sm4sh_cwext(e)->status == BOMB_HELD) return e;
    }
    return NULL;
}

bool sm4sh_artl_bomb_held(const World *w, const Entity *owner) { return bomb_of((World *)w, owner) != NULL; }

// Toon Link's bomb is drawn at 0.6 of its model's size and turns once thrown, 19.75 degrees a tick from the throw's first tick (the game's draw log of
// sp_toonlink_r2; claim sm4sh.toonlink.bomb-draw); Link's at its model's size, unturned (not recorded).
#define TLBOMB_SCALE 0.6F
#define TLBOMB_ROLL 0.34470F   // (radians a tick, clockwise going right)
void sm4sh_artl_bomb_draw(const World *w, const Entity *e, f32 alpha, f32 *scale, f32 *roll)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    *scale = 1.0F, *roll = 0.0F;
    if (tune_of(sm4sh_weapon_def(w, e)) == &kLinkTune[0]) return;
    *scale = TLBOMB_SCALE;
    if (x->status == BOMB_THROWN) *roll = (x->lr < 0 ? 1.0F : -1.0F) * TLBOMB_ROLL * (x->status_frame + alpha);
}

// The item command word (ControlModule 0xE 0xA category 2) of an attack with an item in hand: what the common item throw reads in its global 29. The
// words the game answers (sp_link_lw_throw_hit 441: A with the stick at rest 0x40280; Peach's turnip, sp_peach_lw_item_*: the tilt forward 0x40480, the
// smash forward 0x401, the tilt up 0x4010, the smash up 0x4004, the tilt down 0x10020); the smash down is not recorded (the tilt's word)
u32 sm4sh_artl_item_cmd(const Entity *e)
{
    u32 cm = sm4sh_cext(e)->pad.cmd;
    if (cm & S4_CMD_ATTACK_HI4) return 0x4004u;
    if (cm & S4_CMD_ATTACK_HI3) return 0x4010u;
    if (cm & (S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_LW4)) return 0x10020u;
    // (the smash back: 0x1002, which picks ItemLightThrowB4 / AirB4, his turn in its script: sp_link_lw_throw_back 360, _air_back 362)
    if (cm & S4_CMD_ATTACK_S4) return sm4sh_cext(e)->pad.stick[0] * (f32)e->posture.facing < 0.0F ? 0x1002u : 0x401u;
    // (out of the run's turn the tilt forward throws as the smash does: A with the stick held back throws ItemLightThrowF4, mech_turnrun_link_bomb 379,
    // as the flick, _smash 379; claim sm4sh.run.turn-run-item)
    if ((cm & S4_CMD_ATTACK_S3) && sm4sh_cext(e)->prev_status == S4ST_TURN_RUN) return 0x401u;
    // (the tilt back: 0x81100, the back throw, ItemLightThrowB / AirB, which turns her; claim sm4sh.input.commands. Peach's air throw with the stick
    // held back, sp_peach_lw_item_air_dirs 886: motion 292, the turnip behind her; ours threw it forward: playtest 2026-12-28 18:44 tick 9202)
    if (cm & S4_CMD_ATTACK_S3) return sm4sh_cext(e)->pad.stick[0] * (f32)e->posture.facing < 0.0F ? 0x81100u : 0x40480u;
    if (cm & S4_CMD_ATTACK_N) return 0x40280u;
    return 0;
}

static void bomb_state(World *w, Entity *e, s32 status, s32 motion)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->prev_status = x->status;
    x->status = status;
    x->status_frame = 0.0F;
    hitbox_clear_all(&e->hit);
    sm4sh_weapon_motion_start(w, e, motion);
}

void sm4sh_artl_bomb_pull(World *w, Entity *owner, s32 def)
{
    const Sm4shWeaponDef *d = &sm4sh_char(w, owner)->weapons[def];
    u32 *serial = sm4sh_item_serial(w);
    Entity *e = article_spawn(w, &kSm4shGame, owner, d->kind, 1000u + (*serial)++, SM_ARTF_PIERCE);
    if (!e) return;
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->magic = S4_WEAPON_MAGIC;
    x->def = (u8)def;
    x->chr = owner->fighter.chr;
    x->lr = (s8)owner->posture.facing;
    x->situation = 2;   // (held: off the ground)
    x->status = -1;
    x->next_status = -1;
    x->atk_mul = 1.0F;
    x->move = -2;       // (an item's blast is no move of its owner's: no staleness)
    x->instance = 0;
    x->stuck_vic = -1;
    x->iint[4] = tune_of(d)->bomb_fuse;
    e->posture.facing = x->lr;
    e->situation = SM_AIR;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    bomb_state(w, e, BOMB_HELD, BOMB_M_LIT);
    sm4sh_art_hold_place(w, e, owner);
    e->posture.pos_prev = e->posture.pos;
    x->created = 1;
}

// The throws' first steps by the thrower's motion, along his facing (Link's; Cemu 1.1.7, S4P-G1): the speed the game's code gives is the common light
// throw's (sm4sh_item.c kThrow) times the item's own factors (Link's bomb: 0.5253 across, 0.7296 up, less a tick's gravity: the forward, up and back
// smash rows agree to 1e-4), the air and dash throws their own. Unrecorded rows take a recorded neighbour's (Tier 4, noted per row).
static const struct { s32 motion; f32 vx, vy; } kBombThrow[] = {
    { 0x115, 1.3061F, 0.5056F },   // ItemLightThrowF (sp_link_lw_throw_hit 448)
    { 0x116, 1.3061F, 0.5056F },   // ItemLightThrowB (unrecorded: the forward one's, after his turn)
    { 0x117, 0.0F, 2.2128F },      // ItemLightThrowHi: Throw_Item2 at its frame 10, from the hand (sp_link_lw_throw_up 371)
    { 0x118, 0.0F, -1.4F },        // ItemLightThrowLw (unrecorded: Peach's turnip's, sm4sh_art_peach.c)
    { 0x119, 1.877F, 0.4577F },    // ItemLightThrowF4 (unrecorded: the back smash's)
    { 0x11A, 1.877F, 0.4577F },    // ItemLightThrowB4: his turn at frame 3, THROW_ITEM_OFFSET(13, 10) at 8 (sp_link_lw_throw_back 369)
    { 0x11B, 0.0F, 2.9424F },      // ItemLightThrowHi4 (sp_link_lw_throw_up4 371)
    { 0x11C, 0.0F, -1.4F },        // ItemLightThrowLw4 (unrecorded, as Lw)
    { 0x11D, 1.747F, 0.4668F },    // ItemLightThrowDash: the dash attack with it in hand (status 0x8D; sp_link_lw_throw_dash 376)
    { 0x11F, 1.3252F, 0.4099F },   // the air light throws (unrecorded: the air smash ones')
    { 0x120, 1.3252F, 0.4099F },
    { 0x121, 0.0F, 2.2128F },      // (the air up ones unrecorded: the ground's)
    { 0x122, 0.0F, -1.4F },
    { 0x123, 1.3252F, 0.4099F },   // ItemLightThrowAirF4 (sp_link_lw_throw_air_fwd 369)
    { 0x124, 1.3252F, 0.4099F },   // ItemLightThrowAirB4: his turn, Throw_Item2 at frame 8 (sp_link_lw_throw_air_back 371)
    { 0x125, 0.0F, 2.9424F },
    { 0x126, 0.0F, -1.4F },
};

static void bomb_throw_from(World *w, Entity *owner, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const LinkTune *t = tune_of(sm4sh_weapon_def(w, e));
    // (Toon Link's forward throw is his own (kLinkTune); his others scale Link's by it: unrecorded)
    const f32 kx = t->bomb_vx / kLinkTune[0].bomb_vx, ky = (t->bomb_vy + BOMB_GRAVITY) / (kLinkTune[0].bomb_vy + BOMB_GRAVITY);
    f32 vx = kBombThrow[0].vx, vy = kBombThrow[0].vy;
    const s32 mo = sm4sh_cext(owner)->motion;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kBombThrow); i++)
        if (kBombThrow[i].motion == mo) vx = kBombThrow[i].vx, vy = kBombThrow[i].vy;
    x->speed[0] = vx * kx * (f32)x->lr, x->speed[1] = (vy + BOMB_GRAVITY) * ky - BOMB_GRAVITY;
    bomb_state(w, e, BOMB_THROWN, BOMB_M_FLY);
    x->created = 1;   // (at its place on the throw's tick, flying from the next)
}

void sm4sh_artl_bomb_throw(World *w, Entity *owner, f32 dx, f32 dy)
{
    Entity *e = bomb_of(w, owner);
    if (!e) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = (s8)owner->posture.facing;
    e->posture.facing = x->lr;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + dx * (f32)x->lr, owner->posture.pos.y + dy, 0.0F);
    // (placed again from where he stands once his move of the tick is done, as Peach's turnip: the dash throw 16 ahead of his place after the
    // tick's step, sp_link_lw_throw_dash 375; the air forward throw, _air_fwd 368)
    x->sfloat[0] = dx, x->sfloat[1] = dy;
    x->sint[1] = 1;
    bomb_throw_from(w, owner, e);
    sm4sh_item_hand_fx(w, owner, S4IT_FX_THROW);   // (the common item code's throw effect and sound: sp_link_lw_throw_back 368, _dash 375)
}

// Throw_Item2 (the up throws, the air back smash throw): from where it is in his hand on that frame (the sim's hand: divergence sm4sh.link.held-place)
bool sm4sh_artl_bomb_throw_held(World *w, Entity *owner)
{
    Entity *e = bomb_of(w, owner);
    if (!e) return false;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = (s8)owner->posture.facing;
    e->posture.facing = x->lr;
    sm4sh_art_hold_place(w, e, owner);
    e->posture.pos.z = 0.0F;
    e->posture.pos_prev = e->posture.pos;
    bomb_throw_from(w, owner, e);
    sm4sh_item_hand_fx(w, owner, S4IT_FX_THROW);   // (sp_link_lw_throw_up4 370, _air_back 370)
    return true;
}

// The Z-drop in the air (sm4sh_attack.c): from the hand with no speed, falling as a thrown one (claim sm4sh.item.zdrop-own)
bool sm4sh_artl_bomb_drop(World *w, Entity *owner)
{
    Entity *e = bomb_of(w, owner);
    if (!e) return false;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = (s8)owner->posture.facing;
    e->posture.facing = x->lr;
    e->posture.pos_prev = e->posture.pos;   // (where its hold put it this tick: it moved before his status)
    // (falling from the next tick, its first step already the gravity's: item_link_bomb_zdrop 352 17.074, 353 17.025, 354 16.927)
    x->speed[0] = 0.0F, x->speed[1] = -BOMB_GRAVITY;
    bomb_state(w, e, BOMB_THROWN, BOMB_M_FLY);
    x->iint[6] = 1;   // (dropped: it bounces on the floor, sm4sh_artl_bomb_collide)
    return true;
}

// The blast: its box (its motion 4's script, with the game code's power), hitting anyone, its owner too (the probe names no attacker)
static void bomb_blast(World *w, Entity *e, s32 status)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const LinkTune *t = tune_of(sm4sh_weapon_def(w, e));
    // (a thrown bomb's blast on the floor deals 4.2 more: 9.2 to Link, 8.2 to Toon Link from their up throws falling back on them, sp_link_lw_throw_up
    // 471, _up4 503, sp_toonlink_lw_throw_up 462; its touch of a fighter (sp_link_lw_throw_hit 463, _dash 404) and the fuse's end deal the base. Fitted
    // on two falls at the fall limit: claim sm4sh.link.bomb-floor-blast)
    const f32 more = status == BOMB_FUSE_END && x->status == BOMB_THROWN ? BOMB_FLOOR_MORE : 0.0F;
    x->speed[0] = x->speed[1] = 0.0F;
    x->situation = 2;   // (a blast is in the air, one at rest too: item_link_bomb_zdrop 535)
    e->art.credit = -1;
    bomb_state(w, e, status, BOMB_M_BLAST);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        hb->damage = t->bomb_damage + more, hb->kbg = t->bomb_kbg, hb->bkb = t->bomb_bkb;
        hitbox_clear_records(hb);
        x->hb_face[i] = 0;   // (its script's FacingRestrict 0: away from its centre, Link left of it is launched left, sp_link_lw_pull 535)
    }
}

void sm4sh_artl_bomb_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->created) {
        if (x->status == BOMB_THROWN) x->iint[4]--;   // (the fuse burns on through the throw's tick: the burning motion 66 ticks after the pull, thrown or not)
        return;
    }
    e->posture.pos_prev = e->posture.pos;
    if (x->status == BOMB_BLAST2) {   // the blast's last tick is over
        x->removed = 1;
        return;
    }
    if (x->status == BOMB_FUSE_END || x->status == BOMB_TOUCH) {   // the blast's second tick: no box
        bomb_state(w, e, BOMB_BLAST2, BOMB_M_BLAST_END);
        // (one blown off the floor moves on once by its bounce: 0.4 of the speed it came down with, less a tick's gravity; sp_link_lw_throw_air_fwd
        // 409 (+0.5301, +0.5514), sp_toonlink_lw_throw_up 463 (0, +0.871))
        if (x->sint[2]) {
            x->sint[2] = 0;
            e->posture.pos.x += x->speed[0], e->posture.pos.y += x->speed[1];
        }
        return;
    }
    if (x->status == BOMB_HELD && !owner_fighter(w, e)) {   // (its owner gone: it goes with him)
        x->removed = 1;
        return;
    }
    x->frame += x->rate;
    // the burning motion from the fuse's tick lit_end on, held or thrown (a bomb thrown up before it keeps its flight motion to then: sp_link_lw_throw_up
    // 370 .. 381 motion 6, 382 motion 10 frame 0)
    const LinkTune *t = tune_of(sm4sh_weapon_def(w, e));
    if ((x->status == BOMB_HELD || x->status == BOMB_THROWN) && x->motion != BOMB_M_BURN && (f32)(t->bomb_fuse - x->iint[4] + 1) >= t->bomb_lit_end) {
        sm4sh_weapon_motion_start(w, e, BOMB_M_BURN);
        x->rate = BOMB_BURN_RATE;
    } else if (x->motion == BOMB_M_BURN && x->frame >= t->bomb_burn_loop) {
        x->frame = t->bomb_burn_loop == BOMB_BURN_LOOP ? x->frame - BOMB_BURN_LOOP : 0.0F;   // (Link's comes round to 1, Toon Link's to 0: sp_toonlink_lw_pull 607)
    }
    x->status_frame += 1.0F;
    if (--x->iint[4] <= 0) bomb_blast(w, e, x->status == BOMB_HELD || x->status == BOMB_REST ? BOMB_FUSE_END : BOMB_TOUCH);   // (the fuse's end, in the hand or at rest (item_link_bomb_zdrop 535: 7) or not)
}

void sm4sh_artl_bomb_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status == BOMB_HELD) {   // it rides his hand as his pose has it this tick, keeping the facing it was pulled with (Link turning his run with
        // it in hand: 1 through TurnRun and the throw out of it until it flies, mech_turnrun_link_bomb 376 .. 384; claim sm4sh.run.turn-run-item)
        Entity *o = owner_fighter(w, e);
        if (o) sm4sh_art_hold_place(w, e, o), e->posture.facing = x->lr;
        if (x->created) e->posture.pos_prev = e->posture.pos;
        return;
    }
    if (x->status == BOMB_THROWN && x->sint[1]) {   // (the throw's tick: at the offset from the owner's place after his move)
        Entity *o = owner_fighter(w, e);
        x->sint[1] = 0;
        if (o) e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + x->sfloat[0] * (f32)x->lr, o->posture.pos.y + x->sfloat[1], 0.0F);
    }
    if (x->status != BOMB_THROWN || x->created) return;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->speed[1] -= BOMB_GRAVITY;
    if (x->speed[1] < -BOMB_FALL_MAX) x->speed[1] = -BOMB_FALL_MAX;
}

// The thrown bomb's touches: another fighter's hurtbox or the stage blasts it on that tick
void sm4sh_artl_bomb_collide(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != BOMB_THROWN || x->created) return;
    if (x->hit_pending) {   // (its touch of the last tick)
        const f32 vx = x->speed[0], vy = x->speed[1];
        x->hit_pending = 0;
        bomb_blast(w, e, BOMB_TOUCH);
        x->sint[2] = tune_of(sm4sh_weapon_def(w, e))->bomb_touch_moves;
        x->speed[0] = vx, x->speed[1] = vy;
        return;
    }
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    const Entity *o = article_owner(w, e);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *v = &w->entities[i];
        if (v->kind != SM_KIND_FIGHTER || v == o || v->hit.body.state >= SM_HURT_INTANGIBLE) continue;
        // (another game's fighter: its game tests its body (Melee's and SSB64's parts are in their bones' space, the bomb flew through them))
        if (v->game != e->game) {
            if (xg_grab_touch_loopback(w, e, v, p1, p1, tune_of(sm4sh_weapon_def(w, e))->bomb_touch_r)) {
                x->hit_pending = 1;
                return;
            }
            continue;
        }
        for (u32 k = 0; k < v->hit.body.nhurt; k++) {
            const Hurtbox *hu = &v->hit.hurt[k];
            if (hu->state >= SM_HURT_INTANGIBLE) continue;
            if (hit_test_capsules(p1, p1, tune_of(sm4sh_weapon_def(w, e))->bomb_touch_r, hu->wa, hu->wb, hu->radius)) {
                x->hit_pending = 1;
                return;
            }
        }
    }
    f32 fy = 0.0F;
    // a dropped bomb bounces on the floor and comes to rest there, standing 1.66 over it (item_link_bomb_zdrop: down at 1.225 a tick -> up at 0.49,
    // down at 0.441 -> up at 0.1764: 0.4 of the speed it hit with; down at 0.1666, at rest from 403, state 4; claim sm4sh.link.bomb-drop-bounce)
    if (x->iint[6] && p1.y < p0.y && sm4sh_weapon_floor_cross(w, (Vec2){ p0.x, p0.y }, (Vec2){ p1.x, p1.y - BOMB_REST_Y - 0.001F }, &fy)) {   // (reaching its rest height counts: 396)
        f32 v = -(x->speed[1] + BOMB_GRAVITY);   // (the speed it hit with: its last step's, the gravity already taken off after the step)
        f32 up = v * BOMB_BOUNCE_K;
        e->posture.pos.y = fy + BOMB_REST_Y;
        sm4sh_item_land_se(w, e, BOMB_ITEM_KIND, x->speed[0], v);   // (the common item code's landing sound, each touch: claim sm4sh.item.land-se)
        x->speed[0] = 0.0F;
        if (up > BOMB_BOUNCE_MIN) {
            x->speed[1] = up - BOMB_GRAVITY;   // (its next step is the bounce less a tick's gravity)
        } else {
            x->speed[1] = 0.0F;
            x->situation = 0;   // (on the ground: the trace's ground from 403)
            bomb_state(w, e, BOMB_REST, BOMB_M_FLY);
        }
        return;
    }
    // a thrown one reaching the floor blasts there on that tick, standing at its rest height over it, status 7 (sp_link_lw_throw_up 471: from 3.08 down
    // 1.42 to 1.66; _air_fwd 408)
    if (p1.y < p0.y && sm4sh_weapon_floor_cross(w, (Vec2){ p0.x, p0.y }, (Vec2){ p1.x, p1.y - BOMB_REST_Y - 0.001F }, &fy)) {
        const f32 vx = x->speed[0], vy = x->speed[1] + BOMB_GRAVITY;   // (the step it came down with)
        e->posture.pos.y = fy + BOMB_REST_Y;
        sm4sh_item_land_se(w, e, BOMB_ITEM_KIND, vx, vy);   // (its landing sound as it blasts: sp_link_lw_throw_up4 503)
        bomb_blast(w, e, BOMB_FUSE_END);
        x->speed[0] = vx * BOMB_BOUNCE_K, x->speed[1] = -vy * BOMB_BOUNCE_K - BOMB_GRAVITY;
        x->sint[2] = 1;
        return;
    }
    // past the blast line it ends on the next tick with no blast, status 6 (sp_link_lw_throw_back 457, _air_back 464)
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, p1.y })) bomb_state(w, e, BOMB_BLAST2, BOMB_M_BLAST_END);
}

void sm4sh_artl_bomb_resolve(World *w, Entity *e)
{
    // (its blast goes on through its hits: one hit each, its records). Link's blast that hits someone stays where it went off: on the floor
    // under him (sp_link_lw_throw_up 472, at 1.66) as at his touch; the one that hit no one bounces (_air_fwd 409); Toon Link's moves on either way
    // (sp_toonlink_lw_throw_up 463, _throw_hit 450)
    if (tune_of(sm4sh_weapon_def(w, e))->bomb_touch_moves) return;
    bool hit = (e->art.outcome & SM_AOUT_HIT) != 0;
    const s8 me = (s8)entity_index(w, e);
    for (u32 i = 0; i < w->hitlog.n && !hit; i++) hit = w->hitlog.ev[i].attacker == me && w->hitlog.ev[i].kind == SM_HEV_HIT;
    if (hit) sm4sh_wext(e)->sint[2] = 0;
}
