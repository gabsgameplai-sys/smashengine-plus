// bg_gpu.h — bg.c's seam to its SDL_GPU half (bg_gpu.c). bg.c keeps the flame worker and its cross-fade state machine, the preset and
// the brightness map's accessors; the half owns the targets, the programs, the geometry buffers, the flame textures and the
// readback. Nothing here includes a graphics API.
#pragma once
#ifdef SM_GPU
#include "bg.h"

// The shader bodies, one per pass, concatenated as the gl half builds them: 0 layers, 1 scene, 2 combine, 3 bloom down, 4 bloom up,
// 5 grade. malloc'd.
char *bg_glsl(s32 which);

// bg.c's state the half reads or writes.
void bg_flames_update(const BgParams *p, f32 now);   // the worker and the cross-fade (called by the half's layers pass, as the gl half does)
bool bg_flames_ready(void);
bool bg_flames_prewarm(const BgParams *p, f32 now);   // the preset's flames made ahead; true when they are ready
f32 bg_flames_xfade(void);
bool bg_lum_wanted(void);
void bg_lum_deliver(const f32 *lum);   // BG_LUM_W x BG_LUM_H luminance, rows top-down

// The half.
bool bgg_init(void);
void bgg_shutdown(void);
// Draws the background: its passes into targets, the grade into the canvas (cssgpu.h), whose pass is left open.
void bgg_render(const BgParams *p, f32 time, u32 fw, u32 fh);

// The flame textures (three flames, last and next render, RG16F). img3: the three renders one after another (size x size x 2 floats each).
// begin: convert to halves and upload (the ring, in bands over the frames, unless sync); `first`: both last and next become this render.
// pump advances an upload and returns true when none is in flight (finished now, or idle); the caller then makes its state change.
bool bgg_fl_begin(const f32 *img3, s32 size, bool first, bool sync);
bool bgg_fl_pump(void);
bool bgg_fl_busy(void);
#endif
