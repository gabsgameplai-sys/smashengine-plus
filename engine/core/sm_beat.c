// sm_beat.c — see sm_beat.h (research/crossgame.md §20).
#include "sm_beat.h"

#include <stdio.h>
#include <string.h>

#include "sm_player.h"
#include "sm_sim.h"

_Static_assert(SM_BEAT_PORTS == SM_MAX_PORTS, "beat ports");
_Static_assert(SM_BEAT_FIGHTERS == SM_PLAYER_BODIES, "beat fighters");
_Static_assert(sizeof(BeatRule) == 8 && sizeof(BeatPlayer) == 16, "beat: explicit padding");

// --- the schedule -------------------------------------------------------------------------------------------------

u32 beat_tick(u32 go, s32 offset, u32 bpm100, u32 k)
{
    if (!bpm100) bpm100 = SM_BEAT_DEF_BPM100;
    // 60 ticks a second: a beat is 3600 / bpm ticks = 360000 / bpm100; each beat's tick from k (no accumulation)
    u64 t = (u64)k * 360000u / (u64)bpm100;
    return go + (u32)(offset > 0 ? offset : 0) + (u32)t;
}

BeatRule beat_rule_resolved(BeatRule r)
{
    if (!r.bpm100) r.bpm100 = SM_BEAT_DEF_BPM100;
    if (r.bpm100 < SM_BEAT_BPM100_MIN) r.bpm100 = SM_BEAT_BPM100_MIN;
    if (r.bpm100 > SM_BEAT_BPM100_MAX) r.bpm100 = SM_BEAT_BPM100_MAX;
    if (!r.every) r.every = SM_BEAT_DEF_EVERY;
    if (r.every > SM_BEAT_EVERY_MAX) r.every = SM_BEAT_EVERY_MAX;
    if (r.mode > SM_BEAT_VIDEO) r.mode = SM_BEAT_LATE;
    if (r.offset < 0) r.offset = 0;
    r._pad = 0;
    return r;
}

// --- setup --------------------------------------------------------------------------------------------------------

bool beat_add_rotation(Sim *s, s32 port, const CharId *chr, s32 n, char *err, size_t errlen)
{
    World *w = &s->world;
    if (port < 0 || port >= SM_MAX_PORTS || n < 0 || n > SM_BEAT_FIGHTERS - 1)
        return snprintf(err, errlen, "beat: a bad rotation for port %d", (int)port), false;
    Entity *base = player_active(w, port);
    if (!base) return snprintf(err, errlen, "beat: port %d has no fighter", (int)port), false;
    const GameModule *bg = entity_game(w, base);
    if (w->players[port].n != 1)
        return snprintf(err, errlen, "beat: P%d's %s brings bodies of its own (research/crossgame.md §20.5)", (int)port + 1,
                        entity_char(w, base)->name), false;
    if (!bg->split || !bg->split->wake)
        return snprintf(err, errlen, "beat: %s fighters don't swap (research/crossgame.md §20.5)", bg->name), false;
    for (s32 k = 0; k < n; k++) {
        const CharData *c = world_char(w, chr[k]);
        const GameModule *g = c && c->game < SM_GAME_COUNT ? s->assets->games[c->game] : NULL;
        if (!g) return snprintf(err, errlen, "beat: P%d's fighter %d isn't in the match", (int)port + 1, (int)k + 2), false;
        if (!g->split || !g->split->wake)
            return snprintf(err, errlen, "beat: %s fighters don't swap (research/crossgame.md §20.5)", g->name), false;
        SmBodySpec b[SM_PLAYER_BODIES];
        if (g->bodies && g->bodies(c->kind, b, SM_PLAYER_BODIES - 1))
            return snprintf(err, errlen, "beat: %s %s brings bodies of its own (research/crossgame.md §20.5)", g->name, c->name), false;
        Entity *e = sim_add_body(s, port, chr[k], SM_BODY_TWIN);
        if (!e) return snprintf(err, errlen, "beat: P%d's %s couldn't be spawned", (int)port + 1, c->name), false;
        e->kind = SM_KIND_DORMANT;
    }
    BeatPlayer *bp = &w->beat.p[port];
    memset(bp, 0, sizeof *bp);
    bp->n = (u8)(n + 1);
    return true;
}

void beat_start(Sim *s, BeatRule rule)
{
    BeatState *b = &s->world.beat;
    BeatRule r = beat_rule_resolved(rule);
    b->on = 1;
    b->every = r.every;
    b->mode = r.mode;
    b->bpm100 = r.bpm100;
    b->offset = r.offset;
    b->next = 0;
    b->last_beat = 0;
}

// --- the frame ----------------------------------------------------------------------------------------------------

s32 beat_next_body(const World *w, s32 port)
{
    if (!w->beat.on || port < 0 || port >= SM_BEAT_PORTS) return -1;
    const BeatPlayer *bp = &w->beat.p[port];
    if (bp->n < 2) return -1;
    if (bp->pending) return bp->pending - 1;
    return (w->players[port].active + 1) % bp->n;
}

u32 beat_beats_to_swap(const World *w)
{
    const BeatState *b = &w->beat;
    if (!b->on || !b->every) return 0;
    u32 k = b->next;
    while (!beat_is_swap(b->every, k)) k++;
    return k - b->next + 1;
}

// The player's swap to body `to` if its active body may now: true when it swapped.
static bool try_swap(World *w, s32 port, Entity *e, s32 to)
{
    Entity *t = player_body(w, port, to);
    if (!t || t == e || split_locked_to(w, e, t)) return false;
    if (!split_swap_to(w, e, t)) return false;
    BeatPlayer *bp = &w->beat.p[port];
    bp->swaps++;
    bp->last_swap = w->tick;
    return true;
}

void beat_step(World *w)
{
    BeatState *b = &w->beat;
    if (!b->on || b->mode == SM_BEAT_VIDEO) return;   // (a video-mask match's swaps: vmask_step)
    // the beat landing on this step (the step that started at tick w->tick - 1): at most one, beats being >= 6 ticks
    // apart
    bool swap_beat = false;
    if (w->tick >= 1 && w->tick - 1 >= beat_tick(w->go_tick, b->offset, b->bpm100, b->next)) {
        swap_beat = beat_is_swap(b->every, b->next);
        b->last_beat = w->tick - 1;
        b->next++;
    }
    for (s32 port = 0; port < SM_BEAT_PORTS; port++) {
        BeatPlayer *bp = &b->p[port];
        if (bp->n < 2) continue;
        Entity *e = player_active(w, port);
        if (!e || e->kind != SM_KIND_FIGHTER) {   // out of the match (its bodies stopped)
            bp->pending = 0;
            continue;
        }
        s32 cur = w->players[port].active;
        if (swap_beat) {
            if (bp->pending) {
                // a swap still waits: no backlog, its target moves on (a full turn back to the active body cancels it)
                s32 to = (bp->pending - 1 + 1) % bp->n;
                bp->advanced++;
                if (to == cur) {
                    bp->pending = 0;
                    bp->skipped++;
                    continue;
                }
                bp->pending = (u8)(1 + to);
            } else {
                s32 to = (cur + 1) % bp->n;
                if (try_swap(w, port, e, to)) continue;
                if (b->mode == SM_BEAT_SKIP) {
                    bp->skipped++;
                    continue;
                }
                bp->pending = (u8)(1 + to);
                continue;   // (it was just tried)
            }
        }
        if (bp->pending && try_swap(w, port, e, bp->pending - 1)) {
            bp->pending = 0;
            bp->late++;
        }
    }
    sim_view_as(w, 0);
}
