// The games' music loudness normalisation (au_musnorm.h): the policy, the mixer's music-only gain and its
// ramp, and the tracker's paths: unknown (the default, then an ease to the measure), a cache hit (at once),
// the game's mean as the default, the setting off. Synthetic tracks (sines), a cache under $TMPDIR.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "au_clip.h"
#include "au_musnorm.h"

static int failures;
#define CHECK(c)                                                       \
    do {                                                               \
        if (!(c)) {                                                    \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++;                                                \
        }                                                              \
    } while (0)
#define NEAR(a, b, eps) (fabsf((f32)(a) - (f32)(b)) <= (eps))

// A synthetic track: its "file" is {f32 amplitude, f32 frequency}, decoded to an endless stereo sine at 48 kHz.
typedef struct Sine {
    f32 amp, freq;
    u64 n;
} Sine;

static u32 sine_read(void *user, s16 *out, u32 frames)
{
    Sine *s = user;
    for (u32 i = 0; i < frames; i++, s->n++) {
        f32 v = s->amp * sinf(6.2831853F * s->freq * (f32)(s->n % 48000u) / 48000.0F);
        out[2 * i] = out[2 * i + 1] = (s16)lrintf(v * 32767.0F);
    }
    return frames;
}

static int opens;
static void *sine_open(const u8 *b, size_t n, AuStream *st)
{
    if (n < 8) return NULL;
    Sine *s = calloc(1, sizeof *s);
    memcpy(&s->amp, b, 4);
    memcpy(&s->freq, b + 4, 4);
    *st = (AuStream){ s, 48000, sine_read };
    opens++;
    return s;
}
static void sine_close(void *h) { free(h); }

static AuMusicSource track(const char *id, const f32 file[2], f32 level)
{
    return (AuMusicSource){ "testgame", id, 0x1234, (const u8 *)file, 8, level, sine_open, sine_close };
}

// The deferred runner: a measure waits until run_pending (the app's thread, finishing later).
static void (*pend_fn)(void *);
static void *pend_arg;
static void defer(void (*fn)(void *), void *arg)
{
    pend_fn = fn;
    pend_arg = arg;
}
static void run_pending(void)
{
    if (pend_fn) pend_fn(pend_arg);
    pend_fn = NULL;
}

static f32 rms_of(const f32 *b, u32 frames, u32 from)
{
    f64 s = 0;
    for (u32 i = from; i < frames; i++) s += (f64)b[2 * i] * b[2 * i];
    return (f32)sqrt(s / (f64)(frames - from));
}

int main(void)
{
    char root[256];
    const char *t = getenv("TMPDIR");
    snprintf(root, sizeof root, "%s/audio_musnorm_test.%ld", t && *t ? t : "/tmp", (long)getpid());
    sm_cache_set_root(root);
    sm_cache_set_enabled(true);

    // --- the policy ---
    static const f32 loud[2] = { 0.5F, 440.0F }, quiet[2] = { 0.02F, 440.0F }, other[2] = { 0.25F, 220.0F };
    AuMusicSource sl = track("loud", loud, 1.0F), sq = track("quiet", quiet, 1.0F), so = track("other", other, 1.0F);
    AuMusicLevel ll, lq;
    CHECK(au_musnorm_measure(&sl, sl.bytes, sl.size, 10.0F, &ll));
    CHECK(au_musnorm_measure(&sq, sq.bytes, sq.size, 10.0F, &lq));
    CHECK(NEAR(ll.seconds, 10.0F, 0.01F));
    CHECK(NEAR(ll.loudness_db, -6.02F, 0.1F));   // a sine of 0.5 in both channels: RMS 0.354, the channels summed
    CHECK(NEAR(ll.peak, 0.5F, 0.01F));
    f32 gl = au_musnorm_gain(&ll, 1.0F);
    CHECK(NEAR(20.0F * log10f(gl), -18.0F - ll.loudness_db, 0.05F));   // cut to the theme target
    CHECK(au_musnorm_gain(&lq, 1.0F) == AU_MUSNORM_MAX_BOOST);           // a quiet track: the boost's cap
    // the adapter's level counts: at 0.25 the loud track is heard at -21 dB, lifted 3 dB
    CHECK(NEAR(20.0F * log10f(au_musnorm_gain(&ll, 0.25F)), -18.0F - (ll.loudness_db - 12.04F), 0.05F));
    // the peak ceiling: a loud-peaked, low-loudness track is held so peak x level x gain <= ceiling
    AuMusicLevel spiky = { -30.0F, 0.8F, 10.0F };
    CHECK(NEAR(au_musnorm_gain(&spiky, 1.0F) * 0.8F, AU_CLIP_PEAK_CEILING, 0.001F));

    // --- the mixer: the gain is the music's only, ramped ---
    {
        AuMixer m;
        au_mix_init(&m);
        Sine sn = { 0.5F, 440.0F, 0 };
        AuStream as = { &sn, 48000, sine_read };
        au_music_play(&m, &as, 1.0F, 0);
        static s16 click[4800];
        for (u32 i = 0; i < 4800; i++) click[i] = (s16)((i % 100) < 50 ? 8000 : -8000);
        AuPcm pcm = { click, 4800, 48000, 1, 1, 0 };
        static f32 a[48000 * 2], b[48000 * 2];
        au_music_set_norm(&m, 0.25F, 0);
        au_mix_render(&m, a, 48000);
        f32 r_norm = rms_of(a, 48000, 4800);
        CHECK(NEAR(r_norm, 0.354F * 0.25F, 0.005F));
        // a ramp: halfway after half its length
        au_music_set_norm(&m, 1.0F, 9600);
        au_mix_render(&m, a, 4800);
        CHECK(NEAR(m.music_norm, 0.625F, 0.01F));
        au_mix_render(&m, a, 9600);
        CHECK(m.music_norm == 1.0F);
        // effects aren't touched: a voice alone renders the same under any music gain
        AuMixer v1, v2;
        au_mix_init(&v1);
        au_mix_init(&v2);
        au_music_set_norm(&v2, 0.1F, 0);
        AuVoiceDesc d = { &pcm, 0.5F, 0.5F, 1.0F, AU_BUS_SFX, 1, -1, 0.0F, 0, 0, 0 };
        au_voice_start(&v1, &d);
        au_voice_start(&v2, &d);
        au_mix_render(&v1, a, 48000);
        au_mix_render(&v2, b, 48000);
        CHECK(!memcmp(a, b, sizeof a));
        au_music_set_norm(&m, NAN, 0);   // nonsense: back to 1
        CHECK(m.music_norm == 1.0F);
    }

    // --- the tracker ---
    AuMixer m;
    au_mix_init(&m);
    Sine sn = { 0.5F, 440.0F, 0 };
    AuStream as = { &sn, 48000, sine_read };
    au_music_play(&m, &as, 1.0F, 0);
    static f32 buf[(AU_MUSNORM_RAMP + 64) * 2];

    // unknown: the default (1, no other measure of the game yet), measured on the runner, then eased to
    AuMusnorm n;
    au_musnorm_init(&n);
    opens = 0;
    au_musnorm_frame(&n, &m, &sl, true, defer);
    CHECK(n.have && !n.known);
    CHECK(m.music_norm == 1.0F && m.music_norm_to == 1.0F);
    CHECK(pend_fn != NULL);
    au_musnorm_frame(&n, &m, &sl, true, defer);   // still measuring: nothing changes, no second job
    CHECK(!n.known && m.music_norm_to == 1.0F);
    run_pending();
    CHECK(opens == 1);
    au_musnorm_frame(&n, &m, &sl, true, defer);
    CHECK(n.known && n.measured == 1);
    f32 g120 = au_musnorm_gain(&n.lv, 1.0F);   // (measured over AU_MUSNORM_SECONDS)
    CHECK(NEAR(g120, gl, 0.01F));
    CHECK(m.music_norm == 1.0F && NEAR(m.music_norm_to, g120, 1e-6F));   // eased, not jumped
    au_mix_render(&m, buf, AU_MUSNORM_RAMP / 2);
    CHECK(m.music_norm < 1.0F && m.music_norm > g120);
    au_mix_render(&m, buf, AU_MUSNORM_RAMP / 2 + 16);
    CHECK(NEAR(m.music_norm, g120, 1e-5F));

    // the game's mean as an unknown track's default (the loud track's gain, the one known so far)
    CHECK(NEAR(au_musnorm_default(&n, "testgame"), g120, 1e-4F));
    CHECK(au_musnorm_default(&n, "othergame") == 1.0F);
    au_musnorm_frame(&n, &m, &so, true, defer);
    CHECK(!n.known && NEAR(m.music_norm, g120, 1e-4F) && NEAR(m.music_norm_to, g120, 1e-4F));
    run_pending();
    au_musnorm_frame(&n, &m, &so, true, defer);
    CHECK(n.known && NEAR(m.music_norm_to, au_musnorm_gain(&n.lv, 1.0F), 1e-6F));

    // back to the first track: known from the memo, set at once (a track's start), nothing decoded
    opens = 0;
    au_musnorm_frame(&n, &m, &sl, true, defer);
    CHECK(n.known && opens == 0 && pend_fn == NULL && NEAR(m.music_norm, g120, 1e-6F));

    // the setting off: back to 1, eased; on again: back to the gain
    au_musnorm_frame(&n, &m, &sl, false, defer);
    CHECK(m.music_norm_to == 1.0F && NEAR(m.music_norm, g120, 1e-6F));
    au_mix_render(&m, buf, AU_MUSNORM_RAMP + 16);
    CHECK(m.music_norm == 1.0F);
    au_musnorm_frame(&n, &m, &sl, true, defer);
    CHECK(NEAR(m.music_norm_to, g120, 1e-6F));
    // a track starting while off plays at 1
    au_musnorm_frame(&n, &m, NULL, false, defer);
    au_musnorm_frame(&n, &m, &so, false, defer);
    CHECK(m.music_norm == 1.0F && m.music_norm_to == 1.0F);
    au_musnorm_free(&n);

    // a new process: the cache's measure, at once, without decoding
    AuMusnorm n2;
    au_musnorm_init(&n2);
    opens = 0;
    au_musnorm_frame(&n2, &m, &sl, true, defer);
    CHECK(n2.known && n2.cache_hits == 1 && opens == 0 && pend_fn == NULL);
    CHECK(NEAR(m.music_norm, g120, 1e-6F) && NEAR(m.music_norm_to, g120, 1e-6F));
    // other bytes under the same id (a replaced track): another entry, measured (here, now: no runner)
    static const f32 modded[2] = { 0.1F, 440.0F };
    AuMusicSource sm = track("loud", modded, 1.0F);
    au_musnorm_frame(&n2, &m, &sm, true, NULL);
    CHECK(n2.known && opens == 1 && n2.cache_hits == 1);
    CHECK(!NEAR(m.music_norm, g120, 0.01F));
    au_musnorm_free(&n2);

    // with the cache off: measured once per process all the same
    sm_cache_set_enabled(false);
    AuMusnorm n3;
    au_musnorm_init(&n3);
    opens = 0;
    au_musnorm_frame(&n3, &m, &sq, true, NULL);
    CHECK(n3.known && opens == 1 && NEAR(m.music_norm, AU_MUSNORM_MAX_BOOST, 1e-6F));
    au_musnorm_free(&n3);
    sm_cache_set_enabled(true);

    // clean up the cache's entries
    SmCacheKey k;
    au_musnorm_key(&sl, &k);
    sm_cache_remove(&k);
    au_musnorm_key(&so, &k);
    sm_cache_remove(&k);
    au_musnorm_key(&sm, &k);
    sm_cache_remove(&k);
    char dir[300];
    snprintf(dir, sizeof dir, "%s/testgame/musicgain", root);
    rmdir(dir);
    snprintf(dir, sizeof dir, "%s/testgame", root);
    rmdir(dir);
    rmdir(root);

    if (failures) {
        fprintf(stderr, "audio_musnorm: %d failures\n", failures);
        return 1;
    }
    printf("audio_musnorm: ok (loud %.1f dBFS -> gain %.2f; quiet %.1f dBFS -> %.2f)\n", (double)ll.loudness_db, (double)gl,
           (double)lq.loudness_db, (double)au_musnorm_gain(&lq, 1.0F));
    return 0;
}
