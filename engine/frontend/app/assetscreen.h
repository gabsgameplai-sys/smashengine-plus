// assetscreen.h — the asset browser (a bonus feature: research/assets.md; FRONTEND §3.10 "The asset browser").
//
// A shell screen (shell.h SHELL_ASSETS) beside the trophy gallery, on the same draw list, palette, fonts and navigation, over
// every game whose asset providers (asset.h) list something: a tree of the catalogue's groups (game > category > group),
// a grid of thumbnails to flip through, and a viewer (orbit camera, the asset's clips played or scrubbed, wireframe and
// bounds overlays, lighting presets) with the asset's id, role and evidence beside it, so the id can be copied into other
// features. `--assets [GAME[:GROUP | :ID]]` opens it (an id, "melee:GrIz.dat#map/3", opens the viewer on that asset).
//
// Keys: arrows move (the tree, the grid, the viewer's previous / next asset and its clip), Enter / A opens, Esc / B goes
// back; in the viewer Space plays / pauses, [ and ] step a frame, W wireframe, X bounds, L the lighting preset, R resets
// the camera, C copies the id; the mouse drags to orbit and its wheel zooms. Presentation only: local, never synced.
#pragma once
#include "shell.h"
#include "uidl.h"

bool assetscreen_available(void);
// Open on `game` (ManifestGame; -1 the first with assets) at `spec`: NULL, a group path ("Stages/Fountain of Dreams"), or an
// asset id (opens the viewer). False when there is nothing to show.
bool assetscreen_open(Shell *sh, s32 game, const char *spec);
// The shell's page; true when it was left.
bool assetscreen_page(Shell *sh, UiDrawList *dl, const f32 vis[4], u64 now_ns);
// After the shell's list was drawn: the thumbnails or the viewer's model (render thread).
void assetscreen_scene(u32 fb_w, u32 fb_h, const f32 vis[4]);
// Before a frame begins (render thread, outside any render pass: a thumbnail is drawn to a target and read back): the grid's missing
// thumbnails, a few a frame (all of them for a screenshot).
void assetscreen_prepare(void);
// Screenshots: the viewer held at this frame of clip `clip` with these overlays (flags ASSET_DRAW_*) and yaw (degrees);
// thumbnails all rendered before the shot (no partial grid).
void assetscreen_set_view(s32 clip, f32 frame, u32 flags, f32 yaw_deg, s32 light);
// Screenshots of the grid: every visible thumbnail rendered (or read from the cache) in the shot's frame, not a few a frame.
void assetscreen_thumbs_all(void);
void assetscreen_release(void);
