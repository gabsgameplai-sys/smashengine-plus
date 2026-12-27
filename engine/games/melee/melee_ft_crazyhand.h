// melee_ft_crazyhand.h — Crazy Hand, the second hand of Classic mode's last stage (melee_ft_crazyhand.c; research/melee/boss.md §7).
#pragma once
#include "melee_ft_masterhand.h"

// Crazy Hand's motion states. The decomp's ftCh_Init_MotionStateTable names them with Master Hand's (ftMh_MS_*) and keeps Master Hand's
// numbers: a state is the table's row (the id - 341) and its animation PlCh.dat's action 295 + that row, which are the real states below
// (PlCh.dat's action names in the comments). 341..389, ftCh_MS_Count.
enum {
    CH_WAIT1_0 = 341, CH_WAIT2_0,
    CH_SLAP,          // 343 Hippataku: slaps the stage from the left edge (ftMh_MS_Entry in the table)
    CH_WAITSWEEP,     // 344 Waitharau: the sweep's wind-up
    CH_SWEEPLOOP,     // 345 Harauloop
    CH_SWEEPWAIT,     // 346 Harauwait
    CH_WRITHE,        // 347 Notautsu
    CH_SPIDERSTART,   // 348 Kumostart
    CH_SPIDERLOOP,    // 349 Kumo
    CH_SPIDEREND,     // 350 Kumoend
    CH_ROCKUP,        // 351 Gootsubusuup
    CH_ROCKWAIT,      // 352 Gootsubusuwait
    CH_ROCKDOWN,      // 353 Gootsubusudown
    CH_PAPER,         // 354 Paatsubusu
    CH_POKE1,         // 355 Tsutsuku1
    CH_POKE2,         // 356 Tsutsuku2
    CH_DRILL,         // 357 Drill
    CH_BEAMSTART,     // 358 Yubibeamstart
    CH_BEAMLOOP,      // 359 Yubibeamloop
    CH_BEAMEND,       // 360 Yubibeamend
    CH_BOMB,          // 361 Yubibomb
    CH_WAIT1_1,       // 362 Wait1 (the approach of the grab)
    CH_GRAB,          // 363 Tsukamu
    CH_CANCEL,        // 364 Cancel
    CH_SQUEEZING0,    // 365 Nigiri (caught)
    CH_SQUEEZING1,    // 366 Nigiri (nothing caught)
    CH_SQUEEZE,       // 367 Nigiru
    CH_THROW,         // 368 Nageru
    CH_SLAM,          // 369 Tatakituke
    CH_FAIL,          // 370 Shippai
    CH_DISAPPEAR,     // 371 Okukie
    CH_BACKPUNCH,     // 372 Okupunch
    CH_BACKCRUSH,     // 373 Okutsubushi
    CH_AIRPLANE1,     // 374 Okuhikouki1
    CH_AIRPLANE2,     // 375 Okuhikouki2
    CH_AIRPLANE3,     // 376 Okuhikouki3
    CH_TAGCRUSH,      // 377 Tagtsubusu (the combined attacks: with Master Hand's 382..384)
    CH_TAGAPPLAUD,    // 378 Taghakusyu
    CH_TAGROCKPAPER,  // 379 Taggoopaa
    CH_TAGGRAB,       // 380 Tagtsukamu (nothing starts it)
    CH_TAGSQUEEZE,    // 381 Tagnigiru (ditto)
    CH_TAGFAIL,       // 382 Tagshippai (ditto)
    CH_TAGCANCEL,     // 383 Tagcancel (ditto)
    CH_TAGWAIT,       // 384 Wait1: it waits where the combined attack starts for Master Hand
    CH_DAMAGE,        // 385 Yarare: the defeat
    CH_DAMAGE2,       // 386 Yarare2
    CH_ENTRY,         // 387 Entry
    CH_WAIT1_3,       // 388 Wait1 (moving to a target)
    CH_WAIT2_1,       // 389 Wait2 (moving to a target)
    CH_COUNT
};

// ref: ftmasterhandwait10.c:ftMh_Wait1_0_Anim / ftcrazyhandtaggrab.c: the Master Hand's side of the combined attacks calls these
// ftCh_Init_8015A2B0 / 8015A3F4 / 8015A560: Crazy Hand goes into its combined attack `ms` (CH_TAGCRUSH .. CH_TAGROCKPAPER)
void melee_ch_tag_enter(World *w, Entity *ch, s32 ms);
// ref: gm_17C0.c:fn_8017C1A4 case 1 / fn_8017C0C8: the scene brings Crazy Hand in (a parked hand takes the stage with its entry)
void melee_ch_arrive(World *w, Entity *ch);
