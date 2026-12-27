// rebirth.c — the stock rules hand a KO to SSB64's own dead and revival flow (SKIPs without the ROM).
//
//   ssb64_rebirth [ROM]
//
// Claims (GameModule.respawn / reviving / ko in ssb64_game.c; ref: ftcommondead.c, ftcommonrebirth.c):
//   - a fighter past a blast line is KO'd by the game's own check (DeadLeftRight), and the stock
//     rules count it once: not again while it stays past the line in Dead, nor on the revival
//     platform high above the stage;
//   - it comes back through RebirthDown, RebirthStand and RebirthWait (not a fresh spawn) and
//     falls from the platform after its 390 ticks with 120 ticks of invincibility;
//   - a KO the rules find before the game's check does (respawn on a live fighter) enters Dead;
//   - the last stock puts the fighter out;
//   - a rollback across the KO and the revival reproduces the run (the counted flag is sim state).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_sim.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#include "sm_imagepath.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static Sim s_sim;

static void step(Sim *s, u32 n)
{
    SmPad pads[2];
    memset(pads, 0, sizeof pads);
    for (u32 i = 0; i < n; i++) sim_step_pads(s, pads, 2);
}

static Entity *fighter(Sim *s, s32 port)
{
    for (s32 i = 0; i < s->world.nentities; i++)
        if (s->world.entities[i].kind == SM_KIND_FIGHTER && s->world.entities[i].fighter.port == port) return &s->world.entities[i];
    return NULL;
}

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    MatchAssets *a = malloc(sizeof *a);
    match_assets_init(a);
    ssb64_match_begin(a);
    s32 mario = ssb64_match_add_char(a, 0), fox = ssb64_match_add_char(a, 1);
    CHECK(mario >= 0 && fox >= 0, "fighters did not load");
    CHECK(!ssb64_match_set_stage(a, SSB64_GR_PUPUPU, err, sizeof err), "stage: %s", err);
    ssb64_match_end(a);
    if (s_fail) return 1;

    Sim *s = &s_sim;
    World *w = &s->world;
    sim_init(s, a, 0, 2);
    SimSlot slots[2] = { { (CharId)mario, 0 }, { (CharId)fox, 1 } };
    CHECK(sim_start_match(s, slots, 2), "sim_start_match");
    sim_rules_enable(s, 3);
    step(s, 30);

    // 1. Fox past the right blast line: the game's check KOs him; counted once.
    const Stage *st = world_stage(w);
    Entity *f = fighter(s, 1);
    f->posture.pos.x = st->blast.right + 500.0F;
    step(s, 1);
    f = fighter(s, 1);
    CHECK(f && f->sm.id == SSB64_ST_DEADLEFTRIGHT, "not DeadLeftRight: %d", f ? f->sm.id : -1);
    CHECK(w->rules.kos[1] == 1 && w->rules.stocks[1] == 2, "KO counted %u times, %d stocks", w->rules.kos[1], w->rules.stocks[1]);

    // Snapshot here, for the rollback check at the end.
    size_t size = sim_state_size(s);
    u8 *snap = malloc(size), *after = malloc(size), *again = malloc(size);
    sim_save(s, snap);
    u32 snap_tick = w->tick;

    // 2. Dead (still past the line), then the revival platform; never counted again.
    s32 seen[SSB64_ST_COUNT] = { 0 };
    u32 fell = 0;
    for (u32 t = 0; t < 600 && !fell; t++) {
        step(s, 1);
        f = fighter(s, 1);
        if (f->sm.id >= 0 && f->sm.id < SSB64_ST_COUNT) seen[f->sm.id]++;
        if (f->sm.id == SSB64_ST_FALL) fell = t + 1;
    }
    CHECK(seen[SSB64_ST_DEADLEFTRIGHT] == 44, "DeadLeftRight for %d more ticks (want 44)", seen[SSB64_ST_DEADLEFTRIGHT]);
    CHECK(seen[SSB64_ST_REBIRTHDOWN] && seen[SSB64_ST_REBIRTHSTAND] && seen[SSB64_ST_REBIRTHWAIT], "no revival: %d %d %d",
          seen[SSB64_ST_REBIRTHDOWN], seen[SSB64_ST_REBIRTHSTAND], seen[SSB64_ST_REBIRTHWAIT]);
    CHECK(fell == 45 + 390, "fell from the platform %u ticks after the KO (want 435)", fell);
    CHECK(f->hit.body.invincible == 120 || f->hit.body.invincible == 119, "invincible %d after leaving", f->hit.body.invincible);
    CHECK(w->rules.kos[1] == 1 && w->rules.stocks[1] == 2, "revival counted again: %u KOs, %d stocks", w->rules.kos[1], w->rules.stocks[1]);
    CHECK(!ssb64_ext(f)->ko_counted, "counted flag still set after the revival");
    sim_save(s, after);
    u32 after_tick = w->tick;

    // 3. Rollback: the same run from the snapshot.
    sim_load(s, snap);
    CHECK(w->tick == snap_tick, "load: tick");
    step(s, after_tick - snap_tick);
    sim_save(s, again);
    CHECK(!memcmp(after, again, size), "resimulated revival differs");

    // 4. The rules find a KO first (respawn on a live fighter): Dead, counted.
    step(s, 200);
    f = fighter(s, 1);
    kSSB64Game.respawn(w, f, v3(0.0F, 0.0F, 0.0F), 1);
    CHECK(f->sm.id == SSB64_ST_DEADDOWN, "respawn on a live fighter: status %d, not DeadDown", f->sm.id);
    CHECK(kSSB64Game.reviving(w, f), "respawn on a live fighter: not reviving");
    CHECK(!kSSB64Game.ko(w, f), "respawn on a live fighter: still an uncounted KO");

    // 5. Two more KOs (off the bottom): the second is the last stock and puts Fox out.
    for (int k = 0; k < 2; k++) {
        step(s, 500);
        f = fighter(s, 1);
        CHECK(f && !kSSB64Game.reviving(w, f), "revival %d not over", k + 2);
        if (f) f->posture.pos.y = st->blast.bottom - 500.0F;
        step(s, 2);
        f = fighter(s, 1);
        if (k == 0) CHECK(f && f->sm.id == SSB64_ST_DEADDOWN && w->rules.stocks[1] == 1, "bottom KO: status %d, %d stocks",
                          f ? f->sm.id : -1, w->rules.stocks[1]);
    }
    CHECK(w->rules.out[1] && w->rules.stocks[1] == 0 && w->rules.kos[1] == 3, "not out after the last stock (%d left, %u KOs)",
          w->rules.stocks[1], w->rules.kos[1]);
    CHECK(w->rules.kos[0] == 0 && !w->rules.out[0], "Mario touched");

    free(snap), free(after), free(again);
    match_assets_free(a);
    free(a);
    ssb64_rom_close();
    if (s_fail) return 1;
    printf("ok\n");
    return 0;
}
