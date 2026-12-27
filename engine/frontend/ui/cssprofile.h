// cssprofile.h — the character select's profile layout (SESSION_CONTENT_CSS_PROFILE; a theme's `character_select = "profile"`,
// --css-profile; FRONTEND §3.13 "The profile layout"). Not a grid of fighters: every JOINED player's box is a tall rectangle
// (one player: the whole screen; two or more: side-by-side rectangles that split it) holding that player's OWN two vertical lists
// at its left, a GAMES list and a FIGHTERS list (the fighters of the selected game), and the selected fighter, live, in profile
// and framed waist up, in the rest of it (UI_MODEL_PROFILE_FIGHTER).
//
// It is a presentation and input mapping over the same synced MenuState the other layouts use: the selected game and fighter
// ARE MenuState.game / MenuState.pick, the lock IS MenuState.ready (A locks through the same rules as A on a hovered cell, B
// unlocks, then leaves), costumes are X / Y, START arms the stage select as ever. Every player's lists are independent: their
// own game, their own fighter, their own focus (MenuState.prof_focus, one bit per port, synced: it decides what the next press
// does). Nothing else is added to the synced state; the cursor fields hold each stick axis's hold counter (css_profile_nav).
//
// Pure functions here (rectangles, the lists, the scroll window, the stick-to-step repeat), shared by css.c (the step) and
// the draw (css_profile_emit): sim code under the ui.h rules (f32, no libm, no I/O).
#pragma once
#include "sm_types.h"

struct MenuState;
struct SessionContent;
struct UiDrawList;

#define CSSP_MARGIN 1.5F        // the screen's margin and the gap between two players' rectangles (UI units)
#define CSSP_NAV_FIRST 18.0F    // ticks a stick or D-pad direction is held before it repeats
#define CSSP_NAV_REPEAT 6.0F    // ... and the ticks between repeats after that
#define CSSP_STICK_ON 0.55F     // the deflection (ui_axis, 0..1) that counts as a direction

// The rectangle (x, y, w, h) of the idx-th of njoined players' boxes: the screen less the margins, split into njoined equal columns.
// njoined 0 is treated as 1 (the empty screen's prompt).
void css_profile_split(s32 njoined, s32 idx, f32 out[4]);

// Inside a box: the head (the port tag and the game's title), the foot (the name, the costume, the ready state), the GAMES and FIGHTERS
// lists (x, y, w, h each) down its left side between them, and the model's rectangle (right of the lists, between the head and the foot). Both lists are slim bands: the games' rows are short labels, the fighters' one portrait icon each.
// row_h / nvis are the FIGHTERS list's row height and visible rows, grow / gnvis the games list's (odd: the selection is the middle row).
typedef struct CssProfileLay {
    f32 box[4], head_h, foot_h;
    f32 games[4], fighters[4], model[4];
    f32 row_h, grow;
    s32 nvis, gnvis;
} CssProfileLay;
void css_profile_layout(const f32 box[4], CssProfileLay *out);

// The games the content has, in game order (MGAME_*); returns how many.
s32 css_profile_games(const struct SessionContent *c, s32 out[]);
// The cells (indices into c->cells) of one game in list order (the slices' order: franchise by franchise, as the train layout lays them out);
// returns how many (at most max, which should be c->ncells).
s32 css_profile_fighters(const struct SessionContent *c, s32 game, s16 *out, s32 max);
// The position of `cell` in a list built by css_profile_fighters, -1 if it isn't there.
s32 css_profile_index(const s16 *list, s32 n, s32 cell);

// The scroll window: a list of n entries with entry `sel` selected, drawn in nvis rows with the selection in the middle row
// (nvis / 2). The entry shown in row k (0..nvis - 1): a list with at least nvis entries runs round (the ends join, as css_profile_wrap's steps
// do), a shorter one leaves -1 (a blank) past either end.
s32 css_profile_row(s32 n, s32 sel, s32 nvis, s32 k);
// A step along a list: sel moved by dir (+1 down, -1 up) and wrapped round the n entries.
s32 css_profile_wrap(s32 n, s32 sel, s32 dir);

// One stick axis as list steps: `axis` is ui_axis's -1..1 (positive = the direction the caller calls +1), `*hold` this axis's counter (a
// float that is 0 at rest). Returns -1, 0 or +1: a step the tick the direction is first held, again after CSSP_NAV_FIRST ticks, then
// every CSSP_NAV_REPEAT; a reversal is a new press; back inside the dead zone resets it.
s32 css_profile_nav(f32 *hold, f32 axis);

// The draw: every joined player's box, or the join prompt. Appended to dl (the app's own draw list, ui_render_draw).
void css_profile_emit(const struct MenuState *m, const struct SessionContent *c, struct UiDrawList *dl);
