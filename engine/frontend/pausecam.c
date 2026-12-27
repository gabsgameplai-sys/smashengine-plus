// pausecam.c — the pause camera (pausecam.h). pausecam_params / _open / _step run inside the session tick (plain f32
// arithmetic, no libm, the World only read); pausecam_view and pausecam_frame are presentation.
#include "pausecam.h"

#include <math.h>
#include <string.h>

#include "entrycam.h"
#include "fsession.h"
#include "melee_game.h"

#define RAD2DEG 57.295780F
#define STICK_FULL 80.0F   // a GameCube stick's reach (Melee's -1..1 is the raw value over 80): our s8 axes saturate there
#define PITCH_FREE 85.0F   // ours turns freely (the player's request): all the way round, and up or down to 5 degrees short of the poles,
                           // where the look-at's up (world +y) would flip the view; the games' own limits are recorded, not applied

// --- the games' numbers ------------------------------------------------------------------------------------------------------

// Melee's (Camera_8002BD88 / 8002BAA8 / 8002CB0C, cm_803BCCA0 x84 0.5, x9C 0.05, xA0 1, xBC 0.025, xC0 0.2, x6C 29; Final
// Destination's grGroundParam: 40 / 100 / 200, up 0, down 45, across 68), the base the others start from.
static const PauseCamParams kMelee = {
    .ok = true, .game = SM_GAME_MELEE, .dist_init = 100.0F, .dist_min = 40.0F, .dist_max = 200.0F,
    .yaw_left = 68.0F, .yaw_right = 68.0F, .pitch_up = 0.0F, .pitch_down = 45.0F,
    .pitch0 = 14.036243F,   // the eye's start (0, 5, 20) from the subject: atan(5 / 20)
    .rot_k = 0.025F, .rot_c = 0.2F, .zoom_k = 0.05F, .zoom_c = 1.0F, .x_zooms_in = false, .dead = 0.125F,
    .pan_speed = 0.0F, .pan_max = 0.0F, .stage_view = false, .fov = 29.0F, .ease = 0.5F, .ease_back = 0.15F,
};

static bool has_fighter(const World *w, s32 port, const Entity **out)
{
    if (port < 0) return false;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (fsession_player_entity(w, e) && e->fighter.port == port) {
            if (out) *out = e;
            return true;
        }
    }
    return false;
}

void pausecam_params(const World *w, s32 target, PauseCamParams *out)
{
    *out = kMelee;
    const MatchAssets *as = w ? world_assets(w) : NULL;
    if (!as) {
        out->ok = false;
        return;
    }
    out->game = as->stage_game;
    switch (as->stage_game) {
    case SM_GAME_MELEE: {   // the stage's own (Ground_801C3900)
        MeleeCameraParams mp;
        if (melee_camera_params(w, &mp) && mp.pause_max > mp.pause_min && mp.pause_init > 0.0F) {
            out->dist_min = mp.pause_min, out->dist_init = mp.pause_init, out->dist_max = mp.pause_max;
            out->pitch_up = mp.pause_up, out->pitch_down = mp.pause_down, out->yaw_left = mp.pause_left, out->yaw_right = mp.pause_right;
        }
        break;
    }
    case SM_GAME_SSB64: {   // ifCommonBattlePauseUpdateInterface, gmCameraSetStatusPlayerZoom
        f32 oy = 0.0F, z = 1600.0F;
        const Entity *e = NULL;
        if (has_fighter(w, target, &e)) entrycam_ssb64_closeup(w, e, &oy, &z);
        out->dist_init = z, out->dist_min = z * 0.4F, out->dist_max = z * 2.5F;   // (the zoom is ours: SSB64 has none)
        out->yaw_left = out->yaw_right = 50.0F;
        out->pitch_up = out->pitch_down = 20.0F;
        out->pitch0 = 0.0F;
        out->rot_k = STICK_FULL * 0.000333F, out->rot_c = 0.0F;   // 0.000333 rad a tick per stick unit
        out->zoom_k = 0.03F, out->zoom_c = 0.0F;
        out->dead = 8.0F / STICK_FULL;
        out->fov = 29.0F, out->ease = 0.1F, out->ease_back = 0.1F;   // gmCameraPan's 0.1; the 20 ticks back at 0.1 (ifCommonBattlePauseRestoreInterfaceAll)
        break;
    }
    case SM_GAME_BRAWL:   // cmPhotoController: Melee's rates; X closer, pan on the C-stick, eased 30 % a tick
        out->x_zooms_in = true;
        out->dead = 30.0F / 127.0F;
        out->pitch_up = 18.0F;
        out->pan_speed = 1.5F, out->pan_max = 60.0F, out->stage_view = true;
        out->fov = 30.0F, out->ease = 0.3F, out->ease_back = 0.2F;
        break;
    case SM_GAME_SM4SH:
    case SM_GAME_ULTIMATE:   // Final Destination's pause_camera_*: 20..300, 25 up, 60 down, 70 across, fov 30
        out->dist_init = 80.0F, out->dist_min = 20.0F, out->dist_max = 300.0F;
        out->yaw_left = out->yaw_right = 70.0F;
        out->pitch_up = 25.0F, out->pitch_down = 60.0F;
        out->pitch0 = 8.0F;
        out->pan_speed = 1.5F, out->pan_max = 100.0F, out->stage_view = true;
        out->fov = 30.0F, out->ease = 0.3F, out->ease_back = 0.2F;
        break;
    default: break;
    }
}

// --- the controls (inside the tick) -----------------------------------------------------------------------------------------

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

static f32 axis(s8 v, f32 dead)
{
    f32 f = clampf((f32)v / STICK_FULL, -1.0F, 1.0F);
    return f > dead || f < -dead ? f : 0.0F;
}

static void reset_view(MenuState *m, const World *w)
{
    PauseCamParams p;
    pausecam_params(w, m->pcam_target, &p);
    m->pcam_yaw = 0.0F;
    m->pcam_pitch = m->pcam_target == PCAM_STAGE_VIEW ? 0.0F : p.pitch0;   // (the stage view starts on the match camera's own direction)
    m->pcam_dist = p.dist_init;
    m->pcam_pan_x = m->pcam_pan_y = 0.0F;
}

// The stops L / R walk: the ports with a fighter in play, in port order, then the stage view where the game has one.
static s32 stops(const World *w, bool stage_view, s8 out[SESSION_MAX_PLAYERS + 1])
{
    s32 n = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (has_fighter(w, p, NULL)) out[n++] = (s8)p;
    if (stage_view) out[n++] = PCAM_STAGE_VIEW;
    return n;
}

void pausecam_open(MenuState *m, const World *w, s32 owner)
{
    PauseCamParams p;
    pausecam_params(w, owner, &p);
    s8 s[SESSION_MAX_PLAYERS + 1];
    s32 n = p.ok ? stops(w, p.stage_view, s) : 0;
    m->pcam_target = has_fighter(w, owner, NULL) ? (s8)owner : n ? s[0] : PCAM_NONE;
    reset_view(m, w);
}

void pausecam_step(MenuState *m, const World *w, const PadFrame *owner, u16 pressed)
{
    if ((owner->buttons & PAD_SYS_MASK) == PAD_SYS_MASK) return;   // a system frame is neutral
    PauseCamParams p;
    pausecam_params(w, m->pcam_target, &p);
    if (!p.ok) return;
    // R / L: the next / previous stop, its view from the start (Camera_8002CB0C: buttons_triggered)
    const s32 dir = (pressed & PAD_R) ? 1 : (pressed & PAD_L) ? -1 : 0;
    if (dir) {
        s8 s[SESSION_MAX_PLAYERS + 1];
        s32 n = stops(w, p.stage_view, s), at = -1;
        for (s32 i = 0; i < n; i++)
            if (s[i] == m->pcam_target) at = i;
        if (n) {
            m->pcam_target = s[at < 0 ? 0 : (at + dir + n) % n];
            reset_view(m, w);
            pausecam_params(w, m->pcam_target, &p);
        }
    } else if (m->pcam_target >= 0 && !has_fighter(w, m->pcam_target, NULL)) {   // (its fighter is gone: the next one)
        pausecam_open(m, w, -1);
        pausecam_params(w, m->pcam_target, &p);
    }
    if (m->pcam_target == PCAM_NONE) return;
    // X / Y held: the distance (Camera_8002BAA8: distance x 0.05 + 1 a tick, clamped)
    s32 z = (owner->buttons & PAD_X) ? 1 : (owner->buttons & PAD_Y) ? -1 : 0;
    if (p.x_zooms_in) z = -z;
    f32 d = m->pcam_dist > 0.0F ? m->pcam_dist : p.dist_init;
    if (z) d = clampf(d + (f32)z * (d * p.zoom_k + p.zoom_c), p.dist_min, p.dist_max);
    m->pcam_dist = d;
    // the stick: round the centre (Camera_8002BD88: (distance x 0.025 + 0.2) along the sphere a tick at full deflection)
    const f32 sx = axis(owner->sx, p.dead), sy = axis(owner->sy, p.dead);
    if (sx != 0.0F || sy != 0.0F) {
        const f32 deg = (p.rot_k + p.rot_c / d) * RAD2DEG;
        f32 yaw = m->pcam_yaw + sx * deg;   // (no limit round: kept within -180..180)
        if (yaw > 180.0F) yaw -= 360.0F;
        if (yaw <= -180.0F) yaw += 360.0F;
        m->pcam_yaw = yaw;
        m->pcam_pitch = clampf(m->pcam_pitch + sy * deg, -PITCH_FREE, PITCH_FREE);   // (the stage view: around its own direction)
    }
    // the C-stick: the centre moved across the view (Brawl, Smash 4, Ultimate), faster further out
    if (p.pan_speed > 0.0F) {
        const f32 cx = axis(owner->cx, p.dead), cy = axis(owner->cy, p.dead), k = p.pan_speed * d / p.dist_init;
        m->pcam_pan_x = clampf(m->pcam_pan_x + cx * k, -p.pan_max, p.pan_max);
        m->pcam_pan_y = clampf(m->pcam_pan_y + cy * k, -p.pan_max, p.pan_max);
    }
}

// --- the view (presentation) ------------------------------------------------------------------------------------------------

// A fighter's centre in stage units between the last two shown ticks: Melee's camera subject (its position + ftData.x3C's y
// offset), SSB64's zoom point (+ cam_offset_y), else the middle of its hurtboxes' height.
static Vec3 fighter_centre(const World *w, const Entity *e, f32 alpha)
{
    const Posture *ps = &e->posture;
    const f32 sc = ps->scale > 0.0F ? ps->scale : 1.0F;
    f32 up = 0.0F, box[6], oy, zz;
    if (e->game == SM_GAME_MELEE && melee_camera_box(w, e, box)) up = box[0] * sc;
    else if (e->game == SM_GAME_SSB64 && entrycam_ssb64_closeup(w, e, &oy, &zz)) up = oy;
    else {
        f32 lo = ps->pos.y, hi = ps->pos.y;
        for (u32 k = 0; k < SM_HURTBOXES; k++) {
            const Hurtbox *hu = &e->hit.hurt[k];
            if (hu->state == SM_HURT_NONE) continue;
            const f32 r = hu->radius > 0.0F ? hu->radius : hu->b.y;
            if (hu->pos.y + r > hi) hi = hu->pos.y + r;
            if (hu->pos.y - r < lo) lo = hu->pos.y - r;
        }
        up = hi > lo ? (lo + hi) * 0.5F - ps->pos.y : (e->coll.diamond.top - e->coll.diamond.bottom) * 0.5F * sc;
    }
    const f32 k = sm_units_to_stage(world_assets(w), (GameId)e->game, w->rules.xg_size);
    return (Vec3){ (ps->pos_prev.x + (ps->pos.x - ps->pos_prev.x) * alpha) * k, (ps->pos_prev.y + (ps->pos.y - ps->pos_prev.y) * alpha + up) * k,
                   (ps->pos_prev.z + (ps->pos.z - ps->pos_prev.z) * alpha) * k };
}

bool pausecam_view(const MenuState *m, const World *w, f32 alpha, const CameraPersp *match, CameraPersp *out)
{
    PauseCamParams p;
    pausecam_params(w, m->pcam_target, &p);
    if (!p.ok || m->pcam_target == PCAM_NONE) return false;
    Vec3 at;
    f32 yaw = m->pcam_yaw / RAD2DEG, pitch = m->pcam_pitch / RAD2DEG, dist = m->pcam_dist > 0.0F ? m->pcam_dist : p.dist_init;
    if (m->pcam_target == PCAM_STAGE_VIEW) {   // round the match camera's interest, from its own direction and distance
        if (!match) return false;
        at = match->at;
        const f32 vx = match->eye.x - at.x, vy = match->eye.y - at.y, vz = match->eye.z - at.z, len = sqrtf(vx * vx + vy * vy + vz * vz);
        if (len < 1e-3F) return false;
        yaw += atan2f(vx, vz);
        pitch = clampf(pitch + asinf(clampf(vy / len, -1.0F, 1.0F)), -PITCH_FREE / RAD2DEG, PITCH_FREE / RAD2DEG);   // (not over a pole)
        dist = len * dist / p.dist_init;
    } else {
        const Entity *e = NULL;
        if (!has_fighter(w, m->pcam_target, &e)) return false;
        at = fighter_centre(w, e, alpha);
    }
    const f32 cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    at.x += cy * m->pcam_pan_x, at.z -= sy * m->pcam_pan_x, at.y += m->pcam_pan_y;   // (the view's right is (cos yaw, 0, -sin yaw))
    memset(out, 0, sizeof *out);
    out->at = at;
    out->eye = (Vec3){ at.x + dist * cp * sy, at.y + dist * sp, at.z + dist * cp * cy };
    out->fovy_deg = p.fov;
    return true;
}

static void ease_to(CameraPersp *c, const CameraPersp *t, f32 k)
{
    c->eye.x += (t->eye.x - c->eye.x) * k, c->eye.y += (t->eye.y - c->eye.y) * k, c->eye.z += (t->eye.z - c->eye.z) * k;
    c->at.x += (t->at.x - c->at.x) * k, c->at.y += (t->at.y - c->at.y) * k, c->at.z += (t->at.z - c->at.z) * k;
    c->fovy_deg += (t->fovy_deg - c->fovy_deg) * k;
}

bool pausecam_frame(PauseCamDraw *d, const MenuState *m, const World *w, bool paused, f32 alpha, f32 dt_ticks, const CameraPersp *match,
                    CameraPersp *out)
{
    PauseCamParams p;
    pausecam_params(w, m->pcam_target, &p);
    if (dt_ticks < 0.0F) dt_ticks = 0.0F;
    if (dt_ticks > 8.0F) dt_ticks = 8.0F;
    if (paused && p.ok) {
        CameraPersp t;
        if (!pausecam_view(m, w, alpha, match, &t)) t = *match;
        if (!d->on) d->cur = *match, d->cur.up = (Vec3){ 0.0F, 0.0F, 0.0F };   // (from the match camera's pose)
        d->on = d->paused = true;
        d->back_ticks = 0.0F;
        ease_to(&d->cur, &t, 1.0F - powf(1.0F - p.ease, dt_ticks));
        *out = d->cur;
        return true;
    }
    if (!d->on) return false;
    d->paused = false;
    d->back_ticks += dt_ticks;
    ease_to(&d->cur, match, 1.0F - powf(1.0F - p.ease_back, dt_ticks));
    const f32 dx = d->cur.eye.x - match->eye.x, dy = d->cur.eye.y - match->eye.y, dz = d->cur.eye.z - match->eye.z;
    if (d->back_ticks > 60.0F || dx * dx + dy * dy + dz * dz < 0.01F) {   // (there: the match camera again)
        d->on = false;
        return false;
    }
    *out = d->cur;
    return true;
}
