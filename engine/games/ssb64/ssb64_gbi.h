// ssb64_gbi.h — an F3DEX2 display-list interpreter that turns SSB64 display lists into the shared
// render model (engine/render/rmodel.h). Render-side import only: never run by the sim.
//
// It follows the RSP/RDP state a display list builds (vertex buffer, geometry and other modes, the
// colour combiner, primitive/environment colours, texture image, tiles and TMEM loads) far enough
// to emit triangles with a material each, and decodes the textures the RDP would sample from RAM:
// RGBA16/32, IA4/8/16, I4/8 and CI4/CI8 through a TLUT. It is not an RDP emulator: coverage,
// dithering, fog, noise and the exact texel filter are approximated in the mesh pass (DESIGN §1.1,
// graphics are tier 2).
//
// SSB64 specifics it knows about:
//   - Segment 0x0E: a joint's material objects (MObj). The game writes one branch per MObj at
//     segment 0x0E and model DLs call 0x0E000000 + 8*i to apply MObj i (ref: ssb64
//     src/sys/objdisplay.c:gcDrawMObjForDObj). We synthesize the same GBI words from the MObj's
//     state and run them.
//   - Arena addresses: pointers inside the game's relocatable files are relocated to our arena
//     vaddrs (ssb64_rom.h), so any address >= SSB64_VADDR_BASE is memory, anything below is a
//     segment address.
#pragma once
#include "rmodel.h"
#include "ssb64_common.h"
#include "ssb64_mem.h"   // GbiMem, gbi_ptr


// One material object's state at draw time (ref: gcAddMObjForDObj + the costume/texture parts).
typedef struct GbiMObj {
    u32 sub;                       // MObjSub vaddr
    f32 palette_id, texture_id_curr, texture_id_next, lfrac;
    f32 trau, trav, scau, scav, scrollu, scrollv, unk24, unk28, unk44;
    u8 prim[4], env[4], blend[4], light1[4], light2[4];
} GbiMObj;

// Initial MObj state from its MObjSub (ref: src/sys/objman.c:gcAddMObjForDObj).
bool gbi_mobj_init(const GbiMem *m, u32 sub, GbiMObj *out);
// Apply a material animation (AObjEvent32 stream) evaluated at `frame`, as the game does for a
// costume: frame = the costume index (ref: src/lb/lbcommon.c:lbCommonAddMObjForFighterPartsDObj,
// src/sys/objanim.c:gcParseMObjMatAnimJoint / gcPlayMObjMatAnim).
void gbi_mobj_matanim(const GbiMem *m, u32 script, f32 frame, GbiMObj *mo);

#define GBI_VTX_MAX 64
#define GBI_MOBJ_MAX 16
#define GBI_MTX_STACK 10

typedef struct GbiTile { u8 fmt, siz, pal, cms, cmt, masks, maskt, shifts, shiftt; u16 line, tmem, uls, ult, lrs, lrt; } GbiTile;
typedef struct GbiLoad { u8 used, block, siz, swz; u16 tmem, tmem_end, line; u32 src, row_bytes; u16 uls, ult; } GbiLoad;

typedef struct GbiState {
    u32 geom, om_h, om_l, cc0, cc1;
    u8 prim[4], env[4], fog[4], blend[4];
    u8 lcol[4], lamb[4];           // the lights' colours: LIGHT_1 (diffuse) and LIGHT_2 (ambient); lcol[3] 0 = never set (white)
    f32 prim_lod;
    u16 tex_s, tex_t;              // gSPTexture scale (0x10000 = 1.0; 0xFFFF counts as 1.0)
    u8 tex_tile, tex_on;
    u8 timg_fmt, timg_siz;
    u16 timg_w;
    u32 timg;
    GbiTile tile[8];
    GbiLoad load[8];               // TMEM contents by region, newest last
    GbiLoad tlut;
    u32 seg[16];
} GbiState;

typedef struct GbiVtx { s16 x, y, z, s, t; u8 c[4]; u8 bone; f32 p[3]; } GbiVtx;   // the RSP's vertex buffer: its entries persist across display lists

typedef struct Gbi {
    const GbiMem *mem;
    RmModel *out;
    GbiState s;
    GbiVtx v[GBI_VTX_MAX];
    GbiMObj mobj[GBI_MOBJ_MAX];
    s32 nmobj;
    f32 mtx[GBI_MTX_STACK][4][4]; // modelview matrices from G_MTX inside the list (baked into vertices)
    s32 mtx_top;
    bool mtx_active;
    u8 bone;                       // palette slot for vertices loaded now
    u8 layer;                      // RmDraw.layer for draws emitted now
    bool dirty;                    // the material changed since the last draw was opened
    s32 depth;
    u32 ntris, nwarn, unknown_ops;
} Gbi;

void gbi_init(Gbi *g, const GbiMem *mem, RmModel *out);
// Material objects for the lists run next (segment 0x0E). n may be 0.
void gbi_set_mobjs(Gbi *g, const GbiMObj *mobjs, s32 n);
// Reset the RDP/RSP state to what a drawer sets before calling a model's lists.
void gbi_reset_state(Gbi *g, u32 geom, u32 om_h, u32 om_l);
// Interpret one display list (vaddr) with its vertices bound to palette slot `bone`.
void gbi_run(Gbi *g, u32 dl, u8 bone);

// Decode an N64 texture from memory (fmt/siz as the RDP's G_IM_FMT_*/G_IM_SIZ_*), rows of
// `stride` bytes; CI formats read `tlut` (RGBA16, or IA16 with tlut_ia). `tmem_swizzled`: odd rows are
// stored with their 32-bit words swapped in each 64-bit pair, the layout TMEM keeps them in (data a
// game loads with a zero-dxt LoadBlock, like SSB64's sprites). Returns malloc'd RGBA8.
u8 *gbi_decode_image(const GbiMem *m, u32 addr, u32 fmt, u32 siz, u32 w, u32 h, u32 stride, u32 tlut, bool tlut_ia,
                     bool tmem_swizzled);
