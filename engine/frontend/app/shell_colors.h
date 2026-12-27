// shell_colors.h — the shell's palette as floats (RGBA 0..1), so a tool can edit it live (the mockup's debug UI) and save it.
// shell.c reads these every frame; shell_colors_default() is the look it shipped with.
#pragma once
#include "sm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ShellColors {
    f32 btn[4], btn_focus[4], btn_off[4];     // a button's fill: normal, focused, disabled
    f32 stroke[4], stroke_focus[4];           // the frame round buttons and panels; the focused / accent one (also the accent text)
    f32 text[4], dim[4], faint[4];            // label colours: normal, secondary, disabled
    f32 panel[4];                             // a panel's fill
} ShellColors;

// A button as the shell drew it this frame, for a renderer that draws the outlines itself (UI units, 320x180).
typedef struct ShellWisp { f32 x, y, w, h; s32 state; u32 id; } ShellWisp;   // state: 0 normal, 1 focused, 2 disabled

void shell_colors_default(ShellColors *c);
ShellColors *shell_colors(void);   // the live palette shell.c draws with

#ifdef __cplusplus
}
#endif
