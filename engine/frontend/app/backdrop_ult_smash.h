// backdrop_ult_smash.h — research access to Ultimate's Smash-mode backdrop (backdrop_ult_smash.c, id "ultimate:smash_tri").
#pragma once
#include "backdrop.h"

// Show the given triangles at the next draw instead of the emitter's (step does nothing until then): n records of 13 floats,
// the model-view's three rows (eye space, the camera at the origin looking down -z, as the game's constant buffers hold it) and
// the pane alpha (0..1). tools: backdropshot --ult-smash-pose, to draw a frame the Eden draw log recorded.
void backdrop_ult_smash_pose(Backdrop *b, const f32 *tri, u32 n);

// What the Smash-mode screen's look is made of, as knobs (the character select's panel group "Ultimate triangles", css/bg.h ut_*).
// The defaults are the game's own picture. Colours are sRGB 0..1 (the game's own values are linear: the shader converts).
typedef struct UltSmashParams {
    bool on;                      // top/bot/white/black replace the game's colours
    f32 top[3], bot[3];           // the field's gradient, top and bottom
    f32 white[3], black[3];       // the triangles' material: lit colour and dark colour
    f32 bright, alpha;            // x the triangles' lit colour, x their opacity
    f32 speed, spin, drift;       // x the game's time rate, tumble rate, climb rate
    f32 size, density, spread;    // x triangle size; the share of the 260 drawn (0..1); x the field's vertical spread
    f32 fov;                      // the camera's fovy in degrees (the game's 45; the z = 0 plane stays at 1:1)
} UltSmashParams;

// Set the knobs for the next step/draw (kept until set again; NULL: the game's). Local presentation.
void backdrop_ult_smash_set_params(Backdrop *b, const UltSmashParams *p);
extern const BackdropDesc backdrop_ult_smash;
