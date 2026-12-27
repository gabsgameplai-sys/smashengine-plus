// kf_check.h — the kill frames' checks, shared by the scripted per-game match tests (FRONTEND §3.10 "The victory
// screen"; killframe.h), next to lap_check.h. The log (FsState.kills) rides the snapshot, so the tests' restore-and-resim
// identity (the saved bytes and the draw list compared) already covers it; this adds the presentation half:
//   kf_compare  after each resim: every pose the run's log names that both sessions' stores hold is the same bytes
//               (kf_pose_digest): the store a rollback and its resimulation leave is the one the run made;
//   kf_results  each results tick of the run: the screen has exactly one kill-frame scene command (UI_MODEL_KILL_FRAME),
//               its shot is kf_shot_at's for the log, and (on the first) the run's store holds the shot's pose when it
//               names one (a KILL, LAND or DECIDED shot: the session recorded it as it played).
#pragma once
#include <stdio.h>

#include "fsession.h"
#include "ui/results_pool.h"

typedef struct KfWatch {
    s32 compared, differ;       // poses compared between the run and a resim, and how many differed
    s32 scene_ticks, bad_ticks; // results ticks with one scene command matching kf_shot_at, and the others
    s32 src;                    // the first results tick's shot source (KF_SRC_*), -1 none seen
    s32 kills;                  // the winner's kill frames
    bool pose_held;             // the run's store held the first shot's pose
    s32 moments;                // how many of the first KILL / LAND shot's hit's three moments the run's store held (0..3; -1: not a hit shot)
} KfWatch;

static void kf_watch_init(KfWatch *k)
{
    memset(k, 0, sizeof *k);
    k->src = -1, k->moments = -1;
}

static void kf_compare(KfWatch *k, const FSession *run, const FSession *tmp)
{
    const KillLog *l = &run->st.kills;
    const u32 match = run->st.match_count;
    u32 ticks[(KF_PORTS * KF_PORTS + KF_PORTS * (KF_PER_PLAYER + 1)) * KF_MOMENTS + 1];
    s32 n = 0;
    for (s32 m = 0; m < KF_MOMENTS; m++) {   // every hit's three moments
        for (s32 v = 0; v < KF_PORTS; v++)
            for (s32 a = 0; a < KF_PORTS; a++)
                if (l->cand[v][a]) ticks[n++] = kf_moment_tick(l->cand[v][a], m);
        for (s32 a = 0; a < KF_PORTS; a++) {
            if (l->land_tick[a]) ticks[n++] = kf_moment_tick(l->land_tick[a], m);
            for (s32 i = 0; i < KF_PER_PLAYER && i < l->nkill[a]; i++) ticks[n++] = kf_moment_tick(l->kill[a][i].tick, m);
        }
    }
    if (l->decided_tick) ticks[n++] = l->decided_tick;
    for (s32 i = 0; i < n; i++) {
        const KfPose *p = kf_store_find(run->kf, match, ticks[i]), *q = kf_store_find(tmp->kf, match, ticks[i]);
        if (!p || !q) continue;
        k->compared++;
        k->differ += kf_pose_digest(p) != kf_pose_digest(q);
    }
}

static void kf_results(KfWatch *k, const FSession *run, const UiDrawList *dl)
{
    if (run->st.phase != SESSION_RESULTS || run->st.timer == 0) return;   // (the opening tick drew the match's last list)
    const MatchStats *m = &run->st.stats;
    const s32 winner = m->winner < SESSION_MAX_PLAYERS ? (s32)m->winner : -1;
    // (the results step emits the screen for the timer before its increment)
    const KfShot want = kf_shot_at(&run->st.kills, winner, run->st.timer - 1, results_generic_moment());
    s32 n = 0;
    bool same = false;
    for (s32 i = 0; i < dl->count; i++) {
        const UiCmd *c = &dl->cmd[i];
        if (c->kind != UI_CMD_MODEL || c->id != UI_MODEL_KILL_FRAME) continue;
        n++;
        same = c->arg[0] == want.tick && (c->arg[1] & 0xFFu) == want.attacker && ((c->arg[1] >> 8) & 0xFFu) == want.victim &&
               ((c->arg[1] >> 16) & 0xFFu) == want.src && (c->arg[2] & 0xFFFFu) == want.t && ((c->arg[2] >> 20) & 3u) == want.moment;
    }
    if (n == 1 && same) k->scene_ticks++;
    else k->bad_ticks++;
    if (k->src < 0) {
        KillRec r[KF_SHOW_MAX];
        k->src = want.src;
        k->kills = kf_log_kills(&run->st.kills, winner, r);
        k->pose_held = want.src == KF_SRC_PLAIN || kf_store_find(run->kf, run->st.match_count, want.tick) != NULL;
        if (want.src == KF_SRC_KILL || want.src == KF_SRC_LAND) {
            k->moments = 0;
            for (s32 mo = 0; mo < KF_MOMENTS; mo++)
                k->moments += kf_store_find(run->kf, run->st.match_count, kf_moment_tick(kf_before_of(want.tick, want.moment), mo)) != NULL;
        }
    }
}

// The report; returns the failures (0 or 1).
static int kf_report(const KfWatch *k)
{
    static const char *const kSrc[] = { "none", "kill", "last hit", "decided", "plain" };
    printf("kill frames: the winner's %d, the first shot's source %s (pose %s), %d results ticks with the scene (%d bad); "
           "%d poses compared after resims, %d differ, the first hit's moments held: %d of %d\n",
           (int)k->kills, k->src >= 0 && k->src <= KF_SRC_PLAIN ? kSrc[k->src] : "-", k->pose_held ? "held" : "MISSING",
           (int)k->scene_ticks, (int)k->bad_ticks, (int)k->compared, (int)k->differ, (int)k->moments, KF_MOMENTS);
    if (k->moments >= 0 && k->moments < KF_MOMENTS) {
        printf("FAIL: only %d of the first kill frame's three moments were kept\n", (int)k->moments);
        return 1;
    }
    if (!k->scene_ticks || k->bad_ticks || k->src <= KF_SRC_NONE || !k->pose_held || !k->compared || k->differ) {
        printf("FAIL: the kill frames (scene ticks %d, bad %d, source %d, pose held %d, compared %d, differ %d)\n", (int)k->scene_ticks,
               (int)k->bad_ticks, (int)k->src, (int)k->pose_held, (int)k->compared, (int)k->differ);
        return 1;
    }
    return 0;
}
