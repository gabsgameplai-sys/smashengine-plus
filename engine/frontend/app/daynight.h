// daynight.h — HOME's day and night buttons, the room's theme rotation under them, and the first night's popup (research/ui/ship_plan.md
// "Day and night mode"; FRONTEND §3.10 "Day and night").
//
// Top right of HOME: two buttons, DAY (the sun) and NIGHT (the moon), each setting the mode (before a session the setting
// LocalSettings.night; a local session or a room's host asks for it, SHELL_ACT_NIGHT; a room's guests and spectators see the room's,
// dimmed). Under them the room's themes like a music player's playlist: SHUFFLE (a random theme at each match's end,
// none again until every ticked one has played) or REPEAT (the default since 2026-12-20: the room stays on its theme), the rows
// in this machine's list order in a session too (main.c rotation_view maps them to the content's themes), and a tick box per theme on the row's
// right margin (a click target and pad stop of its own) for whether the shuffle may draw it. Picking a row (click, or A on it)
// makes its theme the current one, ringed in a light outline: before a session LocalSettings.theme (the room's first theme, as
// HOME's THEME cycler keeps it); in a local session or as a room's host the room's theme now, for every peer (SHELL_ACT_THEME:
// a PAD_SYS_THEME frame, party_theme_select; from LOADING to the match's end held to the results, FRONTEND §5.22); a guest's rows are read-only. Night-only themes (theme.toml `night_only`) are listed only at night; themes whose `requires` aren't met are
// never listed (the content leaves them out). The ticks and the mode are this machine's settings (LocalSettings.theme_off,
// theme_repeat); as a room's host the app stamps them for every peer (PAD_SYS_THEMES, party_rot_*), so the pick is the room's.
//
// The first time NIGHT is picked (LocalSettings.night_warned, kept in the settings file) a popup says night mode turns on memey
// features and music that can get a stream copyright-struck, and points at HOME's MUSIC volume slider. It holds HOME's input until
// it is closed (A, B or OK). In debug mode (Shell.debug, $SM_SHELL_DEBUG=1) it opens every time NIGHT is picked and night_warned
// is left as it was.
#pragma once
#include "shell.h"
#include "uidl.h"

// The buttons and the list; SHELL_ACT_NIGHT (Shell.night_to) when a session's day / night is asked for, SHELL_ACT_THEME
// (Shell.theme_to) when a session's theme is picked, else SHELL_ACT_NONE.
ShellAction daynight_panel(Shell *sh, const ShellSession *ss, UiDrawList *dl);
// The popup: open, holding HOME's input (call daynight_hold before HOME's widgets and daynight_popup after them).
static inline bool daynight_popup_open(const Shell *sh) { return sh->night_popup; }
typedef struct DaynightHeld { bool mouse_moved, clicked, accept, back, enter, alt, wheel_up, wheel_down, mouse_down; s32 nav_dy, nav_dx, page, key; } DaynightHeld;
void daynight_hold(Shell *sh, DaynightHeld *h);
void daynight_popup(Shell *sh, const DaynightHeld *h, UiDrawList *dl);
// NIGHT was picked: true the first time for this user (the popup opens; LocalSettings.night_warned is set and saved).
bool daynight_first_night(LocalSettings *ls);
