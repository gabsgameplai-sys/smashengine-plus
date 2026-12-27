// resmusic.h — the victory screen's music: the winner's own victory jingle, then the game's results theme
// (data/victory/themes.toml, FRONTEND.md §3.10 "The victory screen"). Presentation only: nothing here is synced or hashed.
//
// The table is the TOML's (resmusic_parse): per game, each fighter's jingle (a song id the game's audio adapter takes:
// Melee's hps name, Brawl's BRSTM stem, Smash 4's snd_bgm_ bank, Ultimate's data name, SSB64's theme id), its length and
// whether the stream carries loop points, the game's results theme, and the exceptions (`after`): fighters whose own theme
// loops and so replaces the results theme, and fighters whose stream is silent. The cue (resmusic_cue) is what one match's
// winner gets, a pure function of the table, the manifest and the winner's game and fighter; resmusic_phase_at says what
// plays a number of ticks after the cue starts (for a viewer joining the results late; the live one hands over when the
// jingle's stream ends, audio.c).
#pragma once
#include "fsession.h"
#include "manifest.h"

#define RM_ID 48
#define RM_THEMES 128
#define RM_FIGHTERS 128
#define RM_LIST 8

typedef struct RmTheme {
    char id[RM_ID];
    f32 seconds;      // 0 unknown
    bool loops;       // its stream carries loop points (`loop = [start, end]`)
} RmTheme;

typedef struct RmGame {
    bool present;
    char def[RM_ID];                  // the jingle of a fighter with no entry ("" none)
    char results[RM_ID];              // the results theme ("" none: Melee)
    f32 results_seconds;
    s32 ntheme;
    RmTheme theme[RM_THEMES];
    s32 nfighter;
    struct { char fighter[RM_ID]; char theme[RM_ID]; } fighter[RM_FIGHTERS];
    char replace[RM_LIST][RM_ID];     // `loops_replace_results`: fighters whose jingle plays on instead of the results theme
    s32 nreplace;
    char silent[RM_LIST][RM_ID];      // `silent`: fighters whose stream is silence (no music jingle)
    s32 nsilent;
} RmGame;

typedef struct ResMusic {
    RmGame game[MGAME_COUNT];
} ResMusic;

// Parse themes.toml's text (a TOML subset: [game], [game.theme.<id>], [game.fighter], [game.results], [game.after] tables of
// strings, numbers and one-line arrays; everything else is skipped). 0, or -1 with err.
int resmusic_parse(ResMusic *t, const char *text, char *err, size_t errlen);
// <data dir>/victory/themes.toml. 0, or -1 with err.
int resmusic_load(ResMusic *t, char *err, size_t errlen);

typedef enum RmPhase { RM_NONE, RM_JINGLE, RM_RESULTS } RmPhase;

typedef struct ResCue {
    s32 game;                 // ManifestGame of the winner
    char jingle[RM_ID];       // "" none (or silent)
    f32 jingle_seconds;
    bool jingle_loops;        // it plays on and the results theme never starts (`loops_replace_results`, or the stream's own loop points)
    char results[RM_ID];      // "" none (Melee, or the jingle loops)
    f32 results_seconds;
} ResCue;

// The cue for a winner: the game and the canonical fighter id ("cloud"), the manifest for a form's parent. False: nothing plays
// (the game has no table, or no theme for the fighter and no default, and no results theme).
bool resmusic_cue(const ResMusic *t, const Manifest *mf, s32 game, const char *fighter, ResCue *out);
// The cue for a finished match's winner (the descriptor's slot and its manifest fighter): false if there is no winner, the match was
// no contest (party_contest), or nothing plays.
bool resmusic_cue_of(const ResMusic *t, const FsState *st, const SessionContent *c, ResCue *out);
// What plays `elapsed` ticks (60 a second) after the cue starts.
RmPhase resmusic_phase_at(const ResCue *c, u32 elapsed);
// The results tick the cue starts at: the paper's landing and the caption stamped on it (ui/paperfx.h: paper_land_tick + 2).
u32 resmusic_start_tick(const FsState *st);
// $SM_RES_MUSIC=0 switches the cue off (DEVELOPMENT; read once).
bool resmusic_enabled(void);
