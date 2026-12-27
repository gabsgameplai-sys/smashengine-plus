// effects.c — SSB64's effect events (ssb64_effect.h): a scripted Mario vs Fox scene on Dream Land emits the
// effects the decomp's code makes, a resimulation emits the same events, and emitting changes nothing in
// the World. SKIPs without the ROM.
//
//   ssb64_effects [ROM] [-v]
//
// The scene (each part checked by the events it must emit):
//   - Mario dashes and jumps: dust from the motion scripts (SSB64_EV_FT_EFFECT, nEFKind 11-20);
//   - Mario jabs Fox: a normal hit spark (SSB64_EV_EFX DAMAGE_NORMAL_LIGHT) with Mario's player;
//   - Fox shields and Mario jabs: the shield attaches (SSB64_EV_ATTACH SHIELD) and the hit sparks on it
//     (SET_OFF);
//   - Fox's down special: the reflector attaches, then ends (SSB64_EV_STOP or a status change without
//     PRESERVE_EFFECT);
//   - Fox is KO'd past the right blast line: the quake and the blast (QUAKE, DEAD_EXPLODE, type 1 right).
// Then: a snapshot, 90 ticks of events, the snapshot restored and the ticks re-stepped give the same events
// (keys and arguments); and a Sim with no sink stepped alongside stays byte-identical (sim_save).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_sim.h"
#include "ssb64_effect.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#include "ssb64_states.h"
#include "sm_imagepath.h"

static int s_fail, s_verbose;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define MAX_EV 8192
typedef struct Log { SimEvent ev[MAX_EV]; u32 n; } Log;
static Log s_log;

static void sink(void *user, const SimEvent *ev)
{
    Log *l = user;
    if (l->n < MAX_EV) l->ev[l->n++] = *ev;
    if (s_verbose && ev->game == SM_GAME_SSB64 && ev->kind >= SSB64_EV_EFX && ev->kind <= SSB64_EV_FLAG)
        printf("  t=%u e=%d kind=%#x a0=%#x a1=%#x\n", ev->tick, ev->entity, ev->kind, ev->args[0], ev->nargs > 1 ? ev->args[1] : 0);
}

static Entity *fighter(Sim *s, s32 port)
{
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++)
        if (s->world.entities[i].kind == SM_KIND_FIGHTER && s->world.entities[i].fighter.port == port) return &s->world.entities[i];
    return NULL;
}

// Events of `kind` (and, for EFX/ATTACH/STOP, effect `efx`; 0 any) by entity `ent` (-1 any) since `from`.
static u32 count(u32 from, u32 kind, u32 efx, s32 ent)
{
    u32 n = 0;
    for (u32 i = from; i < s_log.n; i++) {
        const SimEvent *e = &s_log.ev[i];
        if (e->game != SM_GAME_SSB64 || e->kind != kind || (ent >= 0 && e->entity != ent)) continue;
        if (efx && (kind == SSB64_EV_EFX || kind == SSB64_EV_ATTACH) && (e->args[0] & 0xFFFF) != efx) continue;
        if (efx && kind == SSB64_EV_STOP && e->args[0] != efx) continue;
        n++;
    }
    return n;
}
static const SimEvent *find(u32 from, u32 kind, u32 efx)
{
    for (u32 i = from; i < s_log.n; i++) {
        const SimEvent *e = &s_log.ev[i];
        if (e->game == SM_GAME_SSB64 && e->kind == kind && (e->args[0] & 0xFFFF) == efx) return e;
    }
    return NULL;
}

static SmPad s_pads[2];
static void step(Sim *s, Sim *mirror, s32 n)
{
    for (s32 i = 0; i < n; i++) {
        sim_step_pads(s, s_pads, 2);
        if (mirror) sim_step_pads(mirror, s_pads, 2);
    }
}

static void place(Sim *s, Sim *mirror, f32 gap)
{
    Sim *both[2] = { s, mirror };
    for (int k = 0; k < 2 && both[k]; k++) {
        Entity *m = fighter(both[k], 0), *f = fighter(both[k], 1);
        f->posture.pos = m->posture.pos;
        f->posture.pos.x += gap * (f32)m->posture.facing;
        f->posture.pos_prev = f->posture.pos;
        f->coll.floor_line = m->coll.floor_line;
        f->posture.facing = -m->posture.facing;
    }
}

static bool same_world(Sim *a, Sim *b)
{
    static u8 sa[SIM_STATE_MAX], sb[SIM_STATE_MAX];
    size_t na = sim_save(a, sa), nb = sim_save(b, sb);
    return na == nb && !memcmp(sa, sb, na);
}

int main(int argc, char **argv)
{
    const char *rom = SM_IMAGE_SSB64();
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v")) s_verbose = 1;
        else rom = argv[i];
    }
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    MatchAssets *a = malloc(sizeof *a);
    match_assets_init(a);
    ssb64_match_begin(a);
    s32 c0 = ssb64_match_add_char(a, 0), c1 = ssb64_match_add_char(a, 1);   // Mario, Fox
    CHECK(c0 >= 0 && c1 >= 0, "the fighters did not load");
    CHECK(!ssb64_match_set_stage(a, SSB64_GR_PUPUPU, err, sizeof err), "stage: %s", err);
    ssb64_match_end(a);
    if (c0 < 0 || c1 < 0) return 1;

    static Sim sim, bare;   // `bare` has no sink: the emission must not change the World
    Sim *sims[2] = { &sim, &bare };
    SimSlot slots[2] = { { (CharId)c0, 0 }, { (CharId)c1, 1 } };
    for (int k = 0; k < 2; k++) {
        sim_init(sims[k], a, 0, 2 + 16);
        CHECK(sim_start_match(sims[k], slots, 2), "sim_start_match");
    }
    sim.events = (SimEventSink){ sink, &s_log };
    memset(s_pads, 0, sizeof s_pads);
    step(&sim, &bare, 30);   // settle on the floor
    s32 mi = entity_index(&sim.world, fighter(&sim, 0)), fi = entity_index(&sim.world, fighter(&sim, 1));

    // 1. a dash: its script's dust
    u32 from = s_log.n;
    place(&sim, &bare, 900.0F);
    s_pads[0].sx = (s8)(80 * fighter(&sim, 0)->posture.facing);
    step(&sim, &bare, 8);
    memset(s_pads, 0, sizeof s_pads);
    step(&sim, &bare, 20);
    s_pads[0].buttons = SM_PAD_CU;   // and a jump: the takeoff's and the landing's dust
    step(&sim, &bare, 2);
    memset(s_pads, 0, sizeof s_pads);
    step(&sim, &bare, 80);
    u32 dust = 0;
    for (u32 i = from; i < s_log.n; i++) {
        const SimEvent *e = &s_log.ev[i];
        u32 id = (e->args[0] >> 10) & 0x1FF;
        if (e->kind == SSB64_EV_FT_EFFECT && e->entity == mi && id >= SSB64_EFK_DUST_LIGHT && id <= SSB64_EFK_DUST_DASH_LARGE) dust++;
    }
    CHECK(dust > 0, "the dash and the jump made no dust (FT_EFFECT 11-20)");
    CHECK(count(from, SSB64_EV_STATUS, 0, mi) > 0, "no status events");

    // 2. a jab that hits
    from = s_log.n;
    place(&sim, &bare, 140.0F);
    step(&sim, &bare, 2);
    s_pads[0].buttons = SM_PAD_A;
    step(&sim, &bare, 1);
    memset(s_pads, 0, sizeof s_pads);
    step(&sim, &bare, 30);
    const SimEvent *spark = find(from, SSB64_EV_EFX, SSB64_EFX_DAMAGE_NORMAL_LIGHT);
    CHECK(spark != NULL, "the jab made no DAMAGE_NORMAL_LIGHT");
    if (spark) CHECK((spark->args[6] & 0xFF) == 0, "the spark's player is %u, not Mario's 0", spark->args[6] & 0xFF);
    CHECK(fighter(&sim, 1)->fighter.percent > 0.0F, "the jab didn't hurt Fox");
    step(&sim, &bare, 60);

    // 3. a shield and a jab on it
    from = s_log.n;
    place(&sim, &bare, 140.0F);
    s_pads[1].buttons = SM_PAD_L;   // (the shield in both of SSB64's layouts)
    step(&sim, &bare, 12);
    s_pads[0].buttons = SM_PAD_A;
    step(&sim, &bare, 1);
    s_pads[0].buttons = 0;
    step(&sim, &bare, 25);
    CHECK(count(from, SSB64_EV_ATTACH, SSB64_EFX_SHIELD, fi) > 0, "no SHIELD attach on Fox");
    CHECK(count(from, SSB64_EV_EFX, SSB64_EFX_SET_OFF, -1) > 0, "the jab on the shield made no SET_OFF");
    memset(s_pads, 0, sizeof s_pads);
    step(&sim, &bare, 40);
    CHECK(count(from, SSB64_EV_STOP, SSB64_EFX_NONE, fi) > 0, "the shield's release didn't stop its effect");

    // 4. Fox's reflector, held a while and released
    from = s_log.n;
    s_pads[1].buttons = SM_PAD_B;
    s_pads[1].sy = -80;
    step(&sim, &bare, 1);
    s_pads[1].sy = 0;
    step(&sim, &bare, 30);
    memset(s_pads, 0, sizeof s_pads);
    step(&sim, &bare, 60);
    CHECK(count(from, SSB64_EV_ATTACH, SSB64_EFX_FOX_REFLECTOR, fi) == 1, "Fox's down special: %u reflector attaches, want 1",
          count(from, SSB64_EV_ATTACH, SSB64_EFX_FOX_REFLECTOR, fi));
    CHECK(count(from, SSB64_EV_STOP, SSB64_EFX_NONE, fi) > 0, "the reflector didn't end (no STOP)");
    CHECK(count(from, SSB64_EV_EFX_STATE, 0, fi) > 0, "the reflector's animation state never came (EFX_STATE)");

    // 5. the rollback: snapshot, 90 ticks of a jab exchange, restore, again: the same events
    place(&sim, &bare, 140.0F);
    step(&sim, &bare, 2);
    static u8 snap[SIM_STATE_MAX];
    sim_save(&sim, snap);
    u32 r0 = s_log.n;
    SmPad script[90][2];
    memset(script, 0, sizeof script);
    script[2][0].buttons = SM_PAD_A;
    script[30][1].buttons = SM_PAD_A;
    script[50][0].buttons = SM_PAD_A;
    for (int t = 0; t < 90; t++) {
        memcpy(s_pads, script[t], sizeof s_pads);
        step(&sim, &bare, 1);
    }
    u32 r1 = s_log.n;
    sim_load(&sim, snap);
    for (int t = 0; t < 90; t++) {
        memcpy(s_pads, script[t], sizeof s_pads);
        sim_step_pads(&sim, s_pads, 2);
    }
    u32 r2 = s_log.n;
    CHECK(r1 - r0 == r2 - r1, "the resimulation emitted %u events, the first run %u", r2 - r1, r1 - r0);
    bool same = r1 - r0 == r2 - r1;
    for (u32 i = 0; same && i < r1 - r0; i++) {
        const SimEvent *x = &s_log.ev[r0 + i], *y = &s_log.ev[r1 + i];
        same = x->tick == y->tick && x->entity == y->entity && x->seq == y->seq && x->kind == y->kind && x->nargs == y->nargs &&
               !memcmp(x->args, y->args, sizeof(u32) * x->nargs);
    }
    CHECK(same, "the resimulation's events differ from the first run's");
    u32 hits = 0;
    for (u32 i = r0; i < r1; i++) hits += s_log.ev[i].kind == SSB64_EV_EFX;
    CHECK(hits > 0, "the rollback window had no effect events to compare");
    CHECK(same_world(&sim, &bare), "the World with a sink differs from the one without");

    // 6. a KO past the right blast line
    from = s_log.n;
    {
        const Stage *st = world_stage(&sim.world);
        Sim *both[2] = { &sim, &bare };
        for (int k = 0; k < 2; k++) {
            Entity *f = fighter(both[k], 1);
            f->posture.pos.x = st->blast.right + 100.0F;
            f->posture.pos.y = 500.0F;
            f->situation = SM_AIR;
            f->coll.floor_line = -1;
        }
    }
    step(&sim, &bare, 3);
    const SimEvent *ko = find(from, SSB64_EV_EFX, SSB64_EFX_DEAD_EXPLODE);
    CHECK(ko != NULL, "the KO made no DEAD_EXPLODE");
    if (ko) CHECK(((ko->args[6] >> 8) & 0xFF) == 1 && (ko->args[6] & 0xFF) == 1, "the blast is type %u for player %u, want type 1 (right), player 1",
                  (ko->args[6] >> 8) & 0xFF, ko->args[6] & 0xFF);
    CHECK(count(from, SSB64_EV_EFX, SSB64_EFX_QUAKE, fi) > 0, "the KO made no QUAKE");
    step(&sim, &bare, 30);
    CHECK(same_world(&sim, &bare), "the World with a sink differs from the one without (after the KO)");

    u32 nfx = 0;
    for (u32 i = 0; i < s_log.n; i++) nfx += s_log.ev[i].game == SM_GAME_SSB64 && s_log.ev[i].kind >= SSB64_EV_EFX && s_log.ev[i].kind <= SSB64_EV_FLAG;
    match_assets_free(a);
    free(a);
    ssb64_rom_close();
    if (s_fail) { printf("%d failures\n", s_fail); return 1; }
    printf("ok: %u effect events over the scene, the resimulation's identical, the World unchanged by emitting\n", nfx);
    return 0;
}
