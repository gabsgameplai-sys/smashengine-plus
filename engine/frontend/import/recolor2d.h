// recolor2d.h — the theme costume's 2D art (FRONTEND §3.18 "The theme costume in 2D"): a fighter's select-screen
// art (its render, its portrait) recoloured toward a UI theme's colour, approximating what the theme's [[costume]]
// rules do to the 3D model. The C port of research/ui/costume_recolor.md's prototype, method A2. Render-side and
// GPU-free (library smuiart), any thread; presentation only (nothing here is synced).
//
// The idea: a game's palette-swap costumes are the same picture with some parts recoloured, so the parts a costume
// changes can be learned from the costumes' own art, pixel for pixel:
//   1. Palette swaps: the costumes whose art is costume 0's size and whose silhouette (alpha > half) matches
//      costume 0's (IoU > RC2_SWAP_IOU). A remodel (a Koopaling, Alph, another canvas) is no swap.
//   2. The recolourable mask: costume 0's pixels whose OKLab colour moves more than RC2_CHANGE in at least two
//      swaps (one, with a single swap). Clothing and fur that costumes recolour are in it; skin, eyes and logos
//      that every costume keeps are not, and neither is a one-off exotic costume's change.
//   3. Colour groups: k-means (RC2_K) over each masked pixel's (a, b) in every swap, so parts that change together
//      group together; ranked by area (group 0 the largest).
//   4. The plan (A2): the largest chromatic group's hue goes to the theme colour's; a group within 30 degrees of it
//      (its family) turns with it; another keeps its hue when that already sits in harmony with the target
//      (analogous at +-35, complementary, split-complementary at +-150), else moves the short way to the nearest
//      such hue. Neutral groups (chroma under RC2_NEUTRAL) stay. A main group of low chroma is lifted to 0.09.
//   5. Each pixel keeps its lightness and its offset from its group's mean (texture, shading): its (a, b) turned by
//      its group's hue change and scaled by its chroma change.
// It is an approximation: a 2D render can't tell skin from clothes, so "what the costumes change" stands in for the
// theme rules' targets, and the rule's colour gives only a hue. A painted or checked mask per fighter (the skin
// studio's labels carried into 2D) would replace the learned one.
//
// Too few swaps (a fighter with one costume, most mods' new fighters; remodel-only alternates; or costumes that
// change under RC2_MIN_MASK of the silhouette) leave no mask. Then RC2_TINT: the whole silhouette's chromatic
// pixels lean toward the theme hue (60% of the way, chroma kept); the neutrals (whites, greys, blacks) and skin-like
// tones (a light orange of moderate chroma) stay: a recognisable "themed" look that leaves faces alone, though fur
// or clothing in skin tones stays too. Art without a silhouette (opaque, its own background) is
// left alone (RC2_NONE).
//
// Colour: straight-alpha sRGB in and out (ui_art.h's art already is: Ultimate's linear premultiplied UI art is
// converted when imported, ult_ui_art_to_srgb); premultiplied input (the portrait layers) is un-premultiplied
// first. OKLab per Björn Ottosson.
#pragma once
#include "rmodel.h"
#include "sm_assets.h"

#define RC2_K 4
#define RC2_CHANGE 0.04F      // OKLab distance from costume 0 that counts as a costume changing a pixel
#define RC2_NEUTRAL 0.04F     // chroma under which a group is neutral (white, grey, black)
#define RC2_SWAP_IOU 0.9F
#define RC2_MIN_MASK 0.01F    // a mask under this share of the silhouette is no mask
#define RC2_VERSION 2u        // bump when what rc2_learn / rc2_apply produce changes (the app's cache keys)

enum { RC2_NONE, RC2_SWAPS, RC2_TINT };

typedef struct Rc2Model {
    u16 w, h;                 // costume 0's art (the canvas)
    u8 method;                // RC2_*
    u8 nswaps;                // costumes aligned with costume 0
    u8 ncostumes;             // costumes given
    u8 ngroups;
    u8 *group;                // [w*h]: the pixel's group 0..RC2_K-1 (by area: 0 the largest), 0xFF left alone
    f32 L[RC2_K], C[RC2_K], H[RC2_K], share[RC2_K];   // each group in costume 0: mean L, chroma, hue (degrees), area
    f32 mask_share;           // the mask's share of the silhouette
} Rc2Model;

// Per group: on, the hue it goes to (degrees), its chroma scale, its lightness shift.
typedef struct Rc2Plan {
    bool on[RC2_K];
    f32 hue[RC2_K], cscale[RC2_K], dl[RC2_K];
    f32 target_l, target_c, target_h;   // the theme colour in OKLab LCh
    u8 method;
} Rc2Plan;

// Learn from a fighter's costumes' art: imgs[0] costume 0, the others in any order (n >= 1), straight sRGB.
// Costumes of another size are no swaps. False only if costume 0 is empty or memory ran out.
bool rc2_learn(const RmImage *imgs, s32 n, Rc2Model *out);
// The plan for a theme colour (sRGB).
void rc2_plan(const Rc2Model *m, const u8 rgb[3], Rc2Plan *out);
// Costume 0's art (the model's size, straight sRGB) recoloured by the plan into out (straight sRGB; heap).
bool rc2_apply(const Rc2Model *m, const Rc2Plan *p, const RmImage *src, RmImage *out);
// A crop of costume 0's art recoloured: `src` is the rect (x0, y0)-(x1, y1) of the canvas (normalized; mirrored
// when `flip`) resampled to its own size, premultiplied when `premul` (the portrait layers, portrait.h). Each pixel
// takes the group of the canvas pixel under it. out: straight sRGB, src's size.
bool rc2_apply_crop(const Rc2Model *m, const Rc2Plan *p, const RmImage *src, bool premul, f32 x0, f32 y0, f32 x1, f32 y1, bool flip,
                    RmImage *out);
void rc2_model_free(Rc2Model *m);
// The model in the import cache: "RC2M", the header, the group map run-length coded. Decode checks everything.
void rc2_model_encode(SmWriter *w, const Rc2Model *m);
bool rc2_model_decode(const u8 *b, size_t n, Rc2Model *m);

// OKLab (exposed for the tests and the views' swatches).
void rc2_srgb_to_oklab(const u8 rgb[3], f32 lab[3]);
void rc2_oklab_to_srgb(const f32 lab[3], u8 rgb[3]);
// "#rrggbb" to sRGB bytes; false if malformed.
bool rc2_parse_hex(const char *s, u8 rgb[3]);
const char *rc2_method_name(u8 method);
