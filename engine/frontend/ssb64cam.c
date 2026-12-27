// ssb64cam.c — SSB64's in-match camera framing (ssb64cam.h).
#include "ssb64cam.h"

#include "debug_world.h"
#include "entrycam.h"
#include "ssb64_game.h"

#include <math.h>

// ref: ssb64 src/gm/gmcamera.c dGMCameraPlayerZoomRanges (by the number of fighters in view)
static const f32 kZoomRange[5] = { 0.0F, 1.5F, 1.32F, 1.16F, 1.0F };
#define CAM_BEHIND 700.0F    // gmCameraUpdateInterests: the box behind a fighter (its lr), in front, and up and down
#define CAM_AHEAD 1000.0F
#define CAM_UPDOWN 700.0F
#define CAM_IDLE_TICKS 120   // gmCameraCalcFighterZoomRange: Wait for 120 ticks zooms in to 0.75
#define CAM_IDLE_ZOOM 0.75F
#define CAM_TAN_HALF_FOV 0.34432761F   // tan(38 / 2 degrees): gmCameraDefaultFuncCamera's gmCameraAdjustFOV(38)
#define CAM_VIEW_ASPECT (300.0F / 220.0F)   // the battle viewport (gmCameraSetViewportDimensions(10, 10, 310, 230))
#define CAM_DIST_MIN 2500.0F   // gmCameraGetClampDimensionsMax
#define CAM_DIST_MAX 30000.0F
#define CAM_OFFSET_Y_OTHER 250.0F   // another game's fighter: the SSB64 fighters' usual cam_offset_y

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

// ref: gmcamera.c gmCameraGetTargetAtY: the interest's y drawn toward 0 as the view widens
static f32 target_at_y(f32 dist)
{
    if (dist > 2000.0F) return 0.0682F;
    if (dist < 1000.0F) return 0.0F;
    return (dist - 1000.0F) / 1000.0F * 0.0682F;
}

bool ssb64cam_box(const World *w, const World *prev, f32 alpha, Vec2 *center, Vec2 *half)
{
    const MatchAssets *as = world_assets(w);
    const Stage *st = world_stage(w);
    if (!as || !st || as->stage_game != SM_GAME_SSB64) return false;
    const f32 k = sm_game_scale(as, SM_GAME_SSB64, w->rules.xg_size);
    if (!(k > 0.0F)) return false;
    // ref: gmcamera.c gmCameraUpdateInterests: the fighters in view (not the dead: camera_mode Ghost), each held inside the
    // stage's camera bounds (gmCameraSetBoundsPosition); a top KO's star point at the camera's top (gmCameraSetDeadUpStarPosition)
    Vec2 pos[SM_MAX_ENTITIES];
    s32 lr[SM_MAX_ENTITIES];
    f32 idle[SM_MAX_ENTITIES];
    s32 n = 0;
    const StageRect *cb = &st->camera, *bz = &st->blast;
    for (s32 i = 0; i < w->nentities && n < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->fighter.role != SM_BODY_LEADER) continue;
        Vec2 p = debug_entity_pos(w, prev, alpha, i);
        p.x /= k, p.y /= k;   // (the stage's units)
        const bool ssb = e->game == SM_GAME_SSB64;
        if (ssb && (e->sm.id == 2 || e->sm.id == 3)) p.y = cb->top;   // (DeadUpStar, DeadUpFall)
        else if (p.x < bz->left || p.x > bz->right || p.y < bz->bottom || p.y > bz->top) continue;
        f32 oy = CAM_OFFSET_Y_OTHER, zz;
        if (ssb) entrycam_ssb64_closeup(w, e, &oy, &zz);
        p.y += oy;
        pos[n] = (Vec2){ clampf(p.x, cb->left, cb->right), clampf(p.y, cb->bottom, cb->top) };
        lr[n] = e->posture.facing < 0 ? -1 : 1;
        idle[n] = ssb && e->sm.id == SSB64_ST_WAIT && e->sm.frame >= CAM_IDLE_TICKS ? CAM_IDLE_ZOOM : 1.0F;
        n++;
    }
    if (n == 0) return false;
    const f32 zoom = kZoomRange[n < 4 ? n : 4];
    f32 l = 65536.0F, r = -65536.0F, b = 65536.0F, t = -65536.0F;
    for (s32 i = 0; i < n; i++) {
        const f32 adj = zoom * idle[i];
        const f32 pl = pos[i].x - (lr[i] < 0 ? CAM_AHEAD : CAM_BEHIND) * adj, pr = pos[i].x + (lr[i] < 0 ? CAM_BEHIND : CAM_AHEAD) * adj;
        if (pl < l) l = pl;
        if (pr > r) r = pr;
        if (pos[i].y - CAM_UPDOWN * adj < b) b = pos[i].y - CAM_UPDOWN * adj;
        if (pos[i].y + CAM_UPDOWN * adj > t) t = pos[i].y + CAM_UPDOWN * adj;
    }
    const f32 hz = (r - l) * 0.5F, vt = (t - b) * 0.5F;
    // ref: gmcamera.c gmCameraGetClampDimensionsMax: the distance that shows the box through the fov, clamped; at the interest the
    // view's half height is that distance times tan(fov / 2)
    const f32 dist = clampf(fmaxf(vt / CAM_TAN_HALF_FOV, hz / (CAM_TAN_HALF_FOV * CAM_VIEW_ASPECT)), CAM_DIST_MIN, CAM_DIST_MAX);
    const f32 hy = dist * CAM_TAN_HALF_FOV;
    const f32 cy = (0.5F - target_at_y(vt < hz ? hz : vt)) * (b + t);
    *center = (Vec2){ (l + r) * 0.5F * k, cy * k };
    *half = (Vec2){ hy * (16.0F / 9.0F) * k, hy * k };
    return true;
}
