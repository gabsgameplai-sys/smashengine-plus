// gameend.c — the stage game's own match end on screen (gameend.h; the timing is ui/vtrans.h VTE_*).
//
// What the games show (claims ult.rules.game-sequence, sm4sh.end.timing; PB-W-GAMEEND's Eden and Cemu frames):
//   Ultimate  after the last slowed record a black ink runs down over the still frame from the top, in drips, until the
//             screen is black; then a light card (info_result_fade's ground, sRGB 249) with the winner's series mark in its
//             player colour in the middle (ui/layout/info/info_result_mark: set_rep_mark, a 640 x 640 pane on the 1920 x 1080
//             screen; "in": the pane's alpha 0 -> 255 over frames 0 .. 5, its scale 1 -> 0.93 over 0 .. 55, then to 0.333
//             and (-800, 390) over 55 .. 95, faded out at 280 .. 295). The victory screen opens under it: the ground fades
//             in 10 frames (info_result_fade "in") and the mark moves to the top left.
//   Smash 4   the last record held under a white brush stroke sweeping up across the screen from the bottom left, then
//             the victory scene.
// The final blow (ui/vtrans.h VTC_*; PB-W-KOCAM's frames):
//   Ultimate  ge_hit's frames from the hit: the camera close on the attacker and the victim (both whole, filling most of the
//             screen's height, seen a little from the side), the stage gone behind a burst: a white and yellow flash at the
//             hit, a red ground with darker red rays from it, orange and yellow streaks; cut back to the match camera as the
//             stop ends, GAME! already zooming in (the effect sys_bg_finishhit, drawn here as shapes).
//   Smash 4   the camera closes on the two fighters at the hit (their height about half the screen's), the stage still
//             behind them, holds through the stop and opens again as the victim flies.
// Drawn here, not from the games' files: the ink and the white stroke are this file's shapes (the games' own wipes were not
// found among their UI files: Ultimate's info_result_wipe layouts are the victory screen's own slashes and hexagons, drawn
// over a capture of the screen), the card's ground a flat colour, the mark the fighter's series_1 picture tinted (the
// player colours past P1's are approximations). Presentation only (render thread).
#include "gameend.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "camera.h"
#include "gamedata.h"
#include "manifest.h"
#include "mesh.h"
#include "paperfx.h"
#include "rmodel.h"
#include "tri2d.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_game.h"
#include "ult_model.h"
#include "ult_tex.h"

#define INK_COLS 110
#define WIPE_STRIPS 40
#define MAX_VERTS 4096

static struct {
    MeshImage *white;   // 1 x 1, for the flat shapes
    bool white_tried;
    MeshImage *mark;    // the winner's series mark (series_1), for mark_key
    s32 mark_key;       // ManifestGame * 4096 + kind, -1 none tried
    bool mark_ok;
    Tri2dVert v[MAX_VERTS];
    u32 nv;
} G = { .mark_key = -1 };

static u32 hash32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}
static f32 hashf(u32 x) { return (f32)(hash32(x) & 0xFFFFu) / 65535.0F; }
static f32 clamp01(f32 v) { return v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v; }

static bool white_up(void)
{
    if (G.white) return true;
    if (G.white_tried) return false;
    G.white_tried = true;
    u8 px[4] = { 255, 255, 255, 255 };
    RmImage im = { 1, 1, px };
    G.white = mesh_image_upload(&im, false, false);
    return G.white != NULL;
}

static void vert(f32 x, f32 y, f32 u, f32 v, const f32 c[4])
{
    if (G.nv >= MAX_VERTS) return;
    Tri2dVert *o = &G.v[G.nv++];
    o->x = x, o->y = y, o->u = u, o->v = v;
    for (int k = 0; k < 4; k++) o->mul[k] = c[k], o->add[k] = 0.0F;
}

// A quad from its four corners (clip space), counter-clockwise from the bottom left, the texture's whole.
static void quad(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3, const f32 c[4])
{
    vert(x0, y0, 0.0F, 1.0F, c), vert(x1, y1, 1.0F, 1.0F, c), vert(x2, y2, 1.0F, 0.0F, c);
    vert(x0, y0, 0.0F, 1.0F, c), vert(x2, y2, 1.0F, 0.0F, c), vert(x3, y3, 0.0F, 0.0F, c);
}
static void rect(f32 x0, f32 y0, f32 x1, f32 y1, const f32 c[4]) { quad(x0, y0, x1, y0, x1, y1, x0, y1, c); }

static void flush(const MeshImage *tex)
{
    if (G.nv) tri2d_draw(tex, G.v, G.nv, TRI2D_ALPHA);
    G.nv = 0;
}

// Ultimate's ink at progress p (0..1): streaks running down from the top as the game's do, thin and thick, each with its own
// start and speed and a pointed end, a band growing from the top behind them; whole at 1.
static void ink(f32 p, f32 aspect)
{
    (void)aspect;
    static const f32 black[4] = { 0.0F, 0.0F, 0.0F, 1.0F };
    if (p >= 1.0F) {
        rect(-1.0F, -1.0F, 1.0F, 1.0F, black);
        return;
    }
    const f32 band = 2.2F * p * p * p;   // (the band behind the streaks: slow first, the screen whole at 1)
    if (band > 0.0F) rect(-1.0F, 1.0F - band, 1.0F, 1.0F, black);
    const f32 cw = 2.0F / (f32)INK_COLS;
    for (s32 i = 0; i < INK_COLS; i++) {
        const u32 h = (u32)i * 5u;
        const f32 delay = 0.35F * hashf(h + 1u), u = clamp01((p - delay) / (1.0F - delay));
        if (u <= 0.0F) continue;
        const f32 speed = 0.55F + 0.9F * hashf(h + 2u);   // (some streaks run ahead of the rest)
        const f32 len = u * speed * 2.4F;
        const f32 wdt = cw * (0.35F + 1.9F * hashf(h + 3u) * hashf(h + 4u));
        const f32 xc = -1.0F + cw * ((f32)i + hashf(h + 5u)), x0 = xc - wdt * 0.5F, x1 = xc + wdt * 0.5F;
        const f32 tip = wdt * 7.0F, yb = 1.0F - len;
        rect(x0, yb + tip, x1, 1.0F, black);
        vert(x0, yb + tip, 0.0F, 0.0F, black), vert(x1, yb + tip, 0.0F, 0.0F, black), vert(xc + wdt * 0.15F, yb, 0.0F, 0.0F, black);   // (the point)
    }
}

// Smash 4's white stroke at progress p: a band whose ragged leading edge sweeps up and to the right; whole at 1.
static void stroke(f32 p, f32 aspect, f32 a)
{
    const f32 white[4] = { 1.0F, 1.0F, 1.0F, a };
    if (p >= 1.0F) {
        rect(-1.0F, -1.0F, 1.0F, 1.0F, white);
        return;
    }
    // in (X = x aspect, Y = y): the edge moves along d = (0.8, 0.6) from behind the bottom-left corner past the top-right one
    const f32 dx = 0.8F, dy = 0.6F, nx = -dy, ny = dx;
    const f32 reach = aspect * dx + dy;   // the corners' projections are +-reach
    const f32 e = -reach - 0.2F + (2.0F * reach + 0.5F) * (1.0F - (1.0F - p) * (1.0F - p));
    const f32 span = aspect + 1.0F;
    for (s32 j = 0; j < WIPE_STRIPS; j++) {
        const f32 v0 = -span + 2.0F * span * (f32)j / (f32)WIPE_STRIPS, v1 = -span + 2.0F * span * (f32)(j + 1) / (f32)WIPE_STRIPS;
        const f32 lead = e + 0.12F * (hashf((u32)j + 77u) - 0.5F);
        const f32 back = -reach - 1.0F;
        // the strip's corners (u along d, v along n), back to the plain clip space
        const f32 ax = (back * dx + v0 * nx) / aspect, ay = back * dy + v0 * ny, bx = (lead * dx + v0 * nx) / aspect, by = lead * dy + v0 * ny;
        const f32 cx = (lead * dx + v1 * nx) / aspect, cy = lead * dy + v1 * ny, ddx = (back * dx + v1 * nx) / aspect, ddy = back * dy + v1 * ny;
        quad(ax, ay, bx, by, cx, cy, ddx, ddy, white);
    }
}

// --- Ultimate's card -----------------------------------------------------------------------------------------------------

static UltFs *ult_fs(void)
{
    const UltGame *g = ult_loader();
    return g ? g->fs : NULL;
}

// The series' name of an Ultimate fighter kind (ult_model.h ult_ui_series_name), into out.
static bool series_name(s32 kind, char *out, size_t cap)
{
    const UltGame *g = ult_loader();
    const char *name = g && kind >= 0 ? ult_game_kind_name(g, (u32)kind) : NULL;
    return name && ult_ui_series_name(ult_ui_name(name), out, cap);
}

static void mark_load(const MatchSlot *sl)
{
    const s32 key = sl ? (s32)sl->game * 4096 + sl->kind : -2;
    if (key == G.mark_key) return;
    G.mark_key = key, G.mark_ok = false;
    if (G.mark) mesh_image_destroy(G.mark), G.mark = NULL;
    char se[64];
    if (!sl || sl->game != MGAME_ULTIMATE || !gamedata_is_open(MGAME_ULTIMATE) || !series_name(sl->kind, se, sizeof se)) return;
    for (int k = 0; k < 2 && !G.mark_ok; k++) {
        char path[192];
        snprintf(path, sizeof path, "ui/%s/series/series_1/series_1_%s.bntx", k ? "replace_patch" : "replace", se);
        UltFs *fs = ult_fs();
        u32 n = 0;
        u8 *d = fs ? ult_fs_read(fs, path, &n) : NULL;
        if (!d) continue;
        RmImage im = { 0 };
        UltTexInfo info;
        char err[128];
        if (ult_bntx_decode(d, n, 0, &im, &info, err, sizeof err)) {
            if ((info.fmt & 0xFF) != 0x06) ult_ui_art_to_srgb(&im);
            G.mark = mesh_image_upload(&im, true, false);
            G.mark_ok = G.mark != NULL;
            free(im.rgba);
        }
        free(d);
    }
    SDL_Log("game end: the winner's series mark %s%s", se, G.mark_ok ? "" : " (not loaded)");
}

// The mark's pane at info_result_mark "in" frame m: its scale and its place (layout pixels from the screen's centre, y up).
static void mark_pose(f32 m, f32 *s, f32 *tx, f32 *ty)
{
    if (m <= 55.0F) {
        *s = 1.0F - 0.07F * clamp01(m / 55.0F), *tx = *ty = 0.0F;
        return;
    }
    const f32 u = clamp01((m - 55.0F) / 40.0F);
    *s = 0.93F + (0.333F - 0.93F) * u, *tx = -800.0F * u, *ty = 390.0F * u;
}

// The winner's player colour on the card (P1's measured from the game's frame, sRGB (254, 56, 56); the others and the CPU's
// grey are approximations of the game's player colours).
static void player_colour(const FsState *st, f32 c[4])
{
    static const u8 k[8][3] = {
        { 254, 56, 56 }, { 40, 150, 255 }, { 255, 200, 0 }, { 50, 200, 80 },
        { 255, 140, 40 }, { 40, 200, 255 }, { 255, 120, 200 }, { 160, 80, 255 },   // P5..P8: orange, cyan, pink, purple
    };
    const s32 w = st->stats.winner;
    const bool cpu = w >= 0 && w < SESSION_MAX_PLAYERS && mslot_cpu(&st->desc.slot[w]);
    const s32 wi = w < 0 || w >= SESSION_MAX_PLAYERS ? 0 : w;
    const u8 *rgb = cpu && wi < 4 ? (const u8[3]){ 150, 150, 150 } : k[wi];
    c[0] = (f32)rgb[0] / 255.0F, c[1] = (f32)rgb[1] / 255.0F, c[2] = (f32)rgb[2] / 255.0F;
}

static void card(const FSession *s, const VtEndFrame *f, s32 w, s32 h)
{
    const f32 ground[4] = { 249.0F / 255.0F, 249.0F / 255.0F, 249.0F / 255.0F, f->card };
    if (f->card > 0.0F) rect(-1.0F, -1.0F, 1.0F, 1.0F, ground);
    flush(G.white);
    if (f->mark < 0.0F || f->mark_a <= 0.0F) return;
    const s32 wn = s->st.stats.winner;
    mark_load(wn >= 0 && wn < SESSION_MAX_PLAYERS && s->st.desc.slot[wn].active ? &s->st.desc.slot[wn] : NULL);
    if (!G.mark_ok) return;
    f32 sc, tx, ty, c[4];
    mark_pose(f->mark, &sc, &tx, &ty);
    player_colour(&s->st, c);
    c[3] = f->mark_a;
    const f32 k = (f32)h / 1080.0F;   // (the layout's screen fitted to the height, centred)
    const f32 cx = tx * k * 2.0F / (f32)w, cy = ty * k * 2.0F / (f32)h, hx = 320.0F * sc * k * 2.0F / (f32)w, hy = 320.0F * sc * k * 2.0F / (f32)h;
    rect(cx - hx, cy - hy, cx + hx, cy + hy, c);
    flush(G.mark);
}

void gameend_present(const FSession *s, f32 alpha, s32 x, s32 y, s32 w, s32 h)
{
    if (!s || w <= 0 || h <= 0) return;
    const u32 kind = s->st.end_kind;
    if (kind == VTE_ENGINE) return;
    VtEndFrame f;
    if (s->st.phase == SESSION_MATCH && s->st.timer) f = vtrans_end_at(kind, s->st.end_full, s->st.timer, alpha);
    else if (s->st.phase == SESSION_RESULTS) f = vtrans_end_results_at(kind, s->st.timer, alpha);
    else return;
    if (f.wipe <= 0.0F && f.card <= 0.0F && f.mark_a <= 0.0F) return;
    if (!white_up()) return;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, w, h, false);
    const f32 aspect = (f32)w / (f32)h;
    G.nv = 0;
    if (kind == VTE_ULT) {
        if (f.wipe > 0.0F && f.card < 1.0F) ink(f.wipe, aspect);   // (the card covers it once whole; over the results the ink is gone)
        if (s->st.phase == SESSION_RESULTS) G.nv = 0;
        card(s, &f, w, h);
    } else if (kind == VTE_SM4SH) {
        if (s->st.phase == SESSION_MATCH) stroke(f.wipe, aspect, 1.0F);
        else if (f.card > 0.0F) stroke(1.0F, aspect, f.card);
        flush(G.white);
    }
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

void gameend_shutdown(void)
{
    if (G.white) mesh_image_destroy(G.white);
    if (G.mark) mesh_image_destroy(G.mark);
    memset(&G, 0, sizeof G);
    G.mark_key = -1;
}

// --- the final blow's close-up -------------------------------------------------------------------------------------------

// Whether a hurtbox is on the body now. A switched-off one keeps a state of its own past the shared three (Ultimate's other-form boxes, which sit at the
// World's origin), and a fighter coming back after a KO has its boxes where it died until its pose is worked out again: neither says where the body is.
bool gameend_hurt_live(const Entity *e, u32 i)
{
    const Hurtbox *hu = &e->hit.hurt[i];
    if (hu->state == SM_HURT_NONE || hu->state > SM_HURT_INTANGIBLE) return false;
    const f32 tall = (e->coll.diamond.top - e->coll.diamond.bottom) * (e->posture.scale > 0.0F ? e->posture.scale : 1.0F), far_ = 6.0F * tall;
    const f32 dx = hu->pos.x - e->posture.pos.x, dy = hu->pos.y - e->posture.pos.y;
    return tall < 1e-3F || dx * dx + dy * dy < far_ * far_;
}

// A fighter's centre and height (its hurtboxes' extent, as main.c's focus camera), interpolated to the display, in the stage's units.
bool gameend_body_box(const World *w, s32 i, f32 alpha, Vec3 *centre, f32 *hgt)
{
    if (i < 0 || i >= w->nentities || w->entities[i].kind != SM_KIND_FIGHTER) return false;
    const Entity *e = &w->entities[i];
    const Posture *p = &e->posture;
    f32 lo = p->pos.y, hi = p->pos.y;
    for (u32 k = 0; k < SM_HURTBOXES; k++) {
        const Hurtbox *hu = &e->hit.hurt[k];
        if (!gameend_hurt_live(e, k)) continue;
        const f32 r = hu->radius > 0.0F ? hu->radius : hu->b.y;
        if (hu->pos.y + r > hi) hi = hu->pos.y + r;
        if (hu->pos.y - r < lo) lo = hu->pos.y - r;
    }
    f32 h = hi - lo;
    if (h < 1e-3F) h = (e->coll.diamond.top - e->coll.diamond.bottom) * (p->scale > 0.0F ? p->scale : 1.0F);
    if (h < 1e-3F) h = 10.0F;
    const f32 k = sm_units_to_stage(world_assets(w), (GameId)e->game, w->rules.xg_size);
    *centre = (Vec3){ (p->pos_prev.x + (p->pos.x - p->pos_prev.x) * alpha) * k, (p->pos_prev.y + (p->pos.y - p->pos_prev.y) * alpha + (lo - p->pos.y) + h * 0.5F) * k,
                      (p->pos_prev.z + (p->pos.z - p->pos_prev.z) * alpha) * k };
    *hgt = h * k;
    return true;
}

static f32 closeup_weight(const FSession *s, f32 alpha)
{
    if (!s || s->st.phase != SESSION_MATCH || s->st.timer || !s->st.closeup) return 0.0F;
    return vtrans_closeup_cam(s->st.closeup_kind, s->st.closeup - 1u, alpha, s->st.closeup_stop);   // (the tick shown: the last stepped)
}

// Ultimate's finish camera's subject (claim ult.end.finish-camera): an Ultimate fighter's camera centre (camera_range_center_y over
// its feet) and its camera box's height (camera_range_up - camera_range_down); another game's fighter, its body box.
static bool closeup_subject(const World *w, s32 i, f32 alpha, Vec3 *centre, f32 *tall)
{
    if (!gameend_body_box(w, i, alpha, centre, tall)) return false;
    const Entity *e = &w->entities[i];
    if (e->game != SM_GAME_ULTIMATE) return true;
    const f32 cy = ult_fp_raw(w, e, "camera_range_center_y"), up = ult_fp_raw(w, e, "camera_range_up"), down = ult_fp_raw(w, e, "camera_range_down");
    if (up - down <= 0.0F) return true;
    const Posture *p = &e->posture;
    const f32 k = sm_units_to_stage(world_assets(w), (GameId)e->game, w->rules.xg_size);
    centre->y = (p->pos_prev.y + (p->pos.y - p->pos_prev.y) * alpha + cy) * k;
    *tall = (up - down) * k;
    return true;
}

bool gameend_closeup_camera(const FSession *s, f32 alpha, const CameraPersp *base, f32 aspect, CameraPersp *cp)
{
    const f32 wgt = closeup_weight(s, alpha);
    if (wgt <= 0.0F || !base) return false;
    const World *w = &s->sim.world;
    const bool ult = s->st.closeup_kind == VTC_ULT;
    // (Ultimate's pose is held from the cut on: the match camera goes on from it while the victim flies)
    static CameraPersp held;
    static bool have_held;
    if (ult && s->st.closeup - 1u >= VTC_ULT_CUT && have_held) {
        const CameraPersp *h = &held;
        cp->eye = (Vec3){ base->eye.x + (h->eye.x - base->eye.x) * wgt, base->eye.y + (h->eye.y - base->eye.y) * wgt, base->eye.z + (h->eye.z - base->eye.z) * wgt };
        cp->at = (Vec3){ base->at.x + (h->at.x - base->at.x) * wgt, base->at.y + (h->at.y - base->at.y) * wgt, base->at.z + (h->at.z - base->at.z) * wgt };
        cp->fovy_deg = base->fovy_deg + (h->fovy_deg - base->fovy_deg) * wgt;
        return true;
    }
    Vec3 cv, ca, at, eye;
    f32 hv, ha, fov;
    if (ult) {
        // the game's finish camera (claim ult.end.finish-camera; Eden's CAM blocks of three last-stock forward smashes, Fox, Bowser and
        // Pikachu hit by Mario on Final Destination): square on (no pitch, no turn), on the middle of the two fighters' camera centres,
        // from where the taller camera box fills 0.935 of the view's height, at the match camera's field of view
        if (!closeup_subject(w, s->st.closeup_victim, alpha, &cv, &hv)) return false;
        if (!closeup_subject(w, s->st.closeup_attacker, alpha, &ca, &ha)) ca = cv, ha = hv;
        fov = base->fovy_deg > 1.0F ? base->fovy_deg : 30.0F;
        const f32 hf = 0.5F * 0.017453292F * fov, tan_hf = pf_sin(hf) / pf_cos(hf);
        const f32 dist = 1.07F * (hv > ha ? hv : ha) / (2.0F * tan_hf);
        at = (Vec3){ (cv.x + ca.x) * 0.5F, (cv.y + ca.y) * 0.5F, (cv.z + ca.z) * 0.5F };
        eye = (Vec3){ at.x, at.y, at.z + dist };
        held = (CameraPersp){ .eye = eye, .at = at, .fovy_deg = fov };
        have_held = true;
        (void)aspect;
    } else {
        if (!gameend_body_box(w, s->st.closeup_victim, alpha, &cv, &hv)) return false;
        if (!gameend_body_box(w, s->st.closeup_attacker, alpha, &ca, &ha)) ca = cv, ha = hv;
        // Smash 4's: both fighters whole, about half of the height; square on, looking down a touch
        const f32 span = (ca.x > cv.x ? ca.x - cv.x : cv.x - ca.x) + (hv > ha ? hv : ha), tall = hv > ha ? hv : ha;
        f32 half = 1.35F * tall;
        const f32 need = 0.75F * span / (aspect > 0.1F ? aspect : 1.0F);
        if (need > half) half = need;
        const f32 t = 0.26794919F;   // (tan 15 degrees)
        fov = 30.0F;
        const f32 dist = half / t * vtrans_closeup_dolly(s->st.closeup_kind, s->st.closeup - 1u, alpha);
        at = (Vec3){ (cv.x + ca.x) * 0.5F, (cv.y + ca.y) * 0.5F, (cv.z + ca.z) * 0.5F };
        const f32 lat = 0.03F;
        eye = (Vec3){ at.x, at.y + dist * pf_sin(lat), at.z + dist * pf_cos(lat) };
    }
    cp->eye = (Vec3){ base->eye.x + (eye.x - base->eye.x) * wgt, base->eye.y + (eye.y - base->eye.y) * wgt, base->eye.z + (eye.z - base->eye.z) * wgt };
    cp->at = (Vec3){ base->at.x + (at.x - base->at.x) * wgt, base->at.y + (at.y - base->at.y) * wgt, base->at.z + (at.z - base->at.z) * wgt };
    cp->fovy_deg = base->fovy_deg + (fov - base->fovy_deg) * wgt;
    return true;
}

bool gameend_closeup_hides_stage(const FSession *s, f32 alpha)
{
    return s && s->st.phase == SESSION_MATCH && !s->st.timer && s->st.closeup &&
           vtrans_closeup_backdrop(s->st.closeup_kind, s->st.closeup - 1u, alpha) > 0.0F;
}

// One wedge of the burst: from the centre to two points on a far circle, its colour fading from cin to cout.
static void wedge(f32 cx, f32 cy, f32 a0, f32 a1, f32 r, f32 aspect, const f32 cin[4], const f32 cout[4])
{
    vert(cx, cy, 0.0F, 0.0F, cin);
    vert(cx + r * pf_cos(a0) / aspect, cy + r * pf_sin(a0), 0.0F, 0.0F, cout);
    vert(cx + r * pf_cos(a1) / aspect, cy + r * pf_sin(a1), 0.0F, 0.0F, cout);
}

void gameend_closeup_backdrop(const FSession *s, f32 alpha, s32 x, s32 y, s32 w, s32 h)
{
    if (!gameend_closeup_hides_stage(s, alpha) || w <= 0 || h <= 0 || !white_up()) return;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, w, h, false);
    const f32 aspect = (f32)w / (f32)h, c = (f32)(s->st.closeup - 1u) + clamp01(alpha);
    const f32 flash = 1.0F - clamp01(c / 6.0F);   // (the hit's white flash, the first records)
    G.nv = 0;
    const f32 ground[4] = { 0.80F + 0.2F * flash, 0.10F + 0.6F * flash, 0.06F + 0.4F * flash, 1.0F };
    rect(-1.0F, -1.0F, 1.0F, 1.0F, ground);
    const f32 cx = 0.0F, cy = 0.05F, r = 3.2F, turn = 0.004F * c;   // (the rays turn slowly)
    const s32 rays = 28;
    for (s32 i = 0; i < rays; i++) {
        const u32 hsh = (u32)i * 7u + 3u;
        const f32 a = 6.2831853F * ((f32)i + 0.5F * hashf(hsh)) / (f32)rays + turn, wdt = 0.05F + 0.12F * hashf(hsh + 1u);
        const bool dark = (i & 1) == 0;
        const f32 cin[4] = { dark ? 0.55F : 1.0F, dark ? 0.04F : 0.55F, dark ? 0.04F : 0.12F, dark ? 0.0F : 0.9F };
        const f32 cout[4] = { dark ? 0.42F : 1.0F, dark ? 0.02F : 0.35F, dark ? 0.03F : 0.05F, dark ? 0.85F : 0.0F };
        wedge(cx, cy, a - wdt, a + wdt, r, aspect, cin, cout);
    }
    // the glow at the hit: white to yellow to orange, fading out
    const s32 seg = 48;
    const f32 g0[4] = { 1.0F, 1.0F, 0.86F, 1.0F }, g1[4] = { 1.0F, 0.78F, 0.18F, 0.0F };
    for (s32 i = 0; i < seg; i++) {
        const f32 a0 = 6.2831853F * (f32)i / (f32)seg, a1 = 6.2831853F * (f32)(i + 1) / (f32)seg;
        wedge(cx, cy, a0, a1, 0.55F + 0.9F * flash, aspect, g0, g1);
    }
    flush(G.white);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}
