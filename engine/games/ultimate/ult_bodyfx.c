#include "ult_bodyfx.h"

#define BF_N 8
static struct { bool used; s32 ent; u64 start; bool elec; u32 len; } s_bf[BF_N];

void ult_bodyfx_hit_len(s32 ent, u64 tick, bool elec, u32 burn_ticks)
{
    for (int k = 0; k < BF_N; k++)
        if (s_bf[k].used && s_bf[k].ent == ent && s_bf[k].start == tick) return;
    int pick = 0;
    for (int k = 0; k < BF_N; k++) {
        if (!s_bf[k].used) { pick = k; break; }
        if (s_bf[k].start < s_bf[pick].start) pick = k;
    }
    s_bf[pick].used = true, s_bf[pick].ent = ent, s_bf[pick].start = tick, s_bf[pick].elec = elec;
    // (claim ult.vfx.body-burn-length, tier 4: Ike's fire (8 repeats, 32 ticks) still tints Fox at 27 ticks, Mario's fireball (12 ticks) is gone by 24: the glow is the burn plus a
    // 14 tick tail, at least the 26 ticks fitted first)
    s_bf[pick].len = burn_ticks + 14u < 26u ? 26u : burn_ticks + 14u;
}

// ref: Eden frames ult11/s_burnbg (Mario's fireball on Fox, hit request tick 376): the body glows orange at 386, brown-red at 392, normal by 400.
// The ramp holds 4 ticks, then falls over 22 (claim ult.vfx.body-burn).
bool ult_bodyfx_tint(s32 ent, u64 tick, f32 rgb[3])
{
    f32 best = 0.0F;
    bool elec = false;
    for (int k = 0; k < BF_N; k++) {
        if (!s_bf[k].used || s_bf[k].ent != ent || tick < s_bf[k].start) continue;
        f32 age = (f32)(tick - s_bf[k].start);
        f32 a = 1.0F - (age - ((f32)s_bf[k].len - 22.0F)) / 22.0F;
        a = a > 1.0F ? 1.0F : a;
        if (a > best) best = a, elec = s_bf[k].elec;
    }
    if (best <= 0.0F) return false;
    static const f32 fire[3] = { 1.0F, 0.42F, 0.22F }, el[3] = { 0.66F, 0.5F, 1.0F };
    const f32 *t = elec ? el : fire;
    for (int c = 0; c < 3; c++) rgb[c] = 1.0F + (t[c] - 1.0F) * best;
    return true;
}

// ref: Switch trace mv_cstick_hold_mario (the game's 13 hurtboxes against the sim's unshaken ones, rigid to 0.05): the model moves by an irregular vector in x and y each tick
// of the hold, about 0.45 (rms) over its first 9 frames (the request's own start), 0.1 .. 0.2 at frames 10 .. 30, growing with the charge to 0.5 near its end, and still from
// the charge's max on (466 .. 600: none past frame 60 while the hold goes on). The game's series is a native table (not read): the size per frame is fitted, the sign and
// direction are a hash of the tick and port (claim ult.vfx.charge-shake).
bool ult_charge_shake(u32 hold_frame, f32 hold_max, u64 tick, s32 port, f32 out[2])
{
    if (hold_frame == 0 || hold_max <= 0.0F || (f32)hold_frame >= hold_max) return false;
    f32 r = (f32)hold_frame / hold_max;
    f32 rms = hold_frame < 9 ? 0.45F : 0.08F + 0.42F * r * r;
    f32 amp = rms * 1.7320508F;   // (a uniform spread of +-amp has that rms)
    u32 h = (u32)tick * 0x9E3779B1u ^ (u32)(port + 1) * 0x85EBCA77u;
    for (int k = 0; k < 2; k++) {
        h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
        out[k] = ((f32)(h >> 8) * (1.0F / 8388608.0F) - 1.0F) * amp;
    }
    return true;
}
