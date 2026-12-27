// lap_check.h — the victory lap's check, shared by the scripted per-game match tests (FRONTEND §3.10 "The victory screen";
// ui/vtrans.h): once the match is decided the sim runs on (World.rules.lap) with the result latched. On the lap's second
// tick every fighter still in play is put past the stage's right blast line (sim_place_fighter); call lap_push after each
// fsession_step of the run AND of its resims (so the restore-and-resim identity still holds). lap_watch, after each step of
// the run, records the latched result at the decision and counts any change to it through the lap and at the results:
// nobody may be KO'd (no stock lost, nobody newly out) and the places, KOs, falls and self-destructs stand.
#pragma once
#include <string.h>

#include "fsession.h"
#include "sm_player.h"
#include "sm_sim.h"

static void lap_push(FSession *s)
{
    if (s->st.phase != SESSION_MATCH || s->st.timer != 2 || !s->sim.assets) return;
    const StageRect *b = &s->sim.assets->stage.blast;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (s->st.desc.slot[p].active && !s->sim.world.rules.out[p] && s->st.desc.slot[p].game == s->st.desc.stage_game)
            sim_place_fighter(&s->sim, p, b->right + (b->right - b->left) * 0.05F, (b->top + b->bottom) * 0.5F, 1);
}

typedef struct LapWatch {
    bool have, pushed;
    MatchStats stats;
    s8 stocks[SM_MAX_PORTS];
    u8 out[SM_MAX_PORTS];
    s32 changes;      // the latched result changed (a KO in the lap, a stat moved)
    s32 lap_ticks;    // lap ticks seen with the survivors past the blast line
} LapWatch;

static void lap_watch(LapWatch *L, const FSession *s)
{
    const World *w = &s->sim.world;
    if (s->st.phase == SESSION_MATCH && s->st.timer == 1 && !L->have) {
        L->have = true;
        L->stats = s->st.stats;
        memcpy(L->stocks, w->rules.stocks, sizeof L->stocks);
        memcpy(L->out, w->rules.out, sizeof L->out);
        return;
    }
    if (!L->have) return;
    const MatchStats *m = &s->st.stats, *k = &L->stats;
    bool same = !memcmp(m->kos, k->kos, sizeof m->kos) && !memcmp(m->falls, k->falls, sizeof m->falls) &&
                !memcmp(m->sds, k->sds, sizeof m->sds) && !memcmp(m->out_order, k->out_order, sizeof m->out_order) && m->nout == k->nout;
    if (s->st.phase == SESSION_MATCH && s->st.timer >= 2) {
        same = same && !memcmp(w->rules.stocks, L->stocks, sizeof L->stocks) && !memcmp(w->rules.out, L->out, sizeof L->out);
        if (s->st.timer > 2 && s->st.timer <= VT_LAP_END && s->sim.assets) {
            for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
                const Entity *e = s->st.desc.slot[p].active && !w->rules.out[p] ? player_active_c(w, p) : NULL;
                if (e && e->posture.pos.x > s->sim.assets->stage.blast.right) L->lap_ticks++, L->pushed = true;
            }
        }
    }
    if (!same) L->changes++;
}
