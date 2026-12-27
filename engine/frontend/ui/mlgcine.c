// mlgcine.c — the MLG final blow's timeline (mlgcine.h).
#include "mlgcine.h"

// The player's beats (song milliseconds), marked in the rhythm studio on 2026-12-21: the chart "GET BLAZED (cinematic)"
// (<cache>/themes/rhythm/mlg_media_music_get_blazed_ogg.toml, [beats] ms). Copied here: the chart is never read at run time.
static const f32 kBeatMs[MLG_NBEATS] = {
    34067.7F, 34762.6F, 35468.0F, 36173.3F, 36880.0F, 37570.0F, 38275.0F, 38960.4F, 39700.0F,   // FALL x3, RUN x3, RUNUP, the take-off, SPIN
    42135.1F, 42477.5F, 42837.1F, 43187.3F, 43542.5F, 43880.0F, 44245.0F, 44589.9F, 44942.2F,   // in the scope; the last is the shot
};

f32 mlgcine_beat(s32 i) { return kBeatMs[i < 1 ? 0 : i > MLG_NBEATS ? MLG_NBEATS - 1 : i - 1] / 1000.0F; }

// Each shot's start in the song, in hundredths of a second (whole numbers: the ticks below are exact on every machine). FALL, RUN, RUNUP and SPIN
// start on the player's beats 1, 4, 7 and 9 (the tick nearest each, within 9 ms), NOSCOPE on beat 18; POV keeps its time (the scope coming into
// focus was not moved); REPLAY is two beats after the shot (45.64 s, a strong onset of the song at 45.65); RETURN and RESUME are the song's own.
static const u32 kAt[MLG_SHOTS] = {
    [MLG_FREEZE] = 1800, [MLG_STILLS] = 2250, [MLG_FALL] = 3407, [MLG_RUN] = 3617, [MLG_RUNUP] = 3828, [MLG_SPIN] = 3970,
    [MLG_POV] = 4200, [MLG_NOSCOPE] = 4495, [MLG_REPLAY] = 4565, [MLG_RETURN] = 5000, [MLG_RESUME] = 5128,
};

// The stills' cuts (song hundredths of a second): the even division of 22.50 .. 33.75 s (1.875 s each) moved to the strong onsets of get_blazed.ogg
// nearest each, every one within 0.25 s of its even place (measured offline: a 5 ms flux of the 20 ms RMS, full band; the onsets at 24.26, 26.37,
// 28.13, 29.89 and 32.00 s, which the list's hundredths round up by a hundredth: the flux's window starts just before the attack). The last still runs on
// to FALL's start (the player's first beat, 34.07 s; it ended at 33.75 before).
static const u32 kStillAt[MLG_NSTILLS + 1] = { 2250, 2427, 2638, 2814, 2990, 3201, 3407 };

static u32 song_ticks(u32 hundredths) { return ((hundredths - 1800u) * 60u + 50u) / 100u; }

u32 mlgcine_still_start(s32 i)
{
    return song_ticks(kStillAt[i < 0 ? 0 : i > MLG_NSTILLS ? MLG_NSTILLS : i]);
}

u32 mlgcine_start(MlgShot shot)
{
    if (shot <= MLG_FREEZE || shot >= MLG_SHOTS) return 0;
    return ((kAt[shot] - kAt[MLG_FREEZE]) * 60u + 50u) / 100u;
}

MlgCine mlgcine_at(u32 c, f32 alpha)
{
    const f32 a = alpha < 0.0F ? 0.0F : alpha > 1.0F ? 1.0F : alpha, x = (f32)c + a;
    MlgCine m = { MLG_FREEZE, 0, 0.0F, 0.0F, MLG_SONG_AT + x / 60.0F };
    for (s32 k = MLG_FREEZE; k < MLG_SHOTS; k++)
        if (c >= mlgcine_start((MlgShot)k)) m.shot = (MlgShot)k;
    f32 from = (f32)mlgcine_start(m.shot), len = 0.0F;
    if (m.shot < MLG_RESUME) len = (f32)mlgcine_start((MlgShot)(m.shot + 1)) - from;
    if (m.shot == MLG_STILLS) {
        m.still = 0;
        while (m.still < MLG_NSTILLS - 1 && x >= (f32)mlgcine_still_start(m.still + 1)) m.still++;
        from = (f32)mlgcine_still_start(m.still), len = (f32)mlgcine_still_start(m.still + 1) - from;
    }
    m.sec = (x - from) / 60.0F;
    m.u = len > 0.0F ? (x - from) / len : 0.0F;
    if (m.u > 1.0F) m.u = 1.0F;
    return m;
}

bool mlgcine_steps(u32 c, u32 stop)
{
    const u32 cut = mlgcine_start(MLG_STILLS);
    if (c >= mlgcine_start(MLG_RESUME)) return true;
    if (c == 0 || c >= cut) return false;
    u32 n = stop > 2u ? stop - 2u : 0u;   // the stop's records to spend, at most a twelfth of real time
    if (n > cut / 12u) n = cut / 12u;
    return n && c * (n + 1u) / cut != (c - 1u) * (n + 1u) / cut;   // (n of them, evenly)
}

// ---- the rewind ----
u32 mlgcine_freeze_records(u32 stop)
{
    u32 n = 0;
    for (u32 k = 1; k < mlgcine_start(MLG_STILLS); k++) n += mlgcine_steps(k, stop);
    return n;
}

u32 mlgcine_rw_hold(u32 d, u32 stop)
{
    const u32 f = mlgcine_freeze_records(stop);
    return mlgcine_start(MLG_RESUME) + (d > f + 1u ? d - f - 1u : 0u);   // (the resume's own first tick steps once: f + 1 records by then)
}

u32 mlgcine_replayed(u32 ct, u32 stop, u32 d)
{
    u32 n = 0;
    const u32 r = mlgcine_start(MLG_RESUME);
    if (ct >= r) n = mlgcine_freeze_records(stop) + (ct - r + 1u);   // (every tick from the resume's first steps: the ticks r .. ct)
    else
        for (u32 k = 1; k <= ct; k++) n += mlgcine_steps(k, stop);
    return n < d ? n : d;
}
