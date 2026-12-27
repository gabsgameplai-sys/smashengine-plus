// nightwcu.c — see nightwcu.h. A sequence of scenes (SM_WCU_SCENES, 10), each a moment of the match from the log (nightrec_sim_at), its fighters
// held still at the scene's last tick and drawn as their wire alone; one scene animates out (the animate-in reversed, on the same top-left-first sweep) while the next animates in.
// The scenes take two slots in turn (their own Sims and targets), so the outgoing and the incoming draw in the same frame; the composite lays
// both over black. Per frame and slot: the fighters into three targets (the wire's hidden-line and x-ray layers, and their eye positions for the
// outline and the tints), the anchors first while the slot animates (mesh_set_wire_in). Types 1-3 shed the victim's extremities (mesh_set_shed's
// LIMB mode): the shed anchors (the victim at up to 8 ticks along its path from the detach to the shown tick, drawn once per scene) give each
// piece the place it left the body and its velocity there; each piece lies still where that velocity took it, at a fixed turn, and the pieces only
// expand slowly from the point of impact on the scene's own clock (the World is still).
#include "nightwcu.h"
#include "nightcutout.h"
#include "nightex.h"
#include "nightrec.h"
#include "nightscene.h"
#include "nightvar.h"
#include "strandfn.h"
#include "killframe.h"
#include "wiretrace.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "camera.h"
#include "mesh.h"
#include "sm_assets.h"
#include "sm_player.h"
#ifdef SM_GPU
#include "cssgpu.h"
#endif

#define WCU_H 1080u
#define WCU_W_MIN 1440u
#define WCU_W_MAX 2520u
#define WCU_YAW_AUTO 1000.0F
#define WCU_FOVY_RAD (40.0F * 0.017453292519943295F)
#define WCU_D2R 0.017453292519943295F
#define WCU_SCENES_MAX 16
#define WCU_SLOTS 2
#define WCU_QROWS 96u                                // a range of anchors: MESH_WIN_ANC_W x this many triangles
#define WCU_Q (MESH_WIN_ANC_W * WCU_QROWS)
#define WCU_ANC_ROWS (3u * WCU_QROWS)                // the wire-in anchors: the victim's body, its pieces, the attacker (or every fighter)
#define WCU_SANC_ROWS 256u                          // the shed anchors: the victim at up to WCU_SAMPLES ticks along its path, a range each
#define WCU_SAMPLES 8
#define WCU_POST_MAX 64u
#define WCU_TRT_ROWS 256u                           // the traced lines' source: a fighter's three corners, a range each (MESH_WIN_ANC_W x this)
#define WCU_TRT_ROWS_MAX 1024u                      // ... grown to fit the scene's sets up to this (32 MB of float texels; slot_trace)
#define WCU_TRD_ROWS 128u                            // the traced lines' grids (MESH_WIN_ANC_W x this texels)
enum { WTS_VICTIM, WTS_PIECES, WTS_ATTACKER, WTS_N };   // the traced line sets: the victim shown, the victim at the detach (its pieces), the attacker

enum { WT_NONE, WT_PAIR, WT_VICTOR, WT_VICTIM, WT_DUTCH, WT_ANT, WT_TYPES };
static const char *const kTypeName[WT_TYPES] = { "-", "pair", "victor", "victim", "dutch", "ant" };

typedef struct Cfg {
    f32 width, xray;          // the wire's width in target pixels (of 1080 high), the share of the lines behind surfaces that still show
    f32 tight, yaw, tilt;     // the framing: the cutout's scale (1) of it, the orbit's start yaw (degrees; WCU_YAW_AUTO: chosen) and the tilt (degrees)
    f32 turn, push;           // the orbit's sweep in degrees over a scene and the share of the distance closed over it (push 0: static distance)
    f32 wire_rgb[3];          // the fighters' wire when one tint serves (no attacker and victim known)
    f32 tint_a[3], tint_v[3]; // the attacker's and the victim's wire colours (equal: one colour)
    f32 edge, dim, glow;      // the outline and depth contours' strength, how far the background dims round the fighters, the wire's halo
    f32 bg, shards, strands, dust, cracks;   // the background's brightness and its four parts' strengths
    f32 depth_a;              // the wire's strength at the far side of the pair (1: no falloff)
    f32 minsep, maxovl, fill; // the pair's picker: the two fighters' middles at least `minsep` screen heights apart and their boxes overlapping at most
                              // `maxovl` of the smaller, at every view of the orbit; the share of the frame's half extent the fighters may fill
    f32 sfill;                // the other scenes' share (their fit holds the hurtboxes, which a sword or a tail overhangs)
    f32 maxgap;               // the most the middles may be apart (screen heights): wider is a projectile's hit
    f32 bgon;                 // the background (shards, strands, dust, cracks, dimming and glow) on: 0 (off: black behind the fighters) or 1
    f32 post_min, post_max;   // the scene's last World tick is this many after the hit's (the victim launched): the range the picker searches
    f32 maxmove;              // the most the victim has moved by then (in its reach)
    f32 launch;               // the least the victim has moved from where it was hit by then, in its own reach
    f32 frag_min, frag_max, twist;  // the shed pieces' scale (of the triangle they were) and the most each is turned, fixed (radians; a hashed share 0.25..1)
    f32 maxpx;                // the longest shed piece drawn (pixels of the 1080-high target): longer slivers read as lines off the victim (0: all)
    s32 hit;                  // the first scene's hit (-1: picked)
    s32 cands;                // how many hits the pair's picker looks at
    // the animate-in and -out (mesh_set_wire_in)
    f32 in_t;                 // seconds it takes (the out the same)
    f32 in_fly, in_jit;       // a piece's flight and its hashed delay, as shares of in_t (the rest is the sweep across the screen)
    f32 in_rot, in_off, in_scale;   // a piece's turn at the start (radians, up to), its offset (fighter units, the cutout's canonical; up to) and its scale
    // the scenes (2026-12-21)
    s32 scenes;               // how many
    f32 hold;                 // seconds a scene is whole between its in and its out
    f32 weight[WT_TYPES];     // the types' shares of the scenes (by largest remainder), when no `order`
    char order[WCU_SCENES_MAX + 1];   // the types in order ("1234512345"; empty: from the weights, shuffled by the seed)
    f32 apart;                // two scenes' moments at least this many World ticks apart
    f32 strong;               // a strong hit: at least this much damage (or a KO)
    f32 pre;                  // World ticks before the hit a moment must start in the log (the hit's moment kept clear of the log's start)
    f32 post_victor;          // the victor's close-up: World ticks after the hit it ends
    f32 ext_p;                // the extremities' triangles shed
    f32 vanim, vlaunch;       // a piece's velocity: its path's motion's gain and the launch's (the victim's body's at the detach)
    f32 vmax;                 // the fastest piece (fighter units a tick)
    f32 scatter, scatter_max, spread;   // where the pieces lie (still): how far each went from where it left the path (ticks of its velocity, a
                                        // hashed share 0.3..1), the most (fighter units, a soft cap), the velocity's hashed sideways share
    f32 kick;                 // the least outward speed a piece leaves with, away from the point of impact (fighter units a tick)
    f32 expand;               // the only motion in the hold: the pieces move away from the point of impact by this share of their distance a second
    s32 samples;              // the path's samples the pieces leave between (2..WCU_SAMPLES)
    f32 dutch, nudge, nudge_ovl;   // the dutch angle's roll (degrees), the overlap nudge on (1), the overlap it allows (share of the smaller box)
    f32 ant_tilt, ant_fov, ant_rate, ant_spin;   // the ant's view: the most it turns away from straight up (degrees), its lens, the World ticks a second its
                                                 // stretch spans (the frame held is its end), its turn over a scene
    // the line style (2026-12-22): 1 the traced lines (wiretrace.h), 2 the walk (wiretrace_walk), 0 the triangles' edges
    s32 style;
    f32 tr_lines, tr_boost, tr_len;          // the lines a fighter gets, the head's and hands' density factor, a line's half length (spacings)
    f32 tr_pos, tr_ang, tr_cross;            // a line's most offset off the surface (spacings), most turn (radians), the share across the bones
    f32 tr_front, tr_back, tr_taper;         // how far in front of / behind the surface a line still shows (spacings), its ends' taper
    f32 tr_drift, tr_drift_rate, tr_drift_ang;   // the drift: its reach (spacings), rate (radians a second) and turn (a share of the direction)
    f32 tr_piece_edge;                       // a shed piece's own edges' strength under the traced lines (0: its lines alone)
    f32 wk_seeds, wk_edges, wk_straight;     // the walk: its walkers, the edges they take (over 1 a count, else a share of the mesh's), the
                                             // pull toward going on straight (0..1)
    f32 wk_max;                              // a share's most edges
    f32 wk_persist;                          // the heading going on straight keeps to: over this share of the body's size
    f32 wk_jitter, wk_front, wk_back;        // a corner's most offset, how far in front of / behind the surface a line still shows (all in
                                             // the mean taken edge's length)
    f32 wk_drift, wk_drift_ang;              // the drift's reach (mean taken edges) and turn (a stroke drifts whole: its edges share a phase)
    s32 wk_jump, wk_visits;                  // a stopped walker starts again elsewhere; the most times paths pass through a corner (0: any)
} Cfg;

static Cfg cfg(void)
{
    static Cfg c;
    static bool init;
    if (init) return c;
    init = true;
    const char *e;
#define ENVF(f, n) (e = getenv("SM_WCU_" n), e ? (f32)atof(e) : (f))
    memset(&c, 0, sizeof c);
    c.width = 1.5F, c.xray = 0.45F, c.tight = 0.95F, c.yaw = WCU_YAW_AUTO, c.tilt = 7.0F, c.turn = 40.0F, c.push = 0.0F;
    c.wire_rgb[0] = 0.50F, c.wire_rgb[1] = 0.80F, c.wire_rgb[2] = 1.0F;
    c.tint_a[0] = 0.40F, c.tint_a[1] = 0.88F, c.tint_a[2] = 1.0F, c.tint_v[0] = 0.68F, c.tint_v[1] = 0.70F, c.tint_v[2] = 1.0F;
    c.edge = 0.9F, c.dim = 0.8F, c.glow = 0.35F, c.bg = 0.85F, c.shards = c.strands = c.dust = c.cracks = 1.0F, c.depth_a = 0.6F;
    c.minsep = 0.20F, c.maxovl = 0.30F, c.fill = 0.80F, c.sfill = 0.60F, c.maxgap = 0.45F, c.bgon = 0.0F;
    c.post_min = 6.0F, c.post_max = 30.0F, c.maxmove = 3.0F, c.launch = 0.9F;
    c.frag_min = 0.75F, c.frag_max = 1.0F, c.twist = 2.6F, c.maxpx = 36.0F, c.hit = -1, c.cands = 12;
    c.in_t = 2.0F, c.in_fly = 0.40F, c.in_jit = 0.15F, c.in_rot = 2.4F, c.in_off = 6.0F, c.in_scale = 0.5F;
    c.scenes = 10, c.hold = 2.6F, c.apart = 60.0F, c.strong = 8.0F, c.pre = 4.0F, c.post_victor = 14.0F;
    c.weight[WT_PAIR] = 3.0F, c.weight[WT_VICTOR] = 2.0F, c.weight[WT_VICTIM] = 2.0F, c.weight[WT_DUTCH] = 2.0F, c.weight[WT_ANT] = 1.0F;
    c.ext_p = 0.75F, c.vanim = 1.0F, c.vlaunch = 1.0F, c.vmax = 6.0F;
    c.scatter = 45.0F, c.scatter_max = 30.0F, c.spread = 0.5F, c.kick = 0.4F, c.expand = 0.012F, c.samples = WCU_SAMPLES;
    c.dutch = 16.0F, c.nudge = 1.0F, c.nudge_ovl = 0.04F, c.ant_tilt = 12.0F, c.ant_fov = 84.0F, c.ant_rate = 12.0F, c.ant_spin = 24.0F;
    c.width = ENVF(c.width, "WIDTH"), c.xray = ENVF(c.xray, "XRAY"), c.tight = ENVF(c.tight, "TIGHT"), c.yaw = ENVF(c.yaw, "YAW"), c.tilt = ENVF(c.tilt, "TILT");
    c.turn = ENVF(c.turn, "TURN"), c.push = ENVF(c.push, "PUSH");
    c.wire_rgb[0] = ENVF(c.wire_rgb[0], "WIRE_R"), c.wire_rgb[1] = ENVF(c.wire_rgb[1], "WIRE_G"), c.wire_rgb[2] = ENVF(c.wire_rgb[2], "WIRE_B");
    c.tint_a[0] = ENVF(c.tint_a[0], "ATT_R"), c.tint_a[1] = ENVF(c.tint_a[1], "ATT_G"), c.tint_a[2] = ENVF(c.tint_a[2], "ATT_B");
    c.tint_v[0] = ENVF(c.tint_v[0], "VIC_R"), c.tint_v[1] = ENVF(c.tint_v[1], "VIC_G"), c.tint_v[2] = ENVF(c.tint_v[2], "VIC_B");
    c.edge = ENVF(c.edge, "EDGE"), c.dim = ENVF(c.dim, "DIM"), c.glow = ENVF(c.glow, "GLOW");
    c.shards = ENVF(c.shards, "SHARDS"), c.strands = ENVF(c.strands, "STRANDS"), c.dust = ENVF(c.dust, "DUST"), c.cracks = ENVF(c.cracks, "CRACKS");
    c.depth_a = ENVF(c.depth_a, "DEPTH_A"), c.hit = (s32)ENVF((f32)c.hit, "HIT");
    c.minsep = ENVF(c.minsep, "MINSEP"), c.maxovl = ENVF(c.maxovl, "MAXOVL"), c.fill = ENVF(c.fill, "FILL"), c.sfill = ENVF(c.sfill, "SFILL"), c.maxgap = ENVF(c.maxgap, "MAXGAP"), c.cands = (s32)ENVF((f32)c.cands, "CANDS");
    c.bgon = ENVF(c.bgon, "BG") > 0.5F ? 1.0F : 0.0F, c.bg = ENVF(c.bg, "BGLEVEL");
    c.post_min = ENVF(c.post_min, "POST_MIN"), c.post_max = SDL_min(ENVF(c.post_max, "POST_MAX"), (f32)WCU_POST_MAX - 2.0F), c.launch = ENVF(c.launch, "LAUNCH"), c.maxmove = ENVF(c.maxmove, "MAXMOVE");
    c.frag_min = ENVF(c.frag_min, "FRAG_MIN"), c.frag_max = ENVF(c.frag_max, "FRAG_MAX"), c.twist = ENVF(c.twist, "TWIST"), c.maxpx = ENVF(c.maxpx, "MAXPX");
    c.in_t = fmaxf(ENVF(c.in_t, "IN"), 0.05F), c.in_fly = SDL_clamp(ENVF(c.in_fly, "IN_FLY"), 0.05F, 1.0F), c.in_jit = SDL_clamp(ENVF(c.in_jit, "IN_JIT"), 0.0F, 0.9F);
    c.in_rot = ENVF(c.in_rot, "IN_ROT"), c.in_off = ENVF(c.in_off, "IN_OFF"), c.in_scale = ENVF(c.in_scale, "IN_SCALE");
    c.scenes = SDL_clamp((s32)ENVF((f32)c.scenes, "SCENES"), 1, WCU_SCENES_MAX), c.hold = fmaxf(ENVF(c.hold, "HOLD"), 0.0F);
    c.apart = ENVF(c.apart, "APART"), c.strong = ENVF(c.strong, "STRONG"), 
    c.pre = fmaxf(ENVF(c.pre, "PRE"), 0.0F), c.post_victor = SDL_clamp(ENVF(c.post_victor, "POST_VICTOR"), 1.0F, (f32)WCU_POST_MAX - 2.0F);
    static const char *const kW[WT_TYPES] = { "", "W1", "W2", "W3", "W4", "W5" };
    for (s32 t = 1; t < WT_TYPES; t++) {
        char nm[16];
        SDL_snprintf(nm, sizeof nm, "SM_WCU_%s", kW[t]);
        if ((e = getenv(nm)) != NULL) c.weight[t] = fmaxf((f32)atof(e), 0.0F);
    }
    if ((e = getenv("SM_WCU_ORDER")) != NULL) {
        s32 n = 0;
        for (const char *q = e; *q && n < WCU_SCENES_MAX; q++)
            if (*q >= '1' && *q <= '5') c.order[n++] = *q;
        c.order[n] = 0;
    }
    c.ext_p = SDL_clamp(ENVF(c.ext_p, "EXT_P"), 0.0F, 1.0F), c.vanim = ENVF(c.vanim, "VANIM"), c.vlaunch = ENVF(c.vlaunch, "VLAUNCH");
    c.vmax = ENVF(c.vmax, "VMAX"), c.scatter = ENVF(c.scatter, "SCATTER"), c.scatter_max = ENVF(c.scatter_max, "SCATTER_MAX");
    c.spread = fmaxf(ENVF(c.spread, "SPREAD"), 0.0F), c.expand = ENVF(c.expand, "EXPAND"), c.kick = fmaxf(ENVF(c.kick, "KICK"), 0.0F);
    c.samples = SDL_clamp((s32)ENVF((f32)c.samples, "SAMPLES"), 2, WCU_SAMPLES);
    c.dutch = ENVF(c.dutch, "DUTCH"), c.nudge = ENVF(c.nudge, "NUDGE"), c.nudge_ovl = ENVF(c.nudge_ovl, "NUDGE_OVL");
    c.ant_tilt = SDL_clamp(ENVF(c.ant_tilt, "ANT_TILT"), 0.0F, 60.0F), c.ant_fov = SDL_clamp(ENVF(c.ant_fov, "ANT_FOV"), 20.0F, 150.0F);
    c.ant_rate = fmaxf(ENVF(c.ant_rate, "ANT_RATE"), 0.5F), c.ant_spin = ENVF(c.ant_spin, "ANT_SPIN");
    c.style = 2, c.tr_lines = 400.0F, c.tr_boost = 1.35F, c.tr_len = 1.0F, c.tr_pos = 0.15F, c.tr_ang = 0.20F, c.tr_cross = 0.12F;
    c.tr_front = 0.6F, c.tr_back = 0.35F, c.tr_taper = 0.25F, c.tr_drift = 0.05F, c.tr_drift_rate = 0.5F, c.tr_drift_ang = 0.03F, c.tr_piece_edge = 0.0F;
    // the style: 2 the walk (the default since 2026-12-22, the player's choice, with jumps), 1 traced, 0 the true wireframe
    if ((e = getenv("SM_WCU_STYLE")) != NULL)
        c.style = SDL_strcasecmp(e, "wire") == 0 || SDL_strcasecmp(e, "edges") == 0 || SDL_strcmp(e, "0") == 0 ? 0
                  : SDL_strcasecmp(e, "traced") == 0 || SDL_strcmp(e, "1") == 0                                 ? 1
                                                                                                                 : 2;
    c.tr_lines = SDL_clamp(ENVF(c.tr_lines, "TR_LINES"), 8.0F, 4000.0F), c.tr_boost = SDL_clamp(ENVF(c.tr_boost, "TR_BOOST"), 1.0F, 4.0F);
    c.tr_len = SDL_clamp(ENVF(c.tr_len, "TR_LEN"), 0.1F, 4.0F), c.tr_pos = SDL_clamp(ENVF(c.tr_pos, "TR_POS"), 0.0F, 1.0F);
    c.tr_ang = SDL_clamp(ENVF(c.tr_ang, "TR_ANG"), 0.0F, 1.57F), c.tr_cross = SDL_clamp(ENVF(c.tr_cross, "TR_CROSS"), 0.0F, 1.0F);
    c.tr_front = SDL_clamp(ENVF(c.tr_front, "TR_FRONT"), 0.01F, 3.0F), c.tr_back = SDL_clamp(ENVF(c.tr_back, "TR_BACK"), 0.01F, 3.0F);
    c.tr_taper = SDL_clamp(ENVF(c.tr_taper, "TR_TAPER"), 0.0F, 1.0F), c.tr_drift = SDL_clamp(ENVF(c.tr_drift, "TR_DRIFT"), 0.0F, 0.5F);
    c.tr_drift_rate = ENVF(c.tr_drift_rate, "TR_DRIFT_RATE"), c.tr_drift_ang = SDL_clamp(ENVF(c.tr_drift_ang, "TR_DRIFT_ANG"), 0.0F, 0.5F);
    c.tr_piece_edge = SDL_clamp(ENVF(c.tr_piece_edge, "TR_PIECE_EDGE"), 0.0F, 1.0F);
    c.wk_seeds = 3.0F, c.wk_edges = 0.1F, c.wk_straight = 0.8F, c.wk_persist = 0.05F, c.wk_max = 2000.0F, c.wk_jitter = 0.0F, c.wk_front = 0.5F, c.wk_back = 0.35F;
    c.wk_drift = 0.1F, c.wk_drift_ang = 0.0F, c.wk_jump = 0, c.wk_visits = 2;
    if ((e = getenv("SM_WCU_STYLE")) != NULL && (SDL_strcasecmp(e, "walk") == 0 || SDL_strcmp(e, "2") == 0)) c.style = 2;
    c.wk_seeds = SDL_clamp(ENVF(c.wk_seeds, "WK_SEEDS"), 1.0F, 64.0F), c.wk_edges = SDL_clamp(ENVF(c.wk_edges, "WK_EDGES"), 0.001F, 1e6F);
    c.wk_straight = SDL_clamp(ENVF(c.wk_straight, "WK_STRAIGHT"), 0.0F, 1.0F), c.wk_jitter = SDL_clamp(ENVF(c.wk_jitter, "WK_JITTER"), 0.0F, 1.0F);
    c.wk_persist = SDL_clamp(ENVF(c.wk_persist, "WK_PERSIST"), 0.0F, 1.0F), c.wk_max = fmaxf(ENVF(c.wk_max, "WK_MAX"), 0.0F);
    c.wk_front = SDL_clamp(ENVF(c.wk_front, "WK_FRONT"), 0.01F, 3.0F), c.wk_back = SDL_clamp(ENVF(c.wk_back, "WK_BACK"), 0.01F, 3.0F);
    c.wk_drift = SDL_clamp(ENVF(c.wk_drift, "WK_DRIFT"), 0.0F, 2.0F), c.wk_drift_ang = SDL_clamp(ENVF(c.wk_drift_ang, "WK_DRIFT_ANG"), 0.0F, 0.5F);
    c.wk_jump = ENVF(1.0F, "WK_JUMP") > 0.5F, c.wk_visits = SDL_clamp((s32)ENVF((f32)c.wk_visits, "WK_VISITS"), 0, 255);
    if (ENVF(0.0F, "WK_NOVISIT") > 0.5F) c.wk_visits = 1;
#undef ENVF
    return c;
}

static u32 mix32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}

static f32 ease(f32 x) { x = SDL_clamp(x, 0.0F, 1.0F); return x * x * (3.0F - 2.0F * x); }
static f32 dist3(const f32 a[3], const f32 b[3]) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }

// --- the subjects ---
// A scene's attacker and victim (NctHit): a player's port, or a Subspace enemy (nightrec.h: NR_ENEMY + its entity index; the Subspace Army and the Tabuu
// fight); -1 none. An enemy is drawn as the fighters are (models_set_enemy_filter: its model in the same wire passes), framed by its box
// (nightrec_enemy_box), and never sheds pieces (the shed's segments are a fighter skeleton's).
#define WCU_NO_PORTS (1u << 31)   // (a port filter that matches no fighter: an enemy drawn alone)
static bool ref_enemy(s32 r) { return r >= 0 && nightrec_is_enemy(r); }
// The models' filters for subjects r1 and r2 (-1 none); both none: every fighter and every enemy.
static void wcu_filter(s32 r1, s32 r2)
{
    if (r1 < 0 && r2 < 0) {
        models_set_port_filter(0), models_set_enemy_filter(-2);
        return;
    }
    u32 m = 0;
    s32 en = -1;
    const s32 r[2] = { r1, r2 };
    for (s32 i = 0; i < 2; i++)
        if (ref_enemy(r[i])) en = en < 0 ? r[i] - NR_ENEMY : en;
        else if (r[i] >= 0 && r[i] < 31) m |= 1u << r[i];
    models_set_port_filter(m ? m : WCU_NO_PORTS), models_set_enemy_filter(en);
}
static void wcu_filter_off(void) { models_set_port_filter(0), models_set_enemy_filter(-1); }
// A subject off the floor (a launched victim).
static bool ref_air(const World *w, s32 r)
{
    if (ref_enemy(r)) return nightrec_enemy_air(w, r);
    const Entity *e = r >= 0 ? player_active_c(w, r) : NULL;
    return e && e->situation == SM_AIR;
}

// --- hulls and views ---------------------------------------------------------------------------------------------------------------------------------

// A fighter's hull: the hurtboxes' places (and their capsule ends and radii's extremes) in the stage's units.
typedef struct Hull { f32 p[SM_HURTBOXES * 9 + 4][3]; s32 n; } Hull;

static void hull_add(Hull *h, f32 x, f32 y, f32 z)
{
    if (h->n < (s32)(sizeof h->p / sizeof h->p[0])) h->p[h->n][0] = x, h->p[h->n][1] = y, h->p[h->n][2] = z, h->n++;
}

static void hull_of(const World *w, s32 port, Hull *h)
{
    h->n = 0;
    f32 lo[3], hi[3];
    if (ref_enemy(port)) {   // (an enemy: its box's corners and middle)
        if (!nightrec_enemy_box(w, port, lo, hi)) return;
        for (s32 i = 0; i < 8; i++) hull_add(h, i & 1 ? hi[0] : lo[0], i & 2 ? hi[1] : lo[1], i & 4 ? hi[2] : lo[2]);
        hull_add(h, 0.5F * (lo[0] + hi[0]), 0.5F * (lo[1] + hi[1]), 0.5F * (lo[2] + hi[2]));
        return;
    }
    const Entity *e = port >= 0 ? player_active_c(w, port) : NULL;
    if (!e) return;
    const GameModule *g = entity_game(w, e);   // (out of play, a KO's dead or reviving body: none; the models don't draw it)
    if (w->rules.out[port] || (g && ((g->reviving && g->reviving(w, e)) || (g->ko && g->ko(w, e))))) return;
    const f32 k = sm_units_to_stage(world_assets(w), e->game, w->rules.xg_size);
    for (s32 i = 0; i < SM_HURTBOXES; i++) {
        const Hurtbox *u = &e->hit.hurt[i];
        if (u->state == SM_HURT_NONE) continue;
        const f32 r = u->shape == SM_SHAPE_BOX ? sqrtf(u->b.x * u->b.x + u->b.y * u->b.y + u->b.z * u->b.z) * k : u->radius * k;   // (a box: its half diagonal, as a sphere)
        const Vec3 pos = u->pos;
        hull_add(h, pos.x * k, pos.y * k, pos.z * k);
        if (r > 0.0F) {
            hull_add(h, pos.x * k + r, pos.y * k, pos.z * k), hull_add(h, pos.x * k - r, pos.y * k, pos.z * k);
            hull_add(h, pos.x * k, pos.y * k + r, pos.z * k), hull_add(h, pos.x * k, pos.y * k - r, pos.z * k);
            hull_add(h, pos.x * k, pos.y * k, pos.z * k + r), hull_add(h, pos.x * k, pos.y * k, pos.z * k - r);
        }
        if (u->wa.x != 0.0F || u->wa.y != 0.0F || u->wb.x != 0.0F || u->wb.y != 0.0F) {
            hull_add(h, u->wa.x * k, u->wa.y * k, u->wa.z * k), hull_add(h, u->wb.x * k, u->wb.y * k, u->wb.z * k);
        }
    }
    f32 b[3];
    if (nightcutout_body(w, port, b)) hull_add(h, b[0], b[1], b[2]);
}

// A set of points the frame must hold (several hulls over several ticks).
#define PTS_MAX 4096
typedef struct Pts { f32 p[PTS_MAX][3]; s32 n; } Pts;
static void pts_hull(Pts *ps, const Hull *h, const f32 off[3])
{
    for (s32 i = 0; i < h->n && ps->n < PTS_MAX; i++, ps->n++)
        for (s32 k = 0; k < 3; k++) ps->p[ps->n][k] = h->p[i][k] + (off ? off[k] : 0.0F);
}

static f32 g_ex[3];   // a point the frame must hold too (the victim where it was hit), when g_have_ex
static bool g_have_ex;

typedef struct ViewM { f32 gap, ovl, fill; f32 mid[2][2]; } ViewM;   // the two middles' distance (screen heights), the boxes' overlap (share of the smaller), the largest |ndc|; the middles

static void hull_box(const f32 vp[16], f32 aspect, const Hull *h, const f32 off[3], f32 bb[4], f32 *fill)
{
    bb[0] = bb[1] = 1e9F, bb[2] = bb[3] = -1e9F;
    for (s32 j = 0; j < h->n; j++) {
        f32 p[3];
        for (s32 k = 0; k < 3; k++) p[k] = h->p[j][k] + (off ? off[k] : 0.0F);
        f32 c[4];
        for (s32 r = 0; r < 4; r++) c[r] = vp[r] * p[0] + vp[4 + r] * p[1] + vp[8 + r] * p[2] + vp[12 + r];
        if (c[3] < 1e-3F) { *fill = 1e3F; continue; }
        const f32 x = c[0] / c[3], y = c[1] / c[3];
        *fill = fmaxf(*fill, fmaxf(fabsf(x), fabsf(y)));
        bb[0] = fminf(bb[0], x * aspect * 0.5F), bb[1] = fminf(bb[1], y * 0.5F);
        bb[2] = fmaxf(bb[2], x * aspect * 0.5F), bb[3] = fmaxf(bb[3], y * 0.5F);
    }
    if (bb[2] < bb[0]) bb[0] = bb[1] = bb[2] = bb[3] = 0.0F;
}

static ViewM view_of_off(const CameraPersp *cam, f32 aspect, const Hull *a, const Hull *v, const f32 oa[3], const f32 ov[3])
{
    f32 view[16], proj[16], vp[16];
    camera_persp_matrices(cam, aspect, 1.0F, view, proj, vp);
    f32 bb[2][4], fill = 0.0F;
    hull_box(vp, aspect, a, oa, bb[0], &fill), hull_box(vp, aspect, v, ov, bb[1], &fill);
    if (g_have_ex) {
        f32 c[4];
        for (s32 r = 0; r < 4; r++) c[r] = vp[r] * g_ex[0] + vp[4 + r] * g_ex[1] + vp[8 + r] * g_ex[2] + vp[12 + r];
        if (c[3] < 1e-3F) fill = 1e3F;
        else fill = fmaxf(fill, fmaxf(fabsf(c[0] / c[3]), fabsf(c[1] / c[3])));
    }
    ViewM m;
    for (s32 i = 0; i < 2; i++) m.mid[i][0] = 0.5F * (bb[i][0] + bb[i][2]), m.mid[i][1] = 0.5F * (bb[i][1] + bb[i][3]);
    const f32 dx = m.mid[0][0] - m.mid[1][0], dy = m.mid[0][1] - m.mid[1][1];
    const f32 iw = fmaxf(0.0F, fminf(bb[0][2], bb[1][2]) - fmaxf(bb[0][0], bb[1][0])), ih = fmaxf(0.0F, fminf(bb[0][3], bb[1][3]) - fmaxf(bb[0][1], bb[1][1]));
    const f32 a0 = (bb[0][2] - bb[0][0]) * (bb[0][3] - bb[0][1]), a1 = (bb[1][2] - bb[1][0]) * (bb[1][3] - bb[1][1]);
    m.gap = sqrtf(dx * dx + dy * dy), m.ovl = iw * ih / fmaxf(fminf(a0, a1), 1e-6F), m.fill = fill;
    return m;
}

static ViewM view_of(const CameraPersp *cam, f32 aspect, const Hull *a, const Hull *v) { return view_of_off(cam, aspect, a, v, NULL, NULL); }

typedef struct Arc { f32 yaw0, dir, dist, gap, ovl, score; bool ok; } Arc;

#define ARC_N 7

static f32 arc_yaw(const Arc *a, f32 turn, f32 u) { return a->yaw0 + a->dir * turn * u; }

// The pair's orbit for a hit: the start yaw and direction (the sweep is `turn` degrees) whose views keep the two fighters apart the most, and the one
// distance that fits the pair (the hulls inside `fill` of the frame) at every view of it.
static Arc best_arc(const World *w, const NctHit *h, const FSession *s, const Cfg *c, f32 aspect, const Hull *ha, const Hull *hv)
{
    Arc best = { 0, 1, 1, -1e3F, 1e3F, -1e9F, false };
    const f32 ya = c->yaw < 900.0F ? c->yaw : -70.0F, yb = c->yaw < 900.0F ? c->yaw : 70.0F;
    for (f32 y0 = ya; y0 <= yb + 0.01F; y0 += 10.0F)
        for (s32 d = 0; d < 2; d++) {
            Arc a = { y0, d ? -1.0F : 1.0F, 1.0F, 0, 0, 0, false };
            if (d && c->turn == 0.0F) continue;
            const f32 ext = fmaxf(fabsf(y0), fabsf(y0 + a.dir * c->turn));
            if (ext > 85.0F && c->yaw > 900.0F) continue;
            CameraPersp cam = { 0 };
            f32 foc[3];
            f32 lo = 0.1F, hi = 3.5F;
            for (s32 it = 0; it < 16; it++) {   // (the nearest distance that fits every view)
                const f32 mid = 0.5F * (lo + hi);
                f32 fl = 0.0F;
                for (s32 k = 0; k < ARC_N; k++) {
                    nightcutout_closeup_camera(w, h, s, aspect, 0.0F, c->tilt, c->tight, arc_yaw(&a, c->turn, (f32)k / (ARC_N - 1)), mid, &cam, foc);
                    fl = fmaxf(fl, view_of(&cam, aspect, ha, hv).fill);
                }
                if (fl <= c->fill) hi = mid; else lo = mid;
            }
            a.dist = hi;
            a.gap = 1e3F, a.ovl = 0.0F;
            for (s32 k = 0; k < ARC_N; k++) {
                nightcutout_closeup_camera(w, h, s, aspect, 0.0F, c->tilt, c->tight, arc_yaw(&a, c->turn, (f32)k / (ARC_N - 1)), a.dist, &cam, foc);
                const ViewM m = view_of(&cam, aspect, ha, hv);
                a.gap = fminf(a.gap, m.gap), a.ovl = fmaxf(a.ovl, m.ovl);
            }
            // (a hit across a wide gap is a projectile's: past `maxgap` it scores down and never meets the thresholds)
            a.score = fminf(a.gap, c->maxgap) - 3.0F * fmaxf(a.gap - c->maxgap, 0.0F) - 0.7F * a.ovl - 0.0004F * ext;
            a.ok = a.gap >= c->minsep && a.gap <= c->maxgap && a.ovl <= c->maxovl;
            if ((a.ok && !best.ok) || (a.ok == best.ok && a.score > best.score)) best = a;
        }
    return best;
}

// The victim's sphere (centre and radius, the stage's units): the box of its hull, a little over.
static void sphere_of(const Hull *h, f32 c[3], f32 *r)
{
    f32 lo[3] = { 1e9F, 1e9F, 1e9F }, hi[3] = { -1e9F, -1e9F, -1e9F };
    for (s32 i = 0; i < h->n; i++)
        for (s32 k = 0; k < 3; k++) lo[k] = fminf(lo[k], h->p[i][k]), hi[k] = fmaxf(hi[k], h->p[i][k]);
    f32 q = 0.0F;
    for (s32 k = 0; k < 3; k++) c[k] = 0.5F * (lo[k] + hi[k]);
    for (s32 i = 0; i < h->n; i++) q = fmaxf(q, dist3(h->p[i], c));
    *r = q * 1.9F + 0.5F;
}

// --- cameras -----------------------------------------------------------------------------------------------------------------------------------------

// The camera at a scene's share `e` of its time: cam0 turned `turn` degrees about the vertical through its look-at, its distance closed by `push`.
static CameraPersp turn_cam(const CameraPersp *c0, f32 turn_deg, f32 push)
{
    CameraPersp c = *c0;
    const f32 a = turn_deg * WCU_D2R, ca = cosf(a), sa = sinf(a);
    f32 o[3] = { c.eye.x - c.at.x, c.eye.y - c.at.y, c.eye.z - c.at.z };
    const f32 x = o[0] * ca + o[2] * sa, z = o[2] * ca - o[0] * sa;
    o[0] = x * (1.0F - push), o[1] *= 1.0F - push, o[2] = z * (1.0F - push);
    c.eye = (Vec3){ c.at.x + o[0], c.at.y + o[1], c.at.z + o[2] };
    if (c.up.x != 0.0F || c.up.y != 0.0F || c.up.z != 0.0F) {
        const f32 ux = c.up.x * ca + c.up.z * sa, uz = c.up.z * ca - c.up.x * sa;
        c.up.x = ux, c.up.z = uz;
    }
    return c;
}

// The largest |ndc| of the points (1e3: one behind the camera).
static f32 pts_fill(const CameraPersp *cam, f32 aspect, const Pts *ps)
{
    f32 view[16], proj[16], vp[16], fill = 0.0F;
    camera_persp_matrices(cam, aspect, 1.0F, view, proj, vp);
    for (s32 i = 0; i < ps->n; i++) {
        const f32 *p = ps->p[i];
        f32 c[4];
        for (s32 r = 0; r < 4; r++) c[r] = vp[r] * p[0] + vp[4 + r] * p[1] + vp[8 + r] * p[2] + vp[12 + r];
        if (c[3] < 1e-3F) return 1e3F;
        fill = fmaxf(fill, fmaxf(fabsf(c[0] / c[3]), fabsf(c[1] / c[3])));
    }
    return fill;
}

// cam0's eye moved along its line to the look-at to the nearest place where the points sit inside `fill` at every view of its turn and push.
static void fit_cam(CameraPersp *cam0, f32 aspect, const Pts *ps, f32 fill, f32 turn, f32 push)
{
    const CameraPersp base = *cam0;
    f32 lo = 0.05F, hi = 6.0F;
    for (s32 it = 0; it < 18; it++) {
        const f32 mid = 0.5F * (lo + hi);
        CameraPersp c = base;
        c.eye = (Vec3){ base.at.x + (base.eye.x - base.at.x) * mid, base.at.y + (base.eye.y - base.at.y) * mid, base.at.z + (base.eye.z - base.at.z) * mid };
        f32 fl = 0.0F;
        for (s32 k = 0; k < 5 && fl <= fill; k++) {
            const CameraPersp t = turn_cam(&c, turn * (f32)k / 4.0F, push * (f32)k / 4.0F);
            fl = fmaxf(fl, pts_fill(&t, aspect, ps));
        }
        if (fl <= fill) hi = mid; else lo = mid;
    }
    cam0->eye = (Vec3){ base.at.x + (base.eye.x - base.at.x) * hi, base.at.y + (base.eye.y - base.at.y) * hi, base.at.z + (base.eye.z - base.at.z) * hi };
}

// --- the scenes: their moments and their plans --------------------------------------------------------------------------------------------------------

typedef struct Cand { u32 tick; s16 a, v; bool kill; f32 score; s32 used; } Cand;   // used: the scene's number + 1, 0 free

typedef struct Scene {
    s32 type;
    NctHit hit;              // the moment (a hit; for the ant's view without one, a tick and the fighters)
    s32 cand;                // its candidate (-1: none, a free moment)
    bool planned, ok;
    u32 t_from, t_to;        // the World's ticks the moment spans (from .. to); the fighters are shown still at t_to
    bool shed;               // the victim's extremities shed (types 1-3)
    u32 detach;              // the first tick pieces leave (they leave over detach .. t_to)
    f32 dbody[3];            // the victim's body's move over the detach tick (stage units)
    f32 kv;                  // the victim's units to the stage's (the draws are in the fighter's: w-space = stage / kv)
    CameraPersp cam0;        // the camera at the scene's start
    f32 turn, push;          // its turn (degrees, signed) and push over the scene
    f32 off[2][3];           // the dutch angle's nudge: the attacker's and the victim's drawn offsets (the stage's units)
    f32 sweep[2];            // the in/out sweep's ends on the screen's diagonal
} Scene;

static struct {
    bool have;
    u32 match, seed;
    Cand *cand;
    s32 ncand;
    Scene sc[WCU_SCENES_MAX];
    s32 n;
    s32 winner;
    Sim *scratch;
    f32 aspect;
    u32 last_plan_frame, frame;
} P;

// The types in order: SM_WCU_ORDER, else the weights' counts (largest remainder) shuffled by the seed with no type twice in a row when it can be helped.
static void type_order(const Cfg *c, u32 seed, s32 n, s32 *out)
{
    if (c->order[0]) {
        const s32 len = (s32)strlen(c->order);
        for (s32 i = 0; i < n; i++) out[i] = c->order[i % len] - '0';
        return;
    }
    f32 tot = 0.0F;
    for (s32 t = 1; t < WT_TYPES; t++) tot += c->weight[t];
    if (tot <= 0.0F) {
        for (s32 i = 0; i < n; i++) out[i] = WT_PAIR;
        return;
    }
    s32 cnt[WT_TYPES] = { 0 }, have = 0;
    f32 rem[WT_TYPES] = { 0 };
    for (s32 t = 1; t < WT_TYPES; t++) {
        const f32 q = c->weight[t] / tot * (f32)n;
        cnt[t] = (s32)floorf(q), rem[t] = q - (f32)cnt[t], have += cnt[t];
    }
    while (have < n) {
        s32 bt = 1;
        for (s32 t = 2; t < WT_TYPES; t++)
            if (rem[t] > rem[bt]) bt = t;
        cnt[bt]++, rem[bt] = -1.0F, have++;
    }
    // deal: each place the type with the most left (ties by the seed's hash), never the one before when another is left
    s32 prev = -1;
    for (s32 i = 0; i < n; i++) {
        s32 bt = -1;
        u32 bh = 0;
        for (s32 t = 1; t < WT_TYPES; t++) {
            if (!cnt[t]) continue;
            const u32 h = mix32(seed ^ mix32((u32)i * 97u + (u32)t * 131u));
            const bool better = bt < 0 || (t != prev && bt == prev) || ((t != prev) == (bt != prev) && (cnt[t] > cnt[bt] || (cnt[t] == cnt[bt] && h > bh)));
            if (better) bt = t, bh = h;
        }
        out[i] = bt, cnt[bt]--, prev = bt;
    }
}

static bool cand_apart(s32 k, const Cfg *c, s32 skip_scene)
{
    for (s32 i = 0; i < P.ncand; i++)
        if (P.cand[i].used && P.cand[i].used - 1 != skip_scene && i != k) {
            const s32 d = (s32)P.cand[i].tick - (s32)P.cand[k].tick;
            if ((f32)(d < 0 ? -d : d) < c->apart) return false;
        }
    for (s32 j = 0; j < P.n; j++)   // (the ant's free moments)
        if (j != skip_scene && P.sc[j].cand < 0 && P.sc[j].type) {
            const s32 d = (s32)P.sc[j].hit.tick - (s32)P.cand[k].tick;
            if ((f32)(d < 0 ? -d : d) < c->apart) return false;
        }
    return true;
}

// The best free candidate for a scene of `type` (the victor's: its own hits), apart from the moments already taken; -1 none.
static s32 cand_pick(const Cfg *c, s32 type, s32 scene, bool strict)
{
    s32 bi = -1;
    for (s32 i = 0; i < P.ncand; i++) {
        const Cand *k = &P.cand[i];
        if (k->used || (strict && !cand_apart(i, c, scene))) continue;
        if (type == WT_VICTOR && P.winner >= 0 && k->a != P.winner) continue;
        if (strict && type != WT_ANT && k->score < c->strong && !k->kill) continue;
        if (bi < 0 || k->score > P.cand[bi].score) bi = i;
    }
    return bi;
}

// The moments: the log's landed hits (their impacts, kf_moment_tick), scored by damage (a KO +25); each scene takes the strongest free one its type
// allows, apart from the others; when none is left, a weaker one, then any not taken; the ant's view without a hit takes a free stretch of the match.
static void assign(const FSession *s, const Cfg *c)
{
    free(P.cand), P.cand = NULL, P.ncand = 0, P.n = 0;
    memset(P.sc, 0, sizeof P.sc);
    P.winner = s->st.stats.winner < SESSION_MAX_PLAYERS ? (s32)s->st.stats.winner : -1;
    NsHit *H = NULL;
    const u32 nh = nightrec_hits_all(s, &H);   // (the Subspace enemies' hits too)
    const u32 t0 = nightrec_t0(), last = t0 + (nightrec_len() ? nightrec_len() - 1u : 0u);
    P.cand = calloc(nh ? nh : 1u, sizeof *P.cand);
    for (u32 i = 0; P.cand && i < nh; i++) {
        const NsHit *h = &H[i];
        const bool ea = ref_enemy(h->a), ev = ref_enemy(h->v);
        if ((h->a >= SESSION_MAX_PLAYERS && !ea) || (h->v >= SESSION_MAX_PLAYERS && !ev) || (ea && ev) || h->a == h->v) continue;   // (a player and a player, or a player and an enemy)
        const u32 t = kf_moment_tick(h->before, KF_MOMENT_IMPACT);
        if (t <= t0 + (u32)c->pre + 2u || t + (u32)c->post_max + 4u > last) continue;
        P.cand[P.ncand++] = (Cand){ t, (s16)h->a, (s16)h->v, h->kill, h->dmg + (h->kill ? 25.0F : 0.0F), 0 };
    }
    free(H);
    s32 types[WCU_SCENES_MAX];
    type_order(c, s->st.seed ^ mix32(s->st.match_count + 77u), c->scenes, types);
    for (s32 j = 0; j < c->scenes; j++) {
        Scene *sc = &P.sc[P.n];
        memset(sc, 0, sizeof *sc);
        sc->type = types[j], sc->cand = -1;
        s32 k = -1;
        if (j == 0 && c->hit >= 0 && P.ncand) k = c->hit % P.ncand;
        if (k < 0) k = cand_pick(c, sc->type, P.n, true);
        if (k < 0) k = cand_pick(c, sc->type == WT_VICTOR ? WT_PAIR : sc->type, P.n, true);   // (the victor has no strong hit left: anyone's)
        if (k < 0) {   // (no strong hit apart from the others: any free one, nearer)
            s32 bi = -1;
            for (s32 i = 0; i < P.ncand; i++)
                if (!P.cand[i].used && (bi < 0 || (cand_apart(i, c, P.n) && !cand_apart(bi, c, P.n)) || (cand_apart(i, c, P.n) == cand_apart(bi, c, P.n) && P.cand[i].score > P.cand[bi].score))) bi = i;
            k = bi;
        }
        if (k >= 0) {
            P.cand[k].used = P.n + 1, sc->cand = k;
            sc->hit = (NctHit){ P.cand[k].tick, P.cand[k].a, P.cand[k].v, P.ncand };
            if (sc->type == WT_VICTOR && P.cand[k].a != P.winner) SDL_Log("nightwcu: scene %d: the victor has no hit left; P%d's", (int)P.n + 1, P.cand[k].a + 1);
            P.n++;
            continue;
        }
        // no hit left: the ant's view of a free stretch (the match's middle third first), the first two fighters
        const u32 span = last > t0 + 200u ? last - t0 - 200u : 0u;
        bool got = false;
        for (u32 q = 0; q < 16 && span && !got; q++) {
            const u32 t = t0 + 100u + (u32)(((u64)span * ((mix32(s->st.seed + q * 7919u) & 1023u))) >> 10);
            bool ok = true;
            for (s32 i = 0; i < P.ncand && ok; i++)
                if (P.cand[i].used) ok = (f32)abs((s32)P.cand[i].tick - (s32)t) >= c->apart;
            for (s32 i = 0; i < P.n && ok; i++) ok = (f32)abs((s32)P.sc[i].hit.tick - (s32)t) >= c->apart;
            if (!ok) continue;
            s32 pa = -1, pv = -1;
            for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
                if (s->st.desc.slot[p].active) {
                    if (pa < 0) pa = p;
                    else if (pv < 0) pv = p;
                }
            sc->type = WT_ANT, sc->hit = (NctHit){ t, pa, pv, 0 }, got = true;
        }
        if (!got) break;   // (the match is too short for another moment: fewer scenes)
        P.n++;
    }
    s32 hist[WT_TYPES] = { 0 };
    for (s32 i = 0; i < P.n; i++) hist[P.sc[i].type]++;
    SDL_Log("nightwcu: %d scene(s) from %d hit(s) (pair %d, victor %d, victim %d, dutch %d, ant %d); the victor P%d", (int)P.n, (int)P.ncand, (int)hist[1], (int)hist[2], (int)hist[3], (int)hist[4],
            (int)hist[5], (int)P.winner + 1);
}

// The victim's path from the hit on (its body each tick, the stage's units) into path[0 .. n] (path[0] the hit tick); scratch left at hit + n.
static s32 body_path(const NctHit *h, u32 n, f32 (*path)[3], bool *air)
{
    if (!nightrec_sim_at(P.scratch, h->tick)) return -1;
    s32 got = 0;
    for (u32 k = 0; k <= n; k++) {
        if (k && !nightrec_step(P.scratch)) break;
        if (!nightcutout_body(&P.scratch->world, h->victim, path[k])) {
            if (k) memcpy(path[k], path[k - 1], sizeof path[k]);
            else return -1;
        }
        if (air) air[k] = ref_air(&P.scratch->world, h->victim);
        got = (s32)k;
    }
    return got;
}

// The detach: the first tick from the hit's whose next tick moves the victim (the end of the hitlag; the shake of a frozen victim is under it).
static void plan_detach(Scene *sc, const f32 (*path)[3], s32 np)
{
    f32 reach = 4.0F;
    {
        Hull hv;
        if (nightrec_sim_at(P.scratch, sc->hit.tick)) {
            hull_of(&P.scratch->world, sc->hit.victim, &hv);
            f32 c[3], r;
            if (hv.n) sphere_of(&hv, c, &r), reach = fmaxf(r / 1.9F, 1.0F);
        }
    }
    s32 d = 0;
    while (d + 1 < np && dist3(path[d + 1], path[d]) < 0.06F * reach) d++;
    if (d + 1 >= np) d = 0;
    sc->detach = sc->hit.tick + (u32)d;
    for (s32 k = 0; k < 3; k++) sc->dbody[k] = np > d + 1 ? path[d + 1][k] - path[d][k] : 0.0F;
    const Entity *ve = nightrec_sim_at(P.scratch, sc->detach) ? player_active_c(&P.scratch->world, sc->hit.victim) : NULL;
    sc->kv = ve ? sm_units_to_stage(world_assets(&P.scratch->world), ve->game, P.scratch->world.rules.xg_size) : 1.0F;
    if (sc->kv <= 0.0F) sc->kv = 1.0F;
}

// Type 1, the pair: the hit (and when it keeps the fighters too close, the next free hits up to `cands`), the frame `post_min`..`post_max` ticks after
// with the victim launched and the orbit that keeps the two apart (best_arc); the first that meets the thresholds wins, else the best.
static bool plan_pair(const FSession *s, const Cfg *c, Scene *sc, s32 idx)
{
    const u32 pmin = (u32)SDL_max(c->post_min, 1.0F), pmax = (u32)SDL_max(c->post_max, (f32)pmin);
    s32 tries[64], nt = 0;
    tries[nt++] = sc->cand;
    for (s32 i = 0; i < P.ncand && nt < SDL_min(c->cands, 64); i++)
        if (!P.cand[i].used && cand_apart(i, c, idx)) tries[nt++] = i;
    s32 bk = -1;
    Arc ba = { 0 };
    u32 bpost = 0;
    bool bok = false;
    for (s32 ti = 0; ti < nt && !bok; ti++) {
        if (tries[ti] < 0) continue;
        const Cand *k = &P.cand[tries[ti]];
        const NctHit cand = { k->tick, k->a, k->v, P.ncand };
        if (!nightrec_sim_at(P.scratch, cand.tick)) continue;
        f32 v0[3];
        if (!nightcutout_body(&P.scratch->world, cand.victim, v0)) continue;
        Arc cb = { 0 };
        u32 cpost = 0;
        bool cok = false, chave = false;
        for (u32 dt = 1; dt <= pmax; dt++) {
            if (!nightrec_step(P.scratch)) break;
            if (dt < pmin || (dt - pmin) % 4u) continue;
            Hull ha, hv;
            hull_of(&P.scratch->world, cand.attacker, &ha), hull_of(&P.scratch->world, cand.victim, &hv);
            f32 v1[3];
            if (ha.n < 2 || hv.n < 2 || !nightcutout_body(&P.scratch->world, cand.victim, v1)) continue;
            f32 sc3[3], sr;
            sphere_of(&hv, sc3, &sr);
            const f32 disp = dist3(v0, v1), reach = fmaxf(sr / 1.9F, 1.0F);
            const bool launched = ref_air(&P.scratch->world, cand.victim) && disp >= c->launch * reach && disp <= c->maxmove * reach;
            if (!launched && chave && cok) continue;
            memcpy(g_ex, v0, sizeof g_ex), g_have_ex = true;
            Arc a = best_arc(&P.scratch->world, &cand, s, c, P.aspect, &ha, &hv);
            g_have_ex = false;
            a.ok = a.ok && launched;
            if (!launched) a.score -= 5.0F;
            if (!chave || (a.ok && !cok) || (a.ok == cok && a.score > cb.score)) cb = a, cpost = dt, cok = a.ok, chave = true;
        }
        if (!chave) continue;
        if (bk < 0 || (cb.ok && !bok) || (cb.ok == bok && cb.score > ba.score)) bk = tries[ti], ba = cb, bpost = cpost, bok = cb.ok;
    }
    if (bk < 0) return false;
    if (bk != sc->cand) {   // (another hit kept the pair apart: it is the scene's, the first goes back)
        if (sc->cand >= 0) P.cand[sc->cand].used = 0;
        P.cand[bk].used = idx + 1, sc->cand = bk;
        sc->hit = (NctHit){ P.cand[bk].tick, P.cand[bk].a, P.cand[bk].v, P.ncand };
    }
    sc->t_to = sc->hit.tick + bpost;
    if (!nightrec_sim_at(P.scratch, sc->t_to)) return false;
    f32 foc[3];
    nightcutout_closeup_camera(&P.scratch->world, &sc->hit, s, P.aspect, 0.0F, c->tilt, c->tight, ba.yaw0, ba.dist, &sc->cam0, foc);
    sc->turn = ba.dir * c->turn, sc->push = c->push;
    SDL_Log("nightwcu: scene %d (pair): tick %u +%u (P%d on P%d), yaw %.0f %+.0f, distance x%.2f, gap %.3f overlap %.2f %s", (int)idx + 1, (unsigned)sc->hit.tick, (unsigned)bpost,
            sc->hit.attacker + 1, sc->hit.victim + 1, (double)ba.yaw0, (double)sc->turn, (double)ba.dist, (double)ba.gap, (double)ba.ovl, bok ? "meets the thresholds" : "(the best of them)");
    return true;
}

// Types 2 and 3, one fighter close, still at the end tick: the victim's framed over its path from the hit (its hulls along it: the shed pieces lie
// on it), the victor's on its pose at the end; a hashed start yaw and the orbit's direction; the victim's end is the first launched tick (as the
// pair's), the victor's `post_victor` after the hit.
static bool plan_single(const FSession *s, const Cfg *c, Scene *sc, s32 idx)
{
    const bool victim = sc->type == WT_VICTIM;
    const s32 subj = victim ? sc->hit.victim : sc->hit.attacker;
    static f32 path[WCU_POST_MAX + 2][3];
    static bool air[WCU_POST_MAX + 2];
    const u32 pmax = (u32)c->post_max;
    const s32 np = body_path(&sc->hit, pmax, path, air);
    if (np < 1) return false;
    u32 post = victim ? (u32)SDL_max(c->post_min, 1.0F) : (u32)c->post_victor;
    if (victim) {
        f32 reach = 4.0F;
        if (nightrec_sim_at(P.scratch, sc->hit.tick)) {
            Hull hv;
            hull_of(&P.scratch->world, sc->hit.victim, &hv);
            f32 cc[3], r;
            if (hv.n) sphere_of(&hv, cc, &r), reach = fmaxf(r / 1.9F, 1.0F);
        }
        u32 best = 0;
        for (u32 dt = (u32)SDL_max(c->post_min, 1.0F); dt <= (u32)np; dt++) {
            const f32 disp = dist3(path[dt], path[0]);
            if (air[dt] && disp >= c->launch * reach && disp <= c->maxmove * reach) { best = dt; break; }
        }
        if (!best)   // (no tick in the band: the last before the victim has moved too far, a KO's flight off the screen kept out)
            for (u32 dt = 1; dt <= (u32)np && dt <= (u32)(0.5F * (c->post_min + c->post_max)); dt++)
                if (dist3(path[dt], path[0]) <= c->maxmove * reach) best = dt;
        post = best ? best : 1u;
    }
    post = SDL_min(post, (u32)np);
    sc->t_to = sc->hit.tick + post;
    static Pts ps;
    ps.n = 0;
    Hull h;
    if (!nightrec_sim_at(P.scratch, sc->hit.tick)) return false;
    hull_of(&P.scratch->world, subj, &h);
    if (victim) pts_hull(&ps, &h, NULL);
    for (u32 k = 1; k <= post; k++) {
        if (!nightrec_step(P.scratch)) break;
        hull_of(&P.scratch->world, subj, &h);
        if (!h.n) {   // (gone: a KO; the scene ends a tick before)
            post = k - 1u, sc->t_to = sc->hit.tick + post;
            break;
        }
        if ((!victim || k % 4u) && k != post) continue;
        pts_hull(&ps, &h, NULL);
    }
    if (!victim && ps.n < 2 && nightrec_sim_at(P.scratch, sc->t_to)) hull_of(&P.scratch->world, subj, &h), pts_hull(&ps, &h, NULL);   // (a KO cut it short)
    if (ps.n < 2) return false;
    const NctHit one = { sc->t_to, subj, subj, 0 };
    const u32 hh = mix32(s->st.seed ^ mix32(s->st.match_count * 13u + (u32)idx * 977u + 5u));
    const f32 yaw0 = c->yaw < 900.0F ? c->yaw : -50.0F + 100.0F * (f32)(hh & 1023u) / 1023.0F;
    f32 foc[3];
    nightcutout_closeup_camera(&P.scratch->world, &one, s, P.aspect, 0.0F, c->tilt + (victim ? -4.0F : 9.0F), c->tight, yaw0, 1.0F, &sc->cam0, foc);
    {   // (the look-at: the subject's middle over the replay)
        f32 lo[3] = { 1e9F, 1e9F, 1e9F }, hi[3] = { -1e9F, -1e9F, -1e9F };
        for (s32 i = 0; i < ps.n; i++)
            for (s32 k = 0; k < 3; k++) lo[k] = fminf(lo[k], ps.p[i][k]), hi[k] = fmaxf(hi[k], ps.p[i][k]);
        const Vec3 at = { 0.5F * (lo[0] + hi[0]), 0.5F * (lo[1] + hi[1]), 0.5F * (lo[2] + hi[2]) };
        sc->cam0.eye = (Vec3){ sc->cam0.eye.x + at.x - sc->cam0.at.x, sc->cam0.eye.y + at.y - sc->cam0.at.y, sc->cam0.eye.z + at.z - sc->cam0.at.z };
        sc->cam0.at = at;
    }
    sc->turn = ((hh >> 10) & 1u ? 1.0F : -1.0F) * c->turn, sc->push = c->push;
    fit_cam(&sc->cam0, P.aspect, &ps, c->sfill, sc->turn, sc->push);
    SDL_Log("nightwcu: scene %d (%s): tick %u +%u (P%d on P%d), close on P%d, yaw %.0f %+.0f", (int)idx + 1, kTypeName[sc->type], (unsigned)sc->hit.tick, (unsigned)post, sc->hit.attacker + 1,
            sc->hit.victim + 1, subj + 1, (double)yaw0, (double)sc->turn);
    return true;
}

// Type 4, the dutch angle: the impact as a still from a rolled camera (a hashed yaw and tilt, the roll's side hashed), a slow push in. When the two
// fighters' boxes overlap on the screen, each is drawn moved apart along the line between their middles (in the camera's plane) until they overlap
// at most `nudge_ovl` (presentation only: the stage is not drawn, so nothing betrays it).
static bool plan_dutch(const FSession *s, const Cfg *c, Scene *sc, s32 idx)
{
    sc->t_to = sc->hit.tick;
    if (!nightrec_sim_at(P.scratch, sc->hit.tick)) return false;
    const u32 hh = mix32(s->st.seed ^ mix32(s->st.match_count * 29u + (u32)idx * 613u + 11u));
    const f32 sg = hh & 1u ? 1.0F : -1.0F, yaw0 = sg * (18.0F + 22.0F * (f32)((hh >> 1) & 255u) / 255.0F);
    const f32 tilt = ((hh >> 9) & 1u) ? 14.0F + 10.0F * (f32)((hh >> 10) & 63u) / 63.0F : -6.0F - 8.0F * (f32)((hh >> 10) & 63u) / 63.0F;
    const f32 roll = ((hh >> 16) & 1u ? 1.0F : -1.0F) * c->dutch * (0.75F + 0.25F * (f32)((hh >> 17) & 63u) / 63.0F);
    f32 foc[3];
    nightcutout_closeup_camera(&P.scratch->world, &sc->hit, s, P.aspect, 0.0F, tilt, c->tight, yaw0, 1.0F, &sc->cam0, foc);
    {   // the roll: the up vector turned about the line of sight
        f32 f[3] = { sc->cam0.at.x - sc->cam0.eye.x, sc->cam0.at.y - sc->cam0.eye.y, sc->cam0.at.z - sc->cam0.eye.z };
        const f32 l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        for (s32 k = 0; k < 3; k++) f[k] /= l > 1e-6F ? l : 1.0F;
        f32 r[3] = { f[1] * 0.0F - f[2] * 1.0F, f[2] * 0.0F - f[0] * 0.0F, f[0] * 1.0F - f[1] * 0.0F };   // f x y
        const f32 rl = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        for (s32 k = 0; k < 3; k++) r[k] /= rl > 1e-6F ? rl : 1.0F;
        f32 u[3] = { r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] };   // r x f
        const f32 a = roll * WCU_D2R;
        sc->cam0.up = (Vec3){ u[0] * cosf(a) + r[0] * sinf(a), u[1] * cosf(a) + r[1] * sinf(a), u[2] * cosf(a) + r[2] * sinf(a) };
    }
    Hull ha, hv;
    hull_of(&P.scratch->world, sc->hit.attacker, &ha), hull_of(&P.scratch->world, sc->hit.victim, &hv);
    if (!ha.n || !hv.n) return false;
    static Pts ps;
    ps.n = 0;
    pts_hull(&ps, &ha, NULL), pts_hull(&ps, &hv, NULL);
    sc->turn = 0.0F, sc->push = 0.10F;
    fit_cam(&sc->cam0, P.aspect, &ps, c->sfill, 0.0F, sc->push);
    memset(sc->off, 0, sizeof sc->off);
    ViewM m0 = view_of(&sc->cam0, P.aspect, &ha, &hv);
    if (c->nudge > 0.0F && m0.ovl > c->nudge_ovl && ha.n && hv.n) {
        // the direction apart on the screen (the victim from the attacker; straight across when the middles coincide), as a world vector in the
        // camera's plane: the right and up of the view at a unit of screen height at the look-at's depth
        f32 dx = m0.mid[1][0] - m0.mid[0][0], dy = m0.mid[1][1] - m0.mid[0][1];
        const f32 dl = sqrtf(dx * dx + dy * dy);
        if (dl < 1e-4F) dx = (hh >> 20) & 1u ? 1.0F : -1.0F, dy = 0.0F;
        else dx /= dl, dy /= dl;
        f32 view[16], proj[16], vp[16];
        camera_persp_matrices(&sc->cam0, P.aspect, 1.0F, view, proj, vp);
        const f32 R[3] = { view[0], view[4], view[8] }, U[3] = { view[1], view[5], view[9] };   // (the view's rows: the camera's right and up in the world)
        const f32 dist = sqrtf((sc->cam0.eye.x - sc->cam0.at.x) * (sc->cam0.eye.x - sc->cam0.at.x) + (sc->cam0.eye.y - sc->cam0.at.y) * (sc->cam0.eye.y - sc->cam0.at.y) +
                               (sc->cam0.eye.z - sc->cam0.at.z) * (sc->cam0.eye.z - sc->cam0.at.z));
        const f32 unit = 2.0F * dist * tanf(0.5F * sc->cam0.fovy_deg * WCU_D2R);   // world units a screen height at the look-at
        f32 lo = 0.0F, hi = 0.6F;   // (screen heights each side moves)
        for (s32 it = 0; it < 14; it++) {
            const f32 mid = 0.5F * (lo + hi);
            f32 oa[3], ov[3];
            for (s32 k = 0; k < 3; k++) {
                const f32 wv = (R[k] * dx + U[k] * dy) * unit * mid;
                oa[k] = -wv, ov[k] = wv;
            }
            if (view_of_off(&sc->cam0, P.aspect, &ha, &hv, oa, ov).ovl <= c->nudge_ovl) hi = mid; else lo = mid;
        }
        for (s32 k = 0; k < 3; k++) {
            const f32 wv = (R[k] * dx + U[k] * dy) * unit * hi;
            sc->off[0][k] = -wv, sc->off[1][k] = wv;
        }
        ps.n = 0;
        pts_hull(&ps, &ha, sc->off[0]), pts_hull(&ps, &hv, sc->off[1]);
        fit_cam(&sc->cam0, P.aspect, &ps, c->sfill, 0.0F, sc->push);
        const ViewM m1 = view_of_off(&sc->cam0, P.aspect, &ha, &hv, sc->off[0], sc->off[1]);
        SDL_Log("nightwcu: scene %d (dutch): the pair overlap %.2f on the screen: drawn %.3f screen heights apart each, overlap now %.2f", (int)idx + 1, (double)m0.ovl, (double)hi, (double)m1.ovl);
    }
    SDL_Log("nightwcu: scene %d (dutch): tick %u (P%d on P%d), yaw %.0f tilt %.0f roll %.0f", (int)idx + 1, (unsigned)sc->hit.tick, sc->hit.attacker + 1, sc->hit.victim + 1, (double)yaw0,
            (double)tilt, (double)roll);
    return true;
}

// Type 5, the ant's view: the camera under the fighters looking up, at most `ant_tilt` degrees off straight up (its lean's direction hashed), fitted to
// the pair as it stands at the stretch's end (the fighters are still), turning `ant_spin` degrees about the vertical over the scene.
static bool plan_ant(const FSession *s, const Cfg *c, Scene *sc, s32 idx, f32 scene_len)
{
    const u32 len = (u32)(scene_len * c->ant_rate) + 2u;
    const u32 t0 = nightrec_t0(), last = t0 + (nightrec_len() ? nightrec_len() - 1u : 0u);
    sc->t_from = sc->hit.tick > t0 + len / 3u + 1u ? sc->hit.tick - len / 3u : t0 + 1u;
    sc->t_to = SDL_min(sc->t_from + len, last);
    static Pts ps;
    ps.n = 0;
    Hull h;
    for (s32 tries = 0; tries < 2 && ps.n < 2; tries++) {   // (a fighter out of play at the end: the moment itself)
        if (tries) sc->t_to = sc->hit.tick;
        if (!nightrec_sim_at(P.scratch, sc->t_to)) return false;
        ps.n = 0;
        hull_of(&P.scratch->world, sc->hit.attacker, &h), pts_hull(&ps, &h, NULL);
        hull_of(&P.scratch->world, sc->hit.victim, &h), pts_hull(&ps, &h, NULL);
    }
    if (ps.n < 2) return false;
    f32 lo[3] = { 1e9F, 1e9F, 1e9F }, hi[3] = { -1e9F, -1e9F, -1e9F };
    for (s32 i = 0; i < ps.n; i++)
        for (s32 k = 0; k < 3; k++) lo[k] = fminf(lo[k], ps.p[i][k]), hi[k] = fmaxf(hi[k], ps.p[i][k]);
    const u32 hh = mix32(s->st.seed ^ mix32(s->st.match_count * 31u + (u32)idx * 409u + 3u));
    const f32 th = c->ant_tilt * WCU_D2R, az = (-60.0F + 120.0F * (f32)(hh & 1023u) / 1023.0F) * WCU_D2R;   // (the lean: toward the back, turned up to 60 degrees aside)
    const f32 f[3] = { sinf(th) * sinf(az), cosf(th), -sinf(th) * cosf(az) };   // the line of sight (up, leaning)
    const Vec3 at = { 0.5F * (lo[0] + hi[0]), 0.5F * (lo[1] + hi[1]), 0.5F * (lo[2] + hi[2]) };
    const f32 ext = fmaxf(fmaxf(hi[0] - lo[0], hi[1] - lo[1]), 10.0F);
    sc->cam0.at = at, sc->cam0.eye = (Vec3){ at.x - f[0] * ext, at.y - f[1] * ext, at.z - f[2] * ext };
    sc->cam0.fovy_deg = c->ant_fov;
    // the screen's up: the stage's front turned with the lean (so the screen's right stays the stage's right before the turn)
    {
        const f32 r[3] = { f[1] * 1.0F - f[2] * 0.0F, f[2] * 0.0F - f[0] * 1.0F, f[0] * 0.0F - f[1] * 0.0F };   // f x (0,0,1)
        const f32 u[3] = { r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] };   // r x f
        sc->cam0.up = (Vec3){ u[0], u[1], u[2] };
    }
    sc->turn = ((hh >> 12) & 1u ? 1.0F : -1.0F) * c->ant_spin, sc->push = 0.0F;
    fit_cam(&sc->cam0, P.aspect, &ps, c->sfill, sc->turn, 0.0F);
    SDL_Log("nightwcu: scene %d (ant): tick %u (the stretch %u..%u around %u; P%d, P%d), tilt %.0f deg, lean %.0f deg aside, fov %.0f", (int)idx + 1, (unsigned)sc->t_to,
            (unsigned)sc->t_from, (unsigned)sc->t_to, (unsigned)sc->hit.tick, sc->hit.attacker + 1, sc->hit.victim + 1, (double)c->ant_tilt, (double)(az / WCU_D2R), (double)c->ant_fov);
    return true;
}

static f32 scene_len(const Cfg *c) { return c->in_t + c->hold + c->in_t; }

// A scene's plan (its frame range, detach, camera), the first time it is needed (and the next one ahead, a scene a frame at most).
static void plan_scene(const FSession *s, const Cfg *c, s32 idx)
{
    Scene *sc = &P.sc[idx];
    if (sc->planned) return;
    sc->planned = true, sc->ok = false;
    if (!P.scratch) P.scratch = calloc(1, sizeof(Sim));
    if (!P.scratch || !sc->type) return;
    const u64 t0 = SDL_GetTicksNS();
    bool ok = false;
    for (s32 tries = 0; tries < 4 && !ok; tries++) {
        if (tries) {   // (the moment can't be shown, a fighter out of play there: the next free one its type allows)
            if (sc->cand >= 0) P.cand[sc->cand].used = -1;   // (never again)
            s32 k = cand_pick(c, sc->type, idx, true);
            if (k < 0) k = cand_pick(c, sc->type, idx, false);
            if (k < 0) break;
            P.cand[k].used = idx + 1, sc->cand = k;
            sc->hit = (NctHit){ P.cand[k].tick, P.cand[k].a, P.cand[k].v, P.ncand };
            SDL_Log("nightwcu: scene %d (%s): that moment can't be shown; tick %u instead", (int)idx + 1, kTypeName[sc->type], (unsigned)sc->hit.tick);
        }
        switch (sc->type) {
        case WT_PAIR: ok = sc->cand >= 0 && plan_pair(s, c, sc, idx); break;
        case WT_VICTOR:
        case WT_VICTIM: ok = plan_single(s, c, sc, idx); break;
        case WT_DUTCH: ok = plan_dutch(s, c, sc, idx); break;
        case WT_ANT: ok = plan_ant(s, c, sc, idx, scene_len(c)); break;
        default: break;
        }
        if (sc->type == WT_ANT) break;
    }
    if (ok && sc->type <= WT_VICTIM) {
        sc->t_from = sc->hit.tick > (u32)c->pre ? sc->hit.tick - (u32)c->pre : sc->hit.tick;
        static f32 path[WCU_POST_MAX + 2][3];
        const s32 np = body_path(&sc->hit, SDL_min(sc->t_to - sc->hit.tick + 2u, WCU_POST_MAX), path, NULL);
        sc->shed = np >= 1 && !ref_enemy(sc->hit.victim);   // (an enemy sheds nothing)
        if (sc->shed) plan_detach(sc, path, np);
    } else if (ok && sc->type == WT_DUTCH) sc->t_from = sc->t_to;
    sc->ok = ok;
    if (ok) SDL_Log("nightwcu: scene %d planned in %.1f ms: World ticks %u..%u", (int)idx + 1, (double)(SDL_GetTicksNS() - t0) * 1e-6, (unsigned)sc->t_from, (unsigned)sc->t_to);
    if (ok && sc->shed) SDL_Log("nightwcu:   detach at World tick %u (hit %u), the body's move then (%.2f %.2f %.2f)", (unsigned)sc->detach, (unsigned)sc->hit.tick, (double)sc->dbody[0],
                                (double)sc->dbody[1], (double)sc->dbody[2]);
    if (!ok && sc->type != WT_ANT) {   // (a moment with a fighter out of play: the ant's view of the stretch around it instead)
        SDL_Log("nightwcu: scene %d (%s) could not be planned: the ant's view there instead", (int)idx + 1, kTypeName[sc->type]);
        sc->type = WT_ANT, sc->shed = false;
        memset(sc->off, 0, sizeof sc->off);
        ok = sc->ok = plan_ant(s, c, sc, idx, scene_len(c));
    }
    if (!ok) SDL_Log("nightwcu: scene %d (%s) could not be planned: skipped", (int)idx + 1, kTypeName[sc->type]);
}

// --- the victim's extremities: its skeleton's segments, labelled ------------------------------------------------------------------------------------

// The rule (every game, from the joint tree and the joints' places at the detach; no names, since SSB64's and Melee's joints have none): a joint's
// reach is how far its descendants spread from it; a child is significant when its reach plus its own bone's length is at least 18 % of the
// skeleton's size (a leg, the spine, an arm; not a finger, a twist helper or a face bone). The HIPS are the first joint from the root with two
// significant children; from them the SPINE follows the significant child with the most joints below it (the upper body, with its fingers and
// face) to the CHEST, the next joint with two significant children (the arms and the neck branch there). The core is the hips' ancestors, the
// hips, the spine and the chest; every other joint is an extremity (arms, legs, the neck and head, tails, ears, capes, hair). A segment (a joint
// and its parent) is an extremity's when both ends are; the bones that leave the core (a thigh's root, a clavicle, the neck's base) stay core,
// so the torso's own triangles stay. Without hips the extremities are the joints far (30 % of the size) from the skeleton's middle. Segments
// shorter than 1.5 % of the size are left out; the core's first, then the extremities' longest, while their ends fit MESH_SHED_SEGS joints.
#define SEG_JMAX MODELS_JOINTS_MAX
static s32 limb_segments(const f32 (*pos)[3], const s16 *par, s32 n, f32 *out)
{
    static s32 cnt[SEG_JMAX];
    static f32 reach[SEG_JMAX];
    static u8 core[SEG_JMAX], nsig[SEG_JMAX];
    if (n <= 1) return 0;
    f32 lo[3] = { 1e9F, 1e9F, 1e9F }, hi[3] = { -1e9F, -1e9F, -1e9F };
    for (s32 j = 0; j < n; j++) {
        cnt[j] = 0, reach[j] = 0.0F, core[j] = 0, nsig[j] = 0;
        for (s32 k = 0; k < 3; k++) lo[k] = fminf(lo[k], pos[j][k]), hi[k] = fmaxf(hi[k], pos[j][k]);
    }
    const f32 H = fmaxf(dist3(lo, hi), 1e-3F);
    for (s32 j = 0; j < n; j++)   // (each joint counts toward and spreads every ancestor)
        for (s32 a = par[j], g = 0; a >= 0 && a < n && g < n; a = par[a], g++) cnt[a]++, reach[a] = fmaxf(reach[a], dist3(pos[j], pos[a]));
    for (s32 j = 0; j < n; j++)
        if (par[j] >= 0 && par[j] < n && reach[j] + dist3(pos[j], pos[par[j]]) >= 0.18F * H) nsig[par[j]]++;
    s32 hip = -1, bd = 1 << 30;
    for (s32 j = 0; j < n; j++) {
        if (nsig[j] < 2) continue;
        s32 d = 0;
        for (s32 a = par[j]; a >= 0 && a < n && d < n; a = par[a]) d++;
        if (d < bd) bd = d, hip = j;
    }
    if (hip >= 0) {
        for (s32 a = hip; a >= 0 && a < n; a = par[a]) {
            core[a] = 1;
            if (a == par[a]) break;
        }
        s32 cur = hip;
        for (s32 g = 0; g < n; g++) {
            s32 next = -1;
            for (s32 j = 0; j < n; j++)
                if (par[j] == cur && reach[j] + dist3(pos[j], pos[cur]) >= 0.18F * H && (next < 0 || cnt[j] > cnt[next])) next = j;
            if (next < 0) break;
            core[next] = 1, cur = next;
            if (nsig[cur] >= 2) break;   // (the chest)
        }
    } else {
        f32 mid[3] = { 0.5F * (lo[0] + hi[0]), 0.5F * (lo[1] + hi[1]), 0.5F * (lo[2] + hi[2]) };
        for (s32 j = 0; j < n; j++) core[j] = dist3(pos[j], mid) < 0.3F * H;
    }
    typedef struct Sg { s32 j; f32 len; bool ext; } Sg;
    static Sg sg[SEG_JMAX];
    s32 ns = 0;
    for (s32 j = 0; j < n; j++) {
        const s32 p = par[j];
        if (p < 0 || p >= n) continue;
        const f32 len = dist3(pos[j], pos[p]);
        if (len < 0.015F * H) continue;
        sg[ns++] = (Sg){ j, len, !core[j] && !core[p] };
    }
    for (s32 i = 1; i < ns; i++)   // the core's first, then the longest
        for (s32 k = i; k > 0 && ((sg[k].ext ? 1 : 0) < (sg[k - 1].ext ? 1 : 0) || ((sg[k].ext == sg[k - 1].ext) && sg[k].len > sg[k - 1].len)); k--) {
            const Sg t = sg[k];
            sg[k] = sg[k - 1], sg[k - 1] = t;
        }
    // the joints list (mesh_set_shed_bones): each chosen segment's two ends, while they fit
    static s32 slot_of[SEG_JMAX];
    for (s32 j = 0; j < n; j++) slot_of[j] = -1;
    s32 m = 0, nsg = 0, ne = 0;
    for (s32 i = 0; i < ns; i++) {
        const s32 j = sg[i].j, p = par[j];
        const s32 need = (slot_of[j] < 0) + (slot_of[p] < 0);
        if (m + need > MESH_SHED_SEGS) continue;
        if (slot_of[p] < 0) {
            slot_of[p] = m;
            f32 *o = out + 4 * m++;
            o[0] = pos[p][0], o[1] = pos[p][1], o[2] = pos[p][2], o[3] = 63.0F;
        }
        if (slot_of[j] < 0) {
            slot_of[j] = m;
            f32 *o = out + 4 * m++;
            o[0] = pos[j][0], o[1] = pos[j][1], o[2] = pos[j][2], o[3] = 63.0F;
        }
        out[4 * slot_of[j] + 3] = (f32)slot_of[p] + (sg[i].ext ? 64.0F : 0.0F);
        nsg++, ne += sg[i].ext;
    }
    if (getenv("SM_WCU_TRACE")) SDL_Log("nightwcu: skeleton %d joints, size %.1f: hips %d, %d segments (%d of extremities) over %d joints", (int)n, (double)H, (int)hip, (int)nsg, (int)ne, (int)m);
    return m;
}

// --- the slots: a scene's Sims and targets, drawn ---------------------------------------------------------------------------------------------------

typedef struct Slot {
    s32 k;                   // the scene shown (its number in the run, not wrapped; -1 none)
    Sim *cur, *prv, *det;    // the World shown (and the tick before it, slot_seek's), the victim at the detach
    u32 cur_at;
    s32 prv_at;
    MeshTarget *wa, *wb, *fpos, *anc, *sanc;
    bool sanc_ok;
    bool sanc_full;          // the victim's triangles over the shed anchors' target: no shed this scene (not tried again each frame)
    s32 nsm;                 // the shed anchors: the path's samples (a range of `stride` triangles each) and the ticks between them
    u32 stride;
    f32 sdt[WCU_SAMPLES];
    f32 seg[MESH_SHED_SEGS * 4];
    s32 nseg;
    bool drew;
    f32 pa[4], pv[4];        // the attacker's and the victim's middles in eye space (w: 1 there), for the wire's two tints
    f32 sweep[2];            // the in/out sweep's ends on the screen's diagonal
    f32 wclock, wdir;        // the wire-in's clock (seconds; 1e4 none) and direction (0 in, 1 out) for the composite's outline
    f32 yawd;
    MeshTarget *trt, *trd;   // the traced lines: their source (the corners passes) and their grids
    u32 trt_rows;            // the source's rows (0: WCU_TRT_ROWS until a scene's sets need more)
    s32 tr_state;            // slot_trace's step: 0 to draw, 1 reading back, 2 to upload, 3 ready, -1 none (the edges)
    s32 tr_style;            // the style the sets are made for (1 traced, 2 the walk)
    bool tr_have[WTS_N];
    f32 trp[WTS_N][MESH_WTR_N * 4];
    u32 tr_ntri[WTS_N], tr_stride[WTS_N], tr_off[WTS_N];   // each set's triangles in the corners target: their count, a corner's range, the first
    f32 tr_jp[WTS_N][MODELS_JOINTS_MAX][3];
    s16 tr_jpar[WTS_N][MODELS_JOINTS_MAX];
    s32 tr_nj[WTS_N];
    f32 *trtex;              // the grids as made (uploaded from here), tr_used texels of them
    u32 tr_used;
} Slot;

static struct {
    Slot sl[WCU_SLOTS];
    u32 tw;
    f32 aspect, tsec;
    bool drew;
    bool trace;
    u32 vp[2];               // the target pass open now: its size (wcu_draw)
    s32 ab_style;            // $SM_WCU_AB: this loop's line style (-1: the configured one)
    f64 ms_sum;
    u32 ms_n;
} D;

bool nightwcu_showing(void) { return D.drew; }

static void slot_free_targets(Slot *sl)
{
    mesh_target_destroy(sl->wa), mesh_target_destroy(sl->wb), mesh_target_destroy(sl->fpos);
    sl->wa = sl->wb = sl->fpos = NULL;
}

// The slot's World at `tick` (cur), with the tick before it in prv when it was stepped to.
static bool slot_seek(Slot *sl, u32 tick)
{
    if (!sl->cur) sl->cur = calloc(1, sizeof(Sim));
    if (!sl->prv) sl->prv = calloc(1, sizeof(Sim));
    if (!sl->cur || !sl->prv) return false;
    if (sl->cur_at == 0 || sl->cur_at > tick || sl->cur_at + 400u < tick) {
        const u32 from = tick > nightrec_t0() + 1u ? tick - 1u : tick;
        if (!nightrec_sim_at(sl->cur, from)) return false;
        sl->cur_at = from, sl->prv_at = -1;
    }
    while (sl->cur_at < tick) {
        memcpy(sl->prv, sl->cur, sizeof(Sim));
        sl->prv_at = (s32)sl->cur_at;
        if (!nightrec_step(sl->cur)) return false;
        sl->cur_at++;
    }
    return true;
}

static const f32 kNoShed[MESH_SHED_N * 4];

// A scene draw into the target pass open now (D.vp: its size). models_draw_scene_world leaves the viewport at the size it was given (the
// screen's), so a second draw into a smaller target in the same pass lands at other texels: the traced lines' corners passes (`fix`) set
// it to the whole target first, and so do the older passes (the anchors, the shed's path samples after the first): the shed's pieces spread
// along the victim's whole path (the player's choice, 2026-12-22). $SM_WCU_VPFIX=0 brings back the old placement (every piece round the detach).
static void wcu_target(u32 w, u32 h) { D.vp[0] = w, D.vp[1] = h; }
static bool wcu_draw_fix(Models *m, const FSession *s, const World *wd, const World *prev, f32 alpha, const CameraPersp *cam, f32 aspect, u32 w, u32 h, s32 which,
                         bool fix)
{
    static s32 env = -1;
    if (env < 0) env = getenv("SM_WCU_VPFIX") ? atoi(getenv("SM_WCU_VPFIX")) : 1;
    if ((fix || env) && D.vp[0] && D.vp[1]) mesh_viewport_reset(D.vp[0], D.vp[1]);
    return models_draw_scene_world(m, s, wd, prev, alpha, cam, aspect, w, h, which);
}
#define wcu_draw(m, s, wd, prev, alpha, cam, aspect, w, h, which) wcu_draw_fix(m, s, wd, prev, alpha, cam, aspect, w, h, which, false)

// The shed anchors: the victim alone at `samples` ticks along its path from the detach tick (range 0) to the shown one (the last), a range of
// `stride` triangles each (the victim's count, to whole rows), and its skeleton's segments at the detach. A sample whose draw takes another
// count of triangles (a model part shown or hidden on the way: its numbering would not match) ends the samples there.
static bool slot_sanc(Models *m, const FSession *s, const Cfg *c, Slot *sl, const Scene *sc, const CameraPersp *cam)
{
    sl->nsm = 0;
    const u64 tn0 = SDL_GetTicksNS();
    if (!sl->sanc) sl->sanc = mesh_target_create_float(MESH_WIN_ANC_W, WCU_SANC_ROWS);
    if (!sl->det) sl->det = calloc(1, sizeof(Sim));
    if (!P.scratch) P.scratch = calloc(1, sizeof(Sim));
    if (!sl->sanc || !sl->det || !P.scratch || !nightrec_sim_at(sl->det, sc->detach)) return false;
    const u32 cap = MESH_WIN_ANC_W * WCU_SANC_ROWS;
    const f32 wi[MESH_WIN_N * 4] = { 1e4F, 1.0F, 1.0F, 1.0F, 0.0F, D.aspect, 0.0F, 1.0F, 0.0F, 0.0F, (f32)WCU_SANC_ROWS, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F };
    mesh_set_wire_in(wi, sl->sanc);
    mesh_set_shed(kNoShed);
    wcu_filter(sc->hit.victim, -1);
    mesh_target_begin(sl->sanc, 0.0F, 0.0F, 0.0F);
    wcu_target(MESH_WIN_ANC_W, WCU_SANC_ROWS);
    mesh_set_capture(MESH_CAPTURE_ANCHOR);
    models_joint_capture(true);
    mesh_wire_in_restart(0, cap);
    mesh_set_suppress(true);
    wcu_draw(m, s, &sl->det->world, NULL, 1.0F, cam, D.aspect, D.tw, WCU_H, 3);
    const u32 ntri = mesh_wire_in_next();
    static f32 jp[MODELS_JOINTS_MAX][3];
    static s16 jpar[MODELS_JOINTS_MAX];
    const s32 nj = models_joints_captured(jp, jpar, MODELS_JOINTS_MAX);
    models_joint_capture(false);
    sl->stride = (ntri + MESH_WIN_ANC_W - 1u) / MESH_WIN_ANC_W * MESH_WIN_ANC_W;
    if (sl->stride > cap) {
        sl->sanc_full = true;
        SDL_Log("nightwcu: scene %d's shed: the victim's %u triangles are over the anchors' %u: no shed", (int)(sc - P.sc) + 1, (unsigned)ntri, (unsigned)cap);
    }
    s32 want = 0;
    if (ntri && sl->stride <= cap) {
        sl->nsm = 1;
        // the samples: the detach .. the shown tick at about equal steps (at least a tick apart; a span of 0 takes the tick after)
        const u32 span = SDL_max(sc->t_to > sc->detach ? sc->t_to - sc->detach : 0u, 1u);
        want = SDL_min(SDL_min(c->samples, (s32)(cap / sl->stride)), (s32)span + 1);
        memcpy(P.scratch, sl->det, sizeof(Sim));
        u32 at = sc->detach, prev = sc->detach;
        for (s32 j = 1; j < want; j++) {
            const u32 t = sc->detach + (u32)(((u64)span * (u64)j + (u64)(want - 1) / 2u) / (u64)(want - 1));
            bool stepped = true;
            while (at < t && (stepped = nightrec_step(P.scratch))) at++;
            if (!stepped) break;
            mesh_wire_in_restart((u32)j * sl->stride, (u32)(j + 1) * sl->stride);
            mesh_set_suppress(true);
            wcu_draw(m, s, &P.scratch->world, NULL, 1.0F, cam, D.aspect, D.tw, WCU_H, 3);
            if (mesh_wire_in_next() != (u32)j * sl->stride + ntri) {
                if (D.trace) SDL_Log("nightwcu: shed sample %d (tick %u) draws %u triangles, not %u: the samples end there", (int)j, (unsigned)t, (unsigned)(mesh_wire_in_next() - (u32)j * sl->stride), (unsigned)ntri);
                break;
            }
            sl->sdt[j - 1] = (f32)(t - prev), prev = t, sl->nsm = j + 1;
        }
    }
    mesh_set_suppress(false);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(sl->sanc);
    wcu_filter_off();
    mesh_set_wire_in(NULL, NULL);
    sl->nseg = limb_segments((const f32(*)[3])jp, jpar, nj, sl->seg);
    SDL_Log("nightwcu: scene %d's shed: %u triangles, %d of %d path sample(s) over ticks %u..%u, %d bone joints (%.1f ms)", (int)(sc - P.sc) + 1, (unsigned)ntri, (int)sl->nsm,
            (int)want, (unsigned)sc->detach, (unsigned)sc->t_to, (int)sl->nseg, (double)(SDL_GetTicksNS() - tn0) * 1e-6);
    return sl->nseg > 0 && sl->nsm >= 1;
}

// The traced lines (the line style 1, wiretrace.h), made once a scene in three steps over a few frames: (1) each set's fighter drawn three
// times into the corners target (the anchor pass's corners pass: corner k of every triangle in its set's range k) and a readback started
// (a window's frame refuses a blocking one); (2) when it has arrived, each set's segments made and laid in the grids; (3) the grids
// uploaded (the upload ring: retried the next frame when this one's budget is spent). Until then the traced layers show no lines.
static void slot_trace(Models *m, const FSession *s, const Cfg *c, Slot *sl, const Scene *sc, const CameraPersp *cam, s32 k)
{
    static f32 *rb, *tri;   // (scratch: each step 1 runs whole within one call)
    static u32 tri_cap, rb_cap;
    const u32 rows = sl->trt_rows ? sl->trt_rows : WCU_TRT_ROWS, cap = MESH_WIN_ANC_W * rows;
    const s32 a = sc->hit.attacker, v = sc->hit.victim;
    if (sl->tr_state == 0) {
        const u64 tn0 = SDL_GetTicksNS();
        sl->tr_state = -1;
        memset(sl->tr_have, 0, sizeof sl->tr_have);
        if (!sl->trt) sl->trt = mesh_target_create_float(MESH_WIN_ANC_W, rows);
        if (!sl->trd) sl->trd = mesh_target_create_float(MESH_WIN_ANC_W, WCU_TRD_ROWS);
        if (!sl->trt || !sl->trd) return;
        u32 off = 0, need = 0, big = 0;   // (the corners every set drawn needs, and its most triangles: a set over what is left grows the target)
        s32 nsets = 0;
        mesh_set_shed(kNoShed);
        mesh_set_wire_trace(NULL, NULL);
        mesh_target_begin(sl->trt, 0.0F, 0.0F, 0.0F);
        wcu_target(MESH_WIN_ANC_W, rows);
        mesh_set_capture(MESH_CAPTURE_ANCHOR);
        for (s32 set = 0; set < WTS_N; set++) {
            s32 who;   // (a subject; -1: every fighter and enemy at once; -2: none in this scene)
            const World *w;
            sl->tr_ntri[set] = 0;
            if (set == WTS_VICTIM) who = v >= 0 ? v : (a < 0 ? -1 : -2), w = &sl->cur->world;
            else if (set == WTS_PIECES) who = v >= 0 && sc->shed && sl->sanc_ok && sl->det ? v : -2, w = sl->det ? &sl->det->world : NULL;
            else who = a >= 0 ? a : -2, w = &sl->cur->world;
            if (who == -2 || !w || off >= cap) continue;
            u32 ntri = 0, stride = 0;
            wcu_filter(who, -1);
            for (s32 q = 0; q < 3; q++) {
                const f32 wi[MESH_WIN_N * 4] = { 1e4F, 1.0F, 1.0F, 1.0F, 0.0F, D.aspect, 0.0F, 1.0F, 0.0F, 0.0F, (f32)rows, (f32)(q + 1), 0.0F, 1.0F, 0.0F, 0.0F };
                mesh_set_wire_in(wi, sl->trt);
                if (q == 0) models_joint_capture(true);
                mesh_wire_in_restart(off + (u32)q * stride, q ? off + (u32)(q + 1) * stride : cap);
                mesh_set_suppress(true);
                wcu_draw_fix(m, s, w, NULL, 1.0F, cam, D.aspect, D.tw, WCU_H, 3, true);
                if (q == 0) {
                    ntri = mesh_wire_in_next() - off;
                    sl->tr_nj[set] = models_joints_captured(sl->tr_jp[set], sl->tr_jpar[set], MODELS_JOINTS_MAX);
                    models_joint_capture(false);
                    stride = (ntri + MESH_WIN_ANC_W - 1u) / MESH_WIN_ANC_W * MESH_WIN_ANC_W;
                    need += 3u * stride, big = SDL_max(big, ntri);   // (the count is the draw's whole even past the range's end)
                    if (!ntri || off + 3u * stride > cap) {
                        if (ntri) SDL_Log("nightwcu: scene %d's traced lines, set %d: %u triangles, %u corners from texel %u: over the source's %u", (int)(sc - P.sc) + 1,
                                          (int)set, (unsigned)ntri, (unsigned)(3u * stride), (unsigned)off, (unsigned)cap);
                        ntri = 0;
                        break;
                    }
                } else if (mesh_wire_in_next() != off + (u32)q * stride + ntri) {
                    ntri = 0;   // (another count of triangles: the corners would not line up)
                    break;
                }
            }
            wcu_filter_off();
            if (!ntri) {
                SDL_Log("nightwcu: scene %d's traced lines, set %d: no source", (int)(sc - P.sc) + 1, (int)set);
                continue;
            }
            sl->tr_ntri[set] = ntri, sl->tr_stride[set] = stride, sl->tr_off[set] = off;
            off += 3u * stride, nsets++;
        }
        mesh_set_suppress(false);
        mesh_set_capture(MESH_CAPTURE_OFF);
        mesh_target_end(sl->trt);
        mesh_set_wire_in(NULL, NULL);
        if (need > cap) {   // (a set did not fit: the target grown to hold every set, made again the next frame; past the most, the sets that fit)
            const u32 want = (need + MESH_WIN_ANC_W - 1u) / MESH_WIN_ANC_W;
            if (want <= WCU_TRT_ROWS_MAX) {
                SDL_Log("nightwcu: scene %d's traced lines: %u corners wanted (a set's most %u triangles), the source grown from %u to %u rows", (int)(sc - P.sc) + 1,
                        (unsigned)need, (unsigned)big, (unsigned)rows, (unsigned)want);
                mesh_target_destroy(sl->trt);
                sl->trt = NULL, sl->trt_rows = want, sl->tr_state = 0;
                return;
            }
            SDL_Log("nightwcu: scene %d's traced lines: %u corners wanted (a set's most %u triangles), over the most the source holds (%u rows): the sets "
                    "that fit, the edges for the rest", (int)(sc - P.sc) + 1, (unsigned)need, (unsigned)big, (unsigned)WCU_TRT_ROWS_MAX);
        }
        if (nsets && mesh_target_read_start(sl->trt)) sl->tr_state = 1;
        if (D.trace) SDL_Log("nightwcu: scene %d's traced lines: %d source(s) drawn (%.1f ms)", (int)(sc - P.sc) + 1, (int)nsets, (double)(SDL_GetTicksNS() - tn0) * 1e-6);
        return;
    }
    if (sl->tr_state == 1) {
        if (rb_cap < cap) free(rb), rb = malloc(sizeof(f32) * 4u * cap), rb_cap = rb ? cap : 0u;
        if (!sl->trtex) sl->trtex = calloc(4u * MESH_WIN_ANC_W * WCU_TRD_ROWS, sizeof(f32));
        f32 *const tex = sl->trtex;
        const int got = rb && tex ? mesh_target_read_poll(sl->trt, rb) : -1;
        if (got == 0) return;
        if (got < 0) {
            SDL_Log("nightwcu: scene %d's traced lines: the readback failed (the edges instead)", (int)(sc - P.sc) + 1);
            sl->tr_state = -1;
            return;
        }
        const u64 tn0 = SDL_GetTicksNS();
        u32 tex_used = 0;
        for (s32 set = 0; set < WTS_N; set++) {
            const u32 ntri = sl->tr_ntri[set], stride = sl->tr_stride[set], off = sl->tr_off[set];
            if (!ntri) continue;
            if (ntri > tri_cap) {
                free(tri);
                tri = malloc(sizeof(f32) * 9u * ntri);
                tri_cap = tri ? ntri : 0u;
                if (!tri) continue;
            }
            u32 nt = 0;
            for (u32 i = 0; i < ntri; i++) {   // (each corner's texel must carry its triangle's number: the parts not drawn have none)
                bool ok = true;
                for (u32 q = 0; q < 3u && ok; q++) {
                    const u32 at = off + q * stride + i;
                    const f32 *t = rb + 4u * (size_t)at;
                    ok = fabsf(t[3] - (f32)(at + 1u)) < 0.5F;
                    for (s32 r = 0; r < 3; r++) tri[(size_t)nt * 9u + q * 3u + (u32)r] = t[r];
                }
                nt += ok;
            }
            if (getenv("SM_WCU_DUMP")) {   // (dev: the set's posed triangles, for tuning the lines offline: a u32 count, then 9 floats each)
                char fn[512];
                SDL_snprintf(fn, sizeof fn, "%s/s%d_set%d.tri", getenv("SM_WCU_DUMP"), (int)(sc - P.sc) + 1, (int)set);
                FILE *df = fopen(fn, "wb");
                if (df) fwrite(&nt, sizeof nt, 1, df), fwrite(tri, sizeof(f32) * 9u, nt, df), fclose(df);
            }
            const u32 fseed = mix32(P.seed ^ (u32)k * 0x45d9f3bU ^ (u32)set * 0x2c1b3c6dU ^ (u32)(set == WTS_ATTACKER ? a : v));
            const WtrCfg wc = { c->tr_lines, c->tr_boost, c->tr_len, c->tr_pos, c->tr_ang, c->tr_cross, c->tr_front, c->tr_back, c->tr_drift, fseed };
            const WtrWalkCfg kc = { c->wk_seeds, c->wk_edges, c->wk_straight, c->wk_jitter, c->wk_max, c->wk_persist, c->wk_front, c->wk_back, c->wk_drift, c->wk_jump != 0,
                                    (u32)c->wk_visits, fseed };
            const bool walk = sl->tr_style == 2;
            s32 left = 0;   // (the walk grows its grid's cells to fit: each set gets an even share of what is left)
            for (s32 q = set; q < WTS_N; q++) left += sl->tr_ntri[q] != 0;
            const u32 all = MESH_WIN_ANC_W * WCU_TRD_ROWS, lim = walk ? tex_used + (all - tex_used) / (u32)SDL_max(left, 1) : all;
            WtrSet ws;
            const u64 tb0 = SDL_GetTicksNS();
            if (walk ? !wiretrace_walk(tri, nt, &kc, tex, tex_used, lim, &ws)
                     : !wiretrace_build(tri, nt, (const f32(*)[3])sl->tr_jp[set], sl->tr_jpar[set], sl->tr_nj[set], &wc, tex, tex_used, all, &ws)) {
                SDL_Log("nightwcu: scene %d's traced lines, set %d: could not be made (%u of %u triangles drawn)", (int)(sc - P.sc) + 1, (int)set, (unsigned)nt, (unsigned)ntri);
                continue;
            }
            f32 *p = sl->trp[set];
            memset(p, 0, sizeof(f32) * MESH_WTR_N * 4);
            memcpy(p, ws.p, sizeof ws.p);
            p[8] = ws.front, p[9] = ws.back, p[10] = walk ? 0.0F : c->tr_taper, p[11] = c->tr_piece_edge;   // (the walk: no taper, the strokes join)
            p[13] = (walk ? c->wk_drift : c->tr_drift) * ws.spacing, p[14] = c->tr_drift_rate, p[15] = walk ? c->wk_drift_ang : c->tr_drift_ang;
            sl->tr_have[set] = true;
            tex_used += ws.texels;
            if (walk)
                SDL_Log("nightwcu: scene %d's walk, set %d: %u of %u edges (%u corners welded from %u triangles) in %u stroke(s), mean edge %.3f, %u cells "
                        "of %.2f, %u texels, at most %u a cell (%.1f ms)",
                        (int)(sc - P.sc) + 1, (int)set, (unsigned)ws.lines, (unsigned)ws.edges, (unsigned)ws.verts, (unsigned)nt, (unsigned)ws.paths,
                        (double)ws.spacing, (unsigned)ws.cells, (double)ws.p[3], (unsigned)ws.texels, (unsigned)ws.most, (double)(SDL_GetTicksNS() - tb0) * 1e-6);
            else SDL_Log("nightwcu: scene %d's traced lines, set %d: %u lines over %u triangles (spacing %.2f, %d head/hand regions, %u cells, %u texels)", (int)(sc - P.sc) + 1,
                    (int)set, (unsigned)ws.lines, (unsigned)nt, (double)ws.spacing, (int)ws.regions, (unsigned)ws.cells, (unsigned)ws.texels);
        }
        if (D.trace) SDL_Log("nightwcu: scene %d's traced lines made in %.1f ms", (int)(sc - P.sc) + 1, (double)(SDL_GetTicksNS() - tn0) * 1e-6);
        sl->tr_used = tex_used, sl->tr_state = tex_used ? 2 : -1;
        if (!tex_used) memset(sl->tr_have, 0, sizeof sl->tr_have);
    }
    if (sl->tr_state == 2) {   // (the same frame as the build when the ring has room)
        if (mesh_target_write(sl->trd, sl->trtex, (sl->tr_used + MESH_WIN_ANC_W - 1u) / MESH_WIN_ANC_W)) sl->tr_state = 3;
        else if (D.trace) SDL_Log("nightwcu: the traced lines' upload waits a frame");
    }
}

// One pass of a scene's fighters (the layer is the caller's: mesh_set_capture and the target). Types 1-3: the victim's body with its holes, its
// pieces (at the detach, not in the position layer) and the attacker, each in its own anchor range; the dutch angle: each fighter from its own
// nudged camera; the ant's view: both at once.
typedef struct PassCtx {
    Models *m;
    const FSession *s;
    const Scene *sc;
    Slot *sl;
    const World *w, *prev;
    f32 alpha;
    CameraPersp cam;
    const f32 *shb, *shp;   // the shed's uniforms: the body's and the pieces' (NULL: no shed)
    bool trace;             // the traced lines (the slot's sets that were made)
} PassCtx;

static void pass_trace(const PassCtx *x, s32 set)
{
    static const f32 kPending[MESH_WTR_N * 4] = { 0.0F, 0.0F, 0.0F, 1.0F };   // (no cells: no lines yet)
    if (!x->trace || x->sl->tr_state < 0) mesh_set_wire_trace(NULL, NULL);   // (the edges)
    else if (x->sl->tr_state < 3) mesh_set_wire_trace(kPending, x->sl->trd);
    else if (x->sl->tr_have[set]) mesh_set_wire_trace(x->sl->trp[set], x->sl->trd);
    else mesh_set_wire_trace(NULL, NULL);
}

static bool draw_pass(const PassCtx *x, bool pieces)
{
    const Scene *sc = x->sc;
    bool drew = false;
    const s32 a = sc->hit.attacker, v = sc->hit.victim;
    const bool ma = a >= 0, mv = v >= 0;
    if (x->trace && sc->type == WT_ANT && ma && mv) {   // (the traced lines: each fighter its own set, so its own draw)
        wcu_filter(v, -1);
        pass_trace(x, WTS_VICTIM);
        mesh_wire_in_restart(0, WCU_Q);
        mesh_set_suppress(true);
        drew |= wcu_draw(x->m, x->s, x->w, x->prev, x->alpha, &x->cam, D.aspect, D.tw, WCU_H, 3);
        wcu_filter(a, -1);
        pass_trace(x, WTS_ATTACKER);
        mesh_wire_in_restart(2u * WCU_Q, 3u * WCU_Q);
        mesh_set_suppress(true);
        drew |= wcu_draw(x->m, x->s, x->w, x->prev, x->alpha, &x->cam, D.aspect, D.tw, WCU_H, 3);
        wcu_filter_off();
        mesh_set_wire_trace(NULL, NULL);
        return drew;
    }
    if (sc->type == WT_ANT || (a < 0 && v < 0)) {
        wcu_filter(a, v);
        pass_trace(x, ma && !mv ? WTS_ATTACKER : WTS_VICTIM);   // (one fighter, or every one: the set made with the same filter)
        mesh_wire_in_restart(0, 3u * WCU_Q);
        mesh_set_suppress(true);
        drew = wcu_draw(x->m, x->s, x->w, x->prev, x->alpha, &x->cam, D.aspect, D.tw, WCU_H, 3);
        wcu_filter_off();
        mesh_set_wire_trace(NULL, NULL);
        return drew;
    }
    // the victim (whole, or with its holes)
    CameraPersp cv = x->cam, ca = x->cam;
    if (sc->type == WT_DUTCH) {   // (a fighter moved by d: the camera by -d)
        cv.eye = (Vec3){ cv.eye.x - sc->off[1][0], cv.eye.y - sc->off[1][1], cv.eye.z - sc->off[1][2] }, cv.at = (Vec3){ cv.at.x - sc->off[1][0], cv.at.y - sc->off[1][1], cv.at.z - sc->off[1][2] };
        ca.eye = (Vec3){ ca.eye.x - sc->off[0][0], ca.eye.y - sc->off[0][1], ca.eye.z - sc->off[0][2] }, ca.at = (Vec3){ ca.at.x - sc->off[0][0], ca.at.y - sc->off[0][1], ca.at.z - sc->off[0][2] };
    }
    if (mv) {
        wcu_filter(v, -1);
        if (x->shb) mesh_set_shed_anchors(x->sl->sanc), mesh_set_shed_bones(x->sl->seg, (u32)x->sl->nseg), mesh_set_shed(x->shb);
        mesh_wire_in_restart(0, WCU_Q);
        mesh_set_suppress(true);
        pass_trace(x, WTS_VICTIM);
        drew |= wcu_draw(x->m, x->s, x->w, x->prev, x->alpha, &cv, D.aspect, D.tw, WCU_H, 3);
        if (x->shp && pieces) {
            mesh_set_shed(x->shp);
            pass_trace(x, WTS_PIECES);
            mesh_wire_in_restart(WCU_Q, 2u * WCU_Q);
            mesh_set_suppress(true);
            wcu_draw(x->m, x->s, &x->sl->det->world, NULL, 1.0F, &cv, D.aspect, D.tw, WCU_H, 3);
        }
        mesh_set_shed(kNoShed), mesh_set_shed_anchors(NULL);
    }
    if (ma) {
        wcu_filter(a, -1);
        mesh_wire_in_restart(2u * WCU_Q, 3u * WCU_Q);
        mesh_set_suppress(true);
        pass_trace(x, WTS_ATTACKER);
        drew |= wcu_draw(x->m, x->s, x->w, x->prev, x->alpha, &ca, D.aspect, D.tw, WCU_H, 3);
    }
    wcu_filter_off();
    mesh_set_wire_trace(NULL, NULL);
    return drew;
}

// A scene's frame into its slot at `u` seconds into the scene.
static void slot_frame(Models *m, const FSession *s, const Cfg *c, Slot *sl, s32 k, const Scene *sc, f32 u)
{
    sl->drew = false;
    if (!sc->ok) return;
    if (sl->k != k) {   // (a new scene in the slot: its Worlds again, its shed anchors again)
        sl->k = k, sl->cur_at = 0, sl->prv_at = -1, sl->sanc_ok = sl->sanc_full = false, sl->nseg = 0, sl->tr_state = 0;
        memset(sl->tr_have, 0, sizeof sl->tr_have);
    }
    const f32 L = scene_len(c);
    // the World: still at the scene's last tick from its in to its out (the camera alone moves, and the shed pieces' slow expansion on the scene's clock)
    const f32 T = (f32)sc->t_to;
    if (!slot_seek(sl, sc->t_to)) return;
    const World *w = &sl->cur->world;
    const World *prev = NULL;
    const f32 alpha = 1.0F;
    // the camera: the orbit (or the ant's turn) over the whole scene, the push
    const f32 e = ease(u / L);
    PassCtx x = { m, s, sc, sl, w, prev, alpha, turn_cam(&sc->cam0, sc->turn * e, sc->push * e), NULL, NULL, false };
    sl->yawd = sc->turn * e * WCU_D2R;
    if (D.trace) {
        static Pts tp;
        tp.n = 0;
        Hull h;
        hull_of(w, sc->hit.attacker, &h), pts_hull(&tp, &h, sc->type == WT_DUTCH ? sc->off[0] : NULL);
        hull_of(w, sc->hit.victim, &h), pts_hull(&tp, &h, sc->type == WT_DUTCH ? sc->off[1] : NULL);
        f32 vm[3] = { 0 };
        if (tp.n) { Hull hv; hull_of(w, sc->hit.victim, &hv); if (hv.n) vm[0] = hv.p[0][0], vm[1] = hv.p[0][1], vm[2] = hv.p[0][2]; }
        SDL_Log("nightwcu: trace victim at (%.1f %.1f %.1f), seek %d", (double)vm[0], (double)vm[1], (double)vm[2], (int)(sl->cur ? 1 : 0));
        SDL_Log("nightwcu: trace scene %d u %.2f T %.2f: fill %.3f, eye (%.1f %.1f %.1f) at (%.1f %.1f %.1f) up (%.2f %.2f %.2f) fov %.0f aspect %.3f", (int)k, (double)u, (double)T,
                (double)pts_fill(&x.cam, D.aspect, &tp), (double)x.cam.eye.x, (double)x.cam.eye.y, (double)x.cam.eye.z, (double)x.cam.at.x, (double)x.cam.at.y, (double)x.cam.at.z,
                (double)x.cam.up.x, (double)x.cam.up.y, (double)x.cam.up.z, (double)x.cam.fovy_deg, (double)D.aspect);
    }
    f32 view[16], proj[16], vp[16];
    camera_persp_matrices(&x.cam, D.aspect, 1.0F, view, proj, vp);
    if (sc->shed && !sl->sanc_ok && !sl->sanc_full) sl->sanc_ok = slot_sanc(m, s, c, sl, sc, &x.cam);
    const s32 style = D.ab_style >= 0 ? D.ab_style : c->style;
    if (style >= 1 && sl->tr_style != style) sl->tr_style = style, sl->tr_state = 0;   // (made again for another style)
    if (style >= 1 && sl->tr_state >= 0 && sl->tr_state < 3) slot_trace(m, s, c, sl, sc, &x.cam, k);
    x.trace = style >= 1;
    {
        static s32 last = -9;
        if (style != last && D.ab_style < 0) SDL_Log("nightwcu: line style %d from results tick %u (scene %d)", (int)style, (unsigned)s->st.timer, (int)k), last = style;
    }
    for (s32 i = 0; i < WTS_N; i++) sl->trp[i][12] = u;   // (the drift's clock: the scene's)
    // the shed (types 1-3): each piece lies where its velocity took it from where it left the victim's path, turned and still,
    // expanding slowly from the point of impact on the scene's clock (mesh_set_shed's LIMB mode)
    f32 shb[MESH_SHED_N * 4], shp[MESH_SHED_N * 4];
    if (sc->shed && sl->sanc_ok && sl->det) {
        const MatchAssets *as = world_assets(w);
        const f32 kst = as && as->stage_game ? sm_game_scale(as, as->stage_game, w->rules.xg_size) : 1.0F;
        const f32 wk = 1.0F / (fmaxf(kst, 1e-3F) * sc->kv);   // (canonical fighter units to the draws')
        memset(shb, 0, sizeof shb);
        shb[0] = (f32)sl->nsm, shb[3] = 1.0F;
        shb[4] = c->ext_p, shb[5] = (f32)sl->stride, shb[6] = u, shb[7] = c->twist;
        for (s32 q = 0; q < 3; q++) shb[8 + q] = sc->dbody[q] / sc->kv * (c->vlaunch - c->vanim);
        shb[11] = c->vanim;
        shb[12] = (f32)(mix32(P.seed ^ (u32)k * 7u) & 255u) * 0.37F, shb[13] = (f32)sl->nseg, shb[14] = c->vmax * wk, shb[15] = 0.0F;
        shb[16] = c->frag_min, shb[17] = c->frag_max, shb[18] = 0.0F, shb[19] = 2.0F;
        shb[20] = c->scatter, shb[21] = c->scatter_max * wk, shb[22] = c->spread, shb[23] = c->expand;
        {   // the point of impact the pieces expand from: the victim's core joints' middle at the detach (the draws' units)
            f32 hm[3] = { 0 };
            s32 nh = 0;
            for (s32 j = 0; j < sl->nseg; j++)
                if (sl->seg[j * 4 + 3] < 63.5F) hm[0] += sl->seg[j * 4], hm[1] += sl->seg[j * 4 + 1], hm[2] += sl->seg[j * 4 + 2], nh++;
            for (s32 q = 0; q < 3; q++) shb[24 + q] = nh ? hm[q] / (f32)nh : 0.0F;
            shb[27] = c->kick * wk;
        }
        for (s32 j = 0; j + 1 < sl->nsm && j < 7; j++) shb[28 + j] = sl->sdt[j];
        memcpy(shp, shb, sizeof shp);
        shp[15] = (f32)WCU_Q, shp[18] = c->maxpx, shp[19] = 1.0F;
        x.shb = shb, x.shp = shp;
    }
    // the in and the out: clock and direction
    const bool win_in = u < c->in_t, win_out = u >= c->in_t + c->hold;
    sl->wclock = win_in ? u : win_out ? u - (c->in_t + c->hold) : 1e4F;
    sl->wdir = win_out ? 1.0F : 0.0F;
    {   // the sweep's ends: the two fighters' hulls (and the victim where it was at the detach: the pieces) on the screen's diagonal
        static Hull h[3];
        hull_of(w, sc->hit.attacker, &h[0]), hull_of(w, sc->hit.victim, &h[1]);
        h[2].n = 0;
        if (sl->det && sl->sanc_ok) hull_of(&sl->det->world, sc->hit.victim, &h[2]);
        f32 lo = 1e9F, hi = -1e9F;
        for (s32 i = 0; i < 3; i++)
            for (s32 j = 0; j < h[i].n; j++) {
                const f32 *p = h[i].p[j];
                const f32 *o = sc->type == WT_DUTCH ? sc->off[i == 0 ? 0 : 1] : NULL;
                const f32 q[3] = { p[0] + (o ? o[0] : 0.0F), p[1] + (o ? o[1] : 0.0F), p[2] + (o ? o[2] : 0.0F) };
                const f32 cw = vp[3] * q[0] + vp[7] * q[1] + vp[11] * q[2] + vp[15];
                if (cw < 1e-3F) continue;
                const f32 nx = (vp[0] * q[0] + vp[4] * q[1] + vp[8] * q[2] + vp[12]) / cw, ny = (vp[1] * q[0] + vp[5] * q[1] + vp[9] * q[2] + vp[13]) / cw;
                const f32 sd = (nx * D.aspect - ny + D.aspect + 1.0F) / (2.0F * (D.aspect + 1.0F));
                lo = fminf(lo, sd), hi = fmaxf(hi, sd);
            }
        if (hi > lo) sl->sweep[0] = SDL_clamp(lo - 0.04F, 0.0F, 1.0F), sl->sweep[1] = SDL_clamp(hi + 0.04F, 0.0F, 1.0F);
        else sl->sweep[0] = 0.0F, sl->sweep[1] = 1.0F;
    }
    {   // the two fighters' middles in eye space: which one a line belongs to
        const s32 who[2] = { sc->hit.attacker, sc->hit.victim };
        f32 *out[2] = { sl->pa, sl->pv };
        for (s32 i = 0; i < 2; i++) {
            f32 b[3];
            memset(out[i], 0, 16);
            if (who[i] < 0 || !nightcutout_body(w, who[i], b)) continue;
            if (sc->type == WT_DUTCH)
                for (s32 q = 0; q < 3; q++) b[q] += sc->off[i][q];
            for (s32 r = 0; r < 3; r++) out[i][r] = view[r] * b[0] + view[4 + r] * b[1] + view[8 + r] * b[2] + view[12 + r];
            out[i][3] = 1.0F;
        }
    }
    if (!sl->wa) sl->wa = mesh_target_create_float(D.tw, WCU_H);
    if (!sl->wb) sl->wb = mesh_target_create_float(D.tw, WCU_H);
    if (!sl->fpos) sl->fpos = mesh_target_create_float(D.tw, WCU_H);
    if (!sl->anc) sl->anc = mesh_target_create_float(MESH_WIN_ANC_W, WCU_ANC_ROWS);
    if (!sl->wa || !sl->wb || !sl->fpos || !sl->anc) return;
    // the wire's depth falloff: full strength at the pair's near side, `depth_a` at the far side (eye depth, the stage's units)
    const f32 fx = x.cam.at.x - x.cam.eye.x, fy = x.cam.at.y - x.cam.eye.y, fz = x.cam.at.z - x.cam.eye.z;
    const f32 fl = sqrtf(fx * fx + fy * fy + fz * fz);
    const f32 wp[12] = { fl * 0.88F, 1.0F / (fl * 0.24F), 0.85F, c->depth_a, 1.0F, 1.0F, 1.0F, 1.0F, 0.0F, 0.0F, 1.0F, 1e4F };
    // the wire-in / -out (mesh_set_wire_in): always on (the shed's ranges need its bases); the anchors drawn only while it moves
    const bool moving = win_in || win_out;
    const f32 fly = c->in_t * c->in_fly, jit = c->in_t * c->in_jit, sweep = fmaxf(c->in_t - fly - jit, 0.0F);
    const f32 wi[MESH_WIN_N * 4] = { sl->wclock, sweep, fly, 1.0F, jit, D.aspect, (f32)(mix32(P.seed ^ (u32)k) & 255u) * 0.53F, c->in_scale,
                                     c->in_rot, c->in_off / (sc->kv > 0.0F ? sc->kv : 1.0F), (f32)WCU_ANC_ROWS, 0.0F, sl->sweep[0], sl->sweep[1], sl->wdir, 0.0F };
    mesh_set_wire_in(wi, sl->anc);
    if (moving) {
        mesh_target_begin(sl->anc, 0.0F, 0.0F, 0.0F);
        wcu_target(MESH_WIN_ANC_W, WCU_ANC_ROWS);
        mesh_set_capture(MESH_CAPTURE_ANCHOR);
        draw_pass(&x, true);
        mesh_set_suppress(false);
        mesh_set_capture(MESH_CAPTURE_OFF);
        mesh_target_end(sl->anc);
    }
    mesh_set_capture_tag((u32)(c->width * 16.0F + 0.5F));
    mesh_set_capture_wire(wp);
    mesh_target_begin(sl->wa, 0.0F, 0.0F, 0.0F);
    wcu_target(D.tw, WCU_H);
    mesh_set_capture(MESH_CAPTURE_WIRE);
    const bool drew = draw_pass(&x, true);
    mesh_set_suppress(false);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(sl->wa);
    mesh_target_begin(sl->wb, 0.0F, 0.0F, 0.0F);
    if (c->xray > 0.0F) {
        mesh_set_capture(MESH_CAPTURE_WIRE_XRAY);
        mesh_set_wire_xray_both(true);   // (the far side's edges too: the see-through share of the wire)
        draw_pass(&x, true);
        mesh_set_wire_xray_both(false);
        mesh_set_suppress(false);
        mesh_set_capture(MESH_CAPTURE_OFF);
    }
    mesh_target_end(sl->wb);
    mesh_set_capture_tag(0);
    mesh_target_begin(sl->fpos, 0.0F, 0.0F, 0.0F);
    mesh_set_capture(MESH_CAPTURE_POSITION);
    draw_pass(&x, false);
    mesh_set_suppress(false);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(sl->fpos);
    mesh_set_wire_in(NULL, NULL);
    mesh_set_shed(kNoShed), mesh_set_shed_anchors(NULL), mesh_set_shed_bones(NULL, 0);
    sl->drew = drew;
}

// Plans the scenes up to `upto` (in order: a pair's scene may take a hit from the free ones).
static void ensure_planned(const FSession *s, const Cfg *c, s32 upto)
{
    for (s32 i = 0; i <= upto && i < P.n; i++)
        if (!P.sc[i].planned) plan_scene(s, c, i);
}

void nightwcu_pre_frame(Models *m, const FSession *s)
{
    D.drew = false;
    for (s32 i = 0; i < WCU_SLOTS; i++) D.sl[i].drew = false;
    if (!m || !s || s->st.phase != SESSION_RESULTS || !session_night(&s->st) || !nightrec_ready(s) || nightvar_pick(s) != NV_WIRECU) {
        if (getenv("SM_WCU_TRACE") && s && s->st.phase == SESSION_RESULTS && s->st.timer % 120u == 0u)
            SDL_Log("nightwcu: idle: m %p phase %d night %d, log %d, pick %d", (void *)m, (int)s->st.phase, (int)session_night(&s->st), (int)nightrec_ready(s), (int)nightvar_pick(s));
        return;
    }
    const MatchAssets *as = nightrec_assets();
    if (!as || as != fsession_match_assets(s)) return;
    const Cfg c = cfg();
    const u64 t0 = SDL_GetTicksNS();
    u32 tw = (u32)(nightscene_view_aspect() * (f32)WCU_H / 8.0F + 0.5F) * 8u;
    tw = SDL_clamp(tw, WCU_W_MIN, WCU_W_MAX);
    if (tw != D.tw) {
        for (s32 i = 0; i < WCU_SLOTS; i++) slot_free_targets(&D.sl[i]);
        D.tw = tw;
    }
    D.aspect = P.aspect = (f32)tw / (f32)WCU_H;
    D.trace = getenv("SM_WCU_TRACE") != NULL;
    if (!P.have || P.match != s->st.match_count || P.seed != s->st.seed) {
        assign(s, &c);
        P.have = true, P.match = s->st.match_count, P.seed = s->st.seed, P.frame = 0, P.last_plan_frame = 0;
        for (s32 i = 0; i < WCU_SLOTS; i++) D.sl[i].k = -1;
    }
    P.frame++;
    if (!P.n) return;
    D.tsec = (f32)s->st.timer * (1.0F / 60.0F);
    // (dev, captures: $SM_WCU_CLOCK=<seconds> holds the clock there; $SM_WCU_ONLY=<n> shows scene n alone, in and out in a loop)
    if (getenv("SM_WCU_CLOCK")) D.tsec = (f32)atof(getenv("SM_WCU_CLOCK"));
    const f32 L = c.in_t + c.hold;
    s32 only = getenv("SM_WCU_ONLY") ? atoi(getenv("SM_WCU_ONLY")) : 0;
    D.ab_style = -1;
    if (getenv("SM_WCU_AB") && atoi(getenv("SM_WCU_AB")) > 0) {   // (dev, captures: each scene alone in turn, the line style every other frame)
        const s32 loop = (s32)floorf(D.tsec / (scene_len(&c) + 0.5F));
        only = loop % P.n + 1, D.ab_style = ((s->st.timer / 8u) & 1u) ? 0 : SDL_max(c.style, 1);
    }
    s32 kabs = (s32)floorf(D.tsec / L);
    f32 u = D.tsec - (f32)kabs * L;
    s32 ks[2], n_act = 0;
    f32 us[2];
    if (only > 0) {   // (one scene: its whole in, hold and out, then again)
        const f32 Lw = scene_len(&c) + 0.5F;
        kabs = 0, u = fmodf(D.tsec, Lw);
        ks[n_act] = 0, us[n_act++] = u;
    } else {
        ks[n_act] = kabs, us[n_act++] = u;
        if (kabs >= 1 && u < c.in_t) ks[n_act] = kabs - 1, us[n_act++] = u + L;
    }
    const s32 cur_idx = only > 0 ? SDL_min(only, P.n) - 1 : kabs % P.n;
    ensure_planned(s, &c, cur_idx);
    if (n_act > 1) ensure_planned(s, &c, (kabs - 1) % P.n);
    if (P.frame - P.last_plan_frame >= 20u)   // (the next ones ahead, a scene now and then)
        for (s32 i = 0; i < P.n; i++)
            if (!P.sc[i].planned) {
                plan_scene(s, &c, i);
                P.last_plan_frame = P.frame;
                break;
            }
    for (s32 a = 0; a < n_act; a++) {
        const s32 idx = only > 0 ? cur_idx : ks[a] % P.n;
        Slot *sl = &D.sl[(only > 0 ? 0 : ks[a]) & 1];
        static s32 logged[WCU_SLOTS] = { -1, -1 };
        if (logged[ks[a] & 1] != ks[a]) {
            logged[ks[a] & 1] = ks[a];
            SDL_Log("nightwcu: scene %d (%s) in at results tick %u", (int)idx + 1, kTypeName[P.sc[idx].type], (unsigned)s->st.timer);
        }
        slot_frame(m, s, &c, sl, only > 0 ? idx : ks[a], &P.sc[idx], us[a]);
        D.drew |= sl->drew;
    }
    const f64 ms = (f64)(SDL_GetTicksNS() - t0) * 1e-6;
    D.ms_sum += ms, D.ms_n++;
    if (D.trace || (D.ms_n % 600u) == 0u) SDL_Log("nightwcu: pre-frame %.2f ms (%d slot(s) drawn; mean %.2f ms over %u)", ms, (int)n_act, D.ms_sum / (f64)D.ms_n, (unsigned)D.ms_n);
}

#ifdef SM_GPU
#define GLSL(...) #__VA_ARGS__ "\n"

// The composite: uv (0,1) top left, q the position in screen heights from the middle (y up), pixel size u_p0.z in the same. Two slots (the scene
// going out and the one coming in), each its wire layers and eye positions; their colours add over the (optional) background.
static const char *const kGLSL =
    "#ifdef VERTEX\n"
    "uniform vec4 u_a;\n"
    "uniform vec4 u_b;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  int i = gl_VertexID == 0 || gl_VertexID == 3 ? 0 : gl_VertexID == 1 ? 1 : gl_VertexID == 2 || gl_VertexID == 4 ? 2 : 3;\n"
    "  vec2 p = i == 0 ? u_a.xy : i == 1 ? u_a.zw : i == 2 ? u_b.xy : u_b.zw;\n"
    "  v_uv = vec2(i == 1 || i == 2 ? 1.0 : 0.0, i >= 2 ? 0.0 : 1.0);\n"
    "  gl_Position = vec4(p, 0.0, 1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_wa;\n"
    "uniform sampler2D u_wb;\n"
    "uniform sampler2D u_fpos;\n"
    "uniform sampler2D u_wa2;\n"
    "uniform sampler2D u_wb2;\n"
    "uniform sampler2D u_fpos2;\n"
    "uniform vec4 u_p0;\n"   // aspect, the clock (seconds), the pixel's size (screen heights), the build-up (0..1)
    "uniform vec4 u_p2;\n"   // the wire's colour, the x-ray share
    "uniform vec4 u_p3;\n"   // the shards', strands', dust's and cracks' strengths
    "uniform vec4 u_p4;\n"   // the outline's strength, the dimming round the fighters, the wire's halo, the background's brightness
    "uniform vec4 u_p5;\n"   // the seed, the orbit's turn so far (radians), the camera's fov (radians), -
    "uniform vec4 u_ca;\n"   // the attacker's wire colour
    "uniform vec4 u_cv;\n"   // the victim's
    // per slot (0: the u_*1 uniforms and u_wa.., 1: u_*2 and u_wa2..): the attacker's and the victim's middles (eye space, w: there); the in/out's
    // clock (seconds; large: none), the sweep's span, a piece's delay and flight (seconds), the direction (1 out); the sweep's ends on the
    // diagonal, the slot on (1), the background on (1)
    "uniform vec4 u_pa1;\n"
    "uniform vec4 u_pv1;\n"
    "uniform vec4 u_w1;\n"
    "uniform vec4 u_s1;\n"
    "uniform vec4 u_pa2;\n"
    "uniform vec4 u_pv2;\n"
    "uniform vec4 u_w2;\n"
    "uniform vec4 u_s2;\n"
    "layout(location = 0) out vec4 o;\n"
    VFX_STRAND_FN
    GLSL(
    float hsh(vec2 p) { vec3 p3 = fract(vec3(p.xyx) * 0.1031); p3 += dot(p3, p3.yzx + 33.33); return fract((p3.x + p3.y) * p3.z); }
    vec2 hsh2(vec2 p) { return vec2(hsh(p), hsh(p + vec2(17.31, 5.77))); }
    mat2 rot(float a) { float c = cos(a), s = sin(a); return mat2(c, s, -s, c); }
    float seg(vec2 p, vec2 a, vec2 b) { vec2 e = b - a, v = p - a; return length(v - e * clamp(dot(v, e) / max(dot(e, e), 1e-9), 0.0, 1.0)); }
    float sdtri(vec2 p, vec2 p0, vec2 p1, vec2 p2) {
      vec2 e0 = p1 - p0, e1 = p2 - p1, e2 = p0 - p2, v0 = p - p0, v1 = p - p1, v2 = p - p2;
      vec2 q0 = v0 - e0 * clamp(dot(v0, e0) / dot(e0, e0), 0.0, 1.0);
      vec2 q1 = v1 - e1 * clamp(dot(v1, e1) / dot(e1, e1), 0.0, 1.0);
      vec2 q2 = v2 - e2 * clamp(dot(v2, e2) / dot(e2, e2), 0.0, 1.0);
      float s = sign(e0.x * e2.y - e0.y * e2.x);
      vec2 d = min(min(vec2(dot(q0, q0), s * (v0.x * e0.y - v0.y * e0.x)), vec2(dot(q1, q1), s * (v1.x * e1.y - v1.y * e1.x))), vec2(dot(q2, q2), s * (v2.x * e2.y - v2.y * e2.x)));
      return -sqrt(d.x) * sign(d.y);
    }
    // The fractured wire: three depths of angular wire shards (a triangle with a crease, a quad with its diagonal, a long sliver), each tumbling about an
    // axis in the screen's plane (its width follows |cos|), drifting slowly, denser and smaller toward the hit (the middle). Returns the line's brightness.
    float shards(vec2 q, float t, float px) {
      float acc = 0.0;
      for (int l = 0; l < 3; l++) {
        float fl = float(l);
        float S = l == 0 ? 4.6 : l == 1 ? 2.9 : 1.9;
        float lb = l == 0 ? 0.20 : l == 1 ? 0.34 : 0.50;
        vec2 off = vec2(fl * 17.3 + u_p5.x, fl * 5.1 + u_p5.x * 0.37);
        vec2 par = vec2(u_p5.y / u_p5.z * (l == 0 ? 0.25 : l == 1 ? 0.45 : 0.70), 0.0);   // (the orbit: a farther layer slides more)
        vec2 p = (q - par) * S + off + vec2(0.05, -0.03 + 0.02 * fl) * (1.0 + fl) * t;
        vec2 id0 = floor(p);
        for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
          vec2 id = id0 + vec2(float(i), float(j)) + fl * 101.0;
          vec2 r = hsh2(id);
          vec2 pos = id - fl * 101.0 + 0.5 + (r - 0.5) * 0.55;
          vec2 qs = (pos - off - vec2(0.05, -0.03 + 0.02 * fl) * (1.0 + fl) * t) / S;
          float dh = length(qs + par);
          float boost = 1.0 + 1.5 * exp(-dh * dh * 4.0);
          if (hsh(id + 3.7) > 0.40 * boost) continue;
          float rad = (0.17 + 0.25 * hsh(id + 3.1)) * (1.0 - 0.3 * exp(-dh * dh * 6.0));
          float ang = 6.2832 * hsh(id + 5.7) + t * (hsh(id + 8.3) - 0.5) * 0.4;
          float tum = mix(0.22, 1.0, abs(cos(t * (0.15 + 0.25 * hsh(id + 9.9)) + 6.2832 * hsh(id + 1.9))));
          mat2 R = rot(ang);
          vec2 lp = p - pos;
          float ty = hsh(id + 11.3);
          float d;
          vec2 a, b, c, e;
          float j0 = hsh(id + 21.0), j1 = hsh(id + 22.0), j2 = hsh(id + 23.0), j3 = hsh(id + 24.0);
          if (ty < 0.5) {
            a = rad * vec2(cos(0.0 + j0 * 0.8), sin(j0 * 0.8)) * (0.7 + 0.3 * j1);
            b = rad * vec2(cos(2.094 + j1 * 0.7), sin(2.094 + j1 * 0.7)) * (0.5 + 0.5 * j2);
            c = rad * vec2(cos(4.19 + j2 * 0.7), sin(4.19 + j2 * 0.7)) * (0.55 + 0.45 * j3);
            a = R * vec2(a.x * tum, a.y), b = R * vec2(b.x * tum, b.y), c = R * vec2(c.x * tum, c.y);
            vec2 mid = 0.5 * (b + c);
            d = min(min(seg(lp, a, b), seg(lp, b, c)), min(seg(lp, c, a), seg(lp, a, mid)));
          } else if (ty < 0.8) {
            a = rad * vec2(cos(0.3 + j0 * 0.5), sin(0.3 + j0 * 0.5)) * (0.7 + 0.3 * j1);
            b = rad * vec2(cos(1.9 + j1 * 0.5), sin(1.9 + j1 * 0.5)) * (0.6 + 0.4 * j2);
            c = rad * vec2(cos(3.4 + j2 * 0.5), sin(3.4 + j2 * 0.5)) * (0.7 + 0.3 * j3);
            e = rad * vec2(cos(4.9 + j3 * 0.5), sin(4.9 + j3 * 0.5)) * (0.6 + 0.4 * j0);
            a = R * vec2(a.x * tum, a.y), b = R * vec2(b.x * tum, b.y), c = R * vec2(c.x * tum, c.y), e = R * vec2(e.x * tum, e.y);
            d = min(min(seg(lp, a, b), seg(lp, b, c)), min(seg(lp, c, e), min(seg(lp, e, a), seg(lp, a, c))));
          } else {
            a = vec2(-1.7 * rad, 0.0), b = vec2(1.6 * rad, rad * 0.16 * (j0 - 0.5)), c = vec2(0.2 * rad * (j1 - 0.5), rad * (0.12 + 0.12 * j2));
            a = R * vec2(a.x * tum, a.y), b = R * vec2(b.x * tum, b.y), c = R * vec2(c.x * tum, c.y);
            d = min(min(seg(lp, a, b), seg(lp, b, c)), seg(lp, c, a));
          }
          float w = 0.5 * px * (1.0 + 0.5 * fl) * S;
          float ln = clamp(1.0 - (d - w) / (px * S), 0.0, 1.0);
          float glint = 0.65 + 0.7 * (1.0 - tum);
          acc += ln * lb * (0.55 + 0.45 * hsh(id + 13.3)) * glint * (1.0 + 0.7 * (boost - 1.0));
        }
      }
      return acc;
    }
    // Cracks from the hit: thin kinked rays in gapped pieces, growing out over the build-up and fading with distance.
    float cracks(vec2 q, float px, float build) {
      float r = length(q), ang = atan(q.y, q.x), acc = 0.0;
      if (r > build * 1.5 || r < 0.015) return 0.0;
      for (int k = 0; k < 13; k++) {
        float fk = float(k) + u_p5.x * 3.7;
        float ak = 6.2832 * (float(k) + 0.7 * hsh(vec2(fk, 1.0))) / 13.0 + 0.05 * sin(r * 6.0 + fk * 3.1) + 0.02 * sin(r * 17.0 + fk);
        float da = ang - ak;
        da = atan(sin(da), cos(da));
        if (abs(da) > 1.0) continue;
        float across = r * sin(da);
        float r0 = 0.03 + 0.12 * hsh(vec2(fk, 2.0)), len = 0.28 + 0.75 * hsh(vec2(fk, 3.0));
        float inside = smoothstep(r0, r0 + 0.02, r) * (1.0 - smoothstep(r0 + len - 0.05, r0 + len, r));
        float gap = step(0.30, hsh(vec2(floor(r * 11.0 + fk * 1.3), fk)));
        float w = 0.5 * px * (1.0 + 0.6 * hsh(vec2(fk, 4.0)));
        float ln = clamp(1.0 - (abs(across) - w) / px, 0.0, 1.0);
        acc += ln * inside * gap * exp(-r * 1.3) * (0.6 + 0.4 * hsh(vec2(fk, 5.0))) * 2.4;
      }
      return acc * smoothstep(build * 1.5, build * 1.5 - 0.15, r);
    }
    // The long strands: seven of the flag's strand (strandfn.h), each along a gently bent line well past the frame, waving slowly.
    vec3 strands(vec2 q, float t, float asp) {
      vec3 col = vec3(0.0);
      for (int k = 0; k < 7; k++) {
        float s = float(k) + 1.0 + u_p5.x * 0.1;
        float r1 = h1(s * 3.1), r2 = h1(s * 5.3 + 1.0), r3 = h1(s * 7.7 + 2.0), r4 = h1(s * 9.1 + 3.0), r5 = h1(s * 11.3 + 4.0), r6 = h1(s * 13.9 + 5.0);
        float th = (r3 - 0.5) * 2.0 * (k % 2 == 0 ? 0.75 : 1.2) + (k % 2 == 0 ? 0.0 : 1.5708);   // (half near horizontal, half steep; each at its own angle)
        vec2 e = vec2(cos(th), sin(th)), n = vec2(-e.y, e.x);
        vec2 C = vec2(mix(-0.45, 0.45, r1) * asp, mix(-0.4, 0.4, r2));
        float L = 2.6;
        vec2 rel = q - vec2(u_p5.y / u_p5.z * 0.5, 0.0) - C;
        float u = dot(rel, e) / L + 0.5, across = dot(rel, n);
        if (u < 0.0 || u > 1.0) continue;
        float bend = 0.20 * (r4 - 0.5) * 2.0 * sin(3.14159 * u + 0.4 * sin(t * 0.11 + s)) + 0.04 * sin(6.2832 * u * (1.0 + r5) + t * 0.13 + s * 2.0);
        float hw = mix(0.030, 0.070, r5);
        float d = (across - bend) / hw;
        if (abs(d) > 1.25) continue;
        vec2 st = strand(u, d, s, t * 0.7, 0.8, 1.2);
        float b = (0.55 * (st.x - 0.75 * st.y) + 0.1875 * st.y) * 1.28 * mix(0.30, 0.55, r6);
        col += mix(vec3(0.36, 0.62, 1.0), vec3(1.0), clamp(st.y, 0.0, 1.0) * 0.2) * b;
      }
      return col;
    }
    // The dust and debris of the hex lab's worn-dusty powder: tiny angular specks (triangle, quad, sliver), three sizes, twinkling and drifting,
    // brighter and denser toward the hit and fading outward.
    float dust(vec2 q, float t, float px) {
      float acc = 0.0;
      for (int l = 0; l < 3; l++) {
        float fl = float(l);
        float S = l == 0 ? 64.0 : l == 1 ? 30.0 : 14.0;
        float pr = l == 0 ? 0.34 : l == 1 ? 0.26 : 0.10;
        float lb = l == 0 ? 0.50 : l == 1 ? 0.75 : 1.0;
        vec2 vel = vec2(0.014, 0.009) * (1.0 + fl * 0.9) * vec2(1.0, l == 1 ? -1.0 : 1.0);
        vec2 par = vec2(u_p5.y / u_p5.z * (l == 0 ? 0.30 : l == 1 ? 0.55 : 0.85), 0.0);
        vec2 sh = q - par + vel * t + vec2(fl * 7.3, fl * 3.1);
        vec2 p = sh * S;
        vec2 id0 = floor(p);
        for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
          vec2 id = id0 + vec2(float(i), float(j)) + fl * 211.0 + u_p5.x;
          vec2 r = hsh2(id);
          vec2 wob = 0.18 * vec2(sin(t * (0.5 + r.x) + 6.28 * r.y), cos(t * (0.4 + r.y) + 6.28 * r.x));
          vec2 pos = id - fl * 211.0 - u_p5.x + 0.5 + (r - 0.5) * 0.6 + wob;
          vec2 qs = pos / S - vel * t - vec2(fl * 7.3, fl * 3.1);
          float dh = length(qs + par);
          float near = exp(-dh * dh * 2.2);
          if (hsh(id + 3.3) > pr * (1.0 + 2.2 * near)) continue;
          float rad = mix(0.09, 0.24, hsh(id + 4.4)) * (l == 2 ? 1.3 : 1.0);
          float ang = 6.2832 * hsh(id + 5.5) + t * (hsh(id + 6.6) - 0.5) * 0.5;
          mat2 R = rot(ang);
          vec2 lp = p - pos;
          float ty = hsh(id + 7.7);
          float j0 = hsh(id + 31.0), j1 = hsh(id + 32.0), j2 = hsh(id + 33.0), j3 = hsh(id + 34.0);
          float sd;
          if (ty < 0.45) {
            vec2 a = R * (rad * vec2(cos(j0 * 1.2), sin(j0 * 1.2))), b = R * (rad * (0.5 + 0.5 * j1) * vec2(cos(2.2 + j1), sin(2.2 + j1))), c = R * (rad * (0.5 + 0.5 * j2) * vec2(cos(4.1 + j2), sin(4.1 + j2)));
            sd = sdtri(lp, a, b, c);
          } else if (ty < 0.75) {
            vec2 a = R * (rad * vec2(cos(0.2 + j0 * 0.6), sin(0.2 + j0 * 0.6))), b = R * (rad * (0.6 + 0.4 * j1) * vec2(cos(1.8 + j1 * 0.6), sin(1.8 + j1 * 0.6)));
            vec2 c = R * (rad * (0.6 + 0.4 * j2) * vec2(cos(3.3 + j2 * 0.6), sin(3.3 + j2 * 0.6))), d = R * (rad * (0.5 + 0.5 * j3) * vec2(cos(4.8 + j3 * 0.6), sin(4.8 + j3 * 0.6)));
            sd = min(sdtri(lp, a, b, c), sdtri(lp, a, c, d));
          } else {
            vec2 a = R * vec2(-1.8 * rad, 0.0), b = R * vec2(1.7 * rad, 0.12 * rad * (j0 - 0.5)), c = R * vec2(0.3 * rad * (j1 - 0.5), 0.22 * rad * (0.4 + j2));
            sd = sdtri(lp, a, b, c);
          }
          float cover = clamp(0.5 - sd / (px * S) * 1.0, 0.0, 1.0);
          float tw = 0.30 + 0.70 * pow(0.5 + 0.5 * sin(t * (1.3 + 3.0 * hsh(id + 8.8)) + 6.2832 * hsh(id + 9.9)), 2.0);
          float fall = mix(0.30, 1.0, near);
          acc += cover * lb * tw * fall * (0.5 + 0.5 * hsh(id + 1.1));
        }
      }
      return acc;
    }
    float mk(sampler2D f, vec2 t) {
      if (t.x < 0.0 || t.x > 1.0 || t.y < 0.0 || t.y > 1.0) return 0.0;
      return texture(f, t).a > 0.5 ? 1.0 : 0.0;
    }
    float wmask(vec4 w) { return w.g > 0.99 && w.b < 0.01 ? w.r : 0.0; }
    // A slot's fighters: the wire (two tints by which middle the surface is nearer), its halo, the outline and the depth contours (coming in
    // behind the pieces on the sweep, or going out ahead of them).
    vec3 slot(sampler2D wa, sampler2D wb, sampler2D fpos, vec4 pa, vec4 pv, vec4 wi, vec4 si, vec2 tx, float asp) {
      vec4 ta = texture(wa, v_uv), tb = texture(wb, v_uv);
      float wc = clamp(max(wmask(ta), wmask(tb) * u_p2.w), 0.0, 1.0);
      float g = 0.0;
      for (int i = 0; i < 8; i++) {
        float a = float(i) * 0.7854;
        g += wmask(texture(wa, v_uv + vec2(cos(a), sin(a)) * tx * 3.5)) + wmask(texture(wa, v_uv + vec2(cos(a + 0.4), sin(a + 0.4)) * tx * 8.0)) * 0.6;
      }
      g /= 12.8;
      vec3 wcol = u_p2.rgb;
      if (pa.w > 0.5 && pv.w > 0.5) {
        vec4 fq = texture(fpos, v_uv);
        if (fq.a > 0.5) { float da = length(fq.xyz - pa.xyz), dv = length(fq.xyz - pv.xyz); wcol = mix(u_ca.rgb, u_cv.rgb, clamp(0.5 + 1.6 * (da - dv) / (da + dv + 1e-3), 0.0, 1.0)); }
        else wcol = u_cv.rgb;   // (a shed piece: the victim's, and not in the position layer)
      }
      vec3 wire = mix(wcol, vec3(1.0), 0.30 * wc) * wc * 1.05 + wcol * g * u_p4.z * 0.6;
      float m0 = mk(fpos, v_uv);
      float edge = 0.0;
      if (m0 > 0.5) {
        vec4 fp = texture(fpos, v_uv);
        vec2 e1 = tx * 1.4;
        float mn = min(min(mk(fpos, v_uv + vec2(e1.x, 0.0)), mk(fpos, v_uv - vec2(e1.x, 0.0))), min(mk(fpos, v_uv + vec2(0.0, e1.y)), mk(fpos, v_uv - vec2(0.0, e1.y))));
        edge = 1.0 - mn;
        float dz = 0.0;
        vec4 s1 = texture(fpos, v_uv + vec2(e1.x, 0.0)), s2 = texture(fpos, v_uv - vec2(e1.x, 0.0)), s3 = texture(fpos, v_uv + vec2(0.0, e1.y)), s4 = texture(fpos, v_uv - vec2(0.0, e1.y));
        if (s1.a > 0.5) dz = max(dz, abs(s1.z - fp.z));
        if (s2.a > 0.5) dz = max(dz, abs(s2.z - fp.z));
        if (s3.a > 0.5) dz = max(dz, abs(s3.z - fp.z));
        if (s4.a > 0.5) dz = max(dz, abs(s4.z - fp.z));
        edge = max(edge, 0.7 * smoothstep(0.03 * abs(fp.z), 0.07 * abs(fp.z), dz));
      }
      float sw = clamp(((v_uv.x * asp + 1.0 - v_uv.y) / (asp + 1.0) - si.x) / max(si.y - si.x, 1e-3), 0.0, 1.0);
      float ef = wi.w > 0.5 ? 1.0 - smoothstep(0.0, 1.0, (wi.x - sw * wi.y) / max(0.5 * wi.z, 1e-3))
                            : smoothstep(0.0, 1.0, (wi.x - sw * wi.y - 0.5 * wi.z) / max(0.5 * wi.z, 1e-3));
      return wire + vec3(0.78, 0.92, 1.0) * edge * ef * u_p4.x;
    }
    void main() {
      float asp = u_p0.x, t = u_p0.y, px = u_p0.z, build = u_p0.w;
      vec2 q = (v_uv - 0.5) * vec2(asp, 1.0);
      vec2 tx = vec2(px / asp, px);
      // the background (off by default: black behind the fighters; SM_WCU_BG=1), dimmed round the fighters of either slot
      vec3 bg = vec3(0.0);
      if (u_s1.w > 0.5) {
        float dil = max(mk(u_fpos, v_uv) * u_s1.z, mk(u_fpos2, v_uv) * u_s2.z);
        for (int i = 0; i < 12; i++) {
          float a = float(i) * 0.5236 + 0.2;
          vec2 o1 = vec2(cos(a), sin(a)) * 0.012 / vec2(asp, 1.0), o2 = vec2(cos(a + 0.26), sin(a + 0.26)) * 0.03 / vec2(asp, 1.0);
          dil += 0.5 * max(mk(u_fpos, v_uv + o1) * u_s1.z, mk(u_fpos2, v_uv + o1) * u_s2.z) + 0.5 * max(mk(u_fpos, v_uv + o2) * u_s1.z, mk(u_fpos2, v_uv + o2) * u_s2.z);
        }
        dil = clamp(dil / 7.0, 0.0, 1.0);
        float sh = shards(q, t, px) * u_p3.x + cracks(q, px, build) * u_p3.w * 1.4;
        bg += vec3(0.30, 0.52, 0.90) * sh;
        bg += strands(q, t, asp) * u_p3.y;
        float du = dust(q, t, px) * u_p3.z;
        bg += mix(vec3(0.45, 0.68, 1.0), vec3(0.85, 0.93, 1.0), 0.35) * du * 0.8;
        float vig = 1.0 - 0.45 * dot(q / vec2(asp * 0.5, 0.5), q / vec2(asp * 0.5, 0.5)) * 0.5;
        bg *= vig * u_p4.w * (1.0 - u_p4.y * dil) * smoothstep(0.0, 1.0, build);
        bg += vec3(0.010, 0.016, 0.034) * (1.0 - 0.5 * length(q));
      }
      vec3 col = bg;
      if (u_s1.z > 0.5) col += slot(u_wa, u_wb, u_fpos, u_pa1, u_pv1, u_w1, u_s1, tx, asp);
      if (u_s2.z > 0.5) col += slot(u_wa2, u_wb2, u_fpos2, u_pa2, u_pv2, u_w2, u_s2, tx, asp);
      o = vec4(clamp(col, 0.0, 1.0), 1.0);
    }
    )
    "#endif\n";

static struct { bool tried, ready; CgProg prog; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried) return false;
    G.tried = true;
    if (!cg_dev() || !cg_init() || !cg_compile(&G.prog, kGLSL, false, NULL, "night wire close-up")) {
        SDL_Log("nightwcu: the composite didn't build");
        return false;
    }
    cg_warm(&G.prog, CG_OPAQUE, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.prog, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}
#endif

void nightwcu_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)c, (void)fb_w;
#ifdef SM_GPU
    if (!D.drew || !gpu_init()) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    const f32 x0 = -1.0F, x1 = 1.0F, y0 = xform[1] < 0.0F ? 1.0F : -1.0F, y1 = -y0;   // (the whole window: its command is the window's, results_night_wide)
    const f32 qa[4] = { x0, y0, x1, y0 }, qb[4] = { x1, y1, x0, y1 };
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const Cfg k = cfg();
    const f32 oh = (f32)(fb_h ? fb_h : WCU_H);
    const f32 build = SDL_clamp(D.tsec / 0.9F, 0.0F, 1.0F);
    const Slot *s0 = D.sl[0].drew ? &D.sl[0] : &D.sl[1], *s1 = D.sl[0].drew && D.sl[1].drew ? &D.sl[1] : NULL;
    const f32 p0[4] = { D.aspect, D.tsec, 1.0F / oh, build };
    const f32 p2[4] = { k.wire_rgb[0], k.wire_rgb[1], k.wire_rgb[2], SDL_clamp(k.xray, 0.0F, 1.0F) };
    const f32 p3[4] = { k.shards, k.strands, k.dust, k.cracks };
    const f32 p4[4] = { k.edge, k.dim, k.glow, k.bg };
    const f32 p5[4] = { (f32)(P.seed & 255u) * 0.137F, s0->yawd, WCU_FOVY_RAD, 0 };
    const f32 in_fly = k.in_t * k.in_fly, in_jit = k.in_t * k.in_jit, span = fmaxf(k.in_t - in_fly - in_jit, 0.0F);
    cg_set(&u, &G.prog, "u_a", qa, 16), cg_set(&u, &G.prog, "u_b", qb, 16);
    cg_set(&u, &G.prog, "u_p0", p0, 16), cg_set(&u, &G.prog, "u_p2", p2, 16), cg_set(&u, &G.prog, "u_p3", p3, 16), cg_set(&u, &G.prog, "u_p4", p4, 16), cg_set(&u, &G.prog, "u_p5", p5, 16);
    const f32 ca[4] = { k.tint_a[0], k.tint_a[1], k.tint_a[2], 0 }, cv[4] = { k.tint_v[0], k.tint_v[1], k.tint_v[2], 0 };
    cg_set(&u, &G.prog, "u_ca", ca, 16), cg_set(&u, &G.prog, "u_cv", cv, 16);
    const Slot *ss[2] = { s0, s1 };
    static const char *const kPa[2] = { "u_pa1", "u_pa2" }, *const kPv[2] = { "u_pv1", "u_pv2" }, *const kW[2] = { "u_w1", "u_w2" }, *const kS[2] = { "u_s1", "u_s2" };
    for (s32 i = 0; i < 2; i++) {
        const Slot *sl = ss[i] ? ss[i] : s0;
        const f32 w4[4] = { sl->wclock, span, in_fly + in_jit, sl->wdir };
        const f32 s4[4] = { sl->sweep[0], sl->sweep[1], ss[i] ? 1.0F : 0.0F, k.bgon };
        cg_set(&u, &G.prog, kPa[i], sl->pa, 16), cg_set(&u, &G.prog, kPv[i], sl->pv, 16), cg_set(&u, &G.prog, kW[i], w4, 16), cg_set(&u, &G.prog, kS[i], s4, 16);
    }
    const Slot *t1 = s1 ? s1 : s0;
    CgTex t[6] = {
        { "u_wa", (SDL_GPUTexture *)mesh_target_native(s0->wa), false, false },
        { "u_wb", (SDL_GPUTexture *)mesh_target_native(s0->wb), false, false },
        { "u_fpos", (SDL_GPUTexture *)mesh_target_native(s0->fpos), false, false },
        { "u_wa2", (SDL_GPUTexture *)mesh_target_native(t1->wa), false, false },
        { "u_wb2", (SDL_GPUTexture *)mesh_target_native(t1->wb), false, false },
        { "u_fpos2", (SDL_GPUTexture *)mesh_target_native(t1->fpos), false, false },
    };
    cg_draw(&G.prog, cg_pipeline(&G.prog, CG_OPAQUE, cf, df, false), &u, t, 6, NULL, 6);
#else
    (void)xform, (void)fb_h;
#endif
}

void nightwcu_shutdown(void)
{
    for (s32 i = 0; i < WCU_SLOTS; i++) {
        Slot *sl = &D.sl[i];
        slot_free_targets(sl);
        mesh_target_destroy(sl->anc), mesh_target_destroy(sl->sanc), mesh_target_destroy(sl->trt), mesh_target_destroy(sl->trd);
        free(sl->cur), free(sl->prv), free(sl->det), free(sl->trtex);
    }
    memset(&D, 0, sizeof D);
    free(P.cand), free(P.scratch);
    memset(&P, 0, sizeof P);
#ifdef SM_GPU
    if (G.ready) cg_destroy(&G.prog);
    memset(&G, 0, sizeof G);
#endif
}
