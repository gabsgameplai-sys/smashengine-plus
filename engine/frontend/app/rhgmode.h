// rhgmode.h — the Rhythm Game mode's glue to the app (rhgame.h has the rules): the song select in place of the stage select, the match's song
// and clock, the players' pads judged and kept out of the sim, the overlays. One RhgMode in the App; main.c calls it at a handful of places.
// Local play only (netplay later: research/ui/rhythm_mode.md "exchange judgments, not pads"); nothing here is synced or snapshotted.
#pragma once
#include <SDL3/SDL.h>

#include "audio.h"
#include "fsession.h"
#include "rhgame.h"
#include "rhgpreview.h"

#define RHG_FIGHTER_SFX_GAIN 0.7F   // the fighters' sounds in the mode's match by default (about -3 dB; studio.toml fighter_sfx_gain)

typedef struct RhgMode {
    char content_dir[512];
    bool offline;            // a screenshot or a WAV render: no decode threads, no real devices
    RhgTrackList *tracks;
    RhgSel sel;
    RhgPreview *pv;
    bool open;               // the song select is up
    u64 seen_tick;           // the session tick the select last stepped (rhgm_stage)
    bool covered;            // something is over it this frame (rhgm_cover): the preview is off
    s32 last_pick;           // the track picked last (the wheel opens on it)
    // the match
    s32 pick;                // the track the next match plays (-1 none)
    RhgMatch *match;
    s16 *pcm;
    u32 pcm_frames, pcm_rate, pcm_channels;
    bool song_on;            // the song's voice has been started
    u32 steps;               // steps since the song was started (the clock when no audio clock is there)
    f64 step0;               // the step clock's song tick at steps 0 (the lead-in's; after a pause, where the song started again)
    RhgHold hold;            // the pause's hold and the 3-2-1 after it (rhgame.h)
    bool end_sent;
    u32 end_steps;           // steps since the match ended (the results' fade)
    f32 lead_ms, latency_ms;
    RhStickCfg stick;
    // dev: scripted spins and picks (SM_RHG_SCRIPT), and demo players (SM_RHG_BOT)
    char script[256];
    u32 bot_on;
    s32 bot_ms[RHG_PLAYERS];       // each bot's timing noise (ms), < 0: that port is a real pad
    u8 bot_miss[RHG_PLAYERS];      // percent of notes it skips
    u32 bot_seed;
    bool mouse_down;
    f32 mouse_x0, mouse_y0;
    // the fight (research/ui/rhythm_fight.md §15): in a Melee match of two fighters on ports 1 and 2 the rhythm fight's conductor steers both
    // (a human's and a CPU slot's) onto the chart's notes, with neutral play between them and each contest area's critical blow. studio.toml
    // `fight = false` turns it off (the old way: a human's fighter stands, a CPU slot plays as the engine's CPU); `contest_par` (percent) is
    // the one-human par.
    bool fight_off;
    f32 par;
    // the fighters' sounds' level during the mode's match (studio.toml `fighter_sfx_gain`, 0..1; app_audio_set_fighter_gain): a little under the
    // song, which is the music. The stage's sounds, the narrator and the menus' keep theirs.
    f32 sfx_gain;
    struct RhythmFight *rf;
    bool rf_armed;           // the targets and blows given (once the song's clock runs)
    s64 rf_origin;           // the match tick of song tick 0
    u64 rf_tick;             // the last tick the conductor stepped (a paused step repeats its pads)
    PadFrame rf_out[2];
    bool rf_sent[RH_CONTESTS];   // each area's decision handed to the conductor
} RhgMode;

void rhgm_init(RhgMode *m, const char *content_dir, bool offline);
void rhgm_free(RhgMode *m, AppAudio *audio);
// FsStageHook's body: `active` = the room's theme is the Rhythm Game's and this is a local session.
bool rhgm_stage(RhgMode *m, AppAudio *audio, FSession *s, const PadFrame *in, bool active);
// Before every local fsession_step: starts the match's song once the countdown is over, judges the players' pads and takes their buttons out of
// `in` (the sim never sees a rhythm press), ends the match with the song. `active` as above. While the match is paused the pads go to the
// pause menu untouched and the song is held; after it, true while the 3-2-1 runs: the caller doesn't step the session then (rhgame.h RhgHold).
bool rhgm_match_tick(RhgMode *m, AppAudio *audio, FSession *s, PadFrame in[SESSION_MAX_PLAYERS], bool active);
// The preview's watch (rhgsel_heard): before every session tick and once a frame. The select left any way but its own B or A (the room's theme
// changed, the session ended or went back to the shell, a popup or the shell over it, the app paused) stops the preview and abandons its decode;
// leaving the stage phase or the mode closes the select (the next visit opens it afresh). `s` NULL: no session.
void rhgm_watch(RhgMode *m, AppAudio *audio, const FSession *s, bool active);
// Something over the song select this frame (the shell's pages, the app paused): no preview while it is (rhgm_watch).
void rhgm_cover(RhgMode *m, bool covered);
// Leaving the mode (the session went back to the character select, or ended): the song off, the match dropped.
void rhgm_drop_match(RhgMode *m, AppAudio *audio);
// The overlays, into the HUD's list: the match's (note highway, scores, popups) or the results'. ux0 / ux1: the visible UI rect's sides.
void rhgm_overlay(RhgMode *m, const FSession *s, f32 ux0, f32 ux1, UiDrawList *dl);
// The mouse over the song select: the wheel spins, a drag throws it, a click on a card picks or goes to it. `vis`: the visible UI rect. True: taken.
bool rhgm_mouse(RhgMode *m, const SDL_Event *ev, f32 ww, f32 wh, const f32 vis[4]);
