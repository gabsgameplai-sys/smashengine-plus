// audio_narrator_fx — Brawl's narrator through its game's live effects (claims
// brawl.audio.aux-*), offline (no speakers). Each game's calls of a match (3, 2, 1, GO,
// GAME) and its results (the winner is..., the name) through its adapter, once with the effects and once with the
// mixer's aux_bypass (the dry clips as before), the music muted; both written to /tmp/smashengine/reverb/ for
// listening (<game>_narrator_live.wav, _dry.wav). SKIPs a game whose data isn't there.
// Checks per game:
//   1. the adapter took its buses (Brawl on Final Destination: the stage's reverb on A, B and C);
//   2. the live render is the dry one plus a tail: the same while a call starts (the dry path is unchanged), and
//      sound after each call where the dry render is silent, decaying (no runaway), gone within the chains' tails;
//   3. Brawl's results calls send nothing to A (the stage's effect is gone with the stage), the match's do;
//   4. the safety stage never tripped.
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_wav.h"
#include "brawl_audio.h"
#include "brawl_game.h"
#include "sm_start.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define SECONDS 14
#define FRAMES (AU_RATE * SECONDS)
static f32 s_live[FRAMES * 2], s_dry[FRAMES * 2];

// The calls and when (seconds): the match's a second apart, GAME, then the results' two.
typedef struct Call { f32 at; u32 call; } Call;
static const Call kCalls[] = {
    { 0.5F, SM_CALL_3 }, { 1.5F, SM_CALL_2 }, { 2.5F, SM_CALL_1 }, { 3.5F, SM_CALL_GO },
    { 6.0F, SM_CALL_GAME }, { 8.5F, SM_CALL_WINNER_IS }, { 11.0F, SM_CALL_NAME },
};
#define NCALLS (sizeof kCalls / sizeof kCalls[0])

static f32 rms(const f32 *b, f32 t0, f32 t1)
{
    u32 a = (u32)(t0 * AU_RATE), z = (u32)(t1 * AU_RATE);
    f64 e = 0.0;
    for (u32 i = a; i < z; i++) e += (f64)b[2 * i] * b[2 * i] + (f64)b[2 * i + 1] * b[2 * i + 1];
    return z > a ? (f32)sqrt(e / (2.0 * (z - a))) : 0.0F;
}

static f32 db(f32 x) { return x > 0.0F ? 20.0F * log10f(x) : -200.0F; }

typedef struct Run { AuMixer *mix; AuGame g; u32 game; s32 name_kind; u32 a_sends[NCALLS]; } Run;

// The calls through the adapter into out; with run->a_sends, which calls had a voice sending to bus A.
static void render(Run *r, f32 *out, u8 bus_a)
{
    u32 next = 0, seq = 0;
    for (u32 at = 0; at < FRAMES;) {
        while (next < NCALLS && (u32)(kCalls[next].at * AU_RATE) <= at) {
            FxInst fi;
            memset(&fi, 0, sizeof fi);
            fi.alive = fi.confirmed = 1;
            fi.tick = 1000 + next;
            u32 nargs = kCalls[next].call == SM_CALL_NAME ? 3 : 1;
            fi.ev = (SimEvent){ (u32)fi.tick, -1, seq++, r->game, SM_EV_NARRATE, nargs, { 0 } };
            fi.ev.args[0] = kCalls[next].call;
            fi.ev.args[1] = r->game;
            fi.ev.args[2] = (u32)r->name_kind;
            r->g.spawn(r->g.self, &fi);
            if (r->g.final) r->g.final(r->g.self, &fi);
            r->a_sends[next] = 0;
            for (u32 v = 0; bus_a && v < AU_MAX_VOICES; v++) {
                const AuVoice *vo = &r->mix->v[v];
                if (vo->active && vo->order == r->mix->order && vo->aux[0] == bus_a) r->a_sends[next] = 1;
            }
            next++;
        }
        u32 end = next < NCALLS ? (u32)(kCalls[next].at * AU_RATE) : FRAMES;
        u32 n = end - at < 1024 ? end - at : 1024;
        au_mix_render(r->mix, out + 2 * at, n);
        at += n;
    }
}

static void mixer(AuMixer *m, bool bypass)
{
    au_mix_init(m);
    m->music_mute = true;
    m->aux_bypass = bypass;
    f32 tmp[2 * 2048];
    au_mix_render(m, tmp, 2048);
}

// Checks 2 and 4 on a pair of renders; `tail` the longest chain's tail (frames).
static void compare(const char *game, AuMixer *live, AuMixer *dry, u32 tail)
{
    // the dry path is unchanged: the first call's first 20 ms (before any comb or echo returns: Freeverb's shortest
    // comb is 23 ms, the AX reverb's 56 ms) match (the later calls start over the earlier ones' tails)
    f32 worst = 0.0F;
    u32 a0 = (u32)(kCalls[0].at * AU_RATE);
    for (u32 i = 2 * a0; i < 2 * (a0 + AU_RATE / 50); i++) {
        f32 d = fabsf(s_live[i] - s_dry[i]);
        worst = d > worst ? d : worst;
    }
    CHECK(worst < 1e-5F, "%s: the dry onset unchanged (max diff %g)", game, (double)worst);
    // a tail where the dry render has ended: after GO (3.5 s; the next call at 6) and after the name (11 s)
    for (u32 c = 3; c < NCALLS; c += 3) {
        f32 t = kCalls[c].at, t_next = c + 1 < NCALLS ? kCalls[c + 1].at : (f32)SECONDS;
        // the dry call's end: its last sample above -80 dB
        u32 last = (u32)(t * AU_RATE);
        for (u32 i = last; i < (u32)(t_next * AU_RATE); i++)
            if (fabsf(s_dry[2 * i]) > 1e-4F || fabsf(s_dry[2 * i + 1]) > 1e-4F) last = i;
        f32 e = (f32)last / AU_RATE;
        f32 peak = rms(s_live, t, e);
        f32 r1 = rms(s_live, e + 0.05F, e + 0.25F), r2 = rms(s_live, e + 0.45F, e + 0.65F), dr = rms(s_dry, e + 0.05F, e + 0.25F);
        printf("%s: %s ends at %.2f s: live %.1f dB during, tail %.1f dB (+0.05..0.25 s), %.1f dB (+0.45..0.65 s); dry %.1f dB\n", game,
               kSmCallNames[kCalls[c].call], (double)e, (double)db(peak), (double)db(r1), (double)db(r2), (double)db(dr));
        CHECK(db(r1) > db(peak) - 45.0F, "%s: a tail after %s: %.1f dB (call %.1f dB)", game, kSmCallNames[kCalls[c].call], (double)db(r1),
              (double)db(peak));
        CHECK(dr < 1e-5F, "%s: the dry render is silent there", game);
        CHECK(r2 < r1, "%s: the tail decays", game);
    }
    f32 after = rms(s_live, (f32)SECONDS - 0.3F, (f32)SECONDS);
    if (kCalls[NCALLS - 1].at + 2.5F + (f32)tail / AU_RATE < (f32)SECONDS) CHECK(after == 0.0F, "%s: silent after the tails", game);
    CHECK(live->trips == 0 && live->faults == 0 && dry->trips == 0, "%s: safety: %u trips, %u faults", game, live->trips, live->faults);
}

static void write(const char *game, const char *kind, const f32 *b)
{
    char path[256];
    snprintf(path, sizeof path, "/tmp/smashengine/reverb/%s_narrator_%s.wav", game, kind);
    if (au_wav_write_f32(path, b, FRAMES, 2, AU_RATE)) printf("  %s\n", path);
}

static void brawl(void)
{
    const char *iso = getenv("BRAWL_ISO");
    if (!iso) iso = SM_IMAGE_BRAWL();
    char err[256];
    if (brawl_open(iso, err, sizeof err)) {
        printf("SKIP Brawl: no game folder (%s)\n", err);
        return;
    }
    static AuMixer live, dry;
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = 1;
    st.stage_name = "FINAL";
    st.music = true;
    st.nfighters = 1;
    st.fighter_kinds[0] = 0;   // Mario
    Run r[2];
    for (int k = 0; k < 2; k++) {
        AuMixer *m = k ? &dry : &live;
        mixer(m, k == 1);
        BrawlAudio *ba = brawl_audio_create(m, &st);
        CHECK(ba != NULL, "brawl_audio_create");
        if (!ba) return;
        u32 nbus = 0;
        for (u32 b = 0; b < AU_AUX_BUSES; b++) nbus += m->aux[b] != NULL;
        CHECK(nbus == 3, "Brawl on Final Destination: 3 buses (A the stage's, B, C): %u", nbus);
        r[k] = (Run){ m, brawl_audio_game(ba), SM_GAME_BRAWL, 0, { 0 } };
        render(&r[k], k ? s_dry : s_live, m->aux[0] ? 1 : 0);
        if (k == 0) {
            for (u32 c = 0; c < NCALLS; c++) {
                bool results = kCalls[c].call == SM_CALL_WINNER_IS || kCalls[c].call == SM_CALL_NAME;
                CHECK(r[k].a_sends[c] == (results ? 0u : 1u), "Brawl %s: AUX A send %s", kSmCallNames[kCalls[c].call], results ? "none" : "on");
            }
        }
        if (k == 1) compare("brawl", &live, &dry, AU_RATE * 4);
        brawl_audio_destroy(ba);
        CHECK(m->aux[0] == NULL && m->aux[1] == NULL && m->aux[2] == NULL, "destroy releases the buses");
    }
    write("brawl", "live", s_live);
    write("brawl", "dry", s_dry);
}

int main(void)
{
    brawl();
    if (s_fail) {
        printf("audio_narrator_fx: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_narrator_fx: ok\n");
    return 0;
}
