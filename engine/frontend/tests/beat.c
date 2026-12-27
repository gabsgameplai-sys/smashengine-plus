// frontend_beat — to-the-beat matches (research/crossgame.md §20, sm_beat.h):
//
//   frontend_beat [--rom smash_64.z64] [--iso melee.iso] [--brawl-iso ...] [--sm4sh-wua ...] [--ult-arc ...]
//
// 1. The schedule (pure): each beat's tick from its index at several BPMs over a million beats (within a tick of the
//    exact time, no drift, gaps of floor or ceil), the offset, every-N, the settings' defaults and clamps.
// 2. The schedule in a match: over a long match the beats land and the swaps happen on exactly those ticks.
// 3. The rotation: three fighters of three games for P1, two for P2; every swap beat both swap on its tick, in order,
//    each swap's transfer checked (the split's: position, facing, percent, carried states, timers).
// 4. Locked states: an attack, a grab (both holder and held), hitlag (then a carried hitstun), under late and skip;
//    no backlog (at most one swap pending, a new swap beat moves its target on, a full turn cancels it).
// 5. Same-game rotations in every game, and random play (two players, attacks, grabs, jumps) for a mixed rotation:
//    every swap from a swappable state, dormant bodies untouched, rollback byte-identical, a flipped input diverging;
//    how often a swap beat lands locked at every 1 and every 2 (the default's reason, §20.2).
// 6. The frontend session (the descriptor's beat and rotations, a CPU player): rollback identity, and the session
//    checksum changing with each setting.
// SKIPs what lacks game data.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "gamedata.h"
#include "melee_game.h"
#include "sm_beat.h"
#include "sm_player.h"
#include "sm_split.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static int s_fails;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fails++; } } while (0)

static bool have(s32 mgame) { return (s_content.games >> mgame) & 1u; }

static bool kind_of(s32 mgame, const char *id, s32 *kind)
{
    s32 cell = session_cell_find_in(&s_content, id, mgame), e = session_cell_entry(&s_content, cell, mgame);
    if (e < 0 || !s_content.roster[e].ok) return false;
    *kind = s_content.roster[e].kind;
    return true;
}

// A match: the stage (SmGame, its stage id), each player's rotation (ManifestGame, canonical id), the beat.
typedef struct Fx { s32 g; const char *id; } Fx;
typedef struct Setup {
    const char *label;
    s32 sgame, stage;
    s32 n[2];
    Fx f[2][SM_BEAT_FIGHTERS];
    BeatRule rule;
} Setup;

static const MatchAssets *setup_assets(const Setup *u, CharId chr[2][SM_BEAT_FIGHTERS])
{
    if (!have(u->sgame - 1)) return NULL;
    for (s32 i = 0; i <= ASSET_CACHE_KEEP_TICKS; i++) asset_cache_tick(&s_cache);   // (the last test's assets may go: many keys)
    if (getenv("BEAT_DEBUG")) printf("  (assets: %s)\n", u->label);
    MatchKey k;
    memset(&k, 0, sizeof k);
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.stage_game = u->sgame, k.stage = u->stage;
    s32 kinds[2][SM_BEAT_FIGHTERS];
    for (s32 p = 0; p < 2; p++)
        for (s32 j = 0; j < u->n[p]; j++) {
            if (!have(u->f[p][j].g) || !kind_of(u->f[p][j].g, u->f[p][j].id, &kinds[p][j])) {
                if (getenv("BEAT_DEBUG")) printf("  (no %d:%s)\n", (int)u->f[p][j].g, u->f[p][j].id);
                return NULL;
            }
            s32 g = fsession_sm_game(u->f[p][j].g);
            bool seen = false;
            for (s32 i = 0; i < k.nchars; i++) seen |= k.games[i] == g && k.kinds[i] == kinds[p][j];
            if (!seen && k.nchars < MATCH_KEY_CHARS) k.games[k.nchars] = g, k.kinds[k.nchars++] = kinds[p][j];
        }
    AssetEntry *e = asset_cache_get(&s_cache, &k, true);
    if (!e) {
        if (getenv("BEAT_DEBUG")) printf("  (no assets for the key)\n");
        return NULL;
    }
    for (s32 p = 0; p < 2; p++)
        for (s32 j = 0; j < u->n[p]; j++) {
            s32 c = sim_char_for(e->assets, (GameId)fsession_sm_game(u->f[p][j].g), kinds[p][j]);
            if (c < 0 && getenv("BEAT_DEBUG")) printf("  (no char %d:%s kind %d)\n", (int)u->f[p][j].g, u->f[p][j].id, (int)kinds[p][j]);
            if (c < 0) return NULL;
            chr[p][j] = (CharId)c;
        }
    return e->assets;
}

static Sim *beat_sim(const Setup *u)
{
    CharId chr[2][SM_BEAT_FIGHTERS];
    const MatchAssets *a = setup_assets(u, chr);
    if (!a) {
        printf("SKIP: %s: no data\n", u->label);
        return NULL;
    }
    Sim *s = malloc(sizeof *s);
    sim_init(s, a, 1234, 0);
    SimSlot slots[2] = { { chr[0][0], 0 }, { chr[1][0], 1 } };
    char err[200];
    bool ok = sim_start_match(s, slots, 2);
    for (s32 p = 0; ok && p < 2; p++)
        if (u->n[p] >= 2 && !beat_add_rotation(s, p, &chr[p][1], u->n[p] - 1, err, sizeof err)) {
            printf("FAIL: %s: %s\n", u->label, err);
            ok = false;
        }
    if (!ok) {
        s_fails++;
        free(s);
        return NULL;
    }
    beat_start(s, u->rule);
    sim_rules_enable(s, 4);
    return s;
}

static void step(Sim *s, SmPad a, SmPad b)
{
    SmPad p[2] = { a, b };
    sim_step_pads(s, p, 2);
}

static const SmPad kNone;
static SmPad stick(s8 x, s8 y, u16 buttons) { SmPad p = { x, y, 0, 0, 0, 0, buttons }; return p; }
static Entity *active(World *w, s32 port) { return player_active(w, port); }
static f32 xc(const World *w, s32 port) { return split_anchor(w, player_active_c(w, port)); }   // (canonical x)
static const char *cls(World *w, const Entity *e) { return split_class_name(split_class(w, e)); }

static s32 hitlag_of(World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return g->xg && g->xg->hitlag_left ? g->xg->hitlag_left(w, e) : 0;
}

// The next beat lands on the coming step (the one starting at this tick) and is a swap beat: the schedule's offset
// moved so (a test's shortcut to put a beat inside a state; the schedule is still the formula's).
static void beat_now(World *w)
{
    BeatState *b = &w->beat;
    // the last swap beat whose formula tick (offset 0) isn't past this tick, the offset making it this tick
    u32 k = 0;
    for (u32 j = b->every; beat_tick(w->go_tick, 0, b->bpm100, j) <= w->tick; j += b->every) k = j;
    if (!k) {
        printf("  (beat_now: tick %u before the first swap beat)\n", (unsigned)w->tick);
        return;
    }
    b->next = k;
    b->offset = (s32)(w->tick - beat_tick(w->go_tick, 0, b->bpm100, k));
}

// --- 1. the schedule ------------------------------------------------------------------------------------------------

static void test_schedule_math(void)
{
    static const u32 bpms[] = { 12000, 12800, 14000, 9750, 17499, 3000, 60000, 13337, 17400 };
    for (size_t i = 0; i < sizeof bpms / sizeof bpms[0]; i++) {
        u32 bpm = bpms[i], lo = 360000u / bpm, hi = (360000u + bpm - 1) / bpm, prev = 0;
        s32 bad = 0;
        for (u32 k = 0; k <= 1000000u; k++) {
            u32 t = beat_tick(0, 0, bpm, k);
            // within a tick of the exact time k * 3600 / bpm: t <= exact < t + 1
            u64 exact100 = (u64)k * 360000u;
            if (!((u64)t * bpm <= exact100 && exact100 < (u64)(t + 1) * bpm) && bad++ < 2)
                printf("FAIL: schedule %u: beat %u at %u off the exact time\n", (unsigned)bpm, (unsigned)k, (unsigned)t);
            if (k && (t - prev < lo || t - prev > hi) && bad++ < 2)
                printf("FAIL: schedule %u: beat %u's gap %u not %u..%u\n", (unsigned)bpm, (unsigned)k, (unsigned)(t - prev), (unsigned)lo, (unsigned)hi);
            prev = t;
        }
        CHECK(!bad, "schedule %u.%02u BPM: a million beats each within a tick of exact, gaps %u..%u", (unsigned)(bpm / 100),
              (unsigned)(bpm % 100), (unsigned)lo, (unsigned)hi);
    }
    CHECK(beat_tick(0, 0, 12000, 1000000) == 30000000u, "schedule: 120 BPM's millionth beat on tick 30,000,000");
    CHECK(beat_tick(0, 0, 12800, 10000) == 281250u, "schedule: 128 BPM's 10,000th beat on tick 281,250");
    u32 g128[9];
    for (u32 k = 0; k < 9; k++) g128[k] = beat_tick(0, 0, 12800, k + 1) - beat_tick(0, 0, 12800, k);
    CHECK(g128[0] == 28 && g128[6] == 28 && g128[7] == 29 && g128[8] == 28, "schedule: 128 BPM's gaps 28 x7, then 29");
    CHECK(beat_tick(200, 15, 12000, 0) == 215u && beat_tick(200, 15, 12000, 3) == 305u, "schedule: GO and the offset shift it");
    CHECK(!beat_is_swap(2, 0) && !beat_is_swap(2, 1) && beat_is_swap(2, 2) && beat_is_swap(2, 4) && beat_is_swap(1, 1) && beat_is_swap(3, 9) &&
              !beat_is_swap(3, 10),
          "schedule: swap beats are every Nth from beat N");
    BeatRule d = beat_rule_resolved((BeatRule){ .on = 1 });
    CHECK(d.bpm100 == 12000 && d.every == 2 && d.mode == SM_BEAT_LATE && d.offset == 0, "settings: the defaults 120, 2, late, 0");
    BeatRule c = beat_rule_resolved((BeatRule){ .on = 1, .bpm100 = 100, .every = 99, .mode = 7, .offset = -5 });
    CHECK(c.bpm100 == SM_BEAT_BPM100_MIN && c.every == SM_BEAT_EVERY_MAX && c.mode == SM_BEAT_LATE && c.offset == 0, "settings: clamped");
    printf("schedule: a million beats at %d BPMs within a tick of exact, no drift\n", (int)(sizeof bpms / sizeof bpms[0]));
}

// The beats and the swaps over a match: each beat lands on its formula tick, every swap on a swap beat's.
static void schedule_match(const Setup *u, s32 ticks)
{
    Sim *s = beat_sim(u);
    if (!s) return;
    World *w = &s->world;
    BeatState *b = &w->beat;
    s32 beats = 0, bad = 0, swaps = 0, bad_swap = 0;
    u16 sw = b->p[0].swaps;
    for (s32 t = 0; t < ticks; t++) {
        u32 next = b->next;
        step(s, kNone, kNone);
        if (b->next != next) {
            u32 want = beat_tick(w->go_tick, b->offset, b->bpm100, next);
            if ((b->last_beat != want || b->next != next + 1) && bad++ < 3)
                printf("FAIL: %s: beat %u landed on %u, not %u\n", u->label, (unsigned)next, (unsigned)b->last_beat, (unsigned)want);
            beats++;
        }
        if (b->p[0].swaps != sw) {
            bool on_beat = b->next != next && beat_is_swap(b->every, next);
            if (!on_beat && bad_swap++ < 3) printf("FAIL: %s: a swap at tick %u off a swap beat\n", u->label, (unsigned)w->tick);
            swaps++;
            sw = b->p[0].swaps;
        } else if (b->next != next && beat_is_swap(b->every, next) && bad_swap++ < 3) {
            printf("FAIL: %s: swap beat %u (tick %u) didn't swap a standing fighter\n", u->label, (unsigned)next, (unsigned)w->tick);
        }
    }
    u32 expect = 0;
    while (beat_tick(w->go_tick, b->offset, b->bpm100, expect) < (u32)ticks) expect++;
    printf("%s: %d ticks, %d beats (%u expected), %d swaps\n", u->label, (int)ticks, (int)beats, (unsigned)expect, (int)swaps);
    CHECK(!bad && beats == (s32)expect, "%s: every beat on its tick (%d of %u)", u->label, (int)beats, (unsigned)expect);
    CHECK(!bad_swap && swaps == (s32)(expect - 1) / b->every, "%s: a swap on every swap beat, none between (%d)", u->label, (int)swaps);
    free(s);
}

// --- 3. the rotation and the transfer ----------------------------------------------------------------------------

// What a swap carried (the split's checks, research/crossgame.md §18.11): the same lag or hitstun frames, tumble, the
// knockback converted, the timers, the facing, the percent; a lag state only onto the floor.
static s32 s_carried[5];
static void check_transfer(World *w, const char *label, const Entity *old, const Entity *now)
{
    SplitCarry a, b;
    split_carry(w, old, &a);
    split_carry(w, now, &b);
    if (split_class_swappable(split_class(w, old))) a.kind = SM_SCARRY_NONE;
    // (a Brawl body checks its transitions at once in its wake's status change, but on a neutral controller: it acts on
    // the pad from its next tick, as the others do; brawl_split.c wake)
    CHECK(now->hit.body.intangible == old->hit.body.intangible && now->hit.body.invincible == old->hit.body.invincible,
          "%s: the timers carry (intangible %d / %d, invincible %d / %d)", label, (int)old->hit.body.intangible,
          (int)now->hit.body.intangible, (int)old->hit.body.invincible, (int)now->hit.body.invincible);
    CHECK(now->posture.facing == old->posture.facing, "%s: the facing carries (%s %s %s facing %d -> %s %s %s facing %d, its stick x %d)", label,
          entity_game(w, old)->name, entity_char(w, old)->name, cls(w, old), (int)old->posture.facing, entity_game(w, now)->name,
          entity_char(w, now)->name, cls(w, now), (int)now->posture.facing, (int)now->input.raw.stick_x);
    f32 pd = now->fighter.percent - old->fighter.percent;
    CHECK(pd >= 0.0F && pd < 1.0F, "%s: the percent carries (%.2f -> %.2f)", label, (double)old->fighter.percent, (double)now->fighter.percent);
    f32 dx = split_anchor(w, now) - split_anchor(w, old);
    CHECK(fabsf(dx) < 0.01F, "%s: the place carries (%.3f -> %.3f)", label, (double)split_anchor(w, old), (double)split_anchor(w, now));
    if (a.kind < 5) s_carried[a.kind]++;
    f32 r = split_scale(w, old->game) / split_scale(w, now->game);
    switch (a.kind) {
    case SM_SCARRY_LAND: case SM_SCARRY_JUMPSQUAT:
        CHECK(now->situation == SM_GROUND, "%s: a lag state swaps only onto a floor (%s)", label, cls(w, now));
        CHECK(b.kind == a.kind && b.frames == a.frames, "%s: %s: %s %s %d frames left -> %s %s %s with %d (kind %d)", label,
              a.kind == SM_SCARRY_LAND ? "landing lag" : "jump squat", entity_game(w, old)->name, entity_char(w, old)->name, (int)a.frames,
              entity_game(w, now)->name, entity_char(w, now)->name, cls(w, now), (int)b.frames, (int)b.kind);
        break;
    case SM_SCARRY_DAMAGE: {
        CHECK(b.kind == SM_SCARRY_DAMAGE && b.frames == a.frames && b.tumble == a.tumble, "%s: hitstun %d (%s) -> %s: kind %d, %d frames (%s)",
              label, (int)a.frames, a.tumble ? "tumble" : "flinch", cls(w, now), (int)b.kind, (int)b.frames, b.tumble ? "tumble" : "flinch");
        f32 ex = a.kb.x * r, ey = a.kb.y * r;
        bool ground = old->situation == SM_GROUND || now->situation == SM_GROUND;
        f32 tol = 1e-3F * (fabsf(ex) + fabsf(ey) + 1.0F);
        CHECK(fabsf(b.kb.x - ex) <= tol && (ground || fabsf(b.kb.y - ey) <= tol), "%s: the knockback converted (%.4f, %.4f) -> (%.4f, %.4f)",
              label, (double)ex, (double)ey, (double)b.kb.x, (double)b.kb.y);
        break;
    }
    default: break;
    }
}

// Every swap watched: from a swappable state (the old body, dormant now, keeps the state it left), and its transfer;
// on a swap beat every player that didn't swap was locked (pending, or skipped).
static u16 s_seen[2];
static Entity *s_last[2];
static s32 s_swaps_on_beat, s_locked_on_beat, s_swap_beats;
static void watch(World *w, const char *label, u32 next_before)
{
    BeatState *b = &w->beat;
    bool swap_beat = b->next != next_before && beat_is_swap(b->every, next_before);
    s_swap_beats += swap_beat;
    for (s32 port = 0; port < 2; port++) {
        bool swapped = b->p[port].swaps != s_seen[port] && s_last[port];
        if (swapped) {
            const Entity *old = s_last[port];
            s32 hl = hitlag_of(w, old);
            CHECK(split_state_swappable(w, old) && hl <= 0 && old->situation != SM_LEDGE, "%s: P%d swapped from %s (hitlag %d)", label,
                  (int)port + 1, cls(w, old), (int)hl);
            CHECK(b->p[port].swaps == s_seen[port] + 1, "%s: P%d one swap a tick", label, (int)port + 1);
            check_transfer(w, label, old, player_active(w, port));
        }
        if (swap_beat && b->p[port].n >= 2) {
            if (swapped) s_swaps_on_beat++;
            else s_locked_on_beat++;
            CHECK(swapped || b->p[port].pending || b->mode == SM_BEAT_SKIP || player_active(w, port)->kind != SM_KIND_FIGHTER ||
                      b->p[port].advanced,
                  "%s: P%d on a swap beat neither swapped nor waits", label, (int)port + 1);
        }
        s_seen[port] = b->p[port].swaps;
        s_last[port] = player_active(w, port);
    }
}

static void watch_reset(const World *w)
{
    for (s32 p = 0; p < 2; p++) s_seen[p] = w->beat.p[p].swaps, s_last[p] = (Entity *)player_active_c(w, p);
}

static void test_rotation(const Setup *u)
{
    Sim *s = beat_sim(u);
    if (!s) return;
    World *w = &s->world;
    BeatState *b = &w->beat;
    watch_reset(w);
    s32 order_bad = 0, same_tick_bad = 0, swaps = 0;
    s32 expect[2] = { 0, 0 };
    printf("%s:", u->label);
    for (s32 t = 0; t < 600; t++) {
        u32 next = b->next;
        step(s, kNone, kNone);
        watch(w, u->label, next);
        if (b->next == next || !beat_is_swap(b->every, next)) continue;
        // a swap beat: both swapped on this tick, each to the next of its rotation
        for (s32 p = 0; p < 2; p++) {
            expect[p] = (expect[p] + 1) % u->n[p];
            const Entity *e = player_active(w, p);
            const CharData *c = entity_char(w, e);
            s32 k = -1;
            kind_of(u->f[p][expect[p]].g, u->f[p][expect[p]].id, &k);
            if ((w->players[p].active != expect[p] || (s32)e->game != fsession_sm_game(u->f[p][expect[p]].g) || c->kind != k) && order_bad++ < 3)
                printf("\nFAIL: %s: P%d is body %d (%s %s), not %d", u->label, (int)p + 1, (int)w->players[p].active, entity_game(w, e)->name,
                       c->name, (int)expect[p]);
            if (b->p[p].last_swap != w->tick && same_tick_bad++ < 3) printf("\nFAIL: %s: P%d didn't swap on the beat's tick", u->label, (int)p + 1);
        }
        swaps++;
        printf(" [%u] %s %s / %s %s", (unsigned)w->tick, entity_game(w, active(w, 0))->name, entity_char(w, active(w, 0))->name,
               entity_game(w, active(w, 1))->name, entity_char(w, active(w, 1))->name);
    }
    printf("\n");
    CHECK(swaps >= 6 && !order_bad, "%s: the rotations in order (%d swap beats)", u->label, (int)swaps);
    CHECK(!same_tick_bad, "%s: every player swapped on the swap beat's tick", u->label);
    for (s32 p = 0; p < 2; p++)
        for (s32 j = 0; j < w->players[p].n; j++) {
            const Entity *e = player_body_c(w, p, j);
            CHECK(e && (e->kind == SM_KIND_FIGHTER) == (j == w->players[p].active), "%s: P%d body %d %s", u->label, (int)p + 1, (int)j,
                  e && e->kind == SM_KIND_FIGHTER ? "live but not active" : "asleep but active");
        }
    free(s);
}

// --- 4. locked states: late, skip, no backlog ---------------------------------------------------------------------

// P1 walks up to P2 (standing) until within `reach` canonical units.
static void walk_up(Sim *s, f32 reach)
{
    World *w = &s->world;
    for (s32 t = 0; t < 600; t++) {
        f32 dx = xc(w, 1) - xc(w, 0);
        if (fabsf(dx) < reach) break;
        step(s, stick(dx > 0.0F ? 50 : -50, 0, 0), kNone);
    }
    for (s32 t = 0; t < 12; t++) step(s, kNone, kNone);
}

// An attack (a down smash) with the swap beat landing in it: late waits until it ends, skip skips the beat (the next
// swap beat wakes the same next fighter).
static void locked_attack(Setup u, u8 mode)
{
    u.rule.mode = mode;
    Sim *s = beat_sim(&u);
    if (!s) return;
    World *w = &s->world;
    BeatPlayer *bp = &w->beat.p[0];
    char label[160];
    snprintf(label, sizeof label, "%s: attack, %s", u.label, mode == SM_BEAT_SKIP ? "skip" : "late");
    for (s32 t = 0; t < 70; t++) step(s, kNone, kNone);   // (past the first swap beats)
    Entity *e = active(w, 0);
    s32 body = w->players[0].active, want = (body + 1) % u.n[0];
    u16 sw = bp->swaps;
    step(s, stick(0, -127, SM_PAD_A), kNone);
    for (s32 t = 0; t < 4; t++) step(s, kNone, kNone);
    u8 c0 = split_class(w, e);
    CHECK(c0 == SM_SC_ATTACK, "%s: in the down smash (%s)", label, cls(w, e));
    beat_now(w);
    u32 beat_at = w->tick;
    step(s, kNone, kNone);
    CHECK(bp->swaps == sw && active(w, 0) == e, "%s: no swap on the beat mid-attack", label);
    if (mode == SM_BEAT_LATE) {
        CHECK(bp->pending == 1 + want, "%s: the swap pending to body %d (%d)", label, (int)want, (int)bp->pending - 1);
        s32 t = 0, early = 0;
        for (; t < 120 && bp->swaps == sw; t++) {
            step(s, kNone, kNone);
            if (bp->swaps != sw && (split_class(w, e) == SM_SC_ATTACK || !split_state_swappable(w, e))) early++;
        }
        CHECK(bp->swaps == sw + 1 && w->players[0].active == want && !early && bp->late >= 1,
              "%s: swapped late, %d ticks after the beat, once out of the attack (late %u)", label, (int)t, (unsigned)bp->late);
        printf("%s: beat at %u in the down smash, swapped at %u (%d ticks late) from %s\n", label, (unsigned)beat_at, (unsigned)bp->last_swap,
               (int)t, cls(w, e));
        check_transfer(w, label, e, active(w, 0));
    } else {
        CHECK(!bp->pending && bp->skipped >= 1, "%s: the beat skipped, nothing pending (skipped %u)", label, (unsigned)bp->skipped);
        // no swap until the next swap beat (the attack ends in between), which wakes the same next fighter on its tick
        u32 nb = w->beat.next;
        while (!beat_is_swap(w->beat.every, nb)) nb++;
        u32 nb_tick = beat_tick(w->go_tick, w->beat.offset, w->beat.bpm100, nb);
        s32 before = 0;
        for (s32 t = 0; t < 300 && bp->swaps == sw; t++) {
            step(s, kNone, kNone);
            if (bp->swaps != sw && w->tick - 1 != nb_tick) before++;
        }
        CHECK(!before && split_class(w, e) == SM_SC_WAIT, "%s: no swap after the attack until the next swap beat", label);
        CHECK(bp->swaps == sw + 1 && w->players[0].active == want && bp->last_swap == nb_tick + 1, "%s: the next swap beat (%u, tick %u) wakes body %d (%d)",
              label, (unsigned)nb, (unsigned)nb_tick, (int)want, (int)w->players[0].active);
        printf("%s: beat at %u skipped mid-attack; the next swap beat woke body %d at %u\n", label, (unsigned)beat_at, (int)want,
               (unsigned)bp->last_swap);
    }
    free(s);
}

// A grab: the swap beat lands while P1 holds P2: both locked (holder and held), pending; no swap while either is in a
// grab or thrown; the swaps come after the throw (P2 from its carried hitstun after the throw's hitlag).
static void locked_grab(Setup u)
{
    Sim *s = beat_sim(&u);
    if (!s) return;
    World *w = &s->world;
    BeatState *b = &w->beat;
    char label[160];
    snprintf(label, sizeof label, "%s: grab", u.label);
    for (s32 t = 0; t < 20; t++) step(s, kNone, kNone);
    walk_up(s, 9.0F);
    Entity *g = active(w, 0), *v = active(w, 1);
    bool held = false;
    for (s32 t = 0; t < 30 && !held; t++) {
        step(s, stick(0, 0, t < 2 ? SM_PAD_Z : 0), kNone);
        held = split_class(w, g) == SM_SC_CATCH && split_class(w, v) == SM_SC_CAPTURE;
    }
    if (!held) {
        CHECK(false, "%s: the grab didn't catch (P1 %s, P2 %s, %.2f apart)", label, cls(w, g), cls(w, v), (double)(xc(w, 1) - xc(w, 0)));
        free(s);
        return;
    }
    for (s32 t = 0; t < 8; t++) step(s, kNone, kNone);
    beat_now(w);
    u16 sw0 = b->p[0].swaps, sw1 = b->p[1].swaps;
    step(s, kNone, kNone);
    CHECK(b->p[0].pending && b->p[1].pending && b->p[0].swaps == sw0 && b->p[1].swaps == sw1,
          "%s: both locked and pending on the beat (P1 %s pending %d, P2 %s pending %d)", label, cls(w, g), (int)b->p[0].pending, cls(w, v),
          (int)b->p[1].pending);
    // hold a little, then throw forward
    s32 bad = 0, t = 0;
    s8 fwd = (s8)(g->posture.facing > 0 ? 127 : -127);
    watch_reset(w);
    for (; t < 240 && (b->p[0].swaps == sw0 || b->p[1].swaps == sw1); t++) {
        u16 a0 = b->p[0].swaps, a1 = b->p[1].swaps;
        u32 next = b->next;
        step(s, t >= 10 && t < 14 ? stick(fwd, 0, 0) : kNone, kNone);
        watch(w, label, next);   // (each swap from a swappable state, its transfer)
        u8 cg = split_class(w, g), cv = split_class(w, v);   // (as they stayed if they swapped)
        if (((b->p[0].swaps != a0 && (cg == SM_SC_CATCH || cg == SM_SC_THROWN)) || (b->p[1].swaps != a1 && (cv == SM_SC_CAPTURE || cv == SM_SC_THROWN))) &&
            bad++ < 3)
            printf("FAIL: %s: a swap out of a grab state (P1 %s, P2 %s)\n", label, split_class_name(cg), split_class_name(cv));
    }
    CHECK(!bad, "%s: no swap while holding, held or thrown", label);
    CHECK(b->p[0].swaps == sw0 + 1 && b->p[1].swaps == sw1 + 1, "%s: both swapped after the throw (%u, %u)", label,
          (unsigned)(b->p[0].swaps - sw0), (unsigned)(b->p[1].swaps - sw1));
    printf("%s: both locked through the grab; swapped after the throw within %d ticks (P1 late %u, P2 late %u, P2 into %s)\n", label,
           (int)t, (unsigned)b->p[0].late, (unsigned)b->p[1].late, cls(w, active(w, 1)));
    free(s);
}

// Hitlag: P1 forward-tilts P2 at 400 %, the swap beat lands in the hitlag: P2 locked through it, then swaps on the first
// tick after it, carrying its hitstun (tumble) into the next fighter.
static void locked_hitlag(Setup u)
{
    Sim *s = beat_sim(&u);
    if (!s) return;
    World *w = &s->world;
    BeatState *b = &w->beat;
    char label[160];
    snprintf(label, sizeof label, "%s: hitlag", u.label);
    for (s32 t = 0; t < 20; t++) step(s, kNone, kNone);
    walk_up(s, 7.0F);
    Entity *v = active(w, 1);
    v->fighter.percent = 400.0F;
    f32 dx = xc(w, 1) - xc(w, 0);
    bool hit = false;
    for (s32 t = 0; t < 40 && !hit; t++) {
        step(s, stick(t < 2 ? (s8)(dx > 0.0F ? 50 : -50) : 0, 0, t < 2 ? SM_PAD_A : 0), kNone);
        hit = hitlag_of(w, v) > 1;
    }
    if (!hit) {
        CHECK(false, "%s: the tilt didn't land (%s)", label, cls(w, v));
        free(s);
        return;
    }
    beat_now(w);
    u16 sw = b->p[1].swaps;
    s32 locked = 0, t = 0;
    for (; t < 60 && b->p[1].swaps == sw; t++) {
        s32 hl = hitlag_of(w, v);
        step(s, kNone, kNone);
        if (b->p[1].swaps == sw) {
            locked++;
            CHECK(b->p[1].pending, "%s: pending while in hitlag", label);
        } else {
            CHECK(hl <= 1, "%s: swapped with hitlag %d left", label, (int)hl);
        }
    }
    SplitCarry c;
    split_carry(w, v, &c);
    printf("%s: locked %d ticks in hitlag, then swapped: %s %s, %d frames of hitstun (%s) -> %s %s\n", label, (int)locked,
           entity_game(w, v)->name, cls(w, v), (int)c.frames, c.tumble ? "tumble" : "flinch", entity_game(w, active(w, 1))->name,
           cls(w, active(w, 1)));
    CHECK(b->p[1].swaps == sw + 1 && locked > 0 && hitlag_of(w, v) <= 0, "%s: locked through the hitlag, then swapped", label);
    CHECK(c.kind == SM_SCARRY_DAMAGE && c.frames > 0, "%s: swapped mid-hitstun", label);
    if (active(w, 1) != v) check_transfer(w, label, v, active(w, 1));
    free(s);
}

// No backlog: beats every 6 ticks, every one a swap beat, and a down smash much longer: at most one swap pending, each
// new swap beat moves its target on (a full turn cancels it), and once the smash ends one swap at most before the next
// beat.
static void no_backlog(Setup u)
{
    u.rule = (BeatRule){ .on = 1, .bpm100 = 60000, .every = 1, .mode = SM_BEAT_LATE };
    Sim *s = beat_sim(&u);
    if (!s) return;
    World *w = &s->world;
    BeatState *b = &w->beat;
    BeatPlayer *bp = &b->p[0];
    char label[160];
    snprintf(label, sizeof label, "%s: no backlog (%d fighters)", u.label, (int)u.n[0]);
    for (s32 t = 0; t < 30; t++) step(s, kNone, kNone);
    Entity *e = active(w, 0);
    s32 cur = w->players[0].active;
    u16 sw = bp->swaps, adv0 = bp->advanced, sk0 = bp->skipped;
    step(s, stick(0, -127, SM_PAD_A), kNone);
    s32 beats = 0, bad = 0, during = 0;
    s32 expect_target = -1;
    for (s32 t = 0; t < 120 && split_class(w, e) == SM_SC_ATTACK; t++) {
        u32 next = b->next;
        u8 pend = bp->pending;
        step(s, kNone, kNone);
        if (bp->swaps != sw && split_class(w, e) == SM_SC_ATTACK) during++;
        if (b->next == next) continue;
        beats++;
        // the target this beat: the first beat sets cur + 1, the others move it on; back to cur cancels
        s32 from = pend ? pend - 1 : -1;
        expect_target = from < 0 ? (cur + 1) % u.n[0] : (from + 1) % u.n[0];
        s32 got = bp->pending ? bp->pending - 1 : cur;
        if (got != expect_target && bad++ < 3)
            printf("FAIL: %s: beat %u: target %d, expected %d\n", label, (unsigned)next, (int)got, (int)expect_target);
    }
    CHECK(!during, "%s: no swap during the smash (%d)", label, (int)during);
    CHECK(beats >= 4 && !bad, "%s: %d beats in the smash, the target moved on each", label, (int)beats);
    CHECK(bp->advanced - adv0 >= 3, "%s: advanced %u times", label, (unsigned)(bp->advanced - adv0));
    if (u.n[0] == 2) CHECK(bp->skipped > sk0, "%s: a full turn cancelled the pending swap", label);
    // the smash is over: at most one swap, then nothing until the next beat
    u32 next = b->next;
    s32 after = 0;
    while (b->next == next) {
        u16 a = bp->swaps;
        step(s, kNone, kNone);
        after += bp->swaps != a && b->next == next;
    }
    CHECK(after <= 1, "%s: at most one swap after the lock (%d)", label, (int)after);
    printf("%s: %d beats in the down smash, advanced %u, cancelled %u, then %d swap before the next beat\n", label, (int)beats,
           (unsigned)(bp->advanced - adv0), (unsigned)(bp->skipped - sk0), (int)after);
    free(s);
}

// --- 5. random play: invariants and rollback ------------------------------------------------------------------------

static u32 s_rng;
static u32 rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

// A player's pad: toward the other player, jumps, attacks, grabs, specials, shields.
static SmPad play(const World *w, s32 port)
{
    const Entity *e = player_active_c(w, port), *o = player_active_c(w, 1 - port);
    if (!e || !o || e->kind != SM_KIND_FIGHTER || o->kind != SM_KIND_FIGHTER) return kNone;
    f32 dx = split_anchor(w, o) - split_anchor(w, e);
    SmPad p = stick(dx > 12.0F ? 100 : dx < -12.0F ? -100 : 0, 0, 0);
    u32 r = rnd() % 100;
    if (r < 4) p.buttons |= SM_PAD_X;
    else if (r < 12) p.buttons |= SM_PAD_A, p.sx = (s8)(r & 1 ? p.sx / 2 : 0);
    else if (r < 14) p.buttons |= SM_PAD_Z;
    else if (r < 16) p.buttons |= SM_PAD_B, p.sy = (s8)(r & 1 ? 127 : 0);
    else if (r < 18) p.buttons |= SM_PAD_R;
    else if (r < 20) p.sy = -127;
    return p;
}

// The first byte that differs outside [skip0, skip1), -1 none; the Entity field it is in.
static s32 first_diff(const u8 *a, const u8 *b, size_t n, size_t skip0, size_t skip1)
{
    for (size_t i = 0; i < n; i++)
        if ((i < skip0 || i >= skip1) && a[i] != b[i]) return (s32)i;
    return -1;
}

static const char *field_of(size_t off)
{
    static const struct { size_t at; const char *name; } k[] = {
        { offsetof(Entity, posture), "posture" }, { offsetof(Entity, situation), "situation" }, { offsetof(Entity, kin), "kin" },
        { offsetof(Entity, input), "input" }, { offsetof(Entity, coll), "coll" }, { offsetof(Entity, sm), "sm" },
        { offsetof(Entity, anim), "anim" }, { offsetof(Entity, pose), "pose" }, { offsetof(Entity, scripts), "scripts" },
        { offsetof(Entity, fighter), "fighter" }, { offsetof(Entity, link), "link" }, { offsetof(Entity, art), "art" },
        { offsetof(Entity, hit), "hit" }, { offsetof(Entity, hit) + offsetof(Hits, stale), "hit.stale" },
        { offsetof(Entity, game_ext), "game_ext" },
    };
    const char *name = "kind";
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (off >= k[i].at) name = k[i].name;
    return name;
}

#define RB_K 7
static void random_play(const Setup *u, s32 ticks, s32 *advanced_pct)
{
    Sim *s = beat_sim(u);
    if (!s) return;
    Sim *r = malloc(sizeof *r);
    World *w = &s->world;
    size_t n = sim_state_size(s);
    u8 *ring[RB_K + 1], *a = malloc(n), *b = malloc(n);
    for (s32 i = 0; i <= RB_K; i++) ring[i] = malloc(n);
    static SmPad pads[20000][2];
    s_rng = 0x9E3779B9u ^ (u32)ticks ^ (u32)u->n[0] * 77u;
    watch_reset(w);
    s_swaps_on_beat = s_locked_on_beat = s_swap_beats = 0;
    static u8 sleep_bytes[SM_MAX_ENTITIES][sizeof(Entity)];
    bool sleep_have[SM_MAX_ENTITIES] = { false };
    s32 bad_sleep = 0, bad_rb = 0, compared = 0;
    u32 bodies_played[2] = { 0, 0 };
    for (s32 t = 0; t < ticks; t++) {
        sim_save(s, ring[t % (RB_K + 1)]);
        pads[t][0] = play(w, 0);
        pads[t][1] = play(w, 1);
        u32 next = w->beat.next;
        sim_step_pads(s, pads[t], 2);
        watch(w, u->label, next);
        for (s32 p = 0; p < 2; p++) bodies_played[p] |= 1u << w->players[p].active;
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_DORMANT) {
                sleep_have[i] = false;
                continue;
            }
            // (Melee's stale-move queue is the player's, kept on its first body: melee_stale_queue, crossgame.md §19.3)
            size_t so = offsetof(Entity, hit) + offsetof(Hits, stale), se = so + sizeof(StaleQueue);
            bool melee = e->game == SM_GAME_MELEE;
            s32 at = first_diff(sleep_bytes[i], (const u8 *)e, sizeof *e, melee ? so : 0, melee ? se : 0);
            if (sleep_have[i] && at >= 0 && bad_sleep++ < 3)
                printf("FAIL: %s: the dormant body %d (%s, P%d) changed at tick %d: byte %d (%s)\n", u->label, (int)i, entity_game(w, e)->name,
                       (int)e->fighter.port + 1, (int)t, (int)at, field_of((size_t)at));
            memcpy(sleep_bytes[i], e, sizeof *e);
            sleep_have[i] = true;
        }
        s32 u0 = t + 1 - RB_K;
        if (u0 < 0 || (t % 3)) continue;
        *r = *s;
        sim_load(r, ring[u0 % (RB_K + 1)]);
        for (s32 k = u0; k <= t; k++) sim_step_pads(r, pads[k], 2);
        sim_save(s, a);
        sim_save(r, b);
        compared++;
        if ((memcmp(a, b, n) || sim_checksum(s) != sim_checksum(r)) && bad_rb++ < 3)
            printf("FAIL: %s: restore at %d and resimulate to %d differs\n", u->label, (int)u0, (int)t);
    }
    // negative control: a flipped input in the window diverges (flipped on the window's first tick, else a later one:
    // P1 can be in a state that reads no input on any one tick, e.g. an aerial's landing lag)
    s32 t0 = ticks - RB_K;
    *r = *s;
    sim_load(r, ring[t0 % (RB_K + 1)]);
    Sim *q = malloc(sizeof *q), *r0 = malloc(sizeof *r0);
    *r0 = *r;
    for (s32 k = t0; k < ticks; k++) sim_step_pads(r, pads[k], 2);
    bool diverged = false;
    for (s32 tf = t0; tf < ticks && !diverged; tf++) {
        *q = *r0;
        for (s32 k = t0; k < ticks; k++) {
            SmPad f[2] = { pads[k][0], pads[k][1] };
            if (k == tf) f[0].buttons ^= SM_PAD_A, f[0].sx = (s8)(f[0].sx ? 0 : 100);
            sim_step_pads(q, f, 2);
        }
        diverged = sim_checksum(q) != sim_checksum(r);
    }
    free(q);
    free(r0);
    const BeatState *bs = &w->beat;
    s32 swaps = bs->p[0].swaps + bs->p[1].swaps;
    s32 pct = s_swaps_on_beat + s_locked_on_beat ? 100 * s_locked_on_beat / (s_swaps_on_beat + s_locked_on_beat) : 0;
    // swap beats that found the last swap still pending (its target moved on: a fighter passed over), per player
    s32 rot_beats = 0;
    for (s32 p = 0; p < 2; p++) rot_beats += u->n[p] >= 2 ? s_swap_beats : 0;
    s32 adv = rot_beats ? 100 * (bs->p[0].advanced + bs->p[1].advanced) / rot_beats : 0;
    if (advanced_pct) *advanced_pct = adv;
    printf("%s: %d ticks, %d swap beats, %d swaps (late P1 %u P2 %u, skipped %u/%u, advanced %u/%u), %d%% of swap beats found a body "
           "locked, %d%% found a swap still pending, KOs %u/%u, %d resims compared\n",
           u->label, (int)ticks, (int)s_swap_beats, (int)swaps, (unsigned)bs->p[0].late, (unsigned)bs->p[1].late, (unsigned)bs->p[0].skipped,
           (unsigned)bs->p[1].skipped, (unsigned)bs->p[0].advanced, (unsigned)bs->p[1].advanced, (int)pct, (int)adv, (unsigned)w->rules.kos[0],
           (unsigned)w->rules.kos[1], (int)compared);
    CHECK(swaps >= 4, "%s: swaps happened (%d)", u->label, (int)swaps);
    for (s32 p = 0; p < 2; p++)
        CHECK(u->n[p] < 2 || bodies_played[p] == (1u << u->n[p]) - 1, "%s: P%d played every fighter of its rotation (%x)", u->label, (int)p + 1,
              (unsigned)bodies_played[p]);
    CHECK(!bad_sleep, "%s: dormant bodies untouched (%d changes)", u->label, (int)bad_sleep);
    CHECK(!bad_rb, "%s: rollback identity (%d mismatches)", u->label, (int)bad_rb);
    CHECK(diverged, "%s: negative control: a flipped input diverged", u->label);
    for (s32 i = 0; i <= RB_K; i++) free(ring[i]);
    free(a);
    free(b);
    free(r);
    free(s);
}

// --- 6. through the frontend session ---------------------------------------------------------------------------------

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static s32 content_stage(s32 mgame, s32 gkind)
{
    for (s32 i = 0; i < s_content.nstages; i++)
        if (s_content.stages[i].game == mgame && s_content.stages[i].gkind == gkind && s_content.stages[i].ok) return i;
    return -1;
}

static bool session_desc(const Setup *u, MatchDesc *d, bool cpu)
{
    s32 st = content_stage(u->sgame - 1, u->stage);
    if (st < 0) return false;
    memset(d, 0, sizeof *d);
    d->seed = 99;
    d->stage_game = (u8)(u->sgame - 1);
    d->stage = (s16)st;
    d->beat = u->rule;
    for (s32 p = 0; p < 2; p++) {
        s32 k0;
        if (!have(u->f[p][0].g) || !kind_of(u->f[p][0].g, u->f[p][0].id, &k0)) return false;
        d->slot[p] = (MatchSlot){ 1, (u8)u->f[p][0].g, -1, (s16)k0, 0, 0 };
        MatchRot *rt = &d->rot[p];
        rt->n = (u8)u->n[p];
        for (s32 j = 0; j < u->n[p]; j++) {
            s32 k;
            if (!have(u->f[p][j].g) || !kind_of(u->f[p][j].g, u->f[p][j].id, &k)) return false;
            rt->game[j] = (u8)u->f[p][j].g, rt->kind[j] = (s16)k, rt->costume[j] = -1;
        }
    }
    if (cpu) d->slot[1].flags = (u8)(MSLOT_CPU | 9u << 4);
    return true;
}

static void session_beat(const Setup *u)
{
    MatchDesc d;
    if (!session_desc(u, &d, true)) {
        printf("SKIP: %s (session): no data\n", u->label);
        return;
    }
    static FSession run, tmp;
    FSessionAssets fa = { get_assets, &s_cache };
    fsession_init(&run, &s_content, fa, 99);
    fsession_init(&tmp, &s_content, fa, 99);
    fsession_start_loading(&run, &d);
    fsession_start_loading(&tmp, &d);
    size_t n = fsession_state_size();
    u8 *ring[RB_K + 1], *a = malloc(n), *b = malloc(n);
    for (s32 i = 0; i <= RB_K; i++) ring[i] = malloc(n);
    static PadFrame in[3000][SESSION_MAX_PLAYERS];
    s_rng = 0xC0FFEEu;
    s32 bad = 0, compared = 0, match_t = -1;
    for (s32 t = 0; t < 1500; t++) {
        fsession_save(&run, ring[t % (RB_K + 1)]);
        memset(in[t], 0, sizeof in[t]);
        if (run.st.phase == SESSION_MATCH) {
            if (match_t < 0) match_t = t;
            SmPad q = play(&run.sim.world, 0);
            memcpy(&in[t][0], &q, sizeof q);
        }
        MatchKey key;
        if (fsession_pending_key(&run, &key)) asset_cache_get(&s_cache, &key, true);
        fsession_step(&run, in[t]);
        s32 u0 = t + 1 - RB_K;
        if (u0 < 0 || match_t < 0) continue;
        fsession_load(&tmp, ring[u0 % (RB_K + 1)]);
        for (s32 k = u0; k <= t; k++) fsession_step(&tmp, in[k]);
        fsession_save(&run, a);
        fsession_save(&tmp, b);
        compared++;
        if ((memcmp(a, b, n) || fsession_checksum(&run) != fsession_checksum(&tmp)) && bad++ < 3)
            printf("FAIL: %s (session): resim %d..%d differs\n", u->label, (int)u0, (int)t);
    }
    const World *w = &run.sim.world;
    printf("%s (session): match from %d, beat %d, %u beats, swaps %u/%u (P2 a CPU), %d resims compared\n", u->label, (int)match_t,
           (int)w->beat.on, (unsigned)w->beat.next, (unsigned)w->beat.p[0].swaps, (unsigned)w->beat.p[1].swaps, (int)compared);
    CHECK(match_t >= 0 && w->beat.on && w->beat.p[0].n == u->n[0] && w->beat.p[1].n == u->n[1], "%s (session): the descriptor's beat match started",
          u->label);
    CHECK(w->beat.p[0].swaps >= 3 && w->beat.p[1].swaps >= 3, "%s (session): both players swapped", u->label);
    CHECK(!bad, "%s (session): rollback identity", u->label);
    for (s32 i = 0; i <= RB_K; i++) free(ring[i]);
    free(a);
    free(b);
}

// The beat's settings and the rotations are in the session's checksum (the descriptor, the World).
static u64 session_sum(const MatchDesc *d)
{
    static FSession f;
    FSessionAssets fa = { get_assets, &s_cache };
    fsession_init(&f, &s_content, fa, 5);
    fsession_start_loading(&f, d);
    static PadFrame none[SESSION_MAX_PLAYERS];
    for (s32 t = 0; t < 80; t++) {
        MatchKey key;
        if (fsession_pending_key(&f, &key)) asset_cache_get(&s_cache, &key, true);
        fsession_step(&f, none);
    }
    return fsession_checksum(&f);
}

static void test_checksum(const Setup *u)
{
    MatchDesc d0;
    if (!session_desc(u, &d0, false)) return;
    MatchDesc d1 = d0, d2 = d0, d3 = d0, d4 = d0, d5 = d0, d6 = d0;
    d2.beat.bpm100 = 12800;
    d3.beat.every = 3;
    d4.beat.mode = SM_BEAT_SKIP;
    d5.beat.offset = 7;
    d6.rot[0].n = 2;   // (one fighter fewer in P1's rotation)
    u64 c[7] = { session_sum(&d0), session_sum(&d1), session_sum(&d2), session_sum(&d3), session_sum(&d4), session_sum(&d5), session_sum(&d6) };
    printf("checksum: %016llx, the same %016llx, bpm %016llx, every %016llx, skip %016llx, offset %016llx, rotation %016llx\n",
           (unsigned long long)c[0], (unsigned long long)c[1], (unsigned long long)c[2], (unsigned long long)c[3], (unsigned long long)c[4],
           (unsigned long long)c[5], (unsigned long long)c[6]);
    bool distinct = true;
    for (s32 i = 2; i < 7; i++)
        for (s32 j = 0; j < i; j++) distinct &= j == 1 || c[i] != c[j];
    CHECK(c[0] == c[1] && distinct, "checksum: the beat's settings and the rotations are in the session's");
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    test_schedule_math();
    u32 games = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    if (!games) {
        printf("SKIP: no game data (the schedule's math only)\n");
        return s_fails != 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    const BeatRule def = { .on = 1 };
    // (stage ids: SSB64 6 Dream Land; Melee 0 Final Destination, 1 Battlefield; Brawl 1 Battlefield; Smash 4 0 Final
    // Destination; Ultimate 0 Final Destination)
    const Setup mixed = { "P1 Melee Fox+ULT Mario+64 Mario | P2 Brawl Mario+Smash 4 Fox @ Melee BF", SM_GAME_MELEE, 1, { 3, 2 },
                          { { { MGAME_MELEE, "fox" }, { MGAME_ULTIMATE, "mario" }, { MGAME_SSB64, "mario" } },
                            { { MGAME_BRAWL, "mario" }, { MGAME_SM4SH, "fox" } } }, { .on = 1, .every = 1 } };
    // 2. the schedule in matches (P1 standing, a rotation of two)
    {
        Setup u = { "schedule 128 BPM, every 1, a 10-minute match", SM_GAME_MELEE, 0, { 2, 1 },
                    { { { MGAME_MELEE, "fox" }, { MGAME_MELEE, "falco" } }, { { MGAME_MELEE, "marth" } } }, { .on = 1, .bpm100 = 12800, .every = 1 } };
        schedule_match(&u, 36000);
        u.label = "schedule 120 BPM, every 2 (the default)", u.rule = def;
        schedule_match(&u, 1800);
        u.label = "schedule 97.5 BPM, every 3, offset 17", u.rule = (BeatRule){ .on = 1, .bpm100 = 9750, .every = 3, .offset = 17 };
        schedule_match(&u, 3000);
        u.label = "schedule 600 BPM, every 1", u.rule = (BeatRule){ .on = 1, .bpm100 = 60000, .every = 1 };
        schedule_match(&u, 600);
    }
    // 3. the rotation, three games for P1, two for P2
    test_rotation(&mixed);
    // 4. locked states
    {
        const Setup lk = { "P1 Melee Fox+ULT Mario | P2 Melee Falco+64 Mario @ Melee FD", SM_GAME_MELEE, 0, { 2, 2 },
                           { { { MGAME_MELEE, "fox" }, { MGAME_ULTIMATE, "mario" } }, { { MGAME_MELEE, "falco" }, { MGAME_SSB64, "mario" } } }, def };
        locked_attack(lk, SM_BEAT_LATE);
        locked_attack(lk, SM_BEAT_SKIP);
        locked_grab(lk);
        locked_hitlag(lk);
        const Setup lk2 = { "P1 ULT Mario+Brawl Mario | P2 Smash 4 Fox+Melee Falco @ ULT FD", SM_GAME_ULTIMATE, 0, { 2, 2 },
                            { { { MGAME_ULTIMATE, "mario" }, { MGAME_BRAWL, "mario" } }, { { MGAME_SM4SH, "fox" }, { MGAME_MELEE, "falco" } } }, def };
        locked_attack(lk2, SM_BEAT_LATE);
        locked_hitlag(lk2);
        const Setup nb3 = { "P1 Melee Fox+Falco+ULT Mario @ Melee FD", SM_GAME_MELEE, 0, { 3, 1 },
                            { { { MGAME_MELEE, "fox" }, { MGAME_MELEE, "falco" }, { MGAME_ULTIMATE, "mario" } }, { { MGAME_MELEE, "marth" } } }, def };
        no_backlog(nb3);
        const Setup nb2 = { "P1 Melee Fox+64 Mario @ Melee FD", SM_GAME_MELEE, 0, { 2, 1 },
                            { { { MGAME_MELEE, "fox" }, { MGAME_SSB64, "mario" } }, { { MGAME_MELEE, "marth" } } }, def };
        no_backlog(nb2);
    }
    // 5. same-game rotations in every game, then the mixed rotation at every 1 and every 2
    {
        static const struct { s32 g, sg, st; const char *a, *b, *c; const char *label; } same[] = {
            { MGAME_SSB64, SM_GAME_SSB64, 6, "mario", "fox", "pikachu", "same game: SSB64 Mario+Fox | Pikachu+Mario @ Dream Land" },
            { MGAME_MELEE, SM_GAME_MELEE, 0, "fox", "falco", "marth", "same game: Melee Fox+Falco | Marth+Fox @ FD" },
            { MGAME_BRAWL, SM_GAME_BRAWL, 1, "mario", "marth", "pikachu", "same game: Brawl Mario+Marth | Pikachu+Mario @ BF" },
            { MGAME_SM4SH, SM_GAME_SM4SH, 0, "mario", "fox", "mario", "same game: Smash 4 Mario+Fox | Mario+Fox @ FD" },
            { MGAME_ULTIMATE, SM_GAME_ULTIMATE, 0, "mario", "fox", "mario", "same game: ULT Mario+Fox | Mario+Fox @ FD" },
        };
        for (size_t i = 0; i < sizeof same / sizeof same[0]; i++) {
            Setup u = { same[i].label, same[i].sg, same[i].st, { 2, 2 },
                        { { { same[i].g, same[i].a }, { same[i].g, same[i].b } }, { { same[i].g, same[i].c }, { same[i].g, same[i].a } } },
                        { .on = 1, .every = 1, .mode = (u8)(i & 1 ? SM_BEAT_SKIP : SM_BEAT_LATE) } };
            if (!strcmp(same[i].c, same[i].a)) u.f[1][1] = (Fx){ same[i].g, same[i].b };
            random_play(&u, 2000, NULL);
        }
        s32 p1 = 0, p2 = 0;
        random_play(&mixed, 3000, &p1);
        Setup m2 = mixed;
        m2.label = "P1 Melee Fox+ULT Mario+64 Mario | P2 Brawl Mario+Smash 4 Fox @ Melee BF (every 2)";
        m2.rule = def;
        random_play(&m2, 3000, &p2);
        printf("swap beats that found the last swap still pending (a fighter passed over): every 1 %d%%, every 2 %d%%\n", (int)p1, (int)p2);
        if (have(MGAME_MELEE) && have(MGAME_ULTIMATE) && have(MGAME_SSB64) && have(MGAME_BRAWL) && have(MGAME_SM4SH))
            CHECK(p2 < p1, "every 2 passes fewer fighters over than every 1 (%d%% vs %d%%)", (int)p2, (int)p1);
    }
    // 6. the session and its checksum
    session_beat(&mixed);
    test_checksum(&mixed);
    printf("carried in the swaps watched: idle %d, landing lag %d, jump squat %d, hitstun %d (and %d plain)\n",
           (int)s_carried[SM_SCARRY_IDLE], (int)s_carried[SM_SCARRY_LAND], (int)s_carried[SM_SCARRY_JUMPSQUAT], (int)s_carried[SM_SCARRY_DAMAGE],
           (int)s_carried[SM_SCARRY_NONE]);
    printf(s_fails ? "FAIL (%d)\n" : "ok\n", s_fails);
    asset_cache_free(&s_cache);
    gamedata_close();
    return s_fails != 0;
}
