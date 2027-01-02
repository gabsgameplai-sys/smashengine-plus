// lyttext.h — a string drawn in a layout's text pane (lytplay.h LytTextFn): the game's own fonts aren't read (claim ult.hud.font),
// so the strings are set in one of the app's faces (data/fonts), rasterized with stb_truetype into a picture per string and size
// (a few dozen kept) and drawn through the mesh pass, in the layout's own order among its pictures.
//
// Render thread, the mesh pass up. Presentation only.
#pragma once
#include "sm_types.h"

// Draw `s` in the current viewport (vw x vh pixels): its capitals `cap` pixels tall, on a line `line` pixels tall, placed at the
// anchor (x, y) (pixels from the viewport's bottom-left) by `pos` (ult_layout.h UlText.pos: bits 0-1 the anchor is the text's
// centre / left / right, bits 2-3 the line's centre / top / bottom), in colour rgba (0..1, straight alpha), with a black edge
// `edge` pixels wide around the glyphs (0 none; the colour doesn't tint it).
void lyttext_draw(const char *s, f32 x, f32 y, f32 cap, f32 line, f32 edge, u8 pos, const f32 rgba[4], s32 vw, s32 vh);
// A string's look beyond the plain one: the face, the glyphs grown by `bold` pixels (a heavier weight than the face has), and the edge's
// grey `shade` (0 black .. 1: the draw's colour tints it, so 0.35 gives a dark edge of the text's own hue).
typedef enum { LYT_FACE_SEMIBOLD, LYT_FACE_BOLD, LYT_NFACES } LytFace;
typedef struct LytStyle { u8 face; f32 bold, shade; } LytStyle;
void lyttext_draw_style(const char *s, f32 x, f32 y, f32 cap, f32 line, f32 edge, const LytStyle *st, u8 pos, const f32 rgba[4], s32 vw, s32 vh);
void lyttext_shutdown(void);
