// sm4shsim — run Smash 4 fighters on the core from a probe input script and write a trace in the
// Cemu probe's format (probes/cemu, probes/TRACE.md), for comparison with tools/tracediff.py.
//
//   sm4shsim [--img IMG] --inputs SCRIPT --trace EXPECTED.jsonl [--feed collide] [--out OUT]
//            [--ticks N] [--sfx-out SFX.jsonl [--sfx-names ID,..]] [--wav-out MIX.wav [--wav-no-music]] [harness options, sm_harness.h]
//            (the sm4shsim_fx build also: --fx-out FILE, the weapons' effect census; --fx-sweep FILE, the FX sweep's effect log;
//            --entry-weapons: the entrance's weapons made as the app's entrance makes them, for an entrance's effects and sounds)
//
// IMG is the game image (default $SM4SH_IMG, else the developer's default image in main:
// the 1.1.7 .wua, DESIGN §6). The expected trace (from probes/cemu) supplies what the engine doesn't
// simulate:
//   - the match flow: the probe traces from tick 4 (its first counted battle frame); each fighter
//     exists from then, created (status 0xFF) at the traced position and facing, enters on the tick
//     the trace shows it (status 0x14F; the entrance motion's length is read off the trace, since
//     its animation isn't in main.pac), and plays from there; the input source carries the tap-jump
//     bit (0x8000) from the first tick the trace shows it;
//   - the idle-motion choice (oracle point wait_motion): the motion the trace shows on the tick the
//     fighter's idle motion ended (the draw is native; claim sm4sh.rng.wait-motion);
//   - with --feed collide, each tick's collision result (ARCHITECTURE §5.1 oracle feeding);
//   - with --feed hits, each tick's hit contacts (the traced hit, shield and clank events), so the hit
//     rules can be checked apart from detection.
// Timing (claim sm4sh.probe.tick-timing): record t is the state after tick t's step, which read
// tick t's input; its stick and buttons are tick t's.
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_label.h"
#include "au_wav.h"
#include "sm_harness.h"
#include "sm_json.h"
#include "sm_mii.h"
#include "sm_player.h"
#include "sm_sim.h"
#include "sm4sh_audio.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_msc.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"
#ifdef SM4SHSIM_FX
#include "sm4sh_vfx.h"
#endif

#define MAX_TICKS 20000
#define MAX_EVENTS 4096
#define NPORTS 4

typedef struct { long tick; int port; u32 buttons; f32 sx, sy, cx, cy; } InputEvent;

static Json *s_trace[MAX_TICKS];
#define SM4SH_SIM_WEAPON_SLOTS 8
static long s_ntrace, s_first = -1;
static InputEvent s_ev[MAX_EVENTS];
static int s_nev;
static char s_name[NPORTS][32];
static char s_stage[32] = "end";
static bool s_dummy[NPORTS];
static u8 s_loadout[NPORTS];   // `loadout PORT DIGITS`: a Mii's specials (sm_mii.h; 0 the default 1111)
static bool s_percent_port[NPORTS];     // the script sets this port's percent ("percent" lines)
static bool s_meter_port[NPORTS];       // ... and its meter ("meter" lines: instance float 0x2F, sm4sh_meters.c)
static bool s_feed_collide, s_feed_hits;
static InputRaw s_held[MAX_TICKS][NPORTS];
static long s_entry[NPORTS] = { -1, -1, -1, -1 };
static f32 s_entry_end[NPORTS];
static long s_flick_bit[NPORTS] = { -1, -1, -1, -1 };
static CharId s_chr[NPORTS];

static bool s_bodies;   // `#! bodies`: a player's other bodies are in play (Rosalina's Luma); the probe's trace lists one fighter per player and the Luma as an item
static int s_stocks;   // `stocks N`: a stock match (the Cemu probe's stock rule, probes/cemu/ADDRESSES.md "Stock matches"); 0: the timed match, no rules

static void die(const char *msg) { fprintf(stderr, "sm4shsim: %s\n", msg); exit(1); }

static u32 parse_buttons(const char *s)
{
    u32 b = 0;
    if (!strcmp(s, "-")) return 0;
    for (; *s; s++) switch (*s) {
        case 'A': b |= SM_BTN_A; break; case 'B': b |= SM_BTN_B; break; case 'X': b |= SM_BTN_X; break;
        case 'Y': b |= SM_BTN_Y; break; case 'Z': b |= SM_BTN_Z; break; case 'R': b |= SM_BTN_R; break;
        case 'L': b |= SM_BTN_L; break; case 'S': b |= SM_BTN_START; break;
        case 'u': b |= SM_BTN_DU; break; case 'd': b |= SM_BTN_DD; break;
        case 'l': b |= SM_BTN_DL; break; case 'r': b |= SM_BTN_DR; break;   // the side taunt (the probe's 'l' / 'r')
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
        } else if ((!strcmp(tok[0], "percent") || !strcmp(tok[0], "meter")) && n > 2) {
            int p = atoi(tok[1]);
            if (p >= 0 && p < NPORTS) *(tok[0][0] == 'p' ? &s_percent_port[p] : &s_meter_port[p]) = true;
        } else if (!strcmp(tok[0], "dummy") && n > 1) {
            int p = atoi(tok[1]);
            if (p >= 0 && p < NPORTS) s_dummy[p] = true;
        } else if (!strcmp(tok[0], "loadout") && n > 2) {   // a Mii's special loadout ("loadout 0 1211": sm_mii.h)
            int p = atoi(tok[1]);
            if (p >= 0 && p < NPORTS) s_loadout[p] = sm_loadout_parse(tok[2]);
        } else if (!strcmp(tok[0], "stocks") && n > 1) {
            s_stocks = atoi(tok[1]);
        } else if (n >= 5 && tok[0][0] >= '0' && tok[0][0] <= '9' && s_nev < MAX_EVENTS) {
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
    while (fgets(line, sizeof line, f)) {
        Json *j = json_parse(line);
        if (!j) continue;
        long t = (long)json_num(json_get(j, "tick"), -1);
        if (t >= 0 && t < MAX_TICKS) {
            s_trace[t] = j;
            if (t + 1 > s_ntrace) s_ntrace = t + 1;
            if (s_first < 0 || t < s_first) s_first = t;
        } else {
            json_free(j);
        }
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

// Whether the trace has a damage event on this port at this tick.
static bool traced_hit_on(long tick, int port)
{
    if (tick < 0 || tick >= s_ntrace || !s_trace[tick]) return false;
    const Json *ev = json_get(s_trace[tick], "events");
    for (int i = 0; ev && i < ev->nkids; i++) {
        const Json *k = &ev->kids[i];
        const Json *ty = json_get(k, "type");
        if (ty && ty->type == JSON_STR && !strcmp(ty->str, "damage") && (int)json_num(json_get(k, "victim"), -1) == port) return true;
    }
    return false;
}

static const Json *xfield(const Json *f, const char *key) { return f ? json_get(json_get(f, "x"), key) : NULL; }

static Vec3 jvec3(const Json *a)
{
    return v3((f32)json_num(json_at(a, 0), 0), (f32)json_num(json_at(a, 1), 0), (f32)json_num(json_at(a, 2), 0));
}

// The script's stick floats as the input source's units (1/10000: 0.4 -> 4000, which reads back as
// exactly the f32 0.4 the probe wrote).
static s16 raw_stick(f32 v)
{
    f32 r = v * (f32)SM4SH_STICK_UNIT;
    long k = (long)(r >= 0.0F ? r + 0.5F : r - 0.5F);
    return (s16)(k > 32767 ? 32767 : k < -32767 ? -32767 : k);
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

// Match flow from the trace: each port's entrance (and its motion's length), the tap-jump bit.
static void scan_flow(void)
{
    for (long t = s_first; t < s_ntrace; t++) {
        for (int p = 0; p < NPORTS; p++) {
            const Json *f = traced_fighter(t, p);
            if (!f) continue;
            if (s_entry[p] < 0 && json_num(json_get(f, "state"), -1) == S4ST_ENTRY) {
                s_entry[p] = t;
                s_entry_end[p] = (f32)json_num(xfield(f, "sm4sh.motion_end_frame"), 0);
            }
            if (s_flick_bit[p] < 0 && ((u32)json_num(json_get(f, "buttons"), 0) & 0x8000)) s_flick_bit[p] = t;
        }
    }
}

// The traced motion on this tick: the idle motion the game picked.
static bool oracle_wait_motion(World *w, s32 entity, u32 tick, s32 *out)
{
    const Entity *e = &w->entities[entity];
    const Json *m = xfield(traced_fighter((long)tick, e->fighter.port), "sm4sh.motion");
    if (!m) return false;
    *out = (s32)json_num(m, -1);
    return true;
}

// "hit.contacts" (--feed hits): the tick's traced hit, shield and clank events on one victim.
static bool oracle_contacts(World *w, s32 entity, u32 tick, Sm4shContactFeed *o)
{
    if ((long)tick >= s_ntrace || !s_trace[tick]) return false;
    memset(o, 0, sizeof *o);
    int vport = w->entities[entity].fighter.port;
    const Json *evs = json_get(s_trace[tick], "events");
    for (int i = 0; evs && i < evs->nkids && o->n < S4_FEED_CONTACTS; i++) {
        const Json *e = &evs->kids[i];
        const Json *ty = json_get(e, "type");
        if (!ty || ty->type != JSON_STR || (int)json_num(json_get(e, "victim"), -1) != vport) continue;
        u8 kind;
        if (!strcmp(ty->str, "hit")) kind = SM_HEV_HIT;
        else if (!strcmp(ty->str, "shield")) kind = SM_HEV_SHIELD;
        else if (!strcmp(ty->str, "clank")) kind = SM_HEV_CLANK;
        else continue;
        int aport = (int)json_num(json_get(e, "attacker"), -1);
        s32 ai = -1;
        for (s32 k = 0; k < w->nentities; k++)
            if (w->entities[k].kind == SM_KIND_FIGHTER && w->entities[k].fighter.port == aport && w->entities[k].fighter.role != SM_BODY_COMPANION) ai = k;
        if (ai < 0) continue;
        o->c[o->n].kind = kind;
        o->c[o->n].attacker = (s8)ai;
        o->c[o->n].hitbox = (s8)json_num(json_get(e, "hitbox"), -1);
        o->c[o->n].other = (s8)json_num(json_get(e, kind == SM_HEV_CLANK ? "victim_hitbox" : "hurtbox"), -1);
        o->n++;
    }
    return true;
}

// The ported articles' random draws (oracle points rng.msc_randf / rng.msc_rand on a weapon): the results of sys 0xA selector 6 and sys 9
// selector 0 that the stored systrace beside the trace (<trace>.sys, run_probe.py --systrace) logs for the weapon objects of that kind on that
// tick, served in their order (claim sm4sh.msc.wide-random: the game's generator is not modelled, so a scenario whose article draws, the
// flowerpot's break, takes the game's draws; without the systrace the sim's own stream is used).
typedef struct { u32 tick; s32 kind; u8 type; u8 used; u32 val; } TracedDraw;
static TracedDraw *s_draws;
static u32 s_ndraws;

static void load_draws(const char *trace)
{
    char path[1024];
    snprintf(path, sizeof path, "%s.sys", trace);
    FILE *f = fopen(path, "r");
    if (!f) return;
    enum { NCTX = 256 };
    u32 ctx_id[NCTX], cap = 0;
    s32 ctx_kind[NCTX];
    u8 ctx_weapon[NCTX], ctx_seen[NCTX];
    u32 nctx = 0;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        unsigned long t, ctx, pc, id;
        char obj[32];
        int off = 0;
        // (a weapon's first record can be glued to the end of another object's unfinished one when the probe's writes interleave:
        // "392 13d72390 25e659b0 55047 20: 2710 2392 13db0b10 25e60a30 c73 7: 0 -> 1", sp_duckhunt_n_hit_near's can; its marker is taken from there)
        const char *glued = strstr(line, " 7: 0 -> 1");
        for (const char *q = line + 1; glued && q < glued; q++) {
            unsigned long go, gc, gp;
            int gn = 0;
            if (q[-1] != ' ' || sscanf(q, "%lx %lx %lx 7: 0 -> 1%n", &go, &gc, &gp, &gn) != 3 || q + gn != glued + 10) continue;
            u32 gi = 0;
            while (gi < nctx && ctx_id[gi] != (u32)gc) gi++;
            if (gi == nctx && nctx < NCTX) ctx_id[nctx] = (u32)gc, ctx_kind[nctx] = -1, ctx_weapon[nctx] = 0, ctx_seen[nctx] = 0, nctx++;
            if (gi < nctx) ctx_weapon[gi] = 1;
            break;
        }
        if (sscanf(line, "%lu %31s %lx %lx %lx:%n", &t, obj, &ctx, &pc, &id, &off) != 5 || !off) continue;
        u32 c = 0;
        while (c < nctx && ctx_id[c] != (u32)ctx) c++;
        if (c == nctx) {
            if (nctx == NCTX) continue;
            ctx_id[nctx] = (u32)ctx, ctx_kind[nctx] = -1, ctx_weapon[nctx] = 0, ctx_seen[nctx] = 0, nctx++;
        }
        unsigned long a0, a1, r;
        const char *rest = line + off;
        if (id == 7 && sscanf(rest, " %lx -> %lx", &a0, &r) == 2) {   // (7: 0 -> 1 marks a weapon's object, 7: 1 -> its kind)
            if (a0 == 0) ctx_weapon[c] = r == 1;
            else if (a0 == 1) ctx_kind[c] = (s32)r;
            continue;
        }
        u8 type = 0;
        u32 val = 0;
        // the Dead init's top-KO lottery (msc script_220: rand(100) at pc 0x10024, the camera hit, and 0x10165, the star; the common
        // library sits at the same place in every fighter's file): oracle point rng.dead_up on the fighter (claim sm4sh.dead.up-modes)
        if (!ctx_weapon[c] && id == 9 && (pc == 0x10024 || pc == 0x10165) && sscanf(rest, " %lx %lx -> %lx", &a0, &a1, &r) == 3 && a0 == 0 && a1 == 0x64) {
            if (s_ndraws == cap) {
                cap = cap ? cap * 2 : 64;
                s_draws = realloc(s_draws, cap * sizeof *s_draws);
            }
            s_draws[s_ndraws++] = (TracedDraw){ (u32)t, -2, 3, 0, (u32)r };
            continue;
        }
        // Luigi's Green Missile misfire chance (luigi.mscsb script_2286: sysA(6) at pc 0x55b2d against column 18 / 100): oracle point
        // rng.msc_randf on the fighter, that tick's draw (claim sm4sh.luigi.misfire). Villager's up air picks its one, two or three turnips the same
        // way (murabito.mscsb script_2261: sysA(6) at pc 0x55880 against the weights of params 0x4000000 .. 2, 30 / 30 / 40; claim sm4sh.murabito.uair-turnips)
        if (!ctx_weapon[c] && id == 0xA && (pc == 0x55b2d || pc == 0x55880) && sscanf(rest, " %lx -> %lx", &a0, &r) == 2 && a0 == 6) {
            f32 fv;
            u32 u = (u32)r;
            memcpy(&fv, &u, sizeof fv);
            if (s_ndraws == cap) {
                cap = cap ? cap * 2 : 64;
                s_draws = realloc(s_draws, cap * sizeof *s_draws);
            }
            s_draws[s_ndraws++] = (TracedDraw){ (u32)t, -3, 5, 0, (u32)(fv * 16777216.0F) };
            continue;
        }
        if (!ctx_weapon[c] || ctx_kind[c] < 0) continue;
        // Duck Hunt's Wild Gunman's kind (oracle point rng.gunman_kind): the game's code draws it at his making, his MSC's first read of instance
        // int 7 (its status 0 main, `16: 6 10000007 -> 3`) gives it (claim sm4sh.duckhunt.gunman-kind)
        if (ctx_kind[c] == 264 && id == 0x16 && sscanf(rest, " %lx %lx -> %lx", &a0, &a1, &r) == 3 && a0 == 6 && a1 == 0x10000007) {
            if (ctx_seen[c]) continue;
            ctx_seen[c] = 1;
            if (s_ndraws == cap) {
                cap = cap ? cap * 2 : 64;
                s_draws = realloc(s_draws, cap * sizeof *s_draws);
            }
            s_draws[s_ndraws++] = (TracedDraw){ (u32)t, 264, 4, 0, (u32)r };
            continue;
        }
        // Villager's felled tree: its wood's count (sys 0x21 0x3F0, the game's code's: oracle point rng.wood_count) and its MSC's two-argument draws
        // (sysA(6, range): the draw is the answer over the range; claim sm4sh.murabito.wood)
        if (ctx_kind[c] == 142 && id == 0x21 && sscanf(rest, " %lx -> %lx", &a0, &r) == 2 && a0 == 0x3f0) {
            if (s_ndraws == cap) {
                cap = cap ? cap * 2 : 64;
                s_draws = realloc(s_draws, cap * sizeof *s_draws);
            }
            s_draws[s_ndraws++] = (TracedDraw){ (u32)t, 142, 6, 0, (u32)r };
            continue;
        }
        if (ctx_kind[c] == 142 && id == 0xA && sscanf(rest, " %lx %lx -> %lx", &a0, &a1, &r) == 3 && a0 == 6) {
            f32 fv, fr;
            u32 u = (u32)r, ua = (u32)a1;
            memcpy(&fv, &u, sizeof fv);
            memcpy(&fr, &ua, sizeof fr);
            type = 1, val = fr > 0.0F ? (u32)(fv / fr * 16777216.0F) : 0u;
        } else if (id == 0xA && sscanf(rest, " %lx -> %lx", &a0, &r) == 2 && a0 == 6) {
            f32 fv;
            u32 u = (u32)r;
            memcpy(&fv, &u, sizeof fv);
            type = 1, val = (u32)(fv * 16777216.0F);
        } else if (id == 9 && sscanf(rest, " %lx %lx -> %lx", &a0, &a1, &r) == 3 && a0 == 0) {
            type = 2, val = (u32)r;
        }
        if (!type) continue;
        if (s_ndraws == cap) {
            cap = cap ? cap * 2 : 64;
            s_draws = realloc(s_draws, cap * sizeof *s_draws);
        }
        s_draws[s_ndraws++] = (TracedDraw){ (u32)t, ctx_kind[c], type, 0, val };
    }
    fclose(f);
}

static bool oracle_draw(World *w, s32 entity, u32 tick, u8 type, u32 *out)
{
    const Entity *e = &w->entities[entity];
    if (type == 1 && e->kind == SM_KIND_FIGHTER) type = 5;   // (a fighter's own randf draw: Luigi's misfire, above)
    if (type == 3 || type == 5) {   // a fighter's top-KO lottery or misfire draw: that tick's draws in their order
        if (e->kind != SM_KIND_FIGHTER) return false;
        for (u32 i = 0; i < s_ndraws; i++) {
            TracedDraw *d = &s_draws[i];
            if (d->used || d->tick != tick || d->type != type) continue;
            d->used = 1;
            *out = d->val;
            return true;
        }
        return false;
    }
    if (!sm4sh_is_weapon(e)) return false;
    if (type == 4) {   // the gunman's kind: the next one recorded from this tick on (his first read can come a tick after the making)
        for (u32 i = 0; i < s_ndraws; i++) {
            TracedDraw *d = &s_draws[i];
            if (d->used || d->type != 4 || d->kind != e->art.kind || d->tick + 1 < tick || d->tick > tick + 1) continue;
            d->used = 1;
            *out = d->val;
            return true;
        }
        return false;
    }
    for (u32 i = 0; i < s_ndraws; i++) {
        TracedDraw *d = &s_draws[i];
        if (d->used || d->tick != tick || d->kind != e->art.kind || d->type != type) continue;
        d->used = 1;
        *out = d->val;
        return true;
    }
    return false;
}

// A hit's trip draw (oracle point rng.slip_damage; claim sm4sh.damage.slip): the game's generator is not replayed, so the draw is the traced outcome,
// 0 (a trip) when the trace shows the fighter in SlipDamage (0x84) on the hit's tick, else the largest draw (none).
static bool oracle_slip(World *w, s32 entity, u32 tick, u32 *out)
{
    const Json *f = traced_fighter((long)tick, w->entities[entity].fighter.port);
    if (!f) return false;
    *out = (s32)json_num(json_get(f, "state"), -1) == S4ST_SLIP_DAMAGE ? 0u : (1u << 24) - 1u;
    return true;
}

// The match's items (oracle point item.spawn; sm4sh_item.h): the item the trace shows born on this tick (a pool item, id 1000 and up, no
// owner, in its born state 1 or a bomb's 10, not listed on the tick before), so the spawner's own draws (when, which, where) are the game's;
// kind -1 on every other tick (no spawn of the sim's own in a trace run)
static bool oracle_item_spawn(u32 tick, ItemSpawnFeed *o)
{
    o->kind = -1;
    const Json *its = (long)tick < s_ntrace && s_trace[tick] ? json_get(s_trace[tick], "items") : NULL;
    const Json *prev = tick > 0 && (long)tick - 1 < s_ntrace && s_trace[tick - 1] ? json_get(s_trace[tick - 1], "items") : NULL;
    for (int i = 0; its && i < its->nkids; i++) {
        const Json *it = &its->kids[i];
        s32 id = (s32)json_num(json_get(it, "id"), -1), st = (s32)json_num(json_get(it, "state"), -1);
        if (id < 1000 || (s32)json_num(json_get(it, "owner"), 0) != -1 || (st != 1 && st != 10)) continue;
        bool seen = false;
        for (int k = 0; prev && k < prev->nkids; k++) seen |= (s32)json_num(json_get(&prev->kids[k], "id"), -1) == id;
        if (seen) continue;
        Vec3 p = jvec3(json_get(it, "pos"));
        o->kind = (s32)json_num(json_get(it, "kind"), -1);
        o->x = p.x, o->y = p.y;
        break;
    }
    return true;
}

// R.O.B.'s spinning Gyro's wander (oracle point gyro.wander; sm4sh_art_gyro.c): the traced Gyro's (kind 117, spinning: state 4) step in x this tick, so
// the game's own back-and-forth (a native draw: divergence sm4sh.robot.gyro-wander) is the trace's; not answered off the spin
static bool oracle_gyro_wander(u32 tick, f32 *o)
{
    const Json *its = (long)tick < s_ntrace && s_trace[tick] ? json_get(s_trace[tick], "items") : NULL;
    const Json *prev = tick > 0 && (long)tick - 1 < s_ntrace && s_trace[tick - 1] ? json_get(s_trace[tick - 1], "items") : NULL;
    for (int i = 0; its && prev && i < its->nkids; i++) {
        const Json *it = &its->kids[i];
        if ((s32)json_num(json_get(it, "kind"), -1) != 117) continue;
        const s32 id = (s32)json_num(json_get(it, "id"), -1);
        for (int k = 0; k < prev->nkids; k++) {
            const Json *pv = &prev->kids[k];
            if ((s32)json_num(json_get(pv, "id"), -2) != id || (s32)json_num(json_get(pv, "state"), -1) != 4) continue;
            *o = jvec3(json_get(it, "pos")).x - jvec3(json_get(pv, "pos")).x;
            return true;
        }
    }
    return false;
}

static bool oracle_get(OracleSource *src, s32 entity, const char *point, u32 tick, void *out, size_t size)
{
    if (!strcmp(point, "gyro.wander") && size == sizeof(f32)) return oracle_gyro_wander(tick, out);
    if (!strcmp(point, "item.spawn") && size == sizeof(ItemSpawnFeed)) return oracle_item_spawn(tick, out);
    World *w = src->user;
    if (entity < 0) return false;
    if (s_feed_hits && !strcmp(point, "hit.contacts") && size == sizeof(Sm4shContactFeed))
        return oracle_contacts(w, entity, tick, out);
    if (!strcmp(point, "wait_motion") && size == sizeof(s32)) return oracle_wait_motion(w, entity, tick, out);
    if (!strcmp(point, "rng.msc_randf") && size == sizeof(u32)) return oracle_draw(w, entity, tick, 1, out);
    if (!strcmp(point, "rng.msc_rand") && size == sizeof(u32)) return oracle_draw(w, entity, tick, 2, out);
    if (!strcmp(point, "rng.gunman_kind") && size == sizeof(u32)) return oracle_draw(w, entity, tick, 4, out);
    if (!strcmp(point, "rng.wood_count") && size == sizeof(u32)) return oracle_draw(w, entity, tick, 6, out);
    if (!strcmp(point, "rng.dead_up") && size == sizeof(u32)) return oracle_draw(w, entity, tick, 3, out);
    if (!strcmp(point, "rng.slip_damage") && size == sizeof(u32)) return oracle_slip(w, entity, tick, out);
    if (strcmp(point, "collide") || !s_feed_collide || size != sizeof(Sm4shCollOracle)) return false;
    // a tick the fighter is hit: its record shows the hit's outcome (launched, airborne), not what the
    // ground correction saw before the hit phases, so it isn't fed
    if (traced_hit_on((long)tick, w->entities[entity].fighter.port)) return false;
    const Json *now = traced_fighter((long)tick, w->entities[entity].fighter.port);
    if (!now) return false;
    Sm4shCollOracle *o = out;
    o->pos = jvec3(json_get(now, "pos"));
    o->ground = json_num(xfield(now, "sm4sh.situation"), 2) == 0;
    return true;
}

// The number of distinct items the trace shows before tick 228 (GO in these scripts; the entrance's).
static u32 entrance_items(void)
{
    u32 seen[64], n = 0;
    for (long t = 0; t < s_ntrace && t < 228; t++) {
        const Json *items = s_trace[t] ? json_get(s_trace[t], "items") : NULL;
        for (int i = 0; items && i < items->nkids; i++) {
            u32 id = (u32)json_num(json_get(&items->kids[i], "id"), -1);
            if (sm4sh_limb_kind((s32)json_num(json_get(&items->kids[i], "kind"), -1))) continue;   // (Corrin's entrance waterdragon: the sim makes it)
            bool dup = false;
            for (u32 k = 0; k < n; k++) dup |= seen[k] == id;
            if (!dup && n < 64) seen[n++] = id;
        }
    }
    return n;
}

// --- harness hooks ------------------------------------------------------------------------------------------

#ifdef SM4SHSIM_FX
static Sm4shVfx *s_cvfx;
static bool s_entry_weapons;   // --entry-weapons
#endif
static bool s_feed_entry;   // (--world-feed: the drawn run makes the entrance weapons too, as the app's entrance does; the plain suite run does not)

static void prepare(Sim *s, long t, void *user)
{
    (void)user;
    World *w = &s->world;
    w->tick = (u32)t;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->fighter.role == SM_BODY_COMPANION) continue;   // (a companion has no pad and no traced row of its own)
        int p = e->fighter.port;
        Sm4shExt *x = sm4sh_ext(e);
        // the entrance begins on its record with motion frame 0 and status frame 0
        if (t == s_entry[p]) {
            x->end_override = s_entry_end[p];
            sm4sh_change_status(w, e, S4ST_ENTRY);
            x->status_frame = x->status_age = (u32)-1;
            bool mk = s_feed_entry;   // (--world-feed, the census, --entry-weapons: the app's entrance makes the entrance weapon, this trace-driven flow does not)
#ifdef SM4SHSIM_FX
            mk |= s_cvfx != NULL || s_entry_weapons;
#endif
            if (mk) sm4sh_weapon_entry(w, e);
        }
        // a "percent" line: the probe writes the fighter's damage before a tick runs (the match-start one
        // once the fighter is past its entrance): take the value on the tick the trace shows it change with
        // no hit
        if (s_percent_port[p]) {
            const Json *now = traced_fighter(t, p), *prev = traced_fighter(t - 1, p);
            f32 pn = (f32)json_num(json_get(now, "percent"), 0), pp = (f32)json_num(json_get(prev, "percent"), 0);
            if (now && prev && pn > pp && !traced_hit_on(t, p)) e->fighter.percent = pn;   // (a fall with no hit is the game's own: food, item_food_fox 1155)
        }
        // a "meter" line: the probe writes the meter once the fighter is in play, before anything fills it: the first value the trace shows
        if (s_meter_port[p]) {
            const Json *now = traced_fighter(t, p), *prev = traced_fighter(t - 1, p);
            f32 mn = (f32)json_num(json_get(json_get(now, "x"), "sm4sh.meter"), 0), mp = (f32)json_num(json_get(json_get(prev, "x"), "sm4sh.meter"), 0);
            if (now && prev && mp == 0.0F && mn != 0.0F) {
                x->meter = mn;
                s_meter_port[p] = false;
            }
        }
        e->input.raw = s_held[t][p];
        x->input_enabled = !s_dummy[p];
        x->flick_jump_bit = s_flick_bit[p] >= 0 && t >= s_flick_bit[p] ? 0x8000u : 0u;
        x->trace_stick[0] = x->input_enabled ? sm4sh_pad_stick_value(s_held[t][p].stick_x) : 0.0F;
        x->trace_stick[1] = x->input_enabled ? sm4sh_pad_stick_value(s_held[t][p].stick_y) : 0.0F;
        x->trace_buttons = sm4sh_pad_buttons(&s_held[t][p], x->flick_jump_bit);
    }
}

static void rewind_feed(Sim *s, long t, void *user) { (void)s, (void)t, (void)user; }

#ifdef SM4SHSIM_FX
// --fx-out (the sm4shsim_fx build; PB-S4-WPNFX): the effect requests the presentation derives from each weapon's own motion and frame, and each
// weapon's first tick, one JSON line each (tools/s4wpncensus.py reads them with the --sfx-out lines)
static FILE *s_cfx;
static const World *s_cw;
static bool s_seen[SM_MAX_ENTITIES];
static s32 s_seen_def[SM_MAX_ENTITIES];
static s32 s_seen_chr[SM_MAX_ENTITIES];

static void weapon_name(const World *w, s32 ent, char *dst, size_t n)
{
    dst[0] = 0;
    if (ent < 0 || ent >= w->nentities || !sm4sh_is_weapon(&w->entities[ent])) return;
    const Entity *we = &w->entities[ent];
    const Sm4shWeaponDef *wd = sm4sh_weapon_def(w, we);
    const CharData *oc = world_char(w, sm4sh_cwext(we)->chr);
    if (wd && oc) snprintf(dst, n, "%s/%s", oc->name, wd->name);
}

static void census_sink(void *user, const SimEvent *ev, const char *set, const char *model)
{
    (void)user;
    char nm[40];
    weapon_name(s_cw, ev->entity, nm, sizeof nm);
    if (!nm[0]) return;   // (a fighter's own request)
    const u32 *a = ev->args;
    fprintf(s_cfx, "{\"kind\":\"fx\",\"tick\":%u,\"weapon\":\"%s\",\"verb\":%u,\"id\":\"%08X\",\"joint\":%d,\"set\":\"%s\",\"model\":\"%s\"}\n",
            ev->tick, nm, a[0], a[1], (s32)a[2], set, model);
}

static void census_tick(const World *w, long t)
{
    if (!s_cvfx) return;
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e)) {
            s_seen[i] = false;
            continue;
        }
        const Sm4shWeaponExt *x = sm4sh_cwext(e);
        if (!s_seen[i] || s_seen_def[i] != x->def || s_seen_chr[i] != (s32)x->chr) {
            char nm[40];
            weapon_name(w, i, nm, sizeof nm);
            fprintf(s_cfx, "{\"kind\":\"spawn\",\"tick\":%ld,\"weapon\":\"%s\"}\n", t, nm);
            s_seen[i] = true, s_seen_def[i] = x->def, s_seen_chr[i] = (s32)x->chr;
        }
    }
    s_cw = w;
    sm4sh_vfx_derive(s_cvfx, NULL, w, (u64)t);
}

// --fx-sweep FILE (the sm4shsim_fx build; the FX sweep, tools/sm4/s4fxsweep.py): the effects layer played as the app plays it
// (the Smash 4 adapter and the house's hit sparks, headless, no stage), one JSON line per derived request and per instance once it
// has ended (or is still alive when the run ends), with what the presentation checks need:
//   {"ev":"req","t":T,"ent":E,"port":P,"weapon":"owner/name","verb":V,"id":"XXXXXXXX","joint":J,"pos":[..],"rot":[..],"size":S,
//    "flags":F,"set":"...","model":"..."}
//   {"ev":"inst","t0":T0,"t1":T1,"ent":E,"port":P,"weapon":"..","id":"XXXXXXXX","kind":K,"follow":0|1,"joint":J,"joint_ok":0|1,
//    "fade_t":TF,"peak_particles":N,"peak_verts":N,"peak_verts_in":N,"origin0":[..],"alive_at_end":0|1,"model":0|1}
// (T1 the last tick it was alive; kind the starting event's: S4VFX_EV_EFFECT 0x7E60, a house hit 0x7E00 ...)
static FILE *s_sw;
static SimEvent s_swev[256];   // the sim's events of the step (the status code's requests, sm4sh_msc_fx.h), handed over after it
static int s_nswev;
static Sm4shVfx *s_swv;
static VfxHouse *s_swh;
static Vfx s_swvfx;
static VfxView s_swview;
typedef struct SwInst {
    bool used, seen;
    u32 ev_tick, ev_seq, ev_kind, id;
    s32 ent, joint, port;
    char weapon[40];
    bool follow, joint_ok, model;
    long t0, t1, fade_t;
    u32 peak_p, peak_v, peak_vin;
    f32 origin0[3];
} SwInst;
#define SW_MAX 512
static SwInst s_swi[SW_MAX];

static s32 sweep_port(const World *w, s32 ent)
{
    if (ent < 0 || ent >= w->nentities) return -1;
    const Entity *e = &w->entities[ent];
    if (e->kind == SM_KIND_FIGHTER) return e->fighter.port;
    if (sm4sh_is_weapon(e)) {
        const CharData *oc = world_char(w, sm4sh_cwext(e)->chr);
        for (int p = 0; p < NPORTS; p++)
            if (oc && s_name[p][0] && !strcmp(s_name[p], oc->name)) return p;
    }
    // (another article, Sonic's spring: its maker's)
    const Entity *o = world_entity((World *)(uintptr_t)w, e->link.owner);
    if (o && o->kind == SM_KIND_FIGHTER) return o->fighter.port;
    return -1;
}

static void sweep_observe(void *user, const SimEvent *ev, const char *set, const char *model)
{
    const World *w = user;
    const u32 *a = ev->args;
    char nm[40];
    weapon_name(w, ev->entity, nm, sizeof nm);
    f32 f[8];
    for (int i = 0; i < 7; i++) memcpy(&f[i], &a[3 + i], 4);
    fprintf(s_sw, "{\"ev\":\"req\",\"t\":%u,\"ent\":%d,\"port\":%d,\"weapon\":\"%s\",\"verb\":%u,\"id\":\"%08X\",\"joint\":%d,"
                  "\"pos\":[%.6g,%.6g,%.6g],\"rot\":[%.6g,%.6g,%.6g],\"size\":%.6g,\"flags\":%u,\"set\":\"%s\",\"model\":\"%s\"}\n",
            ev->tick, ev->entity, sweep_port(w, ev->entity), nm, S4VFX_VERB(a[0]), a[1], (s32)a[2], (double)f[0], (double)f[1], (double)f[2], (double)f[3],
            (double)f[4], (double)f[5], (double)f[6], a[10], set, model);
}

static void sweep_inst_line(const SwInst *s, bool alive)
{
    fprintf(s_sw, "{\"ev\":\"inst\",\"t0\":%ld,\"t1\":%ld,\"ent\":%d,\"port\":%d,\"weapon\":\"%s\",\"id\":\"%08X\",\"kind\":%u,\"follow\":%d,\"joint\":%d,"
                  "\"joint_ok\":%d,\"fade_t\":%ld,\"peak_particles\":%u,\"peak_verts\":%u,\"peak_verts_in\":%u,\"origin0\":[%.4g,%.4g,%.4g],"
                  "\"alive_at_end\":%d,\"model\":%d}\n",
            s->t0, s->t1, s->ent, s->port, s->weapon, s->id, s->ev_kind, s->follow, s->joint, s->joint_ok, s->fade_t, s->peak_p, s->peak_v,
            s->peak_vin, (double)s->origin0[0], (double)s->origin0[1], (double)s->origin0[2], alive, s->model);
}

// The sweep's camera (its numbers only need "inside the view"): 30 degrees, 16:9, 170 units back from the stage's middle, or as far
// as frames every fighter (the game's camera follows a launched fighter past the edge: a fixed view filed its damage effects off screen).
static void sweep_view(VfxView *v, const World *w)
{
    f32 lo[2] = { -60.0F, 0.0F }, hi[2] = { 60.0F, 30.0F };
    for (s32 i = 0; w && i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        const f32 px = e->posture.pos.x, py = e->posture.pos.y;
        if (px - 15.0F < lo[0]) lo[0] = px - 15.0F;
        if (px + 15.0F > hi[0]) hi[0] = px + 15.0F;
        if (py - 10.0F < lo[1]) lo[1] = py - 10.0F;
        if (py + 30.0F > hi[1]) hi[1] = py + 30.0F;
    }
    const f32 t = tanf(15.0F * 3.14159265F / 180.0F), cx = (lo[0] + hi[0]) * 0.5F, cy = (lo[1] + hi[1]) * 0.5F;
    f32 dist = (hi[0] - lo[0]) * 0.5F / (t * 16.0F / 9.0F), dy = (hi[1] - lo[1]) * 0.5F / t;
    if (dy > dist) dist = dy;
    if (dist < 170.0F) dist = 170.0F;
    const f32 eye[3] = { cx, cy + 10.0F, dist }, at[3] = { cx, cy, 0.0F };
    f32 z[3] = { eye[0] - at[0], eye[1] - at[1], eye[2] - at[2] }, l = sqrtf(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
    for (int i = 0; i < 3; i++) z[i] /= l;
    f32 x[3] = { z[2], 0.0F, -z[0] };   // up (0, 1, 0) x z
    l = sqrtf(x[0] * x[0] + x[2] * x[2]);
    x[0] /= l, x[2] /= l;
    f32 y[3] = { z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0] };
    f32 view[16] = { x[0], y[0], z[0], 0, x[1], y[1], z[1], 0, x[2], y[2], z[2], 0, 0, 0, 0, 1 };
    view[12] = -(x[0] * eye[0] + x[1] * eye[1] + x[2] * eye[2]);
    view[13] = -(y[0] * eye[0] + y[1] * eye[1] + y[2] * eye[2]);
    view[14] = -(z[0] * eye[0] + z[1] * eye[1] + z[2] * eye[2]);
    const f32 fy = 1.0F / tanf(15.0F * 3.14159265F / 180.0F), asp = 16.0F / 9.0F, n = 1.0F, fa = 2000.0F;
    f32 proj[16] = { fy / asp, 0, 0, 0, 0, fy, 0, 0, 0, 0, (fa + n) / (n - fa), -1, 0, 0, 2 * fa * n / (n - fa), 0 };
    vfx_view_from_gl(v, view, proj, 1280, 720);
}

static u8 sweep_element(GameId g, u32 n)
{
    (void)g;   // the Smash 4 hitbox effects (as engine/frontend/app/effects.c house_element maps them)
    switch (n) {
    case 2: return VFXH_EL_SLASH;
    case 3: return VFXH_EL_ELEC;
    case 4: return VFXH_EL_ICE;
    case 5: return VFXH_EL_FIRE;
    case 6: return VFXH_EL_COIN;
    case 0x11: return VFXH_EL_WATER;
    case 0x12: return VFXH_EL_DARK;
    case 0x14: return VFXH_EL_AURA;
    default: return VFXH_EL_NORMAL;
    }
}

static bool sweep_open(const char *path)
{
    s_sw = fopen(path, "w");
    Sm4shVfxSetup st;
    memset(&st, 0, sizeof st);
    for (int p = 0; p < NPORTS; p++)
        if (s_name[p][0] && st.nfighters < 8) st.fighters[st.nfighters++] = s_name[p];
    s_swv = sm4sh_vfx_create(&st, NULL);
    if (!s_sw || !s_swv) return false;
    vfx_init(&s_swvfx);
    VfxGame g = sm4sh_vfx_game(s_swv);
    vfx_set_game(&s_swvfx, SM_GAME_SM4SH, &g);
    VfxHouseSetup hs;
    memset(&hs, 0, sizeof hs);
    hs.games = 1u << SM_GAME_SM4SH;
    hs.element = sweep_element;
    sm4sh_vfx_house_setup(&hs);
    s_swh = vfx_house_create(&hs, NULL);
    if (s_swh) {
        VfxGame hg = vfx_house_game(s_swh);
        vfx_set_game(&s_swvfx, VFX_HOUSE_GAME, &hg);
    }
    sweep_view(&s_swview, NULL);
    return true;
}

static void sweep_tick(const World *w, long t)
{
    if (!s_sw) return;
    sm4sh_vfx_set_observer(s_swv, sweep_observe, (void *)w);
    vfx_bind_world(&s_swvfx, w);
    vfx_step_begin(&s_swvfx, (u64)t);
    if (s_swh) vfx_house_derive(s_swh, &s_swvfx, w, (u64)t);
    for (int k = 0; k < s_nswev; k++) sm4sh_vfx_sim_event(s_swv, &s_swvfx, w, &s_swev[k]);
    s_nswev = 0;
    sm4sh_vfx_derive(s_swv, &s_swvfx, w, (u64)t);
    vfx_step_end(&s_swvfx, (u64)t);
    vfx_frame(&s_swvfx, (u64)t, (u64)t, w);
    static Sm4shVfxLive live[256];
    sweep_view(&s_swview, w);
    u32 n = sm4sh_vfx_live(s_swv, w, &s_swview, live, 256);
    for (u32 k = 0; k < SW_MAX; k++) s_swi[k].seen = false;
    for (u32 i = 0; i < n; i++) {
        const Sm4shVfxLive *l = &live[i];
        if (l->stage) continue;
        SwInst *s = NULL, *fr = NULL;
        for (u32 k = 0; k < SW_MAX && !s; k++) {
            if (s_swi[k].used && s_swi[k].ev_tick == l->ev_tick && s_swi[k].ev_seq == l->ev_seq && s_swi[k].ev_kind == l->ev_kind && s_swi[k].ent == l->ent &&
                s_swi[k].id == l->id)
                s = &s_swi[k];
            else if (!s_swi[k].used && !fr) fr = &s_swi[k];
        }
        if (!s) {
            if (!fr) continue;
            s = fr;
            memset(s, 0, sizeof *s);
            s->used = true, s->ev_tick = l->ev_tick, s->ev_seq = l->ev_seq, s->ev_kind = l->ev_kind, s->ent = l->ent, s->id = l->id;
            s->joint = l->joint, s->follow = l->follow, s->joint_ok = l->joint_ok, s->t0 = t, s->fade_t = -1;
            s->port = sweep_port(w, l->ent);
            weapon_name(w, l->ent, s->weapon, sizeof s->weapon);
            memcpy(s->origin0, l->origin, sizeof s->origin0);
        }
        s->seen = true, s->t1 = t;
        if (l->fading && s->fade_t < 0) s->fade_t = t;
        if (l->particles > s->peak_p) s->peak_p = l->particles;
        if (l->verts > s->peak_v) s->peak_v = l->verts;
        if (l->verts_in > s->peak_vin) s->peak_vin = l->verts_in;
        if (l->model) s->model = true;
    }
    for (u32 k = 0; k < SW_MAX; k++)
        if (s_swi[k].used && !s_swi[k].seen) sweep_inst_line(&s_swi[k], false), s_swi[k].used = false;
}

static void sweep_close(void)
{
    if (!s_sw) return;
    for (u32 k = 0; k < SW_MAX; k++)
        if (s_swi[k].used) sweep_inst_line(&s_swi[k], true);
    fclose(s_sw);
}
#endif

static void write_tick(const Sim *s, long t, FILE *out, void *user)
{
    (void)user;
#ifdef SM4SHSIM_FX
    census_tick(&s->world, t);
    sweep_tick(&s->world, t);
#endif
    if (t < s_first) return;
    const World *w = &s->world;
    fprintf(out, "{\"tick\":%ld,\"game\":\"sm4sh\"", t);
    sm4sh_trace_events(w, out);
    sm4sh_trace_items(w, out);
    fputs(",\"fighters\":[", out);
    int n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        if (w->entities[i].kind != SM_KIND_FIGHTER || w->entities[i].fighter.role == SM_BODY_COMPANION) continue;   // (the Luma is an item of the trace)
        if (n++) fputc(',', out);
        entity_game(w, &w->entities[i])->trace_fighter(w, &w->entities[i], out);
    }
    fputs("]}\n", out);
}

// --msc-profile: the MSC interpreter's work over the run (sm4sh_msc.c's hook)
static u64 s_prof_runs, s_prof_insn, s_prof_sys, s_prof_ns, s_prof_max_insn;
static void msc_profile(u32 insn, u32 sys, u64 ns)
{
    s_prof_runs++, s_prof_insn += insn, s_prof_sys += sys, s_prof_ns += ns;
    if (insn > s_prof_max_insn) s_prof_max_insn = insn;
}

// --- --sfx-out / --wav-out --------------------------------------------------------------------------------
// --sfx-out writes the sound events the sim emitted (sm4sh_sound.h), one JSON line each, ids resolved as the
// app resolves them (sm4sh_audio.c: the tone's name; a sequence's pick). --wav-out renders them through
// Smash 4's sound (sm4sh_audio.c) and the shared mixer into a WAV, offline (each event final at once: a
// plain run has no rollback), with the stage's song, and prints the mix's statistics.

#define MAX_SFX 32768
typedef struct SfxRec { long tick; s32 port; SimEvent ev; char wpn[40]; AuCauseRaw why; } SfxRec;
static SfxRec s_sfx[MAX_SFX];
static int s_nsfx;
static Sim *s_sfx_sim;

static void sfx_emit(void *user, const SimEvent *ev);

// The match's event sink: the sounds (--sfx-out, --wav-out) and, for --fx-sweep, the status code's effect requests
static void sim_events(void *user, const SimEvent *ev)
{
    if (s_sfx_sim) sfx_emit(user, ev);
#ifdef SM4SHSIM_FX
    if (s_sw && ev->kind == S4VFX_EV_CODE && s_nswev < (int)(sizeof s_swev / sizeof s_swev[0])) s_swev[s_nswev++] = *ev;
#endif
}

static void sfx_emit(void *user, const SimEvent *ev)
{
    (void)user;
    if (ev->kind < S4_EV_SE || ev->kind > S4_EV_COMMON_SE) return;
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
    if (port < 0 && ev->entity >= 0 && ev->entity < w->nentities && sm4sh_is_weapon(&w->entities[ev->entity])) {   // (a weapon's: its owner's port, as the game's sound log names it)
        const Entity *ow = article_owner((World *)w, &w->entities[ev->entity]);
        if (ow && ow->kind == SM_KIND_FIGHTER) port = ow->fighter.port;
    }
    s_sfx[s_nsfx] = (SfxRec){ t, port, *ev, "", { 0 } };
    au_cause_from_world(&s_sfx_sim->world, ev, &s_sfx[s_nsfx].why);   // (what started it, for the sounds\' labels: au_label.h)
    // a weapon's sound (its sound script): "<owner>/<weapon folder>"
    if (ev->entity >= 0 && ev->entity < w->nentities && sm4sh_is_weapon(&w->entities[ev->entity])) {
        const Entity *we = &w->entities[ev->entity];
        const Sm4shWeaponDef *wd = sm4sh_weapon_def(w, we);
        const CharData *oc = world_char(w, sm4sh_cwext(we)->chr);
        if (wd && oc) snprintf(s_sfx[s_nsfx].wpn, sizeof s_sfx[s_nsfx].wpn, "%s/%s", oc->name, wd->name);
        // (its owner's port, as the game's sound log names a weapon's calls: tools/sm4sh_sndcmp.py matches them by it)
        for (int p = 0; oc && s_sfx[s_nsfx].port < 0 && p < NPORTS; p++)
            if (s_name[p][0] && !strcmp(s_name[p], oc->name)) s_sfx[s_nsfx].port = p;
    }
    s_nsfx++;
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
    st->music = true;
    st->stage = 0;
    st->stage_name = !strcmp(s_stage, "end") ? "End_f" : !strcmp(s_stage, "battlefield") ? "BattleField_f" : s_stage;
    for (int p = 0; p < NPORTS; p++)
        for (int k = 0; s_name[p][0] && k < SM4SH_NKINDS_V117; k++)
            if (!strcmp(kSm4shKindNamesV117[k], s_name[p]) && st->nfighters < AU_SETUP_FIGHTERS) {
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

static bool s_wav_no_music;   // --wav-no-music: the sounds without the stage's song (tools/sm4sh_sndcmp.py)
static const char *s_sfx_names;   // --sfx-names ID,ID,...: also a "name" row per id in --sfx-out (the game's ids, for tools/sm4sh_sndcmp.py)
static bool s_wav_weapons;   // --wav-weapons: no music, only the weapons' sounds (and the fighters' plays of the same sound within 3 ticks)

static bool wav_keep(int k)
{
    if (!s_wav_weapons) return true;
    const SfxRec *r = &s_sfx[k];
    if (r->wpn[0]) return true;
    if (r->ev.kind != S4_EV_SE) return false;
    for (int i = 0; i < s_nsfx; i++)
        if (s_sfx[i].wpn[0] && s_sfx[i].ev.kind == S4_EV_SE && s_sfx[i].ev.args[0] == r->ev.args[0] && labs(s_sfx[i].tick - r->tick) <= 3) return true;
    return false;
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
    if (s_wav_weapons || s_wav_no_music) st.music = false;
    static AuMixer mix;
    au_mix_init(&mix);
    Sm4shAudio *sa = sm4sh_audio_create(&mix, &st);
    if (!sa) die("no Smash 4 sound data");
    AuGame g = sm4sh_audio_game(sa);
    qsort(s_sfx, (size_t)s_nsfx, sizeof *s_sfx, cmp_sfx);
    const u32 per = AU_RATE / 60;
    u32 total = (u32)(ticks + 1) * per;
    f32 *out = calloc((size_t)total * 2, sizeof(f32));
    int k = 0;
    for (long t = -1; t < ticks; t++) {
        for (; k < s_nsfx && s_sfx[k].tick <= t; k++) {
            if (!g.want(g.self, &s_sfx[k].ev) || !wav_keep(k)) continue;
            FxInst fi = sfx_inst(&s_sfx[k]);
            s_label_cur = &s_sfx[k];
            g.spawn(g.self, &fi);
            g.final(g.self, &fi);
        }
        au_mix_render(&mix, out + 2 * (size_t)(t + 1) * per, per);
    }
    if (!au_wav_write_f32(path, out, total, 2, AU_RATE)) die("cannot write --wav-out");
    f32 peak = 0.0F;
    fprintf(stderr, "sm4shsim: %s: song \"%s\", rms/s:", path, sm4sh_audio_song(sa));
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
    fprintf(stderr, "\nsm4shsim: peak %.4f, voices started %u stolen %u refused %u, faults %u, trips %u, limited frames %llu\n",
            peak, mix.started, mix.stolen, mix.refused, mix.faults, mix.trips, (unsigned long long)mix.limited_frames);
    free(out);
    sm4sh_audio_destroy(sa);
}

static void write_sfx(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) die("cannot open --sfx-out");
    AuSetup st;
    sfx_setup(&st);
    st.music = false;
    static AuMixer mix;
    au_mix_init(&mix);
    Sm4shAudio *sa = sm4sh_audio_create(&mix, &st);
    qsort(s_sfx, (size_t)s_nsfx, sizeof *s_sfx, cmp_sfx);
    u32 counts[5] = { 0 };
    for (int i = 0; i < s_nsfx; i++) {
        const SfxRec *r = &s_sfx[i];
        const u32 *a = r->ev.args;
        counts[r->ev.kind - S4_EV_SE]++;
        fprintf(f, "{\"tick\":%ld,\"port\":%d,\"entity\":%d", r->tick, r->port, r->ev.entity);
        if (r->wpn[0]) fprintf(f, ",\"weapon\":\"%s\"", r->wpn);
        if (r->ev.kind == S4_EV_SE) {
            FxInst fi = sfx_inst(r);
            u32 pick = sm4sh_audio_seq_pick(sa, (s32)a[3], a[0], sm4sh_audio_event_roll(&fi));
            const char *nm = "";
            const AuPcm *p = pick != 0xFFFFFFFFu ? sm4sh_audio_sound(sa, pick, &nm) : NULL;
            fprintf(f, ",\"type\":\"play\",\"id\":\"0x%08x\",\"flags\":%u", a[0], a[1]);
            if (a[0] >> 31) fprintf(f, ",\"pick\":\"0x%08x\"", pick);
            fprintf(f, ",\"name\":\"%s\",\"frames\":%u,\"loop\":%u}\n", nm, p ? p->frames : 0, p ? p->loop : 0);
        } else if (r->ev.kind == S4_EV_SE_STOP) {
            fprintf(f, ",\"type\":\"stop\",\"id\":\"0x%08x\",\"flags\":%u}\n", a[0], a[1]);
        } else if (r->ev.kind == S4_EV_SE_INHIBIT) {
            fprintf(f, ",\"type\":\"inhibit\",\"id\":\"0x%08x\",\"frames\":%u}\n", a[0], a[1]);
        } else if (r->ev.kind == S4_EV_HIT_SE) {
            const char *nm = "";
            u32 id = sm4sh_audio_hit_sound(sa, a[0], a[1]);
            if (id != 0xFFFFFFFFu) sm4sh_audio_sound(sa, id, &nm);
            fprintf(f, ",\"type\":\"hit\",\"sfx\":%u,\"level\":%u,\"attacker\":%d,\"id\":\"0x%08x\",\"name\":\"%s\"}\n", a[0], a[1], (s32)a[2], id, nm);
        } else {   // S4_EV_COMMON_SE (sm4sh_audio.c spawn: the clank's tone, the KO voice's pick)
            const char *nm = "";
            u32 id = 0xFFFFFFFFu;
            if (a[0] == S4_COMMON_KO_VOICE && r->ev.nargs >= 3) id = sm4sh_audio_ko_voice(sa, (s32)a[2], a[1]);
            if (id != 0xFFFFFFFFu) sm4sh_audio_sound(sa, id, &nm);
            else if (a[0] == S4_COMMON_CLANK) nm = "snd_se_common_Sousatu";
            fprintf(f, ",\"type\":\"common\",\"what\":%u,\"id\":\"0x%08x\",\"name\":\"%s\"}\n", a[0], id, nm);
        }
    }
    for (const char *q = s_sfx_names; q && *q;) {   // --sfx-names
        char *e;
        u32 id = (u32)strtoul(q, &e, 0);
        if (e == q) break;
        const char *nm = "";
        const AuPcm *p = id >> 31 ? NULL : sm4sh_audio_sound(sa, id, &nm);
        fprintf(f, "{\"type\":\"name\",\"id\":\"0x%08x\",\"name\":\"%s\",\"frames\":%u,\"loop\":%u}\n", id, nm ? nm : "", p ? p->frames : 0,
                p ? p->loop : 0);
        q = *e == ',' ? e + 1 : e;
    }
    fprintf(stderr, "sm4shsim: %d sound events: %u play, %u stop, %u inhibit, %u hit, %u common\n", s_nsfx, counts[0], counts[1], counts[2],
            counts[3], counts[4]);
    sm4sh_audio_destroy(sa);
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *img = getenv("SM4SH_IMG");
    if (!img) img = SM_IMAGE_SM4SH();
    const char *inputs = NULL, *trace = NULL, *outp = NULL, *sfx_out = NULL, *wav_out = NULL, *fx_out = NULL, *fx_sweep = NULL;
    long ticks = 0;
    HarnessOpts ho = { 0 };
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--img") && i + 1 < argc) img = argv[++i];
        else if (!strcmp(argv[i], "--inputs") && i + 1 < argc) inputs = argv[++i];
        else if (!strcmp(argv[i], "--trace") && i + 1 < argc) trace = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) outp = argv[++i];
        else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) ticks = atol(argv[++i]);
        else if (!strcmp(argv[i], "--sfx-out") && i + 1 < argc) sfx_out = argv[++i];
        else if (!strcmp(argv[i], "--wav-out") && i + 1 < argc) wav_out = argv[++i];
        else if (!strcmp(argv[i], "--wav-weapons")) s_wav_weapons = true;
        else if (!strcmp(argv[i], "--wav-no-music")) s_wav_no_music = true;
        else if (!strcmp(argv[i], "--sfx-names") && i + 1 < argc) s_sfx_names = argv[++i];
        else if (!strcmp(argv[i], "--fx-out") && i + 1 < argc) fx_out = argv[++i];
        else if (!strcmp(argv[i], "--fx-sweep") && i + 1 < argc) fx_sweep = argv[++i];
#ifdef SM4SHSIM_FX
        else if (!strcmp(argv[i], "--entry-weapons")) s_entry_weapons = true;
#endif
        else if (!strcmp(argv[i], "--msc-trace") && i + 1 < argc) g_sm4sh_msc_trace = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "--msc-profile")) g_sm4sh_msc_profile = msc_profile;
        else if (!strcmp(argv[i], "--feed") && i + 1 < argc) {
            ++i;
            if (!strcmp(argv[i], "collide")) s_feed_collide = true;
            else if (!strcmp(argv[i], "hits")) s_feed_hits = true;
        }
        else if (harness_arg(&ho, argc, argv, &i)) continue;
        else die("usage: sm4shsim [--img IMG] --inputs SCRIPT --trace EXPECTED [--feed collide|hits]... [--out OUT] [--ticks N] [--msc-trace FILE] [--msc-profile] [--sfx-out FILE [--sfx-names ID,..]] [--wav-out FILE [--wav-no-music]] [--entry-weapons] " HARNESS_USAGE);
    }
    if (!inputs || !trace) die("--inputs and --trace are required");
    s_feed_entry |= ho.world_feed != NULL;
    char err[256];
    if (sm4sh_open(img, err, sizeof err)) die(err);
    load_script(inputs);
    load_trace(trace);
    load_draws(trace);
    if (!s_ntrace || s_first < 0) die("empty trace");
    if (!ticks || ticks > s_ntrace) ticks = s_ntrace;
    build_inputs(ticks);
    scan_flow();

    MatchAssets *assets = malloc(sizeof *assets);
    match_assets_init(assets);
    if (sm4sh_match_begin(assets, err, sizeof err)) die(err);
    s32 nfighters = 0;
    for (int port = 0; port < NPORTS; port++) {
        if (!s_name[port][0]) continue;
        s32 id = -1;
        for (int q = 0; q < port; q++)
            if (s_name[q][0] && !strcmp(s_name[q], s_name[port])) id = (s32)s_chr[q];
        if (id < 0) id = sm4sh_match_add_char(assets, s_name[port]);
        if (id < 0) die("fighter could not be loaded");
        s_chr[port] = (CharId)id;
        nfighters++;
    }
    // `bodies`: the players' other bodies (Rosalina's Luma, sm4sh_bodies), loaded as the app loads them ("rosetta/tico")
    static CharId s_body_chr[NPORTS];
    static bool s_has_body[NPORTS];
    for (int port = 0; s_bodies && port < NPORTS; port++) {
        if (!s_name[port][0]) continue;
        s32 kind = -1;
        for (s32 k = 0; k < SM4SH_NKINDS_V117; k++)
            if (!strcmp(kSm4shKindNamesV117[k], s_name[port])) kind = k;
        SmBodySpec b[SM_PLAYER_BODIES];
        if (kind < 0 || !sm4sh_bodies(kind, b, SM_PLAYER_BODIES - 1)) continue;
        char bn[48];
        snprintf(bn, sizeof bn, "%s/tico", s_name[port]);
        s32 id = sm4sh_match_add_char(assets, bn);
        if (id < 0) die("a body's fighter could not be loaded");
        s_body_chr[port] = (CharId)id;
        s_has_body[port] = true;
        nfighters++;
    }
    if (sm4sh_match_set_stage(assets, s_stage, err, sizeof err)) die(err);
    sm4sh_match_end(assets);

    static Sim sim;
    // the fighters, and slots for their weapons (sm4sh_weapon.h)
    sim_init(&sim, assets, 0, nfighters + SM4SH_SIM_WEAPON_SLOTS);
    if (s_stocks > 0) sim_rules_enable(&sim, s_stocks);   // (the stock rules: the KOs counted, the last stock kept in Standby)
    World *w = &sim.world;
    for (int port = 0; port < NPORTS; port++) sim_set_loadout(&sim, port, s_loadout[port]);
    OracleSource src = { oracle_get, w };
    sim.oracle = &src;
    for (int port = 0; port < NPORTS; port++) {
        if (!s_name[port][0]) continue;
        const Json *f0 = traced_fighter(s_first, port);
        if (!f0) die("a scripted fighter is missing from the trace's first record");
        Vec3 pos = jvec3(json_get(f0, "pos"));
        s32 facing = json_num(json_get(f0, "facing"), 1) < 0 ? -1 : 1;
        Entity *fe = sm4sh_spawn_created(w, s_chr[port], port, pos, facing);
        if (!fe) die("fighter not supported");
        if (s_bodies) player_add_body(w, fe, SM_BODY_LEADER);
    }
    for (int port = 0; s_bodies && port < NPORTS; port++)   // (after every player's first, as sim_start_match makes them)
        if (s_has_body[port] && !sim_add_body(&sim, port, s_body_chr[port], SM_BODY_COMPANION)) die("a body could not be spawned");

    // Weapons the match's entrance makes (Fox's Arwing) aren't simulated but take spawn numbers: the trace's
    // items first seen before GO (the probe numbers every weapon it sees; probes/TRACE.md §2.2)
    *sm4sh_weapon_serial(w) = entrance_items();
    FILE *out = outp ? fopen(outp, "w") : stdout;
    if (!out) die("cannot open output");
    if (sfx_out || wav_out) s_sfx_sim = &sim;
    if (sfx_out || wav_out || fx_sweep) sim.events = (SimEventSink){ sim_events, NULL };
#ifdef SM4SHSIM_FX
    if (fx_out) {
        s_cfx = fopen(fx_out, "w");
        s_cvfx = sm4sh_vfx_create(NULL, NULL);
        if (!s_cfx || !s_cvfx) die("--fx-out: no effect data");
        sm4sh_vfx_set_sink(s_cvfx, census_sink, NULL);
    }
    if (fx_sweep && !sweep_open(fx_sweep)) die("--fx-sweep: no effect data");
#else
    if (fx_out || fx_sweep) die("--fx-out / --fx-sweep need the sm4shsim_fx build");
#endif
    HarnessHooks hooks = { prepare, rewind_feed, write_tick, NULL };
    int rc = harness_run(&sim, &hooks, &ho, ticks, out);
#ifdef SM4SHSIM_FX
    sweep_close();
#endif
    if (out != stdout) fclose(out);
    if (wav_out) write_wav(wav_out, ticks);
    if (sfx_out) write_sfx(sfx_out);
    if (g_sm4sh_msc_profile && s_prof_runs)
        fprintf(stderr, "msc-profile: %llu runs over %ld ticks: %llu instructions (%.0f a tick, max %llu a run), %llu native calls "
                        "(%.0f a tick); %.2f us a tick, %.1f ns an instruction (natives included)\n",
                (unsigned long long)s_prof_runs, ticks, (unsigned long long)s_prof_insn, (double)s_prof_insn / (double)ticks,
                (unsigned long long)s_prof_max_insn, (unsigned long long)s_prof_sys, (double)s_prof_sys / (double)ticks,
                (double)s_prof_ns / 1000.0 / (double)ticks, (double)s_prof_ns / (double)s_prof_insn);
    return rc;
}
