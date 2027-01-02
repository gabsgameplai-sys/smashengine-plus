// audio_hold — the games' sounds through the match's pause (au_mix.h au_voice_hold_games):
//   1. a looping game voice held falls silent within AU_HOLD_FADE and stays silent, its place in the sound kept;
//   2. let go, it fades back in from the frame it stopped at (not from where it would have got to);
//   3. the music bus and a `keep` voice play on through the hold;
//   4. a new game voice is refused while held (counted), a new music-bus or `keep` voice starts;
//   5. a voice started after the hold's order (the pause's own sound, started on the tick it opened) isn't held;
//   6. the tickers (the adapters' sound scripts) don't run while held, and run again after.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "au_mix.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define N 4800
static s16 s_tone[N];
static f32 s_out[2 * 800];

static f64 rms(AuMixer *m, u32 frames)
{
    f64 sq = 0.0;
    u32 n = 0;
    while (frames) {
        u32 k = frames < 800 ? frames : 800;
        au_mix_render(m, s_out, k);
        for (u32 i = 0; i < 2 * k; i++) sq += (f64)s_out[i] * s_out[i];
        n += 2 * k;
        frames -= k;
    }
    return n ? sqrt(sq / n) : 0.0;
}

static u32 start(AuMixer *m, const AuPcm *p, AuBus bus, u8 keep)
{
    AuVoiceDesc d;
    memset(&d, 0, sizeof d);
    d.pcm = p, d.vol = 0.5F, d.pitch = 1.0F, d.pan = 0.5F, d.bus = bus, d.owner = -1, d.tag = 1, d.keep = keep;
    return au_voice_start(m, &d);
}

static u32 s_ticks;
static void ticker(void *u) { (void)u, s_ticks++; }

int main(void)
{
    for (u32 i = 0; i < N; i++) s_tone[i] = (s16)(8000.0 * sin(6.2831853 * 440.0 * i / AU_RATE));
    AuPcm loop = { s_tone, N, AU_RATE, 1, 1, 0 };
    static AuMixer m;
    au_mix_init(&m);
    m.master = 1.0F;
    for (int b = 0; b < AU_BUS_COUNT; b++) m.bus_vol[b] = 1.0F;
    (void)rms(&m, AU_RATE / 5);   // (past the mixer's own fade-in)
    au_mix_add_ticker(&m, 160, ticker, NULL);

    // 1. held: silent, its place kept
    const u32 h = start(&m, &loop, AU_BUS_SFX, 0);
    CHECK(h, "the game voice starts");
    CHECK(rms(&m, 800) > 0.01, "the game voice is heard before the hold");
    const f64 pos0 = au_voice_get(&m, h)->pos;
    CHECK(au_voice_hold_games(&m, true, m.order) == 1, "one voice held");
    (void)rms(&m, AU_HOLD_FADE + 10);
    const f64 pos1 = au_voice_get(&m, h)->pos;
    CHECK(rms(&m, AU_RATE) == 0.0, "silent through the hold after its fade");
    CHECK(au_voice_alive(&m, h), "the held voice lives on");
    CHECK(au_voice_get(&m, h)->pos == pos1, "its place stands still (%.1f, held at %.1f)", au_voice_get(&m, h)->pos, pos1);
    CHECK(pos1 - pos0 <= AU_HOLD_FADE + 3, "it moved only through its fade (%.1f frames)", pos1 - pos0);

    // 6. no ticker while held
    const u32 t0 = s_ticks;
    (void)rms(&m, 1600);
    CHECK(s_ticks == t0, "no ticker ran while held (%u)", s_ticks - t0);

    // 3. 4. 5. what plays on, what is refused
    const u32 mu = start(&m, &loop, AU_BUS_MUSIC, 0), kp = start(&m, &loop, AU_BUS_SFX, 1);
    CHECK(mu && kp, "a music-bus voice and a kept voice start through the hold");
    const u32 refused = m.hold_refused;
    CHECK(!start(&m, &loop, AU_BUS_SFX, 0) && !start(&m, &loop, AU_BUS_VOICE, 0), "new game voices are refused");
    CHECK(m.hold_refused == refused + 2, "and counted");
    CHECK(rms(&m, 800) > 0.01, "the music and the kept voice are heard");
    au_voice_cancel(&m, mu), au_voice_cancel(&m, kp);
    (void)rms(&m, AU_RATE / 10);
    m.games_hold = false;   // (a voice the pause's own tick started: after the hold's order)
    const u64 order = m.order;
    const u32 late = start(&m, &loop, AU_BUS_SFX, 0);
    au_voice_hold_games(&m, true, order);
    CHECK(late && !au_voice_get(&m, late)->held, "a voice started after the hold's order isn't held");
    au_voice_cancel(&m, late);
    (void)rms(&m, AU_RATE / 10);

    // 2. let go: back from the same frame
    CHECK(au_voice_hold_games(&m, false, 0) == 1, "one voice let go");
    CHECK(au_voice_get(&m, h)->pos == pos1, "it starts from where it stood");
    CHECK(rms(&m, 800) > 0.01, "heard again");
    CHECK(s_ticks > t0, "the tickers run again");

    if (s_fail) return 1;
    printf("audio_hold: ok\n");
    return 0;
}
