// vfx_draw.h — the visual effects' draw list (vfx.h): what a game's effect adapter asks the renderer
// to draw this frame, in order. GPU-free: the adapters fill it headless (tests), and the renderer
// (engine/render/vfx_gl.c) draws it after the opaque scene.
//
// Two kinds of op, drawn in list order:
//   - triangles (particles, trails, sword swings): world-space vertices with two colours, under one
//     VfxState. The fragment colour is mix(env, prim, tex) for rgb and alpha alike (tex = white
//     without a texture): a GameCube particle's TEV (prim/env lerp by the texture, psdisptev.c), and
//     also plain modulation (env = 0) and flat colour (no texture). Consecutive triangles under the
//     same state merge into one draw.
//   - a model (an effect that is a posed, animated model: a hit spark's star, the shine's hexagon):
//     parts of an uploaded RmModel with a bone palette and a tint, drawn by the mesh pass.
//
// Textures and models reach the GPU through VfxGpu, which the renderer provides (the adapter keeps
// the returned handles and frees them through it). Presentation only: nothing here is sim state.
#pragma once
#include "rmodel.h"
#include "sm_hit.h"   // Mat43

typedef struct VfxVert {
    f32 pos[3];
    f32 uv[2];
    u8 prim[4];              // rgba: the colour the texture's white maps to
    u8 env[4];               // rgba: the colour its black maps to
    f32 uv2[2], uv3[2];      // VFX_FB: the mask's and the warp texture's coordinates (otherwise unused)
    u8 prim2[4], env2[4];    // VFX_PROG_TEV: the particle's second colour layer (otherwise unused)
} VfxVert;

enum { VFX_BLEND_ALPHA, VFX_BLEND_ADD, VFX_BLEND_SUB };   // src*a + dst*(1-a); src*a + dst; dst - src (GX_BM_SUBTRACT: Brawl's "DarkFlash" layers)
enum { VFX_BLEND_SUBA = 3 };                               // dst - src*a (Smash Ultimate's subtractive emitters: reverse subtract, source alpha / one)
enum {
    VFX_ZTEST = 1 << 0,      // test against the scene's depth (LEQUAL)
    VFX_ZWRITE = 1 << 1,     // and write it (a GameCube TexEdge particle)
    VFX_NEAREST = 1 << 2,    // point-sample the texture
    VFX_MIRROR_S = 1 << 3,   // mirrored repeat in s (else clamp)
    VFX_MIRROR_T = 1 << 4,
    VFX_REPEAT = 1 << 5,     // plain repeat in both (a sword trail's strip)
    // A frame-buffer refraction (Brawl's "FB" particles: the game copies the screen into the particle's first texture and
    // looks it up through an indirect warp): the colour is the scene so far, sampled at the fragment's own screen position
    // moved by fb_k x (warp texture `tex3` at uv3, minus 0.5), as mix(env, prim, scene); the alpha is the mask `tex2` (uv2)
    // times prim's / env's alpha as usual. The renderer copies the frame buffer when it reaches such an op.
    VFX_FB = 1 << 6,
    // The particle's second texture is its alpha (a colour texture with no alpha of its own, such as Samus's Charge Shot ball: C8 + an I8 mask):
    // alpha = prim/env mix's alpha x tex2's intensity at uv2.
    VFX_MASK = 1 << 7,
};
// Alpha test, GX style (GXSetAlphaCompare): pass = cmp0(a, ref0) op cmp1(a, ref1), cmp in
// VFX_CMP_* (never, <, ==, <=, >, !=, >=, always), op 0 and, 1 or, 2 xor, 3 xnor. The default
// (always and always) passes everything.
enum { VFX_CMP_NEVER, VFX_CMP_LESS, VFX_CMP_EQUAL, VFX_CMP_LEQUAL, VFX_CMP_GREATER, VFX_CMP_NEQUAL,
       VFX_CMP_GEQUAL, VFX_CMP_ALWAYS };
typedef struct VfxState {
    u32 tex;                 // VfxGpu texture handle, 0 = none
    u32 tex2, tex3;          // VFX_FB: the mask and the warp
    f32 fb_k;                // VFX_FB: the warp's strength in screen heights
    u8 blend;                // VFX_BLEND_*
    u8 flags;                // VFX_*
    u8 cmp0, ref0, op, cmp1, ref1;
    u8 prog;                 // VFX_PROG_*: the fragment program (PLAIN: the flags above choose plain / mask / FB)
    // VFX_PROG_EFT: the texture combine of NintendoWare's effect shaders (Smash Ultimate's VFXB emitters; research/ultimate/stage_effects.md):
    //   a = tex(uv); if eft_warp: tex2's coordinates move by (warp source - 0.5) x 2 x eft_k.xy and a counts as white;
    //   b = tex2(uv2 moved) (white without it; .aaaa with EFT_T1_ALPHA); g = tex3(uv3) (white without it; g.a = g.r with EFT_T2_RED);
    //   t = a x b x g; colour = mix(env, prim, t) x eft_k.w, alpha = mix's alpha x eft_k.z (both may pass 1: the effect pass is HDR-free, clamped).
    u8 eft;                  // EFT_* bits
    // The op blends in linear light (Smash Ultimate: the game's effects blend in its linear scene target, before the tone map). On a float (HDR)
    // target the renderer decodes the scene around a run of such ops and the program decodes its own colour, so the blend factors act on linear
    // values; on an 8-bit target the op blends encoded like the others. The op's colours are display-encoded either way.
    u8 lin;
    u8 eft2;                 // EFT2_* bits (VFX_PROG_EFT)
    // mix(env, prim, texture) in linear light: env and prim (display-encoded) decoded, mixed, encoded again before the gain (Smash Ultimate's sprites,
    // whose effect programs mix their two colours in the linear scene: claim ult.vfx.combine-mix-linear). Not for VFX_PROG_TEV.
    u8 mixlin;
    f32 eft_k[4];            // warp u, warp v, alpha gain, colour gain (VFX_PROG_PLAIN reads the colour gain alone: 0 = 1; above 1 its colour may pass 1 as EFT's)
    // VFX_FB with a GX indirect warp (any element non-zero; fb_k then unused): the copy's lookup moves by (fb_m[0] a + fb_m[1] b, fb_m[2] a + fb_m[3] b)
    // in screen fractions (y down, as the copy's rows), a b = the warp texel's alpha and blue x 255 - 128 (GX's 8-bit indirect form, its s and t)
    f32 fb_m[4];
    // VFX_PROG_TEV: a GameCube TEV program of tev_n (1..4) stages run per fragment (Brawl's multi-stage particles: nw4r::ef
    // DrawStrategyImpl::InitTev). Stage 0 reads `tex` at uv, later stages `tex2` at uv2 (white without one), the rasterized colour is
    // white. The registers C0..C2 / K0..K3 take vertex colours by tev_src (4 bits each, C0 lowest): 0 none, 1 prim, 2 env, 3 prim2,
    // 4 env2, 5 prim x env, 6 prim2 x env2. Per stage s: tev[s][0] = colour args a b c d (GX_CC_*, 4 bits each) | alpha args a b c d
    // (GX_CA_*) << 16; tev[s][1] = op (0 add, 1 subtract) | bias << 1 (0, +1/2, -1/2) | scale << 3 (1, 2, 4, 1/2) | clamp << 5 |
    // out << 6 (0 PREV, 1..3 C0..C2) | konst colour select << 8 | konst alpha select << 16 (GX_TEV_KCSEL_* / KASEL_*). Colour and
    // alpha share the op word. The output is PREV.
    u8 tev_n;
    u8 tev_wrap2;            // VFX_PROG_TEV: tex2's wrap, s in bits 0-1 and t in 2-3: 0 clamp, 1 repeat, 2 mirror
    // VFX_PROG_EFT: tex2's (wrap23[0]) and tex3's (wrap23[1]) own wrap when bit 4 is set: s in bits 0-1 and t in 2-3, 0 clamp, 1 repeat, 2 mirror
    // (Smash Ultimate's per-sampler wrap bytes; without bit 4 they wrap as the flags say)
    u8 wrap23[2];
    // tex's own wrap when bit 4 is set, coded as wrap23 (s bits 0-1, t 2-3: 0 clamp, 1 repeat, 2 mirror); without bit 4 the flags say (a Smash Ultimate
    // sampler repeated along one axis and clamped along the other: Donkey Kong's ground-pound wall, whose top edge repeated as a band above it)
    u8 wrap0;
    u32 tev_src;
    u32 tev[4][2];
    // A soft particle (NintendoWare's fragment soft fade; Smash Ultimate's record byte 0x994 = 2 with the width at 0x5F4): the alpha x
    // clamp((the scene's view depth - the fragment's) / soft) against a copy of the scene's depth taken at the frame's first such op, so the
    // particle fades out where it meets the floor or a body instead of cutting a hard edge. World units; 0 = none. Perspective views only.
    f32 soft;
    // A box fade (Smash Ultimate's knockdown / landing smokes: the stage's effect box, research/ultimate claim ult.vfx.stage-box-fade): the alpha x
    // clamp(max over the axes of (|p - box_c| - box_h) / box_w), p the fragment's world place, so the particle vanishes inside the box (the stage's
    // top slab) and fades in over box_w units outside it. World units; box_w 0 = none.
    f32 box_w;
    f32 box_c[3], box_h[3];
} VfxState;
enum { VFX_PROG_PLAIN, VFX_PROG_EFT, VFX_PROG_TEV };
enum {
    EFT_WARP_MASK = 3,       // the warp: 0 none, 1 both axes by the source's alpha, 2 u by its red and v by its alpha, 3 u by its alpha and v by eft_k.y alone
    EFT_T1 = 1 << 2,         // tex2 is sampled (else white)
    EFT_T1_ALPHA = 1 << 3,   // its alpha is its colour too
    EFT_T2 = 1 << 4,         // tex3 is sampled (else white)
    EFT_T2_RED = 1 << 5,     // its red is its alpha (a colour ramp; sampled clamped)
    EFT_T1_RED = 1 << 6,     // tex2's red is its alpha (a colour ramp as the second sampler)
    // The dissolve alpha (NintendoWare's alpha combine "subtract", Smash Ultimate's record byte 0x8F9 = 4): alpha = clamp(clamp((t.a - env.a) x 4) x
    // eft_k.z) x prim.a, the threshold in env's alpha, the factor (may pass 1) in the alpha gain, the set's alpha in prim's; the colour as usual.
    EFT_DISSOLVE = 1 << 7,
};
enum {
    // The second sampler's alpha erodes the particle (Smash Ultimate's sprites whose samplers' alpha source bytes 0x903 / 0x904 are 2, Luigi's Green
    // Missile smoke): t = (tex's colour, tex2's alpha), drawn with EFT_DISSOLVE (the threshold alpha 1 in env's alpha, the edge's slope in eft_k.z).
    EFT2_ERODE = 1 << 0,
    // The second / third sampler's colour added to (or subtracted from) the product so far instead of multiplying it (NintendoWare's texture colour
    // blend; Smash Ultimate's record bytes 0x8FA / 0x8FB: 0 multiply, 1 add, 2 subtract). The alpha still multiplies.
    EFT2_T1_ADD = 1 << 1,
    EFT2_T2_ADD = 1 << 2,
    EFT2_T1_SUB = 1 << 3,
    EFT2_T2_SUB = 1 << 4,
    EFT2_T1_A1 = 1 << 5,   // (the second / third sampler adds nothing to the alpha)
    EFT2_T2_A1 = 1 << 6,
    // A texture array's two neighbouring slices blended (Smash 4's pattern mode 5, the smoke puffs' frames; claim sm4sh.fx.tex-array-blend):
    // t = mix(tex(uv), tex2(uv2), eft_k.x), tex2 the next slice; no warp, EFT_T1 off.
    EFT2_SLICE_MIX = 1 << 7,
};
VfxState vfx_state_default(void);

enum { VFX_OP_TRIS, VFX_OP_MODEL };
enum {
    VFX_MODEL_NO_ZBIAS = 1 << 0,        // drawn where it is, not pulled toward the camera (VfxView.model_zbias)
    VFX_MODEL_FIGHTER_LIGHT = 1 << 1,   // lit by its game's fighter lights (VfxOp.game), not the effects' default
                                        // light: a model the game draws in its fighter's pass (Melee's accessories)
};
#define VFX_LIGHT_GAMES 8   // the fighter light table's size (vfx_gl_draw / vfx_gpu_draw), by GameId
typedef struct VfxOp {
    u8 kind;
    u8 mflags;               // MODEL: VFX_MODEL_*
    u8 game;                 // MODEL with VFX_MODEL_FIGHTER_LIGHT: the GameId whose fighter lights it takes
    u8 _pad;
    VfxState st;             // VFX_OP_TRIS
    u32 first, count;        // TRIS: vertices [first, first + count); MODEL: parts
    void *model;             // MODEL: VfxGpu model handle
    u32 pal_first, npal;     // MODEL: palette slots in VfxDrawList.pal
    f32 tint[4];             // MODEL: multiplied into every output colour
    f32 units;               // MODEL: the stage units in one of its adapter's (vfx.h): VfxView.model_zbias's scale
} VfxOp;

typedef struct VfxDrawList {
    VfxVert *v;
    u32 nv, capv;
    VfxOp *op;
    u32 nop, capop;
    u32 *parts;
    u32 nparts, capparts;
    Mat43 *pal;
    u32 npal, cappal;
    u32 quads, models;       // this frame's counts (stats)
    // Tags (a draw log's names: render/drawlog.h): kept only while `tagging` is set by whoever logs the frame.
    struct VfxTag *tag;
    u32 ntag, captag;
    bool tagging;
} VfxDrawList;

// A tag names what an adapter draws from this point of the list on (until the next tag): the vertices from `nv` and the ops
// from `nop`. Free text of `key=value` words (the adapter's: set, emitter, age, origin ...). Presentation / debugging only.
typedef struct VfxTag {
    u32 nv, nop;
    char text[312];
} VfxTag;
// No-op unless dl->tagging. A tag that drew nothing is replaced by the next.
void vfx_dl_tag(VfxDrawList *dl, const char *text);

void vfx_dl_free(VfxDrawList *dl);
void vfx_dl_reset(VfxDrawList *dl);
// `n` vertices (a multiple of 3: triangles) under state `st`, merged into the last op when its state
// is the same. Returns them to fill.
VfxVert *vfx_dl_tris(VfxDrawList *dl, const VfxState *st, u32 n);
// A quad p0 p1 p2 p3 (in order round its edge) as two triangles, each corner with its uv and colours.
void vfx_dl_quad(VfxDrawList *dl, const VfxState *st, const f32 p[4][3], const f32 uv[4][2], const u8 prim[4][4],
                 const u8 env[4][4]);
// The same with the second and third coordinate sets (VFX_FB states).
void vfx_dl_quad3(VfxDrawList *dl, const VfxState *st, const f32 p[4][3], const f32 uv[4][2], const f32 uv2[4][2], const f32 uv3[4][2],
                  const u8 prim[4][4], const u8 env[4][4]);
// A VFX_PROG_TEV quad: one set of the four colours for every corner, uv2 the second texture's coordinates.
void vfx_dl_quad_tev(VfxDrawList *dl, const VfxState *st, const f32 p[4][3], const f32 uv[4][2], const f32 uv2[4][2], const u8 col[4][4]);
// A model draw: `nparts` parts of `model` with palette `pal[npal]` and a tint (NULL: white).
void vfx_dl_model(VfxDrawList *dl, void *model, const u32 *parts, u32 nparts, const Mat43 *pal, u32 npal,
                  const f32 tint[4]);

// The renderer's side: textures and models on the GPU. Every call is on the render thread with the
// context current; NULL functions (headless) make every handle 0 / NULL, and the adapters skip what
// they can't draw.
typedef struct VfxGpu {
    void *user;
    u32 (*tex_create)(void *user, const u8 *rgba, u16 w, u16 h, bool mips);
    void (*tex_destroy)(void *user, u32 tex);
    void *(*model_create)(void *user, const RmModel *rm);
    void (*model_destroy)(void *user, void *model);
    // A model an adapter may draw later in the match (optional): the renderer readies what it can ahead
    // (its materials' programs, mesh.h), so its first draw doesn't wait for them.
    void (*model_warm)(void *user, const RmModel *rm);
    // Optional: replace part `part`'s material of an uploaded model with a template (an animated material: mesh.h
    // mesh_set_part_material); a model an adapter animates is one upload per instance.
    void (*model_part_material)(void *user, void *model, u32 part, const RmDraw *tmpl);
} VfxGpu;

// The camera the effects are drawn with. Matrices as GameCube Mtx rows (m[row][col], translation in
// column 3): `view` world -> eye, `inv_view` eye -> world. `proj` is GXGetProjectionv's layout:
// [0] 0 perspective / 1 orthographic, then the scale and offset terms ([1] x scale, [2] x offset,
// [3] y scale, [4] y offset, [5], [6] z) that project eye space. `view_proj` is the same as a
// column-major GL matrix (world -> clip).
typedef struct VfxView {
    f32 view[3][4];
    f32 inv_view[3][4];
    f32 proj[7];
    f32 view_proj[16];
    Vec3 eye;
    u32 fb_w, fb_h;
    // Model effects are drawn this far (in their adapter's units: VfxOp.units into the world's)
    // toward the camera: an effect centred on its fighter (Melee's shine hexagon, the shield bubble)
    // sits in front of the body as the game shows it, not half inside it. 0: none.
    f32 model_zbias;
} VfxView;
// Fill a VfxView from a GL view matrix and GL projection (column-major, as mesh.h builds them).
void vfx_view_from_gl(VfxView *v, const f32 view[16], const f32 proj[16], u32 fb_w, u32 fb_h);
