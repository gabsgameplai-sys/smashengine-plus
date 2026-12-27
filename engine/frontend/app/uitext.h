// uitext.h — TrueType type for the shell's draw-list text (FRONTEND §3.10 "Shell type"): installs ui_render's text
// hook on top of css/text.c (the select screen's atlas), so UI_CMD_TEXT with a UI_FACE_* draws in Orbitron (the body),
// Michroma or Rajdhani Bold (the fighters' names) and interleaves with the list's rects, borders and images. Local surfaces only.
#pragma once
#include "sm_types.h"

// After ui_render_init and a GL context: loads data/fonts. False (and no hook) when a font is missing, so the
// stroke font stays exactly as before.
bool uitext_install(void);
