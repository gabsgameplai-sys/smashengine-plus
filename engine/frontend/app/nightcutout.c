// nightcutout.c — see nightcutout.h. The cutout variation: a few frozen moments of the match (the scenes' windows, nightscene_window: each hit's
// impact, a KO's launch a little after it; else the match's last seconds), each shown for `hold` results ticks and cut between. A still is the
// match log's Sim at its tick (nightrec_sim_at) drawn from a camera of its own (a preset picked from the session's seed: low hero, high, dutch
// wide, close on the victim, ...) twice into targets: the stage alone as it normally looks (models_draw_scene_world, which 1: no fighters) and the
// fighters alone as eye positions (MESH_CAPTURE_POSITION, which 2). The screen's command composites them: the stage unchanged, the fighters
// laid over it as paper cutouts (a flat colour a player, found from each pixel's nearest body centre; grain and fibres; banded layer shading
// from the position buffer's normals; a white cut border, a drop shadow). The camera's roll (the dutch tilt) is the composite's rotation.
#include "nightcutout.h"
#include "nightbeat.h"
#include "nightex.h"
#include "nightrec.h"
#include "nightscene.h"
#include "nightvar.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "camera.h"
#include "mesh.h"
#include "sm_assets.h"
#include "sm_player.h"
#include "rm_png.h"
#ifdef SM_GPU
#include "cssgpu.h"
#endif

#define NCT_W 1440u
#define NCT_H 1080u
#define NCT_MAX 8
#define NCT_FLASH 4.0F   // results ticks the cut's white flash lasts
#define NCT_FOVY 40.0F

static NctConfig s_cfg;
static bool s_cfg_init;

void nightcutout_defaults(NctConfig *c)
{
    memset(c, 0, sizeof *c);
    c->count = 6, c->hold = 150, c->pal = NCT_PAL_PORT;
    c->border = 7.0F, c->shadow = 0.6F, c->grain = 0.8F, c->dutch = 11.0F, c->boil = 1.2F, c->shade = 0.8F;
}

NctConfig *nightcutout_config(void)
{
    if (!s_cfg_init) s_cfg_init = true, nightcutout_defaults(&s_cfg);
    return &s_cfg;
}

typedef struct Still { u32 tick; s32 a, v; bool launch; } Still;   // the World tick; the attacker and victim ports (-1: the fighters all)

typedef struct Preset { f32 yaw, tilt, roll, zoom; s32 focus; const char *name; } Preset;   // focus: 0 the pair's middle, 1 the attacker, 2 the victim
static const Preset kPreset[] = {
    { 22.0F, 18.0F, 0.0F, 0.80F, 1, "low hero" },
    { -28.0F, -28.0F, 0.0F, 1.10F, 0, "high" },
    { 38.0F, 6.0F, 1.0F, 1.25F, 0, "dutch wide" },
    { -15.0F, 10.0F, -0.8F, 0.70F, 2, "close on the victim" },
    { 0.0F, 0.0F, 0.0F, 1.0F, 0, "side on" },
    { 12.0F, 30.0F, -0.6F, 1.0F, 0, "worm's eye" },
};
#define NPRESET ((s32)(sizeof kPreset / sizeof kPreset[0]))

static struct {
    Still st[NCT_MAX];
    s32 n;
    u32 match, seed;
    s32 np;   // the scenes planned when the stills were
    bool planned;
    Sim *cur;
    s32 cur_idx;
    MeshTarget *stage, *spos, *fpos;
    bool drew;
    // the still on show: the composite's inputs
    f32 inv[16], pc[SESSION_MAX_PLAYERS][4];
    f32 roll, flash;
    f32 jit[2];
    f32 hash;
    s32 logged_idx;
    u32 logged_match;
} D = { .cur_idx = -1, .logged_idx = -1 };

bool nightcutout_showing(void) { return D.drew; }
void nightcutout_restart(void) { D.planned = false; }

// The cuts. One place: a beat sync (nightbeat) can snap these to the music's beats.
u32 nightcutout_cut_start(s32 i) { nightcutout_config(); return (u32)(i < 0 ? 0 : i) * (u32)(s_cfg.hold > 30 ? s_cfg.hold : 30); }

static u32 mix32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}

// A body's middle (the stage's units); false: none, or past the blast lines.
static bool body3(const World *w, s32 port, f32 out[3])
{
    if (nightrec_is_enemy(port)) return nightrec_enemy_body(w, port, out);   // (a Subspace enemy: nightrec_hits_all's refs)
    const Entity *e = port >= 0 && port < SESSION_MAX_PLAYERS ? player_active_c(w, port) : NULL;
    const MatchAssets *as = world_assets(w);
    if (!e || !as || !as->stage_game) return false;
    const f32 kst = sm_game_scale(as, as->stage_game, w->rules.xg_size);
    const f32 k = sm_game_scale(as, e->game, w->rules.xg_size) / (kst > 0.0F ? kst : 1.0F);
    out[0] = e->posture.pos.x * k, out[1] = (e->posture.pos.y + 0.5F * (e->coll.diamond.top + e->coll.diamond.bottom)) * k, out[2] = e->posture.pos.z * k;
    const StageRect *b = &as->stage.blast;
    return b->right > b->left ? out[0] > b->left && out[0] < b->right && out[1] > b->bottom && out[1] < b->top : true;
}

bool nightcutout_body(const World *w, s32 port, f32 out[3]) { return body3(w, port, out); }

static void mat4_inverse_rigid(const f32 m[16], f32 o[16])
{
    // a view matrix (rotation + translation, column-major): its inverse is the transposed rotation and -R^T t
    for (int c = 0; c < 3; c++)
        for (int r = 0; r < 3; r++) o[c * 4 + r] = m[r * 4 + c];
    o[3] = o[7] = o[11] = 0.0F, o[15] = 1.0F;
    const f32 tx = m[12], ty = m[13], tz = m[14];
    o[12] = -(o[0] * tx + o[4] * ty + o[8] * tz);
    o[13] = -(o[1] * tx + o[5] * ty + o[9] * tz);
    o[14] = -(o[2] * tx + o[6] * ty + o[10] * tz);
}

static int cmp_still(const void *a, const void *b)
{
    const Still *x = a, *y = b;
    return x->tick < y->tick ? -1 : x->tick > y->tick;
}

// The moments: each scene window's hit (its impact), a KO's launch 22 ticks after; else the match's last seconds. In tick order, at most NS_MAX_SCENES * 3 + 4.
static s32 moments(const FSession *s, Still *all, s32 cap)
{
    const u32 t0 = nightrec_t0(), last = t0 + (nightrec_len() ? nightrec_len() - 1u : 0u);
    s32 n = 0;
    const s32 np = nightscene_planned();
    for (s32 i = 0; i < np && n + 2 <= cap; i++) {
        NsWindow w;
        if (!nightscene_window(i, &w)) continue;
        all[n++] = (Still){ w.hit, w.attacker, w.victim, false };
        if (w.kill) all[n++] = (Still){ w.hit + 22u, w.attacker, w.victim, true };
    }
    if (!n) {
        const u32 dec = s->st.kills.decided_tick && s->st.kills.decided_tick < last ? s->st.kills.decided_tick : last;
        for (s32 k = 3; k >= 1; k--) all[n++] = (Still){ dec > (u32)k * 70u + t0 ? dec - (u32)k * 70u : t0, -1, -1, false };
    }
    for (s32 i = 0; i < n; i++) all[i].tick = SDL_clamp(all[i].tick, t0, last);
    qsort(all, (size_t)n, sizeof all[0], cmp_still);
    return n;
}

static void plan(const FSession *s)
{
    D.n = 0, D.np = nightscene_ready();
    Still all[3 * NS_MAX_SCENES + 4];
    s32 n = moments(s, all, 3 * NS_MAX_SCENES);
    // the best `count`: when there are too many, drop from the middle out (the opening hit and the deciding KO stay)
    s32 keep = SDL_clamp(s_cfg.count, 1, NCT_MAX);
    while (n > keep) {
        memmove(&all[n / 2], &all[n / 2 + 1], sizeof all[0] * (size_t)(n - n / 2 - 1));
        n--;
    }
    memcpy(D.st, all, sizeof all[0] * (size_t)n);
    D.n = n;
    SDL_Log("nightcutout: %d still(s) planned from %d scene window(s)", (int)n, (int)D.np);
    D.planned = true, D.cur_idx = -1, D.match = s->st.match_count, D.seed = s->st.seed;
}

// Still i's camera (the stage's units) and roll (radians). The preset: from the session's seed, never the one before it.
static s32 preset_for(s32 i)
{
    s32 p = (s32)(mix32(D.seed * 0x9E3779B1u ^ mix32(D.match + 3u) ^ mix32((u32)i * 0x27D4EB2Fu + 17u)) % (u32)NPRESET);
    if (i > 0 && p == preset_for(i - 1)) p = (p + 1) % NPRESET;
    return p;
}

// The camera for a moment (`st`) under a preset: `h` the hash its yaw's and roll's signs come from, `aspect` the frame's, `tight` the framing's scale (1 the
// stills'; less: nearer), `yaw_add` degrees and `dist_mul` the slow drift of a close-up that moves; `focus` the point looked at.
static void camera_core(const World *w, const Still *st, const Preset *pr, u32 h, f32 aspect, f32 tight, f32 yaw_add, f32 dist_mul, CameraPersp *cam, f32 *roll_out, f32 focus[3])
{
    const MatchAssets *as = world_assets(w);
    const f32 kst = as && as->stage_game ? sm_game_scale(as, as->stage_game, w->rules.xg_size) : 1.0F;
    // the players' bodies, then a Subspace enemy attacker's and victim's (nightrec.h refs: the wire close-up's hits with enemies) in the two slots after them
    enum { NB = SESSION_MAX_PLAYERS + 2 };
    f32 c[NB][3];
    bool has[NB], sel[NB];
    f32 mid[3] = { 0, 0, 0 }, wmid = 0.0F;
    for (s32 p = 0; p < NB; p++) {
        const s32 who = p < SESSION_MAX_PLAYERS ? p : p == SESSION_MAX_PLAYERS ? st->a : st->v;
        has[p] = (p < SESSION_MAX_PLAYERS || nightrec_is_enemy(who)) && body3(w, who, c[p]);
        sel[p] = has[p] && (p >= SESSION_MAX_PLAYERS || st->a < 0 || p == st->a || p == st->v);
        if (sel[p]) {
            for (int k = 0; k < 3; k++) mid[k] += c[p][k];
            wmid += 1.0F;
        }
    }
    if (wmid <= 0.0F) memset(mid, 0, sizeof mid), wmid = 1.0F;
    for (int k = 0; k < 3; k++) mid[k] /= wmid;
    f32 xmin = 1e9F, xmax = -1e9F, ymin = 1e9F, ymax = -1e9F;   // the reach of the pair
    for (s32 p = 0; p < NB; p++)
        if (sel[p]) xmin = fminf(xmin, c[p][0]), xmax = fmaxf(xmax, c[p][0]), ymin = fminf(ymin, c[p][1]), ymax = fmaxf(ymax, c[p][1]);
    const f32 sep = xmax > xmin ? (xmax - xmin) * kst : 0.0F;
    const f32 dy = ymax > ymin ? (ymax - ymin) * kst : 0.0F;
    f32 at[3] = { mid[0], mid[1], mid[2] };
    s32 fp = pr->focus == 1 ? st->a : pr->focus == 2 ? st->v : -1;
    if (nightrec_is_enemy(fp)) fp = pr->focus == 1 ? SESSION_MAX_PLAYERS : SESSION_MAX_PLAYERS + 1;
    if (fp >= 0 && fp < NB && has[fp]) memcpy(at, c[fp], sizeof at);
    const f32 sgn = h & 1u ? 1.0F : -1.0F, sgn2 = h & 2u ? 1.0F : -1.0F;
    const f32 d2r = 0.017453292519943295F;
    const f32 yaw = (pr->yaw * (pr->yaw == 0.0F ? 0.0F : sgn) + yaw_add) * d2r, el = -pr->tilt * d2r;
    const f32 roll = s_cfg.dutch * pr->roll * (pr->roll == 0.0F ? 0.0F : sgn2);   // (the preset's share of the largest roll, degrees)
    const f32 rz = cosf(fabsf(roll) * d2r) + sinf(fabsf(roll) * d2r) * aspect;   // the roll's crop
    const f32 hh = tight * pr->zoom * rz * fmaxf(fmaxf(14.0F, (0.5F * sep + 17.0F) / aspect), 0.5F * dy + 13.0F);   // half the frame's height, canonical units
    const f32 dist = dist_mul * hh / tanf(0.5F * NCT_FOVY * d2r) / (kst > 0.0F ? kst : 1.0F);
    cam->at = (Vec3){ at[0], at[1], at[2] };
    cam->eye = (Vec3){ at[0] + dist * sinf(yaw) * cosf(el), at[1] + dist * sinf(el), at[2] + dist * cosf(yaw) * cosf(el) };
    // never below the floor the fighters stand on (the lowest body's feet, about): a low angle looks along it, not up through the stage
    f32 lo = 1e9F;
    for (s32 p = 0; p < NB; p++)
        if (has[p]) lo = fminf(lo, c[p][1]);
    if (lo < 1e8F) cam->eye.y = fmaxf(cam->eye.y, lo - 5.5F / (kst > 0.0F ? kst : 1.0F) + 2.5F / (kst > 0.0F ? kst : 1.0F));
    cam->fovy_deg = NCT_FOVY;
    if (getenv("SM_CT_TRACE")) SDL_Log("nightcutout: kst %.3f sep %.1f hh %.1f dist %.1f at (%.1f %.1f %.1f) eye (%.1f %.1f %.1f)", (double)kst, (double)sep, (double)hh, (double)dist, (double)at[0], (double)at[1], (double)at[2], (double)cam->eye.x, (double)cam->eye.y, (double)cam->eye.z);
    *roll_out = roll * d2r;
    focus[0] = at[0], focus[1] = at[1], focus[2] = at[2];
}

static void camera(s32 i, const World *w, CameraPersp *cam, f32 *roll_out, const Preset **pr_out)
{
    const Still *st = &D.st[i];
    const Preset *pr = &kPreset[st->launch ? 3 : preset_for(i)];   // (a KO's launch: close on the victim)
    f32 focus[3];
    camera_core(w, st, pr, mix32(D.seed ^ mix32(D.match * 7u + (u32)i * 131u + 9u)), (f32)NCT_W / (f32)NCT_H, 1.0F, 0.0F, 1.0F, cam, roll_out, focus);
    *pr_out = pr;
}

// The close-up's camera (nightwcu.c): the hit's two fighters filled into a frame of `aspect`; the preset's yaw (its sign from the session's seed) and tilt in
// degrees, `tight` < 1 nearer than the stills'. `focus`: the point looked at (the pair's middle, the stage's units).
void nightcutout_closeup_camera(const World *w, const NctHit *hit, const FSession *s, f32 aspect, f32 yaw_deg, f32 tilt_deg, f32 tight, f32 yaw_add, f32 dist_mul, CameraPersp *cam, f32 focus[3])
{
    const Still st = { hit->tick, hit->attacker, hit->victim, false };
    const Preset pr = { yaw_deg, tilt_deg, 0.0F, 1.0F, 0, "close-up" };
    f32 roll;
    camera_core(w, &st, &pr, mix32(s->st.seed ^ mix32(s->st.match_count * 7u + 29u)), aspect, tight, yaw_add, dist_mul, cam, &roll, focus);
}

void nightcutout_pre_frame(Models *m, const FSession *s)
{
    D.drew = false;
    nightcutout_config();
    if (!m || !s || s->st.phase != SESSION_RESULTS || !session_night(&s->st) || !nightrec_ready(s) || nightvar_pick(s) != NV_CUTOUT) return;
    if (!D.planned || D.match != s->st.match_count || D.seed != s->st.seed || D.np != nightscene_ready()) plan(s);
    if (!D.n) return;
    const MatchAssets *as = nightrec_assets();
    if (!as || as != fsession_match_assets(s)) return;
    // the still on show: the cuts' times, looping
    const u32 total = nightcutout_cut_start(D.n);
    f32 dur[16];
    const s32 nd = D.n < 16 ? D.n : 16;
    for (s32 i = 0; i < nd; i++) dur[i] = (f32)(nightcutout_cut_start(i + 1) - nightcutout_cut_start(i));
    const u32 x = (u32)nightbeat_warp(NB_KEY_WINDOWS, (f32)s->st.timer, dur, nd) % (total ? total : 1u);   // (the cuts on the jingle's cue beats: nightbeat.h)
    s32 idx = 0;
    while (idx + 1 < D.n && x >= nightcutout_cut_start(idx + 1)) idx++;
    const u32 into = x - nightcutout_cut_start(idx);
    if (!D.cur) D.cur = calloc(1, sizeof(Sim));
    if (!D.cur) return;
    if (D.cur_idx != idx || D.logged_match != s->st.match_count) {
        if (!nightrec_sim_at(D.cur, D.st[idx].tick)) return;
        D.cur_idx = idx;
    }
    if (!D.stage) D.stage = mesh_target_create(NCT_W, NCT_H);
    if (!D.fpos) D.fpos = mesh_target_create_float(NCT_W, NCT_H);
    if (!D.spos) D.spos = mesh_target_create_float(NCT_W, NCT_H);
    if (!D.stage || !D.spos || !D.fpos) return;
    CameraPersp cam = { 0 };
    const Preset *pr;
    camera(idx, &D.cur->world, &cam, &D.roll, &pr);
    const f32 aspect = (f32)NCT_W / (f32)NCT_H;
    f32 view[16], proj[16], vp[16];
    camera_persp_matrices(&cam, aspect, 1.0F, view, proj, vp);
    mat4_inverse_rigid(view, D.inv);
    memset(D.pc, 0, sizeof D.pc);
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        f32 c[3];
        if (body3(&D.cur->world, p, c)) D.pc[p][0] = c[0], D.pc[p][1] = c[1], D.pc[p][2] = c[2], D.pc[p][3] = 1.0F;
    }
    mesh_target_begin(D.stage, 0.0F, 0.0F, 0.0F);
    const bool drew = models_draw_scene_world(m, s, &D.cur->world, NULL, 1.0F, &cam, aspect, NCT_W, NCT_H, 1);
    mesh_target_end(D.stage);
    // the fighters' mask: the stage's eye positions and the "fighters alone" pass's (which still draws the stage); a fighter is where the second is nearer
    mesh_target_begin(D.spos, 0.0F, 0.0F, 0.0F);
    mesh_set_capture(MESH_CAPTURE_POSITION);
    models_draw_scene_world(m, s, &D.cur->world, NULL, 1.0F, &cam, aspect, NCT_W, NCT_H, 1);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(D.spos);
    mesh_target_begin(D.fpos, 0.0F, 0.0F, 0.0F);
    mesh_set_capture(MESH_CAPTURE_POSITION);
    models_draw_scene_world(m, s, &D.cur->world, NULL, 1.0F, &cam, aspect, NCT_W, NCT_H, 2);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(D.fpos);
    static bool dumped;
    if (getenv("SM_CT_DUMP") && !dumped && s->st.timer >= (u32)atoi(getenv("SM_CT_DUMP")) && (dumped = true)) {   // dev: the fighters' target as a PNG (alpha, depth) at that results tick
        f32 *px = malloc((size_t)NCT_W * NCT_H * 16);
        u8 *png = malloc((size_t)NCT_W * NCT_H * 4);
        if (px && png && mesh_target_read(D.fpos, px)) {
            for (u32 y = 0; y < NCT_H; y++)
                for (u32 x = 0; x < NCT_W; x++) {
                    const f32 *q = &px[((size_t)(NCT_H - 1 - y) * NCT_W + x) * 4];
                    u8 *o = &png[((size_t)y * NCT_W + x) * 4];
                    o[0] = q[3] > 0.5F ? 255 : 0, o[1] = q[2] < -0.5F ? 255 : 0, o[2] = (u8)SDL_clamp(-q[2] * 3.0F, 0.0F, 255.0F), o[3] = 255;
                }
            const char *dir = getenv("SM_CT_DUMP_DIR");
            char fn[600];
            snprintf(fn, sizeof fn, "%s/ct_fpos_%u.png", dir ? dir : ".", (unsigned)s->st.timer);
            rm_write_png(fn, png, NCT_W, NCT_H);
            SDL_Log("nightcutout: dumped %s", fn);
        }
        free(px), free(png);
    }
    if (!drew) return;
    D.drew = true;
    // the cut's flash, the cut edge's stop-motion wobble (a new offset every 6 ticks)
    D.flash = (f32)into < NCT_FLASH ? 0.7F * (1.0F - (f32)into / NCT_FLASH) : 0.0F;
    const u32 hj = mix32(D.seed ^ (u32)idx * 0x9E3779B1u ^ mix32(into / 6u + 5u));
    D.jit[0] = s_cfg.boil * ((f32)(hj & 255u) / 127.5F - 1.0F), D.jit[1] = s_cfg.boil * ((f32)((hj >> 8) & 255u) / 127.5F - 1.0F);
    D.hash = (f32)(mix32(D.seed + (u32)idx * 77u) & 1023u);
    if (D.logged_idx != idx || D.logged_match != s->st.match_count) {
        D.logged_idx = idx, D.logged_match = s->st.match_count;
        SDL_Log("nightcutout: still %d/%d at World tick %u (P%d on P%d), %s, roll %.1f deg", (int)idx + 1, (int)D.n, (unsigned)D.st[idx].tick, D.st[idx].a + 1,
                D.st[idx].v + 1, pr->name, (double)(D.roll * 57.29578F));
    }
}

#ifdef SM_GPU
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
    "uniform sampler2D u_stage;\n"
    "uniform sampler2D u_fpos;\n"
    "uniform sampler2D u_spos;\n"
    "uniform mat4 u_inv;\n"
    "uniform vec4 u_pc[8];\n"    // the bodies' centres (world), w: there
    "uniform vec4 u_pal[8];\n"   // the paper colours
    "uniform vec4 u_k0;\n"       // border (target pixels), shadow, grain, shade
    "uniform vec4 u_k1;\n"       // roll cos, sin, crop zoom, aspect
    "uniform vec4 u_k2;\n"       // target texel x, y, near, flash
    "uniform vec4 u_k3;\n"       // wobble x, y (target pixels), seed, output height / 720
    "layout(location = 0) out vec4 o;\n"
    "float hash(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }\n"
    "float vnoise(vec2 p) {\n"
    "  vec2 i = floor(p), f = fract(p);\n"
    "  f = f * f * (3.0 - 2.0 * f);\n"
    "  return mix(mix(hash(i), hash(i + vec2(1.0, 0.0)), f.x), mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), f.x), f.y);\n"
    "}\n"
    "vec2 tx;\n"
    "float M(vec2 t) {\n"   // the fighters' mask (a texel)
    "  if (t.x < 0.0 || t.x > 1.0 || t.y < 0.0 || t.y > 1.0) return 0.0;\n"
    "  vec4 f = texture(u_fpos, t), g = texture(u_spos, t);\n"
    "  return f.a > 0.5 && f.z < -u_k2.z && (g.a < 0.5 || g.z >= -u_k2.z || f.z > g.z + 0.0015 * abs(g.z) + 0.02) ? 1.0 : 0.0;\n"
    "}\n"
    "float cov(vec2 t) {\n"   // antialiased
    "  float s = M(t) * 2.0;\n"
    "  for (int i = 0; i < 8; i++) { float a = float(i) * 0.785398; s += M(t + vec2(cos(a), sin(a)) * tx * 0.8); }\n"
    "  return smoothstep(0.22, 0.78, s / 10.0);\n"
    "}\n"
    "float dil(vec2 t, float R) {\n"   // the mask grown by R texels (soft)
    "  float s16 = 0.0, s8 = 0.0;\n"
    "  for (int i = 0; i < 16; i++) { float a = float(i) * 0.392699; s16 += M(t + vec2(cos(a), sin(a)) * tx * R); }\n"
    "  for (int i = 0; i < 8; i++) { float a = float(i) * 0.785398 + 0.2; s8 += M(t + vec2(cos(a), sin(a)) * tx * R * 0.55); }\n"
    "  return clamp(max(clamp(s16 / 3.0, 0.0, 1.0), clamp(s8 / 2.0, 0.0, 1.0)), 0.0, 1.0);\n"
    "}\n"
    "float shadow_at(vec2 t, float R) {\n"
    "  float s = M(t);\n"
    "  for (int i = 0; i < 6; i++) { float a = float(i) * 1.047198; s += M(t + vec2(cos(a), sin(a)) * tx * R * 0.6) + M(t + vec2(cos(a + 0.5), sin(a + 0.5)) * tx * R * 1.3); }\n"
    "  return smoothstep(0.0, 0.8, s / 13.0 * 1.6);\n"
    "}\n"
    "float paper(vec2 p, float g) {\n"   // grain, fibres and mottling of construction paper (p in 720-high pixels)
    "  float fine = hash(floor(p * 1.7)) - 0.5;\n"
    "  vec2 q1 = vec2(p.x * 0.8 - p.y * 0.6, p.x * 0.6 + p.y * 0.8), q2 = vec2(p.x * 0.3 + p.y * 0.95, p.y * 0.3 - p.x * 0.95);\n"
    "  float fib = vnoise(q1 * vec2(0.035, 0.9)) + vnoise(q2 * vec2(0.05, 1.1)) - 1.0;\n"
    "  float mott = vnoise(p * 0.045) - 0.5;\n"
    "  return 1.0 + g * (fine * 0.13 + fib * 0.22 + mott * 0.16);\n"
    "}\n"
    "int pid(vec3 ep) {\n"   // the player whose body is nearest a point (eye space)
    "  vec3 Xw = (u_inv * vec4(ep, 1.0)).xyz;\n"
    "  int id = 0;\n"
    "  float best = 1e30;\n"
    "  for (int i = 0; i < 8; i++) { vec3 d = Xw - u_pc[i].xyz; float dd = dot(d, d) + (u_pc[i].w > 0.5 ? 0.0 : 1e20); if (dd < best) best = dd, id = i; }\n"
    "  return id;\n"
    "}\n"
    "void main() {\n"
    "  float asp = u_k1.w;\n"
    "  vec2 p = (v_uv - 0.5) * vec2(asp, 1.0);\n"
    "  p = vec2(u_k1.x * p.x - u_k1.y * p.y, u_k1.y * p.x + u_k1.x * p.y) / u_k1.z;\n"
    "  vec2 t = p / vec2(asp, 1.0) + 0.5;\n"
    "  tx = u_k2.xy;\n"
    "  vec2 tm = t + u_k3.xy * tx;\n"   // (the cut edge's wobble: the mask moves, the stage doesn't)
    "  float sc = u_k3.w * 1.5;\n"
    "  vec3 col = texture(u_stage, t).rgb;\n"
    "  float wob = 0.8 + 0.4 * vnoise(t * vec2(asp, 1.0) * 38.0 + u_k3.z);\n"
    "  float R = max(u_k0.x * wob, 0.0);\n"
    "  float m = cov(tm);\n"
    "  float B = R > 0.0 ? dil(tm, R) : m;\n"
    "  vec2 off = vec2(0.55, -0.85) * tx * (u_k0.x * 1.3 + 6.0);\n"   // (down and to the right on screen)
    "  float sh = u_k0.y > 0.0 ? shadow_at(tm - off, R + 4.0) : 0.0;\n"
    "  col *= 1.0 - 0.8 * u_k0.y * sh * (1.0 - B);\n"
    "  vec2 pp = v_uv * vec2(asp, 1.0) * 720.0;\n"
    "  float g = u_k0.z;\n"
    "  vec3 white = vec3(0.97, 0.955, 0.92) * paper(pp + 31.0, g * 0.7);\n"
    "  col = mix(col, white, clamp(B - m, 0.0, 1.0));\n"
    "  if (m > 0.001) {\n"
    "    vec4 fp = texture(u_fpos, tm);\n"
    "    int id = pid(fp.xyz);\n"
    "    vec3 base = u_pal[id].rgb;\n"
    "    vec2 e = tx * 1.6;\n"
    "    vec4 sr = texture(u_fpos, tm + vec2(e.x, 0.0)), sl = texture(u_fpos, tm - vec2(e.x, 0.0));\n"
    "    vec4 su = texture(u_fpos, tm + vec2(0.0, e.y)), sd = texture(u_fpos, tm - vec2(0.0, e.y));\n"
    "    float zr = M(tm + vec2(e.x, 0.0)) > 0.5 ? abs(sr.z - fp.z) : 0.0, zl = M(tm - vec2(e.x, 0.0)) > 0.5 ? abs(sl.z - fp.z) : 0.0;\n"
    "    float zu = M(tm + vec2(0.0, e.y)) > 0.5 ? abs(su.z - fp.z) : 0.0, zd = M(tm - vec2(0.0, e.y)) > 0.5 ? abs(sd.z - fp.z) : 0.0;\n"
    "    float dz = max(max(zr, zl), max(zu, zd));\n"
    "    float thr = 0.035 * abs(fp.z);\n"
    "    float line = smoothstep(thr, thr * 2.0, dz);\n"
    "    if (M(tm + vec2(e.x, 0.0)) > 0.5 && pid(sr.xyz) != id) line = 1.0;\n"
    "    if (M(tm - vec2(e.x, 0.0)) > 0.5 && pid(sl.xyz) != id) line = 1.0;\n"
    "    if (M(tm + vec2(0.0, e.y)) > 0.5 && pid(su.xyz) != id) line = 1.0;\n"
    "    if (M(tm - vec2(0.0, e.y)) > 0.5 && pid(sd.xyz) != id) line = 1.0;\n"
    "    vec3 dx = abs(sr.z - fp.z) < abs(sl.z - fp.z) ? sr.xyz - fp.xyz : fp.xyz - sl.xyz;\n"
    "    vec3 dy = abs(su.z - fp.z) < abs(sd.z - fp.z) ? su.xyz - fp.xyz : fp.xyz - sd.xyz;\n"
    "    vec3 n = cross(dx, dy);\n"
    "    n = length(n) > 1e-9 ? normalize(n) : vec3(0.0, 0.0, 1.0);\n"
    "    if (dot(n, -fp.xyz) < 0.0) n = -n;\n"
    "    float lam = dot(n, normalize(vec3(-0.45, 0.65, 0.6))) * 0.5 + 0.5;\n"
    "    float q = smoothstep(0.30, 0.36, lam) + smoothstep(0.62, 0.68, lam);\n"
    "    float tone = mix(1.0, 0.76 + 0.15 * q, u_k0.w);\n"
    "    vec3 f = base * tone * paper(pp, g);\n"
    "    f *= 1.0 - 0.38 * line * u_k0.w;\n"
    "    f = min(f, vec3(1.0));\n"
    "    col = mix(col, f, m);\n"
    "  }\n"
    "  o = vec4(mix(col, vec3(1.0), u_k2.w), 1.0);\n"
    "}\n"
    "#endif\n";

static struct { bool tried, ready; CgProg prog; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried) return false;
    G.tried = true;
    if (!cg_dev() || !cg_init() || !cg_compile(&G.prog, kGLSL, false, NULL, "night cutout")) {
        SDL_Log("nightcutout: the composite didn't build");
        return false;
    }
    cg_warm(&G.prog, CG_OPAQUE, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.prog, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}
#endif

void nightcutout_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)fb_w;
#ifdef SM_GPU
    if (!D.drew || !gpu_init()) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    const f32 x0 = c->x * xform[0] + xform[2], x1 = (c->x + c->w) * xform[0] + xform[2];
    const f32 y0 = c->y * xform[1] + xform[3], y1 = (c->y + c->h) * xform[1] + xform[3];
    const f32 qa[4] = { x0, y0, x1, y0 }, qb[4] = { x1, y1, x0, y1 };
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    static const f32 kPal[NCT_PALS][SESSION_MAX_PLAYERS][4] = {
        { { 0.93F, 0.27F, 0.23F, 1 }, { 0.22F, 0.48F, 0.95F, 1 }, { 0.98F, 0.80F, 0.20F, 1 }, { 0.28F, 0.76F, 0.38F, 1 },
          { 1.00F, 0.55F, 0.15F, 1 }, { 0.15F, 0.78F, 1.00F, 1 }, { 1.00F, 0.47F, 0.78F, 1 }, { 0.63F, 0.31F, 1.00F, 1 } },
        { { 0.99F, 0.30F, 0.52F, 1 }, { 0.10F, 0.74F, 0.80F, 1 }, { 1.00F, 0.60F, 0.12F, 1 }, { 0.56F, 0.34F, 0.86F, 1 },
          { 1.00F, 0.42F, 0.20F, 1 }, { 0.30F, 0.86F, 0.95F, 1 }, { 1.00F, 0.55F, 0.72F, 1 }, { 0.72F, 0.45F, 1.00F, 1 } },
    };
    const NctConfig *cf0 = nightcutout_config();
    const f32 hs = (f32)NCT_H / 720.0F;
    const f32 k0[4] = { cf0->border * hs, cf0->shadow, cf0->grain, cf0->shade };
    const f32 aspect = (f32)NCT_W / (f32)NCT_H;
    const f32 k1[4] = { cosf(D.roll), sinf(D.roll), cosf(fabsf(D.roll)) + sinf(fabsf(D.roll)) * aspect, aspect };
    const f32 k2[4] = { 1.0F / (f32)NCT_W, 1.0F / (f32)NCT_H, 0.5F, D.flash };
    const f32 k3[4] = { D.jit[0] * hs, D.jit[1] * hs, D.hash, (f32)(fb_h ? fb_h : 720u) / 720.0F };
    cg_set(&u, &G.prog, "u_a", qa, 16), cg_set(&u, &G.prog, "u_b", qb, 16), cg_set(&u, &G.prog, "u_inv", D.inv, 64);
    cg_set(&u, &G.prog, "u_pc", D.pc, sizeof D.pc), cg_set(&u, &G.prog, "u_pal", kPal[SDL_clamp(cf0->pal, 0, NCT_PALS - 1)], sizeof kPal[0]);
    cg_set(&u, &G.prog, "u_k0", k0, 16), cg_set(&u, &G.prog, "u_k1", k1, 16), cg_set(&u, &G.prog, "u_k2", k2, 16), cg_set(&u, &G.prog, "u_k3", k3, 16);
    CgTex t[3] = {
        { "u_stage", (SDL_GPUTexture *)mesh_target_native(D.stage), true, false },
        { "u_fpos", (SDL_GPUTexture *)mesh_target_native(D.fpos), false, false },
        { "u_spos", (SDL_GPUTexture *)mesh_target_native(D.spos), false, false },
    };
    cg_draw(&G.prog, cg_pipeline(&G.prog, CG_OPAQUE, cf, df, false), &u, t, 3, NULL, 6);
#else
    (void)c, (void)xform, (void)fb_h;
#endif
}

void nightcutout_shutdown(void)
{
    mesh_target_destroy(D.stage), mesh_target_destroy(D.spos), mesh_target_destroy(D.fpos);
    free(D.cur);
    memset(&D, 0, sizeof D);
    D.cur_idx = -1, D.logged_idx = -1;
#ifdef SM_GPU
    if (G.ready) cg_destroy(&G.prog);
    memset(&G, 0, sizeof G);
#endif
}
