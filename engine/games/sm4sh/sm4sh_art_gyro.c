// sm4sh_art_gyro.c — R.O.B.'s Gyro (R7-S4-ROBTOON): the top his down special fires, an item of the item module (item/etc/robotgyro, the probe's
// kind 117), numbered as the items (1000 + n), no owner in the probe. His SpecialLw / SpecialAirLw (status 0x15F: the charge's fire) sets flag
// 0x2100000E at its frame 2 and the game's code makes it then; everything after is the game's code too, fitted to the Cemu recordings named at each
// rule (claim sm4sh.robot.gyro-shot). Tier 4: one direction, one stage, the two charges sp_robot_lw_fire (full, 90) and sp_robot_lw_fire_mid (34).
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_item.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

// Its states (the probe's item status) and motions (the trace's, its motion table's sorted hashes): 5 shot (motion 10, 0x4F934137), 4 spinning on
// the floor (18, 0x7DB90E13), 13 lying (7, 0x44853330)
enum { GY_SHOT = 5, GY_SPIN = 4, GY_LIE = 13 };
enum { GY_M_SHOT = 10, GY_M_SPIN = 18, GY_M_LIE = 7 };
enum { GY_ITEM_ID0 = 1000, GY_FLAG = 0x2100000E, GY_ITEM_KIND = 117 };
#define GY_FIRE_FRAME 2u
// Made 17 ahead of him and 5.487 up (the first record, -43.0 / 5.497 with him at -60 / 0.01: both recordings)
#define GY_DX 17.0F
#define GY_DY 5.487F
// The shot: its speed 1.8 + 0.022 a tick of charge, at most 2.8 (his down special row's columns 1 .. 3, vl group 15; the charge is the count, instance
// float 0x30, as it fires: 34 -> 2.548, 90 -> 2.8), each tick 0.0025 slower and 0.051 more down before the step (2.7975 / -0.051, 2.795 / -0.102 ..);
// on the floor its speed halves both ways, the fall turned up (543: (2.7625, -0.765) -> (1.381, 0.3825)), and a touch slower than 0.1 down lands it
// spinning (565: -0.032; the bounce before, -0.14, did not)
#define GY_BRAKE 0.0025F
#define GY_GRAVITY 0.051F
#define GY_BOUNCE 0.5F
#define GY_LAND_VY 0.1F
#define GY_FLOOR_UP 0.01F   // (it touches and rests 0.01 over the floor, as a fighter stands: 543, 565 .. at y 0.01)
// Spinning: 90 + 1.5 a charge tick (34 -> 141 ticks, 459 .. 600; 90 -> 225, past the recording's end at 760), its slide braked 0.03 a tick to a stop.
// The game's top wanders back and forth while it spins, at a steady speed it changes every 7 .. 38 ticks (0.1321, 0.1423, -0.1441, -0.0882,
// 0.0125 from 471, 509, 529, 548, 585 in sp_robot_lw_fire_mid and _pick alike; others in sp_robot_lw_fire): the game's draws, not modelled
// (divergence sm4sh.robot.gyro-wander); a harness serves the traced step (oracle point gyro.wander). Then it lies on the floor, the match item robotgyro from then (sm4sh_item.c sm4sh_item_adopt: its lying box, the
// pickup and the throws; claim sm4sh.robot.gyro-pickup), gone after the item's 600 ticks there (the game's own time out is unrecorded). Without the
// item table it lies here GY_LIE_TICKS, no box, not picked up
#define GY_SPIN_BASE 90.0F
#define GY_SPIN_PER 1.5F
#define GY_SLIDE_BRAKE 0.03F
#define GY_LIE_TICKS 600
// Its boxes: the item's game scripts by motion (wscripts robot item/robotgyro), the shot's 4 damage (angle 361, 50 growth, 55 base, size 3.5, 2.5 up) and
// the spin's 5 (70 growth, 8 base, size 3, 2.5 up); lying, the item's (sm4sh_item_adopt). No recording hits with it (Fox stood out of reach): what a hit does to it is not
// recorded; ours goes on through it (Tier 4)
static const f32 kShotBox[41] = { 0, 0, 0, 4, 361, 50, 0, 55, 3.5F, 0, 2.5F, 0, 2, 0, 1, 1, 1, 1, 0, 2, 3, 3, 0, 0, 63, 0, 15, 0, 1, 1, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0 };
static const f32 kSpinBox[41] = { 0, 0, 0, 5, 361, 70, 0, 8, 3, 0, 2.5F, 0, 2, 0, 1, 1, 1, 1, 0, 1, 3, 3, 0, 0, 63, 0, 15, 0, 1, 1, 0, 40, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

bool sm4sh_artg_is(const Sm4shWeaponDef *d) { return d && d->art == S4ART_GYRO; }

static s32 gyro_def(const Sm4shChar *ch)
{
    for (u32 i = 0; ch && i < ch->nweapons; i++)
        if (ch->weapons[i].art == S4ART_GYRO) return (s32)i;
    return -1;
}

// His Gyro on the stage (one at a time: his down special then plays its miss motion)
bool sm4sh_artg_out(const World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (sm4sh_item_made_by((World *)(uintptr_t)w, e, GY_ITEM_KIND, owner)) return true;   // (lying, in a hand or thrown: the match item)
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || !sm4sh_artg_is(sm4sh_weapon_def(w, e))) continue;
        if (world_entity((World *)(uintptr_t)w, e->link.owner) == owner) return true;
    }
    return false;
}

static void set_state(World *w, Entity *e, s32 status, s32 motion)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->prev_status = x->status;
    x->status = status;
    x->motion = motion;
    x->frame = 0.0F;
    x->sint[1] = 0;
    hitbox_clear_all(&e->hit);
    if (status == GY_SHOT) sm4sh_weapon_box_args(w, e, kShotBox);
    if (status == GY_SPIN) sm4sh_weapon_box_args(w, e, kSpinBox);
}

// His fire (0x15F) this tick: the flag its motion's script sets at frame 2 makes the Gyro, once. Ours runs before the script this tick, so the
// fire's frame 2 itself makes it (the game's first record is that tick: 422 in sp_robot_lw_fire_mid, the fire from 420)
void sm4sh_artg_fire_tick(World *w, Entity *owner)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    if (!ch) return;
    const bool flag = sm4sh_work_flag(w, owner, GY_FLAG);
    if (flag) sm4sh_work_flag_set(w, owner, GY_FLAG, false);
    if (!flag && sm4sh_ext(owner)->status_frame != GY_FIRE_FRAME) return;
    const s32 def = gyro_def(ch);
    if (def < 0 || sm4sh_artg_out(w, owner)) return;
    u32 *serial = sm4sh_item_serial(w);
    Entity *e = article_spawn(w, &kSm4shGame, owner, ch->weapons[def].kind, GY_ITEM_ID0 + (*serial)++, SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE);
    if (!e) return;
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->magic = S4_WEAPON_MAGIC;
    x->def = (u8)def;
    x->chr = owner->fighter.chr;
    const s32 lr = owner->posture.facing < 0 ? -1 : 1;
    x->lr = (s8)lr;
    x->situation = 2;
    x->prev_status = x->next_status = -1;
    x->rate = 1.0F;
    x->atk_mul = 1.0F;
    x->gen_status = -1;
    x->stuck_vic = -1;
    x->move = sm4sh_ext(owner)->motion;
    x->instance = sm4sh_ext(owner)->attack_instance;
    e->posture.facing = lr;
    e->situation = SM_AIR;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + GY_DX * (f32)lr, owner->posture.pos.y + GY_DY, 0.0F);
    // its speed by the charge, which it spends (instance float 0x30: sm4sh_msc_sys.c sm4sh_msc_robot_charge)
    enum { G = 15, BASE = 1, PER = 2, TOP = 3 };
    const f32 charge = sm4sh_work_float(w, owner, 0x30u);
    f32 v = 2.8F;
    if (ch->nvl > G && ch->vl[G].v && ch->vl[G].per > TOP) {
        v = sm4sh_vl(w, owner, ch, G, BASE) + sm4sh_vl(w, owner, ch, G, PER) * charge;
        if (v > sm4sh_vl(w, owner, ch, G, TOP)) v = sm4sh_vl(w, owner, ch, G, TOP);
    }
    sm4sh_work_float_set(w, owner, 0x30u, 0.0F);
    x->speed[0] = v * (f32)lr, x->speed[1] = 0.0F;
    x->iint[0] = (s32)(GY_SPIN_BASE + GY_SPIN_PER * charge);   // (its spin's ticks)
    set_state(w, e, GY_SHOT, GY_M_SHOT);
    x->created = 1;   // (it stands at the made place on this tick: its flight starts on the next)
}

void sm4sh_artg_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->created || x->removed) return;
    e->posture.pos_prev = e->posture.pos;
    x->frame += 1.0F;
    switch (x->status) {
    case GY_SHOT: {
        f32 vx = x->speed[0];
        vx = vx < 0.0F ? (vx + GY_BRAKE > 0.0F ? 0.0F : vx + GY_BRAKE) : (vx - GY_BRAKE < 0.0F ? 0.0F : vx - GY_BRAKE);
        x->speed[0] = vx, x->speed[1] -= GY_GRAVITY;
        break;
    }
    case GY_SPIN: {
        f32 vx = x->speed[0];
        vx = vx < 0.0F ? (vx + GY_SLIDE_BRAKE > 0.0F ? 0.0F : vx + GY_SLIDE_BRAKE) : (vx - GY_SLIDE_BRAKE < 0.0F ? 0.0F : vx - GY_SLIDE_BRAKE);
        // (the game's wander: a harness serves the traced step, oracle point gyro.wander; live, the slide's brake alone)
        f32 fed = 0.0F;
        const bool wander = oracle(w, e, "gyro.wander", &fed, sizeof fed);
        if (wander) vx = fed;
        x->speed[0] = vx, x->speed[1] = 0.0F;
        if (++x->sint[1] >= x->iint[0]) {
            if (wander) e->posture.pos.x += fed;   // (its last spin step, as it lies: 0.0232 at sp_robot_lw_pick 600)
            set_state(w, e, GY_LIE, GY_M_LIE), x->speed[0] = 0.0F;
            // lying, it is the match item robotgyro from now (sm4sh_item_adopt: picked up and thrown as one; claim sm4sh.robot.gyro-pickup)
            sm4sh_item_adopt(w, e, GY_ITEM_KIND, article_owner(w, e));
        }
        break;
    }
    default:
        x->speed[0] = x->speed[1] = 0.0F;
        if (++x->sint[1] >= GY_LIE_TICKS) x->removed = 1;
        break;
    }
}

void sm4sh_artg_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->removed || x->created) return;
    Vec3 p0 = e->posture.pos;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    f32 hy;
    if (x->status == GY_SHOT && x->speed[1] < 0.0F &&
        sm4sh_weapon_floor_cross(w, (Vec2){ p0.x, p0.y - GY_FLOOR_UP }, (Vec2){ e->posture.pos.x, e->posture.pos.y - GY_FLOOR_UP }, &hy)) {
        e->posture.pos.y = hy + GY_FLOOR_UP;
        // (each touch plays the item's landing sound, Item_landing: 451, 457, 459; landing spinning, its spin motion's sound too, 459: the item's
        // scripts, sm4sh_item.c; claim sm4sh.item.land-se)
        sm4sh_item_land_se(w, e, GY_ITEM_KIND, x->speed[0], x->speed[1]);
        if (-x->speed[1] < GY_LAND_VY) {
            set_state(w, e, GY_SPIN, GY_M_SPIN);
            e->situation = SM_GROUND;
            x->situation = 0;
            sm4sh_item_motion_se(w, e, GY_ITEM_KIND, 0x7DB90E13u);
        } else {
            x->speed[0] *= GY_BOUNCE;
            x->speed[1] = -x->speed[1] * GY_BOUNCE;
        }
    } else if (x->status != GY_SHOT) {
        // on the floor: kept on it, off its end it is gone (Tier 4: unrecorded)
        if (!sm4sh_weapon_floor_cross(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, (Vec2){ e->posture.pos.x, e->posture.pos.y - 1.0F }, &hy))
            x->removed = 1;
        else
            e->posture.pos.y = hy + GY_FLOOR_UP;
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

void sm4sh_artg_collide(World *w, Entity *e)
{
    (void)w;
    sm4sh_wext(e)->created = 0;
}
