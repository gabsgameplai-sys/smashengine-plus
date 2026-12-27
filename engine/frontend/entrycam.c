// entrycam.c — the generic games' pre-match camera (see entrycam.h).
#include "entrycam.h"

#include <math.h>
#include <string.h>

#include "sm_start.h"
#include "ssb64_game.h"

#define EC_MAX_SHOTS 8

typedef struct Shot {
    f32 from;      // the tick the camera turns to this shot
    Vec2 at;       // the box's centre (canonical)
    f32 half_y;    // and half height
} Shot;

// --- SSB64: ifCommonEntryFocusThread's variant 2 -----------------------------------------------------------------------------------

// ref: src/relocData/<n>_<Name>Main.c FTAttributes cam_offset_y / closeup_camera_zoom of the twelve (by fighter kind)
static const f32 kSsb64CamOffsetY[12] = { 250, 250, 250, 250, 250, 250, 250, 250, 160, 150, 160, 140 };
static const f32 kSsb64CloseupZoom[12] = { 1600, 1600, 2000, 1850, 1700, 1700, 2000, 1850, 1570, 1650, 1600, 1600 };
#define SSB64_ZOOM_FOV_HALF_TAN 0.24932800F   // tan(28 / 2 degrees): gmCameraSetStatusPlayerZoom's fov
#define SSB64_ZOOM_RATE 0.1F                  // gmCameraPan / func_ovl2_8010C5C0 / gmCameraAdjustFOV: 10 % of the way a tick
#define SSB64_ZOOM_AFTER 30                   // the zoom comes 30 ticks after the fighter's Appear
#define SSB64_ZOOM_LAST 60                    // and the last one lasts 60 before gmCameraSetStatusDefault

bool entrycam_ssb64_closeup(const World *w, const Entity *e, f32 *offset_y, f32 *zoom)
{
    if (!e || e->game != SM_GAME_SSB64) return false;
    s32 kind = ssb64_char(w, e)->base.kind;
    if (kind < 0 || kind >= 12) kind = 0;
    *offset_y = kSsb64CamOffsetY[kind], *zoom = kSsb64CloseupZoom[kind];
    return true;
}

static s32 ssb64_shots(const World *w, Shot *s, f32 *end)
{
    const MatchAssets *as = world_assets(w);
    s32 n = 0, last_start = -1;
    for (s32 i = 0; i < w->nentities && n < EC_MAX_SHOTS; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SSB64 || e->fighter.role != SM_BODY_LEADER) continue;
        const SSB64Ext *x = (const SSB64Ext *)e->game_ext;
        if (x->entry_focus != 2) return 0;   // (the schedule is drawn once for the match: every fighter has the same)
        s32 kind = ssb64_char(w, e)->base.kind;
        if (kind < 0 || kind >= 12) kind = 0;
        f32 k = sm_game_scale(as, SM_GAME_SSB64, w->rules.xg_size);
        s[n].from = (f32)(x->entry_start + SSB64_ZOOM_AFTER);
        s[n].at = (Vec2){ e->posture.pos.x * k, (e->posture.pos.y + kSsb64CamOffsetY[kind]) * k };
        s[n].half_y = kSsb64CloseupZoom[kind] * SSB64_ZOOM_FOV_HALF_TAN * k;
        last_start = x->entry_start;
        n++;
    }
    *end = (f32)(last_start + SSB64_ZOOM_AFTER + SSB64_ZOOM_LAST);
    return n;
}

// --- Smash 4 and Ultimate: the close view of each player in turn ---------------------------------------------------------------

// The close view (the Cemu and Eden captures of the match start on Final Destination: claims sm4sh.entry.camera,
// ult.entry.camera): the eye 92.03 in front of the player and 24 above its feet, looking 6.8 degrees down at a 30 degree fov:
// at the player's plane the view's middle is 13 above the feet and its half height 24.8.
#define S4U_VIEW_UP 13.0F
#define S4U_VIEW_HALF 24.8F
#define S4U_RATE 0.2F        // 20 % of the way a tick, to the next player and back to the stage
typedef struct S4uTiming {
    s32 after;   // a shot of player k > 0 starts this long after its entrance
    s32 hold;    // the last shot lasts this long before the camera goes back to the stage
} S4uTiming;
// Ultimate: the pan to port 1 starts on tick 83 (its ENTRY 35 + 48), the return to the stage on 164 (the Eden captures:
// the camera of every tick, 0.8 of the way left each tick). Smash 4's capture (Cemu's draw log, frames without ticks, some
// dropped) has the same shape, 70 frames between the two moves: taken as Ultimate's from its own ENTRY ticks (12 and 43).
static const S4uTiming kSm4shTiming = { 48, 81 };
static const S4uTiming kUltTiming = { 48, 81 };

static s32 s4u_shots(const World *w, GameId game, const S4uTiming *tm, Shot *s, f32 *end)
{
    const MatchAssets *as = world_assets(w);
    f32 k = sm_game_scale(as, game, w->rules.xg_size);
    s32 n = 0;
    for (s32 port = 0; port < SM_MAX_PORTS && n < EC_MAX_SHOTS; port++)
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_FIGHTER || e->fighter.port != port || e->fighter.role != SM_BODY_LEADER) continue;
            f32 ke = sm_game_scale(as, e->game, w->rules.xg_size);
            // (its entrance tick: World.entry_tick; the first player's shot is there from the start)
            s[n].from = n == 0 ? -1.0F : (f32)w->entry_tick[port] + (f32)tm->after;
            s[n].at = (Vec2){ e->posture.pos.x * ke, e->posture.pos.y * ke + S4U_VIEW_UP * k };
            s[n].half_y = S4U_VIEW_HALF * k;
            n++;
            break;
        }
    *end = n ? s[n - 1].from + (f32)tm->hold : 0.0F;
    return n;
}

// The camera on tick t: from the base box, each shot's target approached at `rate` a tick from its start (the first one, from < 0,
// already reached), then the base again from `end`.
static bool run_shots(const Shot *s, s32 n, f32 end, f32 rate, f32 t, Vec2 base_c, Vec2 base_h, Vec2 *c, Vec2 *h)
{
    if (n <= 0 || t < s[0].from) return false;
    Vec2 cc = base_c;
    f32 hy = base_h.y;
    f32 keep = 1.0F - rate;
    for (s32 i = 0; i < n && t >= s[i].from; i++) {
        f32 until = i + 1 < n ? s[i + 1].from : end;
        if (until > t) until = t;
        f32 d = until - s[i].from;
        f32 f = s[i].from < 0.0F ? 0.0F : powf(keep, d > 0.0F ? d : 0.0F);   // (a first shot that starts the match: already there)
        cc.x = s[i].at.x + (cc.x - s[i].at.x) * f;
        cc.y = s[i].at.y + (cc.y - s[i].at.y) * f;
        hy = s[i].half_y + (hy - s[i].half_y) * f;
    }
    if (t > end) {   // back to the base framing
        f32 f = powf(keep, t - end);
        if (f < 0.002F) return false;
        cc.x = base_c.x + (cc.x - base_c.x) * f;
        cc.y = base_c.y + (cc.y - base_c.y) * f;
        hy = base_h.y + (hy - base_h.y) * f;
    }
    *c = cc;
    *h = (Vec2){ hy * (base_h.y > 0.0F ? base_h.x / base_h.y : 16.0F / 9.0F), hy };
    return true;
}

bool entrycam_box(const World *w, f32 t, Vec2 base_c, Vec2 base_h, Vec2 *c, Vec2 *h)
{
    if (!w || !w->go_tick || t >= (f32)w->go_tick) return false;   // (the live match's countdown only)
    const MatchAssets *as = world_assets(w);
    if (!as) return false;
    Shot s[EC_MAX_SHOTS];
    f32 end = 0.0F;
    s32 n;
    switch (as->stage_game) {
    case SM_GAME_SSB64:
        n = ssb64_shots(w, s, &end);
        return run_shots(s, n, end, SSB64_ZOOM_RATE, t, base_c, base_h, c, h);
    case SM_GAME_SM4SH:
        n = s4u_shots(w, SM_GAME_SM4SH, &kSm4shTiming, s, &end);
        return run_shots(s, n, end, S4U_RATE, t, base_c, base_h, c, h);
    case SM_GAME_ULTIMATE:
        n = s4u_shots(w, SM_GAME_ULTIMATE, &kUltTiming, s, &end);
        return run_shots(s, n, end, S4U_RATE, t, base_c, base_h, c, h);
    default:
        return false;
    }
}
