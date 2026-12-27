// killframe.c — the kill frames' log, the victory scene's sequence and the pose store (killframe.h).
#include "killframe.h"

#include <stdlib.h>
#include <string.h>

#include "sm_assets.h"

_Static_assert(sizeof(KillRec) == 8, "KillRec has no implicit padding");
_Static_assert(sizeof(KillLog) == 4 * KF_PORTS * KF_PORTS + 4 * KF_PORTS + 2 * KF_PORTS + sizeof(KillRec) * KF_PORTS * KF_PER_PLAYER + 8 &&
                   sizeof(KillLog) % 8 == 0,
               "KillLog has no implicit padding");
_Static_assert(KF_RING_TICKS > KF_PREHIT_TICKS, "the ring holds the pre-hit tick when the hit is read");
_Static_assert(KF_SHOW_MOMENT >= 0 && KF_SHOW_MOMENT < KF_MOMENTS, "a moment of a kill frame");
_Static_assert(KF_SHOW_MAX <= KF_PER_PLAYER, "the scene shows kept frames");

// --- the log -----------------------------------------------------------------------------------------------------

void kf_log_reset(KillLog *l) { memset(l, 0, sizeof *l); }

static bool port_ok(s32 p) { return p >= 0 && p < KF_PORTS; }

void kf_log_hit(KillLog *l, s32 attacker, s32 victim, u32 pose_tick)
{
    if (!pose_tick || !port_ok(attacker) || !port_ok(victim) || attacker == victim) return;
    l->cand[victim][attacker] = pose_tick;
    l->land_tick[attacker] = pose_tick;
    l->land_victim[attacker] = (u8)victim;
}

bool kf_log_ko(KillLog *l, s32 victim, s32 by)
{
    if (!port_ok(victim)) return false;
    bool did = false;
    if (port_ok(by) && by != victim && l->cand[victim][by]) {
        KillRec *r = &l->kill[by][l->nkill[by] % KF_PER_PLAYER];
        memset(r, 0, sizeof *r);
        r->tick = l->cand[victim][by];
        r->attacker = (u8)by, r->victim = (u8)victim;
        u32 nk = (u32)l->nkill[by] + 1u;   // (kept below 2 rings: the same slot order, "full" once past one)
        if (nk >= 2u * KF_PER_PLAYER) nk -= KF_PER_PLAYER;
        l->nkill[by] = (u8)nk;
        did = true;
    }
    memset(l->cand[victim], 0, sizeof l->cand[victim]);
    return did;
}

void kf_log_decided(KillLog *l, u32 tick) { l->decided_tick = tick; }

s32 kf_log_kills(const KillLog *l, s32 attacker, KillRec *out)
{
    if (!port_ok(attacker)) return 0;
    const u32 total = l->nkill[attacker];
    const u32 n = total < KF_SHOW_MAX ? total : KF_SHOW_MAX;
    for (u32 i = 0; i < n; i++) out[i] = l->kill[attacker][(total - n + i) % KF_PER_PLAYER];
    return (s32)n;
}

// --- the sequence ------------------------------------------------------------------------------------------------

KfShot kf_shot_at(const KillLog *l, s32 winner, u32 t, s32 moment)
{
    if (moment < 0 || moment >= KF_MOMENTS) moment = KF_MOMENT_BEFORE;
    KfShot s;
    memset(&s, 0, sizeof s);
    s.attacker = s.victim = 0xFF;
    if (!port_ok(winner)) return s;
    s.attacker = (u8)winner;
    const u32 held = t < VICTORY_FRAME_HOLD_TICKS ? t : VICTORY_FRAME_HOLD_TICKS;   // a lone frame: the push-in stops at a hold
    KillRec k[KF_SHOW_MAX];
    const s32 n = kf_log_kills(l, winner, k);
    if (n > 0) {
        // the deciding KO's frame first (the last), then the others in order from the first, cycling
        const u32 slot = (t / VICTORY_FRAME_HOLD_TICKS) % (u32)n;
        const s32 i = slot == 0 ? n - 1 : (s32)slot - 1;
        s.src = KF_SRC_KILL;
        s.index = (u8)i, s.count = (u8)n;
        s.tick = kf_moment_tick(k[i].tick, moment), s.victim = k[i].victim, s.moment = (u8)moment;
        s.attacker = port_ok(k[i].attacker) ? k[i].attacker : (u8)winner, s.hit = k[i].hit;   // (the record's: the winner's own in play)
        s.t = n > 1 ? t % VICTORY_FRAME_HOLD_TICKS : held;
        return s;
    }
    s.t = held;
    if (l->land_tick[winner]) {
        s.src = KF_SRC_LAND;
        s.tick = kf_moment_tick(l->land_tick[winner], moment), s.victim = l->land_victim[winner], s.moment = (u8)moment;
    } else if (l->decided_tick) {
        s.src = KF_SRC_DECIDED;
        s.tick = l->decided_tick;
    } else {
        s.src = KF_SRC_PLAIN;
    }
    return s;
}

// --- the store ---------------------------------------------------------------------------------------------------

struct KfStore {
    KfPose ring[KF_RING_TICKS];
    KfPose pool[KF_POOL];
    struct {
        u32 match, due;   // an AFTER pose waiting for its World tick
    } pending[KF_PENDING];
    u32 npending;
    u32 serial;   // ring captures so far (a pool entry names the capture it copied)
    u32 clock;    // keeps so far (eviction's clock)
};

KfStore *kf_store_new(void) { return calloc(1, sizeof(KfStore)); }

void kf_pose_release(KfPose *p)
{
    free(p->ent);
    memset(p, 0, sizeof *p);
}

void kf_store_free(KfStore *k)
{
    if (!k) return;
    for (u32 i = 0; i < KF_RING_TICKS; i++) kf_pose_release(&k->ring[i]);
    for (u32 i = 0; i < KF_POOL; i++) kf_pose_release(&k->pool[i]);
    free(k);
}

void kf_store_clear(KfStore *k)
{
    if (!k) return;
    k->npending = 0;
    for (u32 i = 0; i < KF_RING_TICKS; i++) k->ring[i].live = 0;
    for (u32 i = 0; i < KF_POOL; i++) k->pool[i].live = 0;
}

static bool pose_room(KfPose *p, u32 n)
{
    if (p->ent && p->cap >= n) return true;
    Entity *e = realloc(p->ent, sizeof(Entity) * (n ? n : 1));
    if (!e) return false;
    p->ent = e, p->cap = (u8)n;
    return true;
}

// The World's fighter bodies (in play: SM_KIND_FIGHTER, a player's port) and the header fields the draws read.
bool kf_pose_fill(KfPose *p, const World *w, u32 match, u32 tick)
{
    s32 idx[KF_BODIES];
    u32 n = 0;
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES && n < KF_BODIES; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_FIGHTER && e->fighter.port >= 0 && e->fighter.port < KF_PORTS) idx[n++] = i;
    }
    if (!pose_room(p, n)) {
        p->live = 0;
        return false;
    }
    p->match = match, p->tick = tick, p->n = (u8)n, p->live = 1;
    memset(p->index, -1, sizeof p->index);
    memset(&p->head, 0, sizeof p->head);
    p->head.tick = w->tick;
    p->head.nentities = w->nentities;
    p->head.game_status = w->game_status;
    p->head.rules = w->rules;
    memcpy(p->head.players, w->players, sizeof p->head.players);
    memcpy(p->head.game_ext, w->game_ext, sizeof p->head.game_ext);
    p->head.hybrid = w->hybrid;
    p->head.beat = w->beat;
    for (u32 b = 0; b < n; b++) {
        p->index[b] = (s8)idx[b];
        memcpy(&p->ent[b], &w->entities[idx[b]], sizeof(Entity));
    }
    return true;
}

static bool pose_copy(KfPose *d, const KfPose *s)
{
    if (!pose_room(d, s->n)) {
        d->live = 0;
        return false;
    }
    d->match = s->match, d->tick = s->tick, d->serial = s->serial, d->n = s->n, d->live = 1;
    memcpy(d->index, s->index, sizeof d->index);
    d->head = s->head;
    memcpy(d->ent, s->ent, sizeof(Entity) * s->n);
    return true;
}

void kf_store_capture(KfStore *k, const World *w, u32 match)
{
    if (!k) return;
    KfPose *p = &k->ring[w->tick % KF_RING_TICKS];
    if (kf_pose_fill(p, w, match, w->tick)) p->serial = ++k->serial;
}

// Is `tick` one of the moments (BEFORE, IMPACT, AFTER) of a hit the log names, or the decided tick?
static bool ref_moment(u32 r, u32 tick)
{
    return r && (tick == r || tick == r + KF_PREHIT_TICKS || tick == r + KF_PREHIT_TICKS + KF_AFTER_TICKS);
}

static bool log_refs(const KillLog *l, u32 tick)
{
    if (!l || !tick) return false;
    if (l->decided_tick == tick) return true;
    for (s32 a = 0; a < KF_PORTS; a++) {
        if (ref_moment(l->land_tick[a], tick)) return true;
        for (s32 v = 0; v < KF_PORTS; v++)
            if (ref_moment(l->cand[v][a], tick)) return true;
        const u32 n = l->nkill[a] < KF_PER_PLAYER ? l->nkill[a] : KF_PER_PLAYER;
        for (u32 i = 0; i < n; i++)
            if (ref_moment(l->kill[a][i].tick, tick)) return true;
    }
    return false;
}

// The pool's entry for (match, key): the one it has, else a free one, else the one least recently referenced (never
// one the log references now, nor the match's final frame, while another can go).
static KfPose *pool_slot(KfStore *k, u32 match, u32 key, const KillLog *refs)
{
    k->clock++;
    KfPose *found = NULL, *free_slot = NULL, *old = NULL;
    for (u32 i = 0; i < KF_POOL; i++) {
        KfPose *p = &k->pool[i];
        if (!p->live) {
            if (!free_slot) free_slot = p;
            continue;
        }
        if (p->match == match && p->tick == key) found = p;
        if (p->match == match && (p->tick == KF_TICK_FINAL || log_refs(refs, p->tick))) p->used = k->clock;
    }
    if (found) return found;
    if (free_slot) return free_slot;
    for (u32 i = 0; i < KF_POOL; i++) {
        KfPose *p = &k->pool[i];
        if (p->used == k->clock) continue;
        if (!old || p->used < old->used) old = p;
    }
    return old ? old : &k->pool[0];
}

bool kf_store_keep(KfStore *k, u32 match, u32 tick, const KillLog *refs)
{
    if (!k || !tick) return false;
    const KfPose *r = &k->ring[tick % KF_RING_TICKS];
    if (!r->live || r->match != match || r->tick != tick) return false;
    KfPose *d = pool_slot(k, match, tick, refs);
    if (d->live && d->match == match && d->tick == tick && d->serial == r->serial) return true;   // (this capture's: kept)
    if (!pose_copy(d, r)) return false;
    d->used = k->clock;
    return true;
}

void kf_store_hit(KfStore *k, u32 match, u32 hit_tick, const KillLog *refs)
{
    if (!k || hit_tick <= KF_PREHIT_TICKS) return;
    kf_store_keep(k, match, hit_tick - KF_PREHIT_TICKS, refs);
    kf_store_keep(k, match, hit_tick, refs);
    const u32 due = hit_tick + KF_AFTER_TICKS;
    for (u32 i = 0; i < k->npending; i++)
        if (k->pending[i].match == match && k->pending[i].due == due) return;
    if (k->npending < KF_PENDING) k->pending[k->npending].match = match, k->pending[k->npending].due = due, k->npending++;
}

void kf_store_due(KfStore *k, u32 match, u32 tick, const KillLog *refs)
{
    if (!k) return;
    u32 n = 0;
    for (u32 i = 0; i < k->npending; i++) {
        const u32 pm = k->pending[i].match, due = k->pending[i].due;
        if (pm == match && due == tick) kf_store_keep(k, match, due, refs);
        if (pm == match && due > tick) k->pending[n++] = k->pending[i];   // (still ahead; this tick's and the past's are done)
    }
    k->npending = n;
}

void kf_store_reschedule(KfStore *k, u32 match, u32 tick, const KillLog *l)
{
    if (!k) return;
    k->npending = 0;
    if (!l) return;
    u32 refs[KF_PORTS * KF_PORTS + KF_PORTS * (KF_PER_PLAYER + 1)];
    u32 n = 0;
    for (s32 a = 0; a < KF_PORTS; a++) {
        if (l->land_tick[a]) refs[n++] = l->land_tick[a];
        for (s32 v = 0; v < KF_PORTS; v++)
            if (l->cand[v][a]) refs[n++] = l->cand[v][a];
        const u32 m = l->nkill[a] < KF_PER_PLAYER ? l->nkill[a] : KF_PER_PLAYER;
        for (u32 i = 0; i < m; i++) refs[n++] = l->kill[a][i].tick;
    }
    for (u32 i = 0; i < n; i++) {
        const u32 due = kf_moment_tick(refs[i], KF_MOMENT_AFTER);
        if (due < tick) continue;   // (a due tick that is the loaded tick itself is taken as the load recaptures it: kf_store_due)
        bool dup = false;
        for (u32 j = 0; j < k->npending; j++) dup |= k->pending[j].due == due;
        if (!dup && k->npending < KF_PENDING) k->pending[k->npending].match = match, k->pending[k->npending].due = due, k->npending++;
    }
}

bool kf_store_keep_world(KfStore *k, const World *w, u32 match, u32 key, const KillLog *refs)
{
    if (!k) return false;
    KfPose *d = pool_slot(k, match, key, refs);
    if (!kf_pose_fill(d, w, match, key)) return false;
    d->serial = 0, d->used = k->clock;
    return true;
}

void kf_store_rewind(KfStore *k, u32 match, u32 tick)
{
    if (!k) return;
    k->npending = 0;   // (the schedule belonged to a discarded future: the caller rebuilds it from the log, kf_store_reschedule)
    for (u32 i = 0; i < KF_RING_TICKS; i++) {
        KfPose *p = &k->ring[i];
        if (p->live && (p->match != match || p->tick > tick)) p->live = 0;
    }
    for (u32 i = 0; i < KF_POOL; i++) {
        KfPose *p = &k->pool[i];
        if (p->live && (p->match > match || (p->match == match && p->tick > tick))) p->live = 0;
    }
}

const KfPose *kf_store_find(const KfStore *k, u32 match, u32 key)
{
    if (!k) return NULL;
    for (u32 i = 0; i < KF_POOL; i++) {
        const KfPose *p = &k->pool[i];
        if (p->live && p->match == match && p->tick == key) return p;
    }
    return NULL;
}

void kf_pose_world(const KfPose *p, World *w)
{
    memset(w, 0, sizeof *w);
    w->tick = p->head.tick;
    w->nentities = p->head.nentities;
    w->game_status = p->head.game_status;
    w->rules = p->head.rules;
    memcpy(w->players, p->head.players, sizeof w->players);
    memcpy(w->game_ext, p->head.game_ext, sizeof w->game_ext);
    w->hybrid = p->head.hybrid;
    w->beat = p->head.beat;
    for (u32 b = 0; b < p->n; b++)
        if (p->index[b] >= 0 && p->index[b] < SM_MAX_ENTITIES) memcpy(&w->entities[p->index[b]], &p->ent[b], sizeof(Entity));
}

u64 kf_pose_digest(const KfPose *p)
{
    u64 h = sm_hash64(&p->head, sizeof p->head, 0x4B465053ull ^ p->n);
    h = sm_hash64(p->index, sizeof p->index, h);
    return p->n ? sm_hash64(p->ent, sizeof(Entity) * p->n, h) : h;
}

s32 kf_store_count(const KfStore *k)
{
    s32 n = 0;
    for (u32 i = 0; k && i < KF_POOL; i++) n += k->pool[i].live;
    return n;
}
