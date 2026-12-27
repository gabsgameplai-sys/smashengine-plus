// ultimatesim — run Ultimate fighters on the core from a probe input script and write a trace in the
// probe's format (probes/switch, probes/TRACE.md), for comparison with tools/tracediff.py.
//
//   ultimatesim [--arc data.arc] [--cache DIR] [--labels DIR] --inputs SCRIPT --trace EXPECTED.jsonl
//               [--feed collide|hits] [--out OUT] [--ticks N] [--sfx-out SFX.jsonl] [--wav-out MIX.wav]
//               [harness options, sm_harness.h]
//
// The expected trace (from probes/switch) supplies what the engine doesn't simulate:
//   - the match flow before control: each fighter exists from tick 0 in DEMO at the traced position
//     and facing, enters (ENTRY) on the tick the trace shows it, and control starts at GO, the
//     first tick a traced fighter's buttons are nonzero; a `dummy` port (a CPU the probe holds
//     neutral) never gets input;
//   - gameplay RNG (oracle points rng.*, ARCHITECTURE §4.6): the probe logs the nine xorshift
//     states at tick 0 and each tick's draw count per state; the feed replays state 0's stream
//     (app::sv_math::rand's state for the idle-motion draws) and serves the next value of it for
//     each draw. How many values of a tick it has served is the harness's, outside the World; a
//     rollback rewinds it;
//   - with --feed collide, each tick's collision result (ARCHITECTURE §5.1 oracle feeding);
//   - with --feed hits, each tick's hit contacts (hit, shield and clank events), so resolution is
//     tested apart from detection and the pose it needs.
//   - the controller's axis bytes: the probe writes a script stick v as the Pro Controller's
//     round(v * 32767), and the game's pad mapping turns that into a signed byte (120 = full tilt)
//     through a curve that isn't in the sim (main+0x1752390, its parameter file not found). The
//     byte for each scripted value is read off the trace (the record shows byte / 120 on the tick
//     the value is scripted); a value the trace never shows falls back to round(v * 120);
//   - the idle-motion choice (oracle point wait_motion): the wait_anim_table entry the traced motion
//     is on the tick the fighter's "wait" ended (the probe's RNG log doesn't reproduce the draw,
//     claim ult.rng.wait-motion).
// Timing (probes/switch NOTES.md, measured): a record shows ControlModule as read for its own tick
// and the state the previous tick's processing left, so the step that writes record t runs on the
// script's tick t-1 input; the record's stick and buttons are tick t's.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_label.h"
#include "au_wav.h"
#include "sm_harness.h"
#include "sm_json.h"
#include "sm_player.h"
#include "ult_hash.h"
#include "ult_status.h"
#include "ult_article.h"
#include "ult_audio.h"
#include "ult_env.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_sound.h"
#include "ult_vfx.h"
#include "ult_lua.h"
#include "ult_vfx_models.h"
#include "vfx.h"
#include "vfx_house.h"
#include "sm_cache.h"

#define MAX_TICKS 20000
#define MAX_EVENTS 4096
#define NPORTS 4
// entity slots past the fighters for weapons (ult_article.c)
#define ULT_ARTICLE_SLOTS 16

typedef struct { long tick; int port; u32 buttons; f32 sx, sy, cx, cy; } InputEvent;

static Json *s_trace[MAX_TICKS];
static long s_ntrace;
static InputEvent s_ev[MAX_EVENTS];
static int s_nev;
static char s_name[NPORTS][32];
static char s_stage[32] = "end";
static bool s_dummy[NPORTS];
static bool s_items_on;       // `items on` (the probe's default is off)
static bool s_human[NPORTS];  // `human <port>`: a human player where the probe's route makes a CPU (its input reads as port 0's, a tick later than a CPU block's)
static int s_stocks;          // `stocks N`: a stock match (the probe sets the rule set's stock rule, probes/switch NOTES.md "Stock matches"); 0: the recordings' timed match, no rules
static bool s_bodies;         // `bodies`: a player's other bodies are in play (the probe's trace lists one fighter per player)
static CharId s_body_chr[NPORTS][SM_PLAYER_BODIES];
static SmBodySpec s_body_spec[NPORTS][SM_PLAYER_BODIES];
static u32 s_nbody[NPORTS];
// `percent` directives: the damage set at the start of a tick (tick 0: before the first step, which
// writes record 1)
#define MAX_PCT 256   // (tools/ult/fxsweep.py resets both fighters before every move)
static struct { int port; f32 value; long tick; } s_pct[MAX_PCT];
static int s_npct;
// `place <tick> <port> <x> <y> <facing>` directives: the playtest's place (docs/PLAYTEST.md "place") of that fighter as our
// app makes it (sim_place_fighter, between two steps), before the step that writes record tick + 1: the probe places in
// tick `tick`'s frame, after that tick's record (probes/switch/plugin/src/place.rs), so both show the placed fighter first
// in record tick + 1
#define MAX_PLACE 256
static struct { long tick; int port; f32 x, y; int facing; } s_place[MAX_PLACE];
static int s_nplace;
static bool s_feed_collide, s_feed_hits;
static InputRaw s_held[MAX_TICKS][NPORTS];
static long s_entry[NPORTS] = { -1, -1, -1, -1 };
static long s_go = -1;
static CharId s_chr[NPORTS];
// RNG feed: state 0's stream from the tick-0 states, and the draws before each tick
static u32 s_rng0[4];
static bool s_have_rng;
static u32 s_draws_before[MAX_TICKS];
static u32 *s_stream;
static u32 s_nstream;
static long s_rng_tick = -1;
static u32 s_rng_used;

static void die(const char *msg) { fprintf(stderr, "ultimatesim: %s\n", msg); exit(1); }

static u32 parse_buttons(const char *s)
{
    u32 b = 0;
    if (!strcmp(s, "-")) return 0;
    for (; *s; s++) switch (*s) {
        case 'A': b |= SM_BTN_A; break; case 'B': b |= SM_BTN_B; break; case 'X': b |= SM_BTN_X; break;
        case 'Y': b |= SM_BTN_Y; break; case 'Z': b |= SM_BTN_Z; break; case 'R': b |= SM_BTN_R; break;
        case 'L': b |= SM_BTN_L; break; case 'S': b |= SM_BTN_START; break;
        case 'u': b |= SM_BTN_DU; break; case 'd': b |= SM_BTN_DD; break; case 'l': b |= SM_BTN_DL; break; case 'r': b |= SM_BTN_DR; break;
    }
    return b;
}

static void load_script(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) die("cannot open input script");
    char line[512];
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "#!", 2)) {   // a line for this simulator only (the probe's script reader sees a comment): `#! bodies`
            char *t = strtok(line + 2, " \t\r\n");
            if (t && !strcmp(t, "bodies")) s_bodies = true;
            continue;
        }
        char *h = strchr(line, '#');
        if (h) *h = 0;
        char *tok[12];
        int n = 0;
        for (char *t = strtok(line, " \t\r\n"); t && n < 12; t = strtok(NULL, " \t\r\n")) tok[n++] = t;
        if (!n) continue;
        if (!strcmp(tok[0], "fighters")) {
            for (int i = 1; i < n && i <= NPORTS; i++) snprintf(s_name[i - 1], sizeof s_name[0], "%s", strcmp(tok[i], "-") ? tok[i] : "");
        } else if (!strcmp(tok[0], "stage") && n > 1) {
            snprintf(s_stage, sizeof s_stage, "%s", tok[1]);
        } else if (!strcmp(tok[0], "percent") && n >= 3 && s_npct < MAX_PCT) {
            s_pct[s_npct].port = atoi(tok[1]);
            s_pct[s_npct].value = (f32)atof(tok[2]);
            s_pct[s_npct].tick = n >= 4 ? atol(tok[3]) : 0;
            s_npct++;
        } else if (!strcmp(tok[0], "place") && n >= 6 && s_nplace < MAX_PLACE) {
            s_place[s_nplace].tick = atol(tok[1]);
            s_place[s_nplace].port = atoi(tok[2]);
            s_place[s_nplace].x = (f32)atof(tok[3]);
            s_place[s_nplace].y = (f32)atof(tok[4]);
            s_place[s_nplace].facing = atof(tok[5]) < 0 ? -1 : 1;
            s_nplace++;
        } else if (!strcmp(tok[0], "items") && n > 1) {
            s_items_on = !strcmp(tok[1], "on");
        } else if (!strcmp(tok[0], "stocks") && n > 1) {
            s_stocks = atoi(tok[1]);
        } else if (!strcmp(tok[0], "human") && n > 1) {
            int p = atoi(tok[1]);
            if (p >= 0 && p < NPORTS) s_human[p] = true;
        } else if (!strcmp(tok[0], "bodies")) {
            s_bodies = true;   // the players' other bodies (Nana, Pyra <-> Mythra: ult_players.c) are in the match; the trace shows each player's active body only
        } else if (!strcmp(tok[0], "dummy") && n > 1) {
            int p = atoi(tok[1]);
            if (p >= 0 && p < NPORTS) s_dummy[p] = true;
        } else if (n >= 5 && s_nev < MAX_EVENTS && tok[0][0] >= '0' && tok[0][0] <= '9') {
            InputEvent *e = &s_ev[s_nev++];
            *e = (InputEvent){ atol(tok[0]), atoi(tok[1]), parse_buttons(tok[2]), (f32)atof(tok[3]), (f32)atof(tok[4]), 0, 0 };
            if (n >= 7) { e->cx = (f32)atof(tok[5]); e->cy = (f32)atof(tok[6]); }
        }
    }
    fclose(f);
}

static void load_trace(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) die("cannot open expected trace");
    static char line[1 << 22];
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

static Vec3 jvec3(const Json *a)
{
    return v3((f32)json_num(json_at(a, 0), 0), (f32)json_num(json_at(a, 1), 0), (f32)json_num(json_at(a, 2), 0));
}

// The axis byte for a scripted stick value (see the header): calibrated from the trace.
#define MAX_CAL 64
typedef struct { f32 v; s16 b; } StickCal;
static StickCal s_cal[MAX_CAL];
static int s_ncal;

static s16 round120(f32 v)
{
    f32 r = v * 120.0F;
    long k = (long)(r >= 0.0F ? r + 0.5F : r - 0.5F);
    return (s16)(k > 127 ? 127 : k < -128 ? -128 : k);
}

static s16 raw_stick(f32 v)
{
    if (v == 0.0F) return 0;
    for (int i = 0; i < s_ncal; i++)
        if (s_cal[i].v == v) return s_cal[i].b;
    // (a value the trace never shows nonzero: the game's own curve from the host axis, claim ult.input.stick-curve: 140 v - 11 bytes, 0 below, 120 at most)
    f32 m = (v < 0.0F ? -v : v) * 140.0F - 11.0F;
    long k = m <= 0.0F ? 0 : (long)(m + 0.5F);
    if (k > 120) k = 120;
    return (s16)(v < 0.0F ? -k : k);
}

static const Json *traced_fighter(long tick, int port);

static void calibrate(void)
{
    for (int i = 0; i < s_nev; i++) {
        const InputEvent *ev = &s_ev[i];
        const Json *f = traced_fighter(ev->tick, ev->port);
        const Json *st = f ? json_get(f, "stick") : NULL;
        if (!st) continue;
        f32 in[2] = { ev->sx, ev->sy };
        for (int ax = 0; ax < 2; ax++) {
            f32 shown = (f32)json_num(json_at(st, ax), 0);
            if (in[ax] == 0.0F || shown == 0.0F || s_ncal >= MAX_CAL) continue;
            bool known = false;
            for (int k = 0; k < s_ncal; k++) known |= s_cal[k].v == in[ax];
            if (!known) s_cal[s_ncal++] = (StickCal){ in[ax], round120(shown) };
        }
    }
}

static void build_inputs(long ticks)
{
    InputRaw held[NPORTS];
    memset(held, 0, sizeof held);
    int next = 0;
    for (long t = 0; t < ticks; t++) {
        while (next < s_nev && s_ev[next].tick <= t) {
            InputEvent *ev = &s_ev[next++];
            if (ev->port >= 0 && ev->port < NPORTS) {
                InputRaw *r = &held[ev->port];
                r->buttons = ev->buttons;
                r->stick_x = raw_stick(ev->sx);
                r->stick_y = raw_stick(ev->sy);
                r->cstick_x = raw_stick(ev->cx);
                r->cstick_y = raw_stick(ev->cy);
            }
        }
        for (int p = 0; p < NPORTS; p++) if (s_dummy[p]) memset(&held[p], 0, sizeof held[p]);
        memcpy(s_held[t], held, sizeof held);
    }
}

// Match flow from the trace: each port's entrance, and GO.
static void scan_flow(void)
{
    for (long t = 0; t < s_ntrace; t++) {
        for (int p = 0; p < NPORTS; p++) {
            const Json *f = traced_fighter(t, p);
            if (!f) continue;
            if (s_entry[p] < 0 && json_num(json_get(f, "state"), -1) == UST_ENTRY) s_entry[p] = t;
            if (s_go < 0 && json_num(json_get(f, "buttons"), 0) != 0) s_go = t;
        }
    }
}

// --- RNG feed ----------------------------------------------------------------------------------------------
// sead::Random (xorshift128) as app::sv_math::rand steps it (probes/switch NOTES.md "RNG").
static u32 xs128(u32 s[4])
{
    u32 t = s[0] ^ (s[0] << 11);
    s[0] = s[1];
    s[1] = s[2];
    s[2] = s[3];
    s[3] = (s[3] ^ (s[3] >> 19)) ^ (t ^ (t >> 8));
    return s[3];
}

static void scan_rng(void)
{
    const Json *st = s_trace[0] ? json_get(json_get(json_get(s_trace[0], "x"), "ultimate"), "rng_state") : NULL;
    if (!st || st->nkids < 5) return;
    for (int k = 0; k < 4; k++) s_rng0[k] = (u32)json_num(json_at(st, k), 0);
    s_have_rng = true;
    u32 total = 0;
    for (long t = 0; t < s_ntrace; t++) {
        s_draws_before[t] = total;
        const Json *r = s_trace[t] ? json_get(s_trace[t], "rng") : NULL;
        for (int i = 0; r && i < r->nkids; i++) {
            const Json *site = json_get(&r->kids[i], "site");
            if (site && site->type == JSON_STR && !strcmp(site->str, "state0")) total += (u32)json_num(json_get(&r->kids[i], "count"), 0);
        }
    }
    s_nstream = total + 16;
    s_stream = malloc(sizeof *s_stream * s_nstream);
    u32 s[4] = { s_rng0[0], s_rng0[1], s_rng0[2], s_rng0[3] };
    for (u32 i = 0; i < s_nstream; i++) s_stream[i] = xs128(s);
}

static bool oracle_rng(u32 tick, u32 *out)
{
    if (!s_have_rng || tick >= (u32)s_ntrace) return false;
    if ((long)tick != s_rng_tick) { s_rng_tick = tick; s_rng_used = 0; }
    u32 i = s_draws_before[tick] + s_rng_used;
    if (i >= s_nstream) return false;
    s_rng_used++;
    *out = s_stream[i];
    return true;
}

// The traced motion on this tick, as an index into the fighter's wait_anim_table.
static bool oracle_wait_motion(World *w, s32 entity, u32 tick, s32 *out)
{
    const Entity *e = &w->entities[entity];
    const Json *f = traced_fighter((long)tick, e->fighter.port);
    const Json *m = f ? json_get(json_get(json_get(f, "x"), "ultimate"), "motion") : NULL;
    if (!m || m->type != JSON_STR) return false;
    u64 h = strtoull(m->str, NULL, 16);
    const UltChar *c = ult_char(w, e);
    for (u32 i = 0; i < c->nwait; i++)
        if (c->wait_anims[i].kind == h) { *out = (s32)i; return true; }
    return false;
}

// The motion the fighter shows on this tick (the harness feeds the damage motion's re-pick with it: oracle point dmg_motion, claim ult.hit.damage-motion-redraw); the game's nine RNG
// states are not replayed, so the draw is read off the motion it produced.
static bool oracle_damage_motion(World *w, s32 entity, u32 tick, u64 *out)
{
    const Entity *e = &w->entities[entity];
    const Json *f = traced_fighter((long)tick, e->fighter.port);
    const Json *m = f ? json_get(json_get(json_get(f, "x"), "ultimate"), "motion") : NULL;
    if (!m || m->type != JSON_STR) return false;
    *out = strtoull(m->str, NULL, 16);
    return true;
}

// The top KO's mode the trace shows (oracle point dead_mode, claim ult.dead.up-modes): DEAD's first record plays wait (the blast, 0), fall_damage (the star KO, 1) or
// 0xad467865a (the screen KO, 2); the lottery's draws are read off it.
static bool oracle_dead_mode(World *w, s32 entity, u32 tick, s32 *out)
{
    const Json *f = traced_fighter((long)tick, w->entities[entity].fighter.port);
    if (!f || json_num(json_get(f, "state"), 0) != 181) return false;
    const Json *m = json_get(json_get(json_get(f, "x"), "ultimate"), "motion");
    u64 h = m && m->type == JSON_STR ? strtoull(m->str, NULL, 16) : 0;
    *out = h == 0xba547290cull ? 1 : h == 0xad467865aull ? 2 : 0;
    return true;
}

// Whether the victim shows DAMAGE_FLY_ROLL (0x4A) on this tick: the game's tumble-or-roll draw (oracle point dmg_roll, claim ult.hit.fly-roll-draw)
static bool oracle_dmg_roll(World *w, s32 entity, u32 tick, u32 *out)
{
    const Json *f = traced_fighter((long)tick, w->entities[entity].fighter.port);
    if (!f) return false;
    *out = json_num(json_get(f, "state"), 0) == 0x4A ? 1u : 0u;
    return true;
}

// Whether the victim shows SLIP (134) or SLIP_DAMAGE (135) on this tick: the game's trip draw (oracle point dmg_slip, claim ult.hit.slip-draw)
static bool oracle_dmg_slip(World *w, s32 entity, u32 tick, u32 *out)
{
    const Json *f = traced_fighter((long)tick, w->entities[entity].fighter.port);
    if (!f) return false;
    s32 st = (s32)json_num(json_get(f, "state"), 0);
    *out = st == 134 || st == 135 ? 1u : 0u;
    return true;
}

static s32 port_entity(const World *w, int port)
{
    const Entity *act = s_bodies ? player_active_c(w, port) : NULL;   // (a player's active body: the one the probe's trace lists)
    if (act && act->kind == SM_KIND_FIGHTER) return (s32)(act - w->entities);
    for (s32 k = 0; k < w->nentities; k++)
        if (w->entities[k].kind == SM_KIND_FIGHTER && w->entities[k].fighter.port == port) return k;
    return -1;
}

// The first active hitbox of an entity (a clank event names none).
static s8 first_hitbox(const Entity *e)
{
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) return (s8)i;
    return 0;
}

// "hit.contacts" (--feed hits): the tick's traced hit, shield and clank events on one victim.
static bool oracle_contacts(World *w, s32 entity, u32 tick, UltContactFeed *o)
{
    if (tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    memset(o, 0, sizeof *o);
    int vport = w->entities[entity].fighter.port;
    const Json *evs = json_get(s_trace[tick], "events");
    for (int i = 0; evs && i < evs->nkids && o->n < ULT_FEED_CONTACTS; i++) {
        const Json *e = &evs->kids[i];
        const Json *ty = json_get(e, "type");
        if (!ty || ty->type != JSON_STR || (int)json_num(json_get(e, "victim"), -1) != vport) continue;
        if (json_get(e, "attacker_item")) continue;   // a weapon's contact: detected by the sim (weapons aren't fed)
        u8 kind;
        if (!strcmp(ty->str, "hit")) kind = SM_HEV_HIT;
        else if (!strcmp(ty->str, "shield")) kind = SM_HEV_SHIELD;
        else if (!strcmp(ty->str, "clank")) kind = SM_HEV_CLANK;
        else continue;
        s32 ai = port_entity(w, (int)json_num(json_get(e, "attacker"), -1));
        if (ai < 0) continue;
        o->c[o->n].kind = kind;
        o->c[o->n].attacker = (s8)ai;
        if (kind == SM_HEV_CLANK) {
            o->c[o->n].hitbox = json_get(e, "hitbox") ? (s8)json_num(json_get(e, "hitbox"), 0) : first_hitbox(&w->entities[ai]);
            o->c[o->n].other = json_get(e, "victim_hitbox") ? (s8)json_num(json_get(e, "victim_hitbox"), 0)
                                                            : first_hitbox(&w->entities[entity]);
        } else {
            o->c[o->n].hitbox = (s8)json_num(json_get(e, "hitbox"), 0);
            o->c[o->n].other = (s8)json_num(json_get(e, "hurtbox"), -1);
        }
        o->n++;
    }
    return true;
}

// "item.spawn_y": the height the traced weapon made on this tick has (a weapon's spawn spread is the game's random draw; claim ult.sheik.needle-spread).
static bool oracle_item_spawn_y(u32 tick, f32 *out)
{
    if (tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    const Json *now = json_get(s_trace[tick], "items"), *was = tick > 0 && s_trace[tick - 1] ? json_get(s_trace[tick - 1], "items") : NULL;
    for (int i = 0; now && i < now->nkids; i++) {
        double id = json_num(json_get(&now->kids[i], "id"), -1);
        bool old = false;
        for (int j = 0; was && j < was->nkids && !old; j++) old = json_num(json_get(&was->kids[j], "id"), -2) == id;
        if (old) continue;
        const Json *pos = json_get(&now->kids[i], "pos");
        if (!pos || pos->nkids < 2) continue;
        *out = (f32)json_num(json_at(pos, 1), 0);
        return true;
    }
    return false;
}

// "dh.gunman_life": the life the traced Wild Gunman (item kind 286) made on this tick has in its first record (the kind the game drew sets it: ready_minutes_<kind> x 60; claim ult.duckhunt.gunman-kind)
static bool oracle_dh_gunman_life(u32 tick, s32 *out)
{
    if (tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    const Json *now = json_get(s_trace[tick], "items"), *was = tick > 0 && s_trace[tick - 1] ? json_get(s_trace[tick - 1], "items") : NULL;
    for (int i = 0; now && i < now->nkids; i++) {
        if (json_num(json_get(&now->kids[i], "kind"), -1) != 286) continue;
        double id = json_num(json_get(&now->kids[i], "id"), -1);
        bool old = false;
        for (int j = 0; was && j < was->nkids && !old; j++) old = json_num(json_get(&was->kids[j], "id"), -2) == id && json_num(json_get(&was->kids[j], "kind"), -2) == 286;
        if (old) continue;
        *out = (s32)json_num(json_get(&now->kids[i], "lifetime"), 0);
        return true;
    }
    return false;
}

// "dh.gunman_can": 1 when the traced can (item kind 289) starts its hit stop on this tick (the Wild Gunman's shot hit it), 0 when it does not (the shot went for Fox: sp_duckhunt_gunman_far 587
// with the can lying 27 units away as in sp_duckhunt_gunkick 675); false when the trace has no can. The game's choice between the two is not found (claim ult.duckhunt.gunman-can).
static bool oracle_dh_gunman_can(u32 tick, s32 *out)
{
    if (tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    const Json *now = json_get(s_trace[tick], "items"), *was = tick > 0 && s_trace[tick - 1] ? json_get(s_trace[tick - 1], "items") : NULL;
    bool any = false;
    for (int i = 0; now && i < now->nkids; i++) {
        if (json_num(json_get(&now->kids[i], "kind"), -1) != 289) continue;
        any = true;
        double id = json_num(json_get(&now->kids[i], "id"), -1);
        if (json_num(json_get(&now->kids[i], "hitlag"), 0) <= 0) continue;
        bool stopped_before = false;
        for (int j = 0; was && j < was->nkids; j++)
            if (json_num(json_get(&was->kids[j], "id"), -2) == id) stopped_before = json_num(json_get(&was->kids[j], "hitlag"), 0) > 0;
        if (!stopped_before) { *out = 1; return true; }
    }
    if (!any) return false;
    *out = 0;
    return true;
}

// "ball.angle": the flicker angle a charged ball takes on this tick, read off the traced path (claim ult.ball.flicker-draw). The step of the weapon's place is the kinetic step (in.kin) plus
// (cos, sin) x in.mul; the angle is that direction.
static bool oracle_ball_angle(u32 tick, UltBallFeed *io)
{
    tick = io->tick;
    if (tick >= (u32)s_ntrace || !s_trace[tick] || tick == 0 || !s_trace[tick - 1]) return false;
    const Json *now = json_get(s_trace[tick], "items"), *was = json_get(s_trace[tick - 1], "items");
    const Json *a = NULL, *b = NULL;
    for (int i = 0; now && i < now->nkids; i++)
        if (json_num(json_get(&now->kids[i], "id"), -1) == (double)io->id) a = json_get(&now->kids[i], "pos");
    for (int i = 0; was && i < was->nkids; i++)
        if (json_num(json_get(&was->kids[i], "id"), -1) == (double)io->id) b = json_get(&was->kids[i], "pos");
    if (!a || !b || a->nkids < 2 || b->nkids < 2 || fabsf(io->mul) < 1e-6F) return false;
    double dx = json_num(json_at(a, 0), 0) - json_num(json_at(b, 0), 0) - (double)io->kin, dy = json_num(json_at(a, 1), 0) - json_num(json_at(b, 1), 0);
    io->angle = (f32)atan2(dy / (double)io->mul, dx / (double)io->mul);
    return true;
}

// "item.vel": the velocity the traced weapon (by the probe's id) shows on this tick (Razor Leaf's turn and bounce; claim ult.pfushigisou.leaf-turn)
static bool oracle_item_vel(UltIvFeed *io)
{
    u32 tick = io->tick;
    if (tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    const Json *now = json_get(s_trace[tick], "items");
    for (int i = 0; now && i < now->nkids; i++) {
        if (json_num(json_get(&now->kids[i], "id"), -1) != (double)io->id) continue;
        const Json *vel = json_get(&now->kids[i], "vel");
        if (!vel || vel->nkids < 2) return false;
        io->vx = (f32)json_num(json_at(vel, 0), 0);
        io->vy = (f32)json_num(json_at(vel, 1), 0);
        return true;
    }
    return false;
}

// "item.launch": the velocity the traced weapon made on this tick starts with (Buddy's Grenade Egg is thrown at an angle the game draws; claim ult.buddy.bomb-angle).
static bool oracle_item_launch(u32 tick, f32 *out)
{
    if (tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    const Json *now = json_get(s_trace[tick], "items"), *was = tick > 0 && s_trace[tick - 1] ? json_get(s_trace[tick - 1], "items") : NULL;
    for (int i = 0; now && i < now->nkids; i++) {
        double id = json_num(json_get(&now->kids[i], "id"), -1);
        bool old = false;
        for (int j = 0; was && j < was->nkids && !old; j++) old = json_num(json_get(&was->kids[j], "id"), -2) == id;
        if (old) continue;
        const Json *vel = json_get(&now->kids[i], "vel");
        if (!vel || vel->nkids < 2) continue;
        out[0] = (f32)json_num(json_at(vel, 0), 0);
        out[1] = (f32)json_num(json_at(vel, 1), 0);
        return true;
    }
    return false;
}

// "item.spawn": the place and the velocity (x, y, vx, vy, z) the traced weapon made on this tick starts with (the breaths of Bowser, Giga Bowser and Charizard leave a joint the sim does not
// pose to the mouth and at an angle the fighter's native code gives; claim ult.breath.spawn).
static bool oracle_item_spawn(u32 tick, f32 *out)
{
    if (tick >= (u32)s_ntrace || !s_trace[tick]) return false;
    const Json *now = json_get(s_trace[tick], "items"), *was = tick > 0 && s_trace[tick - 1] ? json_get(s_trace[tick - 1], "items") : NULL;
    for (int i = 0; now && i < now->nkids; i++) {
        double id = json_num(json_get(&now->kids[i], "id"), -1);
        bool old = false;
        for (int j = 0; was && j < was->nkids && !old; j++) old = json_num(json_get(&was->kids[j], "id"), -2) == id;
        if (old) continue;
        const Json *pos = json_get(&now->kids[i], "pos"), *vel = json_get(&now->kids[i], "vel");
        if (!pos || pos->nkids < 2 || !vel || vel->nkids < 2) continue;
        out[0] = (f32)json_num(json_at(pos, 0), 0);
        out[1] = (f32)json_num(json_at(pos, 1), 0);
        out[2] = (f32)json_num(json_at(vel, 0), 0);
        out[3] = (f32)json_num(json_at(vel, 1), 0);
        out[4] = pos->nkids > 2 ? (f32)json_num(json_at(pos, 2), 0) : 0.0F;
        return true;
    }
    return false;
}

static bool oracle_get(OracleSource *src, s32 entity, const char *point, u32 tick, void *out, size_t size)
{
    World *w = src->user;
    if (!strcmp(point, "item.spawn") && size == 5 * sizeof(f32)) return oracle_item_spawn(tick, out);
    if (!strcmp(point, "item.spawn_next") && size == 5 * sizeof(f32)) return oracle_item_spawn(tick + 1, out);   // (a weapon made in a fighter update is listed from the next record)
    if (!strcmp(point, "item.vel") && size == sizeof(UltIvFeed)) return oracle_item_vel(out);
    if (!strcmp(point, "dh.gunman_life") && size == sizeof(s32)) return oracle_dh_gunman_life(tick, out);
    if (!strcmp(point, "dh.gunman_can") && size == sizeof(s32)) return oracle_dh_gunman_can(tick, out);
    if (!strcmp(point, "ball.angle") && size == sizeof(UltBallFeed)) return oracle_ball_angle(tick, out);
    if (!strcmp(point, "item.spawn_y") && size == sizeof(f32)) return oracle_item_spawn_y(tick, out);
    if (!strcmp(point, "item.launch") && size == 2 * sizeof(f32)) return oracle_item_launch(tick, out);
    if (!strcmp(point, "hit.contacts")) {
        if (!s_feed_hits || entity < 0 || size != sizeof(UltContactFeed)) return false;
        return oracle_contacts(w, entity, tick, out);
    }
    if (!strcmp(point, "wait_motion") && entity >= 0 && size == sizeof(s32)) return oracle_wait_motion(w, entity, tick, out);
    if (!strcmp(point, "dmg_motion") && entity >= 0 && size == sizeof(u64)) return oracle_damage_motion(w, entity, tick, out);
    if (!strcmp(point, "dmg_slip") && entity >= 0 && size == sizeof(u32)) return oracle_dmg_slip(w, entity, tick, out);
    if (!strcmp(point, "dmg_roll") && entity >= 0 && size == sizeof(u32)) return oracle_dmg_roll(w, entity, tick, out);
    if (!strcmp(point, "dead_mode") && entity >= 0 && size == sizeof(s32)) return oracle_dead_mode(w, entity, tick, out);
    if (!strncmp(point, "rng.", 4) && size == sizeof(u32)) return oracle_rng(tick, out);
    if (entity < 0 || strcmp(point, "collide") || !s_feed_collide || size != sizeof(UltCollOracle)) return false;
    const Json *now = traced_fighter((long)tick, w->entities[entity].fighter.port);
    if (!now) return false;
    UltCollOracle *o = out;
    o->pos = jvec3(json_get(now, "pos"));
    o->ground = json_num(json_get(json_get(json_get(now, "x"), "ultimate"), "situation"), 2) == 0;
    return true;
}

// --- harness hooks ------------------------------------------------------------------------------------------

// --fx-out: the effects the app would start (the house's hits / dust / shield events redirected to Ultimate's adapter, and the fighters'
// effect scripts), played through the shared effects layer with no GPU; the adapter logs each start (ult_vfx_set_life_log).
static UltVfx *s_fx;
static long s_host_tick_off;   // --host-tick-offset N: the effects layer runs on the step's tick + N (its step, the house's derive, the adapter's derive, the display clock), as a host whose own step counter runs ahead of the World's (the app's session, about 30 ticks); the logs must not change
static Vfx s_vfx;
static VfxHouse *s_house;
static FILE *s_fx_file;
// --fx-live (with --fx-out; tools/ult/fxsweep.py): after each tick's effect step, one line of the adapter's live instances (ult_vfx_each_live: name,
// owner, age, end frame, follow) and one of what it draws, per tag of the draw list (vfx_draw.h VfxTag: set, emitter and owner, triangles, model
// ops), with a fixed camera in front of the stage's centre. Presentation checks only: nothing here feeds the sim.
static bool s_fx_live;
static VfxView s_fx_view;
typedef struct { FILE *f; int n; } LiveSink;
static void live_row(void *user, const char *name, s32 ent, u32 age, u32 end, bool follow)
{
    LiveSink *k = user;
    fprintf(k->f, "%s[\"%s\",%d,%u,%u,%d]", k->n++ ? "," : "", name, (int)ent, (unsigned)age, (unsigned)end, follow ? 1 : 0);
}
static const char *tag_word(const char *t, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key);
    out[0] = 0;
    for (const char *p = t; p && *p; ) {
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            p += kl + 1;
            size_t n = strcspn(p, " ");
            if (n >= cap) n = cap - 1;
            memcpy(out, p, n);
            out[n] = 0;
            return out;
        }
        p = strchr(p, ' ');
        if (p) p++;
    }
    return out;
}
static void fx_live_tick(const World *w, long t)
{
    if (!s_fx_live || !s_fx_file) return;
    LiveSink k = { s_fx_file, 0 };
    fprintf(s_fx_file, "{\"t\":%ld,\"op\":\"live\",\"i\":[", t);
    ult_vfx_each_live(s_fx, live_row, &k);
    fprintf(s_fx_file, "]}\n");
    s_vfx.dl.tagging = true;
    const VfxDrawList *dl = vfx_draw(&s_vfx, w, &s_fx_view);
    if (!dl || !dl->ntag) return;
    fprintf(s_fx_file, "{\"t\":%ld,\"op\":\"drawn\",\"d\":[", t);
    for (u32 i = 0; i < dl->ntag; i++) {
        const VfxTag *g = &dl->tag[i];
        u32 nv1 = i + 1 < dl->ntag ? dl->tag[i + 1].nv : dl->nv, nop1 = i + 1 < dl->ntag ? dl->tag[i + 1].nop : dl->nop;
        u32 models = 0;
        for (u32 o = g->nop; o < nop1 && o < dl->nop; o++) models += dl->op[o].kind == VFX_OP_MODEL;
        char set[96], em[64], ent[16];
        tag_word(g->text, "set", set, sizeof set);
        tag_word(g->text, "em", em, sizeof em);
        tag_word(g->text, "ent", ent, sizeof ent);
        fprintf(s_fx_file, "%s[\"%s\",\"%s\",%s,%u,%u]", i ? "," : "", set, em, ent[0] ? ent : "-1", (nv1 - g->nv) / 3, models);
    }
    fprintf(s_fx_file, "]}\n");
}

static void prepare(Sim *s, long t, void *user)
{
    (void)user;
    World *w = &s->world;
    w->tick = (u32)t;
    if (s_fx) vfx_step_begin(&s_vfx, (u64)(t + s_host_tick_off));
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        int p = e->fighter.port;
        UltExt *x = ult_ext(e);
        if (t == s_entry[p]) x->next_status = UST_ENTRY;
        for (int k = 0; k < s_npct; k++)
            if (s_pct[k].port == p && (s_pct[k].tick > 1 ? s_pct[k].tick : 1) == t && (!s_bodies || player_is_active(w, e))) e->fighter.percent = s_pct[k].value, ult_meters_percent_set(w, e);   // (the probe's damage goes to the leader only: sp_popo_far_utilt, Nana stays at 0)
        if (s_bodies && !player_is_active(w, e)) {   // a partner (Nana): the core's follow gives it the leader's input a few ticks late
            x->cpu = false;
            x->input_enabled = !s_dummy[p] && s_go >= 0 && t - 1 - 6 >= s_go;   // (the leader's control, nana_delay = 6 ticks late)
            continue;
        }
        x->cpu = p != 0 && !s_human[p];   // the probe's player 1 is the human port, the others CPUs but a `human <port>`
        // the step writing record t runs on tick t-1's input (see the header); a CPU port's control
        // block is written after the input mapping, so its tick-t input acts in the step writing t
        long lag = x->cpu ? 0 : 1;
        e->input.raw = t - lag >= 0 ? s_held[t - lag][p] : (InputRaw){ 0 };
        x->input_enabled = !s_dummy[p] && s_go >= 0 && t - lag >= s_go;
        // what the record shows: ControlModule as read for tick t
        // (the form a swap woke is the player's second fighter object: its control block is read a tick before the pad's, as a CPU's is not -- the
        // record shows the pad a tick late; claim ult.elight.swap)
        // (a `human <port>` other than port 0 likewise: its status acts on the pad as port 0's does, its record shows the pad a tick late; stock_jack_rebel 218 / 321)
        long ts = (e->fighter.role == SM_BODY_FORM && s_bodies) || (p != 0 && s_human[p]) ? t - 1 : t;
        bool shown = !s_dummy[p] && s_go >= 0 && ts >= s_go;
        if (x->cpu && x->status == UST_STANDBY) continue;   // (its control block holds: ult_game.c controller_update)
        if (ult_brave_pad_held(w, e)) continue;   // (Hero's size change stands him still: the record keeps the pad as the last live tick read it; ult.brave.various-size)
        f32 (*sv)(s16) = x->cpu ? ult_pad_stick_value_cpu : ult_pad_stick_value;
        x->trace_stick[0] = shown ? sv(s_held[ts][p].stick_x) : 0.0F;
        x->trace_stick[1] = shown ? sv(s_held[ts][p].stick_y) : 0.0F;
        bool z_prev = ts > 0 && ts - 1 >= s_go && (s_held[ts - 1][p].buttons & SM_BTN_Z);
        x->trace_buttons = ult_pad_buttons(&s_held[ts][p], z_prev, shown, x->cpu != 0);
        // the C-stick out of its neutral zone (0.55, ult_game.c controller_update) shows as the smash stick for its first 4 ticks, 100 / 120 along its larger axis (the main stick again after: 0 here), and the
        // buttons carry 0xA1 for as long as it is out (mv_cstick_mario: stick 4 ticks, buttons 5)
        if (shown && !x->cpu) {
            f32 cx = ult_pad_stick_value(s_held[ts][p].cstick_x), cy = ult_pad_stick_value(s_held[ts][p].cstick_y);
            if (sm_absf(cx) >= 0.55F || sm_absf(cy) >= 0.55F) {
                int age = 0;   // (the ticks it has been out before this one)
                while (age < 4 && ts - 1 - age >= s_go) {
                    const InputRaw *q = &s_held[ts - 1 - age][p];
                    if (sm_absf(ult_pad_stick_value(q->cstick_x)) < 0.55F && sm_absf(ult_pad_stick_value(q->cstick_y)) < 0.55F) break;
                    age++;
                }
                if (age < 4) {
                    bool side = sm_absf(cx) >= sm_absf(cy);
                    f32 full = 100.0F * (1.0F / 120.0F);
                    x->trace_stick[0] = side ? (cx > 0.0F ? full : -full) : 0.0F;
                    x->trace_stick[1] = side ? 0.0F : (cy > 0.0F ? full : -full);
                } else if (sm_absf(cy) > sm_absf(cx)) {   // (a vertical one held longer reads 45 / 120 in y while out: mv_cstick_hold_mario 704 .. 729, claim ult.input.cstick-hold)
                    f32 tail = 45.0F * (1.0F / 120.0F);
                    x->trace_stick[1] = cy > 0.0F ? tail : -tail;
                }
                x->trace_buttons |= 0xA1u;
            } else {   // (a vertical C-stick only: the sideways one's record has no tail, sp_chrom_nrm_air 457)
                // released inside those 4 ticks: the stick keeps reading 45 / 120 along the axis it had (sp_chrom_nrm_smash 334 / 335: a C-stick up out at 332 and released at 334 shows 0.83333 twice, then 0.375
                // twice, then 0; claim ult.input.cstick-release-tail)
                for (int j = 1; j <= 3 && ts - j >= s_go; j++) {
                    const InputRaw *q = &s_held[ts - j][p];
                    f32 qx = ult_pad_stick_value(q->cstick_x), qy = ult_pad_stick_value(q->cstick_y);
                    if (sm_absf(qx) < 0.55F && sm_absf(qy) < 0.55F) continue;
                    int age = 0;
                    while (age < 4 && ts - j - 1 - age >= s_go) {
                        const InputRaw *r = &s_held[ts - j - 1 - age][p];
                        if (sm_absf(ult_pad_stick_value(r->cstick_x)) < 0.55F && sm_absf(ult_pad_stick_value(r->cstick_y)) < 0.55F) break;
                        age++;
                    }
                    // (and at least the tick it went back and the next, however long it was out: mv_cstick_hold_mario 730 / 731, mv_cstick_mario 1374 / 1375; claim ult.input.cstick-hold)
                    if (age + j < 4 || j <= 2) {
                        bool side = sm_absf(qx) >= sm_absf(qy);
                        f32 tail = 45.0F * (1.0F / 120.0F);
                        if (!side) x->trace_stick[1] = qy > 0.0F ? tail : -tail;
                    }
                    break;
                }
            }
        }
    }
    for (int k = 0; k < s_nplace; k++)
        if (s_place[k].tick + 1 == t) sim_place_fighter(s, s_place[k].port, s_place[k].x, s_place[k].y, s_place[k].facing);
}

static void rewind_feed(Sim *s, long t, void *user)
{
    (void)s, (void)t, (void)user;
    s_rng_tick = -1;
    s_rng_used = 0;
}


// --census FILE (PB-U-MODELS, tools/ult/ultmodelcensus.py): one JSON line per weapon the sim makes (its kind, agent name, owner and the draw path the
// presentation layer would take: ult_vfx_models.h), per visibility pick a script makes, and per fighter its visibility sets. Presentation data only;
// the sim's state is never touched.
static FILE *s_census;
static long s_census_t;

static const char *census_chr(const World *w, const Entity *e)
{
    const CharData *cd = e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_ARTICLE ? world_char(w, e->fighter.chr) : NULL;
    return cd && cd->name ? cd->name : "?";
}

static void census_vis(const World *w, const Entity *e, u64 set, u64 option, int found)
{
    if (s_census)
        fprintf(s_census, "{\"ev\":\"vis\",\"t\":%ld,\"f\":\"%s\",\"set\":\"0x%llx\",\"opt\":\"0x%llx\",\"found\":%d}\n", s_census_t, census_chr(w, e),
                (unsigned long long)set, (unsigned long long)option, found);
}

static void census_gen(const World *w, const Entity *owner, s32 id, const Entity *made)
{
    const UltChar *kd = ult_kirby_donor(w, owner);
    const char *own = kd ? kd->base.name : census_chr(w, owner);
    char prefix[64], name[40] = "?", lo[40], up[32];
    size_t u = 0;
    for (; own[u] && u + 1 < sizeof up; u++) up[u] = own[u] >= 'a' && own[u] <= 'z' ? (char)(own[u] - 32) : own[u];
    up[u] = 0;
    snprintf(prefix, sizeof prefix, "FIGHTER_%s_GENERATE_ARTICLE_", up);
    const char *cn = ult_lua_cname(prefix, (u32)id);
    if (cn) snprintf(name, sizeof name, "%s", cn + strlen(prefix));
    size_t j = 0;
    for (; name[j]; j++) lo[j] = name[j] >= 'A' && name[j] <= 'Z' ? (char)(name[j] + 32) : name[j];
    lo[j] = 0;
    const char *skip = made || !cn ? "" : ult_wmodel_script_skip(own, lo);
    fprintf(s_census, "{\"ev\":\"gen\",\"t\":%ld,\"f\":\"%s\",\"donor\":\"%s\",\"id\":%d,\"name\":\"%s\",\"made\":%d,\"kind\":%d,\"skip\":\"%s\"}\n", s_census_t,
            census_chr(w, owner), kd ? kd->base.name : "", (int)id, lo, made ? 1 : 0, made ? (int)made->art.kind : -1, skip ? skip : "");
}

static void census_tick(const World *w, long t)
{
    static u32 seen[SM_MAX_ENTITIES];
    s_census_t = t;
    if (!s_census) return;
    if (t == 0) {   // (every weapon kind the sim has a def for, with the agent rule's folder)
        fprintf(s_census, "{\"ev\":\"kinds\",\"k\":[");
        for (s32 kk = 0, n = 0; kk < 2048; kk++) {
            const s32 k = kk < 1024 ? kk : 0x20000 + (kk - 1024);
            const char *ag = ult_article_kind_agent(k);
            char ow[32] = "";
            const char *af = ag ? ult_wmodel_agent_model(k, ow, sizeof ow) : NULL;
            if (ag) fprintf(s_census, "%s[%d,\"%s\",\"%s\"]", n++ ? "," : "", k, ag, af ? af : "");
        }
        fprintf(s_census, "]}\n");
    }
    if (t == 0)
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            const UltChar *c = e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE ? ult_char(w, e) : NULL;
            if (!c) continue;
            fprintf(s_census, "{\"ev\":\"visdef\",\"f\":\"%s\",\"sets\":[", census_chr(w, e));
            for (u32 k = 0; k < c->nvis; k++) {
                fprintf(s_census, "%s{\"set\":\"0x%llx\",\"reset\":%u,\"opts\":[", k ? "," : "", (unsigned long long)c->vis_set[k], c->vis_reset[k]);
                for (u32 o = 0; o < c->vis_nopt[k]; o++) {
                    fprintf(s_census, "%s{\"opt\":\"0x%llx\",\"nodes\":[", o ? "," : "", (unsigned long long)c->vis_opt[k][o]);
                    for (u32 q = 0; q < c->vis_n[k][o]; q++) fprintf(s_census, "%s\"0x%llx\"", q ? "," : "", (unsigned long long)c->vis_node[c->vis_first[k][o] + q]);
                    fprintf(s_census, "]}");
                }
                fprintf(s_census, "]}");
            }
            fprintf(s_census, "]}\n");
        }
    for (s32 i = 0; i < w->nentities; i++) {   // (the script articles the presentation would draw: ult_wmodel_script_articles)
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE || !ult_char(w, e)) continue;
        UltWmodelScript sa[4];
        const u32 n = ult_wmodel_script_articles(w, e, census_chr(w, e), sa);
        static char done[64][40];
        static u32 ndone;
        for (u32 k = 0; k < n; k++) {
            char key[80];
            snprintf(key, sizeof key, "%s/%s", census_chr(w, e), sa[k].article);
            bool have = false;
            for (u32 d = 0; d < ndone && !have; d++) have = !strcmp(done[d], key);
            if (have || ndone >= 64 || strlen(key) >= 40) continue;
            memcpy(done[ndone++], key, strlen(key) + 1);
            fprintf(s_census, "{\"ev\":\"script\",\"t\":%ld,\"f\":\"%s\",\"article\":\"%s\",\"linked\":%d}\n", t, census_chr(w, e), sa[k].article, sa[k].linked ? 1 : 0);
        }
    }
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE) {
            seen[i] = 0;
            continue;
        }
        if (seen[i] == e->link.serial + 1) continue;
        seen[i] = e->link.serial + 1;
        const UltArticle *a = ult_cart(e);
        const char *ag = ult_article_kind_agent(e->art.kind);
        char aown[32] = "";
        const char *am = ult_wmodel_agent_model(e->art.kind, aown, sizeof aown);
        const char *tm = ult_wmodel_model(census_chr(w, e), e->art.kind);
        UltWmodelWorn worn;
        fprintf(s_census,
                "{\"ev\":\"art\",\"t\":%ld,\"kind\":%d,\"agent\":\"%s\",\"owner\":\"%s\",\"table\":\"%s\",\"table_owner\":\"%s\",\"agent_folder\":\"%s\",\"agent_owner\":\"%s\","
                "\"worn\":%d,\"arrow_held\":%d,\"visible\":%d,\"motion\":\"0x%llx\"}\n",
                t, (int)e->art.kind, ag ? ag : "", census_chr(w, e), tm ? tm : "", tm && ult_wmodel_model_owner(e->art.kind) ? ult_wmodel_model_owner(e->art.kind) : "", am ? am : "", aown,
                ult_wmodel_worn_now(e, &worn) ? 1 : 0, ult_wmodel_arrow_held(e) ? 1 : 0, a->visible, (unsigned long long)a->motion);
    }
}

static void write_tick(const Sim *s, long t, FILE *out, void *user)
{
    (void)user;
    const World *w = &s->world;
    census_tick(w, t);
    if (s_fx) {
        const u64 ht = (u64)(t + s_host_tick_off);   // (the host's clock: the app's session tick)
        if (s_house) vfx_house_derive(s_house, &s_vfx, w, ht);
        ult_vfx_derive(s_fx, &s_vfx, w, ht);
        vfx_step_end(&s_vfx, ht);
        vfx_frame(&s_vfx, ht + 1, ht, w);
        fx_live_tick(w, t);
        // the whole-model visibility (VisibilityModule::set_whole: UltExt.vis_off) as rows "hide" / "show" when it changes (claim ult.model.visibility-whole)
        static u8 shown_off[SM_MAX_ENTITIES];
        for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
            const Entity *e = &w->entities[i];
            u8 off = e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE ? ult_cext(e)->vis_off : 0;
            if (off != shown_off[i] && s_fx_file) fprintf(s_fx_file, "{\"t\":%ld,\"ent\":%d,\"op\":\"%s\",\"src\":\"visibility\",\"name\":\"\"}\n", t, i, off ? "hide" : "show");
            shown_off[i] = off;
        }
    }
    fprintf(out, "{\"tick\":%ld,\"game\":\"ultimate\",\"fighters\":[", t);
    int n = 0;
    if (s_bodies) {   // one fighter per player, in port order: the player's active body (a form that took its place)
        for (int p = 0; p < NPORTS; p++) {
            s32 i = port_entity(w, p);
            if (i < 0) continue;
            if (n++) fputc(',', out);
            entity_game(w, &w->entities[i])->trace_fighter(w, &w->entities[i], out);
        }
        for (s32 i = 0; i < w->nentities; i++) {   // the partners (Nana) follow the players' own, as the probe lists the second fighter objects
            const Entity *p = &w->entities[i];
            if (p->kind != SM_KIND_FIGHTER || p->fighter.role != SM_BODY_PARTNER) continue;
            if (n++) fputc(',', out);
            entity_game(w, p)->trace_fighter(w, p, out);
        }
    } else {
        for (s32 i = 0; i < w->nentities; i++) {
            if (w->entities[i].kind != SM_KIND_FIGHTER) continue;
            if (n++) fputc(',', out);
            entity_game(w, &w->entities[i])->trace_fighter(w, &w->entities[i], out);
        }
    }
    fputs("]", out);
    if (t == 0) {
        char b[32];
        fprintf(out, ",\"x\":{\"ultimate\":{\"one_on_one_ratio\":%s}}", ult_f32s(ult_damage_taken_mul(w), b, sizeof b));
    }
    ult_trace_items(w, out);
    if (ult_trace_hit_fields) ult_trace_events(w, out);
    fputs("}\n", out);
}

// --- --sfx-out / --wav-out --------------------------------------------------------------------------------
// --sfx-out writes the sound events the sim emitted (ult_sound.h), one JSON line each, labels resolved as
// the app resolves them (ult_audio.c: the bank entry's name; a sequence's pick). --wav-out renders them
// through Ultimate's sound (ult_audio.c) and the shared mixer into a WAV, offline (each event final at
// once: a plain run has no rollback), with the stage's song, and prints the mix's statistics.

#define MAX_SFX 32768
typedef struct SfxRec { long tick; s32 port; SimEvent ev; AuCauseRaw why; } SfxRec;
static SfxRec s_sfx[MAX_SFX];
static int s_nsfx;
static Sim *s_sfx_sim;

static void fx_emit(void *user, const SimEvent *ev)
{
    (void)user;
    vfx_event(&s_vfx, ev);
}

static void sfx_emit(void *user, const SimEvent *ev)
{
    (void)user;
    if (s_fx) vfx_event(&s_vfx, ev);   // (with --fx-out too: the status code's effect requests go both ways; PB-E-SHZ, they were lost when both logs were asked for)
    if (ev->kind < ULT_EV_SE || ev->kind > ULT_EV_HIT_SE) return;
    long t = (long)(s32)ev->tick;
    for (int i = s_nsfx - 1; i >= 0 && s_sfx[i].tick >= t; i--)
        if (s_sfx[i].tick == t && s_sfx[i].ev.entity == ev->entity && s_sfx[i].ev.seq == ev->seq) {
            s_sfx[i].ev = *ev;   // a resim's re-emission
            au_cause_from_world(&s_sfx_sim->world, ev, &s_sfx[i].why);
            return;
        }
    if (s_nsfx == MAX_SFX) return;
    const World *w = &s_sfx_sim->world;
    s32 port = ev->entity >= 0 && ev->entity < w->nentities && w->entities[ev->entity].kind == SM_KIND_FIGHTER
                   ? w->entities[ev->entity].fighter.port : -1;
    s_sfx[s_nsfx++] = (SfxRec){ t, port, *ev, { 0 } };
    au_cause_from_world(&s_sfx_sim->world, ev, &s_sfx[s_nsfx - 1].why);   // (what started it, for the sounds\' labels: au_label.h)
}

static int cmp_sfx(const void *a, const void *b)
{
    const SfxRec *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    if (x->ev.entity != y->ev.entity) return x->ev.entity < y->ev.entity ? -1 : 1;
    return x->ev.seq < y->ev.seq ? -1 : x->ev.seq > y->ev.seq;
}

static void sfx_setup(AuSetup *st)
{
    memset(st, 0, sizeof *st);
    st->music = !getenv("ULT_WAV_NO_MUSIC");   // ($ULT_WAV_NO_MUSIC: the sounds alone, to read their envelope)
    st->stage = 0;
    st->stage_name = !strcmp(s_stage, "end") ? "fd" : s_stage;
    for (int p = 0; p < NPORTS; p++)
        for (int k = 0; s_name[p][0] && k < ULT_NKINDS; k++)
            if (!strcmp(kUltKindNames[k], s_name[p]) && st->nfighters < AU_SETUP_FIGHTERS) {
                st->fighter_kinds[st->nfighters++] = k;
                break;
            }
}

static FxInst sfx_inst(const SfxRec *r)
{
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = fi.confirmed = fi.final = 1;
    fi.tick = (u64)(r->tick + 1);
    fi.ev = r->ev;
    return fi;
}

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
    sfx_setup(&st);
    static AuMixer mix;
    au_mix_init(&mix);
    UltAudio *ua = ult_audio_create(&mix, &st);
    if (!ua) die("no Ultimate sound data");
    AuGame g = ult_audio_game(ua);
    qsort(s_sfx, (size_t)s_nsfx, sizeof *s_sfx, cmp_sfx);
    const u32 per = AU_RATE / 60;
    u32 total = (u32)(ticks + 1) * per;
    f32 *out = calloc((size_t)total * 2, sizeof(f32));
    int k = 0;
    for (long t = -1; t < ticks; t++) {
        for (; k < s_nsfx && s_sfx[k].tick <= t; k++) {
            if (!g.want(g.self, &s_sfx[k].ev)) continue;
            FxInst fi = sfx_inst(&s_sfx[k]);
            s_label_cur = &s_sfx[k];
            g.spawn(g.self, &fi);
            g.final(g.self, &fi);
        }
        au_mix_render(&mix, out + 2 * (size_t)(t + 1) * per, per);
    }
    if (!au_wav_write_f32(path, out, total, 2, AU_RATE)) die("cannot write --wav-out");
    // the mix's statistics: RMS per second, the peak, the safety stage's counters
    f32 peak = 0.0F;
    fprintf(stderr, "ultimatesim: %s: song \"%s\", rms/s:", path, ult_audio_song(ua));
    for (u32 s0 = 0; s0 < total; s0 += AU_RATE) {
        f64 e = 0;
        u32 s1 = s0 + AU_RATE < total ? s0 + AU_RATE : total;
        for (u32 i = 2 * s0; i < 2 * s1; i++) {
            e += (f64)out[i] * out[i];
            f32 v = out[i] < 0.0F ? -out[i] : out[i];
            if (v > peak) peak = v;
        }
        fprintf(stderr, " %.4f", s1 > s0 ? sqrt(e / (2.0 * (s1 - s0))) : 0.0);
    }
    fprintf(stderr, "\nultimatesim: peak %.4f, voices started %u stolen %u refused %u, faults %u, trips %u, limited frames %llu\n",
            peak, mix.started, mix.stolen, mix.refused, mix.faults, mix.trips, (unsigned long long)mix.limited_frames);
    free(out);
    ult_audio_live_loops(ua, stderr);   // (a loop still playing at the end: a missing stop, or an owner still in its status)
    ult_audio_destroy(ua);
}

static void write_sfx(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) die("cannot open --sfx-out");
    AuSetup st;
    sfx_setup(&st);
    static AuMixer mix;
    au_mix_init(&mix);
    st.music = false;
    UltAudio *ua = ult_audio_create(&mix, &st);
    qsort(s_sfx, (size_t)s_nsfx, sizeof *s_sfx, cmp_sfx);
    // research: ULTSIM_NAMES=0xHASH,0xHASH,... prints the bank entry names of labels the game played (tools/ult_sndcmp.py)
    if (getenv("ULTSIM_NAMES") && ua) {
        for (const char *q = getenv("ULTSIM_NAMES"); *q;) {
            u64 h = strtoull(q, NULL, 16);
            const char *nm = "";
            const AuPcm *p = ult_audio_label(ua, h, &nm);
            for (int k = 0; !p && k < st.nfighters; k++) p = ult_audio_label_for(ua, h, st.fighter_kinds[k], 0, &nm, &(const char *){ "" });
            fprintf(stderr, "ULTNAME %#012llx %s\n", (unsigned long long)h, p ? nm : "-");
            q += strcspn(q, ",");
            if (*q) q++;
        }
    }
    u32 counts[4] = { 0 };
    for (int i = 0; i < s_nsfx; i++) {
        const SfxRec *r = &s_sfx[i];
        const u32 *a = r->ev.args;
        counts[r->ev.kind - ULT_EV_SE]++;
        fprintf(f, "{\"tick\":%ld,\"port\":%d,\"entity\":%d", r->tick, r->port, r->ev.entity);
        if (r->ev.kind == ULT_EV_SE) {
            u64 h = (u64)(a[USE_LABEL_HI] & 0xFF) << 32 | a[USE_LABEL];
            FxInst fi = sfx_inst(r);
            bool seq = false;
            u64 pick = ult_audio_seq_pick(ua, h, ult_audio_event_roll(&fi), &seq);
            const char *nm = "";
            const AuPcm *p = pick ? ult_audio_label(ua, pick, &nm) : NULL;
            fprintf(f, ",\"type\":\"play\",\"label\":\"0x%010llx\",\"flags\":%u", (unsigned long long)h, a[USE_FLAGS]);
            if (seq) fprintf(f, ",\"pick\":\"0x%010llx\"", (unsigned long long)pick);
            fprintf(f, ",\"name\":\"%s\",\"frames\":%u}\n", nm, p ? p->frames : 0);
        } else if (r->ev.kind == ULT_EV_SE_STOP) {
            fprintf(f, ",\"type\":\"stop\",\"label\":\"0x%010llx\",\"flags\":%u}\n",
                    (unsigned long long)((u64)(a[1] & 0xFF) << 32 | a[0]), a[2]);
        } else if (r->ev.kind == ULT_EV_SE_INHIBIT) {
            fprintf(f, ",\"type\":\"inhibit\",\"label\":\"0x%010llx\",\"frames\":%u}\n",
                    (unsigned long long)((u64)(a[1] & 0xFF) << 32 | a[0]), a[2]);
        } else {
            const char *nm = "";
            const u64 hl = ult_audio_hit_pick(ua, a[0], a[1]);   // (the label as the game logs it: the entry's name can differ, se_inkling_hit's is se_inkling_hit_hit)
            ult_audio_label(ua, hl, &nm);
            fprintf(f, ",\"type\":\"hit\",\"attr\":%u,\"level\":%u,\"attacker\":%d,\"label\":\"0x%010llx\",\"name\":\"%s\"}\n", a[0], a[1], (s32)a[2], (unsigned long long)hl, nm);
        }
    }
    fprintf(stderr, "ultimatesim: %d sound events: %u play, %u stop, %u inhibit, %u hit\n", s_nsfx, counts[0], counts[1],
            counts[2], counts[3]);
    ult_audio_destroy(ua);
    fclose(f);
}

int main(int argc, char **argv)
{
    // --cache / --labels default under the import cache's root (sm_cache.h; --cache-dir moves it).
    const char *arc = getenv("ULT_ARC"), *cache = NULL, *labels = NULL;
    const char *inputs = NULL, *trace = NULL, *outp = NULL, *sfx_out = NULL, *wav_out = NULL, *fx_out = NULL;
    long ticks = 0;
    bool lua_stats = false;
    HarnessOpts ho = { 0 };
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--arc") && i + 1 < argc) arc = argv[++i];
        else if (!strcmp(argv[i], "--cache") && i + 1 < argc) cache = argv[++i];
        else if (!strcmp(argv[i], "--labels") && i + 1 < argc) labels = argv[++i];
        else if (!strcmp(argv[i], "--inputs") && i + 1 < argc) inputs = argv[++i];
        else if (!strcmp(argv[i], "--trace") && i + 1 < argc) trace = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) outp = argv[++i];
        else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) ticks = atol(argv[++i]);
        else if (!strcmp(argv[i], "--sfx-out") && i + 1 < argc) sfx_out = argv[++i];
        else if (!strcmp(argv[i], "--wav-out") && i + 1 < argc) wav_out = argv[++i];
        else if (!strcmp(argv[i], "--fx-out") && i + 1 < argc) fx_out = argv[++i];
        else if (!strcmp(argv[i], "--fx-live")) s_fx_live = true;
        else if (!strcmp(argv[i], "--host-tick-offset") && i + 1 < argc) s_host_tick_off = atol(argv[++i]);
        else if (!strcmp(argv[i], "--census") && i + 1 < argc) {
            s_census = fopen(argv[++i], "w");
            if (!s_census) die("--census: cannot open the output");
            ult_vis_census_fn = census_vis;
            ult_article_census_fn = census_gen;
        }
        else if (!strcmp(argv[i], "--lua2cpp-trace") && i + 1 < argc) {   // the interpreted status code's native calls (ULT_LUA)
            FILE *lt = fopen(argv[++i], "w");
            if (!lt) die("cannot open the lua2cpp trace");
            ult_lua_set_trace(lt);
        }
        else if (!strcmp(argv[i], "--lua2cpp-stats")) lua_stats = true, ult_lua_stats_enable(true);
        else if (!strcmp(argv[i], "--feed") && i + 1 < argc) {
            i++;
            if (!strcmp(argv[i], "collide")) s_feed_collide = true;
            else if (!strcmp(argv[i], "hits")) s_feed_hits = true;
        }
        else if (harness_arg(&ho, argc, argv, &i)) continue;
        else die("usage: ultimatesim [--arc data.arc] [--cache DIR] [--labels DIR] --inputs SCRIPT --trace EXPECTED "
                 "[--feed collide|hits] [--out OUT] [--ticks N] [--sfx-out FILE] [--wav-out FILE] [--fx-out FILE [--host-tick-offset N] [--fx-live]] [--census FILE] " HARNESS_USAGE);
    }
    if (!cache) cache = sm_cache_default_dir(0, "ultimate/arc");
    if (!labels) labels = sm_cache_default_dir(1, "ultimate/labels");
    if (!inputs || !trace) die("--inputs and --trace are required");
    char err[256];
    if (ult_open(arc, cache, labels, err, sizeof err)) die(err);
    load_script(inputs);
    load_trace(trace);
    if (!s_ntrace) die("empty trace");
    // hit fields in the output when the expected trace has them (the hits probe's records)
    for (long t = 0; t < s_ntrace && !ult_trace_hit_fields; t++)
        for (int p = 0; p < NPORTS && !ult_trace_hit_fields; p++) {
            const Json *f = traced_fighter(t, p);
            if (f && json_get(f, "body")) ult_trace_hit_fields = true;
        }
    if (!ticks || ticks > s_ntrace) ticks = s_ntrace;
    calibrate();
    build_inputs(ticks);
    scan_flow();
    scan_rng();

    MatchAssets *assets = malloc(sizeof *assets);
    match_assets_init(assets);
    if (ult_match_begin(assets, err, sizeof err)) die(err);
    s32 nfighters = 0;
    for (int port = 0; port < NPORTS; port++) {
        if (!s_name[port][0]) continue;
        s32 id = -1;
        for (int q = 0; q < port; q++)
            if (s_name[q][0] && !strcmp(s_name[q], s_name[port])) id = (s32)s_chr[q];
        if (id < 0) id = ult_match_add_char(assets, s_name[port]);
        if (id < 0) die("fighter could not be loaded");
        s_chr[port] = (CharId)id;
        nfighters++;
    }
    // the other bodies of the players (`bodies`): Nana, the other form of Pyra / Mythra, ... (ult_bodies), loaded like the fighters
    for (int port = 0; s_bodies && port < NPORTS; port++) {
        if (!s_name[port][0]) continue;
        s32 kind = ult_kind_from_name(s_name[port]);
        s_nbody[port] = kind < 0 ? 0 : ult_bodies(kind, s_body_spec[port], SM_PLAYER_BODIES - 1);
        for (u32 k = 0; k < s_nbody[port]; k++) {
            const char *bn = ult_kind_name(s_body_spec[port][k].kind);
            s32 id = -1;
            for (int q = 0; q < NPORTS && id < 0; q++) {   // (a character loaded already: a fighter of the match, or an earlier body)
                if (s_name[q][0] && bn && !strcmp(s_name[q], bn)) id = (s32)s_chr[q];
                for (u32 j = 0; q < port + 1 && j < s_nbody[q] && id < 0 && (q < port || j < k); j++)
                    if (bn && ult_kind_name(s_body_spec[q][j].kind) && !strcmp(ult_kind_name(s_body_spec[q][j].kind), bn)) id = (s32)s_body_chr[q][j];
            }
            if (id < 0 && bn) id = ult_match_add_char(assets, bn);
            if (id < 0) die("a body's fighter could not be loaded");
            s_body_chr[port][k] = (CharId)id;
            nfighters++;
        }
    }
    if (ult_match_set_stage(assets, !strcmp(s_stage, "end") ? "fd" : s_stage, err, sizeof err)) die(err);
    ult_match_end(assets);

    static Sim sim;
    sim_init(&sim, assets, 0, nfighters + ULT_ARTICLE_SLOTS);
    if (s_stocks > 0) sim_rules_enable(&sim, s_stocks);   // (the stock rules: the stocks, the last stock's end, the standing: ult_meters.c)
    World *w = &sim.world;
    OracleSource src = { oracle_get, w };
    sim.oracle = &src;
    for (int port = 0; port < NPORTS; port++) {
        if (!s_name[port][0]) continue;
        const Json *f0 = traced_fighter(0, port);
        if (!f0) die("a scripted fighter is missing from the trace's first record");
        Vec3 pos = jvec3(json_get(f0, "pos"));
        s32 facing = json_num(json_get(f0, "facing"), 1) < 0 ? -1 : 1;
        Entity *fe = ult_spawn_demo(w, s_chr[port], port, pos, facing);
        if (!fe) die("fighter not supported");
        if (s_bodies || s_nplace) player_add_body(w, fe, SM_BODY_LEADER);   // (sim_place_fighter places a player's active body)
    }
    // the players' other bodies, after every player's first (the lua's view of the other fighters is by entity index): a partner begins as its
    // leader does (DEMO, then ENTRY when the leader's entrance shows), a form waits dormant
    for (int port = 0; s_bodies && port < NPORTS; port++)
        for (u32 k = 0; k < s_nbody[port]; k++) {
            Entity *b = sim_add_body(&sim, port, s_body_chr[port][k], (SmBodyRole)s_body_spec[port][k].role);
            if (!b) die("a body could not be spawned");
            if (b->kind == SM_KIND_FIGHTER) {   // (spawned as the leader is: where it stands, with no status, then DEMO)
                const Entity *lead = player_body_c(w, port, 0);
                b->posture.pos = b->posture.pos_prev = lead->posture.pos;
                ult_fighter_reinit(w, b);
                ult_make_demo(w, b);
            }
        }
    // the match's rules as it starts: the fighters in play and the script's item setting
    ult_set_items_on(w, s_items_on);
    ult_match_rules_start(w);

    FILE *out = outp ? fopen(outp, "w") : stdout;
    if (!out) die("cannot open output");
    if (fx_out) {
        UltVfxSetup vs;
        memset(&vs, 0, sizeof vs);
        for (int port = 0; port < NPORTS && vs.nfighters < 8; port++)
            if (s_name[port][0]) vs.fighters[vs.nfighters++] = s_name[port];
        VfxGpu gpu;
        memset(&gpu, 0, sizeof gpu);
        s_fx = ult_vfx_create(&vs, &gpu);
        s_fx_file = fopen(fx_out, "w");
        if (!s_fx || !s_fx_file) die("--fx-out: the effect packages or the output could not be opened");
        ult_vfx_set_life_log(s_fx, s_fx_file);
        if (s_fx_live) ult_vfx_set_count_models(s_fx, true);   // (the effect models' ops counted in the headless list: never drawn)
        if (s_fx_live) {   // (a camera in front of the stage's centre with a 30-degree field, as the fuzzer's: tools/fuzz/fuzz_vfx.c make_view)
            const f32 cy = 20.0F, dist = 260.0F, n = dist * 0.01F, fr = dist * 20.0F, tn = 0.2679F, asp = 16.0F / 9.0F;
            const f32 view[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -cy, -dist, 1 };
            const f32 proj[16] = { 1.0F / (tn * asp), 0, 0, 0, 0, 1.0F / tn, 0, 0, 0, 0, -(fr + n) / (fr - n), -1, 0, 0, -2.0F * fr * n / (fr - n), 0 };
            vfx_view_from_gl(&s_fx_view, view, proj, 1280, 720);
        }
        vfx_init(&s_vfx);
        vfx_bind_world(&s_vfx, w);
        VfxHouseSetup hs;
        memset(&hs, 0, sizeof hs);
        hs.games = 1u << SM_GAME_ULTIMATE;
        ult_vfx_house_setup(&hs);
        s_house = vfx_house_create(&hs, &gpu);
        VfxGame hg = vfx_house_game(s_house);
        vfx_set_game(&s_vfx, VFX_HOUSE_GAME, &hg);
        VfxGame ug = ult_vfx_game(s_fx);
        vfx_set_game(&s_vfx, SM_GAME_ULTIMATE, &ug);
    }
    if (sfx_out || wav_out) {
        s_sfx_sim = &sim;
        sim.events = (SimEventSink){ sfx_emit, NULL };
    } else if (s_fx) {
        sim.events = (SimEventSink){ fx_emit, NULL };
    }
    HarnessHooks hooks = { prepare, rewind_feed, write_tick, NULL };
    int rc = harness_run(&sim, &hooks, &ho, ticks, out);
    if (out != stdout) fclose(out);
    if (s_fx_file) fclose(s_fx_file);
    if (wav_out) write_wav(wav_out, ticks);
    if (sfx_out) write_sfx(sfx_out);
    if (s_census) fclose(s_census);
    if (lua_stats) {
        ult_lua_stats_print(stderr, ticks);
        ult_lua_report_natives(stderr);
    }
    return rc;
}
