// magnify.c — see magnify.h. Each game's bubble from its own code where it is decompiled (SSB64, Melee) and from headless captures
// of the game where it is not (Brawl, Smash 4, Ultimate: tools/sidebyside.py frames of a fighter off the screen); the facts are the
// claims *.magnify.* of research/<game>/claims.toml. Sizes are fractions of the screen's height (every game frames its HUD by its
// height; a wider window than the game's shows more at the sides, so the margins are kept from each edge).
//
// The originals draw the fighter's low-poly model in the bubble (Melee's and Brawl's lupe pass, SSB64's second camera); we draw the
// full model through the match scene's own fighter pass (models_draw_scene_world, the fighters alone). Divergences *.magnify.model.
#include "magnify.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "camera.h"
#include "ddraw.h"
#include "debug_world.h"
#include "mesh.h"
#include "models.h"
#include "sm_sim.h"
#include "sm_start.h"
#include "ui.h"
#ifdef SM_GPU
#include "cssgpu.h"
#include "gfx_gpu.h"
#include "gfx_gpu2d.h"
#endif

#define MAG_TEX 192u   // a bubble's picture, pixels (the biggest bubble is about 130 px tall on a 1080 p screen)

enum { MAG_ARROW_NONE, MAG_ARROW_ATTACHED, MAG_ARROW_APART };
// Where the bubble goes: on the ray from the screen's centre toward the fighter (SSB64, Melee: their decompiled clamp), or at the
// fighter's own screen point clamped into the margins (Brawl, Smash 4, Ultimate: the captures put the bubble over the fighter's x when
// it leaves at the top or bottom).
enum { MAG_PLACE_RAY, MAG_PLACE_CLAMP };
// When it shows: the subject point (the body's middle) off the screen (SSB64, Melee: TopN / the camera subject's bone), or the whole
// body off it (Brawl, Smash 4, Ultimate: no bubble while any of the fighter still shows at the edge, in the captures)
enum { MAG_SHOW_POINT, MAG_SHOW_BODY };

// One game's bubble. Lengths are fractions of the screen's height unless named otherwise.
typedef struct MagSpec {
    f32 r_near, r_far;      // the bubble's radius just past the screen's edge and shrink_units past it (equal: it doesn't shrink)
    f32 shrink_units;       // how far past the edge (the game's units, the body's nearest point) it has shrunk to r_far
    f32 margin_x, margin_y; // the bubble's centre this far in from the screen's edges (before the arrow's room)
    f32 margin_r;           // plus this many radii (the arrow's room where it points outward)
    f32 ring;               // the ring's width, in radii
    f32 ring_dim;           // the ring colour's brightness (1: the player's colour)
    f32 ring_grey;          // ... and its mix toward grey (the lupe's lit material: 0 the player's colour as it is)
    u8 bg_in[3], bg_out[3]; // the bubble's background at its centre and at its ring (a radial gradient; equal: flat)
    f32 view;               // the picture's half height, in fighter heights (0: `view_units` instead)
    f32 view_units;         // the picture's half height in the game's own units (SSB64's magnify camera)
    f32 lift_units;         // the picture's centre this far over the fighter's position, game units (0: `lift`)
    f32 lift;               // ... or this many fighter heights (0: the body's middle, 0.5)
    s32 arrow;              // MAG_ARROW_*
    s32 place, show;        // MAG_PLACE_*, MAG_SHOW_*
    bool arrow_ray;         // the arrow along the ray from the screen's centre to the fighter (Brawl, Ultimate), not from the bubble
    f32 arrow_base, arrow_tip, arrow_half;   // the arrow from the centre, in radii: its base, its tip, its base's half width
    const char *ref;
} MagSpec;

// The games' bubbles (GameId order).
static const MagSpec kSpec[SM_GAME_COUNT] = {
    [SM_GAME_SSB64] = {
        // ref: ssb64 src/if/ifcommon.c:ifCommonPlayerMagnifyGetPosition / ifCommonPlayerMagnifyUpdateRender / UpdateViewport: the frame
        // is 32 x magnify_scale N64 pixels (of 240), its centre 20 x scale (+5 at the sides) in from the viewport's edges; the picture
        // is the magnify camera's ortho 900 units across an 18 x scale window, centred 300 over TopN (gmcamera.c:
        // gmCameraPlayerMagnifyFuncMatrix). magnify_scale (the camera's distance) is taken at 1.25 here (claim ssb64.magnify.scale).
        .r_near = 16.0F * 1.25F / 240.0F, .r_far = 16.0F * 1.25F / 240.0F, .margin_x = (20.0F * 1.25F + 5.0F) / 240.0F,
        .margin_y = 20.0F * 1.25F / 240.0F, .ring = 0.16F, .ring_dim = 1.0F, .bg_in = { 0x30, 0x34, 0x50 }, .bg_out = { 0x30, 0x34, 0x50 },
        .view_units = 450.0F * 16.0F / 9.0F, .lift_units = 300.0F, .arrow = MAG_ARROW_ATTACHED, .arrow_base = 0.9F,
        .arrow_tip = 1.35F, .arrow_half = 0.3F, .ref = "ssb64.magnify" },
    [SM_GAME_MELEE] = {
        // ref: melee src/melee/if/ifmagnify.c:ifMagnify_802FB73C: the lupe model's centre on the rectangle +-252.7 x +-162.7 of the
        // 640 x 480 screen's centre (67.3 / 77.3 px in from the edges); its size, ring and the fighter's framing from the capture
        // (claim melee.magnify.look: 71 px across, a 3 px ring in the player's colour as the lupe's lit material shows it)
        .r_near = 34.0F / 480.0F, .r_far = 34.0F / 480.0F, .margin_x = 67.3F / 480.0F, .margin_y = 77.3F / 480.0F, .ring = 0.12F,
        .ring_dim = 0.7F, .ring_grey = 0.15F, .bg_in = { 6, 6, 26 }, .bg_out = { 6, 6, 26 }, .view = 1.0F, .lift = 0.62F, .arrow = MAG_ARROW_NONE, .ref = "melee.magnify" },
    [SM_GAME_BRAWL] = {
        // claim brawl.magnify.look (Dolphin frames of sp_rob_burner 358..364): 42 px across of 480, a 3 px ring and a dark inside,
        // a separate triangle toward the fighter; the fighter small in it
        .r_near = 28.0F / 480.0F, .r_far = 28.0F / 480.0F, .margin_x = 45.0F / 480.0F, .margin_y = 45.0F / 480.0F, .ring = 0.16F,
        .ring_dim = 1.0F, .bg_in = { 14, 14, 20 }, .bg_out = { 8, 8, 12 }, .view = 1.6F, .arrow = MAG_ARROW_APART, .place = MAG_PLACE_CLAMP, .show = MAG_SHOW_BODY, .arrow_ray = true, .arrow_base = 1.4F,
        .arrow_tip = 2.2F, .arrow_half = 0.45F, .ref = "brawl.magnify" },
    [SM_GAME_SM4SH] = {
        // claim sm4sh.magnify.look (Cemu frames of fly_mewtwo 508..532): a radius of 53 .. 45 px (of 1080) while Mewtwo falls 90 .. 108
        // under the stage, about 0.45 px a unit; a 7 px ring, a grey radial inside, a separate triangle
        .r_near = 58.0F / 1080.0F, .r_far = 30.0F / 1080.0F, .shrink_units = 62.0F, .margin_x = 130.0F / 1080.0F, .margin_y = 130.0F / 1080.0F, .ring = 0.13F,
        .ring_dim = 1.0F, .bg_in = { 138, 138, 140 }, .bg_out = { 84, 84, 88 }, .view = 0.9F, .arrow = MAG_ARROW_APART, .place = MAG_PLACE_CLAMP, .show = MAG_SHOW_BODY, .arrow_base = 1.27F,
        .arrow_tip = 1.85F, .arrow_half = 0.18F, .ref = "sm4sh.magnify" },
    [SM_GAME_ULTIMATE] = {
        // claim ultimate.magnify.look (Eden frames of sp_robot_burner_dmg 470 / 500): a radius of 61 px (of 1080) 12 units past the top
        // edge, 41 at 27 units (1.33 px a unit: 77 at the edge, 30 at 35 units); a 5 px ring, a light silver radial inside, the triangle on the ring pointing at the fighter
        .r_near = 77.0F / 1080.0F, .r_far = 30.0F / 1080.0F, .shrink_units = 35.0F, .margin_x = 18.0F / 1080.0F, .margin_y = 18.0F / 1080.0F, .margin_r = 1.75F,
        .ring = 0.09F, .ring_dim = 1.0F, .bg_in = { 224, 224, 230 }, .bg_out = { 168, 168, 178 }, .view = 0.8F, .arrow = MAG_ARROW_ATTACHED,
        .place = MAG_PLACE_CLAMP, .show = MAG_SHOW_BODY, .arrow_ray = true, .arrow_base = 0.92F, .arrow_tip = 1.75F, .arrow_half = 0.36F, .ref = "ultimate.magnify" },
};

// SSB64's ring colours (ref: ifcommon.c dIFCommonPlayerMagnifyColorsR/G/B: P1..P4, then the CPU's)
static const u8 kSsb64Colors[8][3] = {
    { 0xEF, 0x0D, 0x17 }, { 0x00, 0x00, 0xFF }, { 0xFF, 0xE1, 0x00 }, { 0x00, 0xFF, 0x00 }, { 0xFF, 0xFF, 0xFF },
    { 0xFF, 0x80, 0x00 }, { 0x00, 0xC8, 0xFF }, { 0xFF, 0x80, 0xC0 }, { 0x90, 0x50, 0xFF },   // P5..P8: orange, cyan, pink, purple
};

typedef struct MagBubble {
    bool on;
    s32 game;                // whose bubble (the fighter's game)
    f32 cx, cy, r;           // UI units
    f32 dir;                 // radians, UI space (y down): from the bubble toward the fighter
    u32 ring_rgba;
    bool drew;               // the picture was drawn this frame
    MeshTarget *tex;
} MagBubble;

static struct {
    MagBubble b[SESSION_MAX_PLAYERS];
    f32 height[SESSION_MAX_PLAYERS];   // each port's fighter height (game units), the tallest its shape has been
    s32 height_kind[SESSION_MAX_PLAYERS];
    u64 last_tick;
    bool have_tick;
    s32 snd_wait;                      // SSB64's sIFCommonPlayerMagnifySoundWait
    s32 snd_due;
    bool fresh;                        // an update since the HUD last took the bubbles (a frame without one shows none)
} M;

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

static Vec2 to_ui(const MagnifyView *v, Vec2 p)
{
    return v->view_proj ? camera_world_to_ui_vp(v->view_proj, v->fb_w, v->fb_h, p) : camera_world_to_ui(v->cam_center, v->cam_half, v->fb_w, v->fb_h, p);
}

// The ray from the screen's centre toward `d` (UI units, y down) to the rectangle of half extents hx, hy: where it leaves it.
// ref: ssb64 ifcommon.c:ifCommonPlayerMagnifyGetPosition, melee ifmagnify.c:ifMagnify_802FB73C (the same clamp)
static Vec2 edge_point(f32 dx, f32 dy, f32 hx, f32 hy)
{
    if (dx == 0.0F) return (Vec2){ 0.0F, dy > 0.0F ? hy : -hy };
    const f32 k = dy / dx;
    if (k > hy / hx || k < -hy / hx) {
        const f32 y = dy > 0.0F ? hy : -hy;
        return (Vec2){ clampf(y * dx / dy, -hx, hx), y };
    }
    const f32 x = dx > 0.0F ? hx : -hx;
    return (Vec2){ x, clampf(x * dy / dx, -hy, hy) };
}

static u32 ring_color(s32 game, s32 port, bool cpu, f32 dim, f32 grey)
{
    u8 c[3];
    if (game == SM_GAME_SSB64) {
        const u8 *k = kSsb64Colors[cpu && port < 4 ? 4 : port >= 0 && port < 8 ? port : 4];
        c[0] = k[0], c[1] = k[1], c[2] = k[2];
    } else {
        const u32 p = ui_player_color(port);
        c[0] = (u8)(p & 0xFF), c[1] = (u8)((p >> 8) & 0xFF), c[2] = (u8)((p >> 16) & 0xFF);
    }
    const f32 l = ((f32)c[0] + (f32)c[1] + (f32)c[2]) / 3.0F;
    f32 o[3];
    for (s32 k = 0; k < 3; k++) o[k] = ((f32)c[k] + (l - (f32)c[k]) * grey) * dim;
    return ui_rgba((u8)o[0], (u8)o[1], (u8)o[2], 255);
}

// In a mixed match the bubble shows only for a fighter near a blast line: its subject point (the body's middle) past MAG_NEAR_BLAST of
// the way from the blast rectangle's middle to its edge, on either axis (0.65: on the four Battlefields 146 .. 163 units out at the
// sides, 128 .. 146 up and 55 .. 82 down, close to each stage's own camera limits; the top platform, about 60 up, is far inside). Off the
// screen nearer the middle (the camera framing the other fighters) shows nothing. A single-game match keeps its game's own rule:
// every game shows the bubble whenever the fighter is off the screen (ssb64 ifCommonPlayerMagnifyUpdateRender, melee ifMagnify; Brawl,
// Smash 4 and Ultimate in their captures).
#define MAG_NEAR_BLAST 0.65F
static bool mag_near_blast(const Stage *st, f32 ss, Vec2 p)
{
    const f32 cx = 0.5F * (st->blast.left + st->blast.right) * ss, hx = 0.5F * (st->blast.right - st->blast.left) * ss;
    const f32 cy = 0.5F * (st->blast.bottom + st->blast.top) * ss, hy = 0.5F * (st->blast.top - st->blast.bottom) * ss;
    if (hx <= 0.0F || hy <= 0.0F) return true;
    return fabsf(p.x - cx) >= MAG_NEAR_BLAST * hx || fabsf(p.y - cy) >= MAG_NEAR_BLAST * hy;
}

void magnify_update(struct Models *m, const FSession *s, const MagnifyView *v, bool on)
{
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) M.b[p].on = false, M.b[p].drew = false;
    M.fresh = true;
    // (none during the match start's countdown: the entrances come in from off the screen (the Arwing, the Blue Falcon) and the
    // players not yet entered stand off it; every game turns the magnifier on with play, the playtest of 2026-12-03)
    if (!on || !s || s->st.phase != SESSION_MATCH || !v || sm_counting_down(&s->sim.world)) {
        M.have_tick = false, M.snd_wait = 0;
        return;
    }
    const World *w = &s->sim.world;
    const MatchAssets *as = world_assets(w);
    const Stage *st = as && as->stage_game ? world_stage_for(w, as->stage_game) : NULL;
    const f32 ss = v->stage_scale > 0.0F ? v->stage_scale : 1.0F;   // the stage's units -> canonical
    const f32 H = v->ui_y1 - v->ui_y0, cxs = 0.5F * (v->ui_x0 + v->ui_x1), cys = 0.5F * (v->ui_y0 + v->ui_y1);
    if (H <= 0.0F) return;
    // A mixed match (2026-12-22, the player's cross-game playtest): every bubble takes the stage's game's size and place, and shows
    // only near a blast line (mag_near_blast), framed as that game frames its own. Its look (ring, inside, arrow) stays the fighter's game's.
    const bool mixed = as && match_assets_mixed(as);
    const s32 host = as && as->stage_game > SM_GAME_NONE && as->stage_game < SM_GAME_COUNT ? (s32)as->stage_game : -1;
    bool side = false;   // SSB64: a bubble on the left or right (its arrows and its sound)
    s32 side_game = -1;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        const s32 port = e->fighter.port;
        if (!fsession_player_entity(w, e) || port < 0 || port >= SESSION_MAX_PLAYERS || !s->st.desc.slot[port].active) continue;
        if (w->rules.out[port]) continue;
        const s32 game = (s32)e->game;
        if (game <= SM_GAME_NONE || game >= SM_GAME_COUNT) continue;
        const MagSpec *sp = &kSpec[game];
        MagSpec spm;
        const s32 geo = mixed && host >= 0 ? host : game;   // whose size and place the bubble takes
        if (geo != game) {
            const MagSpec *hs = &kSpec[geo];
            spm = *sp;
            spm.r_near = hs->r_near, spm.r_far = hs->r_far, spm.shrink_units = hs->shrink_units;
            spm.margin_x = hs->margin_x, spm.margin_y = hs->margin_y, spm.margin_r = hs->margin_r;
            spm.place = hs->place, spm.show = hs->show;
            // and its framing of the picture (SSB64's 800 units of its own across the bubble left another game's fighter a speck
            // in a smaller host bubble, and the reverse)
            spm.view = hs->view, spm.view_units = hs->view_units, spm.lift = hs->lift, spm.lift_units = hs->lift_units;
            sp = &spm;
        }
        const f32 sc = entity_game(w, e)->unit_scale > 0.0F ? entity_game(w, e)->unit_scale : 1.0F;
        // the fighter's height: the tallest its shape has been this match (a tumble or a crouch shrinks it)
        if (M.height_kind[port] != s->st.desc.slot[port].kind + 1) M.height_kind[port] = s->st.desc.slot[port].kind + 1, M.height[port] = 0.0F;
        if (e->coll.diamond.top > M.height[port]) M.height[port] = e->coll.diamond.top;
        const f32 h = M.height[port] > 0.0F ? M.height[port] : 10.0F / sc;
        const Vec2 pos = debug_entity_pos(w, v->prev, v->alpha, i);   // canonical
        const f32 ku = geo == game ? 1.0F : ss / sc;   // the geometry game's units (the stage's in a mix) -> the fighter's own
        const f32 lift = sp->lift_units > 0.0F ? sp->lift_units * ku : (sp->lift > 0.0F ? sp->lift : 0.5F) * h;
        const Vec2 subj = { pos.x, pos.y + lift * sc };
        // past the blast zone: the KO, not the bubble
        if (st) {
            if (pos.x < st->blast.left * ss || pos.x > st->blast.right * ss || pos.y < st->blast.bottom * ss || pos.y > st->blast.top * ss) continue;
            if (mixed && !mag_near_blast(st, ss, subj)) continue;
        }
        const Vec2 u = to_ui(v, subj);
        if (sp->show == MAG_SHOW_BODY) {   // any of the body (its feet to its height, its width about as much) still on the screen
            const Vec2 a = to_ui(v, (Vec2){ pos.x - 0.35F * h * sc, pos.y }), b = to_ui(v, (Vec2){ pos.x + 0.35F * h * sc, pos.y + h * sc });
            const f32 lx = a.x < b.x ? a.x : b.x, hxx = a.x < b.x ? b.x : a.x, ly = a.y < b.y ? a.y : b.y, hyy = a.y < b.y ? b.y : a.y;
            if (hxx >= v->ui_x0 && lx <= v->ui_x1 && hyy >= v->ui_y0 && ly <= v->ui_y1) continue;
        } else if (u.x >= v->ui_x0 && u.x <= v->ui_x1 && u.y >= v->ui_y0 && u.y <= v->ui_y1) {
            continue;   // on the screen
        }
        const f32 dx = u.x - cxs, dy = u.y - cys;
        // how far past the screen's edge (0 at it, 1 at shrink_units beyond it, the game's units), along the edge it left by: the
        // body's nearest point (its feet over the top, its head under the bottom, its near side past a side)
        f32 t = 0.0F;
        if (sp->r_far != sp->r_near && sp->shrink_units > 0.0F) {
            const bool horiz = fabsf(dx) * (v->ui_y1 - v->ui_y0) > fabsf(dy) * (v->ui_x1 - v->ui_x0);
            const Vec2 o = to_ui(v, (Vec2){ pos.x, pos.y }), o1 = to_ui(v, (Vec2){ pos.x + 10.0F * sc, pos.y + 10.0F * sc });
            const f32 per = horiz ? fabsf(o1.x - o.x) / 10.0F : fabsf(o1.y - o.y) / 10.0F;   // UI units per game unit at the fighter
            f32 over;
            if (horiz) {
                const f32 near_x = dx > 0.0F ? to_ui(v, (Vec2){ pos.x - 0.35F * h * sc, pos.y }).x : to_ui(v, (Vec2){ pos.x + 0.35F * h * sc, pos.y }).x;
                over = dx > 0.0F ? near_x - v->ui_x1 : v->ui_x0 - near_x;
            } else {
                const f32 near_y = dy < 0.0F ? o.y : to_ui(v, (Vec2){ pos.x, pos.y + h * sc }).y;
                over = dy < 0.0F ? v->ui_y0 - near_y : near_y - v->ui_y1;
            }
            t = per > 1e-6F ? clampf(over / per / sp->shrink_units, 0.0F, 1.0F) : 0.0F;
        }
        MagBubble *bb = &M.b[port];
        bb->on = true;
        bb->game = game;
        bb->r = (sp->r_near + (sp->r_far - sp->r_near) * t) * H;
        f32 zoom = 1.0F;   // SSB64's magnify_scale over the table's 1.25
        if (geo == SM_GAME_SSB64) {   // (SSB64's size: its own fighters, or any fighter on its stage in a mix)
            // ref: gmcamera.c:gmCameraPlayerMagnifyFuncMatrix: magnify_scale = the screen height (N64 pixels of 240) of 600 units at the
            // camera's distance / 18, at most 3: here 600 units at the fighter's depth through the frame's camera
            const Vec2 a = to_ui(v, subj), b = to_ui(v, (Vec2){ subj.x, subj.y + 600.0F * (geo == game ? sc : ss) });
            const f32 ms = clampf(fabsf(a.y - b.y) * 240.0F / H / 18.0F, 0.25F, 3.0F);
            zoom = ms / 1.25F;
            bb->r *= zoom;
        }
        const f32 mx = sp->margin_x * H * zoom + sp->margin_r * bb->r, my = sp->margin_y * H * zoom + sp->margin_r * bb->r;
        const f32 hx = 0.5F * (v->ui_x1 - v->ui_x0) - mx, hy = 0.5F * H - my;
        const f32 cx = hx > 1.0F ? hx : 1.0F, cy = hy > 1.0F ? hy : 1.0F;
        const Vec2 ep = sp->place == MAG_PLACE_CLAMP ? (Vec2){ clampf(dx, -cx, cx), clampf(dy, -cy, cy) } : edge_point(dx, dy, cx, cy);
        bb->cx = cxs + ep.x, bb->cy = cys + ep.y;
        bb->dir = sp->arrow_ray ? atan2f(dy, dx) : atan2f(u.y - bb->cy, u.x - bb->cx);
        const bool cpu = mslot_cpu(&s->st.desc.slot[port]);
        bb->ring_rgba = ring_color(game, port, cpu, sp->ring_dim, sp->ring_grey);
        if (game == SM_GAME_SSB64 && fabsf(dx) > fabsf(dy)) side = true, side_game = game;   // ref: ifCommonPlayerArrowsFuncRun (|x| > |y| of the projected point)
        // the picture: the fighters alone from a camera on this one, the bubble's height of the game's world
        if (!m) continue;
        if (!bb->tex) bb->tex = mesh_target_create_float(MAG_TEX, MAG_TEX);
        if (!bb->tex) continue;
        const f32 half = (sp->view > 0.0F ? sp->view * h : sp->view_units * ku) * sc / ss;   // stage units
        // nearly orthographic, as the games' magnify cameras are, and inside the scene camera's far plane (20000 stage units)
        const f32 kd = half > 0.0F && 12000.0F / half < 40.0F ? 12000.0F / half : 40.0F;
        const f32 ax = subj.x / ss, ay = subj.y / ss, dist = half * kd;
        CameraPersp cam = { { ax, ay, dist }, { ax, ay, 0.0F }, 2.0F * atanf(1.0F / kd) * 180.0F / 3.14159265F };
        mesh_target_begin(bb->tex, 0.0F, 0.0F, 0.0F);
        // (the stage's draws suppressed: models_draw_scene_world's "fighters alone" still draws them; its fighter pass lifts it)
        mesh_set_suppress(true);
        bb->drew = models_draw_scene_world(m, s, w, v->prev, v->alpha, &cam, 1.0F, MAG_TEX, MAG_TEX, 2);
        mesh_set_suppress(false);
        if (bb->drew && v->boxes) {   // the hitbox display over the picture, through the bubble's own camera (canonical units -> clip)
            f32 view[16], proj[16], cvp[16];
            camera_persp_matrices(&cam, 1.0F, ss, view, proj, cvp);
            ddraw_begin();
            ddraw_set_pixel(ddraw_vp_pixel(cvp, subj, MAG_TEX));
            debug_draw_boxes(w, v->prev, v->alpha, v->boxes, 2.0F);
            ddraw_flush_vp(cvp);
        }
        mesh_target_end(bb->tex);
        mesh_viewport_reset(v->fb_w, v->fb_h);
    }
    // the tick sound, on the World's ticks (never the render rate): SSB64 every 30 while a bubble is at a side
    // (ref: ifcommon.c:ifCommonPlayerArrowsFuncRun: wait 0 -> nSYAudioFGMMagnify, wait = 30; wait-- each tick; none: wait = 0)
    const u64 tk = w->tick;
    u64 steps = M.have_tick && tk > M.last_tick ? tk - M.last_tick : M.have_tick ? 0 : 1;
    if (steps > 120) steps = 120;
    M.last_tick = tk, M.have_tick = true;
    for (u64 k = 0; k < steps; k++) {
        if (side) {
            if (M.snd_wait == 0) M.snd_due = side_game, M.snd_wait = 30;
            M.snd_wait--;
        } else {
            M.snd_wait = 0;
        }
    }
}

void magnify_hud(UiDrawList *dl)
{
    if (!M.fresh) return;
    M.fresh = false;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        const MagBubble *b = &M.b[p];
        if (!b->on) continue;
        const MagSpec *sp = &kSpec[b->game];
        // the arrow under the bubble (an attached one tucks its base under the ring)
        if (sp->arrow != MAG_ARROW_NONE) {
            const f32 c = cosf(b->dir), s = sinf(b->dir);
            const f32 bx = b->cx + c * sp->arrow_base * b->r, by = b->cy + s * sp->arrow_base * b->r;
            const f32 tx = b->cx + c * sp->arrow_tip * b->r, ty = b->cy + s * sp->arrow_tip * b->r;
            const f32 wx = -s * sp->arrow_half * b->r, wy = c * sp->arrow_half * b->r;
            uidl_tri(dl, tx, ty, bx + wx, by + wy, bx - wx, by - wy, b->ring_rgba, 0);
        }
        uidl_model(dl, b->cx - b->r, b->cy - b->r, 2.0F * b->r, 2.0F * b->r, UI_MODEL_MAGNIFY, (u32)p, 0, 0);
    }
}

bool magnify_take_sound(s32 *game, const char **clip)
{
    if (M.snd_due <= 0) return false;
    *game = M.snd_due;
    M.snd_due = 0;
    *clip = "fgm/fgm_271";   // ref: ssb64 gmsound.h nSYAudioFGMMagnify (0x10F); sysaudio writes the fgm bank as fgm/fgm_<n>
    return *game == SM_GAME_SSB64;
}

#ifdef SM_GPU
// The bubble: the picture inside the ring over the game's background (a radial gradient), the ring in the player's colour, nothing
// outside the circle (premultiplied). The target holds GL's orientation (v = 1 the top) and coverage in alpha.
static const char *const kBubbleGLSL =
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
    "uniform sampler2D u_col;\n"
    "uniform vec4 u_ring;\n"   // rgb, w: the ring's inner edge (radius 0..1)
    "uniform vec4 u_bgin;\n"   // rgb at the centre, w: the antialiasing width (radius units)
    "uniform vec4 u_bgout;\n"  // rgb at the ring, w: 1 the picture was drawn
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec2 q = v_uv * 2.0 - 1.0;\n"
    "  float d = length(q), aa = u_bgin.w;\n"
    "  float cover = clamp((1.0 - d) / aa, 0.0, 1.0);\n"
    "  if (cover <= 0.0) { o = vec4(0.0); return; }\n"
    "  vec3 bg = mix(u_bgin.rgb, u_bgout.rgb, clamp(d / max(u_ring.w, 1e-3), 0.0, 1.0));\n"
    "  vec4 t = u_bgout.w > 0.5 ? texture(u_col, v_uv) : vec4(0.0);\n"
    "  if (!(t.r == t.r) || !(t.a == t.a)) t = vec4(0.0);\n"
    "  t = clamp(t, 0.0, 1.0);\n"
    "  vec3 inside = t.rgb + bg * (1.0 - t.a);\n"
    "  float ring = clamp((d - u_ring.w) / aa + 0.5, 0.0, 1.0);\n"
    "  vec3 c = mix(inside, u_ring.rgb, ring);\n"
    "  o = vec4(c * cover, cover);\n"
    "}\n"
    "#endif\n";

static struct { bool tried, ready; CgProg prog; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried) return false;
    G.tried = true;
    if (!cg_dev() || !cg_init() || !cg_compile(&G.prog, kBubbleGLSL, false, NULL, "magnifier")) {
        SDL_Log("magnify: the bubble's program didn't build");
        return false;
    }
    cg_warm(&G.prog, CG_PREMUL, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.prog, CG_PREMUL, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}
#endif

void magnify_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)fb_w, (void)fb_h;
#ifdef SM_GPU
    const u32 port = c->arg[0];
    if (port >= SESSION_MAX_PLAYERS || !M.b[port].on || !gpu_init()) return;
    const MagBubble *b = &M.b[port];
    const MagSpec *sp = &kSpec[b->game];
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    const f32 x0 = c->x * xform[0] + xform[2], x1 = (c->x + c->w) * xform[0] + xform[2];
    const f32 y0 = c->y * xform[1] + xform[3], y1 = (c->y + c->h) * xform[1] + xform[3];
    const f32 qa[4] = { x0, y0, x1, y0 }, qb[4] = { x1, y1, x0, y1 };
    // a pixel of antialiasing at the bubble's size on the screen
    const f32 px = fabsf(x1 - x0) * 0.5F * (f32)fb_w;
    const f32 aa = px > 1.0F ? 2.0F / px : 0.5F;
    const u32 rc = b->ring_rgba;
    const f32 ring[4] = { (f32)(rc & 0xFF) / 255.0F, (f32)((rc >> 8) & 0xFF) / 255.0F, (f32)((rc >> 16) & 0xFF) / 255.0F, 1.0F - sp->ring };
    const f32 bgin[4] = { sp->bg_in[0] / 255.0F, sp->bg_in[1] / 255.0F, sp->bg_in[2] / 255.0F, aa };
    const f32 bgout[4] = { sp->bg_out[0] / 255.0F, sp->bg_out[1] / 255.0F, sp->bg_out[2] / 255.0F, b->drew && b->tex ? 1.0F : 0.0F };
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    cg_set(&u, &G.prog, "u_a", qa, 16), cg_set(&u, &G.prog, "u_b", qb, 16);
    cg_set(&u, &G.prog, "u_ring", ring, 16), cg_set(&u, &G.prog, "u_bgin", bgin, 16), cg_set(&u, &G.prog, "u_bgout", bgout, 16);
    const uintptr_t tex = b->tex ? mesh_target_native(b->tex) : mesh_blank_native();
    CgTex t[1] = { { "u_col", (SDL_GPUTexture *)tex, true, false } };
    cg_draw(&G.prog, cg_pipeline(&G.prog, CG_PREMUL, cf, df, false), &u, t, 1, NULL, 6);
#else
    (void)c, (void)xform;
#endif
}

void magnify_shutdown(void)
{
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        mesh_target_destroy(M.b[p].tex);
        M.b[p].tex = NULL;
    }
}
