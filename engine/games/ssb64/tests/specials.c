// specials.c — smoke test of every SSB64 fighter's special moves (the approximate ones of
// ssb64_ft_tmpl.c and Fox's traced blaster and reflector); SKIPs without the ROM.
//
//   ssb64_specials [ROM] [-v]
//
// For each fighter kind and each special (neutral, up, down), on Dream Land against a standing
// dummy, grounded and after a jump, and each recovery (up special) from off the right ledge:
//   - the special starts (a fighter status) unless the fighter has none for that input;
//   - it ends in an actionable state (not the special's, not FallSpecial / LandingFallSpecial)
//     within 420 frames, with the position finite and inside the blast zone;
//   - the recoveries reach the ledge or the stage (no KO);
//   - a snapshot taken 3 frames in, restored and re-stepped, gives the same checksum 60 frames on;
//   - per fighter, at least one special damages the dummy.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_env.h"
#include "sm_sim.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#include "ssb64_states.h"
#include "sm_imagepath.h"

static int s_fail, s_verbose, s_tk = -1, s_tsp, s_tmode;   // -t kind sp mode: print every frame
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

enum { MODE_GROUND, MODE_AIR, MODE_RECOVER };
static const char *const kModes[] = { "ground", "air", "recover" };
static const char *const kSpecials[] = { "N", "Hi", "Lw" };
// Up specials that bring the fighter back from off the ledge (Jigglypuff's Sing and Yoshi's egg
// toss don't; Kirby's Final Cutter is straight up and down).
static const bool kRecovers[12] = { 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1 };

static Entity *fighter(Sim *s, s32 port)
{
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++)
        if (s->world.entities[i].kind == SM_KIND_FIGHTER && s->world.entities[i].fighter.port == port) return &s->world.entities[i];
    return NULL;
}

// The pad of the tested fighter at frame t: the special's input at `press` (a jump before it in the
// air mode), nothing else.
static void pad(SmPad *p, s32 mode, s32 sp, s32 t, s32 press)
{
    memset(p, 0, sizeof *p);
    if (mode == MODE_AIR && t == 2) p->buttons = SM_PAD_CU;
    if (t == press) {
        p->buttons = SM_PAD_B;
        p->sy = sp == 1 ? 80 : sp == 2 ? -80 : 0;
        if (mode == MODE_RECOVER) p->sx = -40;
    }
}

static bool actionable(s32 st) { return st >= 0 && st < SSB64_ST_SPECIALSTART && st != 58 && st != 59; }

typedef struct Run { f32 rise, dx; bool jumped, started, ended, sane, recovered, resim_ok; s32 end_frame, final_status; f32 dummy_damage; } Run;

static bool s_trace;
static Vec3 p0(const Entity *e) { return e->posture.pos; }

static Run run(Sim *s, s32 mode, s32 sp)
{
    Run r = { 0 };
    r.sane = true;
    r.resim_ok = true;
    Entity *e = fighter(s, 0), *d = fighter(s, 1);
    World *w = &s->world;
    const Stage *st = world_stage(w);
    // Put the dummy 250 units in front of the tester on its floor.
    d->posture.pos = e->posture.pos;
    d->posture.pos.x += 250.0F * (f32)e->posture.facing;
    d->posture.pos_prev = d->posture.pos;
    d->coll.floor_line = e->coll.floor_line;
    d->posture.facing = -e->posture.facing;
    if (mode == MODE_RECOVER) {
        Vec2 edge;
        CHECK(env_floor_edge_r(w, e->coll.floor_line, &edge), "no right edge");
        if (s_trace) printf("edge (%.0f,%.0f) blast l%.0f r%.0f b%.0f t%.0f\n", edge.x, edge.y, st->blast.left, st->blast.right,
                            st->blast.bottom, st->blast.top);
        e->posture.pos = v3(edge.x + 250.0F, edge.y - 250.0F, 0.0F);
        e->posture.pos_prev = e->posture.pos;
        e->posture.facing = -1;
        e->situation = SM_AIR;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        ssb64s_fall_set(w, e);
        e->fighter.jumps_used = 2;
    }
    s32 press = mode == MODE_AIR ? 1000 : 2;   // air: 3 frames after leaving the ground
    static u8 snap[SIM_STATE_MAX];
    u64 want = 0;
    f32 y0 = 0.0F, x0 = 0.0F;
    SmPad pads[2];
    memset(&pads[1], 0, sizeof pads[1]);
    for (s32 t = 0; t < press + 420; t++) {
        if (t == press + 3) sim_save(s, snap);
        pad(&pads[0], mode, sp, t, press);
        sim_step_pads(s, pads, 2);
        if (mode == MODE_AIR && press == 1000 && e->situation == SM_AIR) press = t + 3;
        if (t == 40 && press == 1000) break;   // never jumped
        s32 id = e->sm.id;
        if (t == press) r.rise = r.dx = 0.0F, y0 = e->posture.pos.y, x0 = e->posture.pos.x;
        if (t > press && e->posture.pos.y - y0 > r.rise) r.rise = e->posture.pos.y - y0;
        if (t > press && sm_absf(e->posture.pos.x - x0) > r.dx) r.dx = sm_absf(e->posture.pos.x - x0);
        if (s_trace)
            printf("  t=%d st=%d sit=%d frame=%.1f pos=(%.1f,%.1f) vel=(%.1f,%.1f) dmg=%.0f\n", (int)(t - press), (int)id,
                   (int)e->situation, ssb64_ext(e)->anim_frame, p0(e).x, p0(e).y, e->kin.ch[KIN_SELF].x,
                   e->kin.ch[KIN_SELF].y, d->fighter.percent);
        if (t == press + 2 && id >= SSB64_ST_SPECIALSTART) r.started = true;
        Vec3 p = e->posture.pos;
        if (!(p.x == p.x && p.y == p.y) || p.x < st->blast.left || p.x > st->blast.right || p.y < st->blast.bottom ||
            p.y > st->blast.top || id <= 3)
            r.sane = false;
        if (t == press + 63) want = sim_checksum(s);
        if (t > press + 2 && !r.ended && actionable(id)) {
            r.ended = true;
            r.end_frame = t - press;
        }
        if (mode == MODE_RECOVER && !r.recovered && (id == 84 || id == 85 || (e->situation == SM_GROUND && actionable(id))))
            r.recovered = true;
        if (r.ended && t > press + 64) break;
    }
    r.jumped = press != 1000;
    r.final_status = e->sm.id;
    if (!r.jumped) return r;
    r.dummy_damage = d->fighter.percent;
    // Restore and re-step: the same checksum.
    sim_load(s, snap);
    for (s32 t = press + 3; t <= press + 63; t++) {
        pad(&pads[0], mode, sp, t, press);
        sim_step_pads(s, pads, 2);
    }
    r.resim_ok = sim_checksum(s) == want;
    return r;
}

int main(int argc, char **argv)
{
    const char *rom = SM_IMAGE_SSB64();
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v")) s_verbose = 1;
        else if (!strcmp(argv[i], "-t") && i + 3 < argc) {
            s_tk = atoi(argv[i + 1]), s_tsp = atoi(argv[i + 2]), s_tmode = atoi(argv[i + 3]);
            i += 3;
        }
        else rom = argv[i];
    }
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    const s32 nkinds = SM_ARRAY_COUNT(kSSB64Chars);
    s32 nruns = 0;
    for (s32 k = 0; k < nkinds; k++) {
        MatchAssets *a = malloc(sizeof *a);
        match_assets_init(a);
        ssb64_match_begin(a);
        s32 dk = (k + 1) % nkinds;
        s32 c0 = ssb64_match_add_char(a, k), c1 = ssb64_match_add_char(a, dk);
        CHECK(c0 >= 0 && c1 >= 0, "kind %d did not load", (int)k);
        CHECK(!ssb64_match_set_stage(a, SSB64_GR_PUPUPU, err, sizeof err), "stage: %s", err);
        ssb64_match_end(a);
        if (c0 < 0 || c1 < 0) return 1;
        bool any_hit = false;
        for (s32 sp = 0; sp < 3; sp++) {
            for (s32 mode = 0; mode < 3; mode++) {
                if (mode == MODE_RECOVER && (sp != 1 || !kRecovers[k])) continue;
                static Sim sim;
                sim_init(&sim, a, 0, 2 + 16);
                SimSlot slots[2] = { { (CharId)c0, 0 }, { (CharId)c1, 1 } };
                CHECK(sim_start_match(&sim, slots, 2), "kind %d: sim_start_match", (int)k);
                for (int t = 0; t < 30; t++) sim_step_pads(&sim, (SmPad[2]){ { 0 } }, 2);   // settle on the floor
                s_trace = s_tk == k && s_tsp == sp && s_tmode == mode;
                Run r = run(&sim, mode, sp);
                nruns++;
                const char *name = kSSB64Chars[k].name;
                if (s_verbose || !r.ended || !r.sane || !r.resim_ok)
                    printf("%-8s %-2s %-7s started=%d ended=%d@%d final=%d sane=%d recovered=%d resim=%d dummy=%.0f%% rise=%.0f dx=%.0f\n",
                           name, kSpecials[sp], kModes[mode], r.started, r.ended, (int)r.end_frame, (int)r.final_status,
                           r.sane, r.recovered, r.resim_ok, r.dummy_damage, r.rise, r.dx);
                // Link's down special isn't built, and a fighter may have no
                // special for the input (Donkey Kong's air down): nothing to start.
                DataPtr at = ssb64_attr(&sim.world, fighter(&sim, 0));
                bool have = mode == MODE_GROUND ? (sp == 0   ? FTAttributes_is_have_specialn(at)
                                                   : sp == 1 ? FTAttributes_is_have_specialhi(at)
                                                             : FTAttributes_is_have_speciallw(at))
                                                : (sp == 0   ? FTAttributes_is_have_specialairn(at)
                                                   : sp == 1 ? FTAttributes_is_have_specialairhi(at)
                                                             : FTAttributes_is_have_specialairlw(at));
                bool none = (k == 5 && sp == 2) || !have;
                bool holds = k == 8 && sp == 0;   // Kirby's Inhale holds the dummy in SpecialNWait until A or B (nothing is pressed)
                if (mode == MODE_AIR) CHECK(r.jumped, "%s: the air run didn't leave the ground", name);
                if (!none) CHECK(r.started, "%s %s %s: the special didn't start", name, kSpecials[sp], kModes[mode]);
                if (!holds) CHECK(r.ended, "%s %s %s: no actionable state within 420 frames (status %d)", name, kSpecials[sp],
                                  kModes[mode], (int)r.final_status);
                CHECK(r.sane, "%s %s %s: position left the stage bounds or not finite", name, kSpecials[sp], kModes[mode]);
                CHECK(r.resim_ok, "%s %s %s: restore + resim differs", name, kSpecials[sp], kModes[mode]);
                if (mode == MODE_RECOVER) CHECK(r.recovered, "%s up special didn't recover", name);
                if (mode != MODE_RECOVER && r.dummy_damage > 0.0F) any_hit = true;
            }
        }
        CHECK(any_hit, "%s: no special hit the dummy", kSSB64Chars[k].name);
        match_assets_free(a);
        free(a);
    }
    ssb64_rom_close();
    if (s_fail) { printf("%d failures\n", s_fail); return 1; }
    printf("ok: %d special runs, 12 kinds\n", (int)nruns);
    return 0;
}
