// sm4sh_art_robin.c — the spent tome and Levin Sword Robin throws away (PT-S4-PIKAROBIN): items of the item module (item/book, the probe's kind 127;
// item/thundersword, 128), numbered as the items (1000 + n), with no box and no owner in the probe. His throw-away status 0x8C (his own file's,
// entered from Wait while his int 0x91 queues a spent one: sm4sh_msc_sys_s4x.c) makes it; everything after is the game's code, fitted to the Cemu
// recordings named at each rule (claim sm4sh.reflet.discard-item).
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

// Its states (the probe's item status): 2 held, 5 thrown, 7 its last frame but one, 6 its last; its motions (the trace's): 5 held, 2 thrown
enum { DIS_HELD = 2, DIS_THROWN = 5, DIS_FADE = 7, DIS_LAST = 6 };
enum { DIS_M_THROWN = 2, DIS_M_HELD = 5 };
enum { DIS_ITEM_ID0 = 1000, DIS_THROW_STATUS = 0x8C };
// Held: a path of its own over his throw's frames (its item motion; Robin's motion 0x11E has no animation), let go at frame 6, or when his throw is
// cut, from the path's place at that frame (z dropped). The tome's path, frames 0 .. 6, from his place facing right (sp_reflet_lw_empty 713 .. 719,
// s_empty 963 .. 969, to 1e-4); the sword's, frames 0 .. 4 (sp_reflet_sword_empty 1016 .. 1020: his up smash cut the throw at its frame 4).
// Its frames 5 and 6 are not recorded: the tome's, moved by the two paths' difference at frame 4 (Tier 4).
#define DIS_RELEASE_FRAME 6
static const f32 kTomePath[7][3] = {
    { -4.2514F, 10.1339F, 0.8285F }, { -5.2837F, 10.4611F, 0.9349F }, { -5.8240F, 11.7985F, 1.0761F }, { -6.6483F, 14.7451F, 1.1958F },
    { -6.8067F, 16.6735F, 2.2805F }, { -6.5211F, 17.3055F, 3.0343F }, { -5.7872F, 17.2257F, 4.4809F },
};
static const f32 kSwordPath[5][3] = {
    { -3.1651F, 12.8602F, -2.1745F }, { -2.2811F, 11.5297F, -1.7989F }, { -2.9114F, 13.0212F, -1.6902F }, { -3.8213F, 17.5627F, -0.1082F },
    { -6.5049F, 16.8230F, 3.1249F },
};
// Thrown: up and back at 2.065 along 80 degrees (0.3586, 2.0336), each tick its x 0.0025 nearer 0 and its y 0.074 less to a fall of 2.2, before
// the step (the first step from the release place (-0.3561, 1.9596): every recording); on the floor (its bottom 1.71 under it the tome's, 6.01 the
// sword's: sp_reflet_lw_empty 781, sword_empty 1080) both parts bounce at 0.68 (2.2 -> 1.496, x -0.2036 -> -0.1384); 30 ticks after the bounce
// state 7 for a tick, then 6, then it is gone (813, 1112).
#define DIS_VX 0.3586F
#define DIS_VY 2.0336F
#define DIS_BRAKE_X 0.0025F
#define DIS_GRAVITY 0.074F
#define DIS_FALL_MAX 2.2F
#define DIS_BOUNCE 0.68F
#define DIS_FADE_AFTER 30
#define DIS_TOME_BOTTOM 1.71F
#define DIS_SWORD_BOTTOM 6.01F

static bool is_sword(const Sm4shWeaponDef *d) { return d && d->kind == 128; }

bool sm4sh_artr_is(const Sm4shWeaponDef *d) { return d && d->art == S4ART_DISCARD; }

static void path_at(const Sm4shWeaponDef *d, s32 f, f32 out[3])
{
    if (f < 0) f = 0;
    if (f > DIS_RELEASE_FRAME) f = DIS_RELEASE_FRAME;
    if (!is_sword(d)) {
        memcpy(out, kTomePath[f], sizeof kTomePath[f]);
        return;
    }
    if (f <= 4) {
        memcpy(out, kSwordPath[f], sizeof kSwordPath[f]);
        return;
    }
    for (int k = 0; k < 3; k++) out[k] = kTomePath[f][k] + (kSwordPath[4][k] - kTomePath[4][k]);
}

static void place_held(Entity *e, const Entity *o, const Sm4shWeaponDef *d, s32 f)
{
    f32 p[3];
    path_at(d, f, p);
    f32 lr = (f32)(o->posture.facing < 0 ? -1 : 1);
    e->posture.pos = v3(o->posture.pos.x + p[0] * lr, o->posture.pos.y + p[1], p[2]);
}

// Robin's throw-away status begins: the spent one his queue names (its lowest bit: 0 .. 6 a tome, 7 the sword; his native 0x3EB) goes into his hand.
void sm4sh_artr_discard(World *w, Entity *owner, s32 bit)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    s32 kind = bit >= 7 ? 128 : 127, def = -1;
    for (u32 i = 0; ch && i < ch->nweapons; i++)
        if (ch->weapons[i].art == S4ART_DISCARD && ch->weapons[i].kind == kind) def = (s32)i;
    if (def < 0) return;
    u32 *serial = sm4sh_item_serial(w);
    Entity *e = article_spawn(w, &kSm4shGame, owner, kind, DIS_ITEM_ID0 + (*serial)++, 0);
    if (!e) return;
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->magic = S4_WEAPON_MAGIC;
    x->def = (u8)def;
    x->chr = owner->fighter.chr;
    x->lr = 1;   // (the probe reads 1)
    x->situation = 2;
    x->status = DIS_HELD;
    x->prev_status = x->next_status = -1;
    x->motion = DIS_M_HELD;
    x->rate = 1.0F;
    x->atk_mul = 1.0F;
    x->gen_status = DIS_THROW_STATUS;
    x->stuck_vic = -1;
    x->sint[0] = owner->posture.facing < 0 ? -1 : 1;   // the way he faced: it goes the other way
    e->posture.facing = 1;
    e->situation = SM_AIR;
    place_held(e, owner, &ch->weapons[def], 0);
    e->posture.pos_prev = e->posture.pos;
    x->created = 1;
}

static void release(Entity *e, const Sm4shWeaponDef *d, const Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (o) place_held(e, o, d, (s32)x->frame);
    e->posture.pos_prev = e->posture.pos;
    e->posture.pos.z = 0.0F;
    x->status = DIS_THROWN;
    x->motion = DIS_M_THROWN;
    x->frame = 0.0F;
    x->speed[0] = -DIS_VX * (f32)x->sint[0];
    x->speed[1] = DIS_VY;
    x->sint[3] = 0;   // (its ticks since the release: the drawn spin, sm4sh_artr_spin)
}

// Thrown, it tumbles end over end in the screen's plane, 20 degrees a tick from its held turn at the release, counter-clockwise seen from the camera
// thrown to the left (Robin facing right): read off Cemu's frames of sp_reflet_sword_empty (sidebyside 1020 .. 1060: the blade up at the release
// (1020), 170 degrees at 1024, 370 at 1034, 425 at 1037). Its model has no animation, so the game's code turns it; ours flew upright (the
// 2026-12-28 evening playtest's "when Robin loses his sword, it doesn't rotate"). Thrown to the right, mirrored (clockwise; not recorded). The
// tome does not tumble so: Cemu's frames of sp_reflet_lw_empty (722 .. 734) show its cover to the camera, swaying some 30 degrees either way,
// where ours shows its spine, a turn of its own not read (left as it was). Tier 3, claim sm4sh.reflet.discard-spin. Radians, about the camera's axis.
f32 sm4sh_artr_spin(const World *w, const Entity *e, f32 alpha)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    if (x->status == DIS_HELD || !is_sword(sm4sh_weapon_def(w, e))) return 0.0F;
    const f32 n = (f32)x->sint[3] + alpha;
    return n * 0.34906585F * (x->sint[0] < 0 ? -1.0F : 1.0F);
}

void sm4sh_artr_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (x->created || x->removed || !d) return;
    e->posture.pos_prev = e->posture.pos;
    switch (x->status) {
    case DIS_HELD: {
        const Entity *o = article_owner(w, e);
        x->frame += 1.0F;
        if (!o) {
            x->removed = 1;
            return;
        }
        if (x->frame >= (f32)DIS_RELEASE_FRAME) release(e, d, o);
        else place_held(e, o, d, (s32)x->frame);
        return;
    }
    case DIS_THROWN:
        x->frame += 1.0F;
        x->sint[3]++;
        if (x->sint[1] > 0 && ++x->sint[2] >= DIS_FADE_AFTER) x->status = DIS_FADE, x->frame = 0.0F;
        break;
    case DIS_FADE:
        x->status = DIS_LAST;
        x->sint[3]++;
        break;
    default:
        x->removed = 1;
        return;
    }
    // the flight (thrown, and on through its last two states)
    f32 vx = x->speed[0];
    vx = vx < 0.0F ? (vx + DIS_BRAKE_X > 0.0F ? 0.0F : vx + DIS_BRAKE_X) : (vx - DIS_BRAKE_X < 0.0F ? 0.0F : vx - DIS_BRAKE_X);
    f32 vy = x->speed[1] - DIS_GRAVITY;
    if (vy < -DIS_FALL_MAX) vy = -DIS_FALL_MAX;
    x->speed[0] = vx, x->speed[1] = vy;
}

void sm4sh_artr_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (x->removed || x->created || !d || x->status == DIS_HELD) return;
    if (x->status == DIS_THROWN && x->frame == 0.0F) return;   // (let go this tick: it stands at the release place)
    Vec3 p0 = e->posture.pos;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    f32 bdy = is_sword(d) ? DIS_SWORD_BOTTOM : DIS_TOME_BOTTOM, hy;
    if (x->speed[1] < 0.0F && sm4sh_weapon_floor_cross(w, (Vec2){ p0.x, p0.y - bdy }, (Vec2){ e->posture.pos.x, e->posture.pos.y - bdy }, &hy)) {
        e->posture.pos.y = hy + bdy;
        x->speed[0] *= DIS_BOUNCE;
        x->speed[1] = -x->speed[1] * DIS_BOUNCE;
        if (!x->sint[1]) x->sint[1] = 1, x->sint[2] = 0;
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

// Its throw cut before frame 6 (his status left 0x8C this tick): let go from the path's place of its frame (sp_reflet_sword_empty 1020, frame 4)
void sm4sh_artr_collide(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!x->removed && d && x->status == DIS_HELD) {
        const Entity *o = article_owner(w, e);
        if (!o || o->kind != SM_KIND_FIGHTER || sm4sh_cext(o)->status != DIS_THROW_STATUS) {
            if (o && !x->created) release(e, d, o);
            else if (!o) x->removed = 1;
        }
    }
    x->created = 0;
}
