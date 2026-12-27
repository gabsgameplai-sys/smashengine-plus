// uisfx.h — the high-level UI's sounds (the shell, the home screen, the room's pages): FRONTEND §3.10 "The high-level UI's look and sound".
//
// A handful of short sounds for the shell's own events (a button pressed, backing out, PLAY / JOIN, DAY / NIGHT, the night popup's
// warning, a game stopped or a room left) and a loop for while games import. Which file and how loud is data (data/ui_sfx.toml:
// event -> file, gain; the loop's cut and seam), the files are the player's, in data/ui_sfx/media/ (gitignored; tools/sfx/ui_sfx_import.py
// fills it); a missing file is a silent event, never an error. The menus' in-game sounds (uiplayer.h) are separate.
//
// Presentation only, local: nothing here reaches the sim, a replay or the wire. On a private small mixer, summed after the app's others in
// audio.c and following the master volume and the EFFECTS volume; LocalSettings.ui_sfx (SETTINGS > AUDIO, "MENU SOUNDS") turns it off.
#pragma once
#include "sm_types.h"

// The shell's events, in the order that decides which one a frame plays when several happen in it (a later one wins: a BACK press that
// also counts as a button press plays the back sound alone; the night popup's warning replaces the DAY / NIGHT click that opened it).
typedef enum UiSfxEvent {
    UISFX_NONE,
    UISFX_CLICK,      // any other shell button
    UISFX_DAYNIGHT,   // the DAY / NIGHT buttons (and the theme rows beside them)
    UISFX_BACK,       // backing out of a screen, a popup or a card
    UISFX_PLAY,       // PLAY LOCAL, or JOIN on the online pages
    UISFX_LEAVE,      // STOP GAME / LEAVE ROOM / CLOSE ROOM
    UISFX_WARNING,    // the night popup's warning appears
    UISFX_COUNT
} UiSfxEvent;

#define UISFX_FILE 64

typedef struct UiSfxEntry {
    char file[UISFX_FILE];   // in data/ui_sfx/media/ ("" none)
    f32 gain;                // 0..2: over the effects volume
} UiSfxEntry;

typedef struct UiSfxConfig {
    UiSfxEntry ev[UISFX_COUNT];
    // The import loop (played while a game imports): its entry and how the file is cut into a loop. The span [start_ms, end_ms) of the
    // file (end 0: to its end), the cut points moved up to snap_ms to where the sound already continues across the wrap, the last seam_ms
    // of the span crossfaded (equal power) into its first so the wrap is continuous, gap_ms of silence after each repeat (0: a plain loop).
    UiSfxEntry loop;
    f32 start_ms, end_ms, snap_ms, seam_ms, gap_ms;
    f32 fade_in_ms, fade_out_ms;   // the loop's fade in when an import begins, out when it ends
} UiSfxConfig;

// The names the data file's sections use: click, daynight, back, play, leave, warning (and import_loop for the loop).
const char *uisfx_event_name(UiSfxEvent e);
// The shipped defaults (the same as data/ui_sfx.toml's).
void uisfx_config_default(UiSfxConfig *c);
// Parse the data file's text over the defaults: `[section]` blocks of `key = "string"` / `key = number`, `#` comments; unknown sections
// and keys are ignored, a file name with a path part is refused. Pure.
void uisfx_config_parse(UiSfxConfig *c, const char *text);

// Cut a loop from mono samples (the algorithm above; `*out` malloc'd, its length in *outn; false: nothing usable). Pure; also what
// tools/sfx/ui_loop_audition.py does, so the variants measured there are the ones heard.
bool uisfx_build_loop(const s16 *x, u32 n, u32 rate, const UiSfxConfig *c, s16 **out, u32 *outn);
// The wrap's measured discontinuity: |last - first| over the RMS first difference (about 1 or less: as smooth as the sound itself).
f32 uisfx_seam_jump(const s16 *y, u32 n);

typedef struct UiSfx UiSfx;
// dir: the data directory (data/ui_sfx.toml, data/ui_sfx/media/). NULL when no sound of the table's exists on this machine.
UiSfx *uisfx_create(const char *dir);
UiSfx *uisfx_create_cfg(const char *media_dir, const UiSfxConfig *c);
void uisfx_destroy(UiSfx *u);
// The settings, once a frame: `on` (LocalSettings.ui_sfx and the sound switch), the master and effects volumes (0..1).
void uisfx_set(UiSfx *u, bool on, f32 master, f32 sfx);
void uisfx_play(UiSfx *u, UiSfxEvent e);
// The import loop: true while a game imports (fades in), false when it ends (fades out in fade_out_ms).
void uisfx_loop(UiSfx *u, bool on);
bool uisfx_loop_playing(const UiSfx *u);
bool uisfx_has(const UiSfx *u, UiSfxEvent e);
// Add the mix (stereo f32, AU_RATE) to `out`.
void uisfx_render_add(UiSfx *u, f32 *out, u32 frames);
