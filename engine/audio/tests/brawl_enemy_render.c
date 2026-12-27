// audio_brawl_enemy_render: the Subspace enemies' own sounds (the 0A 00 / 0A 01 ids their scripts play: research/brawl/subspace.md §14) rendered through Brawl's audio adapter,
// one WAV per enemy (each of its sounds in turn, 0.8 s apart) under /tmp/smashengine/sse9/wav/ for listening later, and each checked to be audible. Nothing plays: the mixer
// renders into a buffer. SKIPs (and passes) without the game.
//
//   audio_brawl_enemy_render [--iso GAME_FOLDER] [--out DIR]
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_mix.h"
#include "au_wav.h"
#include "brawl_audio.h"
#include "brawl_game.h"
#include "brawl_script.h"
#include "brawl_sound.h"
#include "sm_cache.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define FRAME (AU_RATE / 60)
#define STEP 48                 // ticks between sounds (0.8 s)
static f32 s_out[AU_RATE * 12 * 2];

static const struct { const char *name; u32 ids[10]; } kEnemies[] = {
    // the sound ids of each enemy's scripts (brawltool GAME enemyscripts KIND): its steps, jumps, hits, the dying status (8830) and the area-out (71)
    { "goomba", { 9265, 9266, 9267, 9268, 9269, 8830, 71, 0 } },
    { "mite", { 9412, 9413, 9414, 9415, 9416, 8830, 71, 0 } },
    { "primid", { 9532, 9533, 9534, 9538, 9547, 9551, 8830, 71, 0 } },
    // (its movement hum, 9372 snd_se_enemy_Jyakeel_MOVE, is silent in the game's own archive: its sound info's volume is 0, and nothing in sora_enemy.rel changes a
    // sound's volume (claim brawl.enemy.jyakeel-move-volume). The adapter renders it silent as the game does: left out of the audible check)
    { "jyakeel", { 8830, 71, 0 } },
    { "paratroopa", { 9270, 9271, 9272, 9273, 9274, 8832, 8830, 71, 0 } },
    { "pacci", { 9378, 9379, 8832, 8830, 71, 0 } },
};

static f32 rms(const f32 *buf, u32 from, u32 to)
{
    f64 e = 0;
    for (u32 i = from; i < to; i++) e += (f64)buf[2 * i] * buf[2 * i] + (f64)buf[2 * i + 1] * buf[2 * i + 1];
    return to > from ? (f32)sqrt(e / (2.0 * (to - from))) : 0.0F;
}

// --events AUDIT: the sounds an enemy's run emitted (frontend_enemy's SM_ENEMY_AUDIT lines of one kind's natural run: its and its weapons' 0A xx plays and the
// subaction-change stops, on their ticks) rendered through the adapter as the app would, one WAV per kind: the sim's own timing, not a list.
static AuMixer s_emix;
static int render_events(const char *audit, const char *dir)
{
    // (13 .. 40: PB-B-SSE10 part RUN's; 8 .. 38 PB-M-SSENEW's; 17, 41, 6 PB-M-SSE-NEXT's; 9, 12, 14, 30 PB-M-SSE-NEXT2's)
    static const s32 kKinds[] = { 23, 28, 31, 32, 33, 34, 35, 0, 16, 25, 2, 3, 13, 20, 4, 15, 21, 40, 8, 19, 37, 38, 17, 41, 6, 9, 12, 14, 30 };
    FILE *fp = fopen(audit, "r");
    if (!fp) {
        printf("FAIL: %s\n", audit);
        return 1;
    }
    static struct { u32 tick, ev, id; s32 ent; } evs[8192];
    for (u32 k = 0; k < sizeof kKinds / sizeof kKinds[0]; k++) {
        u32 n = 0, t0 = 0xFFFFFFFFu, t1 = 0;
        char line[256];
        rewind(fp);
        while (fgets(line, sizeof line, fp) && n < sizeof evs / sizeof evs[0]) {
            int kind, st, sub, bone;
            char phase[32], src[16];
            float fr;
            unsigned tick, ev, id;
            if (sscanf(line, "%d %31s %15s st %d sub %d fr %f tick %u ev %x id %x bone %d", &kind, phase, src, &st, &sub, &fr, &tick, &ev, &id, &bone) != 10) continue;
            if (kind != kKinds[k] || strcmp(phase, "natural") || (strcmp(src, "enemy") && strcmp(src, "weapon"))) continue;
            if (!((ev >= 0x0A00 && ev <= 0x0A0A) || ev == BRAWL_EV_SFX_STOP)) continue;
            evs[n].tick = tick, evs[n].ev = ev, evs[n].id = id, evs[n].ent = !strcmp(src, "enemy") ? 1 : 2;
            if (tick < t0) t0 = tick;
            if (tick > t1) t1 = tick;
            n++;
        }
        if (!n) continue;
        au_mix_init(&s_emix);
        AuSetup st;
        memset(&st, 0, sizeof st);
        st.stage = 1, st.stage_name = "FINAL", st.music = false, st.nfighters = 2, st.fighter_kinds[0] = 0, st.fighter_kinds[1] = 6;
        BrawlAudio *ba = brawl_audio_create(&s_emix, &st);
        if (!ba) return 1;
        AuGame g = brawl_audio_game(ba);
        u32 len = t1 - t0 + 90, at = 0, next = 0;
        if (len > 11 * 60) len = 11 * 60;
        for (u32 tick = 0; tick < len; tick++) {
            for (; next < n && evs[next].tick - t0 <= tick; next++) {
                if (evs[next].tick - t0 < tick) continue;
                FxInst fi;
                memset(&fi, 0, sizeof fi);
                fi.alive = fi.confirmed = 1;
                fi.tick = tick + 1;
                fi.ev = (SimEvent){ tick + 1, (u32)evs[next].ent, next, SM_GAME_BRAWL, evs[next].ev, 4, { 0 } };
                if (evs[next].ev == BRAWL_EV_SFX_STOP) {
                    fi.ev.nargs = 2, fi.ev.args[0] = evs[next].id >> 16, fi.ev.args[1] = evs[next].id & 0xFFFFu;
                } else {
                    u32 a[4] = { evs[next].ev << 16 | 0x0100u, BRAWL_NO_TARGET, 0, evs[next].id };
                    memcpy(fi.ev.args, a, sizeof a);
                }
                g.spawn(g.self, &fi);
                g.final(g.self, &fi);
            }
            au_mix_render(&s_emix, s_out + 2 * at, FRAME);
            at += FRAME;
        }
        char path[256];
        snprintf(path, sizeof path, "%s/run_k%d.wav", dir, kKinds[k]);
        CHECK(au_wav_write_f32(path, s_out, at, 2, AU_RATE), "%s written", path);
        CHECK(s_emix.trips == 0 && s_emix.faults == 0, "safety: %u trips, %u faults", s_emix.trips, s_emix.faults);
        printf("  kind %-2d: %u sound events over %u ticks, rms %.4f -> %s\n", kKinds[k], n, t1 - t0, (double)rms(s_out, 0, at), path);
        brawl_audio_destroy(ba);
    }
    fclose(fp);
    return 0;
}

int main(int argc, char **argv)
{
    const char *iso = getenv("BRAWL_ISO");
    const char *dir = "/tmp/smashengine/sse9/wav";
    const char *events = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) dir = argv[++i];
        else if (!strcmp(argv[i], "--events") && i + 1 < argc) events = argv[++i];
    }
    char err[256];
    if (!iso || brawl_open(iso, err, sizeof err)) {
        printf("SKIP: %s\n", iso ? err : "BRAWL_ISO not set");
        return 0;
    }
    sm_cache_mkdirs(dir);
    if (events) {
        int rc = render_events(events, dir);
        if (s_fail || rc) printf("audio_brawl_enemy_render: FAIL (%d)\n", s_fail + rc);
        else printf("audio_brawl_enemy_render: ok (%s)\n", dir);
        return s_fail || rc ? 1 : 0;
    }
    for (u32 e = 0; e < sizeof kEnemies / sizeof kEnemies[0]; e++) {
        static AuMixer mix;
        au_mix_init(&mix);
        AuSetup st;
        memset(&st, 0, sizeof st);
        st.stage = 1;
        st.stage_name = "FINAL";
        st.music = false;
        st.nfighters = 2;
        st.fighter_kinds[0] = 0;
        st.fighter_kinds[1] = 6;
        BrawlAudio *ba = brawl_audio_create(&mix, &st);
        CHECK(ba != NULL, "brawl_audio_create");
        if (!ba) return 1;
        AuGame g = brawl_audio_game(ba);
        u32 n = 0;
        while (kEnemies[e].ids[n]) n++;
        u32 at = 0, next = 0;
        u32 heard = 0;
        for (u64 tick = 0; tick < (u64)STEP * (n + 2); tick++) {
            if (next < n && tick == (u64)STEP * next + 6) {   // a main thread's 0A 00 (a sound effect by its id) as the enemy's scripts emit it
                u32 a[4] = { 0x0A000100u, BRAWL_NO_TARGET, 0, kEnemies[e].ids[next] };
                FxInst fi;
                memset(&fi, 0, sizeof fi);
                fi.alive = fi.confirmed = 1;
                fi.tick = tick;
                fi.ev = (SimEvent){ (u32)tick, 1, next, SM_GAME_BRAWL, 0x0A00, 4, { 0 } };
                memcpy(fi.ev.args, a, sizeof a);
                g.spawn(g.self, &fi);
                g.final(g.self, &fi);
                next++;
            }
            au_mix_render(&mix, s_out + 2 * at, FRAME);
            at += FRAME;
        }
        for (u32 k = 0; k < n; k++) {
            u32 from = (u32)((u64)AU_RATE * (STEP * k + 6) / 60), to = from + AU_RATE * 4 / 20;
            f32 level = rms(s_out, from, to);
            for (u32 q = 1; q < 4; q++) {   // (a movement hum may fade in: the loudest of the slot's four 200 ms windows)
                f32 l2 = rms(s_out, from + q * (to - from), to + q * (to - from));
                if (l2 > level) level = l2;
            }
            printf("  %-8s sound %-5u rms %.4f over 200 ms\n", kEnemies[e].name, kEnemies[e].ids[k], (double)level);
            heard += level > 0.002F;
        }
        CHECK(heard == n, "%s: %u of %u sounds heard", kEnemies[e].name, heard, n);
        char path[256];
        snprintf(path, sizeof path, "%s/%s.wav", dir, kEnemies[e].name);
        CHECK(au_wav_write_f32(path, s_out, at, 2, AU_RATE), "%s written", path);
        CHECK(mix.trips == 0 && mix.faults == 0, "safety: %u trips, %u faults", mix.trips, mix.faults);
        brawl_audio_destroy(ba);
    }
    if (s_fail) printf("audio_brawl_enemy_render: FAIL (%d)\n", s_fail);
    else printf("audio_brawl_enemy_render: ok (%s)\n", dir);
    return s_fail ? 1 : 0;
}
