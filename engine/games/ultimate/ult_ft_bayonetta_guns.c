// ult_ft_bayonetta_guns.c — Bayonetta's Bullet Arts in Ultimate: the attack held past a move's hold frame stops the motion and her guns fire
// (playtest 2026-12-31 bayonetta-fox, note at tick 3392). None of it is in her lua: her C++ (main sub_81b450 and the functions it calls,
// tools/ultimate_lift.py native) reads what her game scripts set up, and this is that reading.
//
// ref: main sub_81b450 (her per-frame shooting machine), sub_830a90 (a frame of the armed guns), sub_831430 (one gun's step: a shot
//      script run by MotionAnimcmd::call_script_single, the shot's sound), sub_831850 (the motion -> shot script table, read below)
// Claims ult.bayonetta.bullet-arts (the machine as recorded) and ult.bayonetta.bullet-arts-hold (the hold count's reading).
//
// The scripts: a move's game script arms the guns on its first frames, notify_event_msc_cmd(0x2d51fcdb09, slot, b, b, b, shots, rounds,
// hold, tail, b) for the first (it starts the set over) and notify_event_msc_cmd(0x2b7cb92b79, slot, b, b, b, shots) for each more, and
// on its hold frame raises the instance flags SHOOTING_ACTION, _MOTION_STOP and _CHECK_END. A gun's shot is a pair of game scripts of
// their own (the on: ATTACK id 7, the 75-long capsule with no knockback, and id 6, the 4-long one with knockback, unless
// SHOOTING_DISABLE_ROOT_ATTACK is up; the off: their AttackModule::clear), which the C++ picks by the motion and the gun from a table
// in main (kShots: copied from main+0x453c4d8 .., hash40s of the script names, not found as text).
//
// What the recordings show (tests/ultimate/sp_bayonetta_jab, _bat_ground, _bat_air; Eden):
//   - the attack button (or special: Control.button() & 0xA03) held at the hold frame, held for the arm's `hold` frames or more (the
//     jab's 10 at frame 13, the dash attack's 15), stops the motion there: on the flag's frame + 0.001 when the advance passed it from
//     between two frames (the forward tilt's 26.667 -> 27.001, the dash attack's), where it is when it landed on it (the up tilt's 11.0);
//   - each gun fires every 7 ticks from the hold's first, the second-armed 3 ticks after the others; a shot's boxes live one tick; a gun
//     stops at its shot count or when the button is let go;
//   - from the (rounds + 1)-th shot of the gun that counts the rounds (the second-armed, else the one) the shots carry the near box too
//     (sp_bayonetta_jab 408, _bat_ground 375 / 664);
//   - the motion goes on 7 + tail ticks after the last shot (the jabs' and tilts' tail 5: 12 ticks; the smashes' and aerials' 0).
// Two guns firing in one tick share the boxes' ids: the later in slot order is the one left (the down tilt's third gun, L_ARM with
// L_LEG at 640, shows only L_LEG's box), as the game's records show.
//
// Not here (divergence ult.bayonetta.bullet-arts-other): the moves that fire without stopping (the rapid jab, the neutral and up airs'
// spinning shots, the specials' guns: no SHOOTING_MOTION_STOP), the muzzle flash on the gun (its effect is not found in the C++ read so far).
//
// The state is the sim's own, in instance work ints no lua of hers names (her ids end at 0x100000E8; the cells below are other fighters'
// lua ids, never written on her).
#include <string.h>

#include "ult_game.h"
#include "ult_acmd.h"
#include "ult_fxreq.h"
#include "ult_hash.h"
#include "ult_hit.h"
#include "ult_sound.h"
#include "ult_status.h"
#include "ult_work.h"

#define BA_ARM 0x10000100u     // bits 0-3: armed guns by the order armed; 4-11: each one's slot (2 bits); 16-23: rounds before the near box; 24-31: 7 + tail
#define BA_LEFT 0x10000101u    // each armed gun's shots left (8 bits each, by the order armed)
#define BA_HOLD 0x10000102u    // bits 16-23: the frames the button must have been held at the hold frame (the arm's `hold`)
#define BA_T 0x10000103u       // the hold's tick count + 1 (0: no hold)
#define BA_LAST 0x10000104u    // the hold tick of the last shot
#define BA_SINCE 0x10000106u   // the tick + 1 the button went down since the arm (0: not held)
#define BA_FIRED 0x10000105u   // bits 0-3: the slots whose shot boxes are out (their off scripts run the next tick); 8-15: rounds counted; bit 16: a shot was played

#define FLAG_ACTION 0x200000EEu        // FIGHTER_BAYONETTA_INSTANCE_WORK_ID_FLAG_SHOOTING_ACTION
#define FLAG_MOTION_STOP 0x200000EFu   // _SHOOTING_MOTION_STOP
#define FLAG_CHECK_END 0x200000F0u     // _SHOOTING_CHECK_END
#define FLAG_NO_ROOT 0x200000F2u       // _SHOOTING_DISABLE_ROOT_ATTACK (the on scripts' near box waits for it to go down)
#define INT_STEP 0x100000C8u           // FIGHTER_BAYONETTA_INSTANCE_WORK_ID_INT_SHOOTING_STEP (0 wait, 1 shooting, 2 wait end; her lua reads it)

#define ARM_FIRST 0x51fcdb09u          // notify_event_msc_cmd 0x2d51fcdb09 (low 32 bits)
#define ARM_MORE 0x7cb92b79u           // notify_event_msc_cmd 0x2b7cb92b79
#define SE_FIRST 0x12cf8604eaULL       // sub_831430: the hold's first shot, then the others'
#define SE_SHOT 0x17be0a621dULL
#define BUTTONS 0xA03u                 // sub_81b450: Control.button() & 0xA03
enum { SHOT_EVERY = 7, SHOT_SECOND = 3, GUNS = 4 };

// The C++'s table (main sub_831850 -> main+0x453c4d8 ..): per motion (its keys are hash40s of these names), per slot (L_ARM, R_ARM, L_LEG, R_LEG)
// the shot's on and off game scripts
typedef struct ShotRow { const char *motion; u64 s[GUNS][2]; } ShotRow;
static const ShotRow kRows[] = {
    { "attack_11", { { 0x20a887ff94ULL, 0x2105df106cULL }, { 0, 0 }, { 0, 0 }, { 0, 0 } } },
    { "attack_12", { { 0x20318eae2eULL, 0x219cd641d6ULL }, { 0, 0 }, { 0, 0 }, { 0, 0 } } },
    { "attack_13", { { 0x2046899eb8ULL, 0x21ebd17140ULL }, { 0x20802c568dULL, 0x21bda410abULL }, { 0, 0 }, { 0, 0 } } },
    { "attack_100_end", { { 0, 0 }, { 0x24caf963a4ULL, 0x2590853c66ULL }, { 0, 0 }, { 0, 0 } } },
    { "attack_dash", { { 0, 0 }, { 0x22996c4605ULL, 0x23c50d1c0cULL }, { 0, 0 }, { 0, 0 } } },
    { "attack_s3_s", { { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0x2088e96210ULL, 0x2182434e4fULL } } },
    { "attack_s3_s2", { { 0, 0 }, { 0, 0 }, { 0x21519f26e0ULL, 0x22cbbaefd3ULL }, { 0, 0 } } },
    { "attack_s3_s3", { { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0x2170ed779dULL, 0x228b3391d4ULL } } },
    { "attack_hi3", { { 0, 0 }, { 0x21dd62fdb1ULL, 0x220f52f00aULL }, { 0, 0 }, { 0, 0 } } },
    { "attack_lw3", { { 0x21585f0b59ULL, 0x22eb942998ULL }, { 0x210e2a6ab2ULL, 0x22dc1a6709ULL }, { 0x21a5f7783aULL, 0x223fd2b109ULL }, { 0x21f38219d1ULL, 0x22085cff98ULL } } },
    { "attack_s4_s", { { 0, 0 }, { 0x20dc07eea9ULL, 0x21e18fa88fULL }, { 0, 0 }, { 0, 0 } } },
    { "attack_s4_hi", { { 0, 0 }, { 0x22e0e43e74ULL, 0x23bc85647dULL }, { 0, 0 }, { 0, 0 } } },
    { "attack_s4_lw", { { 0, 0 }, { 0x227e87c613ULL, 0x2322e69c1aULL }, { 0, 0 }, { 0, 0 } } },
    { "attack_hi4", { { 0x21157309f9ULL, 0x22a6b82b38ULL }, { 0x2143066812ULL, 0x22913665a9ULL }, { 0, 0 }, { 0, 0 } } },
    { "attack_lw4", { { 0, 0 }, { 0, 0 }, { 0x213b93ed99ULL, 0x22a1b624aaULL }, { 0x216de68c72ULL, 0x2296386a3bULL } } },
    { "attack_air_f", { { 0x22698cb558ULL, 0x23855c8c5cULL }, { 0, 0 }, { 0, 0 }, { 0, 0 } } },
    { "attack_air_f2", { { 0x237f0ceb7eULL, 0x24788dff5eULL }, { 0, 0 }, { 0, 0 }, { 0, 0 } } },
    { "attack_air_f3", { { 0x23080bdbe8ULL, 0x240f8acfc8ULL }, { 0x238f34f674ULL, 0x24f6b42f8aULL }, { 0x238fd73ea2ULL, 0x249904bba3ULL }, { 0x2308e8133eULL, 0x24603a5be1ULL } } },
    { "attack_air_b", { { 0, 0 }, { 0, 0 }, { 0x22baa7e9d0ULL, 0x2305edad0fULL }, { 0, 0 } } },
    { "landing_air_lw", { { 0, 0 }, { 0, 0 }, { 0x249be422fbULL, 0x25ecf5c1e8ULL }, { 0, 0 } } },
    { "special_s_hold_end", { { 0, 0 }, { 0, 0 }, { 0x27d7ed0938ULL, 0x28d66e94bbULL }, { 0x273becbe28ULL, 0x28cb358568ULL } } },
};

static u64 s_bayo;
static u64 s_row_hash[SM_ARRAY_COUNT(kRows)];

static bool is_bayonetta(World *w, Entity *e)
{
    if (!s_bayo) {
        s_bayo = ult_hash40("bayonetta");
        for (u32 i = 0; i < SM_ARRAY_COUNT(kRows); i++) s_row_hash[i] = ult_hash40(kRows[i].motion);
    }
    return e->kind == SM_KIND_FIGHTER && ult_char(w, e)->own_agent == s_bayo;
}

static const ShotRow *row_for(World *w, Entity *e)
{
    const UltMotionDef *m = ult_motion_def(w, e, ult_ext(e)->motion);
    if (!m) return NULL;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kRows); i++)
        if (s_row_hash[i] == (m->kind & 0xFFFFFFFFFFULL)) return &kRows[i];
    return NULL;
}

static s32 wi(UltExt *x, u32 id)
{
    s32 v = 0;
    (void)ult_wk_get_int(x, id, &v);
    return v;
}
static bool wf(UltExt *x, u32 id)
{
    bool v = false;
    (void)ult_wk_get_flag(x, id, &v);
    return v;
}

static void run_off(World *w, Entity *e, const ShotRow *r)
{
    UltExt *x = ult_ext(e);
    const u32 fired = (u32)wi(x, BA_FIRED);
    if (!(fired & 0xFu)) return;
    ult_hit_id_shift = true;
    for (u32 s = 0; s < GUNS; s++)
        if ((fired >> s & 1u) && r && r->s[s][1]) ult_call_script_single_cat(w, e, ULT_CAT_GAME, r->s[s][1]);
    ult_hit_id_shift = false;
    if (!r) for (u32 id = 4; id <= 7; id++) e->hit.hb[id].state = SM_HB_OFF;   // (the motion changed under them: the shot ids' AttackModule::clear)
    (void)ult_wk_set_int(x, BA_FIRED, (s32)(fired & ~0xFu));
}

void ult_bayo_guns_reset(World *w, Entity *e)
{
    if (!is_bayonetta(w, e)) return;
    UltExt *x = ult_ext(e);
    if (wi(x, BA_FIRED) & 0xF)
        for (u32 id = 4; id <= 7; id++) e->hit.hb[id].state = SM_HB_OFF;
    (void)ult_wk_set_int(x, BA_ARM, 0), (void)ult_wk_set_int(x, BA_LEFT, 0), (void)ult_wk_set_int(x, BA_HOLD, 0);
    (void)ult_wk_set_int(x, BA_T, 0), (void)ult_wk_set_int(x, BA_LAST, 0), (void)ult_wk_set_int(x, BA_FIRED, 0);
    (void)ult_wk_set_int(x, BA_SINCE, 0);
    (void)ult_wk_set_flag(x, FLAG_ACTION, false), (void)ult_wk_set_flag(x, FLAG_MOTION_STOP, false), (void)ult_wk_set_flag(x, FLAG_CHECK_END, false);
    (void)ult_wk_set_flag(x, FLAG_NO_ROOT, false);
    (void)ult_wk_set_int(x, INT_STEP, 0);
}

// notify_event_msc_cmd(0x2d51fcdb09 / 0x2b7cb92b79, slot, b, b, b, shots[, rounds, hold, tail, b]) from a move's game script
bool ult_bayo_guns_notify(World *w, Entity *e, u32 cmd, u32 slot, u32 shots, u32 rounds, u32 hold, u32 tail)
{
    if (cmd != ARM_FIRST && cmd != ARM_MORE) return false;
    if (!is_bayonetta(w, e)) return false;
    UltExt *x = ult_ext(e);
    if (cmd == ARM_FIRST) ult_bayo_guns_reset(w, e);
    u32 arm = (u32)wi(x, BA_ARM), k = 0;
    while (k < GUNS && (arm >> k & 1u)) k++;
    if (k == GUNS) return true;
    arm |= 1u << k;
    arm = (arm & ~(3u << (4 + 2 * k))) | ((slot & 3u) << (4 + 2 * k));
    if (cmd == ARM_FIRST) {
        arm = (arm & 0x0000FFFFu) | ((rounds & 0xFFu) << 16) | (((u32)SHOT_EVERY + (tail < 64 ? tail : 0)) << 24);
        (void)ult_wk_set_int(x, BA_HOLD, (s32)((hold & 0xFFu) << 16));
        const s32 since = (x->pad.button & BUTTONS) ? (s32)w->tick + 1 : 0;   // (the count starts over with the arm)
        (void)ult_wk_set_int(x, BA_SINCE, since);
    }
    (void)ult_wk_set_int(x, BA_ARM, (s32)arm);
    u32 left = (u32)wi(x, BA_LEFT);
    left = (left & ~(0xFFu << (8 * k))) | ((shots < 255 ? shots : 255) << (8 * k));
    (void)ult_wk_set_int(x, BA_LEFT, (s32)left);
    return true;
}

// The motion stands still through the hold (motion_update)
bool ult_bayo_guns_frozen(World *w, Entity *e)
{
    return is_bayonetta(w, e) && wi(ult_ext(e), BA_T) != 0;
}

static u32 slot_of(u32 arm, u32 k) { return (arm >> (4 + 2 * k)) & 3u; }

// The shots of the hold's tick t (0 its first)
static void tick_shots(World *w, Entity *e, const ShotRow *r, u32 t)
{
    UltExt *x = ult_ext(e);
    const u32 arm = (u32)wi(x, BA_ARM);
    u32 left = (u32)wi(x, BA_LEFT), fired = (u32)wi(x, BA_FIRED);
    const u32 counter = (arm & 2u) ? 1u : 0u;   // (the second-armed gun counts the rounds, else the one)
    u32 due = 0;   // (slots)
    for (u32 k = 0; k < GUNS; k++) {
        if (!(arm >> k & 1u) || !((left >> (8 * k)) & 0xFFu)) continue;
        const u32 off = k == 1 ? (u32)SHOT_SECOND : 0u;
        if (t < off || (t - off) % SHOT_EVERY) continue;
        left -= 1u << (8 * k);
        if (k == counter) {
            u32 rounds = (fired >> 8) & 0xFFu;
            if (rounds < 255) rounds++;
            fired = (fired & ~0xFF00u) | (rounds << 8);
            // (sub_830a90: the near box's flag goes down as the counting gun's rounds run out)
            if (rounds > ((arm >> 16) & 0xFFu)) (void)ult_wk_set_flag(x, FLAG_NO_ROOT, false);
        }
        due |= 1u << slot_of(arm, k);
    }
    (void)ult_wk_set_int(x, BA_LEFT, (s32)left);
    if (!due) {
        (void)ult_wk_set_int(x, BA_FIRED, (s32)fired);
        return;
    }
    // (in slot order: a later gun's boxes on the same ids replace an earlier's. The scripts that make SHOOTING_ATTACK_ID_02 / _03 (8 / 9: the down
    // tilt's L_ARM, the third forward air's legs) have them on 4 / 5, ult_hit_id_shift: the engine keeps 8 boxes; the game's record lists none
    // of 8 / 9 either, but the down tilt's L_ARM shot, in front of her, hits Fox on the ticks it shows only L_LEG's box behind her,
    // sp_bayonetta_bat_ground 640, 647 ...)
    ult_hit_id_shift = true;
    for (u32 s = 0; s < GUNS; s++)
        if ((due >> s & 1u) && r->s[s][0]) ult_call_script_single_cat(w, e, ULT_CAT_GAME, r->s[s][0]);
    ult_hit_id_shift = false;
    // the shot's sound (sub_831430: the hold's first 0x12cf8604ea, the others 0x17be0a621d), once a tick
    {
        const u64 se = (fired & 0x10000u) ? SE_SHOT : SE_FIRST;
        u32 a[USE_NARGS] = { (u32)se, (u32)(se >> 32), USE_F_GAME, 0, 0 };
        sim_emit(w, e, ULT_EV_SE, a, USE_NARGS);
    }
    fired |= due | 0x10000u;
    (void)ult_wk_set_int(x, BA_FIRED, (s32)fired);
    (void)ult_wk_set_int(x, BA_LAST, (s32)t);
}

// After the motion's advance and its game script, each tick she is not in a stop
void ult_bayo_guns_tick(World *w, Entity *e)
{
    if (!is_bayonetta(w, e)) return;
    UltExt *x = ult_ext(e);
    const u32 arm = (u32)wi(x, BA_ARM);
    const s32 t1 = wi(x, BA_T);
    if (!arm && !t1 && !(wi(x, BA_FIRED) & 0xF)) return;
    const ShotRow *r = row_for(w, e);
    run_off(w, e, r);
    const bool held = (x->pad.button & BUTTONS) != 0;
    if (!t1) {
        if (!arm) return;
        // (the frames held count through her stops too: the jab's third hit's hit stop, sp_bayonetta_jab 373 .. 381; kept as the tick the hold began)
        const u32 hold = (u32)wi(x, BA_HOLD);
        s32 since = wi(x, BA_SINCE);
        if (!held) since = 0;
        else if (!since) since = (s32)w->tick + 1;
        (void)ult_wk_set_int(x, BA_SINCE, since);
        const u32 n = since ? w->tick + 2u - (u32)since : 0u;   // (this tick counted)
        if (!wf(x, FLAG_ACTION) || !wf(x, FLAG_MOTION_STOP)) return;
        (void)ult_wk_set_flag(x, FLAG_ACTION, false), (void)ult_wk_set_flag(x, FLAG_MOTION_STOP, false);
        if (!r || n < ((hold >> 16) & 0xFFu)) {   // (let go, or not held long enough: the move plays on)
            (void)ult_wk_set_int(x, BA_ARM, 0);
            return;
        }
        // the motion stands on the flag's frame: + 0.001 when this advance passed it from between two frames
        const f32 whole = (f32)((s32)x->prev_frame + 1);
        if (x->frame > whole && x->prev_frame != (f32)(s32)x->prev_frame) {
            const f32 f1 = whole + 0.001F;
            const Vec3 tr = ult_trans_at(w, e, x->motion, f1);
            x->trans_delta = v3_add(x->trans_delta, v3_sub(tr, x->trans));
            x->trans = tr;
            x->frame = f1;
        }
        (void)ult_wk_set_flag(x, FLAG_NO_ROOT, ((arm >> 16) & 0xFFu) != 0);
        (void)ult_wk_set_int(x, INT_STEP, 1);
        // (sub_81b450: her forward air's status (481) and the common ATTACK_AIR (54) get STATUS_ATTACK_AIR_FLAG_SHOOTING, which her landing reads for the
        // shorter landing: sp_bayonetta_bat_air 382, LANDING_ATTACK_AIR at rate 1.056 out of the held forward air)
        if (x->status == 481 || x->status == UST_ATTACK_AIR) (void)ult_wk_set_flag(x, 0x2100000Fu, true);
        (void)ult_wk_set_int(x, BA_T, 1);
        tick_shots(w, e, r, 0);
        return;
    }
    const u32 t = (u32)t1;   // (this tick's count: the hold's first was 0)
    (void)ult_wk_set_int(x, BA_T, t1 + 1);
    if (!held) (void)ult_wk_set_int(x, BA_LEFT, 0);   // (let go: no more shots)
    if (r) tick_shots(w, e, r, t);
    if ((u32)wi(x, BA_LEFT) == 0 && t + 1u >= (u32)wi(x, BA_LAST) + (arm >> 24)) {   // the hold's end: the motion goes on the next tick
        (void)ult_wk_set_int(x, BA_T, 0);
        (void)ult_wk_set_int(x, BA_ARM, 0);
        (void)ult_wk_set_flag(x, FLAG_CHECK_END, false);
        (void)ult_wk_set_int(x, INT_STEP, 2);
    }
}

// The suit given to the smash attacks' Wicked Weave (playtest 2026-12-31 bayonetta-fox note at 8492: "no swirling hair ... her clothes don't do the fade out").
// ref: main sub_81fc10, her C++'s answer to notify_event_msc_cmd(0x25fd66ecef, frames, _, end) from the smashes' expression scripts (attack_s4_*, attack_hi4,
// attack_lw4: (25, -1, 0) on their first frame, (30, 0, 1) at their end; the specials' too): at the start the body's visibility set goes to body_summons, the
// hair's to hair_hide, and BAYONETTA_HIAR_TWINKLE (sic) goes on the s_hair2 joint (not in SPECIAL_LW 495); at the end body_normal and hair_normal come back and
// the twinkle is killed. Not here: the partial motion 5 the C++ runs over `frames` with it (Motion.set_frame_partial(5, 30, 1 / frames)), the suit's fade
// itself: the set changes at once (divergence ult.bayonetta.summon-fade). Claim ult.bayonetta.summon-suit.
#define SUMMON_NOTIFY 0xfd66ecefu   // 0x25fd66ecef
#define TWINKLE_HANDLE 0x42790001u  // (the requester's own handle for the twinkle: UFX_F_TAG)
bool ult_bayo_summon_notify(World *w, Entity *e, u32 cmd, u32 frames, u32 end)
{
    if (cmd != SUMMON_NOTIFY || !is_bayonetta(w, e)) return false;
    (void)frames;
    const bool on = end == 0;
    ult_vis_status_default(w, e, ult_hash40("body"), ult_hash40(on ? "body_summons" : "body_normal"), false);
    ult_vis_status_default(w, e, ult_hash40("hair"), ult_hash40(on ? "hair_hide" : "hair_normal"), false);
    u32 ev[UFX_NARGS + 1];
    memset(ev, 0, sizeof ev);
    if (on) {
        if (ult_ext(e)->status == 495) return true;
        const u64 h = ult_hash40("bayonetta_hiar_twinkle"), j = ult_hash40("s_hair2");
        const f32 one = 1.0F;
        ev[0] = UFX_REQ | (UFX_F_FOLLOW | UFX_F_TAG) << 8;
        ev[1] = (u32)h, ev[2] = (u32)(h >> 32) & 0xFF, ev[3] = (u32)j, ev[4] = (u32)(j >> 32) & 0xFF;
        memcpy(&ev[11], &one, 4);
        ev[UFX_NARGS] = TWINKLE_HANDLE;
        sim_emit(w, e, ULT_EV_FX, ev, UFX_NARGS + 1);
    } else {
        ev[0] = UFX_KILL_HANDLE, ev[1] = TWINKLE_HANDLE;
        sim_emit(w, e, ULT_EV_FX, ev, UFX_NARGS);
    }
    return true;
}

// A smash left before its end command (a hit, the ledge, a fall): the suit comes back with the status change (the C++'s own end of the summon on such a change is
// not read; a suit left on body_summons stood to the next smash)
void ult_bayo_summon_leave(World *w, Entity *e, s32 old, s32 status)
{
    if (old < 45 || old > 53 || (status >= 45 && status <= 53) || !is_bayonetta(w, e)) return;
    const UltExt *x = ult_cext(e);
    const UltChar *c = ult_char(w, e);
    const u64 body = ult_hash40("body"), summons = ult_hash40("body_summons");
    for (u32 k = 0; k < c->nvis; k++)
        if (c->vis_set[k] == body && x->vis_def[k] && c->vis_opt[k][x->vis_def[k] - 1] == summons) {
            (void)ult_bayo_summon_notify(w, e, SUMMON_NOTIFY, 0, 1);
            return;
        }
}
