// labpanel.h — the lab mode panel (Dear ImGui): sliders for the engine's tunable parameters and the list of what has been
// changed in this match. A local surface: it reads the FSession and never writes it; its only output is commits, queued in
// the LabCtl (labctl.h) for the app to hand to the session. Built with SM_IMGUI; otherwise this is a no-op.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

#include "fsession.h"
#include "labctl.h"

// Build the window inside an ImGui frame when lab->show. `s` may be NULL (no session): the window then says so.
void labpanel_frame(LabCtl *lab, const FSession *s);
// Open the tab whose title starts with `name` (case-insensitive) on the next frame (screenshots: --lab-tab). NULL / unknown: the first.
void labpanel_select_tab(const char *name);

#ifdef __cplusplus
}
#endif
