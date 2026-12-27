// weeb_victor.h — WEEB TRASH's own night victory screen, the dance (theme.toml `victory_screen = "dance"`; FRONTEND.md "The WEEB TRASH dance").
// In place of the night variations: a screen-tall 4:3 frame, a sage-green wall with a faint blurred diagonal plaid (drawn by a shader, no
// image), the winner standing on the right of it, lit from the front, with a HARD shadow of their posed silhouette thrown on the wall to the
// left and a little down. The winner "dances": the opening of their first (up) taunt played forward and back (ping-pong), one forward pass a
// beat (or two beats, whichever is nearer the motion's own speed) of the theme's victory song (`victory_song`, looping; its tempo `victory_bpm`
// and first beat `victory_beat`, measured once with the engine's beat tracker, app/rhythm_beats.h).
//
// THE TAUNT: the first of "appeal_hi", "appeal_hi_r", "appeal", "appeal_r" the fighter has (SSB64 and Melee have one taunt; Brawl, Smash 4
// and Ultimate's up taunt). THE OPENING: its first WV_PART of the motion's length, kept within WV_MIN_F..WV_MAX_F frames, unless the table in
// weeb_victor.c (kOverride) names the fighter. The taunt's effects are not drawn and nothing of it is heard (the sim's sounds are held off on
// every night screen, app/audio.c night_screen; the pose here is the bake's, which makes none).
//
// A pure function of the results tick and the match's own data (the winner's fighter): every peer that has the theme shows the same frame.
// The theme's definition decides it (theme.toml, agreed byte for byte by its id), so nothing synced changes: no sim, snapshot or wire change.
// main.c: weebv_applies each frame (results_night_dance), weebv_pre_frame before the frame (the fighter drawn into a target), night_draw hands
// the command (RESULTS_WEEB_DANCE_MAGIC) to weebv_draw; app/audio.c plays the song in place of the night jingle.
#pragma once
#include "fsession.h"
#include "models.h"
#include "theme.h"
#include "uidl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WV_PART 0.4F     // the taunt's opening: this share of its length ...
#define WV_MIN_F 10.0F   // ... at least this many frames ...
#define WV_MAX_F 36.0F   // ... and at most this many
#define WV_SONG_AT 1u    // the song starts at this results tick (as the night jingle: app/audio.c NV_JINGLE_AT)

// Whether this results screen is the dance: night, a winner, not the MLG final blow's scene, and the room theme `d` asks for it.
static inline bool weebv_applies(const FsState *st, const ThemeDef *d)
{
    return st->phase == SESSION_RESULTS && st->room.night != 0 && !st->cine_end && st->stats.winner < SESSION_MAX_PLAYERS && d &&
           d->victory_screen == THEME_VICTORY_DANCE;
}

// Before the frame: the plan (the taunt, its opening, the loop's speed) and the winner drawn into the scene's target. d: the room theme's
// definition (NULL or not a dance theme: nothing).
void weebv_pre_frame(Models *m, const FSession *s, const ThemeDef *d);
// The command (RESULTS_WEEB_DANCE_MAGIC in arg[1]): the wall, the shadow and the fighter. false: not ours.
bool weebv_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
// The plan is done and the fighter drew (the dev captures render until it is).
bool weebv_ready(const FSession *s);
// The dance's animation frame at results tick t (the plan's; -1 before it is planned): the captures' log and the test.
f32 weebv_frame_at(u32 t);
// The ping-pong's period in results ticks (forward and back; 0 before the plan).
void weebv_shutdown(void);

#ifdef __cplusplus
}
#endif
