// labctl.h — lab mode's local state and commit policy (research/ui/modes_and_transitions.md "Balance config and lab mode").
//
// Headless and ImGui-free: the panel (app/labpanel.cpp) drives it, and a test can too. A local surface never writes the
// sim; its only way in is a commit, which this queue hands to the app's sink (netplay_commit for a room, the local
// session's fsession_apply_commits otherwise), one at a time as the session accepts them.
//
// When a slider commits (the user's rule): on release, and also when the held pointer settles (moving under 2 px a frame
// for 150 ms), never per tick during a drag, and not when the value equals the last one committed. Typed entry (the
// slider's text mode) commits when it ends, not while typing.
#pragma once
#include <stdbool.h>

#include "packlib.h"
#include "sm_param.h"

#define LAB_QUEUE 64
#define LAB_SETTLE_PX 2.0f     // pointer movement a frame below which the pointer counts as still
#define LAB_SETTLE_S 0.150     // ... for this long

typedef struct LabCommit {
    u32 key, owner;
    f32 value;
} LabCommit;

// One slider's state between frames.
typedef struct LabSlider {
    f32 sent;           // the last value committed, or the value shown before the first edit
    bool has_sent;
    bool was_active;
    f32 last_px;        // the pointer's x last frame
    double still_since; // when the pointer last moved at least LAB_SETTLE_PX
} LabSlider;

// Call once per frame for a slider showing `value`, `active` while the user holds it (dragging or typing), `typing` while it
// is in text mode, `pointer_px` the pointer's x. True when a commit of `value` is due now (the caller queues it).
bool lab_slider_step(LabSlider *s, bool active, bool typing, f32 value, f32 pointer_px, double now);

// The slider range for a Melee attribute: around its shipped value. A float runs from 0 (or three times a negative value) to three times
// the shipped value (at least 1 wide, so a value of 0 can still be raised); a count from 0 to twice its shipped value (at least 4, at most
// the sim's 16 for max_jumps). The sim's own bounds (melee_tune.c) are the floor under a malformed commit; this is the panel's.
void lab_attr_range(f32 shipped, bool is_count, f32 *lo, f32 *hi);

// The slider range for an integer move argument (a hitbox's damage, angle, knockback...), around its shipped value, within the
// argument's own bit-field limits [floor_lo, floor_hi]: an unsigned one from 0 to three times the shipped value (at least 20), a
// signed one the shipped value plus or minus twice its size (at least 128).
void lab_int_range(s32 shipped, s32 floor_lo, s32 floor_hi, s32 *lo, s32 *hi);

// --- the Recent tab: parameters the sim read lately (sm_param.h's recorder) ---
// What a recorded parameter is, for the list: its name ("melee.attr.walk_max_vel", "xg.hit.kb_mul", a Brawl IC-Basic or move
// event's), its owner as text ("fox", "melee>brawl", "" for common), and, when lab mode can commit it, the commit's key and
// owner (an engine registry parameter, or a key space a game registered: Melee's attributes and hitbox arguments). Returns
// true when it can be edited; false for one with no commit path yet (Brawl's, a Melee field the sim refuses edits for).
bool lab_recent_describe(SmParamId id, char *name, size_t namelen, char *owner, size_t ownerlen, u32 *key, u32 *commit_owner);
#define LAB_RECENT_MAX 512   // rows the Recent tab lists (the newest)

#define LAB_MMOVE_BOXES 16
#define LAB_MMOVE_SLIDERS (LAB_MMOVE_BOXES * 10)
#define LAB_MATTR_FIELDS 128   // room for the attribute browser's per-field slider state

typedef struct LabCtl {
    // the Packs tab (labpanel.cpp): the app sets `packs` and `in_room` each frame and takes `next_pack` when `next_pack_set`
    PackStore *packs;           // this machine's packs (not owned)
    bool in_room;               // a room is playing: its pack is the host's, fixed for the room (the next one may be chosen)
    u64 next_pack;              // the pack the next local match or hosted room plays (0 none), chosen in the tab
    bool next_pack_set;         // the tab changed it: the app reads next_pack and clears this
    char save_name[64];         // the name field of "save this match's edits as a pack"
    char save_note[200];        // what the last save said
    bool show;                  // the panel is up (the pause menu's LAB MODE row, ui/pausemenu.h; it stays up after resuming)
    char open_tab[24];          // --lab-tab: the tab to select the first time the panel draws (its title); cleared once taken
    bool can_edit;              // the app's word each frame: a playing room or local match, not a spectator
    LabCommit q[LAB_QUEUE];
    s32 nq;
    LabSlider slider[SM_P_COUNT];
    // the Melee attribute browser: the fighter shown (its kind + 1; 0 none) and its fields' slider states (reset when it changes)
    s32 mattr_sel;
    LabSlider mattr[LAB_MATTR_FIELDS];
    char mattr_filter[48];
    // the Melee move browser: the fighter (kind + 1; 0 none), the action shown (-1 none), the filter, the sliders' states
    s32 mmove_sel, mmove_action;
    char mmove_filter[48];
    LabSlider mmove[LAB_MMOVE_SLIDERS];
    // the Recent tab (the grouped chart, labchart.h): the player filter (0 all, else player + 1), a text filter, the flat list
    // instead of the groups, the note the log button left, the row picked for editing (its id; 0 none) and its slider; the match
    // the recorder's contents belong to (cleared when it changes)
    s32 recent_player;
    char recent_filter[48];
    bool recent_flat;
    bool recent_expand_all;   // every group open (else the newest group per player opens and the one before it closes)
    s32 recent_newest[SM_PARAM_PLAYERS];   // (the panel's: each player's newest group last frame, def + 1)
    char recent_note[200];
    SmParamId recent_sel;
    LabSlider recent_slider;
    f32 recent_edit;
    u64 recent_match;
    u32 recent_tick;
} LabCtl;

// Queue a commit; false when the queue is full. A later commit to the same (key, owner) replaces one still waiting.
bool lab_push(LabCtl *l, u32 key, u32 owner, f32 value);
// Hand the queued commits to `sink` in order until it refuses one (the session takes one at a time: it stays queued for the
// next frame). Returns how many were taken.
typedef bool (*LabSink)(void *user, u32 key, u32 owner, f32 value);
s32 lab_drain(LabCtl *l, LabSink sink, void *user);

// Save a match's edits over the pack it played with as a new pack in the user's folder: `base` (NULL: none) with every entry of
// `edits` set, named `name` (a name the pack list shows; also its file name's stem). Returns false with *note saying why (nothing
// to save, a name that is empty, a folder that cannot be written); true with the path written (or the identical pack already
// there) in *note.
bool lab_save_pack(PackStore *store, const SmPack *base, const ParamState *edits, const char *name, char *note, size_t notelen, u64 *hash_out);
// (hash_out, when not NULL, gets the saved pack's hash: the panel selects it for the next game.)
