// rm_fit.h — where one image sits inside another: template registration, crops and resampling for
// derived UI art (the character select's portraits, engine/frontend/import/portrait.h). CPU-only
// and render-side (libm allowed); nothing here is sim state.
//
// Registration (rm_fit_register). Finds the similarity (a uniform scale, an offset, optionally a
// horizontal mirror) that puts a template image inside a larger one, by normalized cross-correlation
// searched coarse to fine:
//   1. both images become float planes (premultiplied r, g, b and alpha); the large one is boxed down
//      to at most RM_FIT_FINE px and a pyramid is made from that;
//   2. on the coarsest level (RM_FIT_COARSE px) every scale step (a geometric series of the template's
//      width as a fraction of the image's, [min_frac, max_frac]) and every offset is scored, both
//      mirrors if asked; the best few distinct candidates are kept;
//   3. each candidate is refined level by level (a local scale and offset search as the resolution
//      doubles), and the best score at the finest level wins.
// The score is the correlation of all channels together (each channel centred on its own mean).
// Two kinds of template:
//   - with transparency (RM_FIT_MODE_ALPHA): every template pixel counts, the alpha channel included,
//     so where the template is empty the image must be empty too;
//   - opaque, with a background of its own (RM_FIT_MODE_MASKED: Brawl's cells): colour only, each
//     pixel weighted by the image's alpha under it, so the template's background never has to match
//     anything; the score is scaled down while that coverage is under half the template.
// RM_FIT_MODE_SILHOUETTE correlates alpha only (one image's silhouette inside another's: two costumes
// of one render, whose colours differ).
//
// Rects are in the image's normalized coordinates ([0,1] across its width and height; a rect may
// reach outside, where the image counts as transparent).
#pragma once
#include "rmodel.h"

#define RM_FIT_COARSE 40   // px, the coarsest level's longer side
#define RM_FIT_FINE 256    // px, the finest level's longer side (the image is boxed down to it)

typedef enum RmFitMode { RM_FIT_MODE_AUTO, RM_FIT_MODE_ALPHA, RM_FIT_MODE_MASKED, RM_FIT_MODE_SILHOUETTE } RmFitMode;

typedef struct RmFitRect { f32 x0, y0, x1, y1; } RmFitRect;

typedef struct RmFitOptions {
    f32 min_frac, max_frac;   // the template's width in the image, as a fraction of the image's width
    bool try_flip;            // also try the template mirrored
    RmFitMode mode;           // AUTO: MASKED when the template is (nearly) opaque, else ALPHA
} RmFitOptions;

typedef struct RmFit {
    RmFitRect r;              // the template's rect in the image (normalized)
    bool flip;                // the template matched mirrored
    RmFitMode mode;           // the mode used
    f32 score;                // correlation at the finest level, -1..1 (coverage-scaled for MASKED)
    f32 coverage;             // MASKED: the image's alpha under the template, mean; else 1
} RmFit;

// Default options: [0.08, 1.1] of the image's width, mirrors tried, AUTO.
RmFitOptions rm_fit_options_default(void);
// Register `tmpl` in `img`. False if either is empty or no placement scored.
bool rm_fit_register(const RmImage *tmpl, const RmImage *img, const RmFitOptions *o, RmFit *out);
// The local search alone, from a placement already known (a rect in `img`, mirrored or not): the
// registration's last steps on the finest level. For checking that a related template (another
// costume's portrait) sits where one did.
bool rm_fit_refine(const RmImage *tmpl, const RmImage *img, RmFitRect start, bool flip, RmFitMode mode, RmFit *out);

// A rect widened or heightened to `aspect` (width / height, in pixels of an image w x h) keeping its
// area: a wider rect keeps its top edge and horizontal centre (it grows downwards), a narrower one
// keeps its centre.
RmFitRect rm_fit_to_aspect(RmFitRect r, f32 aspect, u32 w, u32 h);
// The rect of `inner` (normalized in its own image, `a`) mapped into `b` through a registration of
// the whole of `a` in `b` (fit.r, fit.flip).
RmFitRect rm_fit_map(RmFitRect inner, const RmFit *fit);

// The alpha silhouette's bounding box (alpha > half), normalized. False if the image is empty.
bool rm_fit_alpha_bbox(const RmImage *img, RmFitRect *out);
// Intersection over union of two same-size images' silhouettes (alpha > half); 0 if sizes differ.
f32 rm_fit_alpha_iou(const RmImage *a, const RmImage *b);
// The silhouette's bounding box and its top without thin protrusions: the first row at least a
// quarter as wide as the widest row (normalized). False if the image is empty.
bool rm_fit_silhouette(const RmImage *img, RmFitRect *bbox, f32 *top);
// Head-region rule for art whose portrait doesn't register: a rect of `aspect` (width / height in
// pixels) whose height is `h_frac` of the silhouette's height (from its top, rm_fit_silhouette, to
// the bounding box's bottom), its top `top_frac` of its own height below that top (negative: above),
// centred on the alpha centroid of the rows it spans.
bool rm_fit_head_rect(const RmImage *img, f32 aspect, f32 h_frac, f32 top_frac, RmFitRect *out);

// Resample the normalized rect of `src` (mirrored if flip) to an ow x oh image, premultiplied alpha:
// a box filter where it shrinks, linear where it grows; outside the source is transparent.
// out->rgba is heap (rm_image_free). False on empty input.
bool rm_fit_crop(const RmImage *src, RmFitRect r, bool flip, u32 ow, u32 oh, RmImage *out);
