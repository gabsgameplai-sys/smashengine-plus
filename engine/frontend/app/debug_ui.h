// debug_ui.h — the UI theme panel (flag.h's parameters, fonts, palette, Save / Reload) for imgui_ui.cpp's frame (F3).
#pragma once
#include <SDL3/SDL.h>
#include "fakedev.h"
#include "sm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

// Set the faces to the fonts a loaded save names (call once the UI text is installed).
void debug_ui_apply_saved_fonts(void);
// Build the window (inside an ImGui frame). *open is its close box.
// `themes`/`nthemes`: this machine's theme names; `theme` (size theme_n) the room's first theme's name, edited by the dropdown
// (true from the call that changed it: the caller saves the settings).
// `games` (bit per ManifestGame): the "loaded games" checkboxes, the room's games narrowed to these (the caller rebuilds the room).
bool debug_ui_panel(bool *open, bool *hide_shell, bool *show_panels, FakeDevices *fake, FakeNowPlaying *np,
                    const char *const *themes, s32 nthemes, char *theme, size_t theme_n, u32 *games);

#ifdef __cplusplus
}
#endif
