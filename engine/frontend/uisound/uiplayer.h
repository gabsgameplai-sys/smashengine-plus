// uiplayer.h — the menus' sound player (FRONTEND §3.19): the UI actions (uisnd.h) played as the sound map says,
// on its own small mixer (summed with the games' and the theme's by the app's audio), on the effects bus.
// Presentation only: it never reads or writes synced state; the app's audio routes the SM_EV_UI events of the
// rollback queue here (a resimulated tick doesn't replay a sound, a mispredicted one is cancelled). The shell (the
// high-level menu) has none.
//
// Clips are decoded once, when the map is set: a game's sound from the import cache's extraction
// (<cache>/<game>/sysaudio/ui/index.tsv, else the game's sysaudio/index.tsv: uisndx.h), an own file from its path
// (WAV, OGG, MP3: au_clip.h). A catalogued game sound the cache lacks is extracted from the game's data by
// uiplayer_poll once that game is open (on the main thread, outside matches, one game per call: a short hitch the
// first time only), then loaded. A peer without the game
// stays silent for those sounds, which changes nothing else.
#pragma once
#include "au_mix.h"
#include "selpicks.h"
#include "uisnd.h"

// A fighter's picks (selpicks.h) start when the announcer's name call ends, plus their own `at`; the call plays at once. The
// call's length is its decoded duration (frames / rate, no trimming); a fighter without a loadable call has none (picks at
// `at`). Seconds of silence added after a call before the picks (the clip picker's page: PICK_GAP in tools/sounds/page/index.html):
#define UIPLAYER_PICK_GAP 0.0F

typedef struct UiPlayer UiPlayer;

UiPlayer *uiplayer_create(void);
void uiplayer_destroy(UiPlayer *p);
// The map to play (copied); its clips are loaded now (what the cache has) and on later polls (extractions).
void uiplayer_set_map(UiPlayer *p, const UiSndMap *m);
// data_dir/ui_sounds.toml (the shipped default), then user_dir/ui_sounds.toml over it action by action (either may
// be NULL or missing). Logged; a file that doesn't parse is skipped whole. Sets the map.
void uiplayer_load_maps(UiPlayer *p, const char *data_dir, const char *user_dir);
// The character select's own sounds (selpicks.h; data/css/select_sounds.toml): a fighter that has picks plays them, each
// on its own voice `at` seconds after the lock-in (css_select) at its gain and pitch, instead of the map's css_select
// layers (a fighter without picks, or none of whose picks can sound, plays the layers as before). A player's pending
// picks stop when the player unlocks or leaves (back) and when the select screen is over (confirm, the stage select's
// sounds). A pick's clip is the cache's <game>/sysaudio/picks/<name>.wav, extracted by uiplayer_poll when it lacks it
// (selpicksx.h); "name" is the fighter's narrator call. data_dir/css/select_sounds.toml, then user_dir/select_sounds.toml
// over it fighter by fighter (either may be NULL or missing); a bad entry is skipped (the first problem logged). Callable
// again to reload; the set also survives uiplayer_set_map.
void uiplayer_load_picks(UiPlayer *p, const char *data_dir, const char *user_dir);
void uiplayer_set_picks(UiPlayer *p, const SelPicks *t);
const SelPicks *uiplayer_picks(const UiPlayer *p);
// The victory sounds (victory.h; FRONTEND §3.19): with `source = "victory"` (select_sounds.toml's default) a locked fighter
// plays its select motion's own sounds (the victory pose's voice lines and effects at their frames, from the index the
// extraction wrote: <cache>/<game>/sysaudio/victory/), the announcer's call and the motion's timeline both from the
// lock-in (victory_start = "after_call": the timeline from the call's end + UIPLAYER_PICK_GAP, as the picks always
// are); a fighter none of whose motion's sounds
// can sound keeps its picks, then the layers. The motion is the one motion_fn names (the live model's select motion:
// its pose studio spec, resolved), else vic_default_motion. A game whose index is missing or stale is extracted by
// uiplayer_poll on a worker thread once it is open (once a run). uiplayer_load_picks reads the indices.
typedef bool (*UiPlayerMotionFn)(void *user, s32 port, s32 game, const char *fighter, char *motion, size_t n);
void uiplayer_set_motion_fn(UiPlayer *p, UiPlayerMotionFn fn, void *user);
void uiplayer_load_victory(UiPlayer *p);
const struct VicTable *uiplayer_victory(const UiPlayer *p);
// The shift (s) of a player's last victory play: what the live model's select motion waits after the lock-in so that it
// and its sounds stay together (0: the default, none, the picks' or the layers', unlocked, cancelled; > 0 only with
// victory_start = "after_call", which uiplayer_victory_after_call says: the model then waits 50 ms at least).
f32 uiplayer_select_delay(const UiPlayer *p, s32 port);
bool uiplayer_victory_after_call(const UiPlayer *p);
// The balance (FRONTEND §3.19 "The balance"; vicnorm.h), each part on by default:
//   normalize  every fighter's lock-in sound (a victory set, its picks) brought to VN_FIGHTER_LUFS, each narrator call
//              to VN_NARRATOR_LUFS (its decoded clip scaled once when loaded: set this before the first call loads);
//   duck       the fighters' sounds dip UIPLAYER_DUCK_DB while a narrator call is heard (its level from the clip's 10 ms
//              windows, gated at UIPLAYER_DUCK_GATE_DB), attack / hold / release below, a smooth gain on their mixer;
//   room       the fighters' sounds send to one small shared reverb (UIPLAYER_ROOM_*): a light space under the narrator's
//              own effects, which stay as they were.
// The fighters' sounds play on a mixer of their own (the menus' sounds and the calls on the other), rendered at
// 1 / UIPLAYER_HEADROOM and brought back up, so a set can be lifted past the mixer's unit voice level.
typedef struct UiPlayerBalance {
    bool normalize, duck, room;
} UiPlayerBalance;
void uiplayer_set_balance(UiPlayer *p, UiPlayerBalance b);
#define UIPLAYER_HEADROOM 4.0F             // (= VN_MAX_BOOST)
#define UIPLAYER_DUCK_DB 3.0F              // the dip under the narrator (6 until the 2026-12-20 playtest: the picks too quiet under a call)
#define UIPLAYER_DUCK_GATE_DB (-40.0F)     // a call's 10 ms RMS (dBFS, after its gain) over which it counts as heard
#define UIPLAYER_DUCK_ATTACK 0.03F         // s: the one-pole time constant down ...
#define UIPLAYER_DUCK_HOLD 0.15F           // s: held after the call was last heard (no pumping between words) ...
#define UIPLAYER_DUCK_RELEASE 0.35F        // s: ... and back up
#define UIPLAYER_ROOM_SEND 0.2F            // each fighter sound's send to the room (post-fader)
#define UIPLAYER_ROOM_PREDELAY 0.012F      // the room: an AX ReverbHi (au_aux.h) of a small hall: pre-delay s,
#define UIPLAYER_ROOM_TIME 0.6F            //   RT60 s,
#define UIPLAYER_ROOM_COLORATION 0.5F      //   the allpasses' coefficient,
#define UIPLAYER_ROOM_DAMPING 0.65F        //   damping (its low-pass on the wet: darker than Brawl's narrator's 0.4),
#define UIPLAYER_ROOM_CROSSTALK 0.2F       //   crosstalk
// The duck's gain now (1: none).
f32 uiplayer_duck_gain(const UiPlayer *p);
// This machine's streams (bit per port): with `players = "local"` the others' actions are silent.
void uiplayer_set_local(UiPlayer *p, u8 streams);
// Start an action's sound for a player (UISND_NOBODY: the screen's): every layer of it, the delayed ones when their
// time comes. A handle for the whole play (uiplayer_cancel), 0 for none. The action's last play still sounding is cut
// short (one per action, as the games' menus have a track each). uiplayer_play_fighter also names the player's
// fighter (game: ManifestGame, fighter: its manifest id) for a "name" layer: its narrator's call
// (<cache>/<game>/sysaudio/names/<id>.wav, loaded the first time; none: that layer is silent).
u32 uiplayer_play(UiPlayer *p, s32 action, s32 port);
// A theme's narrator (app/narrator.h) says the fighters' names: while on, the select's name call (the "name" layer, a pick or victory
// set's call) is silent here, and what waits for the call's end waits `seconds` (the narrator's clip) instead. Set it around the play.
void uiplayer_set_name_replaced(UiPlayer *p, bool on, f32 seconds);
bool uiplayer_port_local(const UiPlayer *p, s32 port);   // the map plays this player's menu sounds here (local_only: its own machine's players)
u32 uiplayer_play_fighter(UiPlayer *p, s32 action, s32 port, s32 game, const char *fighter);
// Pause / unpause (uisnd.h UISND_PAUSE / UNPAUSE): the map's sound when it sets the action, else game `game`'s own (ManifestGame:
// its first catalogued candidate, uisndx.c; silent where the game has none). Other actions: uiplayer_play.
u32 uiplayer_play_own(UiPlayer *p, s32 action, s32 port, s32 game);
#define UIPLAYER_OWN_PAUSE_DB (-6.0F)      // the games' own pause sounds under the map's volume (the extracted clips at full level stood
                                           // 5..13 dB over the match's music and level with its loudest attacks: FRONTEND §3.10)
// The same with the fighter's costume (the game's own number, -1 none): a costume with a call of its own
// (costname.h: Larry, Alph, the female Villager) is named by it, names/<id>_c<NN>.wav, where sysaudio wrote one; a
// costume with a victory set of its own (victory.h "<id>@c<NN>": its own voice bank) plays that set.
u32 uiplayer_play_fighter_costume(UiPlayer *p, s32 action, s32 port, s32 game, const char *fighter, s32 costume);
void uiplayer_cancel(UiPlayer *p, u32 handle);
// Once a frame: extract and load a missing game sound when its game is open and `idle` (no match loading or
// playing: the extraction reads the game's data on this thread).
void uiplayer_poll(UiPlayer *p, bool idle);
// The local settings: master (0 when sound is off) and the effects volume.
void uiplayer_volumes(UiPlayer *p, f32 master, f32 sfx);
// Add `frames` stereo frames of its mix into out.
void uiplayer_render_add(UiPlayer *p, f32 *out, u32 frames);
// The same with the fighters' sounds (after the duck) added into `fighters` instead (the measuring tools' stems); NULL: into out.
void uiplayer_render_parts(UiPlayer *p, f32 *out, f32 *fighters, u32 frames);

typedef struct UiPlayerStatus {
    u32 played[UISND_COUNT];   // sounds started per action (the played action, after a fallback)
    u32 cancelled, silent;     // cancelled by a rollback; asked for with nothing to play
    u32 clips, missing;        // the map's clips loaded, still missing
    u32 extracted;             // games extracted by uiplayer_poll
    u32 victory;               // lock-ins that played a victory motion's sounds
} UiPlayerStatus;
UiPlayerStatus uiplayer_status(const UiPlayer *p);
// The clip an action plays now (after its fallbacks): its source ("melee:sfx_173", a path), NULL none.
const char *uiplayer_source(const UiPlayer *p, s32 action);
