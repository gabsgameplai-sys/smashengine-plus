// ult_layout.h — Ultimate's 2D layouts (the Switch's ui2d: BFLYT panes and materials, BFLAN animations, BNTX textures,
// packed in a SARC "layout.arc"), read from the user's own data and played as a pure function of a frame number.
//
// What it covers (enough for any layout made of pictures; the format: claim ult.layout.format):
//   - BFLYT (v8+): the texture list, the materials (textures with their wrap, texture SRTs, the black / white colours that
//     map a texture's 0..1 onto a colour range, the two-texture combine mode, the blend mode, pane-based texture
//     projection), the pane tree (null panes,
//     pictures with their vertex colours and UVs, bounding panes, window panes (their content and frames: UlWindow, drawn
//     as pictures), text panes' boxes (UlText: the glyphs are the caller's to draw); parts panes are kept as null panes:
//     their transforms and alpha still pass to their children);
//   - BFLAN: every track the pictures use (pane SRT and size, visibility, vertex colours and pane alpha, material colours,
//     texture SRTs, texture patterns), Hermite and step curves;
//   - a pane's world matrix (origin, parent origin, translate, rotate X Y Z, scale), its alpha passed down by the panes
//     that pass theirs on (flag 2, through the panes between), its visibility (a hidden pane hides its subtree).
// Not covered (the drawing approximates them, app/lytplay.c): indirect texturing (the warp map is dropped), the detailed
// combiners, text panes' glyphs (the game's fonts aren't read: claim ult.hud.font), parts panes' child layouts, the fxui effects the game spawns at bounding
// panes named set_fxui_*.
//
// GPU-free: parsing, evaluation and building the render model (rmodel.h) are here, testable on synthetic data; the app
// uploads and draws (app/lytplay.h). Presentation only: nothing here touches the sim.
#pragma once
#include <stddef.h>

#include "rmodel.h"
#include "sm_hit.h"   // Mat43

// The file named `name` inside a SARC archive (no copy; NULL if absent or malformed).
const u8 *ul_sarc_find(const u8 *arc, u32 n, const char *name, u32 *size);

// A texture's index in a BNTX by its name (ult_tex.h ult_bntx_decode decodes it), -1 absent.
s32 ul_bntx_find(const u8 *bntx, u32 n, const char *name);

enum { UL_PANE_NULL, UL_PANE_PIC, UL_PANE_BOUNDS, UL_PANE_TEXT, UL_PANE_WINDOW, UL_PANE_PARTS, UL_PANE_OTHER };
enum { UL_PANEF_VISIBLE = 1, UL_PANEF_PASS_ALPHA = 2 };
enum { UL_BLEND_DEFAULT, UL_BLEND_ALPHA, UL_BLEND_ADD, UL_BLEND_OFF };
// The two-texture combine (a material's first TEV stage, per channel group): nn::ui2d's TevMode.
enum { UL_TEV_REPLACE = 0, UL_TEV_MODULATE = 1, UL_TEV_ADD = 2, UL_TEV_EACH_INDIRECT = 13 };
// A projection's flags (nn::ui2d ProjectionTexGenParam): fit the layout's size, fit the pane's, follow the pane's scale
// and rotation.
enum { UL_PROJ_FIT_LAYOUT = 1, UL_PROJ_FIT_PANE = 2, UL_PROJ_ADJUST_SR = 4 };

typedef struct UlTexSrt { f32 t[2], rot, s[2]; } UlTexSrt;

typedef struct UlMat {
    char name[29];
    u8 ntex, nsrt;
    u16 tex[3];          // layout texture list indices
    u8 wrap[3][2];       // RM_WRAP_* per map, s and t
    u8 texcoord[3];      // the pic's UV set each map reads
    // nn::ui2d's pane-based projection (TexGenSrc 4): the map's texture laid on the pane at its own size in layout pixels
    // (UL_PROJ_FIT_PANE: the pane's size; UL_PROJ_FIT_LAYOUT: the layout's), centred on the pane's translate point plus
    // proj_t, times proj_s (claim ult.layout.projection)
    bool proj[3];
    u8 proj_flag[3];
    f32 proj_t[3][2], proj_s[3][2];
    UlTexSrt srt[3];
    u8 black[4], white[4];
    u8 tev_c, tev_a;     // UL_TEV_* of the first stage (two or more textures)
    bool indirect;       // the last texture is an indirect warp map (dropped when drawn)
    u8 blend;            // UL_BLEND_*
} UlMat;

typedef struct UlPane {
    char name[25];
    u8 kind;             // UL_PANE_*
    u8 flags;            // UL_PANEF_*
    u8 origin;           // bits 0-1 x (0 centre, 1 left, 2 right), 2-3 y (0 centre, 1 top, 2 bottom); 4-7 the parent's
    u8 alpha;
    s32 parent;          // -1 the root
    f32 t[3], r[3], s[2], size[2];
    u8 vc[4][4];         // pictures: TL, TR, BL, BR
    s32 mat;             // pictures: material index, else -1
    u8 nuv;
    f32 uv[3][4][2];     // pictures: per UV set, TL TR BL BR
    bool clip;           // the caller's: this pane's rectangle cuts its subtree's pictures (a game's mask panes)
    s32 ext;             // a text pane's UlLayout.text, a window's UlLayout.win (-1 none)
} UlPane;

// A text pane's box (txt1, nn::ui2d's ResTextBox): what a caller needs to set a string in it.
typedef struct UlText {
    u8 pos;              // the text's place in the box: bits 0-1 x (0 centre, 1 left, 2 right), 2-3 y (0 centre, 1 top, 2 bottom)
    u8 align;            // the lines' alignment: 0 as pos, 1 left, 2 centre, 3 right
    bool shadow;
    s32 mat;             // its material (white: the glyphs' colour, black: their border's), -1 none
    f32 font[2];         // the glyph cell's width and height (layout pixels)
    f32 cspace, lspace;
    u8 top[4], bottom[4];   // the glyphs' vertex colours, the line's top and bottom
    f32 shadow_off[2];
    u8 shadow_col[2][4];
    char str[64];        // the layout's own text (UTF-16 read as ASCII; other characters '?')
    char id[64];         // the message label the game's code fills it from ("" none)
} UlText;

// A window pane (wnd1, nn::ui2d's ResWindow): a content quad and frames around it, each drawn as a picture with its own
// material. The content's material, vertex colours and UVs are the pane's UlPane.mat / vc / uv.
enum { UL_WND_AROUND, UL_WND_HORIZONTAL, UL_WND_HORIZONTAL_NO_CONTENT };
typedef struct UlWindow {
    s16 inflate[4];      // the content's inflation: left, right, top, bottom
    u16 frame[4];        // the frames' sizes: left, right, top, bottom
    u8 nframe;           // frame materials: 1 (one picture flipped for each), 2 (horizontal), 4 (corners) or 8 (and edges)
    u8 kind;             // UL_WND_*
    bool vc_all;         // the content's vertex colours on the frames too
    bool no_content;     // the content not drawn
    s32 fmat[8];         // the frames' materials (-1 none)
    u8 flip[8];          // their textures' flips: 0 none, 1 horizontal, 2 vertical, 3 90, 4 180, 5 270
} UlWindow;

typedef struct UlLayout {
    f32 w, h;            // the layout's screen (1920 x 1080 for Ultimate's)
    char (*tex)[64];
    u32 ntex;
    UlMat *mat;
    u32 nmat;
    UlPane *pane;
    u32 npane;
    UlText *text;
    u32 ntext;
    UlWindow *win;
    u32 nwin;
} UlLayout;

bool ul_layout_parse(const u8 *b, u32 n, UlLayout *l);
void ul_layout_free(UlLayout *l);
s32 ul_find_pane(const UlLayout *l, const char *name);
s32 ul_find_mat(const UlLayout *l, const char *name);

// An animation track bound to a layout's pane or material.
enum { UL_TAG_PANE_SRT, UL_TAG_VIS, UL_TAG_VTX_COLOR, UL_TAG_MAT_COLOR, UL_TAG_TEX_SRT, UL_TAG_TEX_PATTERN };
typedef struct UlKey { f32 frame, value, slope; } UlKey;
typedef struct UlTrack {
    s32 target;          // pane index (UL_TAG_PANE_SRT / VIS / VTX_COLOR) or material index
    u8 tag, index, what; // UL_TAG_*, the map / SRT index, the target within the tag (the BFLAN's)
    bool step;           // step keys (else Hermite)
    u32 key, nkey;       // UlAnim.key range
} UlTrack;

typedef struct UlAnim {
    u32 frames;          // its length (the last frame is frames)
    bool loop;
    char (*tex)[64];     // texture pattern names (UL_TAG_TEX_PATTERN values index these)
    u32 ntex;
    UlTrack *tr;
    u32 ntr;
    UlKey *key;
    u32 nkey;
    u32 unbound;         // tracks naming a pane or material the layout lacks (skipped)
} UlAnim;

bool ul_anim_parse(const u8 *b, u32 n, const UlLayout *l, UlAnim *a);
void ul_anim_free(UlAnim *a);
// A curve's value at a frame (before the first key: its value; from the last key's frame: its value).
f32 ul_curve_at(const UlKey *k, u32 n, bool step, f32 frame);

// The animated state: every pane's and material's values at one moment.
typedef struct UlPaneState {
    f32 t[3], r[3], s[2], size[2];
    f32 vc[4][4];        // 0..255
    f32 alpha;           // 0..255
    bool visible;
} UlPaneState;
typedef struct UlMatState {
    f32 black[4], white[4];   // 0..255
    UlTexSrt srt[3];
    s32 pattern[3];           // a texture pattern's name index (UlAnim.tex) per map, -1 the material's own texture
    const UlAnim *pattern_of[3];
} UlMatState;
typedef struct UlState {
    UlPaneState *pane;
    UlMatState *mat;
} UlState;

bool ul_state_init(const UlLayout *l, UlState *s);
void ul_state_free(UlState *s);
// The layout's own values (what shows with no animation).
void ul_state_reset(const UlLayout *l, UlState *s);
// Apply an animation's tracks at `frame` (clamped to 0..frames; looped animations wrap) over the state.
void ul_anim_apply(const UlAnim *a, f32 frame, UlState *s);

// A pane's world matrix (row vectors, Mat43: layout pixels, x right, y up, the screen's centre at 0), its alpha times the
// whole alpha of its nearest ancestor that passes alpha on (flag 2; 0..1), and whether it and every parent are visible. world[] must hold npane entries; it is
// filled in tree order (parents come first in a BFLYT).
void ul_world(const UlLayout *l, const UlState *s, Mat43 *world, f32 *alpha, bool *visible);
// The matrix a picture's unit quad is drawn with: its pane's world times its size (and its origin's offset).
void ul_pic_matrix(const UlLayout *l, const UlState *s, s32 pane, const Mat43 *world, Mat43 *out);
// A window's piece (UlModel.part_piece: 0 the content, 1 .. 8 the frames) as a rectangle of its pane's (x0, y0 from the
// pane's top-left, right and down; w, h), for the pane at size w x h; false when the window has no such piece.
bool ul_window_piece(const UlLayout *l, s32 pane, u32 piece, f32 w, f32 h, f32 out[4]);
// A pane's rectangle in world space (layout pixels): its corners' bounding box x0, y0, x1, y1.
void ul_pane_rect(const UlLayout *l, const UlState *s, s32 pane, const Mat43 *world, f32 out[4]);
// The nearest clipping ancestor of a pane (UlPane.clip; itself excluded), -1 none.
s32 ul_clip_of(const UlLayout *l, s32 pane);
// A texture SRT as RmDraw.texmtx (nn::ui2d's: rotate and scale about the texture's centre, then translate).
void ul_texsrt_mtx(const UlTexSrt *t, f32 out[6]);

// The render model: one part per picture pane and one per window piece (in tree order, each one draw of two triangles on
// palette slot = part),
// RM_STAGED materials (the texture combine, black / white, vertex colour, the pane colour constant in the last stage),
// every texture the layout's pictures and the animations' patterns name, decoded from the BNTX. pic_pane[k] is part
// k's pane; tex_of(name) gives a texture's model index (-1 absent). Textures the BNTX lacks draw untextured (counted in
// *missing).
typedef struct UlModel {
    RmModel rm;
    s32 *pic_pane;       // part -> pane
    s32 *part_mat;       // part -> its material (-1 none)
    u8 *part_piece;      // part -> a window's piece (0 the content, 1 .. 8 a frame; a picture's 0)
    u32 npic;
    s32 *part_of;        // pane -> part (-1 not a picture)
    char (*texname)[64]; // model texture -> name
    u16 (*texsize)[2];   // model texture -> its decoded width, height (a projection's size)
    u32 ntexname;
    u32 missing;
} UlModel;
// The program's stages: 0 the first map, 1 the second combined in (UlMat.tev_c / tev_a), 2 + 3 the black / white
// interpolation (their constants: the material colours, set per frame), 4 x the vertex colour, 5 x the pane colour
// (its constant: the animated vertex colour's mean x the pane's alpha, set per frame).
#define UL_STAGE_BLACK 2
#define UL_STAGE_WHITE 3
#define UL_STAGE_PANE 5
#define UL_STAGES 6
// decode: decodes texture `name` from the caller's BNTX (straight RGBA, rows top first) or returns false.
typedef bool (*UlTexDecode)(void *user, const char *name, RmImage *out);
bool ul_model_build(const UlLayout *l, const UlAnim *const *anims, u32 nanim, UlTexDecode decode, void *user, UlModel *m,
                    char *err, size_t errlen);
void ul_model_free(UlModel *m);
s32 ul_model_tex(const UlModel *m, const char *name);
// The matrix part k's unit quad is drawn with (ul_pic_matrix for a picture, the piece's rectangle for a window's).
void ul_part_matrix(const UlLayout *l, const UlModel *m, const UlState *s, u32 part, const Mat43 *world, Mat43 *out);
// The per-frame values of part k's draw: its colour constants, its maps' textures and texture matrices.
typedef struct UlDrawState {
    u8 black[4], white[4], pane[4];
    s32 tex[3];
    f32 texmtx[3][6];
} UlDrawState;
void ul_draw_state(const UlLayout *l, const UlModel *m, const UlState *s, u32 part, const f32 *alpha, UlDrawState *o);
