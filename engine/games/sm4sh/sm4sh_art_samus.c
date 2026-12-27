// sm4sh_art_samus.c — Samus's homing Missile (missile, kind 72) and Morph Ball Bomb (bomb, kind 71) (PB-W-S4-SAMUS).
// Both run their own MSC (fighter/samus/script/msc/<w>/<w>.mscsb) on the shared article machinery of sm4sh_weapon.c. Their MSC only counts their
// life (instance int 7) and asks for their stage touch; the flight their kinetic type 5 runs, the missile's homing, the bomb's fall and bounce and
// its explosion's lift of Samus are the game's code, fitted to the Cemu recordings named at each rule (claims sm4sh.samus.*). The Super Missile
// (supermissile, kind 76) is sm4sh_art_vet.c's.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))
#define DEG 0.0174532925F

bool sm4sh_arts_is(const Sm4shWeaponDef *d) { return d && (d->art == S4ART_HMISSILE || d->art == S4ART_SBOMB || d->art == S4ART_CSHOT); }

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

// --- the homing Missile (claims sm4sh.samus.missile-*) -----------------------------------------------------------------------------------------
// Its parameters (Samus's vl group 21, the special's row): 0 its life 102 (instance int 7, which its MSC counts down; the game's code sets it), 1 the
// frames it homes 56, 2 its speed 1.3, 3 the slow-down after them 0.95 a tick, 5 its turn a tick 0.57 degrees (4 0.5, 6 40.1 and 7 1: not read here)
enum { HM_LIFE = 0, HM_HOME = 1, HM_SPEED = 2, HM_SLOW = 3, HM_TURN = 5 };
// It turns toward its target only when the target's direction is more than this off its own (in degrees; fitted: every one of the 112 ticks of
// sp_samus_s_homing 398 .. 454 and _air 418 .. 474 turns or holds as this rule says, aimed at the target's hip as posed on that tick)
#define HM_DEAD_DEG 1.0F

// Its target: the nearest fighter that is not its owner's (by the distance to the hip, joint 3), aimed at that hip. With no
// foe it flies straight.
static bool missile_target(World *w, const Entity *e, Vec2 *out)
{
    const Entity *o = article_owner(w, e);
    f32 best = 0.0F;
    bool any = false;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *v = &w->entities[i];
        if (v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_SM4SH || v == o || v->fighter.role == SM_BODY_COMPANION) continue;
        const Sm4shExt *vx = sm4sh_cext(v);
        if (vx->sit_none || vx->status == S4ST_DEAD || vx->status == S4ST_REBIRTH || vx->status == S4ST_STANDBY) continue;
        Vec3 p = v->posture.pos;
        s16 hip = sm4sh_joint_bone(sm4sh_char(w, v), 3);
        Mat43 m[SM_MAX_BONES];
        u32 n = hip >= 0 ? sm4sh_pose_world(w, v, m) : 0;
        if (hip >= 0 && (u32)hip < n) p = v3(m[hip].m[3][0], m[hip].m[3][1], m[hip].m[3][2]);
        f32 dx = p.x - e->posture.pos.x, dy = p.y - e->posture.pos.y, dd = dx * dx + dy * dy;
        if (!any || dd < best) best = dd, any = true, *out = (Vec2){ p.x, p.y };
    }
    return any;
}

// Made flying along its owner's facing at column 2, shown unmoved on its first tick (sp_samus_s_homing 397: (1.3, 0))
static void missile_generate(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->iint[7] = (s32)sm4sh_art_param(w, e, HM_LIFE);
    x->heading = x->lr < 0 ? 180.0F * DEG : 0.0F;
    x->speed[0] = sm4sh_art_param(w, e, HM_SPEED) * (f32)x->lr, x->speed[1] = 0.0F;
    x->straight = 1;
    x->kin = 5;
    x->stand_age = 0;
}

// Each tick of its flight: for its first column-1 frames it turns by column 5 toward its target when the target is more than HM_DEAD_DEG off its way
// (seen from where it is before this tick's step: the turns of 398 .. 401, the holds of 402 .. 405 in sp_samus_s_homing), then it keeps its way and
// slows by column 3 a tick (455: 1.235, 456: 1.17325 ..); then it steps along its way.
static void missile_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 0) {   // (its explosion: where it was)
        x->speed[0] = x->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    if (x->created) {
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    if (x->stand_age < 255) x->stand_age++;   // (the ticks since it was made)
    f32 spd = sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]);
    if ((f32)x->stand_age <= sm4sh_art_param(w, e, HM_HOME) + 1.0F) {
        Vec2 t;
        if (missile_target(w, e, &t)) {
            f32 want = sm4sh_atan2(t.y - e->posture.pos.y, t.x - e->posture.pos.x);
            f32 diff = want - x->heading;
            while (diff > 180.0F * DEG) diff -= 360.0F * DEG;
            while (diff < -180.0F * DEG) diff += 360.0F * DEG;
            f32 turn = sm4sh_art_param(w, e, HM_TURN) * DEG;
            if (diff > HM_DEAD_DEG * DEG) x->heading += turn;
            else if (diff < -HM_DEAD_DEG * DEG) x->heading -= turn;
        }
    } else {
        spd *= sm4sh_art_param(w, e, HM_SLOW);
    }
    f32 sn, cs;
    sm4sh_sincos(x->heading, &sn, &cs);
    x->speed[0] = cs * spd, x->speed[1] = sn * spd;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->situation = 2;
}

// --- the Morph Ball Bomb (claims sm4sh.samus.bomb-*) -------------------------------------------------------------------------------------------
// Its parameters (Samus's vl group 27, the special's row): 0 its fuse 72 (instance int 7: its MSC reads the column and counts it down), 4 its
// gravity 0.03, 5 its fall's limit 1.2, 6 the pop up it is made with 0.5, 7 what a floor bounce keeps 0.6 (1 40, 2 2, 3 0.1, 8 0.2: not read here)
enum { SB_FUSE = 0, SB_GRAVITY = 4, SB_FALL_MAX = 5, SB_POP = 6, SB_BOUNCE = 7 };
// Its ground point: 2.5 under its middle, standing 0.01 over the floor it bounces on (sp_samus_lw_ground 432, _air 456: 2.51 over FD's floor)
#define SB_GROUND_DY 2.5F
// The explosion's search box (its motion 4's game script: Search_Collision size 7.38 at its middle, one frame) finding its owner's body lifts her: her
// status 0x15F (the down special's lift, from her first special status 0x152) on her next update, whose MSC goes on to 0x161 in the air (sp_samus_lw_ground
// 460 -> 461, _air 474 -> 475, _hit 540 -> 541: standing in Wait each time)
#define SB_SEARCH_R 7.38F
#define SB_OWNER_LIFT 0xD

static void bomb_generate(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->speed[0] = 0.0F, x->speed[1] = sm4sh_art_param(w, e, SB_POP);   // (shown on its first tick, unmoved: sp_samus_lw_ground 390, 0.5)
    x->iint[3] = x->iint[4] = (s32)sm4sh_art_param(w, e, SB_FUSE);   // (the probe's life reads the fuse, 72, all along: its MSC counts int 7)
    x->kin = 5;
    x->situation = 2;
}

// The fall: its gravity taken before the step (391: 0.47, moved 0.47), its speed held at column 5 down
static void bomb_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 0 || x->created) {
        if (x->status != 0) x->speed[0] = x->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    x->speed[1] -= sm4sh_art_param(w, e, SB_GRAVITY);
    f32 lim = sm4sh_art_param(w, e, SB_FALL_MAX);
    if (lim > 0.0F && x->speed[1] < -lim) x->speed[1] = -lim;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->situation = 2;
}

// Whether the owner's state lets the lift take her: her free statuses and her own down special's (the recordings lift her from Wait only; the
// others are assumed, claim sm4sh.samus.bomb-lift)
static bool owner_liftable(const World *w, const Entity *o)
{
    const Sm4shExt *ox = sm4sh_cext(o);
    s32 st = ox->status, first = sm4sh_char(w, o)->msc_first;
    if (st >= first + 0xB && st <= first + 0xF) return true;   // (0x15D .. 0x161: the down special, the ball)
    switch (st) {
    case S4ST_WAIT: case S4ST_WALK: case S4ST_WALK_BRAKE: case S4ST_DASH: case S4ST_RUN: case S4ST_RUN_BRAKE: case S4ST_TURN: case S4ST_TURN_DASH:
    case S4ST_TURN_RUN: case S4ST_SQUAT: case S4ST_SQUAT_WAIT: case S4ST_SQUAT_RV: case S4ST_LANDING: case S4ST_LANDING_LIGHT: case S4ST_JUMP:
    case S4ST_JUMP_AERIAL: case S4ST_FALL: case S4ST_FALL_AERIAL:
        return true;
    default:
        return false;
    }
}

// An instance float of the owner's (the slots of sm4sh_msc_sys.c set_float), set while she stands in a common status
static void owner_ifloat(Sm4shExt *ox, u32 id, f32 v)
{
    for (u32 pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < 8; i++)
            if (ox->mw.ifloat_id[i] == id + 1 || (pass && ox->mw.ifloat_id[i] == 0)) {
                ox->mw.ifloat_id[i] = id + 1;
                ox->mw.ifloat[i] = v;
                return;
            }
}

// The explosion's first tick: its search box against its owner's hurtboxes. A find hands her the lift's angle in her instance float 0x2F, which her
// 0x161 init turns into her lift's speed (column 14 of her down special's row, 1.9). The angle leans her away from the bomb by its distance across
// alone, whatever its height: as from a point SB_LEAN_DY under her by the bomb's x (fitted: sp_samus_lw_ground 461 and _air 473, the bomb 0.0075 right
// of her at 3.1 and 9.18 up, both (-0.00151, 1.9); _hit 541, 0.1992 right, (-0.0400, 1.8996))
#define SB_OWNER_ANGLE 0x2Fu
#define SB_LEAN_DY 9.46F
static void bomb_search(World *w, Entity *e)
{
    Entity *o = owner_fighter(w, e);
    if (!o || o->hit.body.state >= SM_HURT_INTANGIBLE || !owner_liftable(w, o)) return;
    Vec3 c = e->posture.pos;
    for (u32 k = 0; k < o->hit.body.nhurt; k++) {
        const Hurtbox *hu = &o->hit.hurt[k];
        if (!hit_test_capsules(c, c, SB_SEARCH_R, hu->wa, hu->wb, hu->radius)) continue;
        Sm4shExt *ox = sm4sh_ext(o);
        owner_ifloat(ox, SB_OWNER_ANGLE, sm4sh_atan2(SB_LEAN_DY, o->posture.pos.x - c.x));
        ox->mw.special = 3;   // (a status of the down special: its MSC lines and its parameter row, sm4sh_msc_status)
        ox->next_status = sm4sh_char(w, o)->msc_first + SB_OWNER_LIFT;
        return;
    }
}

// The stage under the falling bomb: its ground point crossing a floor bounces it, 0.01 over the line with column 7 of its speed up (sp_samus_lw_ground
// 432: -0.76 -> 0.456; _air 456: -1.12 -> 0.672), the touch its MSC reads (GroundModule 0x2722) on that tick
static void bomb_contact(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 0 || x->created) return;
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    f32 fy = 0.0F;
    if (p1.y < p0.y && sm4sh_weapon_floor_cross(w, (Vec2){ p0.x, p0.y - SB_GROUND_DY }, (Vec2){ p1.x, p1.y - SB_GROUND_DY }, &fy)) {
        e->posture.pos.y = fy + SB_GROUND_DY + 0.01F;
        x->speed[1] = -x->speed[1] * sm4sh_art_param(w, e, SB_BOUNCE);
        x->situation = 0;   // (the probe's ground flag is up on the bounce's tick)
        x->touch |= 8;
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

// After its main of the tick: the explosion its main started (its fuse's end) searches at once (the owner's change on her next update)
void sm4sh_arts_after_main(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (d->art != S4ART_SBOMB || x->status != 1 || x->searched) return;
    x->searched = 1;
    bomb_search(w, e);
}

// --- the Charge Shot (claim sm4sh.samus.cshot) ------------------------------------------------------------------------------------------------
// Made held by SpecialNStart's GENERATE_ARTICLE_ENABLE(0) (status 0: at her arm cannon, no box), let go by SpecialNFire / FireMax's SHOOT_EXIST_ARTICLE(0)
// into status 1. Its status 1 init (cshot.mscsb script_60) reads its instance float 1 (the charge, 0 .. 1) and 5 (the way: her facing), which the
// game's code sets at the shoot: speed column 2 + (column 3 - column 2) x charge (Samus's vl group 18: 1.8 .. 3.2) along column 1's angle (0), and its
// main hands the charge to AttackModule 0x2730, the blend of its game script's two boxes (ATK_LERP(0, 1): 3 damage and size 1.9 .. 25 and size 8).
// The charge is her instance int 0x11000002 (the frames charged, kept between charges) over her neutral special's float 0x5000002 (112)
#define CS_CHARGE_INT 0x11000002u
#define CS_CHARGE_FULL 0x5000002u
// Where the shoot puts it: 3.9693 ahead of and 10.0387 above her (sp_samus_n_fire 342, sp_samus_n_full 422: the same at both charges); the shot motion's
// frame 2
#define CS_SHOOT_X 3.9693F
#define CS_SHOOT_Y 10.0387F
// Her neutral special's statuses it is held through (0x157 .. 0x15C, from her first special status 0x152): out of them before the shoot it goes
#define CS_OWNER_FIRST 5
#define CS_OWNER_LAST 0xA
// The Mii Gunner's Charge Blast is the same article (gunnercharge.mscsb: the same status scripts, the same charge int 0x11000002 over float 0x5000002,
// 120): its row gives the shoot's place (13.2506 ahead, 6.0415 up: mii_g_n_full 534, mii_g_an 409) and it is held through his 0x157 .. 0x15E (the
// air's 0x15D / 0x15E; claim sm4sh.mii.charge-blast)
static bool cshot_gunner(const Sm4shWeaponDef *d) { return !strcmp(d->name, "gunnercharge"); }

static void cshot_generate(Entity *e, Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->situation = 2;
    x->lr = 0;
    e->posture.facing = owner->posture.facing;
    x->kin = 0;
}

bool sm4sh_arts_held(World *w, const Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_CSHOT && d->article == article && sm4sh_cwext(e)->status == 0) return true;
    }
    return false;
}

void sm4sh_arts_shoot(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Entity *o = owner_fighter(w, e);
    if (!o || d->art != S4ART_CSHOT) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 full = sm4sh_work_float(w, o, CS_CHARGE_FULL);
    f32 c = full > 0.0F ? (f32)sm4sh_work_int(w, o, CS_CHARGE_INT) / full : 1.0F;
    x->ifloat[1] = c < 0.0F ? 0.0F : c > 1.0F ? 1.0F : c;
    x->lr = (s8)o->posture.facing;
    e->posture.facing = x->lr;
    x->ifloat[5] = (f32)x->lr;
    f32 dx = d->shoot_dx != 0.0F ? d->shoot_dx : CS_SHOOT_X, dy = d->shoot_dx != 0.0F ? d->shoot_dy : CS_SHOOT_Y;
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + dx * (f32)x->lr, o->posture.pos.y + dy, 0.0F);
    x->situation = 2;
}

// Held: at her arm cannon as her pose has it (its place is not compared: no box), gone if she leaves the neutral special; flying: unmoved on the
// shoot's tick (its place and speed shown: sp_samus_n_full 422, 3.15), then a straight step a tick
static void cshot_move(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status == 0) {
        Entity *o = owner_fighter(w, e);
        s32 first = o ? sm4sh_char(w, o)->msc_first : 0;
        s32 last = cshot_gunner(d) ? 0xC : CS_OWNER_LAST;
        if (!o || sm4sh_cext(o)->status < first + CS_OWNER_FIRST || sm4sh_cext(o)->status > first + last) {
            x->removed = 1;
            return;
        }
        x->lr = 0;   // (the probe reads its facing 0 while held: sp_samus_n_full 313 .. 421)
        if (d->hold_joint >= 0) sm4sh_art_hold_place(w, e, o);
        else e->posture.pos = o->posture.pos;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    if (x->status_frame < 1.0F && x->shoot_pending) {
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->situation = 2;
}

// AttackModule 0x2730 (power): its two boxes blended by the charge into box 0 (the game script's ATK_LERP(0, 1)): damage, growths, size and hitlag by
// the charge (sp_samus_n_fire, c 0.25: 8.5, kbg 47, bkb 18, size 3.425, hitlag 0.925; sp_samus_n_full, c 27/28: 24.2143, 61, 29, 7.78214, 0.7107),
// the angle box 0's under half a charge and box 1's from it (361 at 0.25, 40 at 0.964: the cut is assumed)
static void cshot_lerp(Entity *e, f32 c)
{
    Hitbox *a = &e->hit.hb[0], *b = &e->hit.hb[1];
    if (a->state == SM_HB_OFF || b->state == SM_HB_OFF) return;
#define LERP(f) a->f = a->f + (b->f - a->f) * c
    LERP(damage);
    LERP(kbg);
    LERP(bkb);
    LERP(wkb);
    LERP(radius);
    LERP(hitlag_mul);
    LERP(sdi_mul);
    LERP(shield_damage);
#undef LERP
    a->kbg = (f32)(s32)a->kbg, a->bkb = (f32)(s32)a->bkb, a->wkb = (f32)(s32)a->wkb;   // (whole numbers, as the probe reads them: Fox's launch at 61 / 29, 470)
    if (c >= 0.5F) a->angle = b->angle, a->element = b->element;
    b->state = SM_HB_OFF;
}

// --- the hooks (from sm4sh_art_vet.c's and sm4sh_weapon.c's) ------------------------------------------------------------------------------------

void sm4sh_arts_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d)
{
    (void)owner;
    if (d->art == S4ART_HMISSILE) missile_generate(w, e);
    if (d->art == S4ART_SBOMB) bomb_generate(w, e);
    if (d->art == S4ART_CSHOT) cshot_generate(e, owner);
}

// The kinetic types their statuses ask (init_settings): the flight above in status 0, still in the explosion (status 1)
void sm4sh_arts_kinetic(World *w, Entity *e, const Sm4shWeaponDef *d, s32 kin)
{
    (void)w;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->kin = (u8)kin;
    x->straight = (d->art == S4ART_HMISSILE && x->status == 0) || (d->art == S4ART_CSHOT && x->status == 1);   // (its own flight: art_contact tests the stage and the blast zone of a straight one)
    if (x->status != 0 && d->art != S4ART_CSHOT) x->speed[0] = x->speed[1] = 0.0F;   // (the explosion stands: its speed reads 0 on its first tick, sp_samus_lw_ground 460)
}

bool sm4sh_arts_move(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    if (d->art == S4ART_HMISSILE) missile_move(w, e);
    if (d->art == S4ART_SBOMB) bomb_move(w, e);
    if (d->art == S4ART_CSHOT) cshot_move(w, e, d);
    return true;
}

// Their stage touches (true when handled: the missile's are the straight shots' of art_contact)
bool sm4sh_arts_contact(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    if (d->art != S4ART_SBOMB) return false;
    bomb_contact(w, e);
    return true;
}

// The natives of their MSC that the shared article table does not answer, read off the systraces of sp_samus_s_homing / sp_samus_lw_*.
bool sm4sh_arts_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(c->w, c->e);
    if (!sm4sh_arts_is(d)) return false;
    u32 sel = n ? a[0] : 0;
    *ret = 0;
    switch (SYS(id, sel)) {
    // the article's own 0xA, the bomb's at its floor touch: it turns about (its facing -1 from its bounce on, sp_samus_lw_ground 432; the bounce
    // itself is bomb_contact's)
    case SYS(0x21, 0xA): {
        Sm4shWeaponExt *x = sm4sh_wext(c->e);
        x->lr = (s8)-x->lr;
        c->e->posture.facing = x->lr;
        return true;
    }
    // GroundModule 0x2722 (mask): the stage touched this tick (the bomb's bounce; the missile's touch is its explosion)
    case SYS(0x1A, 0x2722): {
        Sm4shWeaponExt *x = sm4sh_wext(c->e);
        if (d->art == S4ART_SBOMB) {
            *ret = (x->touch & 8) != 0;
            return true;
        }
        return false;
    }
    default:
        break;
    }
    if (d->art != S4ART_CSHOT) return false;
    Sm4shWeaponExt *x = sm4sh_wext(c->e);
    switch (SYS(id, sel)) {
    // KineticModule 0x11 (energy, x, y) its speed (the shot's init); 0x15 its limit, 0xF its acceleration (0)
    case SYS(0x10, 0x11): if (n >= 4) x->speed[0] = asf_(a[2]), x->speed[1] = asf_(a[3]); *ret = 1; return true;
    case SYS(0x10, 0xF): case SYS(0x10, 0x15): *ret = 1; return true;
    case SYS(0x2E, 0x2730): if (n >= 2) cshot_lerp(c->e, asf_(a[1])); return true;
    case SYS(0x15, 7): *ret = asu_(1.0F); return true;   // (its scale: the effect's size)
    // EffectModule 0x17 / 0x18 / 0x19 (handle, x, y, z): the Charge Blast's glow's place, turn and size (gunnercharge.mscsb script_53), drawn only
    case SYS(0x1C, 0x17): case SYS(0x1C, 0x18): case SYS(0x1C, 0x19): return true;
    case SYS(0x1C, 0xB): *ret = 0; return true;   // (the glow's making: no handle, so the scripts skip its moves)
    case SYS(0x1A, 0x2713): return true;
    default:
        return false;
    }
}
