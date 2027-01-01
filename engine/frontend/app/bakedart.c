// bakedart.c — see bakedart.h. The composite shader is bakeport.c's bakeport_composite, pixel for pixel (its output
// premultiplied here); a second small shader downsamples the full-size composite into the kept textures.
//
// Where a picture comes from, fastest first: the cell cache (bakecells.h: the finished pictures of earlier runs, read
// and inflated off the main thread at start, bakedart_preload, then uploaded within BA_UPLOAD_NS a frame); the layers
// kept in memory (bakedart_keep_layers: the studios); else the bake read and decoded on the worker threads (BA_JOBS at
// once) and composited on the main thread within the frame's budget (larger while some cell has nothing to show).
// What is composited goes back into the cell cache once it has stood BA_SAVE_AFTER_NS (read back from the GPU,
// deflated and written on a thread of its own).
//
#include "bakedart.h"
#include "csslayout.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bakecells.h"
#include "bakeport.h"
#include "csslattice.h"
#include "fsession.h"
#include "look.h"
#include "bakedart_gpu.h"
#include "gfx_gl.h"
#include "models.h"
#include "rm_png.h"
#include "skinlabel.h"   // (sk_taxonomy: the pop-out's regions)
#include "sm_path.h"

const char *const kPortraitStyleNames[PORTRAIT_STYLE_COUNT] = { "official", "baked" };

#define BA_MAX 1024          // portraits known (a cell texture each once composited)
#define BA_FULL_MAX 16       // full portraits on the GPU at once (the players' hexagons, a hand-off, the costumes either side prefetched)
#define BA_BUDGET_NS 6000000 // a frame's composites (at least one)
#define BA_BOOST_NS 24000000 // ... while some cell asked for has nothing to show yet (the screen's first moments, cold)
#define BA_UPLOAD_NS 40000000          // a frame's uploads from the cell cache replacing pictures shown (at least one)
#define BA_FLUSH_NS 3000000            // a frame's read-backs into the cell cache
#define BA_SAVE_AFTER_NS 1500000000ull // a picture is kept once it stood this long (not each step of a crop drag)
#define BA_JOBS 8            // bakes being read and decoded at once (about 16 MB each decoded)
#define BA_THREADS 6         // the workers decoding them (fewer on a smaller machine)

enum { JOB_FREE, JOB_QUEUED, JOB_RUNNING, JOB_DONE };
// A bake read from the import cache and decoded on a worker (the GL composite stays on the main thread).
typedef struct BaJob {
    s32 state;                 // JOB_* (the workers' lock)
    s32 entry;                 // B.e index, -1: its entry went (the result is dropped)
    u64 serial;                // the entry's (BaEntry.serial)
    u64 order;                 // first asked, first read
    SmCacheKey key;
    char item[96];
    bool check;                // only the bake's stamp (a picture from the cell cache: is its bake still the one?)
    BakePortrait bp;
    bool ok;
    u64 stamp;                 // bake_stamp
    u64 ns_get, ns_read;
    // The pop-out's mask (bakeport_popout: 35-100 ms of CPU a cell on the Windows PC, most of a cell's composite) made here
    // too, for the spec the entry had when it was queued (copied byte for byte: entry_work takes it only for the same spec).
    BakeSpec spec;
    bool pop_want, pop_ok;
    const SkTaxonomy *tax;     // (the main thread's sk_taxonomy(): it loads on first use, never on a worker)
    u8 *pmask;
    f32 pop[4];
    u64 ns_pop;
} BaJob;

// A job's pop-out handed to entry_work (NULL: it makes its own).
typedef struct BaPop {
    const BakeSpec *spec;
    bool ok;
    u8 *mask;                  // (taken: entry_work frees it)
    f32 rect[4];
} BaPop;

typedef struct BaEntry {
    bool used, missing, meta;  // meta: bp's fields read (its layers are never kept)
    bool hint_missing;         // the cell cache's marker: no bake last time (the official art while it's checked again)
    s32 game, kind, costume;
    char fid[48];              // the fighter's manifest id (its spec)
    bool themed;
    bool cellv;                // the grid cell's own bake (bakeport.h bake_spec_cell: the fighter's cell_* keys): its cell, and its full picture
                               // only for the pose studio's crop and previews (bakedart_full_cell), never a player's portrait
    bool rel;                  // the relative-scale bake (bakeport.h "the relative-scale bakes": bakedart_full_rel)
    u32 res;                   // the portrait size its bake is read at (bakeport_res, or while the size moves the old size's stand-in;
                               // 0: not chosen yet). Fixed for the entry: gameprep's bakedart_forget, as the new size's bake lands, asks again
    BakePortrait bp;           // the bake's meta (camera, rects, regions)
    char pose_seen[96];        // get_c's parse of bp.pose ("motion@frame yaw Y") kept, redone when bp.pose differs
    char pose_mo[32];
    f32 pose_fr, pose_yw;
    s32 pose_n;                // 2 + sscanf's count (0: not parsed yet)
    BakeSpec spec;
    f32 cell[4];               // the cell's crop in the bake
    uintptr_t cell_tex, full_tex;   // GL texture names, or (gpu backend) GfxTarget pointers (bakedart_gpu.h)
    uintptr_t pop_tex;         // the cell's pop-out picture (BAKECELL_POP; its window the cell's)
    bool pop_ok;               // the cell has a pop-out (pop: its rect in the bake): the cell's window is bake_pop_window's
    f32 pop[4];
    u64 want_pop, pop_comp, miss_pop;
    u64 bake;                  // bakecells_bake_id of the bake's key (0: not yet)
    u64 kgen;                  // B.kgen the wants were made for
    u64 want_cell, want_full;  // the pictures' keys under today's inputs (bakecells_key)
    u64 cell_comp, full_comp;  // the keys of what each texture holds (0 nothing yet)
    u64 miss_cell, miss_full;  // keys the cell cache hadn't
    u64 asked, asked_full;     // frames
    u64 asked_cell;            // the frame its cell was last asked for (a full portrait alone composites no cell)
    u64 serial;
    s32 job, cjob;             // B.job index + 1 (0 none): the bake's read, its stamp's check
    u64 stamp;                 // the bake's file (bake_stamp) the pictures were made from
    bool from_cache, checked;  // a picture came from the cell cache; its bake's stamp checked against the file
    u8 dirty;                  // pictures to keep in the cell cache (1 the cell, 2 the full portrait)
    u64 dirty_ns;
} BaEntry;

// The cell cache's pictures waiting to be written (raw: the saver deflates them).
typedef struct BaSave {
    BakeCell c;                // z NULL until encoded
    u8 *px;
} BaSave;

// A picture being read back for the cell cache without a stall (SDL_GPU: bga_read_start), its cell ready for sv_add once it arrives.
#define BA_READS 32
typedef struct BaRead {
    uintptr_t r;
    BakeCell c;
    u8 *px;
} BaRead;

// Decoded at start by the preload (the last run's pictures): the main thread's once joined.
typedef struct BaPre {
    u64 key;
    u8 *px;
} BaPre;

static struct {
    SDL_Thread *thr;
    bool started;
    BakeCells cc;
    BaPre *pre;
    s32 npre;
    f64 ms;                    // the preload's time
} P;

static struct {
    bool ok;
    GLuint prog, down, vao;
    GLuint lay[3], rfl, rtab, comp, fbo, ofbo;   // the shared scratch: the layers, the full-size composite, its target
    GLuint mask;                                 // the pop-out's mask at the cell's size (downsample)
    u32 sw, sh;                                  // the scratch's size
    BakeSpecs specs;
    s32 light;
    SkRule rules[16];
    s32 nrules;
    u64 rules_gen, rules_hash;
    const SessionContent *content;
    u32 frame_gen, frame_games;    // the layout's framing the entries were resolved with (csslayout.h)
    u64 frame, t0;
    u64 first_ask_ns;            // the first portrait asked for (the select screen's first frame), for the ready log
    u64 first_ask_frame;
    bool ready_logged, shown_logged;
    u64 ns_get, ns_read, ns_gl, ns_up;   // (the ready log: where the time went)
    s32 nwork, nup;
    s32 works;
    s32 pending, last_pending;   // asks put off to a later frame (this one's, the last one's)
    s32 blank, last_blank;       // asks with nothing to show yet (this frame's, the last one's): the budget's boost
    u64 up_t0;                   // this frame's first upload from the cell cache
    s32 ups;
    f32 xf[SK_XF * 256];
    CssLook look;                // the look's composite-time keys (bakedart_set_look)
    u64 look_hash;               // css_look_bake_hash
    u64 kgen;                    // bumped when an input of the pictures' keys changes
    u32 spec_gen;                // bumped when the specs change (ba_memo's entries go stale)
    u64 budget_ns;               // 0: BA_BUDGET_NS
    size_t keep;                 // decoded layers kept up to this (bakedart_keep_layers)
    s32 full_max;                // full portraits on the GPU at once (0: BA_FULL_MAX; bakedart_set_full_max)
    // the game-lit composite (BAKE_LIGHT_GAME): each game's reference light, its look, a hash per game
    const GameLight *gl[GAME_LOOK_GAMES];
    u8 gl_ok[GAME_LOOK_GAMES];
    GameLookG glook[GAME_LOOK_GAMES];
    u64 ghash[GAME_LOOK_GAMES];
    // the players' stills' light (bakedart_set_still_light): the light the live 3D panel is lit with, never the cells' preset
    const GameLight *gs[GAME_LOOK_GAMES];
    u64 shash[GAME_LOOK_GAMES];
    GLuint glut[GAME_LOOK_GAMES];   // its LUT as a 3D texture (Ultimate)
    // the workers (their lock guards the jobs' states)
    SDL_Mutex *jmu;
    SDL_Condition *jcv;
    SDL_Thread *thr[BA_THREADS];
    s32 nthr;
    bool quit;
    BaJob job[BA_JOBS];
    u64 serial, order;
    // the cell cache (cmu guards cc: the saver puts into it)
    bool cc_on;
    SDL_Mutex *cmu;
    BakeCells cc;
    BaPre *pre;
    s32 npre;
    BaSave *sv;
    s32 nsv, capsv;
    BaRead rd[BA_READS];
    s32 nrd;
    SDL_Thread *saver;
    SDL_AtomicInt saver_done;
    BaEntry e[BA_MAX];
} B;

static size_t layer_bytes(const BakePortrait *b);
static void game_looks_check(void);
static bool s_quiet;   // a prefetch's ask (bakedart_prefetch_full): not counted as waiting (no budget boost, screenshots don't wait for it)

static const char *const kCompositeGLSL =
    "#ifdef VERTEX\n"
    "void main() { vec2 p = vec2(float((gl_VertexID & 1) * 4 - 1), float((gl_VertexID & 2) * 2 - 1)); gl_Position = vec4(p, 0.0, 1.0); }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "uniform sampler2D u_alb, u_nrm, u_aux, u_rfl;\n"
    "uniform highp sampler2D u_rtab;\n"
    "uniform int u_nreg;\n"
    "uniform float u_gain;\n"
    "uniform vec3 u_kd, u_kc, u_fd, u_fc, u_sky, u_gnd, u_rimc;\n"
    "uniform vec2 u_rimd;\n"
    "uniform vec4 u_p;    // rim power, wrap, ao, spec\n"
    "uniform vec4 u_p2;   // outline, exposure, saturation, knee\n"
    "uniform vec4 u_p3;   // contrast, the skin's scattering, the bounce, the skin's colour\n"
    "uniform vec3 u_f2d, u_f2c;   // the second fill: direction, colour (black: none)\n"
    "uniform float u_face;        // the face's softening (skin regions; 0 none)\n"
    "uniform vec4 u_fbox;         // its reach (bakeport_face_box): the box in pixels\n"
    "uniform float u_ffd;         // and the fade beyond it\n"
    // the game-lit composite (bakedart_set_game_light, meshlook.h GameLight): u_gm the game's light model (-1: the studio
    // rig above; 0 N64, 1 GX, 2 Smash 4, 3 Ultimate), its lights and ambient in the bake's eye space, then the game look
    "uniform int u_gm, u_gn, u_glon;\n"
    "uniform vec3 u_gd[4], u_gc[4];\n"
    "uniform vec3 u_gamb, u_gsky, u_ggnd, u_gfsky, u_gfgnd, u_gup;\n"
    "uniform vec4 u_gsh[3], u_gsrim;\n"
    "uniform float u_gcl;\n"                 // the channel's clamp (Brawl's doubled channel: 2)
    "uniform int u_glut;\n"
    "uniform mediump sampler3D u_lut3;\n"
    "uniform int u_lon;\n"
    "uniform vec4 u_lkl;\n"                  // x specular, x rim, x occlusion, + wrap
    "uniform vec3 u_lkr;\n"
    "uniform vec2 u_lku;\n"
    MESHLOOK_GLSL
    "layout(location = 0) out vec4 o;\n"
    // skinlabel.c's sk_apply in OKLab, as mesh_gl.c's rc_xf
    "vec3 lin(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c)); }\n"
    "vec3 srgb(vec3 c) { c = max(c, vec3(0.0)); return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c)); }\n"
    "vec3 rc_xf(vec3 c, int r) {\n"
    "    vec4 m = texelFetch(u_rtab, ivec2(r * 2, 0), 0), q = texelFetch(u_rtab, ivec2(r * 2 + 1, 0), 0);\n"
    "    if (m == vec4(1.0, 0.0, 0.0, 1.0) && q == vec4(0.0, 0.0, 1.0, 0.0)) return c;\n"
    "    vec3 l = lin(c);\n"
    "    vec3 lms = vec3(dot(l, vec3(0.4122214708, 0.5363325363, 0.0514459929)), dot(l, vec3(0.2119034982, 0.6806995451, 0.1073969566)),\n"
    "                    dot(l, vec3(0.0883024619, 0.2817188376, 0.6299787005)));\n"
    "    lms = pow(max(lms, vec3(0.0)), vec3(1.0 / 3.0));\n"
    "    vec3 lab = vec3(dot(lms, vec3(0.2104542553, 0.7936177850, -0.0040720468)), dot(lms, vec3(1.9779984951, -2.4285922050, 0.4505937099)),\n"
    "                    dot(lms, vec3(0.0259040371, 0.7827717662, -0.8086757660)));\n"
    "    vec2 ab = vec2(dot(m.xy, lab.yz), dot(m.zw, lab.yz)) + q.xy;\n"
    "    float L = lab.x * q.z + q.w;\n"
    "    vec3 k = vec3(L + 0.3963377774 * ab.x + 0.2158037573 * ab.y, L - 0.1055613458 * ab.x - 0.0638541728 * ab.y,\n"
    "                  L - 0.0894841775 * ab.x - 1.2914855480 * ab.y);\n"
    "    k = k * k * k;\n"
    "    vec3 li = vec3(dot(k, vec3(4.0767416621, -3.3077115913, 0.2309699292)), dot(k, vec3(-1.2684380046, 2.6097574011, -0.3413193665)),\n"
    "                   dot(k, vec3(-0.0041960863, -0.7034186147, 1.7076127010)));\n"
    "    return clamp(srgb(li), 0.0, 1.0);\n"
    "}\n"
    "float depth(ivec2 p) {\n"
    "    ivec2 sz = textureSize(u_aux, 0);\n"
    "    if (p.x < 0 || p.y < 0 || p.x >= sz.x || p.y >= sz.y) return 65535.0;\n"
    "    vec4 a = texelFetch(u_aux, p, 0);\n"
    "    return floor(a.b * 255.0 + 0.5) * 256.0 + floor(a.a * 255.0 + 0.5);\n"
    "}\n"
    "vec3 tone(vec3 c) {\n"   // bakeport_tone
    "    if (u_p2.w <= 0.0) return c * (1.0 + c * 0.25) / (1.0 + c);\n"
    "    float Y = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
    "    c = max(Y + (c - Y) * u_p2.z, vec3(0.0));\n"
    "    if (u_p3.x > 0.0 && u_p3.x != 1.0) {\n"   // the contrast about mid grey, on the luminance
    "        float y = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
    "        if (y > 1e-6) c *= pow(y / 0.18, u_p3.x - 1.0);\n"
    "    }\n"
    "    float m = max(c.r, max(c.g, c.b)), kn = u_p2.w;\n"
    "    if (m > kn) c *= (kn + (1.0 - kn) * (1.0 - exp(-(m - kn) / (1.0 - kn)))) / m;\n"
    "    return c;\n"
    "}\n"
    // A surface as the game's match shades its fighters (mesh_gl.c's paths, per pixel from the bake's layers): a the
    // albedo (sRGB, the GameCube/Wii gain in), n the eye-space normal, ao the baked occlusion, sp the highlight layer.
    // The materials' own parameters aren't in the bake: a white material colour, a mid fresnel and rim.
    "vec3 game_lit(vec3 a, vec3 n, float ao, float sp, bool unlit) {\n"
    "    float wr = u_lon != 0 ? u_lkl.w : 0.0, spk = u_lon != 0 ? u_lkl.x : 1.0, aok = u_lon != 0 ? u_lkl.z : 1.0;\n"
    "    vec4 lr = u_lon != 0 ? vec4(u_lkr, u_lkl.y) : vec4(1.0);\n"
    "    vec3 dsum = vec3(0.0);\n"
    "    float knl = 0.0;\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "        if (i >= u_gn) break;\n"
    "        float d = dot(n, u_gd[i]);\n"
    "        float nl = wr != 0.0 ? max((d + wr) / (1.0 + wr), 0.0) : max(d, 0.0);\n"
    "        if (i == 0) knl = max(d, 0.0);\n"
    "        dsum += u_gc[i] * nl;\n"
    "    }\n"
    "    float nv = clamp(n.z, 0.0, 1.0), up = dot(n, u_gup) * 0.5 + 0.5;\n"
    "    vec3 c;\n"
    "    if (unlit) {\n"
    "        c = a;\n"
    "    } else if (u_gm <= 1) {\n"   // N64 and GX: the channel (ambient + the lights' N.L), clamped, times the colour
    "        c = a * clamp(u_gamb + dsum, 0.0, u_gcl) + sp * spk;\n"
    "    } else if (u_gm == 2) {\n"   // Smash 4 (mesh_gl.c s4_light): in gamma space clamp(colour x (hemisphere + lights)), the
    // fresnel (the sky's colour, fading only on normals facing down; a white material's at the vertex colour's half) and the
    // highlight screen-blended over it
    "        float occ = mix(1.0, ao, clamp(0.5 * aok, 0.0, 1.0));\n"
    "        c = clamp(a * (mix(u_ggnd, u_gsky, up) + dsum) * occ, 0.0, 1.0);\n"
    "        vec3 e = 0.5 * lr.rgb * lr.a * u_gfsky * pow(1.0 - nv, 2.0) * clamp(dot(n, u_gup) + 1.0, 0.0, 1.0) + sp * spk;\n"
    "        c = c * clamp(1.0 - e, 0.0, 1.0) + e;\n"
    "    } else {\n"   // Ultimate: the probes' harmonics and LightChr in linear light, encoded over the sRGB albedo; the rim
    "        vec3 h = vec3(dot(u_gsh[0], vec4(n, 1.0)), dot(u_gsh[1], vec4(n, 1.0)), dot(u_gsh[2], vec4(n, 1.0)));\n"
    "        vec3 famb = max(h, 0.0);\n"
    "        float occ = mix(1.0, ao, clamp(0.5 * aok, 0.0, 1.0));\n"
    "        c = a * min(pow(max((famb + dsum) * occ, vec3(0.0)), vec3(1.0 / 2.2)), vec3(2.0));\n"
    "        c = pow(pow(max(c, vec3(0.0)), vec3(2.2)) + sp * spk, vec3(1.0 / 2.2));\n"
    "        float rb = clamp(pow(1.0 - nv, 5.0) * u_gsrim.a * lr.a * knl, 0.0, 1.0);\n"
    "        c = mix(c, pow(clamp(lr.rgb * u_gsrim.rgb * famb, 0.0, 1.0), vec3(1.0 / 2.2)), rb);\n"
    "    }\n"
    "    if (u_glut != 0) {\n"   // the stage's grading LUT (Ultimate's post), the look's gain and strength
    "        float gain = u_lon != 0 ? u_lku.x : 1.0, k = u_lon != 0 ? u_lku.y : 1.0;\n"
    "        c *= gain;\n"
    "        c = mix(c, texture(u_lut3, clamp(c, 0.0, 1.0) * (15.0 / 16.0) + 1.0 / 32.0).rgb, 0.99961 * k);\n"
    "    }\n"
    "    if (u_lon != 0) c = lk_grade(c);\n"
    "    return clamp(c, 0.0, 1.0);\n"
    "}\n"
    "void main() {\n"
    "    ivec2 p = ivec2(gl_FragCoord.xy);\n"
    "    vec4 al = texelFetch(u_alb, p, 0), nm = texelFetch(u_nrm, p, 0), ax = texelFetch(u_aux, p, 0);\n"
    "    if (al.a <= 0.0) { o = vec4(0.0); return; }\n"
    "    int rid = int(ax.r * 255.0 + 0.5);\n"
    "    vec3 c0 = al.rgb;\n"
    "    if (rid > 0 && rid <= u_nreg) c0 = rc_xf(c0, rid);\n"   // the theme's recolour, before the light
    "    vec3 a = lin(c0) * pow(u_gain, 2.2);\n"
    "    vec3 n = normalize(nm.xyz * (255.0 / 127.5) - 1.0);\n"
    "    float ao = nm.a, sp = ax.g * ax.g;\n"
    "    float fl = rid > 0 ? texelFetch(u_rfl, ivec2(rid, 0), 0).r * 255.0 : 0.0;\n"
    "    if (u_gm >= 0) {\n"   // game-lit: the gain (GameCube/Wii channels) on the sRGB colour, as the channel takes it
    "        vec3 g = game_lit(c0 * u_gain, n, ao, sp, mod(floor(fl + 0.5), 2.0) == 1.0);\n"
    "        o = vec4(g * al.a, al.a);\n"
    "        return;\n"
    "    }\n"
    "    vec3 c;\n"
    "    if (mod(floor(fl + 0.5), 2.0) == 1.0) {\n"   // BAKE_RF_UNLIT
    "        c = a;\n"
    "    } else {\n"
    "        bool rskin = mod(floor(fl / 2.0 + 0.25), 2.0) == 1.0;\n"
    "        float fw = 0.0;\n"
    "        if (u_face > 0.0 && rskin) {\n"
    "            vec2 q = vec2(p) + 0.5, dd = max(max(u_fbox.xy - q, q - u_fbox.zw), 0.0);\n"
    "            fw = min(u_face, 1.0) * max(1.0 - length(dd) / u_ffd, 0.0);\n"
    "        }\n"
    "        bool face = fw > 0.0;\n"
    // the face's softening (bakeport.c: kBakeFaceAo, kBakeFaceSquash): the occlusion's weight held at 1 and reduced
    "        float aow = face ? min(u_p.z, 1.0) * (1.0 - 0.5 * fw) + (u_p.z - min(u_p.z, 1.0)) * (1.0 - fw) : u_p.z;\n"
    "        float up = n.y * 0.5 + 0.5, occ = 1.0 + (ao - 1.0) * aow, docc = 1.0 + (ao - 1.0) * 0.5 * aow;\n"
    "        float kd = max((dot(n, u_kd) + u_p.y) / (1.0 + u_p.y), 0.0), fd = max((dot(n, u_fd) + u_p.y) / (1.0 + u_p.y), 0.0);\n"
    "        bool fill2 = any(greaterThan(u_f2c, vec3(0.0)));\n"
    "        float nxy = length(n.xy);\n"
    "        float rd = nxy > 1e-4 ? max(dot(n.xy, u_rimd) / nxy, 0.0) : 0.0;\n"
    "        float rim = pow(max(1.0 - max(n.z, 0.0), 0.0), u_p.x) * rd * occ;\n"
    "        vec3 amb = mix(u_gnd, u_sky, up) * occ, dif = (u_kc * kd + u_fc * fd) * docc;\n"
    "        if (fill2) dif += u_f2c * max((dot(n, u_f2d) + u_p.y) / (1.0 + u_p.y), 0.0) * docc;\n"
    "        c = a * (amb + dif) + sp * u_p.w * docc + u_rimc * rim * (0.35 + 0.65 * a);\n"
    // the skin's scattering (BAKE_RF_SKIN regions) and the bounce (bakeport.c bakeport_composite): a path of its own, so
    // the one above stays the same arithmetic when they're off
    "        bool skin = u_p3.y > 0.0 && rskin;\n"
    "        float ya = dot(a, vec3(0.2126, 0.7152, 0.0722));\n"
    "        if (skin || face || (u_p3.z > 0.0 && ya > 1e-4) || (u_p3.w > 0.0 && rskin)) {\n"
    "            if (u_p3.w > 0.0 && rskin) {\n"   // the skin's colour (kBakeSkinAbsorb), the luminance kept
    "                vec3 t = a * max(1.0 - u_p3.w * vec3(0.0, 0.22, 0.36), 0.0);\n"
    "                float y1 = dot(t, vec3(0.2126, 0.7152, 0.0722));\n"
    "                if (y1 > 1e-6) a = t * (ya / y1);\n"
    "                ya = dot(a, vec3(0.2126, 0.7152, 0.0722));\n"
    "            }\n"
    "            vec3 kd3 = vec3(kd), fd3 = vec3(fd), f23 = fill2 ? vec3(max((dot(n, u_f2d) + u_p.y) / (1.0 + u_p.y), 0.0)) : vec3(0.0);\n"
    "            vec3 occ3 = vec3(occ);\n"
    "            if (skin) {\n"
    "                vec3 w = u_p.y + u_p3.y * vec3(0.60, 0.22, 0.10);\n"   // kBakeSssWrap
    "                kd3 = max((dot(n, u_kd) + w) / (1.0 + w), 0.0), fd3 = max((dot(n, u_fd) + w) / (1.0 + w), 0.0);\n"
    "                if (fill2) f23 = max((dot(n, u_f2d) + w) / (1.0 + w), 0.0);\n"
    "                occ3 = 1.0 + (occ - 1.0) * max(1.0 - u_p3.y * vec3(0.60, 0.22, 0.10), 0.0);\n"
    "            }\n"
    "            vec3 amb3 = mix(u_gnd, u_sky, up) * occ3, dif3 = (u_kc * kd3 + u_fc * fd3) * docc;\n"
    "            if (fill2) dif3 += u_f2c * f23 * docc;\n"
    "            if (u_p3.z > 0.0 && ya > 1e-4) amb3 *= max(1.0 + u_p3.z * (a / ya - 1.0), 0.0);\n"
    "            if (face) {\n"   // the light on the skin compressed toward its middle (kBakeFaceSquash)
    "                vec3 mid = 0.5 * (u_sky + u_gnd) + 0.5 * u_kc + 0.25 * u_fc, e = max(amb3 + dif3, vec3(1e-4));\n"
    "                vec3 s = mix(vec3(1.0), max(mid, vec3(1e-4)) * pow(e / max(mid, vec3(1e-4)), vec3(1.0 - 0.5 * fw)) / e,\n"
    "                             step(vec3(1e-4), mid));\n"
    "                amb3 *= s, dif3 *= s;\n"
    "            }\n"
    "            c = a * (amb3 + dif3) + sp * u_p.w * docc + u_rimc * rim * (0.35 + 0.65 * a);\n"
    "        }\n"
    "    }\n"
    "    float e = 0.0;\n"
    "    if (u_p2.x > 0.0) {\n"   // bakeport_edge
    "        float d = depth(p), step = 0.035 * 65534.0;\n"
    "        ivec2 nb[4] = ivec2[4](ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1));\n"
    "        for (int k = 0; k < 4; k++) {\n"
    "            float dn = depth(p + nb[k]);\n"
    "            if (dn >= 65535.0) e = max(e, 1.0);\n"
    "            else if (d < 65535.0 && dn > d && dn - d > step) e = max(e, min(1.0, (dn - d) / (2.0 * step)));\n"
    "        }\n"
    "        e *= u_p2.x;\n"
    "    }\n"
    "    vec3 x = tone(c * u_p2.y * (1.0 - e));\n"
    "    o = vec4(min(srgb(x), vec3(1.0)) * al.a, al.a);\n"   // premultiplied
    "}\n"
    "#endif\n";

// The downsample: the composite's rect u_r into the bound target, each pixel the mean of 4 trilinear taps over its
// footprint (premultiplied, so the mipmaps and the taps average coverage correctly).
static const char *const kDownGLSL =
    "#ifdef VERTEX\n"
    "void main() { vec2 p = vec2(float((gl_VertexID & 1) * 4 - 1), float((gl_VertexID & 2) * 2 - 1)); gl_Position = vec4(p, 0.0, 1.0); }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "uniform sampler2D u_src;\n"
    "uniform vec4 u_r;     // the source rect (u0, v0, u1, v1; v down, rows top first)\n"
    "uniform vec2 u_dst;   // the target's size\n"
    "uniform float u_bg;   // a cell: the backdrop behind the figure (1 opaque: the look's tile.backdrop)\n"
    "uniform vec3 u_bgp;   // its brightness at the top, its fall toward the bottom, its lift (the look's)\n"
    "uniform vec4 u_ol;    // the silhouette's outline (silhouette_outline): width in target px (0 none), its colour\n"
    "uniform sampler2D u_mask;   // the pop-out's mask at the target's size (u_mk 1): the picture times it\n"
    "uniform float u_mk;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "    vec2 st = gl_FragCoord.xy / u_dst;\n"
    "    vec2 span = (u_r.zw - u_r.xy) / u_dst;\n"   // one target pixel in the source (uv)
    "    vec2 fp = span * vec2(textureSize(u_src, 0));\n"
    "    float lod = max(log2(max(fp.x, fp.y)) - 1.0, 0.0);\n"
    "    vec4 s = vec4(0.0);\n"
    "    for (int j = 0; j < 2; j++)\n"
    "        for (int i = 0; i < 2; i++) {\n"
    "            vec2 q = st + (vec2(float(i), float(j)) - 0.5) * 0.5 / u_dst;\n"
    "            vec2 uv = mix(u_r.xy, u_r.zw, q);\n"
    "            s += any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) ? vec4(0.0) : textureLod(u_src, uv, lod);\n"
    "        }\n"
    "    o = s * 0.25;\n"
    // the silhouette's outline: the figure's coverage spread u_ol.x px round it, where the figure isn't
    "    if (u_ol.x > 0.0) {\n"
    "        float spread = 0.0;\n"
    "        for (int k = 0; k < 16; k++) {\n"
    "            float a = float(k) * 0.3926991;\n"
    "            vec2 uv = mix(u_r.xy, u_r.zw, st + vec2(cos(a), sin(a)) * u_ol.x / u_dst);\n"
    "            if (all(greaterThanEqual(uv, vec2(0.0))) && all(lessThanEqual(uv, vec2(1.0)))) spread = max(spread, textureLod(u_src, uv, lod).a);\n"
    "        }\n"
    "        float ring = clamp(spread * 1.5, 0.0, 1.0) * (1.0 - o.a);\n"
    "        o = vec4(o.rgb + u_ol.yzw * ring, o.a + ring);\n"
    "    }\n"
    // the cell's backdrop: the figure's own colours blurred (a coarse mip about the pixel, over the whole figure's mean)
    // and dimmed, lighter toward the top; the cell reads as a full card like the games' own, whatever is behind it
    "    if (u_bg > 0.0) {\n"
    "        vec2 uv = clamp(mix(u_r.xy, u_r.zw, st), vec2(0.0), vec2(1.0));\n"
    "        vec4 b = textureLod(u_src, uv, 6.0), m = textureLod(u_src, vec2(0.5), 12.0);\n"
    "        vec3 mc = m.a > 1e-4 ? m.rgb / m.a : vec3(0.3);\n"
    "        vec3 bc = mix(mc, b.a > 1e-4 ? b.rgb / b.a : mc, clamp(b.a * 1.5, 0.0, 1.0));\n"
    "        vec3 col = bc * (u_bgp.x - u_bgp.y * st.y) + u_bgp.z;\n"
        "        o = vec4(o.rgb + (1.0 - o.a) * col * u_bg, mix(o.a, 1.0, u_bg));\n"
    "    }\n"
    "    if (u_mk > 0.0) o *= textureLod(u_mask, st, 0.0).r;\n"
    "}\n"
    "#endif\n";


const char *const ba_composite_glsl = kCompositeGLSL;   // (bakedart_gpu.c compiles the same bodies)
const char *const ba_down_glsl = kDownGLSL;

static inline bool ba_gl(void) { return gfx_backend_is_gl(); }

static size_t tex_bytes(u32 w, u32 h, bool mips) { return (size_t)w * h * 4 * (mips ? 4 : 3) / 3; }

static char s_path[1024];

void bakedart_set_path(const char *path) { snprintf(s_path, sizeof s_path, "%s", path ? path : ""); }

// --- the cell cache's preload ------------------------------------------------------------------------------------------

typedef struct DecodeSpan {
    const BakeCells *cc;
    BaPre *pre;
    const s32 *idx;
    s32 n, k, step;
} DecodeSpan;

static int decode_span(void *u)
{
    DecodeSpan *d = u;
    for (s32 i = d->k; i < d->n; i += d->step) {
        const BakeCell *c = &d->cc->e[d->idx[i]];
        u8 *px = malloc((size_t)c->w * c->h * 4);
        if (px && !bakecells_decode(c, px)) free(px), px = NULL;
        d->pre[i] = (BaPre){ c->key, px };
    }
    return 0;
}

static s32 cpu_threads(s32 most)
{
    s32 n = SDL_GetNumLogicalCPUCores() - 2;
    return n < 1 ? 1 : n > most ? most : n;
}

// The pack read, and the last run's pictures (what the screen will most likely ask for) inflated, a few threads at once.
static int preload_main(void *u)
{
    (void)u;
    const u64 t0 = SDL_GetTicksNS();
    bakecells_load(&P.cc);
    s32 *idx = malloc(sizeof *idx * (size_t)(P.cc.n ? P.cc.n : 1)), n = 0;
    for (s32 i = 0; idx && i < P.cc.n; i++)
        if (P.cc.e[i].w && (u32)(P.cc.e[i].used >> 32) + 1 == P.cc.run) idx[n++] = i;
    P.pre = n ? calloc((size_t)n, sizeof *P.pre) : NULL;
    if (P.pre) {
        enum { MAXT = 6 };
        const s32 nt = cpu_threads(MAXT);
        DecodeSpan sp[MAXT];
        SDL_Thread *th[MAXT];
        for (s32 k = 0; k < nt; k++) {
            sp[k] = (DecodeSpan){ &P.cc, P.pre, idx, n, k, nt };
            th[k] = k ? SDL_CreateThread(decode_span, "bakecells", &sp[k]) : NULL;
            if (k && !th[k]) decode_span(&sp[k]);
        }
        decode_span(&sp[0]);
        for (s32 k = 1; k < nt; k++)
            if (th[k]) SDL_WaitThread(th[k], NULL);
        P.npre = n;
    }
    free(idx);
    P.ms = (f64)(SDL_GetTicksNS() - t0) * 1e-6;
    return 0;
}

void bakedart_preload(void)
{
    if (P.started || !sm_cache_enabled() || !sm_cache_root()) return;
    P.started = true;
    P.thr = SDL_CreateThread(preload_main, "bakecells_load", NULL);
    if (!P.thr) preload_main(NULL);
}

// The preload's result, the main thread's from here (waiting for it if it's still reading).
static void preload_join(void)
{
    if (!P.started) bakedart_preload();
    if (!P.started) return;
    if (P.thr) SDL_WaitThread(P.thr, NULL);
    P.thr = NULL;
    B.cc = P.cc;
    B.pre = P.pre, B.npre = P.npre;
    s32 ready = 0;
    for (s32 i = 0; i < B.npre; i++) ready += B.pre[i].px != NULL;
    SDL_Log("bakedart: cell cache: %d pictures (%.1f MB), %d of the last run's ready, read in %.0f ms", (int)B.cc.n,
            (double)B.cc.bytes / 1048576.0, (int)ready, P.ms);
    memset(&P, 0, sizeof P);
    P.started = true;   // (once a process: bakedart_init after a shutdown reads the pack again itself)
    B.cc_on = true;
}

// A picture inflated but not uploaded (the frame's uploads were spent) kept with the preload's for the next try (cache_take).
static void pre_keep(u64 key, u8 *px)
{
    for (s32 i = 0; i < B.npre; i++)
        if (B.pre[i].key == key && !B.pre[i].px) {
            B.pre[i].px = px;
            return;
        }
    BaPre *g = realloc(B.pre, sizeof *g * (size_t)(B.npre + 1));
    if (!g) {
        free(px);
        return;
    }
    B.pre = g;
    B.pre[B.npre++] = (BaPre){ key, px };
}

static void pre_free(void)
{
    for (s32 i = 0; i < B.npre; i++) free(B.pre[i].px);
    free(B.pre);
    B.pre = NULL, B.npre = 0;
}

// --- init and the workers ---------------------------------------------------------------------------------------------

static int worker(void *u);

void bakedart_warm(void)
{
#ifdef SM_GPU
    if (!ba_gl()) bga_init();
#endif
}

bool bakedart_init(void)
{
    if (B.ok) return true;
    if (ba_gl() && !gfx_gl_guard("bakedart")) return false;
    memset(&B, 0, sizeof B);
    if (ba_gl()) {
        B.prog = gfx_gl_program(kCompositeGLSL, "baked portraits");
        B.down = gfx_gl_program(kDownGLSL, "baked portraits (downsample)");
        if (!B.prog || !B.down) return false;
        glGenVertexArrays(1, &B.vao);
        glGenFramebuffers(1, &B.fbo);
        glGenFramebuffers(1, &B.ofbo);
    }
#ifdef SM_GPU
    else if (!bga_init()) {
        return false;
    }
#endif
    char path[1024], err[256];
    if (s_path[0]) snprintf(path, sizeof path, "%s", s_path);
    else snprintf(path, sizeof path, "%s/css/portrait_bake.toml", sm_data_dir());
    if (bake_specs_load(&B.specs, path, err, sizeof err)) SDL_Log("bakedart: %s: %s", path, err);
    B.spec_gen++;
    B.light = BAKE_LIGHT_DEFAULT;
    css_look_default(&B.look);
    B.look_hash = css_look_bake_hash(&B.look);
    B.kgen = 1;
    B.jmu = SDL_CreateMutex();
    B.jcv = SDL_CreateCondition();
    B.cmu = SDL_CreateMutex();
    SDL_SetAtomicInt(&B.saver_done, 1);
    if (!B.jmu || !B.jcv || !B.cmu) return false;
    if (sm_cache_enabled() && sm_cache_root()) {
        if (P.started && !P.thr && !P.cc.e && !P.pre) {   // (a second init: read the pack here)
            bakecells_load(&B.cc);
            B.cc_on = true;
        } else {
            preload_join();
        }
    }
    if (!B.cc.run) B.cc.run = 1;
    B.ok = true;
    return true;
}

static void workers_start(void)
{
    if (B.nthr) return;
    const s32 n = cpu_threads(BA_THREADS);
    for (s32 i = 0; i < n; i++) {
        B.thr[B.nthr] = SDL_CreateThread(worker, "bakedart", NULL);
        if (B.thr[B.nthr]) B.nthr++;
    }
}

// The bake's file as it is now (its size and modification time; 0: no file): a picture from the cell cache whose bake
// was made again (portraitbake --rebuild keeps the key) is composited again.
static u64 bake_stamp(const SmCacheKey *k)
{
    char p[1200];
    SDL_PathInfo st;
    if (!sm_cache_entry_path(k, p, sizeof p) || !SDL_GetPathInfo(p, &st)) return 0;
    u64 v[2] = { st.size, (u64)st.modify_time };
    return sm_hash64(v, sizeof v, 0x7374616d70ull) | 1;
}

static int worker(void *u)
{
    SDL_LockMutex(B.jmu);
    for (;;) {
        BaJob *j = NULL;
        for (s32 i = 0; i < BA_JOBS; i++)
            if (B.job[i].state == JOB_QUEUED && (!j || B.job[i].order < j->order)) j = &B.job[i];
        if (!j) {
            if (B.quit) break;
            SDL_WaitCondition(B.jcv, B.jmu);
            continue;
        }
        j->state = JOB_RUNNING;
        SDL_UnlockMutex(B.jmu);
        u8 *bytes = NULL;
        size_t len = 0;
        bool ok = true;
        const u64 t0 = SDL_GetTicksNS();
        j->stamp = bake_stamp(&j->key);
        if (!j->check) {
            ok = sm_cache_get(&j->key, &bytes, &len);
            const u64 t1 = SDL_GetTicksNS();
            ok = ok && bakeport_read(&j->bp, bytes, len);
            free(bytes);
            j->ns_get = t1 - t0, j->ns_read = SDL_GetTicksNS() - t1;
            if (ok && j->pop_want && j->bp.bone_px && (j->pmask = malloc((size_t)j->bp.w * j->bp.h))) {
                const u64 t2 = SDL_GetTicksNS();
                j->pop_ok = bakeport_popout(&j->bp, &j->spec, j->tax, j->pmask, j->pop);
                if (!j->pop_ok) free(j->pmask), j->pmask = NULL;
                j->ns_pop = SDL_GetTicksNS() - t2;
            }
        }
        SDL_LockMutex(B.jmu);
        j->ok = ok;
        j->state = JOB_DONE;
    }
    SDL_UnlockMutex(B.jmu);
    return 0;
}

// (the workers' lock held) A job back to free, its result dropped.
static void job_clear(BaJob *j)
{
    bakeport_free(&j->bp);
    free(j->pmask);
    memset(j, 0, sizeof *j);
    j->entry = -1;
}

// The entry's job forgotten: a queued one freed, a running one's result dropped when it's done.
static void entry_unjob(BaEntry *e)
{
    if (!e->job && !e->cjob) return;
    SDL_LockMutex(B.jmu);
    for (s32 k = 0; k < 2; k++) {
        s32 *jj = k ? &e->cjob : &e->job;
        if (!*jj) continue;
        BaJob *j = &B.job[*jj - 1];
        if (j->state == JOB_QUEUED || j->state == JOB_DONE) job_clear(j);
        else j->entry = -1;
        *jj = 0;
    }
    SDL_UnlockMutex(B.jmu);
}

// A picture texture of either backend, and the handle a draw samples (BakedTex.tex).
static void pic_free(uintptr_t *t)
{
    if (!*t) return;
#ifdef SM_GPU
    if (!ba_gl()) {
        bga_target_free(*t);
        *t = 0;
        return;
    }
#endif
    GLuint g = (GLuint)*t;
    glDeleteTextures(1, &g);
    *t = 0;
}
static uintptr_t pic_handle(uintptr_t t)
{
#ifdef SM_GPU
    if (!ba_gl()) return bga_texture(t);
#endif
    return t;
}

static void entry_free(BaEntry *e)
{
    entry_unjob(e);
    pic_free(&e->cell_tex);
    pic_free(&e->full_tex);
    pic_free(&e->pop_tex);
    bakeport_free(&e->bp);
    memset(e, 0, sizeof *e);
}

static void scratch_free(void)
{
#ifdef SM_GPU
    if (!ba_gl()) {
        bga_scratch_free();
        B.sw = B.sh = 0;
        return;
    }
#endif
    glDeleteTextures(3, B.lay);
    if (B.rfl) glDeleteTextures(1, &B.rfl);
    if (B.rtab) glDeleteTextures(1, &B.rtab);
    if (B.comp) glDeleteTextures(1, &B.comp);
    if (B.mask) glDeleteTextures(1, &B.mask), B.mask = 0;
    memset(B.lay, 0, sizeof B.lay);
    B.rfl = B.rtab = B.comp = 0;
    B.sw = B.sh = 0;
}

static void entry_uncache(const BaEntry *e);

static void cache_flush(bool all);

void bakedart_shutdown(void)
{
    if (!B.ok) return;
    cache_flush(true);   // (what was composited and not kept yet: read back and written now)
    SDL_LockMutex(B.jmu);
    B.quit = true;
    SDL_BroadcastCondition(B.jcv);
    SDL_UnlockMutex(B.jmu);
    for (s32 i = 0; i < B.nthr; i++) SDL_WaitThread(B.thr[i], NULL);
    for (s32 i = 0; i < BA_JOBS; i++) bakeport_free(&B.job[i].bp);
    memset(B.job, 0, sizeof B.job);
    for (int i = 0; i < BA_MAX; i++)
        if (B.e[i].used) entry_free(&B.e[i]);
    scratch_free();
    if (ba_gl()) {
        glDeleteFramebuffers(1, &B.fbo);
        glDeleteFramebuffers(1, &B.ofbo);
        glDeleteProgram(B.prog);
        glDeleteProgram(B.down);
        glDeleteVertexArrays(1, &B.vao);
        for (int g = 0; g < GAME_LOOK_GAMES; g++)
            if (B.glut[g]) glDeleteTextures(1, &B.glut[g]);
    }
#ifdef SM_GPU
    else {
        bga_shutdown();
    }
#endif
    pre_free();
    bakecells_free(&B.cc);
    SDL_DestroyCondition(B.jcv);
    SDL_DestroyMutex(B.jmu);
    SDL_DestroyMutex(B.cmu);
    memset(&B, 0, sizeof B);
}

void bakedart_set_light(s32 preset)
{
    if (preset < 0 || preset >= BAKE_LIGHT_COUNT) preset = BAKE_LIGHT_DEFAULT;
    if (B.light != preset) B.kgen++;
    B.light = preset;
}

void bakedart_set_rules(const SkRule *rules, s32 n, u64 gen)
{
    if (n > 16) n = 16;
    if (gen == B.rules_gen && n == B.nrules) return;
    B.nrules = n;
    if (n) memcpy(B.rules, rules, sizeof *rules * (size_t)n);
    B.rules_gen = gen;
    const u64 h = bakecells_rules_hash(B.rules, B.nrules);
    if (h != B.rules_hash) B.rules_hash = h, B.kgen++;
}

static f32 ba_tilt(void);
static f32 ba_aspect(void);
static u32 ba_games(void) { return B.content && B.content->css.ok ? B.content->css.games : 0; }

// A fighter's resolved parameters (portrait_bake.toml's chain) with the layout's framing for the content's games on top
// (csslayout.h CssFrame: the cell crop's zoom x, its offset +; composite-time, so a change only crops the cells again).
static BakeSpec ba_resolve_now(s32 game, const char *id, s32 costume);
// ba_resolve's results kept (the select screen asks for every cell's spec several times a frame: the chain's string lookups were a
// tenth of its grid's main-thread time): two slots per (game, id, costume) hash, checked against everything the result reads.
enum { BA_MEMO = 2048 };
typedef struct BaMemo { bool ok; s32 game, costume; char id[48]; u32 spec_gen, frame_gen, games, used; f32 tilt; BakeSpec spec; } BaMemo;
static BaMemo *s_memo;
static const BakeSpec *ba_resolve_ref(s32 game, const char *id, s32 costume)
{
    static BakeSpec one;   // (not kept: off the main thread, or an id too long for a slot)
    static u32 clock;
    if (!id || strlen(id) >= sizeof s_memo->id || !SDL_IsMainThread() || (!s_memo && !(s_memo = calloc(BA_MEMO, sizeof *s_memo)))) {
        one = ba_resolve_now(game, id, costume);
        return &one;
    }
    const u64 h = sm_hash64(id, strlen(id), (u64)(u32)game * 0x9E3779B97F4A7C15ull + (u64)(u32)costume);
    const u32 fg = csslayout_frame_gen(), games = ba_games();
    const f32 tilt = ba_tilt();
    BaMemo *pair = &s_memo[(h % BA_MEMO) & ~1ull];
    for (s32 k = 0; k < 2; k++) {
        BaMemo *m = &pair[k];
        if (m->ok && m->game == game && m->costume == costume && m->spec_gen == B.spec_gen && m->frame_gen == fg && m->games == games && m->tilt == tilt &&
            !strcmp(m->id, id)) {
            m->used = ++clock;
            return &m->spec;
        }
    }
    BaMemo *m = !pair[0].ok || (pair[1].ok && pair[0].used <= pair[1].used) ? &pair[0] : &pair[1];
    m->spec = ba_resolve_now(game, id, costume);
    m->ok = true, m->game = game, m->costume = costume, m->spec_gen = B.spec_gen, m->frame_gen = fg, m->games = games, m->tilt = tilt, m->used = ++clock;
    snprintf(m->id, sizeof m->id, "%s", id);
    return &m->spec;
}
static BakeSpec ba_resolve(s32 game, const char *id, s32 costume) { return *ba_resolve_ref(game, id, costume); }
static BakeSpec ba_resolve_now(s32 game, const char *id, s32 costume)
{
    BakeSpec n = bake_spec_resolve(&B.specs, game, id, costume);
    CssFrame f;
    csslayout_frame(ba_games(), id, &f);
    n.crop_zoom *= f.zoom, n.crop_off[0] += f.x, n.crop_off[1] += f.y;
    if (ba_tilt() == 0.0F)   // the level layout (one or two games): the fighter's own framing there (flat_zoom, flat_offset)
        n.crop_zoom *= n.flat_zoom, n.crop_off[0] += n.flat_off[0], n.crop_off[1] += n.flat_off[1];
    return n;
}

static void ba_reframe(void);
void bakedart_set_content(const SessionContent *c)
{
    const f32 was = ba_tilt(), was_a = ba_aspect();
    B.content = c;
    if (ba_tilt() != was || ba_aspect() != was_a) B.kgen++;   // (the cells are cropped along the rows, to their aspect: other pictures)
    if (ba_games() != B.frame_games || csslayout_frame_gen() != B.frame_gen || ba_tilt() != was) ba_reframe();   // (another layout's framing)
}

bool bakedart_is_tex(uintptr_t tex)
{
    for (int i = 0; tex && B.ok && i < BA_MAX; i++)
        if (B.e[i].used && (pic_handle(B.e[i].cell_tex) == tex || pic_handle(B.e[i].full_tex) == tex)) return true;
    return false;
}

s32 bakedart_pending(void) { return B.ok ? B.last_pending + B.pending : 0; }

// Jobs whose entry went: their results dropped.
static void jobs_sweep(void)
{
    SDL_LockMutex(B.jmu);
    for (s32 i = 0; i < BA_JOBS; i++) {
        BaJob *j = &B.job[i];
        if (j->state == JOB_FREE || j->state == JOB_RUNNING) continue;
        BaEntry *e = j->entry >= 0 ? &B.e[j->entry] : NULL;
        if (!e || !e->used || e->serial != j->serial) {
            if (j->state == JOB_DONE) job_clear(j);
            continue;
        }
        // (an entry no longer asked for: its slot back, its job again when it's asked again)
        if (e->asked + 2 < B.frame) {
            if (e->job == i + 1) e->job = 0;
            if (e->cjob == i + 1) e->cjob = 0;
            job_clear(j);
        }
    }
    SDL_UnlockMutex(B.jmu);
}

void bakedart_frame(void)
{
    B.frame++;
    B.works = 0;
    B.ups = 0;
    B.t0 = SDL_GetTicksNS();
    B.last_pending = B.pending;
    B.last_blank = B.blank;
    if (B.first_ask_ns && !B.shown_logged && B.blank == 0 && B.frame > B.first_ask_frame + 1) {   // (no placeholder left)
        B.shown_logged = true;
        SDL_Log("bakedart: every cell asked for shows its picture: %.0f ms (%d frames) after the first was asked for",
                (double)(B.t0 - B.first_ask_ns) * 1e-6, (int)(B.frame - 1 - B.first_ask_frame));
    }
    if (B.first_ask_ns && !B.ready_logged && B.pending == 0 && B.frame > 2) {   // (the startup's time to every portrait)
        B.ready_logged = true;
        BakedArtStats st;
        bakedart_stats(&st);
        SDL_Log("bakedart: every portrait ready: %d cells (%d without a bake), %.0f ms (%d frames) after the first was asked for, %.0f ms after start",
                (int)st.cells, (int)st.missing, (double)(B.t0 - B.first_ask_ns) * 1e-6, (int)(B.frame - 1 - B.first_ask_frame), (double)B.t0 * 1e-6);
        SDL_Log("bakedart: %d from the cell cache (%.0f ms uploading), %d composited: %.0f ms reading bakes, %.0f ms decoding them "
                "(worker threads), %.0f ms on the GPU (submitting)",
                (int)B.nup, (double)B.ns_up * 1e-6, (int)B.nwork, (double)B.ns_get * 1e-6, (double)B.ns_read * 1e-6, (double)B.ns_gl * 1e-6);
        pre_free();   // (what the screen didn't ask for stays in the pack, inflated when asked)
    }
    game_looks_check();
    jobs_sweep();
    cache_flush(false);
    B.pending = 0;
    B.blank = 0;
}

u64 bakedart_main_ns(void) { return B.ns_up + B.ns_gl; }

void bakedart_stats(BakedArtStats *s)
{
    memset(s, 0, sizeof *s);
    for (int i = 0; B.ok && i < BA_MAX; i++) {
        const BaEntry *e = &B.e[i];
        if (!e->used) continue;
        s->entries++;
        s->missing += e->missing;
        if (e->cell_tex) s->cells++, s->gpu_bytes += tex_bytes(BAKEDART_CELL_W, BAKEDART_CELL_H, true);
        if (e->full_tex) s->fulls++, s->gpu_bytes += tex_bytes(BAKEDART_FULL, BAKEDART_FULL, true);
        s->kept_bytes += layer_bytes(&e->bp);
    }
    s->pending = bakedart_pending();
    if (B.sw) s->scratch_bytes = tex_bytes(B.sw, B.sh, false) * 3 + tex_bytes(B.sw, B.sh, true);
    if (B.ok) {
        SDL_LockMutex(B.cmu);
        s->cache_entries = B.cc.n, s->cache_bytes = B.cc.bytes;
        SDL_UnlockMutex(B.cmu);
    }
}

static GLuint tex_new(GLenum ifmt, GLenum fmt, GLenum type, u32 w, u32 h, bool mips)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)ifmt, (GLsizei)w, (GLsizei)h, 0, fmt, type, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mips ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (mips) glGenerateMipmap(GL_TEXTURE_2D);   // (complete from the start: sampled before its first composite never)
    return t;
}

static uintptr_t pic_new(u32 w, u32 h)
{
#ifdef SM_GPU
    if (!ba_gl()) return bga_target(w, h);
#endif
    return tex_new(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, w, h, true);
}

// The scratch at the bake's size (made again when a bake of another side comes: the portrait sizes, a tall fighter's raise).
static bool scratch_size(u32 w, u32 h)
{
#ifdef SM_GPU
    if (!ba_gl()) {
        if (!bga_scratch(w, h)) return false;
        B.sw = w, B.sh = h, B.comp = 1;   // (a flag: the gpu half owns the targets)
        return true;
    }
#endif
    if (B.sw == w && B.sh == h && B.comp) return true;
    scratch_free();
    for (int k = 0; k < 3; k++) B.lay[k] = tex_new(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, w, h, false);
    B.rfl = tex_new(GL_R8, GL_RED, GL_UNSIGNED_BYTE, 256, 1, false);
    B.rtab = tex_new(GL_RGBA32F, GL_RGBA, GL_FLOAT, 512, 1, false);
    B.comp = tex_new(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, w, h, true);
    B.sw = w, B.sh = h;
    GLint prev;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
    glBindFramebuffer(GL_FRAMEBUFFER, B.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, B.comp, 0);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
    glBindTexture(GL_TEXTURE_2D, 0);
    return ok;
}

static void upload(GLuint t, u32 x, u32 w, u32 h, GLenum fmt, GLenum type, const void *px)
{
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, (GLint)x, 0, (GLsizei)w, (GLsizei)h, fmt, type, px);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

static u64 hash_bytes(u64 h, const void *p, size_t n)
{
    const u8 *b = p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

// A game's game-lit inputs as one hash (its reference light and its look), for the pictures' keys.
static void game_hash(s32 g)
{
    u64 h = 0xcbf29ce484222325ull ^ (u64)B.gl_ok[g];
    if (B.gl[g]) h = hash_bytes(h, B.gl[g], sizeof *B.gl[g]);
    h = hash_bytes(h, &B.glook[g], sizeof B.glook[g]);
    if (h != B.ghash[g]) B.ghash[g] = h, B.kgen++;
    u64 hs = 0xcbf29ce484222325ull ^ 0x57ull;   // (the still's: its own light and the same look)
    if (B.gs[g]) hs = hash_bytes(hs, B.gs[g], sizeof *B.gs[g]);
    hs = hash_bytes(hs, &B.glook[g], sizeof B.glook[g]);
    if (hs != B.shash[g]) B.shash[g] = hs, B.kgen++;
}

void bakedart_set_still_light(s32 game, const GameLight *l)
{
    if (!B.ok || game < 0 || game >= GAME_LOOK_GAMES || B.gs[game] == l) return;
    B.gs[game] = l;
    game_hash(game);
}

// Whether an entry's full portrait (the still) is lit with the live panel's light rather than the cells' preset.
static bool ba_still_lit(const BaEntry *e)
{
    return !e->rel && !e->cellv && e->game >= 0 && e->game < GAME_LOOK_GAMES && B.gs[e->game];
}

// The game-lit composite's inputs: a game's reference light (models_game_light), its look (meshlook.h game_look_current);
// a change rekeys that game's portraits alone.
void bakedart_set_game_light(s32 game, const GameLight *l)
{
    if (!B.ok || game < 0 || game >= GAME_LOOK_GAMES) return;
    const u8 ok = l ? (u8)(1 + l->ok) : 0;
    if (B.gl[game] == l && B.gl_ok[game] == ok) return;
    B.gl[game] = l, B.gl_ok[game] = ok;
    game_hash(game);
    if (l && l->lut_ok && !ba_gl()) {
#ifdef SM_GPU
        bga_lut(game, l->lut);
        B.glut[game] = 1;   // (a flag: the gpu half keeps the texture)
#endif
    } else if (l && l->lut_ok) {   // (16^3 RGB8, red fastest: mesh_gl.c's LUT)
        if (!B.glut[game]) glGenTextures(1, &B.glut[game]);
        glBindTexture(GL_TEXTURE_3D, B.glut[game]);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage3D(GL_TEXTURE_3D, 0, GL_RGB8, 16, 16, 16, 0, GL_RGB, GL_UNSIGNED_BYTE, l->lut);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_3D, 0);
    }
}

static void game_looks_check(void)
{
    const GameLook *cur = game_look_current();
    for (s32 g = 0; g < GAME_LOOK_GAMES; g++)
        if (memcmp(&B.glook[g], &cur->g[g], sizeof cur->g[g])) B.glook[g] = cur->g[g], game_hash(g);
}
// The game-lit composite's uniforms for game `game` (false: no reference light: the studio rig's path).
static bool game_uniforms(s32 game, const BakePortrait *bp, BaGameU *gu, bool still)
{
    const bool in_range = game >= 0 && game < GAME_LOOK_GAMES;
    const GameLight *L = !in_range ? NULL : still ? B.gs[game] : B.light == BAKE_LIGHT_GAME ? B.gl[game] : NULL;
    if (ba_gl()) glUniform1i(glGetUniformLocation(B.prog, "u_lut3"), 5);   // (its own unit always: two sampler types on one unit fail the draw)
    if (!L) {
        if (ba_gl()) glUniform1i(glGetUniformLocation(B.prog, "u_gm"), -1);
        else if (gu) gu->gm = -1;
        return false;
    }
    const GameLookG *lk = &B.glook[game];
    // the time of Smash 4's day: the look's, else the reference (a match's start)
    const s32 tk = game_look_find("time");
    GameLightSet S;
    game_light_at(L, game_look_is_set(lk, tk) && lk->time >= 0.0F ? lk->time : -1.0F, &S);
    // world to the bake's eye: its view's rotation (column-major)
    const f32 *V = bp->view;
    #define ROT(o, v) ((o)[0] = V[0] * (v)[0] + V[4] * (v)[1] + V[8] * (v)[2], (o)[1] = V[1] * (v)[0] + V[5] * (v)[1] + V[9] * (v)[2], \
                       (o)[2] = V[2] * (v)[0] + V[6] * (v)[1] + V[10] * (v)[2])
    f32 gd[GAME_LIGHT_MAX][3], gc[GAME_LIGHT_MAX][3], amb[3], sky[3], gnd[3], fsky[3], fgnd[3], up[3], sh[3][4];
    const u32 n = S.n < GAME_LIGHT_MAX ? S.n : GAME_LIGHT_MAX;
    for (u32 i = 0; i < n; i++) {
        f32 l = sqrtf(S.dir[i][0] * S.dir[i][0] + S.dir[i][1] * S.dir[i][1] + S.dir[i][2] * S.dir[i][2]);
        f32 d[3] = { S.dir[i][0] / (l > 1e-6F ? l : 1.0F), S.dir[i][1] / (l > 1e-6F ? l : 1.0F), S.dir[i][2] / (l > 1e-6F ? l : 1.0F) };
        ROT(gd[i], d);
        for (int c = 0; c < 3; c++) gc[i][c] = S.col[i][c] * lk->key;
    }
    static const f32 kUp[3] = { 0.0F, 1.0F, 0.0F };
    ROT(up, kUp);
    for (int c = 0; c < 3; c++) {
        const f32 a = lk->ambient * lk->ambient_color[c];
        amb[c] = S.ambient[c] * a, sky[c] = S.amb_sky[c] * a, gnd[c] = S.amb_ground[c] * a;
        fsky[c] = S.fres_sky[c], fgnd[c] = S.fres_ground[c];
        ROT(sh[c], L->sh[c]);
        sh[c][3] = L->sh[c][3];
        for (int j = 0; j < 4; j++) sh[c][j] *= a;
    }
    #undef ROT
    MeshLook ml;
    game_look_mesh(lk, &ml);
    if (!ba_gl()) {   // the gpu half applies the same values (bakedart_gpu.c)
        if (gu) {
            _Static_assert(GAME_LIGHT_MAX == 4, "BaGameU holds four lights");
            memset(gu, 0, sizeof *gu);
            gu->gm = L->model, gu->gn = (s32)n, gu->lon = ml.on ? 1 : 0, gu->gcl = game == 2 ? 2.0F : 1.0F;
            memcpy(gu->gd, gd, sizeof gu->gd), memcpy(gu->gc, gc, sizeof gu->gc);
            memcpy(gu->gamb, amb, sizeof amb), memcpy(gu->gsky, sky, sizeof sky), memcpy(gu->ggnd, gnd, sizeof gnd);
            memcpy(gu->gfsky, fsky, sizeof fsky), memcpy(gu->gfgnd, fgnd, sizeof fgnd), memcpy(gu->gup, up, sizeof up), memcpy(gu->gsh, sh, sizeof sh);
            memcpy(gu->gsrim, L->rim_scene, sizeof gu->gsrim);
            memcpy(gu->lkg, ml.grade, sizeof gu->lkg), memcpy(gu->lkh, ml.grade2, sizeof gu->lkh), memcpy(gu->lkw, ml.wb, sizeof gu->lkw);
            memcpy(gu->lkl, ml.light, sizeof gu->lkl), memcpy(gu->lkr, ml.rim_col, sizeof gu->lkr), memcpy(gu->lku, ml.lut, sizeof gu->lku);
            gu->glut = L->lut_ok && B.glut[game] ? 1 : 0, gu->lut_game = game;
        }
        return true;
    }
    glUniform1i(glGetUniformLocation(B.prog, "u_gm"), L->model);
    glUniform1i(glGetUniformLocation(B.prog, "u_gn"), (GLint)n);
    if (n) glUniform3fv(glGetUniformLocation(B.prog, "u_gd"), (GLsizei)n, &gd[0][0]);
    if (n) glUniform3fv(glGetUniformLocation(B.prog, "u_gc"), (GLsizei)n, &gc[0][0]);
    glUniform3fv(glGetUniformLocation(B.prog, "u_gamb"), 1, amb);
    glUniform3fv(glGetUniformLocation(B.prog, "u_gsky"), 1, sky);
    glUniform3fv(glGetUniformLocation(B.prog, "u_ggnd"), 1, gnd);
    glUniform3fv(glGetUniformLocation(B.prog, "u_gfsky"), 1, fsky);
    glUniform3fv(glGetUniformLocation(B.prog, "u_gfgnd"), 1, fgnd);
    glUniform3fv(glGetUniformLocation(B.prog, "u_gup"), 1, up);
    glUniform4fv(glGetUniformLocation(B.prog, "u_gsh"), 3, &sh[0][0]);
    glUniform4fv(glGetUniformLocation(B.prog, "u_gsrim"), 1, L->rim_scene);
    glUniform1f(glGetUniformLocation(B.prog, "u_gcl"), game == 2 ? 2.0F : 1.0F);   // (Brawl's materials double channel 0)
    const bool lut = L->lut_ok && B.glut[game];
    glUniform1i(glGetUniformLocation(B.prog, "u_glut"), lut ? 1 : 0);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_3D, lut ? B.glut[game] : 0);
    glUniform1i(glGetUniformLocation(B.prog, "u_lut3"), 5);
    glUniform1i(glGetUniformLocation(B.prog, "u_lon"), ml.on ? 1 : 0);
    glUniform4fv(glGetUniformLocation(B.prog, "u_lkg"), 1, ml.grade);
    glUniform4fv(glGetUniformLocation(B.prog, "u_lkh"), 1, ml.grade2);
    glUniform3fv(glGetUniformLocation(B.prog, "u_lkw"), 1, ml.wb);
    glUniform4fv(glGetUniformLocation(B.prog, "u_lkl"), 1, ml.light);
    glUniform3fv(glGetUniformLocation(B.prog, "u_lkr"), 1, ml.rim_col);
    glUniform2fv(glGetUniformLocation(B.prog, "u_lku"), 1, ml.lut);
    return true;
}

void bakedart_set_budget_ms(f32 ms) { B.budget_ns = ms > 0.0F ? (u64)(ms * 1e6F) : 0; }
void bakedart_set_full_max(s32 n) { B.full_max = n > 0 ? n : 0; }

static size_t layer_bytes(const BakePortrait *b) { return b->albedo ? (size_t)b->w * b->h * (4 * 3 + (b->bone_px ? 2 : 0)) : 0; }
static void layers_drop(BakePortrait *b)
{
    free(b->albedo), free(b->normal), free(b->aux), free(b->bone_px);
    b->albedo = b->normal = b->aux = NULL, b->bone_px = NULL;
}

// The kept layers within the budget: the least recently asked go first (never keep's).
static void keep_trim(const BaEntry *keep)
{
    for (;;) {
        size_t total = 0;
        BaEntry *old = NULL;
        for (int i = 0; i < BA_MAX; i++) {
            BaEntry *x = &B.e[i];
            if (!x->used || !x->bp.albedo) continue;
            total += layer_bytes(&x->bp);
            if (x != keep && (!old || x->asked < old->asked)) old = x;
        }
        if (total <= B.keep || !old) return;
        layers_drop(&old->bp);
    }
}

void bakedart_keep_layers(size_t bytes)
{
    if (!B.ok) return;
    B.keep = bytes;
    keep_trim(NULL);
}

// The bake's layers composited into the scratch (premultiplied, mipmapped).
static void composite_scratch(const BaEntry *e, const BakePortrait *bp, bool still, bool again)
{
    BakeLight l;
    bakeport_light_preset(&l, still ? BAKE_LIGHT_GAME : B.light);
    css_look_bake_light(&B.look, &l, e->game);   // (the default look: bakeport_light_game's grade, nothing else)
    u8 fl[256] = { 0 };
    for (u32 r = 0; bp->rflags && r <= bp->nreg; r++) fl[r] = bp->rflags[r];
    // the region transforms: identity, or the theme's (sk_transforms, as the 3D recolour)
    for (u32 r = 0; r < 256; r++) sk_identity(B.xf + (size_t)r * SK_XF);
    if (e->themed && B.nrules) bakeport_transforms(bp, B.rules, B.nrules, B.xf);
#ifdef SM_GPU
    if (!ba_gl()) {
        static BaComp c;   // (a few KB: not on the stack)
        memset(&c, 0, sizeof c);
        c.alb = bp->albedo, c.nrm = bp->normal, c.aux = bp->aux, c.w = bp->w, c.h = bp->h, c.again = again;
        memcpy(c.rfl, fl, sizeof fl);
        c.rtab = B.xf, c.nreg = (s32)bp->nreg, c.gain = bp->gain > 0.0F ? bp->gain : 1.0F;
        memcpy(c.kd, l.key_dir, 12), memcpy(c.kc, l.key_col, 12), memcpy(c.fd, l.fill_dir, 12), memcpy(c.fc, l.fill_col, 12);
        memcpy(c.sky, l.sky, 12), memcpy(c.gnd, l.ground, 12), memcpy(c.rimc, l.rim_col, 12), memcpy(c.rimd, l.rim_dir, 8);
        c.p[0] = l.rim_power, c.p[1] = l.wrap, c.p[2] = l.ao, c.p[3] = l.spec;
        c.p2[0] = l.outline, c.p2[1] = l.exposure, c.p2[2] = l.sat, c.p2[3] = l.knee;
        c.p3[0] = l.contrast, c.p3[1] = l.sss, c.p3[2] = l.bounce, c.p3[3] = l.skin;
        memcpy(c.f2d, l.fill2_dir, 12), memcpy(c.f2c, l.fill2_col, 12), c.face = l.face;
        bakeport_face_box(bp, c.fbox);
        game_uniforms(e->game, bp, &c.g, still);
        bga_composite(&c);
        return;
    }
#endif
    if (!again) {   // (again: the same bake's second composite, its layers already up)
        upload(B.lay[0], 0, bp->w, bp->h, GL_RGBA, GL_UNSIGNED_BYTE, bp->albedo);
        upload(B.lay[1], 0, bp->w, bp->h, GL_RGBA, GL_UNSIGNED_BYTE, bp->normal);
        upload(B.lay[2], 0, bp->w, bp->h, GL_RGBA, GL_UNSIGNED_BYTE, bp->aux);
    }
    upload(B.rfl, 0, 256, 1, GL_RED, GL_UNSIGNED_BYTE, fl);
    upload(B.rtab, 0, 512, 1, GL_RGBA, GL_FLOAT, B.xf);
    glBindFramebuffer(GL_FRAMEBUFFER, B.fbo);
    glViewport(0, 0, (GLsizei)bp->w, (GLsizei)bp->h);
    glUseProgram(B.prog);
    static const char *const kTex[5] = { "u_alb", "u_nrm", "u_aux", "u_rfl", "u_rtab" };
    GLuint t[5] = { B.lay[0], B.lay[1], B.lay[2], B.rfl, B.rtab };
    for (int k = 0; k < 5; k++) {
        glActiveTexture(GL_TEXTURE0 + (GLenum)k);
        glBindTexture(GL_TEXTURE_2D, t[k]);
        glUniform1i(glGetUniformLocation(B.prog, kTex[k]), k);
    }
    glUniform1i(glGetUniformLocation(B.prog, "u_nreg"), (GLint)bp->nreg);
    glUniform1f(glGetUniformLocation(B.prog, "u_gain"), bp->gain > 0.0F ? bp->gain : 1.0F);
    glUniform3fv(glGetUniformLocation(B.prog, "u_kd"), 1, l.key_dir);
    glUniform3fv(glGetUniformLocation(B.prog, "u_kc"), 1, l.key_col);
    glUniform3fv(glGetUniformLocation(B.prog, "u_fd"), 1, l.fill_dir);
    glUniform3fv(glGetUniformLocation(B.prog, "u_fc"), 1, l.fill_col);
    glUniform3fv(glGetUniformLocation(B.prog, "u_sky"), 1, l.sky);
    glUniform3fv(glGetUniformLocation(B.prog, "u_gnd"), 1, l.ground);
    glUniform3fv(glGetUniformLocation(B.prog, "u_rimc"), 1, l.rim_col);
    glUniform2fv(glGetUniformLocation(B.prog, "u_rimd"), 1, l.rim_dir);
    glUniform4f(glGetUniformLocation(B.prog, "u_p"), l.rim_power, l.wrap, l.ao, l.spec);
    glUniform4f(glGetUniformLocation(B.prog, "u_p2"), l.outline, l.exposure, l.sat, l.knee);
    glUniform4f(glGetUniformLocation(B.prog, "u_p3"), l.contrast, l.sss, l.bounce, l.skin);
    glUniform3fv(glGetUniformLocation(B.prog, "u_f2d"), 1, l.fill2_dir);
    glUniform3fv(glGetUniformLocation(B.prog, "u_f2c"), 1, l.fill2_col);
    glUniform1f(glGetUniformLocation(B.prog, "u_face"), l.face);
    f32 fbox[5];
    bakeport_face_box(bp, fbox);
    glUniform4fv(glGetUniformLocation(B.prog, "u_fbox"), 1, fbox);
    glUniform1f(glGetUniformLocation(B.prog, "u_ffd"), fbox[4]);
    game_uniforms(e->game, bp, NULL, still);   // (the game-lit path instead: BAKE_LIGHT_GAME, or the still's)
    glBindVertexArray(B.vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    // (the mipmaps with the target unbound: generating them from a texture the bound framebuffer draws into reads a
    // stale level 0 on some drivers, the prototype's faded cells)
    glBindFramebuffer(GL_FRAMEBUFFER, gfx_gl_screen_fbo);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_3D, 0);
    for (int k = 4; k >= 0; k--) {
        glActiveTexture(GL_TEXTURE0 + (GLenum)k);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glBindTexture(GL_TEXTURE_2D, B.comp);
    glGenerateMipmap(GL_TEXTURE_2D);
}

// The scratch's rect (normalized, rows top first) into dst (w x h), then dst's mipmaps.
static void downsample(uintptr_t dst_, u32 w, u32 h, const f32 r[4], bool backdrop, bool outline, const u8 *mask)
{
    const f32 olw_ = outline ? fmaxf(1.5F, 0.012F * (f32)h) : 0.0F;   // (about 1.2% of the target's height)
#ifdef SM_GPU
    if (!ba_gl()) {
        const f32 bgp[3] = { B.look.backdrop_dim, B.look.backdrop_fall, B.look.backdrop_lift }, ol[4] = { olw_, 0.82F, 0.84F, 0.88F };
        bga_downsample(dst_, w, h, r, backdrop ? B.look.backdrop : 0.0F, bgp, ol, mask);
        return;
    }
#endif
    if (mask) {
        if (!B.mask) B.mask = tex_new(GL_R8, GL_RED, GL_UNSIGNED_BYTE, BAKEDART_CELL_W, BAKEDART_CELL_H, false);
        upload(B.mask, 0, w, h, GL_RED, GL_UNSIGNED_BYTE, mask);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    const GLuint dst = (GLuint)dst_;
    glBindFramebuffer(GL_FRAMEBUFFER, B.ofbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst, 0);
    glViewport(0, 0, (GLsizei)w, (GLsizei)h);
    glUseProgram(B.down);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, B.comp);
    glUniform1i(glGetUniformLocation(B.down, "u_src"), 0);
    // (the layers' rows are top first, so is the target's texture: v runs the same way in both)
    glUniform4f(glGetUniformLocation(B.down, "u_r"), r[0], r[1], r[2], r[3]);
    glUniform2f(glGetUniformLocation(B.down, "u_dst"), (f32)w, (f32)h);
    glUniform1f(glGetUniformLocation(B.down, "u_bg"), backdrop ? B.look.backdrop : 0.0F);
    glUniform3f(glGetUniformLocation(B.down, "u_bgp"), B.look.backdrop_dim, B.look.backdrop_fall, B.look.backdrop_lift);
    const f32 olw = outline ? fmaxf(1.5F, 0.012F * (f32)h) : 0.0F;   // (about 1.2% of the target's height)
    glUniform4f(glGetUniformLocation(B.down, "u_ol"), olw, 0.82F, 0.84F, 0.88F);
    glUniform1f(glGetUniformLocation(B.down, "u_mk"), mask ? 1.0F : 0.0F);
    if (mask) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, B.mask);
        glUniform1i(glGetUniformLocation(B.down, "u_mask"), 1);
        glActiveTexture(GL_TEXTURE0);
    }
    glBindVertexArray(B.vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    if (mask) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0);
    }
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, gfx_gl_screen_fbo);
    glBindTexture(GL_TEXTURE_2D, dst);
    glGenerateMipmap(GL_TEXTURE_2D);
}

// Make room for one more full portrait: the least recently asked one's goes (its cell stays).
static void full_room(const BaEntry *keep)
{
    s32 n = 0;
    BaEntry *old = NULL;
    for (int i = 0; i < BA_MAX; i++) {
        BaEntry *x = &B.e[i];
        if (!x->used || !x->full_tex || x == keep) continue;
        n++;
        if (!old || x->asked_full < old->asked_full) old = x;
    }
    if (n >= (B.full_max ? B.full_max : BA_FULL_MAX) && old) {
        pic_free(&old->full_tex);
        old->full_comp = 0;
    }
}


void bakedart_set_look(const CssLook *l)
{
    if (!B.ok) return;
    CssLook d;
    if (!l) css_look_default(&d), l = &d;
    if (css_look_bake_equal(&B.look, l)) return;
    B.look = *l;
    const u64 h = css_look_bake_hash(&B.look);
    if (h != B.look_hash) B.look_hash = h, B.kgen++;
}

// --- the cell cache -----------------------------------------------------------------------------------------------------

// A costume's pictures of one kind (BAKECELLS_PER_SLOT apply per slot).
static u64 entry_slot(const BaEntry *e, u8 what)
{
    u64 v[2] = { (u64)(u32)e->game << 32 | (u32)e->kind, (u64)(u32)e->costume << 8 | (u64)e->rel << 2 | (u64)e->themed << 1 | what };
    return sm_hash64(v, sizeof v, 0x736c6f74ull);
}

static void meta_from(BakeCellMeta *m, const BaEntry *e)
{
    memset(m, 0, sizeof *m);
    m->bake_w = e->bp.w, m->bake_h = e->bp.h;
    memcpy(m->view, e->bp.view, sizeof m->view);
    memcpy(m->proj, e->bp.proj, sizeof m->proj);
    memcpy(m->head, e->bp.head, sizeof m->head);
    memcpy(m->body, e->bp.body, sizeof m->body);
    m->feet_x = e->bp.feet_x;
    memcpy(m->cell, e->cell, sizeof m->cell);
    if (e->pop_ok) memcpy(m->pop, e->pop, sizeof m->pop);
    m->head_method = e->bp.head_method;
    snprintf(m->pose, sizeof m->pose, "%s", e->bp.pose);
    m->bake_stamp = e->stamp;
}

static void meta_to(BaEntry *e, const BakeCellMeta *m, u8 what)
{
    if (what == BAKECELL_CELL) {
        memcpy(e->cell, m->cell, sizeof e->cell);
        memcpy(e->pop, m->pop, sizeof e->pop);
        e->pop_ok = bake_spec_has_popout(&e->spec) && m->pop[2] > m->pop[0] && m->pop[3] > m->pop[1];
    }
    if (e->meta) return;
    e->bp.w = m->bake_w, e->bp.h = m->bake_h;
    memcpy(e->bp.view, m->view, sizeof m->view);
    memcpy(e->bp.proj, m->proj, sizeof m->proj);
    memcpy(e->bp.head, m->head, sizeof m->head);
    memcpy(e->bp.body, m->body, sizeof m->body);
    e->bp.feet_x = m->feet_x;
    e->bp.head_method = m->head_method;
    snprintf(e->bp.pose, sizeof e->bp.pose, "%s", m->pose);
    if (what == BAKECELL_FULL) memcpy(e->cell, m->cell, sizeof e->cell);
    e->stamp = m->bake_stamp;
    e->meta = true;
}

static void sv_add(const BakeCell *c, u8 *px)
{
    if (B.nsv == B.capsv) {
        s32 cap = B.capsv ? B.capsv * 2 : 64;
        BaSave *n = realloc(B.sv, sizeof *n * (size_t)cap);
        if (!n) {
            free(px);
            return;
        }
        B.sv = n, B.capsv = cap;
    }
    B.sv[B.nsv++] = (BaSave){ *c, px };
}

// The bake-missing marker (the official art at once next run), or its removal (the bake is there now).
static void cache_marker(const BaEntry *e, bool missing)
{
    if (!B.cc_on || !e->bake) return;
    const u64 k = bakecells_missing_key(e->bake);
    if (!missing) {
        SDL_LockMutex(B.cmu);
        bakecells_remove(&B.cc, k);
        SDL_UnlockMutex(B.cmu);
        return;
    }
    BakeCell c;
    memset(&c, 0, sizeof c);
    c.key = k, c.slot = k;
    sv_add(&c, NULL);
}

enum { CC_MISS, CC_TAKEN, CC_LATER };

// A picture from the cell cache into the entry's texture: CC_TAKEN, CC_MISS (composite it), CC_LATER (this frame's
// uploads are spent).
static s32 cache_take(BaEntry *e, u8 what)
{
    const u64 key = what == BAKECELL_CELL ? e->want_cell : what == BAKECELL_FULL ? e->want_full : e->want_pop;
    u64 *miss = what == BAKECELL_CELL ? &e->miss_cell : what == BAKECELL_FULL ? &e->miss_full : &e->miss_pop;
    if (!B.cc_on || *miss == key) return CC_MISS;
    // (a picture replacing one shown waits for the next frame past the budget; one with nothing to show yet never does:
    // the screen's first frame has every cell the cache has)
    const bool shown = what == BAKECELL_CELL ? e->cell_comp != 0 : what == BAKECELL_FULL ? e->full_comp != 0 : e->pop_comp != 0;
    if (shown && B.ups && SDL_GetTicksNS() - B.up_t0 > BA_UPLOAD_NS) return CC_LATER;
    // (a prefetch's, nothing shown waiting for it: one piece of work a frame, and only in a frame with nothing else. Six neighbours' full
    // pictures inflated in one frame took it to 110 ms on a Windows PC, the select screen's first second after a match)
    if (s_quiet && (B.ups || B.works)) return CC_LATER;
    const u64 t0 = SDL_GetTicksNS();
    if (!B.ups) B.up_t0 = t0;
    const u32 w = what != BAKECELL_FULL ? BAKEDART_CELL_W : BAKEDART_FULL, h = what != BAKECELL_FULL ? BAKEDART_CELL_H : BAKEDART_FULL;
    u8 *px = NULL;
    for (s32 i = 0; i < B.npre; i++)
        if (B.pre[i].key == key && B.pre[i].px) {
            px = B.pre[i].px, B.pre[i].px = NULL;
            break;
        }
    BakeCellMeta m;
    u64 stand_in = 0;   // a cell with nothing to show, its picture not in the cache: the costume's latest meanwhile
    SDL_LockMutex(B.cmu);
    s32 i = bakecells_find(&B.cc, key);
    bool ok = i >= 0 && B.cc.e[i].w == w && B.cc.e[i].h == h;
    if (!ok && !shown && what == BAKECELL_CELL) {   // (a new crop, look, light or theme since: shown until it's composited)
        const u64 slot = entry_slot(e, what);
        i = -1;
        for (s32 k = 0; k < B.cc.n; k++)
            if (B.cc.e[k].slot == slot && B.cc.e[k].w == w && B.cc.e[k].h == h && (i < 0 || B.cc.e[k].used > B.cc.e[i].used)) i = k;
        ok = i >= 0;
        if (ok) stand_in = B.cc.e[i].key;
    }
    if (ok) {
        m = B.cc.e[i].meta;
        if (!stand_in) bakecells_touch(&B.cc, i);
        if (!px) {   // (not inflated at start: here, under the lock, as the saver may drop it)
            px = malloc((size_t)w * h * 4);
            if (!px || !bakecells_decode(&B.cc.e[i], px)) ok = false;
        }
    }
    SDL_UnlockMutex(B.cmu);
    if (!ok) {
        free(px);
        *miss = key;
        return CC_MISS;
    }
    uintptr_t *t = what == BAKECELL_CELL ? &e->cell_tex : what == BAKECELL_FULL ? &e->full_tex : &e->pop_tex;
    if (!*t) {
        if (what == BAKECELL_FULL) full_room(e);
#ifdef SM_GPU
        if (!ba_gl()) *t = bga_target(w, h);
        else
#endif
            *t = tex_new(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, w, h, true);
    }
#ifdef SM_GPU
    if (!ba_gl()) {
        if (!bga_upload(*t, w, h, px)) {   // the frame's upload budget is spent: the picture comes next frame (counted as pending)
            if (getenv("SM_CSS_LOADLOG")) SDL_Log("cssload: bakedart: game %d kind %d c%d %s: no room in the frame's uploads", (int)e->game, (int)e->kind, (int)e->costume, what == BAKECELL_FULL ? "full" : "cell");
            if (!stand_in) pre_keep(key, px);   // (kept inflated for the next frame's try: the select screen's first frames inflated each cell
            else free(px);                      // again a frame until its upload fit, on the main thread; research/perf/launch.md)
            return CC_LATER;
        }
    } else
#endif
    {
        upload((GLuint)*t, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
        glGenerateMipmap(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    free(px);
    B.ups++;
    if (stand_in) {   // (stale on purpose: composited from the bake as a miss, this shown meanwhile)
        e->cell_comp = stand_in;
        *miss = key;
        B.ns_up += SDL_GetTicksNS() - t0;
        return CC_MISS;
    }
    meta_to(e, &m, what);
    if (what == BAKECELL_CELL) e->cell_comp = key;
    else if (what == BAKECELL_FULL) e->full_comp = key;
    else e->pop_comp = key;
    e->from_cache = true;
    e->dirty &= (u8)~(what == BAKECELL_CELL ? 1 : what == BAKECELL_FULL ? 2 : 4);
    B.nup++;
    B.ns_up += SDL_GetTicksNS() - t0;
    return CC_TAKEN;
}

typedef struct EncodeSpan {
    BaSave *sv;
    s32 n, k, step;
} EncodeSpan;

static int encode_span(void *u)
{
    EncodeSpan *d = u;
    for (s32 i = d->k; i < d->n; i += d->step) {
        BaSave *s = &d->sv[i];
        if (s->px && !bakecells_encode(s->px, s->c.w, s->c.h, &s->c.z, &s->c.zlen)) s->c.w = 0;   // (dropped below)
        free(s->px);
        s->px = NULL;
    }
    return 0;
}

typedef struct SaveJob {
    BaSave *sv;
    s32 n;
} SaveJob;

// The pictures deflated (a few threads), put into the pack, and the pack written.
static int saver_main(void *u)
{
    SaveJob *j = u;
    const u64 t0 = SDL_GetTicksNS();
    enum { MAXT = 4 };
    const s32 nt = cpu_threads(MAXT);
    EncodeSpan sp[MAXT];
    SDL_Thread *th[MAXT];
    for (s32 k = 0; k < nt; k++) {
        sp[k] = (EncodeSpan){ j->sv, j->n, k, nt };
        th[k] = k ? SDL_CreateThread(encode_span, "bakecells_enc", &sp[k]) : NULL;
        if (k && !th[k]) encode_span(&sp[k]);
    }
    encode_span(&sp[0]);
    for (s32 k = 1; k < nt; k++)
        if (th[k]) SDL_WaitThread(th[k], NULL);
    SmWriter w = { 0 };
    SDL_LockMutex(B.cmu);
    for (s32 i = 0; i < j->n; i++) {
        BakeCell *c = &j->sv[i].c;
        const bool marker = c->key == c->slot;   // (a marker: no pixels)
        if (marker || (c->w && c->z)) bakecells_put(&B.cc, c);
        free(c->z);
    }
    bakecells_write(&B.cc, &w);
    const s32 n = B.cc.n;
    const size_t bytes = B.cc.bytes;
    SDL_UnlockMutex(B.cmu);
    const bool ok = sm_cache_put(&(SmCacheKey){ "ui", "bakecells", "cells", 1, BAKECELLS_VERSION }, w.buf, w.len);
    if (!ok)
        SDL_Log("bakedart: cell cache %s: %d new, %d pictures, %.1f MB (%.1f MB file), %.0f ms", ok ? "written" : "NOT written", (int)j->n,
                (int)n, (double)bytes / 1048576.0, (double)w.len / 1048576.0, (double)(SDL_GetTicksNS() - t0) * 1e-6);
    free(w.buf);
    free(j->sv);
    free(j);
    SDL_SetAtomicInt(&B.saver_done, 1);
    return 0;
}

// Read back what was composited and stood long enough (all: everything, now), then hand the batch to the saver when
// nothing else is waiting (all: written before returning).
#ifdef SM_GPU
// The reads bga_read_start began that have arrived, into the batch (all: waited for, a bounded while; one that never comes is dropped,
// composited again next run).
static void reads_collect(bool all)
{
    const u64 t0 = SDL_GetTicksNS();
    for (;;) {
        for (s32 i = 0; i < B.nrd;) {
            BaRead *r = &B.rd[i];
            if (!bga_read_poll(r->r, r->px, r->c.w * r->c.h * 4u)) {
                i++;
                continue;
            }
            bga_read_free(r->r);
            sv_add(&r->c, r->px);
            B.rd[i] = B.rd[--B.nrd];
        }
        if (!all || !B.nrd || SDL_GetTicksNS() - t0 > 2000000000ull) break;
        SDL_Delay(1);
    }
    if (!all) return;
    for (s32 i = 0; i < B.nrd; i++) bga_read_free(B.rd[i].r), free(B.rd[i].px);
    B.nrd = 0;
}
#endif

static void cache_flush(bool all)
{
    if (!B.cc_on) return;
    // (all, the shutdown's: a batch still being written is waited for whatever else there is: the saver reads B.cc, which the shutdown frees
    // right after; written from a freed pack, the next run read a broken or nearly empty one and composited every portrait again)
    if (B.saver && (all || SDL_GetAtomicInt(&B.saver_done))) SDL_WaitThread(B.saver, NULL), B.saver = NULL;
#ifdef SM_GPU
    if (!ba_gl()) reads_collect(all);
#endif
    if (!all && B.last_pending > 0) return;   // (busy compositing: later)
    const u64 now = SDL_GetTicksNS();
    bool left = false;
    for (int i = 0; i < BA_MAX; i++) {
        BaEntry *e = &B.e[i];
        if (!e->used || !e->dirty) continue;
        if (!all && (now - e->dirty_ns < BA_SAVE_AFTER_NS || SDL_GetTicksNS() - now > BA_FLUSH_NS)) {
            left = true;
            continue;
        }
        u8 later = 0;   // (no read slot this frame: the next)
        for (u8 what = 0; what < 3; what++) {
            const uintptr_t t = what == BAKECELL_CELL ? e->cell_tex : what == BAKECELL_FULL ? e->full_tex : e->pop_tex;
            const u64 key = what == BAKECELL_CELL ? e->cell_comp : what == BAKECELL_FULL ? e->full_comp : e->pop_comp;
            if (!(e->dirty & (1u << what)) || !t || !key || !e->meta || (what == BAKECELL_POP && !e->pop_ok)) continue;
            const u32 w = what != BAKECELL_FULL ? BAKEDART_CELL_W : BAKEDART_FULL, h = what != BAKECELL_FULL ? BAKEDART_CELL_H : BAKEDART_FULL;
            BakeCell c;
            memset(&c, 0, sizeof c);
            c.key = key, c.slot = entry_slot(e, what), c.w = w, c.h = h;
            meta_from(&c.meta, e);
            u8 *px = malloc((size_t)w * h * 4);
            if (!px) continue;
#ifdef SM_GPU
            if (!ba_gl() && !all) {   // in a frame: never a blocking read (bga_read_start says why)
                uintptr_t r = B.nrd < BA_READS ? bga_read_start(t, w, h) : 0;
                if (!r) {
                    free(px);
                    later |= (u8)(1u << what), left = true;
                    continue;
                }
                B.rd[B.nrd++] = (BaRead){ r, c, px };
                continue;
            }
            if (!ba_gl()) {   // (the shutdown's: outside a frame)
                if (!bga_read(t, w, h, px)) {
                    free(px);
                    continue;
                }
            } else
#endif
            {
                glBindTexture(GL_TEXTURE_2D, (GLuint)t);
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
                glPixelStorei(GL_PACK_ALIGNMENT, 4);
                glBindTexture(GL_TEXTURE_2D, 0);
            }
            sv_add(&c, px);
        }
        e->dirty = later;
    }
    if (!B.nsv) return;
    if (all) {
        if (B.saver) SDL_WaitThread(B.saver, NULL), B.saver = NULL;
    } else if (left || B.saver || B.nrd) {
        return;   // (more to come, reads still arriving, or the last batch still being written)
    }
    SaveJob *j = malloc(sizeof *j);
    if (!j) return;
    *j = (SaveJob){ B.sv, B.nsv };
    B.sv = NULL, B.nsv = B.capsv = 0;
    SDL_SetAtomicInt(&B.saver_done, 0);
    if (all) {
        saver_main(j);
        return;
    }
    B.saver = SDL_CreateThread(saver_main, "bakecells_save", j);
    if (!B.saver) saver_main(j);
}

// --- the composite ------------------------------------------------------------------------------------------------------

// The select screen's rows' tilt (degrees): the content's lattice (CssLattice.tilt: level with one or two games), else the default.
static f32 ba_tilt(void) { return B.content && B.content->css.ok ? B.content->css.tilt : CSS_LATTICE_DEG; }
// The cells' aspect (the layout's tune, csslattice.h): the crop is cut to it.
static f32 ba_aspect(void) { return B.content && B.content->css.ok && B.content->css.sx > 0.0F ? B.content->css.tune.aspect : CSS_CELL_ASPECT; }

// The part of the bake the cell's picture is made from: the crop, grown where the spec's edge expansion reaches past the hexagon
// (bake_cell_window, by the select screen's lattice).
static void cell_window(const BaEntry *e, f32 win[4])
{
    if (e->pop_ok) {   // the pop-out: the crop grown to the mask's extent (the hexagon's shape is the select screen's to choose)
        bake_pop_window(e->cell, e->pop, win);
        return;
    }
    f32 sx = CSS_LAT_SX, sy = CSS_LAT_SY;
    if (B.content && B.content->css.ok && B.content->css.sx > 0.0F) sx = B.content->css.sx, sy = B.content->css.sy;
    if (bake_spec_expands(&e->spec)) bake_cell_window(e->cell, e->spec.expand, sx, sy, ba_tilt(), win);
    else memcpy(win, e->cell, sizeof(f32) * 4);   // (the crop alone)
}

// The pop-out's mask (the bake's size, W x H) over the picture's window win (normalized) at the picture's size (w x h): each pixel
// the mean of the bake's pixels it covers.
static void mask_cell(const u8 *m, u32 W, u32 H, const f32 win[4], u32 w, u32 h, u8 *out)
{
    for (u32 y = 0; y < h; y++) {
        const f32 v0 = win[1] + (win[3] - win[1]) * (f32)y / (f32)h, v1 = win[1] + (win[3] - win[1]) * (f32)(y + 1) / (f32)h;
        s32 y0 = (s32)(v0 * (f32)H), y1 = (s32)ceilf(v1 * (f32)H);
        y0 = y0 < 0 ? 0 : y0, y1 = y1 > (s32)H ? (s32)H : y1;
        for (u32 x = 0; x < w; x++) {
            const f32 u0 = win[0] + (win[2] - win[0]) * (f32)x / (f32)w, u1 = win[0] + (win[2] - win[0]) * (f32)(x + 1) / (f32)w;
            s32 x0 = (s32)(u0 * (f32)W), x1 = (s32)ceilf(u1 * (f32)W);
            x0 = x0 < 0 ? 0 : x0, x1 = x1 > (s32)W ? (s32)W : x1;
            u32 sum = 0, n = 0;
            for (s32 yy = y0; yy < y1; yy++)
                for (s32 xx = x0; xx < x1; xx++) sum += m[(size_t)yy * W + (u32)xx], n++;
            out[(size_t)y * w + x] = (u8)(n ? (sum + n / 2) / n : 0);
        }
    }
}

// Composite what the entry needs from bp (a worker's decoded bake, consumed; NULL: the layers kept in e->bp): its cell,
// and its full portrait when asked for lately.
static void entry_work(BaEntry *e, bool full, BakePortrait *fresh, BaPop *pre)
{
    if (pre && memcmp(pre->spec, &e->spec, sizeof e->spec)) free(pre->mask), pre->mask = NULL, pre = NULL;   // (the spec changed since: made here)
    BakePortrait bp = fresh ? *fresh : e->bp;
    const u64 tg = SDL_GetTicksNS();
    B.nwork++;
    const bool gl = ba_gl();
    GLint prev = 0, vp[4] = { 0 };
    GLboolean sc = 0, bl = 0, dt = 0;
    if (gl) {
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
        glGetIntegerv(GL_VIEWPORT, vp);
        sc = glIsEnabled(GL_SCISSOR_TEST), bl = glIsEnabled(GL_BLEND), dt = glIsEnabled(GL_DEPTH_TEST);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);
    }
#ifdef SM_GPU
    const bool susp = !gl && bga_suspend();   // (asked for in mid-frame: the canvas pass stands aside)
#endif
    if (!scratch_size(bp.w, bp.h)) {
#ifdef SM_GPU
        if (susp) bga_resume();
#endif
        if (fresh) bakeport_free(fresh);
        if (gl) glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
        return;
    }
    // A full portrait composites its cell too only when a cell is shown and stale: a player's costume other than the cells' own has no cell
    // on screen, and the hovered fighter's cell is normally the cell cache's already. The cell's part (its composite when the still has a
    // light of its own, ba_still_lit; the pop-out's mask, on the CPU; the downsamples) was most of a hover's 15-45 ms on the render thread.
    const bool relit = full && ba_still_lit(e);
    const bool cell = !full || (e->asked_cell + 2 >= B.frame && (e->cell_comp != e->want_cell || (e->pop_ok && e->pop_comp != e->want_pop)));
    bakeport_cell_rect(&bp, &e->spec, e->cell);   // (the spec's crop with its globals: crop_zoom, crop_offset)
    u64 tc = 0, tp = 0, td = 0;   // ($SM_CSS_LOADLOG: the composite's parts, ns)
#ifdef SM_GPU
    const u64 up0 = bga_upload_ns;
#else
    const u64 up0 = 0;
#endif
    if (cell) {
    u64 tq = SDL_GetTicksNS();
    composite_scratch(e, &bp, false, false);
    tc += SDL_GetTicksNS() - tq, tq = SDL_GetTicksNS();
    // the pop-out (bakeport_popout: from the bake's bone layer, the spec's bones and regions; none: the edge expansion's window)
    u8 *pmask = NULL;
    e->pop_ok = false;
    memset(e->pop, 0, sizeof e->pop);
    if (pre) {   // (the worker's)
        pmask = pre->mask, pre->mask = NULL;
        if (pmask) e->pop_ok = true, memcpy(e->pop, pre->rect, sizeof e->pop);
    } else if (bake_spec_has_popout(&e->spec) && bp.bone_px) {
        pmask = malloc((size_t)bp.w * bp.h);
        if (pmask && bakeport_popout(&bp, &e->spec, NULL, pmask, e->pop)) e->pop_ok = true;
        else free(pmask), pmask = NULL;
    }
    tp += SDL_GetTicksNS() - tq, tq = SDL_GetTicksNS();
    if (!e->cell_tex) e->cell_tex = pic_new(BAKEDART_CELL_W, BAKEDART_CELL_H);
    f32 win[4];
    cell_window(e, win);
    downsample(e->cell_tex, BAKEDART_CELL_W, BAKEDART_CELL_H, win, true, e->spec.sil_outline, NULL);
    td += SDL_GetTicksNS() - tq, tq = SDL_GetTicksNS();
    e->cell_comp = e->want_cell;
    e->dirty |= 1;
    if (pmask) {   // the pop-out's picture: the figure alone (no backdrop) times the mask at the cell's size, over the same window
        static u8 cm[BAKEDART_CELL_W * BAKEDART_CELL_H];
        mask_cell(pmask, bp.w, bp.h, win, BAKEDART_CELL_W, BAKEDART_CELL_H, cm);
        free(pmask);
        tp += SDL_GetTicksNS() - tq, tq = SDL_GetTicksNS();
        if (!e->pop_tex) e->pop_tex = pic_new(BAKEDART_CELL_W, BAKEDART_CELL_H);
        downsample(e->pop_tex, BAKEDART_CELL_W, BAKEDART_CELL_H, win, false, false, cm);
        td += SDL_GetTicksNS() - tq;
        e->pop_comp = e->want_pop;
        e->dirty |= 4;
    } else {
        pic_free(&e->pop_tex);
        e->pop_comp = 0;
    }
    }   // (cell)
    if (full) {
        if (!e->full_tex) {
            full_room(e);
            e->full_tex = pic_new(BAKEDART_FULL, BAKEDART_FULL);
        }
        static const f32 kAll[4] = { 0.0F, 0.0F, 1.0F, 1.0F };
        if (relit) composite_scratch(e, &bp, true, cell);   // (the still in the live panel's light: composited again if the cell's was, its layers kept)
        else if (!cell) composite_scratch(e, &bp, false, false);   // (the cell's composite is the full portrait's too: none made above)
        downsample(e->full_tex, BAKEDART_FULL, BAKEDART_FULL, kAll, false, e->spec.sil_outline, NULL);
        e->full_comp = e->want_full;
        e->dirty |= 2;
    }
    e->dirty_ns = SDL_GetTicksNS();
    if (gl) {
        glUseProgram(0);
        glBindVertexArray(0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
        glViewport(vp[0], vp[1], vp[2], vp[3]);
        if (sc) glEnable(GL_SCISSOR_TEST);
        if (bl) glEnable(GL_BLEND);
        if (dt) glEnable(GL_DEPTH_TEST);
    }
#ifdef SM_GPU
    if (susp) bga_resume();
#endif
    B.ns_gl += SDL_GetTicksNS() - tg;
    if (getenv("SM_CSS_LOADLOG"))
        SDL_Log("cssload: bakedart: game %d kind %d c%d composited (%s%s): %.1f ms on the render thread, %ux%u (cell: composite %.1f, pop-out %.1f, "
                "downsamples %.1f; layer uploads %.1f)", (int)e->game, (int)e->kind, (int)e->costume, full ? (cell ? "cell + full" : "full") : "cell", relit ? ", the still relit" : "",
                (double)(SDL_GetTicksNS() - tg) * 1e-6, (unsigned)bp.w, (unsigned)bp.h, (double)tc * 1e-6, (double)tp * 1e-6, (double)td * 1e-6,
#ifdef SM_GPU
                (double)(bga_upload_ns - up0) * 1e-6);
#else
                0.0 * (double)up0);
#endif
    // the meta stays (the camera, the rects, the regions for the theme), the layers only while the look studio keeps them
    if (fresh) {
        if (!B.keep) layers_drop(&bp);
        bakeport_free(&e->bp);
        e->bp = bp;
        memset(fresh, 0, sizeof *fresh);
        if (B.keep) keep_trim(e);
    }
    e->meta = true;
}

static bool budget_left(void)
{
    u64 b = B.budget_ns ? B.budget_ns : BA_BUDGET_NS;
    if (B.last_blank > 0 && b < BA_BOOST_NS) b = BA_BOOST_NS;
    return B.works == 0 || SDL_GetTicksNS() - B.t0 < b;
}

// The entry's bake in the import cache: the select screen's, or the relative-scale one. The select screen's at the player's portrait
// size (bakeport_res); while a new size moves in (bakeport_res_moving) one not made at it yet is read at the old size it has (the
// grid keeps its old picture until the new one lands: never a blank cell for a re-bake). Chosen once for the entry (the probe is a
// file's header, on the main thread only while a size moves).
static bool entry_bake_key(BaEntry *e, char *item, size_t n, SmCacheKey *k)
{
    if (e->rel) return bakeport_rel_key(e->game, e->kind, e->costume, &e->spec, item, n, k);
    if (!e->res) {
        e->res = bakeport_res();
        u32 alt[BAKE_SIZES];
        const s32 na = bakeport_res_alt(alt);
        if (na && bakeport_key(e->game, e->kind, e->costume, &e->spec, e->res, BAKE_SS, item, n, k) && !sm_cache_has(k, NULL))
            for (s32 i = 0; i < na; i++)
                if (bakeport_key(e->game, e->kind, e->costume, &e->spec, alt[i], BAKE_SS, item, n, k) && sm_cache_has(k, NULL)) {
                    e->res = alt[i];
                    break;
                }
    }
    return bakeport_key(e->game, e->kind, e->costume, &e->spec, e->res, BAKE_SS, item, n, k);
}

// The bake's identity (once) and the pictures' keys under today's inputs. False: no bake to be had (skipped, or its game
// isn't open).
static bool entry_keys(BaEntry *e)
{
    if (!e->bake) {
        char item[96];
        SmCacheKey k;
        if (e->spec.skip || !entry_bake_key(e, item, sizeof item, &k)) return false;
        e->bake = bakecells_bake_id(&k);
        if (B.cc_on) {
            SDL_LockMutex(B.cmu);
            s32 i = bakecells_find(&B.cc, bakecells_missing_key(e->bake));
            if (i >= 0) e->hint_missing = true, bakecells_touch(&B.cc, i);
            SDL_UnlockMutex(B.cmu);
        }
    }
    if (e->kgen != B.kgen) {
        const bool gl = B.light == BAKE_LIGHT_GAME && e->game >= 0 && e->game < GAME_LOOK_GAMES;
        const bool sl = ba_still_lit(e);
        BakeCellInputs in = { e->bake, BAKECELL_CELL, BAKEDART_CELL_W, BAKEDART_CELL_H, &e->spec, B.light, gl ? B.ghash[e->game] : 0,
                              B.look_hash, e->themed, B.nrules ? B.rules_hash : 0, ba_tilt(), ba_aspect() };
        e->want_cell = bakecells_key(&in);
        in.what = BAKECELL_POP;
        e->want_pop = bake_spec_has_popout(&e->spec) ? bakecells_key(&in) : 0;
        in.what = BAKECELL_FULL, in.w = in.h = BAKEDART_FULL;
        if (sl) in.light = BAKE_LIGHT_GAME, in.game_light = B.shash[e->game];   // (the still: the live panel's light, whatever the cells' preset)
        e->want_full = bakecells_key(&in);
        e->kgen = B.kgen;
    }
    return true;
}

// No bake after all: remembered (and kept as the cell cache's marker).
static void entry_missing(BaEntry *e)
{
    e->missing = true;
    if (!e->hint_missing) cache_marker(e, true);
    e->hint_missing = false;
}

// A job for the entry (its bake read, or check: its stamp alone) in the first free slot, if there is one (a check only
// with a slot to spare: reads first).
static void job_queue(BaEntry *e, bool check)
{
    char item[96];
    SmCacheKey k;
    if (!entry_bake_key(e, item, sizeof item, &k)) return;
    SDL_LockMutex(B.jmu);
    s32 f = -1, nfree = 0;
    for (s32 i = 0; i < BA_JOBS; i++)
        if (B.job[i].state == JOB_FREE) nfree++, f = f < 0 ? i : f;
    if (f >= 0 && (!check || nfree >= 2)) {
        BaJob *q = &B.job[f];
        memset(q, 0, sizeof *q);
        snprintf(q->item, sizeof q->item, "%s", item);
        q->key = k, q->key.item = q->item;
        q->entry = (s32)(e - B.e), q->serial = e->serial, q->order = ++B.order | (check ? 1ull << 62 : 0), q->check = check;
        if (!check && bake_spec_has_popout(&e->spec)) q->pop_want = true, memcpy(&q->spec, &e->spec, sizeof q->spec), q->tax = sk_taxonomy();
        q->state = JOB_QUEUED;
        *(check ? &e->cjob : &e->job) = f + 1;
        SDL_SignalCondition(B.jcv);
    }
    SDL_UnlockMutex(B.jmu);
    if (f >= 0) workers_start();
}

// The composite's work for a stale entry: from the kept layers, else from its job (queued when there's room, its
// result composited once a worker has it). False: there is no bake.
static bool entry_progress(BaEntry *e, bool full)
{
    // (a prefetch's composite: as cache_take's, one piece of work a frame, and that in a frame with nothing else)
    const bool room = budget_left() && !(s_quiet && (B.ups || B.works));
    if (e->bp.albedo) {
        if (!room) return true;
        B.works++;
        entry_work(e, full, NULL, NULL);
        return true;
    }
    SDL_LockMutex(B.jmu);
    BaJob *j = e->job ? &B.job[e->job - 1] : NULL;
    if (j && j->state == JOB_DONE) {
        if (!j->ok) {
            job_clear(j);
            SDL_UnlockMutex(B.jmu);
            e->job = 0;
            entry_missing(e);
            return false;
        }
        if (!room) {
            SDL_UnlockMutex(B.jmu);
            return true;
        }
        BakePortrait bp = j->bp;
        B.ns_get += j->ns_get, B.ns_read += j->ns_read + j->ns_pop;
        e->stamp = j->stamp, e->checked = true;   // (read just now)
        BakeSpec js;
        BaPop pop = { &js, j->pop_ok, j->pmask, { 0 } };
        const bool has_pop = j->pop_want;
        if (has_pop) memcpy(&js, &j->spec, sizeof js), memcpy(pop.rect, j->pop, sizeof pop.rect);
        memset(&j->bp, 0, sizeof j->bp);
        j->pmask = NULL;
        job_clear(j);
        SDL_UnlockMutex(B.jmu);
        e->job = 0;
        if (e->hint_missing) cache_marker(e, false), e->hint_missing = false;   // (it's there now)
        B.works++;
        entry_work(e, full, &bp, has_pop ? &pop : NULL);
        free(pop.mask);   // (not taken: a full portrait alone, or the spec changed)
        bakeport_free(&bp);   // (what entry_work didn't keep: nothing, normally)
        return true;
    }
    SDL_UnlockMutex(B.jmu);
    if (!j) job_queue(e, false);
    return true;
}

// A picture from the cell cache: its bake checked against the file in the background (a worker's stat); a bake made
// again since composites again (the old picture shown meanwhile).
static void entry_check(BaEntry *e)
{
    SDL_LockMutex(B.jmu);
    BaJob *j = e->cjob ? &B.job[e->cjob - 1] : NULL;
    if (j && j->state == JOB_DONE) {
        const u64 now = j->stamp;
        job_clear(j);
        e->cjob = 0;
        e->checked = true;
        SDL_UnlockMutex(B.jmu);
        if (now != e->stamp) {
            SDL_LockMutex(B.cmu);
            bakecells_remove(&B.cc, e->cell_comp), bakecells_remove(&B.cc, e->full_comp);
            if (e->pop_comp) bakecells_remove(&B.cc, e->pop_comp);
            SDL_UnlockMutex(B.cmu);
            e->miss_cell = e->want_cell, e->miss_full = e->want_full, e->miss_pop = e->want_pop;
            if (e->pop_comp) e->pop_comp = ~e->want_pop;
            if (e->cell_comp) e->cell_comp = ~e->want_cell;
            if (e->full_comp) e->full_comp = ~e->want_full;
            e->meta = false;
        }
        return;
    }
    SDL_UnlockMutex(B.jmu);
    if (!j) job_queue(e, true);
}

// The entry's pictures out of the cell cache (its bake was made again in this process).
static void entry_uncache(const BaEntry *e)
{
    if (!B.cc_on) return;
    const u64 k[7] = { e->cell_comp, e->full_comp, e->want_cell, e->want_full, e->pop_comp, e->want_pop, e->bake ? bakecells_missing_key(e->bake) : 0 };
    SDL_LockMutex(B.cmu);
    for (int i = 0; i < 7; i++)
        if (k[i]) bakecells_remove(&B.cc, k[i]);
    SDL_UnlockMutex(B.cmu);
    for (s32 i = 0; i < B.npre; i++)
        for (int q = 0; q < 6; q++)
            if (B.pre[i].key == k[q]) free(B.pre[i].px), B.pre[i].px = NULL;
}

// entry_for's last answer per key hash (checked before use, so never stale): the select screen asks for each of its ~250 cells a few
// times a frame, and the walk over BA_MAX entries was most of each ask.
static s16 s_entry_hint[2 * BA_MAX];
static BaEntry *entry_for(s32 game, s32 kind, s32 costume, const char *id, bool themed, bool rel, bool cellv)
{
    if (themed) costume = 0;   // the theme costume: costume 0 recoloured
    const u32 hk = ((u32)game * 0x9E3779B1u ^ (u32)kind * 0x85EBCA77u ^ (u32)costume * 0xC2B2AE3Du ^ (u32)themed << 29 ^ (u32)rel << 30 ^ (u32)cellv << 31) %
                   (u32)(2 * BA_MAX);
    {
        const s32 hi = s_entry_hint[hk] - 1;
        BaEntry *x = hi >= 0 ? &B.e[hi] : NULL;
        if (x && x->used && x->game == game && x->kind == kind && x->costume == costume && x->themed == themed && x->rel == rel && x->cellv == cellv) return x;
    }
    BaEntry *fr = NULL, *old = NULL;
    for (int i = 0; i < BA_MAX; i++) {
        BaEntry *x = &B.e[i];
        if (!x->used) {
            if (!fr) fr = x;
            continue;
        }
        if (x->game == game && x->kind == kind && x->costume == costume && x->themed == themed && x->rel == rel && x->cellv == cellv) {
            s_entry_hint[hk] = (s16)(i + 1);
            return x;
        }
        if (!old || x->asked < old->asked) old = x;
    }
    if (!fr) {   // least recently asked out
        entry_free(old);
        fr = old;
    }
    BaEntry *e = fr;
    memset(e, 0, sizeof *e);
    e->used = true, e->game = game, e->kind = kind, e->costume = costume, e->themed = themed, e->rel = rel, e->cellv = cellv;
    e->serial = ++B.serial;
    snprintf(e->fid, sizeof e->fid, "%s", id);
    e->spec = ba_resolve(game, id, costume);
    if (cellv) e->spec = bake_spec_cell(&e->spec);
    s_entry_hint[hk] = (s16)(e - B.e + 1);
    return e;
}

// snprintf(dst, n, "%s", src) without the format's cost (src at most `sn` bytes: a char array that may lack its NUL)
static void str_put(char *dst, size_t n, const char *src, size_t sn)
{
    size_t k = strnlen(src, sn);
    if (k >= n) k = n - 1;
    memcpy(dst, src, k);
    dst[k] = 0;
}

// cellb: a full picture of the grid cell's own bake (bake_spec_cell) when the fighter has one, the pose studio's (bakedart_full_cell)
static s32 get_c(s32 game, s32 kind, s32 costume, const char *id, bool themed, bool full, bool rel, bool cellb, BakedTex *out)
{
    if (!B.ok || !id) return BAKEDART_NONE;
    if (!B.first_ask_ns) B.first_ask_ns = SDL_GetTicksNS(), B.first_ask_frame = B.frame;
    BaEntry *e = entry_for(game, kind, costume, id, themed, rel, false);
    if ((!full || cellb) && !rel && bake_spec_has_cell(&e->spec)) e = entry_for(game, kind, costume, id, themed, rel, true);   // (the cell's own render)
    e->asked = B.frame;
    if (full) e->asked_full = B.frame;
    else e->asked_cell = B.frame;
    if (e->missing) return BAKEDART_NONE;
    if (!entry_keys(e)) {
        e->missing = true;
        return BAKEDART_NONE;
    }
    // (a full portrait's own cell only when a cell shows it too: entry_work skips the cell nobody asked for)
    bool sc = (!full || e->asked_cell + 2 >= B.frame) && e->cell_comp != e->want_cell, sf = full && e->full_comp != e->want_full;
    if (sc || sf || (!full && e->pop_ok && e->pop_comp != e->want_pop)) {
        s32 r = CC_MISS;   // the cell cache first
        if (sc && (r = cache_take(e, BAKECELL_CELL)) == CC_TAKEN) sc = false;
        if (!full && !sc && e->pop_ok && e->pop_comp != e->want_pop && r != CC_LATER && (r = cache_take(e, BAKECELL_POP)) != CC_TAKEN)
            sc = r == CC_MISS;   // (no pop-out picture in the cache: the cell composited again with it)
        if (sf && r != CC_LATER && (r = cache_take(e, BAKECELL_FULL)) == CC_TAKEN) sf = false;
        if (sc || sf) {
            if (!s_quiet) B.pending++;   // (the old picture meanwhile, if there is one)
            const bool lately = e->full_tex && e->asked_full + 2 >= B.frame && e->full_comp != e->want_full;
            if (r != CC_LATER && !entry_progress(e, sf || lately)) return BAKEDART_NONE;
        }
    }
    if (e->from_cache && !e->checked && B.cc_on) entry_check(e);
    const uintptr_t t = full ? e->full_tex : e->cell_tex;
    if (!t || !(full ? e->full_comp : e->cell_comp)) {
        if (e->hint_missing) return BAKEDART_NONE;   // (no bake last time: the official art while it's checked again)
        if (!s_quiet) B.blank++;
        return BAKEDART_WAIT;
    }
    if (!out) return BAKEDART_READY;
    memset(out, 0, sizeof *out);
    out->tex = pic_handle(t), out->premul = true;
    if (full) {
        out->w = out->h = BAKEDART_FULL;
        memcpy(out->cell, e->cell, sizeof out->cell);
    } else {
        out->w = BAKEDART_CELL_W, out->h = BAKEDART_CELL_H;
        f32 win[4];   // (the crop's place in the picture: all of it, unless an edge expansion's margin was composited round it)
        cell_window(e, win);
        memcpy(out->window, win, sizeof out->window);
        const f32 ww = fmaxf(win[2] - win[0], 1e-4F), wh = fmaxf(win[3] - win[1], 1e-4F);
        out->cell[0] = (e->cell[0] - win[0]) / ww, out->cell[1] = (e->cell[1] - win[1]) / wh;
        out->cell[2] = (e->cell[2] - win[0]) / ww, out->cell[3] = (e->cell[3] - win[1]) / wh;
        if (e->pop_ok && e->pop_tex && e->pop_comp == e->want_pop) {
            out->pop = pic_handle(e->pop_tex);
            const f32 mu = 0.02F;   // (the feather and the sampling's reach)
            out->pop_rect[0] = (e->pop[0] - win[0]) / ww - mu, out->pop_rect[1] = (e->pop[1] - win[1]) / wh - mu;
            out->pop_rect[2] = (e->pop[2] - win[0]) / ww + mu, out->pop_rect[3] = (e->pop[3] - win[1]) / wh + mu;
        }
    }
    out->bake_w = e->bp.w, out->bake_h = e->bp.h, out->head_method = e->bp.head_method;
    memcpy(out->bake_head, e->bp.head, sizeof out->bake_head);
    memcpy(out->bake_body, e->bp.body, sizeof out->bake_body);
    out->bake_feet_x = e->bp.feet_x;
    // the silhouette with a small margin, square-ish so a tall and a wide fighter fill the panel alike
    const f32 *b = e->bp.body;
    f32 cx = (b[0] + b[2]) * 0.5F, cy = (b[1] + b[3]) * 0.5F, hw = (b[2] - b[0]) * 0.5F * 1.04F, hh = (b[3] - b[1]) * 0.5F * 1.04F;
    out->body[0] = cx - hw, out->body[1] = cy - hh, out->body[2] = cx + hw, out->body[3] = cy + hh;
    memcpy(out->view, e->bp.view, sizeof out->view);
    memcpy(out->proj, e->bp.proj, sizeof out->proj);
    str_put(out->pose, sizeof out->pose, e->bp.pose, sizeof e->bp.pose);
    str_put(out->motion, sizeof out->motion, e->spec.motion, sizeof e->spec.motion);
    str_put(out->face, sizeof out->face, e->spec.face, sizeof e->spec.face);
    out->frame = e->spec.frame, out->face_frame = e->spec.face_frame, out->yaw = e->spec.yaw;
    // what was baked, when the bake fell back from the spec's pose (portraitbake: no victory pose, or one out of
    // sight): "motion@frame yaw Y[ face F]"
    if (!e->pose_n || strcmp(e->pose_seen, e->bp.pose)) {   // (parsed once per pose: this runs for every cell several times a frame)
        e->pose_fr = e->pose_yw = 0.0F;
        e->pose_n = 2 + sscanf(e->bp.pose, "%31[^@]@%f yaw %f", e->pose_mo, &e->pose_fr, &e->pose_yw);
        str_put(e->pose_seen, sizeof e->pose_seen, e->bp.pose, sizeof e->bp.pose);
    }
    const char *mo = e->pose_mo;
    const f32 fr = e->pose_fr, yw = e->pose_yw;
    if (e->pose_n - 2 == 3 && (strcmp(mo, e->spec.motion) || fr != e->spec.frame)) {
        snprintf(out->motion, sizeof out->motion, "%s", mo);
        out->frame = fr, out->yaw = yw;
        if (!strstr(e->bp.pose, " face ")) out->face[0] = 0, out->face_frame = 0.0F;
    }
    return BAKEDART_READY;
}

static s32 get(s32 game, s32 kind, s32 costume, const char *id, bool themed, bool full, bool rel, BakedTex *out)
{
    return get_c(game, kind, costume, id, themed, full, rel, false, out);
}

s32 bakedart_full_cell(s32 game, s32 kind, s32 costume, const char *id, bool themed, BakedTex *out)
{
    return get_c(game, kind, costume, id, themed, true, false, true, out);
}

void bakedart_prefetch_full(s32 game, s32 kind, s32 costume, const char *id, bool themed)
{
    if (!B.ok) return;
    // (never at the cost of a picture shown: with the GPU's full portraits nearly all asked for lately, a new one would push one out)
    s32 recent = 0;
    const s32 most = B.full_max ? B.full_max : BA_FULL_MAX;
    for (int i = 0; i < BA_MAX; i++) recent += B.e[i].used && B.e[i].full_tex && B.e[i].asked_full + 2 >= B.frame;
    if (recent >= most - 2) return;
    s_quiet = true;
    get(game, kind, costume, id, themed, true, false, NULL);
    s_quiet = false;
}

s32 bakedart_full(s32 game, s32 kind, s32 costume, const char *id, bool themed, BakedTex *out)
{
    return get(game, kind, costume, id, themed, true, false, out);
}

s32 bakedart_full_rel(s32 game, s32 kind, s32 costume, const char *id, bool themed, BakedTex *out)
{
    return get(game, kind, costume, id, themed, true, true, out);
}

s32 bakedart_cell(s32 game, s32 kind, s32 costume, const char *id, bool themed, BakedTex *out)
{
    return get(game, kind, costume, id, themed, false, false, out);
}

bool bakedart_get(s32 game, s32 kind, s32 costume, const char *id, bool themed, BakedTex *out)
{
    return get(game, kind, costume, id, themed, true, false, out) == BAKEDART_READY;
}

bool bakedart_spec(s32 game, const char *id, s32 costume, BakeSpec *out)
{
    if (!B.ok) return false;
    *out = ba_resolve(game, id, costume);
    return true;
}

const struct BakeSpec *bakedart_spec_ref(s32 game, const char *id, s32 costume) { return B.ok ? ba_resolve_ref(game, id, costume) : NULL; }

static void ba_respec(void);
static void ba_reframe(void)
{
    B.frame_games = ba_games(), B.frame_gen = csslayout_frame_gen();
    if (B.ok) ba_respec();
}

void bakedart_set_specs(const BakeSpecs *s)
{
    if (!B.ok || !s) return;
    B.specs = *s;
    B.spec_gen++;
    ba_respec();
}

// Every entry's parameters resolved again (the file's or the framing changed).
static void ba_respec(void)
{
    // a portrait whose bake is the same (its key: the pose, the camera) stays; a crop or outline change only rekeys its
    // pictures (cropped again from the same bake, the old cell shown meanwhile)
    for (int i = 0; i < BA_MAX; i++) {
        BaEntry *e = &B.e[i];
        if (!e->used) continue;
        BakeSpec n = ba_resolve(e->game, e->fid, e->costume);
        if (e->cellv) n = bake_spec_cell(&n);
        if (n.skip != e->spec.skip || bake_spec_hash(&n) != bake_spec_hash(&e->spec)) {
            entry_free(e);
            continue;
        }
        if (memcmp(&n, &e->spec, sizeof n)) e->spec = n, e->kgen = 0;
    }
}

void bakedart_forget(s32 game, s32 kind)
{
    for (int i = 0; B.ok && i < BA_MAX; i++)
        if (B.e[i].used && B.e[i].game == game && B.e[i].kind == kind) entry_uncache(&B.e[i]), entry_free(&B.e[i]);
}

void bakedart_forget_game(s32 game)
{
    for (int i = 0; B.ok && i < BA_MAX; i++)
        if (B.e[i].used && (game < 0 || B.e[i].game == game)) entry_uncache(&B.e[i]), entry_free(&B.e[i]);
}
