// mesh_priv.h — what the model pass's two backends share (mesh_gl.c, mesh_gpu.c): the object structs, the state the setters
// keep, the material key and the specialised GLSL's header. Private to engine/render (the app sees mesh.h only).
//
// mesh.h's functions live in mesh_gl.c; on the gpu backend (gfx_gl_active false) each one that touches a backend object
// forwards to its mesh_gpu_* twin in mesh_gpu.c, so the GL path runs exactly the code it always did. The GLSL body is ONE string
// (mesh_glsl_src), compiled by both: GL as it is, the gpu backend through the dialect rewrite (gfx_shader.h).
#pragma once
#include "mesh.h"

// ---- the material's structure (what a specialised program fixes) ----
typedef struct ProgKey {
    u32 flags;
    u8 has, chan, rc, nst;
    u8 texgen[RM_MAPS];
    u8 cc[16];
    s8 pmap[2];
    u8 _pad[2];
    struct { u8 cin[4], ain[4], cop, aop; s8 map; u8 tswap; } st[RM_STAGES];
} ProgKey;
#define MESH_SPEC_FLAGS (RM_LIT | RM_ALPHA_TEST | RM_TWO_CYCLE | RM_TEXGEN | RM_SHADE | RM_FOG | RM_STAGED | RM_GX_SPEC | RM_PIXEL | RM_SKYGLOW | RM_BAKED | RM_WATER | RM_SHADOW_RECV | RM_POINT)
// A MeshProgRec's contents (mesh.h): the key and what of the draw picks its pipeline states (mesh_gpu.c mk_state).
#define MESH_REC_DFLAGS (RM_ZTEST | RM_ZWRITE | RM_BLEND | RM_BLEND_SUB | RM_ZWRITE_BLEND | RM_CULL_BACK | RM_CULL_FRONT | RM_DECAL)
typedef struct ProgRec {
    ProgKey key;
    u32 dflags;            // the draw's flags & MESH_REC_DFLAGS
    u8 bsrc, bdst, layer2, _pad;   // blend factors (RM_BF_*), layer >= 2
} ProgRec;
_Static_assert(sizeof(ProgRec) <= MESH_PROGREC_BYTES, "MESH_PROGREC_BYTES");
void mesh_progrec_make(ProgRec *r, const RmDraw *d);
void mesh_progrec_draw(const ProgRec *r, RmDraw *d);   // a stand-in draw with the record's state fields (the rest zero)
void mesh_prog_key(ProgKey *k, const RmDraw *d, int has, int rc);
u64 mesh_prog_hash(const ProgKey *k);
int mesh_draw_has(const RmDraw *d);          // the maps a draw samples (a bit each)
char *mesh_spec_header(const ProgKey *k);    // "#define SPEC 1" + the constants + SPEC_STAGES; malloc'd
const char *mesh_glsl_src(void);             // the model pass's body (both stages)

void mesh_flat_recolor(RmDraw *d, s32 src, const f32 *xf);   // a flat draw's colour source moved by a region's transform (CPU side)

// ---- state the setters keep (mesh_set_*), read by both backends ----
typedef struct MeshShared {
    int capture;
    u32 cap_tag;            // mesh_set_capture_tag: the SLOT layer's tag
    f32 wire_p[12];         // mesh_set_capture_wire
    f32 shed_p[MESH_SHED_N * 4];   // mesh_set_shed
    f32 shx_p[MESH_SHED_SEGS * 4]; // mesh_set_shed_bones
    MeshTarget *shed_anc;          // mesh_set_shed_anchors
    f32 win_p[MESH_WIN_N * 4];     // mesh_set_wire_in
    MeshTarget *win_anc;           // its anchors
    u32 win_next, win_lim;         // mesh_wire_in_restart: the next draw's anchor base, the range's end
    MeshLook look;
    MeshOverlay ovl_next;
    bool depth_behind, suppress, image_over_depth;
    bool lazy_programs;     // mesh_set_lazy_programs: an upload doesn't queue its materials' programs
    bool xray_both;         // mesh_set_wire_xray_both: the WIRE_XRAY layer draws back faces too
    f32 wtr_p[MESH_WTR_N * 4];     // mesh_set_wire_trace
    MeshTarget *wtr_data;          // its lines
    const f32 *rc_xf;       // mesh_set_recolor's table for the next mesh_draw
    u32 rc_n;
    const MeshGpu *skip_g;  // mesh_set_draw_skip: that model's draws with skip[d] != 0 left out until cleared
    const u8 *skip;
    u32 skip_n;
    bool layer_on;          // mesh_set_part_layer: only each part's draw `layer` (the last layer: its draws from there on)
    u32 layer, nlayers;
} MeshShared;
extern MeshShared g_msh;

// An additive draw (source alpha onto one: a glow, a glass shell's shine, Olimar's helmet) in the capture layers (u_capo 2): its light
// adds over what is behind, so in the albedo its coverage is its brightness (the premultiplied colour of light over nothing, not its
// alpha), and it has no surface in the data layers (NORMAL..SLOT). As an ordinary blend it wrote a dark shell with full coverage
// where nothing was behind, and its surface replaced the face's in the normal, position and region layers (the face lit and
// occluded as the shell).
static inline bool mesh_draw_additive(const RmDraw *d)
{
    return (d->flags & RM_BLEND) && !(d->flags & RM_BLEND_SUB) && d->blend_dst == RM_BF_ONE && d->blend_src != RM_BF_ZERO;
}

// ---- objects (GL names are u32 = GLuint; the gpu side's handles are opaque here) ----
struct MeshGpu {
    // common
    u32 ntex;
    RmDraw *d, *d0;
    u32 nd;
    RmPart *p;
    u32 np;
    u8 *dreg;
    f32 (*dfog)[8];        // mesh_set_draw_fog: per draw {start, end, min, max, r, g, b, on}; NULL: none set
    size_t bytes;
    u8 *tex_levels;        // per texture: the mip levels uploaded (RmTexture.levels; 0 or 1: level 0 alone)
    // GL
    u32 vao, vbo;
    u32 *tex;
    u32 *tex_target;
    u32 *rmap;
    // gpu (mesh_gpu.c)
    struct GpuMesh *x;
    // the vertices kept for a wireframe (mesh_wire_retain; meshwire.h), NULL none
    struct MeshWireSrc *wire;
};
struct MeshImage { u32 tex; u32 w, h; void *gt; bool filter, repeat; };
struct MeshLut { u32 tex; void *gt; };
struct MeshTarget {
    u32 fbo, tex, depth;
    u32 w, h;
    bool fl;
    int prev_fbo, prev_vp[4];
    unsigned char prev_scissor;
    void *gt;   // gpu: the GfxTarget
    void *rb;   // gpu: its GfxReadback (mesh_target_read_start)
};

// ---- the gpu backend (mesh_gpu.c; compiled with SM_GPU, stubs otherwise) ----
bool mesh_gpu_init(void);
void mesh_gpu_shutdown(void);
void mesh_gpu_frame_end(void);
void mesh_gpu_programs_pump(f64 budget_ms);
u32 mesh_gpu_programs_pending(void);
void mesh_gpu_programs_want(const RmModel *m);
void mesh_gpu_programs_want_target(const RmModel *m);
void mesh_gpu_programs_stats(u32 *n, u32 *failed, f64 *compile_ms);
u64 mesh_gpu_identity(void);
MeshWarm *mesh_gpu_warm(const MeshProgRec *recs, u32 n);
int mesh_gpu_warm_poll(MeshWarm *w, f64 *ms);
u32 mesh_gpu_warm_pipelines(void);
bool mesh_gpu_have(const MeshProgRec *r);
MeshGpu *mesh_gpu_upload_begin(const RmModel *m);
bool mesh_gpu_upload_step(MeshGpu *g, const RmModel *m, MeshUploadCursor *cur, size_t max_bytes);
void mesh_gpu_destroy(MeshGpu *g);
void mesh_gpu_set_regions(MeshGpu *g, s32 tex, const u8 *ids, u32 w, u32 h);
void mesh_gpu_draw(MeshGpu *g, const u32 *parts, u32 nparts, const Mat43 *bones, u32 nbones, const MeshView *v);
void mesh_gpu_draw_instanced(MeshGpu *g, const u32 *parts, u32 nparts, const Mat43 *bones, u32 nbones, const MeshView *v, const MeshInst *inst, u32 n);
void mesh_gpu_clear_color(f32 r, f32 g, f32 b);
void mesh_gpu_clear_depth(void);
void mesh_gpu_clear_depth_masked(void);
MeshLut *mesh_gpu_lut_create(const u8 *rgb, u32 n);
void mesh_gpu_lut_destroy(MeshLut *l);
MeshLut *mesh_gpu_ibl_create(const u8 *rgba, u32 w, u32 h);
MeshTarget *mesh_gpu_target_create(u32 w, u32 h, bool fl);
bool mesh_gpu_target_read(MeshTarget *t, f32 *rgba);
bool mesh_gpu_target_write(MeshTarget *t, const f32 *rgba, u32 rows);
bool mesh_gpu_target_read_start(MeshTarget *t);
int mesh_gpu_target_read_poll(MeshTarget *t, f32 *rgba);
uintptr_t mesh_gpu_target_native(const MeshTarget *t);
uintptr_t mesh_gpu_blank_native(void);
void mesh_gpu_target_clear(MeshTarget *t, f32 r, f32 g, f32 b, f32 a);
void mesh_gpu_target_destroy(MeshTarget *t);
bool mesh_gpu_set_flip(bool on);   // (the pass's flip for the meshes; returns the old)
void mesh_gpu_target_begin(MeshTarget *t, f32 r, f32 g, f32 b);
void mesh_gpu_target_end(MeshTarget *t);
void mesh_gpu_target_begin_load(MeshTarget *t);
void mesh_gpu_set_texture_target(MeshGpu *g, s32 tex, const MeshTarget *t);
void mesh_gpu_viewport(s32 x, s32 y, s32 w, s32 h, bool clear_depth);
void mesh_gpu_scissor(bool on, s32 x, s32 y, s32 w, s32 h);
void mesh_gpu_viewport_mask(const f32 *xy, s32 n);
void mesh_gpu_viewport_get(s32 out[4]);
void mesh_gpu_viewport_reset(u32 fb_w, u32 fb_h);
void mesh_gpu_viewport_forget(void);
MeshImage *mesh_gpu_image_upload(const RmImage *im, bool filter, bool repeat);
MeshImage *mesh_gpu_image_update(MeshImage *im, const u8 *rgba, u32 w, u32 h);
void mesh_gpu_image_destroy(MeshImage *im);
void mesh_gpu_image_draw(const MeshImage *im, const f32 clip[4], const f32 uv[4], const f32 tint[4]);
