// frontend_ultimate_specials — smoke test of Ultimate's approximate specials (ult_ft_tmpl.c; data/fighters.toml
// `specials = "approximate"`): not a trace check, a check that nothing is obviously broken.
//
//   frontend_ultimate_specials [--ult-arc ARC] [--all | --fighter NAME] [-v]
//
// For each fighter (by default a sample of the roster; --all every playable one), on Final Destination
// against a standing copy of itself, each special it has (neutral, side, up, down) runs
//   ground:   from Wait, the special button held 20 frames with the slot's stick;
//   air:      from a jump, the same;
//   recovery: (up and side special) from a fall 25 off the stage's edge and 15 below it, holding
//             toward the stage;
// and checks: the special status is entered; it ends (an actionable, landing or fall status) within
// 420 frames; positions stay finite and above the blast zone (but a failed recovery, counted apart);
// a restore of 7 frames back and a resim gives the same checksum every 7 frames. It also counts the
// ground specials that damaged the standing copy (the moves' hitboxes reach). Exit 1 on a crash-free
// failure: a stuck status, a non-finite position or a resim difference. SKIP without data.arc.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "gamedata.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_status.h"

#define K 7
#define T_MAX 420
#define EDGE 86.9F

static Manifest s_manifest;
static bool s_verbose;

static const char *const kSample[] = { "fox", "mario", "pikachu", "cloud", "jack", "palutena", "wolf", "snake", "sonic", "lucina",
                                       "marth", "roy", "inkling", "captain", "falco", "sheik", "luigi", "donkey", "ness", "samus" };

static bool finite3(Vec3 v)
{
    f32 a[3] = { v.x, v.y, v.z };
    for (int i = 0; i < 3; i++)
        if (a[i] != a[i] || a[i] > 1e5F || a[i] < -1e5F) return false;
    return true;
}

static bool special_status(s32 s)
{
    return (s >= UST_SPECIAL_N && s <= UST_SPECIAL_LW) || (s >= UST_FOX_SPECIAL_LW_LOOP && s <= UST_FOX_SPECIAL_LW_END);
}
static bool busy(s32 s) { return special_status(s) || s == UST_FALL_SPECIAL || s == UST_LANDING_FALL_SPECIAL; }

typedef struct Res {
    bool entered, ended, finite, resim, recovered;
    s32 ticks, end_status;
    f32 dealt, taken, max_y, min_y;
} Res;

enum { SC_GROUND, SC_AIR, SC_RECOVER };

// Player 0's pad at tick u of a scenario for slot (0 n, 1 s, 2 hi, 3 lw).
static void pads_for(s32 sc, s32 slot, s32 u, s32 t_b, SmPad *p)
{
    memset(p, 0, sizeof(SmPad) * 2);
    s8 sx = 0, sy = 0;
    if (slot == 1) sx = sc == SC_RECOVER ? -120 : 120;
    if (slot == 2) sy = 120, sx = sc == SC_RECOVER ? -40 : 0;
    if (slot == 3) sy = -120;
    if (sc == SC_AIR && u < 3) p[0].buttons = SM_PAD_X;
    if (u >= t_b && u < t_b + 20) {
        p[0].buttons |= SM_PAD_B;
        p[0].sx = sx, p[0].sy = sy;
    }
    if (sc == SC_RECOVER && u >= t_b + 20) p[0].sx = -90;   // toward the stage
    // a down special on the ground is met by the copy's jab (a counter's trigger)
    if (sc == SC_GROUND && slot == 3 && u >= 8 && u < 10) p[1].buttons = SM_PAD_A;
}

// A special whose status the game holds until the player cancels it (or a gauge fills): reaching it counts as an end. Cloud's Limit Charge
// (SPECIAL_LW_CHARGE 486) charges on after the button is let go, in the air and after landing, until a shield, a jump or a full gauge (Switch trace
// sp_cloud_air 987 .. 1260: still charging 270 ticks on). Until 2026-12-05 the test met it only on the hand port (the interpreter's module cache
// refused every fighter after the first few of the sample: ult_lua.c find_agent).
static const char *s_name = "";
static bool held_until_cancel(s32 st) { return !strcmp(s_name, "cloud") && st == 486; }

static Res run(Sim *sim, Sim *tmp, const u8 *base, u8 **ring, s32 sc, s32 slot)
{
    Res r;
    memset(&r, 0, sizeof r);
    r.finite = r.resim = true;
    r.min_y = 1e9F, r.max_y = -1e9F;
    sim_load(sim, base);
    World *w = &sim->world;
    Entity *a = &w->entities[0], *d = &w->entities[1];
    if (sc == SC_RECOVER) {
        a->posture.pos = a->posture.pos_prev = v3(EDGE + 25.0F, -15.0F, 0.0F);
        a->posture.facing = -1;
        ult_set_situation(w, a, SM_AIR);
        ult_change_status(w, a, UST_FALL);
        ult_ext(a)->jump_count = ult_ext(a)->jump_count_max;   // (the double jump spent: up is no jump)
        ult_sflag_set(ult_ext(a), ULT_SF_FALL_FROM_GROUND, false);
    }
    f32 d0 = d->fighter.percent, a0 = a->fighter.percent;
    f32 y0 = a->posture.pos.y;
    static SmPad pads[T_MAX + 1][2];
    s32 t_b = sc == SC_AIR ? 10 : 1;
    s32 status_prev = -1;
    for (s32 u = 0; u < T_MAX; u++) {
        sim_save(sim, ring[u % (K + 1)]);
        pads_for(sc, slot, u, t_b, pads[u]);
        sim_step_pads(sim, pads[u], 2);
        a = &w->entities[0];
        s32 st = ult_cext(a)->status;
        if (!finite3(a->posture.pos)) r.finite = false;
        if (a->posture.pos.y > r.max_y) r.max_y = a->posture.pos.y;
        if (a->posture.pos.y < r.min_y) r.min_y = a->posture.pos.y;
        if (special_status(st)) r.entered = true;
        if (s_verbose && st != status_prev)
            printf("      %3d %-22s f%5.1f m%d %.0f%%/%.0f%% (%7.2f %7.2f) %s\n", (int)u, ult_status_label(st) ? ult_status_label(st) : "?", (double)ult_cext(a)->frame, (int)ult_cext(a)->motion, (double)a->fighter.percent, (double)w->entities[1].fighter.percent,
                   (double)a->posture.pos.x, (double)a->posture.pos.y, a->situation == SM_GROUND ? "G" : "A");
        status_prev = st;
        if (getenv("SPX_DEBUG") && sc == atoi(getenv("SPX_DEBUG")) && (u % 3) == 0 && u < 90)
            printf("        dbg %d step %d fr %d body %d m%d (%.1f %.1f) %s\n", (int)u, ult_cext(a)->si[0], ult_cext(a)->si[1], a->hit.body.state,
                   (int)ult_cext(a)->motion, (double)a->posture.pos.x, (double)a->posture.pos.y, a->situation == SM_GROUND ? "G" : "A");
        if (getenv("SPX_DEBUG") && sc == atoi(getenv("SPX_DEBUG")) && (u % 3) == 0 && u < 90) {
            const UltExt *xx = ult_cext(a);
            printf("          en %x mot %.2f grav %.2f ctl %.2f stop %.2f,%.2f jos %.2f kin %d\n", xx->en_on, (double)xx->en[ULT_KE_MOTION].speed[0], (double)xx->en[ULT_KE_GRAVITY].speed[1],
                   (double)xx->en[ULT_KE_CONTROL].speed[0], (double)xx->en[ULT_KE_STOP].speed[0], (double)xx->en[ULT_KE_STOP].speed[1], (double)xx->en[ULT_KE_JOSTLE].speed[0], xx->kinetic_type);
        }
        if (u >= K && u % 7 == 0) {
            sim_load(tmp, ring[(u + 1 - K) % (K + 1)]);
            for (s32 v = u + 1 - K; v <= u; v++) sim_step_pads(tmp, pads[v], 2);
            if (sim_checksum(tmp) != sim_checksum(sim)) r.resim = false;
        }
        if (st == UST_DEAD || st == UST_STANDBY) { r.ended = true; r.recovered = false; break; }   // (a KO ends it too)
        if (r.entered && sc != SC_RECOVER && held_until_cancel(st)) { r.ended = true; r.ticks = u - t_b; r.end_status = st; break; }
        if (r.entered && !busy(st) && u > t_b + 2) {
            r.ended = true;
            r.ticks = u - t_b;
            r.end_status = st;
            bool held = st == UST_CLIFF_CATCH_MOVE || st == UST_CLIFF_CATCH || st == UST_CLIFF_WAIT;
            if (sc == SC_RECOVER) {
                // on the ledge, the stage, or still falling toward it: run on to see which
                if (held || a->situation == SM_GROUND) { r.recovered = true; break; }
                continue;
            }
            break;
        }
        if (sc == SC_RECOVER && r.entered && (a->situation == SM_GROUND || st == UST_CLIFF_CATCH_MOVE || st == UST_CLIFF_CATCH)) {
            r.recovered = true;
            if (r.ended) break;
        }
        if (sc == SC_RECOVER && a->posture.pos.y < -160.0F) break;   // (fell: no ledge reached)
    }
    if (sc != SC_RECOVER && !r.entered) r.ended = true;   // (the fighter has no such special: nothing to end)
    if (sc == SC_RECOVER && r.entered && !r.ended && a->posture.pos.y < -160.0F) r.ended = true;
    r.dealt = w->entities[1].fighter.percent - d0;
    r.taken = w->entities[0].fighter.percent - a0;
    (void)y0;
    return r;
}

static bool in_sample(const char *name)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kSample); i++)
        if (!strcmp(kSample[i], name)) return true;
    return false;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool all = false;
    const char *only = NULL;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--all")) all = true;
        else if (!strcmp(argv[i], "-v")) s_verbose = true;
        else if (!strcmp(argv[i], "--fighter") && i + 1 < argc) only = argv[++i];
    }
    u32 games = gamedata_open(&paths, 1u << MGAME_ULTIMATE);
    if (!(games & (1u << MGAME_ULTIMATE))) {
        printf("SKIP: no Ultimate data.arc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    static const char *const kSlot[4] = { "N", "S", "HI", "LW" };
    int bad = 0, n = 0, specials = 0, hits = 0, rec_ok = 0, rec_n = 0;
    for (s32 kind = 0; kind < ULT_NKINDS; kind++) {
        const char *name = kUltKindNames[kind];
        s32 fi = manifest_find_kind(&s_manifest, MGAME_ULTIMATE, name);
        if (fi < 0 || !s_manifest.f[fi].playable || s_manifest.f[fi].status[MGAME_ULTIMATE] == MSTATUS_BROKEN) continue;
        if (only ? strcmp(only, name) : !all && !in_sample(name)) continue;
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = SM_GAME_ULTIMATE;
        k.nchars = 1;
        k.games[0] = SM_GAME_ULTIMATE;
        k.kinds[0] = kind;
        for (s32 q = 1; q < MATCH_KEY_CHARS; q++) k.kinds[q] = -1;
        AssetCache cache;
        asset_cache_init(&cache, true);
        AssetEntry *ae = asset_cache_get(&cache, &k, true);
        if (!ae) {
            printf("%-13s LOAD FAILED\n", name);
            bad++;
            asset_cache_free(&cache);
            continue;
        }
        n++;
        static Sim sim, tmp;
        sim_init(&sim, ae->assets, 99, 8);
        sim_init(&tmp, ae->assets, 99, 8);
        CharId chr = (CharId)asset_char_for(ae->assets, SM_GAME_ULTIMATE, kind);
        SimSlot slots[2] = { { chr, 0 }, { chr, 1 } };
        sim_start_match(&sim, slots, 2);
        size_t sz = sim_state_size(&sim);
        u8 *ring[K + 1], *base = malloc(sz);
        for (s32 q = 0; q <= K; q++) ring[q] = malloc(sz);
        // settle, then stand the two 14 apart, facing each other
        SmPad idle[2];
        memset(idle, 0, sizeof idle);
        for (s32 u = 0; u < 30; u++) sim_step_pads(&sim, idle, 2);
        World *w = &sim.world;
        w->entities[0].posture.pos.x = -10.0F, w->entities[0].posture.facing = 1;
        w->entities[1].posture.pos.x = 4.0F, w->entities[1].posture.facing = -1;
        for (s32 u = 0; u < 5; u++) sim_step_pads(&sim, idle, 2);
        sim_save(&sim, base);
        s_name = name;
        printf("%-13s", name);
        bool fbad = false;
        for (s32 slot = 0; slot < 4; slot++) {
            Res g = run(&sim, &tmp, base, ring, SC_GROUND, slot);
            Res a = run(&sim, &tmp, base, ring, SC_AIR, slot);
            Res rc;
            memset(&rc, 0, sizeof rc);
            rc.ended = rc.finite = rc.resim = true;
            bool rec = slot == 1 || slot == 2;
            if (rec) rc = run(&sim, &tmp, base, ring, SC_RECOVER, slot);
            bool ok = g.ended && a.ended && rc.ended && g.finite && a.finite && rc.finite && g.resim && a.resim && rc.resim;
            if (!g.entered && !a.entered) {
                printf(" %s:-", kSlot[slot]);
                continue;
            }
            specials++;
            if (g.dealt > 0.0F) hits++;
            if (slot == 2) rec_n++, rec_ok += rc.recovered;
            printf(" %s:%s%s%s%s%s", kSlot[slot], ok ? "ok" : "BAD", g.dealt > 0.0F ? "+hit" : "", slot == 3 && g.taken <= 0.0F ? "+safe" : "", slot == 2 ? (rc.recovered ? "+rec" : "-rec") : "",
                   ok ? "" : "(");
            if (!ok) {
                const Res *rs[3] = { &g, &a, &rc };
                for (int q = 0; q < 3; q++)
                    printf("%s%s%s%s%s", q ? "/" : "", rs[q]->ended ? "" : "stuck", rs[q]->finite ? "" : "nan", rs[q]->resim ? "" : "resim",
                           rs[q]->ended && rs[q]->finite && rs[q]->resim ? "." : "");
                printf(")");
                fbad = true;
            }
            if (s_verbose)
                printf("\n   g %d->%s y%.0f..%.0f | a %d->%s | r %s y%.0f..%.0f\n", (int)g.ticks, ult_status_label(g.end_status), (double)g.min_y,
                       (double)g.max_y, (int)a.ticks, ult_status_label(a.end_status), rc.recovered ? "rec" : "no", (double)rc.min_y, (double)rc.max_y);
        }
        printf("%s\n", fbad ? "  FAIL" : "");
        fflush(stdout);
        bad += fbad;
        for (s32 q = 0; q <= K; q++) free(ring[q]);
        free(base);
        asset_cache_free(&cache);
    }
    printf("%d fighters, %d specials, %d hit the standing copy, up specials recovering %d/%d; %d fighters failed\n", n, specials, hits,
           rec_ok, rec_n, bad);
    return bad != 0;
}
