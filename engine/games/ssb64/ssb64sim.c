// ssb64sim — run SSB64 fighters on the core from a probe input script and write a trace in the
// probe's format (probes/TRACE.md), for comparison with tools/tracediff.py.
//
//   ssb64sim --rom ROM --inputs SCRIPT --trace EXPECTED.jsonl [--feed collide|hits] [--out OUT] [--ticks N]
//            [--sfx-out SFX.jsonl] [--wav-out MIX.wav] [harness options, sm_harness.h]
//   ssb64sim --rom ROM --bench FIGHTERS TICKS [--kinds K,...] [--stage NAME] [--actions] [--out OUT] [harness options]
//
// The expected trace (from probes/n64) supplies what the engine doesn't simulate yet:
//   - the fighters' starting position and facing (its first record),
//   - the match flow: control unlocks once the game reports Go,
//   - with --feed collide, each tick's collision result (ARCHITECTURE §5.1 oracle feeding), so
//     states and physics are tested apart from the collision resolver;
//   - with --feed hits, each tick's hit contacts (hit, shield and clank events), so the hit
//     resolution is tested apart from detection and the skeleton it needs;
//   - gameplay RNG draws (oracle points rng.*, ARCHITECTURE §4.6), matched by call site;
//   - the match-wide move counter at the start (x.ssb64.motion_count), so move instances in the
//     staleness queue number as the game's do.
// The script's stage, percent and dummy directives (probes/TRACE.md §1) are honoured. An input line may carry two more
// numbers, the C-stick (-128..127, what the C-stick smash reads: InputRaw.cstick_x / _y, ssb64_game.c input_latch), which
// the N64 probe has no use for. When the
// expected trace has hit fields (probes/TRACE.md §2.1), so does ours, with the tick's events.
// --bench runs FIGHTERS Marios on Dream Land for TICKS ticks with no trace, the way a live match
// runs: sim_start_match at the stage's spawn points, pseudo-random canonical pads converted by the
// module (GameModule.input_from_pad), and the stock rules on (a KO goes through Dead and the
// revival platform). For --measure and the rollback tests at 2 and 4 fighters. --kinds names the
// fighters instead (ports in order), --stage picks the stage, and --actions makes the pads also
// attack, special, shield, roll and grab (a smoke test of every fighter's data; it prints which
// kinds of status each fighter reached).
// --sfx-out writes the sound events the sim emitted (ssb64_sound.h), one JSON line each, in the
// probe's tick numbering: plays with their FGM id, handle slot, flags and balance, and stops.
// --wav-out renders those events through SSB64's sound (ssb64_audio.c) and the shared mixer into a
// 48 kHz stereo WAV (a plain run: each event final at once), and prints the mix's safety counters.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_label.h"
#include "au_wav.h"
#include "sm_harness.h"
#include "sm_json.h"
#include "ssb64_env.h"
#include "ssb64_stage.h"
#include "ssb64_audio.h"
#include "ssb64_game.h"
#include "ssb64_sound.h"
#include "ssb64_item.h"
#include "ssb64_weapon.h"
#include "ssb64sim_embed.h"
#include "sm_cache.h"

#define MAX_TICKS 20000
#define MAX_EVENTS 4096
#define NPORTS 4

typedef struct { long tick; int port; u32 buttons; int sx, sy, cx, cy; } InputEvent;

// Harness state: the test's inputs and the expected trace it feeds from. Not sim state.
static Json *s_trace[MAX_TICKS];
static long s_ntrace;
static InputEvent s_ev[MAX_EVENTS];
static int s_nev;
static int s_fkind[NPORTS] = { -1, -1, -1, -1 };
static bool s_feed_collide, s_feed_hits;
static bool s_hits;                          // the expected trace has hit fields: print ours
static int s_gkind = SSB64_GR_PUPUPU;
typedef struct { long tick; int port; int value; } PercentEvent;
static PercentEvent s_pct[64];
static int s_npct;
static s32 s_cliffcatch_state = -1;
static InputRaw s_held[MAX_TICKS][NPORTS];   // each tick's inputs, held until changed
static SmPad s_pads[MAX_TICKS][NPORTS];      // --bench: each tick's pads
static int s_bench;                          // --bench: number of fighters

static const char *kNames[] = { "mario", "fox", "donkey", "samus", "luigi", "link", "yoshi", "captain", "kirby",
                                "pikachu", "purin", "ness" };

static void die(const char *msg) { fprintf(stderr, "ssb64sim: %s\n", msg); exit(1); }

static u32 parse_buttons(const char *s)
{
    u32 b = 0;
    if (!strcmp(s, "-")) return 0;
    for (; *s; s++) switch (*s) {
        case 'A': b |= SM_BTN_A; break; case 'B': b |= SM_BTN_B; break; case 'Z': b |= SM_BTN_Z; break;
        case 'R': b |= SM_BTN_R; break; case 'L': b |= SM_BTN_L; break; case 'S': b |= SM_BTN_START; break;
        case 'U': b |= SM_BTN_CU; break; case 'D': b |= SM_BTN_CD; break;
        case 'l': b |= SM_BTN_CL; break; case 'r': b |= SM_BTN_CR; break;
    }
    return b;
}

// The VS stages by the game's own names (GRKind order).
static const char *const kStages[] = { "castle", "sector", "jungle", "zebes", "hyrule", "yoster", "pupupu",
                                       "yamabuki", "inishie" };
static bool stage_by_name(const char *name)
{
    for (int k = 0; k < SM_ARRAY_COUNT(kStages); k++)
        if (!strcmp(name, kStages[k])) { s_gkind = SSB64_GR_CASTLE + k; return true; }
    if (!strcmp(name, "metal")) { s_gkind = SSB64_GR_METAL; return true; }   // Meta Crystal
    return false;
}

static void load_script(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) die("cannot open input script");
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *h = strchr(line, '#');
        if (h) *h = 0;
        char *tok[8];
        int n = 0;
        for (char *t = strtok(line, " \t\r\n"); t && n < 8; t = strtok(NULL, " \t\r\n")) tok[n++] = t;
        if (!n) continue;
        if (!strcmp(tok[0], "fighters")) {
            for (int i = 1; i < n && i <= NPORTS; i++)
                for (int k = 0; k < SM_ARRAY_COUNT(kNames); k++)
                    if (!strcmp(tok[i], kNames[k])) s_fkind[i - 1] = k;
        } else if (!strcmp(tok[0], "stage") && n == 2) {
            stage_by_name(tok[1]);
        } else if (!strcmp(tok[0], "percent") && n >= 3 && s_npct < SM_ARRAY_COUNT(s_pct)) {
            s_pct[s_npct++] = (PercentEvent){ n >= 4 ? atol(tok[3]) : 0, atoi(tok[1]), atoi(tok[2]) };
        } else if (!strcmp(tok[0], "dummy") || !strcmp(tok[0], "skip_entry") || !strcmp(tok[0], "items")) {
            // a dummy port simply has no input lines; the rest is match setup the trace starts after
        } else if ((n == 5 || n == 7) && s_nev < MAX_EVENTS) {
            s_ev[s_nev++] = (InputEvent){ atol(tok[0]), atoi(tok[1]), parse_buttons(tok[2]), atoi(tok[3]), atoi(tok[4]),
                                          n == 7 ? atoi(tok[5]) : 0, n == 7 ? atoi(tok[6]) : 0 };
        }
    }
    fclose(f);
}

static void load_trace(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) die("cannot open expected trace");
    static char line[1 << 16];
    while (fgets(line, sizeof line, f) && s_ntrace < MAX_TICKS) {
        Json *j = json_parse(line);
        if (!j) continue;
        long t = (long)json_num(json_get(j, "tick"), -1);
        if (t >= 0 && t < MAX_TICKS) { s_trace[t] = j; if (t + 1 > s_ntrace) s_ntrace = t + 1; }
    }
    fclose(f);
}

static const Json *traced_fighter(long tick, int port)
{
    if (tick < 0 || tick >= s_ntrace || !s_trace[tick]) return NULL;
    const Json *fs = json_get(s_trace[tick], "fighters");
    for (int i = 0; fs && i < fs->nkids; i++)
        if ((int)json_num(json_get(&fs->kids[i], "port"), -1) == port) return &fs->kids[i];
    return NULL;
}

// Each tick's held inputs, from the script's events (a function of the tick, for resims).
static void build_inputs(long ticks)
{
    InputRaw held[NPORTS] = { 0 };
    int next = 0;
    for (long t = 0; t < ticks; t++) {
        while (next < s_nev && s_ev[next].tick <= t) {
            InputEvent *ev = &s_ev[next++];
            if (ev->port >= 0 && ev->port < NPORTS) {
                held[ev->port].buttons = ev->buttons;
                held[ev->port].stick_x = (s16)ev->sx;
                held[ev->port].stick_y = (s16)ev->sy;
                held[ev->port].cstick_x = (s16)ev->cx;
                held[ev->port].cstick_y = (s16)ev->cy;
            }
        }
        memcpy(s_held[t], held, sizeof held);
    }
}

// --bench pads: each port holds a pseudo-random stick, with jump (C-up) or Z, for 6..21 ticks.
static u32 hash32(u32 x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

static void build_bench_inputs(long ticks)
{
    for (int p = 0; p < NPORTS; p++) {
        SmPad in = { 0 };
        long until = 0;
        u32 k = 0;
        for (long t = 0; t < ticks; t++) {
            if (t >= until) {
                u32 r = hash32((u32)p * 0x9E3779B9u + k++);
                until = t + 6 + (long)(r % 16);
                in.sx = (s8)((s32)(hash32(r) % 255) - 127);
                in.sy = (s8)((s32)(hash32(r + 1) % 255) - 127);
                u32 b = hash32(r + 2) % 8;
                in.buttons = (u16)(b == 0 ? SM_PAD_CU : b == 1 ? SM_PAD_Z : 0);
            }
            s_pads[t][p] = in;
        }
    }
}

// --bench with --actions: short random segments that also attack, special, shield, roll and grab,
// each button tapped at the segment's start (so attacks come out again) while the stick holds.
static void build_action_inputs(long ticks)
{
    static const u16 kButtons[] = { 0, 0, 0, SM_PAD_A, SM_PAD_A, SM_PAD_B, SM_PAD_B, SM_PAD_Z, SM_PAD_Z,
                                    SM_PAD_R, SM_PAD_CU, SM_PAD_CU, SM_PAD_A | SM_PAD_Z };
    for (int p = 0; p < NPORTS; p++) {
        long start = 0, until = 0, tap = 0;
        u32 k = 0;
        s8 sx = 0, sy = 0;
        u16 b = 0;
        for (long t = 0; t < ticks; t++) {
            if (t >= until) {
                u32 r = hash32((u32)(p + 11) * 0x9E3779B9u + k++);
                start = t;
                until = t + 2 + (long)(r % 14);
                tap = 1 + (long)(hash32(r + 3) % 3);
                u32 s = hash32(r + 4) % 4;   // stick: neutral, a direction, or anywhere
                sx = s == 0 ? 0 : (s8)((s32)(hash32(r) % 255) - 127);
                sy = s == 0 ? 0 : s == 1 ? 0 : (s8)((s32)(hash32(r + 1) % 255) - 127);
                b = kButtons[hash32(r + 2) % SM_ARRAY_COUNT(kButtons)];
            }
            SmPad in = { 0 };
            in.sx = sx, in.sy = sy;
            u16 held = b & SM_PAD_Z, tapped = b & (u16)~SM_PAD_Z;   // shield holds, the rest taps
            in.buttons = held | (t - start < tap ? tapped : 0);
            s_pads[t][p] = in;
        }
    }
}

// --bench: which statuses each port has been in (the plain run's ticks), for the summary.
static u8 s_seen[NPORTS][512];

// --- oracle source ----------------------------------------------------------------------------

// Gameplay RNG call sites by purpose (the probe logs each draw with its caller). How many of a
// tick's draws the feed has served is the harness's bookkeeping, rewound with a rollback.
static const struct { const char *purpose, *site; } kRngSites[] = {
    { "rng.damage_fly_roll", "80141298" },   // ftCommonDamageInitDamageVars: syUtilsRandFloat() < 0.5
    { "rng.item_throw_despawn", "80173c0c" },   // itMapCheckDestroyDropped: syUtilsRandIntRange(ITEM_THROW_DESPAWN_RANDOM) == 0
    { "rng.dead_up", "8013cefc" },   // ftCommonDeadCheckInterruptCommon: syUtilsRandFloat() < 1/6, the screen KO
    // the items (ssb64_item.c): syUtilsRandIntRange's raw draw, scaled by the caller
    { "rng.item_kind", "8017309c" },   // itMainGetWeightedItemKind
    { "rng.item_spot", "8016ebd4" },   // itManagerAppearActorProcUpdate: the map object
    { "rng.item_wait", "8016eb3c" },   // itManagerSetItemSpawnWait
    { "rng.item_damage_drop", "800ea360" },   // ftParamUpdateDamage: damage > syUtilsRandIntRange(60) (the held item)
    { "rng.item_damage_drop_empty", "800ea394" },   // ftParamUpdateDamage: an empty shooter, syUtilsRandIntRange(2) == 0
    { "rng.item_shell_health", "80178c88" },   // itGShellCommonProcHit: syUtilsRandIntRange(ITGSHELL_HEALTH_MAX)
    { "rng.item_shell_rebound", "80178ca0" },  // itGShellCommonProcHit: syUtilsRandFloat() (the rebound's x)
    { "rng.item_rshell_health", "8017ae84" },   // itRShellCommonProcHit: syUtilsRandIntRange(ITRSHELL_HEALTH_MAX)
};
static long s_rng_tick = -1;
static int s_rng_used[SM_ARRAY_COUNT(kRngSites)];

static bool oracle_rng(const char *point, u32 tick, u32 *out)
{
    int which = -1;
    for (int i = 0; i < SM_ARRAY_COUNT(kRngSites); i++)
        if (!strcmp(point, kRngSites[i].purpose)) which = i;
    if (which < 0 || tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    if ((long)tick != s_rng_tick) { s_rng_tick = tick; memset(s_rng_used, 0, sizeof s_rng_used); }
    const Json *rng = json_get(s_trace[tick], "rng");
    int seen = 0;
    for (int i = 0; rng && i < rng->nkids; i++) {
        const Json *site = json_get(&rng->kids[i], "site");
        if (!site || site->type != JSON_STR || strcmp(site->str, kRngSites[which].site)) continue;
        if (seen++ < s_rng_used[which]) continue;
        s_rng_used[which]++;
        *out = (u32)json_num(json_get(&rng->kids[i], "value"), 0);
        return true;
    }
    return false;
}

// "hit.contacts": the tick's traced hit, shield and clank events on one victim, and the weapons'
// contacts with it (hit, shield, clank, reflect, absorb; the attacker is then the weapon, named by
// its attacker_item id, which the game resolves in the World it is stepping: a weapon can be made
// and meet a fighter in the same tick). Weapon-against-weapon clanks aren't the fighter's and
// aren't fed.
static bool oracle_contacts(World *w, s32 entity, u32 tick, SSB64ContactFeed *o)
{
    if (tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    memset(o, 0, sizeof *o);
    int vport = w->entities[entity].fighter.port;
    const Json *evs = json_get(s_trace[tick], "events");
    for (int i = 0; evs && i < evs->nkids && o->n < SSB64_FEED_CONTACTS; i++) {
        const Json *e = &evs->kids[i];
        const Json *ty = json_get(e, "type");
        if (!ty || ty->type != JSON_STR) continue;
        u8 kind;
        if (!strcmp(ty->str, "hit")) kind = SM_HEV_HIT;
        else if (!strcmp(ty->str, "shield")) kind = SM_HEV_SHIELD;
        else if (!strcmp(ty->str, "clank")) kind = SM_HEV_CLANK;
        else if (!strcmp(ty->str, "reflect")) kind = SM_HEV_REFLECT;
        else if (!strcmp(ty->str, "absorb")) kind = SM_HEV_ABSORB;
        else continue;
        const Json *item = json_get(e, "attacker_item");
        if (item) {
            if (json_get(e, "victim_item") || (int)json_num(json_get(e, "victim"), -1) != vport) continue;
            o->c[o->n].kind = kind;
            o->c[o->n].attacker = -1;
            o->c[o->n].item = (s32)json_num(item, -1) + 1;
            o->c[o->n].hitbox = (s8)json_num(json_get(e, "hitbox"), 0);
            o->c[o->n].other = (s8)json_num(json_get(e, kind == SM_HEV_CLANK ? "victim_hitbox" : "hurtbox"), -1);
            o->n++;
            continue;
        }
        if (kind == SM_HEV_REFLECT || kind == SM_HEV_ABSORB) continue;
        // A clank is logged by the scanning fighter (the probe's "attacker"), so it is that
        // fighter's contact, against the other fighter ("victim") and its hitbox.
        bool clank = kind == SM_HEV_CLANK;
        if ((int)json_num(json_get(e, clank ? "attacker" : "victim"), -1) != vport) continue;
        int aport = (int)json_num(json_get(e, clank ? "victim" : "attacker"), -1);
        s32 ai = -1;
        for (s32 k = 0; k < w->nentities; k++)
            if (w->entities[k].kind == SM_KIND_FIGHTER && w->entities[k].fighter.port == aport) ai = k;
        if (ai < 0) continue;
        o->c[o->n].kind = kind;
        o->c[o->n].attacker = (s8)ai;
        o->c[o->n].hitbox = (s8)json_num(json_get(e, clank ? "victim_hitbox" : "hitbox"), 0);
        o->c[o->n].other = (s8)json_num(json_get(e, clank ? "hitbox" : "hurtbox"), -1);
        o->n++;
    }
    return true;
}

// --entry: the run starts at the match's first tick with the fighters in their entrance (sim_countdown_enable), and the
// trace is the game's from its first tick (a scenario without skip_entry). The focus variant ifCommonEntryAllThread drew
// (the game's own random draw: not in the trace) is read from when the fighters' Appear statuses begin: the first starts
// at tick 90 + (variant 1: 90) + (fewer than three fighters: the variant's sleep), each next one a sleep later.
static bool s_entry;
static int entry_focus_from_trace(void)
{
    long start[NPORTS];
    int nf = 0;
    for (int port = 0; port < NPORTS; port++) {
        start[port] = -1;
        nf += s_fkind[port] >= 0;
        for (long t = 0; s_fkind[port] >= 0 && t < s_ntrace && start[port] < 0; t++) {
            const Json *f = traced_fighter(t, port);
            if (f && (int)json_num(json_get(f, "state"), 5) != 5) start[port] = t;
        }
    }
    long first = -1, second = -1;   // the earliest two starts
    for (int port = 0; port < NPORTS; port++) {
        if (start[port] < 0) continue;
        if (first < 0 || start[port] < first) second = first, first = start[port];
        else if (second < 0 || start[port] < second) second = start[port];
    }
    static const int sleep[3] = { 22, 15, 60 };
    for (int id = 0; id < 3; id++) {
        long f0 = 90 + (id == 1 ? 90 : 0) + (nf < 3 ? sleep[id] : 0);
        if (first == f0 && (second < 0 || second == f0 + sleep[id])) return id;
    }
    return 0;
}

// "item.rules": the items-on trace's switch (tick 0's x.ssb64.item_rate / item_toggles / item_wait, the appear actor's
// first wait) and the first tick of play (game_status Go: the spawner counts from it); a trace without them has no spawner.
static bool oracle_item_rules(SSB64ItemRulesFeed *o)
{
    if (s_ntrace < 1 || !s_trace[0]) return false;
    const Json *x = json_get(json_get(s_trace[0], "x"), "ssb64");
    const Json *rate = json_get(x, "item_rate");
    if (!rate) return false;
    o->rate = (s32)json_num(rate, 0);
    o->toggles = (u32)json_num(json_get(x, "item_toggles"), 0);
    o->wait = (u32)json_num(json_get(x, "item_wait"), 0);
    o->go = 0;
    for (int t = 0; t < s_ntrace; t++)
        if (s_trace[t] && json_num(json_get(s_trace[t], "game_status"), 0) != 0) { o->go = (u32)t; break; }
    return true;
}

static bool oracle_get(OracleSource *src, s32 entity, const char *point, u32 tick, void *out, size_t size)
{
    World *w = src->user;
    if (!strcmp(point, "item.rules") && size == sizeof(SSB64ItemRulesFeed)) return oracle_item_rules(out);
    if (s_entry && !strcmp(point, "rng.entry_focus") && size == sizeof(u32)) { *(u32 *)out = (u32)entry_focus_from_trace(); return true; }
    if (!strncmp(point, "rng.", 4) && size == sizeof(u32)) return oracle_rng(point, tick, out);
    if (entity >= 0 && s_feed_hits && !strcmp(point, "hit.contacts") && size == sizeof(SSB64ContactFeed))
        return oracle_contacts(w, entity, tick, out);
    if (entity < 0 || strcmp(point, "collide") || !s_feed_collide || size != sizeof(SSB64CollOracle)) return false;
    int port = w->entities[entity].fighter.port;
    // The trace holds the end of the tick; a launch later in the tick (Resolve, after Collide)
    // changes the ground state it shows, so a tick with a launch (a damage, or a shield
    // outcome such as a break) on this fighter isn't fed.
    const Json *evs = json_get(s_trace[tick], "events");
    for (int i = 0; evs && i < evs->nkids; i++) {
        const Json *ty = json_get(&evs->kids[i], "type");
        if (ty && ty->type == JSON_STR && (!strcmp(ty->str, "damage") || !strcmp(ty->str, "shield_resolve")) &&
            (int)json_num(json_get(&evs->kids[i], "victim"), -1) == port)
            return false;
    }
    const Json *now = traced_fighter((long)tick, port), *before = traced_fighter((long)tick - 1, port);
    if (!now || !before) return false;
    SSB64CollOracle *o = out;
    const Json *p = json_get(now, "pos");
    o->pos = v3((f32)json_num(json_at(p, 0), 0), (f32)json_num(json_at(p, 1), 0), (f32)json_num(json_at(p, 2), 0));
    o->ground = json_bool(json_get(now, "ground"), false);
    o->floor_line = (s32)json_num(json_get(json_get(now, "x"), "floor_line"), -1);
    o->events = 0;
    s32 st = (s32)json_num(json_get(now, "state"), -1), st_before = (s32)json_num(json_get(before, "state"), -1);
    if (o->ground && !json_bool(json_get(before, "ground"), false)) o->events |= SSB64_COLL_LANDED;
    if (st == SSB64_ST_OTTOTTO && st_before != SSB64_ST_OTTOTTO && st_before != SSB64_ST_OTTOTTOWAIT)
        o->events |= SSB64_COLL_FLOOREDGE;
    if (st == s_cliffcatch_state && st_before != s_cliffcatch_state) o->events |= SSB64_COLL_CLIFF;
    return true;
}

// --- --sfx-out / --wav-out ------------------------------------------------------------------------

#define MAX_SFX 32768
typedef struct SfxRec { long tick; s32 port; SimEvent ev; AuCauseRaw why; } SfxRec;
static SfxRec s_sfx[MAX_SFX];
static int s_nsfx;
static Sim *s_sfx_sim;

static s32 entity_port(const World *w, s32 i)
{
    if (i < 0 || i >= w->nentities) return -1;
    const Entity *e = &w->entities[i];
    if (e->kind == SM_KIND_FIGHTER) return e->fighter.port;
    if (e->kind == SM_KIND_ARTICLE) {   // a weapon speaks for its owner
        s32 o = (s32)(e->link.owner & 0xFF);
        if (o >= 0 && o < w->nentities && w->entities[o].kind == SM_KIND_FIGHTER) return w->entities[o].fighter.port;
    }
    return -1;
}

static void sfx_emit(void *user, const SimEvent *ev)
{
    (void)user;
    if (ev->game != SM_GAME_SSB64 || (ev->kind != SSB64_EV_SFX && ev->kind != SSB64_EV_SFX_STOP)) return;
    long t = (long)(s32)ev->tick;
    for (int i = s_nsfx - 1; i >= 0 && s_sfx[i].tick >= t; i--)
        if (s_sfx[i].tick == t && s_sfx[i].ev.entity == ev->entity && s_sfx[i].ev.seq == ev->seq) {
            s_sfx[i].ev = *ev;   // a resim's re-emission
            au_cause_from_world(&s_sfx_sim->world, ev, &s_sfx[i].why);
            return;
        }
    if (s_nsfx == MAX_SFX) return;
    s_sfx[s_nsfx++] = (SfxRec){ t, entity_port(&s_sfx_sim->world, ev->entity), *ev, { 0 } };
    au_cause_from_world(&s_sfx_sim->world, ev, &s_sfx[s_nsfx - 1].why);   // (what started it, for the sounds\' labels: au_label.h)
}

static int cmp_sfx(const void *a, const void *b)
{
    const SfxRec *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    if (x->ev.entity != y->ev.entity) return x->ev.entity < y->ev.entity ? -1 : 1;
    return x->ev.seq < y->ev.seq ? -1 : x->ev.seq > y->ev.seq;
}

static void write_sfx(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) die("cannot open --sfx-out");
    qsort(s_sfx, (size_t)s_nsfx, sizeof *s_sfx, cmp_sfx);
    int plays = 0, stops = 0, voices = 0, hits = 0, slot[SSB64_SLOT_COUNT] = { 0 };
    for (int i = 0; i < s_nsfx; i++) {
        const SfxRec *r = &s_sfx[i];
        const u32 *a = r->ev.args;
        if (r->ev.kind == SSB64_EV_SFX) {
            plays++;
            voices += (a[SSB64_SFX_FLAGS] & SSB64_SFX_F_VOICE) != 0;
            hits += (a[SSB64_SFX_FLAGS] & SSB64_SFX_F_HIT) != 0;
            if (a[SSB64_SFX_SLOT] < SSB64_SLOT_COUNT) slot[a[SSB64_SFX_SLOT]]++;
            fprintf(f, "{\"tick\":%ld,\"type\":\"play\",\"id\":%u,\"port\":%d,\"entity\":%d,\"slot\":%u,\"flags\":%u", r->tick,
                    a[SSB64_SFX_ID], r->port, r->ev.entity, a[SSB64_SFX_SLOT], a[SSB64_SFX_FLAGS]);
            if (a[SSB64_SFX_BALANCE] != SSB64_BALANCE_NONE) fprintf(f, ",\"balance\":%u", a[SSB64_SFX_BALANCE]);
            fputs("}\n", f);
        } else {
            stops++;
            fprintf(f, "{\"tick\":%ld,\"type\":\"stop\",\"port\":%d,\"entity\":%d,\"mask\":%u}\n", r->tick, r->port,
                    r->ev.entity, a[0]);
        }
    }
    fclose(f);
    fprintf(stderr, "ssb64sim: sound events: %d plays (%d voices, %d hit sounds; slots: none %d, voice %d, loop %d, swing %d), "
                    "%d stops\n", plays, voices, hits, slot[0], slot[1], slot[2], slot[3], stops);
}

// Render the recorded events tick by tick (each final at once: a plain run has no rollback).
// The sounds' labels (au_label.h): the cause each event had as the sim emitted it, for the render after the run
static const SfxRec *s_label_cur;
static bool label_src(void *u, const SimEvent *ev, AuCauseRaw *out)
{
    (void)u;
    if (!s_label_cur || s_label_cur->ev.entity != ev->entity || s_label_cur->ev.seq != ev->seq || s_label_cur->ev.tick != ev->tick) return false;
    *out = s_label_cur->why;
    return true;
}

static void write_wav(const char *path, long ticks)
{
    au_label_set_source(label_src, NULL);
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = s_gkind;
    for (int p = 0; p < NPORTS; p++) st.fighter_kinds[p] = -1;
    for (int p = 0; p < NPORTS; p++)
        if (s_fkind[p] >= 0) st.fighter_kinds[st.nfighters++] = s_fkind[p];
    static AuMixer mix;
    au_mix_init(&mix);
    Ssb64Audio *sa = ssb64_audio_create(&mix, &st);
    if (!sa) die("no SSB64 sound data");
    AuGame g = ssb64_audio_game(sa);
    qsort(s_sfx, (size_t)s_nsfx, sizeof *s_sfx, cmp_sfx);
    const u32 per = AU_RATE / 60;
    u32 total = (u32)(ticks + 1) * per;
    f32 *out = calloc((size_t)total * 2, sizeof(f32));
    int k = 0;
    for (long t = -1; t < ticks; t++) {
        for (; k < s_nsfx && s_sfx[k].tick <= t; k++) {
            if (!g.want(g.self, &s_sfx[k].ev)) continue;
            FxInst fi;
            memset(&fi, 0, sizeof fi);
            fi.alive = fi.confirmed = fi.final = 1;
            fi.tick = (u64)(s_sfx[k].tick + 1);
            fi.ev = s_sfx[k].ev;
            s_label_cur = &s_sfx[k];
            g.spawn(g.self, &fi);
            g.final(g.self, &fi);
        }
        au_mix_render(&mix, out + 2 * (size_t)(t + 1) * per, per);
    }
    if (!au_wav_write_f32(path, out, total, 2, AU_RATE)) die("cannot write --wav-out");
    f32 peak = 0.0F;
    for (u32 i = 0; i < 2 * total; i++) peak = fabsf(out[i]) > peak ? fabsf(out[i]) : peak;
    fprintf(stderr, "ssb64sim: mix %.2f s: peak %.3f; RMS per second:", (double)total / AU_RATE, (double)peak);
    for (u32 s0 = 0; s0 < total; s0 += AU_RATE) {
        u32 s1 = s0 + AU_RATE < total ? s0 + AU_RATE : total;
        f64 e = 0.0;
        for (u32 i = 2 * s0; i < 2 * s1; i++) e += (f64)out[i] * out[i];
        fprintf(stderr, " %.4f", sqrt(e / (2.0 * (s1 - s0))));
    }
    fprintf(stderr, "\nssb64sim: mix safety: %u faults, %u trips, %llu limited frames; %u voices started, %u refused; "
                    "%u plays refused (24 players busy)\n",
            mix.faults, mix.trips, (unsigned long long)mix.limited_frames, mix.started, mix.refused, ssb64_audio_refused(sa));
    free(out);
    ssb64_audio_destroy(sa);
}

// --- harness hooks --------------------------------------------------------------------------------

static void prepare(Sim *s, long t, void *user)
{
    (void)user;
    World *w = &s->world;
    // Match flow from the real game: control unlocks the tick after it reports Go.
    s32 status_before = (t > 0 && s_trace[t - 1]) ? (s32)json_num(json_get(s_trace[t - 1], "game_status"), 0) : 0;
    w->tick = (u32)t;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        if (s_bench) {
            entity_game(w, e)->input_from_pad(&s_pads[t][e->fighter.port], sm_entity_input_opts(w, e), &e->input.raw);
            continue;
        }
        e->input.raw = s_held[t][e->fighter.port];
        ssb64_ext(e)->is_control_disable = (status_before != 1);
        // the script's percent directives, at the start of their tick, before its inputs
        for (int k = 0; k < s_npct; k++)
            if (s_pct[k].tick == t && s_pct[k].port == e->fighter.port) e->fighter.percent = (f32)s_pct[k].value;
    }
}

static void rewind_feed(Sim *s, long t, void *user)
{
    (void)s, (void)t, (void)user;
    s_rng_tick = -1;
    memset(s_rng_used, 0, sizeof s_rng_used);
}

static const Ssb64simEmbed *s_embed;   // ssb64sim_embed.h: NULL in ssb64sim itself

static void write_tick(const Sim *s, long t, FILE *out, void *user)
{
    (void)user;
    if (s_embed && s_embed->after_tick) s_embed->after_tick(s, t, t < s_ntrace ? s_trace[t] : NULL, s_embed->user);
    const World *w = &s->world;
    s32 gs = (t < s_ntrace && s_trace[t]) ? (s32)json_num(json_get(s_trace[t], "game_status"), 0) : 0;
    if (s_bench)
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind == SM_KIND_FIGHTER && e->fighter.port < NPORTS && e->sm.id >= 0 && e->sm.id < 512)
                s_seen[e->fighter.port][e->sm.id] = 1;
        }
    fprintf(out, "{\"tick\":%ld,\"game\":\"ssb64\",\"game_status\":%d", t, gs);
    if (s_hits) ssb64_trace_events(w, out);
    ssb64_trace_items(w, out);   // weapons (probes/TRACE.md §2.2), when there are any
    fputs(",\"fighters\":[", out);
    for (s32 i = 0, n = 0; i < w->nentities; i++) {
        if (w->entities[i].kind != SM_KIND_FIGHTER) continue;
        if (n++) fputc(',', out);
        if (s_hits) ssb64_trace_fighter_hits(w, &w->entities[i], out);
        else entity_game(w, &w->entities[i])->trace_fighter(w, &w->entities[i], out);
    }
    fputs("]}\n", out);
}

#ifndef SSB64SIM_EMBED
int main(int argc, char **argv) { return ssb64sim_main(argc, argv, NULL); }
#endif

int ssb64sim_main(int argc, char **argv, const Ssb64simEmbed *embed)
{
    s_embed = embed;
    const char *rom = NULL, *inputs = NULL, *trace = NULL, *outp = NULL, *sfx_out = NULL, *wav_out = NULL;
    long ticks = 0;
    bool actions = false;
    const char *kinds = NULL;
    HarnessOpts ho = { 0 };
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;   // --cache-dir DIR, --no-cache (sm_cache.h)
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
        else if (!strcmp(argv[i], "--inputs") && i + 1 < argc) inputs = argv[++i];
        else if (!strcmp(argv[i], "--trace") && i + 1 < argc) trace = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) outp = argv[++i];
        else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) ticks = atol(argv[++i]);
        else if (!strcmp(argv[i], "--feed") && i + 1 < argc) {
            ++i;
            if (!strcmp(argv[i], "collide")) s_feed_collide = true;
            else if (!strcmp(argv[i], "hits")) s_feed_hits = true;
            else die("--feed takes collide or hits");
        }
        else if (!strcmp(argv[i], "--sfx-out") && i + 1 < argc) sfx_out = argv[++i];
        else if (!strcmp(argv[i], "--wav-out") && i + 1 < argc) wav_out = argv[++i];
        else if (!strcmp(argv[i], "--bench") && i + 2 < argc) { s_bench = atoi(argv[++i]); ticks = atol(argv[++i]); }
        else if (!strcmp(argv[i], "--kinds") && i + 1 < argc) kinds = argv[++i];
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc) { if (!stage_by_name(argv[++i])) die("unknown stage"); }
        else if (!strcmp(argv[i], "--actions")) actions = true;
        else if (!strcmp(argv[i], "--entry")) s_entry = true;
        else if (harness_arg(&ho, argc, argv, &i)) continue;
        else die("usage: ssb64sim --rom ROM (--inputs SCRIPT --trace EXPECTED [--feed collide|hits] | --bench FIGHTERS TICKS [--kinds K,...] [--stage NAME] [--actions]) "
                 "[--out OUT] [--ticks N] [--entry] [--sfx-out SFX.jsonl] [--wav-out MIX.wav] " HARNESS_USAGE);
    }
    if (!rom || (!s_bench && (!inputs || !trace))) die("--rom and --inputs/--trace (or --bench) are required");
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) die(err);
    if (s_bench) {
        if (s_bench < 1 || s_bench > NPORTS) die("--bench takes 1 to 4 fighters");
        if (ticks < 1 || ticks > MAX_TICKS) die("--bench ticks out of range");
        for (int p = 0; p < s_bench; p++) s_fkind[p] = 0;   // Mario
        for (int p = 0; kinds && *kinds && p < s_bench; p++) {
            size_t len = strcspn(kinds, ",");
            int k = -1;
            for (int n = 0; n < SM_ARRAY_COUNT(kNames); n++)
                if (strlen(kNames[n]) == len && !strncmp(kinds, kNames[n], len)) k = n;
            if (k < 0) die("--kinds: unknown fighter");
            s_fkind[p] = k;
            kinds += len + (kinds[len] == ',');
        }
        if (actions) build_action_inputs(ticks);
        else build_bench_inputs(ticks);
    } else {
        load_script(inputs);
        load_trace(trace);
        if (!s_ntrace) die("empty trace");
        if (!ticks || ticks > s_ntrace) ticks = s_ntrace;
        build_inputs(ticks);
    }
    s_cliffcatch_state = 84; // nFTCommonStatusCliffCatch (kSSB64CommonStatusNames in probes/n64/ssb64_layout.h)

    // Match setup: every asset is loaded here, before tick 0, on the script's stage (Dream Land
    // when it names none).
    MatchAssets *assets = malloc(sizeof *assets);
    match_assets_init(assets);
    ssb64_match_begin(assets);
    s32 chr[SM_ARRAY_COUNT(kNames)];
    for (int k = 0; k < SM_ARRAY_COUNT(kNames); k++) chr[k] = -1;
    for (int port = 0; port < NPORTS; port++) {
        s32 k = s_fkind[port];
        if (k < 0 || chr[k] >= 0) continue;
        chr[k] = ssb64_match_add_char(assets, k);
        if (chr[k] < 0) die("fighter not supported yet");
    }
    if (ssb64_match_set_stage(assets, s_gkind, err, sizeof err)) die(err);
    ssb64_match_end(assets);

    s32 nfighters = 0;
    for (int port = 0; port < NPORTS; port++) nfighters += s_fkind[port] >= 0;
    static Sim sim;
    sim_init(&sim, assets, 0, nfighters + SSB64_WEAPON_SLOTS);   // the fighters' slots, then the weapons'
    World *w = &sim.world;
    OracleSource src = { oracle_get, w };

    if (s_bench) {
        // A live match's tick 0: every fighter at its stage spawn point, stock rules on.
        SimSlot slots[NPORTS];
        for (int port = 0; port < s_bench; port++) slots[port] = (SimSlot){ (CharId)chr[s_fkind[port]], port };
        if (!sim_start_match(&sim, slots, s_bench)) die("sim_start_match failed");
        sim_rules_enable(&sim, 99);
    } else {
        sim.oracle = &src;
        for (int port = 0; port < NPORTS; port++) {
            if (s_fkind[port] < 0) continue;
            const Json *f0 = traced_fighter(0, port);
            if (!f0) die("trace has no first record for a scripted fighter");
            const Json *p = json_get(f0, "pos");
            Vec3 pos = v3((f32)json_num(json_at(p, 0), 0), (f32)json_num(json_at(p, 1), 0), (f32)json_num(json_at(p, 2), 0));
            Entity *e = ssb64_spawn_fighter(w, (CharId)chr[s_fkind[port]], port, pos, (s32)json_num(json_get(f0, "facing"), 1));
            if (!e) die("fighter not supported yet");
            e->coll.floor_line = (s32)json_num(json_get(json_get(f0, "x"), "floor_line"), -1);
            e->coll.floor_normal.y = 1.0F;
            ssb64_ext(e)->is_control_disable = true;
            if (json_get(f0, "hurtboxes")) s_hits = true;
        }
        // The game's move-instance counter as the trace starts (numbers staleness entries).
        const Json *mc = json_get(json_get(json_get(s_trace[0], "x"), "ssb64"), "motion_count");
        if (mc) ssb64_world(w)->motion_count = (u32)json_num(mc, 1);
    }

    if (s_entry) {   // the fighters begin in the Entry status (ssb64_entry.c), on the game's own schedule (the trace's)
        sim.world.countdown_own = 1;
        sim_countdown_enable(&sim);
    }
    if (sfx_out || wav_out) {
        s_sfx_sim = &sim;
        sim.events = (SimEventSink){ sfx_emit, NULL };
    }
    if (s_embed && s_embed->setup) s_embed->setup(&sim, s_gkind, s_fkind, s_embed->user);
    FILE *out = outp ? fopen(outp, "w") : stdout;
    if (!out) die("cannot open output");
    HarnessHooks hooks = { prepare, rewind_feed, write_tick, NULL };
    int rc = harness_run(&sim, &hooks, &ho, ticks, out);
    if (sfx_out) write_sfx(sfx_out);
    if (wav_out) {
        write_wav(wav_out, ticks);
    }
    if (ho.measure) fprintf(stderr, "measure: MatchAssets hash %016llx\n", (unsigned long long)match_assets_hash(assets));
    if (s_bench) {
        fprintf(stderr, "bench: KOs");
        for (int p = 0; p < s_bench; p++) fprintf(stderr, " p%d=%u", p, sim.world.rules.kos[p]);
        fprintf(stderr, "\n");
        // The kinds of status each fighter went through (by the start of the name).
        static const char *const kGroups[] = { "Attack", "Special", "Guard", "Escape", "Catch", "Throw", "Capture",
                                               "Damage", "Down", "Cliff", "Jump", "Fall" };
        for (int p = 0; p < s_bench; p++) {
            int total = 0, group[SM_ARRAY_COUNT(kGroups)] = { 0 };
            for (int id = 0; id < 512; id++) {
                if (!s_seen[p][id]) continue;
                total++;
                bool special = id >= SSB64_ST_SPECIALSTART;
                const StateDef *d = special ? ssb64_special_state_def(s_fkind[p], id) : ssb64_state_def(id);
                if (special) group[1]++;
                else
                    for (int g = 0; d && g < SM_ARRAY_COUNT(kGroups); g++)
                        if (!strncmp(d->name, kGroups[g], strlen(kGroups[g]))) group[g]++;
            }
            fprintf(stderr, "bench: p%d %s: %d statuses;", p, kNames[s_fkind[p]], total);
            for (int g = 0; g < SM_ARRAY_COUNT(kGroups); g++) fprintf(stderr, " %s %d", kGroups[g], group[g]);
            fprintf(stderr, "\n");
        }
    }
    if (out != stdout) fclose(out);
    return rc;
}
