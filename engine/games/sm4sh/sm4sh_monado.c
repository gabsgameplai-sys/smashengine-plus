// sm4sh_monado.c — Shulk's Monado Arts (claims sm4sh.shulk.art-*), the game's own code: his neutral special's MSC (shulk.mscsb status
// 0x152, scripts 2251 .. 2254) only plays the art's pose for the art in instance int 0x10000084.
//
// Recorded (tests/sm4sh/meter_shulk_art0 .. 5, meter_shulk_speed_len; a raw dump of the fighter: +0x894 the frames since the press or
// the art's start, +0x898 the art shown, +0x8AC the cooldown):
// - A neutral-special press does not change the status: it shows the next art (Jump, Speed, Shield, Buster, Smash; the first press Jump).
//   46 frames after the last press (vl group 12 column 0; the press's tick counts 1) the shown art is made: status 0x152 begins that tick
//   (its pose: SpecialN<Art> / SpecialAirN<Art>, intangible on its frames 0 .. 13 by the motion's own window) and the art acts at once.
// - It lasts 960 frames (Speed: 355 .. 1314 in meter_shulk_speed_len), then a cooldown of 600 (column 2) counts for that art only
//   (claim sm4sh.shulk.art-cooldown): Speed chosen again 15 frames into it makes nothing (meter_shulk_cool_speed: presses 1330, 1340,
//   no status 0x152, the plain full hop at 1450), Jump chosen then is made (meter_shulk_cool_jump: 1330 -> 1375, its full hop at 1450;
//   meter_shulk_speed_len's research run 1650 -> 1695). A press while an art acts shows nothing new (1050: the art goes on). A KO ends
//   the art.
// - The art's factors (vl group 12 row 0 columns 5 .. 40; which column is which attribute is read off the recordings where the
//   value is unique, the rest Tier 4, claim sm4sh.shulk.art-factors): see kArt below.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_sound.h"

#define ART_GROUP 12u
#define ART_COMMIT 0     // column: 46, the frames from the last press to the art
#define ART_COOLDOWN 2   // column: 600
#define ART_FRAMES 960   // the art's length (recorded; no parameter of the 1.1.7 files holds it)
#define ART_INT 0x10000084u   // instance int: the art 0x152's MSC plays
#define ART_STATUS 0x152
enum { ART_JUMP, ART_SPEED, ART_SHIELD, ART_BUSTER, ART_SMASH, ART_COUNT };

// What an art scales: a fighter_param field (sm4sh_fp), or the hits (damage dealt / taken, knockback dealt / taken), by a column of
// group 12 row 0.
enum { AT_DEALT = -1, AT_TAKEN = -2, AT_KB_DEALT = -3, AT_KB_TAKEN = -4 };
typedef struct { s8 art; s16 what; u8 col; } ArtFactor;
static const ArtFactor kArt[] = {
    // Jump: full hop x2 (the jump's speed from the plain gravity: 3.3718 after the first tick, meter_shulk_art1 775), air speed x1.5,
    // damage taken x1.22, gravity x1.3, fall speed x1.22 (all recorded); the double jump x2 and the fast fall x1.3 (columns 11, 10: Tier 4)
    { ART_JUMP, SM4SH_FP_JUMP_HEIGHT, 5 }, { ART_JUMP, SM4SH_FP_HOP_HEIGHT, 5 }, { ART_JUMP, SM4SH_FP_AIR_SPEED, 6 }, { ART_JUMP, AT_TAKEN, 8 },
    { ART_JUMP, SM4SH_FP_GRAVITY, 9 }, { ART_JUMP, SM4SH_FP_FASTFALL_SPEED, 10 }, { ART_JUMP, SM4SH_FP_AIRJUMP_HEIGHT, 11 },
    { ART_JUMP, SM4SH_FP_FALL_SPEED, 12 },
    // Speed: air speed and the stick's air acceleration x1.3, run and dash x1.7, traction x1.5, damage dealt x0.8, full hop x0.77
    // (recorded: meter_shulk_art2); walk x1.7 and the double jump x0.77 (columns 15, 21: Tier 4)
    { ART_SPEED, SM4SH_FP_AIR_SPEED, 13 }, { ART_SPEED, SM4SH_FP_AIR_ACCEL_MUL, 13 }, { ART_SPEED, SM4SH_FP_WALK_MAX, 15 },
    { ART_SPEED, SM4SH_FP_RUN_MAX, 16 }, { ART_SPEED, SM4SH_FP_DASH_INITIAL, 17 }, { ART_SPEED, SM4SH_FP_GROUND_FRICTION, 18 },
    { ART_SPEED, AT_DEALT, 19 }, { ART_SPEED, SM4SH_FP_JUMP_HEIGHT, 20 }, { ART_SPEED, SM4SH_FP_HOP_HEIGHT, 20 },
    { ART_SPEED, SM4SH_FP_AIRJUMP_HEIGHT, 21 },
    // Shield: damage taken x0.67, dealt x0.7, run x0.6, air speed x0.6, dash x0.7, full hop x0.8 (recorded: meter_shulk_art3); knockback
    // taken x0.78, walk x0.6, the double jump x0.8 (columns 23, 30, 32: Tier 4; columns 24 / 25, 1.5 / 1.3, the shield's, not modelled)
    { ART_SHIELD, AT_TAKEN, 22 }, { ART_SHIELD, AT_KB_TAKEN, 23 }, { ART_SHIELD, AT_DEALT, 26 }, { ART_SHIELD, SM4SH_FP_RUN_MAX, 27 },
    { ART_SHIELD, SM4SH_FP_AIR_SPEED, 28 }, { ART_SHIELD, SM4SH_FP_DASH_INITIAL, 29 }, { ART_SHIELD, SM4SH_FP_WALK_MAX, 30 },
    { ART_SHIELD, SM4SH_FP_JUMP_HEIGHT, 31 }, { ART_SHIELD, SM4SH_FP_HOP_HEIGHT, 31 }, { ART_SHIELD, SM4SH_FP_AIRJUMP_HEIGHT, 32 },
    // Buster: damage dealt x1.4, taken x1.13, knockback dealt x0.68 (recorded: meter_shulk_art4; column 34, 1.27, not modelled)
    { ART_BUSTER, AT_DEALT, 33 }, { ART_BUSTER, AT_TAKEN, 35 }, { ART_BUSTER, AT_KB_DEALT, 36 },
    // Smash: knockback dealt x1.18, damage dealt x0.5 (recorded: meter_shulk_art5); knockback taken x1.07 (column 40: Tier 4; 38, 1.12, not
    // modelled)
    { ART_SMASH, AT_KB_DEALT, 37 }, { ART_SMASH, AT_DEALT, 39 }, { ART_SMASH, AT_KB_TAKEN, 40 },
};

static bool is_shulk(const World *w, const Entity *e)
{
    return e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH && !strcmp(sm4sh_char(w, e)->base.name, "shulk");
}

static f32 art_col(const World *w, const Entity *e, u32 col) { return sm4sh_vl(w, e, sm4sh_char(w, e), ART_GROUP, col); }

static f32 art_mul(const World *w, const Entity *e, s32 what)
{
    if (e->game != SM_GAME_SM4SH) return 1.0F;   // (another game's fighter in a mixed match: its ext is not ours)
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->art_on <= 0 || !is_shulk(w, e)) return 1.0F;
    f32 m = 1.0F;
    for (u32 i = 0; i < sizeof kArt / sizeof kArt[0]; i++)
        if (kArt[i].art == x->art_on - 1 && kArt[i].what == what) m *= art_col(w, e, kArt[i].col);
    return m;
}

f32 sm4sh_monado_fp(const World *w, const Entity *e, u32 field)
{
    if (e->kind != SM_KIND_FIGHTER || sm4sh_cext(e)->art_on <= 0) return 1.0F;
    return art_mul(w, e, (s32)field);
}
f32 sm4sh_monado_dealt(const World *w, const Entity *atk) { return atk && atk->kind == SM_KIND_FIGHTER ? art_mul(w, atk, AT_DEALT) : 1.0F; }
f32 sm4sh_monado_taken(const World *w, const Entity *vic) { return vic && vic->kind == SM_KIND_FIGHTER ? art_mul(w, vic, AT_TAKEN) : 1.0F; }
f32 sm4sh_monado_kb(const World *w, const Entity *atk, const Entity *vic)
{
    f32 m = 1.0F;
    if (atk && atk->kind == SM_KIND_FIGHTER) m *= art_mul(w, atk, AT_KB_DEALT);
    if (vic && vic->kind == SM_KIND_FIGHTER) m *= art_mul(w, vic, AT_KB_TAKEN);
    return m;
}

// The neutral special's press (sm4sh_status.c special_group): true when it is Shulk's, taken by the art's choice (no status change).
bool sm4sh_monado_press(World *w, Entity *e)
{
    if (!is_shulk(w, e)) return false;
    Sm4shExt *x = sm4sh_ext(e);
    if (x->art_on > 0) return true;   // (a press while an art acts: nothing shown, meter_shulk_speed_len 1050)
    // (the wheel's sounds, the game's code's (no script asks them): the first press opens it (snd_se_Shulk_Special_N01), each further one names
    // the art turned to (N06 .. N09 Jump .. Buster, N10 Smash); claim sm4sh.shulk.art-sounds)
    static const u32 kTurn[ART_COUNT] = { 0x0767003Du, 0x0767003Eu, 0x0767003Fu, 0x07670040u, 0x0767003Bu };
    const s8 shown = x->art_pressing ? (s8)((x->art_shown + 1) % ART_COUNT) : 0;
    sm4sh_sound_play(w, e, x->art_pressing ? kTurn[shown] : 0x07670029u, 0, 0);
    x->art_shown = shown;
    x->art_pressing = 1;
    x->art_press = 0;   // (counted from this tick: 1 on it, as the game's)
    return true;
}

// A fighter's frame after its status's main (sm4sh_game.c collide): the press's count, the art's time, the cooldown. The status to begin
// now (the art's pose), or -1.
s32 sm4sh_monado_tick(World *w, Entity *e)
{
    if (!is_shulk(w, e)) return -1;
    Sm4shExt *x = sm4sh_ext(e);
    if (x->status == S4ST_DEAD || x->status == S4ST_STANDBY || x->status == S4ST_REBIRTH) {   // (a KO ends the art and the choice)
        x->art_on = 0;
        x->art_pressing = 0;
        x->art_press = x->art_time = x->art_cool = 0;
        return -1;
    }
    if (x->art_cool > 0) x->art_cool--;
    // (the art's sound, snd_se_Shulk_Special_N03_01 .. _05 for Jump .. Smash, the tick after it is made: meter_shulk_art1 346, art5 386)
    if (x->art_on > 0 && x->art_time == 0) sm4sh_sound_play(w, e, 0x07670041u + (u32)(x->art_on - 1), 0, 0);
    if (x->art_on > 0 && ++x->art_time >= ART_FRAMES) {
        x->art_cooled = (u8)(x->art_on - 1);
        x->art_on = 0;
        x->art_time = 0;
        x->art_cool = (s32)art_col(w, e, ART_COOLDOWN);
        sm4sh_sound_play(w, e, 0x0767003Cu, 0, 0);   // (its end: snd_se_Shulk_Special_N05, meter_shulk_cool_jump 1315)
    }
    if (!x->art_pressing) return -1;
    if (++x->art_press < (s32)art_col(w, e, ART_COMMIT)) return -1;
    x->art_pressing = 0;
    x->art_press = 0;
    if (x->art_cool > 0 && x->art_shown == (s8)x->art_cooled) return -1;   // (the art cooling down: no art)
    x->art_on = (s8)(x->art_shown + 1);
    x->art_time = 0;
    sm4sh_work_int_set(w, e, ART_INT, x->art_shown);
    return ART_STATUS;
}
