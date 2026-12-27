// themebd.h — a UI theme's background drawn by one of the games' own menu backdrops (backdrop.h): `background =
// "ssb64_css"` (SSB64's character-select stone wallpaper), "melee_menu" (Melee's main-menu backdrop), "brawl_css" (Brawl's
// character-select backdrop), "brawl_subspace" (the Subspace Emissary's last level), "sm4sh_flame" or "ultimate_flame"
// (the flames Smash 4's and Ultimate's character selects draw inside their grid, here over the whole screen), "sm4sh_css"
// (Smash 4's whole select backdrop: the sky, then the flame's band in its place; backdrop_sm4sh_sky.c), "sm4sh_sky" (that sky alone),
// "ultimate_smash"
// (the red triangles behind Ultimate's Smash-mode rule sets) or
// "trophy_rain:<game>" (that game's trophies falling: backdrop_trophy_rain.c) in a theme.toml.
// The shell's home (main.c theme_backdrop) and the character select (cssview.c) draw it where the Flag theme draws
// its banner.
//
// One backdrop is live at a time: asking for another destroys the old one. It is made from the user's game files the
// first time it is drawn; if its game isn't there (or the backdrop can't be made) the caller's own background shows
// and the failure is logged once. Presentation only, render thread, inside the screen's open pass.
#pragma once
#include <stdbool.h>
#include "backdrop.h"
#include "backdrop_ult_smash.h"
#include "sm_types.h"

// The backdrop id (backdrop.h, "melee:menu") a theme background name stands for, or NULL when it names no backdrop. A name may
// carry a look preset after an '@' ("brawl_css@brawl_dark_navy", theme.toml `background`): the id is the part before it.
// (themebd_look_name: the part after, or NULL.)
const char *themebd_id(const char *theme_bg);

const char *themebd_look_name(const char *theme_bg);

// The colour look the next draws give the backdrop (backdrop.h BackdropLook; NULL: none). Kept until set again.
void themebd_set_look(const BackdropLook *look);
void themebd_set_brawl(const BackdropBrawl *s);   // Brawl character select settings (backdrop.h BackdropBrawl); NULL: the game's own

// The knobs of Ultimate's Smash-mode backdrop (backdrop_ult_smash.h; NULL: the game's own). Kept until set again; other backdrops ignore them.
void themebd_set_ult_params(const UltSmashParams *p);
// Ultimate's select backdrop's bar and band (backdrop_set_ult_band; the preset's uc_band): on unless set off. Kept until set again.
void themebd_set_ult_band(bool band);

// Draw backdrop `id` at time t (seconds) filling the open pass's w x h. False when it can't be drawn (no such
// backdrop, its game's files aren't open, or making it failed): draw something else.
bool themebd_draw(const char *id, f64 t, u32 w, u32 h);

// The same in slot 1, a second live backdrop (the cell window's, css_bg_set_window; slot 0 is themebd_draw's). Each slot keeps its own.
bool themebd_draw_in(int slot, const char *id, f64 t, u32 w, u32 h);

// Make backdrop `id` now (and start compiling what it draws with) so that its first draw has everything: true when it is live. A draw makes it too.
bool themebd_prepare(const char *id);

// Destroy the live backdrop (at shutdown).
void themebd_shutdown(void);
