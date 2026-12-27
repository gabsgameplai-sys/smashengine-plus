// pausemenu.h — the match's pause menu (FRONTEND §3.10 "The pause menu"): a synced surface like the character select.
//
// START pauses the match for everyone on the same tick (fsession.c pause_step); the player who paused (MenuState.pause_owner)
// drives the menu. Its rows: RESUME, LAB MODE, QUIT TO CHARACTER SELECT. The D-pad's up / down move the highlighted row
// (MenuState.pause_row), A takes it; START or B resume and Z quits from any row, as before the rows existed. The stick, the
// C-stick, L / R and X / Y drive the pause camera (pausecam.h), as in the games, so the panel sits low on the left with the
// camera's controls under its own.
//
// LAB MODE is local UI (research/ui/modes_and_transitions.md "Lab mode"): the lab panel shows or hides on the machine whose player
// took the row, and stays up after resuming. The menu can't do that itself (nothing local happens inside the tick), so taking
// the row only counts (MenuState.pause_lab, and pause_lab_by: the stream that took it); the app compares the count each frame
// and toggles its panel when the stream is one of its own. Its ON / OFF is the app's (FSession.lab_shown, presentation only).
//
// The mouse is the app's too (it is not in the input stream): it hit-tests the rows with pausemenu_row_at, shows its hover
// through FSession.pause_hover (presentation only), toggles the lab panel at once on a click on LAB MODE, and turns a click on
// RESUME or QUIT into the owner's START or Z on the next tick when the owner plays on this machine.
//
// Lab mode is a developer build's (FRONTEND "Developer tools and the release build"): a build without SM_DEV_TOOLS leaves LAB MODE
// out of a local match's menu (the rows close up: RESUME, QUIT). A room keeps the row in every build, as the rows are synced state and a room may join builds of
// both kinds; a build without lab mode shows it there as N/A, and taking it opens nothing on that machine.
#pragma once
#include "ui.h"

enum { PAUSE_ROW_RESUME, PAUSE_ROW_LAB, PAUSE_ROW_QUIT, PAUSE_ROWS, PAUSE_ROW_MASK = 0x7F };
typedef enum { PAUSE_STAY, PAUSE_RESUME, PAUSE_QUIT } PauseOutcome;

// Whether the menu has its LAB MODE row: always in a developer build; in a build without SM_DEV_TOOLS only in a room (room:
// FSession.networked, the same on every peer).
static inline bool pausemenu_has_lab(bool room)
{
#if defined(SM_DEV_TOOLS) && SM_DEV_TOOLS
    (void)room;
    return true;
#else
    return room;
#endif
}

// The menu as the pause opens: the first row highlighted.
void pausemenu_open(MenuState *m);
// One tick of the owner's input (its frame and its press edges, ui_pressed): moves the row, counts a LAB MODE, and says
// whether the match resumes or quits. lab: the menu has its LAB MODE row (pausemenu_has_lab); without it the D-pad passes it.
PauseOutcome pausemenu_step(MenuState *m, const PadFrame *owner, u16 pressed, bool lab);
// The menu over the paused match. lab_on: the lab panel's state on this machine; hover: the row under this machine's mouse
// (-1 none). Both presentation only. pan: the camera's controls line names the C-stick's pan (the stage's game has it).
// lab: as pausemenu_step's.
void pausemenu_draw(const MenuState *m, UiDrawList *dl, bool lab_on, s32 hover, bool pan, bool lab);
// A row's rectangle in UI units (empty for LAB MODE without its row), and the row at a point (-1 none).
UiRect pausemenu_row_rect(s32 row, bool lab);
s32 pausemenu_row_at(f32 x, f32 y, bool lab);
