// labchart.h — lab mode's grouped "recently used" chart (research/ui/modes_and_transitions.md "Action groups").
//
// The chart lists what each player's fighter has done this match, one group per move, newest first, and under each group the
// parameters that move uses: they are listed when the fighter ENTERS one of the move's actions, before the sim has read each
// one, so they can be edited right away. A parameter the sim read that no listed group holds goes under that player's
// "Other (not grouped)" section, with the actions it was read in, so nothing read is hidden. Nothing expires: a group stays
// (dimmed when stale) until the recorder is cleared (the panel's Clear button, a new match).
//
// The groups are data: a table per game (data/lab/groups_<game>.toml, parsed by lab_groups_parse). A group names the states
// that trigger it (the game's state names: "KneeBend", "AttackS4S"), the attribute fields and special-attribute fields it
// uses, and whether the hitbox arguments of its states' subactions belong to it (the default). A group with `fighter = "fox"`
// is that fighter's and wins over a common one for the same state, which is how specials and a fighter's own versions of
// common moves are written. Reusable lists (`[set.<name>]`, pulled in with `include`) keep shared physics in one place.
// File format (a small TOML subset; unknown keys are errors, arrays may span lines):
//
//   [label]                       short names for fields (an attribute's or a special attribute's bare field name)
//   jump_v_initial_velocity = "Full hop speed"
//   [set.air_drift]               a reusable list
//   attrs = ["air_drift_stick_mul", "aerial_drift_base", "air_drift_max"]
//   [[group]]
//   name = "Jump (ground)"
//   states = ["KneeBend", "JumpF", "JumpB"]
//   attrs = ["jump_startup_time", "jump_v_initial_velocity"]
//   include = ["air_drift"]
//   ext = []                      special attributes (the fighter's ext_attr field names)
//   hitboxes = true               the states' subactions' hitbox arguments (default true)
//   quiet = true                  (optional) an idle state's group (standing): listed, but the panel does not open it as the newest
//   fighter = "fox"               (optional) only this fighter's
//   ref = "ftCo_KneeBend_Anim"    (optional) where in the decomp the reads come from; not used by the code
//
// Headless and ImGui-free: the panel (app/labpanel.cpp) draws a LabChart, frontend_labgroups builds one on the real data.
// Presentation only: it reads the recorder (sm_param.h) and the World, never writes either.
#pragma once
#include <stdbool.h>
#include <stdio.h>

#include "sm_pack.h"
#include "sm_param.h"
#include "sm_world.h"

#define LAB_GROUPS_MAX 256
#define LAB_GROUP_STATES 24
#define LAB_GROUP_FIELDS 40
#define LAB_LABELS_MAX 512

typedef struct LabGroupDef {
    char name[48];
    char fighter[24];                          // "" = every fighter
    char ref[160];
    char states[LAB_GROUP_STATES][32];
    char attrs[LAB_GROUP_FIELDS][48];
    char ext[LAB_GROUP_FIELDS][64];
    char include[8][32];                       // (resolved into attrs / ext when the file is parsed)
    u8 nstates, nattrs, next, ninclude;
    u8 nattrs_own;                             // attrs[0..nattrs_own) are the group's own, the rest came from its includes
    bool hitboxes;
    bool quiet;                                // an idle state's group: listed, but the panel's follow mode does not open it
} LabGroupDef;

typedef struct LabGroups {
    u32 n;
    LabGroupDef g[LAB_GROUPS_MAX];
    u32 nlabels;
    struct { char field[64], text[48]; } label[LAB_LABELS_MAX];
} LabGroups;

// Parse a group table (the format above). 0 on success; -1 with a message ("line N: ...") in err.
int lab_groups_parse(LabGroups *g, const char *text, char *err, size_t errlen);
int lab_groups_load(LabGroups *g, const char *path, char *err, size_t errlen);
// The group a fighter's state belongs to: the fighter's own first, then a common one. -1: none.
s32 lab_groups_find(const LabGroups *g, const char *fighter, const char *state);
// A field's short label, or NULL.
const char *lab_groups_label(const LabGroups *g, const char *field);

// --- the chart ---------------------------------------------------------------------------------------------------------
enum { LAB_ROW_ATTR, LAB_ROW_EXT, LAB_ROW_HITBOX, LAB_ROW_OTHER };
enum { LAB_DEF_OTHER = -1, LAB_DEF_SHARED = -2 };   // LabChartGroup.def for a player's "Other" and for reads with no player

typedef struct LabChartRow {
    SmParamId id;
    u32 key, cowner;      // the commit's key and owner when editable (lab_recent_describe)
    bool editable;
    bool read;            // the sim has read it this match (else it is pre-listed: value is the current one)
    u8 kind;              // LAB_ROW_*
    u8 hb;                // a hitbox row's hitbox slot
    f32 value;            // the value last read, or (not read yet) the current one
    f32 shipped;          // the game's own value (NaN when unknown)
    u32 last_tick, ticks; // the newest tick read on, and the distinct ticks (0 when not read)
    char label[64];       // short, human: "Full hop speed", "damage"
    char name[96];        // the raw key: "melee.attr.jump_v_initial_velocity"
    char sub[48];         // a hitbox row's subaction ("AttackS4S"); an Other row's "read in" action list
    char by[8];           // "edit", "pack" or ""
} LabChartRow;

typedef struct LabChartGroup {
    s32 def;              // index into LabGroups.g, or LAB_DEF_OTHER / LAB_DEF_SHARED
    u32 player;           // 0-based port (LAB_DEF_SHARED: SM_PARAM_PLAYERS)
    u32 owner;            // the fighter's kind
    u32 last_tick;        // the newest tick one of its states was entered (Other: the newest read)
    u32 count;            // entries of its states
    char title[64];       // "Jump (ground)"
    char fighter[24];     // "fox"
    char via[32];         // the state that triggered it last ("KneeBend")
    u32 row0, nrows;
} LabChartGroup;

#define LAB_CHART_GROUPS 512
#define LAB_CHART_ROWS 8192
typedef struct LabChart {
    u32 ngroups, nrows;
    u32 now;              // the world tick it was built on
    LabChartGroup groups[LAB_CHART_GROUPS];
    LabChartRow rows[LAB_CHART_ROWS];
} LabChart;

// Build the chart from the recorder and the World (Melee fighters get groups; every other read lands in an Other section).
// Ordered by player; within a player the groups newest-triggered first, then the player's Other; the shared section last. `pack` (may be NULL) for the rows' "pack" state.
void lab_chart_build(LabChart *c, const LabGroups *g, const World *w, const SmPack *pack);
// Whether `id` is one of the parameters of the group `state` belongs to, for player's fighter (the strict per-action test the
// sweep and the log use).
bool lab_chart_in_group(LabChart *c, const LabGroups *g, const World *w, u32 player, const char *state, SmParamId id);
// The same for one recorded read (a (parameter, context) pair): in the group of the action it was read in, or of an action the
// player entered on the tick of that read (a state's entry code runs while the fighter is still in the state it leaves).
bool lab_chart_read_grouped(LabChart *c, const LabGroups *g, const World *w, const SmParamSeen *sp);
// The developer's log: for each player's fighter and action, the parameters read in it that its group does not hold (or every
// read, for an action with no group), as TOML-ish lines a group table can take in. Returns the number of lines written.
u32 labchart_write_log(FILE *f, LabChart *c, const LabGroups *g, const World *w);
