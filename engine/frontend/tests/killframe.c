// frontend_killframe — the kill frames (killframe.h; FRONTEND §3.10 "The victory screen"), without game data:
//   1. the log: a hit records the victim's candidate from that attacker KF_PREHIT_TICKS before it, a newer hit
//      overwrites it; a KO credited to `by` commits by's candidate (not another attacker's), clears the victim's
//      candidates (the next stock starts clean); a self-destruct commits nothing; at most KF_PER_PLAYER kept per
//      attacker, the most recent, listed oldest first; the last landed hit; ports out of range and self-hits ignored;
//   2. the failsafe order: the winner's kill frames, else its last landed hit, else the decided tick, else a plain pose;
//      no winner: none;
//   3. the sequence, a pure function of the results tick: the deciding (last) KO's frame first, then the others from the
//      first, VICTORY_FRAME_HOLD_TICKS each, cycling; the ticks into the shot; a lone frame never cuts;
//   4. the store: the ring's pose kept into the pool and found by (match, tick); the World rebuilt from a pose has its
//      bodies at their indices and nothing else; a pose not in the ring isn't kept; a rewind drops the later ticks of
//      that match and later matches; eviction keeps what the log references;
//   4b. the three moments of a hit (BEFORE, IMPACT, AFTER): derived from the one logged tick; the store keeps all three
//      (the AFTER when its tick comes: a schedule rebuilt from the log after a load), referenced by the eviction;
//   5. rollback: a scripted deterministic run recorded straight through, and the same run with rollbacks (the log restored
//      from a snapshot, the store rewound, the ticks resimulated, sometimes with other inputs first): the same log and
//      the same pose bytes for every tick it references.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "killframe.h"
#include "sm_assets.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                            \
    do {                                                                                                                         \
        if (!(c)) {                                                                                                              \
            s_fail++;                                                                                                            \
            printf("  FAIL  ");                                                                                                  \
            printf(__VA_ARGS__);                                                                                                 \
            printf("\n");                                                                                                        \
        }                                                                                                                        \
    } while (0)

static void log_tests(void)
{
    printf("1. the log\n");
    KillLog l;
    kf_log_reset(&l);
    CHECK(kf_pose_tick(100) == 100 - KF_PREHIT_TICKS && kf_pose_tick(KF_PREHIT_TICKS) == 0, "the pose is KF_PREHIT_TICKS before the hit");
    kf_log_hit(&l, 1, 0, 50);
    kf_log_hit(&l, 1, 0, 60);    // a newer hit by the same attacker: overwrites
    kf_log_hit(&l, 2, 0, 65);    // another attacker's candidate is its own
    CHECK(l.cand[0][1] == 60 && l.cand[0][2] == 65, "candidates per (victim, attacker), the newest hit's");
    CHECK(kf_log_ko(&l, 0, 1), "a KO credited to P2 commits P2's candidate");
    KillRec r[KF_SHOW_MAX];
    CHECK(kf_log_kills(&l, 1, r) == 1 && r[0].tick == 60 && r[0].victim == 0 && r[0].attacker == 1, "P2's kill frame: tick 60 on P1");
    CHECK(kf_log_kills(&l, 2, r) == 0, "P3's hit was not the KO's credit");
    CHECK(!l.cand[0][1] && !l.cand[0][2], "the victim's candidates cleared after its KO");
    CHECK(!kf_log_ko(&l, 0, 1), "a second KO with no new hit commits nothing");
    kf_log_hit(&l, 1, 3, 80);
    CHECK(!kf_log_ko(&l, 3, -1) && !l.cand[3][1], "a self-destruct commits nothing and clears");
    CHECK(l.land_tick[1] == 80 && l.land_victim[1] == 3 && l.land_tick[2] == 65 && l.land_victim[2] == 0, "the last landed hit per attacker");
    kf_log_hit(&l, 0, 0, 90), kf_log_hit(&l, 7, 0, 90), kf_log_hit(&l, 1, -1, 90), kf_log_hit(&l, 1, 2, 0);
    CHECK(!l.cand[0][0] && l.land_tick[0] == 0 && l.land_tick[1] == 80, "self-hits, ports out of range and tick 0 ignored");
    kf_log_reset(&l);
    for (u32 k = 0; k < 11; k++) kf_log_hit(&l, 2, 1, 100 + k * 10), kf_log_ko(&l, 1, 2);
    s32 n = kf_log_kills(&l, 2, r);
    CHECK(n == KF_SHOW_MAX && r[0].tick == 100 + (11 - KF_SHOW_MAX) * 10 && r[n - 1].tick == 200, "the most recent %d kept, oldest first (%u..%u)",
          KF_SHOW_MAX, n > 0 ? r[0].tick : 0, n > 0 ? r[n - 1].tick : 0);
    bool order = true;
    for (s32 i = 1; i < n; i++) order &= r[i].tick > r[i - 1].tick;
    CHECK(order, "chronological");
    for (u32 k = 0; k < 300; k++) kf_log_hit(&l, 2, 1, 1000 + k), kf_log_ko(&l, 1, 2);   // (the counter wraps without losing order)
    n = kf_log_kills(&l, 2, r);
    CHECK(n == KF_SHOW_MAX && r[n - 1].tick == 1299 && r[0].tick == 1299 - (KF_SHOW_MAX - 1), "after 300 more: still the newest, in order");
}

static void failsafe_tests(void)
{
    printf("2. the failsafe order\n");
    KillLog l;
    kf_log_reset(&l);
    CHECK(kf_shot_at(&l, -1, 0, 0).src == KF_SRC_NONE && kf_shot_at(&l, KF_PORTS, 0, 0).src == KF_SRC_NONE, "no winner: nothing");
    CHECK(kf_shot_at(&l, 4, 0, 0).src == KF_SRC_PLAIN && kf_shot_at(&l, 7, 0, 0).src == KF_SRC_PLAIN, "P5..P8: a winner's plain pose too");
    KfShot s = kf_shot_at(&l, 0, 0, 0);
    CHECK(s.src == KF_SRC_PLAIN && s.attacker == 0 && s.tick == 0, "nothing recorded: a plain pose of the winner");
    kf_log_decided(&l, 500);
    s = kf_shot_at(&l, 0, 7, 0);
    CHECK(s.src == KF_SRC_DECIDED && s.tick == 500 && s.victim == 0xFF && s.t == 7, "the decided tick (the renderer picks the nearest opponent)");
    kf_log_hit(&l, 0, 1, 300);
    kf_log_ko(&l, 1, -1);   // (P2 self-destructed after P1's hit: no kill, but a landed hit)
    s = kf_shot_at(&l, 0, 0, 0);
    CHECK(s.src == KF_SRC_LAND && s.tick == 300 && s.victim == 1, "the winner's last landed hit before the decided tick");
    kf_log_hit(&l, 1, 0, 350);   // (the loser's hits never count)
    s = kf_shot_at(&l, 0, 0, 0);
    CHECK(s.src == KF_SRC_LAND && s.tick == 300, "only the winner's hits");
    kf_log_hit(&l, 0, 1, 400), kf_log_ko(&l, 1, 0);
    s = kf_shot_at(&l, 0, 0, 0);
    CHECK(s.src == KF_SRC_KILL && s.tick == 400 && s.count == 1, "a kill frame first");
}

static void sequence_tests(void)
{
    printf("3. the sequence\n");
    KillLog l;
    kf_log_reset(&l);
    for (u32 k = 0; k < 3; k++) kf_log_hit(&l, 1, k == 1 ? 2 : 0, 100 * (k + 1)), kf_log_ko(&l, k == 1 ? 2 : 0, 1);
    const u32 H = VICTORY_FRAME_HOLD_TICKS;
    const u32 want[5] = { 300, 100, 200, 300, 100 };
    bool ok = true;
    for (u32 slot = 0; slot < 5; slot++)
        for (u32 dt = 0; dt < H; dt += H / 4) {
            KfShot s = kf_shot_at(&l, 1, slot * H + dt, 0);
            ok &= s.src == KF_SRC_KILL && s.tick == want[slot] && s.t == dt && s.count == 3 && s.index == (slot % 3 == 0 ? 2 : slot % 3 - 1);
        }
    CHECK(ok, "the last KO first, then from the first, %u ticks each, cycling", H);
    CHECK(kf_shot_at(&l, 1, H, 0).victim == 0 && kf_shot_at(&l, 1, 2 * H, 0).victim == 2, "each shot names its victim");
    for (u32 t = 0; t < 4 * H; t += 7) {
        KfShot a = kf_shot_at(&l, 1, t, 0), b = kf_shot_at(&l, 1, t, 0);
        ok &= !memcmp(&a, &b, sizeof a);
    }
    CHECK(ok, "a pure function of the tick");
    kf_log_reset(&l);
    kf_log_hit(&l, 0, 1, 50), kf_log_ko(&l, 1, 0);
    CHECK(kf_shot_at(&l, 0, 3 * H + 9, 0).tick == 50 && kf_shot_at(&l, 0, 3 * H + 9, 0).t == H && kf_shot_at(&l, 0, 40, 0).t == 40,
          "a lone frame holds (its push-in stops at a hold)");
}

// A fake deterministic World: n fighters at the first slots, their positions and a body byte a function of the tick.
static void fake_world(World *w, u32 tick, s32 n, u32 salt)
{
    w->tick = tick;
    w->nentities = n + 2;
    for (s32 i = 0; i < n + 2; i++) {
        Entity *e = &w->entities[i];
        memset(e, 0, sizeof *e);
        e->kind = i < n ? SM_KIND_FIGHTER : SM_KIND_ARTICLE;
        e->game = (GameId)(1 + i % 5);
        e->fighter.port = i < n ? i : 0;
        e->posture.pos.x = (f32)(tick * 3u + (u32)i * 17u + salt);
        e->posture.facing = (tick + (u32)i) & 1 ? 1 : -1;
        e->game_ext[100] = (u8)(tick ^ salt);
    }
}

static void store_tests(void)
{
    printf("4. the store\n");
    static World w, back;
    KfStore *k = kf_store_new();
    KillLog l;
    kf_log_reset(&l);
    for (u32 t = 1; t <= 20; t++) fake_world(&w, t, 2, 0), kf_store_capture(k, &w, 1);
    CHECK(kf_store_keep(k, 1, 16, &l), "a recent tick is in the ring");
    CHECK(!kf_store_keep(k, 1, 3, &l), "an old one isn't");
    CHECK(!kf_store_keep(k, 2, 16, &l), "nor another match's");
    const KfPose *p = kf_store_find(k, 1, 16);
    CHECK(p && p->n == 2 && p->tick == 16, "found by (match, tick)");
    if (p) {
        kf_pose_world(p, &back);
        CHECK(back.tick == 16 && back.entities[0].kind == SM_KIND_FIGHTER && back.entities[1].kind == SM_KIND_FIGHTER &&
                  back.entities[2].kind == SM_KIND_NONE && back.entities[1].posture.pos.x == (f32)(16 * 3 + 17),
              "the World rebuilt: the bodies at their indices, nothing else (the article gone)");
        fake_world(&w, 16, 2, 0);
        CHECK(!memcmp(&back.entities[1], &w.entities[1], sizeof(Entity)), "a body's bytes as they were");
    }
    kf_store_keep_world(k, &w, 1, KF_TICK_FINAL, &l);
    CHECK(kf_store_find(k, 1, KF_TICK_FINAL) != NULL, "the final frame under its key");
    kf_store_rewind(k, 1, 18);
    CHECK(kf_store_find(k, 1, 16) && !kf_store_find(k, 1, KF_TICK_FINAL), "a rewind to 18 keeps 16, drops the (later) final frame");
    CHECK(kf_store_keep(k, 1, 18, &l) && !kf_store_keep(k, 1, 19, &l), "the ring past the rewound tick is gone");
    kf_store_rewind(k, 1, 10);
    CHECK(!kf_store_find(k, 1, 16), "a rewind to 10 drops 16");
    // eviction: the log's references survive a flood of other poses
    kf_store_clear(k);
    CHECK(kf_store_count(k) == 0, "cleared");
    kf_log_hit(&l, 0, 1, 30), kf_log_ko(&l, 1, 0);
    kf_log_hit(&l, 1, 0, 31);
    for (u32 t = 25; t <= 35; t++) {
        fake_world(&w, t, 2, 0), kf_store_capture(k, &w, 1);
        if (t == 30 || t == 31) kf_store_keep(k, 1, t, &l);
    }
    for (u32 t = 36; t < 36 + 3 * KF_POOL; t++) fake_world(&w, t, 2, 0), kf_store_capture(k, &w, 1), kf_store_keep(k, 1, t, &l);
    CHECK(kf_store_count(k) == KF_POOL && kf_store_find(k, 1, 30) && kf_store_find(k, 1, 31) && !kf_store_find(k, 1, 40),
          "a full pool keeps the referenced poses, evicts the oldest others");
    kf_store_free(k);
}

static void moment_tests(void)
{
    printf("4b. the three moments\n");
    CHECK(kf_moment_tick(100, KF_MOMENT_BEFORE) == 100 && kf_moment_tick(100, KF_MOMENT_IMPACT) == 100 + KF_PREHIT_TICKS &&
              kf_moment_tick(100, KF_MOMENT_AFTER) == 100 + KF_PREHIT_TICKS + KF_AFTER_TICKS,
          "BEFORE is the logged tick, IMPACT the hit step's tick (KF_PREHIT_TICKS later), AFTER KF_AFTER_TICKS after that");
    bool inv = true;
    for (s32 m = 0; m < KF_MOMENTS; m++) inv &= kf_before_of(kf_moment_tick(100, m), m) == 100;
    CHECK(inv, "kf_before_of undoes kf_moment_tick");
    CHECK(kf_pose_tick(150) + KF_PREHIT_TICKS == 150, "the impact tick of a hit at World tick 150 is 150");
    // the shot carries the chosen moment's tick
    KillLog l;
    kf_log_reset(&l);
    kf_log_hit(&l, 1, 0, 200), kf_log_ko(&l, 0, 1);
    for (s32 m = 0; m < KF_MOMENTS; m++) {
        KfShot s = kf_shot_at(&l, 1, 5, m);
        CHECK(s.src == KF_SRC_KILL && s.tick == kf_moment_tick(200, m) && s.moment == m, "a KILL shot at moment %d: tick %u", m, s.tick);
    }
    kf_log_reset(&l);
    kf_log_hit(&l, 1, 0, 300);
    KfShot s = kf_shot_at(&l, 1, 0, KF_MOMENT_AFTER);
    CHECK(s.src == KF_SRC_LAND && s.tick == kf_moment_tick(300, KF_MOMENT_AFTER), "a LAND shot takes the moment too");
    kf_log_reset(&l);
    kf_log_decided(&l, 500);
    s = kf_shot_at(&l, 1, 0, KF_MOMENT_AFTER);
    CHECK(s.src == KF_SRC_DECIDED && s.tick == 500 && s.moment == KF_MOMENT_BEFORE, "a DECIDED shot has no moments");
    CHECK(kf_shot_at(&l, 1, 0, 9).moment == KF_MOMENT_BEFORE, "a moment out of range is BEFORE");
    // the store: a hit keeps BEFORE and IMPACT at once and the AFTER when its tick comes
    static World w;
    KfStore *k = kf_store_new();
    kf_log_reset(&l);
    const u32 hit = 40;
    for (u32 t = 1; t <= hit; t++) {
        fake_world(&w, t, 2, 0), kf_store_capture(k, &w, 1), kf_store_due(k, 1, t, &l);
        if (t == hit) kf_log_hit(&l, 1, 0, kf_pose_tick(t)), kf_store_hit(k, 1, t, &l);
    }
    const u32 b = kf_pose_tick(hit);
    CHECK(kf_store_find(k, 1, kf_moment_tick(b, KF_MOMENT_BEFORE)) && kf_store_find(k, 1, kf_moment_tick(b, KF_MOMENT_IMPACT)) &&
              !kf_store_find(k, 1, kf_moment_tick(b, KF_MOMENT_AFTER)),
          "at the hit: BEFORE and IMPACT held, AFTER not yet");
    for (u32 t = hit + 1; t < hit + KF_AFTER_TICKS; t++) fake_world(&w, t, 2, 0), kf_store_capture(k, &w, 1), kf_store_due(k, 1, t, &l);
    CHECK(!kf_store_find(k, 1, hit + KF_AFTER_TICKS), "one tick before its tick, AFTER isn't there");
    fake_world(&w, hit + KF_AFTER_TICKS, 2, 0), kf_store_capture(k, &w, 1), kf_store_due(k, 1, hit + KF_AFTER_TICKS, &l);
    const KfPose *pa = kf_store_find(k, 1, kf_moment_tick(b, KF_MOMENT_AFTER)), *pi = kf_store_find(k, 1, kf_moment_tick(b, KF_MOMENT_IMPACT));
    CHECK(pa && pi && pa->head.tick == hit + KF_AFTER_TICKS && pi->head.tick == hit, "AFTER arrives at its tick; IMPACT is the hit step's World");
    // a rewind to the hit's own tick drops AFTER (a discarded future) and the schedule; rescheduling from the log brings it back for the resim
    kf_store_rewind(k, 1, hit);
    CHECK(!kf_store_find(k, 1, hit + KF_AFTER_TICKS) && kf_store_find(k, 1, hit), "a rewind to the hit tick drops the AFTER, keeps the IMPACT");
    kf_store_reschedule(k, 1, hit, &l);
    for (u32 t = hit + 1; t <= hit + KF_AFTER_TICKS; t++) fake_world(&w, t, 2, 0), kf_store_capture(k, &w, 1), kf_store_due(k, 1, t, &l);
    CHECK(kf_store_find(k, 1, hit + KF_AFTER_TICKS), "the rebuilt schedule brings the AFTER back in the resim");
    // a load landing after the AFTER's tick (a spectator, a late rewind) schedules nothing
    kf_store_rewind(k, 1, hit + KF_AFTER_TICKS + 3);
    kf_store_reschedule(k, 1, hit + KF_AFTER_TICKS + 3, &l);
    fake_world(&w, hit + KF_AFTER_TICKS + 3, 2, 0), kf_store_capture(k, &w, 1), kf_store_due(k, 1, hit + KF_AFTER_TICKS + 3, &l);
    CHECK(kf_store_find(k, 1, hit + KF_AFTER_TICKS), "...and the AFTER stays where it was");
    // eviction references all three moments
    for (u32 t = 100; t < 100 + 3 * KF_POOL; t++) {
        fake_world(&w, t, 2, 0), kf_store_capture(k, &w, 1), kf_store_due(k, 1, t, &l);
        kf_store_keep(k, 1, t, &l);
    }
    CHECK(kf_store_find(k, 1, kf_moment_tick(b, KF_MOMENT_BEFORE)) && kf_store_find(k, 1, kf_moment_tick(b, KF_MOMENT_IMPACT)) &&
              kf_store_find(k, 1, kf_moment_tick(b, KF_MOMENT_AFTER)),
          "a flood of other poses evicts none of the logged hit's three moments");
    // the pool covers everything a full log can reference, three moments each
    {
        KillLog f;
        kf_log_reset(&f);
        u32 spread = 1000;
        for (s32 a = 0; a < KF_PORTS; a++)
            for (u32 i = 0; i < KF_PER_PLAYER + 2; i++) {
                kf_log_hit(&f, a, (a + 1) % KF_PORTS, spread), kf_log_ko(&f, (a + 1) % KF_PORTS, a);
                spread += 30;
            }
        for (s32 a = 0; a < KF_PORTS; a++)
            for (s32 v = 0; v < KF_PORTS; v++)
                if (a != v) kf_log_hit(&f, a, v, spread), spread += 30;
        u32 refs = 0;
        for (u32 t = 1000; t < spread + 10; t++) {
            bool r = false;
            for (s32 a = 0; a < KF_PORTS && !r; a++) {
                for (s32 m = 0; m < KF_MOMENTS && !r; m++) {
                    if (f.land_tick[a] && kf_moment_tick(f.land_tick[a], m) == t) r = true;
                    for (s32 v = 0; v < KF_PORTS && !r; v++)
                        if (f.cand[v][a] && kf_moment_tick(f.cand[v][a], m) == t) r = true;
                    for (u32 i = 0; i < KF_PER_PLAYER && i < f.nkill[a] && !r; i++)
                        if (kf_moment_tick(f.kill[a][i].tick, m) == t) r = true;
                }
            }
            refs += r;
        }
        printf("   a full log references %u ticks (%d moments each: KF_POOL %d)\n", refs, KF_MOMENTS, KF_POOL);
        CHECK(refs + 1 <= KF_POOL, "the pool (%d) holds everything a full log can name (%u) and the final frame", KF_POOL, refs);
    }
    printf("   sizes: KfPose header %zu bytes, Entity %zu, the store (%u ring + %u pool poses, headers only) %zu bytes; a two-fighter pose %zu bytes\n",
           sizeof(KfPose), sizeof(Entity), (unsigned)KF_RING_TICKS, (unsigned)KF_POOL, sizeof(KfPose) * (KF_RING_TICKS + KF_POOL) + 2048,
           sizeof(KfPose) + 2 * sizeof(Entity));
    kf_store_free(k);
}

// 5. A scripted run: each tick a fake World; hits and KOs by script (a function of the tick and an input bit).
typedef struct Run {
    KillLog log;
    World w;
    KfStore *k;
} Run;

static u32 script_hits(u32 t, u32 in, s32 *att, s32 *vic)
{
    if ((t % 11u) == 3u || (in && (t % 5u) == 1u)) {
        *att = (s32)((t / 11u) % 3u == 0 ? 1u : 0u), *vic = *att ^ 1;
        return 1;
    }
    return 0;
}

static void run_tick(Run *r, u32 t, u32 in)
{
    fake_world(&r->w, t, 3, in ? 7u : 0u);
    kf_store_capture(r->k, &r->w, 1);
    kf_store_due(r->k, 1, t, &r->log);
    s32 a, v;
    if (script_hits(t, in, &a, &v)) {
        u32 pose = kf_pose_tick(t);
        kf_log_hit(&r->log, a, v, pose);
        kf_store_hit(r->k, 1, t, &r->log);
    }
    if (t % 37u == 0u) kf_log_ko(&r->log, (s32)((t / 37u) & 1u), (s32)((t / 37u) & 1u) ^ 1);
}

static bool same_poses(const Run *a, const Run *b, s32 *compared)
{
    const KillLog *l = &a->log;
    bool ok = !memcmp(&a->log, &b->log, sizeof a->log);
    for (s32 at = 0; at < KF_PORTS; at++)
        for (s32 i = 0; i < KF_PER_PLAYER && i < l->nkill[at]; i++)
            for (s32 m = 0; m < KF_MOMENTS; m++) {   // all three moments of every kill frame
                const u32 tk = kf_moment_tick(l->kill[at][i].tick, m);
                const KfPose *p = kf_store_find(a->k, 1, tk), *q = kf_store_find(b->k, 1, tk);
                ok &= p && q && kf_pose_digest(p) == kf_pose_digest(q);
                (*compared)++;
            }
    return ok;
}

static void rollback_tests(void)
{
    printf("5. rollback\n");
    static Run a, b;
    static KillLog snaps[512];
    a.k = kf_store_new(), b.k = kf_store_new();
    kf_log_reset(&a.log), kf_log_reset(&b.log);
    const u32 T = 400;
    for (u32 t = 1; t <= T; t++) run_tick(&a, t, 0);
    // b: every tick, sometimes a misprediction (the other input) a few ticks ahead, then a rollback to a snapshot
    u32 rollbacks = 0, between = 0;
    for (u32 t = 1; t <= T; t++) {
        snaps[t - 1] = b.log;   // (the state before tick t)
        run_tick(&b, t, 0);
        if (t % 13u == 0u && t > 8) {
            const u32 back = t - 6;
            for (u32 u = t + 1; u <= t + 4; u++) run_tick(&b, u, 1);   // the predicted future (wrong)
            b.log = snaps[back - 1];
            kf_store_rewind(b.k, 1, back - 1);
            // (the load: the schedule rebuilt from the loaded log, the loaded tick the ring's again)
            kf_store_reschedule(b.k, 1, back - 1, &b.log);
            fake_world(&b.w, back - 1, 3, 0), kf_store_capture(b.k, &b.w, 1), kf_store_due(b.k, 1, back - 1, &b.log);
            for (u32 u = back; u <= t; u++) run_tick(&b, u, 0);
            rollbacks++;
            // a rollback landing from a hit's step up to just before its AFTER tick: the schedule had to be rebuilt
            for (u32 h = back > KF_AFTER_TICKS + 2 ? back - KF_AFTER_TICKS : 1; h < back; h++)
                if ((h % 11u) == 3u && h > KF_PREHIT_TICKS) between++;
        }
    }
    s32 compared = 0;
    bool ok = same_poses(&a, &b, &compared);
    KillRec r[KF_SHOW_MAX];
    CHECK(ok && compared > 0, "after %u rollbacks: the same log and %d kill-frame poses byte-identical", rollbacks, (int)compared);
    CHECK(kf_log_kills(&a.log, 0, r) + kf_log_kills(&a.log, 1, r) > 3, "the script scored kill frames");
    CHECK(between > 0, "%u rollbacks landed between a hit and its AFTER capture (their three moments still identical)", between);
    // a second straight run (another machine): the same
    static Run c;
    c.k = kf_store_new();
    kf_log_reset(&c.log);
    for (u32 t = 1; t <= T; t++) run_tick(&c, t, 0);
    compared = 0;
    CHECK(same_poses(&a, &c, &compared), "two straight runs agree");
    kf_store_free(a.k), kf_store_free(b.k), kf_store_free(c.k);
}

int main(void)
{
    log_tests();
    failsafe_tests();
    sequence_tests();
    store_tests();
    moment_tests();
    rollback_tests();
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail ? 1 : 0;
}
