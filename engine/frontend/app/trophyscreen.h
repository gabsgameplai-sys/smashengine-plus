// trophyscreen.h — the trophy viewer and gallery (a bonus feature: research/trophies.md; FRONTEND §3.10 "The trophy screen").
//
// A shell screen (shell.h SHELL_TROPHY), on the same UI draw list, palette, fonts and navigation as the rest of the shell, that
// shows the trophies of every game whose provider registered one (trophy.h): a list of their names, the selected one
// turning on its stand in a 3D rectangle, and its series and description beside it. `--trophy GAME:ID` opens it showing one
// (no list); `--trophy-gallery` and the HOME page's TROPHIES entry open the gallery. Presentation only: local, never synced.
// Build it against trophy.h alone: a game appears as soon as its provider is registered and has trophies.
#pragma once
#include "shell.h"
#include "uidl.h"

// Open the screen on `game` (ManifestGame; -1: the first with trophies) at the trophy whose id or number is `id` (NULL: the
// first). `single`: the viewer alone (no list). False when there is nothing to show (the shell stays where it was).
bool trophyscreen_open(Shell *sh, s32 game, const char *id, bool single);
// The turntable held at `deg` instead of turning (screenshots); a negative `deg` turns again.
void trophyscreen_set_yaw(f32 deg);
// The shell's page: draws into `dl` and handles the shell's input; true when it was left (BACK, B, Esc).
bool trophyscreen_page(Shell *sh, UiDrawList *dl, const f32 vis[4], u64 now_ns);
// After the shell's list was drawn: the 3D rectangle's contents (the selected trophy on its stand), if the page is up.
// `vis` is the visible UI rectangle (ui_render_visible).
void trophyscreen_scene(u32 fb_w, u32 fb_h, const f32 vis[4]);
// The id of the trophy now shown (for the screenshot batches): game, index and id; false when none.
bool trophyscreen_current(s32 *game, s32 *index, char *id, size_t n);
// Show trophy `index` of the current game (screenshot batches), or the next game / trophy count.
void trophyscreen_select(s32 index);
s32 trophyscreen_count(void);
// Drop what the screen loaded (shutdown, or the shell leaving it).
void trophyscreen_release(void);
