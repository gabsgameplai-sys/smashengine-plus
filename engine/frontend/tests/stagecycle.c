// frontend_stagecycle — a stage cycle (core/sm_cycle.h, research/crossgame.md §23):
//
//   frontend_stagecycle [--rom smash_64.z64] [--iso melee.iso] [--brawl-iso ...]
//
// SSB64 Mario and Melee Fox, two CPUs, on SSB64's Dream Land -> Melee's Battlefield -> Brawl's Battlefield -> (back), a swap
// every 240 ticks:
//   1. the assets hold the cycle's stages (MatchAssets.cycle), in order, stage 0 the match's own;
//   2. at every swap the Sim's stage is the one in place, every fighter keeps its game, state, percent and motion (its position
//      carried by the swap's offset, within a tick's travel), a grounded one stays grounded (none placed by its game's wake
//      unless the swap was forced), and Melee's camera finds its stage's parameters on Melee's stage;
//   3. determinism: a second run from a snapshot taken before the first swap matches the first tick for tick (checksums), and
//      each swap's tick resimulated from the tick before it (rollback) gives the same state.
//   4. a fighter near the new stage's blast zone makes the moment unsafe (cycle_safe).
// SKIPs without the three games' data.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu.h"
#include "fsession.h"
#include "gamedata.h"
#include "melee_game.h"
#include "sm_cycle.h"
#include "sm_player.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static int s_fails;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fails++; } } while (0)

#define TICKS 1100
#define EVERY 240u
#define DEFER 120u

static bool kind_of(s32 mgame, const char *id, s32 *kind)
{
    s32 cell = session_cell_find_in(&s_content, id, mgame), e = session_cell_entry(&s_content, cell, mgame);
    if (e < 0 || !s_content.roster[e].ok) return false;
    *kind = s_content.roster[e].kind;
    return true;
}

typedef struct Before {
    bool on;
    GameId game;
    s32 state;
    Situation sit;
    f32 percent;
    Vec3 pos;
} Before;

static void pads_for(Sim *s, CpuBrain br[2], SmPad out[2])
{
    for (s32 p = 0; p < 2; p++) {
        PadFrame f = cpu_think(&s->world, 99u, p, 9, &br[p]);
        _Static_assert(sizeof(PadFrame) == sizeof(SmPad), "the CPU's pad is the sim's");
        memcpy(&out[p], &f, sizeof f);
    }
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    const u32 need = (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL);
    if ((games & need) != need) {
        printf("SKIP: needs SSB64's, Melee's and Brawl's data\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    s32 kmario, kfox;
    if (!kind_of(MGAME_SSB64, "mario", &kmario) || !kind_of(MGAME_MELEE, "fox", &kfox)) {
        printf("SKIP: no SSB64 Mario or Melee Fox\n");
        return 0;
    }
    // (stage ids: SSB64 ground kind 6 Dream Land; Melee 1 Battlefield; Brawl 1 Battlefield)
    MatchKey k;
    memset(&k, 0, sizeof k);
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.stage_game = SM_GAME_SSB64, k.stage = 6;
    k.ncycle = 2;
    k.cycle_game[0] = SM_GAME_MELEE, k.cycle_stage[0] = 1;
    k.cycle_game[1] = SM_GAME_BRAWL, k.cycle_stage[1] = 1;
    k.nchars = 2;
    k.games[0] = SM_GAME_SSB64, k.kinds[0] = kmario;
    k.games[1] = SM_GAME_MELEE, k.kinds[1] = kfox;
    AssetEntry *e = asset_cache_get(&s_cache, &k, true);
    if (!e || !e->assets) {
        printf("FAIL: the cycle's assets didn't build\n");
        return 1;
    }
    const MatchAssets *a = e->assets;
    // 1. the assets
    CHECK(a->ncycle == 2 && a->cycle[0] && a->cycle[1], "assets: two more stages (%u)", (unsigned)a->ncycle);
    CHECK(cycle_assets(a, 1) && cycle_assets(a, 1)->stage_game == SM_GAME_MELEE && cycle_assets(a, 2)->stage_game == SM_GAME_BRAWL,
          "assets: the cycle's stages are Melee's and Brawl's");
    CHECK(cycle_assets(a, 0) == a && !cycle_assets(a, 3), "assets: stage 0 is the match's own, none past the cycle");
    const s32 cm = sim_char_for(a, SM_GAME_SSB64, kmario), cf = sim_char_for(a, SM_GAME_MELEE, kfox);
    if (cm < 0 || cf < 0) {
        printf("FAIL: fighters missing from the assets\n");
        return 1;
    }

    Sim *s = malloc(sizeof *s), *r = malloc(sizeof *r);
    const size_t ssz = 64u << 20;
    u8 *snap0 = malloc(ssz), *prev = malloc(ssz);
    u64 *sums = calloc(TICKS + 1, sizeof *sums);
    SmPad (*pads)[2] = calloc(TICKS + 1, sizeof *pads);
    sim_init(s, a, 4242, 0);
    SimSlot slots[2] = { { (CharId)cm, 0 }, { (CharId)cf, 1 } };
    CHECK(sim_start_match(s, slots, 2), "start");
    sim_rules_enable(s, 99);
    CHECK(sim_cycle_enable(s, 3, EVERY, DEFER), "cycle_enable");
    CHECK(sim_state_size(s) <= ssz, "snapshot size");
    CpuBrain br[2];
    cpu_reset(&br[0]), cpu_reset(&br[1]);
    u32 swaps_seen = 0, melee_cam_checked = 0, snap_tick = 0;
    const u32 t0 = s->world.tick;
    for (u32 t = 0; t < TICKS; t++) {
        World *w = &s->world;
        if (t == 100) sim_save(s, snap0), snap_tick = t;
        Before bf[2];
        for (s32 p = 0; p < 2; p++) {
            const Entity *f = player_active(w, p);
            bf[p].on = f && f->kind == SM_KIND_FIGHTER;
            if (!bf[p].on) continue;
            bf[p].game = f->game, bf[p].state = f->sm.id, bf[p].sit = f->situation, bf[p].percent = f->fighter.percent, bf[p].pos = f->posture.pos;
        }
        const u32 swaps0 = w->cycle.swaps, forced0 = w->cycle.forced;
        pads_for(s, br, pads[t]);
        sim_save(s, prev);
        sim_step_pads(s, pads[t], 2);
        sums[t] = sim_checksum(s);
        if (w->cycle.swaps == swaps0) continue;
        // 2. a swap on this tick
        swaps_seen++;
        const CycleState *c = &w->cycle;
        CHECK(s->assets == cycle_assets(a, c->at), "swap %u: the Sim's assets are the stage in place's", (unsigned)c->swaps);
        CHECK(c->at == c->swaps % 3u && c->from == (c->swaps - 1u) % 3u, "swap %u: the order (at %u from %u)", (unsigned)c->swaps, c->at, c->from);
        const bool forced = c->forced != forced0;
        printf("swap %u at tick %u (%u past its due tick), to stage %u (%s), offset %.2f %.2f%s\n", (unsigned)c->swaps, (unsigned)(w->tick - t0), (unsigned)(w->tick - (c->start + c->swaps * EVERY)),
               (unsigned)c->at, c->at == 0 ? "SSB64 Dream Land" : c->at == 1 ? "Melee Battlefield" : "Brawl Battlefield", (double)c->dx, (double)c->dy, forced ? " (forced)" : "");
        for (s32 p = 0; p < 2; p++) {
            const Entity *f = player_active(w, p);
            if (!bf[p].on || !f) continue;
            const f32 sc = sm_game_scale(a, f->game, w->rules.xg_size), k1 = sc > 0.0F ? 1.0F / sc : 1.0F;
            const f32 ex = bf[p].pos.x + c->dx * k1, ey = bf[p].pos.y + c->dy * k1;
            const f32 d = sqrtf((f->posture.pos.x - ex) * (f->posture.pos.x - ex) + (f->posture.pos.y - ey) * (f->posture.pos.y - ey)) * sc;
            CHECK(f->game == bf[p].game, "swap %u P%d: its game", (unsigned)c->swaps, (int)p + 1);
            CHECK(f->fighter.percent >= bf[p].percent, "swap %u P%d: its percent kept (%.1f -> %.1f)", (unsigned)c->swaps, (int)p + 1, (double)bf[p].percent, (double)f->fighter.percent);
            if (forced) continue;
            CHECK(d < 12.0F, "swap %u P%d: carried within a tick's travel (%.2f canonical units off)", (unsigned)c->swaps, (int)p + 1, (double)d);
            if (bf[p].sit == SM_GROUND) CHECK(f->situation == SM_GROUND, "swap %u P%d: grounded before, grounded after", (unsigned)c->swaps, (int)p + 1);
            if (bf[p].sit == SM_AIR) CHECK(f->situation == SM_AIR || f->situation == SM_GROUND, "swap %u P%d: airborne before: in the air or landed", (unsigned)c->swaps, (int)p + 1);
        }
        if (c->at == 1) {
            MeleeCameraParams mp;
            CHECK(melee_camera_params(w, &mp), "swap %u: Melee's camera has its stage's parameters on Melee's stage", (unsigned)c->swaps);
            melee_cam_checked++;
        }
        // 3b. the swap's tick resimulated from the tick before (a rollback)
        sim_init(r, a, 4242, 0);
        sim_load(r, prev);
        sim_step_pads(r, pads[t], 2);
        CHECK(sim_checksum(r) == sums[t], "swap %u: resimulated from the tick before, a different state", (unsigned)c->swaps);
        CHECK(r->assets == s->assets, "swap %u: the resimulation's stage in place", (unsigned)c->swaps);
    }
    CHECK(swaps_seen >= 3, "swaps: %u in %d ticks (want 3 or more: back to the first stage)", (unsigned)swaps_seen, TICKS);
    CHECK(melee_cam_checked >= 1, "Melee's stage was in place at least once");
    // 3a. a second run from the snapshot before the first swap, the same pads
    sim_init(r, a, 4242, 0);
    sim_load(r, snap0);
    u32 diverged = 0;
    for (u32 t = snap_tick; t < TICKS && !diverged; t++) {
        sim_step_pads(r, pads[t], 2);
        if (sim_checksum(r) != sums[t]) diverged = t;
    }
    CHECK(!diverged, "determinism: the run from tick %u's snapshot diverged at tick %u", (unsigned)snap_tick, (unsigned)diverged);
    CHECK(r->world.cycle.swaps == s->world.cycle.swaps && r->world.cycle.at == s->world.cycle.at, "determinism: the same swaps");
    // 4. the safety rule: a fighter near the new stage's blast zone holds a swap back
    sim_init(r, a, 4242, 0);
    sim_load(r, snap0);
    CHECK(r->world.cycle.at == 0, "safety: the snapshot is on the first stage");
    {
        Entity *f = player_active(&r->world, 1);   // (Melee Fox: Melee's units are canonical)
        const MatchAssets *mb = cycle_assets(a, 1);
        if (f && mb) {
            const bool was = cycle_safe(&r->world, 1);
            const Vec3 keep = f->posture.pos;
            f->posture.pos.x = mb->stage.blast.left + 5.0F, f->posture.pos.y = 40.0F;
            f->situation = SM_AIR;
            CHECK(!cycle_safe(&r->world, 1), "safety: a fighter 5 units inside the new blast zone holds the swap back");
            f->posture.pos = keep;
            printf("safety: the snapshot's moment was %s\n", was ? "safe" : "not safe");
        }
    }
    free(s), free(r), free(snap0), free(prev), free(sums), free(pads);
    printf("%s (%u swaps)\n", s_fails ? "FAILED" : "ok", (unsigned)swaps_seen);
    return s_fails != 0;
}
