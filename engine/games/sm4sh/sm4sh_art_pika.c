// sm4sh_art_pika.c — Pikachu's Thunder (PT-S4-PIKAROBIN): the cloud (article 1, weapon kind 23) and its bolts (the kaminari, kind 22).
//
// Their MSC files (fighter/pikachu/script/msc/cloud, kaminari) only count and ask: the cloud's main makes a bolt every 32 / |speed| frames from its
// flag 9 (its game script's frame 9) while its instance int 9 counts bolts left, the bolt's main counts its life (int 0xA, 75) and goes on flag 6.
// Where the bolts fall, when one strikes Pikachu (his status 0x15D SpecialLwHit is set by no status script of his) and where they stop on him is the
// game's code. It is fitted here to the two Cemu recordings sp_pikachu_lw_ground / _air (claim sm4sh.pikachu.thunder-bolt); the cloud and the
// bolts are run without their MSC (nothing in it reaches the trace but the life count, which the probe does not show). The bolts' boxes are their
// own game script's (animcmd/weapon/kaminari: 6 damage at 270 for 3 frames, then 8 at 70).
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

// Pikachu's own statuses (msc script_2314 .. 2327): Thunder and the strike
enum { PIKA_ST_THUNDER = 0x155, PIKA_ST_THUNDER_HIT = 0x15D };
// The cloud: made 105 over him (his place as his status main makes it: sp_pikachu_lw_ground 401 at 105.01 over 0.01, _air 426 at 139.62 over
// 34.62), standing; its first bolt at its frame 11, then one every 8 (32 / |the bolt's speed|, the cloud's script_54), two in all (its int 9
// read 2, 1, 0 at 412, 420, 428; both recordings)
#define CLOUD_DY 105.0F
#define CLOUD_FIRST_BOLT 11
#define CLOUD_BOLT_GAP 32.0F
#define CLOUD_BOLTS 2
// The bolt's parameters (Pikachu's vl group 18, row 0: -4 its speed, 30, 8 the fall past the node that strikes, 1.7)
enum { BOLT_SPEED = 0, BOLT_PASS = 2 };
// A bolt is 40 long: its top falls 40 over its bottom (its position), at the same speed; its bottom stops where it meets Pikachu or the floor, and
// it is gone once its top has come down to its bottom (ground: made at 412, the last record 445; air: 437 and 478; both bolts of both recordings).
// Brawl's bolt is the same 40 (brawl_article.c BOLT_LENGTH).
#define BOLT_LENGTH 40.0F
// The strike: a bolt whose bottom has fallen to `pass` over his node (the parameter, 8) while he is in Thunder strikes him (0x15D) on that tick,
// and every bolt of his cloud loses its box then (sp_pikachu_lw_ground 433: the bolt at 17.01, 21.01 the tick before; _air 467: 15.62, 19.62).
// The node is the joint the bolts stop at after the strike (below); across it, the bolt's reach either side (Tier 4: Brawl's half of its bolt's
// 13.32, brawl_art_thunder_catch; both recordings strike him square under the cloud).
#define BOLT_HALF_W 6.66F

static const Sm4shWeaponDef *pdef(const World *w, const Entity *e) { return sm4sh_weapon_def(w, e); }

bool sm4sh_artk_is(const Sm4shWeaponDef *d) { return d && (d->art == S4ART_CLOUD || d->art == S4ART_KAMINARI); }

static Entity *spawn(World *w, Entity *owner, s32 def)
{
    const Sm4shWeaponDef *d = &sm4sh_char(w, owner)->weapons[def];
    Sm4shExt *ox = sm4sh_ext(owner);
    u32 *serial = sm4sh_weapon_serial(w);
    Entity *e = article_spawn(w, &kSm4shGame, owner, d->kind, (*serial)++, SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE);
    if (!e) return NULL;
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->magic = S4_WEAPON_MAGIC;
    x->def = (u8)def;
    x->chr = owner->fighter.chr;
    x->lr = (s8)owner->posture.facing;
    x->situation = 2;
    x->status = 0;
    x->prev_status = x->next_status = -1;
    x->atk_mul = 1.0F;
    x->move = ox->motion;
    x->instance = ox->attack_instance;
    x->gen_status = ox->status;
    x->stuck_vic = -1;
    e->posture.facing = x->lr;
    e->situation = SM_AIR;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    x->created = 1;
    return e;
}

static s32 def_of(World *w, const Entity *owner, u8 art)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    for (u32 i = 0; ch && i < ch->nweapons; i++)
        if (ch->weapons[i].art == art) return (s32)i;
    return -1;
}

// The node the bolts meet: the owner's joint the bolt's def names (its hold joint: BustN), else his position. The bolt reads it as his pose
// stood before his motion's advance of the tick: kept at the end of each tick (instance floats 1, 2) for the next (the bolts' stops after the
// strike are BustN's heights one frame behind, to the last digit: sp_pikachu_lw_ground 436 .. 453, _air 470 .. 486).
static void node_keep(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = pdef(w, e);
    const Entity *o = article_owner(w, e);
    if (!d || d->art != S4ART_KAMINARI || !o || o->kind != SM_KIND_FIGHTER) return;
    Vec3 p = o->posture.pos;
    if (d->hold_joint >= 0) {
        Mat43 m[SM_MAX_BONES];
        u32 nb = sm4sh_pose_world(w, o, m);
        if ((u32)d->hold_joint < nb) p = v3(m[d->hold_joint].m[3][0], m[d->hold_joint].m[3][1], m[d->hold_joint].m[3][2]);
    }
    x->ifloat[1] = p.x, x->ifloat[2] = p.y;
}

// Pikachu's Thunder main (script_2317: the game script's flag 0x2100000D) makes the cloud: one at a time.
void sm4sh_artk_cloud_generate(World *w, Entity *owner, s32 def)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *a = &w->entities[i];
        if (sm4sh_is_weapon(a) && !sm4sh_cwext(a)->removed && world_entity(w, a->art.spawner) == owner && sm4sh_artk_is(pdef(w, a)) &&
            pdef(w, a)->art == S4ART_CLOUD)
            return;
    }
    Entity *e = spawn(w, owner, def);
    if (!e) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->situation = 0;   // (its first record reads the ground, 2 after: sp_pikachu_lw_ground 401 / 402)
    x->iint[9] = CLOUD_BOLTS;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y + CLOUD_DY, 0.0F);
    sm4sh_weapon_motion_start(w, e, 0);
}

static void bolt_generate(World *w, Entity *cloud)
{
    Entity *owner = article_owner(w, cloud);
    if (!owner || owner->kind != SM_KIND_FIGHTER || owner->game != SM_GAME_SM4SH) return;
    s32 def = def_of(w, owner, S4ART_KAMINARI);
    if (def < 0) return;
    Entity *e = spawn(w, owner, def);
    if (!e) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = 1;   // (the probe reads 1: its MSC turns it by its owner's facing, script_57, which the trace does not show)
    e->posture.facing = 1;
    e->posture.pos = e->posture.pos_prev = cloud->posture.pos;
    x->ifloat[0] = cloud->posture.pos.y;   // its unstopped bottom (its top is 40 over it)
    x->speed[1] = sm4sh_art_param(w, e, BOLT_SPEED);
    sm4sh_weapon_motion_start(w, e, 0);
    node_keep(w, e);
}

// --- act: the cloud's count, the bolt's frame ---
void sm4sh_artk_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = pdef(w, e);
    if (x->created || x->removed || !d) return;
    e->posture.pos_prev = e->posture.pos;
    if (d->art == S4ART_CLOUD) {
        // it goes when Pikachu leaves Thunder and its strike (the cloud's flag 8, set by his status end: sp_pikachu_lw_ground 487)
        const Entity *o = article_owner(w, e);
        s32 st = o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? sm4sh_cext(o)->status : -1;
        if (st != PIKA_ST_THUNDER && st != PIKA_ST_THUNDER_HIT) {
            x->removed = 1;
            return;
        }
        x->situation = 2;
        x->frame += 1.0F;
        x->status_frame += 1.0F;
        f32 gap = CLOUD_BOLT_GAP;
        s32 kd = o ? def_of(w, o, S4ART_KAMINARI) : -1;
        if (kd >= 0) {
            const Sm4shChar *ch = sm4sh_char(w, o);
            const Sm4shWeaponDef *bd = &ch->weapons[kd];
            if (bd->pgroup > 0 && (u32)bd->pgroup < ch->nvl && ch->vl[bd->pgroup].v) {
                f32 sp = ch->vl[bd->pgroup].v[BOLT_SPEED];
                if (sp != 0.0F) gap = CLOUD_BOLT_GAP / (sp < 0.0F ? -sp : sp);
            }
        }
        s32 since = (s32)x->frame - CLOUD_FIRST_BOLT, every = (s32)gap > 0 ? (s32)gap : 1;
        if (since >= 0 && x->iint[9] > 0 && since % every == 0) {
            x->iint[9]--;
            bolt_generate(w, e);
        }
        return;
    }
    // a bolt: its frame and game script (none once it struck: its boxes went with the strike)
    if (!x->sint[0]) sm4sh_weapon_advance(w, e);
    else x->frame += 1.0F, x->status_frame += 1.0F;
}

// The strike: Pikachu into SpecialLwHit, every bolt of his without its box from now
static void strike(World *w, Entity *o)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (!sm4sh_is_weapon(a) || sm4sh_wext(a)->removed || world_entity(w, a->art.spawner) != o) continue;
        const Sm4shWeaponDef *ad = pdef(w, a);
        if (!ad || ad->art != S4ART_KAMINARI) continue;
        sm4sh_wext(a)->sint[0] = 1;
        hitbox_clear_all(&a->hit);
    }
    sm4sh_change_status(w, o, PIKA_ST_THUNDER_HIT);
}

// The game's code changes his status from the bolt, outside his main: SpecialLwHit's game script counts from a frame before its motion (its box
// gone at the motion's frame 2, not 3: sp_pikachu_lw_ground 433 .. 434, _air 467 .. 468), as Ryu's specials' lead (sm4sh_game.c). Run once
// his main has set the motion, from the striking bolt's collide.
static void strike_lead(World *w, Entity *o)
{
    Sm4shExt *ox = sm4sh_ext(o);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, o, ox->motion);
    if (ox->status != PIKA_ST_THUNDER_HIT || !m || !m->game || ox->frame != 0.0F) return;
    f32 rate = ox->rate > 0.0F ? ox->rate : 1.0F;
    script_start(&o->scripts[0], m->game, rate, rate, false);
    script_step(w, o, &o->scripts[0], rate, 0.0F);
}

// --- move: the cloud stands; a bolt falls, meets Pikachu or the floor, and goes once its top is down ---
void sm4sh_artk_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = pdef(w, e);
    if (x->removed || !d || d->art != S4ART_KAMINARI) return;
    Entity *o = article_owner(w, e);
    bool mine = o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH;
    f32 sp = x->speed[1];
    Vec3 p0 = e->posture.pos;
    x->ifloat[0] += sp;
    f32 y = p0.y + sp;
    f32 hy;
    if (!x->sint[1] && sm4sh_weapon_floor_cross(w, (Vec2){ p0.x, p0.y }, (Vec2){ p0.x, y }, &hy)) y = hy, x->sint[1] = 1;   // (on the floor it stays)
    if (x->sint[1]) y = p0.y;
    if (mine && x->sint[0]) {   // struck: it stops at the node as his pose moves it (sp_pikachu_lw_ground 436 .. 445: 5.46 .. 8.80)
        if (y < x->ifloat[2]) y = x->ifloat[2];
    }
    e->posture.pos.y = y;
    e->kin.ch[KIN_SELF] = v3(0.0F, e->posture.pos.y - p0.y, 0.0F);
    if (mine && !x->sint[0] && sm4sh_cext(o)->status == PIKA_ST_THUNDER) {
        f32 dx = e->posture.pos.x - x->ifloat[1];
        if (dx < 0.0F) dx = -dx;
        if (dx <= BOLT_HALF_W && e->posture.pos.y - sm4sh_art_param(w, e, BOLT_PASS) <= x->ifloat[2]) strike(w, o), x->sint[2] = 1;
    }
    if (x->ifloat[0] + BOLT_LENGTH <= e->posture.pos.y) x->removed = 1;
}

// collide: nothing of the stage's (the bolt's floor is its move's); the made tick ends
void sm4sh_artk_collide(World *w, Entity *e)
{
    const Sm4shWeaponDef *d = pdef(w, e);
    if (d && d->art == S4ART_CLOUD && !sm4sh_wext(e)->created) {   // (gone on the tick his status leaves Thunder: after his main, sp_pikachu_lw_ground 487)
        const Entity *o = article_owner(w, e);
        s32 st = o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? sm4sh_cext(o)->status : -1;
        if (st != PIKA_ST_THUNDER && st != PIKA_ST_THUNDER_HIT) sm4sh_wext(e)->removed = 1;
    }
    if (sm4sh_wext(e)->sint[2]) {
        sm4sh_wext(e)->sint[2] = 0;
        Entity *o = article_owner(w, e);
        if (o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH) strike_lead(w, o);
    }
    node_keep(w, e);
    sm4sh_wext(e)->created = 0;
}

