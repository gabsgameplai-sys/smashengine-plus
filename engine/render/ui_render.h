// ui_render.h — rasterizes a UI draw list (uidl.h): filled rects, borders, lines and text in a
// built-in stroke font (ported from slosh src/ui_render.c). Render-side only.
//
// The 320x180 UI space is fitted to the window like the world camera: centred, with the short
// axis growing to the window's aspect, so the 16:9 box is never distorted.
#pragma once
#include "uidl.h"

bool ui_render_init(void);
void ui_render_shutdown(void);
// Tessellate, upload and draw one list over the current frame. Several lists per frame are fine
// (synced surfaces, HUD, local overlay), each drawn over the last.
void ui_render_draw(const UiDrawList *dl, u32 fb_w, u32 fb_h);

// Images, model scenes and portraits (UI_CMD_IMAGE / UI_CMD_MODEL / UI_CMD_PORTRAIT) are drawn by the app through these hooks,
// in draw-list order: the batch so far is flushed first, so later commands draw over them.
// `xform` maps UI space to clip space as ui_render does (clip = ui * xform.xy + xform.zw).
typedef struct UiRenderHooks {
    void (*image)(void *user, const UiCmd *c, const f32 xform[4]);
    void (*model)(void *user, const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
    void (*portrait)(void *user, const UiCmd *c, const f32 xform[4]);   // UI_CMD_PORTRAIT
    void *user;
} UiRenderHooks;
void ui_render_set_hooks(const UiRenderHooks *h);

// TrueType text for the app's local surfaces (UI_CMD_TEXT with a UI_FACE_* in arg[0], uidl.h). The app installs this
// (engine/frontend/app/uitext.c) only when its fonts loaded; without it such text draws in the stroke font. `text`
// queues one string (xform as the image hook's, fb size for the pixel mapping); `flush` draws what is queued, and is
// called before any other command is drawn and at the end of the list, so z-order follows the list. `width` measures
// a string of cap height h in UI units. Synced surfaces never use faces: their text stays position + height.
typedef struct UiTextHook {
    void (*text)(void *user, const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
    void (*flush)(void *user, u32 fb_w, u32 fb_h);
    f32 (*width)(void *user, u32 face, const char *s, f32 h);
    void *user;
} UiTextHook;
void ui_render_set_text_hook(const UiTextHook *h);   // NULL removes it
// A string's width in UI units in `face` (a UI_FACE_*): measured through the hook, else the stroke font's len * h.
f32 ui_text_w_face(u32 face, const char *s, f32 h);

// The UI-space rectangle visible in a window of this size (x0,y0 may be negative on wide or
// tall windows).
void ui_render_visible(u32 fb_w, u32 fb_h, f32 *x0, f32 *y0, f32 *x1, f32 *y1);

// --- shared with the backend half ---
typedef struct UiVert { f32 x, y; u32 rgba; } UiVert;
bool ui_render_backend_init(void);
void ui_render_backend_shutdown(void);
void ui_render_backend_draw(const UiVert *v, s32 count, const f32 xform[4]);
// The triangles that follow make the target transparent where they cover (dst-out; SDL_GPU only, a no-op on GL): the select screen's
// reveal punches hex holes in its canvas. Off again after.
void ui_render_set_erase(bool on);
// The two halves behind ui_render_backend_*: ui_render_gl.c, and (SM_GPU) ui_render_gpu.c. ui_render.c dispatches on the backend.
bool ui_render_gl_init(void);
void ui_render_gl_shutdown(void);
void ui_render_gl_draw(const UiVert *v, s32 count, const f32 xform[4]);
bool ui_render_gpu_init(void);
void ui_render_gpu_shutdown(void);
void ui_render_gpu_draw(const UiVert *v, s32 count, const f32 xform[4]);
void ui_render_gpu_set_erase(bool on);
extern const char *const ui_render_glsl;   // the batch's GLSL body (VERTEX / FRAGMENT), for both backend halves
