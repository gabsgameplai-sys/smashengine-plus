// sm4sh_art_vet.c — the veterans' articles whose flight is the game's code (PB-S4-VETERANS): Ness's and Lucas's PK Thunder head and PK Flash /
// PK Freeze. Their MSC files (fighter/<f>/script/msc/<w>/<w>.mscsb) only count their life and ask for their touches; how they move, how the stick
// steers them and what happens when PK Thunder strikes its owner is fitted to the Cemu recordings named at each rule (claims sm4sh.pk.*). The
// shared article machinery (statuses, game scripts, hits) is sm4sh_weapon.c's; these are the hooks it calls for S4ART_PKTHUNDER / S4ART_PKFLASH.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

#define DEG 0.0174532925F

bool sm4sh_artv_is(const Sm4shWeaponDef *d)
{
    return d && (d->art == S4ART_PKTHUNDER || d->art == S4ART_PKFLASH || d->art == S4ART_WBIKE || d->art == S4ART_SMISSILE || sm4sh_artl_is(d) ||
                 sm4sh_arts_is(d) || sm4sh_artd_is(d));
}

// --- PK Thunder's head (claims sm4sh.pk.thunder-*) ---------------------------------------------------------------------------------------
// Its parameters (Ness's vl group 21, Lucas's 23): 0 the life (its MSC's), 1 the speed, 2 the first heading in degrees, 3 the stick's dead zone,
// 4 the turn in degrees a tick.
enum { PKT_SPEED = 1, PKT_ANGLE = 2, PKT_DEAD = 3, PKT_TURN = 4 };
// The owner's statuses relative to its first special status (0x152): the control while the head flies (0x15A) and PK Thunder 2 (0x15C).
enum { PKT_OWNER_CONTROL = 8, PKT_OWNER_ATTACK = 0xA };
// The owner's up special row (vl group 14, the special's row while 0x15C runs): 4 the gravity, 5 the speed, 6 the brake on the ground.
enum { PKT2_GRAVITY = 4, PKT2_SPEED = 5, PKT2_GROUND_BRAKE = 6 };
// The point of the owner the launch aims through from the head: 5 above its position (sp_lucas_hi_loop 437: the head at (-68.063, 3.130), Lucas
// at (-60, 0.01), the launch 13.121 degrees up; fitted on that recording alone)
#define PKT2_AIM_DY 5.0F

static void pkt_speed(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 sn, cs, v = sm4sh_art_param(w, e, PKT_SPEED);
    sm4sh_sincos(x->heading, &sn, &cs);
    x->speed[0] = v * cs, x->speed[1] = v * sn;
}

// Made flying along its first heading (90: straight up, whichever way its owner faces), standing on its first tick (the probe's ground flag
// reads 1 there and 0 after: sp_ness_hi_ground 399 / 400)
static void pkt_generate(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->heading = sm4sh_art_param(w, e, PKT_ANGLE) * DEG;
    x->straight = 1;
    x->kin = 0x30;
    x->situation = 0;
    x->pk_box = 1;
    pkt_speed(w, e);
}

// Each tick the owner's stick, past the dead zone on either axis, turns the heading toward itself: by the turn when it is 45 degrees or more
// away, else by that part of the turn (angle x turn / 45), the way the cross product says (clockwise when it points straight back). The turn
// shows on the tick the stick is held (sp_ness_hi_loop 405: the stick (-1, 0) and the step 98 degrees; 8 degrees a tick to 434; the same
// at 1.5 a tick, sp_lucas_hi_loop). The same rule as Brawl's head (brawl_art_pk.c thunder_exec).
static void pkt_steer(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Entity *o = article_owner(w, e);
    if (!o || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_SM4SH) return;
    f32 sx = sm4sh_cext(o)->pad.stick[0], sy = sm4sh_cext(o)->pad.stick[1], thr = sm4sh_art_param(w, e, PKT_DEAD);
    if (sm_absf(sx) <= thr && sm_absf(sy) <= thr) return;
    f32 sl = sm_sqrtf(sx * sx + sy * sy), vs, vc;
    sm4sh_sincos(x->heading, &vs, &vc);
    f32 ux = sx / sl, uy = sy / sl, dot = vc * ux + vs * uy, cr = vc * uy - vs * ux;
    f32 ang = sm4sh_atan2(cr < 0.0F ? -cr : cr, dot), turn = sm4sh_art_param(w, e, PKT_TURN) * DEG;
    f32 step = ang >= 0.7853982F ? turn : ang * turn / 0.7853982F;
    f32 h = x->heading + (cr > 0.0F ? step : -step);
    while (h < -6.2831855F) h += 6.2831855F;
    while (h > 6.2831855F) h -= 6.2831855F;
    x->heading = h;
}

// PK Thunder 2. While its owner steers it (status 0x15A), the head is in or out of the owner's body box: 8.333 either side of the owner and 12.333
// above and below a point 5 over its feet. It starts in the box; once it has left it, coming back in strikes the owner: the head is gone and the
// owner faces away from it and launches itself (0x15C) along the line from the head to that point (the angle facing-relative in its status float 6,
// which its main reads for the brake: Lucas's 0x15C at 471, `17: 0 1000006 -> 0.229`). Aimed upward from the ground, or in the air, it flies at the
// special row's speed along the line with the gravity off until its script's flag (column 4 the gravity then; sp_lucas_hi_loop 437 .. 491: (2.4347,
// 0.5675) after the head came in at 8.063 ahead, from 9.541; the gravity from 455 at 0.017); on the ground aimed down it slides along the ground at
// the speed, braking by column 6 (sp_ness_hi_loop2 444: in at 6.355 ahead from 8.354; 3.7, 3.62 ..); Ness's air launch brakes by column 6 along the line too. The box and the point are Brawl's
// (ftNessStatusUniqProcessSpecialHi::execFixPosCounter, brawl_ft_ness.c hi_fixpos), which both recordings bracket (claim sm4sh.pk.thunder2-box).
#define PKT2_BOX_X 8.333333F
#define PKT2_BOX_Y 12.333333F
static bool pkt_strike(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = article_owner(w, e);
    if (!o || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_SM4SH) return false;
    const Sm4shChar *ch = sm4sh_char(w, o);
    if (sm4sh_cext(o)->status != ch->msc_first + PKT_OWNER_CONTROL) return false;
    f32 sc = sm4sh_fp(w, o, SM4SH_FP_SIZE);
    f32 dx = o->posture.pos.x - e->posture.pos.x, dy = o->posture.pos.y + PKT2_AIM_DY * sc - e->posture.pos.y;
    bool in = sm_absf(dx) < PKT2_BOX_X * sc && sm_absf(dy) < PKT2_BOX_Y * sc;
    if (x->pk_box || !in) {
        x->pk_box = in && x->pk_box;
        return false;
    }
    f32 lr = dx >= 0.0F ? 1.0F : -1.0F;
    f32 ang = sm4sh_atan2(dy, dx * lr);
    x->removed = 1;
    o->posture.facing = (s32)lr;
    sm4sh_change_status(w, o, ch->msc_first + PKT_OWNER_ATTACK);
    sm4sh_work_float_set(w, o, 0x01000006u, ang);
    // (the landing's lag, instance float 0, which the landing's status reads: the game's code sets Ness's column 11, 24, at the launch, no MSC
    // writes it (sp_ness_hi_loop2 476: `17: 0 0 -> 24`, the landing at 40 / 24); Lucas's MSC sets his column 15 itself on its way to 0x15B)
    if (!strcmp(ch->base.name, "ness")) sm4sh_work_float_set(w, o, 0x00000000u, sm4sh_work_float(w, o, 0x08000000u | 11u));
    Sm4shExt *ox = sm4sh_ext(o);
    f32 sn, cs, v = sm4sh_work_float(w, o, 0x08000000u | PKT2_SPEED);
    sm4sh_sincos(ang, &sn, &cs);
    for (int i = 0; i < S4_KE_COUNT; i++)
        if (i != S4_KE_DAMAGE && i != S4_KE_JOSTLE) {
            sm4sh_energy_enable(o, i, false);
            ox->en[i].speed[0] = ox->en[i].speed[1] = 0.0F;
        }
    if (o->situation == SM_GROUND && dy <= 0.0F) {   // (the line more than 90 degrees from the floor's normal: a level floor's)
        sm4sh_energy_reset(w, o, S4_KE_STOP, 0, v * lr, 0.0F);
        ox->en[S4_KE_STOP].brake[0] = sm4sh_work_float(w, o, 0x08000000u | PKT2_GROUND_BRAKE);
    } else {
        sm4sh_energy_reset(w, o, S4_KE_STOP, 0, v * cs * lr, v * sn);
        // Ness's brakes along the line by column 6 from the launch, as on the ground (Cemu, air strike at 486: 3.7 at 49.6 degrees, 2.4 / 2.816 ->
        // 2.348 / 2.755 .. 0 at frame ~46); Lucas's has none until his own main's flag (sp_lucas_hi_loop 437 .. 470 at 2.5, then column 7)
        f32 b = !strcmp(ch->base.name, "ness") ? sm4sh_work_float(w, o, 0x08000000u | PKT2_GROUND_BRAKE) : 0.0F;
        ox->en[S4_KE_STOP].brake[0] = b * sm_absf(cs);
        ox->en[S4_KE_STOP].brake[1] = b * sm_absf(sn);
        if (o->situation != SM_AIR) {   // (off the ground with its first jump used, its frames in the air counted from the next tick: the game sets the air in the
            sm4sh_set_situation(w, o, SM_AIR);   // status's init, after the tick's ground correction; sp_lucas_hi_loop 437 jumps_used 1, air frames 0)
            ox->air_frames = -1;
        }
        ox->en[S4_KE_GRAVITY].speed[0] = ox->en[S4_KE_GRAVITY].speed[1] = 0.0F;
        sm4sh_gravity_accel(o, sm4sh_work_float(w, o, 0x08000000u | PKT2_GRAVITY));
    }
    sm4sh_energy_enable(o, S4_KE_STOP, true);
    return true;
}

// --- PK Flash / PK Freeze (claims sm4sh.pk.flash-*) -------------------------------------------------------------------------------------
// Their parameters (Ness's vl group 16, Lucas's 18): 0 the longest charge in frames, 1 / 2 the burst's size at no charge and at the longest, 3 the
// rise's angle from straight up in degrees (backward: Ness's 3, Lucas's -20 forward), 4 its speed, 5 the stick's pull a tick, 6 its gravity,
// 9 the burst's countdown (its MSC's instance int 9), 10 / 11 the burst's damage at no charge and per frame.
enum { PKF_LONGEST = 0, PKF_SIZE0 = 1, PKF_SIZE1 = 2, PKF_ANGLE = 3, PKF_SPEED = 4, PKF_PULL = 5, PKF_GRAVITY = 6, PKF_DAMAGE0 = 10, PKF_DAMAGE1 = 11 };
// The frames it has risen (instance int 10, which its MSC does not use).
enum { PKF_FRAMES = 10 };

// Made rising at its speed along its angle off straight up (backward of its owner's facing: Ness's (-0.0680, 1.2982), sp_ness_n_hold 396; Lucas's
// (0.4104, 1.1276), sp_lucas_n_hold 396), standing on its first tick as the head does
static void pkf_generate(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 sn, cs, v = sm4sh_art_param(w, e, PKF_SPEED);
    sm4sh_sincos(sm4sh_art_param(w, e, PKF_ANGLE) * DEG, &sn, &cs);
    x->speed[0] = -v * sn * (f32)x->lr, x->speed[1] = v * cs;
    x->straight = 1;
    x->kin = 0x30;
    x->situation = 0;
}

// Its rise: the stick's x pulls it by column 5 a tick, the gravity (column 6) slows the rise, both before the step (sp_ness_n_steer 400 .. 439:
// -0.068 + 0.01 a tick with the stick right, back by 0.01 with it left; 1.2752, 1.2522 .. up); the probe reads the x speed alone (its y is a
// gravity energy of its own, as the Gordo's)
static void pkf_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 0) {
        x->speed[0] = x->speed[1] = 0.0F;
        x->straight = 0;
        return;
    }
    const Entity *o = article_owner(w, e);
    f32 sx = o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? sm4sh_cext(o)->pad.stick[0] : 0.0F;
    x->speed[0] += sx * sm4sh_art_param(w, e, PKF_PULL);
    x->speed[1] -= sm4sh_art_param(w, e, PKF_GRAVITY);
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->situation = 2;
    x->iint[PKF_FRAMES]++;
}

// The detonate (the owner letting go of B, its ArticleModule 0x2719): after this tick's step it stops (status 1, its burst countdown), and its burst
// takes the charge: its damage column 10 + column 11 x the frames it rose, whole (12 after 24 frames, 19 after 44: sp_ness_n_hold 433, sp_ness_n_steer
// 453; Lucas's 11 after 24, sp_lucas_n_hold 424), its box's size from column 1 to 2 over the longest charge (10 x 1.0272, x 1.1332; Lucas's 10 x
// 0.8443). Its longest charge detonates it by itself (not recorded).
static void pkf_detonate(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = article_owner(w, e);
    f32 t = (f32)x->iint[PKF_FRAMES], T = sm4sh_art_param(w, e, PKF_LONGEST);
    f32 dmg = sm4sh_art_param(w, e, PKF_DAMAGE0) + sm4sh_art_param(w, e, PKF_DAMAGE1) * t;
    f32 s0 = sm4sh_art_param(w, e, PKF_SIZE0), s1 = sm4sh_art_param(w, e, PKF_SIZE1);
    x->atk_mul = (f32)(s32)dmg;
    x->size_mul = s0 + (s1 - s0) * (T > 0.0F && t < T ? t / T : 1.0F);
    x->straight = 0;
    x->speed[0] = x->speed[1] = 0.0F;
    if (o) sm4sh_art_status(w, o, 0, 1);
}

void sm4sh_artv_detonate(World *w, Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_PKFLASH && d->article == article && sm4sh_wext(e)->status == 0) pkf_detonate(w, e);
    }
}

// --- Wario's bike (claims sm4sh.wario.bike-*) --------------------------------------------------------------------------------------------
// Its parameters (Wario's vl group 16, 45 columns): 0 the drive's first speed, 3 the stick's acceleration, 4 the idle speed it slows to, 5 the top speed, 7 the slow-down a
// tick, 8 the lowest speed in the air, 10 the air's slow-down, 11 / 12 the speed under which it does not hit and the attack's power, 13 / 14 the
// gravity and the fall limit. The rule is Brawl's bike's (brawl_art_wario.c), these columns where Brawl's block has its offsets.
enum { WB_START = 0, WB_ACCEL = 3, WB_IDLE = 4, WB_TOP = 5, WB_DECEL = 7, WB_AIR_MIN = 8, WB_AIR_DECEL = 10, WB_ATK_SPEED = 11, WB_ATK_POWER = 12, WB_GRAVITY = 13,
       WB_FALL = 14, WB_RATE_MAX = 17, WB_RATE_MIN = 18, WB_WHEELIE_SPEED = 41, WB_WHEELIE_DECEL = 42 };
// Fitted (claim sm4sh.wario.bike-pitch): on the floor above 0.73 the drive gains 0.000131 a tick and the probe's y speed reads -0.00145 of its x speed
// (sp_wario_s_ground 400 .. 500: +0.000129 .. 0.000134 over the slow-down, ratio -0.00141 .. -0.00149; none from 501 at 0.7226), as if the bike rode
// pitched a little down; the game's wheel contacts are not modelled
#define WB_PITCH_SPEED 0.73F
#define WB_PITCH_GAIN 0.0001308F
#define WB_PITCH_Y -0.00145F
// Its statuses: 0 the start (standing under Wario), 2 the drive.
enum { WB_ST_START = 0, WB_ST_DRIVE = 2, WB_ST_WHEELIE = 3, WB_ST_TURN = 5, WB_ST_TURN_LOOP = 6, WB_ST_TURN_END = 7, WB_ST_FREE = 8, WB_ST_ALONE = 9 };
#define WB_TURN_BRAKE 15   // (column 15, 0.05: the turn's brake a tick)
#define WB_TURN_RATE 2.146F   // (the turn's start's animation rate: its 25 frames over 12 ticks, sp_wario_s_turn 430 .. 442; a fit)

// The drive's animation rate: from column 18 (0.5) to column 17 (5) by the speed's place between the idle speed (column 4) and the top speed on
// the floor, between the air's lowest speed (column 8) and the top in the air; the next tick's advance (sp_wario_s_ground 400 .. 516: 3.8158 after 2.0,
// 2.4454 after 1.4214, 0.5 after 0.6; 519 ..: 0.7025 after 0.59 in the air). Brawl's Drive::execFixPos Motion.setRate
static void bike_rate(World *w, Entity *e, bool air)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 lo = sm4sh_art_param(w, e, air ? WB_AIR_MIN : WB_IDLE), top = sm4sh_art_param(w, e, WB_TOP);
    f32 f1 = sm_absf(x->speed[0]) - lo, f2 = top - lo;
    if (f1 < 0.0F) f1 = 0.0F;
    else if (f1 > f2) f1 = f2;
    f32 r0 = sm4sh_art_param(w, e, WB_RATE_MIN), r1 = sm4sh_art_param(w, e, WB_RATE_MAX);
    x->rate = f2 > 0.0F ? r0 + f1 / f2 * (r1 - r0) : 1.0F;
}

static Entity *bike_rider(World *w, Entity *e)
{
    Entity *o = article_owner(w, e);
    if (!o || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_SM4SH) return NULL;
    const s32 r = sm4sh_cext(o)->status - sm4sh_char(w, o)->msc_first;
    return r == 0x12 || r == 0x13 || (r >= 0x15 && r <= 0x17) ? o : NULL;   // (riding: 0x164, the wheelie's 0x165 and the turn's 0x167 .. 0x169)
}

// Jumping off (0x16A, then 0x16B; the rider's A in the ride): the bike drives on riderless (its status 8, slowing as the drive does: s4a_wario_bike_off
// 420 .. 434, 2.5 less 0.015 a tick) and carries Wario until his SpecialSEscape's frame 10 sets status flag 0x2100000E (435), when he leaves it
// (sm4sh_msc_sys_s4x.c, wario_bike_leave) and it goes on alone (status 9). Off the stage's end the game makes it item 120 (a thrown bike, 472 ..):
// ours goes on falling as the article.
static Entity *bike_jumper(World *w, Entity *e)
{
    Entity *o = article_owner(w, e);
    if (!o || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_SM4SH) return NULL;
    s32 r = sm4sh_cext(o)->status - sm4sh_char(w, o)->msc_first;
    return (r == 0x18 || r == 0x19) && !sm4sh_work_flag(w, o, 0x2100000Eu) ? o : NULL;
}

// The rider stands where the bike is, after the bike's step (the probe's rider and bike agree on every tick), his motion's frame the bike's
static void bike_carry(World *w, Entity *e)
{
    Entity *o = bike_rider(w, e);
    if (!o) {
        if ((o = bike_jumper(w, e))) o->posture.pos = e->posture.pos;
        return;
    }
    o->posture.pos = e->posture.pos;
    sm4sh_ext(o)->frame = sm4sh_cwext(e)->frame;
    if (sm4sh_cwext(e)->status == WB_ST_DRIVE) o->posture.facing = sm4sh_cwext(e)->lr;   // (the rider faces as the bike, out of its turn: 486)
}

// The drive's speed (the stop at a hit holds it): from frame 11 on the floor it slows by column 7 to the idle speed (sp_wario_s_ground 410 .. 508:
// 2.0013, 1.9864 .. 0.6026, then 0.6); off the floor's end it leaves 0.01 up at the idle speed, slows by column 10 to column 8 and falls by column 13
// to column 14 (517 .. 530: 0.6, 0.59 .. 0.5; -0.06 a tick to -1.5). The stick pushed forward speeds it up (below); the turn is not recorded.
// The rider's stick x (0 without a rider).
static f32 bike_stick(World *w, Entity *e)
{
    const Entity *rd = bike_rider(w, e);
    return rd ? sm4sh_cext(rd)->pad.stick[0] : 0.0F;
}

// The rider's stick pushed the way the bike faces adds column 3 (0.15) times the push, up to the top speed (column 5, 2.5), on the floor and in
// the air, and in the air it keeps its speed off the floor's end (Brawl's Drive::execFixPos, brawl_art_wario.c drive_fixpos; s4a_wario_bike_fwd:
// 2.5 a tick held with the stick forward, along the floor and from 466 off its end to the blast line, 525)
static f32 bike_push(World *w, Entity *e, f32 v)
{
    f32 s = (f32)sm4sh_cwext(e)->lr, sx = bike_stick(w, e);
    if (!(sx * s > 0.0F)) return v;
    f32 top = sm4sh_art_param(w, e, WB_TOP);
    v += sm4sh_art_param(w, e, WB_ACCEL) * sx;
    if (sm_absf(v) > top) v = s * top;
    return v;
}

// The turn (claim sm4sh.wario.bike-turn, Tier 4: sp_wario_s_turn 430 .. 486; the game's code, its MSC asking for the statuses): the start (status 5)
// takes the drive's slow-down on its first tick, then it and the loop (6) brake by column 15 (0.05) a tick to a stop, which sets its status flag 3
// (the loop's MSC then goes to the end, 7); the start plays at 2.146 a tick (its motion over at 442), the loop and the end
// play at 1. The end stands its first tick, then drives the other way by the drive's rules: the idle speed (column 4), the rider's stick pushed
// that way adding column 3, the slow-down above the idle speed (466: -0.7501, 467: -0.8853 .. 470: -1.2906, then 0.0149 less a tick); the drive after
// it goes on at that speed, facing the new way (486). On the floor only: a turn off its end is not recorded.
static f32 bike_push(World *w, Entity *e, f32 v);
static void bike_carry(World *w, Entity *e);
// The wheelie (its status 3, claim sm4sh.wario.bike-wheelie; the game's code, sp_wario_s_wheelie 413 .. 492): its first tick sets the speed to column 41
// (2) along its facing, not moved (the drive's step that tick already moved it); then it slows by column 42 (0.01) a tick and rolls along the floor
// (1.99 at 414 .. 1.28 at 491; held through a hit's stop, 465 .. 466). Its motions (18 the start, 14 the loop, 22 the end, its MSC's) play at
// 1.25 a tick, the end at 5/3 (fits: 15 frames over 12 ticks, 413 .. 425; the end's 35 over 21, 470 .. 491). The rider is not carried at its
// place: he stands ahead of it by his own motion's root travel (SpecialSWheelieStart's 10.52 at its end: 425 Wario 1.6, the bike -8.92), his
// frame his own (sm4sh_msc_sys_s4x.c wario_bike_wheelie).
#define WB_WHEELIE_RATE 1.25F
#define WB_WHEELIE_END_RATE 1.6666666F
// The rider in the wheelie (his 0x165) follows the bike's motion and stands ahead of it by his own motion's root travel.
static void bike_rider_follow(World *w, Entity *e)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    const f32 rate = x->motion == 22 ? WB_WHEELIE_END_RATE : WB_WHEELIE_RATE;
    Entity *o = article_owner(w, e);
    if (o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH && sm4sh_cext(o)->status == sm4sh_char(w, o)->msc_first + 0x13) {
        // the rider's motion follows the bike's (its MSC's change sends it, 425 `2a: 2713 3 89e`), its frame set by the game's code at 5/3 a tick, its
        // rate read 1: the start 633 (held on its last frame, 15, until the bike's start ends: 422 .. 424), the loop 629 by the loop's ticks (the
        // bike's status int 2, held through a stop: 460 .. 466 18.33), looping on its 40, the end 637 on the bike's frame. run again after the bike's MSC main
        // (sm4sh_artv_after_main), so a motion its MSC changes reaches him the same tick: 425, 470
        Sm4shExt *ox = sm4sh_ext(o);
        const s32 want = x->motion == 18 ? 633 : x->motion == 14 ? 629 : x->motion == 22 ? 637 : -1;
        f32 f = 0.0F;
        if (want == 633) f = x->frame * (WB_WHEELIE_END_RATE / rate), f = f < 15.0F ? f : 15.0F;
        else if (want == 629) {
            f = (f32)x->sint[2] * WB_WHEELIE_END_RATE;
            while (f >= 40.0F) f -= 40.0F;
        } else if (want == 637) f = x->frame;
        if (want >= 0 && ox->motion != want) sm4sh_change_motion(w, o, want, f, 1.0F);
        else if (want >= 0) ox->frame = f;
        const Vec3 t = sm4sh_trans_at(w, o, ox->motion, ox->frame);
        o->posture.pos = e->posture.pos;
        o->posture.pos.x -= t.z * sm4sh_fp(w, o, SM4SH_FP_SIZE) * (f32)o->posture.facing;
    }
}

static void bike_wheelie_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const f32 s = (f32)x->lr;
    x->situation = 0;
    // (its status int 2 counts the loop's ticks, which its MSC reads against columns 39 and 40 (14, 40): the game's code; 1 on the loop's second tick,
    // held through a stop, 0 out of the loop: 426 .. 470, 471)
    x->sint[2] = x->motion == 14 ? x->sint[2] + 1 : 0;
    x->atk_mul = 1.0F;   // (its box the script's 5, no speed power: 460, 5.25 to Fox with the staleness)
    if (x->status_frame > 0.0F) {   // (its first tick's speed is set by the change, sm4sh_msc_sys_s4x.c wario_bike_wheelie)
        f32 v = x->speed[0] - s * sm4sh_art_param(w, e, WB_WHEELIE_DECEL);
        if (v * s < 0.0F) v = 0.0F;
        x->speed[0] = v;
        f32 nx = e->posture.pos.x + v, ny = e->posture.pos.y, hy;
        if (sm4sh_weapon_floor_cross(w, (Vec2){ nx, ny + 1.0F }, (Vec2){ nx, ny - 1.0F }, &hy)) ny = hy + 0.01F;
        e->posture.pos.x = nx;
        e->posture.pos.y = ny;
    }
    e->kin.ch[KIN_SELF] = v3(x->speed[0], 0.0F, 0.0F);
    const f32 rate = x->motion == 22 ? WB_WHEELIE_END_RATE : WB_WHEELIE_RATE;
    if (x->rate != rate) {   // (a motion its MSC starts at rate 1: its first step put right)
        if (x->frame > 0.0F) x->frame += rate - x->rate;
        x->rate = rate;
    }
    bike_rider_follow(w, e);
}

static void bike_turn_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 v = x->speed[0], lo = sm4sh_art_param(w, e, WB_IDLE), dec = sm4sh_art_param(w, e, WB_DECEL);
    bool pitch = sm_absf(v) > WB_PITCH_SPEED;
    if (x->status == WB_ST_TURN_END) {
        if (x->status_frame <= 0.0F) v = 0.0F;
        else {
            const f32 s = -(f32)x->lr;
            if (sm_absf(v) < lo) v = s * lo;
            else {
                v -= s * dec;
                if (sm_absf(v) < lo) v = s * lo;
            }
            x->lr = -x->lr;   // (the rider's push counts the new way)
            v = bike_push(w, e, v);
            x->lr = -x->lr;
            if (pitch) v += s * WB_PITCH_GAIN;
        }
    } else {
        const f32 s = v < 0.0F ? -1.0F : 1.0F;
        if (v == 0.0F) x->sflag |= 1u << 3;   // (stopped the tick before: 464 at 0, the end at 465)
        if (x->status == WB_ST_TURN && x->status_frame <= 0.0F) {
            v -= s * dec;
            if (pitch) v += s * WB_PITCH_GAIN;
        } else {
            f32 a = sm_absf(v) - sm4sh_art_param(w, e, WB_TURN_BRAKE);
            v = a > 0.0F ? s * a : 0.0F;
        }
    }
    x->speed[0] = v;
    x->speed[1] = 0.0F;
    f32 nx = e->posture.pos.x + v, ny = e->posture.pos.y, hy;
    if (sm4sh_weapon_floor_cross(w, (Vec2){ nx, ny + 1.0F }, (Vec2){ nx, ny - 1.0F }, &hy)) ny = hy + 0.01F;
    x->situation = 0;
    e->posture.pos.x = nx;
    e->posture.pos.y = ny;
    e->kin.ch[KIN_SELF] = v3(v, 0.0F, 0.0F);
    // (the start's motion is made at rate 1 by its MSC: its first step is put right here)
    if (x->status == WB_ST_TURN && x->status_frame == 1.0F) x->frame += WB_TURN_RATE - x->rate;
    x->rate = x->status == WB_ST_TURN ? WB_TURN_RATE : 1.0F;
    bike_carry(w, e);
}

static void bike_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    // (ridden down past the bottom blast line, it goes when its rider is KO'd: the rider's 0x164 ends and the bike with it, sp_wario_s_ground 610; a
    // rider's other ways off it are not recorded: it goes then too)
    const Entity *o = article_owner(w, e);
    if (x->status == WB_ST_FREE && !bike_jumper(w, e)) x->status = WB_ST_ALONE;
    if (x->status == WB_ST_DRIVE && x->status_frame > 0.0F && !bike_rider(w, e)) {
        if (bike_jumper(w, e)) x->status = WB_ST_FREE;
        else if (!(o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH && sm4sh_cext(o)->status == sm4sh_char(w, o)->msc_first + 0xF)) {
            x->removed = 1;
            return;
        }
    }
    if (x->status == WB_ST_TURN || x->status == WB_ST_TURN_LOOP || x->status == WB_ST_TURN_END) {
        bike_turn_move(w, e);
        return;
    }
    if (x->status == WB_ST_WHEELIE) {
        bike_wheelie_move(w, e);
        return;
    }
    if (x->status != WB_ST_DRIVE && x->status != WB_ST_FREE && x->status != WB_ST_ALONE) {   // (the start stands; its situation the air's after its first tick: the probe's ground flag 0 over 381 .. 399)
        if (!x->created) x->situation = 2;
        bike_carry(w, e);
        return;
    }
    // (out of the wheelie its rider goes back to his drive the same tick, sp_wario_s_wheelie 492; the bike's MSC changes after his update)
    if (x->status == WB_ST_DRIVE && x->prev_status == WB_ST_WHEELIE && x->status_frame <= 0.0F && o && o->kind == SM_KIND_FIGHTER &&
        o->game == SM_GAME_SM4SH && sm4sh_cext(o)->status == sm4sh_char(w, o)->msc_first + 0x13)
        sm4sh_change_status(w, (Entity *)o, sm4sh_char(w, o)->msc_first + 0x12);
    f32 s = (f32)x->lr, v = x->speed[0];
    if (x->status == WB_ST_DRIVE && x->prev_status == WB_ST_TURN_END && x->lr * (v < 0.0F ? -1 : 1) < 0) {
        x->lr = -x->lr;   // (out of the turn: it faces the way it goes, and drives on from its first tick, sp_wario_s_turn 486)
        s = (f32)x->lr;
    } else if (x->status_frame <= 0.0F) {   // (the drive's first tick: not moved; on the floor from the next)
        bike_carry(w, e);
        return;
    }
    bool air = x->wb_first_air != 0;
    if (!air) {
        f32 lo = sm4sh_art_param(w, e, WB_IDLE), dec = sm4sh_art_param(w, e, WB_DECEL);
        bool pitch = sm_absf(v) > WB_PITCH_SPEED;
        if (x->status_frame >= 11.0F && sm_absf(v) > lo) {
            v -= s * dec;
            if (sm_absf(v) < lo) v = s * lo;
        }
        // the rider's stick pushed the way it faces adds column 3 (0.15) times the push, up to the top speed (Brawl's Drive::execFixPos, brawl_art_wario.c
        // drive_fixpos; s4a_wario_bike_fwd: 2.5 a tick held with the stick forward)
        v = bike_push(w, e, v);
        if (pitch) v += s * WB_PITCH_GAIN;
    } else if (x->wb_first_air == 1) {
        x->wb_first_air = 2;
        if (!(bike_stick(w, e) * s > 0.0F)) v = s * sm4sh_art_param(w, e, WB_IDLE);
    } else {
        f32 lo = sm4sh_art_param(w, e, WB_AIR_MIN), dec = sm4sh_art_param(w, e, WB_AIR_DECEL);
        if (sm_absf(v) > lo) {
            v -= s * dec;
            if (sm_absf(v) < lo) v = s * lo;
        }
        v = bike_push(w, e, v);
    }
    x->speed[0] = v;
    f32 nx = e->posture.pos.x + v, ny = e->posture.pos.y, hy;
    if (air) {
        x->speed[1] -= sm4sh_art_param(w, e, WB_GRAVITY);
        f32 lim = sm4sh_art_param(w, e, WB_FALL);
        if (x->speed[1] < -lim) x->speed[1] = -lim;
        ny += x->speed[1];
        if (x->speed[1] <= 0.0F && sm4sh_weapon_floor_cross(w, (Vec2){ e->posture.pos.x, e->posture.pos.y }, (Vec2){ nx, ny }, &hy)) {
            ny = hy + 0.01F;
            x->speed[1] = 0.0F;
            x->wb_first_air = 0;
            x->situation = 0;
        }
    } else if (!sm4sh_weapon_floor_cross(w, (Vec2){ nx, ny + 1.0F }, (Vec2){ nx, ny - 1.0F }, &hy)) {   // off the end of its floor: in the air,
        x->wb_first_air = 1;                                                                            // the idle speed on the next tick
        x->speed[1] = 0.0F;
        ny += 0.01F;
        x->situation = 2;
    } else {
        ny = hy + 0.01F;
        x->situation = 0;
    }
    e->posture.pos.x = nx;
    e->posture.pos.y = ny;
    e->kin.ch[KIN_SELF] = v3(v, x->speed[1], 0.0F);
    bike_rate(w, e, air);   // (the situation the tick began in: the idle rate on the tick it leaves the floor, 518)
    bike_carry(w, e);
}

// Its attack grows with its speed (the length of its two speeds): at or under column 11 (0.8) its first box is off, above it the attack's power is
// column 12 (1.5) times the speed's place between column 11 and the top speed (sp_wario_s_ground 460: 7 x 1.5 x (1.24298 - 0.8) / 1.7 x 1.05 staleness =
// 2.8728 to Fox; the box gone from 495 at 0.797, back at 528 in the air at 0.83). Brawl's Drive::execFixPosCounter
static void bike_attack(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status == WB_ST_FREE || x->status == WB_ST_ALONE) {   // (riderless it hits nobody: s4a_wario_bike_off, Fox untouched as it passes him at 445)
        for (u32 i = 0; i < SM_HITBOXES; i++) e->hit.hb[i].state = SM_HB_OFF;
        return;
    }
    if (x->status != WB_ST_DRIVE) return;
    f32 spd = sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]);
    f32 lo = sm4sh_art_param(w, e, WB_ATK_SPEED), top = sm4sh_art_param(w, e, WB_TOP);
    if (spd <= lo) {
        for (u32 i = 0; i < SM_HITBOXES && !x->wb_hb_on; i++) {
            if (e->hit.hb[i].state == SM_HB_OFF) continue;
            x->wb_hb = e->hit.hb[i];
            x->wb_hb_on = 1;
            e->hit.hb[i].state = SM_HB_OFF;
        }
        return;
    }
    if (x->wb_hb_on) {
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state == SM_HB_OFF) {
                e->hit.hb[i] = x->wb_hb;
                e->hit.hb[i].state = SM_HB_NEW;
                break;
            }
        x->wb_hb_on = 0;
    }
    x->atk_mul = top > lo ? sm4sh_art_param(w, e, WB_ATK_POWER) * ((spd - lo) / (top - lo)) : 1.0F;
}

// The probe reads the drive's speed while it is above the idle one, and 0 once on the floor within a slow-down of it (sp_wario_s_ground 507 / 508:
// 0.6176, then 0 at 0.6026); its boxes' damage is the script's, the power apart
f32 sm4sh_artv_trace_vx(const World *w, const Entity *e)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d || d->art != S4ART_WBIKE) return x->speed[0];
    if (x->status == WB_ST_WHEELIE) return x->speed[0];   // (the wheelie's speed, read on every tick: sp_wario_s_wheelie 413 ..)
    if (x->status != WB_ST_DRIVE || (x->situation == 0 && sm_absf(x->speed[0]) <= sm4sh_art_param(w, e, WB_IDLE) + sm4sh_art_param(w, e, WB_DECEL)))
        return 0.0F;
    return x->speed[0];
}

f32 sm4sh_artv_trace_vy(const World *w, const Entity *e)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d || d->art != S4ART_WBIKE) return x->speed[1];
    if (x->status == WB_ST_DRIVE && x->situation == 0 && x->status_frame > 0.0F && sm_absf(x->speed[0]) > WB_PITCH_SPEED - 0.015F)
        return x->speed[0] * WB_PITCH_Y * (f32)x->lr;
    return 0.0F;   // (in the air its fall is an energy the probe does not read: 0, 517 ..)
}

// The drive's kinetic types (0x20 on the floor, 0x21 in the air, its status 2's main) start it at column 0 along its facing, shown on that tick
// unmoved (sp_wario_s_ground 399: 2.0)
void sm4sh_artv_kinetic(World *w, Entity *e, const Sm4shWeaponDef *d, s32 kin)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (sm4sh_arts_is(d)) {   // (Samus's: sm4sh_art_samus.c)
        sm4sh_arts_kinetic(w, e, d, kin);
        return;
    }
    if (sm4sh_artl_is(d)) {   // (Link's: sm4sh_art_link.c)
        sm4sh_artl_kinetic(w, e, d, kin);
        return;
    }
    if (sm4sh_artd_is(d)) {   // (sm4sh_art_dhj.c)
        sm4sh_artd_kinetic(w, e, d, kin);
        return;
    }
    x->kin = (u8)kin;
    // (out of the turn's end the drive goes on at the end's speed: sp_wario_s_turn 486)
    // (and out of the wheelie at the wheelie's: sp_wario_s_wheelie 492 .. 493, 1.27 then off the floor's end the air's idle 0.6)
    if (d->art == S4ART_WBIKE && (kin == 0x20 || kin == 0x21) && x->status == WB_ST_DRIVE && x->status_frame <= 0.0F && x->prev_status != WB_ST_TURN_END &&
        x->prev_status != WB_ST_WHEELIE) {
        x->speed[0] = sm4sh_art_param(w, e, WB_START) * (f32)x->lr;
        x->speed[1] = 0.0F;
        bike_rate(w, e, false);
    }
}

// --- Samus's Super Missile (claim sm4sh.samus.super-missile) --------------------------------------------------------------------------------
// Its parameters (Samus's vl group 24): 0 its life (instance int 7, which its MSC counts down; the game's code sets it), 1 the frames it holds its
// first speed, 2 that speed, 3 the gain a tick after them.
enum { SM_LIFE = 0, SM_HOLD = 1, SM_SPEED = 2, SM_GAIN = 3 };

// Made flying along its owner's facing at column 2, shown unmoved on its first tick (sp_samus_s_ground 400: 0.6), 0.6 a tick over its first 10 frames,
// then 0.08 more a tick (411: 0.68 .. 451: 3.88)
static void smis_generate(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->iint[7] = (s32)sm4sh_art_param(w, e, SM_LIFE);
    x->speed[0] = sm4sh_art_param(w, e, SM_SPEED) * (f32)x->lr, x->speed[1] = 0.0F;
    x->straight = 1;
    x->kin = 0x30;
}

static void smis_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status != 0) return;
    if (x->status_frame > sm4sh_art_param(w, e, SM_HOLD)) x->speed[0] += sm4sh_art_param(w, e, SM_GAIN) * (f32)x->lr;
    e->posture.pos.x += x->speed[0];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], 0.0F, 0.0F);
}

void sm4sh_artv_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d)
{
    if (sm4sh_artl_is(d)) sm4sh_artl_generate(w, e, owner, d);
    if (sm4sh_arts_is(d)) sm4sh_arts_generate(w, e, owner, d);
    if (sm4sh_artd_is(d)) sm4sh_artd_generate(w, e, owner, d);
    if (d->art == S4ART_SMISSILE) smis_generate(w, e);
    if (d->art == S4ART_PKTHUNDER) pkt_generate(w, e);
    if (d->art == S4ART_PKFLASH) pkf_generate(w, e);
}

bool sm4sh_artv_move(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (sm4sh_artl_is(d)) return sm4sh_artl_move(w, e, d);
    if (sm4sh_arts_is(d)) return sm4sh_arts_move(w, e, d);
    if (sm4sh_artd_is(d)) return sm4sh_artd_move(w, e, d);
    if (d->art == S4ART_PKTHUNDER) {
        pkt_steer(w, e);
        pkt_speed(w, e);
        e->posture.pos.x += x->speed[0];
        e->posture.pos.y += x->speed[1];
        e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
        x->situation = 2;
        pkt_strike(w, e);
        return true;
    }
    if (d->art == S4ART_PKFLASH) {
        pkf_move(w, e);
        f32 T = sm4sh_art_param(w, e, PKF_LONGEST);
        if (x->status == 0 && T > 0.0F && (f32)x->iint[PKF_FRAMES] >= T) pkf_detonate(w, e);
        return true;
    }
    if (d->art == S4ART_SMISSILE) {
        smis_move(w, e);
        return true;
    }
    if (d->art == S4ART_WBIKE) {
        if (x->status == WB_ST_START && x->status_frame == 2.0F) sm4sh_sound_stop(w, e, 0x001A0067u);   // (sp_wario_s_wheelie 382: the start's S04)
        bike_move(w, e);
        bike_attack(w, e);
        return true;
    }
    return false;
}

// After an article's MSC main: Wario's bike's wheelie motion changed by its MSC reaches its rider the same tick (claim sm4sh.wario.bike-wheelie:
// Wario's loop 629 at 425, end 637 at 470 and drive 621 at 492 with the bike's, sp_wario_s_wheelie).
void sm4sh_artv_after_main(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    if (!d || d->art != S4ART_WBIKE || sm4sh_cwext(e)->removed) return;
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    if (x->status == WB_ST_WHEELIE) {
        bike_rider_follow(w, e);
        return;
    }
    // (its MSC out of the wheelie into the drive: the rider back in his drive (0x164) the same tick, Wario's 621 at 492 with the bike's state 2)
    Entity *o = article_owner(w, e);
    if (x->status == WB_ST_DRIVE && x->prev_status == WB_ST_WHEELIE && x->status_frame <= 0.0F && o && o->kind == SM_KIND_FIGHTER &&
        o->game == SM_GAME_SM4SH && sm4sh_cext(o)->status == sm4sh_char(w, o)->msc_first + 0x13)
        sm4sh_change_status(w, o, sm4sh_char(w, o)->msc_first + 0x12);
}
