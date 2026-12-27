// frontend_brawl_specials — smoke test of Brawl's special moves (the approximate ones: specials =
// "approximate" in data/fighters.toml, research/brawl/divergences.toml brawl.specials.approx).
//
//   frontend_brawl_specials [--brawl-iso ISO] [--fighter NAME] [--trace NAME:CASE]
//
// For each fighter in the list below, a mirror match on Final Destination through the Sim API; from
// one snapshot after the entrances, each case restores it and plays:
//   n s hi lw      the special on the ground, after walking up to the dummy (player 1, standing)
//   an as ahi alw  the same in the air, after a jump
//   rec            off the right edge, a double jump, then up special back toward the stage
//   sfar           the side special on the ground from farther away (moves that travel)
// with a second B press 60 ticks in (releases a charge) and neutral input after. A case passes when
// the fighter entered a special status, came back to an actionable status (Wait, Fall, a landing,
// the ledge...) within 420 ticks, stayed finite and above the blast zone (rec: not KO'd, and back
// on the ground or the ledge), and a restore K ticks back and resim every 23 ticks gives the same
// checksum. The hit check: some special of the fighter damages the dummy. Exit 0 unless a listed
// fighter fails; SKIP without the Brawl disc. A fighter whose specials are ported (brawl_uniq.h) may be KO'd by a
// side special that carries it off the stage (Fox's and Falco's dashes from the centre do, as in the game).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_status.h"
#include "brawl_uniq.h"
#include "fsession.h"
#include "gamedata.h"

#define K 7
#define CASE_TICKS 420

// The fighters whose specials are approximate (all their specials smoke-tested).
static const char *const kList[] = {
    "metaknight", "snake", "marth", "wario", "falco", "popo", "pikachu", "diddy", "pikmin", "mario", "luigi", "captain",
    "ganon", "dedede", "sheik", "zelda", "peach", "donkey", "pit", "ike", "lucas", "ness", "toonlink", "link",
    "wolf", "fox", "sonic", "robot", "kirby", "purin", "samus", "szerosuit", "koopa", "yoshi", "gamewatch",
    "pokefushigisou", "pokezenigame", "pokelizardon",
};
// Fighters none of whose specials has a hitbox of its own here (their projectiles, Pikmin and items
// aren't simulated), and those without a recovery special (the rec case is skipped).
static const char *const kNoHit[] = { "pikmin", "lucas", "snake", "sonic" };
// (Ness and Lucas: PK Thunder flies where the stick points; the scripted recovery never steers it back, so it carries them off, as in the game)
static const char *const kNoRec[] = { "purin", "ness", "lucas" };
// Fighters whose side special's dash, run on its scripts, carries them off the stage from the centre as the game's does
// (Wolf Flash: the Fox family's root-motion dash; brawl_psa.c's subaction terms let it play through)
static const char *const kSideKo[] = { "wolf" };
enum { C_N, C_S, C_HI, C_LW, C_AN, C_AS, C_AHI, C_ALW, C_REC, C_SFAR, C_COUNT };
static const char *const kCaseNames[C_COUNT] = { "n", "s", "hi", "lw", "an", "as", "ahi", "alw", "rec", "sfar" };

static const char *s_trace;   // NAME:CASE

static bool finite3(Vec3 v)
{
    f32 a[3] = { v.x, v.y, v.z };
    for (int i = 0; i < 3; i++)
        if (a[i] != a[i] || a[i] > 1e6F || a[i] < -1e6F) return false;
    return true;
}

// Actionable: the fighter can act again (or is on its way there with nothing special going on).
static bool actionable(s32 st)
{
    return st == BST_WAIT || st == BST_WALK || st == BST_FALL || st == BST_FALL_AERIAL || st == BST_SQUAT_WAIT ||
           st == BST_LANDING || st == BST_LANDING_LIGHT || st == BST_JUMP || st == BST_JUMP_AERIAL || st == 0x75 /* Cliff_Wait */ ||
           st == 0x74 /* Cliff_Catch */ || st == 0x7C || st == 0x7D /* Ottoto, Ottoto_Wait: a special that ends at the edge teeters */;
}

typedef struct CaseState {
    s32 phase;        // script progress
    s32 t_special;    // tick of the special's press (-1 before)
    bool entered;     // a status past the common ones (>= 0x112) or Fall_Special seen
} CaseState;

static void case_pads(const World *w, s32 c, s32 u, CaseState *cs, SmPad *p)
{
    memset(p, 0, sizeof(SmPad) * 2);
    const Entity *a = &w->entities[0], *b = &w->entities[1];
    f32 dx = b->posture.pos.x - a->posture.pos.x, adx = dx < 0 ? -dx : dx;
    s8 toward = dx > 0 ? 127 : -127;
    s32 kind = c == C_SFAR ? 1 : c % 4;
    bool air = c >= C_AN && c <= C_ALW;
    SmPad sp = { 0 };
    sp.buttons = SM_PAD_B;
    if (kind == 1) sp.sx = air ? (s8)(a->posture.facing > 0 ? 127 : -127) : toward;
    if (kind == 2) sp.sy = 127;
    if (kind == 3) sp.sy = -127;
    if (c == C_REC) {
        const BrawlExt *x = brawl_cext(a);
        switch (cs->phase) {
        case 0:   // run off the right edge
            p[0].sx = 127;
            if (a->situation == SM_AIR) cs->phase = 1, cs->t_special = u;
            break;
        case 1:   // drift out, then double jump
            p[0].sx = 127;
            if (u - cs->t_special > 12) p[0].buttons = SM_PAD_X, p[0].sx = 0, cs->phase = 2, cs->t_special = u;
            break;
        case 2:
            if (u - cs->t_special < 3) p[0].buttons = SM_PAD_X;
            if (u - cs->t_special > 14) {
                p[0].sy = 127, p[0].sx = -60, p[0].buttons = SM_PAD_B;
                cs->phase = 3, cs->t_special = u;
            }
            break;
        default:
            p[0].sx = -127;   // hold toward the stage
            if (u - cs->t_special < 3) p[0].sy = 127, p[0].sx = -60, p[0].buttons = SM_PAD_B;
            (void)x;
            break;
        }
        return;
    }
    switch (cs->phase) {
    case 0:   // walk up to the dummy, face it
        if (adx > (kind == 0 || c == C_SFAR ? 22.0F : kind == 1 ? 14.0F : 8.0F) && u < 150) p[0].sx = adx > 30.0F ? toward : (s8)(toward / 2);
        else cs->phase = 1, cs->t_special = u;
        if (cs->phase == 0) break;
        /* fallthrough */
    case 1:
        if (!air) {
            if (u - cs->t_special < 3) p[0] = sp;
            else cs->phase = 3, cs->t_special = u - 3;
        } else {
            if (u - cs->t_special < 3) p[0].buttons = SM_PAD_X;
            if (u - cs->t_special >= 10) cs->phase = 2, cs->t_special = u;
        }
        break;
    case 2:
        if (u - cs->t_special < 3) p[0] = sp;
        else cs->phase = 3, cs->t_special = u - 3;
        break;
    default:
        if (u - cs->t_special >= 60 && u - cs->t_special < 62) p[0].buttons = SM_PAD_B;   // release a charge
        break;
    }
}

typedef struct CaseResult { bool entered, ok, hit, resim_ok, finite; s32 end_status, end_t, stuck_status, ko; } CaseResult;

static CaseResult run_case(Sim *sim, Sim *tmp, const u8 *start, u8 **ring, s32 c, const char *name)
{
    CaseResult r;
    memset(&r, 0, sizeof r);
    r.resim_ok = r.finite = true;
    r.end_status = r.stuck_status = -1;
    sim_load(sim, start);
    CaseState cs = { 0, -1, false };
    static SmPad pads[800][2];
    bool trace = false;
    if (s_trace) {
        char want[64];
        snprintf(want, sizeof want, "%s:%s", name, kCaseNames[c]);
        trace = !strcmp(want, s_trace);
    }
    u16 kos0 = sim->world.rules.kos[0];
    s32 T = 800;
    for (s32 u = 0; u < T; u++) {
        sim_save(sim, ring[u % (K + 1)]);
        case_pads(&sim->world, c, u, &cs, pads[u]);
        sim_step_pads(sim, pads[u], 2);
        const World *w = &sim->world;
        const Entity *a = &w->entities[0];
        const BrawlExt *x = brawl_cext(a);
        if (trace)
            printf("  %4d ph%d pad %4d %4d %04x | %3X f%-3u %s m%X %.1f/%.1f l%d e%d k%d sk%d (%7.2f %7.2f) sit%d | dummy %3X (%7.2f %7.2f)\n", (int)u, (int)cs.phase,
                   pads[u][0].sx, pads[u][0].sy, pads[u][0].buttons, x->status, a->sm.frame, brawl_status_name(x->status) ? brawl_status_name(x->status) : "",
                   (unsigned)x->motion, (double)x->frame, (double)x->end, x->loop, x->motion_ended, (int)x->kinetic, x->sp_kin,
                   (double)a->posture.pos.x, (double)a->posture.pos.y, (int)a->situation, brawl_cext(&w->entities[1])->status,
                   (double)w->entities[1].posture.pos.x, (double)w->entities[1].posture.pos.y);
        if (trace && getenv("SPTRACE_EN"))
            printf("       en %02x m(%.2f %.2f) g(%.2f) c(%.2f) s(%.2f %.2f) d(%.2f) mv%d\n", x->en_on, (double)x->en[0].speed[0], (double)x->en[0].speed[1],
                   (double)x->en[1].speed[1], (double)x->en[2].speed[0], (double)x->en[3].speed[0], (double)x->en[3].speed[1], (double)x->en[4].speed[0], x->moves);
        for (s32 q = 0; q < w->nentities; q++)
            if (w->entities[q].kind == SM_KIND_FIGHTER && !finite3(w->entities[q].posture.pos)) r.finite = false;
        for (u32 h = 0; h < w->hitlog.n; h++)
            if (w->hitlog.ev[h].kind == SM_HEV_DAMAGE && w->hitlog.ev[h].attacker == 0 && w->hitlog.ev[h].victim == 1 && cs.phase >= 1)
                r.hit = true;
        if (w->rules.kos[0] != kos0) {
            r.ko = 1;
            break;
        }
        bool pressed = c == C_REC ? cs.phase >= 3 : cs.phase >= 3 || (cs.phase == 2 && u - cs.t_special >= 1);
        if (pressed && (x->status >= 0x112 || x->status == 0x10)) r.entered = true;
        if (u >= K && u % 23 == 0) {
            sim_load(tmp, ring[(u + 1 - K) % (K + 1)]);
            for (s32 v = u + 1 - K; v <= u; v++) sim_step_pads(tmp, pads[v], 2);
            if (sim_checksum(tmp) != sim_checksum(sim)) r.resim_ok = false;
        }
        if (cs.phase >= 3 && r.entered && actionable(x->status) && u - cs.t_special > 8) {
            if (c != C_REC || a->situation == SM_GROUND || a->situation == SM_LEDGE) {
                r.ok = true;
                r.end_status = x->status;
                r.end_t = u - cs.t_special;
                break;
            }
        }
        if (cs.phase >= 3 && u - cs.t_special > CASE_TICKS) {
            r.stuck_status = x->status;
            break;
        }
    }
    return r;
}

static bool in(const char *const *l, u32 n, const char *s)
{
    for (u32 i = 0; i < n; i++)
        if (!strcmp(l[i], s)) return true;
    return false;
}
#define IN(l, s) in(l, sizeof l / sizeof l[0], s)

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    const char *only = NULL;
    bool all = false;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--fighter") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--all")) all = true;
        else if (!strcmp(argv[i], "--trace") && i + 1 < argc) {
            s_trace = argv[++i];
            static char nm[32];
            snprintf(nm, sizeof nm, "%s", s_trace);
            char *colon = strchr(nm, ':');
            if (colon) *colon = 0;
            only = nm;
        }
    }
    u32 games = gamedata_open(&paths, 1u << MGAME_BRAWL);
    if (!(games & (1u << MGAME_BRAWL))) {
        printf("SKIP: no Brawl disc\n");
        return 0;
    }
    int bad = 0, n = 0;
    printf("%-15s", "fighter");
    for (int c = 0; c < C_COUNT; c++) printf(" %-9s", kCaseNames[c]);
    printf(" hit\n");
    for (s32 i = 0; i < BRAWL_NFIGHTERS; i++) {
        const BrawlFighterFiles *ff = &kBrawlFighters[i];
        bool listed = IN(kList, ff->name), need_hit = !IN(kNoHit, ff->name), need_rec = !IN(kNoRec, ff->name);
        if (only ? strcmp(only, ff->name) != 0 : !(listed || all)) continue;
        n++;
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = SM_GAME_BRAWL;
        k.stage = 0;
        k.nchars = 1;
        k.games[0] = SM_GAME_BRAWL;
        k.kinds[0] = ff->kind;
        for (s32 q = 1; q < MATCH_KEY_CHARS; q++) k.kinds[q] = -1;
        AssetCache cache;
        asset_cache_init(&cache, true);
        AssetEntry *e = asset_cache_get(&cache, &k, true);
        if (!e) {
            printf("%-15s LOAD FAILED\n", ff->name);
            bad++;
            asset_cache_free(&cache);
            continue;
        }
        static Sim sim, tmp;
        sim_init(&sim, e->assets, 99, 8);
        sim_init(&tmp, e->assets, 99, 8);
        CharId chr = (CharId)asset_char_for(e->assets, SM_GAME_BRAWL, ff->kind);
        SimSlot slots[2] = { { chr, 0 }, { chr, 1 } };
        sim_start_match(&sim, slots, 2);
        sim_rules_enable(&sim, 4);
        size_t sz = sim_state_size(&sim);
        u8 *ring[K + 1], *start = malloc(sz);
        for (s32 q = 0; q <= K; q++) ring[q] = malloc(sz);
        // both walk in toward the centre (the dummy to x 20, player 0 to -20), then stand
        for (s32 u = 0; u < 240; u++) {
            SmPad in[2];
            memset(in, 0, sizeof in);
            f32 x0 = sim.world.entities[0].posture.pos.x, x1 = sim.world.entities[1].posture.pos.x;
            if (u < 180 && x0 < -20.0F) in[0].sx = 45;
            if (u < 180 && x1 > 20.0F) in[1].sx = -45;
            if (u >= 180 && u < 184 && sim.world.entities[1].posture.facing > 0) in[1].sx = -60;   // the dummy faces player 0
            sim_step_pads(&sim, in, 2);
        }
        sim_save(&sim, start);
        printf("%-15s", ff->name);
        bool fail = false, any_hit = false;
        bool ported = brawl_uniq_for(&sim.world, &sim.world.entities[0]) != NULL;
        for (u32 q = 0; q < SM_ARRAY_COUNT(kSideKo); q++) ported |= !strcmp(ff->name, kSideKo[q]);
        for (s32 c = 0; c < C_COUNT; c++) {
            CaseResult r = run_case(&sim, &tmp, start, ring, c, ff->name);
            char cell[32];
            if (!r.finite || !r.resim_ok) snprintf(cell, sizeof cell, "%s", !r.finite ? "NAN" : "RESIM");
            else if (r.ko) snprintf(cell, sizeof cell, "KO");
            else if (!r.entered) snprintf(cell, sizeof cell, "none");
            else if (r.ok) snprintf(cell, sizeof cell, "%X@%d", (unsigned)r.end_status, (int)r.end_t);
            else snprintf(cell, sizeof cell, "STK%X", (unsigned)r.stuck_status);
            bool ko_ok = ported && r.ko && (c == C_S || c == C_AS || c == C_SFAR);
            if (!r.finite || !r.resim_ok || (((r.ko && !ko_ok) || (!r.ok && !ko_ok)) && (c != C_REC || need_rec))) fail = true;
            any_hit |= r.hit;
            printf(" %-8s%s", cell, r.hit ? "*" : " ");
        }
        if (!need_hit) any_hit = true;
        printf(" %s%s\n", any_hit ? (need_hit ? "yes" : "n/a") : "NO", fail || !any_hit ? (listed ? "  FAIL" : "  (fails)") : "");
        fflush(stdout);
        if (listed && (fail || !any_hit)) bad++;
        for (s32 q = 0; q <= K; q++) free(ring[q]);
        free(start);
        asset_cache_free(&cache);
    }
    printf("%d fighters, %d failed\n", n, bad);
    return bad != 0;
}
