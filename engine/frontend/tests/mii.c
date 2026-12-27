// frontend_mii — the Mii fighters (Brawler, Swordfighter, Gunner) of Smash 4 and Ultimate: the select screen
// offers them, and a scripted sweep of every input they have runs without a stuck status or a resim difference.
//
//   frontend_mii [GAMEDATA_USAGE] [--fighter mii_gunner] [--game sm4sh|ultimate] [-v]
//
// 1. Select screen: each Mii has a roster entry (ok, with costumes: the body folders / outfits) and a cell in
//    each of the two games.
// 2. The sweep, for each Mii in each game, on that game's default stage against the game's Mario 14 units ahead
//    (9 for the grabs): every normal (jabs, tilts, smashes, dash attack, the five aerials), grab with a pummel
//    and the four throws, the four specials on the ground and in the air, a jump and a double jump, shield, spot
//    dodge, both rolls and an air dodge. Each scenario runs its inputs, then idle until the Mii stands in Wait
//    again (a bound of 600 ticks; a KO's respawn included). A fail: a status that never ends ("stuck"), a
//    non-finite position, or a restore of 7 ticks back and a resim that gives another checksum (every 13 ticks).
//    A scenario in which the Mii never leaves Wait is a move the game's module doesn't run ("nomove": listed,
//    not a failure; research/sm4sh/claims.toml sm4sh.mii.specials-status, divergences).
// 3. Hits against every game: the Mii's jab, forward tilt, forward smash, grab and specials against Mario of each
//    open game (a mixed-game match); the victim's percent must rise in at least one.
// 3b. The loadouts: every special variant on the ground and in the air runs and ends, and each must also do what the move
//    does (kUltExp, kS4Exp: a hit, a rise, a dash, an article, a counter shield, a reflector), the known gaps listed.
// 4. KO and respawn: the Mii thrown past the blast zone is KO'd (a stock lost) and plays again.
// SKIP without the game data.
#include "sm_mii.h"
#include "sm_article.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "assetcache.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "sm4sh_game.h"
#include "sm4sh_status.h"
#include "sm_player.h"
#include "ult_game.h"
#include "ult_lua.h"
#include "ult_status.h"

#define K 7
#define T_MAX 1400
#define RESIM_EVERY 13
#define SETTLE 260

static Manifest s_manifest;
static SessionContent s_content;
static bool s_verbose;
static const char *kMii[3] = { "mii_brawler", "mii_swordfighter", "mii_gunner" };
static int s_bad;

#define CHECK(c, ...) \
    do { \
        if (!(c)) { \
            printf("FAIL: " __VA_ARGS__); \
            printf("\n"); \
            s_bad++; \
        } \
    } while (0)

// --- per-game views of a fighter ----------------------------------------------------------------------------

static s32 status_of(const Entity *e)
{
    return e->game == SM_GAME_SM4SH ? sm4sh_cext(e)->status : e->game == SM_GAME_ULTIMATE ? ult_cext(e)->status : -1;
}
static const char *status_name(const Entity *e)
{
    s32 s = status_of(e);
    const char *n = e->game == SM_GAME_SM4SH ? sm4sh_status_name(s) : e->game == SM_GAME_ULTIMATE ? ult_status_label(s) : NULL;
    return n ? n : "?";
}
// (Wait is status 0 in both; a move that ends at the stage's edge teeters there, a rest too: the fighter stands there until an input, as the
// Swordfighter's Airborne Assault and the Brawler's Burning Dropkick leave him at the stage's end, as in the game (mii_sw_s): Smash 4's
// OttottoWait, Ultimate's OTTOTTO_WAIT (0x7f))
static bool is_wait(const Entity *e)
{
    return (status_of(e) == 0 || (e->game == SM_GAME_SM4SH && status_of(e) == S4ST_OTTOTTO_WAIT) ||
            (e->game == SM_GAME_ULTIMATE && status_of(e) == 0x7F)) &&
           e->situation == SM_GROUND;
}
static bool is_dead(const Entity *e)
{
    s32 s = status_of(e);
    return e->game == SM_GAME_SM4SH ? s == S4ST_DEAD || s == S4ST_STANDBY : e->game == SM_GAME_ULTIMATE ? s == UST_DEAD || s == UST_STANDBY : false;
}
static void fall_at(World *w, Entity *e, Vec3 pos)
{
    e->posture.pos = e->posture.pos_prev = pos;
    if (e->game == SM_GAME_SM4SH) {
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_status(w, e, S4ST_FALL);
    } else {
        ult_set_situation(w, e, SM_AIR);
        ult_change_status(w, e, UST_FALL);
    }
}

static bool finite3(Vec3 v)
{
    f32 a[3] = { v.x, v.y, v.z };
    for (int i = 0; i < 3; i++)
        if (a[i] != a[i] || a[i] > 1e5F || a[i] < -1e5F) return false;
    return true;
}

// --- the scenarios ---------------------------------------------------------------------------------------------

typedef struct Seg { s16 t0, t1; u16 buttons; s8 sx, sy, cx, cy; u8 trig; } Seg;
typedef struct Scn {
    const char *name;
    s8 dist;         // the victim's distance ahead
    bool special;    // a special move (a KO isn't a failure: a recovery can end off stage)
    bool basic;      // part of the cross-game hit set
    Seg seg[6];
} Scn;

#define A SM_PAD_A
#define B SM_PAD_B
#define X SM_PAD_X
#define Z SM_PAD_Z
#define R SM_PAD_R
static const Scn kScn[] = {
    { "jab", 14, false, true, { { 0, 2, A } } },
    { "jab3", 14, false, false, { { 0, 2, A }, { 8, 10, A }, { 16, 18, A }, { 24, 26, A } } },
    { "ftilt", 14, false, true, { { 0, 4, A, 50 } } },
    { "utilt", 14, false, false, { { 0, 4, A, 0, 50 } } },
    { "dtilt", 14, false, false, { { 0, 4, A, 0, -50 } } },
    { "fsmash", 14, false, true, { { 0, 2, 0, 0, 0, 127 } } },
    { "usmash", 14, false, false, { { 0, 2, 0, 0, 0, 0, 127 } } },
    { "dsmash", 14, false, false, { { 0, 2, 0, 0, 0, 0, -127 } } },
    { "dash-attack", 14, false, false, { { 0, 22, 0, 127 }, { 22, 24, A, 127 } } },
    { "grab", 9, false, true, { { 0, 2, Z } } },
    { "pummel-throw-f", 9, false, false, { { 0, 2, Z }, { 40, 42, A }, { 70, 90, 0, 127 } } },
    { "throw-b", 9, false, false, { { 0, 2, Z }, { 70, 90, 0, -127 } } },
    { "throw-u", 9, false, false, { { 0, 2, Z }, { 70, 90, 0, 0, 127 } } },
    { "throw-d", 9, false, false, { { 0, 2, Z }, { 70, 90, 0, 0, -127 } } },
    { "special-n", 14, true, true, { { 0, 20, B } } },
    { "special-s", 14, true, true, { { 0, 20, B, 127 } } },
    { "special-hi", 14, true, false, { { 0, 20, B, 0, 127 } } },
    { "special-lw", 14, true, true, { { 0, 20, B, 0, -127 } } },
    { "jump", 14, false, false, { { 0, 2, X } } },
    { "double-jump", 14, false, false, { { 0, 2, X }, { 24, 26, X } } },
    { "shield", 14, false, false, { { 0, 30, R, 0, 0, 0, 0, 255 } } },
    { "spot-dodge", 14, false, false, { { 0, 8, R, 0, -127, 0, 0, 255 } } },
    { "roll-f", 14, false, false, { { 0, 8, R, 127, 0, 0, 0, 255 } } },
    { "roll-b", 14, false, false, { { 0, 8, R, -127, 0, 0, 0, 255 } } },
    { "nair", 14, false, false, { { 0, 2, X }, { 14, 16, A } } },
    { "fair", 14, false, false, { { 0, 2, X }, { 14, 16, 0, 0, 0, 127 } } },
    { "bair", 14, false, false, { { 0, 2, X }, { 14, 16, 0, 0, 0, -127 } } },
    { "uair", 14, false, false, { { 0, 2, X }, { 14, 16, 0, 0, 0, 0, 127 } } },
    { "dair", 14, false, false, { { 0, 2, X }, { 14, 16, 0, 0, 0, 0, -127 } } },
    { "air-dodge", 14, false, false, { { 0, 2, X }, { 14, 20, R, 80, 0, 0, 0, 255 } } },
    { "air-special-n", 14, true, false, { { 0, 2, X }, { 12, 32, B } } },
    { "air-special-s", 14, true, false, { { 0, 2, X }, { 12, 32, B, 127 } } },
    { "air-special-hi", 14, true, false, { { 0, 2, X }, { 12, 32, B, 0, 127 } } },
    { "air-special-lw", 14, true, false, { { 0, 2, X }, { 12, 32, B, 0, -127 } } },
};
#undef A
#undef B
#undef X
#undef Z
#undef R

static s32 scn_end(const Scn *s)
{
    s32 t = 0;
    for (u32 i = 0; i < 6; i++)
        if (s->seg[i].t1 > t) t = s->seg[i].t1;
    return t;
}

static void pad_at(const Scn *s, s32 u, SmPad *p)
{
    memset(p, 0, sizeof(SmPad) * 2);
    for (u32 i = 0; i < 6; i++) {
        const Seg *g = &s->seg[i];
        if (u < g->t0 || u >= g->t1) continue;
        p[0].buttons |= g->buttons;
        if (g->sx) p[0].sx = g->sx;
        if (g->sy) p[0].sy = g->sy;
        if (g->cx) p[0].cx = g->cx;
        if (g->cy) p[0].cy = g->cy;
        if (g->trig) p[0].l = p[0].r = g->trig;
    }
}

// --- a match: Mii (port 0) against a Mario ----------------------------------------------------------------------


static s32 find_fighter(s32 mgame, const char *id)
{
    s32 cell = session_cell_find_in(&s_content, id, mgame);
    s32 r = cell >= 0 ? s_content.cells[cell].entry[mgame] : -1;
    return r >= 0 && s_content.roster[r].ok ? r : -1;
}

static MatchAssets *build(s32 stage_mgame, s32 r0, s32 r1)
{
    s32 si = s_content.default_stage[stage_mgame];
    if (si < 0) return NULL;
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = fsession_sm_game(stage_mgame);
    k.stage = s_content.stages[si].gkind;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.games[0] = fsession_sm_game(s_content.roster[r0].game);
    k.kinds[0] = s_content.roster[r0].kind;
    k.games[1] = fsession_sm_game(s_content.roster[r1].game);
    k.kinds[1] = s_content.roster[r1].kind;
    k.nchars = 2;
    if ((s_content.roster[r0].game != stage_mgame || s_content.roster[r1].game != stage_mgame) && !match_key_mixed_ok(&k)) return NULL;
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) printf("  (no assets: %s)\n", err);
    return a;
}

static Sim s_sim, s_tmp;
static u8 s_loadout;   // the player-0 Mii's loadout (sm_mii.h), applied by setup_match
static u8 *s_ring[K + 1], *s_base;
static size_t s_sz;
static SmPad s_pads[T_MAX][2];

typedef struct Res {
    bool moved, special, ended, finite, resim, ko, respawned;
    bool art, ctr, rfl;   // the Mii made an article; raised a counter shield; a reflector or absorber
    f32 rise, travel;     // the highest it went above its start; the farthest along x
    s32 ticks;
    f32 dealt;
    char last[40];
    char seen[160];   // the statuses it went through (the first few), for the verbose line
} Res;

static void setup_match(MatchAssets *a, s32 r0, s32 r1, s32 stage_mgame)
{
    (void)stage_mgame;
    sim_init(&s_sim, a, 99, 4);
    sim_init(&s_tmp, a, 99, 4);
    SimSlot slots[2] = { { (CharId)asset_char_for(a, fsession_sm_game(s_content.roster[r0].game), s_content.roster[r0].kind), 0 },
                         { (CharId)asset_char_for(a, fsession_sm_game(s_content.roster[r1].game), s_content.roster[r1].kind), 1 } };
    sim_start_match(&s_sim, slots, 2);
    sim_set_loadout(&s_sim, 0, s_loadout);
    sim_set_loadout(&s_tmp, 0, s_loadout);
    sim_rules_enable(&s_sim, 3);
    s_sz = sim_state_size(&s_sim);
    for (s32 q = 0; q <= K; q++) s_ring[q] = realloc(s_ring[q], s_sz);
    s_base = realloc(s_base, s_sz);
    SmPad idle[2];
    memset(idle, 0, sizeof idle);
    for (s32 u = 0; u < SETTLE; u++) sim_step_pads(&s_sim, idle, 2);
    sim_save(&s_sim, s_base);
    if (getenv("MII_DEBUG")) printf("  [settled: P0 (%.1f %.1f) %s, P1 (%.1f %.1f)]\n", (double)s_sim.world.entities[0].posture.pos.x, (double)s_sim.world.entities[0].posture.pos.y, status_name(&s_sim.world.entities[0]), (double)s_sim.world.entities[1].posture.pos.x, (double)s_sim.world.entities[1].posture.pos.y);
}

static void note_status(Res *r, const Entity *e, s32 *prev)
{
    s32 st = status_of(e);
    if (st == *prev) return;
    *prev = st;
    size_t n = strlen(r->seen);
    if (n < sizeof r->seen - 24) snprintf(r->seen + n, sizeof r->seen - n, "%s%s", n ? " " : "", status_name(e));
}

static Res run(const Scn *s)
{
    Res r;
    memset(&r, 0, sizeof r);
    r.finite = r.resim = true;
    sim_load(&s_sim, s_base);
    World *w = &s_sim.world;
    Entity *a = &w->entities[0], *d = &w->entities[1];
    a->posture.pos = a->posture.pos_prev = v3(-10.0F, a->posture.pos.y, 0.0F);
    a->posture.facing = 1;
    d->posture.pos = d->posture.pos_prev = v3(-10.0F + (f32)s->dist, d->posture.pos.y, 0.0F);
    d->posture.facing = -1;
    f32 d0 = d->fighter.percent;
    u16 kos0 = w->rules.kos[0];
    s32 prev = status_of(a), tend = scn_end(s), calm = 0;
    note_status(&r, a, &(s32){ -1 });
    s32 last_ko = -1;
    const Vec3 p0 = a->posture.pos;
    const u32 serial0 = w->spawn_serial;
    for (s32 u = 0; u < T_MAX; u++) {
        sim_save(&s_sim, s_ring[u % (K + 1)]);
        if (u < tend) pad_at(s, u, s_pads[u]);
        else memset(s_pads[u], 0, sizeof s_pads[u]);
        if (getenv("MII_LUATRACE") && !strcmp(getenv("MII_LUATRACE"), s->name) && u < 30) printf("  --- tick %d\n", (int)u), ult_lua_set_trace(stdout);
        else if (getenv("MII_LUATRACE")) ult_lua_set_trace(NULL);
        sim_step_pads(&s_sim, s_pads[u], 2);
        w = &s_sim.world;
        a = &w->entities[0];
        if (!finite3(a->posture.pos)) r.finite = false;
        note_status(&r, a, &prev);
        if (getenv("MII_TRACE") && !strcmp(getenv("MII_TRACE"), s->name) && u % 4 == 0)
            printf("    t%-4d %-18s 0x%x pos (%.1f %.1f) %s pad %d %d %04x\n", (int)u, status_name(a), (unsigned)status_of(a), (double)a->posture.pos.x, (double)a->posture.pos.y,
                   a->situation == SM_GROUND ? "G" : "A", s_pads[u][0].sx, s_pads[u][0].sy, s_pads[u][0].buttons);
        if (getenv("MII_TRACE") && !strcmp(getenv("MII_TRACE"), s->name) && u % 4 == 0 && a->game == SM_GAME_ULTIMATE)
            printf("          m%d f%.1f kin %d en %x jc %d\n", (int)ult_cext(a)->motion, (double)ult_cext(a)->frame, (int)ult_cext(a)->kinetic_type, (unsigned)ult_cext(a)->en_on, (int)ult_cext(a)->jump_count);
        if (getenv("MII_TRACE") && !strcmp(getenv("MII_TRACE"), s->name) && u % 4 == 0 && a->game == SM_GAME_ULTIMATE && getenv("MII_KIN")) {
            const UltExt *xx = ult_cext(a);
            printf("          mot %.2f,%.2f grav %.2f,%.2f ctl %.2f,%.2f stop %.2f,%.2f\n", (double)xx->en[ULT_KE_MOTION].speed[0], (double)xx->en[ULT_KE_MOTION].speed[1], (double)xx->en[ULT_KE_GRAVITY].speed[0], (double)xx->en[ULT_KE_GRAVITY].speed[1],
                   (double)xx->en[ULT_KE_CONTROL].speed[0], (double)xx->en[ULT_KE_CONTROL].speed[1], (double)xx->en[ULT_KE_STOP].speed[0], (double)xx->en[ULT_KE_STOP].speed[1]);
        }
        if (status_of(a) != 0 || a->situation != SM_GROUND) r.moved = true;
        if (a->posture.pos.y - p0.y > r.rise) r.rise = a->posture.pos.y - p0.y;
        if (fabsf(a->posture.pos.x - p0.x) > r.travel) r.travel = fabsf(a->posture.pos.x - p0.x);
        if (a->hit.shield.counter) r.ctr = true;
        if (a->hit.reflect.mode) r.rfl = true;
        for (u32 i = 0; i < w->nentities; i++)
            if (w->entities[i].kind == SM_KIND_ARTICLE && !w->entities[i].link.freed && article_owner(w, &w->entities[i]) == a) r.art = true;   // (its owner by handle: Smash 4's weapons hold a generation)
        // (an Ultimate weapon that hits on the tick it is made is gone by the step's end: Laser Blaze and Flame Pillar's shot spawn inside the victim 14 ahead. Nothing else
        // spawns in an Ultimate Mii scenario, so a spawn since its start counts as her article; R6-U-MIIARTS)
        if (a->game == SM_GAME_ULTIMATE && w->spawn_serial != serial0) r.art = true;
        if (a->game == SM_GAME_ULTIMATE ? status_of(a) >= UST_SPECIAL_N && status_of(a) < 0x230 : status_of(a) >= 0x152) r.special = true;   // (the fighters' own special statuses)
        if (w->rules.kos[0] != kos0) r.ko = true, last_ko = u;
        if (u >= K && u % RESIM_EVERY == 0) {
            sim_load(&s_tmp, s_ring[(u + 1 - K) % (K + 1)]);
            for (s32 v = u + 1 - K; v <= u; v++) sim_step_pads(&s_tmp, s_pads[v], 2);
            if (sim_checksum(&s_tmp) != sim_checksum(&s_sim)) r.resim = false;
        }
        if (u >= tend && is_wait(a) && !is_dead(a)) {
            if (++calm >= 3) {
                r.ended = true;
                r.ticks = u;
                break;
            }
        } else calm = 0;
    }
    (void)last_ko;
    r.respawned = !r.ko || r.ended;
    r.dealt = w->entities[1].fighter.percent - d0;
    snprintf(r.last, sizeof r.last, "%s", status_name(&w->entities[0]));
    return r;
}

// Mii r0 of mgame against Mario of vgame: the scenarios (all, or the basic set), returning the damage the victim took.
static f32 sweep(const char *label, s32 mgame, s32 r0, s32 vgame, bool basic_only, bool verbose_list)
{
    s32 r1 = find_fighter(vgame, "mario");
    if (r1 < 0) {
        printf("SKIP %s: no Mario in game %d\n", label, (int)vgame);
        return -1.0F;
    }
    MatchAssets *a = build(mgame, r0, r1);
    if (!a) {
        printf("SKIP %s: no assets or mix\n", label);
        return -1.0F;
    }
    setup_match(a, r0, r1, mgame);
    if (s_sim.world.entities[1].posture.pos.y > 200.0F) {   // (SSB64's fighter isn't placed on this game's stage: no spawn point for it in Ultimate's stage views)
        printf("SKIP %s: the victim isn't placed on the stage (y %.0f)\n", label, (double)s_sim.world.entities[1].posture.pos.y);
        match_assets_free(a);
        return -1.0F;
    }
    s32 n = 0, nomove = 0, hits = 0;
    f32 dealt = 0.0F;
    char nm[512] = "";
    for (u32 i = 0; i < SM_ARRAY_COUNT(kScn); i++) {
        const Scn *s = &kScn[i];
        if (basic_only && !s->basic) continue;
        Res r = run(s);
        n++;
        if (r.dealt > 0.0F) hits++, dealt += r.dealt;
        bool fail = false;
        if (!r.moved || (s->special && !r.special)) {   // (a special that never entered a special status: the stick's jump or nothing)
            nomove++;
            snprintf(nm + strlen(nm), sizeof nm - strlen(nm), " %s", s->name);
        }
        if (r.moved) {
            fail =!r.finite || !r.resim || !r.ended || (r.ko && !s->special && !r.respawned);
        }
        if (fail) {
            s_bad++;
            printf("  FAIL %s %-15s %s%s%s%s (last %s; %s)\n", label, s->name, r.ended ? "" : "stuck ", r.finite ? "" : "nan ", r.resim ? "" : "resim ", r.ko ? "ko" : "", r.last, r.seen);
        } else if (s_verbose) {
            printf("  %s %-15s %s %d ticks dealt %.1f ko %d | %s\n", label, s->name, r.moved ? "ok" : "nomove", (int)r.ticks, (double)r.dealt, r.ko, r.seen);
        }
    }
    printf("%-34s %2d scenarios, %d hit, %d without a move%s%s\n", label, (int)n, (int)hits, (int)nomove, nomove && verbose_list ? ":" : "", verbose_list ? nm : "");
    match_assets_free(a);
    return dealt;
}

// What each of Ultimate's variants must do in its ground scenario (Mario 14 ahead, B held 20 ticks), beyond running: E_HIT Mario takes damage,
// E_RISE the Mii rises 20 or more, E_TRAVEL it moves 20 or more along x, E_ART it makes an article, E_CTR it raises a counter shield, E_RFL a
// reflector or an absorber. gap: the ones the sim does not do yet (research/ultimate/divergences.toml ult.mii.*): printed, not a failure, and
// printed again as closed once they pass (take them out of gap then).
enum { E_HIT = 1, E_RISE = 2, E_TRAVEL = 4, E_ART = 8, E_CTR = 16, E_RFL = 32 };
typedef struct { u8 want, gap; } MiiExp;
static const MiiExp kUltExp[SM_MII_CLASSES][SM_MII_SLOTS][SM_MII_VARIANTS] = {
    {   // Brawler: Shot Put, Flashing Mach Punch, Exploding Side Kick / Onslaught, Burning Dropkick, Suplex / Soaring Axe Kick, Helicopter Kick,
        // Thrust Uppercut / Head-On Assault, Feint Jump, Counter Throw
        { { E_ART, 0 }, { E_HIT, 0 }, { E_HIT, 0 } },
        { { E_HIT | E_TRAVEL, 0 }, { E_HIT | E_TRAVEL, 0 }, { E_HIT | E_TRAVEL, 0 } },
        { { E_HIT | E_RISE, 0 }, { E_HIT | E_RISE, 0 }, { E_HIT | E_RISE, 0 } },
        { { E_HIT | E_RISE, 0 }, { E_RISE | E_TRAVEL, 0 }, { E_CTR, 0 } },
    },
    {   // Swordfighter: Gale Strike, Shuriken of Light, Blurring Blade / Airborne Assault, Gale Stab, Chakram / Stone Scabbard, Skyward Slash Dash,
        // Hero's Spin / Blade Counter, Reversal Slash, Power Thrust
        { { E_ART, 0 }, { E_ART, 0 }, { E_HIT, 0 } },
        { { E_HIT | E_TRAVEL, E_HIT }, { E_HIT | E_TRAVEL, E_HIT }, { E_ART, E_ART } },
        { { E_HIT | E_RISE, 0 }, { E_HIT | E_RISE, 0 }, { E_HIT, 0 } },
        { { E_CTR, 0 }, { E_RFL | E_HIT, 0 }, { E_HIT | E_TRAVEL, 0 } },
    },
    {   // Gunner: Charge Blast, Laser Blaze, Grenade Launch / Flame Pillar, Stealth Burst, Gunner Missile / Lunar Launch, Cannon Jump Kick, Arm Rocket /
        // Echo Reflector, Bomb Drop, Absorbing Vortex
        { { E_ART, 0 }, { E_ART, 0 }, { E_ART, 0 } },
        { { E_ART, 0 }, { E_ART, 0 }, { E_ART, 0 } },   // (Stealth Burst's bomb and Gunner Missile: R7-U-MIIARTS2)
        { { E_RISE | E_ART, 0 }, { E_HIT | E_RISE, 0 }, { E_HIT | E_RISE, E_HIT } },
        { { E_RFL, 0 }, { E_ART, 0 }, { E_RFL, 0 } },
    },
};

// Smash 4's: the same moves, checked against the Cemu recordings of each (tests/sm4sh/mii_*); a counter's window is the MSC's own there (no
// counter shield to see: the recordings check it, mii_sw_lw_ctr, mii_b_lw3_ctr), and the side specials that hit Mario at once travel less than
// 20 (Onslaught, Suplex: 8 in the game too, mii_b_s3). gap: research/sm4sh/divergences.toml sm4sh.mii.variants.
static const MiiExp kS4Exp[SM_MII_CLASSES][SM_MII_SLOTS][SM_MII_VARIANTS] = {
    {   // Brawler (Suplex rises 24.8 in the game, mii_b_s3)
        { { E_ART | E_HIT, 0 }, { E_HIT, E_HIT }, { E_HIT, 0 } },
        { { E_HIT, 0 }, { E_HIT | E_TRAVEL, 0 }, { E_HIT | E_RISE, 0 } },
        { { E_HIT | E_RISE, 0 }, { E_HIT | E_RISE, 0 }, { E_HIT | E_RISE, 0 } },
        { { E_HIT | E_RISE, 0 }, { E_RISE | E_TRAVEL, 0 }, { E_HIT | E_TRAVEL, 0 } },
    },
    {   // Swordfighter
        { { E_ART, 0 }, { E_ART, 0 }, { E_HIT, 0 } },
        { { E_HIT | E_TRAVEL, 0 }, { E_HIT | E_TRAVEL, 0 }, { E_ART, 0 } },
        { { E_HIT | E_RISE, 0 }, { E_HIT | E_RISE, 0 }, { E_HIT, 0 } },
        { { 0, 0 }, { E_RFL | E_HIT, 0 }, { E_HIT | E_TRAVEL, 0 } },
    },
    {   // Gunner
        { { E_ART, 0 }, { E_ART, E_ART }, { E_ART, E_ART } },
        { { E_ART, 0 }, { E_ART, E_ART }, { E_ART, E_ART } },
        { { E_RISE, 0 }, { E_HIT | E_RISE, 0 }, { E_HIT | E_RISE, E_HIT } },
        { { E_RFL, 0 }, { E_ART, E_ART }, { E_RFL, 0 } },
    },
};

static u8 exp_met(const Res *r)
{
    return (u8)((r->dealt > 0.0F ? E_HIT : 0) | (r->rise >= 20.0F ? E_RISE : 0) | (r->travel >= 20.0F ? E_TRAVEL : 0) | (r->art ? E_ART : 0) | (r->ctr ? E_CTR : 0) | (r->rfl ? E_RFL : 0));
}

static void exp_names(u8 m, char *out, size_t n)
{
    static const char *const kN[6] = { "hit", "rise", "travel", "article", "counter", "reflect" };
    out[0] = 0;
    for (int i = 0; i < 6; i++)
        if (m >> i & 1) snprintf(out + strlen(out), n - strlen(out), "%s%s", out[0] ? "," : "", kN[i]);
}

// The loadout's variants (sm_mii.h): every variant the game's module runs, once per Mii: the special of its slot on the ground and in the
// air (the slot's own scenarios), with every other slot on its first. A variant must enter a special status, end, resim equal and (for the
// ones the table says it runs) differ from the first variant's way of going: a different status path or damage.
static void variants(const char *label, s32 mg, s32 cls, s32 r0)
{
    static const char *const kG[4] = { "special-n", "special-s", "special-hi", "special-lw" };
    static const char *const kA[4] = { "air-special-n", "air-special-s", "air-special-hi", "air-special-lw" };
    s32 r1 = find_fighter(mg, "mario");
    MatchAssets *a = r1 >= 0 ? build(mg, r0, r1) : NULL;
    if (!a) return;
    s32 game = mg == MGAME_ULTIMATE ? SM_GAME_ULTIMATE : SM_GAME_SM4SH;
    for (s32 slot = 0; slot < SM_MII_SLOTS; slot++) {
        char row[200] = "";
        s32 lens[2] = { 0, 0 };
        (void)lens;
        for (s32 v = 0; v < SM_MII_VARIANTS; v++) {
            bool ok = sm_mii_variant_ok(game, cls, slot, v);
            s_loadout = sm_loadout_with(0, slot, v);
            setup_match(a, r0, r1, mg);
            char seen2[2][160];
            f32 dealt[2];
            bool bad = false;
            for (s32 air = 0; air < 2; air++) {
                const Scn *sc = NULL;
                for (u32 i = 0; i < SM_ARRAY_COUNT(kScn); i++)
                    if (!strcmp(kScn[i].name, air ? kA[slot] : kG[slot])) sc = &kScn[i];
                Res r = run(sc);
                snprintf(seen2[air], sizeof seen2[air], "%s", r.seen);
                dealt[air] = r.dealt;
                if (ok && (!r.special || !r.ended || !r.resim || !r.finite)) {
                    bad = true;
                    printf("  FAIL %s %s%d %s: %s%s%s%s (%s)\n", label, kG[slot], (int)v + 1, air ? "air" : "ground", r.special ? "" : "no special status ", r.ended ? "" : "stuck ", r.resim ? "" : "resim ", r.finite ? "" : "nan ", r.seen);
                }
                if (ok && !air) {   // (what the move does: kUltExp, kS4Exp)
                    const MiiExp *x = game == SM_GAME_ULTIMATE ? &kUltExp[cls][slot][v] : &kS4Exp[cls][slot][v];
                    u8 met = exp_met(&r), miss = (u8)(x->want & ~met & ~x->gap), closed = (u8)(x->gap & met);
                    char nm1[64], nm2[64], nm3[64];
                    exp_names(miss, nm1, sizeof nm1);
                    exp_names((u8)(x->gap & ~met), nm2, sizeof nm2);
                    exp_names(closed, nm3, sizeof nm3);
                    if (miss) bad = true, printf("  FAIL %s %s%d: no %s (dealt %.1f, rise %.1f, travel %.1f; %s)\n", label, kG[slot], (int)v + 1, nm1, (double)r.dealt, (double)r.rise, (double)r.travel, r.seen);
                    if (x->gap & ~met) printf("  gap  %s %s%d: no %s yet (divergences %s.mii.*)\n", label, kG[slot], (int)v + 1, nm2, game == SM_GAME_ULTIMATE ? "ult" : "sm4sh");
                    if (closed) printf("  NOTE %s %s%d: the gap %s is closed: take it out of %s's gap\n", label, kG[slot], (int)v + 1, nm3, game == SM_GAME_ULTIMATE ? "kUltExp" : "kS4Exp");
                }
                if (s_verbose) printf("  %s %s%d %-6s %s dealt %.1f rise %.1f travel %.1f%s%s%s | %s\n", label, kG[slot], (int)v + 1, air ? "air" : "ground", ok ? "run" : "missing", (double)r.dealt,
                                      (double)r.rise, (double)r.travel, r.art ? " art" : "", r.ctr ? " ctr" : "", r.rfl ? " rfl" : "", r.seen);
            }
            if (bad) s_bad++;
            snprintf(row + strlen(row), sizeof row - strlen(row), " %d:%s", (int)v + 1, ok ? "yes" : "NO");
        }
        printf("%-34s %-4s variants%s\n", label, kG[slot] + 8, row);
    }
    s_loadout = 0;
    match_assets_free(a);
}


// A replay with a non-default loadout: each special's scenario played from the settled start with every variant the game runs picked (the second
// where there is one, else the first), recording the tick-by-tick checksums; a second Sim built the way a replay builds one (a fresh match, the
// descriptor's loadout bound before the first tick) plays the same pads and must agree at every tick. The default loadout's run must differ on
// some tick of the sweep: the loadout is part of the match, a replay without it desyncs (which is why the build id moved).
static void replay_check(const char *label, s32 mg, s32 cls, s32 r0)
{
    s32 r1 = find_fighter(mg, "mario");
    MatchAssets *a = r1 >= 0 ? build(mg, r0, r1) : NULL;
    if (!a) return;
    s32 game = mg == MGAME_ULTIMATE ? SM_GAME_ULTIMATE : SM_GAME_SM4SH;
    u8 lo = 0;
    for (s32 sl = 0; sl < SM_MII_SLOTS; sl++) {
        s32 pick = sm_mii_variant_ok(game, cls, sl, 1) ? 1 : sm_mii_variant_ok(game, cls, sl, 2) ? 2 : 0;
        lo = sm_loadout_with(lo, sl, pick);
    }
    static const char *const kN[4] = { "special-n", "special-s", "special-hi", "special-lw" };
    static u32 cs[3][400];
    u32 mismatch = 0, differ = 0, played = 0;
    for (s32 sl = 0; sl < 4; sl++) {
        const Scn *sc = NULL;
        for (u32 i = 0; i < SM_ARRAY_COUNT(kScn); i++)
            if (!strcmp(kScn[i].name, kN[sl])) sc = &kScn[i];
        for (s32 pass = 0; pass < 3; pass++) {   // 0 recorded, 1 replayed (the same descriptor), 2 the default loadout
            s_loadout = pass == 2 ? 0 : lo;
            setup_match(a, r0, r1, mg);
            sim_load(&s_sim, s_base);
            Entity *p0 = &s_sim.world.entities[0], *p1 = &s_sim.world.entities[1];
            p0->posture.pos = p0->posture.pos_prev = v3(-10.0F, p0->posture.pos.y, 0.0F);
            p1->posture.pos = p1->posture.pos_prev = v3(4.0F, p1->posture.pos.y, 0.0F);
            for (s32 u = 0; u < 400; u++) {
                SmPad pads[2];
                pad_at(sc, u, pads);
                sim_step_pads(&s_sim, pads, 2);
                cs[pass][u] = sim_checksum(&s_sim);
            }
        }
        for (s32 u = 0; u < 400; u++) mismatch += cs[0][u] != cs[1][u], differ += cs[0][u] != cs[2][u], played++;
    }
    s_loadout = 0;
    CHECK(mismatch == 0, "%s: a replay with the loadout (%02x) agrees at every tick (%u of %u ticks differ)", label, (unsigned)lo, (unsigned)mismatch, (unsigned)played);
    CHECK(differ > 0 || lo == 0, "%s: the default loadout plays differently from loadout %02x", label, (unsigned)lo);
    printf("%-34s replay with loadout %02x: %u ticks agree, the default loadout differs on %u\n", label, (unsigned)lo, (unsigned)(played - mismatch), (unsigned)differ);
    match_assets_free(a);
}

// KO and respawn: the Mii dropped past the bottom blast zone loses a stock and plays again.
static void check_ko(const char *label, s32 mgame, s32 r0)
{
    s32 r1 = find_fighter(mgame, "mario");
    MatchAssets *a = r1 >= 0 ? build(mgame, r0, r1) : NULL;
    if (!a) {
        printf("SKIP %s: KO\n", label);
        return;
    }
    setup_match(a, r0, r1, mgame);
    sim_load(&s_sim, s_base);
    World *w = &s_sim.world;
    Entity *e = &w->entities[0];
    fall_at(w, e, v3(0.0F, -400.0F, 0.0F));
    s32 stock0 = w->rules.stocks[0], ko_t = -1, back_t = -1;
    SmPad idle[2];
    memset(idle, 0, sizeof idle);
    for (s32 u = 0; u < 1500; u++) {
        sim_step_pads(&s_sim, idle, 2);
        w = &s_sim.world;
        e = &w->entities[0];
        if (ko_t < 0 && w->rules.stocks[0] < stock0) ko_t = u;
        if (ko_t >= 0 && !is_dead(e) && e->situation == SM_GROUND && status_of(e) == 0 && finite3(e->posture.pos) && fabsf(e->posture.pos.x) < 200.0F) {
            back_t = u;
            break;
        }
    }
    CHECK(ko_t >= 0, "%s: KO'd past the blast zone (stock lost)", label);
    CHECK(back_t >= 0, "%s: plays again after the KO (respawned and standing, status %s)", label, status_name(&s_sim.world.entities[0]));
    printf("%-34s KO at tick %d, standing again at %d\n", label, (int)ko_t, (int)back_t);
    match_assets_free(a);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    const char *only = NULL, *only_game = NULL;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--fighter") && i + 1 < argc) only = argv[++i];   // (any fighter id: a control for the cross-game hits)
        else if (!strcmp(argv[i], "--game") && i + 1 < argc) only_game = argv[++i];
        else if (!strcmp(argv[i], "-v")) s_verbose = true;
    }
    if (only && strncmp(only, "mii_", 4)) kMii[0] = only, kMii[1] = kMii[2] = NULL;
    u32 have = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    if (!(have & ((1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE)))) {
        printf("SKIP: no Smash 4 or Ultimate data\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, have, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    static const struct { s32 mg; const char *name; } kGames[] = { { MGAME_SM4SH, "sm4sh" }, { MGAME_ULTIMATE, "ultimate" } };
    static const struct { s32 mg; const char *name; } kVictims[] = { { MGAME_SSB64, "SSB64" }, { MGAME_MELEE, "Melee" }, { MGAME_BRAWL, "Brawl" },
                                                                      { MGAME_SM4SH, "Smash 4" }, { MGAME_ULTIMATE, "Ultimate" } };
    for (u32 g = 0; g < 2; g++) {
        s32 mg = kGames[g].mg;
        if (!(have & (1u << mg)) || (only_game && strcmp(only_game, kGames[g].name))) continue;
        for (u32 m = 0; m < 3; m++) {
            if (!kMii[m] || (only && strcmp(only, kMii[m]))) continue;
            char label[64];
            snprintf(label, sizeof label, "%s %s", kGames[g].name, kMii[m]);
            // 1. the select screen
            s32 cell = session_cell_find_in(&s_content, kMii[m], mg);
            s32 r0 = find_fighter(mg, kMii[m]);
            CHECK(cell >= 0, "%s: a character-select cell", label);
            CHECK(r0 >= 0, "%s: offered (a roster entry that is ok)", label);
            if (r0 < 0) continue;
            printf("%-34s select: ok, %d costumes\n", label, (int)s_content.roster[r0].ncostumes);
            CHECK(s_content.roster[r0].ncostumes >= 2, "%s: costumes (the outfits)", label);
            if (getenv("MII_LOADOUT")) { s_loadout = sm_loadout_parse(getenv("MII_LOADOUT")); if (getenv("MII_ONLY_SWEEP")) { sweep(label, mg, r0, mg, false, true); continue; } }
            // 2. the sweep
            f32 own = sweep(label, mg, r0, mg, false, true);
            CHECK(own != 0.0F && own > -0.5F, "%s: no hit connected against Mario of its own game", label);
            // 3. hits against every game
            for (u32 v = 0; v < SM_ARRAY_COUNT(kVictims); v++) {
                if (!(have & (1u << kVictims[v].mg))) continue;
                char l2[96];
                snprintf(l2, sizeof l2, "%s vs %s", label, kVictims[v].name);
                if (kVictims[v].mg == mg) continue;
                f32 dealt = sweep(l2, mg, r0, kVictims[v].mg, true, false);
                if (dealt >= 0.0F) CHECK(dealt > 0.0F, "%s: no hit connected", l2);
            }
            // 3b. the special-move loadouts
            variants(label, mg, m, r0);
            replay_check(label, mg, m, r0);
            // 4. KO and respawn
            check_ko(label, mg, r0);
            fflush(stdout);
        }
    }
    printf("%s\n", s_bad ? "FAILED" : "OK");
    return s_bad != 0;
}
