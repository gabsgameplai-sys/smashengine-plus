// sm4sh_art_dhj.c — articles of Duck Hunt, Bowser Jr., Pac-Man and Villager that run their own MSC on the shared article machinery of sm4sh_weapon.c
// (task PT-S4-DHJRPACVILL, from the 2026-12-19 playtest's Smash 4 cross-check). What each one's MSC asks of the game's code (its flight, its touches,
// what its owner's input does to it) is fitted to the Cemu recordings named at each rule; the claims are sm4sh.duckhunt.*.
//
// Duck Hunt's can (can.mscsb, kind 267, article 2; parameters vl group 18, the variant's row: 0 its life 600, 1 / 2 the throw's speed 0.3 / 1, 3 its
// gravity 0.04, 0x19 .. 0x1C its power by its speed). Its MSC: status 0 held (made by the neutral special's MSC), 1 the flight and the rest on the
// floor, 2 the explosion (its game script: 8 damage, radius 13). The game's code: the throw (his ON_FLAG 0x2000007A at SpecialN's frame 15 puts up
// the can's instance flag 4, and its main lets go), the shot (his second neutral special press puts up its flags 5 and 7: its main hops it), the
// hit (a hit of its box puts up its flag 6: its main explodes), the flight of its status 1 (the speed and acceleration its MSC sets; every status asks kinetic type 2), its
// floor touch and the place of its joint 2000 at the throw.
//
// PT-S4-DUCKJR adds Duck Hunt's clay pigeon (S4ART_CLAY, with the duck's shots at it: sm4sh_weapon.c sm4sh_duck_shot) and Bowser Jr.'s falling Clown
// Car (S4ART_RCLOWN); each section below names its MSC, its parameters and its claim.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"
#include "sm4sh_sound.h"
#include "sm4sh_msc_fx.h"
#include "sm_sim.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

bool sm4sh_artd_is(const Sm4shWeaponDef *d) { return d && (d->art == S4ART_CAN || d->art == S4ART_CLAY || d->art == S4ART_RCLOWN || d->art == S4ART_SLING ||
                                                       d->art == S4ART_BULLET || d->art == S4ART_BBALL || d->art == S4ART_WATERING || d->art == S4ART_TREE || d->art == S4ART_STUMP ||
                                                       d->art == S4ART_GUNMAN || d->art == S4ART_GUNBULLET || d->art == S4ART_LSHURIKEN ||
                                                       d->art == S4ART_CHAKRAM || d->art == S4ART_RAPIDSHOT ||
                                                       d->art == S4ART_ESA || d->art == S4ART_TRAMP || sm4sh_artm_is(d)); }

static f32 asf_(u32 u)
{
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static u32 asu_(f32 f)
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

// The owner's live article of this art (NULL none).
static Entity *art_find(World *w, const Entity *owner, u8 art)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *v = &w->entities[i];
        if (!sm4sh_is_weapon(v) || sm4sh_wext(v)->removed || article_owner(w, v) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, v);
        if (d && d->art == art) return v;
    }
    return NULL;
}

// --- Duck Hunt's can (claims sm4sh.duckhunt.can-*) -----------------------------------------------------------------------------------------
// Held 1.8821 ahead of and 2.5 above Duck Hunt (sp_duckhunt_n_hit_near 392: (36.2221, 2.51) by his (34.34, 0.01)), moving with him (in the air,
// sp_duckhunt_n_air 314 .. 327), not with his hand
#define CAN_HOLD_DX 1.8821F
#define CAN_HOLD_DY 2.5F
// The throw's place, its joint 2000 at the throw as the MSC reads it (sys 0x28 on 0x7D0): 8.5 ahead of him and 2.5 above (sp_duckhunt_n_air 329:
// (-51.5, 17.969) by his (-60, 15.469); on the ground the floor lifts it to 3.91, _hit_near 407). The tick before, the probe reads it 7.1 ahead of
// him (406, _air 328): its hold's last pose, on its frame 14
#define CAN_THROW_DX 8.5F
#define CAN_THROW_DY 2.5F
#define CAN_HOLD_LATE_DX 7.1F
#define CAN_HOLD_LATE_FRAME 14.0F
// Its ground point, 3.9 under its middle: resting 3.91 over FD's floor (sp_duckhunt_n_throw 364 ..)
#define CAN_GROUND_DY 3.9F
// The owner's flag of the throw (his SpecialN game script's ON_FLAG at frame 15) and the can's instance flags: 4 let go, 5 and 7 shot, 6 it hit
#define CAN_OWNER_THROW 0x2000007Au
#define CAN_IF_THROW 4
#define CAN_IF_SHOT 5
#define CAN_IF_HIT 6
#define CAN_IF_SHOT2 7
// A press before its 9th tick of flight is kept and taken on that tick (sp_duckhunt_n_shoot_a: thrown 315, B at 320, the hop at 324; at once from 10
// ticks on, _hit_near 407 / 417, _shoot_b 315 / 345). Fitted; no parameter of the can's holds 9
#define CAN_SHOT_FRAME 9.0F

// Gone, with the shot it still holds
static void x_remove(World *w, Entity *e)
{
    sm4sh_wext(e)->removed = 1;
    Entity *o = owner_fighter(w, e);
    Entity *b = o ? art_find(w, o, S4ART_BULLET) : NULL;
    if (b && sm4sh_wext(b)->status == 0) sm4sh_wext(b)->removed = 1;
}

static void can_generate(World *w, Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (owner) e->posture.pos = e->posture.pos_prev =
        v3(owner->posture.pos.x + CAN_HOLD_DX * (f32)x->lr, owner->posture.pos.y + CAN_HOLD_DY, owner->posture.pos.z);
    x->speed[0] = x->speed[1] = 0.0F;
    x->accel[0] = x->accel[1] = 0.0F;
    x->situation = 2;
    // what the game's code sets at its making that its MSC reads at a shot: instance int 9 -1 (no hit stop running), int 15 1, float 3 39.46 (over 0
    // the shot hops it; at 0 it drops it) and float 4 1.8 (the shot's fall adds 0.001 x float 4: -0.0628 = -(0.04 + 0.021 + 0.0018), sp_duckhunt_n_hit_near
    // 417); the same values in every recorded shot (_shoot_a 324). What the game's code does with float 3 later is not recorded
    x->iint[9] = -1;
    x->iint[15] = 1;
    x->ifloat[3] = 39.46F;
    x->ifloat[4] = 1.8F;
}

static bool clay_press(World *w, Entity *owner);

bool sm4sh_artd_can_press(World *w, Entity *owner)
{
    if (strcmp(sm4sh_char(w, owner)->base.name, "duckhunt")) return false;
    Entity *c = art_find(w, owner, S4ART_CAN);
    if (!c) return clay_press(w, owner);
    Sm4shWeaponExt *x = sm4sh_wext(c);
    if (x->status != 0) x->shot_wait = 1;   // (its main hops it on this tick: sp_duckhunt_n_hit_near 417; can_move)
    return true;
}

// A side special press with the clay out is a shot too, and no new special starts: the stick held forward, B again during Clay Shooting
// (its frame 45) or after it (the clay in flight; he dashes on the stick) puts the clay in status 2 17 ticks on, as a neutral press does
// (sp_duckhunt_s_shoot_side 345 -> 362, sp_duckhunt_s_shoot_side2 385 -> 402; claim sm4sh.duckhunt.clay-side-press)
bool sm4sh_artd_clay_side_press(World *w, Entity *owner)
{
    if (strcmp(sm4sh_char(w, owner)->base.name, "duckhunt")) return false;
    return clay_press(w, owner);
}

static void can_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = owner_fighter(w, e);
    if (x->status == 0 && o && sm4sh_work_flag(w, o, CAN_OWNER_THROW)) x->iflag |= 1u << CAN_IF_THROW;   // (its main lets go: 407)
    bool shot = false;
    if (x->shot_wait && (x->status != 1 || x->status_frame >= CAN_SHOT_FRAME)) {
        x->shot_wait = 0;
        x->iflag |= (1u << CAN_IF_SHOT) | (1u << CAN_IF_SHOT2);
        shot = true;
    }
    // the duck's shot (sm4sh_weapon.c): its motion 4 from frame 0 and its box there for that tick. The game's code puts it within about 2.5 of the can
    // (sp_duckhunt_n_shoot_a 324: (-48.86, 12.74) by the can's (-48.8, 11.11); _shoot_b 345 1.3 behind, 2.0 under): taken at the can here
    // (divergence sm4sh.duckhunt.duck-box)
    if (o && shot) sm4sh_duck_motion(w, o, 4);
    if (o) sm4sh_duck_shot(w, o, e->posture.pos, shot);
    if (x->status == 0 && o) {
        f32 dx = x->frame >= CAN_HOLD_LATE_FRAME ? CAN_HOLD_LATE_DX : CAN_HOLD_DX;
        e->posture.pos = v3(o->posture.pos.x + dx * (f32)x->lr, o->posture.pos.y + CAN_HOLD_DY, o->posture.pos.z);
    }
    if (x->status != 1) {   // (every status asks kinetic type 2; the flight is status 1's, the held can and the explosion stand)
        x->speed[0] = x->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    if (x->situation == 0 && x->speed[1] <= 0.0F) {   // resting on the floor (its MSC holds the speed at 0)
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    // its spin (energy 1, presentation): its MSC's script_49 sets float 1 (degrees a frame: column 8's 15 at the throw, float 5 at a shot, 0.1 less a
    // frame down to 15 in flight) and the energy's speed float 8 (its way, +-1) times it; the Cemu frames of sp_duckhunt_n_shoot_a 318 .. 333 show it
    // turning clockwise going right (claim sm4sh.duckhunt.can-spin). Drawn by models.c; the 2026-12-28 playtest's "the can doesn't rotate"
    x->spin += x->ifloat[1] * (x->ifloat[8] != 0.0F ? x->ifloat[8] : (f32)x->lr);
    if (x->spin >= 360.0F || x->spin <= -360.0F) x->spin -= 360.0F * (f32)(s32)(x->spin / 360.0F);
    // the flight: the speed its MSC set, its acceleration added first (408: 0.96 after 1, 3.91 -> 4.87; 418: 1.0872 after the shot's 1.15)
    x->speed[0] += x->accel[0];
    x->speed[1] += x->accel[1];
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->situation = 2;
}

// The highest floor under x between top and bottom (its height in *fy, its line's normal in *nx, *ny)
static bool floor_between(World *w, f32 x, f32 top, f32 bottom, f32 *fy, f32 *nx, f32 *ny)
{
    Stage st = world_stage_view(w);
    bool any = false;
    for (s32 l = 0; l < st.nlines; l++) {
        if (!stage_line_own(&st, l) && !stage_line_on(&st, l)) continue;
        if (st.lines[l].kind != SM_LINE_FLOOR) continue;
        for (s32 s = 0; s < stage_line_nsegs(&st, l); s++) {
            Vec2 p = stage_line_vert(&st, l, s), q = stage_line_vert(&st, l, s + 1);
            f32 lo = p.x < q.x ? p.x : q.x, hi = p.x < q.x ? q.x : p.x;
            if (x < lo || x > hi || hi <= lo) continue;
            f32 y = p.y + (q.y - p.y) * (x - p.x) / (q.x - p.x);
            if (y > top || y < bottom || (any && y <= *fy)) continue;
            f32 lx = q.x - p.x, ly = q.y - p.y, ln = sm_sqrtf(lx * lx + ly * ly);
            *fy = y, *nx = ln > 0.0F ? -ly / ln : 0.0F, *ny = ln > 0.0F ? lx / ln : 1.0F;
            if (*ny < 0.0F) *nx = -*nx, *ny = -*ny;
            any = true;
        }
    }
    return any;
}

// Its floor: in flight, a floor its ground point reaches (0.01 over the line counts) or passed this tick puts it there, its middle 3.9 over the line
// + 0.01 (GroundModule 0x2722 8 reads 1): the throw's place under the floor rises (sp_duckhunt_n_hit_near 407: thrown 2.5 over Duck Hunt, 3.91 on FD;
// in the air 2.5 over him, _air 329), and falling it rests there with its x step kept (sp_duckhunt_n_throw 364, (-36.8, 3.91) from (-37.1, 4.87));
// resting, it touches the floor under it every tick (365 ..)
static void can_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    if (x->status != 1) return;
    f32 fy, nx, ny;
    f32 top = p1.y, bottom = p1.y - CAN_GROUND_DY - 0.01F;
    if (p1.y < p0.y && p0.y - CAN_GROUND_DY > top) top = p0.y - CAN_GROUND_DY;
    if (x->situation == 0) top = p1.y, bottom = p1.y - CAN_GROUND_DY - 0.02F;
    if (floor_between(w, p1.x, top, bottom, &fy, &nx, &ny)) {
        e->posture.pos.y = fy + 0.01F + CAN_GROUND_DY;
        x->touch |= 8;
        f32 *t = x->touch_at[3];
        t[0] = p1.x, t[1] = fy + 0.01F, t[2] = nx, t[3] = ny;
        if (x->speed[1] <= 0.0F) x->situation = 0, x->speed[1] = 0.0F;
        return;
    }
    x->situation = 2;   // (off the floor's end: it falls again)
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, p1.y })) x->removed = 1;
}

// The throw's tick: after its main put it at the throw's place, the floor under that place lifts it (407: 2.51 -> 3.91, in the record of the tick)
static void can_after_main(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 1 || x->status_frame != 0.0F) return;
    f32 fy, nx, ny;
    if (floor_between(w, e->posture.pos.x, e->posture.pos.y, e->posture.pos.y - CAN_GROUND_DY - 0.01F, &fy, &nx, &ny))
        e->posture.pos.y = fy + 0.01F + CAN_GROUND_DY;
}

// --- Duck Hunt's clay pigeon (claims sm4sh.duckhunt.clay-*) -------------------------------------------------------------------------------
// clay.mscsb (kind 266, article 1; parameters vl group 20, the variant's row, which Ultimate's param_clay names: 0 / 1 the throw's speed 1.4 / 0.4,
// 2 / 3 the smash throw's 1.9 / 0.26, 4 its brake across 0.01, 5 its fall 0.012, 6 its fall cap 2.0, 7 the speed under which its box hits nothing
// 0.4, 12 / 13 a hit's rise 0.5 and its speed's multiplier 0.4, 15 its life 160). Its MSC: status 0 held (made by the side special's init), 1 the
// flight and its bounces (its main reflects the speed off a floor it touches at 0.3, breaks on any other touch and at its life's end), 2 shot
// (its game script's 5-damage box, gone 24 frames on), 3 broken. The game's code: the let-go (his ON_FLAG 0x2000007B at SpecialS's frame 13 puts
// up its instance flag 4), the throw's place (its instance floats 0x29 .. 0x2B: 13 ahead of and 7 above him, sp_duckhunt_s_miss 316 (-47, 7.01)
// by (-60, 0.01), sp_duckhunt_s_air 330), its flight (the speed, acceleration and brake its MSC sets, its floor 0.75 under its middle), a hit
// (its speed across times column 13 and up at column 12, no stop: sp_duckhunt_s_hit_near 412, 1.86 -> (0.744, 0.5)) and the shot: a special
// press while it flies puts it in status 2 17 ticks on, after the duck's three shots at it (sp_duckhunt_s_shoot_air 340 -> 357,
// sp_duckhunt_s_shoot_land 420 -> 437)
#define CLAY_OWNER_THROW 0x2000007Bu
#define CLAY_IF_THROW 4
#define CLAY_IF_SMASH 5
#define CLAY_THROW_DX 13.0F
#define CLAY_THROW_DY 7.0F
#define CLAY_GROUND_DY 0.75F
#define CLAY_SHOT_TICKS 17
#define CLAY_ST_SHOT 2
enum { CLAY_COL_INVALID = 7, CLAY_COL_HIT_VY = 12, CLAY_COL_HIT_MUL = 13 };

static void clay_generate(World *w, Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (owner) sm4sh_art_hold_place(w, e, owner), e->posture.pos_prev = e->posture.pos;
    x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = x->brake[0] = x->brake[1] = 0.0F;
    x->situation = 2;
    // (what the game's code sets at its making that its MSC reads: instance ints 7 and 0xB -1 (no shot marks, no rebound stop), and flag 5, the
    // smash throw's speeds: every recorded throw (the stick pushed at the press) flies at columns 2 / 3)
    x->iint[7] = -1;
    x->iint[11] = -1;
    x->iflag |= 1u << CLAY_IF_SMASH;
}

static bool clay_press(World *w, Entity *owner)
{
    Entity *c = art_find(w, owner, S4ART_CLAY);
    if (!c) return false;
    Sm4shWeaponExt *x = sm4sh_wext(c);
    if (x->status == 1 && !x->shot_wait) x->shot_wait = CLAY_SHOT_TICKS + 1;   // (counted down from its own update of the press's tick)
    return true;
}

static void clay_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = owner_fighter(w, e);
    if (x->status == 0) {
        if (o && sm4sh_work_flag(w, o, CLAY_OWNER_THROW)) x->iflag |= 1u << CLAY_IF_THROW;
        if (o) sm4sh_art_hold_place(w, e, o);
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    if (x->status != 1) {
        x->speed[0] = x->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    // the flight: braked across toward rest, its acceleration added, then moved (sp_duckhunt_s_miss 317: (1.9, 0.26) -> (1.89, 0.248))
    f32 bx = x->brake[0], vx = x->speed[0];
    x->speed[0] = vx > bx ? vx - bx : vx < -bx ? vx + bx : 0.0F;
    x->speed[1] += x->accel[1];
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->situation = 2;
}

// Its floor: its ground point (0.75 under its middle) reaching a floor this tick puts it there, 0.01 over the line (sp_duckhunt_s_shoot_land 376:
// (48.7, 0.76) on FD), with the floor touch its main bounces on
static void clay_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 1) return;
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    f32 fy, nx, ny;
    f32 top = p0.y - CLAY_GROUND_DY > p1.y ? p0.y - CLAY_GROUND_DY : p1.y, bottom = p1.y - CLAY_GROUND_DY - 0.011F;   // (its rest height exactly is a touch, sp_duckhunt_s_hit_near 538; 0.009 over it not, sp_duckhunt_s_miss 403)
    if (p1.y <= p0.y && floor_between(w, p1.x, top, bottom, &fy, &nx, &ny)) {
        e->posture.pos.y = fy + 0.01F + CLAY_GROUND_DY;
        x->touch |= 8;
        f32 *t = x->touch_at[3];
        t[0] = p1.x, t[1] = fy + 0.01F, t[2] = nx, t[3] = ny;
        x->situation = 0;
        return;
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, p1.y })) x->removed = 1;
}

// The shot: 17 ticks after the press, after its main (its flight of that tick done), the game's code puts it in status 2 (sp_duckhunt_s_shoot_air
// 357: shot where it flew to, (22.29, 7.338))
static void clay_after_main(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (!x->shot_wait || x->status != 1) return;
    x->shot_wait--;
    Entity *o = owner_fighter(w, e);
    if (!o) return;
    // the duck (sm4sh_weapon.c): its motion 8 from frame 0 on the press and 8 ticks on, 12 at 16; its shots on 5, 13 and 16 (sp_duckhunt_s_shoot_land
    // 425 / 433 / 436: 1.8 each on Fox beside the clay). The first two fall about the clay where the game's code picks (53.62, 1.64 and 55.50,
    // -0.07 by the clay's 54.86, 0.76; 21 and 14 short of it in _shoot_air): taken at the clay here (divergence sm4sh.duckhunt.duck-box)
    s32 k = CLAY_SHOT_TICKS - (s32)x->shot_wait;
    if (k == 0 || k == 8) sm4sh_duck_motion(w, o, 8);
    if (k == 16) sm4sh_duck_motion(w, o, 12);
    sm4sh_duck_shot(w, o, e->posture.pos, k == 5 || k == 13 || k == 16);
    if (x->shot_wait) return;
    x->atk_off = 0;   // (the shot's box hits whatever its speed was: Fox 5.25 at once, sp_duckhunt_s_shoot_land 437)
    sm4sh_art_status(w, o, 1, CLAY_ST_SHOT);
}

// Its box hits nothing while it is slower than column 7 (its main's AttackModule 0x2722 (1)); the box stands meanwhile (the probe lists it:
// sp_duckhunt_s_miss 378 .., 0.37 across)
static void clay_attack_valid(Entity *e, bool valid) { sm4sh_wext(e)->atk_off = !valid; }

// --- Bowser Jr.'s falling Clown Car (Abandon Ship; claim sm4sh.koopajr.remainclown) ----------------------------------------------------------
// remainclown.mscsb (kind 310, article 5, made by his SpecialHi's jump, status 0x15D: sys20 0x2710 5; parameters vl group 18, the variant's row, which
// Ultimate's param_remainclown names: 0 its life 40, 1 its gravity 0.05, 2 its bounce 0.8). Its MSC: status 0 the fall, its life counted down to 0 and
// then status 1 (the explosion: its game script's 13-damage box, radius 14, gone after its frame 1); its main, on the tick its situation changes, takes
// kinetic type 0x20 in the air and on the floor multiplies its speed by (1, -column 2) (KineticModule 1): it bounces. The game's code: its place at
// the making (5.646 over him: a joint of his jump's pose, sp_koopajr_hi_ground 395 (-60, 5.656) by his (-60, 0.01), sp_koopajr_hi_air 407 17.613 by
// 11.967), its fall (type 0x20: its gravity added, then moved: 5.66 -> 4.91 over 5 ticks, 395 .. 400) and its floor (its middle at the floor, 0.01 over
// FD's line: the first touch at 410 from -0.75, up at 0.6, 0.56 at 411; the second at 433, the explosion at 434 at 0.4)
#define RCLOWN_DY 5.646F
enum { RCLOWN_COL_GRAVITY = 1 };

static void rclown_generate(World *w, Entity *e, Entity *owner)
{
    (void)w;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (owner) e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y + RCLOWN_DY, owner->posture.pos.z);
    x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
    x->situation = 2;
}

static void rclown_move(World *w, Entity *e)
{
    (void)w;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 0) {   // (the explosion stands)
        x->speed[0] = x->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    x->speed[0] += x->accel[0];
    x->speed[1] += x->accel[1];
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}

static void rclown_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 0) return;
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    f32 fy, nx, ny;
    if (p1.y <= p0.y && floor_between(w, p1.x, p0.y, p1.y - 0.011F, &fy, &nx, &ny)) {   // (433: reaching 0.01 exactly is a touch)
        e->posture.pos.y = fy + 0.01F;
        x->touch |= 8;
        f32 *t = x->touch_at[3];
        t[0] = p1.x, t[1] = fy + 0.01F, t[2] = nx, t[3] = ny;
        x->situation = 0;
        return;
    }
    x->situation = 2;
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, p1.y })) x->removed = 1;
}

// --- Villager's slingshot and its shot (claim sm4sh.murabito.slingshot) -----------------------------------------------------------------------
// His forward and back air's game scripts make the slingshot (unk_0A7BF1D4(4, 1) at frame 0: article 4, kind 134, slingshot.mscsb, one status that
// only sets its motion). It stands at him (nrm_murabito_air 536 .. 571: its place his to the digit) and plays his motion: its motion is the one of
// its table whose hash is his (AttackAirF 0, AttackAirB 1), on his frame. Its game scripts make its own article 0, the shot (kind 135, bullet.mscsb),
// at frame 0 and let it go at frame 8 (AttackAirF; 11 AttackAirB, nrm_murabito_x_bair 321) with Set_ExAnchored_Article_Action(0, 2): the shot's status 1 on that tick (545, life
// 14 - 1), its motion 1 when its instance flag 4 is up (the forward one: 7 / 4 / 2.5 damage) and 2 when not (the back one: 9 / 5 / 3). It goes when he
// leaves the air attack (572, his landing). The shot flies 4.8 a tick along his facing (column 0) and falls by 0.1 a tick (column 2) from a rise of
// 0.4816 (fitted: 545 .. 557 to 1e-5, no column holds it), from 10.849 ahead of, 7.897 over and 0.025 in front of him at the shot (fitted, 545); its life is its MSC's
// (column 6, 14), a touch of the stage ends it. Held, it is on the slingshot's band (its place there is not modelled: the suite leaves it out).
#define ART_SLING 4
#define ART_BULLET 40   // (the slingshot's article 0; Villager never makes it himself: the sim's number for it, sm4sh_match.c)
// (the back air's: 11.268 behind, 7.535 over, 0.0385 behind his plane; nrm_murabito_x_bair 321)
static const f32 kBulletShot[2][3] = { { 10.84887F, 7.89656F, 0.02545F }, { 11.26825F, 7.53463F, -0.0385F } };
// Held, the shot sits in the slingshot's pouch, which its animation pulls back: its place from him by the attack's frame, read off the recordings
// (forward air: sp_murabito_tools 691 .. 699 and nrm_murabito_air 536 .. 544 the same to 0.001; back air: nrm_murabito_x_bair 309 .. 320), x along
// his facing, z toward the camera when he faces right (taken as mirrored when he faces left: no recording faces left); claim sm4sh.murabito.bullet-held
static const f32 kBulletHeldF[9][3] = {
    { 1.160F, 6.759F, 3.493F }, { 0.092F, 6.963F, 3.388F }, { -0.780F, 7.080F, 3.204F }, { -0.947F, 7.089F, 3.136F }, { -1.068F, 7.096F, 3.059F },
    { -1.157F, 7.109F, 3.000F }, { -1.250F, 7.137F, 2.966F }, { -1.310F, 7.182F, 2.965F }, { 5.240F, 7.514F, 1.269F } };
static const f32 kBulletHeldB[12][3] = {
    { 1.040F, 4.655F, 2.994F }, { 1.652F, 5.065F, 2.926F }, { 2.311F, 5.353F, 2.744F }, { 3.016F, 5.475F, 2.459F }, { 3.634F, 5.534F, 2.096F },
    { 3.852F, 5.589F, 1.361F }, { 3.445F, 5.676F, 0.286F }, { 2.462F, 6.050F, -1.325F }, { 1.759F, 6.462F, -2.497F }, { 1.259F, 7.600F, -3.099F },
    { 1.175F, 7.608F, -3.007F }, { -5.639F, 7.666F, -1.436F } };
#define BULLET_RISE 0.4816F
enum { BULLET_SPEED = 0, BULLET_FALL = 2 };
#define BULLET_IF_FWD 4

static s32 sling_motion(World *w, const Entity *e, const Entity *o)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    const Sm4shChar *ch = o ? sm4sh_char(w, o) : NULL;
    s32 m = o ? sm4sh_cext(o)->motion : -1;
    if (!d || !ch || m < 0 || (u32)m >= ch->nmotions) return 0;
    for (u32 k = 0; k < d->nmotions; k++)
        if (d->motion_hash[k] == ch->motions[m].hash) return (s32)k;
    return 0;
}

static void sling_place(World *w, Entity *e, Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    e->posture.pos = o->posture.pos;
    x->lr = (s8)o->posture.facing;
    e->posture.facing = x->lr;
    x->frame = sm4sh_cext(o)->frame;
    x->situation = 2;
}

static void bullet_hold_place(Entity *e, const Entity *o)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    const bool fwd = (x->iflag >> BULLET_IF_FWD) & 1;
    s32 f = (s32)sm4sh_cext(o)->frame;
    const s32 n = fwd ? 9 : 12;
    f = f < 0 ? 0 : f >= n ? n - 1 : f;
    const f32 *k = fwd ? kBulletHeldF[f] : kBulletHeldB[f], sl = o->posture.facing < 0 ? -1.0F : 1.0F;
    e->posture.pos = v3(o->posture.pos.x + k[0] * sl, o->posture.pos.y + k[1], o->posture.pos.z + k[2] * sl);
}

static void bullet_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = owner_fighter(w, e);
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    if (x->status == 0) {   // held in the pouch (kBulletHeld*)
        if (o) bullet_hold_place(e, o);
        x->situation = 2;
        if (!art_find(w, o, S4ART_SLING)) x->removed = 1;   // (no slingshot, no shot: he left the attack before it went)
        return;
    }
    if (x->shot_wait) {   // the shot's tick: its place by him as he moved this tick
        x->shot_wait = 0;
        const f32 *k = kBulletShot[(x->iflag >> BULLET_IF_FWD) & 1 ? 0 : 1];
        if (o) e->posture.pos = v3(o->posture.pos.x + k[0] * (f32)x->lr, o->posture.pos.y + k[1], o->posture.pos.z + k[2]);
        x->speed[0] = sm4sh_art_param(w, e, BULLET_SPEED) * (f32)x->lr;
        x->speed[1] = 0.0F;   // (the probe's flight energy reads no y: the fall is an energy of its own, kept in accel[1])
        x->accel[1] = BULLET_RISE;
        return;
    }
    x->accel[1] -= sm4sh_art_param(w, e, BULLET_FALL);
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->accel[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->accel[1], 0.0F);
    x->situation = 2;
}

static void bullet_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 1) return;
    x->touch = x->hit_ground;   // (its MSC asks 0x2722 with every bit: any line it crossed ends it)
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

// --- Villager's bowling ball (claim sm4sh.murabito.bowlingball) ---------------------------------------------------------------------------
// His forward smash's unk_0A7BF1D4(2, 0) at frame 1 makes it held (bowlingball.mscsb, article 2, kind 132: status 0, in his hands, its place there
// not modelled), its SHOOT_ARTICLE(2) at frame 19 drops it (status 1: its life 120, the MSC's) from 7.37 ahead of and 13.28 over him (fitted,
// nrm_murabito_x_fsmash 428). It falls from rest by its column 4 (0.19) a tick to its column 5 (2.8; 429 .. 437), its box through whoever it hits
// (Fox at 433: 15 x 1.05), and its ground point (column 7, 3 under it) on a floor ends the fall there (438: 3.01 over FD's 0.01; GroundModule 0x16
// reads it): status 2, whose motion's script takes it away at its frame 9 (448)
#define BBALL_SHOT_DX 7.37F
#define BBALL_SHOT_DY 13.27987F
enum { BBALL_GRAV = 4, BBALL_FALL_MAX = 5, BBALL_GROUND = 7 };

static void bball_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = owner_fighter(w, e);
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    if (x->status == 0) {   // held: at him (not his hands' place); gone if he leaves the smash before the drop
        if (o) e->posture.pos = o->posture.pos, x->lr = (s8)o->posture.facing, e->posture.facing = x->lr;
        x->situation = 2;
        if (!o || (sm4sh_cext(o)->status != S4ST_ATTACK_S4_START && sm4sh_cext(o)->status != S4ST_ATTACK_S4_HOLD && sm4sh_cext(o)->status != S4ST_ATTACK_S4))
            x->removed = 1;
        return;
    }
    if (x->status != 1) return;
    if (x->shot_wait) {   // the drop's tick: its place by him as he moved this tick, at rest
        x->shot_wait = 0;
        if (o) e->posture.pos = v3(o->posture.pos.x + BBALL_SHOT_DX * (f32)x->lr, o->posture.pos.y + BBALL_SHOT_DY, o->posture.pos.z);
        x->speed[0] = x->speed[1] = 0.0F;
        return;
    }
    x->speed[1] -= sm4sh_art_param(w, e, BBALL_GRAV);
    f32 lim = sm4sh_art_param(w, e, BBALL_FALL_MAX);
    if (x->speed[1] < -lim) x->speed[1] = -lim;
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(0.0F, x->speed[1], 0.0F);
    x->situation = 2;
}

static void bball_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 1 || x->speed[1] >= 0.0F) return;
    f32 g = sm4sh_art_param(w, e, BBALL_GROUND), fy, nx, ny;
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    if (floor_between(w, p1.x, p0.y - g, p1.y - g, &fy, &nx, &ny)) {
        e->posture.pos.y = fy + 0.01F + g;
        x->touch |= 8;
        x->speed[1] = 0.0F;
        return;
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, p1.y })) x->removed = 1;
}

// --- Timber's water and tree (claim sm4sh.murabito.timber-water) --------------------------------------------------------------------------
// His second press (0x168) waters: the can's partial motion SpecialLw2 holds his flag 0x20000078 from its frame 4 to 30, and while it is up his
// main makes a droplet every 6 frames (fighter int 0x11000012 from param 0x8000000, 6: generate 11 at its frame 4, 10, 16, 22, 28;
// sp_murabito_lw_full 474 .. 498). The droplet (sprinkling_water.mscsb, article 11, kind 144; vl group 24 row 0: 0 its speed 1.8, 2 its rise 0.4,
// 3 its gravity 0.1, 4 its fall limit 2, 5 its life 16) is born at the can's spout (kWaterSpout: the recorded places, the partial pose is not
// played), still on that tick; it flies 1.8 forward (the game adds a random 0 .. 0.01, column 1: 1.8007 .. 1.8093; the sim its mean), its rise
// less 0.1 a tick, and goes as it comes within 0.01 of a floor. The sprout's search box (its column 3, 4) counts a
// droplet once, on the tick after it is born (its int 0x10000008, 5 down: 475, 481 .. 499), and at 0 its MSC makes the tree (sys 0x2A 0x2713:
// kind 142, its parameters vl group 25 row 0: 1 its life 600) 4.6 over the floor under it and goes (499)
#define WATER_IF_COUNTED 5
#define WATER_GROUND 0.15F
#define TREE_ARTICLE 10
#define TREE_CUT_FRAMES 33.0F
#define STUMP_STAND_FRAMES 35.0F
#define STUMP_ARTICLE 13   // (the stump: sm4sh_match.c)
#define TREE_OVER_FLOOR 4.6F
enum { WATER_SPEED = 0, WATER_SPREAD = 1, WATER_RISE = 2, WATER_GRAV = 3, WATER_FALL_MAX = 4 };

// The spout's place by him at the can's frames 4, 10, 16, 22, 28 (the five droplets of sp_murabito_lw_full 474 .. 498: the partial pose is not
// played, its joint's place is taken from the recording; later frames take the last)
static const f32 kWaterSpout[5][2] = { { 6.9732F, 2.1986F }, { 7.2544F, 2.1247F }, { 7.0189F, 2.2625F }, { 6.9598F, 2.4176F }, { 6.8335F, 2.4088F } };

static void water_generate(World *w, Entity *e, Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = (s8)o->posture.facing;
    e->posture.facing = x->lr;
    s32 k = (s32)((sm4sh_cext(o)->part_frame - 4.0F) / 6.0F + 0.5F);
    k = k < 0 ? 0 : k > 4 ? 4 : k;
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + kWaterSpout[k][0] * (f32)x->lr, o->posture.pos.y + kWaterSpout[k][1], o->posture.pos.z);
    x->situation = 2;
}

// The sprout's search box: the droplet counted once while within its size of the sprout
static void water_search(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->iflag & (1u << WATER_IF_COUNTED)) return;
    Entity *sp = art_find(w, owner_fighter(w, e), S4ART_SPROUT);
    if (!sp || sm4sh_wext(sp)->status != 2) return;
    f32 r = sm4sh_art_param(w, sp, 3), dx = e->posture.pos.x - sp->posture.pos.x, dy = e->posture.pos.y - sp->posture.pos.y;
    if (dx * dx + dy * dy > r * r) return;
    x->iflag |= 1u << WATER_IF_COUNTED;
    if (sm4sh_wext(sp)->iint[8] > 0) sm4sh_wext(sp)->iint[8]--;
}

static void water_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    if (x->shot_wait) {
        x->shot_wait = 0;
    } else {
        x->speed[1] -= sm4sh_art_param(w, e, WATER_GRAV);
        f32 lim = sm4sh_art_param(w, e, WATER_FALL_MAX);
        if (x->speed[1] < -lim) x->speed[1] = -lim;
        e->posture.pos.x += x->speed[0];
        e->posture.pos.y += x->speed[1];
        e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    }
    water_search(w, e);
}

static void water_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 fy, nx, ny;
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    // (gone on the tick it comes within WATER_GROUND of the floor: 0.0086 and 0.0725 over it are gone, 0.2276 is not; sp_murabito_lw_full 485, 497,
    // 503; the value between is taken)
    if (x->speed[1] < 0.0F && floor_between(w, p1.x, p0.y - WATER_GROUND, p1.y - WATER_GROUND, &fy, &nx, &ny)) x->removed = 1;
    else if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, p1.y })) x->removed = 1;
}

// The felled tree (tree.mscsb status 3; parameters vl group 25 row 0: 4 the speed its boxes go at (0.3), 8 the bound's share of the step (0.6),
// 10 its gravity (0.05), 11 its turn a tick in degrees (1)). Its fall plays TreeCutR (motion 12, away from a chop from its left) or TreeCutL (16):
// its place is where it stood plus its clip's TreeN translation, the clip's z along -x (sp_murabito_lw_hit 767 .. 798: 26.02 .. 31.21; _l
// 787 .. 818 the other way). Where the trunk meets the floor (the fall's frame 33 in both recordings; the game's touch test on the trunk is not
// made) its MSC takes the place back half the step (PostureModule 0x2716 of the step x -0.5) and it bounds: the step x 0.6, its y reversed, less 0.05
// a tick, the trunk turning on 1 degree a tick (its MSC's StatusModule 0x15 4) from its fall's last angle, motion 20, life 120 (799: 31.44, 4.14;
// speed 0.2816, 0.6423). In a hit's stop it holds. Once its speed is at most column 4 its boxes go (AttackModule 0x2719, 820). The second touch
// (14 ticks of the bound in both recordings, through lw_hit's stop of 10: 823 / 833) ends it: no more speed, status 1 (motion 36), its stump
// standing up on the same tick. Claim sm4sh.murabito.tree-fall
#define TREE_JOINT 1                 // (TreeN: its model.vbn's second joint, model.jtb's 2001)
#define TREE_BOUND_FRAMES 14.0F
#define TREE_BOUND_LIFE 120
enum { TREE_COL_CLEAR_SPEED = 4, TREE_COL_BOUND = 8, TREE_COL_GRAV = 10, TREE_COL_TURN = 11 };
#define TREE_SF_CLEARED 2            // (its status flag 0x21000002: the boxes cleared)

static bool tree_clip_t(World *w, const Sm4shWeaponDef *d, s32 motion, f32 frame, Vec3 *t)
{
    ClipId c = d->limb_clip && motion >= 0 && (u32)motion < d->nmotions ? d->limb_clip[motion] : 0;
    if (!c || d->limb_sk.njoints <= TREE_JOINT || d->limb_sk.njoints > SM_MAX_BONES) return false;
    BonePose b[SM_MAX_BONES];
    anim_pose_rest(&d->limb_sk, b);
    anim_pose_apply(world_clip(w, c), frame, b, d->limb_sk.njoints);
    *t = b[TREE_JOINT].t;
    return true;
}

// The wood its bound leaves (claim sm4sh.murabito.wood; tree.mscsb script_61 / 48): as many pieces as the game's code says (sys 0x21 0x3F0:
// 1 in sp_murabito_lw_hit, 0 in _l; oracle point rng.wood_count, else an even draw, Tier 4), each thrown at its column 17's speed (1.7) and 50
// degrees up its fall's way, each a draw of +-0.3 / +-20 (its MSC's sysA(6) at pc 0x12D5: 1.5399 at 38.81, 799), from the trunk's middle
// (the game's code's two trunk points, its floats 5 .. 8, 0.75 of their mean from where the fall's frame 33 put it: 13.46 along the fall and 1.0
// up in both, not made otherwise)
enum { TREE_COL_WOOD_ANGLE = 14, TREE_COL_WOOD_SPREAD = 16, TREE_COL_WOOD_SPEED = 17, TREE_COL_WOOD_SPEED_SPREAD = 19 };
#define WOOD_OUT_X 13.4625F
#define WOOD_OUT_Y 1.0022F
static void tree_wood(World *w, Entity *e, f32 x0, f32 y0)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const s32 ei = entity_index(w, e);
    u32 n = (x->iflag >> 7) & 1 ? 1u : rng_gameplay(w, ei, "wood_count", 2);   // (its instance flag 7 asks for one)
    const f32 lr = x->tree_fall == 16 ? -1.0F : 1.0F;
    for (u32 k = 0; k < n; k++) {
        f32 cs = sm4sh_art_param(w, e, TREE_COL_WOOD_SPEED_SPREAD), as = sm4sh_art_param(w, e, TREE_COL_WOOD_SPREAD);
        f32 sp = sm4sh_art_param(w, e, TREE_COL_WOOD_SPEED) + (f32)rng_gameplay(w, ei, "msc_randf", 1u << 24) * (2.0F * cs / 16777216.0F) - cs;
        f32 an = sm4sh_art_param(w, e, TREE_COL_WOOD_ANGLE) + (f32)rng_gameplay(w, ei, "msc_randf", 1u << 24) * (2.0F * as / 16777216.0F) - as;
        if (lr < 0.0F) an = 180.0F - an;
        f32 sn, c;
        sm4sh_sincos(an * (3.14159265F / 180.0F), &sn, &c);
        sm4sh_item_wood(w, (Vec2){ x0 + WOOD_OUT_X * lr, y0 + WOOD_OUT_Y }, sp * c, sp * sn);
    }
}

static void tree_fall(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->stop) return;
    if (x->motion == 12 || x->motion == 16) {
        if (!x->tree_fall) {
            x->tree_fall = (s8)x->motion;
            x->tree_base[0] = e->posture.pos.x, x->tree_base[1] = e->posture.pos.y;
        }
        if (x->frame <= 0.0F) return;   // (its first step is the tick after the chop: 766 at its place, 767 on)
        Vec3 t;
        bool bound = x->frame >= TREE_CUT_FRAMES;
        if (!tree_clip_t(w, d, x->motion, bound ? TREE_CUT_FRAMES : x->frame, &t)) return;
        f32 nx = x->tree_base[0] - t.z, ny = x->tree_base[1] + t.y;
        f32 sx = nx - e->posture.pos.x, sy = ny - e->posture.pos.y;
        if (!bound) {
            e->posture.pos.x = nx, e->posture.pos.y = ny;
            return;
        }
        tree_wood(w, e, nx, ny);
        e->posture.pos.x = nx - 0.5F * sx, e->posture.pos.y = ny - 0.5F * sy;
        f32 m = sm4sh_art_param(w, e, TREE_COL_BOUND);
        x->speed[0] = m * sx, x->speed[1] = -m * sy;
        x->sint[2]++;   // (its touches, status int 0x11000002: the bound's sound script plays L08 on the first, sp_murabito_lw_hit 799)
        x->iint[3] = TREE_BOUND_LIFE, x->iint[4] = TREE_BOUND_LIFE + 1;   // (its main of this tick counts it down after: 120 in the record, 799)
        sm4sh_art_motion(w, e, 20, 1.0F);
        return;
    }
    if (x->motion != 20) return;
    x->speed[1] -= sm4sh_art_param(w, e, TREE_COL_GRAV);
    e->posture.pos.x += x->speed[0], e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    f32 c = sm4sh_art_param(w, e, TREE_COL_CLEAR_SPEED);
    if (!(x->sflag & (1u << TREE_SF_CLEARED)) && x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1] <= c * c) {
        x->sflag |= 1u << TREE_SF_CLEARED;
        hitbox_clear_all(&e->hit);
    }
    if (x->frame >= TREE_BOUND_FRAMES) {   // (this tick's step taken: 833 is 832 + the speed)
        x->speed[0] = x->speed[1] = 0.0F;
        x->iint[3] = 0, x->iint[4] = -1;
        x->situation = 0;   // (lying on the floor: its status 1's init, StatusModule 0x18 5 (situation 0), 823)
        x->iint[10] = 36;   // (the motion its status 1 plays, instance int 0x1000000A: its MSC's script_46(0x24) on the touch)
        sm4sh_art_set_status(w, e, 1);
        Entity *st = art_find(w, owner_fighter(w, e), S4ART_STUMP);   // (its stump stands on the same tick)
        if (st && sm4sh_wext(st)->status == 0) sm4sh_art_set_status(w, st, 1);
    }
}

// The standing tree is a target of the fighters' boxes (Timber's axe; claim sm4sh.murabito.tree-chop): a sphere TREE_HURT_UP over its place of radius
// TREE_HURT_R, a stand-in for the game's damage shape (Tier 4: the traced hit, sp_murabito_lw_hit 765, meets it with the axe's two boxes 1.7 and
// 2.9 from the trunk). Its hit callback raises its instance flag 0x20000005 (its MSC reads it the next tick and falls), counts the hit by side
// (instance ints 8, the attacker left of it, and 9: its MSC falls on the second from one side, the side's way, and wobbles on the first; 765, the
// third press's hit before it at 565) and tells Timber's axe it hit (the status flag 0x2100000D its main reads next tick for SpecialLw3Hit, 766)
#define TREE_HURT_UP 3.0F
#define TREE_HURT_R 5.0F
bool sm4sh_art_target_shape(const World *w, const Entity *e, Vec3 *a, Vec3 *b, f32 *r)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (d && d->art == S4ART_HYDRANT) return sm4sh_artm_target_shape(w, e, a, b, r);
    if (!d || d->art != S4ART_TREE || sm4sh_cwext(e)->status != 2) return false;
    *a = *b = v3(e->posture.pos.x, e->posture.pos.y + TREE_HURT_UP, e->posture.pos.z);
    *r = TREE_HURT_R;
    return true;
}

bool sm4sh_art_target_hit(World *w, Entity *e, Entity *atk, u32 hbi)
{
    (void)hbi;
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (d && d->art == S4ART_HYDRANT) return sm4sh_artm_target_hit(w, e, atk, hbi);
    if (!d || d->art != S4ART_TREE) return false;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->iflag |= 1u << 5;
    x->iint[atk->posture.pos.x <= e->posture.pos.x ? 8 : 9]++;
    const s32 m = sm4sh_ext(atk)->motion;
    if (m == 0x2B1 || m == 0x2C1) sm4sh_work_flag_set(w, atk, 0x2100000Du, true);
    return true;
}

// The trunk's turn after its bound (radians, toward the side it fell to), for its boxes (sm4sh_weapon.c limb_place)
bool sm4sh_art_tree_pose(const World *w, const Entity *e, s32 *clip_motion, f32 *frame, f32 *turn)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    if (!d || d->art != S4ART_TREE || !x->tree_fall || !((x->status == 3 && x->motion == 20) || x->status == 1)) return false;
    *clip_motion = x->tree_fall;
    *frame = TREE_CUT_FRAMES;
    // (lying, status 1: the bound's last turn held; the game draws it so until it goes, sp_murabito_lw_hit 813 .. 845, where the model's rest
    // stood it upright again for those ticks: the 2026-12-28 playtest's "the upright tree reappears for a moment")
    const f32 fr = x->status == 1 ? TREE_BOUND_FRAMES : x->frame;
    f32 a = fr * sm4sh_art_param(w, e, TREE_COL_TURN) * (3.14159265F / 180.0F);
    *turn = x->tree_fall == 12 ? -a : a;
    return true;
}

// The sprout's sys 0x2A: 2 (1) answers 1, 0x2713 (1, 0x4CC) turns it into the tree (sp_murabito_lw_full 499)
bool sm4sh_artd_sprout_sys(World *w, Entity *e, u32 sel, u32 *ret)
{
    *ret = sel == 2 ? 1u : 0u;
    if (sel != 0x2713) return sel == 2;
    Entity *o = owner_fighter(w, e);
    if (!o) return true;
    sm4sh_weapon_generate(w, o, TREE_ARTICLE);
    Entity *t = art_find(w, o, S4ART_TREE);
    if (t) {   // (made over the sprout, then stood on the floor: its first record's previous place 4.6606, its place 4.61 over FD's 0.01)
        f32 fy = e->posture.pos.y, nx, ny;
        if (floor_between(w, e->posture.pos.x, e->posture.pos.y + 1.0F, e->posture.pos.y - 5.0F, &fy, &nx, &ny)) fy += 0.01F;
        else fy = e->posture.pos.y;
        t->posture.pos_prev = v3(e->posture.pos.x, e->posture.pos.y + TREE_OVER_FLOOR, e->posture.pos.z);
        t->posture.pos = v3(e->posture.pos.x, fy + TREE_OVER_FLOOR, e->posture.pos.z);
        sm4sh_wext(t)->lr = sm4sh_wext(e)->lr;
        t->posture.facing = sm4sh_wext(e)->lr;
        sm4sh_wext(t)->situation = 0;
        sm4sh_wext(t)->created = 0;   // (made in the sprout's update, before its own: it runs this tick, its life 599 at 499, its frame 0)
    }
    sm4sh_wext(e)->removed = 1;
    return true;
}

bool sm4sh_artd_fighter_generate(World *w, Entity *owner, s32 article)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    for (u32 i = 0; i < ch->nweapons; i++) {
        const Sm4shWeaponDef *d = &ch->weapons[i];
        if (d->article != article || (d->art != S4ART_SLING && d->art != S4ART_BBALL)) continue;
        if (art_find(w, owner, d->art)) return true;   // (one at a time: a landing's motion that replays the script makes none)
        sm4sh_weapon_generate(w, owner, article);
        return true;
    }
    return false;
}

bool sm4sh_artd_script(World *w, Entity *e, u32 opcode, u32 p0, u32 p1)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d || d->art != S4ART_SLING || p0 != 0) return false;
    Entity *o = owner_fighter(w, e);
    if (!o) return true;
    if (opcode == 0x23A9AC4Bu) {   // GENERATE_ARTICLE(0): its shot, held on the band
        if (!art_find(w, o, S4ART_BULLET)) sm4sh_weapon_generate(w, o, ART_BULLET);
        return true;
    }
    if (opcode == 0x326E0EB5u && p1 == 2) {   // Set_ExAnchored_Article_Action(0, 2): let go
        Entity *b = art_find(w, o, S4ART_BULLET);
        if (b && sm4sh_wext(b)->status == 0) {
            sm4sh_wext(b)->shot_wait = 1;
            sm4sh_art_shoot_later(w, o, ART_BULLET);   // (its update of the tick is the shoot: status 1 and its main once, 545 life 13, frame 0)
        }
        return true;
    }
    return true;
}

// --- Duck Hunt's Wild Gunman and his shot (claims sm4sh.duckhunt.gunman-*) -------------------------------------------------------------------
// gunman.mscsb (kind 264, article 0; parameters vl group 22, the variant's row: 0 the air start's lift 0.3, 1 the fall's gravity 0.02, 2 its limit 0.5,
// 3 .. 7 the five gunmen's wait in seconds (1, 1.2, 0.8, 0.9, 0.6), 0xD the frames added to it (12), 0xE the frames after the shot (100), 0x19 a scale
// on the wait (1)). Its MSC: status 0 the wait (its countdown, instance ints 3 / 4, the wait x 60 + 12, then status 1), 1 the shot (its sys 0x20 0x2710
// 1 makes the shot; 100 ticks, then gone), 2 .. 5 his reactions to a hit (not made here). Which of the five he is (instance int 7) is the game's code's
// at his making; each one's muzzle (instance floats 5 and 6: ahead and up) his MSC sets (4, 6 for the fourth). gunmanbullet.mscsb (kind 265): one
// status of 10 ticks; its game script's five boxes are the five gunmen's (box k the kind k's; the game's code keeps the one).
//   The recordings: sp_duckhunt_lw_hit_near (made 394 at 39.45, the fourth kind (3), the shot at 458 from (43.45, 6.01), Fox 16.5 ahead hit at 459
// for 7.35: box 3, 7 x 1.05, 70 degrees), _hit_far (the fourth again, Fox 46 ahead of the muzzle, hit the tick after the shot) and _miss (the third
// kind (2): the shot at 363 from (3, 9.768) ahead, Fox 104 ahead not hit). The shot stands still at its muzzle while it lives (its place on every
// record); its box is no ball there: it reaches a fighter 46 ahead on its second tick. Taken here as a line from the muzzle along the facing,
// GUN_REACH long, from the shot's second tick (claim sm4sh.duckhunt.gunman-shot; Ultimate's same Gunman reaches 50 at most, ult.duckhunt.gunman-kinds)
#define GUNMAN_BULLET_ARTICLE 20   // (the sim's number for the shot in Duck Hunt's table: sm4sh_match.c)
#define GUN_REACH 50.0F
#define GUN_IF_AIR 4               // (his instance flag 4: made in the air, his init's lift)
enum { GUN_COL_LIFT = 0 };

// The gunman's kind (instance int 7): the game's code draws it at his making (the oracle point rng.gunman_kind replays a recording's)
static void gunman_generate(World *w, Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->iint[7] = (s32)rng_gameplay(w, entity_index(w, e), "gunman_kind", 5u);
    x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
    if (owner && owner->situation != SM_GROUND) x->iflag |= 1u << GUN_IF_AIR;
    x->situation = 2;   // (off the floor on the tick he is made, on it the next: sp_duckhunt_lw_hit_near 394 / 395)
}

static void gunman_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->situation == 0 || !x->straight) {   // (on the floor he stands; the kinetic off holds him where he is)
        x->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    x->speed[1] += x->accel[1];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(0.0F, x->speed[1], 0.0F);
}

// His floor: falling onto a floor puts him on it, 0.01 over the line (as he stands at his making: 0.01 on FD)
static void gunman_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->situation == 0 || x->created) return;   // (the tick he is made he reads off the floor: sp_duckhunt_lw_hit_near 394)
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    f32 fy, nx, ny;
    if (p1.y <= p0.y && floor_between(w, p1.x, p0.y, p1.y - 0.011F, &fy, &nx, &ny)) {
        e->posture.pos.y = fy + 0.01F;
        x->speed[1] = 0.0F;
        x->situation = 0;
        x->touch |= 8;
        return;
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, p1.y })) x->removed = 1;
}

// The shot: made at the gunman's muzzle (his floats 5 ahead, 6 up), facing his way, his kind its own
static void gunman_shoot(World *w, Entity *g)
{
    Entity *o = owner_fighter(w, g);
    if (!o) return;
    Sm4shWeaponExt *gx = sm4sh_wext(g);
    sm4sh_weapon_generate(w, o, GUNMAN_BULLET_ARTICLE);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *v = &w->entities[i];
        if (!sm4sh_is_weapon(v) || sm4sh_wext(v)->removed || article_owner(w, v) != o) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, v);
        Sm4shWeaponExt *bx = sm4sh_wext(v);
        if (!d || d->art != S4ART_GUNBULLET || bx->iint[7] != -1) continue;
        bx->iint[7] = gx->iint[7];
        bx->lr = gx->lr;
        v->posture.facing = gx->lr;
        v->posture.pos = v->posture.pos_prev = v3(g->posture.pos.x + gx->ifloat[5] * (f32)gx->lr, g->posture.pos.y + gx->ifloat[6], g->posture.pos.z);
        bx->situation = 2;
        bx->atk_off = 1;   // (its box reaches nothing on the tick it is made: the hit on the next, sp_duckhunt_lw_hit_near 459, _hit_far 441)
        break;
    }
}

bool sm4sh_artd_box(World *w, Entity *e, u32 i, Hitbox *hb, Vec3 p)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d || d->art != S4ART_GUNBULLET) return false;
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    if ((s32)i != x->iint[7]) {   // (the game's code keeps its kind's box of the five)
        hb->state = SM_HB_OFF;
        return true;
    }
    hb->shape = SM_SHAPE_CAPSULE;   // (its centre the muzzle, where the hit's spark is drawn from, the sweep's other end the reach)
    hb->pos = p;
    hb->pos_prev = v3(p.x + GUN_REACH * (f32)x->lr, p.y, p.z);
    hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
    return true;
}

// --- the Mii Swordfighter's Shuriken of Light and Chakram, the Gunner's Laser Blaze (claims sm4sh.mii.shuriken, sm4sh.mii.chakram, sm4sh.mii.laser-blaze) ---
// The two thrown ones sit in his hand (status 1) from the GENERATE_ARTICLE of his special's script and are let go by its SHOOT_ARTICLE (status 2),
// placed ahead of and above him (sm4sh_match.c). Their flight is the game's code's from what their status 2 init gives the KineticModule on energy 0:
// 0x11 the speed (its instance float 1 along the angle in float 2), 0xF the change a tick, 0x14 the limit (-1: none). They are shown unmoved on
// the tick they are let go, then the speed changes and they move by it (mii_sw_n2 415: 1 at 12.5 ahead and 5 up of the Mii, 416: 1.1 moved 1.1;
// mii_sw_s3 417: 3 at 10.116 ahead and 5.76 up, 418: 2.965). The laser is a straight shot from its making at 7 a tick (mii_g_n2 411, 412).
enum { LS_COL_LIFE = 1, LS_COL_SPEED = 2 };      // (vl group 24)
enum { CK_COL_TLIFE = 1, CK_COL_LIFE = 2, CK_COL_TSPEED = 3, CK_COL_SPEED = 4 };   // (vl group 21: the slow throw's life and speed, the fast one's)
#define RAPID_SPEED 7.0F                          // (the game's code's: mii_g_n2 411 .., mii_g_an2 406 ..)
#define RAPID_LIFE 22                             // (its main runs twice on the tick it is made, one less each: 20 on that record, mii_g_n2 411)
#define AIRF_KIND 296                             // the forward air's blast (attackairf_bullet): the laser's rules, at its def's speed (3.8,
#define AIRF_LIFE 14                              // its group 16 column 2) and life 14 (12 on its first record, mii_g_fair 395)

static bool mii_shot(const Sm4shWeaponDef *d) { return d && (d->art == S4ART_LSHURIKEN || d->art == S4ART_CHAKRAM || d->art == S4ART_RAPIDSHOT); }

bool sm4sh_artd_mii(const Sm4shWeaponDef *d) { return mii_shot(d); }

static void mii_place(Entity *e, const Entity *o, const Sm4shWeaponDef *d, bool shot)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    bool air = o->situation != SM_GROUND;
    f32 dx = shot ? (air ? d->air_spawn_x : d->shoot_dx) : d->spawn_x, dy = shot ? (air ? d->air_spawn_y : d->shoot_dy) : d->spawn_y;
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + dx * (f32)x->lr, o->posture.pos.y + dy, 0.0F);
}

// The back and up throws' bullet (GENERATE_ARTICLE(2) at ThrowB's frame 19, ThrowHi's 17, after the throw's hit) flies along the throw from the
// arm cannon, not level from his hand: the up throw's from 0.33 ahead of and 18.84 over him straight up, the back throw's (he has turned) from
// 9.43 ahead of and 11.88 over him at 35 degrees, both at the shot's 7 (throw_miigunner_u 448 .. 449, _b 450 .. 451), playing FlyThrowHi /
// FlyThrowB (sm4sh_weapon.c). The places are the recordings' (one each; the cannon's joint is not fitted): claim sm4sh.miigunner.throw-shots
static bool mii_throw_shot(Entity *e, const Entity *o)
{
    const Sm4shExt *ox = sm4sh_cext(o);
    if (ox->status != S4ST_THROW || (ox->motion != S4M_THROW_B && ox->motion != S4M_THROW_HI)) return false;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const bool hi = ox->motion == S4M_THROW_HI;
    f32 sn = 1.0F, cs = 0.0F;
    if (!hi) sm4sh_sincos(35.0F * 0.0174532925F, &sn, &cs);
    x->speed[0] = RAPID_SPEED * cs * (f32)x->lr;
    x->speed[1] = RAPID_SPEED * sn;
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + (hi ? 0.33F : 9.43F) * (f32)x->lr, o->posture.pos.y + (hi ? 18.84F : 11.88F), 0.0F);
    return true;
}

static void mii_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
    x->brake[0] = x->brake[1] = -1.0F;
    x->situation = 2;
    if (owner) x->lr = (s8)owner->posture.facing, e->posture.facing = x->lr;
    if (d->art == S4ART_LSHURIKEN) {   // (held with its life already set: 30 in his hand, 29 at the release, mii_sw_n2 413 .. 415)
        x->iint[4] = (s32)sm4sh_art_param(w, e, LS_COL_LIFE);
        x->ifloat[1] = sm4sh_art_param(w, e, LS_COL_SPEED), x->ifloat[2] = 0.0F;
    } else if (d->art == S4ART_CHAKRAM) {   // (its life set at the release: 0 in his hand, 29 at the release, mii_sw_s3 415 .. 417)
        // The throw's kind is the game's code's, from the side special's input: the stick flicked (its x flick count 0 as the Chakram is made,
        // mii_sw_s3 400) throws the fast one, instance flag 6 (column 4's speed 3, column 2's life 30, the single 6.5 box); the stick held
        // forward before (no flick, mii_sw_s3_tilt 400) the slow one (column 3's 1.3, column 1's 52, the 1.1 / 4 pair). Where between the
        // two the line falls is not recorded: the flick's tick alone is taken (claim sm4sh.mii.chakram-throws)
        x->iint[4] = 0;
        const Sm4shExt *ox = owner ? sm4sh_cext(owner) : NULL;
        bool fast = !ox || ox->pad.flick[0] == 0;
        x->iflag = fast ? x->iflag | 1u << 6 : x->iflag & ~(1u << 6);
        x->ifloat[1] = sm4sh_art_param(w, e, fast ? CK_COL_SPEED : CK_COL_TSPEED), x->ifloat[2] = 0.0F;
    } else {   // (made at its place ahead of the Gunner's hand, shown there on that tick: mii_g_n2 411 at 11.395 ahead, 7.37 up)
        bool airf = d->kind == AIRF_KIND;   // (the Gunner's forward air blast: its own life and speed, the game's code's; sm4sh_match.c)
        x->iint[4] = airf ? AIRF_LIFE : RAPID_LIFE;
        x->speed[0] = (airf ? d->shot_speed : RAPID_SPEED) * (f32)x->lr;
        if (owner) mii_place(e, owner, d, false);   // (and again after his move, sm4sh_artd_mii_made: the air one 7.37 over where he ends that tick, mii_g_an2 406)
        if (!airf && owner) mii_throw_shot(e, owner);
    }
}

// The tick it is made, after its owner's move: the laser at its place by him, unmoved
void sm4sh_artd_mii_made(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Entity *o = owner_fighter(w, e);
    if (d->art == S4ART_RAPIDSHOT && o && !mii_throw_shot(e, o)) mii_place(e, o, d, false);
}

static void mii_move(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = owner_fighter(w, e);
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    x->situation = 2;
    if (d->art != S4ART_RAPIDSHOT && x->status == d->first_status) {   // in his hand
        if (o) sm4sh_art_hold_place(w, e, o);
        if (x->created) e->posture.pos_prev = e->posture.pos;
        return;
    }
    if (d->art != S4ART_RAPIDSHOT && x->status == d->shoot_status && x->shoot_pending == 2 && x->status_frame <= 0.0F) {   // let go this tick
        if (o) {
            x->lr = (s8)o->posture.facing, e->posture.facing = x->lr;
            mii_place(e, o, d, true);
        }
        return;
    }
    if (x->status != d->shoot_status && d->art != S4ART_RAPIDSHOT) return;   // (the chakram stuck in a wall: its status 4 stands)
    for (s32 k = 0; k < 2; k++) {
        f32 v = x->speed[k] + x->accel[k];
        f32 lim = x->brake[k];
        if (lim >= 0.0F && v > lim) v = lim;
        if (lim >= 0.0F && v < -lim) v = -lim;
        x->speed[k] = v;
    }
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}

// The stage touch its MSC asks after (GroundModule 0x2722, in the shared reader's bits: 8 a floor, 1 a ceiling), and the blast line
static void mii_contact(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (d->art != S4ART_RAPIDSHOT && x->status == d->first_status) return;
    u8 t = sm4sh_weapon_stage_touch(w, e);
    x->touch = (u8)((t & 1 ? 8u : 0u) | (t & 6) | (t & 8 ? 1u : 0u));
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

// A hit: the shuriken and the laser are gone in the hit's own record (mii_sw_n2 431, mii_g_n2 416); the chakram flies on, no stop (mii_sw_s3 429)
static bool mii_resolve(Entity *e, const Sm4shWeaponDef *d)
{
    if (d->art == S4ART_CHAKRAM) return true;
    sm4sh_wext(e)->removed = 1;
    return true;
}


// --- Pac-Man's Power Pellet (claim sm4sh.pacman.pellet-steer) -----------------------------------------------------------------------------------
// esa.mscsb: status 0 made (SpecialSStart's GENERATE_ARTICLE(0) at frame 4, 8 ahead of and 6 above him: sp_pacman_s_hold 384 (-52, 6.01)), 1 the
// steered flight, 2 stopped. His hold (0x15B) asks 0x3EC as it starts: the pellet's status 1 (387). Its main keeps its speed's length (1 from rest)
// and turns its heading (instance float 3, degrees) toward his stick by up to its column 4 (8) a tick, less below 45 degrees off; every column 3 x 10
// (5) along from its last point it raises its status flag 0 and its next 0x3ED leaves a point of his path: his status floats 0x100000D + i / 0x1000017 + i
// the point's place from him, his int 0x10000095 + i its dot effect's handle (392, 397 .. : 13, 18, 23 ahead, 6 up). Its 0x3EB writes its place in
// his status floats 0x100000A / B every tick (his move's last target). Once his move (0x15D) is on, its instance flag 4 is up and the next point
// stops it there (status 2, 422 at -17). His move eats it on reaching it (0x3EE, ArticleModule 0x2712 (0): 438). Its touches of the stage: esa_contact.
enum { ESA_ST_FLY = 1, ESA_IF_STOP = 4, ESA_DX = 8, ESA_DY = 6, ESA_POINTS = 10 };
enum { PAC_ST_SPECIAL_S = 0x153, PAC_ST_S_HOLD = 0x15B, PAC_ST_S_MOVE = 0x15D, PAC_ST_S_END = 0x160 };
#define ESA_NORM_Y 11   // (its ifloat slot keeping the y of the last sys 0xA 0xA normalize, which sys 0xA 8 reads)
#define ESA_MADE_X 8   // (his place when it was made: x, y; the MSC's own instance floats are 1 .. 3)
#define ESA_MADE_Y 9

static void esa_generate(World *w, Entity *e, Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = (s8)o->posture.facing;
    e->posture.facing = x->lr;
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + (f32)ESA_DX * (f32)x->lr, o->posture.pos.y + (f32)ESA_DY, o->posture.pos.z);
    x->ifloat[ESA_MADE_X] = o->posture.pos.x;   // (his place when it was made, before his step of that tick: esa_move)
    x->ifloat[ESA_MADE_Y] = o->posture.pos.y;
    x->situation = 2;
    x->ifloat[3] = x->lr < 0 ? 180.0F : 0.0F;   // (its heading: ahead of him; every recording faces right, so the left one is Tier 4)
}

static void esa_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = owner_fighter(w, e);
    s32 st = o ? sm4sh_cext(o)->status : -1;
    // (it lives through his SpecialS: the start, the hold, the move; a hit or any other status takes it away)
    if (!o || !(st == PAC_ST_SPECIAL_S || (st >= PAC_ST_S_HOLD && st <= PAC_ST_S_END))) {
        x_remove(w, e);
        return;
    }
    if (st >= PAC_ST_S_MOVE) x->iflag |= 1u << ESA_IF_STOP;
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    x->situation = 2;
    if (x->status != ESA_ST_FLY) return;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    x->speed[0] += x->accel[0];
    x->speed[1] += x->accel[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}

// Made and steered in his frame, it moves with him while he drifts in the air (his step of the tick, after its main: esa_after_main), but not on
// a tick his status changed (his hold's start: its flight's first tick, his loop's) nor once his move is on, nor stopped (sp_pacman_s_air 396 ..
// 413: 399 and 410 it holds where it was). Returns whether it does on this tick, with the step.
static bool esa_follow(World *w, const Entity *e, f32 *dx, f32 *dy)
{
    const Sm4shWeaponExt *x = sm4sh_wext(e);
    const Entity *o = owner_fighter(w, e);
    *dx = *dy = 0.0F;
    if (!o || x->created || x->removed || x->status > ESA_ST_FLY) return false;
    const Sm4shExt *ox = sm4sh_cext(o);
    if (ox->status >= PAC_ST_S_MOVE || ox->status_frame == 0) return false;
    *dx = o->posture.pos.x - o->posture.pos_prev.x;
    *dy = o->posture.pos.y - o->posture.pos_prev.y;
    return true;
}

// 0x3ED: a point of his path where it is now (its next free slot of ten; the place it has once it took his step of the tick: his frame's 6.216 over
// him through his air hold, sp_pacman_s_air 414)
static void esa_point(World *w, Entity *e)
{
    Entity *o = owner_fighter(w, e);
    if (!o) return;
    for (u32 i = 0; i < ESA_POINTS; i++) {
        if (sm4sh_work_int(w, o, 0x10000095u + i) != -1) continue;
        // (from his move on, whose start turned the points made so far into stage places, a new point is a stage place: sp_pacman_s_tap 402's,
        // -37 at 403, his move begun that tick)
        bool abs = sm4sh_cext(o)->status == PAC_ST_S_MOVE;
        f32 fx, fy;
        esa_follow(w, e, &fx, &fy);
        sm4sh_work_float_set(w, o, 0x0100000Du + i, e->posture.pos.x + fx - (abs ? 0.0F : o->posture.pos.x));
        sm4sh_work_float_set(w, o, 0x01000017u + i, e->posture.pos.y + fy - (abs ? 0.0F : o->posture.pos.y));
        // the dot: the game's code asks its effect here and keeps the handle in his int 0x10000095 + i; his move's MSC places it every tick
        // (sys 0x1C 0x17 with the point's place: script_2319, script_2341) and ends it as he eats it (sys 0x1C 6: script near 0x5839F). The
        // effect is his bank's entry 7 (PtcPacmanPowerEsa: one endless billboard "esa1", the Pac-Dot; Tier 3 from its name, claim
        // sm4sh.pacman.pellet-dots). Asked at the point's world place for him, the handle made from the pellet's slot so that it is
        // none of his own requests' of that tick. Playtest 2026-12-23 (no dot trail).
        const Vec3 at = v3(e->posture.pos.x + fx, e->posture.pos.y + fy, o->posture.pos.z);
        const u32 h = sm4sh_code_fx_handle(w->tick, (s32)(e - w->entities));
        u32 ev[12];
        memset(ev, 0, sizeof ev);
        const f32 one = 1.0F;
        ev[0] = S4CODE_PLACE, ev[1] = 0x03310007u, ev[2] = (u32)S4CODE_JOINT_WORLD;
        memcpy(&ev[3], &at.x, 4), memcpy(&ev[4], &at.y, 4), memcpy(&ev[5], &at.z, 4), memcpy(&ev[9], &one, 4);
        ev[11] = h;
        sim_emit(w, o, S4_EV_CODE_FX, ev, 12);
        sm4sh_work_int_set(w, o, 0x10000095u + i, (s32)h);
        return;
    }
}

static bool esa_sys(World *w, Entity *e, u32 id, u32 sel, const u32 *a, u32 n, u32 *ret)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    u32 arg = n >= 2 ? a[1] : 0;
    switch (SYS(id, sel)) {
    // KineticModule on its energy 0 (world axes): 0x11 its speed, 0xF its acceleration (column 1: 0); the rest set nothing it reads
    case SYS(0x10, 0x11):
        if (arg == 0 && n >= 4) x->speed[0] = asf_(a[2]), x->speed[1] = asf_(a[3]);
        *ret = 1;
        return true;
    case SYS(0x10, 0xF):
        if (arg == 0 && n >= 4) x->accel[0] = asf_(a[2]), x->accel[1] = asf_(a[3]);
        *ret = 1;
        return true;
    case SYS(0x10, 0xB): case SYS(0x10, 0xC): case SYS(0x10, 0x10): case SYS(0x10, 0x14): case SYS(0x10, 0x15): *ret = 1; return true;
    case SYS(0x11, 0): *ret = asu_(x->speed[0]); return true;   // (sys 0x11 (0 / 1, energy 1): its speed's x / y; 1 the shared table's)
    case SYS(0x11, 0xA): *ret = asu_(x->speed[0]); return true;   // (0xA / 0xB: the same for its model's turn, presentation)
    case SYS(0x11, 0xB): *ret = asu_(x->speed[1]); return true;
    // the owner's stick (ControlModule 0 / 1: x / y, world axes)
    case SYS(0x0F, 0): case SYS(0x0F, 1): {
        const Entity *o = owner_fighter(w, e);
        *ret = asu_(o ? sm4sh_cext(o)->pad.stick[sel] : 0.0F);
        return true;
    }
    // math: 0 sqrt, 3 a vector's length, 0xA normalize (x; 8 the y of the last one)
    case SYS(0x0A, 0): *ret = asu_(n >= 2 && asf_(a[1]) > 0.0F ? sm_sqrtf(asf_(a[1])) : 0.0F); return true;
    case SYS(0x0A, 3): {
        f32 dx = n >= 2 ? asf_(a[1]) : 0.0F, dy = n >= 3 ? asf_(a[2]) : 0.0F;
        *ret = asu_(sm_sqrtf(dx * dx + dy * dy));
        return true;
    }
    case SYS(0x0A, 0xA): {
        f32 vx = n >= 2 ? asf_(a[1]) : 0.0F, vy = n >= 3 ? asf_(a[2]) : 0.0F, l = sm_sqrtf(vx * vx + vy * vy);
        if (l > 0.0F) vx /= l, vy /= l;
        x->ifloat[ESA_NORM_Y] = vy;
        *ret = asu_(vx);
        return true;
    }
    case SYS(0x0A, 8): *ret = asu_(x->ifloat[ESA_NORM_Y]); return true;
    case SYS(0x15, 7): *ret = asu_(1.0F); return true;   // (its scale)
    case SYS(0x14, 4): return true;                      // (its model's turn along its flight: presentation)
    case SYS(0x21, 0x3EB): {   // its place to its owner's status floats 0x100000A / B
        Entity *o = owner_fighter(w, e);
        if (o) {
            sm4sh_work_float_set(w, o, 0x0100000Au, e->posture.pos.x);
            sm4sh_work_float_set(w, o, 0x0100000Bu, e->posture.pos.y);
        }
        return true;
    }
    case SYS(0x21, 0x3EC): return true;
    case SYS(0x21, 0x3ED): esa_point(w, e); return true;
    case SYS(0x1A, 0x2722): *ret = (x->touch & (n >= 2 ? a[1] : 0xFFu)) != 0; return true;   // (its touch of the last tick: esa_contact)
    default: return false;
    }
}

// Its stage touch (GroundModule on its shape, vl group 50: 5.9 up, down and to either side; claim sm4sh.pacman.pellet-touch): its step stops
// against a floor 5.91 over it (its ground point 0.01 over the line, as a fighter stands), a ceiling or a wall, the step's other part kept, its
// speed left as it was. On a floor it is on the ground (situation 0). Its main reads the touch the next tick (GroundModule 0x2722 in the
// touch's own bits: 1 up, 2 left, 4 right, 8 down): a touch it runs into nearly straight (0.9 of its speed into it) turns it along that floor
// (its facing's way) or up that wall (sp_pacman_s_down 400 / 401: from (0.396, -0.918) on FD's floor to (1, 0), then its turn toward the stick).
// Flying through, it led Pac-Man's chase into the stage and under it: the 2026-12-30 playtest's "the side special won't curve going into the
// stage" (sp_pacman_s_floor: the game's 5.91 from 391, his chase along the floor; ours had gone to -13.7 with him under the stage).
#define ESA_HALF 5.9F
enum { ESA_T_UP = 1, ESA_T_LEFT = 2, ESA_T_RIGHT = 4, ESA_T_DOWN = 8 };
static void esa_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->touch = 0;
    if (x->created || x->removed) return;
    const Vec3 p0 = e->posture.pos_prev;
    Vec3 p1 = e->posture.pos;
    f32 hx, hy, nx, ny;
    bool floor = false;
    // (resting on a floor, a level step stays on it: the touch's test reaches the line's 0.01 under the ground point)
    if (p1.y <= p0.y && sm4sh_weapon_line_cross(w, (Vec2){ p0.x, p0.y - ESA_HALF + 0.011F }, (Vec2){ p1.x, p1.y - ESA_HALF - 0.011F }, SM_LINE_FLOOR, &hx, &hy, &nx, &ny)) {
        const f32 fy = hy + (p1.x - hx) * (ny != 0.0F ? -nx / ny : 0.0F);
        if (p1.y < fy + ESA_HALF + 0.01F) p1.y = fy + ESA_HALF + 0.01F;
        x->touch |= ESA_T_DOWN;
        floor = true;
    } else if (p1.y > p0.y && sm4sh_weapon_line_cross(w, (Vec2){ p0.x, p0.y + ESA_HALF }, (Vec2){ p1.x, p1.y + ESA_HALF }, SM_LINE_CEIL, &hx, &hy, &nx, &ny)) {
        p1.y = hy - ESA_HALF - 0.01F;
        x->touch |= ESA_T_UP;
    }
    // A wall: its side point (5.9 out at its middle's height) along its step; on a slanted wall it stays on the wall at the step's height, the
    // step's down or up part kept (sliding down the slanted wall under FD's ledge, sp_pacman_s_wall_low 414 .. 422: 0.63 out for each 1 down)
    for (int sd = -1; sd <= 1; sd += 2) {   // (a wall on its right, moving right; on its left, moving left)
        if (!(sd > 0 ? p1.x > p0.x : p1.x < p0.x)) continue;
        const f32 o = ESA_HALF * (f32)sd;
        const Vec2 a = { p0.x + o, p0.y }, b = { p1.x + o, p1.y };
        if (sm4sh_weapon_line_cross(w, a, b, SM_LINE_LWALL, &hx, &hy, &nx, &ny) || sm4sh_weapon_line_cross(w, a, b, SM_LINE_RWALL, &hx, &hy, &nx, &ny)) {
            const f32 xw = nx != 0.0F ? hx - ny * (p1.y - hy) / nx : hx;
            p1.x = xw - o - 0.01F * (f32)sd;
            x->touch |= sd > 0 ? ESA_T_RIGHT : ESA_T_LEFT;
        }
    }
    // A wall's top corner met by its diamond's lower edge (a side point to its bottom point) over its step, the edge's place then and now: it is
    // put back across, 0.02 off the corner along the edge's line, its height kept, without a touch (FD's ledge corner falling past it,
    // sp_pacman_s_wall 401 .. 403: -91.854, -92.789, -93.760 with the corner 0.966 under, 0.031 under, 0.94 over its middle; free at 404)
    Stage st = world_stage_view(w);
    for (s32 l = 0; l < st.nlines; l++) {
        if ((!stage_line_own(&st, l) && !stage_line_on(&st, l)) || (st.lines[l].kind != SM_LINE_LWALL && st.lines[l].kind != SM_LINE_RWALL)) continue;
        for (s32 sg = 0; sg <= stage_line_nsegs(&st, l); sg++) {
            const s32 nb = sg == 0 ? st.lines[l].prev : sg == stage_line_nsegs(&st, l) ? st.lines[l].next : -1;
            if (nb < 0 || st.lines[nb].kind != SM_LINE_FLOOR) continue;   // (only where the wall meets a floor, not between two walls)
            const Vec2 c = stage_line_vert(&st, l, sg);
            if (!(c.y >= p1.y - ESA_HALF && c.y <= (p0.y > p1.y ? p0.y : p1.y))) continue;
            const f32 sd = c.x >= p1.x ? 1.0F : -1.0F, reach = ESA_HALF - (p1.y - c.y);
            if (sd * (c.x - (p1.x + sd * reach)) < 0.0F && sd * (c.x - (p0.x + sd * ESA_HALF)) < ESA_HALF) p1.x = c.x - sd * (reach + 0.02F);
        }
    }
    e->posture.pos = p1;
    x->situation = floor ? 0 : 2;
}

// After its main: his step of the tick (esa_follow)
static void esa_after_main(World *w, Entity *e)
{
    f32 dx, dy;
    if (!esa_follow(w, e, &dx, &dy)) return;
    e->posture.pos.x += dx;
    e->posture.pos.y += dy;
}

// Its made tick, after his move (sm4sh_weapon.c): made before his step of the tick, it takes the step twice, his own and its following of him
// (6.41 over his place in a rise of 0.41 a tick: sp_pacman_s_air 396)
void sm4sh_artd_esa_made(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Entity *o = owner_fighter(w, e);
    if (!o) return;
    e->posture.pos.x += 2.0F * (o->posture.pos.x - x->ifloat[ESA_MADE_X]);
    e->posture.pos.y += 2.0F * (o->posture.pos.y - x->ifloat[ESA_MADE_Y]);
    e->posture.pos_prev = e->posture.pos;
}

bool sm4sh_artd_esa_owner(World *w, Entity *owner, u32 sel, u32 *ret)
{
    *ret = 0;
    Entity *e = art_find(w, owner, S4ART_ESA);
    if (sel == 0x3EC) {   // his hold's start: the pellet's flight
        if (e && sm4sh_wext(e)->status == 0) sm4sh_art_status(w, owner, sm4sh_weapon_def(w, e)->article, ESA_ST_FLY);
        return true;
    }
    if (sel == 0x3EE) {   // his move reached it: eaten
        if (e) x_remove(w, e);
        return true;
    }
    return false;
}

// --- Pac-Man's trampoline (claims sm4sh.pacman.trampoline-*) ---------------------------------------------------------------------------------
// trampoline.mscsb: status 0 made (its life, int 0x10000004, from its parameter int 0: 300), 1 its bounce motion (4: 47 frames), then 2 waiting with the
// motion held, its life counting; 3 the break (motion 8), 4 gone; at its life's end with no bounce running it goes. SpecialHiStart's
// GENERATE_ARTICLE(1) makes it 3 above Pac-Man (sp_pacman_hi 380: (-60, 3.01) by his (-60, 0.01); in the air too, _air 392: 13.0289 by his 10.0289).
// His fall onto it (his feet crossing its place downward) puts him in the common status 0xC9, whose init asks his code (sys 0x21 0x2C): the first
// two touches bounce (its status 1 again, his flag 0x20000082 up, his int 0x10000088 the bounces, his float 0x31 1.5 ^ bounces: SpecialAirHiLoop's
// height 39 x 1.1 x 1.5 = 64.35, then x 2.25 = 96.525; sp_pacman_hi_bounce 438, 517) and he is in SpecialHiStart (0x154) on the same tick; the third
// breaks it (its status 3) and holds him on it four ticks (0xC9, motion 0x27D), then FallSpecial from its place at rest (623 .. 627).
// While he rides it (SpecialHiStart, 3 frames) and while the third holds him, his place is the board's: these many under it a frame, the
// trampoline's own animation (bounce: 435 .. 437 and _air 392 .. 394; the break: 623 .. 626); the same numbers as Ultimate's (ult_article_tier2.inc).
enum { TRAMP_ST_BOUNCE = 1, TRAMP_ST_BREAK = 3, TRAMP_BOUNCES = 2, TRAMP_HOLD_FRAMES = 4 };
enum { PAC_ST_HI_START = 0x154, PAC_ST_HI_RISE = 0x161, PAC_ST_TRAMP = 0xC9, PAC_M_TRAMP_BREAK = 0x27D };
#define TRAMP_DY 3.0F
#define TRAMP_IN_BOUNCES 12   // (its iint slot counting his bounces; the MSC's own are 4 and 11)
#define TRAMP_IN_END 13       // (his motion end frame and jumps before the break's hold, given back at its end)
#define TRAMP_IN_JUMPS 14
static const f32 kTrampRide[3] = { 3.37006271F, 3.48018020F, 3.50689510F };
static const f32 kTrampBreak[TRAMP_HOLD_FRAMES] = { 0.0000429F, 1.18421125F, 2.41614967F, 3.14469136F };
// His feet's reach across it: within this of its middle (Tier 4: every recording falls straight onto it; Ultimate's board is 8 either side)
#define TRAMP_REACH 8.0F
// The height factor a bounce multiplies (its parameter float 3: 1.5, the variant's row; 1.4 in row 3)
#define TRAMP_COL_MUL 3
// Another fighter's fall onto it (claim sm4sh.pacman.trampoline-other: sp_pacman_hi_other, Fox short-hopping onto it between Pac-Man's
// touches): the same touch takes one of its two bounces (Pac-Man's next was its third, the break, 514), puts him in common status 0xC9
// (StepJump's motion, situation 4, his jumps reading 0) for six frames at the board's place, these many under it, its x his (493 .. 498);
// then 0xCA: JumpFront with the jump's energies, the full jump's height (3.68031 up for Fox), from where the board left him (499), to its
// motion's end, then Fall (539): an ordinary fall, not a special one, and he lands as from any fall (545 Landing).
enum { TRAMP_ST_OTHER = 0xC9, TRAMP_ST_OTHER_JUMP = 0xCA, TRAMP_M_STEP_JUMP = 60, TRAMP_OTHER_FRAMES = 6 };
#define TRAMP_OTHER_HEIGHT 0.966509F
#define TRAMP_IN_OTHER_JUMPS 15   // (the other fighter's jumps before the touch, given back with 0xCA: 1 again after his short hop, 499)
static const f32 kTrampOther[TRAMP_OTHER_FRAMES] = { 3.37006271F, 3.48018020F, 3.50689510F, 3.48158550F, -1.07500958F, -6.67241883F };
// (and across: the board's joint wavers a little about its x; the last, 0.00027 short of it, is where the jump leaves him, so the pair
// over the same x parts by that once he falls: Fox left, Pac-Man right, 540)
static const f32 kTrampOtherX[TRAMP_OTHER_FRAMES] = { -0.0000229F, 0.0001450F, 0.0001373F, 0.0000572F, 0.0000343F, -0.0002747F };

// A trampoline that can take a fall now (bouncing or waiting), whoever made it.
static Entity *tramp_any(World *w)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *v = &w->entities[i];
        if (!sm4sh_is_weapon(v) || sm4sh_wext(v)->removed) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, v);
        if (d && d->art == S4ART_TRAMP) return v;
    }
    return NULL;
}

static bool tramp_touch_other(World *w, Entity *e)
{
    Sm4shExt *ox = sm4sh_ext(e);
    if (ox->status == TRAMP_ST_OTHER || ox->captured || ox->sit_none || ox->stopped) return false;
    Entity *t = tramp_any(w);
    if (!t) return false;
    Sm4shWeaponExt *x = sm4sh_wext(t);
    if (x->status != TRAMP_ST_BOUNCE && x->status != TRAMP_ST_BOUNCE + 1) return false;
    const f32 ty = t->posture.pos.y;
    if (!(e->posture.pos_prev.y >= ty && e->posture.pos.y < ty) || sm_absf(e->posture.pos.x - t->posture.pos.x) > TRAMP_REACH) return false;
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, t);
    Entity *pac = (Entity *)article_owner(w, t);
    if (!d || !pac) return false;
    if (x->iint[TRAMP_IN_BOUNCES] >= TRAMP_BOUNCES) {
        // (a third touch by another fighter breaks it, as Pac-Man's does; what it does to him is unrecorded (Tier 4): he falls on through)
        sm4sh_art_status_only(w, pac, d->article, TRAMP_ST_BREAK);
        return false;
    }
    x->iint[TRAMP_IN_BOUNCES]++;
    sm4sh_art_status_only(w, pac, d->article, TRAMP_ST_BOUNCE);
    x->iint[TRAMP_IN_OTHER_JUMPS] = ox->jump_count;
    sm4sh_change_status(w, e, TRAMP_ST_OTHER);
    sm4sh_change_kinetic(w, e, S4KT_RESET);
    for (int i = 0; i < S4_KE_COUNT; i++) ox->en[i].speed[0] = ox->en[i].speed[1] = 0.0F;
    sm4sh_change_motion(w, e, TRAMP_M_STEP_JUMP, 0.0F, 1.0F);
    ox->jump_count = 0;
    e->posture.pos.x = t->posture.pos.x + kTrampOtherX[0] * (f32)t->posture.facing, e->posture.pos.y = ty - kTrampOther[0];
    return true;
}

// The other fighter on it (0xC9, the board's place) and the jump off it (0xCA, to its motion's end)
static void tramp_ride_other(World *w, Entity *e)
{
    Sm4shExt *ox = sm4sh_ext(e);
    if (ox->status == TRAMP_ST_OTHER_JUMP) {
        if (e->situation == SM_GROUND) sm4sh_change_status(w, e, S4ST_LANDING);   // (unrecorded: the jump off it lands as a jump would)
        else if (ox->motion_ended) sm4sh_change_status(w, e, S4ST_FALL);
        return;
    }
    if (ox->status != TRAMP_ST_OTHER) return;
    Entity *t = tramp_any(w);
    const s32 f = (s32)ox->status_age;
    if (f > 0) ox->air_frames = 0;
    if (t && f < TRAMP_OTHER_FRAMES) {
        e->posture.pos.x = t->posture.pos.x + kTrampOtherX[f] * (f32)t->posture.facing, e->posture.pos.y = t->posture.pos.y - kTrampOther[f];
        return;
    }
    if (f < TRAMP_OTHER_FRAMES && !t) {   // (the board gone under him: he falls)
        sm4sh_change_status(w, e, S4ST_FALL);
        return;
    }
    const u8 jumps = t ? (u8)sm4sh_wext(t)->iint[TRAMP_IN_OTHER_JUMPS] : ox->jump_count;
    sm4sh_change_status(w, e, TRAMP_ST_OTHER_JUMP);
    sm4sh_sflag_set(ox, S4_SF_JUMP_MINI, false);
    sm4sh_change_kinetic(w, e, S4KT_JUMP);
    ox->kinetic_type = S4KT_JUMP;   // (the probe reads 1 through it, not the Jump status's UNIQ)
    // (its speed up is the full jump's for 0.9665 of its height: Fox's 3.68031 where his jump's 35 gives 3.74192, 499; one fighter's fit, Tier 3)
    {
        const f32 g = sm4sh_fp_plain(w, e, SM4SH_FP_GRAVITY);
        ox->en[S4_KE_GRAVITY].speed[1] = sm4sh_jump_speed_y(sm4sh_fp(w, e, SM4SH_FP_JUMP_HEIGHT) * TRAMP_OTHER_HEIGHT, g);
    }
    sm4sh_change_motion(w, e, S4M_JUMP_F, 0.0F, 1.0F);
    ox->jump_count = jumps;
    ox->air_frames = 0;
}

static void tramp_generate(World *w, Entity *e, Entity *o)
{
    (void)w;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = (s8)o->posture.facing;
    e->posture.facing = x->lr;
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x, o->posture.pos.y + TRAMP_DY, o->posture.pos.z);
    x->situation = 2;
    x->iint[TRAMP_IN_BOUNCES] = 0;
}

static f32 tramp_pow(f32 b, s32 n)
{
    f32 r = 1.0F;
    for (s32 i = 0; i < n; i++) r *= b;
    return r;
}

// His fall reached its place this tick (after his step and the ground's correction): the bounce or the break. Returns whether it took him.
bool sm4sh_artd_tramp_touch(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH || e->situation == SM_GROUND) return false;
    if (strcmp(sm4sh_char(w, e)->base.name, "pacman")) return tramp_touch_other(w, e);
    Sm4shExt *ox = sm4sh_ext(e);
    if (ox->status == PAC_ST_HI_START || ox->status == PAC_ST_TRAMP) return false;
    Entity *t = art_find(w, e, S4ART_TRAMP);
    if (!t) return false;
    Sm4shWeaponExt *x = sm4sh_wext(t);
    if (x->status != TRAMP_ST_BOUNCE && x->status != TRAMP_ST_BOUNCE + 1) return false;
    f32 ty = t->posture.pos.y;
    if (!(e->posture.pos_prev.y >= ty && e->posture.pos.y < ty) || sm_absf(e->posture.pos.x - t->posture.pos.x) > TRAMP_REACH) return false;
    sm4sh_change_status(w, e, PAC_ST_TRAMP);
    sm4sh_change_kinetic(w, e, S4KT_RESET);
    for (int i = 0; i < S4_KE_COUNT; i++) ox->en[i].speed[0] = ox->en[i].speed[1] = 0.0F;
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, t);
    if (x->iint[TRAMP_IN_BOUNCES] < TRAMP_BOUNCES) {
        s32 n = ++x->iint[TRAMP_IN_BOUNCES];
        sm4sh_work_flag_set(w, e, 0x20000082u, true);
        sm4sh_work_int_set(w, e, 0x10000088u, n);
        // (its status's main runs in its own turn of this tick, after his: its life counts once, 435 241)
        sm4sh_art_status_only(w, e, d->article, TRAMP_ST_BOUNCE);
        sm4sh_change_status(w, e, PAC_ST_HI_START);
        sm4sh_work_float_set(w, e, 0x31u, tramp_pow(sm4sh_art_param(w, t, TRAMP_COL_MUL), n));   // (an instance float of his MSC status)
        e->posture.pos.y = ty - kTrampRide[0];
        return true;
    }
    // the third: it breaks, he is held on it (his flags of the move are down: the status's main, script_2279)
    sm4sh_art_status_only(w, e, d->article, TRAMP_ST_BREAK);
    sm4sh_change_motion(w, e, PAC_M_TRAMP_BREAK, 0.0F, 1.0F);
    // (its motion has no animation of his: the probe reads its end frame 3; the status's init_settings take him out of the air, situation 4: his
    // jumps read 0 and his air frames stop counting until the fall gives both back, 623 .. 627)
    x->iint[TRAMP_IN_END] = (s32)ox->end_override;
    x->iint[TRAMP_IN_JUMPS] = ox->jump_count;
    ox->end_override = 3.0F;
    ox->jump_count = 0;
    sm4sh_work_int_set(w, e, 0x10000085u, 0);
    sm4sh_work_flag_set(w, e, 0x2000007Fu, false);
    sm4sh_work_flag_set(w, e, 0x20000081u, false);
    sm4sh_work_flag_set(w, e, 0x20000082u, false);
    e->posture.pos.y = ty - kTrampBreak[0];
    return true;
}

// His statuses on it, each tick after his step: SpecialHiStart rides it (its first three frames; out of the floor the first is his own place),
// 0xC9 the break's hold (then FallSpecial on its place, at rest)
void sm4sh_artd_tramp_ride(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return;
    if (strcmp(sm4sh_char(w, e)->base.name, "pacman") || sm4sh_ext(e)->status == TRAMP_ST_OTHER_JUMP) {   // (0xCA is Sonic's spring's jump too, Pac-Man's included)
        tramp_ride_other(w, e);
        return;
    }
    Sm4shExt *ox = sm4sh_ext(e);
    bool rise = ox->status == PAC_ST_HI_RISE && ox->prev_status == PAC_ST_HI_START && ox->status_age == 0;
    if (ox->status != PAC_ST_HI_START && ox->status != PAC_ST_TRAMP && !rise) return;
    Entity *t = art_find(w, e, S4ART_TRAMP);
    if (!t) return;
    f32 ty = t->posture.pos.y;
    s32 f = (s32)ox->status_age;
    if (rise) {   // (the rise starts where the ride left him, but not under the floor: out of the floor's ride he is back on it, 383 0.01; in the air
                  // the board's last place, _air 395 9.522)
        f32 dd, fy;   // (dd: the floor's y less the point's; a fighter stands 0.01 over its line)
        if (world_stage(w) && env_floor_below(w, (Vec2){ e->posture.pos.x, ty }, &dd) >= 0 && e->posture.pos.y < (fy = ty + dd + 0.01F)) e->posture.pos.y = fy;
        return;
    }
    if (ox->status == PAC_ST_HI_START) {
        if (f >= 3 || (f == 0 && e->situation == SM_GROUND)) return;
        e->posture.pos.y = ty - kTrampRide[f];
        return;
    }
    Sm4shWeaponExt *x = sm4sh_wext(t);
    if (f < TRAMP_HOLD_FRAMES) {
        e->posture.pos.y = ty - kTrampBreak[f];
        if (f > 0) ox->air_frames = 0;
        return;
    }
    sm4sh_change_status(w, e, S4ST_FALL_SPECIAL);
    e->posture.pos.y = ty;
    ox->air_frames = 0;
    ox->end_override = (f32)x->iint[TRAMP_IN_END];
    ox->jump_count = (u8)x->iint[TRAMP_IN_JUMPS];
}

// --- Villager's Balloon Trip balloons and helmet (claim sm4sh.murabito.balloon-ride) -------------------------------------------------------
// His up special's MSC makes article 6 twice (the balloons, kind 138, balloon.mscsb) and article 12 once (the helmet, kind 145, a model with no
// scripts) on its first tick (sp_murabito_hi_ground 387 `20: 2710 6`, `2710 6`, `2710 c`). The game's code holds them on his joints: the balloons'
// place is his ThrowN's and the helmet's his HeadN's, to 0.0002 over the whole flight (387 .. 468, the sim's pose against the recordings). His
// landing's MSC lets the balloons go (469 `20: 2714 6 3`): their status 3 (balloon.mscsb script_60) reads its speed from his vl group 20 (row 0:
// 0 life 120, 1 / 2 the across speed's base 0.2 and random spread 0.7, the first one's negated by its instance int 7, 3 its brake 0.005 a tick to
// rest, 4 / 5 the rise's base -0.4 and spread 1, 6 its gain 0.03 a tick, 7 its most 4): (-0.592, 0.533) and (0.400, -0.306) at 469 for the
// draws 0.560 / 0.933 and 0.286 / 0.094, and they float off for their life (gone 588). The helmet stays on his head until the landing ends
// (gone at 489, his Wait). The balloons' MSC is not run here: what it does on a hit (the pop of sp_murabito_hi_pop, divergence
// sm4sh.murabito.hi-balloons) is not ported, so they take no hits; their frame counts to their motion's 6 and holds (the inflation's animation).
enum { BAL_LIFE = 0, BAL_VX = 1, BAL_VX_RAND = 2, BAL_BRAKE = 3, BAL_VY = 4, BAL_VY_RAND = 5, BAL_RISE = 6, BAL_VY_MAX = 7 };
#define BAL_FRAME_LAST 6.0F   // (the frame the balloons hold: their motion's last, 6, from 393 on)
#define BAL_FIRST_INT 7        // (instance int 7: the first one made, whose let-go goes the other way across)
#define BAL_LET_GO 3           // (their status once let go)
#define BAL_GONE 2             // (their status once a new Balloon Trip takes their place: ArticleModule 0x2719 6)
#define BAL_GONE_FRAMES 5.0F   // (status 2's frames before they are gone: sp_murabito_hi_multi 567 .. 571, gone 572)

bool sm4sh_ride_is(const Sm4shWeaponDef *d) { return d && (d->art == S4ART_BALLOON || d->art == S4ART_HELMET || d->art == S4ART_GWRESCUE || d->art == S4ART_GWCHUTE); }

// Mr. Game & Watch's Fire (claim sm4sh.gamewatch.parachute-article): the start (0x154) makes the Rescue (article 1) and the Parachute (2); the
// Rescue goes with the start's end (sp_gamewatch_r2 500), the Parachute lives through the fall (0x157) and the close (0x158) and goes after it (620)
#define GW_ST_START 0x154
#define GW_ST_FALL 0x157
#define GW_ST_CLOSE 0x158
static bool gw_keeps(const Sm4shWeaponDef *d, s32 status)
{
    if (d->art == S4ART_GWRESCUE) return status == GW_ST_START;
    return status == GW_ST_START || status == GW_ST_FALL || status == GW_ST_CLOSE;
}
static bool gw_art(const Sm4shWeaponDef *d) { return d && (d->art == S4ART_GWRESCUE || d->art == S4ART_GWCHUTE); }

// The up special's statuses (by the fighter's first own status): 0x154 the start, 0x15F the flight, 0x160 the flap, 0x161, 0x162 the landing
static bool ride_status_in(const World *w, const Entity *o, s32 status)
{
    if (!o || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_SM4SH) return false;
    const s32 r = status - sm4sh_char(w, o)->msc_first;
    return r == 2 || (r >= 0xD && r <= 0x10);
}

static bool ride_owner_in(const World *w, const Entity *o) { return o && ride_status_in(w, o, sm4sh_cext(o)->status); }

// On the owner's joint as he is now; its place from him kept (Sm4shWeaponExt.stuck_off) for the let-go
#define GW_CHUTE_BACK -0.92F   // (measured: the four poses of sp_gamewatch_r2 give 0.915 .. 0.92)
static void ride_place(World *w, Entity *e, const Entity *o)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    Vec3 p = o->posture.pos;
    // (the Parachute stands on him but in his fall, where it hangs from TopHaveN: 0.92 behind the joint along its z, its turn with it, so it
    // swings with his fall's four poses (frames 0, 24, 54, 85: sp_gamewatch_r2 501 -2.73, 524 +8.78, 554 +2.89, 585 -10.37 off him in x))
    const bool chute_on = d && d->art == S4ART_GWCHUTE && o->kind == SM_KIND_FIGHTER && sm4sh_cext(o)->status == GW_ST_FALL;
    if (d && d->hold_joint >= 0 && (!gw_art(d) || chute_on)) {
        Mat43 om[SM_MAX_BONES];
        const u32 nb = sm4sh_pose_world(w, o, om);
        if ((u32)d->hold_joint < nb) {
            const Mat43 *m = &om[d->hold_joint];
            p = v3(m->m[3][0], m->m[3][1], m->m[3][2]);
            if (chute_on) p.x += GW_CHUTE_BACK * m->m[2][0], p.y += GW_CHUTE_BACK * m->m[2][1], p.z += GW_CHUTE_BACK * m->m[2][2];
        }
    }
    e->posture.pos = p;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->stuck_off[0] = p.x - o->posture.pos.x, x->stuck_off[1] = p.y - o->posture.pos.y, x->stuck_off[2] = p.z - o->posture.pos.z;
}

void sm4sh_ride_generate(World *w, Entity *owner, s32 def)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    const Sm4shWeaponDef *d = &ch->weapons[def];
    bool first = true;   // (no other balloon of his riding yet)
    for (s32 i = 0; d->art == S4ART_BALLOON && i < w->nentities; i++) {
        const Entity *v = &w->entities[i];
        if (!sm4sh_is_weapon(v) || sm4sh_cwext(v)->removed || article_owner(w, v) != owner) continue;
        const Sm4shWeaponDef *vd = sm4sh_weapon_def(w, v);
        if (vd && vd->art == S4ART_BALLOON && sm4sh_cwext(v)->status == 0) first = false;
    }
    Entity *e = article_spawn(w, &kSm4shGame, owner, d->kind, (*sm4sh_weapon_serial(w))++, 0);
    if (!e) return;
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->magic = S4_WEAPON_MAGIC;
    x->def = (u8)def;
    x->chr = owner->fighter.chr;
    x->lr = d->art == S4ART_GWRESCUE ? (s8)owner->posture.facing : 0;   // (the probe's facing reads 0 throughout; the Rescue's his, 1)
    x->situation = 0;   // (0 on the tick it is made, 2 after: 387, 388)
    x->status = 0;
    x->prev_status = x->next_status = -1;
    x->atk_mul = 1.0F;
    x->motion = d->art == S4ART_BALLOON ? 0 : -1;   // (the helmet has no motion table)
    x->rate = 1.0F;
    x->iint[BAL_FIRST_INT] = first;
    e->posture.facing = (s8)x->lr;
    e->posture.pos_prev = owner->posture.pos;
    ride_place(w, e, owner);
    e->situation = SM_AIR;
    x->created = 1;   // (is_exist reads it as a live article, sm4sh_art_alive: the helmet's 1 at 483, 0 from 489)
    // His balloons, instance int 0x85, which his flight's MSC reads (0 ends the flight): his landing's MSC sets 0 (sp_murabito_hi_multi 501
    // `16: 7 0 10000085`) and the next use reads 2 again (580): the game's code counts the balloons he holds; set here as they are made
    if (d->art == S4ART_BALLOON) sm4sh_work_int_set(w, owner, 0x10000085u, first ? 1 : 2);
}

// Let go (status 3): its life and its speed from his group's row, drawn as its MSC draws them (the across speed's first). It stays where it
// is on him by the pose of his tick's move, before his landing's motion (its place on the landing tick is his old motion's ThrowN at his
// corrected place: 469 (-57.1811, 13.6077, 0.6254), 1.2 over his ThrowN where his fall left him, his x and z)
static void balloon_let_go(World *w, Entity *e, const Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    e->posture.pos = v3(owner->posture.pos.x + x->stuck_off[0], owner->posture.pos.y + x->stuck_off[1], owner->posture.pos.z + x->stuck_off[2]);
    const s32 me = entity_index(w, e);
    const f32 r0 = (f32)rng_gameplay(w, me, "msc_randf", 1u << 24) * (1.0F / 16777216.0F);
    const f32 r1 = (f32)rng_gameplay(w, me, "msc_randf", 1u << 24) * (1.0F / 16777216.0F);
    const f32 vx = sm4sh_art_param(w, e, BAL_VX) + r0 * sm4sh_art_param(w, e, BAL_VX_RAND);
    x->speed[0] = x->iint[BAL_FIRST_INT] ? -vx : vx;
    x->speed[1] = sm4sh_art_param(w, e, BAL_VY) + r1 * sm4sh_art_param(w, e, BAL_VY_RAND);
    x->prev_status = x->status;
    x->status = BAL_LET_GO;
    x->status_frame = 0.0F;
    x->iint[3] = (s32)sm4sh_art_param(w, e, BAL_LIFE);
    x->iint[4] = x->iint[3] - 1;   // (its main's first count on the tick it is let go: 119 at 469)
}

static void ride_release(World *w, Entity *owner, bool helmet)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || article_owner(w, e) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_BALLOON && sm4sh_wext(e)->status == 0) balloon_let_go(w, e, owner);
        if (helmet && d && d->art == S4ART_HELMET) sm4sh_wext(e)->removed = 1;
    }
}

bool sm4sh_ride_status(World *w, Entity *owner, s32 article, s32 status)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    bool ride = false;
    for (u32 i = 0; ch && i < ch->nweapons; i++)
        if (ch->weapons[i].article == article && sm4sh_ride_is(&ch->weapons[i])) ride = true;
    if (!ride) return false;
    if (status == BAL_LET_GO) ride_release(w, owner, false);
    return true;
}

// A new Balloon Trip's start (its MSC, before it makes the new two: sp_murabito_hi_multi 567 `20: 2719 6`) sends the balloons he let go before to
// their status 2: their motion from frame 0 again, their life held, on along their let-go's path, gone after its 5 frames (571, gone 572; the old
// ones were still floating up from the landing at 481). Those of the flight he is in, if any, are not recorded: left as they are
bool sm4sh_ride_shoot(World *w, Entity *owner, s32 article)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    bool ride = false;
    for (u32 i = 0; ch && i < ch->nweapons; i++)
        if (ch->weapons[i].article == article && ch->weapons[i].art == S4ART_BALLOON) ride = true;
    if (!ride) return false;
    bool sounded = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || article_owner(w, e) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        Sm4shWeaponExt *x = sm4sh_wext(e);
        if (!d || d->art != S4ART_BALLOON || x->status != BAL_LET_GO) continue;
        // (snd_se_Murabito_Special_H01 once, from one of them: the sound log's wpn138 plays it at 567 and 747, one handle each time)
        if (!sounded) sm4sh_sound_weapon_se(w, e, 0x024C002Cu), sounded = true;
        x->prev_status = x->status;
        x->status = BAL_GONE;
        x->status_frame = 0.0F;
        x->frame = 0.0F;
        x->iint[4]++;   // (its life as it was before this tick's count: the sim's balloons act before his MSC, the game's main read it first: 34 held from 566)
    }
    return true;
}

// His status changed: out of the up special the balloons still on him are let go and the helmet goes (the landing's end, 489; a hit or the
// flight's end out of the flight are not recorded: let go the same way)
void sm4sh_ride_owner_status(World *w, Entity *owner, s32 to)
{
    if (!strcmp(sm4sh_char(w, owner)->base.name, "gamewatch")) {   // (Mr. Game & Watch's: gone out of their statuses; the Parachute's motion from
        for (s32 i = 0; i < w->nentities; i++) {                     // its frame 0 on each of his: 500, 613)
            Entity *e = &w->entities[i];
            if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || article_owner(w, e) != owner) continue;
            const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
            if (!gw_art(d)) continue;
            if (!gw_keeps(d, to)) sm4sh_wext(e)->removed = 1;
            else sm4sh_wext(e)->frame = -1.0F;
        }
        return;
    }
    if (!ride_status_in(w, owner, to)) ride_release(w, owner, true);
}

void sm4sh_ride_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    e->posture.pos_prev = e->posture.pos;
    x->frame += 1.0F;
    if (d && d->art == S4ART_BALLOON && x->frame > BAL_FRAME_LAST) x->frame = BAL_FRAME_LAST;
    x->status_frame += 1.0F;
    x->situation = 2;
    Entity *o = owner_fighter(w, e);
    if (d && d->art == S4ART_HELMET && !ride_owner_in(w, o)) x->removed = 1;   // (its owner gone or out of the special without a status change seen)
    if (gw_art(d)) {
        if (!o || !gw_keeps(d, sm4sh_cext(o)->status)) x->removed = 1;
        else if (sm4sh_cext(o)->status != GW_ST_START && x->frame > 1.0F) x->frame = 1.0F;   // (the fall's and the close's motions are 2 frames: held on 1)
    }
    if (x->status == BAL_LET_GO && --x->iint[4] <= 0) x->removed = 1;
    if (x->status == BAL_GONE && x->status_frame >= BAL_GONE_FRAMES) x->removed = 1;
}

// The move phase: a balloon on him keeps its place by his pose as he moved (its let-go's); let go, the across speed brakes to rest and the rise
// gains to its most
void sm4sh_ride_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    if (x->status != BAL_LET_GO && x->status != BAL_GONE) {
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        Entity *o = owner_fighter(w, e);
        if (o && d && d->art == S4ART_BALLOON) {
            const Vec3 keep = e->posture.pos;
            ride_place(w, e, o);
            e->posture.pos = keep;
        }
        return;
    }
    const f32 brake = sm4sh_art_param(w, e, BAL_BRAKE), vmax = sm4sh_art_param(w, e, BAL_VY_MAX);
    x->speed[0] = x->speed[0] > 0.0F ? (x->speed[0] > brake ? x->speed[0] - brake : 0.0F) : (x->speed[0] < -brake ? x->speed[0] + brake : 0.0F);
    x->speed[1] += sm4sh_art_param(w, e, BAL_RISE);
    if (x->speed[1] > vmax) x->speed[1] = vmax;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}

// On his joint (the collide phase, after his own: his ground correction and his status's main, so the helmet on the landing tick's pose, 469):
// the helmet and the balloons still on him
void sm4sh_ride_collide(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->created = 0;
    if (x->removed || x->status == BAL_LET_GO || x->status == BAL_GONE) return;
    Entity *o = owner_fighter(w, e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (d && d->art == S4ART_GWRESCUE && o) return;   // (the Rescue stands where it was made while he rises: sp_gamewatch_r2 460 .. 499)
    if (o) ride_place(w, e, o);
    else x->removed = 1;
}

// --- the hooks ------------------------------------------------------------------------------------------------------------------------------

void sm4sh_artd_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d)
{
    if (sm4sh_artm_is(d)) {   // (sm4sh_art_more.c)
        sm4sh_artm_generate(w, e, owner, d);
        return;
    }
    if (d->art == S4ART_CAN) can_generate(w, e, owner);
    if (d->art == S4ART_CLAY) clay_generate(w, e, owner);
    if (d->art == S4ART_RCLOWN) rclown_generate(w, e, owner);
    if (d->art == S4ART_GUNMAN) gunman_generate(w, e, owner);
    if (mii_shot(d)) mii_generate(w, e, owner, d);
    if (d->art == S4ART_GUNBULLET) sm4sh_wext(e)->iint[7] = -1;   // (its kind: its gunman's, set as he places it, gunman_shoot)
    if (d->art == S4ART_SLING && owner) sling_place(w, e, owner), sm4sh_wext(e)->situation = 0;   // (0 on the tick it is made, 2 after: 536, 537)
    if (d->art == S4ART_BBALL && owner) {
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        sm4sh_wext(e)->lr = (s8)owner->posture.facing;
        e->posture.facing = sm4sh_wext(e)->lr;
        sm4sh_wext(e)->situation = 0;
    }
    if (d->art == S4ART_WATERING && owner) water_generate(w, e, owner);
    if (d->art == S4ART_ESA && owner) esa_generate(w, e, owner);
    if (d->art == S4ART_TRAMP && owner) tramp_generate(w, e, owner);
    if (d->art == S4ART_BULLET && owner) {
        Sm4shWeaponExt *x = sm4sh_wext(e);
        Entity *sl = art_find(w, owner, S4ART_SLING);
        x->lr = (s8)owner->posture.facing;
        x->situation = 0;
        if (!sl || sm4sh_wext(sl)->motion == 0) x->iflag |= 1u << BULLET_IF_FWD;   // (the forward air's: the game's code sets it, read at the shot)
        else x->lr = (s8)-x->lr;   // (the back air's faces behind him from the start: nrm_murabito_x_bair 309)
        e->posture.facing = x->lr;
        bullet_hold_place(e, owner);   // (in the pouch from its first tick: 691)
        e->posture.pos_prev = e->posture.pos;
    }
}

void sm4sh_artd_kinetic(World *w, Entity *e, const Sm4shWeaponDef *d, s32 kin)
{
    if (sm4sh_artm_is(d)) {
        sm4sh_artm_kinetic(w, e, d, kin);
        return;
    }
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->kin = (u8)kin;
    x->straight = 0;
    if (d->art == S4ART_RCLOWN) {   // (the car's fall, 0x20, keeps its speed under column 1; 2 (its making's, the explosion's) stops it: 0 at 434)
        x->accel[0] = 0.0F;
        x->accel[1] = kin == 0x20 ? -sm4sh_art_param(w, e, RCLOWN_COL_GRAVITY) : 0.0F;
        if (kin != 0x20) x->speed[0] = x->speed[1] = 0.0F;
        return;
    }
    if (mii_shot(d)) {   // (the laser's flight is its making's; the others' their status 2 init's, sm4sh_artd_sys)
        if (d->art != S4ART_RAPIDSHOT) x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F, x->brake[0] = x->brake[1] = -1.0F;
        return;
    }
    x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;   // (its status's init sets the flight's)
    if (d->art == S4ART_WATERING) {   // (its init's kinetic type 5: the game's code's flight, from its parameters)
        // (the game adds a random 0 .. column 1 (0.01) to the speed: 1.8007 .. 1.8093 in the recording; its mean here)
        x->speed[0] = (sm4sh_art_param(w, e, WATER_SPEED) + 0.5F * sm4sh_art_param(w, e, WATER_SPREAD)) * (f32)x->lr;
        x->speed[1] = sm4sh_art_param(w, e, WATER_RISE);
    }
}

bool sm4sh_artd_move(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    if (sm4sh_artm_is(d)) return sm4sh_artm_move(w, e, d);
    if (d->art == S4ART_CAN) {
        can_move(w, e);
        return true;
    }
    if (d->art == S4ART_CLAY) {
        clay_move(w, e);
        return true;
    }
    if (d->art == S4ART_RCLOWN) {
        rclown_move(w, e);
        return true;
    }
    if (d->art == S4ART_GUNMAN) {
        gunman_move(w, e);
        return true;
    }
    if (mii_shot(d)) {
        mii_move(w, e, d);
        return true;
    }
    if (d->art == S4ART_GUNBULLET) {   // (it stands at the muzzle: its box is the line, sm4sh_artd_box; live from its second tick)
        if (sm4sh_wext(e)->status_frame > 0.0F) sm4sh_wext(e)->atk_off = 0;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return true;
    }
    if (d->art == S4ART_SLING) {
        Entity *o = owner_fighter(w, e);
        if (!o || sm4sh_cext(o)->status != S4ST_ATTACK_AIR) x_remove(w, e);
        else sling_place(w, e, o);
        return true;
    }
    if (d->art == S4ART_BULLET) {
        bullet_move(w, e);
        return true;
    }
    if (d->art == S4ART_WATERING) {
        water_move(w, e);
        return true;
    }
    if (d->art == S4ART_ESA) {
        esa_move(w, e);
        return true;
    }
    if (d->art == S4ART_TRAMP) {   // (it stays where it was made)
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        sm4sh_wext(e)->situation = 2;
        return true;
    }
    if (d->art == S4ART_TREE || d->art == S4ART_STUMP) {   // (it stands where it was made: on the ground, its MSC's G18 0, else its status 0 takes it for gone)
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        sm4sh_wext(e)->situation = 0;
        // The felled tree's timeline, not its MSC's (which follows the fall's place, a joint's path the sim does not carry): the fall (TreeCutR, 33
        // frames; CutL the other way), the lying trunk (TreeCutDown, 24) and gone, as the recording's motions 12 / 20 and status 1 at 766, 799 and 823
        // (claim sm4sh.murabito.tree-chop)
        Sm4shWeaponExt *tx = sm4sh_wext(e);
        if (d->art == S4ART_TREE && tx->status == 3) {   // (its status 3 is in the air: its init's StatusModule 0x18 5 (situation 2), 766 .. 822)
            tx->situation = 2;
            tree_fall(w, e, d);
        } else if (d->art == S4ART_TREE && tx->status == 1 && tx->frame >= 1.0F) {
            tx->situation = 2;   // (the trunk lies where it stopped, over the floor: in the air from its second tick, 824 / 834)
        }
        // The trunk lying (status 1, motion 36) and its stump (status 1, Stand, motion 4: its MSC reads its global 18 set by the owner, the tree's
        // timeline stands for it) are gone 35 frames after the trunk's second touch (823 and 858)
        if ((d->art == S4ART_STUMP || d->art == S4ART_TREE) && tx->status == 1 && tx->frame >= STUMP_STAND_FRAMES) tx->removed = 1;
        return true;
    }
    if (d->art == S4ART_BBALL) {
        if (sm4sh_wext(e)->shoot_pending == 2 && sm4sh_wext(e)->status == 1 && sm4sh_wext(e)->status_frame == 0.0F) sm4sh_wext(e)->shot_wait = 1;
        bball_move(w, e);
        return true;
    }
    return false;
}

void sm4sh_artd_after_main(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    if (d->art == S4ART_CAN) can_after_main(w, e);
    if (d->art == S4ART_CLAY) clay_after_main(w, e);
    if (d->art == S4ART_ESA) esa_after_main(w, e);
    if (d->art == S4ART_PWATER && sm4sh_wext(e)->status != 0) sm4sh_wext(e)->speed[0] = sm4sh_wext(e)->speed[1] = 0.0F;   // (F.L.U.D.D.'s water: the splash and the
                                                                                                                          //  vanish stand where this tick's move left them)
}

bool sm4sh_artd_contact(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    if (sm4sh_artm_is(d)) return sm4sh_artm_contact(w, e, d);
    if (d->art == S4ART_CAN) {
        can_contact(w, e);
        return true;
    }
    if (d->art == S4ART_CLAY) {
        clay_contact(w, e);
        return true;
    }
    if (d->art == S4ART_RCLOWN) {
        rclown_contact(w, e);
        return true;
    }
    if (d->art == S4ART_GUNMAN) {
        gunman_contact(w, e);
        return true;
    }
    if (d->art == S4ART_GUNBULLET) return true;
    if (mii_shot(d)) {
        mii_contact(w, e, d);
        return true;
    }
    if (d->art == S4ART_BULLET) {
        bullet_contact(w, e);
        return true;
    }
    if (d->art == S4ART_WATERING) {
        water_contact(w, e);
        return true;
    }
    if (d->art == S4ART_ESA) {
        esa_contact(w, e);
        return true;
    }
    if (d->art == S4ART_TREE || d->art == S4ART_STUMP || d->art == S4ART_TRAMP) return true;
    if (d->art == S4ART_BBALL) {
        bball_contact(w, e);
        return true;
    }
    if (d->art == S4ART_SLING) return true;
    return false;
}

// A hit: the can takes no stop (the hit's attacker hitlag 0, sp_duckhunt_n_hit_near 447); in flight or at rest it puts up its flag 6, which its next main
// reads as the explosion (status 2 on 448, its box a new attack: 1.94 then 8.4 on Fox)
bool sm4sh_artd_resolve(World *w, Entity *e, s32 hitlag)
{
    (void)hitlag;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d) return false;
    if (sm4sh_artm_is(d)) return sm4sh_artm_resolve(w, e, d, hitlag);
    if (mii_shot(d)) return mii_resolve(e, d);
    if (d->art == S4ART_CAN) {
        if (x->status == 1) x->iflag |= 1u << CAN_IF_HIT;
        return true;
    }
    if (d->art == S4ART_TREE) {   // (the falling tree goes on through its hit, held for its stop: sp_murabito_lw_hit 801 .. 811, claim sm4sh.murabito.tree-fall)
        x->stop = (u8)(hitlag > 255 ? 255 : hitlag < 0 ? 0 : hitlag);
        return true;
    }
    if (d->art == S4ART_CLAY) {   // (a hit in flight: slowed and lifted, no stop; the shot's box hits on)
        if (x->status == 1) {
            x->speed[0] *= sm4sh_art_param(w, e, CLAY_COL_HIT_MUL);
            x->speed[1] = sm4sh_art_param(w, e, CLAY_COL_HIT_VY);
        }
        return true;
    }
    return false;
}

bool sm4sh_artd_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    World *w = c->w;
    Entity *e = c->e;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!sm4sh_artd_is(d)) return false;
    if (sm4sh_artm_is(d)) return sm4sh_artm_sys(c, id, a, n, ret);
    u32 sel = n ? a[0] : 0, arg = n >= 2 ? a[1] : 0;
    *ret = 0;
    if (d->art == S4ART_ESA) return esa_sys(w, e, id, sel, a, n, ret);
    if (d->art == S4ART_SLING && SYS(id, sel) == SYS(0x12, 1)) {   // its change_motion(0, ..): the game's code plays its owner's motion (sling_motion)
        sm4sh_art_motion(w, e, sling_motion(w, e, owner_fighter(w, e)), 1.0F);
        Entity *o = owner_fighter(w, e);
        if (o) x->frame = sm4sh_cext(o)->frame;
        return true;
    }
    if (d->art == S4ART_TREE) {   // the felled tree (tree.mscsb status 3: its stump, its chips and its sounds; claim sm4sh.murabito.tree-chop)
        switch (SYS(id, sel)) {
        case SYS(0x20, 0x2710): {   // (GENERATE_ARTICLE(0): the stump, at its place)
            sm4sh_art_spawn_from(w, e, STUMP_ARTICLE);
            Entity *st = art_find(w, owner_fighter(w, e), S4ART_STUMP);
            if (st) sm4sh_wext(st)->created = 0;   // (made in the tree's update, before its own: its frame 1 the next tick, sp_murabito_lw_hit 766 / 767)
            *ret = 1;
            return true;
        }
        case SYS(0x12, 0x2712): if (x->status != 1) break; *ret = 0; return true;   // (the lying trunk's motion 36 at its end: its 35 frames are counted in its move, gone at 858)
        case SYS(0x39, 0x2711): case SYS(0x21, 0x3ee): case SYS(0x21, 0x3ef): case SYS(0x21, 0x3ed): case SYS(0x21, 0x3f1): case SYS(0x15, 4): return true;   // (presentation: its parts' visibility, the wood effects, the shake's reads)
        default: break;
        }
    }
    if (d->art == S4ART_BBALL && SYS(id, sel) == SYS(0x1A, 0x16)) {   // GroundModule: on a floor (its fall's end)
        *ret = (x->touch & 8) != 0;
        return true;
    }
    if (d->art == S4ART_GUNMAN || d->art == S4ART_GUNBULLET) {
        switch (SYS(id, sel)) {
        // KineticModule on its energy 0 (world axes): 0x11 the speed, 0xF the acceleration (his fall: 0, -column 1), 0xB / 0xC on / off
        case SYS(0x10, 0x11):
            if (arg == 0 && n >= 4) x->speed[0] = asf_(a[2]), x->speed[1] = asf_(a[3]);
            *ret = 1;
            return true;
        case SYS(0x10, 0xF):
            if (arg == 0 && n >= 4) x->accel[0] = asf_(a[2]), x->accel[1] = asf_(a[3]);
            *ret = 1;
            return true;
        case SYS(0x10, 0xB): x->straight = 1; return true;
        case SYS(0x10, 0xC): x->straight = 0; return true;
        case SYS(0x11, 0): *ret = asu_(x->speed[0]); return true;
        case SYS(0x20, 0x2710): gunman_shoot(w, e); *ret = 1; return true;   // (ArticleModule generate 1: his shot)
        case SYS(0x21, 9): x->removed = 1; return true;                         // (gone: his wait after the shot, the shot's life)
        // (his model's sprite, 0x39 0x2711 (0, mesh): the one VIS mesh of the model shown, his kind's frame A, B as he shoots, C / D as he is hit
        // (the model's 17 meshes, five gunmen of 3, 4, 4, 3, 3 frames: gunman.mscsb script_47 shows mesh 0, 3, 7, 0xB or 0xE by his kind; drawn by
        // the renderer, sm4sh_weapon.h vis_mesh; the 2026-12-28 playtest's "all the gunmen drawn on top of each other"; claim sm4sh.duckhunt.gunman-sprite)
        case SYS(0x39, 0x2711): if (n >= 3 && a[1] == 0 && a[2] < 255) x->vis_mesh = (u8)(a[2] + 1); *ret = 1; return true;
        // (his effects and the shot's flash; his hit reactions' turns 0x14: presentation)
        case SYS(0x2D, 0x271A): case SYS(0x1C, 0x2712): case SYS(0x1C, 3): *ret = 1; return true;
        case SYS(0x14, 0x2711): case SYS(0x14, 3): case SYS(0x14, 4): case SYS(0x0D, 0x2710): return true;
        default: break;
        }
        return false;
    }
    if (mii_shot(d)) {
        f32 lr = (f32)x->lr;
        switch (SYS(id, sel)) {
        // KineticModule on energy 0, along its facing: 0x11 the speed, 0xF the change a tick, 0x14 the limit (-1: none); 0xB / 0xC its on / off
        case SYS(0x10, 0x11):
            if (arg == 0 && n >= 4) x->speed[0] = asf_(a[2]) * lr, x->speed[1] = asf_(a[3]);
            // (the chakram's life is the game's code's at the release, with this init: 29 after its first main, mii_sw_s3 417, gone at 0, 446; 51 for
            // the slow throw, mii_sw_s3_tilt 417. Its instance flag 6, set as it is made (mii_generate), is what its motion 1's script reads for the
            // fast throw's one 6.5 box over the slow one's 1.1 / 4 pair)
            if (d->art == S4ART_CHAKRAM && x->status == d->shoot_status) x->iint[4] = (s32)sm4sh_art_param(w, e, (x->iflag >> 6) & 1 ? CK_COL_LIFE : CK_COL_TLIFE);
            *ret = 1;
            return true;
        case SYS(0x10, 0xF):
            if (arg == 0 && n >= 4) x->accel[0] = asf_(a[2]) * lr, x->accel[1] = asf_(a[3]);
            *ret = 1;
            return true;
        case SYS(0x10, 0x14):
            if (arg == 0 && n >= 4) x->brake[0] = asf_(a[2]), x->brake[1] = asf_(a[3]);
            *ret = 1;
            return true;
        case SYS(0x10, 0xB): case SYS(0x10, 0xC): case SYS(0x10, 0x15): case SYS(0x10, 0x10): *ret = 1; return true;
        // (its effects, its model's turn, the chakram's wall stick 0x1A 0x2719 and its attack's reset 0x21 0xB / 0xC: presentation, or nothing read)
        case SYS(0x21, 0xB): case SYS(0x21, 0xC): case SYS(0x21, 0x3E8): case SYS(0x1C, 8): case SYS(0x39, 0x2710): *ret = 1; return true;
        default: break;
        }
        return false;
    }
    if (d->art == S4ART_RCLOWN) {
        switch (SYS(id, sel)) {
        case SYS(0x10, 1):   // KineticModule 1 (x, y, z): its speed multiplied, its bounce off the floor (1, -0.8, 1)
            if (n >= 3) x->speed[0] *= asf_(a[1]), x->speed[1] *= asf_(a[2]);
            *ret = 1;
            return true;
        default: break;
        }
        return false;
    }
    if (d->art == S4ART_CLAY) {
        switch (SYS(id, sel)) {
        // KineticModule on its energy 0: 0x11 its speed, 0xF its acceleration, 0x10 its brake (world axes; the flight, its bounce and the fall cap
        // of its main); 0x15 (its limit -1: none), 0xB / 0xC on / off
        case SYS(0x10, 0x11):
            if (arg == 0 && n >= 4) x->speed[0] = asf_(a[2]), x->speed[1] = asf_(a[3]);
            *ret = 1;
            return true;
        case SYS(0x10, 0xF):
            if (arg == 0 && n >= 4) x->accel[0] = asf_(a[2]), x->accel[1] = asf_(a[3]);
            *ret = 1;
            return true;
        case SYS(0x10, 0x10):
            if (arg == 0 && n >= 4) x->brake[0] = asf_(a[2]), x->brake[1] = asf_(a[3]);
            *ret = 1;
            return true;
        case SYS(0x10, 0x15): *ret = 1; return true;
        case SYS(0x10, 0xB): case SYS(0x10, 0xC): return true;
        case SYS(0x11, 0): *ret = asu_(x->speed[0]); return true;   // (0x11 1 the y: the shared table's)
        // its link to its holder (LinkModule 2 (4): 1 while held; its hold ends on its flag 4) and the unlink (0xB, 6)
        case SYS(0x2A, 2): *ret = x->status == 0; return true;
        case SYS(0x2A, 0xB): case SYS(0x2A, 6): return true;
        // the throw's place (instance floats 0x29 .. 0x2B, the game's code): 13 ahead of and 7 above its owner
        case SYS(0x17, 0):
            if (n >= 2 && a[1] >= 0x29 && a[1] <= 0x2B) {
                const Entity *o = owner_fighter(w, e);
                Vec3 p = o ? v3(o->posture.pos.x + CLAY_THROW_DX * (f32)o->posture.facing, o->posture.pos.y + CLAY_THROW_DY, o->posture.pos.z) : e->posture.pos;
                *ret = asu_(a[1] == 0x29 ? p.x : a[1] == 0x2A ? p.y : p.z);
                return true;
            }
            break;
        // AttackModule 0x2722 (1: its box hits nothing, under column 7 of speed), 0 (is its attack on: its main asks before it turns it off, and
        // off it stays: falling past the stage's edge faster than 0.4 it hits nothing still, sp_duckhunt_s_hit_near 448 .., 487 -> 0)
        case SYS(0x2E, 0x2722): clay_attack_valid(e, arg == 0); *ret = 1; return true;
        case SYS(0x2E, 0): *ret = !x->atk_off; return true;
        case SYS(0x2D, 0x271A): *ret = 1; return true;
        case SYS(0x4D, 0): *ret = 0; return true;   // (its spin's angle, presentation)
        default: break;
        }
        return false;
    }
    if (d->art != S4ART_CAN) return false;
    if (d->art == S4ART_CAN) {
        switch (SYS(id, sel)) {
        // KineticModule on its energy 0: 0x11 its speed (world axes), 0xF its acceleration (the throw's (0.3, 1) and (0, -0.04): 407); energy 1 (its
        // spin) is presentation
        case SYS(0x10, 0x11):
            if (arg == 0 && n >= 4) x->speed[0] = asf_(a[2]), x->speed[1] = asf_(a[3]);
            if (arg == 0 && x->speed[1] > 0.0F) x->situation = 2;   // (a shot from the floor lifts it)
            *ret = 1;
            return true;
        case SYS(0x10, 0xF):
            if (arg == 0 && n >= 4) x->accel[0] = asf_(a[2]), x->accel[1] = asf_(a[3]);
            *ret = 1;
            return true;
        case SYS(0x10, 0xB): case SYS(0x10, 0xC): return true;
        case SYS(0x16, 2):   // WorkModule add_float (value, id): the shot's speeds (float 0xB += column 0xA)
            if (n >= 3 && (a[2] >> 24) == 0x00 && (a[2] & 0xFFFFFF) < SM_ARRAY_COUNT(x->ifloat)) x->ifloat[a[2] & 0xFFFFFF] += asf_(a[1]);
            if (n >= 3 && (a[2] >> 24) == 0x01 && (a[2] & 0xFFFFFF) < SM_ARRAY_COUNT(x->sfloat)) x->sfloat[a[2] & 0xFFFFFF] += asf_(a[1]);
            return true;
        case SYS(0x11, 0): *ret = asu_(x->speed[0]); return true;   // its speed (x; 0x11 1 the y: the shared table's)
        // its joint 2000 (sys 0x28: 0 .. 2 the place, 6 .. 8 the rotation): read at the throw, the throw's place by its owner
        case SYS(0x28, 0): case SYS(0x28, 1): case SYS(0x28, 2): {
            const Entity *o = owner_fighter(w, e);
            Vec3 p = o ? v3(o->posture.pos.x + CAN_THROW_DX * (f32)o->posture.facing, o->posture.pos.y + CAN_THROW_DY, o->posture.pos.z) : e->posture.pos;
            *ret = asu_(sel == 0 ? p.x : sel == 1 ? p.y : p.z);
            return true;
        }
        case SYS(0x28, 6): case SYS(0x28, 7): case SYS(0x28, 8): return true;
        // AttackModule 0x271A (box, power): its box's damage is its speed's (set every tick: 2.044 at (0.3, 1), 407)
        case SYS(0x2E, 0x271A):
            if (n >= 3 && arg < SM_HITBOXES && e->hit.hb[arg].state != SM_HB_OFF) e->hit.hb[arg].damage = asf_(a[2]);
            *ret = 1;
            return true;
        case SYS(0x2E, 0): *ret = 1; return true;   // (is its attack on: 1 in every recorded call)
        case SYS(0x2D, 0x271A): *ret = 1; return true;
        case SYS(0x14, 0x2713): *ret = 1; return true;   // (its scale: the held can grows in, presentation)
        case SYS(0x2A, 0xB): case SYS(0x2A, 6): case SYS(0x19, 0x2710): case SYS(0x0D, 0x2710): return true;
        default: break;
        }
    }
    return false;
}
