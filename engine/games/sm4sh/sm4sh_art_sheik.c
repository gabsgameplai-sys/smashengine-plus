// sm4sh_art_sheik.c — Sheik's Burst Grenade (R7-S4-PEACHZELDA): an item of the item module (item/etc/explosionbomb, the probe's item kind 139),
// no MSC, as Peach's turnip (sm4sh_art_peach.c). Her side special's MSC makes it in her hand (ArticleModule 0x2728 (5): SpecialS's main,
// script_2320), throws it on the flag its game script raises at frame 11 (ItemModule 7 (angle 10, speed 1.5, ..): script_2321) and pulls it back
// when she goes on to SpecialSFire (ArticleModule 0x271A (5): 0x15B's init, script_2329), which bursts it. Everything below is the game's code,
// fitted to the Cemu recordings sp_sheik_s (a tap: the pull at the throw motion's end) and sp_sheik_s_hold (B held to 440: the pull at the
// release, the grenade on the floor then); claims sm4sh.sheik.grenade-*.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_msc.h"
#include "sm4sh_weapon.h"

// Its states (the probe's item status): 2 held, 5 thrown, 7 the burst; its motions (animcmd/item/explosionbomb/motion.bin): 31 held, 3 thrown (its
// game script's box: 1 damage at 57 degrees, size 0.9), 28 the hop off the wire's pull, 13 one tick between (its sound), 9 the explosion (its game
// script: the two pulling spheres from frame 0, gone at 18, the blast's two boxes at 21 and IT_REMOVE at 23; its sound and effect at 19)
enum { GR_HELD = 2, GR_THROWN = 5, GR_BURST = 7 };
enum { GR_M_THROW = 3, GR_M_EXPLODE = 9, GR_M_TURN = 13, GR_M_HOP = 28, GR_M_HELD = 31 };
#define GR_ARTICLE 5
// The flight (sp_sheik_s 411 .. 437): thrown at the call's speed along its angle, then before each step the sideways speed GR_BRAKE nearer 0 and
// GR_GRAVITY less up (412: (1.4722, 0.2105) = 1.5 at 10 degrees, less 0.005 and 0.05)
#define GR_BRAKE 0.005F
#define GR_GRAVITY 0.05F
// The pull: from the next tick the hop (GR_HOP_X back against its facing, GR_HOP_Y up, braked and falling as the flight) for GR_HOP_FRAMES
// frames (sp_sheik_s 439: (-0.195, 0.95); 438 .. 464), one tick of motion 13 still on the hop's rule (465), then the explosion's fall straight down
// (466: (0, -0.4)); on the floor it stands GR_REST over it, the tick after it turns up at GR_BOUNCE of the speed it came down with and the
// gravity (480: still, 481: +0.5 after -1.05; sp_sheik_s_hold 481 / 482: +0.475 after -1.0), and from the explosion's frame 18 (its
// IT_UNABLE_ENERGY_ALL) it stands still (484, _hold 486)
#define GR_HOP_X 0.2F
#define GR_HOP_Y 1.0F
#define GR_HOP_FRAMES 27.0F
#define GR_REST 0.71F   // (over the floor's line: 0.71 on Final Destination, whose fighters stand at 0.01)
#define GR_REST_TOL 0.001F   // (a step that ends a hair under the rest is not a touch: sp_sheik_s_hold 479 at 0.709993, the touch at 480)
#define GR_BOUNCE 0.5F
#define GR_STAND_FRAME 18.0F
#define GR_REMOVE_FRAME 23.0F
// Where the throw lets it go: the hand's place on the call's tick, in the stage's plane (sp_sheik_s 411: (-57.534, 13.797, 0) with Sheik at
// (-60, 0.01) facing right; the record before it held at (-57.382, 12.941, 4.232)). The sim's hand pose is not the game's (divergence
// sm4sh.sheik.grenade-hold): the throw starts from the game's place, as an offset from her (her SpecialS's frame 11 on the ground; the air
// special's is taken to be the same, unrecorded)
#define GR_THROW_DX 2.4664345F
#define GR_THROW_DY 13.7866719F

// sint[0]: the burst's phase (0 the hop, 1 the turn tick, 2 the fall); sint[2]: the pull
// asked this tick (it bursts after its step); sint[3]: the floor was touched on the last tick (the bounce this tick); iint[0]: standing (frame 18); iint[1]: the bounce's still tick
enum { GR_PH_HOP = 0, GR_PH_TURN = 1, GR_PH_FALL = 2 };

static Entity *owner_fighter(World *w, const Entity *e)
{
    Entity *o = article_owner(w, e);
    return o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? o : NULL;
}

static Entity *grenade_of(World *w, const Entity *owner, s32 status)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_SGRENADE && (status < 0 || sm4sh_cwext(e)->status == status)) return e;
    }
    return NULL;
}

static void grenade_state(World *w, Entity *e, s32 status, s32 motion)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->prev_status = x->status;
    x->status = status;
    x->status_frame = 0.0F;
    hitbox_clear_all(&e->hit);
    sm4sh_weapon_motion_start(w, e, motion);
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
}

static void grenade_motion(World *w, Entity *e, s32 motion)
{
    hitbox_clear_all(&e->hit);
    sm4sh_weapon_motion_start(w, e, motion);
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
}

// ArticleModule 0x2728 (5, ..): made in her right hand (sp_sheik_s 400: state 2, motion 31, id 1000 + n)
static void grenade_generate(World *w, Entity *owner, s32 def)
{
    if (grenade_of(w, owner, -1)) return;   // (one at a time: 0x2727 refuses a second while it is out)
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
    x->situation = 2;
    x->status = -1;
    x->next_status = -1;
    x->atk_mul = 1.0F;
    x->move = -2;       // (an item's hit: no staleness)
    x->stuck_vic = -1;
    e->posture.facing = x->lr;
    e->situation = SM_AIR;
    grenade_state(w, e, GR_HELD, GR_M_HELD);
    sm4sh_art_hold_place(w, e, owner);
    e->posture.pos_prev = e->posture.pos;
    x->created = 1;
}

// ItemModule 7 (angle in degrees, speed, ..): let go at the throw's place, flying from the next tick (sp_sheik_s 411 .. 412)
static bool grenade_throw(World *w, Entity *owner, f32 angle, f32 speed)
{
    Entity *e = grenade_of(w, owner, GR_HELD);
    if (!e) return false;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = (s8)owner->posture.facing;
    e->posture.facing = x->lr;
    f32 sn, cs;
    sm4sh_sincos(angle * 0.017453292F, &sn, &cs);
    x->speed[0] = speed * cs * (f32)x->lr;
    x->speed[1] = speed * sn;
    grenade_state(w, e, GR_THROWN, GR_M_THROW);
    // (the call comes from her status's main, after the grenade's move of the tick: placed here, and no move of it until the next tick)
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + GR_THROW_DX * (f32)x->lr, owner->posture.pos.y + GR_THROW_DY, 0.0F);
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    x->created = 1;
    return true;
}

// The game's floor under it: true with the height it stands at when its step ends under the rest (a step from above it)
static bool grenade_floor(World *w, Entity *e, f32 *rest)
{
    const Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    f32 fy = 0.0F;
    if (p1.y >= p0.y) return false;
    if (!sm4sh_weapon_floor_cross(w, (Vec2){ p0.x, p0.y - GR_REST + GR_REST_TOL }, (Vec2){ p1.x, p1.y - GR_REST + GR_REST_TOL }, &fy)) return false;
    *rest = fy + GR_REST;   // (fy: the crossing on the floor's line)
    return true;
}

// ArticleModule 0x271A (5): the pull. It bursts after its step of this tick (sp_sheik_s 438: the throw's step, then state 7 at frame 0)
static bool grenade_pull(World *w, Entity *owner)
{
    Entity *e = grenade_of(w, owner, GR_THROWN);
    if (!e) return grenade_of(w, owner, -1) != NULL;
    sm4sh_wext(e)->sint[2] = 1;
    return true;
}

bool sm4sh_artsg_sys(World *w, Entity *owner, u32 id, const u32 *a, u32 n, u32 *ret)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    if (!ch || !ch->base.name || strcmp(ch->base.name, "sheik") || n < 1) return false;
    s32 def = -1;
    for (u32 i = 0; i < ch->nweapons; i++)
        if (ch->weapons[i].art == S4ART_SGRENADE) def = (s32)i;
    if (def < 0) return false;
    if (id == 0x20 && a[0] == 0x2728 && n >= 2 && a[1] == GR_ARTICLE) {
        grenade_generate(w, owner, def);
        *ret = 1;
        return true;
    }
    if (id == 0x20 && a[0] == 0x271A && n >= 2 && a[1] == GR_ARTICLE) {
        *ret = grenade_pull(w, owner) ? 1u : 0u;
        return true;
    }
    if (id == 0x3E && a[0] == 7 && n >= 3 && grenade_of(w, owner, GR_HELD)) {
        f32 ang, spd;
        memcpy(&ang, &a[1], sizeof ang);
        memcpy(&spd, &a[2], sizeof spd);
        *ret = grenade_throw(w, owner, ang, spd) ? 1u : 0u;
        return true;
    }
    return false;
}

void sm4sh_artsg_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->created) return;
    e->posture.pos_prev = e->posture.pos;
    if (x->status == GR_HELD && !owner_fighter(w, e)) {   // (its owner gone: it goes with her)
        x->removed = 1;
        return;
    }
    if (x->status == GR_HELD) {   // (her special left before the throw: the game's item goes with the hand's status; not recorded, as a turnip's owner gone)
        const Entity *o = owner_fighter(w, e);
        const s32 st = sm4sh_cext(o)->status, first = sm4sh_char(w, o)->msc_first;
        if (st < first || st > first + 0x10) {
            x->removed = 1;
            return;
        }
    }
    if (x->status == GR_THROWN) {   // (her special cut before the pull: the wire goes, pulled as by the pull itself; Tier 4, not recorded)
        const Entity *o = owner_fighter(w, e);
        const s32 st = o ? sm4sh_cext(o)->status : -1, first = o ? sm4sh_char(w, o)->msc_first : 0;
        if (!o || st < first || st > first + 0x10) x->sint[2] = 1;
    }
    sm4sh_weapon_advance(w, e);
    if (x->status == GR_THROWN) {
        x->speed[0] = x->speed[0] > GR_BRAKE ? x->speed[0] - GR_BRAKE : x->speed[0] < -GR_BRAKE ? x->speed[0] + GR_BRAKE : 0.0F;
        x->speed[1] -= GR_GRAVITY;
        return;
    }
    if (x->status != GR_BURST) return;
    if (x->sint[0] == GR_PH_HOP && x->frame >= GR_HOP_FRAMES) {   // the hop's end: a tick of motion 13 on the hop's rule
        x->sint[0] = GR_PH_TURN;
        grenade_motion(w, e, GR_M_TURN);
    } else if (x->sint[0] == GR_PH_TURN) {   // the explosion: straight down from here
        x->sint[0] = GR_PH_FALL;
        grenade_motion(w, e, GR_M_EXPLODE);
        x->speed[0] = 0.0F;
    }
    if (x->sint[0] == GR_PH_FALL && x->frame >= GR_REMOVE_FRAME) {   // (the script's IT_REMOVE)
        x->removed = 1;
        return;
    }
    if (x->iint[0]) return;   // (standing)
    if (x->sint[3]) {   // the bounce: the speed turns up, the place stays this tick
        x->sint[3] = 0;
        x->speed[1] = -GR_BOUNCE * (x->speed[1] - GR_GRAVITY);
        x->iint[1] = 1;
        return;
    }
    x->speed[0] = x->speed[0] > GR_BRAKE ? x->speed[0] - GR_BRAKE : x->speed[0] < -GR_BRAKE ? x->speed[0] + GR_BRAKE : 0.0F;
    x->speed[1] -= GR_GRAVITY;
}

void sm4sh_artsg_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status == GR_HELD) {
        Entity *o = owner_fighter(w, e);
        if (o) sm4sh_art_hold_place(w, e, o);
        if (x->created) e->posture.pos_prev = e->posture.pos;
        return;
    }
    if (x->created) return;
    if (x->iint[1]) {   // (the bounce's tick: still)
        x->iint[1] = 0;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    if (x->iint[0]) {
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}

// The floor and the pull, after the step: on the floor it stands GR_REST over it (thrown or falling in the explosion); the pull bursts it
void sm4sh_artsg_collide(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status == GR_THROWN || (x->status == GR_BURST && x->sint[0] == GR_PH_FALL && !x->iint[0])) {
        f32 rest;
        if (!x->created && grenade_floor(w, e, &rest)) {
            e->posture.pos.y = rest;
            if (x->status == GR_BURST) x->sint[3] = 1;
            else x->speed[0] = x->speed[1] = 0.0F;   // (thrown: it lies where it fell until the pull; sp_sheik_s_hold 440 pulled on the touch's tick)
        }
    }
    if (x->status == GR_BURST && x->sint[0] == GR_PH_FALL && !x->iint[0] && x->frame >= GR_STAND_FRAME) {   // (IT_UNABLE_ENERGY_ALL)
        x->iint[0] = 1;
        x->speed[0] = x->speed[1] = 0.0F;
    }
    if (x->status == GR_THROWN && x->sint[2]) {   // the pull: the hop's speed from the next tick
        x->sint[2] = 0;
        x->sint[0] = GR_PH_HOP;
        x->sint[3] = x->iint[0] = x->iint[1] = 0;
        grenade_state(w, e, GR_BURST, GR_M_HOP);
        x->speed[0] = -GR_HOP_X * (f32)x->lr;
        x->speed[1] = GR_HOP_Y;
        return;
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
    x->created = 0;
}

// Its hits: the thrown box hits once (its records); nothing else of the game's (a hop off the fighter hit, Ultimate's) is recorded here
void sm4sh_artsg_resolve(World *w, Entity *e)
{
    (void)w;
    (void)e;
}

// Shown? The explosion is the effect alone: the model goes from the hop's end (motion 13 on; the game's draw of it is the effect's)
bool sm4sh_artsg_hidden(const Entity *e)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    return x->status == GR_BURST && x->sint[0] != GR_PH_HOP;
}
