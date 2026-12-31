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

bool sm4sh_artk_is(const Sm4shWeaponDef *d)
{
    return d && (d->art == S4ART_CLOUD || d->art == S4ART_KAMINARI || d->art == S4ART_JOLT || d->art == S4ART_JOLTG);
}
static bool is_jolt(const Sm4shWeaponDef *d) { return d && (d->art == S4ART_JOLT || d->art == S4ART_JOLTG); }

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

// --- Thunder Jolt (claims sm4sh.pikachu.jolt-*) ---
// SpecialN / SpecialAirN's GENERATE_ARTICLE(0) at frame 18 makes the ball (dengekidama, kind 20) in the air: a straight shot at 2.0 and 58 degrees
// under the facing (Pikachu's vl group 12, row 0: 4 its life 100, 5 the angle -58, 6 the speed 2), 6.5 ahead and 1 up of him times his size
// (sp_pikachu_n_air 430: 6.24, 0.96 off his place after the tick's move). Where it meets the stage it becomes the ball that runs along it (dengeki,
// kind 21, a new weapon id: 451): its root on the surface 2.01 out (the step's end brought onto it), its life 84 (column 7), its motion at 0.9 a
// frame (column 8). Made on the ground, the generate makes that one at once, 2.0 over his place (sp_pikachu_n_ground 418). Both read their life
// less 2 in their first record and count it down; at 0 they go (sp_kirby_copy_pikachu_b3 629 / 630).
// The running ball's model turns its ball (joint 2002, TamaKaitenN) half round over its root, 11 out (the motion's TamaN), in the plane of its
// surface: its box goes over the top and down again in front (sp_pikachu_n_ground 418 .. 433, within 0.01). Where that path crosses the stage
// (any line, 2.01 out) after the top, the root goes there and the motion starts again on the new surface's frame: a floor every 16 ticks, 21.87
// on (434, 450 ..); off FD's edge it turns on round the corner (frames to 16.2) and runs down the side and under the stage (sp_kirby_copy_pikachu_b3
// 580 .. 629). The ground flag reads on the first tick of each run on a floor. The game's own code (dengeki has no MSC of the run): fitted.
enum { JOLT_GX = 0, JOLT_GY = 1, JOLT_AX = 2, JOLT_AY = 3, JOLT_ALIFE = 4, JOLT_ANGLE = 5, JOLT_SPEED = 6, JOLT_GLIFE = 7, JOLT_GRATE = 8 };
#define JOLT_OFF 2.01F     // (its root's distance from the surface: 2.01 over FD's floor at 0)
#define JOLT_BALL 2002     // (the ball's joint: the box's)
#define JOLT_TOP 7.0F      // (no touch before the frame of the top: its first frames start on the surface)
#define JOLT_END 36.0F     // (its motion's last frame: no surface met by then, it goes)
// (the model's size: its ball 10.93 out of its root, not the motion's 11 at Pikachu's 0.96, nor at 1; Kirby's copy the same at his 0.96:
// sp_pikachu_n_ground 418 .. 433, sp_kirby_copy_pikachu_b3 548 .. 563, the runs 21.87 apart)
#define JOLT_SCALE 0.99405F

static f32 jolt_param(const World *w, const Entity *owner, CharId chr, u32 k)
{
    const Sm4shChar *ch = (const Sm4shChar *)world_char(w, chr);
    (void)owner;
    if (!ch || 12u >= ch->nvl || !ch->vl[12].v || k >= ch->vl[12].per) return 0.0F;
    return ch->vl[12].v[k];   // (row 0, Kirby's copy too: sp_kirby_copy_pikachu_b3's balls read life 84 and the same run)
}

static s32 def_in(const Sm4shChar *ch, u8 art)
{
    for (u32 i = 0; ch && i < ch->nweapons; i++)
        if (ch->weapons[i].art == art) return (s32)i;
    return -1;
}

static Entity *jolt_spawn(World *w, Entity *owner, CharId chr, s32 def, s8 lr)
{
    u32 *serial = sm4sh_weapon_serial(w);
    const Sm4shChar *ch = (const Sm4shChar *)world_char(w, chr);
    // (owner: Pikachu, or another game's fighter that reflected the air ball (no Smash 4 ext: the run takes the ball's move, jolt_run))
    const Sm4shExt *ox = owner->game == SM_GAME_SM4SH ? sm4sh_ext(owner) : NULL;
    Entity *e = article_spawn(w, &kSm4shGame, owner, ch->weapons[def].kind, (*serial)++, SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE);
    if (!e) return NULL;
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->magic = S4_WEAPON_MAGIC;
    x->def = (u8)def;
    x->chr = chr;
    x->lr = lr;
    x->situation = 2;
    x->prev_status = x->next_status = -1;
    x->atk_mul = 1.0F;
    x->move = ox ? ox->motion : 0;
    x->instance = ox ? ox->attack_instance : 0;
    x->gen_status = ox ? ox->status : -1;
    x->stuck_vic = -1;
    x->ifloat[0] = 0.0F, x->ifloat[1] = 1.0F;   // (its surface's normal: a floor's)
    e->posture.facing = lr;
    e->situation = SM_AIR;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    x->created = 1;
    return e;
}

// The running ball on a surface of normal n at root p (from the air ball `from`, or the generate)
static Entity *jolt_run(World *w, Entity *owner, CharId chr, s8 lr, Vec2 p, Vec2 n, const Entity *from)
{
    s32 def = def_in((const Sm4shChar *)world_char(w, chr), S4ART_JOLTG);
    if (def < 0) return NULL;
    Entity *e = jolt_spawn(w, owner, chr, def, lr);
    if (!e) return NULL;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (from) x->move = sm4sh_cwext(from)->move, x->instance = sm4sh_cwext(from)->instance;
    x->ifloat[0] = n.x, x->ifloat[1] = n.y;
    s32 life = (s32)jolt_param(w, owner, chr, JOLT_GLIFE);
    x->iint[3] = life, x->iint[4] = life - 2;
    e->posture.pos = e->posture.pos_prev = v3(p.x, p.y, 0.0F);
    sm4sh_weapon_motion_start(w, e, 0);
    f32 r = jolt_param(w, owner, chr, JOLT_GRATE);
    x->rate = r > 0.0F ? r : 1.0F;
    return e;
}

void sm4sh_artk_jolt_generate(World *w, Entity *owner, s32 def, CharId chr)
{
    s8 lr = (s8)(owner->posture.facing < 0 ? -1 : 1);
    f32 s0 = sm4sh_fp(w, owner, SM4SH_FP_SIZE);
    Vec2 o = { owner->posture.pos.x, owner->posture.pos.y };
    if (owner->situation == SM_GROUND) {
        jolt_run(w, owner, chr, lr, (Vec2){ o.x + jolt_param(w, owner, chr, JOLT_GX) * s0 * (f32)lr, o.y + 2.0F }, (Vec2){ 0.0F, 1.0F }, NULL);
        return;
    }
    Entity *e = jolt_spawn(w, owner, chr, def, lr);
    if (!e) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    s32 life = (s32)jolt_param(w, owner, chr, JOLT_ALIFE);
    x->iint[3] = life, x->iint[4] = life - 2;
    x->ifloat[2] = jolt_param(w, owner, chr, JOLT_AX) * s0 * (f32)lr, x->ifloat[3] = jolt_param(w, owner, chr, JOLT_AY) * s0;
    e->posture.pos = e->posture.pos_prev = v3(o.x + x->ifloat[2], o.y + x->ifloat[3], 0.0F);   // (again at his place after his move: jolt_move)
    f32 sn, cs, sp = jolt_param(w, owner, chr, JOLT_SPEED);
    sm4sh_sincos(jolt_param(w, owner, chr, JOLT_ANGLE) * 0.017453292F, &sn, &cs);
    x->speed[0] = sp * cs * (f32)lr, x->speed[1] = sp * sn;
    x->straight = 1;
    sm4sh_weapon_motion_start(w, e, 0);
}

void sm4sh_artk_jolt_base(const Entity *e, Mat43 *base)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    f32 lr = x->lr < 0 ? -1.0F : 1.0F, nx = x->ifloat[0], ny = x->ifloat[1], k = JOLT_SCALE;
    f32 tx = lr * ny, ty = -lr * nx;   // (along the surface, the facing's way)
    base->m[0][0] = 0.0F, base->m[0][1] = 0.0F, base->m[0][2] = -lr * k;
    base->m[1][0] = nx * k, base->m[1][1] = ny * k, base->m[1][2] = 0.0F;
    base->m[2][0] = tx * k, base->m[2][1] = ty * k, base->m[2][2] = 0.0F;
}

static void jolt_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (--x->iint[4] <= 0) {
        x->removed = 1;
        return;
    }
    if (x->situation == 0) x->situation = 2;   // (the ground flag of a run's first tick)
    sm4sh_weapon_advance(w, e);
}

static void jolt_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = pdef(w, e);
    if (x->removed) return;
    Entity *o = article_owner(w, e);
    if (!o) {
        x->removed = 1;
        return;
    }
    if (x->created) {   // (the air ball's first place is off his place after the tick's move: sp_pikachu_n_air 430, 0.96 over 35.505)
        if (d->art == S4ART_JOLT) e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + x->ifloat[2], o->posture.pos.y + x->ifloat[3], 0.0F);
        return;
    }
    if (d->art == S4ART_JOLT) {   // the air ball's flight, to the stage
        Vec2 a = { e->posture.pos.x, e->posture.pos.y }, b = { a.x + x->speed[0], a.y + x->speed[1] }, hit, n;
        if (sm4sh_weapon_offset_cross(w, a, b, JOLT_OFF, &hit, &n)) {
            f32 k = (b.x - hit.x) * n.x + (b.y - hit.y) * n.y;
            x->removed = 1;
            Entity *g = jolt_run(w, o, x->chr, x->lr, (Vec2){ b.x - n.x * k, b.y - n.y * k }, n, e);
            if (g) sm4sh_wext(g)->created = 0;   // (its record is this tick's: it runs from the next)
            return;
        }
        e->posture.pos.x = b.x, e->posture.pos.y = b.y;
        e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
        if (sm4sh_weapon_out_of_blast(w, b)) x->removed = 1;
        return;
    }
    // the running ball: its path this tick against the stage
    Vec2 p0, p1, hit, n;
    if (x->frame - x->rate >= JOLT_TOP && sm4sh_weapon_own_joint(w, e, JOLT_BALL, x->frame - x->rate, &p0) &&
        sm4sh_weapon_own_joint(w, e, JOLT_BALL, x->frame, &p1) && sm4sh_weapon_offset_cross(w, p0, p1, JOLT_OFF, &hit, &n)) {
        // the frame the ball's path meets it, halved down to (a floor: the half turn's end, 2 x 10.93 on, sp_pikachu_n_ground 434)
        f32 f0 = x->frame - x->rate, f1 = x->frame;
        for (int it = 0; it < 12; it++) {
            f32 fm = 0.5F * (f0 + f1);
            Vec2 pm, hm, nm;
            if (!sm4sh_weapon_own_joint(w, e, JOLT_BALL, fm, &pm)) break;
            if (sm4sh_weapon_offset_cross(w, p0, pm, JOLT_OFF, &hm, &nm)) f1 = fm, p1 = pm, hit = hm, n = nm;
            else f0 = fm, p0 = pm;
        }
        f32 k = (p1.x - hit.x) * n.x + (p1.y - hit.y) * n.y;
        e->posture.pos.x = p1.x - n.x * k, e->posture.pos.y = p1.y - n.y * k;
        x->ifloat[0] = n.x, x->ifloat[1] = n.y;
        x->frame = 0.0F;
        x->situation = n.y > 0.7F ? 0 : 2;
    } else if (x->frame >= JOLT_END || sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) {
        x->removed = 1;
    }
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
}

// --- act: the cloud's count, the bolt's frame ---
void sm4sh_artk_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = pdef(w, e);
    if (x->created || x->removed || !d) return;
    e->posture.pos_prev = e->posture.pos;
    if (is_jolt(d)) {
        jolt_act(w, e);
        return;
    }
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
    if (is_jolt(d)) {
        jolt_move(w, e);
        return;
    }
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

