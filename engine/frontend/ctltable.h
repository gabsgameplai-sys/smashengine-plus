// ctltable.h — what the controls screen shows per tab (research/ui/controls_plan.md §3, §4, §5): one table, SDL-free.
//
// The screen (app/ctlscreen.h) and the select screen's room input-rules page read their rows from here, so the options read like
// the plan: per tab (All games, then SSB64, Melee, Brawl, Smash 4, Ultimate) the controller's buttons, then the options grouped
// as BUTTONS (local: applied before the wire, ctlmap.h) and GAMEPLAY (synced: SmInputOpts in the player's match slot), each with
// its label, the values it offers in that game, a word for each value and what the game's own default is.
//
// An option shows here whether or not its game agent has built it yet: its value is stored in the profile and takes effect when
// the game module reads it (sm_entity_input_opts). The table only says what is offered; ctlprofile.h stores and resolves it.
#pragma once
#include "ctlprofile.h"

// The buttons the controller picture shows, in drawing order: each is a CTL_F_MAP_* field (the C-stick last, CTL_F_MAP_CSTICK,
// is drawn but not remapped here: what it does is the GAMEPLAY option C-STICK, a sim option).
#define CTLT_BUTTONS 11
extern const CtlField kCtltButtons[CTLT_BUTTONS];
// A canonical button's short name on the picture ("A", "B", "X", "Y", "Z", "L", "R", "D-UP", ...).
const char *ctlt_button_name(CtlField f);

typedef enum CtltGroup { CTLT_GROUP_BUTTONS, CTLT_GROUP_GAMEPLAY } CtltGroup;

#define CTLT_MAX_VALUES 32
typedef struct CtltRow {
    CtlField field;
    CtltGroup group;
    const char *label;          // "TAP JUMP"
    const char *game_default;   // the game's own value in words ("ON", "NO HOLD", "10 FRAMES"); the All games tab: "EACH GAME'S"
    const char *note;           // one short line under the row while it has the focus (NULL none)
} CtltRow;

// The rows of a tab (CTLP_TAB_ALL or CTLP_TAB_GAME(mgame)), in screen order: the BUTTONS group first. Returns the count.
s32 ctlt_rows(s32 tab, const CtltRow **out);
// The row for `field` on `tab`, NULL when the tab does not show it.
const CtltRow *ctlt_row(s32 tab, CtlField field);
// The values a field offers on a tab, in cycling order (the first is always 0, the game's default). Returns the count.
s32 ctlt_values(s32 tab, CtlField field, s32 out[CTLT_MAX_VALUES]);
// The next offered value from `v` in direction `dir` (+1 / -1), wrapping; a value not offered goes to the first.
s32 ctlt_step(s32 tab, CtlField field, s32 v, s32 dir);
// A value in words for the screen ("GAME DEFAULT (NO HOLD)", "ON", "3 FRAMES", "ATTACK", "SMASH"...).
const char *ctlt_value_text(s32 tab, CtlField field, s32 v, char *out, size_t n);
// What a button does at its default (0) on a tab: the game layout's own action ("ATTACK", "SHIELD", "TAUNT", "NOTHING").
const char *ctlt_button_default(s32 tab, CtlField f);
// A tab's title ("ALL GAMES", "SSB64", "MELEE", "BRAWL", "SMASH 4", "ULTIMATE").
const char *ctlt_tab_title(s32 tab);
