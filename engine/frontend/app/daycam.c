// daycam.c — the day victory scene's camera (daycam.h).
#include "daycam.h"

#include <math.h>
#include <string.h>

#include "gameend.h"
#include "sm_player.h"

#define DEG 0.017453292F
#define DC_FOV 30.0F

static struct {
    bool on;
    u32 match;
    Vec3 at;
    f32 half, yaw;
    u32 last_t;
} C;

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

bool daycam_camera(const FSession *s, f32 alpha, f32 aspect, CameraPersp *cp)
{
    if (!s || s->st.phase != SESSION_MATCH || !s->st.dh.on) return false;   // (the app draws the scene as a match: main.c day_scene)
    const World *w = &s->sim.world;
    const DayHitPlan *dh = &s->st.dh;
    const Entity *ew = player_active_c(w, dh->win), *ev = player_active_c(w, dh->vic);
    Vec3 cw, cv;
    f32 hw = 0.0F, hv = 0.0F;
    if (!ew || !gameend_body_box(w, entity_index(w, ew), alpha, &cw, &hw)) return false;
    const bool have_v = ev && ev->kind == SM_KIND_FIGHTER && gameend_body_box(w, entity_index(w, ev), alpha, &cv, &hv) && !w->rules.out[dh->vic];
    if (!have_v) cv = cw, hv = hw;
    const u32 t = s->st.timer;
    // what the shot is on: the pair until just after the contact, the victim's flight, then the winner
    const f32 follow = have_v && dh->ok ? clampf(((f32)dh->hit + 40.0F - (f32)t) / 20.0F, 0.0F, 1.0F) : 0.0F;
    f32 fl = 0.0F;   // the launch: the victim alone
    if (have_v && dh->ok && t > dh->hit + 20) fl = clampf(((f32)(dh->ko != DH_NO ? dh->ko : dh->hit + 120) - (f32)t) / 30.0F, 0.0F, 1.0F);
    Vec3 tgt = { cw.x, cw.y, cw.z };
    f32 tall = hw, span = 0.0F;
    if (follow > 0.0F || fl > 0.0F) {
        const Vec3 mid = { (cw.x + cv.x) * 0.5F, (cw.y + cv.y) * 0.5F, (cw.z + cv.z) * 0.5F };
        const f32 pw = follow > 0.0F ? follow : 0.0F;
        tgt = (Vec3){ cw.x + (mid.x - cw.x) * pw, cw.y + (mid.y - cw.y) * pw, cw.z + (mid.z - cw.z) * pw };
        if (fl > 0.0F && follow <= 0.0F) tgt = (Vec3){ cw.x + (cv.x - cw.x) * 0.6F * fl, cw.y + (cv.y - cw.y) * 0.6F * fl, cw.z };
        tall = hw > hv ? hw : hv;
        span = fabsf(cw.x - cv.x) * (follow > 0.0F ? 1.0F : 0.6F * fl) + (follow > 0.0F ? tall : 0.0F);
    }
    // presets (borrowed from the night cut-outs, nightcutout.c): a low hero shot of the winner before the blow, the pair framed square at the contact, the victim's launch
    // close; the face check: the camera sits on the side the winner faces, so its view direction is the nearest of the candidates to the head's forward axis
    const f32 pre = dh->ok && t + 30 < dh->hit ? clampf(((f32)dh->hit - 30.0F - (f32)t) / 30.0F, 0.0F, 1.0F) : 0.0F;
    f32 half = (1.35F - 0.30F * pre) * tall;
    const f32 need = 0.62F * span / (aspect > 0.1F ? aspect : 1.0F);
    if (need > half) half = need;
    if (!C.on || C.match != s->st.match_count || t < C.last_t) {
        C.on = true, C.match = s->st.match_count, C.at = tgt, C.half = half;
        C.yaw = 0.0F;
    }
    {   // the face check: the candidate yaws (front three-quarter on either side, square, side-on) scored by their view direction against the winner's forward axis (its facing in x)
        static const f32 kYaw[4] = { 0.38F, -0.38F, 0.0F, 1.2F };
        const f32 fwd = ew->posture.facing < 0 ? -1.0F : 1.0F;
        f32 best = -2.0F, yaw = 0.0F;
        for (u32 i = 0; i < 4; i++) {
            const f32 sd = i == 3 ? fwd : kYaw[i] < 0 ? -1.0F : 1.0F;
            const f32 dir = sinf(i == 3 ? 1.2F * fwd : kYaw[i]) * fwd;   // (the view's x against the forward axis; a view from behind the head scores negative and is rejected)
            const f32 sc = dir - (i == 2 ? 0.2F : 0.0F) - (i == 3 ? 0.25F : 0.0F) + 0.0F * sd;
            if (dir > 0.0F && sc > best) best = sc, yaw = i == 3 ? 1.2F * fwd : kYaw[i];
        }
        C.yaw += (yaw - C.yaw) * 0.12F;
    }
    C.last_t = t;
    const f32 k = 0.18F;
    C.at = (Vec3){ C.at.x + (tgt.x - C.at.x) * k, C.at.y + (tgt.y - C.at.y) * k, C.at.z + (tgt.z - C.at.z) * k };
    C.half += (half - C.half) * k;
    const f32 dist = C.half / 0.26794919F;   // (tan 15 degrees: the 30 degree field of view)
    const f32 pitch = 0.10F - 0.16F * pre + 0.04F * fl;
    cp->at = C.at;
    cp->eye = (Vec3){ C.at.x + dist * cosf(pitch) * sinf(C.yaw), C.at.y + dist * sinf(pitch), C.at.z + dist * cosf(pitch) * cosf(C.yaw) };
    cp->fovy_deg = DC_FOV;
    cp->up = (Vec3){ 0, 1, 0 };
    return true;
}
