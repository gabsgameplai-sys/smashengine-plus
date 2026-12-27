// ult_ft_tmpl.c — approximate special moves for the fighters without hand-ported status code
// (data/fighters.toml `specials = "approximate"`; research/ultimate/divergences.toml ult.specials.approx).
//
// Not read from the fighters' lua2cpp status code: a template plays a special as a chain of up to five
// motion steps of the fighter's own motion list (start, hold, main, counter-hit, end), each running its
// own game script (ACMD: the move's real hitboxes, intangibility, grabs), with the movement from the
// motion's root motion (Trans) where it has one, else a table velocity. What each archetype does:
//   - a hold step (charge, loop) lasts while the special button is held, up to a table maximum;
//   - a step with a speed moves the fighter that fast for its first `vframes` frames (the stick's
//     direction for TF_STICK, else the table's), then it falls;
//   - an up special (and every TM_HELPLESS move) ends in FALL_SPECIAL in the air, which lands into
//     LANDING_FALL_SPECIAL (the move's landing lag) and may catch a ledge;
//   - TF_COUNTER: intangible for the window; another fighter's (or weapon's) hitbox reaching the body
//     plays the counter-hit step (its script has the counter attack);
//   - TF_REFLECT: a reflector (param_reflector, or Fox's shape) while the step lasts;
//   - a shot (kShots) is a straight weapon with a table hitbox (ult_article.c ult_article_shot).
// Motions are found by name: per slot X, "special_X" + a suffix per step (_start; _hold/_loop/_charge;
// "", 1, _1, _attack, _fire, _shoot; _end), their air forms "special_air_X..." (or "..._air"). A
// fighter's row in kMoves overrides any step, speed or flag. Fox keeps his traced neutral and down
// special (ult_ft_fox.c); his side and up special are the templates'.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_article.h"
#include "ult_hit.h"
#include "ult_status.h"

#define H(s) ult_h40(s)

enum { SLOT_N, SLOT_S, SLOT_HI, SLOT_LW, NSLOT };
enum { STEP_START, STEP_HOLD, STEP_MAIN, STEP_HIT, STEP_END, NSTEP };
// step kinds
enum { TS_NONE, TS_ONCE, TS_HOLD, TS_FRAMES, TS_IFHIT };
// step flags
enum { TF_STICK = 1, TF_COUNTER = 2, TF_REFLECT = 4, TF_TAKEOFF = 8, TF_NOGRAV = 16 };
// move flags
enum { TM_HELPLESS = 1, TM_NOHELPLESS = 2, TM_FACE_STICK = 4, TM_OFF = 8, TM_NOGRAB = 16, TM_SWAP = 32 };

typedef struct TStep {
    const char *m;      // ground motion (NULL: the default for the step; "-": none)
    const char *am;     // air motion (NULL: derived from m)
    u8 kind;            // TS_* (0: the step's default)
    u8 flags;           // TF_*
    s16 frames;         // TS_HOLD: max hold; TS_FRAMES: length
    f32 speed;          // > 0: moves at this speed ...
    f32 dx, dy;         // ... this way (forward, up; TF_STICK: the stick's, this when neutral)
    s16 vframes;        // ... for this many frames (0: the whole step)
} TStep;

typedef struct TShot {
    s8 step;            // the step that fires it (-1 none)
    u8 frame;           // at this frame of the step
    f32 vx, vy, grav;   // speed (forward, up), gravity per frame
    s16 life;
    f32 ox, oy;         // spawn offset (forward, up)
    f32 dmg, size;
    s16 angle;
    f32 kbg, bkb;
    u8 pierce;
} TShot;

typedef struct TMove {
    TStep st[NSTEP];
    u8 flags;           // TM_*
    s16 landing;        // landing lag after a helpless fall (0: 30)
    TShot shot;
} TMove;

typedef struct TFighter {
    const char *name;
    TMove m[NSLOT];
} TFighter;

#define SHOT(stp, fr, vx_, vy_, g, life_, ox_, oy_, dmg_, size_, ang, kbg_, bkb_) \
    .shot = { (stp), (fr), (vx_), (vy_), (g), (life_), (ox_), (oy_), (dmg_), (size_), (ang), (kbg_), (bkb_), 0 }
#define NOSHOT .shot = { -1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }
// a directional recovery: the main step moves `sp` along the stick for `n` frames
#define DIRREC(sp, n) { .flags = TF_STICK | TF_TAKEOFF, .speed = (sp), .dx = 0.0F, .dy = 1.0F, .vframes = (n) }
#define RISE(sp, n) { .flags = TF_TAKEOFF, .speed = (sp), .dx = 0.0F, .dy = 1.0F, .vframes = (n) }

#define SWAP_STEPS .st = { [STEP_START] = { .m = "special_lw_in", .am = "special_air_lw_in" }, [STEP_HOLD] = { .m = "-", .am = "-" }, \
                            [STEP_MAIN] = { .m = "-", .am = "-" }, [STEP_HIT] = { .m = "-", .am = "-" }, [STEP_END] = { .m = "-", .am = "-" } }

#define IC_ROWS \
    [SLOT_N] = { SHOT(STEP_MAIN, 14, 1.4F, 0.0F, 0.0F, 60, 6.0F, 4.0F, 3.0F, 2.5F, 361, 30.0F, 20.0F) }, \
    [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1", .am = "special_air_s1", .speed = 1.2F, .dx = 1.0F, .dy = 0.0F } }, .flags = TM_FACE_STICK, NOSHOT }, \
    [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start", .am = "special_air_hi_start" }, \
                          [STEP_MAIN] = { .m = "special_hi_throw", .am = "special_air_hi_throw", .flags = TF_TAKEOFF | TF_NOGRAV, .speed = 3.0F, .dx = 0.0F, .dy = 1.0F, .vframes = 18 } }, \
                  .landing = 30, NOSHOT }, \
    [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw" } }, NOSHOT }

// The rows. A zero step takes the defaults; a motion "-" drops the step.
static const TFighter kMoves[] = {
    { "fox", {
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start", .flags = TF_NOGRAV }, [STEP_MAIN] = { .m = "special_s", .kind = TS_FRAMES, .frames = 9, .flags = TF_NOGRAV, .speed = 6.0F, .dx = 1.0F, .dy = 0.0F },
                             [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK | TM_HELPLESS, .landing = 20, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_HOLD] = { .m = "special_hi_hold", .am = "special_hi_hold_air", .kind = TS_ONCE, .flags = TF_NOGRAV },
                              [STEP_MAIN] = { .m = "special_hi", .flags = TF_STICK | TF_TAKEOFF, .speed = 3.0F, .dx = 0.0F, .dy = 1.0F, .vframes = 28 } }, .landing = 30, NOSHOT },
    } },
    { "falco", {
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start", .flags = TF_NOGRAV }, [STEP_MAIN] = { .m = "special_s", .kind = TS_FRAMES, .frames = 8, .flags = TF_NOGRAV, .speed = 6.0F, .dx = 1.0F, .dy = 0.0F },
                             [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK | TM_HELPLESS, .landing = 20, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_HOLD] = { .m = "special_hi_hold", .am = "special_hi_hold_air", .kind = TS_ONCE, .flags = TF_NOGRAV },
                              [STEP_MAIN] = { .m = "special_hi", .flags = TF_STICK | TF_TAKEOFF, .speed = 3.0F, .dx = 0.0F, .dy = 1.0F, .vframes = 25 } }, .landing = 30, NOSHOT },
        [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_ONCE } }, SHOT(STEP_HOLD, 4, 4.0F, 0.0F, 0.0F, 40, 8.0F, 6.0F, 3.0F, 1.5F, 361, 0.0F, 0.0F) },
        [SLOT_LW] = { NOSHOT },
    } },
    { "wolf", {
        [SLOT_N] = { SHOT(STEP_MAIN, 18, 2.8F, 0.0F, 0.0F, 45, 8.0F, 6.0F, 5.0F, 2.0F, 361, 30.0F, 20.0F) },
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start", .flags = TF_NOGRAV }, [STEP_MAIN] = { .m = "special_s", .kind = TS_FRAMES, .frames = 10, .flags = TF_NOGRAV, .speed = 5.5F, .dx = 1.0F, .dy = 0.0F },
                             [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK | TM_HELPLESS, .landing = 20, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_HOLD] = { .m = "special_hi_hold", .am = "special_hi_hold_air", .kind = TS_ONCE, .flags = TF_NOGRAV },
                              [STEP_MAIN] = { .m = "special_hi", .kind = TS_FRAMES, .frames = 20, .flags = TF_STICK | TF_TAKEOFF, .speed = 3.0F, .dx = 0.0F, .dy = 1.0F },
                              [STEP_END] = { .m = "special_hi_fall" } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_HOLD] = { .m = "special_lw_loop", .kind = TS_HOLD, .frames = 40, .flags = TF_REFLECT } }, NOSHOT },
    } },
    { "mario", {
        [SLOT_N] = { SHOT(STEP_MAIN, 17, 1.7F, -0.4F, 0.08F, 60, 6.0F, 7.0F, 5.0F, 2.2F, 361, 10.0F, 25.0F) },
        [SLOT_LW] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 40 }, [STEP_MAIN] = { .m = "special_lw_light" } }, NOSHOT },
    } },
    { "mariod", { [SLOT_N] = { SHOT(STEP_MAIN, 17, 1.6F, -0.2F, 0.10F, 60, 6.0F, 7.0F, 5.0F, 2.2F, 361, 10.0F, 25.0F) } } },
    { "luigi", {
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF | TF_NOGRAV, .speed = 3.6F, .dx = 0.2F, .dy = 1.0F, .vframes = 16 } }, .landing = 30, NOSHOT },
        [SLOT_N] = { SHOT(STEP_MAIN, 17, 1.2F, 0.0F, 0.0F, 70, 6.0F, 7.0F, 6.0F, 2.2F, 361, 10.0F, 25.0F) },
        [SLOT_S] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 50 }, [STEP_MAIN] = { .m = "special_s", .flags = TF_NOGRAV | TF_TAKEOFF, .speed = 3.0F, .dx = 1.0F, .dy = 0.1F, .vframes = 16 },
                             [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK, NOSHOT },
    } },
    { "pikachu", {
        [SLOT_N] = { SHOT(STEP_MAIN, 18, 1.4F, -1.2F, 0.10F, 80, 6.0F, 4.0F, 5.0F, 2.5F, 361, 30.0F, 20.0F) },
        [SLOT_S] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_s", .am = "special_s", .flags = TF_NOGRAV | TF_TAKEOFF, .speed = 3.0F, .dx = 1.0F, .dy = 0.3F, .vframes = 16 },
                             [STEP_END] = { .m = "special_s_end", .am = "special_air_s_end" } }, .flags = TM_FACE_STICK, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_air_hi1", .kind = TS_FRAMES, .frames = 8, .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 4.5F, .dx = 0.0F, .dy = 1.0F },
                              [STEP_HIT] = { .m = "special_air_hi2", .kind = TS_FRAMES, .frames = 7, .flags = TF_STICK | TF_NOGRAV, .speed = 4.5F, .dx = 1.0F, .dy = 1.0F },
                              [STEP_END] = { .m = "special_hi_end", .am = "special_air_hi_end" } }, .landing = 20, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw" }, [STEP_HIT] = { .m = "-" } }, NOSHOT },
    } },
    { "pichu", {
        [SLOT_N] = { SHOT(STEP_MAIN, 18, 1.5F, -1.2F, 0.10F, 70, 6.0F, 4.0F, 4.0F, 2.3F, 361, 30.0F, 20.0F) },
        [SLOT_S] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_s", .am = "special_s", .flags = TF_NOGRAV | TF_TAKEOFF, .speed = 3.2F, .dx = 1.0F, .dy = 0.3F, .vframes = 16 },
                             [STEP_END] = { .m = "special_s_end", .am = "special_air_s_end" } }, .flags = TM_FACE_STICK, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_air_hi1", .kind = TS_FRAMES, .frames = 8, .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 4.5F, .dx = 0.0F, .dy = 1.0F },
                              [STEP_HIT] = { .m = "special_air_hi2", .kind = TS_FRAMES, .frames = 7, .flags = TF_STICK | TF_NOGRAV, .speed = 4.5F, .dx = 1.0F, .dy = 1.0F },
                              [STEP_END] = { .m = "special_hi_end", .am = "special_air_hi_end" } }, .landing = 20, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw" }, [STEP_HIT] = { .m = "-" } }, NOSHOT },
    } },
    { "samus", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_s" }, [STEP_HOLD] = { .m = "special_n_h", .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n_f" } },
                     SHOT(STEP_MAIN, 3, 2.4F, 0.0F, 0.0F, 70, 10.0F, 8.0F, 10.0F, 3.0F, 361, 60.0F, 25.0F) },
        [SLOT_S] = { SHOT(STEP_MAIN, 20, 1.2F, 0.0F, 0.0F, 90, 8.0F, 9.0F, 8.0F, 2.2F, 361, 50.0F, 30.0F) },
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .flags = TF_TAKEOFF } }, .landing = 30, NOSHOT },
    } },
    { "samusd", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_s" }, [STEP_HOLD] = { .m = "special_n_h", .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n_f" } },
                     SHOT(STEP_MAIN, 3, 2.4F, 0.0F, 0.0F, 70, 10.0F, 8.0F, 10.0F, 3.0F, 361, 60.0F, 25.0F) },
        [SLOT_S] = { SHOT(STEP_MAIN, 20, 1.2F, 0.0F, 0.0F, 90, 8.0F, 9.0F, 8.0F, 2.2F, 361, 50.0F, 30.0F) },
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .flags = TF_TAKEOFF } }, .landing = 30, NOSHOT },
    } },
    { "rockman", {
        [SLOT_N] = { SHOT(STEP_MAIN, 8, 2.2F, 0.0F, 0.0F, 30, 8.0F, 7.0F, 3.0F, 1.5F, 361, 20.0F, 5.0F) },
        [SLOT_S] = { SHOT(STEP_MAIN, 20, 1.3F, 0.0F, 0.0F, 90, 8.0F, 7.0F, 5.0F, 2.5F, 50, 60.0F, 30.0F) },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_squat" }, [STEP_MAIN] = RISE(3.4F, 26) }, .landing = 25, NOSHOT },
    } },
    { "ness", {
        [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 40 }, [STEP_MAIN] = { .m = "special_n_fire" } },
                     SHOT(STEP_MAIN, 1, 0.6F, -0.3F, 0.02F, 80, 10.0F, 10.0F, 12.0F, 5.0F, 361, 70.0F, 40.0F) },
        [SLOT_S] = { SHOT(STEP_MAIN, 22, 3.5F, 0.0F, 0.0F, 25, 8.0F, 8.0F, 8.0F, 2.5F, 50, 80.0F, 30.0F) },
        [SLOT_HI] = { .st = { [STEP_HOLD] = { .kind = TS_FRAMES, .frames = 30 }, [STEP_MAIN] = { .m = "special_air_hi", .am = "special_air_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.5F, .dx = 0.0F, .dy = 1.0F, .vframes = 30 },
                              [STEP_END] = { .m = "-" } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 90 }, [STEP_HIT] = { .m = "-" } }, NOSHOT },
    } },
    { "lucas", {
        [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 40 }, [STEP_MAIN] = { .m = "special_n_fire" } },
                     SHOT(STEP_MAIN, 1, 0.6F, -0.3F, 0.02F, 80, 10.0F, 10.0F, 12.0F, 5.0F, 361, 70.0F, 40.0F) },
        [SLOT_S] = { SHOT(STEP_MAIN, 22, 3.5F, 0.0F, 0.0F, 25, 8.0F, 8.0F, 8.0F, 2.5F, 50, 80.0F, 30.0F) },
        [SLOT_HI] = { .st = { [STEP_HOLD] = { .kind = TS_FRAMES, .frames = 30 }, [STEP_MAIN] = { .m = "special_air_hi", .am = "special_air_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.5F, .dx = 0.0F, .dy = 1.0F, .vframes = 30 },
                              [STEP_END] = { .m = "-" } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 90 }, [STEP_HIT] = { .m = "-" } }, NOSHOT },
    } },
    { "sheik", {
        [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 40 }, [STEP_HIT] = { .m = "-" } },
                     SHOT(STEP_END, 4, 4.5F, 0.0F, 0.0F, 25, 8.0F, 8.0F, 3.0F, 1.5F, 361, 30.0F, 5.0F) },
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s" }, [STEP_HOLD] = { .m = "special_s_hold", .kind = TS_HOLD, .frames = 40 }, [STEP_MAIN] = { .m = "special_s_fire" } },
                     SHOT(STEP_MAIN, 6, 2.2F, 0.4F, 0.08F, 60, 8.0F, 8.0F, 10.0F, 3.0F, 50, 60.0F, 40.0F) },
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.8F, .dx = 0.0F, .dy = 1.0F, .vframes = 20 } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw", .flags = TF_TAKEOFF | TF_NOGRAV, .speed = 2.5F, .dx = 0.3F, .dy = 1.0F, .vframes = 15 },
                              [STEP_HIT] = { .m = "special_lw_attack", .kind = TS_ONCE, .flags = TF_NOGRAV, .speed = 3.0F, .dx = 0.6F, .dy = -1.0F, .vframes = 25 },
                              [STEP_END] = { .m = "special_lw_attack_landing", .am = "-" } }, NOSHOT },
    } },
    { "zelda", {
        [SLOT_N] = { NOSHOT },
        [SLOT_S] = { .st = { [STEP_HOLD] = { .kind = TS_FRAMES, .frames = 30 } }, SHOT(STEP_HOLD, 1, 1.6F, 0.0F, 0.0F, 60, 10.0F, 8.0F, 12.0F, 3.5F, 361, 60.0F, 40.0F) },
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 4.0F, .dx = 0.0F, .dy = 1.0F, .vframes = 16 } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_lw_attack" } }, NOSHOT },
    } },
    { "palutena", {
        [SLOT_N] = { SHOT(STEP_MAIN, 20, 2.8F, 0.0F, 0.0F, 40, 8.0F, 10.0F, 3.0F, 2.5F, 361, 40.0F, 10.0F) },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 5.0F, .dx = 0.0F, .dy = 1.0F, .vframes = 14 } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw_reflect", .flags = TF_COUNTER | TF_REFLECT }, [STEP_HIT] = { .m = "-" } }, NOSHOT },
    } },
    { "cloud", {
        [SLOT_N] = { SHOT(STEP_MAIN, 15, 2.2F, 0.0F, 0.0F, 45, 10.0F, 5.0F, 8.0F, 3.0F, 361, 60.0F, 30.0F) },
        [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1" } }, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF | TF_NOGRAV, .speed = 3.5F, .dx = 0.0F, .dy = 1.0F, .vframes = 18 }, [STEP_END] = { .m = "special_hi2_fall", .am = "special_hi2_fall", .kind = TS_FRAMES, .frames = 1 } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start" }, [STEP_HOLD] = { .m = "special_lw_loop", .kind = TS_HOLD, .frames = 90 }, [STEP_MAIN] = { .m = "-" }, [STEP_END] = { .m = "special_lw_end" } }, NOSHOT },
    } },
    { "jack", {
        [SLOT_N] = { .st = { [STEP_MAIN] = { .m = "special_n" } }, SHOT(STEP_MAIN, 12, 5.0F, 0.0F, 0.0F, 20, 8.0F, 8.0F, 2.0F, 1.5F, 361, 20.0F, 5.0F) },
        [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1" } }, SHOT(STEP_MAIN, 18, 2.0F, 0.0F, 0.0F, 40, 8.0F, 8.0F, 2.0F, 2.5F, 50, 30.0F, 20.0F) },
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi2", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.2F, .dx = 0.0F, .dy = 1.0F, .vframes = 15 }, [STEP_END] = { .m = "special_hi2_end_f", .am = "special_hi2_end_f" } }, .landing = 25, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start", .flags = TF_COUNTER }, [STEP_HOLD] = { .m = "special_lw_loop", .kind = TS_HOLD, .frames = 40, .flags = TF_COUNTER },
                              [STEP_MAIN] = { .m = "-" }, [STEP_HIT] = { .m = "special_lw_attack" }, [STEP_END] = { .m = "special_lw_end" } }, NOSHOT },
    } },
    { "snake", {
        [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 40 }, [STEP_MAIN] = { .m = "special_n_throw_m", .am = "special_air_n_throw_m" } },
                     SHOT(STEP_MAIN, 8, 1.6F, 1.2F, 0.10F, 90, 8.0F, 10.0F, 8.0F, 3.5F, 361, 60.0F, 40.0F) },
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_HOLD] = { .m = "-" }, [STEP_MAIN] = { .m = "-" } }, SHOT(STEP_START, 40, 2.5F, 0.0F, 0.0F, 70, 8.0F, 8.0F, 12.0F, 3.0F, 361, 60.0F, 30.0F) },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start", .am = "special_air_hi_start" }, [STEP_MAIN] = { .m = "special_air_hi_hang", .am = "special_air_hi_hang", .kind = TS_FRAMES, .frames = 50, .flags = TF_TAKEOFF | TF_NOGRAV, .speed = 2.4F, .dx = 0.0F, .dy = 1.0F, .vframes = 40 },
                              [STEP_END] = { .m = "special_air_hi_cut", .am = "special_air_hi_cut" } }, .landing = 25, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start" }, [STEP_MAIN] = { .m = "special_lw_ground", .am = "special_air_lw_ground" } }, NOSHOT },
    } },
    { "sonic", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start" }, [STEP_MAIN] = { .m = "special_n_homing", .am = "special_n_homing", .kind = TS_FRAMES, .frames = 20, .flags = TF_NOGRAV | TF_TAKEOFF, .speed = 4.0F, .dx = 1.0F, .dy = -0.3F },
                             [STEP_END] = { .m = "special_n_rebound", .am = "special_n_rebound" } }, NOSHOT },
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_HOLD] = { .m = "special_s_hold", .am = "special_s_hold", .kind = TS_HOLD, .frames = 60 },
                             [STEP_MAIN] = { .m = "special_s_spin", .am = "special_s_spin", .kind = TS_FRAMES, .frames = 35, .speed = 3.5F, .dx = 1.0F, .dy = 0.0F },
                             [STEP_END] = { .m = "special_s_end", .am = "special_air_s_end" } }, .flags = TM_FACE_STICK, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_squat", .am = "-" }, [STEP_MAIN] = { .m = "special_hi", .am = "special_hi", .flags = TF_TAKEOFF | TF_NOGRAV, .speed = 4.0F, .dx = 0.0F, .dy = 1.0F, .vframes = 18 } },
                      .flags = TM_NOHELPLESS, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start" }, [STEP_HOLD] = { .m = "special_lw_hold", .kind = TS_HOLD, .frames = 60 },
                              [STEP_MAIN] = { .m = "special_s_spin", .am = "special_s_spin", .kind = TS_FRAMES, .frames = 30, .speed = 3.5F, .dx = 1.0F, .dy = 0.0F }, [STEP_END] = { .m = "special_lw_end" } }, NOSHOT },
    } },
    { "pit", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start" }, [STEP_HOLD] = { .m = "special_n_hold_s", .kind = TS_HOLD, .frames = 40 }, [STEP_MAIN] = { .m = "special_n_fire_s" } },
                     SHOT(STEP_MAIN, 2, 3.5F, 0.0F, 0.0F, 45, 10.0F, 8.0F, 5.0F, 1.8F, 361, 20.0F, 10.0F) },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi", .am = "special_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.5F, .dx = 0.0F, .dy = 1.0F, .vframes = 40 },
                              [STEP_END] = { .m = "special_air_hi_end", .am = "special_air_hi_end" } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start_r_no_shield" }, [STEP_HOLD] = { .m = "special_lw_hold", .kind = TS_HOLD, .frames = 60, .flags = TF_REFLECT }, [STEP_END] = { .m = "special_lw_end_r_no_shield" } }, NOSHOT },
    } },
    { "pitb", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start" }, [STEP_HOLD] = { .m = "special_n_hold_s", .kind = TS_HOLD, .frames = 40 }, [STEP_MAIN] = { .m = "special_n_fire_s" } },
                     SHOT(STEP_MAIN, 2, 4.0F, 0.0F, 0.0F, 35, 10.0F, 8.0F, 6.0F, 1.8F, 361, 30.0F, 15.0F) },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi", .am = "special_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.5F, .dx = 0.0F, .dy = 1.0F, .vframes = 40 },
                              [STEP_END] = { .m = "special_air_hi_end", .am = "special_air_hi_end" } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start_r_no_shield" }, [STEP_HOLD] = { .m = "special_lw_hold", .kind = TS_HOLD, .frames = 60, .flags = TF_REFLECT }, [STEP_END] = { .m = "special_lw_end_r_no_shield" } }, NOSHOT },
    } },
    { "marth", { [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1" } }, NOSHOT }, [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER } }, NOSHOT } } },
    { "lucina", { [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1" } }, NOSHOT }, [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER } }, NOSHOT } } },
    { "roy", { [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1" } }, NOSHOT }, [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER } }, NOSHOT },
               [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 } }, NOSHOT } } },
    { "chrom", { [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1" } }, NOSHOT }, [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER } }, NOSHOT },
                 [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 } }, NOSHOT },
                 [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_1" }, [STEP_MAIN] = { .m = "special_hi_2", .flags = TF_TAKEOFF }, [STEP_END] = { .m = "special_hi_4", .am = "special_hi_4" } }, .landing = 30, NOSHOT } } },
    { "ike", { [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER } }, NOSHOT },
               [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_HOLD] = { .m = "special_s_hold", .kind = TS_HOLD, .frames = 60 },
                                    [STEP_MAIN] = { .m = "special_s_dash", .kind = TS_FRAMES, .frames = 14, .flags = TF_NOGRAV, .speed = 5.0F, .dx = 1.0F, .dy = 0.0F },
                                    [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK | TM_HELPLESS, .landing = 25, NOSHOT },
               [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_1" }, [STEP_MAIN] = { .m = "special_hi_2", .flags = TF_TAKEOFF }, [STEP_END] = { .m = "special_hi_4", .am = "special_hi_4" } }, .landing = 30, NOSHOT } } },
    { "kamui", { [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER } }, NOSHOT } } },
    { "shulk", { [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF | TF_NOGRAV, .speed = 3.2F, .dx = 0.0F, .dy = 1.0F, .vframes = 20 } }, .landing = 30, NOSHOT }, [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER }, [STEP_HIT] = { .m = "special_lw_attack" } }, NOSHOT }, [SLOT_N] = { .flags = TM_OFF, NOSHOT } } },
    { "gekkouga", { [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s" }, [STEP_MAIN] = { .m = "special_s_attack_f", .am = "special_air_s_attack_f" }, [STEP_END] = { .m = "special_s_end_f", .am = "special_air_s_end_f" } }, .flags = TM_FACE_STICK, NOSHOT }, [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER }, [STEP_HIT] = { .m = "special_lw_attack" } }, NOSHOT },
                    [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n_shot" } }, SHOT(STEP_MAIN, 3, 2.5F, 0.0F, 0.0F, 40, 8.0F, 8.0F, 6.0F, 2.5F, 361, 30.0F, 20.0F) },
                    [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_air_hi", .am = "special_air_hi", .kind = TS_FRAMES, .frames = 20, .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 4.0F, .dx = 0.0F, .dy = 1.0F },
                                          [STEP_END] = { .m = "special_air_hi_end", .am = "special_air_hi_end" } }, .landing = 25, NOSHOT } } },
    { "koopajr", { [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi_jr_rise", .am = "special_hi_jr_rise", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.4F, .dx = 0.0F, .dy = 1.0F, .vframes = 25 },
                                          [STEP_END] = { .m = "special_hi_jr_fall", .am = "special_hi_jr_fall" } }, .landing = 30, NOSHOT } } },
    { "littlemac", { [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_jump" }, [STEP_MAIN] = { .m = "special_air_s_blow", .am = "special_air_s_blow" } }, .flags = TM_FACE_STICK | TM_HELPLESS, NOSHOT }, [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.2F, .dx = 0.0F, .dy = 1.0F, .vframes = 18 } }, .landing = 30, NOSHOT },
                     [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER } }, NOSHOT }, [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start", .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n_dash" } }, NOSHOT } } },
    { "captain", {
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF } }, .landing = 30, NOSHOT },
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" } }, .flags = TM_FACE_STICK, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw" }, [STEP_END] = { .m = "special_lw_end", .am = "special_air_lw_end" } }, NOSHOT },
    } },
    { "ganon", {
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw" }, [STEP_END] = { .m = "special_lw_end", .am = "special_air_lw_end" } }, NOSHOT },
    } },
    { "donkey", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start" }, [STEP_HOLD] = { .m = "special_n_loop", .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n" }, [STEP_END] = { .m = "-" } }, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .flags = TF_TAKEOFF, .speed = 1.2F, .dx = 0.0F, .dy = 1.0F, .vframes = 50 } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start", .am = "-" }, [STEP_HOLD] = { .m = "special_lw_loop", .am = "-", .kind = TS_ONCE }, [STEP_MAIN] = { .m = "-", .am = "special_air_lw" }, [STEP_END] = { .m = "special_lw_end", .am = "-" } }, NOSHOT },
    } },
    { "link", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start", .kind = TS_HOLD, .frames = 60 } }, SHOT(STEP_MAIN, 2, 3.5F, 0.0F, 0.02F, 50, 8.0F, 8.0F, 6.0F, 2.0F, 361, 40.0F, 15.0F) },
        [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1" } }, SHOT(STEP_MAIN, 18, 2.5F, 0.0F, 0.0F, 50, 8.0F, 8.0F, 5.0F, 2.5F, 361, 30.0F, 20.0F) },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start", .am = "-" }, [STEP_HOLD] = { .m = "special_hi_hold", .am = "-", .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_hi", .am = "special_air_hi", .speed = 2.4F, .dx = 0.0F, .dy = 1.0F, .vframes = 22 } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw" } }, NOSHOT },
    } },
    { "younglink", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start", .kind = TS_HOLD, .frames = 60 } }, SHOT(STEP_MAIN, 2, 3.5F, 0.0F, 0.02F, 50, 8.0F, 8.0F, 5.0F, 2.0F, 361, 40.0F, 15.0F) },
        [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1" } }, SHOT(STEP_MAIN, 18, 2.5F, 0.0F, 0.0F, 50, 8.0F, 8.0F, 4.0F, 2.5F, 361, 30.0F, 20.0F) },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start", .am = "-" }, [STEP_HOLD] = { .m = "special_hi_hold", .am = "-", .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_hi", .am = "special_air_hi", .flags = TF_TAKEOFF, .speed = 1.6F, .dx = 0.0F, .dy = 1.0F, .vframes = 40 } }, .landing = 30, NOSHOT },
    } },
    { "toonlink", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start", .kind = TS_HOLD, .frames = 60 } }, SHOT(STEP_MAIN, 2, 3.2F, 0.0F, 0.03F, 50, 8.0F, 8.0F, 5.0F, 2.0F, 361, 40.0F, 15.0F) },
        [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1" } }, SHOT(STEP_MAIN, 18, 2.5F, 0.0F, 0.0F, 50, 8.0F, 8.0F, 4.0F, 2.5F, 361, 30.0F, 20.0F) },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start", .am = "-" }, [STEP_HOLD] = { .m = "special_hi_hold", .am = "-", .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_hi", .am = "special_air_hi", .flags = TF_TAKEOFF, .speed = 1.6F, .dx = 0.0F, .dy = 1.0F, .vframes = 40 } }, .landing = 30, NOSHOT },
    } },
    { "szerosuit", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start", .kind = TS_ONCE }, [STEP_MAIN] = { .m = "special_n_shoot" } }, SHOT(STEP_MAIN, 2, 2.0F, 0.0F, 0.0F, 40, 8.0F, 8.0F, 4.0F, 2.5F, 361, 10.0F, 5.0F) },
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start", .flags = TF_TAKEOFF } , [STEP_END] = { .m = "-" } }, NOSHOT },
    } },
    { "inkling", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start" }, [STEP_HOLD] = { .m = "special_n_fire_n", .kind = TS_HOLD, .frames = 60 }, [STEP_END] = { .m = "special_n_end" } },
                     SHOT(STEP_HOLD, 1, 3.0F, 0.0F, 0.02F, 15, 8.0F, 7.0F, 1.0F, 2.0F, 361, 10.0F, 0.0F) },
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_HOLD] = { .m = "special_s_run", .am = "special_air_s_run", .kind = TS_HOLD, .frames = 60, .speed = 2.2F, .dx = 1.0F, .dy = 0.0F }, [STEP_END] = { .m = "special_s_end" } },
                     .flags = TM_FACE_STICK, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi_jump_squid", .am = "special_hi_jump_squid", .kind = TS_FRAMES, .frames = 28, .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.5F, .dx = 0.0F, .dy = 1.0F, .vframes = 25 },
                              [STEP_END] = { .m = "special_hi_top_squid", .am = "special_hi_top_squid" } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start" }, [STEP_MAIN] = { .m = "special_lw_max" } }, SHOT(STEP_MAIN, 8, 1.4F, 1.5F, 0.10F, 80, 8.0F, 8.0F, 10.0F, 4.0F, 361, 60.0F, 40.0F) },
    } },
    { "koopa", {
        [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 } }, NOSHOT },
        [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s_catch", .am = "special_s_air_catch" } }, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .flags = TF_TAKEOFF, .speed = 1.2F, .dx = 0.0F, .dy = 1.0F, .vframes = 45 } }, .landing = 30, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw", .flags = TF_TAKEOFF } }, .flags = TM_NOHELPLESS, NOSHOT },
    } },
    { "yoshi", {
        [SLOT_N] = { .st = { [STEP_MAIN] = { .m = "special_n" } }, NOSHOT },
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_air_s_start" }, [STEP_HOLD] = { .m = "special_s_loop", .kind = TS_HOLD, .frames = 60, .speed = 2.5F, .dx = 1.0F, .dy = 0.0F }, [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi" } }, .flags = TM_NOHELPLESS, NOSHOT },   // (the egg is an article made by the script flags EGG_APPEAR / EGG_SHOOT, ult_ft_yoshi_art.inc)
        [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw", .flags = TF_TAKEOFF }, [STEP_END] = { .m = "special_lw_landing", .am = "-" } }, .flags = TM_NOHELPLESS, NOSHOT },
    } },
    { "kirby", {
        [SLOT_N] = { .flags = TM_OFF, NOSHOT },
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_HOLD] = { .m = "special_s_hold", .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_s" } }, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.2F, .dx = 0.0F, .dy = 1.0F, .vframes = 18 }, [STEP_HIT] = { .m = "special_hi2" }, [STEP_END] = { .m = "special_hi4" } }, .landing = 25, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw" }, [STEP_MAIN] = { .m = "special_lw2", .kind = TS_FRAMES, .frames = 35 } }, .flags = TM_NOHELPLESS, NOSHOT },
    } },
    { "metaknight", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start" }, [STEP_HOLD] = { .m = "special_n_spin", .am = "special_n_spin", .kind = TS_FRAMES, .frames = 50 }, [STEP_END] = { .m = "special_n_end" } }, NOSHOT },
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_MAIN] = { .m = "special_s_drill", .am = "special_s_drill" }, [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK | TM_HELPLESS, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "-" }, [STEP_MAIN] = { .m = "special_hi", .am = "special_hi", .flags = TF_TAKEOFF }, [STEP_END] = { .m = "-" } }, .landing = 25, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start" }, [STEP_MAIN] = { .m = "special_lw" }, [STEP_END] = { .m = "special_lw_end" } }, .flags = TM_HELPLESS, NOSHOT },
    } },
    { "diddy", {
        [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start" }, [STEP_HOLD] = { .m = "special_n_charge", .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n_shoot" } }, SHOT(STEP_MAIN, 3, 3.0F, 0.2F, 0.02F, 50, 8.0F, 8.0F, 5.0F, 2.0F, 361, 30.0F, 10.0F) },
        [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_MAIN] = { .m = "special_air_s_jump", .am = "special_air_s_jump", .flags = TF_TAKEOFF, .speed = 2.8F, .dx = 1.0F, .dy = 0.6F, .vframes = 20 }, [STEP_END] = { .m = "special_air_s_kick", .am = "special_air_s_kick" } }, .flags = TM_FACE_STICK | TM_HELPLESS, NOSHOT },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_HOLD] = { .m = "special_hi_charge", .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_air_hi_jump", .am = "special_air_hi_jump", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.0F, .dx = 0.0F, .dy = 1.0F, .vframes = 30 } }, .landing = 30, NOSHOT },
    } },
    { "robot", {
        [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s", .kind = TS_FRAMES, .frames = 40 } }, NOSHOT },
        [SLOT_N] = { SHOT(STEP_MAIN, 20, 3.0F, 0.0F, 0.0F, 40, 10.0F, 8.0F, 6.0F, 2.5F, 361, 50.0F, 20.0F) },
        [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi" }, [STEP_MAIN] = { .m = "special_hi_rise", .am = "special_hi_rise", .kind = TS_FRAMES, .frames = 40, .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 2.4F, .dx = 0.0F, .dy = 1.0F },
                              [STEP_END] = { .m = "special_hi_end", .am = "special_hi_end" } }, .landing = 25, NOSHOT },
        [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start" }, [STEP_HOLD] = { .m = "special_lw_hold", .kind = TS_HOLD, .frames = 40 } }, SHOT(STEP_MAIN, 6, 2.5F, 0.5F, 0.08F, 70, 8.0F, 6.0F, 10.0F, 3.0F, 361, 50.0F, 30.0F) },
    } },
    { "lucario", { [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 } }, SHOT(STEP_MAIN, 8, 2.4F, 0.0F, 0.0F, 60, 10.0F, 8.0F, 9.0F, 3.0F, 361, 50.0F, 30.0F) },
                   [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi_move", .am = "special_hi_move", .kind = TS_FRAMES, .frames = 28, .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.6F, .dx = 0.0F, .dy = 1.0F },
                                         [STEP_END] = { .m = "special_hi_end", .am = "special_air_hi_end" } }, .landing = 30, NOSHOT },
                   [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER }, [STEP_HIT] = { .m = "special_lw_split" }, [STEP_END] = { .m = "-" } }, NOSHOT } } },
    { "mewtwo", { [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n_shoot" } }, SHOT(STEP_MAIN, 6, 2.6F, 0.0F, 0.0F, 60, 10.0F, 8.0F, 10.0F, 3.2F, 361, 50.0F, 30.0F) },
                  [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi", .kind = TS_FRAMES, .frames = 10, .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 7.0F, .dx = 0.0F, .dy = 1.0F } }, .landing = 25, NOSHOT } } },
    { "wiifit", { [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n_shoot" } }, SHOT(STEP_MAIN, 6, 2.2F, 0.0F, 0.0F, 60, 10.0F, 8.0F, 9.0F, 3.0F, 361, 50.0F, 30.0F) },
                  [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi_jump", .am = "special_hi_jump", .flags = TF_STICK | TF_TAKEOFF, .speed = 3.0F, .dx = 0.0F, .dy = 1.0F, .vframes = 14 } }, .landing = 25, NOSHOT } } },
    { "reflet", { [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n_shoot" } }, SHOT(STEP_MAIN, 10, 2.5F, 0.0F, 0.0F, 40, 10.0F, 8.0F, 6.0F, 2.5F, 361, 40.0F, 20.0F) },
                  [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 2.8F, .dx = 0.0F, .dy = 1.0F, .vframes = 18 } }, .landing = 25, NOSHOT } } },
    { "pacman", { [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_air_hi_loop", .am = "special_air_hi_loop", .flags = TF_TAKEOFF | TF_NOGRAV, .speed = 3.5F, .dx = 0.0F, .dy = 1.0F, .vframes = 18 },
                                        [STEP_END] = { .m = "special_air_hi_end", .am = "special_air_hi_end" } }, .landing = 25, NOSHOT } } },
    { "rosetta", { [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi", .am = "special_hi", .kind = TS_FRAMES, .frames = 30, .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 2.6F, .dx = 0.0F, .dy = 1.0F },
                                         [STEP_END] = { .m = "special_hi_end", .am = "special_hi_end" } }, .landing = 30, NOSHOT },
                   // Luma Shot: her charge and throw (Luma's flight: ult_tico.c)
                   [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_charge_start", .am = "special_air_n_charge_start" },
                                        [STEP_HOLD] = { .m = "special_n_charge", .am = "special_air_n_charge", .kind = TS_HOLD, .frames = 60 },
                                        [STEP_MAIN] = { .m = "special_n", .am = "special_air_n" }, [STEP_END] = { .m = "-", .am = "-" } }, NOSHOT },
                   [SLOT_S] = { .flags = TM_OFF, NOSHOT } } },
    { "krool", { [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER } }, NOSHOT },
                 [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s_throw" } }, .flags = TM_NOGRAB, SHOT(STEP_MAIN, 20, 2.2F, 0.3F, 0.03F, 60, 8.0F, 10.0F, 8.0F, 3.0F, 361, 50.0F, 30.0F) },
                 [SLOT_N] = { .st = { [STEP_HOLD] = { .m = "-" }, [STEP_MAIN] = { .m = "special_n_fire" }, [STEP_END] = { .m = "-" } }, .flags = TM_NOGRAB, SHOT(STEP_MAIN, 30, 1.8F, 0.0F, 0.0F, 60, 10.0F, 10.0F, 8.0F, 3.0F, 361, 50.0F, 30.0F) } } },
    { "peach", { [SLOT_N] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER } }, NOSHOT }, [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start", .flags = TF_TAKEOFF }, [STEP_END] = { .m = "special_hi_open", .am = "special_hi_open" } }, .landing = 25, NOSHOT },
                 [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_MAIN] = { .m = "special_s_jump", .am = "special_s_jump", .flags = TF_TAKEOFF | TF_NOGRAV, .speed = 2.6F, .dx = 1.0F, .dy = 0.1F, .vframes = 18 }, [STEP_END] = { .m = "special_s_end", .am = "special_air_s_end" } }, .flags = TM_FACE_STICK, NOSHOT } } },
    { "daisy", { [SLOT_N] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER } }, NOSHOT }, [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start", .flags = TF_TAKEOFF }, [STEP_END] = { .m = "special_hi_open", .am = "special_hi_open" } }, .landing = 25, NOSHOT },
                 [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_MAIN] = { .m = "special_s_jump", .am = "special_s_jump", .flags = TF_TAKEOFF | TF_NOGRAV, .speed = 2.6F, .dx = 1.0F, .dy = 0.1F, .vframes = 18 }, [STEP_END] = { .m = "special_s_end", .am = "special_air_s_end" } }, .flags = TM_FACE_STICK, NOSHOT } } },
    { "purin", { [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n", .flags = TF_NOGRAV, .speed = 2.5F, .dx = 1.0F, .dy = 0.0F, .vframes = 30 } }, .flags = TM_NOHELPLESS, NOSHOT },
                 [SLOT_HI] = { .flags = TM_NOHELPLESS, NOSHOT } } },
    { "gamewatch", { [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s_5" } }, NOSHOT },
                     [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF } }, .flags = TM_NOHELPLESS, NOSHOT },
                     [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start" }, [STEP_HOLD] = { .m = "special_lw", .kind = TS_ONCE }, [STEP_END] = { .m = "special_lw_end" } }, NOSHOT } } },
    { "ryu", { [SLOT_N] = { SHOT(STEP_MAIN, 12, 1.4F, 0.0F, 0.0F, 70, 10.0F, 9.0F, 7.0F, 2.5F, 361, 50.0F, 30.0F) },
               [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_MAIN] = { .m = "special_s", .am = "special_air_s", .kind = TS_FRAMES, .frames = 20, .flags = TF_NOGRAV, .speed = 2.5F, .dx = 1.0F, .dy = 0.0F }, [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK, NOSHOT },
               [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF }, [STEP_END] = { .m = "special_hi_fall", .am = "special_hi_fall" } }, .landing = 25, NOSHOT },
               [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start" }, [STEP_MAIN] = { .m = "special_lw" } }, NOSHOT } } },
    { "ken", { [SLOT_N] = { SHOT(STEP_MAIN, 12, 1.4F, 0.0F, 0.0F, 70, 10.0F, 9.0F, 6.0F, 2.5F, 361, 50.0F, 30.0F) },
               [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_MAIN] = { .m = "special_s", .am = "special_air_s", .kind = TS_FRAMES, .frames = 20, .flags = TF_NOGRAV, .speed = 2.5F, .dx = 1.0F, .dy = 0.0F }, [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK, NOSHOT },
               [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF }, [STEP_END] = { .m = "special_hi_fall", .am = "special_hi_fall" } }, .landing = 25, NOSHOT },
               [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start" }, [STEP_MAIN] = { .m = "special_lw" } }, NOSHOT } } },
    { "dolly", { [SLOT_S] = { .st = { [STEP_START] = { .m = "special_f_start", .am = "special_air_f_start" }, [STEP_MAIN] = { .m = "special_f_attack", .am = "special_f_attack" }, [STEP_END] = { .m = "special_f_end", .am = "special_air_f_end" } }, .flags = TM_FACE_STICK, NOSHOT },
                 [SLOT_N] = { SHOT(STEP_MAIN, 14, 1.5F, 0.0F, 0.0F, 50, 8.0F, 5.0F, 7.0F, 2.5F, 361, 50.0F, 30.0F) },
                 [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF }, [STEP_END] = { .m = "special_hi_fall", .am = "special_hi_fall" } }, .landing = 25, NOSHOT },
                 [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start" }, [STEP_MAIN] = { .m = "special_lw_attack", .am = "special_lw" } }, NOSHOT } } },
    { "simon", { [SLOT_N] = { SHOT(STEP_MAIN, 20, 1.5F, 2.2F, 0.12F, 80, 6.0F, 12.0F, 11.0F, 3.0F, 361, 60.0F, 40.0F) }, [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1" } }, SHOT(STEP_MAIN, 16, 2.2F, 0.0F, 0.0F, 60, 8.0F, 8.0F, 8.0F, 3.0F, 361, 40.0F, 30.0F) },
                 [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF } }, .landing = 30, NOSHOT } } },
    { "richter", { [SLOT_N] = { SHOT(STEP_MAIN, 20, 1.5F, 2.2F, 0.12F, 80, 6.0F, 12.0F, 11.0F, 3.0F, 361, 60.0F, 40.0F) }, [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s1" } }, SHOT(STEP_MAIN, 16, 2.2F, 0.0F, 0.0F, 60, 8.0F, 8.0F, 8.0F, 3.0F, 361, 40.0F, 30.0F) },
                   [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF } }, .landing = 30, NOSHOT } } },
    { "bayonetta", { [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start_h" }, [STEP_HOLD] = { .m = "special_n_charge_h", .kind = TS_HOLD, .frames = 30 }, [STEP_MAIN] = { .m = "special_n_fire_h" }, [STEP_END] = { .m = "special_n_end_h" } },
                                 SHOT(STEP_MAIN, 2, 4.0F, 0.0F, 0.0F, 30, 10.0F, 10.0F, 1.5F, 1.5F, 361, 10.0F, 0.0F) },
                     [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s", .am = "special_air_s_u" } }, NOSHOT },
                     [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF | TF_NOGRAV, .speed = 3.2F, .dx = 0.0F, .dy = 1.0F, .vframes = 20 } }, .landing = 25, NOSHOT } } },
    { "brave", { [SLOT_LW] = { .flags = TM_OFF, NOSHOT }, [SLOT_N] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n1" } }, SHOT(STEP_MAIN, 14, 2.0F, 0.0F, 0.0F, 45, 10.0F, 8.0F, 6.0F, 2.5F, 361, 40.0F, 30.0F) },
                 [SLOT_S] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 30 }, [STEP_MAIN] = { .m = "special_s1" } }, NOSHOT },
                 [SLOT_HI] = { .st = { [STEP_HOLD] = { .kind = TS_HOLD, .frames = 30 }, [STEP_MAIN] = { .m = "special_hi1", .flags = TF_TAKEOFF, .speed = 3.4F, .dx = 0.0F, .dy = 1.0F, .vframes = 18 } }, .landing = 30, NOSHOT } } },
    { "master", { [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start", .kind = TS_HOLD, .frames = 60 } }, SHOT(STEP_MAIN, 3, 4.0F, 0.0F, 0.0F, 45, 10.0F, 9.0F, 9.0F, 2.0F, 361, 50.0F, 30.0F) },
                  [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s_front" } }, .flags = TM_FACE_STICK, NOSHOT },
                  [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.2F, .dx = 0.7F, .dy = 0.7F, .vframes = 25 } }, .landing = 30, NOSHOT },
                  [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw", .kind = TS_FRAMES, .frames = 50 }, [STEP_HIT] = { .m = "-" } }, NOSHOT } } },
    { "buddy", { [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.4F, .dx = 0.0F, .dy = 1.0F, .vframes = 24 } }, .landing = 30, NOSHOT },
                 [SLOT_N] = { .flags = TM_OFF, NOSHOT }, [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s" }, [STEP_MAIN] = { .m = "special_s_dash", .am = "special_air_s_dash" }, [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK | TM_HELPLESS, NOSHOT } } },
    { "demon", { [SLOT_N] = { .flags = TM_OFF, NOSHOT }, [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi", .am = "special_hi", .flags = TF_TAKEOFF } }, .landing = 30, NOSHOT },
                 [SLOT_S] = { .st = { [STEP_MAIN] = { .m = "special_s" }, [STEP_HIT] = { .m = "-" }, [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK, NOSHOT },
                 [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw" } }, .flags = TM_NOHELPLESS, NOSHOT } } },
    { "edge", { [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n_start", .kind = TS_HOLD, .frames = 60 }, [STEP_MAIN] = { .m = "special_n1" } }, SHOT(STEP_MAIN, 8, 2.6F, 0.0F, 0.0F, 40, 10.0F, 8.0F, 5.0F, 3.0F, 361, 40.0F, 20.0F) },
                [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi1", .am = "special_hi1", .kind = TS_FRAMES, .frames = 15, .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 4.5F, .dx = 0.0F, .dy = 1.0F },
                                      [STEP_END] = { .m = "special_hi1_end", .am = "special_air_hi1_end" } }, .landing = 30, NOSHOT },
                [SLOT_LW] = { .st = { [STEP_MAIN] = { .flags = TF_COUNTER } }, NOSHOT } } },
    { "trail", { [SLOT_N] = { .st = { [STEP_START] = { .m = "special_n1_start" }, [STEP_MAIN] = { .m = "special_n1" }, [STEP_END] = { .m = "special_n1_end" } }, SHOT(STEP_MAIN, 3, 2.2F, 0.0F, 0.0F, 45, 10.0F, 8.0F, 4.0F, 2.5F, 361, 30.0F, 10.0F) },
                 [SLOT_S] = { .st = { [STEP_START] = { .m = "special_s_start" }, [STEP_MAIN] = { .m = "special_s_1", .flags = TF_NOGRAV, .speed = 3.0F, .dx = 1.0F, .dy = 0.0F }, [STEP_END] = { .m = "special_s_end" } }, .flags = TM_FACE_STICK, NOSHOT },
                 [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .flags = TF_TAKEOFF, .speed = 2.4F, .dx = 0.0F, .dy = 1.0F, .vframes = 30 } }, .landing = 30, NOSHOT },
                 [SLOT_LW] = { .st = { [STEP_START] = { .m = "special_lw_start" }, [STEP_MAIN] = { .m = "special_lw_attack" } }, NOSHOT } } },
    { "packun", { [SLOT_HI] = { .st = { [STEP_MAIN] = { .m = "special_hi", .kind = TS_FRAMES, .frames = 60, .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 1.8F, .dx = 0.0F, .dy = 1.0F, .vframes = 50 } }, .landing = 30, NOSHOT },
                  [SLOT_N] = { .flags = TM_OFF, NOSHOT } } },
    { "ridley", { [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw_stab" } }, NOSHOT },
                  [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_air_hi_charge_hi", .am = "special_air_hi_charge_hi", .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 4.0F, .dx = 0.0F, .dy = 1.0F, .vframes = 20 },
                                        [STEP_END] = { .m = "special_air_hi_charge_end_hi", .am = "special_air_hi_charge_end_hi" } }, .landing = 30, NOSHOT } } },
    // skipped: companions, stances, items, transformations (divergences.toml ult.specials.approx)
    // Steve: his neutral special is ult_ft_pickel.c's (mining, Create Block); side (Minecart), up (Elytra) and down (TNT)
    // need their articles and items (research/crossgame.md §15.5)
    { "pickel", { [SLOT_N] = { .flags = TM_OFF, NOSHOT }, [SLOT_S] = { .flags = TM_OFF, NOSHOT }, [SLOT_HI] = { .flags = TM_OFF, NOSHOT }, [SLOT_LW] = { .flags = TM_OFF, NOSHOT } } },
    { "pikmin", { [SLOT_N] = { .flags = TM_OFF, NOSHOT }, [SLOT_S] = { .flags = TM_OFF, NOSHOT }, [SLOT_HI] = { .flags = TM_OFF, NOSHOT }, [SLOT_LW] = { .flags = TM_OFF, NOSHOT } } },
    // the form swaps (ult_players.c): the first motion, then the next form's special_lw_out
    { "eflame", { [SLOT_LW] = { SWAP_STEPS, .flags = TM_SWAP, NOSHOT } } },
    { "elight", { [SLOT_LW] = { SWAP_STEPS, .flags = TM_SWAP, NOSHOT } } },
    { "pzenigame", { [SLOT_LW] = { SWAP_STEPS, .flags = TM_SWAP, NOSHOT } } },
    { "pfushigisou", { [SLOT_LW] = { SWAP_STEPS, .flags = TM_SWAP, NOSHOT } } },
    { "plizardon", { [SLOT_LW] = { SWAP_STEPS, .flags = TM_SWAP, NOSHOT } } },
    // the Ice Climbers: each climber plays the move from its own input (Nana's is Popo's, delayed: ult_players.c);
    // Ice Shot a sliding block, Squall Hammer a drifting spin, Belay a rise, Blizzard in place
    { "popo", { IC_ROWS } },
    { "nana", { IC_ROWS } },
    { "dedede", { [SLOT_N] = { .flags = TM_OFF, NOSHOT },
                  [SLOT_HI] = { .st = { [STEP_HOLD] = { .m = "-" }, [STEP_MAIN] = { .m = "special_hi_jump", .am = "special_hi_jump", .kind = TS_FRAMES, .frames = 40, .flags = TF_STICK | TF_TAKEOFF | TF_NOGRAV, .speed = 3.0F, .dx = 0.0F, .dy = 1.0F, .vframes = 30 },
                                        [STEP_END] = { .m = "special_hi_hit", .am = "special_hi_hit" } }, .landing = 30, NOSHOT } } },
    { "wario", { [SLOT_N] = { .flags = TM_OFF, NOSHOT }, [SLOT_S] = { .flags = TM_OFF, NOSHOT }, [SLOT_LW] = { .st = { [STEP_MAIN] = { .m = "special_lw_sr" } }, NOSHOT },
                 [SLOT_HI] = { .st = { [STEP_START] = { .m = "special_hi_start" }, [STEP_MAIN] = { .m = "special_hi_jump", .am = "special_hi_jump", .flags = TF_TAKEOFF } }, .landing = 30, NOSHOT } } },
    { "murabito", { [SLOT_N] = { .flags = TM_OFF, NOSHOT }, [SLOT_S] = { .flags = TM_OFF, NOSHOT }, [SLOT_HI] = { .flags = TM_OFF, NOSHOT }, [SLOT_LW] = { .flags = TM_OFF, NOSHOT } } },
    { "shizue", { [SLOT_N] = { .flags = TM_OFF, NOSHOT }, [SLOT_S] = { .flags = TM_OFF, NOSHOT }, [SLOT_HI] = { .flags = TM_OFF, NOSHOT }, [SLOT_LW] = { .flags = TM_OFF, NOSHOT } } },
    { "tantan", { [SLOT_N] = { .flags = TM_OFF, NOSHOT }, [SLOT_S] = { .flags = TM_OFF, NOSHOT }, [SLOT_HI] = { .flags = TM_OFF, NOSHOT }, [SLOT_LW] = { .flags = TM_OFF, NOSHOT } } },
    { "koopag", { [SLOT_N] = { .flags = TM_OFF, NOSHOT }, [SLOT_S] = { .flags = TM_OFF, NOSHOT }, [SLOT_HI] = { .flags = TM_OFF, NOSHOT }, [SLOT_LW] = { .flags = TM_OFF, NOSHOT } } },
};

static const TMove kNone = { .shot = { -1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };

static const TFighter *fighter_row(const char *name)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMoves); i++)
        if (!strcmp(kMoves[i].name, name)) return &kMoves[i];
    return NULL;
}

static const TMove *move_of(World *w, const Entity *e, s32 slot)
{
    const TFighter *f = fighter_row(ult_char(w, e)->base.name);
    return f ? &f->m[slot] : &kNone;
}

// --- motion names ------------------------------------------------------------------------------------------

static s32 motion_idx1(const UltChar *c, const char *name)
{
    s32 i = ult_motion_index(c, H(name));
    return i >= 0 && c->motions[i].clip ? i : -1;
}

// A motion by name, or its facing's form ("<name>_r" / "_l": Jigglypuff's sing and rest, Inkling's
// super jump) when the plain one isn't there.
static s32 motion_idx(World *w, const Entity *e, const char *name)
{
    if (!name || !name[0] || !strcmp(name, "-")) return -1;
    const UltChar *c = ult_char(w, e);
    s32 i = motion_idx1(c, name);
    if (i >= 0) return i;
    char b[72];
    snprintf(b, sizeof b, "%s%s", name, e->posture.facing < 0 ? "_l" : "_r");
    if ((i = motion_idx1(c, b)) >= 0) return i;
    snprintf(b, sizeof b, "%s%s", name, e->posture.facing < 0 ? "_r" : "_l");
    return motion_idx1(c, b);
}

static const char *const kSlotName[NSLOT] = { "n", "s", "hi", "lw" };
// the step defaults' suffixes, tried in order
static const char *const kSfx[NSTEP][7] = {
    [STEP_START] = { "_start", NULL },
    [STEP_HOLD] = { "_hold", "_loop", "_charge", NULL },
    [STEP_MAIN] = { "", "1", "_1", "_attack", "_fire", "_shoot", NULL },
    [STEP_HIT] = { "_hit", NULL },
    [STEP_END] = { "_end", NULL },
};

// "special_X<sfx>" -> "special_air_X<sfx>", or "special_X<sfx>_air"
static s32 air_of(World *w, const Entity *e, const char *ground)
{
    char b[64];
    if (!strncmp(ground, "special_", 8)) {
        snprintf(b, sizeof b, "special_air_%s", ground + 8);
        s32 i = motion_idx(w, e, b);
        if (i >= 0) return i;
    }
    snprintf(b, sizeof b, "%s_air", ground);
    return motion_idx(w, e, b);
}

// A step's ground and air motions (-1: none); both -1 when the step isn't played.
static void step_motions(World *w, const Entity *e, s32 slot, s32 step, const TStep *ts, s32 *g, s32 *a)
{
    *g = *a = -1;
    if (ts->m) {
        *g = motion_idx(w, e, ts->m);
        *a = ts->am ? motion_idx(w, e, ts->am) : !strcmp(ts->m, "-") ? -1 : air_of(w, e, ts->m);
    } else if (!ts->am) {
        for (int k = 0; kSfx[step][k] && *g < 0 && *a < 0; k++) {
            char b[64], ba[64];
            snprintf(b, sizeof b, "special_%s%s", kSlotName[slot], kSfx[step][k]);
            snprintf(ba, sizeof ba, "special_air_%s%s", kSlotName[slot], kSfx[step][k]);
            *g = motion_idx(w, e, b);
            *a = motion_idx(w, e, ba);
            if (*a < 0 && *g >= 0) *a = air_of(w, e, b);
        }
    } else {
        *a = motion_idx(w, e, ts->am);
    }
    // one situation's motion stands in for the other's
    if (*g < 0 && *a >= 0 && !(ts->m && !strcmp(ts->m, "-"))) *g = *a;
    if (*a < 0 && *g >= 0 && !(ts->am && !strcmp(ts->am, "-"))) *a = *g;
}

// The step as played: the row's, else the defaults for the slot.
static TStep step_def(const TMove *mv, s32 slot, s32 step)
{
    TStep s = mv->st[step];
    if (!s.kind) {
        // a hit step follows a counter only (a move without one plays it through: Kirby's up special)
        bool counter = false;
        for (int i = 0; i < NSTEP; i++) counter |= (mv->st[i].flags & (TF_COUNTER | TF_REFLECT)) != 0;
        s.kind = step == STEP_HOLD ? TS_HOLD : step == STEP_HIT && counter ? TS_IFHIT : TS_ONCE;
        if (step == STEP_HOLD && !s.frames) s.frames = 60;
    }
    // an up special's start and charge hold the fighter in the air
    if (slot == SLOT_HI && step < STEP_MAIN) s.flags |= TF_NOGRAV;
    return s;
}

// The default recovery for an up special without root motion or a row: rise along the stick.
static bool default_rise(World *w, const Entity *e, s32 g, s32 a)
{
    const UltChar *c = ult_char(w, e);
    s32 i = a >= 0 ? a : g;
    return i >= 0 && !(c->motions[i].flags & 0x4);
}

// --- the status work ---------------------------------------------------------------------------------------
// si[0] step, si[1] frames in the step, si[2] frames held, si[3] slot, si[4] flags (TW_*),
// si[8 + step] the step's motions (air << 16 | ground, 0xFFFF none), si[15] the landing lag (kept into
// FALL_SPECIAL and LANDING_FALL_SPECIAL); sf[0..1] the step's speed, sf[2] the charge (0..1).
enum { SI_STEP = 0, SI_FR = 1, SI_HELD = 2, SI_SLOT = 3, SI_FLAGS = 4, SI_MOT = 8, SI_LANDING = 15 };
enum { TW_HIT = 1, TW_SHOT = 2, TW_RISE = 4, TW_IN = 8 };

static bool tmpl_status(s32 s) { return s >= UST_SPECIAL_N && s <= UST_SPECIAL_LW; }
static s32 slot_of(s32 s) { return s - UST_SPECIAL_N; }

static s32 packed(s32 g, s32 a) { return (s32)(((u32)(a < 0 ? 0xFFFF : a) << 16) | (u32)(g < 0 ? 0xFFFF : g)); }
static s32 unpack(s32 p, bool air)
{
    u32 v = air ? ((u32)p >> 16) : ((u32)p & 0xFFFF);
    return v == 0xFFFF ? -1 : (s32)v;
}

static bool is_fox_ns(World *w, const Entity *e, s32 slot)
{
    return !strcmp(ult_char(w, e)->base.name, "fox") && (slot == SLOT_N || slot == SLOT_LW);
}

bool ult_tmpl_has(World *w, Entity *e, s32 status)
{
    if (!tmpl_status(status)) return false;
    s32 slot = slot_of(status);
    if (is_fox_ns(w, e, slot)) return false;
    const TMove *mv = move_of(w, e, slot);
    if (mv->flags & TM_OFF) return false;
    for (s32 s = 0; s < NSTEP; s++) {
        if (s == STEP_HIT) continue;
        s32 g, a;
        TStep ts = step_def(mv, slot, s);
        step_motions(w, e, slot, s, &ts, &g, &a);
        if (g >= 0 || a >= 0) return true;
    }
    return false;
}

static void set_kinetics(World *w, Entity *e, const TStep *ts, s32 motion)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, motion);
    bool moves = m && (m->flags & 0x4);
    bool vel = ts->speed > 0.0F && (ts->vframes <= 0 || x->si[SI_FR] < ts->vframes);
    if (e->situation == SM_GROUND) {
        if (vel) {
            ult_change_kinetic(w, e, 6);   // GROUND_STOP, its speed held (exec)
        } else {
            ult_change_kinetic(w, e, 16);  // MOTION: the root motion along the floor
        }
        return;
    }
    if (vel || moves || (ts->flags & TF_NOGRAV)) {
        ult_change_kinetic(w, e, 20);   // MOTION_FALL, less the fall: the root motion and some drift ...
        ult_energy_enable(e, ULT_KE_GRAVITY, false);
        x->en[ULT_KE_GRAVITY].speed[0] = x->en[ULT_KE_GRAVITY].speed[1] = 0.0F;
        x->en[ULT_KE_CONTROL].speed[0] = x->en[ULT_KE_CONTROL].speed[1] = 0.0F;
        x->en[ULT_KE_CONTROL].stable[0] *= 0.5F;
        if (vel) {   // ... or the step's speed on the stop energy (not both)
            ult_energy_enable(e, ULT_KE_MOTION, false);
            x->en[ULT_KE_MOTION].speed[0] = x->en[ULT_KE_MOTION].speed[1] = 0.0F;
            ult_stop_reset(w, e, 7, 0.0F);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        return;
    }
    ult_change_kinetic(w, e, 0);   // FALL: gravity and air control from the carried speed
}

static void reflector(World *w, Entity *e, bool on)
{
    Reflector *r = &e->hit.reflect;
    if (!on) { r->mode = 0; return; }
    f32 sc = ult_fp(w, e, "scale");
    f32 size = ult_vl(w, e, "param_reflector", "size");
    r->mode = SM_RFL_REFLECT;
    r->keep_owner = 0;
    r->bone = ULT_BONE_TOP;
    r->offset = v3(0.0F, 6.5F, 0.0F);
    r->radius = (size > 0.0F ? size : 8.5F) * sc;
    f32 am = ult_vl(w, e, "param_reflector", "attack_mul"), sm = ult_vl(w, e, "param_reflector", "speed_mul");
    r->dmg_mul = am > 0.0F ? am : 1.4F;
    r->speed_mul = sm > 0.0F ? sm : 1.4F;
    f32 lim = ult_vl(w, e, "param_reflector", "limit");
    r->max_damage = lim > 0.0F ? (s32)lim : 50;
    r->pos = v3(e->posture.pos.x, e->posture.pos.y + 6.5F * sc, 0.0F);
}

static bool step_begin(World *w, Entity *e, s32 step);

// Out of a step with a speed: most of it goes (a dash doesn't slide on, a teleport doesn't fly on).
static void damp(Entity *e, const TMove *mv, s32 slot, s32 step)
{
    UltExt *x = ult_ext(e);
    TStep pv = step_def(mv, slot, step);
    if (pv.speed <= 0.0F && !((x->si[SI_FLAGS] & TW_RISE) && step == STEP_MAIN)) return;
    for (int k = 0; k < ULT_KE_COUNT; k++)
        if (k != ULT_KE_DAMAGE && k != ULT_KE_DAMAGE_NO_STOP) x->en[k].speed[0] *= 0.25F, x->en[k].speed[1] *= 0.25F;
}

static void finish(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 slot = x->si[SI_SLOT];
    const TMove *mv = move_of(w, e, slot);
    // a form swap's first motion over: the next form takes the player (and plays its special_lw_out)
    if ((mv->flags & TM_SWAP) && !(x->si[SI_FLAGS] & TW_IN) && ult_form_swap(w, e)) return;
    if (x->status_frame > 0) damp(e, mv, slot, x->si[SI_STEP]);
    if (e->situation == SM_GROUND) { ult_request_status(e, UST_WAIT); return; }
    bool helpless = !(mv->flags & TM_NOHELPLESS) && (slot == SLOT_HI || (mv->flags & TM_HELPLESS));
    if (helpless) {
        x->si[SI_LANDING] = mv->landing > 0 ? mv->landing : 30;
        ult_request_status(e, UST_FALL_SPECIAL);
    } else {
        ult_request_status(e, UST_FALL);
    }
}

// Play step `step` (or the next one there is); false when the move is over.
static bool step_begin(World *w, Entity *e, s32 step)
{
    UltExt *x = ult_ext(e);
    s32 slot = x->si[SI_SLOT];
    const TMove *mv = move_of(w, e, slot);
    s32 prev = x->si[SI_STEP];
    for (; step < NSTEP; step++) {
        TStep ts = step_def(mv, slot, step);
        s32 g = unpack(x->si[SI_MOT + step], false), a = unpack(x->si[SI_MOT + step], true);
        if (g < 0 && a < 0) continue;
        if (ts.kind == TS_IFHIT && !(x->si[SI_FLAGS] & TW_HIT)) continue;
        if (ts.kind == TS_HOLD && !(x->pad.button & 0x2) && step != STEP_START) continue;
        x->si[SI_STEP] = step;
        x->si[SI_FR] = 0;
        if (e->situation == SM_GROUND) {
            // a step whose speed rises leaves the ground (one whose root motion does: tmpl_main)
            bool up = (ts.flags & TF_TAKEOFF) && ts.speed > 0.0F && (ts.dy > 0.0F || (ts.flags & TF_STICK));
            if (up) ult_set_situation(w, e, SM_AIR);
        }
        s32 mi = e->situation == SM_GROUND ? (g >= 0 ? g : a) : (a >= 0 ? a : g);
        // the speed and its direction (the stick's, for TF_STICK)
        f32 dx = ts.dx, dy = ts.dy;
        if (ts.flags & TF_STICK) {
            f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
            if (sx * sx + sy * sy > 0.09F) {
                dx = sx * (f32)e->posture.facing;
                dy = sy;
                if (slot == SLOT_HI && dy < 0.0F && e->situation == SM_GROUND) dy = 0.0F;
            }
            if (dx < 0.0F) { e->posture.facing = -e->posture.facing; dx = -dx; }
        }
        f32 len = sm_sqrtf(dx * dx + dy * dy);
        if (len > 0.0F) dx /= len, dy /= len;
        x->sf[0] = ts.speed * dx;
        x->sf[1] = ts.speed * dy;
        if (x->status_frame > 0 && step > 0) damp(e, mv, slot, prev);
        x->attack_instance++;
        x->inflicted = 0;
        ult_change_motion(w, e, ult_char(w, e)->motions[mi].kind, 0.0F, 1.0F);
        set_kinetics(w, e, &ts, mi);
        reflector(w, e, (ts.flags & TF_REFLECT) != 0);
        if (ts.flags & TF_COUNTER) e->hit.body.state = SM_HURT_NORMAL;
        return true;
    }
    return false;
}

static bool tmpl_enter(World *w, Entity *e, s32 status)
{
    UltExt *x = ult_ext(e);
    s32 slot = slot_of(status);
    const TMove *mv = move_of(w, e, slot);
    x->si[SI_SLOT] = slot;
    for (s32 s = 0; s < NSTEP; s++) {
        TStep ts = step_def(mv, slot, s);
        s32 g, a;
        step_motions(w, e, slot, s, &ts, &g, &a);
        x->si[SI_MOT + s] = packed(g, a);
    }
    // a counter without a row's hit step plays the fighter's "_hit" motion (defaults found it); an up
    // special without root motion or a row's speed rises along the stick
    if (slot == SLOT_HI && mv->st[STEP_MAIN].speed <= 0.0F && !mv->st[STEP_MAIN].m && !(mv->flags & TM_NOHELPLESS)) {
        s32 g = unpack(x->si[SI_MOT + STEP_MAIN], false), a = unpack(x->si[SI_MOT + STEP_MAIN], true);
        if ((g >= 0 || a >= 0) && default_rise(w, e, g, a)) x->si[SI_FLAGS] |= TW_RISE;
    }
    if ((mv->flags & TM_FACE_STICK) && sm_absf(x->pad.stick[0]) > 0.3F) e->posture.facing = x->pad.stick[0] > 0.0F ? 1 : -1;
    if (!step_begin(w, e, STEP_START)) finish(w, e);
    return true;
}

// The step's speed on the stop energy (and a counter's window, a reflector's place)
static void tmpl_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 slot = x->si[SI_SLOT], step = x->si[SI_STEP];
    const TMove *mv = move_of(w, e, slot);
    TStep ts = step_def(mv, slot, step);
    // a move's grab boxes make the common grab, on the ground only (no grab statuses in the air)
    if ((mv->flags & TM_NOGRAB) || e->situation != SM_GROUND) ult_hit_clear_grabs(e);
    if ((x->si[SI_FLAGS] & TW_RISE) && step == STEP_MAIN) {
        ts.speed = 2.6F, ts.dx = 0.0F, ts.dy = 1.0F, ts.vframes = 25, ts.flags |= TF_STICK;
        if (x->si[SI_FR] == 0 && x->sf[0] == 0.0F && x->sf[1] == 0.0F) {
            f32 sx = x->pad.stick[0] * (f32)e->posture.facing, sy = x->pad.stick[1];
            f32 l = sx * sx + sy * sy > 0.09F ? sm_sqrtf(sx * sx + sy * sy) : 0.0F;
            x->sf[0] = l > 0.0F ? 2.6F * sx / l : 0.0F;
            x->sf[1] = l > 0.0F ? 2.6F * sy / l : 2.6F;
            if (x->sf[1] < 0.8F) x->sf[1] = 0.8F;
            if (e->situation == SM_GROUND) ult_set_situation(w, e, SM_AIR);
            set_kinetics(w, e, &ts, x->motion);
        }
    }
    if (ts.speed > 0.0F && (ts.vframes <= 0 || x->si[SI_FR] < ts.vframes)) {
        UltEnergy *s = &x->en[ULT_KE_STOP];
        ult_energy_enable(e, ULT_KE_STOP, true);
        s->brake[0] = s->brake[1] = 0.0F;
        s->limit[0] = s->limit[1] = -1.0F;
        s->speed[0] = x->sf[0] * (f32)e->posture.facing;
        s->speed[1] = e->situation == SM_GROUND ? 0.0F : x->sf[1];
    } else if (ts.speed > 0.0F && ts.vframes > 0 && x->si[SI_FR] == ts.vframes) {
        // the speed's frames are over: it falls from here, the speed braking away
        f32 vx = x->sf[0] * (f32)e->posture.facing * 0.5F, vy = x->sf[1] * 0.3F;
        if (e->situation == SM_GROUND) {
            ult_change_kinetic(w, e, 6);
        } else {
            ult_change_kinetic(w, e, 0);
            x->en[ULT_KE_GRAVITY].speed[1] = vy;
            x->en[ULT_KE_CONTROL].speed[0] = vx;
        }
    }
    // a counter's window: another's hitbox reaching the body takes the counter-hit step
    if ((ts.flags & TF_COUNTER) && !(x->si[SI_FLAGS] & TW_HIT)) {
        s32 f = x->si[SI_FR];
        bool window = f >= 3 && f < 28;
        e->hit.body.state = window ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
        if (window) {
            f32 sc = ult_fp(w, e, "scale");
            Vec3 c = v3(e->posture.pos.x, e->posture.pos.y + 8.0F * sc, 0.0F);
            s8 me = (s8)entity_index(w, e);
            for (s32 i = 0; i < w->nentities && !(x->si[SI_FLAGS] & TW_HIT); i++) {
                Entity *o = &w->entities[i];
                if (i == me || (o->kind != SM_KIND_FIGHTER && o->kind != SM_KIND_ARTICLE)) continue;
                if (o->kind == SM_KIND_ARTICLE && article_credit(w, i) == me) continue;
                if (o->kind == SM_KIND_FIGHTER && o->fighter.port == e->fighter.port) continue;
                // (another game's hitbox in our units: sm_xhit.h; SSB64's are 30 times ours)
                f32 u = o->game == e->game ? 1.0F : xg_unit_ratio(w, o, e);
                for (u32 k = 0; k < SM_HITBOXES; k++) {
                    const Hitbox *hb = &o->hit.hb[k];
                    if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW) continue;
                    Vec3 p0 = v3(hb->pos_prev.x * u, hb->pos_prev.y * u, hb->pos_prev.z * u), p1 = v3(hb->pos.x * u, hb->pos.y * u, hb->pos.z * u);
                    if (!hit_test_capsules(p0, p1, hb->radius * u, c, c, 8.0F * sc)) continue;
                    // (a counter without an attack of its own stays intangible through its window)
                    if (x->si[SI_MOT + STEP_HIT] == packed(-1, -1)) break;
                    x->si[SI_FLAGS] |= TW_HIT;
                    break;
                }
            }
        }
    }
    // the counter's attack starts intangible (the countered hitbox is still out)
    if (step == STEP_HIT && (x->si[SI_FLAGS] & TW_HIT)) e->hit.body.state = x->si[SI_FR] < 12 ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
    if (e->hit.reflect.mode & SM_RFL_REFLECT) {
        f32 sc = ult_fp(w, e, "scale");
        e->hit.reflect.pos = v3(e->posture.pos.x, e->posture.pos.y + 6.5F * sc, 0.0F);
    }
}

// The motion list's intangible frames (xlu_start..xlu_end, 1-based)
static void motion_xlu(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    if (!m || !m->xlu_start) return;
    f32 f = x->frame + 1.0F;
    e->hit.body.state = f >= (f32)m->xlu_start && f <= (f32)m->xlu_end ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
}

static void shoot(World *w, Entity *e, const TShot *s)
{
    UltExt *x = ult_ext(e);
    f32 k = 1.0F + x->sf[2];
    UltShot d = { s->vx, s->vy, s->grav, s->life, s->ox, s->oy, s->dmg * k, s->size, s->angle, s->kbg, s->bkb, s->pierce };
    ult_article_shot(w, e, &d);
}

static void tmpl_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 slot = x->si[SI_SLOT], step = x->si[SI_STEP];
    const TMove *mv = move_of(w, e, slot);
    TStep ts = step_def(mv, slot, step);
    bool air = e->situation != SM_GROUND;
    bool helpless = !(mv->flags & TM_NOHELPLESS) && (slot == SLOT_HI || (mv->flags & TM_HELPLESS));
    if (x->status_frame > 0) x->si[SI_FR]++;
    if ((mv->flags & TM_NOGRAB) || air) ult_hit_clear_grabs(e);   // (the script's this frame: see tmpl_exec)
    if (!(ts.flags & TF_COUNTER)) motion_xlu(w, e);
    // the situation changed: a landing ends the move; leaving the ground goes on in the air
    if (x->status_frame > 0 && x->prev_sit != (u8)e->situation) {
        if (!air) {
            x->si[SI_LANDING] = mv->landing > 0 ? mv->landing : 30;
            ult_request_status(e, helpless && x->si[SI_STEP] >= STEP_MAIN ? UST_LANDING_FALL_SPECIAL : UST_LANDING);
            return;
        }
        s32 a = unpack(x->si[SI_MOT + step], true);
        if (a >= 0 && a != x->motion) {
            f32 fr = x->frame;
            ult_change_motion(w, e, ult_char(w, e)->motions[a].kind, fr, 1.0F);
        }
        set_kinetics(w, e, &ts, x->motion);
    }
    // on the ground, a motion whose root motion rises this frame takes the fighter up
    if (!air) {
        const UltMotionDef *m = ult_motion_def(w, e, x->motion);
        if (m && (m->flags & 0x4) && x->trans_delta.y > 0.05F) {
            ult_set_situation(w, e, SM_AIR);
            air = true;
            s32 a = unpack(x->si[SI_MOT + step], true);
            if (a >= 0 && a != x->motion) ult_change_motion(w, e, ult_char(w, e)->motions[a].kind, x->frame, 1.0F);
            set_kinetics(w, e, &ts, x->motion);
            x->en[ULT_KE_MOTION].speed[1] = x->trans_delta.y * ult_fp(w, e, "scale");
        }
    }
    // a charge counts up while held
    if (ts.kind == TS_HOLD) {
        x->si[SI_HELD]++;
        x->sf[2] = (f32)x->si[SI_HELD] / (f32)(ts.frames > 0 ? ts.frames : 60);
        if (x->sf[2] > 1.0F) x->sf[2] = 1.0F;
    }
    // the shot
    if (mv->shot.step == step && !(x->si[SI_FLAGS] & TW_SHOT) && x->si[SI_FR] >= mv->shot.frame) {
        x->si[SI_FLAGS] |= TW_SHOT;
        shoot(w, e, &mv->shot);
    }
    // a ledge, falling out of a recovery
    if (air && helpless && x->si[SI_FR] > 6 && x->status_frame > 12 && ult_cliff_check(w, e)) return;
    // the motion list's cancel frame
    if (ult_cancel_enabled(w, e) && step >= STEP_MAIN) {
        if (!air && ult_ground_checks(w, e)) return;
        if (air && !helpless) { ult_request_status(e, UST_FALL); return; }
    }
    bool done;
    switch (ts.kind) {
    case TS_HOLD:
        done = x->si[SI_FR] >= ts.frames || (!(x->pad.button & 0x2) && x->si[SI_FR] >= 1);
        break;
    case TS_FRAMES:
        done = x->si[SI_FR] >= ts.frames;
        break;
    default:
        done = x->motion_ended || x->motion_looped;   // (a looping motion once through)
        break;
    }
    if (ts.flags & TF_COUNTER && (x->si[SI_FLAGS] & TW_HIT)) {
        if (!step_begin(w, e, STEP_HIT)) finish(w, e);
        return;
    }
    if (done) {
        if (!step_begin(w, e, step + 1)) finish(w, e);
        return;
    }
    // a looping step's motion again
    if (x->motion_ended && (ts.kind == TS_HOLD || ts.kind == TS_FRAMES)) ult_change_motion(w, e, ult_char(w, e)->motions[x->motion].kind, 0.0F, 1.0F);
}

void ult_tmpl_swap_in(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != UST_SPECIAL_LW) return;
    x->si[SI_FLAGS] |= TW_IN;
    for (s32 s = 0; s < NSTEP; s++) x->si[SI_MOT + s] = packed(-1, -1);
    s32 g = motion_idx(w, e, "special_lw_out"), a = motion_idx(w, e, "special_air_lw_out");
    x->si[SI_MOT + STEP_START] = packed(g >= 0 ? g : a, a >= 0 ? a : g);
    x->si[SI_STEP] = STEP_START;
    if (!step_begin(w, e, STEP_START)) finish(w, e);
}

// --- the helpless fall and its landing --------------------------------------------------------------------------

static void fall_special_enter(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // the status starts in the air (init_settings SITUATION_KIND_AIR) even where the fighter stands on the floor: the landing is the next tick's (Shulk's Vault ends the same tick it touches down,
    // sp_shulk_art 823: FALL_SPECIAL in the air for a tick, LANDING_FALL_SPECIAL at 824; claim ult.status.fall-special-air-start)
    if (e->situation == SM_GROUND) ult_set_situation(w, e, SM_AIR);
    ult_change_kinetic(w, e, 20);   // MOTION_FALL (the traces: Mario, Dr. Mario and Wolf's helpless fall run kinetic type 20; claim ult.kinetic.fall-special)
    // FALL_SPECIAL's drift: slower than a fall
    if (x->prev_status == 485 && !strcmp(ult_char(w, e)->base.name, "rosetta")) {
        // Launch Star's end hands the fall its own drift (claim ult.rosetta.launch-fall): the control energy accelerates by the unlabelled param_special_hi 0x18689b3939 (0.051) x the stick plus air_accel_x_add, up to
        // fall_special_limit_speed (1.1) (sp_rosetta_launch_fwd 401 .. 402: -1.05, -1.1; _back: +0.061 a tick)
        x->en[ULT_KE_CONTROL].mul_x = ult_param_hash(w, e, H("param_special_hi"), 0x18689b3939ull);
        x->en[ULT_KE_CONTROL].stable[0] = ult_vl(w, e, "param_special_hi", "fall_special_limit_speed");
    } else
    // (Sephiroth's fall after the Wing keeps the full air_speed_x_stable: the control speed reaches -0.795 and -0.875 at the landing in sp_edge_wing 382 .. 384, claim ult.edge.wing-fall-drift)
    // (Steve's fall after the glide's crash into the floor, DAMAGE_FLY_REFLECT_D -> FALL_SPECIAL, drifts at the full speed too: -0.65 at 461 and -0.86 at 470, sp_pickel_steve_elytra; claim ult.pickel.glide-crash)
    if (e->fighter.role != SM_BODY_PARTNER && !(x->prev_status == 493 && !strcmp(ult_char(w, e)->base.name, "edge")) && x->prev_status != UST_DAMAGE_FLY_REFLECT_D) x->en[ULT_KE_CONTROL].stable[0] *= 0.7F;   // (Nana's helpless fall after the Belay drifts at the full air_speed_x_stable x the stick: sp_popo_art 842, 0.654 = 0.75 x 0.8715; claim ult.nana.far-ai)
    ult_change_motion(w, e, H("fall_special"), 0.0F, 1.0F);
}

static void landing_fall_special_enter(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ult_change_kinetic(w, e, 16);
    s32 mi = motion_idx(w, e, "landing_fall_special");
    f32 lag = (f32)(x->si[SI_LANDING] > 0 ? x->si[SI_LANDING] : 30);
    if (x->land_lag) lag = (f32)x->land_lag, x->land_lag = 0;   // (an interrupt of the landing set it: Bayonetta, ult.bayonetta.landing-lag)
    if (x->landing_frame > 0.0F) lag = x->landing_frame;   // (the interpreted special sets FLOAT_LANDING_FRAME before it falls: Marth / Lucina 24, Roy 30; claim ult.status.landing-fall-special-lag)
    // (the rate reaches the motion list's cancel frame - 1 over the lag: Mario / Dr. Mario 29/30, Wolf 29/36; claim ult.status.landing-fall-special-rate)
    // No lag asked for (no hand-port move, no FLOAT_LANDING_FRAME): the motion plays as it is (Ganondorf's Flame Choke whiff that lands in its own status: rate 1.0, 33 ticks, sp_ganon_air 590; claim ult.ganon.landing-natural)
    if (mi >= 0 && !(x->si[SI_LANDING] > 0) && !(x->landing_frame > 0.0F) && !x->land_lag && (!strcmp(ult_char(w, e)->base.name, "ganon") || !strcmp(ult_char(w, e)->base.name, "wolf") || !strcmp(ult_char(w, e)->base.name, "pickel"))) {   // (Steve: the landing of the fall after the glide's crash plays natural, 20 ticks, sp_pickel_steve_elytra 480 .. 499; claim ult.pickel.glide-crash)

        ult_change_motion(w, e, H("landing_fall_special"), 0.0F, 1.0F);
        return;
    }
    // Diddy's landing out of Monkey Flip's fall (SPECIAL_S_FLIP_FALL 0x1EE, after the kick off) plays landing_heavy over the lag, its end frame / lag (30 / 26 in sp_diddy_s_kick 657;
    // claim ult.diddy.cling-attack)
    const s32 mh = motion_idx(w, e, "landing_heavy");
    if (x->prev_status == 0x1EE && mh >= 0 && !strcmp(ult_char(w, e)->base.name, "diddy")) {
        ult_change_motion(w, e, H("landing_heavy"), 0.0F, ult_char(w, e)->motions[mh].end / lag);
        return;
    }
    if (mi >= 0) ult_change_motion(w, e, H("landing_fall_special"), 0.0F, ult_char(w, e)->motions[mi].cancel_frame > 1 ? ((f32)ult_char(w, e)->motions[mi].cancel_frame - 1.0F) / lag : ult_char(w, e)->motions[mi].end / lag);
    else ult_change_motion(w, e, H("landing_heavy"), 0.0F, 1.0F);
}

// --- dispatch (ult_ft_fox.c's entry points call these for what isn't Fox's) --------------------------------

bool ult_tmpl_enter(World *w, Entity *e, s32 status)
{
    if (status == UST_FALL_SPECIAL) { fall_special_enter(w, e); return true; }
    if (status == UST_LANDING_FALL_SPECIAL) { landing_fall_special_enter(w, e); return true; }
    if (!tmpl_status(status) || is_fox_ns(w, e, slot_of(status))) return false;
    return tmpl_enter(w, e, status);
}

bool ult_tmpl_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == UST_FALL_SPECIAL || x->status == UST_LANDING_FALL_SPECIAL) return true;
    if (!tmpl_status(x->status) || is_fox_ns(w, e, slot_of(x->status))) return false;
    tmpl_exec(w, e);
    return true;
}

bool ult_tmpl_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    bool air = e->situation != SM_GROUND;
    if (x->status == UST_FALL_SPECIAL) {
        if (!air) { ult_request_status(e, UST_LANDING_FALL_SPECIAL); return true; }
        if (ult_cliff_check(w, e)) return true;
        if (x->motion_ended) ult_change_motion(w, e, H("fall_special"), 0.0F, 1.0F);
        return true;
    }
    if (x->status == UST_LANDING_FALL_SPECIAL) {
        if (air) { ult_request_status(e, UST_FALL); return true; }
        // the lag's end (the motion's cancel frame - 1, reached at the landing lag) lets the ground actions out: Nana's far AI walks off it at 30 where the motion goes on to 40
        // (sp_popo_art 888: WALK at 30 ticks; claim ult.nana.far-ai)
        {
            s32 mi = motion_idx(w, e, "landing_fall_special");
            if (mi >= 0 && ult_char(w, e)->motions[mi].cancel_frame > 1 && x->frame >= (f32)ult_char(w, e)->motions[mi].cancel_frame - 1.0F && ult_ground_checks(w, e)) return true;
        }
        // Steve's landing after the glide's crash (the natural motion, rate 1.0) is landing_fall_special (20) frames long: the ground actions open at the status's frame 20 and WAIT follows
        // (sp_pickel_steve_elytra 480 .. 500: JUMP_SQUAT at 500; claim ult.pickel.glide-crash)
        if (!strcmp(ult_char(w, e)->base.name, "pickel") && x->si[SI_LANDING] <= 0 && x->landing_frame <= 0.0F && x->frame >= ult_vl(w, e, "param_special_hi", "landing_fall_special")) {
            if (ult_ground_checks(w, e)) return true;
            ult_request_status(e, UST_WAIT);
            return true;
        }
        if (x->motion_ended) ult_request_status(e, UST_WAIT);
        return true;
    }
    if (!tmpl_status(x->status) || is_fox_ns(w, e, slot_of(x->status))) return false;
    tmpl_main(w, e);
    return true;
}

void ult_tmpl_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)next;
    if (!tmpl_status(status) || is_fox_ns(w, e, slot_of(status))) return;
    reflector(w, e, false);
}

void ult_tmpl_keep(s32 status, u32 *keep_ints)
{
    if (status == UST_FALL_SPECIAL || status == UST_LANDING_FALL_SPECIAL) *keep_ints |= 1u << SI_LANDING;
}
