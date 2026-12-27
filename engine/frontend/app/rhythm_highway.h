// rhythm_highway.h — the note highway as UI draw lists (uidl.h; no ImGui, no SDL): ten lanes left to right, the chart's notes as the
// GameCube's own button shapes scrolling into a hit line, the beat map's lines, hold tails, a hit's flash, a miss going on past the line.
// Its text is in the app's UI faces (UI_FACE_BODY / UI_FACE_TITLE, drawn by the text hook; the stroke font only where no hook is installed).
// One drawing for every place that plays a chart: the timing test's play mode and the rhythm mode (timingtest_draw_highway_grid, which
// is this with the play layout), the rhythm studio's takes PREVIEW (the same), and the Rhythm Game mode's match (rhgame_ui.c: a
// whole-screen layout over the match and one VIEW a player, FRONTEND.md "The Rhythm Game mode"). Presentation only: it reads judges, never
// changes them; the clock it scrolls by is the caller's.
#pragma once
#include "timingtest.h"
#include "uidl.h"

// Where the highway sits (UI units, 320 x 180) and how fast it scrolls. Every size inside it (note boxes, text, line widths) scales with
// `row` against the play layout's 7 units.
typedef struct RhwLayout {
    f32 x0, x1;          // the strip's ends
    f32 y0, row;         // its top, a lane's height (ten lanes)
    f32 label_w;         // the lanes' names column at the left: notes, tails and beat lines stop at x0 + label_w
    f32 hit;             // the hit line's x
    f32 lookahead;       // ticks a note takes from entering at the right (x1 less a margin) to the hit line
    bool stats;          // COMBO and SCORE over the strip, the latest judgment over the hit line, a hold's release beside it (one view's)
    bool overlay;        // drawn over a live match (the Rhythm Game mode's whole-screen highway): a see-through backing so the fighters show,
                         // darker only under the lanes' names and round the hit line
} RhwLayout;
RhwLayout rhw_layout_play(void);          // the timing test's and the rhythm studio's: the bottom of the screen, 70 units tall, with the stats
f32 rhw_speed(const RhwLayout *L);        // units a tick
f64 rhw_span(const RhwLayout *L, f64 *ahead);   // the ticks shown behind the hit line (returned) and ahead of it (the beat lines' range)

// One judge on the chart (a player's): its notes (every view's are the same chart's, in the same order), its holds (NULL: none) and the
// note whose release was decided last (-1 none). `ring`: with several views, a hit's flash is ringed in this colour (the player's; 0: none).
typedef struct RhwView { const TtJudge *j; const TtHold *holds; s32 last_rel; u32 ring; } RhwView;

// The highway at song tick `now_f` (the scroll; fractional for a smooth one) with `now` the judges' tick (whole: the ages of hits, misses and
// releases). A note is drawn whole while a view hasn't judged it; each view that hit it flashes it on the line in its judgment's colour; a
// view's miss sends it on past the line, dark red. A hold's tail shows the furthest along of the views (held, then waiting, then let go,
// then broken). `grid`: beat lines (song ticks), `bar[i]` nonzero for a bar's (brighter); either may be NULL / 0.
void rhw_draw(UiDrawList *dl, const RhwLayout *L, const RhwView *views, s32 nview, f64 now_f, s32 now, const f64 *grid, const u8 *bar, s32 ngrid);

// The judgments' colours (TTJ_*; the highway's and the play mode's result panel's).
extern const u8 rhw_judge_rgb[TTJ_COUNT][3];
