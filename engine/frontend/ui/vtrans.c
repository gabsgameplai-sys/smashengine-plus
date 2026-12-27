// vtrans.c — the match-end transition's timing (vtrans.h). No libm.
#include "vtrans.h"

#include "mlgcine.h"

#include <stdlib.h>

#include "paperfx.h"   // (pf_sin, pf_cos: no libm here)
#include "sm_assets.h"  // (GameId)

static f32 clamp01(f32 v) { return v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v; }

// 1 - (1 - u)^p for p >= 1 (whole powers multiplied, the fraction blended linearly): no libm.
static f32 ease_out(f32 u, f32 p)
{
    const f32 v = 1.0F - clamp01(u);
    f32 r = 1.0F;
    s32 n = (s32)p;
    for (s32 i = 0; i < n; i++) r *= v;
    const f32 frac = p - (f32)n;
    if (frac > 0.0F) r = r * (1.0F - frac) + r * v * frac;
    return 1.0F - r;
}

VtFrame vtrans_at_mode(u32 timer, f32 alpha, bool frame_only)
{
    VtFrame f = { VT_NONE, 1.0F, 0.0F, 0.0F, 0.0F };
    if (timer == 0) return f;
    const f32 t = (f32)timer + clamp01(alpha), from = (f32)VT_START, dark_at = (f32)VT_DARK_AT;
    if (t < from) {   // the victory lap: the live game
        f.phase = VT_LAP;
        return f;
    }
    if (frame_only) {   // the live frame alone, whole, dimming in a straight line to black
        f.phase = t < dark_at ? VT_BURST : VT_DARK;
        f.copy = 1.0F - clamp01((t - from) / (dark_at - from));
        return f;
    }
    if (t >= dark_at) {
        f.phase = VT_DARK, f.burst = 1.0F, f.drift = 1.0F;
        return f;
    }
    f.burst = ease_out((t - from) / (f32)VT_BURST_TICKS, VT_BURST_EASE);
    f.phase = t < from + (f32)VT_BURST_TICKS ? VT_BURST : VT_DRIFT;
    f.wire = 1.0F;
    f.drift = clamp01((t - from) / (dark_at - from));
    return f;
}

bool vtrans_frame_only(void)
{
    static s32 frame_only = -1;
    if (frame_only < 0) frame_only = getenv("SM_VTRANS_FRAME") != NULL;
    return frame_only != 0;
}

VtFrame vtrans_at(u32 timer, f32 alpha) { return vtrans_at_mode(timer, alpha, vtrans_frame_only()); }

// --- light mode ---------------------------------------------------------------------------------------------------------

VtFrame vtrans_at_light(u32 timer, f32 alpha)
{
    VtFrame f = { VT_NONE, 1.0F, 0.0F, 0.0F, 0.0F };
    if (timer == 0) return f;
    f.phase = (f32)timer + clamp01(alpha) < (f32)VT_START ? VT_LAP : VT_FREEZE;
    return f;
}

bool vtrans_light_at(u32 rtick, f32 alpha, f32 *progress)
{
    const f32 p = ((f32)rtick + clamp01(alpha)) / (f32)VTL_TICKS;
    if (p >= 1.0F) return false;
    if (progress) *progress = p;
    return true;
}

static u32 hash_u(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}
static f32 hash_f(u32 x) { return (f32)(hash_u(x) >> 8) / 16777216.0F; }

u32 vtrans_light_kind(u32 seed) { return hash_u(seed ^ 0x1167u) % VTL_KINDS; }

static f32 smooth(f32 x) { x = clamp01(x); return x * x * (3.0F - 2.0F * x); }

s32 vtrans_light_pieces(u32 kind, u32 seed, f32 p, f32 aspect, VtPiece *out, s32 max)
{
    const f32 HALF_PI = 1.57079633F;
    s32 n = 0;
    p = clamp01(p);
    (void)aspect;
    if (kind % VTL_KINDS == 0) {   // DOORS (SSB64 Kannon: two halves swinging open on their outer edges, ROTY 0 to +-pi)
        const f32 th = HALF_PI * p * p;   // (accelerating: a door pushed open)
        const f32 c = pf_cos(th), sn = pf_sin(th);
        for (s32 i = 0; i < 2 && n < max; i++) {
            const f32 hinge = i == 0 ? 0.0F : 1.0F, rest = i == 0 ? 0.25F : 0.75F;
            VtPiece *q = &out[n++];
            q->u0 = i == 0 ? 0.0F : 0.5F, q->u1 = i == 0 ? 0.5F : 1.0F, q->v0 = 0.0F, q->v1 = 1.0F;
            q->dx = (hinge + (rest - hinge) * c) - rest, q->dy = 0.0F, q->rot = 0.0F;
            q->sx = c, q->sy = 1.0F + 0.14F * sn, q->a = 1.0F;   // (the free edge swings toward the viewer: it grows a little)
            if (th >= HALF_PI - 0.001F) q->a = 0.0F;
        }
    } else if (kind % VTL_KINDS == 1) {   // BLINDS (Sudare1: vertical strips each turning edge-on, one after another)
        const s32 N = 12;
        for (s32 i = 0; i < N && n < max; i++) {
            const f32 d = 0.45F * (f32)i / (f32)(N - 1), q0 = clamp01((p - d) / 0.55F), th = HALF_PI * smooth(q0);
            VtPiece *q = &out[n++];
            q->u0 = (f32)i / (f32)N, q->u1 = (f32)(i + 1) / (f32)N, q->v0 = 0.0F, q->v1 = 1.0F;
            q->dx = q->dy = q->rot = 0.0F, q->sx = pf_cos(th), q->sy = 1.0F, q->a = th >= HALF_PI - 0.001F ? 0.0F : 1.0F;
        }
    } else if (kind % VTL_KINDS == 2) {   // BLOCKS (Block: a grid of blocks coming away and falling, each in its own time)
        const s32 NX = 8, NY = 6;
        for (s32 j = 0; j < NY; j++)
            for (s32 i = 0; i < NX && n < max; i++) {
                const u32 h = (u32)(j * NX + i) * 2654435761u ^ seed;
                const f32 d = 0.5F * (0.6F * hash_f(h) + 0.4F * (f32)(NX - 1 - i + j) / (f32)(NX + NY - 2)), q0 = clamp01((p - d) / 0.5F);
                VtPiece *q = &out[n++];
                q->u0 = (f32)i / (f32)NX, q->u1 = (f32)(i + 1) / (f32)NX, q->v0 = (f32)j / (f32)NY, q->v1 = (f32)(j + 1) / (f32)NY;
                q->dx = (hash_f(h + 1u) - 0.5F) * 0.25F * q0;
                q->dy = q0 * q0 * 1.25F;
                q->rot = (hash_f(h + 2u) - 0.5F) * 3.0F * q0;
                q->sx = q->sy = 1.0F;
                q->a = 1.0F - smooth((q0 - 0.75F) / 0.25F);
            }
    } else {   // FALLING BOARD (Gakubuchi: the whole picture comes off its hook, swings and drops)
        const f32 side = (hash_u(seed ^ 0x6A6Bu) & 1u) ? 1.0F : -1.0F, q0 = smooth(p);
        VtPiece *q = &out[n++];
        q->u0 = 0.0F, q->v0 = 0.0F, q->u1 = 1.0F, q->v1 = 1.0F;
        q->dx = side * 0.10F * p * p, q->dy = p * p * p * 1.4F, q->rot = side * 0.55F * q0 * q0, q->sx = q->sy = 1.0F, q->a = 1.0F;
    }
    return n;
}

// --- the stage game's own match end (vtrans.h VTE_*) --------------------------------------------------------------------

// The old day match ends (the light mode's photo pieces, Ultimate's and Smash 4's own ends) are behind a dev switch since the day scene (the finishing
// blow, fsession.c): by day the engine's wireframe fade-out ends the match as by night. $SM_DAY_CLASSIC=1 brings them back (this machine; never in a room).
bool vtrans_day_classic(void)
{
    static int v = -1;
    if (v < 0) v = getenv("SM_DAY_CLASSIC") && atoi(getenv("SM_DAY_CLASSIC")) != 0;
    return v != 0;
}

u32 vtrans_end_kind_for(s32 stage_game, bool night)
{
    static int wire = -1;   // $SM_DAY_WIRE=1 (development, this machine only, never in a room: the kind is synced): the day end as it was, the wireframe
    if (wire < 0) wire = getenv("SM_DAY_WIRE") && atoi(getenv("SM_DAY_WIRE")) != 0;
    if (night || (wire && !vtrans_day_classic())) return VTE_ENGINE;
    if (!vtrans_day_classic()) return VTE_DAY;
    return stage_game == SM_GAME_ULTIMATE ? VTE_ULT : stage_game == SM_GAME_SM4SH ? VTE_SM4SH : VTE_ENGINE;
}

u32 vtrans_end_ticks(u32 kind, u32 full) { return kind == VTE_ULT ? VTE_ULT_TICKS + full : kind == VTE_SM4SH ? VTE_SM4SH_TICKS : VT_GAME_TICKS; }
u32 vtrans_end_lap_end(u32 kind, u32 full)
{
    return kind == VTE_ULT ? VTE_ULT_LAP + full : kind == VTE_SM4SH ? VTE_SM4SH_LAP : kind == VTE_DAY ? VT_GAME_TICKS : VT_LAP_END;
}
// (VTE_DAY: the step that opens the results, so the handoff and the results come in one step and no frame shows the World between them)
u32 vtrans_end_handoff(u32 kind, u32 full)
{
    return kind == VTE_ULT ? VTE_ULT_COVER + full : kind == VTE_SM4SH ? VTE_SM4SH_COVER : kind == VTE_DAY ? VT_GAME_TICKS + 1u : VT_LAP_END + 1u;
}
u32 vtrans_end_full(u32 kind, u32 lead) { return kind == VTE_ULT && lead < VTE_ULT_FULL ? VTE_ULT_FULL - lead : 0u; }

bool vtrans_end_steps(u32 kind, u32 full, u32 t)
{
    if (t == 0 || t > vtrans_end_lap_end(kind, full)) return false;
    if (kind == VTE_ULT) return t <= full || (t - full) % 4u == 0;   // (the full-pace records, then Standby frames 1 .. 25, 4 frames each)
    if (kind == VTE_SM4SH) {
        if (t <= VTE_SM4SH_FREEZE) return false;          // (the freeze)
        if (t <= VTE_SM4SH_FREEZE + 11u) return true;     // (Standby frames 15 .. 25)
        return t >= VTE_SM4SH_FREEZE + 15u && (t - (VTE_SM4SH_FREEZE + 15u)) % 4u == 0;   // (26 .. 44: t 25, 29 .. 97)
    }
    if (kind == VTE_DAY) return t % VTE_DAY_SLOW == 0;   // (the slow motion: t 3, 6 .. 132)
    return true;
}

u32 vtrans_end_lag(u32 kind, u32 full, u32 t)
{
    (void)full;
    if (kind != VTE_DAY || t <= 1u) return 0u;
    const u32 n = (t > VT_GAME_TICKS + 1u ? VT_GAME_TICKS + 1u : t) - 1u;   // (the lap ticks before this one)
    return n - n / VTE_DAY_SLOW;
}

VtEndFrame vtrans_end_at(u32 kind, u32 full, u32 t, f32 alpha)
{
    VtEndFrame f = { 0.0F, 0.0F, -1.0F, 0.0F };
    if (t == 0) return f;
    if (kind == VTE_ULT) {
        if (t <= full) return f;
        t -= full;   // (the ink and the card after the quarter-pace records, wherever they ended)
    }
    const f32 x = (f32)t + clamp01(alpha);
    if (kind == VTE_ULT) {
        const f32 from = (f32)VTE_ULT_LAP + 1.0F, cover = (f32)VTE_ULT_COVER;
        if (x < from) return f;
        f.wipe = clamp01((x - from) / (cover - from));
        if (x >= cover) {
            f.card = 1.0F;
            f.mark = x - cover > 55.0F ? 55.0F : x - cover;   // (the "in" animation's first part, held at 55 to the results)
            f.mark_a = clamp01(f.mark / 5.0F);
        }
    } else if (kind == VTE_SM4SH) {
        const f32 from = (f32)VTE_SM4SH_LAP + 1.0F, cover = (f32)VTE_SM4SH_COVER;
        if (x < from) return f;
        f.wipe = clamp01((x - from) / (cover - from));
        f.card = x >= cover ? 1.0F : 0.0F;
    }
    return f;
}

VtEndFrame vtrans_end_results_at(u32 kind, u32 rtick, f32 alpha)
{
    VtEndFrame f = { 0.0F, 0.0F, -1.0F, 0.0F };
    const f32 x = (f32)rtick + clamp01(alpha);
    if (x >= (f32)VTE_RES_TICKS) return f;
    if (kind == VTE_ULT) {
        f.card = 1.0F - clamp01(x / 10.0F);   // (info_result_fade "in": the ground's alpha 255 -> 0 over 10 frames)
        f.mark = 55.0F + x;                    // (frames 55 .. 95: to the top left, a third of its size)
        f.mark_a = 1.0F - clamp01((x - 20.0F) / 20.0F);
    } else if (kind == VTE_SM4SH) {
        f.card = 1.0F - clamp01(x / 10.0F);
    }
    return f;
}

// --- the final blow's close-up (vtrans.h VTC_*) -------------------------------------------------------------------------

u32 vtrans_closeup_kind_for(s32 stage_game, bool night)
{
    if (night) return VTC_NONE;
    // Ultimate's finish camera (VTC_ULT) is off (2026-12-24: not faithful enough to keep); its timing below stays for a better one.
    return stage_game == SM_GAME_SM4SH ? VTC_SM4SH : VTC_NONE;
}

u32 vtrans_closeup_len(u32 kind) { return kind == VTC_ULT ? VTC_ULT_LEN : kind == VTC_MLG ? mlgcine_start(MLG_RESUME) - 1u : 0u; }
u32 vtrans_closeup_sign(u32 kind) { return kind == VTC_ULT ? VTC_ULT_SIGN : 0u; }

bool vtrans_closeup_steps(u32 kind, u32 c)
{
    if (kind != VTC_ULT || c == 0 || c > VTC_ULT_LEN) return true;
    if (c <= VTC_ULT_ZOOM) return true;                                    // (the camera closing in: full pace)
    if (c < VTC_ULT_CUT) return (c - VTC_ULT_ZOOM) % VTC_ULT_SLOW == 0;   // (an eighth: c 16, 24 .. 48)
    if (c == VTC_ULT_CUT) return true;                                     // (the camera's last record, the stop cut in the game)
    return (c - VTC_ULT_CUT) % VTC_ULT_END_MUL == 0;                      // (a quarter: c 53, 57)
}

f32 vtrans_closeup_cam(u32 kind, u32 c, f32 alpha, u32 stop)
{
    const f32 x = (f32)c + clamp01(alpha);
    if (kind == VTC_ULT) {
        // (claim ult.end.finish-camera: the camera goes straight from the match's pose to the close-up's over the zoom's records, holds,
        // and at the cut the match camera goes on from the close-up's pose: its eye follows at 0.15 a record, so what is left of the
        // close-up shrinks by 0.85 with each record the game steps after the cut)
        if (c < VTC_ULT_CUT) return clamp01(x / (f32)VTC_ULT_ZOOM);
        f32 w = 1.0F;
        for (u32 k = VTC_ULT_CUT + 1u; k <= c && w > 1e-4F; k++)
            if (vtrans_closeup_steps(kind, k)) w *= 0.85F;
        return vtrans_closeup_steps(kind, c + 1u) ? w * (1.0F - 0.15F * clamp01(alpha)) : w;
    }
    if (kind == VTC_SM4SH) {
        const f32 hold = (f32)(stop > 0 ? stop : 1u);
        if (x <= hold) {
            const f32 v = 1.0F - clamp01(x / (f32)VTC_SM4SH_IN);
            return 1.0F - v * v;
        }
        const f32 u = clamp01((x - hold) / (f32)VTC_SM4SH_OUT);
        return 1.0F - u * u * (3.0F - 2.0F * u);
    }
    return 0.0F;
}

f32 vtrans_closeup_dolly(u32 kind, u32 c, f32 alpha)
{
    (void)kind, (void)c, (void)alpha;
    return 1.0F;   // (Ultimate's zoom is vtrans_closeup_cam's straight move from the match camera: claim ult.end.finish-camera)
}

f32 vtrans_closeup_backdrop(u32 kind, u32 c, f32 alpha)
{
    (void)alpha;
    return kind == VTC_ULT && c < VTC_ULT_CUT ? 1.0F : 0.0F;   // (the burst stands with the close-up, cut with it)
}
