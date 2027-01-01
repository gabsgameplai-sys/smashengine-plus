// sm4sh_ptcl.h — Smash 4's particle effects: the Wii U effect banks (.ptcl, "EFTF" version 0x42) read and played.
//
// A bank is NintendoWare's effect resource for the Wii U: emitter sets (what a game request names, "PtcCommonHitNormalA"),
// each a list of emitters; an emitter holds its textures' descriptions, its emission shape and timing, the particles'
// velocity, gravity, drag, scale / colour / alpha over life, rotation, texture pattern and scroll animation, and (a
// "complex" emitter) fields, fluctuation, child particles and stripes. The layout and the evaluation rules follow the
// public reimplementation of that library (ref: open-ead/NW4F-Eft, branch mk8_smm: include/eft_ResData.h for the
// records, src/eft_Emitter*.cpp and eft_ParticleBehavior.cpp for the stepping), whose version 0x41 records are the
// size of Smash 4's 0x42 ones (claim sm4sh.fx.eftf: every emitter of the common bank and of the fighters' banks is
// 0x8BC bytes plus its complex tail). The library's vertex and fragment programs are not in that source (they are
// compiled into each bank): the quad construction, the texture coordinate animation and the colour combine here are
// read from the uniform names and checked against frames of the game (claim sm4sh.fx.draw, research/sm4sh/effects.md).
//
// The evaluator is GPU-free and deterministic: an instance's random numbers come from the seed its request gives, the
// bank's own seeds and nothing else, so a replay from the same seed is the same picture. Presentation only: nothing
// here is sim state.
//
// Not played yet (research/sm4sh/effects.md "Gaps"): stripes (23 emitters of the common, Mario's and Fox's banks),
// child particles (6), the curl noise field (9), the blend between a texture array's slices and fresnel alpha (soft edges and the
// refraction / distortion modes: claims sm4sh.fx.soft-edge, sm4sh.fx.shader-mode).
#pragma once
#include "sm_hit.h"   // Mat43
#include "vfx_draw.h"

typedef struct S4Eft S4Eft;     // a bank
typedef struct S4Ptcl S4Ptcl;   // a particle system: the running emitter sets

// Open a bank; takes ownership of `bytes` (freed by s4eft_close, or here on failure). NULL: not an EFTF file of a
// version this reads.
S4Eft *s4eft_open(u8 *bytes, u32 n);
void s4eft_close(S4Eft *b);
u32 s4eft_nsets(const S4Eft *b);
const char *s4eft_set_name(const S4Eft *b, u32 set);
u32 s4eft_set_nemitters(const S4Eft *b, u32 set);
s32 s4eft_find(const S4Eft *b, const char *name);   // -1: none
// One emitter's summary for tools and docs.
typedef struct S4EftEmitterInfo {
    const char *name;
    u32 type;                // 0 simple, 1 complex
    u32 emit_fn, mesh, vtx_mode, blend, rot_mode, follow;
    u32 tex_format[3];       // 0 none; the bank's own format numbers (3 BC1, 7 BC3, 9 BC4, 11 BC5, ...)
    u16 tex_w[3], tex_h[3];
    s32 start, end, interval, life;
    f32 rate;
    u32 child, field, fluct, stripe;   // a complex emitter's flag words
    // a stripe emitter's record (ref: eft_ResData.h StripeData): type 0 faces the camera, 1 cross(emitter y, direction), 2 the emitter's y;
    // connection 0 chain, 1 closed loop, 2 from the emitter
    u32 stripe_type, stripe_connection, stripe_tex_type, stripe_history, stripe_divisions, stripe_interval;
    f32 stripe_alpha0, stripe_alpha1, stripe_slice_interp, stripe_dir_interp;
    f32 emit_scale[2], scale_start[2], scale_random[2];   // the particle scale's terms (x, y): emitter scale, the first key, the random part
    // the renderer features it asks for (the FX sweep's census: sm4shfxtool features)
    u32 color_mode, alpha_mode, behavior, ztest;   // the record's words (E_COLOR_MODE, E_ALPHA_MODE, E_BEHAVIOR flags, E_ZTEST)
    u32 side;                                      // the faces drawn (E_SIDE): 0 both, 1 front, 2 back
    u32 color_src[2], alpha_src[2];                 // per colour / alpha layer: 0 fixed, 1 random from the table, 2 three values, 3 eight keys (eft_Enum.h)
    u32 tex_anim_mode[3], tex_ptn_num[3], tex_depth[3];   // per texture: its pattern mode (5 a texture array), cells, array slices
    s32 tex_ptn_period[3], tex_ptn_used[3];               // the pattern's step (frames a cell) and its table's used length
    bool tex_uv_anim[3];                            // scrolls, scales or turns its coordinates over the life
    u32 tex_compsel[3];                             // the texture record's component selection (a byte per output: 0..3 a channel, 4 zero, 5 one)
    u8 tex_wrap[3];                                 // the texture record's wrap byte (a nibble per axis: 0 mirror, 1 repeat, 2 clamp, 3 mirror once)
    u8 tex_div[3][2];                               // the pattern's cells across and down
    f32 tex_uv_scale[3][2], tex_uv_init_scale[3][2];   // the pattern's uv scale and its initial scale (TextureEmitterData)
    f32 tex_uv_init_scroll[3][2], tex_uv_inc_scroll[3][2], tex_uv_scroll_random[3][2];   // its initial scroll, the scroll a frame, the scroll's random part
    bool prim_ok;                                   // a mesh emitter's primitive exists in the bank
    u8 frag_key[22];                               // the first bytes of its fragment program's key (eft_Shader.h FragmentShaderKey: 0 shader mode, 1 texture
                                                    // mode = the textures it samples less one, 2 colour, 3 alpha mode)
    u32 rec_off;                                    // the record's offset in the bank (research)
    s32 light;                                      // its entry in the bank's light table (claim sm4sh.fx.light), -1 unlit
    f32 light_ambient;                              // that entry's ambient (red)
    u8 frag_mode, soft_edge, fresnel, near_alpha, far_alpha;   // the record's fragment options (eft_ResData.h fragmentShaderMode, fragmentSoftEdge, ...)
    f32 soft_dist, soft_alpha_offset, soft_volume, shader_param[2];
    f32 fresnel_mm[2];                                  // the fresnel alpha's |N.V| range (min, max at 0x860)
    u8 param_anim_on; f32 param_anim[5];   // the shader parameter's animation (enableShaderParamAnim, shaderParamAnim: start, start diff, end diff, time 2, time 3)
} S4EftEmitterInfo;
bool s4eft_emitter_info(const S4Eft *b, u32 set, u32 emitter, S4EftEmitterInfo *out);
// Texture `slot` (0..2) of an emitter as straight RGBA8 with the texture's component selection applied (w * h * 4, the
// caller frees), NULL when the emitter has none or the format isn't decoded. `key` (optional) names the image within
// the bank: two emitters with the same key share one image.
// `slice`: which image of a texture array (0 for a plain texture; s4eft_tex_slices says how many).
// `slot` may carry a form (the image as a fragment program reads it): S4EFT_TEX_RED_ALPHA its alpha is its red (a mode-2 warp source);
// S4EFT_TEX_REFRACT the mode-1 refraction's offset map: alpha = 0.5 + (r - 0.5) x a, blue = 0.5 + (a - 0.5) x a (VFX_FB's fb_m form).
enum { S4EFT_TEX_RED_ALPHA = 0x10, S4EFT_TEX_REFRACT = 0x20, S4EFT_TEX_FORMS = 0x30 };
u8 *s4eft_tex_rgba(const S4Eft *b, u32 set, u32 emitter, u32 slot, u32 slice, u16 *w, u16 *h, u32 *key);
// That key alone (0: the emitter has no texture there), without decoding.
u32 s4eft_tex_key(const S4Eft *b, u32 set, u32 emitter, u32 slot, u32 slice);

S4Ptcl *s4ptcl_create(void);
void s4ptcl_destroy(S4Ptcl *p);
void s4ptcl_clear(S4Ptcl *p);
// Start emitter set `set` of `bank` at `m` (the set's matrix: its axes' lengths scale the emission shape and the
// particles, as the game's effect size does). Returns the instance's handle (never 0), 0 when it could not start.
u32 s4ptcl_spawn(S4Ptcl *p, const S4Eft *bank, u32 set, const Mat43 *m, u32 seed);
bool s4ptcl_alive(const S4Ptcl *p, u32 h);
void s4ptcl_set_matrix(S4Ptcl *p, u32 h, const Mat43 *m);       // a follow effect's joint moved
void s4ptcl_set_particle_scale_y(S4Ptcl *p, u32 h, f32 s);      // the particles' y size alone, times the matrix's (a line's length)
// The particles' own scale (the library's particle scale: their size alone; the matrix's axes scale the emission too). 1 at the start.
void s4ptcl_set_particle_scale(S4Ptcl *p, u32 h, f32 s);
void s4ptcl_set_color(S4Ptcl *p, u32 h, const f32 rgba[4]);     // the set's colour (multiplies both emitter colours)
void s4ptcl_set_color_sub(S4Ptcl *p, u32 h, const f32 rgb[3]);  // the set's colour on its subtractive emitters alone (the shield bubble's dark interior)
void s4ptcl_set_emitter_color(S4Ptcl *p, u32 h, u32 emitter, const f32 rgb[3]);   // one emitter's colour 0 times rgb (the shield bubble's player colour)
void s4ptcl_set_color0(S4Ptcl *p, u32 h, const f32 rgba[4]);    // colour 0 of its texture x colour 0 emitters alone (rgb; Bayonetta's weave circle)
void s4ptcl_set_color0_modes(S4Ptcl *p, u32 h, u8 modes);      // the colour modes s4ptcl_set_color0 reaches: bit m for mode m (default 2, mode 1)
void s4ptcl_set_stop(S4Ptcl *p, u32 h, bool stop);             // hold the set: no emission, no particle step (its owner's hitlag)
void s4ptcl_set_rate(S4Ptcl *p, u32 h, f32 rate);   // its speed: whole frames stepped at that rate on average (1: one a frame)
bool s4ptcl_endless(const S4Ptcl *p, u32 h);                   // an emitter of it emits for ever (its window never closes)
void s4ptcl_fade(S4Ptcl *p, u32 h);                             // stop emitting and fade out (the library's fade request)
void s4ptcl_kill(S4Ptcl *p, u32 h);                             // remove at once
// One frame (1/60 s) of every instance.
void s4ptcl_step(S4Ptcl *p);

// The image of a bank's texture on the GPU (a VfxGpu handle), asked once per draw of an emitter that has it: `bank`,
// the s4eft_tex_rgba arguments. 0: draw untextured.
typedef u32 (*S4PtclTexFn)(void *user, const S4Eft *bank, u32 set, u32 emitter, u32 slot, u32 slice);
// Draw every instance (or only `only` when nonzero) into the list with this camera.
void s4ptcl_draw(const S4Ptcl *p, u32 only, const VfxView *view, VfxDrawList *dl, S4PtclTexFn tex, void *user);

typedef struct S4PtclStats {
    u32 sets, emitters, particles;
    u32 drawing;                             // the emitters with a live particle: what the game draws as one instanced draw each
    u32 skipped_stripes, skipped_children;   // emitters / emissions of the kinds not played yet, since the system's creation
    f32 lo[3], hi[3];                        // the live particles' centres' bounds (lo > hi: none)
    f32 origin[3];                           // one instance's (h != 0): its set matrix's translation (where it stands now)
} S4PtclStats;
// The whole system's (h = 0) or one instance's counts and bounds.
S4PtclStats s4ptcl_stats(const S4Ptcl *p, u32 h);
// A hash of the live state (instances, emitter clocks, every particle's position, scale, colours): equal for equal
// replays. Tests only.
u64 s4ptcl_hash(const S4Ptcl *p);
