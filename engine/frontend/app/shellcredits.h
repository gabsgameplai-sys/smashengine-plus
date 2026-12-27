// shellcredits.h — the shell's side of the attribution cards (credits.h): the small cards above the music display on HOME, and the
// modal a click or select opens with the whole credit. Local presentation only.
#pragma once
#include "shellw.h"

// The cards, stacked upward from `bottom` in a column of width w at x (newest nearest `bottom`), then a "+N" chip for the rest.
// Each card is a focus stop ("CREDIT:<title>"); a click or select opens its modal. Registers each thumbnail's rectangle in
// sh->credit_thumb for the app to draw the pictures over their placeholders (songart_draw_at, with credit_image_path).
void shcredit_stack(Shell *sh, UiDrawList *dl, f32 x, f32 bottom, f32 w);
// The Random button's TV card ("tv", "now"; tvchan.h) while the shell is closed over the character select: the one card drawn then, at the
// bottom left of the visible area (`vis`: its x0, y0, x1, y1), its title and uploader, a click on it opens the video's link (credit_open_url).
void shcredit_tv_closed(Shell *sh, UiDrawList *dl, const f32 vis[4]);
// The now-playing card: a click or select on the music display's song rectangle opens its modal. `r` is that rectangle; it is a
// focus stop ("NOW PLAYING"). Opens even when the song has no source link (then it shows only what is known).
void shcredit_now_stop(Shell *sh, UiDrawList *dl, UiRect r);
// Open the modal for a card (false: no such card).
bool shcredit_open(Shell *sh, const char *owner, const char *id);
// While the modal is open HOME's input is held back (call hold before HOME's widgets, modal after them, as daynight.h's popup).
typedef struct ShcreditHeld { bool mouse_moved, clicked, accept, back, enter, alt, wheel_up, wheel_down, mouse_down; s32 nav_dy, nav_dx, page, key; } ShcreditHeld;
void shcredit_hold(Shell *sh, ShcreditHeld *h);
void shcredit_modal(Shell *sh, const ShcreditHeld *h, UiDrawList *dl);
