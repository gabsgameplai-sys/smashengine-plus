// eyeline.h — the eyeline anchors (FRONTEND §3.18 "Eyeline anchors", data/anchors/README.md): per fighter, a matrix slot of the
// skeleton plus a frame (position, forward, up, width) in that slot's space, where a face accessory (the sunglasses first) sits;
// the file format (data/anchors/<game>.toml), the anchor's matrices, the sunglasses mesh built in code, and a tiny bitmap font for
// the contact sheets' labels. Presentation tooling only: nothing here reaches the sim, the session or netplay.
#pragma once
#include <stdbool.h>

#include "rmodel.h"
#include "sm_hit.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct EyeAnchor {
    bool set;                // an entry
    s32 slot;                // the palette slot the frame is in (-1: none)
    f32 pos[3];              // the glasses' origin (the eye span's midpoint) in the slot's space
    f32 fwd[3], up[3];       // the face's forward and up in the slot's space
    bool has_width;          // the file gave a width (a world placement without one takes the detected span)
    f32 width;               // the eye span (the glasses' scale) in the slot's units
    f32 drift;               // the quality: the mean drift over the sampled poses / the eye span (auto writes it)
    s32 eyes;                // eyes the detector found: 0 none, 1 one or merged, 2 two
    char how[8];             // "auto" | "manual" | "none"
    bool no_inherit;         // a costume block's `inherit = false`: it takes none of the fighter's tweaks (another character's face)
    f32 off[3], rot[3], scale;   // hand tweaks over the frame: offset in the glasses' units of width, pitch yaw roll degrees, scale
    bool has_world, has_world_fwd;   // a manual placement in world terms at the wait pose, frame 0 (the studio converts it)
    f32 world[3], world_fwd[3];
    bool has_reslot;         // `reslot`: the same placement at the wait pose, frame 0, moved onto another slot (the batch converts it)
    s32 reslot;              // the slot, or -1 ("auto"): the one the surface around the glasses moves with
} EyeAnchor;

void eye_anchor_clear(EyeAnchor *a);
// Whether the entry carries hand tweaks (a non-identity off / rot / scale, or a world placement): the batch never overwrites it.
bool eye_anchor_tweaked(const EyeAnchor *a);
// The glasses' matrix in the slot's space: the frame (rows right * width, up * width, fwd * width; translation pos) after the tweak.
// The glasses mesh is in units of width, so the world matrix is pal[slot] o this (mat43_mul(out, &pal[slot], &local)).
void eye_anchor_matrix(const EyeAnchor *a, Mat43 *local);

// The file: entries by fighter, then costume key ("c03"; NULL: costume 0's, which applies to every costume without its own).
typedef struct EyeFile EyeFile;
EyeFile *eyefile_load(const char *path);   // a missing file: empty
bool eyefile_save(const EyeFile *f, const char *path);
void eyefile_free(EyeFile *f);
EyeAnchor *eyefile_get(EyeFile *f, const char *fighter, const char *costume);   // NULL: none
// A costume's anchor as drawn: its own block (else the fighter's), with the fighter's hand tweaks filling in each of off / rot /
// scale the costume's block leaves at identity (so a correction to the fighter carries into its costumes' detected anchors),
// unless the block says `inherit = false`.
// *own: the costume has its own block. False: no entry at all.
bool eyefile_resolve(EyeFile *f, const char *fighter, const char *costume, EyeAnchor *out, bool *own);
// The other way, before writing a costume's block: each tweak equal to the fighter's goes back to identity (inherited).
void eye_anchor_uninherit(EyeAnchor *a, const EyeAnchor *base);
EyeAnchor *eyefile_put(EyeFile *f, const char *fighter, const char *costume);   // created if missing (set = true)
void eyefile_remove(EyeFile *f, const char *fighter, const char *costume);
// The costume key of a studio costume label ("c03 PlMr..." -> "c03"; anything else, sanitized).
void eye_costume_key(const char *label, char *out, size_t n);

// The sunglasses: two lenses, a bridge and a frame in units of the eye span. Origin at the midpoint between the lens
// centres (x = +-0.5), +y up, +z out of the face. Part 0: the frame draw (opaque, lit) then the lenses (translucent). Built on every
// call (the caller uploads it once and frees it).
void eye_glasses_build(RmModel *rm);
// The glasses' styles (a theme's [[props]] style = "...": data/themes/README.md): EYE_GLASSES_SHADES the sunglasses above,
// EYE_GLASSES_ROUND round rimmed glasses (thin dark metal rims, a bridge, temples back toward the ears, clear faintly tinted lenses
// with a painted highlight; three draws: rims opaque, lenses and highlight translucent). Both in the same units and frame, so one
// anchor puts either on the eyes. _parse: "shades" / "round", else -1; _name: the other way.
enum { EYE_GLASSES_SHADES, EYE_GLASSES_ROUND, EYE_GLASSES_STYLES };
void eye_glasses_build_style(RmModel *rm, int style);
int eye_glasses_style_parse(const char *s);
const char *eye_glasses_style_name(int style);

// A 5x7 bitmap text into an RGBA8 buffer (top row first); scale >= 1; characters outside A-Z 0-9 . - _ : ( ) / + = are blanks
// (lower case is upper-cased). Returns the width drawn.
s32 eye_text(u8 *rgba, s32 w, s32 h, s32 x, s32 y, s32 scale, const char *s, const u8 rgb[3]);

#ifdef __cplusplus
}
#endif
