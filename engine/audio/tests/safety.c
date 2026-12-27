// audio_safety — the mixer's output safety stage (au_mix.h, AU_OUT_CEILING): whatever the adapters
// or settings feed it, the mixer must never emit a non-finite sample, never exceed the ceiling, never
// hang, and must shut itself up on a runaway (sustained full-scale tone or DC).
//   1. non-finite / absurd voice and music parameters are refused, and counted;
//   2. a live voice corrupted after it started (step = inf, the loop-wrap hang) is stopped, not rendered;
//   3. out-of-range gains (vol 1e9, master 50) are clamped: the output stays within the ceiling;
//   4. 96 stacked full-scale voices: every sample finite and within the ceiling (the limiter);
//   5. a sustained full-scale square trips the guard: silence after the fade, new voices refused,
//      and au_mix_safety_reset brings sound back;
//   6. a sustained DC offset trips the guard too;
//   7. a normal-level signal (-12 dBFS) passes untouched after the fade-in (no limiting, no trip);
//   8. the output fades in after init (no hot first buffer).
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "au_mix.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define N 48000
static s16 s_square[N], s_dc[N], s_sine[N];
static f32 s_out[2 * 480];

typedef struct Stats { f32 peak; bool finite; f64 sq; u64 n; } Stats;

// Render `frames` in 480-frame buffers; peak / finiteness / energy over them.
static Stats render(AuMixer *m, u32 frames)
{
    Stats st = { 0.0F, true, 0.0, 0 };
    while (frames) {
        u32 k = frames < 480 ? frames : 480;
        au_mix_render(m, s_out, k);
        for (u32 i = 0; i < 2 * k; i++) {
            if (!isfinite(s_out[i])) st.finite = false;
            f32 a = fabsf(s_out[i]);
            if (a > st.peak) st.peak = a;
            st.sq += (f64)s_out[i] * s_out[i];
        }
        st.n += 2 * k;
        frames -= k;
    }
    return st;
}

static AuPcm pcm(const s16 *d, u32 rate)
{
    AuPcm p = { d, N, rate, 1, 1, 0 };
    return p;
}

static u32 start(AuMixer *m, const AuPcm *p, f32 vol, f32 pitch, f32 pan)
{
    AuVoiceDesc d;
    memset(&d, 0, sizeof d);
    d.pcm = p;
    d.vol = vol;
    d.pitch = pitch;
    d.pan = pan;
    d.bus = AU_BUS_SFX;
    d.priority = 100;
    d.owner = -1;
    return au_voice_start(m, &d);
}

static u32 zero_read(void *u, s16 *out, u32 frames) { (void)u; memset(out, 0, frames * 4); return frames; }

int main(void)
{
    for (u32 i = 0; i < N; i++) {
        s_square[i] = (i / 50) % 2 ? 32767 : -32768;
        s_dc[i] = 19660;   // 0.6 full scale
        s_sine[i] = (s16)(8192.0 * sin(2.0 * 3.14159265358979 * 440.0 * i / 48000.0));   // -12 dBFS
    }
    AuPcm sq = pcm(s_square, 48000), dc = pcm(s_dc, 48000), sine = pcm(s_sine, 48000), badrate = pcm(s_sine, 0xFFFFFFFFu);
    static AuMixer m;

    // 1. refused inputs
    au_mix_init(&m);
    CHECK(!start(&m, &sine, NAN, 1.0F, 0.5F), "NaN volume accepted");
    CHECK(!start(&m, &sine, 0.5F, INFINITY, 0.5F), "infinite pitch accepted");
    CHECK(!start(&m, &sine, 0.5F, 1.0F, NAN), "NaN pan accepted");
    CHECK(!start(&m, &badrate, 0.5F, 1.0F, 0.5F), "absurd source rate accepted");
    CHECK(m.faults >= 4, "faults not counted: %u", m.faults);
    AuStream bad = { NULL, 0, zero_read };
    au_music_play(&m, &bad, 1.0F, 0);
    CHECK(!m.music_on, "music with rate 0 accepted");
    AuStream ok = { NULL, 48000, zero_read };
    au_music_play(&m, &ok, NAN, 0);
    CHECK(!m.music_on, "music with NaN volume accepted");

    // 2. a live voice corrupted after start: stopped, no hang
    au_mix_init(&m);
    u32 h = start(&m, &sine, 0.5F, 1.0F, 0.5F);
    CHECK(h, "normal voice refused");
    AuVoice *v = au_voice_get(&m, h);
    if (v) v->step = INFINITY;
    Stats st = render(&m, 4800);
    CHECK(st.finite, "non-finite output after a corrupted voice");
    CHECK(!au_voice_alive(&m, h), "corrupted voice still alive");
    au_mix_init(&m);
    h = start(&m, &sine, 0.5F, 1.0F, 0.5F);
    v = au_voice_get(&m, h);
    if (v) v->vol = NAN;
    st = render(&m, 4800);
    CHECK(st.finite, "NaN live volume leaked into the output");

    // 3. absurd gains are clamped
    au_mix_init(&m);
    m.master = 50.0F;
    m.bus_vol[AU_BUS_SFX] = 1e9F;
    start(&m, &sine, 1e9F, 1.0F, 0.5F);
    st = render(&m, 9600);
    CHECK(st.finite && st.peak <= AU_OUT_CEILING + 1e-6F, "gain clamp: peak %f", st.peak);

    // 4. 96 stacked full-scale voices (short enough not to trip): finite and within the ceiling
    au_mix_init(&m);
    for (int i = 0; i < AU_MAX_VOICES; i++) start(&m, &sq, 1.0F, 1.0F + 0.001F * (f32)i, (f32)i / (f32)AU_MAX_VOICES);
    st = render(&m, 4800);
    CHECK(st.finite && st.peak <= AU_OUT_CEILING + 1e-6F, "stacked voices: peak %f", st.peak);
    CHECK(m.limited_frames > 0, "limiter never engaged on 96 full-scale voices");

    // 5. a sustained full-scale square trips the guard
    au_mix_init(&m);
    start(&m, &sq, 1.0F, 1.0F, 0.5F);
    u32 frames_to_trip = 0;
    while (!m.tripped && frames_to_trip < 5 * 48000) {
        render(&m, 480);
        frames_to_trip += 480;
    }
    CHECK(m.tripped && m.trips == 1, "guard did not trip on a sustained full-scale square");
    CHECK(frames_to_trip <= 48000, "guard took %u frames to trip", frames_to_trip);
    render(&m, AU_SAFE_FADE_OUT + 480);
    st = render(&m, 4800);
    CHECK(st.peak == 0.0F, "output not silent after a trip: peak %f", st.peak);
    CHECK(!start(&m, &sine, 0.5F, 1.0F, 0.5F), "a voice started while tripped");
    au_mix_safety_reset(&m);
    CHECK(start(&m, &sine, 0.5F, 1.0F, 0.5F), "voice refused after reset");
    render(&m, AU_SAFE_FADE_IN + 480);
    st = render(&m, 4800);
    CHECK(st.peak > 0.05F, "no sound after reset: peak %f", st.peak);   // 0.5 x -12 dBFS x sqrt(0.5) = 0.088

    // 6. sustained DC trips the guard
    au_mix_init(&m);
    start(&m, &dc, 1.0F, 1.0F, 0.5F);
    render(&m, 48000);
    CHECK(m.tripped, "guard did not trip on sustained DC");

    // 7. a normal signal passes untouched (after the fade-in), for 5 s, no trip, no limiting
    au_mix_init(&m);
    start(&m, &sine, 1.0F, 1.0F, 0.5F);
    render(&m, AU_SAFE_FADE_IN + 480);
    u64 lim0 = m.limited_frames;
    st = render(&m, 5 * 48000);
    f32 expect = 8192.0F / 32768.0F * sqrtf(0.5F);   // mono at centre pan, equal power
    CHECK(!m.tripped, "a -12 dBFS sine tripped the guard");
    CHECK(m.limited_frames == lim0, "limiter touched a -12 dBFS sine");
    CHECK(fabsf(st.peak - expect) < 0.01F, "normal signal level changed: peak %f expected %f", st.peak, expect);

    // 8. fade-in after init: the first frames are quiet
    au_mix_init(&m);
    start(&m, &sq, 1.0F, 1.0F, 0.5F);
    au_mix_render(&m, s_out, 16);
    f32 first = fmaxf(fabsf(s_out[0]), fabsf(s_out[1]));
    CHECK(first < 0.01F, "no fade-in: first sample %f", first);

    // 9. the presentation's start delay and time envelope (AuVoice.delay, shape_*: the rhythm fight's blob): silent for the delay, full level
    // through the hold (counted from shape_pos), falling after it, silent and ended at shape_len
    au_mix_init(&m);
    render(&m, AU_SAFE_FADE_IN + 480);
    for (u32 i = 0; i < N; i++) s_dc[i] = 16384;   // (0.5 full scale: under the limiter and too short for the guard)
    const u32 hv = start(&m, &dc, 1.0F, 1.0F, 0.5F);
    AuVoice *sv = au_voice_get(&m, hv);
    sv->delay = sv->delay0 = 480, sv->shape_pos = 240, sv->shape_hold = 960, sv->shape_len = 1920;
    f32 lv[10];
    for (u32 k = 0; k < 10; k++) {   // 240-frame blocks: the delay (2), the hold's rest (3), the fall (4), silence (1)
        au_mix_render(&m, s_out, 240);
        lv[k] = fabsf(s_out[2 * 120]);   // (each block's middle frame)
    }
    const f32 full = 0.5F * sqrtf(0.5F);
    CHECK(lv[0] == 0.0F && lv[1] == 0.0F, "the delay isn't silent: %f %f", lv[0], lv[1]);
    CHECK(fabsf(lv[2] - full) < 0.01F && fabsf(lv[4] - full) < 0.01F, "the hold isn't full level: %f %f (%f)", lv[2], lv[4], full);
    CHECK(lv[5] < full && lv[6] < lv[5] && lv[7] < lv[6] && lv[8] < lv[7] && lv[8] > 0.0F, "the fall doesn't fall: %f %f %f %f", lv[5], lv[6], lv[7], lv[8]);
    CHECK(lv[9] == 0.0F && !au_voice_alive(&m, hv), "the voice outlived its envelope: %f", lv[9]);

    if (!s_fail) printf("ok (guard tripped after %u frames; faults counted %u)\n", frames_to_trip, m.faults);
    return s_fail ? 1 : 0;
}
