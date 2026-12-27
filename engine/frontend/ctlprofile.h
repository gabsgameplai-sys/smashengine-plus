// ctlprofile.h — the players' controls profiles (research/ui/controls_plan.md §2, §3, §5, §6): local files, never on the wire.
//
// A profile is named (like a Smash name) and holds six tabs: the All games tab, complete, and one tab per game holding only
// what the player overrode there. Both kinds of option live in it (the plan's §2): the LOCAL ones (button mapping, deadzone,
// rumble, Melee's light shield: applied before the wire by the input layer, which the controls screen wires) and the SIM
// ones (sm_inopts.h: copied into the player's match slot at lock-in, so every peer applies them).
//
// Resolution (the plan's §3): a field's value for a game is the game tab's when it overrides the field, else the All games
// tab's, else the game's own default. "Game default" is itself a value (0), so the All games tab can leave a field to each
// game.
//
// Files: <settings dir>/controls/profiles/<file>.toml, one per profile (<file> is the name made safe for a file name, lower case:
// letters, digits, "-" and "_" kept, anything else "_"; the display name is in the file). A strict TOML subset, written by
// ctlp_save:
//   # comment
//   version = 1
//   name = "FOX"
//   [all]                     every field, e.g. buffer = "default", hold = "on", map_z = "grab", deadzone = 0
//                             (pack_buffer: "default" is OFF, no buffer; "game" the game's own; else frames;
//                              delay: "default" none, else ticks 1..10)
//   [melee]                   only the fields the Melee tab overrides, e.g. ucf = "off"
//   (tables ssb64, melee, brawl, sm4sh, ultimate; values a field's name for it, or an integer)
// Writes are atomic (a temporary file renamed over the old one). A file that fails to parse (a syntax error, an unknown
// table, key or value, a version this build does not know) is reported (the error names the line) and never overwritten:
// ctlp_save refuses it until the player deletes it (ctlp_delete) or the file is fixed by hand.
//
// The default profile per port on this machine: <settings dir>/controls/ports.toml (version = 1, [ports] p1 = "NAME" ...).
// The select screen asks it which profile a joined player uses until the screen agent adds a picker (ctlp_port_default).
#pragma once
#include "manifest.h"
#include "sm_inopts.h"

#define CTLP_NAME_MAX 32
#define CTLP_MAX_PROFILES 64
#define CTLP_PATH_MAX 1024

// The tabs: the All games tab, then one per game (CTLP_TAB_GAME(mgame)).
enum { CTLP_TAB_ALL = 0, CTLP_TABS = 1 + MGAME_COUNT };
#define CTLP_TAB_GAME(mgame) (1 + (s32)(mgame))

// The fields: the sim options first (an SmInOpt is its field), then the local ones. Each value is an integer whose 0 is the
// game's default.
typedef enum CtlField {
    // sim (SmInOpt order)
    CTL_F_BUFFER = SM_INOPT_BUFFER, CTL_F_HOLD_BUFFER, CTL_F_SHORTHOP_MACRO, CTL_F_TAP_JUMP, CTL_F_CSTICK_HOLD, CTL_F_AB_SMASH,
    CTL_F_UCF, CTL_F_CSTICK, CTL_F_SENS, CTL_F_LAYOUT, CTL_F_PACK_BUFFER,
    CTL_F_DELAY,   // the player's input delay in ticks (SmInputOpts.delay; per game tab only, 2026-12-18)
    // local: each canonical input's action (CTL_ACT_*), the stick's deadzone (stick units, 0 the game's), rumble and Melee's
    // analog light shield (SM_INV_*: 0 default, 1 off, 2 on), Brawl's shield (CTL_BRAWL_SHIELD_*: 2026-12-17, was the settings'
    // BRAWL SHIELD for every pad)
    CTL_F_MAP_A = SM_INOPT_COUNT, CTL_F_MAP_B, CTL_F_MAP_X, CTL_F_MAP_Y, CTL_F_MAP_Z, CTL_F_MAP_L, CTL_F_MAP_R, CTL_F_MAP_DUP,
    CTL_F_MAP_DDOWN, CTL_F_MAP_DLEFT, CTL_F_MAP_DRIGHT, CTL_F_MAP_CSTICK,
    CTL_F_DEADZONE, CTL_F_RUMBLE, CTL_F_LIGHT_SHIELD, CTL_F_BRAWL_SHIELD,
    // a keyboard layout's walk key lean in percent (0: CTL_WALK_DEFAULT; the settings' KEYBOARD WALK until 2026-12-17; read from the
    // All games tab)
    CTL_F_WALK,
    CTL_F_COUNT
} CtlField;
#define CTL_F_SIM_COUNT SM_INOPT_COUNT
#define CTL_DEADZONE_MAX 100
#define CTL_WALK_DEFAULT 45
#define CTL_WALK_MIN 10
#define CTL_WALK_MAX 90
_Static_assert(CTL_F_COUNT <= 32, "CtlTab.set holds a bit per field");
// Brawl's shield on a trigger: 0 (default) shields on a partial press (this app's default, not the game's: divergence
// brawl.input.partial-shield), CLICK only on the trigger's click, as the game does (gcpad_set_brawl_partial_shield).
enum { CTL_BRAWL_SHIELD_PARTIAL = 0, CTL_BRAWL_SHIELD_CLICK = 1 };
// The actions a canonical input maps to (local; the plan's §3 "common actions"). 0: the game layout's own.
enum { CTL_ACT_DEFAULT, CTL_ACT_ATTACK, CTL_ACT_SPECIAL, CTL_ACT_JUMP, CTL_ACT_SHIELD, CTL_ACT_GRAB, CTL_ACT_TAUNT, CTL_ACT_SMASH,
       CTL_ACT_NONE, CTL_ACT_COUNT };

typedef struct CtlTab {
    s16 v[CTL_F_COUNT];   // the values (the All games tab: every field's; a game tab: an overridden field's)
    u32 set;              // a game tab: bit per field it overrides (the All games tab: unused, 0)
} CtlTab;

// A keyboard layout's keys (a controller name's keyboard layout, ctlname.h): an SDL scancode per keyboard action (the app's
// KEY_ACTIONS order: stick left, right, down, up, walk, A, B, jump, shield, grab, C left, right, down, up, START), 0 the half's
// default key. Written as the file's [keys] table when any is set.
#define CTLP_KEYS 15
typedef struct CtlProfile {
    char name[CTLP_NAME_MAX];
    CtlTab tab[CTLP_TABS];
    s16 keys[CTLP_KEYS];
} CtlProfile;

// --- fields ---
const char *ctlp_field_name(CtlField f);          // "buffer", ..., "map_a", ..., "deadzone", "rumble", "light_shield"
s32 ctlp_field_find(const char *name, size_t len); // -1 none
bool ctlp_field_is_sim(CtlField f);
s32 ctlp_field_max(CtlField f);
// A value's text and a text's value (-1 not one of the field's), as sm_inopt_value_name / sm_inopt_parse_value for the sim ones.
const char *ctlp_value_name(CtlField f, s32 v, char *out, size_t n);
s32 ctlp_parse_value(CtlField f, const char *text, size_t len);
// The game a tab name names (-1 none, CTLP_TAB_ALL "all"), and a tab's name.
s32 ctlp_tab_find(const char *name, size_t len);
const char *ctlp_tab_name(s32 tab);

// --- a profile in memory ---
void ctlp_init(CtlProfile *p, const char *name);   // every field the game's default, no overrides
// The value a tab shows: the All games tab's own; a game tab's override, else the All games value (inherited).
s32 ctlp_get(const CtlProfile *p, s32 tab, CtlField f);
// Set a field on a tab (a game tab: an override, even when equal to the All games value). False: out of range.
bool ctlp_set(CtlProfile *p, s32 tab, CtlField f, s32 v);
// The game tab overrides the field (the All games tab: false).
bool ctlp_overridden(const CtlProfile *p, s32 tab, CtlField f);
// "Reset to All games": the game tab no longer overrides the field / any field. On the All games tab: back to the default.
void ctlp_reset(CtlProfile *p, s32 tab, CtlField f);
void ctlp_reset_tab(CtlProfile *p, s32 tab);
// "Copy this game's overrides to another game": the destination tab's overrides become the source's.
void ctlp_copy_overrides(CtlProfile *p, s32 from_tab, s32 to_tab);
// A field resolved for game `mgame` (the plan's §3: the game tab's override, else All games', 0 = the game's default).
s32 ctlp_resolve_field(const CtlProfile *p, s32 mgame, CtlField f);
// The sim options resolved for game `mgame`: what lock-in copies into the player's MatchSlot.
SmInputOpts ctlp_resolve(const CtlProfile *p, s32 mgame);
// Every game's (MGAME_COUNT): what the player's stream stamps (fsession_opts_frame).
void ctlp_resolve_all(const CtlProfile *p, SmInputOpts out[MGAME_COUNT]);

// --- text ---
// Parse a profile file's text into *p (ctlp_init first). 0, or -1 with err naming the line.
int ctlp_parse(CtlProfile *p, const char *text, size_t len, char *err, size_t errlen);
// The file's text (NUL-terminated); returns its length, or the length needed when cap is too small.
size_t ctlp_write(const CtlProfile *p, char *buf, size_t cap);

// --- the store: `dir` is the settings directory (the profiles are under dir/controls/profiles) ---
// Each returns 0, or -1 with err.
int ctlp_load(const char *dir, const char *name, CtlProfile *p, char *err, size_t errlen);   // missing or malformed: -1
int ctlp_save(const char *dir, const CtlProfile *p, char *err, size_t errlen);   // atomic; refuses over a malformed file or
                                                                                   // another profile's file (a name that
                                                                                   // maps to the same file name)
// The profiles' names (the files that parse), sorted; returns their count (at most max). Malformed files are skipped (counted
// in *bad when given).
s32 ctlp_list(const char *dir, char names[][CTLP_NAME_MAX], s32 max, s32 *bad);
int ctlp_create(const char *dir, const char *name, char *err, size_t errlen);   // a new profile of defaults; refuses an existing one
int ctlp_rename(const char *dir, const char *from, const char *to, char *err, size_t errlen);
int ctlp_delete(const char *dir, const char *name, char *err, size_t errlen);   // also a malformed file of that name
int ctlp_copy(const char *dir, const char *from, const char *to, char *err, size_t errlen);
bool ctlp_exists(const char *dir, const char *name);
// A profile file at `path` (the controller names' store, ctlname.h, keeps its own paths). Load: 0 ok, 1 missing, -1 malformed or
// unreadable (err). Save: atomic; 0 or -1 (err).
int ctlp_load_file(const char *path, CtlProfile *p, char *err, size_t errlen);
int ctlp_save_file(const char *path, const CtlProfile *p, char *err, size_t errlen);
// The file a profile name maps to (for messages).
void ctlp_path(const char *dir, const char *name, char *out, size_t n);
// A name the store accepts: 1..CTLP_NAME_MAX-1 bytes, printable, no '"' or '\\', not only spaces.
bool ctlp_name_ok(const char *name);

// --- the default profile per port on this machine (dir/controls/ports.toml) ---
// The port's profile name into out (false: none set, or the file is malformed: err says which when given).
bool ctlp_port_default(const char *dir, s32 port, char *out, size_t n);
int ctlp_set_port_default(const char *dir, s32 port, const char *name, char *err, size_t errlen);   // NULL / "" clears it
// The profile a joined player on `port` uses: its default if set and loadable, else a profile of defaults named "P<port+1>"
// (not saved). Returns false when a default was set but failed to load (err says why; *p is the defaults then).
bool ctlp_for_port(const char *dir, s32 port, CtlProfile *p, char *err, size_t errlen);
// An old setting moving into the profiles, once: set field f on game tab `tab` of the port's default profile when that tab
// does not override it yet (the app's per-player C-stick mode became the SSB64 tab's `cstick`, 2026-12). A port without a
// default gets the profile "P<port+1>" (the name ctlp_for_port gives its defaults; created when missing) as its default.
// 1: set and saved; 0: the tab already overrides the field (nothing written); -1 with err: not a game tab or a value out of
// range, the default profile or the ports file does not load, or a write failed.
int ctlp_port_adopt(const char *dir, s32 port, s32 tab, CtlField f, s32 v, char *err, size_t errlen);
