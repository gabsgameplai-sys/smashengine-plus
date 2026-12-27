// shellw.h — the shell's widgets for pages that live in their own files (the controls screen, ctlscreen.h; the select screen's
// room input-rules page reuses them). The same immediate-mode widgets, palette, fonts and focus stops as shell.c's own pages
// (shell.h: every clickable thing is a focus stop; up / down move, left / right change a value, A / Enter activate).
//
// Labelled stops: the widgets record each stop's label for the frame, so a script can find a stop by what it says
// (shell_drive: the headless UI driver of tests and screenshots, `--shell-nav`).
#pragma once
#include "shell.h"
#include "uidl.h"
#include "ui/ui.h"

// The palette (shell_colors.h, live) as packed colours.
enum { SHW_PANEL, SHW_FRAME, SHW_BTN, SHW_BTN_FOCUS, SHW_BTN_OFF, SHW_TEXT, SHW_DIM, SHW_FAINT, SHW_ACCENT, SHW_GOOD, SHW_BAD };
u32 shw_col(s32 which);

// Text: body face (fitted to a width: the height shrinks to fit), heading face, and their widths at height h.
void shw_sub(UiDrawList *dl, f32 x, f32 y, f32 h, u32 col, const char *s);   // the subheading face (section headers, tab labels)
f32 shw_sub_w(const char *s, f32 h);
void shw_text(UiDrawList *dl, f32 x, f32 y, f32 h, u32 col, const char *s);
void shw_text_fit(UiDrawList *dl, f32 x, f32 y, f32 w, f32 h_max, u32 col, const char *s);
void shw_title(UiDrawList *dl, f32 x, f32 y, f32 h, u32 col, const char *s);
f32 shw_text_w(const char *s, f32 h);
f32 shw_title_w(const char *s, f32 h);
void shw_frame(UiDrawList *dl, UiRect r, u32 fill, u32 border);

// A focus stop with a label (for the driver); its id. Focused: shows and acts as focused this frame.
s32 shw_stop(Shell *sh, UiRect r, const char *label);
bool shw_focused(const Shell *sh, s32 id);
bool shw_hovered(const Shell *sh, UiRect r);
// This frame's click on r (the mouse released over it).
bool shw_clicked(const Shell *sh, UiRect r);
// A button (clicked, or A / Enter while focused).
bool shw_button(Shell *sh, UiDrawList *dl, UiRect r, const char *label, bool enabled);
// A label / value row: -1 / +1 when stepped (left / right while focused; a click or A is +1).
s32 shw_cycler(Shell *sh, UiDrawList *dl, UiRect r, const char *label, const char *value);
// A one-line text field (a click or A starts typing, Enter ends).
void shw_textfield(Shell *sh, UiDrawList *dl, UiRect r, const char *label, char *buf, size_t cap);
// ... its text shown as stars (a password)
void shw_password(Shell *sh, UiDrawList *dl, UiRect r, const char *label, char *buf, size_t cap);
// The room's first theme (the host's pick): a cycler over this machine's themes, kept in LocalSettings.theme.
void shw_theme_cycler(Shell *sh, const ShellSession *ss, UiDrawList *dl, UiRect r);
// Lines of at most w units from s, broken at spaces, up to `max` of them.
void shw_wrapped(UiDrawList *dl, f32 x, f32 y, f32 w, f32 h, u32 col, const char *s, s32 max);
// Line art (ctrl_art.h) fitted into r; returns the scale and origin so a caller can place labels on it.
typedef struct ShwArt { f32 sc, ox, oy; } ShwArt;
ShwArt shw_art_gc(UiDrawList *dl, UiRect r, u32 col);
