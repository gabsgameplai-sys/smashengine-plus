// themeview.h — the UI theme's pictures on screen (FRONTEND §3.14): the chooser's video preview by its popup, as themeplay_picture says (a video's frames, or a fallback
// still). Local presentation, drawn over the synced surfaces and the HUD, under the shell.
#pragma once
#include "fsession.h"
#include "theme.h"
#include "themeplay.h"

typedef struct ThemeView ThemeView;

ThemeView *themeview_create(void);
void themeview_destroy(ThemeView *tv);
// Once a frame with the GL context current (after the session's draw list and the HUD).
void themeview_draw(ThemeView *tv, ThemePlayer *tp, const FSession *s, u32 fb_w, u32 fb_h);

// The set stage's background behind a weird theme's silhouette (stagemod.h), over the whole w x h viewport now set: the theme's coded
// backdrop (themebd.h), else its image background (themeplay_bg_still: the image, or a video background's fallback still) covering it
// (cropped to fill, not stretched). The match (main.c), the MLG trick shot and the night winner's scene draw it through here.
// tp: the theme player whose files it reads (its own and the host's bytes, as the CSS's); NULL: the one themeview_set_player gave (for the
// callers without the app), and with none (a run without audio) this machine's file from `lib`. False: nothing drawn (no background,
// its game or its file isn't here).
void themeview_set_player(ThemePlayer *tp, const ThemeLib *lib);
bool themeview_backdrop(ThemePlayer *tp, const SessionTheme *sst, f64 t, u32 w, u32 h);
