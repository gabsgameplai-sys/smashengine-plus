// mesh.h — the model pass (FRONTEND §3.5): draws render models (rmodel.h) skinned by a bone
// palette, with an N64-style material (two-cycle colour combiner, vertex colour or one directional
// light, texture filter and wrap, alpha test/blend). GL 3.3 core / GLES 3.0 (mesh_gl.c).
//
// Render-side only. The bone palette is supplied per draw from whatever the caller poses the model
// with (the sim's joint matrices in a match, a demo pose on the menus); nothing here reads or
// writes sim state.
#pragma once
#include "meshlook.h"
#include "rmodel.h"
#include "sm_hit.h"   // Mat43

typedef struct MeshGpu MeshGpu;
typedef struct MeshLut MeshLut;
typedef struct MeshTarget MeshTarget;

// A light for RM_STAGED draws (GX lights, evaluated per vertex as GX does: colour times the clamped
// N.L times the angle attenuation (a0 + a1 cos + a2 cos^2, clamped at 0) over the distance
// attenuation (k0 + k1 d + k2 d^2), cos between the spot direction and the light-to-vertex ray).
#define MESH_MAX_LIGHTS 8
enum { MESH_LIGHT_INFINITE, MESH_LIGHT_POINT, MESH_LIGHT_SPOT };
typedef struct MeshLight {
    u8 type;                   // MESH_LIGHT_*
    bool diffuse, specular;    // lights channel 0 / is the highlight's light (channel 1)
    f32 col[3];
    Vec3 pos;                  // world: point/spot position; infinite: the unit direction toward the light
    Vec3 dir;                  // spot: its unit direction
    f32 a[3], k[3];
} MeshLight;

// Fog (RM_FOG draws; GX's fog of eye depth, applied to the colour before blending).
// MESH_FOG_S4: Smash 4's per-material distance fog, each draw's own (mesh_set_draw_fog; the view's fog fields are unused).
enum { MESH_FOG_NONE = 0, MESH_FOG_LIN = 2, MESH_FOG_EXP = 4, MESH_FOG_EXP2 = 5, MESH_FOG_REVEXP = 6, MESH_FOG_REVEXP2 = 7, MESH_FOG_S4 = 16 };

typedef struct MeshView {
    f32 view_proj[16];         // column-major, world -> clip
    f32 view[16];              // world -> eye (normals for environment mapping)
    Vec3 light_dir;            // world space, toward the light, normalized
    f32 light_col[3], ambient[3];
    f32 tint[4];               // multiplied into every output colour (fades)
    bool no_depth;             // draw without the depth buffer (layered backgrounds)
    bool xlu_only, opa_only;   // restrict to translucent / opaque draws
    bool mirror;               // the palette mirrors (negative determinant): front faces turn clockwise
    // GameCube/Wii scene lights (0: light_dir / light_col above). ambient stays the ambient light.
    u8 nlights;
    MeshLight lights[MESH_MAX_LIGHTS];
    u8 fog_type;               // MESH_FOG_* (0 none)
    bool fog_range;            // range-adjusted fog (GXSetFogRangeAdj): depth as the horizontal distance
    f32 fog_start, fog_end;    // eye-space distances
    f32 fog_col[3];
    f32 tex_proj[16];          // world -> (s, t, ripple, q) for RM_TG_PROJ maps (a projected render target), column-major; ripple: a
                               // phase in radians, the lookup shifted sideways by 0.0025 x its sine (0: none; Fountain of Dreams' water)
    // A stage's own lighting for RM_PIXEL draws (research/sm4sh/graphics.md, research/ultimate/graphics.md). amb_mode 0:
    // the stand-in (the ambient light with a sky/ground fall-off). 1: a sky/ground hemisphere for the ambient (amb_sky,
    // amb_ground) and one for the fresnel (fres_sky, fres_ground, times each material's fresnel colour: Smash 4's
    // light.bin). 2: the ambient as L1 spherical harmonics, per channel sh[c] = (x, y, z, constant) dotted with
    // (world normal, 1), and the scene's rim colour and amount (rim_scene: Ultimate's CustomVector8). linear: the
    // ambient and lights are linear light (the diffuse light is encoded before it multiplies the sRGB albedo, so the
    // product is the linear one; the highlight is added in linear). All zero: unchanged.
    u8 amb_mode;
    bool linear;
    // with linear: Ultimate's fighter shading in the game's units (claim ult.shader.fighter-light): the occlusion on the ambient only and
    // the game's tone map on the graded colour (the scene stored at half, encoded, the LUT, x 1.3703)
    bool game_light;
    f32 amb_sky[3], amb_ground[3], fres_sky[3], fres_ground[3];
    f32 sh[3][4];
    f32 rim_scene[4];
    f32 char_shadow[3];        // Smash 4's character shadow colour (light_set_param.bin; RmDraw.s4 soft lighting), 0: 0.3
    // Smash 4's light areas (area_light.xmb), for the caller drawing each fighter: a box (centre xyz, half extents xyz)
    // and the factors on amb_sky and amb_ground (rgb each) for a fighter standing in it. Not read by mesh_draw.
    u8 s4_nareas;
    f32 s4_area[4][12];
    f32 s4_refl[3];            // Smash 4's reflection colour (light.bin's fifth track), 0: white
    f32 s4_cube[6][4];         // Smash 4's reflection map: the stage's cube, each face's mean (+X -X +Y -Y +Z -Z, world), [0][3] 0: none (the ambient stands in)
    const MeshLut *lut;        // a colour grading LUT over every RM_PIXEL draw's colour (NULL none; Ultimate's post)
    f32 bake_dir[4];           // RM_BAKED: the direction toward the stage's sun (world; w: 1 when set)
    f32 bake_col[4];           // its colour / pi in the game's units (rgb) and our scene's gain (a)
    f32 sky_sun[4];            // Ultimate's sky dome (RM_SKYGLOW): the direction toward the sun (world) and the glow exponent
    f32 ufog[4];               // Ultimate's scene fog (fog_type 8, claim ult.shader.scene-fog): near, far, bias, max of CustomVector13; fog_col the haze in linear light
    f32 sky_glow[4];           // the glow's linear colour in our scene's units (w: 1 when set)
    const MeshLut *ibl;        // Ultimate's stage reflection cube as a 2D atlas (mesh_ibl_create; NULL: the ambient stands in)
    f32 ibl_k[2];              // its HDR range, and the specular gain on it
    bool hdr;                  // with lut: the target is floating point, so colour above 1 (emission) is kept, not clamped (the bloom's input)
    // Ultimate's sun shadow (claim ult.shadow.vsm): the casters drawn from the light with MESH_CAPTURE_DEPTH into `shadow` (a float
    // target, a light-eye position per texel, alpha 1 where covered); RM_PIXEL draws read it as the game's variance shadow
    // (the 3x3 mean of the depth and its square, Chebyshev's bound to the 4th power) on their key light and RM_BAKED's sun.
    // NULL: none. shadow_m: eye space -> the light's clip space, column-major; shadow_p: x the map's size in texels, y the
    // light eye's near (depth is -z), z 1 / (far - near), w on above 0.5: 1 + the floor RM_SHADOW_RECV materials keep in shadow.
    // z < 0: a projected silhouette instead of a variance shadow (Melee's lbShadow): the term is 1 - the casters' 3x3 coverage, no depth.
    // x < 0 (its size negated): the RM_SHADOW_RECV materials take the term alone, the lit ones' key light not (Melee, Smash 4).
    const MeshTarget *shadow;
    f32 shadow_m[16];
    f32 shadow_p[4];
    // x above 0.5: nothing below the world height y is drawn (a fighter shown on no floor: the select screen's and the baked
    // portraits', where props the game sinks into the stage (a planted sword, a plucked Pikmin, a pipe) would show whole)
    f32 clip_below[2];
} MeshView;

bool mesh_init(void);
void mesh_shutdown(void);
// The frame's end (after gfx_frame_submit): the per-draw tables' textures (bone palettes, recolour tables) are
// written once a frame and reused MESH_FRAMES_IN_FLIGHT frames later, an identical table within a frame shares
// one upload (mesh_gl.c "TexPool"); also flushes the frame to the GPU. A loop drawing frames calls it once each
// frame; without it the pools grow to their limit and then reuse their oldest (correct, the driver may wait).
void mesh_frame_end(void);

// The model pass's programs specialised per material (mesh_gl.c "specialised programs"). A model's are queued
// when it's uploaded, a material met in a draw on its first use; until its program is built the shared one
// draws it. mesh_draw builds at most one a frame; pump builds the queued ones for up to budget_ms (a loading
// screen's: 0 is mesh_draw's budget). pending counts them; stats: built, failed, total compile time.
// defer(true) (a match being played): mesh_draw builds at most one every 250 ms, for materials actually drawn (a model
// that arrives mid-match); the rest wait for the next pump. A build takes 6 to 15 ms of the main thread.
// $SM_MESH_UBER=1 draws everything with the shared program (comparisons).
// $SM_MESH_DUMP=DIR writes each specialised program's source as the GL backend compiles it (DIR/fs_<key>.frag, DIR/mesh.vert),
// for tools/dev/glsl_index_check.py.
void mesh_programs_pump(f64 budget_ms);
u32 mesh_programs_pending(void);
void mesh_programs_defer(bool on);
// True when the pending programs build off the main thread and a draw meanwhile uses the shared program (GL with glcompile's thread):
// a loading screen may go on before they are all built (the gpu backend skips a draw until its pipeline is built: false there).
bool mesh_programs_background(void);
// Queue a model's materials' programs (mesh_upload does; a model drawn later, e.g. an effect, ahead of its upload).
void mesh_programs_want(const RmModel *m);
void mesh_programs_stats(u32 *n, u32 *failed, f64 *compile_ms);
// A model that is also drawn into a MeshTarget (Melee's reflection): the gpu backend builds its pipelines for those passes too (a target
// pass is flipped: its own pipeline states). Call after mesh_upload; no-op on GL.
void mesh_programs_want_target(const RmModel *m);
// While on, mesh_upload / mesh_upload_begin don't queue the model's programs (a model that may never be drawn: the stage under the
// SIMPLE graphics, app/simplegfx.h). If it is drawn later, its draws build them then (GL: one at a time in a match, the shared program
// meanwhile; the gpu backend: in the background, the draws skipped until they are built).
void mesh_set_lazy_programs(bool on);

// ---- programs ahead of their models (the shader job: app/shaderjob.h; docs/sdl_gpu_port.md "The shader job") ----
// A record is what one draw needs of the model pass: its material key (the specialised program) and the parts of its flags
// and blend factors that pick its pipeline states. Records come from the game files alone (no backend, no driver), so a
// game's set is made once (portraitbake --progset, and every run's uploads) and kept in the import cache.
#define MESH_PROGREC_BYTES 192
#define MESH_PROGREC_VERSION 1   // bump when the record's meaning changes (ProgKey's fields, the state bits kept)
typedef struct MeshProgRec { u8 b[MESH_PROGREC_BYTES]; } MeshProgRec;
u64 mesh_progrec_key_hash(const MeshProgRec *r);   // its program's (records of one material share it)
u64 mesh_progrec_hash(const MeshProgRec *r);       // the whole record's
// Every record a model upload (or mesh_programs_want) meets, with the tag set at the time (mesh_programs_tag); main thread.
typedef void (*MeshProgObserver)(void *user, u32 tag, const MeshProgRec *r);
void mesh_programs_observe(MeshProgObserver fn, void *user);
u32 mesh_programs_tag(u32 tag);   // sets the tag the observer gets (the caller's meaning); returns the old one
// The records of a model's draws (dedup is the caller's); n up to max, returns how many it has.
u32 mesh_progrecs(const RmModel *m, MeshProgRec *out, u32 max);
// What the built code depends on besides the record: the GLSL body, this module's and the shader chain's versions, the
// backend and the driver (renderer and driver version strings). A cache of "built on this machine" facts keys on it.
u64 mesh_programs_identity(void);
// Build one material's program and the pipelines of its records ahead, on a low-priority worker, for the drivers' own
// caches (Metal, Vulkan, D3D12: the pipelines are made and released; GL: the program's binary is kept in the import cache).
// The live tables aren't touched: a match later finds the program in the caches (a SPIR-V hit, the driver's hit, a GL binary).
// All of recs[0..n) must share their key (mesh_progrec_key_hash). poll: 0 running, 1 built, -1 failed (and frees it);
// *ms is the worker time it took.
typedef struct MeshWarm MeshWarm;
MeshWarm *mesh_programs_warm(const MeshProgRec *recs, u32 n);
int mesh_programs_warm_poll(MeshWarm *w, f64 *ms);
u32 mesh_programs_warm_pipelines(void);   // pipeline states the warm-aheads made so far (SDL_GPU; GL has none)
// The live path's view: true when this record's program is already in this run's tables (nothing to warm).
bool mesh_programs_have(const MeshProgRec *r);

// The wireframe of a frame (meshwire.h: the match-end transition). While retain is on, a model uploaded keeps a compact
// copy of its vertices (position and palette slot, 14 bytes a vertex) for its life; while a meshwire recording is open,
// mesh_draw adds such a model's drawn triangles' edges (not inside a MeshTarget, a capture or suppress).
void mesh_wire_retain(bool on);
// A part's bounds in world space under a palette, from the vertices a wire-retaining upload keeps (false: none kept, or no vertices).
bool mesh_part_bounds(const MeshGpu *g, u32 part, const Mat43 *pal, u32 npal, f32 mn[3], f32 mx[3]);

// Upload a model (vertices, textures). The RmModel may be freed afterwards.
MeshGpu *mesh_upload(const RmModel *m);
// The same in steps, so a frame can bound its upload time (FRONTEND §3.5 "Async import"): begin uploads
// the vertices, draws and parts and makes the texture names; each step uploads texture rows (in strips
// of whole rows, at least one) until about `max_bytes` went up, resuming where the last one stopped.
// True when every texture is up. The RmModel must stay alive and unchanged until then; the model
// must not be drawn before.
typedef struct MeshUploadCursor { u32 tex, row; } MeshUploadCursor;
MeshGpu *mesh_upload_begin(const RmModel *m);
bool mesh_upload_step(MeshGpu *g, const RmModel *m, MeshUploadCursor *cur, size_t max_bytes);
void mesh_destroy(MeshGpu *g);
size_t mesh_gpu_bytes(const MeshGpu *g);

// Draw some of a model's parts with a bone palette (nbones Mat43, slot = RmVertex.bone; bones NULL:
// the palette the previous mesh_draw uploaded, e.g. a stage drawn in several passes). Opaque draws
// first, then cut-outs, then translucent ones, unless the view restricts it.
void mesh_draw(MeshGpu *g, const u32 *parts, u32 nparts, const Mat43 *bones, u32 nbones, const MeshView *v);
// One model in one pose drawn n times, each copy moved by its own world transform (a wallpaper of tiny fighters: one posing, one set-up of
// each draw, one instanced draw call per chunk of MESH_INST_MAX copies). inst[i].r[c] is row c of the 3x4 transform M applied to the
// posed world position and normal (rotation, uniform scale, translation); the lighting follows the normals, so each copy is lit as the body
// would be there. The view is shared (the camera and the lights).
#define MESH_INST_MAX 40
typedef struct MeshInst {
    f32 r[3][4];
} MeshInst;
void mesh_draw_instanced(MeshGpu *g, const u32 *parts, u32 nparts, const Mat43 *bones, u32 nbones, const MeshView *v, const MeshInst *inst, u32 n);
// Replace the material of part `part`'s draws with a template (an animated material, evaluated
// render-side each frame): everything but each draw's vertex range and cull flags. NULL restores
// the material the part was uploaded with.
void mesh_set_part_material(MeshGpu *g, u32 part, const RmDraw *tmpl);
// Set draw `draw`'s (the model's draw index, RmModel.d) texture matrix for map `map` (RmDraw.texmtx: 6 floats), e.g. an
// animated UV scroll evaluated render-side each frame. It stays until set again.
void mesh_set_draw_texmtx(MeshGpu *g, u32 draw, u32 map, const f32 *mtx);
// The same for every draw of part `part` (after mesh_set_part_material, which replaces the matrices too).
void mesh_set_part_texmtx(MeshGpu *g, u32 part, u32 map, const f32 *mtx);
// The subsurface and program-flag values of part `part`'s draws (RmDraw.sss, sss2; Ultimate's eyes per motion: claim ult.model.eye-shade).
void mesh_set_part_shade(MeshGpu *g, u32 part, const f32 *sss, const f32 *sss2);
// More per-draw state set render-side each frame (it stays until set again): the model texture map `map` of draw `draw` shows
// (a flipbook; -1 none) and the constant RGBA of program stage `stage` (RmStage.k: a colour gain).
void mesh_set_draw_tex(MeshGpu *g, u32 draw, u32 map, s32 tex);
void mesh_set_draw_stage_k(MeshGpu *g, u32 draw, u32 stage, const u8 *rgba);
// Draw `draw`'s fog under a MESH_FOG_S4 view (an RM_FOG draw): p = {start, end, min, max} (the eye distance's smoothstep
// between start and end, clamped to [min, max], mixes the colour toward rgb). p NULL: no fog on that draw.
void mesh_set_draw_fog(MeshGpu *g, u32 draw, const f32 *p, const f32 *rgb);
// A model's part table (the draws of each part), as uploaded.
u32 mesh_part_count(const MeshGpu *g);

// The themes' recolour (FRONTEND §3.18, skinlabel.h). A model texture may carry a region map (u8 region ids,
// w x h, rows top first, sampled nearest in the texture's own UV space; ids NULL removes it). A draw whose albedo
// (map 0 of an RM_STAGED draw) has one is recoloured per region, before lighting, by the transforms the next
// mesh_draw is given with mesh_set_recolor: per region SK_XF (8) floats, m00 m01 m10 m11 ta tb ls lo, applied to
// the texel's OKLab colour as ab' = M ab + t, L' = ls L + lo (the identity leaves a region alone). Normal and
// PRM maps are never touched. mesh_set_recolor's table holds for that one mesh_draw (NULL / 0: none).
void mesh_set_regions(MeshGpu *g, s32 tex, const u8 *ids, u32 w, u32 h);
void mesh_set_recolor(const f32 *xf, u32 nregions);
// Flat draws (skinbuild.h): per draw a region id (ids[ndraws], 0 none; NULL removes them). A draw with one is
// recoloured through its colour source instead of its albedo's map: the constant it takes its colour from (N64
// primitive or environment colour, a stage's colour constant) moved by that region's transform on the CPU, or its
// vertex colours in the vertex stage, before lighting; its textures are left alone. Also on N64 draws, whose tile 0
// takes a region map like a staged draw's map 0.
void mesh_set_draw_regions(MeshGpu *g, const u8 *ids, u32 ndraws);

// Capture (the baked portraits, research/ui/baked_portraits.md): until set back to OFF, every mesh_draw writes one
// layer of the picture instead of its colour, for a float target (mesh_target_create_float):
//   ALBEDO    the colour as a white light leaves it (each channel's lighting 1, no highlight, no rim), alpha blended
//             as usual into a target cleared to 0: premultiplied colour, coverage alpha (an opaque draw's alpha is 1)
//   NORMAL    the eye-space unit normal (normal maps applied; a draw without normals: its face's)
//   POSITION  the eye-space position
//   REGION    the recolour's region id (map 0's region map, a colour layer's over it, a flat draw's), every region map
//             bound under the identity whatever mesh_set_recolor said; 0 none
//   SPECULAR  the highlight alone (RM_PIXEL's GGX and environment terms times their Fresnel; GX's specular channel)
//   WIRE      the triangles' edges (the night replay's wireframe look): r the coverage of a line mesh_set_capture_tag / 16 pixels wide
//             (faded where the triangles shrink to a few pixels), g 1 on a surface; depth-tested, so only the nearest surface's
//             lines (hidden-line). WIRE_XRAY: the lines alone, no depth test (every edge, back faces culled as drawn). Non-indexed
//             triangle lists only (the barycentric corner is the vertex index mod 3).
//   SLOT      the bone layer: the front surface's palette slot (RmVertex.bone of the triangle's provoking vertex) in r and the
//             tag mesh_set_capture_tag last set in g (the caller's: which model, which palette), 0 in b; the baked portraits'
//             pop-out mask and the pose studio's bone picking
// The data layers (NORMAL..SPECULAR) are unblended: a translucent draw writes where its alpha is at least 0.5.
// Presentation tooling only: a game's own rendering never sets it.
enum { MESH_CAPTURE_OFF, MESH_CAPTURE_ALBEDO, MESH_CAPTURE_NORMAL, MESH_CAPTURE_POSITION, MESH_CAPTURE_REGION, MESH_CAPTURE_SPECULAR,
       MESH_CAPTURE_DEPTH /* the eye position like POSITION, without the lighting (a shadow map's casters) */, MESH_CAPTURE_SLOT,
       MESH_CAPTURE_WIRE, MESH_CAPTURE_WIRE_XRAY, MESH_CAPTURE_ANCHOR /* mesh_set_wire_in's anchor pass (below) */ };
void mesh_set_capture(int mode);
int mesh_capture(void);
// The SLOT layer's tag for the draws from now on (until set again; 0 at start): the caller's id of what it draws.
void mesh_set_capture_tag(u32 tag);
// The WIRE layers' depth falloff and layer weights (three vec4s, kept until set again; all zero = no falloff and no layer weights is NOT meant: pass ones):
//   [0] eye depth of the full-strength mark, 1 / (far - near), the line width and the strength at the far mark (relative, 1 = unchanged)
//   [4] the stage's width and strength scale, the backdrop's width and strength scale (blended in by depth past the stage)
//   [8] the depth fraction where the backdrop's share starts (it is whole 0.3 on), the reveal's band (depth fractions; > 0: the front sweeps
//       near to far and the near side shows, < 0: far to near, 0: no reveal), 1 when the draws are the fighters (the stage's scales do not
//       apply), the reveal's front (2026-12-18)
// The layer's alpha says which: 1 a fighter's line, 0.5 the stage's or the backdrop's.
void mesh_set_capture_wire(const f32 p[12]);
// The shed (2026-12-18, the wire close-up): the draws become the shed pieces of one fighter. Of the triangles inside a sphere (the fighter's), a hashed share
// is carried off whole (one rigid motion for its three corners: turned about a hashed axis, scaled down) to a place on a burst round a point or on a trail
// of points, and every other triangle vanishes; whatever the capture layer, so the layers agree. Kept until set again; zero at start (off). MESH_SHED_N vec4s
// (the draws' units): [0] the hit point xyz, the burst's radius (0: off); [1] the fighter's sphere xyz, radius; [2] how far out the burst is (0..1 and on),
// the seed, the clock (seconds), the tumbling's rate (radians a second); [3] the burst's share of the triangles, the trail's share, the trail's point count
// (2..7), the trail's width; [4] the pieces' smallest and largest scale, the longest piece drawn (its longest side's height in the target's pixels; 0 no limit); [5..11] the trail's points, the hit point's first.
//
// The LIMB mode (2026-12-21, the wire close-up's scenes; GPU backend, GL zeroes it), when [4].w is 1 (the pieces) or 2 (the body with holes):
// of the extremities' triangles (by the nearest of the bone segments mesh_set_shed_bones gave, flagged extremity or core) a hashed share
// comes off as one rigid piece each. The shed anchors (mesh_set_shed_anchors) hold anchor passes of the fighter at `n` ticks along its path
// (the first the detach tick, the last the shown one), one range of `stride` triangles each; a triangle's own texel in each range is at its
// number in the draw's wire-in range (mesh_wire_in_restart, so the wire-in must be on) less a base. A piece leaves at a hashed point on the
// path (between two samples), so the pieces lie strewn along it, and lies still where its velocity took it: the path's velocity there (the
// samples' difference over their ticks, times a gain, plus an added velocity), capped, plus a hashed sideways share of that speed, times a
// length (a hashed share 0.3..1 of it), soft-capped; at a fixed hashed turn. The only motion is a slow expansion of every piece's place
// away from the point of impact on the clock. The pieces are drawn with the fighter as it was at the
// detach tick (a piece is its triangle's shape then, turned about its anchor); the body is drawn as it is shown, the pieces' triangles
// collapsed out of it (holes). [0].x the samples' count n (2..8), .w on; [1] the share of the extremities' triangles, the stride (triangles),
// the clock (seconds), the most turn (radians; a hashed share 0.25..1 of it, either way); [2] xyz a velocity added to every piece (units a tick), w the path velocity's gain;
// [3] the seed, the bones' joints' count, the most speed (units a tick), the base subtracted from a triangle's number; [4] the pieces'
// smallest and largest scale, the longest piece drawn (px; 0 all), the mode; [5] the scatter's length (ticks of the velocity), its soft
// cap (units; 0 none), the sideways share, the expansion (share of the distance from the impact a second); [6] xyz the point of impact
// (units), -; [7..8] the ticks between samples i and i+1 (seven).
#define MESH_SHED_N 12
void mesh_set_shed(const f32 p[MESH_SHED_N * 4]);
// The LIMB mode's bones: joints (at most MESH_SHED_SEGS, a vec4 each: the place xyz in the draws' units, w = the parent's index in this
// list (63: none) + 64 when the bone from the joint to its parent is an extremity's); each joint with a parent is a segment.
#define MESH_SHED_SEGS 32
void mesh_set_shed_bones(const f32 *joints, u32 n);
// The LIMB mode's anchors (a MESH_CAPTURE_ANCHOR target, MESH_WIN_ANC_W wide; NULL none). Sampled by the draws while set.
void mesh_set_shed_anchors(MeshTarget *anchors);
// The wire-in (2026-12-20, the wire close-up's animate-in; GPU backend, GL ignores it): every triangle comes in as one rigid piece. A vertex shader
// has only its own vertex, so the three corners agree on a per-triangle anchor first: with MESH_CAPTURE_ANCHOR the draws write, into `anchors`
// (a mesh_target_create_float of MESH_WIN_ANC_W x rows), one texel per triangle (one corner's world position, and the triangle's number + 1 in a)
// at the triangle's number (gl_VertexID / 3 plus a base each mesh_draw call is given in turn since mesh_wire_in_restart). Every later draw
// (the other captures) reads its triangle's texel, so the three corners hold the same pivot, sweep time and motion: the piece starts turned about
// a hashed axis through the pivot, scaled, offset and transparent, and eases (no overshoot) into place and full strength once the screen's
// diagonal sweep (top left first) reaches the pivot. A shed piece (mesh_set_shed) uses its own place on the burst as the anchor. Off (and the
// frame as without it) when p[3] is 0. MESH_WIN_N vec4s (the draws' units): [0] the clock since the start (seconds), the sweep's span
// (seconds the front takes across the screen), a piece's flight (seconds), on (1); [1] the hashed delay's span (seconds), the target's aspect,
// the seed, the start scale (1 none); [2] the turn (radians, up to), the offset (world units, up to), the anchor target's rows, -; [3] where the
// sweep starts and ends on the screen's diagonal (0 the top left corner, 1 the bottom right: the drawn things' extent, so no time is spent on
// empty screen), the direction (0 in; 1 OUT: the reverse, each piece leaving its place as the same top-left-first sweep reaches it), -.
#define MESH_WIN_N 4
#define MESH_WIN_ANC_W 2048u
void mesh_set_wire_in(const f32 p[MESH_WIN_N * 4], MeshTarget *anchors);
// A new pass (before the anchor pass and again before each later pass, which must make the same mesh_draw calls in the same order, so the
// bases repeat): the calls' anchor bases are handed out again from triangle `first`, up to `limit` (a call that would pass it has no anchor:
// its corners move alone). Two ranges let the fighters drawn whole and as the shed pieces hold anchors of their own.
void mesh_wire_in_restart(u32 first, u32 limit);
// The next anchor base mesh_wire_in_restart's range would hand out (after a pass: its first plus the triangles its calls took).
u32 mesh_wire_in_next(void);
// The WIRE_XRAY layer with no face culling (2026-12-21, the wire close-up's see-through wire: the far side's edges, which a back-face
// culled draw leaves out, show too). Kept until set again; off at start.
void mesh_set_wire_xray_both(bool on);
// The traced lines (2026-12-22, the wire close-up's line style; GPU backend, GL ignores it): while on, the WIRE layers draw straight segments
// laid along the surface instead of the triangles' edges. The segments (made on the CPU from the posed triangles: app/wiretrace.h) sit in
// `data` (a mesh_target_create_float, MESH_WIN_ANC_W wide, filled with mesh_target_write) in a grid: a texel a cell (the first entry's texel,
// the entries' count), each entry two texels (the middle xyz and the half length; the unit direction xyz and a phase 0..1). A fragment reads
// its cell's segments and covers the pixels where the eye ray through it passes within half the line's width of one whose nearest point
// is at most `front` in front of the surface or `back` behind it. The places are the line space: the posed vertices before the shed and the
// wire-in move them (the eye is taken back through a piece's rigid motion, so a piece carries its lines). Kept until set again; off at start.
// MESH_WTR_N vec4s (the draws' units): [0] the grid's corner xyz, its cell's side (0: off); [1] the cells across x, y, z, the first cell's
// texel; [2] front, back, the ends' taper (a share of the half length), a shed piece's own edges' strength (0 none); [3] the clock
// (seconds), the drift's reach (units), its rate (radians a second), its turn (a share of the direction).
#define MESH_WTR_N 4
void mesh_set_wire_trace(const f32 p[MESH_WTR_N * 4], MeshTarget *data);
// The anchor pass's corners pass (the traced lines' source; GPU backend): with MESH_CAPTURE_ANCHOR and mesh_set_wire_in's [2].w set to
// k + 1 (k 0..2), each triangle's texel holds its corner k's place (the line space's, xyz) and its number + 1 (w), instead of the anchor.

// The per-game look (meshlook.h, FRONTEND §3.13 "The game look"): until set again, every mesh_draw's colour is graded
// (MeshLook.grade: exposure, white balance, saturation, levels, gamma, contrast, after the shading and before the tint)
// and RM_PIXEL draws take its light factors (specular, rim and its colour, occlusion, wrap; the LUT's gain and strength),
// GX and N64 draws its wrap. The fighters of a game draw under their game's (models.c); NULL or on = false: none (today's
// pixels exactly). Never in a capture.
void mesh_set_look(const MeshLook *l);

// A colour overlay for the next mesh_draw only (a fighter's flash or glow: Melee's ColAnim, melee_colanim.h), after the
// material's colour and before fog: c += c * mul * N.L + add * N.L (a coloured light from `dir`, world space, toward the
// light), then c = mix(c, col.rgb, col.a). NULL or all zero: none. Never in a capture.
// ink[4]: Ultimate's ink on a fighter (Inkling's paint, models.c), last: the ink's colour (rgb) over the share of the body it covers
// (ink[3], 0..1), in blobs fixed to the model (a 3D noise of the vertex's model-space place) and lit on their own.
// linear >= 1 (Ultimate's colour blend, ult_vfx.c uv_overlay): col and add are linear-light values (above 1 allowed) and the terms are applied in
// linear light, the add on the rim (no N.L, no dir): c = mix(c_lin * (1 + mul) + add * (1 - |N.V|)^linear, col.rgb, col.a), encoded again.
// hue[2]: a hue rotation over the final colour (a theme's rainbow on a hit fighter, app/mlgchaos.h): hue[0] the angle (radians) the OKLab
// chroma plane turns by, hue[1] the amount (0: none .. 1: the turned colour, its chroma raised and a wash of the hue's own colour added so a
// grey body shows it too). Applied last, before the look's grade.
typedef struct MeshOverlay {
    f32 col[4];
    f32 add[3], mul[3];
    Vec3 dir;
    f32 ink[4];
    f32 linear;
    f32 hue[2];
} MeshOverlay;
void mesh_set_overlay(const MeshOverlay *o);

// Until set back: depth-tested draws pass where the scene drawn so far is at or in front of them (GEQUAL), with no
// decal offset. A decal laid just under a surface then shows only where that surface (or something nearer) is
// behind it: not over the void past an edge, nor down a platform's front face (models.c's drop shadows).
void mesh_set_depth_behind(bool on);

// Until set back: mesh_image_draw lays its picture only where the depth buffer has something drawn into it since its last clear (a model
// drew there), nowhere else; the pictures themselves write no depth. For an effect over 3D objects that must leave the background drawn
// beneath them alone (the grid mask, backdrop_mask.c). Both backends.
void mesh_set_image_over_depth(bool on);

// Comparison tooling (research/sm4sh/graphics.md): while on, mesh_draw, mesh_clear_color and mesh_image_draw draw
// nothing. The app sets it from $SM_FIGHTERS_ONLY around everything but the fighters (a fighter mask frame).
void mesh_set_suppress(bool on);
// Leave out the draws d of g with skip[d] != 0 (d < ndraws) from g's mesh_draws until cleared (skip NULL). The suits' hidden cloth
// on a model the players share (presentation only).
void mesh_set_draw_skip(const MeshGpu *g, const u8 *skip, u32 ndraws);
// Draw only the draw `layer` of each part (the part's draws from `layer` on when it is nlayers - 1) until cleared (nlayers 0): a model whose
// parts are stacks of layers drawn layer by layer across its parts (Smash 4's Mr. Game & Watch: every mesh's outline shells before any black).
void mesh_set_part_layer(u32 layer, u32 nlayers);
// Whether a part's draw k is left out under mesh_set_part_layer (its state passed in).
static inline bool mesh_layer_skips(bool on, u32 layer, u32 nlayers, u32 k) { return on && (layer + 1 < nlayers ? k != layer : k < layer); }

// A colour grading LUT (n x n x n RGB8, red fastest, then green, then blue), sampled trilinear at the sRGB colour with
// a half texel inset (Ultimate's post_process: research/ultimate/graphics.md). Main thread (GL).
MeshLut *mesh_lut_create(const u8 *rgb, u32 n);
void mesh_lut_destroy(MeshLut *l);
// A 2D RGBA8 texture for the view's ibl (freed by mesh_lut_destroy): the reflection cube's atlas (ult_tex.h).
MeshLut *mesh_ibl_create(const u8 *rgba, u32 w, u32 h);

// Fill the current viewport (scissor) with a colour and clear its depth: a scene's background colour.
void mesh_clear_color(f32 r, f32 g, f32 b);

// Clear the depth buffer only (the viewport, scissor as set): the next layer of a scene (a stage's far background, drawn with its
// own depth, then the stage on a fresh one) is tested against nothing of the last.
void mesh_clear_depth(void);

// An offscreen colour + depth target that models can sample as one of their textures (a scene the
// game renders into a texture at run time, e.g. Fountain of Dreams' water reflection).
typedef struct MeshTarget MeshTarget;
MeshTarget *mesh_target_create(u32 w, u32 h);
// RGBA32F colour (the capture layers), read back with mesh_target_read (rows bottom-up, 4 floats a pixel).
MeshTarget *mesh_target_create_float(u32 w, u32 h);
bool mesh_target_read(MeshTarget *t, f32 *rgba);
// One channel of a float target (0 r .. 2 b), one float a pixel, rows bottom-up: a quarter of mesh_target_read's bytes (the baked
// portraits' occlusion maps read only the position's depth). False when it could not.
bool mesh_target_read_channel(MeshTarget *t, int ch, f32 *out);
// Fill a float target's first `rows` rows (rows bottom-up as mesh_target_read gives them, 4 floats a pixel, the target's width a row) from
// the CPU, outside any target pass (the traced lines' data). False when it could not.
bool mesh_target_write(MeshTarget *t, const f32 *rgba, u32 rows);
// A float target read back without a stall (a window's frame refuses a blocking read): start it outside any target pass, after the
// passes that drew it; then poll each frame: 1 when `rgba` holds it (as mesh_target_read), 0 not yet, -1 failed. GL reads at the poll.
bool mesh_target_read_start(MeshTarget *t);
int mesh_target_read_poll(MeshTarget *t, f32 *rgba);
// Clear colour and depth without binding it for drawing.
void mesh_target_clear(MeshTarget *t, f32 r, f32 g, f32 b, f32 a);
void mesh_target_destroy(MeshTarget *t);
// Draw into it (cleared to the colour, depth cleared) until mesh_target_end restores the framebuffer
// and viewport that were bound.
void mesh_target_begin(MeshTarget *t, f32 r, f32 g, f32 b);
void mesh_target_end(MeshTarget *t);
// As mesh_target_begin, but the colour is LOADED, not cleared (an accumulation: the night solitaire's trails); only the depth is cleared.
// Clear the target once first (mesh_target_clear).
void mesh_target_begin_load(MeshTarget *t);
// The colour texture as the active backend's native handle (the GL name, or the SDL_GPUTexture*), for Dear ImGui's ImTextureID.
uintptr_t mesh_target_native(const MeshTarget *t);
void mesh_target_size(const MeshTarget *t, u32 *w, u32 *h);
// Texture `tex` (RmModel texture index) of an uploaded model samples the target (NULL: its own again).
void mesh_set_texture_target(MeshGpu *g, s32 tex, const MeshTarget *t);

// Viewport and scissor for a sub-rectangle of the framebuffer (pixels, origin bottom-left), with
// the depth buffer cleared inside it. mesh_viewport_reset restores the full frame.
void mesh_viewport(s32 x, s32 y, s32 w, s32 h, bool clear_depth);
void mesh_viewport_reset(u32 fb_w, u32 fb_h);
// The frame's start (after gfx_frame_begin): no viewport or scissor asked for, so every pass has its target's whole area until a
// mesh_viewport. The gpu backend keeps what mesh_viewport / mesh_viewport_reset asked for across frames and puts it on every new
// pass; a size from the frame before a window resize would map this frame's draws into the old rectangle (a stretched, cut or
// shifted picture, FRONTEND §3.5 "Window resizes").
void mesh_viewport_forget(void);
// The scissor rectangle (framebuffer pixels, origin bottom-left) every draw after it is cut to; on false: none. A
// split match's halves (models.c): each side's whole scene restricted to its side of the line.
void mesh_scissor(bool on, s32 x, s32 y, s32 w, s32 h);
// The viewport now (x, y, w, h).
void mesh_viewport_get(s32 out[4]);
// A mask for the model panels drawn next (the select screen's hexagon window, FRONTEND §3.13): a convex polygon of n corners
// (framebuffer pixels, origin bottom-left, as the viewport). While it is set, every mesh_viewport that clears the depth puts the near
// plane's depth outside it (inside the viewport and scissor, no colour), so nothing drawn there after shows. NULL (or n 0): none.
// Not in a flipped (mesh_target) pass.
#define MESH_MASK_MAX 8
void mesh_viewport_mask(const f32 *xy, s32 n);
// Clears the depth and draws the viewport mask's wall at once, under the current viewport: for a pass mid-frame (the mask itself is drawn only by mesh_viewport's clear).
void mesh_clear_depth_masked(void);

// 2D images (UI sprites, wallpapers): an RGBA texture drawn as a quad in clip space.
typedef struct MeshImage MeshImage;
MeshImage *mesh_image_upload(const RmImage *im, bool filter, bool repeat);
void mesh_image_destroy(MeshImage *im);
// Replace its pixels (RGBA, rows top-down): in place at the same size, else a new texture of the new size
// (a video's frames). NULL creates one.
MeshImage *mesh_image_update(MeshImage *im, const u8 *rgba, u32 w, u32 h);
void mesh_image_size(const MeshImage *im, u32 *w, u32 *h);
// The GL texture name (a 2D texture, straight alpha), for a renderer's own shaders (app/css).
u32 mesh_image_gl(const MeshImage *im);
uintptr_t mesh_image_native(const MeshImage *im);
// A 1x1 transparent texture's native handle standing in for "no texture" where Dear ImGui must be given one (GL: 0, as before).
uintptr_t mesh_blank_native(void);   // (as mesh_target_native)
// Clip-space rectangle (x0,y0)-(x1,y1), texture rectangle (u0,v0)-(u1,v1), tint.
void mesh_image_draw(const MeshImage *im, const f32 clip[4], const f32 uv[4], const f32 tint[4]);

// Column-major 4x4 helpers (render-side; libm allowed).
void mesh_mat_perspective(f32 *m, f32 fovy_deg, f32 aspect, f32 znear, f32 zfar);
// An off-centre frustum: the window [l,r]x[b,t] of the near plane.
void mesh_mat_frustum(f32 *m, f32 l, f32 r, f32 b, f32 t, f32 znear, f32 zfar);
void mesh_mat_lookat(f32 *m, Vec3 eye, Vec3 at, Vec3 up);
void mesh_mat_mul(f32 *out, const f32 *a, const f32 *b);   // out = a * b
