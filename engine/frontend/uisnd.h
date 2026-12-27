// uisnd.h — the menus' sounds (FRONTEND §3.19): the UI actions, the user's sound map (ui_sounds.toml) and the
// triggers the session derives from its synced menu state. Headless and SDL-free; the player is
// engine/frontend/uisound/uiplayer.h, the games' menu sounds come from engine/frontend/uisound/uisndx.h.
//
// Triggers (presentation only). fsession_step compares the synced menu state before a tick's phase step with the
// state after it (MenuState, StageSelState, PartyState, the phase: uisnd_diff) and emits one SM_EV_UI event per
// change through the presentation hooks, keyed by the session tick like any sim event. The audio layer's rollback
// queue (au_fx.h) then plays each once: a resimulated tick re-emits the same event (confirmed, not replayed), a
// mispredicted one is cancelled. Nothing synced is written, so every peer and a spectator derive the same sounds
// from the same state (every player's moves are heard, as on one console; the map's `players = "local"` keeps
// only this machine's).
//
// The map. data/ui_sounds.toml (the shipped default) and, over it action by action, ui_sounds.toml in the user's
// content folder (theme.h theme_user_dir: next to songs.toml):
//
//   version = 1
//   volume = 1.0              # every UI sound (0..2), on top of the effects volume
//   players = "all"           # whose actions this machine hears: "all" (default) or "local"
//   [sounds]
//   css_hover = "melee:sfx_1"                                    # a game's sound: "<game>:<name>"
//   css_select = { sound = "brawl:snd_se_system_fixed", volume = 0.8 }
//   confirm = "sounds/ready.ogg"                                 # an own file (WAV, OGG, MP3), relative to the
//                                                                # file's folder (or absolute)
//   back = "none"                                                # silence
//   confirm = ["brawl:snd_se_system_fixed", { sound = "brawl:snd_se_audience_suddendeath", volume = 0.7, delay = 0.1 }]
//                                                                # layers: up to 4, each with its volume and delay (s)
//   css_select = ["brawl:snd_se_system_Plate_Off", "name"]       # "name": the narrator's call of the fighter picked,
//                                                                # in its own game's voice (the sysaudio names/ clips)
//
// A game sound's name is the clip's name in that game's sysaudio extraction (engine/frontend/tools/sysaudio.c:
// <cache>/<game>/sysaudio/ui/<action>/<name>.wav for the catalogued menu sounds, or any clip of the game's
// sysaudio index, also as "<group>/<name>"). Games: ssb64, melee, brawl, sm4sh, ultimate.
#pragma once
#include "sm_types.h"

struct FsState;
struct SessionContent;

typedef enum UiSndAction {
    UISND_CSS_HOVER,      // character select: a cursor onto another fighter (or another game's)
    UISND_CSS_SELECT,     // character select: a fighter locked in
    UISND_CSS_COSTUME,    // character select: the costume changed (X)
    UISND_CSS_READY,      // character select: every joined player locked (the "ready to fight" banner)
    UISND_CONFIRM,        // START on a ready select screen (to the stage select); a popup's choice made
    UISND_STAGE_MOVE,     // stage select: the cursor onto another stage, or another page
    UISND_STAGE_SELECT,   // stage select: a stage picked
    UISND_FORWARD,        // a player joins; a popup opens; the results go on
    UISND_BACK,           // a player leaves or unlocks; the stage select backs out; a popup closes
    UISND_CURSOR,         // a generic cursor move: a popup's option, the rules bar
    UISND_STAGE_PICK,     // stage select: a stage picked that opens the music choice (stage_select: one that goes
                          // straight to the match); unset, it plays stage_select's
    UISND_PAUSE,          // the match paused; unset, the paused game's own pause sound (the stage's game: SM_EV_UI args[5])
    UISND_UNPAUSE,        // the match resumed; unset, the paused game's own (silent in the games that have none)
    UISND_COUNT
} UiSndAction;
extern const char *const kUiSndActionNames[UISND_COUNT];   // "css_hover", "css_select", "css_costume", "css_ready", ...
// The action a missing one plays instead (css_costume -> cursor -> stage_move; stage_pick -> stage_select), -1 none.
s32 uisnd_fallback(s32 action);
s32 uisnd_action_find(const char *name);   // -1 if unknown

// --- the map ---------------------------------------------------------------------------------------------

#define UISND_REF_MAX 256
#define UISND_DIR_MAX 512
#define UISND_LAYERS 4         // sounds an action layers (its first in UiSndEntry.ref, the rest in `more`)
typedef struct UiSndLayer {
    char ref[UISND_REF_MAX];
    f32 volume;                // 0..2
    f32 delay;                 // seconds after the action (0..5)
} UiSndLayer;
typedef struct UiSndEntry {
    char ref[UISND_REF_MAX];   // as written ("" none set; "none" silence): the first layer
    char dir[UISND_DIR_MAX];   // the folder of the file that set it (own files resolve against it)
    f32 volume;                // 0..2 (1 as is): the first layer's
    bool set;
    f32 delay;                 // the first layer's delay (seconds)
    s32 nmore;                 // the other layers
    UiSndLayer more[UISND_LAYERS - 1];
} UiSndEntry;
// An entry's layers (the first and the others) into out; returns the count (0 unset).
s32 uisnd_layers(const UiSndEntry *e, UiSndLayer out[UISND_LAYERS]);

typedef struct UiSndMap {
    UiSndEntry e[UISND_COUNT];
    f32 volume;                // every UI sound (0..2)
    bool local_only;           // players = "local"
    bool set_volume, set_players;
} UiSndMap;

void uisnd_map_init(UiSndMap *m);
// Parse a ui_sounds.toml text; `dir` is its folder. 0, or -1 with "line N: ..." in err. Unknown actions and keys
// are warnings (stderr), not errors.
int uisnd_map_parse(UiSndMap *m, const char *text, size_t len, const char *dir, char *err, size_t errlen);
// Read <dir>/ui_sounds.toml into m (over what m has). 1 when it was read, 0 when there is none, -1 with err.
int uisnd_map_load_dir(UiSndMap *m, const char *dir, char *err, size_t errlen);

// A reference's kind: UISND_REF_GAME (*game: ManifestGame, name: the clip's name), UISND_REF_FILE (path: the file,
// resolved against dir), UISND_REF_NAME ("name": the picked fighter's narrator call), UISND_REF_NONE (silence or
// unset). uisnd_ref_parse reads the first layer, uisnd_ref_parse_ref any (with the entry's folder).
typedef enum { UISND_REF_NONE, UISND_REF_GAME, UISND_REF_FILE, UISND_REF_NAME } UiSndRefKind;
UiSndRefKind uisnd_ref_parse(const UiSndEntry *e, s32 *game, char *name, size_t n);
UiSndRefKind uisnd_ref_parse_ref(const char *ref, const char *dir, s32 *game, char *name, size_t n);

// --- the triggers ----------------------------------------------------------------------------------------

#define SM_EV_UI 0x53590002u   // (SM_EV_SYSTEM | 2, sm_start.h): args[0] UiSndAction, args[1] the player's port (UISND_NOBODY);
                               // args[2] the player's fighter's game + 1 (0 none), args[3] its manifest index (a "name" layer),
                               // args[4] its costume, the game's own number + 1 (0 none: the costume's own call, costname.h);
                               // args[5] the match's stage game (ManifestGame + 1, 0 none): pause / unpause play that game's own
#define UISND_NOBODY 0xFFu
#define UISND_SEQ0 0x5500u     // the events' seq (entity -1): clear of the narrator's
#define UISND_MAX_TRIGS 8

typedef struct UiSndTrig { u8 action, port; } UiSndTrig;

// The sounds a tick's step makes: `a` the state before the phase step (after the room's system frames: a leaver's
// removal makes none), `b` after it. At most one per action, the most important per player first; returns the
// count. Pure: the same states give the same triggers on every peer and every resimulation.
s32 uisnd_diff(const struct FsState *a, const struct FsState *b, UiSndTrig out[UISND_MAX_TRIGS]);
