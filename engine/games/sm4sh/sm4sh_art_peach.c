// sm4sh_art_peach.c — Peach's Vegetable turnip (PB-W-S4-PEACH): an item of the item module (item/etc/peachdaikon, the probe's item kind 116), no MSC,
// made by her SpecialLw's GENERATE_ARTICLE(2) (its game script, when her status int 5 holds -1: the pull's draw picked no rare item) and thrown by her
// item throw's THROW_ITEM_OFFSET, as Link's bomb (sm4sh_art_link.c). Everything below is the game's code, fitted to the Cemu recordings named at each
// rule (claims sm4sh.peach.turnip-*). Its face is drawn at the pull from the item's param.bin (pairs of power and weight); the power sets the hit's
// damage.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

// Its states (the probe's item status): 2 held, 5 thrown (flying, and after a hit), 6 on the floor (its last tick); its motions (animcmd/item/peachdaikon/
// motion.bin): 6 held, 3 thrown (its game script's box), 1 the landing (its sound script)
enum { TURNIP_HELD = 2, TURNIP_THROWN = 5, TURNIP_LANDED = 6 };
enum { TURNIP_M_LAND = 1, TURNIP_M_FLY = 3, TURNIP_M_HELD = 6 };
#define TURNIP_HELD_LOOP 120.0F   // (its held motion loops on 120 frames: sp_peach_lw_item_pull 500 -> 600, frame 110 -> 90)
// The flight: gravity 0.08 a tick to 1.4, the speed's x braked 0.0025 a tick, both before the step (sp_peach_lw_item_far 458 .., _up 461 .., 537 -1.4);
// on a floor it stands 0.5 above it for its last tick (state 6) and is gone the next (sp_peach_lw_item_far 481, _up 538)
#define TURNIP_GRAVITY 0.08F
#define TURNIP_FALL_MAX 1.4F
#define TURNIP_FRICTION 0.0025F
#define TURNIP_FLOOR_Y 0.5F
// A hit bounces it off what it hit after the hit's stop: (-0.15 vx, 0.15 vy + 1.6) of the speed it had (sp_peach_lw_item_hit 478: thrown at (2.0408,
// 0.5152), first step (-0.3036, 1.5973) at 482 after three ticks still); its box goes with the hit
#define TURNIP_BOUNCE_K 0.15F
#define TURNIP_BOUNCE_Y 1.6F
#define TURNIP_HIT_STOP 3
#define TURNIP_ATTACK_GROUP 19u   // (her vl group of the thrown item's box: its default row)

// The throws' speeds by her throw motion (the game's code: before the first tick's brake and gravity), fitted per motion on the recordings
// and the damage of its box on the throw's own tick for the plain face (d0: see sm4sh_artp_turnip_damage; 0 none recorded, the flight's speed then)
static const struct { s32 motion; f32 vx, vy, d0; } kTurnipThrow[] = {
    { 277, 1.4201292F, 0.5638658F, 9.11399937F },     // ItemLightThrowF (sp_peach_lw_item_far 458: first step 1.4176, 0.4839; the back throw turns and plays it, _back 458)
    { 281, 2.0408263F, 0.5151902F, 12.1195993F },   // ItemLightThrowF4, the smash throw (sp_peach_lw_item_smash 458: 2.0383, 0.4352)
    { 279, 0.0F, 2.2994767F, 0.0F },          // ItemLightThrowHi (sp_peach_lw_item_up 461: 0, 2.2195)
    { 283, 0.0F, 3.0412427F, 0.0F },          // ItemLightThrowHi4 (sp_peach_lw_item_up4 461: 0, 2.9612)
    { 280, 0.0F, -1.4F, 0.0F },            // ItemLightThrowLw: on the ground it lands at once (sp_peach_lw_item_down 456)
    { 291, 1.4409041F, 0.4665681F, 0.0F },       // the air forward throw (sp_peach_lw_item_air_fwd 470: 1.4384, 0.3866)
    { 292, 1.4409041F, 0.4665681F, 0.0F },       // the air back throw, the forward one's once its script has turned her (sp_peach_lw_item_air_dirs 897: -1.4384, 0.3866)
    { 293, 0.0F, 2.2994767F, 0.0F },          // the air up throw, the tilt's and the smash's alike (sp_peach_lw_item_air_dirs 478 / 688: 0, 2.2195; ours flew
                                              // forward at the default's 1.42: playtest 2026-12-28 18:44 tick 7832)
    { 294, 0.0F, -1.4F, 0.0F },            // the air down throw: at the fall limit at once (sp_peach_lw_item_air_down 469)
};

static Entity *owner_fighter(World *w, const Entity *e)
{
    Entity *o = article_owner(w, e);
    return o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? o : NULL;
}

static Entity *turnip_of(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_TURNIP && sm4sh_cwext(e)->status == TURNIP_HELD) return e;
    }
    return NULL;
}

bool sm4sh_artp_turnip_held(const World *w, const Entity *owner) { return turnip_of((World *)w, owner) != NULL; }

bool sm4sh_item_held(const World *w, const Entity *owner)
{
    return sm4sh_artl_bomb_held(w, owner) || sm4sh_artp_turnip_held(w, owner) || sm4sh_item_of((World *)w, owner) != NULL;   // (or a match item: sm4sh_item.c)
}

static void turnip_state(World *w, Entity *e, s32 status, s32 motion)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->prev_status = x->status;
    x->status = status;
    x->status_frame = 0.0F;
    hitbox_clear_all(&e->hit);
    sm4sh_weapon_motion_start(w, e, motion);
    if (status == TURNIP_LANDED) sm4sh_item_lost_poof(w, e);   // (its landing is its loss: the common poof on that tick, sp_peach_lw_item_down 456)
}

// The face: a draw over the pairs' weights (power, weight: 2 / 35, 2 / 6, 2 / 5, 2 / 3, 2 / 3, 6 / 4, 12 / 1, 30 / 1, of 58); its power is kept in iint[6]
static s32 turnip_face(World *w, const Entity *owner, const Sm4shWeaponDef *d, f32 *power)
{
    u32 total = 0;
    for (u32 k = 0; k < d->nfaces; k++) total += (u32)d->face_weight[k];
    *power = d->nfaces ? d->face_power[0] : 2.0F;
    if (!total) return 0;
    s32 face = -1;
    if (!oracle(w, owner, "turnip_face", &face, sizeof face) || face < 0 || (u32)face >= d->nfaces) {
        u32 r = rng_gameplay(w, entity_index(w, owner), "turnip_face", total);
        face = 0;
        for (u32 k = 0; k < d->nfaces; k++) {
            if (r < (u32)d->face_weight[k]) { face = (s32)k; break; }
            r -= (u32)d->face_weight[k];
        }
    }
    *power = d->face_power[face];
    return face;
}

void sm4sh_artp_turnip_pull(World *w, Entity *owner, s32 def)
{
    if (sm4sh_artp_turnip_held(w, owner)) return;   // (one in her hand)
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
    x->move = -2;       // (an item's hit is no move of its owner's: no staleness)
    x->stuck_vic = -1;
    f32 power;
    x->iint[5] = turnip_face(w, owner, d, &power);
    x->ifloat[6] = power;
    e->posture.facing = x->lr;
    e->situation = SM_AIR;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    turnip_state(w, e, TURNIP_HELD, TURNIP_M_HELD);
    sm4sh_art_hold_place(w, e, owner);
    e->posture.pos_prev = e->posture.pos;
    x->created = 1;
}

// THROW_ITEM_OFFSET(dx, dy) of her item throw: at that place on the tick, flying from the next at its motion's speed. A throw onto the floor (the down
// throw on the ground) lands at once.
bool sm4sh_artp_turnip_throw(World *w, Entity *owner, f32 dx, f32 dy)
{
    Entity *e = turnip_of(w, owner);
    if (!e) return false;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const s32 mo = sm4sh_cext(owner)->motion;
    f32 vx = kTurnipThrow[0].vx, vy = kTurnipThrow[0].vy, d0 = kTurnipThrow[0].d0;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kTurnipThrow); i++)
        if (kTurnipThrow[i].motion == mo) vx = kTurnipThrow[i].vx, vy = kTurnipThrow[i].vy, d0 = kTurnipThrow[i].d0;
    x->lr = (s8)owner->posture.facing;
    e->posture.facing = x->lr;
    // its place: the owner's after her move of the tick, plus the offset (placed in sm4sh_artp_turnip_move: a throw in the air starts where she is on the
    // throw's tick, sp_peach_lw_item_air_fwd 469)
    x->sfloat[0] = dx, x->sfloat[1] = dy;
    x->sint[1] = 1;
    x->sint[2] = owner->situation == SM_GROUND;
    x->speed[0] = vx * (f32)x->lr, x->speed[1] = vy;
    turnip_state(w, e, TURNIP_THROWN, TURNIP_M_FLY);
    sm4sh_wext(e)->sint[0] = 0;   // (the hit's stop count)
    // the box: its motion's ATTACK_FP_ATKW (bone, offsets, flags) with the angle, growths, size and the hitlag and SDI factors of her vl group 19 (the
    // item's attack row: size 2.1 against the script's 2.4, hitlag 1 against 0.4; Fox's 8 frames of hitlag from 9.114, sp_peach_lw_item_hit_light 478)
    const Sm4shChar *ch = sm4sh_char(w, owner);
    const bool g19 = ch && TURNIP_ATTACK_GROUP < ch->nvl && ch->vl[TURNIP_ATTACK_GROUP].v && ch->vl[TURNIP_ATTACK_GROUP].per >= 16;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        if (g19) {
            hb->angle = (s16)sm4sh_vl(w, owner, ch, TURNIP_ATTACK_GROUP, 4);
            hb->kbg = sm4sh_vl(w, owner, ch, TURNIP_ATTACK_GROUP, 5);
            hb->wkb = sm4sh_vl(w, owner, ch, TURNIP_ATTACK_GROUP, 6);
            hb->bkb = sm4sh_vl(w, owner, ch, TURNIP_ATTACK_GROUP, 7);
            hb->radius = sm4sh_vl(w, owner, ch, TURNIP_ATTACK_GROUP, 8);
            hb->hitlag_mul = sm4sh_vl(w, owner, ch, TURNIP_ATTACK_GROUP, 14);
            hb->sdi_mul = sm4sh_vl(w, owner, ch, TURNIP_ATTACK_GROUP, 15);
        }
        hb->damage = d0 > 0.0F ? d0 + (x->ifloat[6] - 2.0F) : sm4sh_artp_turnip_damage(x->ifloat[6], x->speed[0], x->speed[1]);
        hitbox_clear_records(hb);
    }
    // the throw's sound: the game's code plays snd_se_item_Item_throw 0x350068 on her, on the throw's tick (sp_peach_lw_item_far 457, the air
    // forward throw's 469; the 2026-12-28 playtest's "no item-throw sound"; claim sm4sh.peach.turnip-throw-sound)
    sm4sh_item_hand_fx(w, owner, S4IT_FX_THROW);   // (and its effect by her throw motion, as any item's: the air smash throws' 0x01000028 / 0x01000026 with
    x->created = 1;                              // the flash, sp_peach_lw_item_air_dirs 477 .. 1732; claim sm4sh.item.common-fx)
    return true;
}

// The Z-drop in the air (sm4sh_attack.c, as a match item's): it leaves her hand where the hand is on that tick with no speed and falls as a thrown one
// (state 5), her jump going on (item_peach_turnip_zdrop 462: state 5 at (-61.088, 16.689), then 16.609, 16.449 .. by the gravity, on the floor at 482;
// claim sm4sh.item.zdrop-own)
bool sm4sh_artp_turnip_drop(World *w, Entity *owner)
{
    Entity *e = turnip_of(w, owner);
    if (!e) return false;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = (s8)owner->posture.facing;
    e->posture.facing = x->lr;
    x->sint[1] = 0;   // (where its hold put it this tick: it moved before her status)
    x->sint[2] = 0;
    x->speed[0] = x->speed[1] = 0.0F;
    turnip_state(w, e, TURNIP_THROWN, TURNIP_M_FLY);
    x->sint[0] = 0;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        hb->damage = sm4sh_artp_turnip_damage(x->ifloat[6], 0.0F, 0.0F);
        hitbox_clear_records(hb);
    }
    x->created = 1;
    return true;
}

// Throw_Item2 of her air down throws: from where the item is in her hand on that frame, which the game's hold puts at (3.3281, 1.8841) from her (facing
// signed) on the air down throw's frame 6 (sp_peach_lw_item_air_down 468; the sim's hold place is not the game's: divergence sm4sh.peach.turnip-hold)
bool sm4sh_artp_turnip_throw_held(World *w, Entity *owner)
{
    return sm4sh_artp_turnip_throw(w, owner, 3.3281403F, 1.8840885F);
}

// The thrown turnip's place on the throw's tick (the owner moved already: entities move in order, the item after her)
static void turnip_place(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = owner_fighter(w, e);
    x->sint[1] = 0;
    if (!o) return;
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + x->sfloat[0] * (f32)x->lr, o->posture.pos.y + x->sfloat[1], 0.0F);
    // a throw onto the floor (the down throw on the ground: offset 0.1) lands at once (sp_peach_lw_item_down 456)
    f32 fy = 0.0F;
    if (x->sint[2] && x->sfloat[1] < 1.0F && sm4sh_weapon_floor_cross(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F },
                                                                        (Vec2){ e->posture.pos.x, e->posture.pos.y - 1.0F }, &fy)) {
        e->posture.pos.y = e->posture.pos_prev.y = fy + TURNIP_FLOOR_Y;
        x->speed[0] = x->speed[1] = 0.0F;
        turnip_state(w, e, TURNIP_LANDED, TURNIP_M_LAND);
    }
}

void sm4sh_artp_turnip_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->created) return;
    e->posture.pos_prev = e->posture.pos;
    if (x->status == TURNIP_LANDED) {   // its tick on the floor is over
        x->removed = 1;
        return;
    }
    if (x->status == TURNIP_HELD && !owner_fighter(w, e)) {   // (its owner gone: it goes with her)
        x->removed = 1;
        return;
    }
    x->frame += x->rate;
    if (x->status == TURNIP_HELD && x->frame >= TURNIP_HELD_LOOP) x->frame -= TURNIP_HELD_LOOP;
    x->status_frame += 1.0F;
}

void sm4sh_artp_turnip_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status == TURNIP_HELD) {   // it rides her hand as her pose has it this tick, keeping the pull's facing (her turn with it in hand does not
        Entity *o = owner_fighter(w, e);   // turn it: sp_peach_lw_item_back 448 .. 456; the throw takes hers)
        if (o) sm4sh_art_hold_place(w, e, o);
        if (x->created) e->posture.pos_prev = e->posture.pos;
        return;
    }
    if (x->status == TURNIP_THROWN && x->sint[1]) turnip_place(w, e);
    if (x->status != TURNIP_THROWN || x->created) return;
    if (x->sint[0] > 0) {   // the hit's stop: still, then the bounce
        if (--x->sint[0] == 0) x->speed[0] = -TURNIP_BOUNCE_K * x->speed[0], x->speed[1] = TURNIP_BOUNCE_K * x->speed[1] + TURNIP_BOUNCE_Y;
        else return;
    }
    // the brake and gravity, then the step
    if (x->speed[0] > 0.0F) x->speed[0] = x->speed[0] > TURNIP_FRICTION ? x->speed[0] - TURNIP_FRICTION : 0.0F;
    else if (x->speed[0] < 0.0F) x->speed[0] = x->speed[0] < -TURNIP_FRICTION ? x->speed[0] + TURNIP_FRICTION : 0.0F;
    x->speed[1] -= TURNIP_GRAVITY;
    if (x->speed[1] < -TURNIP_FALL_MAX) x->speed[1] = -TURNIP_FALL_MAX;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = sm4sh_artp_turnip_damage(x->ifloat[6], x->speed[0], x->speed[1]);
}

// Its floor: on the step that crosses one it stands 0.5 above it (its last tick); the blast zone likewise
void sm4sh_artp_turnip_collide(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != TURNIP_THROWN || x->created || x->sint[0] > 0) return;
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    f32 fy = 0.0F;
    if (p1.y < p0.y && sm4sh_weapon_floor_cross(w, (Vec2){ p0.x, p0.y }, (Vec2){ p1.x, p1.y - TURNIP_FLOOR_Y }, &fy)) {
        e->posture.pos.y = fy + TURNIP_FLOOR_Y;
        x->speed[0] = x->speed[1] = 0.0F;
        turnip_state(w, e, TURNIP_LANDED, TURNIP_M_LAND);
        return;
    }
    // past the blast zone it ends the same way, in the air (state 6 for a tick: sp_peach_lw_item_back 563, x -208.6, y -115.3)
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, p1.y })) {
        x->speed[0] = x->speed[1] = 0.0F;
        turnip_state(w, e, TURNIP_LANDED, TURNIP_M_LAND);
    }
}

// Its hit: the box goes, the stop, then the bounce (sm4sh_artp_turnip_move)
void sm4sh_artp_turnip_resolve(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != TURNIP_THROWN || x->sint[0] > 0) return;
    const s32 me = entity_index(w, e);
    bool hit = false;
    for (u32 i = 0; i < w->hitlog.n; i++) hit |= w->hitlog.ev[i].attacker == me && w->hitlog.ev[i].kind == SM_HEV_HIT;
    if (!hit) return;
    hitbox_clear_all(&e->hit);
    x->sint[0] = TURNIP_HIT_STOP + 1;
}

// The hit's damage (claim sm4sh.peach.turnip-damage): its face's power + 3 x its speed - 0.4, Brawl's rule (brawl.peach.turnip-damage), the speed being the
// step of the hit's tick: 7.6715 at (2.0233, -0.0448), 7.9514 at (2.0033, -0.6848), 8.4016 at (1.9908, -1.0848), 5.8190 at (1.3976, -0.1561) for the
// plain face (power 2; sp_peach_lw_item_hit_mid 485, _hit_mid2 493, _hit_far 498, _hit_light_mid 487). On the throw's own tick the box reads a speed of
// the throw's (12.1196 smash, 9.1140 light: 3.50653 and 2.50467 in the rule, sp_peach_lw_item_hit / _hit_light 478), not its flight's; the
// other faces add their power's difference (unrecorded).
f32 sm4sh_artp_turnip_damage(f32 power, f32 vx, f32 vy)
{
    return power + 3.0F * sm_sqrtf(vx * vx + vy * vy) - 0.4F;
}
