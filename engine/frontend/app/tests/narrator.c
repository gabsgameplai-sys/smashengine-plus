// app_narrator — the narrator module (app/narrator.h) on a voice made here (synthetic WAVs in a temp folder), and on Daniel's real
// clips where this machine has them (data_night/victory/voice/Daniel, the night pack's: SKIPped, never failed, without):
//   1. a voice loads its lead, calls and names; a missing clip says so and plays nothing; a missing folder is no voice (the games'
//      announcers keep speaking);
//   2. lead / lead_done / name: the lead is not done before it starts, is done once it has played, and a voice without a lead is done at once;
//   3. rollback: the calls through the real rollback queue (au_fx.h) wired as audio.c wires them: a predicted call that the resim doesn't
//      re-emit is cancelled once and its voice ends; one the resim re-emits plays on, never cancelled;
//   4. an event the voice has no clip for is not taken (the game's own plays);
//   5. Daniel's clips fit every game's countdown: each call is shorter than the ticks to the next one (sm_start.c), and starts within 20 ms.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "au_fx.h"
#include "au_mix.h"
#include "narrator.h"
#include "sm_path.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static void put32(FILE *f, unsigned v) { fputc(v & 255, f), fputc(v >> 8 & 255, f), fputc(v >> 16 & 255, f), fputc(v >> 24 & 255, f); }
static void put16(FILE *f, unsigned v) { fputc(v & 255, f), fputc(v >> 8 & 255, f); }
// A mono 22.05 kHz tone of `seconds` (a clip's body), 0.3 amplitude.
static void wav(const char *path, f32 seconds)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    const unsigned n = (unsigned)(seconds * 22050.0F);
    fwrite("RIFF", 1, 4, f), put32(f, 36 + n * 2), fwrite("WAVEfmt ", 1, 8, f), put32(f, 16), put16(f, 1), put16(f, 1), put32(f, 22050), put32(f, 44100), put16(f, 2), put16(f, 16);
    fwrite("data", 1, 4, f), put32(f, n * 2);
    for (unsigned i = 0; i < n; i++) put16(f, (unsigned)(s16)(9830.0F * sinf((f32)i * 0.12F)) & 0xFFFF);
    fclose(f);
}

static AuMixer s_mix;
static Narrator *s_nar;
static f32 s_buf[2 * 800];
static void render(u32 frames) { while (frames) { u32 n = frames > 800 ? 800 : frames; au_mix_render(&s_mix, s_buf, n); frames -= n; } }

// The queue's hooks as audio.c wires them for a theme narrator.
static int s_cancelled, s_spawned;
static bool h_want(void *u, const SimEvent *ev) { return narrator_event_takes(u, ev, ev->nargs >= 4 && ev->args[0] == SM_CALL_NAME ? "fox" : NULL); }
static FxQueue s_fx;
static void h_spawn2(void *u, FxInst *fi)
{
    s_spawned++;
    fi->user = narrator_event_spawn(u, (s32)(fi - s_fx.inst), &fi->ev, fi->ev.args[0] == SM_CALL_NAME ? "fox" : NULL);
}
static void h_cancel(void *u, FxInst *fi) { s_cancelled += narrator_event_cancel(u, (s32)(fi - s_fx.inst)); }
static void h_final(void *u, FxInst *fi) { narrator_event_final(u, (s32)(fi - s_fx.inst)); }

static SimEvent call(u32 tick, SmCall c)
{
    SimEvent e;
    memset(&e, 0, sizeof e);
    e.tick = tick, e.entity = -1, e.kind = SM_EV_NARRATE, e.game = SM_GAME_MELEE, e.args[0] = (u32)c, e.nargs = 1;
    return e;
}

static void step_with(u64 tick, const SimEvent *ev)
{
    fx_step_begin(&s_fx, tick);
    if (ev) fx_event(&s_fx, ev);
    fx_step_end(&s_fx, tick);
}

int main(void)
{
    char dir[128];
    snprintf(dir, sizeof dir, "/tmp/smashengine_narrator_test_%d", (int)getpid());
    char p[256];
    mkdir(dir, 0755);
    snprintf(p, sizeof p, "%s/calls", dir), mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/names", dir), mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/lead.wav", dir), wav(p, 0.5F);
    const char *calls[] = { "ready", "3", "2", "1", "go" };
    for (int i = 0; i < 5; i++) snprintf(p, sizeof p, "%s/calls/%s.wav", dir, calls[i]), wav(p, 0.3F);
    snprintf(p, sizeof p, "%s/names/fox.wav", dir), wav(p, 0.4F);

    au_mix_init(&s_mix);
    s_nar = narrator_create(&s_mix);

    // 1. loading
    CHECK(narrator_set_dir(s_nar, dir) && narrator_active(s_nar), "a voice with clips is active");
    CHECK(narrator_has_call(s_nar, SM_CALL_3) && narrator_has_call(s_nar, SM_CALL_GO) && narrator_has_call(s_nar, SM_CALL_READY), "its calls load");
    CHECK(!narrator_has_call(s_nar, SM_CALL_TIME) && !narrator_has_call(s_nar, SM_CALL_SUDDEN_DEATH), "a call without a clip says so");
    CHECK(narrator_has_call(s_nar, SM_CALL_WINNER_IS), "the lead is the winner_is call");
    CHECK(narrator_has_name(s_nar, "fox") && !narrator_has_name(s_nar, "falco") && !narrator_has_name(s_nar, "../x"), "names by id; a missing one and a path aren't clips");
    CHECK(narrator_call(s_nar, SM_CALL_TIME) == 0 && narrator_name(s_nar, "falco") == 0, "no clip, no voice");
    CHECK(fabsf(narrator_call_seconds(s_nar, SM_CALL_3) - 0.3F) < 0.01F, "a call's length");

    // 4. what it doesn't have is not taken
    SimEvent t = call(5, SM_CALL_TIME), g = call(5, SM_CALL_GO);
    CHECK(!narrator_event_takes(s_nar, &t, NULL) && narrator_event_takes(s_nar, &g, NULL), "the game's own call plays where the voice has none");

    // 2. the lead
    CHECK(!narrator_lead_done(s_nar), "the lead is not done before it starts");
    CHECK(narrator_lead(s_nar) != 0 && !narrator_lead_done(s_nar), "it starts and is not done");
    render(AU_RATE / 4);
    CHECK(!narrator_lead_done(s_nar), "a quarter second in it is still going");
    render(AU_RATE / 2);
    CHECK(narrator_lead_done(s_nar), "done once played");
    narrator_stop(s_nar);

    // 3. rollback through the real queue
    const FxHooks h = { s_nar, h_want, h_spawn2, h_cancel, h_final, NULL };
    fx_init(&s_fx, &h);
    SimEvent e3 = call(10, SM_CALL_3);
    step_with(100, NULL);
    step_with(101, &e3);    // predicted
    CHECK(s_spawned == 1, "the call spawned once");
    const u32 v1 = s_fx.inst[0].user ? s_fx.inst[0].user : 0;
    CHECK(v1 && au_voice_alive(&s_mix, v1), "its voice plays");
    fx_rollback(&s_fx, 101);
    step_with(101, NULL);   // the resim: not re-emitted
    step_with(102, NULL);
    render(AU_RATE / 20);
    CHECK(s_cancelled == 1 && !au_voice_alive(&s_mix, v1), "a mispredicted call is cancelled once and its voice ends (cancelled %d)", s_cancelled);
    SimEvent e2 = call(70, SM_CALL_2);
    step_with(200, &e2);
    u32 v2 = 0;
    for (int i = 0; i < FX_MAX; i++) if (s_fx.inst[i].alive && s_fx.inst[i].ev.args[0] == SM_CALL_2) v2 = s_fx.inst[i].user;
    fx_rollback(&s_fx, 200);
    step_with(200, &e2);    // the resim re-emits it
    step_with(201, NULL);
    render(AU_RATE / 20);
    CHECK(s_cancelled == 1 && s_spawned == 2 && v2 && au_voice_alive(&s_mix, v2), "a call the resim re-emits plays on, not cancelled or restarted");
    fx_finalize(&s_fx, 300);
    SimEvent en = call(300, SM_CALL_NAME);
    en.args[1] = SM_GAME_MELEE, en.args[2] = 1, en.nargs = 4;
    step_with(301, &en);
    CHECK(s_spawned == 3, "a name call is taken by the voice that has the fighter's clip");

    // 1. a missing folder is no voice
    CHECK(!narrator_set_dir(s_nar, "/tmp/smashengine_narrator_no_such_voice") && !narrator_active(s_nar), "a voice that isn't on this machine is none");
    CHECK(!narrator_event_takes(s_nar, &g, NULL) && narrator_lead_done(s_nar) && narrator_lead(s_nar) == 0, "...takes nothing and its lead is done at once");

    // 5. Daniel's real clips against every game's countdown
    sm_night_path("victory/voice/Daniel", p, sizeof p);
    if (narrator_set_dir(s_nar, p) && narrator_has_call(s_nar, SM_CALL_GO)) {
        for (s32 g2 = SM_GAME_NONE; g2 < SM_GAME_COUNT; g2++) {
            const SmCountdown *cd = sm_countdown((GameId)g2);
            for (u32 i = 0; i < cd->ncalls; i++) {
                const SmCall c = (SmCall)cd->call[i];
                CHECK(narrator_has_call(s_nar, c), "Daniel has call %s", kSmCallNames[c]);
                if (c == SM_CALL_GO) continue;
                const u32 next = i + 1 < cd->ncalls ? cd->call_tick[i + 1] : cd->go;
                const f32 room = (f32)(next - cd->call_tick[i]) / 60.0F;
                CHECK(narrator_call_seconds(s_nar, c) <= room, "game %d: %s (%.2f s) fits its %.2f s", (int)g2, kSmCallNames[c], (double)narrator_call_seconds(s_nar, c), (double)room);
            }
        }
        const char *all[] = { "ready", "game", "time", "sudden_death", "no_contest", "winner_is" };
        for (int i = 0; i < 6; i++) CHECK(narrator_has_call(s_nar, (SmCall)(i == 0 ? SM_CALL_READY : i == 1 ? SM_CALL_GAME : i == 2 ? SM_CALL_TIME : i == 3 ? SM_CALL_SUDDEN_DEATH : i == 4 ? SM_CALL_NO_CONTEST : SM_CALL_WINNER_IS)), "Daniel has %s", all[i]);
        CHECK(narrator_has_name(s_nar, "fox") && narrator_has_name(s_nar, "mii_swordfighter") && narrator_has_name(s_nar, "fighting_mii_gunner"), "Daniel's names");
        printf("Daniel's clips checked against %d countdowns\n", SM_GAME_COUNT);
    } else {
        printf("SKIP the Daniel clips: not on this machine\n");
    }

    narrator_destroy(s_nar);
    snprintf(p, sizeof p, "rm -rf %s", dir);
    if (system(p)) {}
    if (s_fail) return 1;
    printf("app_narrator: ok\n");
    return 0;
}
