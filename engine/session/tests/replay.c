// replay.c — recording at confirmation, and headless replay (slosh rec.c, FRONTEND §1.5).
//
// Two peers play 1200 ticks over a nasty channel, each recording at its confirmed hook. Claims:
//   - both recordings are byte-identical (confirmation is final, so predictions never leak in);
//   - each replays clean against a fresh sim, every tick's checksum matching;
//   - the file written alongside (and a crash-style unclosed copy of it) replays the same;
// and the negative controls, each of which must be reported as what it is:
//   - one flipped input bit diverges AT its tick;
//   - a different seed is a tick-0 mismatch, not a divergence;
//   - a patched header over a cut body is truncation;
//   - a sim whose step changed since recording diverges on replay;
// and commits (a lab-mode parameter edit stamped on a tick, record format v2):
//   - they are recorded at confirmation with their tick, both peers' recordings stay byte-identical, and the replay applies
//     them and matches every checksum;
//   - a sim that does not apply commits diverges at the first commit's tick;
//   - a v1 recording (no commit byte) is still read.
#include <stdio.h>
#include <stdlib.h>

#include "../replay.h"
#include "lossy_chan.h"
#include "mock_sim.h"

#define SEED 0x5eed1234u
#define TICKS 1200

static void rebuild(void *user, const ReplayHeader *h, void *sim) {
    s32 mode = user ? *(const s32 *)user : MOCK_HONEST;
    mock_init((MockSim *)sim, 0, (u32)h->seed);
    ((MockSim *)sim)->mode = mode;
}

typedef struct Ctx {
    Chan *ch;
    u64 now;
    ReplayWriter w;
} Ctx;

static void hook_send(void *user, s32 src, s32 dest, const u8 *buf, u32 len) {
    Ctx *c = (Ctx *)user;
    (void)src;
    chan_push(c->ch, c->now, dest, buf, len);
}

static void hook_confirmed(void *user, u64 tick, u64 sum, const PadFrame *in, s32 lanes) {
    replay_tick(&((Ctx *)user)->w, tick, sum, in, lanes);
}

static void hook_commits(void *user, u64 tick, const SessionCommit *c, s32 n) {
    replay_commits(&((Ctx *)user)->w, tick, c, n);
}

static int check(const char *what, bool ok) {
    printf("replay: %-62s %s\n", what, ok ? "ok" : "FAIL");
    return ok ? 0 : 1;
}

static ReplayResult verify(const u8 *d, size_t n, s32 mode) {
    MockSim m;
    MockState scratch;
    return replay_verify(d, n, &mock_iface, &m, &scratch, rebuild, &mode);
}

int main(void) {
    int fails = 0;
    Chan *ch = (Chan *)calloc(1, sizeof(Chan));
    ch->rng = 0x7265636fULL;
    ch->latency = 5; ch->jitter = 4; ch->loss_pct = 25; ch->dup_pct = 10;

    MockSim sim[2];
    Session *s[2];
    Ctx ctx[2];
    FILE *f0 = tmpfile();
    for (int i = 0; i < 2; ++i) {
        mock_init(&sim[i], i, SEED);
        memset(&ctx[i], 0, sizeof(ctx[i]));
        ctx[i].ch = ch;
        SessionConfig c;
        session_config_defaults(&c);
        c.local_stream = i;
        SessionHooks h = { .user = &ctx[i], .send = hook_send, .confirmed = hook_confirmed, .confirmed_commits = hook_commits };
        s[i] = session_create(&c, &mock_iface, &sim[i], &h);
        ReplayHeader rh = { .lanes = 2, .seed = SEED, .build_id = 0xB111D, .assets_hash = 0xA55E7,
                            .tick0_checksum = s[i]->tick0_sum, .desc_len = 5, .desc = (const u8 *)"desc!" };
        replay_begin(&ctx[i].w, &rh, i == 0 ? f0 : NULL);
    }
    for (u64 now = 1; now < TICKS * 4; ++now) {
        for (int i = 0; i < 2; ++i) {
            ctx[i].now = now;
            u8 buf[CHAN_PKT];
            u32 len;
            while (chan_pull(ch, now, i, buf, &len)) session_recv(s[i], buf, len);
            PadFrame local[NET_MAX_STREAMS] = {{0}};
            local[i] = mock_script(i, net_next_local_tick(&s[i]->net, i));
            if (i == 0 && s[i]->tick == 300) session_commit(s[i], 0, 0, 4);   // param[0] = 4
            if (i == 1 && s[i]->tick == 700) session_commit(s[i], 2, 0, 9);   // param[2] = 9
            session_frame(s[i], local, s[i]->tick < TICKS);
        }
        if (s[0]->net.ck_noted_thru >= TICKS && s[1]->net.ck_noted_thru >= TICKS) break;
    }
    fails += check("both peers confirmed every tick, latch clear",
                   s[0]->net.ck_noted_thru == TICKS && s[1]->net.ck_noted_thru == TICKS && !s[0]->net.desynced &&
                       !s[1]->net.desynced && s[0]->net.st_rollbacks > 0);

    // the unclosed copy (what a crash leaves) is taken before replay_end patches the count
    size_t cut_len = ctx[0].w.len;
    u8 *unclosed = (u8 *)malloc(cut_len);
    memcpy(unclosed, ctx[0].w.data, cut_len);
    for (int i = 0; i < 2; ++i) replay_end(&ctx[i].w);

    ReplayWriter *a = &ctx[0].w, *b = &ctx[1].w;
    fails += check("recordings from both peers are byte-identical",
                   !a->failed && !b->failed && a->len == b->len && memcmp(a->data, b->data, a->len) == 0);
    printf("replay: %llu ticks in %zu bytes (%.1f B/tick)\n", (unsigned long long)a->ticks, a->len,
           (double)a->len / (double)a->ticks);

    ReplayResult r = verify(a->data, a->len, MOCK_HONEST);
    fails += check("replays clean, every tick", r.status == REPLAY_OK && r.ticks_replayed == TICKS);

    ReplayHeader h;
    size_t body;
    fails += check("header round-trips (desc, build id, assets hash)",
                   replay_parse_header(a->data, a->len, &h, &body) && h.desc_len == 5 && memcmp(h.desc, "desc!", 5) == 0 &&
                       h.build_id == 0xB111D && h.assets_hash == 0xA55E7 && h.ticks == TICKS);

    // the file written alongside, read back
    fseek(f0, 0, SEEK_END);
    long flen = ftell(f0);
    rewind(f0);
    u8 *fdata = (u8 *)malloc((size_t)flen);
    size_t got = fread(fdata, 1, (size_t)flen, f0);
    fails += check("the file copy is the same bytes and replays clean",
                   got == a->len && memcmp(fdata, a->data, got) == 0 && verify(fdata, got, MOCK_HONEST).status == REPLAY_OK);
    fclose(f0);

    r = verify(unclosed, cut_len, MOCK_HONEST);
    fails += check("an unclosed (crashed) log recovers every tick present", r.status == REPLAY_OK_UNCLOSED && r.ticks_replayed == TICKS);
    r = verify(unclosed, cut_len - 5, MOCK_HONEST);
    fails += check("...and a partial trailing record ends it cleanly", r.status == REPLAY_OK_UNCLOSED && r.ticks_replayed == TICKS - 1);

    // negative controls
    u8 *mut = (u8 *)malloc(a->len);
    memcpy(mut, a->data, a->len);
    // find tick 500's record and flip a button bit in its first frame (records are variable-length)
    size_t off = body;
    u64 target = 500;
    for (u64 t = 1; t < target; ++t) {
        u8 mask = mut[off + 8], cmask = mut[off + 9];
        off += 10 + 8u * (u32)__builtin_popcount(mask) + 12u * (u32)__builtin_popcount(cmask);
    }
    bool has_frame = mut[off + 8] != 0;
    if (has_frame) mut[off + 10 + 6] ^= 0x02; // PAD_B in the first changed frame
    else { mut[off + 8] = 1; } // (never taken with this script; kept honest)
    r = verify(mut, a->len, MOCK_HONEST);
    fails += check("a flipped input bit diverges at its own tick", has_frame && r.status == REPLAY_DIVERGED && r.first_bad_tick == target);

    memcpy(mut, a->data, a->len);
    ss_w64(mut + 16, SEED + 1);
    r = verify(mut, a->len, MOCK_HONEST);
    fails += check("a different seed is a tick-0 mismatch, not a divergence", r.status == REPLAY_TICK0_MISMATCH);

    r = verify(a->data, a->len - 100, MOCK_HONEST);
    fails += check("a closed log with its tail cut is truncation", r.status == REPLAY_TRUNCATED);

    r = verify(a->data, a->len, MOCK_LEAKY);
    fails += check("a sim whose step changed since recording diverges on replay", r.status == REPLAY_DIVERGED);

    // commits
    u64 first_commit = 0, ncommit_records = 0;
    {
        size_t o = body;
        for (u64 t = 1; t <= TICKS; ++t) {
            u8 mask = a->data[o + 8], cmask = a->data[o + 9];
            if (cmask) {
                if (!first_commit) first_commit = t;
                ncommit_records++;
            }
            o += 10 + 8u * (u32)__builtin_popcount(mask) + 12u * (u32)__builtin_popcount(cmask);
        }
    }
    fails += check("both commits were recorded, on ticks", ncommit_records == 2 && first_commit >= 300 && first_commit <= 310);
    fails += check("both peers confirmed and applied them (param[0] = 4, param[2] = 9)",
                   sim[0].st.param[0] == 4 && sim[0].st.param[2] == 9 && sim[1].st.param[0] == 4 && sim[1].st.param[2] == 9);
    {
        static const SessionSimIface deaf = { .state_size = sizeof(MockState), .save = mock_save, .load = mock_load,
                                              .step = mock_step, .checksum = NULL, .apply_commits = NULL };
        MockSim m;
        MockState scratch;
        s32 mode = MOCK_HONEST;
        ReplayResult dr = replay_verify(a->data, a->len, &deaf, &m, &scratch, rebuild, &mode);
        fails += check("a sim that does not apply commits diverges at the first commit's tick",
                       dr.status == REPLAY_DIVERGED && dr.first_bad_tick == first_commit);
    }
    {
        // a v1 recording: no commit byte. Made from this one up to its first commit, with the byte dropped.
        u8 *v1 = (u8 *)malloc(a->len);
        memcpy(v1, a->data, body);
        ss_w32(v1 + 8, 1);
        ss_w64(v1 + 56, 0);   // an unclosed log
        size_t o = body, w1 = body;
        for (u64 t = 1; t < first_commit; ++t) {
            u8 m = a->data[o + 8];
            size_t sz = 10 + 8u * (u32)__builtin_popcount(m);
            memcpy(v1 + w1, a->data + o, 9);
            memcpy(v1 + w1 + 9, a->data + o + 10, sz - 10);
            w1 += sz - 1;
            o += sz;
        }
        ReplayResult vr = verify(v1, w1, MOCK_HONEST);
        fails += check("a v1 recording (no commit byte) is still read", vr.status == REPLAY_OK_UNCLOSED && vr.ticks_replayed == first_commit - 1);
        free(v1);
    }

    fails += check("garbage is a bad header", verify((const u8 *)"not a replay at all, not even close......"
                                                     "................................", 72, MOCK_HONEST).status == REPLAY_BAD_HEADER);

    for (int i = 0; i < 2; ++i) {
        replay_free(&ctx[i].w);
        session_destroy(s[i]);
    }
    free(unclosed);
    free(fdata);
    free(mut);
    free(ch);
    printf("%s (%d failure%s)\n", fails ? "FAIL" : "PASS", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
