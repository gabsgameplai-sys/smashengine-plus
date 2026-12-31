// magnify.h — the off-screen magnifier: a fighter who leaves the screen is shown magnified in a bubble on the screen's edge,
// as every game does (each game's look in magnify.c's table, its facts in research/<game>/claims.toml under *.magnify.*, what
// we draw differently in divergences.toml).
//
// Presentation only, like the rest of the HUD: it reads the World the frontend shows and the view it was drawn with, keeps its
// own state outside the session (never snapshotted, hashed or rolled back), and nothing in the sim reads it. The damage over time
// in the bubble (Melee's 1% a second, Ultimate's loupe_damage; Brawl's and Smash 4's unmeasured) needs the game's camera in the
// sim and is not modelled (divergences melee.magnify.damage, ult.robot.burner-damage-open).
//
// Each frame, after the match scene: magnify_update works out which fighters are off the screen, where each one's bubble goes and
// how big it is, and draws each one's picture (the fighters alone, from a camera on that fighter, into a target of its own). The
// HUD then adds the bubbles to its draw list (magnify_hud): a UI_MODEL_MAGNIFY command per bubble, which the renderer hands to
// magnify_draw (the picture cut to the bubble's circle, its background and ring), and the arrow toward the fighter.
#pragma once
#include "fsession.h"
#include "uidl.h"

struct Models;

typedef struct MagnifyView {
    const f32 *view_proj;        // canonical units -> clip (a game's perspective camera), or NULL: the orthographic framing below
    Vec2 cam_center, cam_half;   // the orthographic framing (canonical units)
    f32 stage_scale;             // the stage game's unit scale (canonical units per stage unit)
    u32 fb_w, fb_h;
    f32 ui_x0, ui_y0, ui_x1, ui_y1;   // the visible UI rectangle
    const World *prev;           // the World one displayed tick earlier (interpolated positions), or NULL
    f32 alpha;
    const struct DebugLayers *boxes;   // the hitbox display's layers when it is on (debug_world.h debug_draw_boxes over each picture), else NULL
} MagnifyView;

// The frame's bubbles and their pictures (none when `on` is false: the HUD is off, not a match, a look studio's framing).
void magnify_update(struct Models *m, const FSession *s, const MagnifyView *v, bool on);
// The bubbles of the last update into the HUD's list.
void magnify_hud(UiDrawList *dl);
// The renderer's hook for UI_MODEL_MAGNIFY (models_set_magnify_draw).
void magnify_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
// The game's tick sound when one is due since the last call (SSB64's nSYAudioFGMMagnify every 30 ticks): its game (GameId) and
// the clip's path under <cache>/<game>/sysaudio/ without ".wav". False: none due.
bool magnify_take_sound(s32 *game, const char **clip);
void magnify_shutdown(void);
