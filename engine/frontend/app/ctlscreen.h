// ctlscreen.h — the controls screen and the controller names' editing (research/ui/controls_plan.md §5; FRONTEND §3.10 "The
// controls screen", "Controller names").
//
// A shell screen (shell.h SHELL_CONTROLS) on the shell's widgets (shellw.h), reached from the controller page (shell.c
// device_page: a name and three controller types; its GAMECUBE and GENERIC go straight here, KEYBOARD through the keyboard page)
// and the command line's --shell-screen controls. It edits ONE LAYOUT: a controller name's layout for one controller type
// (ctlname.h), both picked on the page before (no device on the command line: the first name's GameCube layout):
//   - six tabs, ALL GAMES first, then SSB64, MELEE, BRAWL, SMASH 4, ULTIMATE (a pad's shoulders, Q / E, Page Up / Down);
//   - on each, the controller picture with each button's action (remappable), then the tab's options from ctltable.h grouped
//     BUTTONS (local: applied before the wire, ctlmap.h) and GAMEPLAY (synced; "set by room" when a room's rule decides it);
//   - on a game tab, every inherited value greyed ("from All games") and every override highlighted with its reset (the row's
//     x, Delete, a pad's west button), "copy this game's overrides to another game" and "reset the tab to All games".
// A named layout's change is saved at once (ctln_save, atomic) and the app re-reads the devices' layouts (ctlscreen_take_changed,
// input_layouts_reload). An UNNAMED position's changes are kept here until the player names them: leaving a page that edits the
// layout (this screen's or the keyboard page's BACK, B, Esc) with unsaved changes opens the name entry instead, and a second close
// discards them.
//
// The widgets (tabs, the controller picture, an option row) take the profile and tab as arguments, so the room's input-rules
// page can draw them too.
#pragma once
#include "ctlname.h"
#include "ctltable.h"
#include "shell.h"
#include "sm_inopts.h"
#include "ui/ui.h"

// --- the edit session: one position's (or no device's) layout, shared by the device page and the controls screen ----------------
// Begin on `pos` (CPOS_NONE: no device) for its type: the name on it (none: an unnamed layout of defaults). A session already on
// that position is kept (its unsaved changes too).
void ctledit_begin(Shell *sh, CtlPos pos, CtlDevType type);
bool ctledit_on(CtlPos pos);
CtlProfile *ctledit_layout(void);   // the layout being edited
const char *ctledit_name(void);     // its name ("" unnamed)
CtlDevType ctledit_type(void);      // its controller type
// The layout changed: a named one is saved now; an unnamed one is kept until named (or discarded).
void ctledit_touch(Shell *sh);
// May the session's page be left now? True when there is nothing unsaved (or on the second close: the changes are discarded). The
// first close with unsaved, unnamed changes opens the name entry ("NAME THEM TO KEEP THEM") and returns false.
bool ctledit_leave(Shell *sh);
// Open the name entry: a new name for the position, starting from the layouts it plays with now (the popup's "+", NEW).
void ctledit_new_name(Shell *sh);
// Open DELETE's confirmation for the session's name (nothing when unnamed).
void ctledit_delete(Shell *sh);
// The name entry or DELETE's confirmation over the page, when open: 0 not open (the page draws as usual), 1 open (the page draws
// nothing else this frame), 2 it just closed a leave (named, or the second close discarded): the page leaves now.
s32 ctledit_modal(Shell *sh, UiDrawList *dl);
// Put `name` on `pos` (NULL or "": unset it): saved in the settings, the devices re-read, a session on that position reloaded.
void ctlnames_assign(Shell *sh, CtlPos pos, const char *name);
// The names on this machine (sorted), re-read when stale; returns the count.
s32 ctlnames_list(Shell *sh, char names[][CTLN_LEN], s32 max);

// --- the screen --------------------------------------------------------------------------------------------------------------
// Open the screen on the edit session (begun by the controller page or the keyboard page), back to that page. With no session
// (the command line): no device, the first name's GameCube layout, back to HOME.
void ctlscreen_open(Shell *sh);
// The shell's page: draws and handles input; true when left (BACK, B, Esc).
bool ctlscreen_page(Shell *sh, UiDrawList *dl, const f32 vis[4]);
// The screen to go back to (HOME, or the controller page or keyboard page it was opened from).
ShellScreen ctlscreen_return_screen(void);
// A name, a layout or a position's name changed since the last call (the app re-reads the devices' layouts).
bool ctlscreen_take_changed(void);
// The tab shown (CTLP_TAB_*): screenshots open a tab directly.
void ctlscreen_set_tab(s32 tab);
// A room's rules over the sim options: the rows they decide show "set by room" and can't be changed. NULL: none (the main menu).
void ctlscreen_set_room_rule(const SmInputRule *r);

// --- reusable widgets --------------------------------------------------------------------------------------------------------
// The tab strip across r; true when *tab changed (a click, A on a tab, or the shell's page step).
bool ctlw_tabs(Shell *sh, UiDrawList *dl, UiRect r, s32 *tab);
// The controller picture of `tab` in r, each button a focus stop that steps its action; true when the profile changed.
bool ctlw_pad(Shell *sh, UiDrawList *dl, UiRect r, CtlProfile *p, s32 tab);
// One option row (label, value, inherited / overridden / set by room) in r; true when the profile changed.
bool ctlw_option(Shell *sh, UiDrawList *dl, UiRect r, CtlProfile *p, s32 tab, const CtltRow *row, const SmInputRule *room);
