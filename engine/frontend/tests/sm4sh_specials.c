// frontend_sm4sh_specials — a smoke test of Smash 4's approximate specials (data/fighters.toml
// `specials = "approximate"`): not a trace check, only that nothing is obviously broken.
//
//   frontend_sm4sh_specials [--sm4sh-wua WUA] [--fighter NAME] [--all] [-v] [-s]
//
// --all tries every special of every fighter (since PB-S4-SPECIALS2 every special runs anyway: the same as the default), -v prints every
// tick, -s each scenario's frames in the special, travel and rise.
//
// For every Smash 4 fighter whose specials the module runs (Sm4shChar.msc_specials: its own MSC, or
// the templates, sm4sh_special.c), a mirror match on Final Destination through the Sim API, each special:
//   ground  from Wait, the dummy 14 units ahead: B with the special's stick (held 20 ticks; pressed again
//           every 40 while a special's looping motion has run 20 frames: a charge waiting for B), then nothing;
//   air     a jump, the special 12 ticks later;
//   recover (up and side special) from 25 beyond the ledge and 15 below it, after a double jump,
//           the stick toward the stage.
// Checks, each scenario: the fighter leaves the special's statuses (and a helpless fall) within a bound
// and ends grounded or on the ledge (recover: an up special rising 8 by itself), without a KO and without the
// watchdog cutting a status off after 300
// frames ("loop"; a '*' marks one it ended early: sm4sh_msc_approx_watchdog); positions stay finite; a restore of the
// snapshot 7 ticks back and a resim gives the same checksum every 23 ticks. Per fighter: at least one
// special's hitbox hits the dummy. SKIP without the Smash 4 archive.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "gamedata.h"
#include "manifest.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"

#define K 7
#define T_MAX 700
#define EDGE 86.9F

static bool s_verbose, s_stats;
static const char *s_only;

static bool finite3(Vec3 v)
{
    f32 a[3] = { v.x, v.y, v.z };
    for (int i = 0; i < 3; i++)
        if (a[i] != a[i] || a[i] > 1e5F || a[i] < -1e5F) return false;
    return true;
}

static bool special_status(s32 s) { return s >= 0x152 || s == S4ST_FALL_SPECIAL; }
static bool settled(const Entity *e)
{
    s32 s = sm4sh_cext(e)->status;
    if (special_status(s)) return false;
    if (s >= S4ST_CLIFF_CATCH_MOVE && s <= S4ST_CLIFF_JUMP3) return true;
    return e->situation == SM_GROUND;
}

enum { M_GROUND, M_AIR, M_RECOVER };
typedef struct Result {
    bool ok, hit, finite, resim, entered, ko;
    s32 end_t, stuck_status, wd, wd_long, dur;
    f32 rise, dx, sp_y0, sp_rise;
} Result;

static void pads_for(s32 mode, s32 sp, s32 u, s32 toward, bool in_special, SmPad *p)
{
    memset(p, 0, sizeof(SmPad) * 2);
    s8 sx = 0, sy = 0;
    if (sp == 1) sx = (s8)(80 * toward);
    if (sp == 2) sy = 80;
    if (sp == 3) sy = -80;
    s32 t0 = 0;
    if (mode == M_AIR) {
        if (u < 3) p[0].buttons = SM_PAD_X;
        t0 = 12;
    } else if (mode == M_RECOVER) {
        if (u < 3) p[0].buttons = SM_PAD_X;
        t0 = 14;
        p[0].sx = (s8)(60 * toward);
    }
    if (u < t0) return;
    s32 j = u - t0;
    if (j < 20) {
        p[0].buttons = SM_PAD_B;
        if (j < 4 || mode == M_RECOVER) p[0].sx = sx ? sx : p[0].sx, p[0].sy = sy;
    }
    if (in_special && j >= 40 && j % 40 < 2) p[0].buttons = SM_PAD_B;   // a charge held in its loop, waiting for B
    if (mode == M_RECOVER && sp == 2) p[0].sy = 60;   // hold up and in (steered recoveries)
}

static Result run(const MatchAssets *as, CharId chr, s32 sp, s32 mode, const char *name)
{
    static Sim sim, tmp;
    static SmPad pads[T_MAX][2];
    static u8 *ring[K + 1];
    Result r;
    memset(&r, 0, sizeof r);
    r.finite = r.resim = true;
    r.end_t = -1;
    sim_init(&sim, as, 99, 4);
    sim_init(&tmp, as, 99, 4);
    SimSlot slots[2] = { { chr, 0 }, { chr, 1 } };
    sim_start_match(&sim, slots, 2);
    sim_rules_enable(&sim, 2);
    size_t sz = sim_state_size(&sim);
    for (s32 q = 0; q <= K; q++) ring[q] = realloc(ring[q], sz);
    SmPad idle[2];
    memset(idle, 0, sizeof idle);
    for (s32 u = 0; u < 300 && sm4sh_cext(&sim.world.entities[0])->status != S4ST_WAIT; u++) sim_step_pads(&sim, idle, 2);
    for (s32 u = 0; u < 5; u++) sim_step_pads(&sim, idle, 2);
    World *w = &sim.world;
    Entity *a = &w->entities[0], *b = &w->entities[1];
    s32 toward = 1;
    if (mode == M_RECOVER) {
        sm4sh_set_situation(w, a, SM_AIR);
        a->posture.pos = v3(EDGE + 25.0F, -15.0F, 0.0F);
        a->posture.facing = -1;
        toward = -1;
        sm4sh_change_status(w, a, S4ST_FALL);
        sm4sh_ext(a)->jump_count = 1;
        b->posture.pos.x = -40.0F;
    } else {
        a->posture.pos.x = -20.0F;
        a->posture.facing = 1;
        b->posture.pos.x = -6.0F;
        b->posture.facing = -1;
    }
    f32 y0 = a->posture.pos.y, ymax = y0;
    u16 kos0 = w->rules.kos[0];
    s32 tend = mode == M_RECOVER ? 500 : 460;
    for (s32 u = 0; u < tend; u++) {
        sim_save(&sim, ring[u % (K + 1)]);
        {
            const Entity *a0 = &sim.world.entities[0];
            const Sm4shExt *x0 = sm4sh_cext(a0);
            const Sm4shMotionDef *m0 = sm4sh_motion_def(&sim.world, a0, x0->motion);
            bool hold = x0->status >= 0x152 && m0 && m0->loops && x0->status_frame >= 20;
            // (but not a looping fall of an up special's recovery: Bowser Jr.'s Abandon Ship falls in its loop (0x15E) after he leaves the kart, and a
            // B there, the stick held up and in at 45 degrees, is the next up special on his landing (claim sm4sh.input.special-up-diagonal), which
            // carries him off the stage's other side; R6-S4-UPB-FIX)
            if (mode == M_RECOVER && sp == 2 && a0->situation == SM_AIR && x0->en[S4_KE_GRAVITY].speed[1] < 0.0F) hold = false;
            pads_for(mode, sp, u, toward, hold, pads[u]);
        }
        sim_step_pads(&sim, pads[u], 2);
        w = &sim.world;
        a = &w->entities[0];
        const Sm4shExt *x = sm4sh_cext(a);
        if (x->status >= 0x152) {
            if (!r.entered) r.dx = -a->posture.pos.x, r.sp_y0 = a->posture.pos.y;
            r.entered = true;
            if (a->posture.pos.y - r.sp_y0 > r.sp_rise) r.sp_rise = a->posture.pos.y - r.sp_y0;
            r.dur++;
        }
        if (!finite3(a->posture.pos)) r.finite = false;
        if (a->posture.pos.y > ymax) ymax = a->posture.pos.y;
        for (u32 h = 0; h < w->hitlog.n; h++)
            if (w->hitlog.ev[h].kind == SM_HEV_DAMAGE && (w->hitlog.ev[h].owner == 0 || w->hitlog.ev[h].attacker == 0) && w->hitlog.ev[h].victim == 1 && r.entered) r.hit = true;
        // (a flinchless box of no damage logs no damage event; its contact shows as the victim's push: claim sm4sh.hit.flinchless-push)
        if (r.entered && w->nentities > 1) {
            const Sm4shExt *v = sm4sh_cext(&w->entities[1]);
            if ((v->en_on >> S4_KE_DAMAGE & 1) && v->en[S4_KE_DAMAGE].speed[0] != 0.0F) r.hit = true;
        }
        if (w->rules.kos[0] != kos0) r.ko = true;
        if (s_verbose)
            printf("  %s %d/%d %4d pad %4d %4d %04x | %-14s 0x%03x m%-3d f%-5.1f (%8.2f %8.2f) %s k%x e%02x\n", name, (int)sp, (int)mode, (int)u,
                   pads[u][0].sx, pads[u][0].sy, pads[u][0].buttons,
                   sm4sh_status_name(x->status) ? sm4sh_status_name(x->status) : "?", (unsigned)x->status, (int)x->motion,
                   (double)x->frame, (double)a->posture.pos.x, (double)a->posture.pos.y, a->situation == SM_GROUND ? "G" : "A", x->kinetic_type, x->en_on);
        if (r.entered && r.end_t < 0 && u > 130 && settled(a)) r.end_t = u;
        if (u >= K && u % 23 == 0) {
            sim_load(&tmp, ring[(u + 1 - K) % (K + 1)]);
            for (s32 v = u + 1 - K; v <= u; v++) sim_step_pads(&tmp, pads[v], 2);
            if (sim_checksum(&tmp) != sim_checksum(&sim)) r.resim = false;
        }
        if (r.end_t >= 0 && u > r.end_t + 30) break;
    }
    r.rise = ymax - y0;
    r.dx += sim.world.entities[0].posture.pos.x;
    const Sm4shExt *xe = sm4sh_cext(&sim.world.entities[0]);
    r.stuck_status = xe->status;
    r.wd = xe->mw.wd_count;
    r.wd_long = xe->mw.wd_long;
    // (Meta Knight's Drill Rush carries him 105 units from -20 past the stage's edge, where nothing is recorded of what the game does (divergence
    // sm4sh.s4p.drill-landing): a KO there is not a failure, S4-27)
    // (Sonic's Spin Dash slides off the stage when nothing is in its way, as the game's own recordings do: sp_sonic_s_long and s_hit end in a KO)
    // (Charizard's Flare Blitz carries him 106 units on the ground: from the air it leaves the stage the same way, PB-S4-SPECIALS2)
    // (Ness's air jump is the game's root-motion rise, slow in its first frames (claim sm4sh.jump.aerial-motion): 14 ticks in he is lower than a
    // gravity jump puts him, and his PK Thunder does not lift him unless its bolt is steered back into him (claim sm4sh.pk.thunder2-box), so from
    // 15 below the ledge this recovery falls: a KO there is not a failure, PT-S4-SHARED)
    // (Wario's Bike with the stick held forward keeps its top speed off the stage's end to the blast line, as the game's s4a_wario_bike_fwd does:
    // claim sm4sh.wario.bike-push)
    // (Olimar's Winged Pikmin steered up and in the whole way, as this test holds it, flies over the stage: with the one Pikmin he has here it
    // climbs 0.9 and crosses 1.35 a tick for its 140 of fuel (pikmin.mscsb script_2286, claims sm4sh.pikmin.winged-steer, winged-fuel), R10-S4-LEFT)
    // (Luigi's side special may misfire (10 %, his row's column 18); a misfire carries him about 99 forward (claim sm4sh.luigi.misfire), so one from the
    // stage's middle ends past Final Destination's edge and, the stick held neutral, he falls: PT2 SM4-LUIGICHAR)
    bool ko_ok = r.ko && (((!strcmp(name, "metaknight") || !strcmp(name, "luigi") || !strcmp(name, "sonic") || !strcmp(name, "lizardon") || !strcmp(name, "wario")) && sp == 1) ||
                          ((!strcmp(name, "ness") || !strcmp(name, "pikmin")) && sp == 2 && mode == M_RECOVER));
    // (specials that may run until the watchdog: Wario rides his bike until it leaves the stage or he gets off (claim sm4sh.wario.bike-ride; the
    // ride is the special's status), Charizard's Flamethrower holds as long as B does, its fuel only weakening the flames (claim sm4sh.lizardon.flame))
    bool loop_ok = (!strcmp(name, "wario") && sp == 1) || (!strcmp(name, "lizardon") && sp == 0);
    // (Peach's Vegetable has no air version: in the air it must not start, claim sm4sh.peach.lw-ground-only)
    if (mode == M_AIR && sp == 3 && !strcmp(name, "peach")) {
        r.ok = !r.entered;
        if (!r.ok) r.stuck_status = -1;
        return r;
    }
    r.ok = r.entered && (r.end_t >= 0 || ko_ok || loop_ok) && r.finite && r.resim && (!r.ko || ko_ok) && !(mode != M_RECOVER && r.wd_long && !loop_ok);
    // an up special that recovers rises by itself (not only the double jump before it)
    // (Jigglypuff's up special is Sing: no rise, S4-15; PK Thunder lifts Ness and Lucas only when they steer its bolt back into
    // themselves, which the test's neutral stick does not: claim sm4sh.pk.thunder2-box; the Mii Brawler's and Swordfighter's up specials do not rise and cannot be recorded: claim sm4sh.mii.specials-status)
    bool no_rise_ok = !strcmp(name, "purin") || !strcmp(name, "ness") || !strcmp(name, "lucas") || !strcmp(name, "miifighter") ||
                      !strcmp(name, "miiswordsman");
    if (mode == M_RECOVER && sp == 2 && r.sp_rise < 8.0F && !no_rise_ok) r.ok = false, r.stuck_status = -1;
    return r;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool all = false;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--fighter") && i + 1 < argc) s_only = argv[++i];
        else if (!strcmp(argv[i], "--all")) all = true;
        else if (!strcmp(argv[i], "-v")) s_verbose = true;
        else if (!strcmp(argv[i], "-s")) s_stats = true;
        else if (!strcmp(argv[i], "--msc-trace")) g_sm4sh_msc_trace = stdout, setvbuf(stdout, NULL, _IOLBF, 0);
    }
    u32 games = gamedata_open(&paths, 1u << MGAME_SM4SH);
    if (!(games & (1u << MGAME_SM4SH))) {
        printf("SKIP: no Smash 4 archive\n");
        return 0;
    }
    static Manifest man;
    char err[256];
    if (manifest_load(&man, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    static const char *const kSp[4] = { "N", "S", "Hi", "Lw" };
    static const char *const kMode[3] = { "ground", "air", "recover" };
    int bad = 0, nf = 0, nsp = 0;
    for (s32 kind = 0; kind < SM4SH_NKINDS_V117; kind++) {
        const char *name = kSm4shKindNamesV117[kind];
        s32 fi = manifest_find_kind(&man, MGAME_SM4SH, name);
        if (fi < 0 || !man.f[fi].playable || man.f[fi].status[MGAME_SM4SH] == MSTATUS_BROKEN) continue;
        if (s_only && strcmp(s_only, name)) continue;
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = SM_GAME_SM4SH;
        k.nchars = 1;
        k.games[0] = SM_GAME_SM4SH;
        k.kinds[0] = kind;
        for (s32 q = 1; q < MATCH_KEY_CHARS; q++) k.kinds[q] = -1;
        AssetCache cache;
        asset_cache_init(&cache, true);
        AssetEntry *e = asset_cache_get(&cache, &k, true);
        if (!e) {
            printf("%-13s LOAD FAILED\n", name);
            bad++;
            asset_cache_free(&cache);
            continue;
        }
        CharId chr = (CharId)asset_char_for(e->assets, SM_GAME_SM4SH, kind);
        const Sm4shChar *ch = (const Sm4shChar *)e->assets->chars[chr];
        u32 mask = all ? 0xF : ch->msc_specials;
        if (!mask) {
            asset_cache_free(&cache);
            continue;
        }
        nf++;
        bool any_hit = false;
        printf("%-13s", name);
        for (s32 sp = 0; sp < 4; sp++) {
            if (!(mask >> sp & 1)) continue;
            nsp++;
            for (s32 mode = 0; mode < 3; mode++) {
                if (mode == M_RECOVER && sp != 2 && sp != 1) continue;
                Result r = run(e->assets, chr, sp, mode, name);
                if (mode == M_GROUND && r.hit) any_hit = true;
                // side B needn't recover; nor PK Thunder, which recovers only when the bolt is steered into its user (held up and in, the bolt
                // flies off and the user, held still in the air as in the game, falls: claim sm4sh.pk.thunder-air-hold)
                bool pkt = sp == 2 && (!strcmp(name, "ness") || !strcmp(name, "lucas"));
                bool fail = !r.ok && !(mode == M_RECOVER && (sp == 1 || pkt) && r.finite && r.resim);
                char st[16];
                snprintf(st, sizeof st, "%s", sm4sh_status_name(r.stuck_status) ? sm4sh_status_name(r.stuck_status) : "?");
                printf(" %s/%s:%s", kSp[sp], kMode[mode],
                       r.ok ? (r.hit ? "hit" : "ok")
                            : !r.entered ? "noentry" : !r.finite ? "NAN" : !r.resim ? "RESIM" : r.ko ? "KO" : r.wd_long ? "loop"
                            : r.stuck_status < 0 ? "norise" : "stuck");
                if (r.wd) printf("*");
                if (s_stats) printf("[d%d x%+.0f y%+.0f r%+.0f]", (int)r.dur, (double)r.dx, (double)r.rise, (double)r.sp_rise);
                if (!r.ok) printf("(0x%x %s)", (unsigned)r.stuck_status, st);
                if (mode == M_RECOVER) printf("(+%.0f)", (double)r.rise);
                if (fail) bad++;
            }
        }
        // (Mii Gunner's neutral and side specials shoot articles that are not made, so none of its specials hits: sm4sh.mii.specials-status)
        // (Peach's hitting specials, the Bomber and the Parasol, do not hit in the sim yet: S4-15; Villager's do through articles, the rocket, the water
        // and the tree, that are not made yet: sm4sh.murabito.articles-open)
        // (Wii Fit Trainer's Sun Salutation charges on and is stored after the one press this test makes, its sun held, as the game's does: claim
        // sm4sh.weapon.held-charge; the sun hit only when it flew from the charge's start. Her other specials hit nothing here)
        if (!any_hit && strcmp(name, "peach") && strcmp(name, "murabito") && strcmp(name, "miigunner") && strcmp(name, "wiifit")) {
            printf(" NOHIT");
            bad++;
        }
        printf("\n");
        fflush(stdout);
        asset_cache_free(&cache);
    }
    printf("%d fighters, %d specials, %d failures\n", nf, nsp, bad);
    return bad != 0;
}
