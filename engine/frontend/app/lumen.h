// lumen.h — a player for Smash 4's Lumen UI movies (Flash-like): the .lm files ("LMB") and the "flx2" files beside
// them, read into one model and evaluated as a pure function of a frame number. No graphics here: the caller gets
// each textured graphic of a frame through a callback (its triangles in the movie's screen space, the colour
// transform, the blend) and draws it as it likes (readygo_sm4sh.c through tri2d.h, backdrop_sm4sh_flame.c in GL).
//
// The model (both formats):
//   - sprites (movie clips): a timeline of frames, each frame a display list of entries (bottom to top), each entry a
//     character (a shape or another sprite) under a matrix, a colour transform (multiply, then add) and a blend;
//   - shapes: textured triangle lists over an atlas (the movie's img-NNNNN.nut files, by number);
//   - labels (frame names: "init", "in") per sprite, and a stop frame per sprite (the first frame carrying an action:
//     every action in the movies read so far is the timeline's stop at its last frame; claim sm4sh.lumen.actions).
// A child sprite plays from its frame 0 at the parent frame it was placed in, one frame per parent frame, and stops
// at its stop frame (or loops without one): lm_playhead. A caller can override any child's frame (the select
// screen's flame loops on the clock).
//
// Formats (research/sm4sh/claims.toml: sm4sh.lumen.lmb, sm4sh.lumen.flx2, sm4sh.lumen.tlst):
//   LMB  big-endian tag stream from 0x40 (community reference: Smash Forge Filetypes/UI/LM.cs): symbols, colours,
//        matrices, positions, bounds, shapes (graphics: atlas, vertices x y u v, indices), sprites (labels, frames
//        of place / move / remove operations by depth, clip depths for masks, actions).
//   flx2 big-endian, "flx2", the frame rate and the screen size, then size-prefixed tables from 0x68: sprites (frame
//        count, key count, label count, their first frame / key), transforms (a flag byte then tx ty a d as f32 and
//        b c as f16, by flag), colours (multiply as percentages a r g b, add as s16 a r g b), bounds (the quads),
//        then, when the header counts them (H[4], H[5]), the dynamic text fields (16 bytes: a name, width, height, the
//        style's index) and their styles (12 bytes: the image the text is drawn into, a colour, two u16),
//        keys (an action, an entry count), entries (kind 0 an image, 1 a graphic, 2 a sprite, 4 a text field; a slot; the character;
//        a blend; a transform's byte offset; a colour index; the image's bounds), a per-key u32, per key the list of
//        its entries (top first), labels (frame, symbol), each sprite's frame -> key map, the image names and the
//        symbols. The images' atlas rectangles come from the folder's texlist.lst (TLST) by name.
// Read-only over the caller's bytes: an LMB movie keeps pointers into them (keep them alive); flx2 copies what it needs.
#pragma once
#include <stddef.h>

#include "sm_types.h"

enum { LM_BLEND_NORMAL = 0, LM_BLEND_ADD = 8 };   // (the LMB values; flx2's are mapped onto them)
enum { LM_MAX_DEPTH = 512 };                        // display list entries a frame can hold

typedef struct LmGraphic { u32 atlas, nv, ni, v, i; } LmGraphic;   // v, i: into the movie's vertex (x y u v) / index arrays
typedef struct LmShape { s32 id; s32 bounds; u32 g, ng; } LmShape;   // bounds: index into LmMovie.bounds, -1 none

typedef struct LmEntry {   // one object of a frame's display list
    s32 chr;               // the character: a shape's or a sprite's id
    s32 name;              // its instance name (a symbol), -1 none
    u32 depth;             // its depth (LMB) or its place in the list (flx2), bottom first
    u32 clip;              // a mask: the depths above it up to this one draw only inside it (0: not a mask)
    u32 birth;             // the frame of its sprite it was placed in (a child sprite plays from there)
    u16 blend;             // LM_BLEND_*, or the file's own value for blends this player doesn't know
    f32 m[6];              // a, b, c, d, tx, ty: x' = a x + c y + tx, y' = b x + d y + ty
    f32 cmul[4], cadd[4];  // r g b a: out = colour x cmul + cadd (0..1)
} LmEntry;

typedef struct LmLabel { s32 name; u32 frame; } LmLabel;
typedef struct LmOp LmOp;          // (LMB's place / remove operations)
typedef struct LmSprite {
    s32 id;
    u32 nframes;
    s32 stop;              // the first frame with an action (the timeline stops there), -1 none
    LmLabel *labels;
    u32 nlabels;
    u32 *frame_at;         // [nframes + 1]: LMB the frame's first operation; flx2 its first entry in LmMovie.ents
} LmSprite;

typedef struct LmMovie {
    bool flx;                     // read from flx2 (else LMB)
    u32 fps, width, height;       // the movie's frame rate and screen (1920 x 1080 in every file read so far)
    const u8 *b;                  // LMB: the caller's bytes (symbols, colours and matrices are read in place)
    u32 n;
    u32 nsyms, *sym_off, *sym_len;   // LMB symbols (offsets into b); flx2: sym_txt holds them
    char *sym_txt;
    u32 ncolors, nxf, npos, nbounds;
    const u8 *colors, *xf, *pos;  // LMB
    f32 *bounds;                  // x0 y0 x1 y1 each (both formats)
    f32 *verts;                   // x, y, u, v
    u16 *idx;
    u32 nverts, nidx, cap_verts, cap_idx;
    LmGraphic *graphics;
    u32 ngraphics, cap_graphics;
    LmShape *shapes;
    u32 nshapes, cap_shapes;
    LmSprite *sprites;
    u32 nsprites, cap_sprites;
    LmOp *ops;                    // LMB
    u32 nops, cap_ops;
    LmEntry *ents;                // flx2: every frame's display list, flattened (sprite frame_at indexes it)
    u32 nents, cap_ents;
    s32 *idmap;                   // character id -> (index << 1 | sprite), -1 none
    u32 nidmap;
    u32 natlas;                   // highest atlas number used + 1
    s32 root;                     // the root sprite's id (LMB: the last sprite; flx2: sprite 0)
} LmMovie;

// Read a movie. False with a message (and nothing to free) when the bytes aren't one.
bool lm_load_lmb(LmMovie *m, const u8 *b, u32 n, char *err, size_t errlen);
// flx2 with its folder's texlist.lst (the images' atlas and rectangle by name).
bool lm_load_flx(LmMovie *m, const u8 *flx, u32 n, const u8 *tlst, u32 tn, char *err, size_t errlen);
void lm_free(LmMovie *m);

const LmSprite *lm_sprite(const LmMovie *m, s32 id);
const LmShape *lm_shape(const LmMovie *m, s32 id);
bool lm_sym_is(const LmMovie *m, s32 sym, const char *s);
// A sprite's frame named `label` (-1 if none).
s32 lm_label(const LmMovie *m, s32 sprite, const char *label);
// A sprite's display list at `frame` (clamped to its last), bottom first: the number of entries written (<= max).
u32 lm_display(const LmMovie *m, s32 sprite, u32 frame, LmEntry *out, u32 max);
// The character a sprite shows at `frame` under the instance name `name` (-1 if none; its matrix into m_out).
s32 lm_child(const LmMovie *m, s32 sprite, u32 frame, const char *name, f32 m_out[6]);
// The frame a sprite shows `age` frames after it was placed: it stops at its stop frame, else loops.
u32 lm_playhead(const LmMovie *m, s32 sprite, u32 age);
// The last frame a sprite's timeline reaches (its stop frame, or its last).
u32 lm_end_frame(const LmMovie *m, s32 sprite);

// Drawing. lm_draw walks a sprite's frame and its children (their frames by lm_playhead from the entry's birth, or
// the caller's child_frame) and hands every graphic to `graphic` with its full matrix (into the movie's screen:
// pixels, y down), colour transform and blend, and the screen rectangle the masks above it leave (x0 y0 x1 y1;
// masks are taken as their shape's bounds through their matrix: axis-aligned rectangles).
typedef struct LmDrawCb {
    void *user;
    // A child sprite's frame (deflt: lm_playhead's); NULL keeps the default.
    u32 (*child_frame)(void *user, const LmMovie *m, s32 sprite, u32 deflt);
    void (*graphic)(void *user, const LmMovie *m, const LmGraphic *g, const f32 mtx[6], const f32 cmul[4], const f32 cadd[4],
                    u16 blend, const f32 clip[4]);
    // A child sprite's frame by its place, after child_frame: `parent` the sprite it is placed in, `index` its entry in
    // the parent's display list (bottom first), deflt the frame so far; LM_SKIP leaves it (and all under it) undrawn.
    // The children are visited depth first, so a caller can keep context from a parent to its children (the HUD's
    // digits: hudgame_sm4sh.c). NULL keeps deflt.
    u32 (*child_at)(void *user, const LmMovie *m, s32 parent, u32 index, s32 sprite, u32 deflt);
} LmDrawCb;
#define LM_SKIP 0xFFFFFFFFu
// `only` >= 0: of this sprite's own entries draw only those showing that character. mtx/cmul/cadd: the parent's
// (NULL: identity); clip NULL: none.
void lm_draw(const LmMovie *m, s32 sprite, u32 frame, const f32 mtx[6], const f32 cmul[4], const f32 cadd[4], u16 blend,
             const f32 clip[4], s32 only, const LmDrawCb *cb);

// The triangles of one graphic under a matrix: for each of its indices the vertex (x y u v) transformed, into out
// (4 floats each, up to max indices). Returns the number written.
u32 lm_graphic_tris(const LmMovie *m, const LmGraphic *g, const f32 mtx[6], f32 *out, u32 max);
