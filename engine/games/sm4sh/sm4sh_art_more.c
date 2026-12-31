// sm4sh_art_more.c — articles the per-move audit (research/sm4sh/audit/moves-2026-12-20.md, "article not made") found asked for and not made,
// ported in task R6-S4-ARTS on the shared article machinery of sm4sh_weapon.c. Each runs its own MSC (fighter/<f>/script/msc/<w>/<w>.mscsb) and
// game scripts; what the MSC leaves to the game's code (where the article stands, how it flies) is fitted to the Cemu recordings named at each rule.
// The hooks are sm4sh_art_dhj.c's: sm4sh_artd_* forwards to sm4sh_artm_* for these.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"
#include "sm4sh_hit.h"
#include "sm_piece.h"
#include "sm4sh_msc_fx.h"

bool sm4sh_artm_is(const Sm4shWeaponDef *d)
{
    return d && (d->art == S4ART_ILLUSION || d->art == S4ART_CANNON || d->art == S4ART_BREATH || d->art == S4ART_YSTAR || d->art == S4ART_HYDRANT ||
                 d->art == S4ART_HWATER || d->art == S4ART_ASHOOTER || d->art == S4ART_HKNUCKLE || d->art == S4ART_GRENADE || d->art == S4ART_GBOMB || d->art == S4ART_HOOP ||
                 d->art == S4ART_PWATER);
}

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

static f32 asf_(u32 u)
{
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static Entity *owner_fighter(World *w, const Entity *e)
{
    Entity *o = article_owner(w, e);
    return o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? o : NULL;
}

// An effect the game's own code asks for an article (not its scripts): a presentation event on the article (sm4sh_msc_fx.h's S4_EV_CODE_FX), a
// follow of its joint or a place at a world point (joint S4CODE_JOINT_WORLD), offset and rotation (degrees) as the effect log gives them
static void art_code_fx(World *w, Entity *e, u32 verb, u32 id, s32 joint, Vec3 pos, Vec3 rot)
{
    u32 ev[12];
    memset(ev, 0, sizeof ev);
    const f32 one = 1.0F;
    ev[0] = verb, ev[1] = id, ev[2] = (u32)joint;
    memcpy(&ev[3], &pos.x, 4), memcpy(&ev[4], &pos.y, 4), memcpy(&ev[5], &pos.z, 4);
    memcpy(&ev[6], &rot.x, 4), memcpy(&ev[7], &rot.y, 4), memcpy(&ev[8], &rot.z, 4);
    memcpy(&ev[9], &one, 4);
    ev[11] = sm4sh_code_fx_handle(w->tick, entity_index(w, e));
    sim_emit(w, e, S4_EV_CODE_FX, ev, 12);
}

// --- Fox's Illusion and Falco's Falco Phantasm (illusion.mscsb, article 2; kinds 28 / 32; parameters vl group 20 / 19: 0 the hit copy's life 6,
// 1 the trail's life 3; claim sm4sh.fox.illusion) ---
// SpecialS's game script makes the article at its frames 1 and 3. The first is the copy with the box (status 0 on the ground, 1 in the air: motion
// 0 / 4, Hitbox 3 % 80 degrees on the ground), the second the trail behind it (status 2, motion 8, no box). Each stands where its owner stood a
// number of ticks before: the copy one tick (sp_fox_s_illusion 420 .. 424: 42.28, 73.60, 86.79 for Fox's 42.28 at 419, 73.60 at 420, 86.79 at
// 421), the trail three (422 / 423: 42.28, 73.60); Falco's the same (sp_falco_s_phantasm 417 .. 421). Its box sweeps from its last place to this
// one (the probe's sweep -31.32 at 421), and it hits on, no stop (hitlag_attacker 0). Its MSC counts its life down and removes it.
// The owner's places of the last three ticks are kept in instance floats 6 .. 11 (the MSC uses none of them).
#define ILL_HIST 6
#define ILL_TRAIL_STATUS 2

static void ill_push(Entity *e, const Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 *h = &x->ifloat[ILL_HIST];
    h[4] = h[2], h[5] = h[3];
    h[2] = h[0], h[3] = h[1];
    h[0] = o->posture.pos_prev.x, h[1] = o->posture.pos_prev.y;
}

static void ill_place(Entity *e, bool trail)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const f32 *h = &x->ifloat[ILL_HIST + (trail ? 4 : 0)];
    e->posture.pos.x = h[0];
    e->posture.pos.y = h[1];
}

// The owner's live copy (status 0 / 1) of this article, NULL none
static Entity *ill_copy(World *w, const Entity *owner, const Entity *self)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *v = &w->entities[i];
        if (v == self || !sm4sh_is_weapon(v) || sm4sh_wext(v)->removed || article_owner(w, v) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, v);
        if (d && d->art == S4ART_ILLUSION && sm4sh_wext(v)->status != ILL_TRAIL_STATUS) return v;
    }
    return NULL;
}

static void ill_generate(World *w, Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *c = owner ? ill_copy(w, owner, e) : NULL;
    if (c) memcpy(&x->ifloat[ILL_HIST], &sm4sh_wext(c)->ifloat[ILL_HIST], 6 * sizeof(f32));   // (the trail: the copy's places so far)
    else if (owner)
        for (int k = 0; k < 3; k++) x->ifloat[ILL_HIST + 2 * k] = owner->posture.pos_prev.x, x->ifloat[ILL_HIST + 2 * k + 1] = owner->posture.pos_prev.y;
    x->speed[0] = x->speed[1] = 0.0F;
    x->situation = 0;   // (the ground on its first record, the air after: 420 / 421)
}

// Its first status: the trail when the owner's copy stands, else the copy by the owner's situation
s32 sm4sh_artm_first(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d)
{
    if (d->art != S4ART_ILLUSION) return d->first_status;
    if (owner && ill_copy(w, owner, e)) {
        ill_push(e, owner);   // (one place newer than the copy's: sp_falco_s_phantasm 419, Falco's place at 416)
        ill_place(e, true);
        e->posture.pos_prev = e->posture.pos;
        return ILL_TRAIL_STATUS;
    }
    if (owner) ill_place(e, false), e->posture.pos_prev = e->posture.pos;
    return owner && owner->situation != SM_GROUND ? 1 : 0;
}

static void ill_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = owner_fighter(w, e);
    if (o) ill_push(e, o);
    ill_place(e, x->status == ILL_TRAIL_STATUS);
    x->situation = 2;
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
}

// --- Bowser Jr.'s Clown Cannon ball (cannonball.mscsb, article 3, kind 308; parameters vl group 17, the variant's row: 0 the speed 1.3, 2 / 3 the
// power at no charge / a full one 8.5 / 20, 4 the ticks before it falls 43, 5 its power then 0.7, 6 the gravity 0.08, 7 the fall limit 1.5, 8 the
// bounce's speed kept 0.5, 9 the speed back off a hit 0.3, 10 the hop 1, 11 its life 180; claim sm4sh.koopajr.cannon) ---
// Made 8.8276 ahead of and 7.8904 above Bowser Jr. as he fires (sp_koopajr_n_cannon 442: (12.2251, 7.9004) by his (3.3975, 0.01)), shown there
// unmoved, then straight at column 0 along his facing (kinetic type 0x20). Its box is 1 % and its MSC sets the attack's power (AttackModule
// 0x271F) from the charge (its instance float 1): 8.5 tapped, which the hit deals and its knockback takes (Fox 8.925 = 8.5 x 1.05, knockback 60.84
// at 474). A hit puts it in status 1 on that tick (the game's code), bouncing off (kinetic type 0x21): column 9 back, column 10 up, the gravity a
// tick before each step (475: +0.92); on the floor its ground point is 4 under it (502: 4.01 over FD's 0.01) and its main hops it again with the
// speed back times column 8 (-0.15); the second floor touch removes it.
enum { CB_SPEED = 0, CB_POW0 = 2, CB_POW1 = 3, CB_GRAV = 6, CB_FALL_MAX = 7, CB_BOUNCE_KEEP = 8, CB_BACK = 9, CB_HOP = 10 };
#define CB_DX 8.8276F
#define CB_DY 7.8904F
#define CB_GROUND_DY 4.0F
#define CB_KIN_FLY 0x20
#define CB_KIN_HOP 0x21

static void cb_generate(World *w, Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)w;
    if (owner) {
        x->lr = (s8)owner->posture.facing;
        e->posture.facing = x->lr;
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + CB_DX * (f32)x->lr, owner->posture.pos.y + CB_DY, owner->posture.pos.z);
    }
    x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
    x->situation = 2;
}

static void cb_kinetic(World *w, Entity *e, s32 kin)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (kin == CB_KIN_FLY) {
        x->speed[0] = sm4sh_art_param(w, e, CB_SPEED) * (f32)x->lr;
        x->speed[1] = x->accel[1] = 0.0F;
    } else if (kin == CB_KIN_HOP) {
        x->speed[0] = x->situation == 0 ? x->speed[0] * sm4sh_art_param(w, e, CB_BOUNCE_KEEP) : -sm4sh_art_param(w, e, CB_BACK) * (f32)x->lr;
        x->speed[1] = sm4sh_art_param(w, e, CB_HOP);
        x->accel[1] = -sm4sh_art_param(w, e, CB_GRAV);
    }
}

static void cb_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->accel[1] != 0.0F) {
        x->speed[1] += x->accel[1];
        f32 lim = sm4sh_art_param(w, e, CB_FALL_MAX);
        if (x->speed[1] < -lim) x->speed[1] = -lim;
    }
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->situation = 2;
}

// Its touches this tick for its MSC (GroundModule 0x1A 0x16 the floor, 0x17 a wall): the floor under its ground point stops its fall there
static void cb_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->touch = 0;
    f32 hy;
    // (the ground point 4 under it, touching within 0.02 as it stands 0.01 over the floor: 525 4.93 -> 526 4.01, touched and gone)
    Vec2 a = { e->posture.pos_prev.x, e->posture.pos_prev.y - CB_GROUND_DY - 0.02F }, b = { e->posture.pos.x, e->posture.pos.y - CB_GROUND_DY - 0.02F };
    if (x->speed[1] <= 0.0F && sm4sh_weapon_floor_cross(w, a, b, &hy)) {
        e->posture.pos.y = hy + CB_GROUND_DY + 0.01F;   // (0.01 over the floor, as fighters stand: 502 4.01)
        x->speed[1] = 0.0F;
        x->touch |= 8;
        x->situation = 0;
    }
    u8 t = sm4sh_weapon_stage_touch(w, e);
    if (t & 6) x->touch |= t & 6;
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

static bool cb_sys(World *w, Entity *e, u32 id, u32 sel, const u32 *a, u32 n, u32 *ret)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    switch (SYS(id, sel)) {
    case SYS(0x1A, 0x16): *ret = (x->touch & 8) != 0; return true;   // the floor touched
    case SYS(0x1A, 0x17): *ret = (x->touch & 6) != 0; return true;   // a wall touched
    // AttackModule 0x271F (power): its box's damage, the knockback's too (the box's own is 1); 0x2728 (its fall's power, column 5): the same
    case SYS(0x2E, 0x271F): case SYS(0x2E, 0x2728): if (n >= 2) x->atk_pow = asf_(a[1]); *ret = 1; return true;
    case SYS(0x2E, 0): *ret = 1; return true;   // (its attack on: 1 through its flight, sp_koopajr_n_cannon 443 .. 473)
    // KineticModule 0xB 2 (energy on): the gravity, from its fall's tick
    case SYS(0x10, 0xB): if (n >= 2 && a[1] == 2) x->accel[1] = -sm4sh_art_param(w, e, CB_GRAV); *ret = 1; return true;
    // (its rotation 0x27 0xA, the hop's and the end's effects and sounds 0x0D 0x2710 / 0x1E 0x2710 / 0x21 0x3E8 / 0x1C: presentation)
    case SYS(0x27, 0xA): case SYS(0x0D, 0x2710): case SYS(0x1E, 0x2710): case SYS(0x21, 0x3E8): *ret = 0; return true;
    default: return false;
    }
}

// A hit: on into status 1 on that tick, no stop, its instance flag 5 set as a wall's touch sets it (so its bounce's main doesn't count a
// floor bounce: the first floor touch hops it, sp_koopajr_n_cannon 474 `16: 10 20000005 -> 1`, 502)
static bool cb_resolve(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 0) return true;
    x->iflag |= 1u << 5;
    sm4sh_art_set_status(w, e, 1);   // (and its main there, reading the change: no life taken, 474 146, 475 145)
    return true;
}

// --- Bowser's Fire Breath flame (breath.mscsb, article 0, kind 95; parameters vl group 16 row 0: 1 its life 12, 2 its attack's 12, 3 / 4 the
// speed's ends 3.5 / 4; claim sm4sh.koopa.breath) ---
// His MSC makes one every 7 ticks of the hold (sys 0x20 0x2710). The game's code places it at his joint 21 (the pose's 22nd bone: 6.174, 7.071 in
// its frame; within 0.001 on the seven flames of sp_koopa_n_breath) and gives it three instance floats: 1 his float 0x2F (the breath's strength,
// 1.1965 falling 0.0245 a flame), 2 his float 0x30 (1.695), 3 the angle (radians). Its MSC's first main draws the speed: (column 3 + rand(10) / 10
// x (column 4 - column 3)) x float 1, along float 3 times the facing. The angle is not the joint's (it turns 3.5 degrees over the flames, the angles
// 25): 330 degrees (his SpecialN row's column 17) give or take 12.5, drawn here from the sim's own numbers (the game's draw is its code's: 341.2,
// 339.8, 342.5, 317.8, 327.1, 337.1, 321.9 recorded). Shown unmoved on the tick it is made, then straight on. On the floor (its ground point
// taken 4.4 under it: the game's grows with the flame, 3.7 .. 5.6 recorded) it turns up (br_contact; the game turns it on along the floor for a
// few more ticks, 0.6 degrees a tick: divergence sm4sh.koopa.breath-floor).
#define BR_JOINT 21
#define BR_OFF_X 6.174F
#define BR_OFF_Y 7.071F
#define BR_ANGLE 330.0F
#define BR_SPREAD 12.5F
#define BR_GROUND_DY 4.4F
#define BR_FLOOR_ANGLE (20.3F * (3.14159265F / 180.0F))

// Charizard's Flamethrower flame (his breath.mscsb, article 0, kind 221; parameters vl group 19 row 0: 1 its life 15, 2 its attack's life 14, 3 / 4
// the speed's ends 2.8 / 4.3; claim sm4sh.lizardon.flame): his MSC makes one with ArticleModule 0x2718 whenever the game's code raises his flag
// 0x21000010, every column 14 (7) ticks of the loop from its second tick (sm4sh_msc_sys_s4x.c). Its MSC sets no speed: the game's code gives it
// (column 3 + rand x (column 4 - column 3)) x his fuel 0x30 (its float 1) along about column 17 (330) degrees, give or take column 18 (12)
// (sp_lizardon_n_flame: speeds 3.054 .. 3.996 at -20.2 .. -39.2 degrees from fuels 0.997 .. 0.878; the angle's and the speed's draws are the
// game's code's, the sim draws its own). It starts at his joint LZ_JOINT, offset in its frame (7.589, 4.566), fitted on the eight flames of the recording within 0.013.
#define LZ_JOINT 21
#define LZ_OFF_X 7.589F
#define LZ_OFF_Y 4.566F
static void lz_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shChar *ch = sm4sh_char(w, owner);
    x->lr = (s8)owner->posture.facing;
    e->posture.facing = x->lr;
    x->ifloat[1] = sm4sh_work_float(w, owner, 0x30);
    x->ifloat[2] = sm4sh_work_float(w, owner, 0x31);
    const f32 ang = sm4sh_vl(w, owner, ch, 12, 17), spread = sm4sh_vl(w, owner, ch, 12, 18);
    u32 r = rng_gameplay(w, entity_index(w, e), "breath_angle", 1u << 16);
    f32 deg = ang - spread + 2.0F * spread * ((f32)r * (1.0F / 65536.0F));
    x->ifloat[3] = deg * (3.14159265F / 180.0F);
    const f32 lo = d->pgroup >= 0 ? sm4sh_vl(w, owner, ch, (u32)d->pgroup, 3) : 2.8F, hi = d->pgroup >= 0 ? sm4sh_vl(w, owner, ch, (u32)d->pgroup, 4) : 4.3F;
    u32 rs = rng_gameplay(w, entity_index(w, e), "breath_speed", 1u << 16);
    const f32 sp = (lo + (hi - lo) * ((f32)rs * (1.0F / 65536.0F))) * x->ifloat[1];
    f32 sn, cs;
    sm4sh_sincos(x->ifloat[3], &sn, &cs);
    Vec3 p = v3(owner->posture.pos.x + 9.0F * (f32)x->lr, owner->posture.pos.y + 10.9F, owner->posture.pos.z);
    Mat43 m[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world(w, owner, m);
    if (LZ_JOINT < nb) {
        const Mat43 *j = &m[LZ_JOINT];
        p = v3(j->m[3][0] + LZ_OFF_X * j->m[0][0] + LZ_OFF_Y * j->m[1][0], j->m[3][1] + LZ_OFF_X * j->m[0][1] + LZ_OFF_Y * j->m[1][1], owner->posture.pos.z);
    }
    e->posture.pos = e->posture.pos_prev = p;
    x->speed[0] = sp * cs * (f32)x->lr;
    x->speed[1] = sp * sn;
    x->accel[0] = x->accel[1] = 0.0F;
    x->situation = 2;
}

static void br_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (!owner) return;
    if (!strcmp(sm4sh_char(w, owner)->base.name, "lizardon")) {
        lz_generate(w, e, owner, d);
        return;
    }
    x->lr = (s8)owner->posture.facing;
    e->posture.facing = x->lr;
    x->ifloat[1] = sm4sh_work_float(w, owner, 0x2F);
    x->ifloat[2] = sm4sh_work_float(w, owner, 0x30);
    u32 r = rng_gameplay(w, entity_index(w, e), "breath_angle", 1u << 16);
    f32 deg = BR_ANGLE - BR_SPREAD + 2.0F * BR_SPREAD * ((f32)r * (1.0F / 65536.0F));
    x->ifloat[3] = deg * (3.14159265F / 180.0F);
    Vec3 p = v3(owner->posture.pos.x + 12.0F * (f32)x->lr, owner->posture.pos.y + 8.8F, owner->posture.pos.z);
    Mat43 m[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world(w, owner, m);
    if (BR_JOINT < nb) {
        const Mat43 *j = &m[BR_JOINT];
        p = v3(j->m[3][0] + BR_OFF_X * j->m[0][0] + BR_OFF_Y * j->m[1][0], j->m[3][1] + BR_OFF_X * j->m[0][1] + BR_OFF_Y * j->m[1][1], owner->posture.pos.z);
    }
    e->posture.pos = e->posture.pos_prev = p;
    x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
    x->situation = 2;
}

static void br_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)w;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}

// (Charizard's flame's ground point is 3.0 under it, and it turns up from the floor's touch: sp_lizardon_n_flame 475 / 476, 3.565 -> 3.02 on FD's
// 0.01, then (2.97, 0.71) as Bowser's turn)
#define LZ_GROUND_DY 3.01F
static void br_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    const bool lz = d && d->kind == 221;
    const f32 gdy = lz ? LZ_GROUND_DY : BR_GROUND_DY;
    x->touch = 0;
    f32 hy;
    Vec2 a = { e->posture.pos_prev.x, e->posture.pos_prev.y - gdy }, b = { e->posture.pos.x, e->posture.pos.y - gdy };
    if (x->speed[1] < 0.0F && sm4sh_weapon_floor_cross(w, a, b, &hy)) {
        // off the floor along 20.3 degrees + a third of the angle it came in at (the speed kept; fitted on the seven recorded flames within
        // 0.4 degrees: -18.8 -> 14.1, -42.2 -> 6.4, -32.9 -> 9.0), from where it was
        f32 sp = sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]);
        f32 in = sm4sh_atan2(x->speed[1], x->speed[0] * (f32)x->lr), sn, cs;
        sm4sh_sincos(BR_FLOOR_ANGLE + in * (1.0F / 3.0F), &sn, &cs);
        x->speed[0] = sp * cs * (f32)x->lr;
        x->speed[1] = sp * sn;
        e->posture.pos.y = lz ? hy + gdy : e->posture.pos_prev.y + x->speed[1];
        x->touch |= 8;
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

static bool br_sys(World *w, Entity *e, u32 id, u32 sel, const u32 *a, u32 n, u32 *ret)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)w;
    switch (SYS(id, sel)) {
    case SYS(0x11, 0): case SYS(0x11, 1): *ret = 0; memcpy(ret, &x->speed[sel], sizeof *ret); return true;   // (axis, energy 1): its speed
    case SYS(0x1A, 0x2722): *ret = (x->touch & 8) != 0; return true;   // the floor touched (its bounce: br_contact)
    case SYS(0x21, 0xA): *ret = 0; return true;   // (the game's turn along the floor: br_contact's mirror)
    case SYS(0x2E, 0x2719): hitbox_clear_all(&e->hit); *ret = 0; return true;   // its attack's life out
    case SYS(0x21, 9): x->removed = 1; *ret = 0; return true;   // its life out
    case SYS(0x10, 0x11): if (n >= 4) memcpy(&x->speed[0], &a[2], sizeof(f32)), memcpy(&x->speed[1], &a[3], sizeof(f32)); *ret = 1; return true;   // its speed (energy, x, y)
    case SYS(0x10, 0xB): *ret = 1; return true;   // (its energy on: the speed its first main sets)
    // (its rotation along the speed 0x14 4, its growing scale 0x14 0x2713 (0.2 up to float 2; its box stays 4) and the end's effect: presentation)
    case SYS(0x14, 4): case SYS(0x14, 0x2713): case SYS(0x1C, 0x2D): *ret = 0; return true;
    default: (void)a, (void)n; return false;
    }
}

// --- Yoshi's Yoshi Bomb stars (star.mscsb, article 0, kind 53; claim sm4sh.yoshi.bomb-stars) ---
// The landing's MSC makes two on one tick (sys 0x20 0x2710 (0) twice); the game's code sets them off 8 ahead and 8 behind him, 4 up, each
// flying out its way at 0.6 a tick and up at 2, falling 0.2 a tick (sp_yoshi_lw_stars 405: 50.98 / 34.98 by his 42.98; 406: 1.8, 407: 1.6 ..).
// Their motion's script gives the box (4 % from frame 2 to 12) and the flag 0x21000000 at 17 that their MSC removes them on.
#define YS_DX 8.0F
#define YS_DY 4.0F
#define YS_VX 0.6F
#define YS_VY 2.0F
#define YS_GRAV 0.2F

static void ys_generate(World *w, Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (!owner) return;
    s8 side = (s8)owner->posture.facing;
    for (s32 i = 0; i < w->nentities; i++) {   // (the second of the tick's pair goes the other way)
        Entity *o = &w->entities[i];
        if (o == e || !sm4sh_is_weapon(o) || sm4sh_cwext(o)->removed || world_entity(w, o->art.spawner) != owner) continue;
        const Sm4shWeaponDef *od = sm4sh_weapon_def(w, o);
        if (od && od->art == S4ART_YSTAR && sm4sh_cwext(o)->created && sm4sh_cwext(o)->lr == side) side = (s8)-side;
    }
    x->lr = side;
    e->posture.facing = side;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + YS_DX * (f32)side, owner->posture.pos.y + YS_DY, owner->posture.pos.z);
    x->speed[0] = YS_VX * (f32)side;
    x->speed[1] = YS_VY;
    x->accel[0] = 0.0F;
    x->accel[1] = 0.0F;
    x->situation = 2;
}

static void ys_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)w;
    x->speed[1] -= YS_GRAV;   // (shown where it is made on that tick; each move falls first: 405 2.0, 406 1.8)
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}


// --- Pac-Man's Fire Hydrant (firehydrant.mscsb, article 2, kind 301; parameters vl group 57 row 0) and its water (firehydrantwater.mscsb, kind 302;
// vl group 59 row 0; claims sm4sh.pacman.hydrant-*; task R7-S4-ARTS2) ---
// SpecialLw's GENERATE_ARTICLE(2) makes it at his place (sp_pacman_lw 388: (-60, 14.17), his own). Its MSC: status 0 (made) to 2 (the fall, kinetic
// type 0x22: the first step column 2 + column 3 down, then column 3 more a tick to column 4: -2.1, -2.2 .. -2.6, sp_pacman_lw 389 .. 394), its box
// the fall motion's game script (9 %, radius 5, 6 up); on the floor (its ground point its place: 0.01 over FD's 0.01, 395) status 1, standing, where it
// is a floor 13.01 high (Pac-Man stands on it at 13.02, 407) and its main counts its int 9 down from column 7 (90) to its shot: its own article 0, the
// water (sys 0x20 0x2710), 14 over it going up (a chance of 80 in 100: the game's code, sys 0x21 0x3EA, sets its flag 0xF) or one to each side
// 5 off and 7.5 up (flag 0xE marks the second), at column 0 of the water's group a tick (1.35); then every column 8 (120) ticks, column 6 (2) shots.
// Its life (int 4) from column 0 (400); at 0 its status 3 removes it.
// Struck (claim sm4sh.pacman.hydrant-struck): standing or falling it is a target of the fighters' boxes (hy_target_*); a hit stops it for the hit's
// hitlag (the attacker's: Fox's dash attack 7, sp_pacman_lw_struck 421 .. 427, its frame and life held) and counts the hit's damage against its
// column 22 (13, its int 8: status 1's init). The hit that reaches it launches it: status 4 (the game's code, after its main that tick), Fox's
// own from then on (its hits are his: it hits Pac-Man, sp_pacman_lw_smash 492), kinetic 0x20: out and up by the launching box (hy_launch),
// its gravity column 3 to column 4 (3.2) down; its MSC turns it a tick by its float 3, from column 27
// (7) to column 26 (18) by the launching hit's damage from column 29 (0) to column 28 (20) (15.085 for 14.7, both recordings), bounces off the
// floor at column 30 (0.86) of its speed for column 32 (4) bounces, and goes with its life (column 23, 150) or out of the blast zone. Its hit
// stops it for its hitlag (493 .. 501). Who stands on it loses his floor at the launch, in his stop too (claim sm4sh.damage.stop-miss-foot); launched it
// still pushes fighters (sm4sh_artm_push_body).
enum { HY_ST_STAND = 1, HY_ST_FALL = 2, HY_ST_END = 3, HY_ST_SMASH = 4, HY_ST_SLIDE = 5, HY_ST_SLIDE2 = 6, HY_KIN_FALL = 0x22, HY_KIN_SMASH = 0x20 };
enum { HY_COL_LIFE = 0, HY_COL_FALL0 = 2, HY_COL_GRAV = 3, HY_COL_FALL_MAX = 4, HY_COL_UP_RATIO = 9, HY_COL_SMASH_VY = 25, HY_COL_ROT_MAX = 26,
       HY_COL_ROT_MIN = 27, HY_COL_POW_MAX = 28, HY_COL_POW_MIN = 29, HY_COL_REFLECT = 30 };
#define HY_HP_INT 8                   // (its int 8: its hit points, column 22, set by status 1's init)
#define HY_DMG_F 8                    // (instance float 8, unused by its MSC: the damage it took; 9 the launch's speed out, signed)
#define HY_LAUNCH_F 9
#define HY_RAW_F 10                   // (instance float 10: the hits' damage as their boxes give it, unstaled: the launch's percent; 11 the launch's speed up)
#define HY_LAUNCH_Y_F 11
#define HY_ROT_F 3                    // (its MSC's float 3: its turn a tick in status 4; float 2 the turn so far)
#define HY_HURT_LO 2.0F               // its damage shape: a capsule up its body, its floor's half width round (Tier 4: the recorded hits meet it with
#define HY_HURT_HI 11.0F              // Fox's dash attack 2.9 and his forward smash 1.5 off its side; the game's own shape is not in its parameters)
#define HY_WATER_ARTICLE 42           // (the sim's number for the hydrant's article 0: sm4sh_match.c)
#define HY_TOP 13.01F                 // its floor's height over its place (the fighter on it stands at 13.0203: sp_pacman_lw 407; Ultimate's the same)
#define HY_HALF_W 4.0F                // its floor's half width (Ultimate's map_collision_firehydrant half_width 4: not in Smash 4's parameters)
#define HY_WATER_UP 14.0F             // the water's place over it: up (its MSC's float 0x12), out (0x10 to the side, 0x11 up)
#define HY_WATER_OUT_X 5.0F
#define HY_WATER_OUT_Y 7.5F
#define HY_IF_UP 0xF                  // (its MSC's instance flags: 0xF the shot goes up, 0xE the second of two out)
#define HY_IF_SECOND 0xE
#define HW_IF_UP 4                    // (the water's instance flag 4: going up, its motion 4; out to a side its motion 0)

static void hy_generate(World *w, Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (owner) {
        x->lr = (s8)owner->posture.facing;
        e->posture.facing = x->lr;
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    }
    x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
    x->iint[3] = x->iint[4] = (s32)sm4sh_art_param(w, e, HY_COL_LIFE);
    x->situation = 2;
}

static void hy_kinetic(World *w, Entity *e, s32 kin)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (kin == HY_KIN_FALL) {
        x->speed[0] = 0.0F;
        x->speed[1] = -sm4sh_art_param(w, e, HY_COL_FALL0);
        x->accel[1] = -sm4sh_art_param(w, e, HY_COL_GRAV);
    } else if (kin == HY_KIN_SMASH) {   // (launched: hy_target_hit stored the speed out)
        x->speed[0] = x->ifloat[HY_LAUNCH_F];
        x->speed[1] = x->ifloat[HY_LAUNCH_Y_F];
        x->accel[0] = 0.0F;
        x->accel[1] = -sm4sh_art_param(w, e, HY_COL_GRAV);
    } else {
        x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
    }
}

// The floor it is while it stands: a runtime piece (sm_piece.h) owned by it, found by its owner index and serial
static s32 hy_piece(const World *w, const Entity *e)
{
    s32 me = entity_index(w, e);
    for (s32 i = 0; i < SM_MAX_PIECES; i++) {
        const Piece *p = piece_atc(w, i);
        if (p && p->game == SM_GAME_SM4SH && p->owner == me && p->owner_serial == e->link.serial) return i;
    }
    return -1;
}

static void hy_floor(World *w, Entity *e, bool on)
{
    s32 slot = hy_piece(w, e);
    if (on && slot < 0) {
        PieceDesc pd;
        memset(&pd, 0, sizeof pd);
        pd.pos = (Vec2){ e->posture.pos.x, e->posture.pos.y - 0.01F };
        pd.size = (Vec2){ 2.0F * HY_HALF_W, HY_TOP };
        pd.kind = (u16)S4ART_HYDRANT;
        piece_spawn(w, entity_index(w, e), SM_GAME_SM4SH, &pd);
    } else if (!on && slot >= 0) {
        piece_destroy(w, slot);
    }
}

static void hy_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)w;
    if (x->kin == HY_KIN_FALL || x->kin == HY_KIN_SMASH) {
        x->speed[1] += x->accel[1];
        f32 lim = sm4sh_art_param(w, e, HY_COL_FALL_MAX);
        if (x->speed[1] < -lim) x->speed[1] = -lim;
    }
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    hy_floor(w, e, x->status == HY_ST_STAND && !x->removed);
}

// Its fall onto a floor: its place 0.01 over it (sp_pacman_lw 395: 0.01 on FD's 0.01), on the ground for its MSC (its situation, the global its
// fall's main reads)
static void hy_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->touch = 0;
    f32 hy;
    Vec2 a = { e->posture.pos_prev.x, e->posture.pos_prev.y + 0.02F }, b = { e->posture.pos.x, e->posture.pos.y - 0.02F };
    if (x->speed[1] <= 0.0F && x->status == HY_ST_FALL && sm4sh_weapon_floor_cross(w, a, b, &hy)) {
        e->posture.pos.y = hy + 0.01F;
        x->speed[1] = 0.0F;
        x->touch |= 8;
        x->situation = 0;
    }
    if (x->status == HY_ST_SMASH) {   // launched: its touches for its bounce (its MSC's script_67 reads them; 8 the floor, 2 / 4 the walls, 1 the ceiling)
        x->situation = 2;
        // (a floor crossed going down is its bounce's touch; its place is not put back on the floor: it bounces from under it, sp_pacman_lw_usmash
        // 536 -1.097 then 0.886, 586 -1.777 then -0.142; on the ground while its middle is over a floor and its place under it, 587)
        if (x->speed[1] <= 0.0F && sm4sh_weapon_floor_cross(w, a, b, &hy)) x->touch |= 8;
        const Vec2 g0 = { e->posture.pos.x, e->posture.pos.y + 0.5F * HY_TOP }, g1 = { e->posture.pos.x, e->posture.pos.y };
        if ((x->touch & 8) || sm4sh_weapon_floor_cross(w, g0, g1, &hy)) x->situation = 0;
        f32 hx, hy2, nx, ny;
        const Vec2 m0 = { e->posture.pos_prev.x, e->posture.pos_prev.y + 0.5F * HY_TOP }, m1 = { e->posture.pos.x, e->posture.pos.y + 0.5F * HY_TOP };
        if (sm4sh_weapon_line_cross(w, m0, m1, SM_LINE_LWALL, &hx, &hy2, &nx, &ny) || sm4sh_weapon_line_cross(w, m0, m1, SM_LINE_RWALL, &hx, &hy2, &nx, &ny)) {
            e->posture.pos.x = hx + (nx > 0.0F ? 0.01F : -0.01F);
            x->touch |= nx > 0.0F ? 2u : 4u;
        }
        const Vec2 t0 = { e->posture.pos_prev.x, e->posture.pos_prev.y + HY_TOP }, t1 = { e->posture.pos.x, e->posture.pos.y + HY_TOP };
        if (x->speed[1] > 0.0F && sm4sh_weapon_line_cross(w, t0, t1, SM_LINE_CEIL, &hx, &hy2, &nx, &ny)) {
            e->posture.pos.y = hy2 - HY_TOP - 0.01F;
            x->touch |= 1;
        }
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

// The shot's aim (the game's code at sys 0x21 0x3EA, column 10 (30) ticks before the shot): up with a chance of column 9 in 100 (80), else out to both
// sides. Pac-Man stood on it at every decision recorded (sp_pacman_lw 455 / 575, _air 470 / 590, _hit 455 / 575) and four of the five shots went up,
// the fifth out (_air 619): not who stands over it (Ultimate's port reads its up_shoot_ratio, 80, as a height). The draw is the sim's own number.
static bool hy_aim_up(World *w, const Entity *e)
{
    u32 r = rng_gameplay(w, entity_index(w, e), "hydrant_aim", 100u);
    return (f32)r < sm4sh_art_param(w, e, HY_COL_UP_RATIO);
}

// Its shot (sys 0x20 0x2710 (0)): the water made, placed and sent off as the game's code does
static void hy_shoot(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = owner_fighter(w, e);
    if (!o) return;
    sm4sh_weapon_generate(w, o, HY_WATER_ARTICLE);
    Entity *wt = NULL;
    for (s32 i = w->nentities - 1; i >= 0 && !wt; i--) {   // (the one just made: the newest unplaced water of this owner)
        Entity *v = &w->entities[i];
        if (!sm4sh_is_weapon(v) || sm4sh_wext(v)->removed || !sm4sh_wext(v)->created || article_owner(w, v) != o) continue;
        const Sm4shWeaponDef *vd = sm4sh_weapon_def(w, v);
        if (vd && vd->art == S4ART_HWATER && !sm4sh_wext(v)->iint[9]) wt = v;
    }
    // (the warning its aim asked ends with the shot: its emitters stop and the last drops fade, gone 7 ticks on: sp_pacman_lw_fx 455 .. 492, 575 .. 612,
    // the sweep's sp_lw 482 .. 519)
    if (!(x->iflag & (1u << HY_IF_SECOND))) art_code_fx(w, e, S4CODE_OFF_KIND, 0x03310014u, 0, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F));
    if (!wt) return;
    Sm4shWeaponExt *wx = sm4sh_wext(wt);
    f32 sp = sm4sh_art_param(w, wt, 0);
    wx->iint[9] = 1;
    if (x->iflag & (1u << HY_IF_UP)) {   // (up: its flag 4, its motion 4: sp_pacman_lw 484)
        wt->posture.pos = v3(e->posture.pos.x, e->posture.pos.y + HY_WATER_UP, e->posture.pos.z);
        wx->speed[0] = 0.0F, wx->speed[1] = sp;
        wx->iflag |= 1u << HW_IF_UP;
        sm4sh_art_motion(w, wt, 4, 1.0F);
    } else {
        s8 side = (x->iflag & (1u << HY_IF_SECOND)) ? (s8)-1 : (s8)1;
        wt->posture.pos = v3(e->posture.pos.x + HY_WATER_OUT_X * (f32)side, e->posture.pos.y + HY_WATER_OUT_Y, e->posture.pos.z);
        wx->speed[0] = sp * (f32)side, wx->speed[1] = 0.0F;
        wx->lr = side;
        wt->posture.facing = side;
    }
    wt->posture.pos_prev = wt->posture.pos;
    // the water's own effects, asked by the game's code as it is made (the effect log of sp_pacman_lw_fx 484, the FX sweep's pacman sp_lw 511 and
    // sp_lw_air 526: not its scripts'): PtcPacmanFireplugBullet (bank entry 4) on its joint 0, and PtcPacmanFireplugBulletHit (entry 0xB) placed where it
    // is (then every 10 ticks of its flight: hw_move). Playtest 2026-12-28 evening: "the hydrant has no water effect when it shoots" (claim
    // sm4sh.pacman.hydrant-water-fx)
    // The jet's streak runs along its joint's x: going up it is turned a quarter about z, its head up and its tail down to the hydrant (sidebyside
    // sp_pacman_lw_fx 492 .. 516, the game's upright column; drawn along x it lay level through Pac-Man: the 2026-12-30 playtest's "the water from
    // the top of the hydrant isn't rotated correctly"; claim sm4sh.pacman.hydrant-water-fx)
    const f32 turn = (x->iflag & (1u << HY_IF_UP)) ? 90.0F : 0.0F;
    art_code_fx(w, wt, S4CODE_FOLLOW, 0x03310004u, 0, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, turn));
    art_code_fx(w, wt, S4CODE_PLACE, 0x0331000Bu, S4CODE_JOINT_WORLD, wt->posture.pos, v3(0.0F, 0.0F, 0.0F));
}

// The pieces' rules (GameModule.piece; sm_piece.h): a hydrant's floor goes with the hydrant (its life out, removed, its status left)
static void hy_piece_step(World *w, s32 slot)
{
    Piece *p = piece_at(w, slot);
    if (!p || p->kind != (u16)S4ART_HYDRANT) return;   // (only the hydrant's floor: any other Smash 4 piece is left alone, frontend_pieces)
    Entity *o = p->owner >= 0 && p->owner < w->nentities ? &w->entities[p->owner] : NULL;
    const Sm4shWeaponDef *d = o && sm4sh_is_weapon(o) ? sm4sh_weapon_def(w, o) : NULL;
    if (!d || d->art != S4ART_HYDRANT || sm4sh_wext(o)->removed || sm4sh_wext(o)->status != HY_ST_STAND) piece_destroy(w, slot);
}

const PieceRules kSm4shPieceRules = { .step = hy_piece_step };

// Struck (claim sm4sh.pacman.hydrant-struck). Its damage shape while it stands or falls: a capsule up its body (HY_HURT_LO .. HY_HURT_HI over its
// place, HY_HALF_W round)
bool sm4sh_artm_target_shape(const World *w, const Entity *e, Vec3 *a, Vec3 *b, f32 *r)
{
    (void)w;
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    if (x->removed || !(x->status == HY_ST_STAND || x->status == HY_ST_FALL || x->status == HY_ST_SLIDE || x->status == HY_ST_SLIDE2)) return false;
    *a = v3(e->posture.pos.x, e->posture.pos.y + HY_HURT_LO, e->posture.pos.z);
    *b = v3(e->posture.pos.x, e->posture.pos.y + HY_HURT_HI, e->posture.pos.z);
    *r = HY_HALF_W;
    return true;
}

// Its box while it stands has no damage, no knockback: Fox stands in it through the push and nothing is logged (sp_pacman_lw_smash 425 .. 448,
// _struck 431 .. 453); launched it is a hit (13, 45 degrees)
bool sm4sh_artm_box_inert(const World *w, const Entity *e, const Hitbox *hb)
{
    if (!sm4sh_is_weapon(e) || hb->damage != 0.0F || hb->kbg != 0.0F || hb->bkb != 0.0F || hb->wkb != 0.0F) return false;
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    return d && d->art == S4ART_HYDRANT && sm4sh_cwext(e)->status != HY_ST_SMASH;
}

// Its body against the fighters' jostle boxes (claim sm4sh.pacman.hydrant-push): 5 either side of its place, up to its top, standing and launched
// alike; the push's overlap counts 10 times while it stands and once launched (fitted: sp_pacman_lw_smash / _struck, standing 425 .. 482 within 0.004,
// launched 483 .. 496 the half width 5.00 of every tick against Fox's box, through its first stop and its flight)
#define HY_PUSH_HALF 5.0F
#define HY_PUSH_MUL_STAND 10.0F
bool sm4sh_artm_push_body(const World *w, const Entity *e, f32 *x, f32 *y0, f32 *y1, f32 *half, f32 *mul)
{
    if (!sm4sh_is_weapon(e) || !entity_live(e)) return false;
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    const Sm4shWeaponExt *xe = sm4sh_cwext(e);
    if (!d || d->art != S4ART_HYDRANT || xe->removed || (xe->status != HY_ST_STAND && xe->status != HY_ST_SMASH)) return false;
    *x = e->posture.pos.x, *y0 = e->posture.pos.y, *y1 = e->posture.pos.y + HY_TOP, *half = HY_PUSH_HALF;
    *mul = xe->status == HY_ST_STAND ? HY_PUSH_MUL_STAND : 1.0F;
    return true;
}

// The launch (Tier 4, fitted: the game's code, its MSC reads no speed; claim sm4sh.pacman.hydrant-struck): the knockback formula with the hydrant's
// percent the boxes' damage it took in all (unstaled), the launching box's damage, a weight of 88, then times 0.03 and its column 24 (1.25) as its
// speed, along the box's angle the way the attacker faces; up at least column 25 (2). Six recordings, all within 0.0002: up smash 16 at 80 degrees
// 0.43683 out, 2.4774 up, after the dash attack's 6 0.48607 (sp_pacman_lw_usmash, _usmash2 477); down smash 14 at 25, 1.90359 and 2.08581 out,
// 2 up (_dsmash, _dsmash2 475). The forward smash's 361 (Sakurai) gives 11.7 degrees at 67.5 (1.98250, sp_pacman_lw_smash 482) and 24.2 at 76.25
// (2.08620, _struck): 40 degrees over 28 of the speed / 0.03 from 59.3, a fit of two (the game's grounded rule from 60 would give 10.7, 22.9)
#define HY_WEIGHT 88.0F
static void hy_launch(World *w, Entity *e, const Hitbox *hb, f32 facing, f32 *vx, f32 *vy)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const f32 p = x->ifloat[HY_RAW_F], d = hb->damage;
    const f32 kb = ((p * 0.1F + p * d * 0.05F) * (200.0F / (HY_WEIGHT + 100.0F)) * 1.4F + 18.0F) * (f32)hb->kbg * 0.01F + (f32)hb->bkb;
    const f32 v = kb * 0.03F * sm4sh_art_param(w, e, 24);
    f32 deg = (f32)hb->angle;
    if (hb->angle == 361) {
        deg = (v * (1.0F / 0.03F) - 59.3F) * (40.0F / 28.0F);
        deg = deg < 0.0F ? 0.0F : deg > 40.0F ? 40.0F : deg;
    }
    f32 sn, cs;
    sm4sh_sincos(deg * (3.14159265F / 180.0F), &sn, &cs);
    const f32 up = sm4sh_art_param(w, e, HY_COL_SMASH_VY);
    *vx = facing * v * cs;
    *vy = v * sn > up ? v * sn : up;
}

bool sm4sh_artm_target_hit(World *w, Entity *e, Entity *atk, u32 hbi)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Hitbox *hb = &atk->hit.hb[hbi];
    const f32 dealt = sm4sh_stale_damage(w, atk, hb);   // (with the attacker's staling and freshness: Fox's forward smash 14 -> 14.7)
    const s32 hl = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : sm4sh_hitlag_frames(w, hb->damage, hb->hitlag_mul * sm4sh_elec_mul(w, hb));
    x->stop = (u8)(hl > 255 ? 255 : hl);
    x->ifloat[HY_DMG_F] += dealt;
    x->ifloat[HY_RAW_F] += hb->damage;
    if (x->ifloat[HY_DMG_F] < (f32)x->iint[HY_HP_INT]) return true;
    // launched: out the way the attacker faces (Fox facing left, -x: both recordings; its own facing kept), turning by the launching hit's damage
    hy_launch(w, e, hb, (f32)atk->posture.facing, &x->ifloat[HY_LAUNCH_F], &x->ifloat[HY_LAUNCH_Y_F]);
    const f32 pmin = sm4sh_art_param(w, e, HY_COL_POW_MIN), pmax = sm4sh_art_param(w, e, HY_COL_POW_MAX);
    f32 t = pmax > pmin ? (dealt - pmin) / (pmax - pmin) : 1.0F;
    t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
    const f32 rmin = sm4sh_art_param(w, e, HY_COL_ROT_MIN);
    x->ifloat[HY_ROT_F] = rmin + (sm4sh_art_param(w, e, HY_COL_ROT_MAX) - rmin) * t;
    article_hand_over(w, e, atk);   // (its hits are the attacker's from now on: Fox's, on Pac-Man, sp_pacman_lw_smash 492)
    e->posture.facing = atk->posture.facing;   // (and they send the way it flies: Pac-Man on it to -x, 492, its own lr still reading 1)
    hy_floor(w, e, false);
    // (and its shot's warning goes: hit at 482 before its first shot, 484, the game's frames show none on the flying hydrant, sidebyside
    // sp_pacman_lw_smash 506 .. 530, where ours kept it on its top)
    art_code_fx(w, e, S4CODE_OFF_KIND, 0x03310014u, 0, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F));
    sm4sh_art_set_status(w, e, HY_ST_SMASH);
    x->frame = -1.0F;   // (its motion 12 has no frames: -1 through the stop, 0 on its first step, 492; then one a step)
    sm4sh_weapon_place(w, e);   // (its launched box is there on the launch's tick, in its stop: sp_pacman_lw_smash 482, 13 damage at its place 6 up)
    return true;
}

static bool hy_sys(World *w, Entity *e, u32 id, u32 sel, const u32 *a, u32 n, u32 *ret)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)a, (void)n;
    switch (SYS(id, sel)) {
    case SYS(0x1A, 0x2722): *ret = (x->touch & (n >= 2 ? a[1] : 0xFFu)) != 0; return true;   // a touch on these sides (8 the floor)
    case SYS(0x21, 0x3EA):   // the shot's aim (hy_aim_up): its flag 0xF up
        if (hy_aim_up(w, e)) x->iflag |= 1u << HY_IF_UP;
        else x->iflag &= ~(1u << HY_IF_UP);
        // (and the warning before the shot: the same code asks PtcPacmanFireplugAlarm (bank entry 0x14) on its joint 0, 14 up, turned to point up, 30
        // ticks before every shot recorded, all of them up: sp_pacman_lw_fx 455 / 575, the FX sweep's sp_lw 482, sp_lw_air 497. Out to the sides is
        // unrecorded with the effect log: the same request, Tier 4; claim sm4sh.pacman.hydrant-water-fx)
        art_code_fx(w, e, S4CODE_FOLLOW, 0x03310014u, 0, v3(0.0F, HY_WATER_UP, 0.0F), v3(-90.0F, 0.0F, 0.0F));
        *ret = 0;
        return true;
    case SYS(0x20, 0x2710): hy_shoot(w, e); *ret = 1; return true;
    case SYS(0x21, 0xA): {   // launched, its bounce (script_67): its speed back off what it touched, column 30 (0.86) of it (sp_pacman_lw_smash 539:
        const f32 k = sm4sh_art_param(w, e, HY_COL_REFLECT);   // -1.9825 out, 1.9 down -> -1.705, 1.634 up)
        if (x->touch & 9u) x->speed[1] = -x->speed[1];
        if (x->touch & 6u) x->speed[0] = -x->speed[0];
        x->speed[0] *= k, x->speed[1] *= k;
        *ret = 0;
        return true;
    }
    case SYS(0x27, 1): *ret = 0; return true;   // (its spin: its joint 0x7D1 turned by its float 2, which the model reads: models.c)
    case SYS(0x1C, 0x2714): *ret = 0; return true;   // (its bounce's effect on the floor)
    case SYS(0x2D, 0x2716): *ret = 1; return true;   // (its floor on: hy_move makes it while it stands)
    case SYS(0x21, 0x3E9): case SYS(0x0D, 0x2710): case SYS(0x1E, 0x2710): case SYS(0x1C, 0x2712): case SYS(0x1C, 6): *ret = 0; return true;   // (effects, sounds)
    // its ints 0x11 and 0x12 hold the handles of its shot's effects (script_55 kills them with sys 0x1C 6): presentation, none kept
    case SYS(0x16, 6): case SYS(0x16, 7): {
        u32 wid = sel == 7 ? (n >= 3 ? a[2] : 0) : (n >= 2 ? a[1] : 0);
        if (wid != 0x10000011u && wid != 0x10000012u) return false;
        *ret = 0;
        return true;
    }
    // (its model's show (sys 0x47: on at its init, off ten frames in, script_47) and its model's scale (0x12 0x2713): presentation)
    case SYS(0x47, 1): *ret = 0; return true;
    case SYS(0x47, 2): *ret = 1; return true;
    case SYS(0x12, 0x2713): *ret = 0; return true;
    default: return false;
    }
}

// --- the water: straight on at its speed (kinetic type 0, the game's code: hy_shoot sets it); a floor touch puts it in status 1 (its splash), its life
// out in status 2; both remove it. Its box (motion 4 up, 0 out) is the push of its game script (no damage, 45 fixed, its rehit 5 ticks).
static void hw_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 0) x->speed[0] = x->speed[1] = 0.0F;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->situation = 2;
    // its splash every 10 ticks of its flight where it is (hy_shoot asks the first; sp_pacman_lw_fx 494, 504, 514 at 13.5 a step up)
    const s32 age = (s32)x->status_frame;
    if (x->status == 0 && age > 0 && age % 10 == 0 && (f32)age == x->status_frame)
        art_code_fx(w, e, S4CODE_PLACE, 0x0331000Bu, S4CODE_JOINT_WORLD, e->posture.pos, v3(0.0F, 0.0F, 0.0F));
}

static void hw_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->touch = 0;
    f32 hy;
    if (x->speed[1] < 0.0F && sm4sh_weapon_floor_cross(w, (Vec2){ e->posture.pos_prev.x, e->posture.pos_prev.y }, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &hy))
        x->touch |= 8;
    x->touch |= sm4sh_weapon_stage_touch(w, e) & 6;
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

static bool hw_sys(World *w, Entity *e, u32 id, u32 sel, const u32 *a, u32 n, u32 *ret)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)w, (void)a, (void)n;
    switch (SYS(id, sel)) {
    case SYS(0x1A, 0x2722): *ret = x->touch != 0; return true;   // a stage touch: its splash
    case SYS(0x1C, 0x2D): *ret = 0; return true;   // (its end's effect)
    default: return false;
    }
}


// --- Mega Man's Air Shooter (airshooter.mscsb, article 8, kind 153; vl group 19 row 0) and Hard Knuckle (hardknuckle.mscsb, article 5, kind 108; vl
// group 18 row 0); claims sm4sh.rockman.air-shooter / .hard-knuckle; task R8-S4-ARTS3 ---
// Both are made by his aerials' game scripts at a place by him after his move on that tick (sp_rockman_uair_far 396: 2.157 ahead, 12.202 over;
// sp_rockman_dair_far 416: 0.395 ahead, 1.389 over; the same in _hit at other heights), shown there unmoved on that tick. Their MSC's init sets the
// flight on KineticModule energy 0: 0x11 its speed, 0xF its gain a tick, 0x14 its most (the whirlwind 0.1 up, 0.07 more a tick to 1.5: 396 .. 416; the
// fist 4.2 down, no gain). Each tick the speed gains, is held to the most, then moves it. Their main counts their int 4 (life) down and removes them at
// 0 or, for the whirlwind, on a stage touch; the fist's floor touch is its status 1, standing on its ground point 1.0 under its place (1.01 on FD's
// 0.01, 424), no box, its life column 2 (5). The whirlwind flies on through its hits with no stop (Fox hit every 3 ticks as he rises in it,
// _uair_hit 406 .. 420); the fist stops with its victim's hitlag and goes on (dair_hit 430 .. 438: 9 ticks at 16.75), the shared hit_status -2.
#define HK_GROUND_R 1.0F

static void rk_generate(World *w, Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (owner) {
        x->lr = (s8)owner->posture.facing;
        e->posture.facing = x->lr;
        bool air = d && (d->art == S4ART_GRENADE || d->art == S4ART_GBOMB) && owner->situation != SM_GROUND;   // (the grenade's in the air: higher, mii_g_an3_art 412)
        if (d) e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + (air ? d->air_spawn_x : d->spawn_x) * (f32)x->lr,
                                                         owner->posture.pos.y + (air ? d->air_spawn_y : d->spawn_y), 0.0F);
    }
    x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
    x->brake[0] = x->brake[1] = -1.0F;
    x->situation = 2;
}

// The tick it is made: at its place by its owner as he stands after his move (sm4sh_weapon.c's made-tick placement)
void sm4sh_artm_made(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Entity *o = owner_fighter(w, e);
    if (!o || !sm4sh_artm_made_is(d)) return;
    bool air = d->art == S4ART_GRENADE && o->situation != SM_GROUND;   // (the grenade's in the air: higher, mii_g_an3_art 412)
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + (air ? d->air_spawn_x : d->spawn_x) * (f32)sm4sh_wext(e)->lr,
                                              o->posture.pos.y + (air ? d->air_spawn_y : d->spawn_y), 0.0F);   // (on the stage plane)
}

bool sm4sh_artm_made_is(const Sm4shWeaponDef *d) { return d && (d->art == S4ART_ASHOOTER || d->art == S4ART_HKNUCKLE || d->art == S4ART_GRENADE || d->art == S4ART_GBOMB); }

static void rk_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (d && d->art == S4ART_HKNUCKLE && x->status == 1) {   // on the floor: on the ground from its second tick there (its GroundModule attach,
        if (x->status_frame >= 1.0F) x->situation = 0;      // sys 0x1A 0x2719 in its main: sp_rockman_dair_far 424 air, 425 ground)
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    for (s32 k = 0; k < 2; k++) {
        f32 v = x->speed[k] + x->accel[k], lim = x->brake[k];
        if (lim >= 0.0F && v > lim) v = lim;
        if (lim >= 0.0F && v < -lim) v = -lim;
        x->speed[k] = v;
    }
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}

// The touches its main asks after (GroundModule 0x2722 in the touch's own bits: 8 a floor); the fist stands on the floor it reached
static void rk_contact(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->touch = 0;
    f32 fy;
    if (x->speed[1] <= 0.0F && sm4sh_weapon_floor_cross(w, (Vec2){ e->posture.pos_prev.x, e->posture.pos_prev.y - (d->art == S4ART_HKNUCKLE ? HK_GROUND_R : 0.0F) },
                                                          (Vec2){ e->posture.pos.x, e->posture.pos.y - (d->art == S4ART_HKNUCKLE ? HK_GROUND_R : 0.0F) }, &fy)) {
        x->touch |= 8;
        if (d->art == S4ART_HKNUCKLE) {
            e->posture.pos.y = fy + HK_GROUND_R;
            x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
        }
    }
    if (d->art == S4ART_ASHOOTER) x->touch |= sm4sh_weapon_stage_touch(w, e) & 7;
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

static bool rk_sys(World *w, Entity *e, u32 id, u32 sel, const u32 *a, u32 n, u32 *ret)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)w;
    switch (SYS(id, sel)) {
    case SYS(0x10, 0x11): if (n >= 4) x->speed[0] = asf_(a[2]) * (f32)x->lr, x->speed[1] = asf_(a[3]); return true;   // (energy, x, y): its speed
    case SYS(0x10, 0xF): if (n >= 4) x->accel[0] = asf_(a[2]) * (f32)x->lr, x->accel[1] = asf_(a[3]); return true;    // its gain a tick
    case SYS(0x10, 0x14): if (n >= 4) x->brake[0] = asf_(a[2]), x->brake[1] = asf_(a[3]); return true;               // its most (0: none past it)
    case SYS(0x10, 0x15): return true;   // ((-1, -1): no brake)
    case SYS(0x1A, 0x2722): *ret = (x->touch & (n >= 2 ? a[1] : 0xFFu)) != 0; return true;
    case SYS(0x21, 9): x->removed = 1; return true;   // gone: its life out, the whirlwind's touch
    case SYS(0x21, 0xC): *ret = 0; return true;      // (the fist's status 1: its effect on the floor)
    case SYS(0x1C, 0x2D): *ret = 0; return true;     // (the whirlwind's end effect)
    case SYS(0x18, 5):   // init_settings: the fist's status 1 stands on the ground from its second tick (dair_far 424 air, 425 ground)
        if (n >= 2 && a[1] != 0xFFFFFFFFu) x->situation = (u8)a[1];
        return false;
    default: return false;
    }
}


// --- The Mii Gunner's Grenade Launch (grenadelauncher.mscsb, article 6, kind 290; vl group 28 row 0; claim sm4sh.miigunner.grenade; task R8-S4-ARTS3) ---
// SpecialN3's GENERATE_ARTICLE(6) makes it 5.016 ahead of and 6.617 over him (fitted: mii_g_n3_art 417, mii_g_an3_art 412), shown there unmoved. The game's
// code flies it in its status 0: first column 3 (1.3) at column 5 (38) degrees up ahead; each tick its speed out brakes by column 4 (0.01) and
// its fall gains column 1 (0.07) to column 2 (1.5), then it moves. On a floor (its ground point 1.0 under it: 1.01 on FD's 0.01) it stands there that tick
// and both speeds are column 6 (0.6) of what they were, the fall turned up (n3_art 445: (0.7444, -1.1596) to (0.4466, 0.6958); an3_art 463, the fall
// held at 1.5 first). Its main counts the touches (its int 7) and its life (int 4); past column 7 (1) touches, at life 0 or when its box (0 %) hits, its
// status 1 (still) is the blast, its motion 1's game script (n3_art 464 .. 482, an3_art 470 .. 488).
enum { GL_COL_GRAV = 1, GL_COL_FALL_MAX = 2, GL_COL_SPEED = 3, GL_COL_BRAKE = 4, GL_COL_ANGLE = 5, GL_COL_BOUNCE = 6 };
#define GL_GROUND_R 1.0F

static void gl_generate(World *w, Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    rk_generate(w, e, owner);
    f32 sp = sm4sh_art_param(w, e, GL_COL_SPEED), sn, cs;
    sm4sh_sincos(sm4sh_art_param(w, e, GL_COL_ANGLE) * (SM4SH_PI / 180.0F), &sn, &cs);
    x->speed[0] = sp * cs * (f32)x->lr;
    x->speed[1] = sp * sn;
}

static void gl_kinetic(World *w, Entity *e, s32 kin)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)w;
    (void)kin;
    if (x->status != 0) x->speed[0] = x->speed[1] = 0.0F;   // (the blast: still)
}

static void gl_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 0) {
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    f32 br = sm4sh_art_param(w, e, GL_COL_BRAKE), fm = sm4sh_art_param(w, e, GL_COL_FALL_MAX);
    if (x->speed[0] > 0.0F) x->speed[0] = x->speed[0] > br ? x->speed[0] - br : 0.0F;
    else if (x->speed[0] < 0.0F) x->speed[0] = x->speed[0] < -br ? x->speed[0] + br : 0.0F;
    x->speed[1] -= sm4sh_art_param(w, e, GL_COL_GRAV);
    if (x->speed[1] < -fm) x->speed[1] = -fm;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}

static void gl_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->touch = 0;
    x->situation = 2;
    f32 fy;
    if (x->status == 0 && x->speed[1] <= 0.0F &&
        sm4sh_weapon_floor_cross(w, (Vec2){ e->posture.pos_prev.x, e->posture.pos_prev.y - GL_GROUND_R }, (Vec2){ e->posture.pos.x, e->posture.pos.y - GL_GROUND_R }, &fy)) {
        f32 b = sm4sh_art_param(w, e, GL_COL_BOUNCE);
        x->touch |= 8;
        x->situation = 0;
        e->posture.pos.y = fy + GL_GROUND_R + 0.01F;   // (1.01 over FD's floor, as the hydrant's 0.01: n3_art 445)
        x->speed[0] *= b;
        x->speed[1] *= -b;
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

static bool gl_sys(World *w, Entity *e, u32 id, u32 sel, const u32 *a, u32 n, u32 *ret)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)w;
    switch (SYS(id, sel)) {
    case SYS(0x1A, 0x2722): *ret = (x->touch & (n >= 2 ? a[1] : 0xFFu)) != 0; return true;
    case SYS(0x21, 0xA): return true;      // (the bounce's effect and sound: the game's code)
    case SYS(0x10, 0x11): return true;     // (its status 0's line 3: energy 1 (its turn, 32 a tick), not its flight)
    case SYS(0x1E, 0x2710): *ret = 0; return true;
    default: return false;
    }
}


// --- The Mii Gunner's Bomb Drop (groundbomb.mscsb, article 11, kind 295; vl group 35 row 0; claim sm4sh.miigunner.bomb-drop; task R8-S4-ARTS3) ---
// SpecialLw2's GENERATE_ARTICLE(11) makes it 9.78 ahead of and 3.98 over him (fitted: mii_g_lw2_art 413, mii_g_alw2_art 408), going column 2 (0.6) ahead.
// Each tick its fall gains column 5 (0.05), with no most (1.75 a tick at alw2_art 443), then it moves. On a floor (its ground point column 6 under it:
// 2.01 on FD's 0.01) it stands there that tick and, while its speed ahead is column 8 (0.2) or more, both speeds become column 7 (0.6) of what they were,
// the fall turned up (lw2_art 422, 432, 437); with less it rests there (439: its speeds kept in the record, no move). Its main counts its life (int 4)
// down; at column 1 (45) its motion 1, at 0 its status 1 (still), the blast, its motion 2's game script (lw2_art 471 .. 474), gone with its hit (alw2_art
// 466: the blast hits Fox and is not in that tick's record).
enum { GB_COL_SPEED = 2, GB_COL_GRAV = 5, GB_COL_GROUND = 6, GB_COL_BOUNCE = 7, GB_COL_REST = 8 };

static void gb_generate(World *w, Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    rk_generate(w, e, owner);
    x->speed[0] = sm4sh_art_param(w, e, GB_COL_SPEED) * (f32)x->lr;
    x->speed[1] = 0.0F;
    x->iint[10] = 0;   // (1: at rest)
}

static void gb_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 0 || x->iint[10]) {
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    x->speed[1] -= sm4sh_art_param(w, e, GB_COL_GRAV);
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}

static void gb_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->touch = 0;
    if (x->status != 0) return;   // (the blast: in the air, its init's situation, lw2_art 472)
    if (x->iint[10]) {   // (at rest: on the floor)
        x->touch |= 8;
        x->situation = 0;
        return;
    }
    x->situation = 2;
    f32 fy, r = sm4sh_art_param(w, e, GB_COL_GROUND);
    if (x->status == 0 && x->speed[1] <= 0.0F &&
        sm4sh_weapon_floor_cross(w, (Vec2){ e->posture.pos_prev.x, e->posture.pos_prev.y - r }, (Vec2){ e->posture.pos.x, e->posture.pos.y - r }, &fy)) {
        x->touch |= 8;
        x->situation = 0;
        e->posture.pos.y = fy + r + 0.01F;
        f32 vx = x->speed[0] < 0.0F ? -x->speed[0] : x->speed[0];
        if (vx < sm4sh_art_param(w, e, GB_COL_REST)) {
            x->iint[10] = 1;
        } else {
            f32 b = sm4sh_art_param(w, e, GB_COL_BOUNCE);
            x->speed[0] *= b;
            x->speed[1] *= -b;
        }
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}


// --- Wii Fit Trainer's Super Hoop (hulahoop.mscsb, article 0, kind 115; vl group 17 row 0: 0 its throw's lift 1, 1 its life 55, 2 its gravity 0.06;
// claim sm4sh.wiifit.hulahoop; task R9-S4-ARTS4) ---
// SpecialHiStart's GENERATE_ARTICLE(0) makes it on its frame 4. Status 0 (motion 4, Wait: three boxes, 5 %, on its joints 2001 .. 2003) rides her: its
// place is her joint d->hold_joint each tick (fitted: sp_wiifit_hi_hoop 405 .. 451), its own skeleton posed by its motion from there, its boxes' size
// with the skeleton's scale (0.3 on its first tick, 1 from its fifth: the box radius 0.6, 1, 1.4, 1.8, 2 at 404 .. 408). SpecialHiEnd's SHOOT_EXIST_ARTICLE(0)
// (its frame 2) lets it go: status 1 rises from column 0 plus her own rise (1 + 0.67 at 452), shown where it was let go, then each tick less column 2
// (0.06) and moves; at life 0 its status 2 falls on at that speed (-1.57) for its instance int 11's 20 frames and goes (506 .. 525).
static void hh_place(World *w, Entity *e)
{
    Entity *o = owner_fighter(w, e);
    if (o) sm4sh_art_hold_place(w, e, o);
}

static void hh_generate(World *w, Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (owner) {
        x->lr = (s8)owner->posture.facing;
        e->posture.facing = x->lr;
        // (on its first tick it stands 9.973 over her, on her line: 404; her joint from the next)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y + 9.9734F, 0.0F);
    }
    x->speed[0] = x->speed[1] = 0.0F;
    x->situation = 2;
    x->iint[7] = 1;   // (its motion set: Wait's second, motion 4; the probe reads 1, 404)
    x->iint[10] = 0;  // (1: let go, its first tick done)
}

static void hh_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->situation = 2;
    if (x->status == 0) {
        hh_place(w, e);
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    if (x->status == 1 && !x->iint[10]) {   // let go: her place for it this tick, its rise set, unmoved
        Entity *o = owner_fighter(w, e);
        f32 z = e->posture.pos.z;
        hh_place(w, e);
        e->posture.pos.z = z;   // (its depth stays the last tick's: -0.702 at 451 and from 452 on)
        x->speed[0] = 0.0F;
        x->speed[1] = sm4sh_art_param(w, e, 0) + (o ? sm4sh_ext(o)->en[S4_KE_GRAVITY].speed[1] : 0.0F);
        x->iint[10] = 1;
        e->kin.ch[KIN_SELF] = v3(0.0F, x->speed[1], 0.0F);
        return;
    }
    if (x->status == 1) x->speed[1] -= sm4sh_art_param(w, e, 2);
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(0.0F, x->speed[1], 0.0F);
}

static void hh_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->touch = 0;
    x->situation = 2;
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

static bool hh_sys(World *w, Entity *e, u32 id, u32 sel, const u32 *a, u32 n, u32 *ret)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)w;
    (void)a;
    (void)n;
    switch (SYS(id, sel)) {
    case SYS(0x1C, 4): *ret = 0; return true;   // (its effects every fifth frame of its flight and their colour: presentation; no handle, so no 0x1C 0x19)
    case SYS(0x1C, 7): case SYS(0x39, 0x2711): return true;
    case SYS(0x21, 0x10): x->removed = 1; return true;   // gone: its status 2's count, or a touch
    case SYS(0x1A, 0x2722): *ret = 0; return true;   // (no touch: it flies through the stage)
    default: return false;
    }
}

// --- Mario's F.L.U.D.D.: the pump's shots and its water (pump.mscsb, pumpwater.mscsb: kind 3; the pump's parameters vl group 18, the water's 19, the custom
// variant's row; claims sm4sh.mario.pumpwater-*; task R2-S4-ARTICLES, recordings sp_mario_lw_shoot / _shoot_mid / _shoot_air) ---
// The pump stays a prop (sm4sh_match.c kPropArticles: drawn in his hand), so what its MSC does in its status 1 runs here on Mario's side: its init sets the
// nozzle's angle to column 0 (12 degrees) and its count and timer to 0; each tick its exec steps the angle toward the stick's aim (up 12 + (column 1 - 12)
// y, 50 at the top; down 12 + (-column 2 - 12) |y|, -18 at the bottom) by at most column 3 (1.9), and its main counts the timer down and, at 0 or
// under, makes its article 0 (the water: sys 0x20 0x2710), sets the timer to column 6 (5) and counts the shot, to column 5 (8) shots: 529, 534 .. 564
// for the shoot's first tick 529. The water's first record: 8.6 a tick (column 0 + column 1 x the charge's ratio, Mario's int 0x10000083 over 80;
// 4.3 + 4.3 at the full charge, 5.536 at 23 / 80) along the nozzle's angle and the pose's turn at that shot (kPwAim), from a place off Mario that is
// his pose's and a spread of the game's (kPwFwd / kPwUp: the mean of the two ground recordings, which scatter by up to 1 unit at the same shot; claim
// sm4sh.mario.pumpwater-place); each tick on, column 2 (0.17) less upward speed, then the move. Its main counts its int 4 (life: column 4, 12) down,
// twice on the tick it is made (10 on its first record), and goes to status 2 (the vanish) at 0; a hit of its box (it hits on, no stop) or a stage
// touch is its status 1 (the splash) on the next main; both stand 5 frames and go. Its box (motion 0's script: 0 %, 55 degrees, wkb 50, radius 4)
// takes column 7 (55) x the ratio, truncated, on its base knockback (55 at the full charge, 15 at 23 / 80: the push the flinchless-box rule gives).
#define PW_ARTICLE 43   // (the sim's number for the pump's article 0: sm4sh_match.c)
#define PW_PUMP_GROUP 18
#define MARIO_LW_SHOOT 0x158
enum { PP_COL_ANGLE = 0, PP_COL_UP = 1, PP_COL_DOWN = 2, PP_COL_STEP = 3, PP_COL_NUM = 5, PP_COL_SPAN = 6 };
enum { PW_COL_SPEED = 0, PW_COL_SPEED_ADD = 1, PW_COL_GRAV = 2, PW_COL_REACTION = 7 };
#define PW_ST_SPLASH 1
#define PW_RATIO 0      // (the water's instance float 0: its charge's ratio, which its pump gave it)
#define PW_BKB_SET 9    // (its instance int 9: its box's reaction added)
#define PW_AGE 10       // (its instance int 10: it has moved (the tick it is made shows it unmoved))
// The shots' turn off the nozzle's angle (the angle of the first record's speed less 12: sp_mario_lw_shoot, _shoot_mid and _shoot_air agree within 0.13)
// and their place off Mario's (after his move that tick), by the shot's number
static const f32 kPwAim[8] = { -7.536F, -7.497F, -7.1F, -5.445F, -6.575F, -6.74F, -6.314F, -6.84F };
static const f32 kPwFwd[8] = { 12.24F, 10.15F, 13.31F, 11.11F, 12.41F, 11.87F, 12.35F, 12.21F };
static const f32 kPwUp[8] = { 9.785F, 9.30F, 10.75F, 9.97F, 10.11F, 10.04F, 9.88F, 9.765F };

static f32 pp_param(World *w, Entity *o, u32 k)
{
    const Sm4shChar *ch = sm4sh_char(w, o);
    if (PW_PUMP_GROUP >= ch->nvl) return 0.0F;
    const Sm4shVlGroup *g = &ch->vl[PW_PUMP_GROUP];
    u32 row = sm4sh_cext(o)->mw.variant < g->count ? sm4sh_cext(o)->mw.variant : 0;
    return g->v && k < g->per ? sm4sh_vl(w, o, ch, PW_PUMP_GROUP, row * g->per + k) : 0.0F;
}

// The charge's push on its box's base knockback (the game's code), once its box is up
static void pw_reaction(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Hitbox *hb = &e->hit.hb[0];
    if (x->iint[PW_BKB_SET] || hb->state == SM_HB_OFF) return;
    hb->bkb += (f32)(s32)(sm4sh_art_param(w, e, PW_COL_REACTION) * x->ifloat[PW_RATIO]);   // (truncated: 15 at 23 / 80, the pushes 1.97066 and 1.28236 are 0.03 cos 55 a unit apart)
    x->iint[PW_BKB_SET] = 1;
}

void sm4sh_artm_pump_start(World *w, Entity *owner)
{
    Sm4shMscWork *m = &sm4sh_ext(owner)->mw;
    m->pump_on = 1;
    m->pump_n = 0;
    m->pump_t = 0;
    m->pump_angle = pp_param(w, owner, PP_COL_ANGLE);
}

static void pw_shoot(World *w, Entity *o)
{
    Sm4shMscWork *m = &sm4sh_ext(o)->mw;
    s32 k = m->pump_n > 7 ? 7 : m->pump_n;
    sm4sh_weapon_generate(w, o, PW_ARTICLE);
    Entity *wt = NULL;
    for (s32 i = w->nentities - 1; i >= 0 && !wt; i--) {   // (the one just made: the newest unplaced water of this owner)
        Entity *v = &w->entities[i];
        if (!sm4sh_is_weapon(v) || sm4sh_wext(v)->removed || !sm4sh_wext(v)->created || article_owner(w, v) != o) continue;
        const Sm4shWeaponDef *vd = sm4sh_weapon_def(w, v);
        if (vd && vd->art == S4ART_PWATER && !sm4sh_wext(v)->iint[PW_AGE] && sm4sh_wext(v)->ifloat[PW_RATIO] == 0.0F) wt = v;
    }
    if (!wt) return;
    Sm4shWeaponExt *x = sm4sh_wext(wt);
    f32 r = m->pump_ratio, lr = (f32)o->posture.facing, sn, cs;
    f32 sp = sm4sh_art_param(w, wt, PW_COL_SPEED) + sm4sh_art_param(w, wt, PW_COL_SPEED_ADD) * r;
    sm4sh_sincos((m->pump_angle + kPwAim[k]) * 0.0174532925F, &sn, &cs);
    x->lr = (s8)o->posture.facing;
    wt->posture.facing = x->lr;
    x->speed[0] = sp * cs * lr;
    x->speed[1] = sp * sn;
    x->ifloat[PW_RATIO] = r > 0.0F ? r : 1e-6F;
    x->situation = 2;
    wt->posture.pos = wt->posture.pos_prev = v3(o->posture.pos.x + kPwFwd[k] * lr, o->posture.pos.y + kPwUp[k], o->posture.pos.z);
    pw_reaction(w, wt);
}

void sm4sh_artm_pump_step(World *w, Entity *o)
{
    Sm4shExt *ox = sm4sh_ext(o);
    Sm4shMscWork *m = &ox->mw;
    if (!m->pump_on) return;
    if (ox->status != MARIO_LW_SHOOT || strcmp(sm4sh_char(w, o)->base.name, "mario")) {   // (the pump goes with the shoot)
        m->pump_on = 0;
        return;
    }
    if (ox->status_age > 0) {   // (the exec: not on the tick its init ran, which set the angle; it runs before the main from the next)
        f32 y = ox->pad.stick[1], a0 = pp_param(w, o, PP_COL_ANGLE), t, st = pp_param(w, o, PP_COL_STEP);
        t = y >= 0.0F ? a0 + (pp_param(w, o, PP_COL_UP) - a0) * y : a0 + (-pp_param(w, o, PP_COL_DOWN) - a0) * -y;
        f32 dd = t - m->pump_angle;
        m->pump_angle += dd > st ? st : dd < -st ? -st : dd;
    }
    if ((f32)m->pump_n >= pp_param(w, o, PP_COL_NUM)) return;
    if (--m->pump_t > 0) return;
    pw_shoot(w, o);
    m->pump_t = (s8)pp_param(w, o, PP_COL_SPAN);
    m->pump_n++;
}

static void pw_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->iint[PW_AGE] = 1;
    if (x->speed[0] != 0.0F || x->speed[1] != 0.0F) {   // (the splash and the vanish stand: their speed is gone after the main that began them)
        x->speed[1] -= sm4sh_art_param(w, e, PW_COL_GRAV);
        e->posture.pos.x += x->speed[0];
        e->posture.pos.y += x->speed[1];
    }
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->situation = 2;
}

static void pw_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 hy;
    if (x->status == 0 && sm4sh_weapon_floor_cross(w, (Vec2){ e->posture.pos_prev.x, e->posture.pos_prev.y }, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &hy))
        x->touch |= 8;
    if (x->status == 0) x->touch |= sm4sh_weapon_stage_touch(w, e) & 6;
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

static bool pw_sys(World *w, Entity *e, u32 id, u32 sel, const u32 *a, u32 n, u32 *ret)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    (void)w, (void)a, (void)n;
    switch (SYS(id, sel)) {
    case SYS(0x2E, 0x2726): *ret = x->hit_any; x->hit_any = 0; return true;   // its box hit since its last main: the splash
    case SYS(0x1A, 0x2722): *ret = x->touch != 0; x->touch = 0; return true;   // a stage touch: the splash
    case SYS(0x11, 0xA): { f32 v = x->speed[0]; u32 u; memcpy(&u, &v, sizeof u); *ret = u; return true; }   // KineticModule: its speed (its main turns its
    case SYS(0x11, 0xB): { f32 v = x->speed[1]; u32 u; memcpy(&u, &v, sizeof u); *ret = u; return true; }   //  model along it: presentation)
    case SYS(0x14, 4): return true;   // (its rotation: presentation)
    default: return false;
    }
}

// --- the hooks (sm4sh_art_dhj.c forwards) ---
void sm4sh_artm_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d)
{
    if (d->art == S4ART_ILLUSION) ill_generate(w, e, owner);
    if (d->art == S4ART_CANNON) cb_generate(w, e, owner);
    if (d->art == S4ART_BREATH) br_generate(w, e, owner, d);
    if (d->art == S4ART_YSTAR) ys_generate(w, e, owner);
    if (d->art == S4ART_HYDRANT) hy_generate(w, e, owner);
    if (d->art == S4ART_ASHOOTER || d->art == S4ART_HKNUCKLE) rk_generate(w, e, owner);
    if (d->art == S4ART_GRENADE) gl_generate(w, e, owner);
    if (d->art == S4ART_GBOMB) gb_generate(w, e, owner);
    if (d->art == S4ART_HOOP) hh_generate(w, e, owner);
    if (d->art == S4ART_PWATER) {   // (placed and sent off by its pump: pw_shoot)
        sm4sh_wext(e)->speed[0] = sm4sh_wext(e)->speed[1] = 0.0F;
        sm4sh_wext(e)->situation = 2;
    }
    if (d->art == S4ART_HWATER) {   // (placed and sent off by its hydrant: hy_shoot)
        sm4sh_wext(e)->speed[0] = sm4sh_wext(e)->speed[1] = 0.0F;
        sm4sh_wext(e)->situation = 2;
    }
}

void sm4sh_artm_kinetic(World *w, Entity *e, const Sm4shWeaponDef *d, s32 kin)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (d->art == S4ART_CANNON) cb_kinetic(w, e, kin);
    if (d->art == S4ART_HYDRANT) hy_kinetic(w, e, kin);
    if (d->art == S4ART_GRENADE || d->art == S4ART_GBOMB) gl_kinetic(w, e, kin);
    x->kin = (u8)kin;
    x->straight = 0;
}

bool sm4sh_artm_move(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    if (d->art == S4ART_ILLUSION) {
        ill_move(w, e);
        return true;
    }
    if (d->art == S4ART_CANNON) {
        cb_move(w, e);
        return true;
    }
    if (d->art == S4ART_BREATH) {
        br_move(w, e);
        return true;
    }
    if (d->art == S4ART_YSTAR) {
        ys_move(w, e);
        return true;
    }
    if (d->art == S4ART_HYDRANT) {
        hy_move(w, e);
        return true;
    }
    if (d->art == S4ART_HWATER) {
        hw_move(w, e);
        return true;
    }
    if (d->art == S4ART_PWATER) {
        pw_move(w, e);
        return true;
    }
    if (d->art == S4ART_ASHOOTER || d->art == S4ART_HKNUCKLE) {
        rk_move(w, e);
        return true;
    }
    if (d->art == S4ART_GRENADE) {
        gl_move(w, e);
        return true;
    }
    if (d->art == S4ART_GBOMB) {
        gb_move(w, e);
        return true;
    }
    if (d->art == S4ART_HOOP) {
        hh_move(w, e);
        return true;
    }
    return false;
}

bool sm4sh_artm_contact(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    if (d->art == S4ART_CANNON) {
        cb_contact(w, e);
        return true;
    }
    if (d->art == S4ART_BREATH) {
        br_contact(w, e);
        return true;
    }
    if (d->art == S4ART_HYDRANT) {
        hy_contact(w, e);
        return true;
    }
    if (d->art == S4ART_HWATER) {
        hw_contact(w, e);
        return true;
    }
    if (d->art == S4ART_PWATER) {
        pw_contact(w, e);
        return true;
    }
    if (d->art == S4ART_ASHOOTER || d->art == S4ART_HKNUCKLE) {
        rk_contact(w, e, d);
        return true;
    }
    if (d->art == S4ART_GRENADE) {
        gl_contact(w, e);
        return true;
    }
    if (d->art == S4ART_GBOMB) {
        gb_contact(w, e);
        return true;
    }
    if (d->art == S4ART_HOOP) {
        hh_contact(w, e);
        return true;
    }
    (void)w;
    (void)e;
    return d->art == S4ART_ILLUSION;   // (it touches nothing: it stands where its owner stood)
}

bool sm4sh_artm_resolve(World *w, Entity *e, const Sm4shWeaponDef *d, s32 hitlag)
{
    if (d->art == S4ART_CANNON) return cb_resolve(w, e);
    if (d->art == S4ART_PWATER) {   // (on through its hit, no stop; its next main reads the hit: the splash)
        sm4sh_wext(e)->hit_any = 1;
        return true;
    }
    if (d->art == S4ART_HYDRANT && sm4sh_wext(e)->status == HY_ST_SMASH) {   // launched, its hit stops it for the hit's hitlag, its box's multiplier left out
        s32 best = -1;                                                         // (13.65 on Pac-Man: 10, his 15; sp_pacman_lw_smash 492 .. 501)
        const s8 me = (s8)entity_index(w, e);
        for (u32 i = 0; i < w->hitlog.n; i++) {
            const HitEvent *ev = &w->hitlog.ev[i];
            if (ev->attacker != me || ev->hitbox < 0 || ev->kind != SM_HEV_HIT) continue;
            const s32 n = sm4sh_hitlag_frames(w, sm4sh_stale_damage(w, e, &e->hit.hb[ev->hitbox]), 1.0F);
            if (n > best) best = n;
        }
        (void)hitlag;
        if (best >= 0) sm4sh_wext(e)->stop = (u8)(best > 255 ? 255 : best);
        return true;
    }
    if (d->art == S4ART_BREATH || d->art == S4ART_YSTAR || d->art == S4ART_HYDRANT || d->art == S4ART_HWATER || d->art == S4ART_ASHOOTER || d->art == S4ART_HOOP) return true;   // (no stop, on through what it hits)
    (void)w, (void)e;
    return d->art == S4ART_ILLUSION;   // (no stop, on through its hit: sp_fox_s_illusion 421 .. 424)
}

bool sm4sh_artm_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(c->w, c->e);
    u32 sel = n ? a[0] : 0;
    *ret = 0;
    if (d && d->art == S4ART_CANNON) return cb_sys(c->w, c->e, id, sel, a, n, ret);
    if (d && d->art == S4ART_BREATH) return br_sys(c->w, c->e, id, sel, a, n, ret);
    if (d && d->art == S4ART_HYDRANT) return hy_sys(c->w, c->e, id, sel, a, n, ret);
    if (d && d->art == S4ART_HWATER) return hw_sys(c->w, c->e, id, sel, a, n, ret);
    if (d && d->art == S4ART_PWATER) return pw_sys(c->w, c->e, id, sel, a, n, ret);
    if (d && (d->art == S4ART_ASHOOTER || d->art == S4ART_HKNUCKLE)) return rk_sys(c->w, c->e, id, sel, a, n, ret);
    if (d && (d->art == S4ART_GRENADE || d->art == S4ART_GBOMB)) return gl_sys(c->w, c->e, id, sel, a, n, ret);
    if (d && d->art == S4ART_HOOP) return hh_sys(c->w, c->e, id, sel, a, n, ret);
    return false;
}
