// ult_shulk.c — Shulk's Monado Arts menu (research/ultimate/status_interpreter.md section 20c).
//
// His neutral special is not a status of its own: lua2cpp_shulk's special check unables CONT_SPECIAL_N and only reads FIGHTER_SHULK_INSTANCE_WORK_ID_FLAG_SPECIAL_N_SELECT (it
// unables the other specials while the menu is open). The press is FighterShulk's C++: it opens the circle menu (FLAG_SPECIAL_N_CIRCLE_MENU, INT_SPECIAL_N_CIRCLE_MENU_TIMER), and
// when the menu closes the fighter enters SPECIAL_N_ACTION (481) with the art picked. The Switch (sp_shulk_art, one tap of B in WAIT at tick 340, the stick neutral):
// nothing changes for 31 steps, then SPECIAL_N_ACTION begins (record 372) with the Jump art's motion (special_n_jump) and lasts its 69 frames. The menu's length with a stick
// held or a second press, and the other arts, are not recorded: the menu closes after the same time whatever the stick does, and the art is Jump (claim ult.shulk.monado-menu).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_fxreq.h"
#include "ult_hit.h"
#include "ult_status.h"
#include "ult_work.h"

#define SHULK_ACTION 481              // FIGHTER_SHULK_STATUS_KIND_SPECIAL_N_ACTION
#define SPECIAL_N_STATUS 476          // FIGHTER_STATUS_KIND_SPECIAL_N
#define MENU_FRAMES 32                // steps from the press' command to the status (sp_shulk_art 341 -> 372)

static bool is_shulk(const World *w, const Entity *e) { return !strcmp(ult_char(w, e)->base.name, "shulk"); }

// Held (a grab's or a special catch's victim, thrown), hit (the damage, tumble, down and stun statuses) or KO'd while the menu ran: the menu closes with no art, as for one
// still cooling down. Not recorded (Tier 4, claim ult.shulk.menu-held): SPECIAL_N_ACTION over CAPTURE_WAIT let him out of a grab his holder kept (fuzz, catch_orphan krool 60)
static bool art_blocked(s32 s)
{
    return (s >= UST_CAPTURE_PULLED && s <= UST_THROWN) || (s >= UST_DAMAGE && s < UST_PASS) || (s >= UST_REBOUND_STOP && s <= UST_REBOUND) || s == UST_DEAD || s == UST_STANDBY ||
           s == UST_REBIRTH || ult_special_victim(s);
}

#define ART_ID 0x100000D5u            // INT_SPECIAL_N_EFFECT_FRAME_JUMP; + 1 .. 4: SPEED, SHIELD, BUSTER, SMASH (the frames each art has left)
#define COOL_ID 0x100000DBu           // + 0 .. 4: the frames each art stays unavailable after it ended (the sim's own ints: the recordings show 0x100000D5 .. 0x100000E0 at 0 throughout)
#define SEL_ID 0x100000DAu            // the art the stick picked in the open menu, + 1 (0: none, the default Jump)
enum { ART_JUMP, ART_SPEED, ART_SHIELD, ART_BUSTER, ART_SMASH };

// --- the menu's and the arts' effects (PT-U-UI, claim ult.shulk.arts-fx) ------------------------------------------------------------------------------------------------------------
// FighterShulk's C++ requests them (SPECIAL_N_ACTION's lua has no effect call); the game's request log (sp_shulk_artw100, sp_shulk_artsel_hspeed / _hshield / _hsmash, sp_shulk_art_cool,
// press P = 340): SHULK_MONADARTS_CENTER on "bust" at the press (killed by handle at P+32); a tap names the art at P+2, SHULK_MONADARTS_<ART> on "top" at (0, 18, -4) (an art still cooling
// down: <ART>_IMPOSSIBLE and SHULK_MONADARTS_GAUGE at (0, 10, -4)); B held, the five <ART>_SYMBOLs at P+11 (requested at the world's origin, then placed by set_pos calls the log does
// not show: their places are read off the game's frames, a pentagon round him in the screen's axes, Smash up, Buster up right, Shield down right, Speed down left, Jump up left),
// the picked one requested again (drawn bigger) with SHULK_MONAD_<ART> (the Monado's colour) on "swordback4"; at P+31 (the menu's close) <ART>_EF on the art's joints and SHULK_MONAD_<ART>
// on "swordr", and the wheel goes with the status change (kill_all); the aura moves between "swordr" (the Monado in hand) and "swordback4" (on his back) with the sword; at the art's
// end SHULK_MONADARTS_CANCEL and <ART>_MISS on "top" at (0, 18, -4). Cosmetic events only: nothing here is read back by the sim.
static const char *const kArtName[5] = { "jump", "speed", "shield", "buster", "smash" };
static u64 art_fx(s32 art, const char *pre, const char *suf)
{
    char b[64];
    snprintf(b, sizeof b, "%s%s%s", pre, kArtName[art < 0 || art > 4 ? 0 : art], suf);
    return ult_h40(b);
}
// the symbols' places from his feet, in the screen's axes (fitted to sp_shulk_artw100's frame 351: the kanji and its label's middle)
static const f32 kSymOff[5][2] = { { -12.0F, 15.3F }, { -10.0F, 2.4F }, { 9.5F, 2.4F }, { 12.0F, 15.3F }, { 0.0F, 23.3F } };   // (by art: Jump, Speed, Shield, Buster, Smash)
#define SYM_SCALE 0.65F          // (the symbols' request size: the log asks 1.0 and then sets a size it does not show. Refitted in R4-U-FXB to the glyphs' widths in the
                                 //  frame sp_shulk_artw100 360 (0.3 drew the plain ones about half the game's width; was divergence ult.shulk.symbol-size))
#define SYM_PICKED_SCALE 1.85F   // (the picked symbol against the others: 1.75 times as wide in the same frames; 3.0 drew it 2.4 times)
static void fx_kill_kind(World *w, Entity *e, u64 eff) { ult_fxreq_emit(w, e, UFX_KILL_KIND, 0, eff, 0, NULL, NULL, 0.0F); }
static void fx_follow(World *w, Entity *e, u64 eff, const char *joint, f32 y, f32 z)
{
    ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, eff, ult_h40(joint), (const f32[3]){ 0.0F, y, z }, NULL, 1.0F);
}
static void sym_place(World *w, Entity *e, s32 art, bool req, f32 scale)
{
    const f32 p[3] = { e->posture.pos.x + kSymOff[art][0], e->posture.pos.y + kSymOff[art][1], e->posture.pos.z };
    const u64 h = art_fx(art, "shulk_monadarts_", "_symbol");
    if (req) ult_fxreq_emit(w, e, UFX_REQ, UFX_F_WORLD, h, 0, p, NULL, scale);
    else ult_fxreq_emit(w, e, UFX_SET_POS, 0, ult_fxreq_handle(h), 0, p, NULL, 0.0F);
}
// the wheel goes softly at the close: the game's frame a tick after it (sp_shulk_artw100 372) still shows it whole, and it is gone by 380
static void wheel_kill(World *w, Entity *e)
{
    for (s32 k = 0; k < 5; k++) ult_fxreq_emit(w, e, UFX_KILL_KIND, UFX_F_SOFT, art_fx(k, "shulk_monadarts_", "_symbol"), 0, NULL, NULL, 0.0F);
}
static void aura_kill(World *w, Entity *e)
{
    for (s32 k = 0; k < 5; k++) fx_kill_kind(w, e, art_fx(k, "shulk_monad_", ""));
}
// the art's own effect on its joints (the log's joints: the feet for Jump and Speed, the waist for Shield, the sword for Buster, the hands for Smash)
static void art_ef(World *w, Entity *e, s32 art, const char *sword)
{
    const u64 h = art_fx(art, "shulk_monadarts_", "_ef");
    fx_kill_kind(w, e, h);
    if (art == ART_JUMP || art == ART_SPEED) fx_follow(w, e, h, "footr", 0.0F, 0.0F), fx_follow(w, e, h, "footl", 0.0F, 0.0F);
    else if (art == ART_SHIELD) fx_follow(w, e, h, "waist", 0.0F, 0.0F);
    else if (art == ART_BUSTER) fx_follow(w, e, h, sword, 0.0F, 0.0F);
    else fx_follow(w, e, h, "handr", 0.0F, 0.0F), fx_follow(w, e, h, "handl", 0.0F, 0.0F);
}

// The wheel (claim ult.shulk.art-wheel): the stick (past circle_menu_stick_value) picks the art by its direction; five sectors, see wheel_art.
static s32 wheel_art(f32 sx, f32 sy)
{
    // claim ult.shulk.art-wheel (53f): five equal sectors of 72 degrees centred on the arts, clockwise from up: Smash 0, Buster 72, Shield 144, Speed 216, Jump 288. The sector is the art
    // whose centre direction is nearest the stick (the greatest dot product); an exact tie (the stick straight down) goes to the first, Shield.
    static const f32 kC[5][2] = { { 0.0F, 1.0F }, { 0.95105652F, 0.30901699F }, { 0.58778525F, -0.80901699F }, { -0.58778525F, -0.80901699F }, { -0.95105652F, 0.30901699F } };
    static const s32 kArt[5] = { ART_SMASH, ART_BUSTER, ART_SHIELD, ART_SPEED, ART_JUMP };
    s32 best = 0;
    f32 bd = sx * kC[0][0] + sy * kC[0][1];
    for (s32 i = 1; i < 5; i++) {
        f32 d = sx * kC[i][0] + sy * kC[i][1];
        if (d > bd) bd = d, best = i;
    }
    return kArt[best];
}

// Each tick, after the pad is read (act): open the menu on a neutral special command in the waiting statuses, count it, close it into SPECIAL_N_ACTION.
void ult_shulk_frame(World *w, Entity *e)
{
    if (!is_shulk(w, e)) return;
    UltExt *x = ult_ext(e);
    // The art starts with SPECIAL_N_ACTION's first record; a fall under way (the menu was opened in a jump) then reads its acceleration and its stable speed from the scaled params from the
    // next record on: the Jump art's -0.098 became -0.1372 in 481 (sp_shulk_artsel_jump 373; claim ult.shulk.art-air-accel)
    if (x->status == SHULK_ACTION && x->status_frame > 0 && e->situation == SM_AIR && x->en[ULT_KE_GRAVITY].accel[1] < 0.0F) {
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y");
        x->en[ULT_KE_GRAVITY].stable[1] = ult_fp(w, e, "air_speed_y_stable");
    }
    bool sel = false;
    (void)ult_wk_get_flag(x, 0x200000E0u, &sel);   // FLAG_SPECIAL_N_SELECT
    if (!sel) {
        if ((x->pad.cmd & ULT_CMD_SPECIAL_N) && (x->status == UST_WAIT || x->status == UST_WALK || x->status == UST_JUMP || x->status == UST_JUMP_AERIAL || x->status == UST_FALL || x->status == UST_FALL_AERIAL) && !x->stopped) {   // (the air press opens it too and the 32 ticks run on through the landing: sp_shulk_air 986 -> 1018)
            sel = true;
            x->pad.cmd &= ~(u32)ULT_CMD_SPECIAL_N;
            (void)ult_wk_set_int(x, 0x100000C0u, 0);    // INT_SPECIAL_N_CIRCLE_MENU_TIMER
            (void)ult_wk_set_int(x, SEL_ID, 0);
            (void)ult_wk_set_flag(x, 0x200000E5u, true);   // FLAG_SPECIAL_N_CIRCLE_MENU
            fx_follow(w, e, ult_h40("shulk_monadarts_center"), "bust", 0.0F, 0.0F);
        }
    } else {
        s32 t = 0;
        (void)ult_wk_get_int(x, 0x100000C0u, &t);
        (void)ult_wk_set_int(x, 0x100000C0u, ++t);
        {   // the stick held past circle_menu_stick_value in the open menu picks the art by its direction (claim ult.shulk.art-wheel); the last strong direction counts
            f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
            s32 was = 0;
            (void)ult_wk_get_int(x, SEL_ID, &was);
            if (sx * sx + sy * sy >= 0.36F && x->status == SPECIAL_N_STATUS) (void)ult_wk_set_int(x, SEL_ID, wheel_art(sx, sy) + 1);   // (only with B held: the SPECIAL_N status runs under the menu from its frame 10; a tap never picks, five recordings)
            s32 now = 0;
            (void)ult_wk_get_int(x, SEL_ID, &now);
            if (x->status == SPECIAL_N_STATUS && t >= 11) {
                if (t == 11) for (s32 k = 0; k < 5; k++) sym_place(w, e, k, true, SYM_SCALE);   // (the wheel: P+11, sp_shulk_artsel_hspeed 351)
                else for (s32 k = 0; k < 5; k++) sym_place(w, e, k, false, 0.0F);
                if (now != was || (t == 11 && now > 0)) {   // (a pick: the symbol again, bigger, and the Monado's colour on his back; the one picked before goes back to its plain size)
                    if (was > 0 && was != now) fx_kill_kind(w, e, art_fx(was - 1, "shulk_monadarts_", "_symbol")), sym_place(w, e, was - 1, true, SYM_SCALE);
                    if (now > 0) {
                        sym_place(w, e, now - 1, true, SYM_SCALE * SYM_PICKED_SCALE);
                        aura_kill(w, e);
                        fx_follow(w, e, art_fx(now - 1, "shulk_monad_", ""), "swordback4", 0.0F, 0.0F);
                    }
                }
            }
        }
        // a tap (B up before the wheel opens): the art's name over his head at P+2, or the art's cool-down gauge when it can't be taken (sp_shulk_art_cool)
        if (t >= 2 && t < 10 && !(x->pad.button & 0x2) && (t == 2 || (x->pad.button_prev & 0x2))) {
            s32 pick = 0, cool = 0;
            (void)ult_wk_get_int(x, SEL_ID, &pick);
            const s32 art = pick > 0 ? pick - 1 : ART_JUMP;
            (void)ult_wk_get_int(x, COOL_ID + (u32)art, &cool);
            if (cool > 0) {
                fx_follow(w, e, art_fx(art, "shulk_monadarts_", "_impossible"), "top", 18.0F, -4.0F);
                fx_follow(w, e, ult_h40("shulk_monadarts_gauge"), "top", 10.0F, -4.0F);
            } else fx_follow(w, e, art_fx(art, "shulk_monadarts_", ""), "top", 18.0F, -4.0F);
        }
        // B still held when the circle menu opens (circle_menu_frame 10): the status SPECIAL_N (476, the lead-in: special_n_start / _loop of the lifted lua) runs under the menu until it closes (claim ult.shulk.menu-held-status);
        // a tap leaves the fighter in whatever status it was in (sp_shulk_art)
        if (t == 10 && (x->pad.button & 0x2) && (x->status == UST_WAIT || x->status == UST_WALK) && !x->stopped) x->next_status = SPECIAL_N_STATUS;
        if (t >= MENU_FRAMES - 1) {
            sel = false;
            {   // INT_SPECIAL_N_TYPE (0x100000C4): the art SPECIAL_N_ACTION's lifted main plays the motion of (MONAD_TYPE_JUMP 0, SPEED 1, SHIELD 2, BUSTER 3, SMASH 4)
                s32 pick = 0;
                (void)ult_wk_get_int(x, SEL_ID, &pick);
                (void)ult_wk_set_int(x, 0x100000C4u, pick > 0 ? pick - 1 : ART_JUMP);
            }
            (void)ult_wk_set_flag(x, 0x200000E5u, false);
            // an art still unavailable after its last use (unavailable_time_*, counted from its end) is not taken: the menu closes and the fighter stays where he is (sp_shulk_art_cool: the taps
            // at 800 and 1400 after the Jump art ended at 731 give nothing, the tap at 1900 the Jump art again at 1932; claim ult.shulk.art-cooldown)
            s32 pick = 0, cool = 0;
            (void)ult_wk_get_int(x, SEL_ID, &pick);
            (void)ult_wk_get_int(x, COOL_ID + (u32)(pick > 0 ? pick - 1 : ART_JUMP), &cool);
            const bool blocked = art_blocked(x->status);
            if (blocked && !cool) cool = 1;   // (no art: the close of an unavailable one; the art's own cool-down is not started)
            wheel_kill(w, e);
            if (cool > 0) ult_fxreq_emit(w, e, UFX_KILL_HANDLE, 0, ult_fxreq_handle(ult_h40("shulk_monadarts_center")), 0, NULL, NULL, 0.0F), aura_kill(w, e);
            else {   // (P+31: the art's effect and the Monado's colour in his hand, sp_shulk_artsel_hspeed 371)
                const s32 art = pick > 0 ? pick - 1 : ART_JUMP;
                for (s32 k = 0; k < 5; k++) fx_kill_kind(w, e, art_fx(k, "shulk_monadarts_", "_ef"));
                aura_kill(w, e);
                fx_follow(w, e, art_fx(art, "shulk_monad_", ""), "swordr", 0.0F, 0.0F);
                art_ef(w, e, art, "swordr");
                // R4-U-FXB (claim ult.shulk.art-banner): the art's banner over him, the set a tap names the art with (SHULK_MONADARTS_<ART> on "top" at (0, 18, -4));
                // the held menu's log has no such request (the game's frame sp_shulk_artw100 380 shows it: a request the probe's hooks miss).
                if (pick > 0)
                    ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, art_fx(art, "shulk_monadarts_", ""), ult_h40("top"), (const f32[3]){ 0.0F, 18.0F, -4.0F }, NULL,
                                   2.0F);   // (the size fitted to the kanji's width in the game's frame 380; 1 drew it a third as wide)
            }
            if (cool > 0) {
                (void)ult_wk_set_int(x, SEL_ID, 0);
                if (x->status == SPECIAL_N_STATUS) x->next_status = e->situation == SM_GROUND ? UST_WAIT : UST_FALL;   // (the held menu's lead-in: not recorded)
            } else
            x->next_status = SHULK_ACTION;
        }
    }
    // A SPECIAL_N (476) the menu did not open -- the neutral special pressed out of the taunt, which the status change takes into the plain special while the lifted lua unables the command --
    // has no main to end it: Shulk stood in it for good (fuzzer stuck_status SPECIAL_N, PB-FUZZ-FIX). The press does what the game's taunt does with it: nothing; he stays a fighter in Wait / Fall.
    if (!sel && x->status == SPECIAL_N_STATUS && x->next_status < 0 && x->status_frame >= 1) x->next_status = e->situation == SM_GROUND ? UST_WAIT : UST_FALL;
    (void)ult_wk_set_flag(x, 0x200000E0u, sel);
}

// --- the arts' effects on the fighter's params (claims ult.shulk.art-params, ult.shulk.art-wheel, ult.shulk.art-damage) ----------------------------------------------------------------
// The Jump art (active_time_jump 6 s; unavailable_time_jump 18 s) scales his air physics: the fall's acceleration by jump_air_speed_y_mul (sp_shulk_art 482: -0.098 -> -0.1372),
// ... Which fighter params each factor of param_special_n multiplies is read off the trace (the game's C++ scales them behind WorkModule::get_param_float); the remaining ones
// (jump height, the horizontal air speed) are fits from one recording and are listed with their claim.
// INT_SPECIAL_N_EFFECT_FRAME_JUMP (0x100000D5) .. _SMASH (0x100000D9): the frames each art has left (one at a time).
static const char *const kActive[5] = { "active_time_jump", "active_time_speed", "active_time_shield", "active_time_buster", "active_time_smash" };
static const char *const kUnavail[5] = { "unavailable_time_jump", "unavailable_time_speed", "unavailable_time_shield", "unavailable_time_buster", "unavailable_time_smash" };

// the active art: ART_* + 1, 0 when none
static s32 art_now(const Entity *e)
{
    const UltExt *x = ult_cext(e);
    for (s32 k = 0; k < 5; k++) {
        s32 left = 0;
        if (ult_wk_get_int(x, ART_ID + (u32)k, &left) && left > 0) return k + 1;
    }
    return 0;
}

bool ult_shulk_jump_art(const World *w, const Entity *e)
{
    (void)w;
    return art_now(e) == ART_JUMP + 1;
}

// fighter_param -> the art's param_special_n factor
typedef struct ArtMul { const char *fp, *vl; } ArtMul;
static const ArtMul kJump[] = {
    { "air_accel_y", "jump_air_speed_y_mul" }, { "air_speed_y_stable", "jump_air_speed_y_max_mul" }, { "air_speed_x_stable", "jump_air_speed_x_mul" },
    { "mini_jump_y", "jump_height_mul" }, { "jump_aerial_y", "jump_height_mul" },   // (claim ult.shulk.art-launch-gravity: the launch is built from the table's gravity)
};
static const ArtMul kSpeed[] = {
    { "walk_speed_max", "spd_walk_speed_mul" }, { "walk_accel_mul", "spd_walk_speed_mul" }, { "dash_speed", "spd_dash_speed_mul" },
    { "run_speed_max", "spd_run_speed_mul" }, { "run_accel_mul", "spd_run_speed_mul" }, { "ground_brake", "spd_ground_brake_mul" },
    { "air_speed_x_stable", "spd_air_speed_x_mul" }, { "air_accel_x_mul", "spd_air_speed_x_mul" }, { "air_accel_y", "spd_air_speed_y_mul" },   // (the fall cap stays the table's 1.58: sp_shulk_artw246 695)
   
    { "mini_jump_y", "spd_height_mul" }, { "jump_aerial_y", "spd_height_mul" },
};
static const ArtMul kShield[] = {
    { "walk_speed_max", "shield_walk_speed_mul" }, { "walk_accel_mul", "shield_walk_speed_mul" }, { "dash_speed", "shield_dash_speed_mul" },
    { "run_speed_max", "shield_run_speed_mul" }, { "run_accel_mul", "shield_run_speed_mul" }, { "air_speed_x_stable", "shield_air_speed_x_mul" }, { "air_accel_x_mul", "shield_air_speed_x_mul" },   // (claim ult.shulk.shield-air-accel)
   
    { "mini_jump_y", "shield_height_mul" }, { "jump_aerial_y", "shield_height_mul" },
};

// The factor the active art puts on the fighter_param `hash` of e (1 when none)
f32 ult_shulk_art_mul(const World *w, const Entity *e, u64 hash)
{
    static u64 hfp[3][16];
    static const ArtMul *const kTab[3] = { kJump, kSpeed, kShield };
    static const s32 kN[3] = { (s32)(sizeof kJump / sizeof *kJump), (s32)(sizeof kSpeed / sizeof *kSpeed), (s32)(sizeof kShield / sizeof *kShield) };
    if (!hfp[0][0]) {
        for (s32 t = 0; t < 3; t++)
            for (s32 i = 0; i < kN[t]; i++) hfp[t][i] = ult_h40(kTab[t][i].fp);
    }
    s32 art = art_now(e);
    s32 t = art == ART_JUMP + 1 ? 0 : art == ART_SPEED + 1 ? 1 : art == ART_SHIELD + 1 ? 2 : -1;
    if (t < 0) return 1.0F;
    if (art == ART_JUMP + 1 && ult_cext(e)->status == 478) return 1.0F;   // (the up special keeps the plain physics: its height is the instance float SPECIAL_HI_HEIGHT_MUL; sp_shulk_art 770: motion y -0.098)
    for (s32 i = 0; i < kN[t]; i++)
        if (hfp[t][i] == hash) return ult_vl(w, e, "param_special_n", kTab[t][i].vl);
    return 1.0F;
}

// The damage the fighter takes under the active art (claim ult.shulk.art-damage): Jump and Buster 1.3 (jump_damage_mul, buster_damage_mul), Shield 0.5, the others 1
f32 ult_shulk_taken_mul(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || !is_shulk(w, e)) return 1.0F;
    switch (art_now(e)) {
    case ART_JUMP + 1: return ult_vl((World *)w, e, "param_special_n", "jump_damage_mul");
    case ART_BUSTER + 1: return ult_vl((World *)w, e, "param_special_n", "buster_damage_mul");
    case ART_SHIELD + 1: return ult_vl((World *)w, e, "param_special_n", "shield_damage_mul");
    default: return 1.0F;
    }
}

// The knockback the fighter takes (Shield 0.6, Smash 1.2: shield_blown_mul, smash_blown_mul)
f32 ult_shulk_blown_mul(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || !is_shulk(w, e)) return 1.0F;
    switch (art_now(e)) {
    case ART_SHIELD + 1: return ult_vl((World *)w, e, "param_special_n", "shield_blown_mul");
    case ART_SMASH + 1: return ult_vl((World *)w, e, "param_special_n", "smash_blown_mul");
    default: return 1.0F;
    }
}

// What his attacks deal under the active art: the damage (blow = false: Speed 0.7, Shield 0.5, Buster 1.4, Smash 0.3) and the knockback (blow = true: Shield 0.8, Buster 0.65, Smash 1.25); like Hero's Attack Up the
// knockback keeps the move's damage (ult_damage.c)
f32 ult_shulk_power(const World *w, const Entity *e, bool blow)
{
    if (e->kind != SM_KIND_FIGHTER || !is_shulk(w, e)) return 1.0F;
    World *ww = (World *)w;
    switch (art_now(e)) {
    case ART_SPEED + 1: return blow ? 1.0F : ult_vl(ww, e, "param_special_n", "spd_attack_power_mul");
    case ART_SHIELD + 1: return ult_vl(ww, e, "param_special_n", blow ? "shield_blow_mul" : "shield_attack_power_mul");
    case ART_BUSTER + 1: return ult_vl(ww, e, "param_special_n", blow ? "buster_blow_mul" : "buster_attack_power_mul");
    case ART_SMASH + 1: return ult_vl(ww, e, "param_special_n", blow ? "smash_blow_mul" : "smash_attack_power_mul");
    default: return 1.0F;
    }
}

// SPECIAL_N_ACTION begins: the art the stick picked in the menu (the Jump art by default) is active for its time, the others are off
void ult_shulk_entered(World *w, Entity *e, s32 status)
{
    if (status != SHULK_ACTION || !is_shulk(w, e)) return;
    UltExt *x = ult_ext(e);
    s32 pick = 0;
    (void)ult_wk_get_int(x, SEL_ID, &pick);
    s32 art = pick > 0 ? pick - 1 : ART_JUMP;
    for (s32 k = 0; k < 5; k++) (void)ult_wk_set_int(x, ART_ID + (u32)k, 0);
    (void)ult_wk_set_int(x, ART_ID + (u32)art, (s32)(ult_vl(w, e, "param_special_n", kActive[art]) * 60.0F + 0.5F));   // (param_special_n active_time_*, seconds; claim ult.shulk.jump-art-time)
    (void)ult_wk_set_int(x, SEL_ID, 0);
    ult_fxreq_emit(w, e, UFX_KILL_HANDLE, 0, ult_fxreq_handle(ult_h40("shulk_monadarts_center")), 0, NULL, NULL, 0.0F);   // (P+32, the log's kill)
}

// The Monado drawn or put away (the "body" visibility set's monad options, ult_game.c): the art's colour and effect go with it, "swordr" in hand, "swordback4" on his back
// (sp_shulk_artsel_hspeed 440 back, 702 drawn for an attack, 737 back)
void ult_shulk_sword(World *w, Entity *e, bool hand)
{
    if (!is_shulk(w, e)) return;
    const s32 art = art_now(e) - 1;
    if (art < 0) return;
    const char *j = hand ? "swordr" : "swordback4";
    const u64 a = art_fx(art, "shulk_monad_", ""), ef = art_fx(art, "shulk_monadarts_", "_ef");
    fx_kill_kind(w, e, a);
    fx_follow(w, e, a, j, 0.0F, 0.0F);
    if (art == ART_BUSTER) fx_kill_kind(w, e, ef), fx_follow(w, e, ef, j, 0.0F, 0.0F);
}

// The Jump art ends: the game reads the fall's acceleration and cap from the (scaled) params every tick, so a fall under way drops back to the plain ones at once; a speed above the plain cap
// is then braked by air_brake_y (0.009 a tick, Shulk), sp_shulk_artw258 749 .. 773: 2.212 -> 2.203 -> .. (claim ult.shulk.jump-art-fall-cap). The sim's energy keeps the values set when
// the status began, so the two are swapped here when they are still the art's.
static void jump_art_ended(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltEnergy *g = &x->en[ULT_KE_GRAVITY];
    f32 oa = ult_fp_raw(w, e, "air_accel_y") * ult_vl(w, e, "param_special_n", "jump_air_speed_y_mul");
    f32 os = ult_fp_raw(w, e, "air_speed_y_stable") * ult_vl(w, e, "param_special_n", "jump_air_speed_y_max_mul");
    if (sm_absf(-g->accel[1] - oa) < 1e-4F) g->accel[1] = -ult_fp_raw(w, e, "air_accel_y");
    if (sm_absf(g->stable[1] - os) < 1e-4F) g->stable[1] = ult_fp_raw(w, e, "air_speed_y_stable");
}

// each tick the art's frames run down
void ult_shulk_tick(World *w, Entity *e)
{
    if (!is_shulk(w, e)) return;
    UltExt *x = ult_ext(e);
    if (!x->stopped) {
        for (s32 k = 0; k < 5; k++) {
            s32 left = 0;
            if (ult_wk_get_int(x, ART_ID + (u32)k, &left) && left > 0) {
                (void)ult_wk_set_int(x, ART_ID + (u32)k, left - 1);
                if (left == 1 && k == ART_JUMP) jump_art_ended(w, e);
                if (left == 2) {   // (the art's end: its name crossed out over his head, the colour and the effect off, on its last frame: sp_shulk_art_cool 730, the art ends 731)
                    fx_follow(w, e, ult_h40("shulk_monadarts_cancel"), "top", 18.0F, -4.0F);
                    fx_follow(w, e, art_fx(k, "shulk_monadarts_", "_miss"), "top", 18.0F, -4.0F);
                    fx_kill_kind(w, e, art_fx(k, "shulk_monad_", ""));
                    fx_kill_kind(w, e, art_fx(k, "shulk_monadarts_", "_ef"));
                }
                if (left == 1) {   // (the art's end: unavailable for unavailable_time_* seconds; INT_SPECIAL_N_TYPE reads 6, none, from the same record: sp_shulk_art_cool 731)
                    (void)ult_wk_set_int(x, COOL_ID + (u32)k, (s32)(ult_vl(w, e, "param_special_n", kUnavail[k]) * 60.0F + 0.5F));
                    (void)ult_wk_set_int(x, 0x100000C4u, 6);
                }
            }
            s32 cool = 0;
            if (left != 1 && ult_wk_get_int(x, COOL_ID + (u32)k, &cool) && cool > 0) (void)ult_wk_set_int(x, COOL_ID + (u32)k, cool - 1);
        }
    }
    // FIGHTER_SHULK_INSTANCE_WORK_ID_FLOAT_SPECIAL_HI_HEIGHT_MUL (0x51): what the Vault's height is scaled by -- the Jump art's jump_special_hi_height_mul while it lasts
    (void)ult_wk_set_float(x, 0x51u, ult_shulk_jump_art(w, e) ? ult_vl(w, e, "param_special_n", "jump_special_hi_height_mul") : 1.0F);
}
