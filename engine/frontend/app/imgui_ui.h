// imgui_ui.h — the developer inspector (Dear ImGui, F3). A local surface: it reads the FSession
// and never writes it (slosh src/imgui_ui.c). Its only outputs are local debug controls: pause,
// single-step and the step rate. Built only when SM_IMGUI is defined; otherwise these are no-ops.
#pragma once
#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "fsession.h"
#include "gfx.h"
#include "labctl.h"

typedef struct InspectorCtl {
    bool show;
    bool paused;         // local debug pause: the session does not step
    s32 step;            // ticks to advance while paused (F6 / the Step button)
    s32 speed_percent;   // tick rate scale for slow motion (100 = 60 Hz)
    bool css_panel;      // the character select view's developer panel (app/css/cssui.cpp)
    bool hide_shell;     // the UI theme panel's "hide menu": the backgrounds alone
    bool skin_studio;    // the "Skin studio" button was pressed (the app opens it: studio.h)
    // The focus camera (local, debug): a perspective camera on one player's fighter, orbiting it, to
    // look at a model from any side. Longitude turns round the fighter (0: from the front, the game's
    // usual side), latitude raises the eye (-89..89 degrees). Distance and height are in the fighter's
    // heights (its collision diamond's top), so they mean the same in every game.
    bool focus_cam;
    s32 focus_port;      // 0..3
    f32 focus_lon, focus_lat, focus_dist, focus_height, focus_fov;
    LabCtl lab;          // the lab mode panel's state and its queued commits (labpanel.h); the app drains it
} InspectorCtl;

// The renderer backend follows the gfx backend: imgui_impl_opengl3 on gl, imgui_impl_sdlgpu3 (colour-only pass over the screen)
// on gpu. `gfx` is the device the app drew with.
bool imgui_ui_init(SDL_Window *win, GfxDevice *gfx);
void imgui_ui_shutdown(void);
void imgui_ui_event(const SDL_Event *ev);
bool imgui_ui_wants_keyboard(void);
bool imgui_ui_wants_text(void);   // a text field is being typed in (F3 still toggles the windows with any other widget active)
bool imgui_ui_wants_mouse(void);
// The OS cursor hidden by the app (mouse idle): ImGui's backend leaves the cursor alone meanwhile (else it shows it again).
void imgui_ui_cursor_hidden(bool hidden);
// Build and draw the panel over the current frame (s NULL: no session: the studios, and the UI theme panel while ctl->show).
// `shell` is the app's shell, for the UI theme panel's devices / now-playing overrides.
struct Shell;
void imgui_ui_frame(const FSession *s, const PadFrame *last_input, InspectorCtl *ctl, struct Shell *shell);

#ifdef __cplusplus
}
#endif
