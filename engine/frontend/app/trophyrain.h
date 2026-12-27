// trophyrain.h — the trophy rain backdrops' schedule (backdrop_trophy_rain.c: "melee:trophy_rain", "brawl:trophy_rain",
// "sm4sh:trophy_rain"; theme.toml `background = "trophy_rain:<game>"`): a game's trophies falling slowly behind the select
// screens, a few at a time, each turning gently on its own axis as it drifts down.
//
// The schedule is a pure function of the time, kept apart from the drawing so a test can step it without a game or a GPU.
// TROPHYRAIN_LANES lanes each drop one trophy per TROPHYRAIN_PERIOD seconds, the lanes staggered evenly, so a new trophy
// starts every PERIOD / LANES seconds (one model to load at a time) and about LANES * FALL / PERIOD are in view. Which
// trophy, where it falls, how fast and how it turns come from a hash of (lane, cycle): the same t is always the same
// picture. Presentation only: nothing here is sim state.
#pragma once
#include "sm_types.h"

#define TROPHYRAIN_LANES 5
#define TROPHYRAIN_PERIOD 20.0   // seconds between two drops of one lane

// The camera the drops are placed for: at the origin looking down -z, this vertical field of view (degrees).
#define TROPHYRAIN_FOVY 35.0F

typedef struct TrophyRainDrop {
    s32 lane;
    s64 cycle;          // which of the lane's drops (lane and cycle name it)
    s32 trophy;         // the trophy's index in its game (trophy.h)
    f32 x, y, z;        // the figure's centre, camera space (z < 0)
    f32 size;           // the figure's height (TrophyView.fit)
    f32 yaw;            // its turn about its own up axis, radians
    f32 tilt_x, tilt_z; // its gentle rock, radians
} TrophyRainDrop;

// The drops in view at time t (seconds, >= 0) for a game with `ntrophies` trophies on a screen of this aspect (w / h),
// farthest first (the draw order). Returns how many were written (at most TROPHYRAIN_LANES; 0 without trophies).
int trophyrain_drops(f64 t, s32 ntrophies, f32 aspect, TrophyRainDrop out[TROPHYRAIN_LANES]);
