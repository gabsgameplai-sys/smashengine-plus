// bakedart_gpu.h — bakedart.c's SDL_GPU half (bakedart_gpu.c; docs/sdl_gpu_port.md "Phase 2b"). bakedart.c keeps the cache, the workers,
// the keys and the schedule; this half owns the programs, the scratch targets and the picture textures (GfxTarget with a mip chain),
// held in bakedart.c as uintptr_t. Everything here runs with no render pass open (bakedart_frame is called before the view draws).
#pragma once
#include "sm_types.h"

// The game-lit composite's uniforms (bakedart.c game_uniforms computes them for either backend). gm -1: the studio rig.
// (Outside SM_GPU: game_uniforms names it in a GL-only build too.)
typedef struct BaGameU {
    s32 gm, gn, glut, lon;
    f32 gd[4][3], gc[4][3], gamb[3], gsky[3], ggnd[3], gfsky[3], gfgnd[3], gup[3], gsh[3][4], gsrim[4], gcl;
    f32 lkg[4], lkh[4], lkw[3], lkl[4], lkr[3], lku[2];
    s32 lut_game;   // which game's LUT texture (valid when glut)
} BaGameU;

#ifdef SM_GPU

// Everything one composite needs, as bakedart.c's composite_scratch has it after the GL-free part.
typedef struct BaComp {
    const u8 *alb, *nrm, *aux;   // the bake's layers (w x h RGBA8, rows top first)
    u32 w, h;
    bool again;                  // the same bake's second composite (the still relit): its layers are up already
    u8 rfl[256];                 // region flags
    const f32 *rtab;             // 512 RGBA32F texels: the region transforms
    s32 nreg;
    f32 gain;
    f32 kd[3], kc[3], fd[3], fc[3], sky[3], gnd[3], rimc[3], rimd[2], p[4], p2[4], p3[4];
    f32 f2d[3], f2c[3], face;    // the second fill, the face's softening
    f32 fbox[5];                 // the face's reach (bakeport_face_box)
    BaGameU g;
} BaComp;

extern const char *const ba_composite_glsl, *const ba_down_glsl;

bool bga_init(void);
void bga_shutdown(void);
uintptr_t bga_target(u32 w, u32 h);          // a picture texture: RGBA8 with a mip chain, a render target
void bga_target_free(uintptr_t t);
uintptr_t bga_texture(uintptr_t t);          // the SDL_GPUTexture* a draw samples (what BakedTex.tex holds)
bool bga_upload(uintptr_t t, u32 w, u32 h, const u8 *px);   // ring upload and mips; false: the frame's budget is spent
bool bga_read(uintptr_t t, u32 w, u32 h, u8 *dst);          // level 0 back to the CPU (blocks: outside a frame only, see bga_read_start)
uintptr_t bga_read_start(uintptr_t t, u32 w, u32 h);        // level 0 read without a stall (no pass open); 0: not now
bool bga_read_poll(uintptr_t r, u8 *dst, u32 size);         // true once the read has arrived in dst
void bga_read_free(uintptr_t r);
bool bga_scratch(u32 w, u32 h);              // the composite's scratch at the bake's size
void bga_scratch_free(void);
bool bga_suspend(void);   // end the open pass (a composite in mid-frame needs none open); true: bga_resume must follow
void bga_resume(void);
void bga_lut(s32 game, const u8 *rgb16);     // a game's 16^3 RGB8 grading LUT
bool bga_composite(const BaComp *c);         // the layers composited into the scratch (premultiplied, mipmapped)
extern u64 bga_upload_ns;   // (the composites' layer uploads so far, ns: $SM_CSS_LOADLOG's breakdown)
// The scratch's rect (u0, v0, u1, v1) into dst (w x h), then dst's mips. mask (w * h, rows top first; NULL none): each pixel times it (the
// pop-out's picture).
bool bga_downsample(uintptr_t dst, u32 w, u32 h, const f32 r[4], f32 backdrop, const f32 bgp[3], const f32 ol[4], const u8 *mask);
#endif
