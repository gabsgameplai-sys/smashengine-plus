// smfuzz — brute-force our own sims for bad states, headless (docs/FUZZ.md).
//
//   smfuzz [GAMEDATA_USAGE] --game GAME --p FIGHTER [--opp FIGHTER] [--stage NAME] [--seed S] [--seeds N]
//          [--opp-mode dummy|cpu|mash|auto] [--passes P] [--max-ticks T] [--record-dir DIR] [--no-determinism]
//   smfuzz [GAMEDATA_USAGE] --replay SCRIPT [--until T] [--shrink KEY --write OUT]
//
// One match per seed on a flat stage of the game: port 0 is the fighter under test, port 1 its opponent (the same
// fighter unless --opp names another). Port 0 plays a list of move recipes that covers the moveset: ground normals,
// smashes tapped and charged, every special on the ground and in the air in each direction, grabs, pummels and the four
// throws, shield, rolls, dodges, air dodges, taunts, ledge hangs and getups, recoveries from off the stage, and stretches
// of random mashing; the order and timings are drawn from the seed. Port 1 stands still in front of it (dummy), plays
// the CPU players' brain (cpu, level 9, engine/frontend/cpu.c) or mashes (mash); auto picks by the seed.
//
// Oracles (each a cheap check on the World between two steps; nothing here changes what the sim computes):
//   softlock        after a recipe, the fighter is probed: the state is saved, a few branches are played from it (jump,
//                   shield, a stick, an attack, and nothing) and restored. If no branch differs from doing nothing, the
//                   input was ignored; still so after 600 ticks of probing (not in hitstun, hitlag, held, dead) it is a
//                   softlock.
//   stuck_status    one status for longer than 1200 ticks (standing and crouching aside).
//   frozen_air      airborne and not moving for 240 ticks (not held, not on a ledge).
//   frozen          status, motion, animation frame and position all unchanged for 180 ticks, out of hitlag (not standing,
//                   crouching, shielding, on a ledge, down, held or dead: states that may hold a frame by design).
//   held_orphan     held or thrown for 400 ticks with no fighter in a grabbing or attacking state.
//   status_loop     40 status changes within a 300-tick window of doing nothing.
//   stuck_hitlag    hitlag over 90 ticks.
//   bind_pose       the pose the renderer draws is the skeleton's rest pose (or the motion's clip is missing) while the
//                   fighter plays a motion (fuzz_adapt.c).
//   motion_missing  SSB64, Smash 4: the motion's clip isn't loaded (the sim then holds the last pose).
//   obj_orphan      an article or item whose owner is gone, 30 ticks on.
//   obj_long_lived  an article or item alive for over 1800 ticks.
//   obj_stuck       an article or item that hasn't moved for 600 ticks, far from every fighter.
//   obj_off_blast   an article or item past the blast zone for 60 ticks.
//   nan             a non-finite or huge position, velocity or percent (fighters and objects).
//   fx_nan          an effect drawn with a non-finite or huge vertex (the app's effect adapters run headless beside the
//                   match: fuzz_vfx.c).
//   fx_off_blast    effects drawn past the blast zone for 120 ticks.
//   fx_stuck        an effect drawn at one place, far from every fighter, for 600 ticks.
//   nondeterminism  the match replayed from its recorded inputs (no probes), and again from a snapshot loaded into a
//                   fresh Sim halfway, ends on another state hash.
//   lag_overrun     landing lag or a flinch (hitstun, not tumble) longer than any game's table gives.
//   facing_flip     the facing changed in the middle of a status that doesn't turn (the mirrored-taunt, snap-back class).
//   teleport        a position jump in one tick faster than any move or launch, outside the statuses that move a fighter so.
//   stuck_invuln    intangible or invincible while standing, walking, running or falling, past the revival's grace.
//   unseen_free     the model not drawn (fuzz_adapt.c FuzzPose.hidden) for 120 ticks while standing, walking, running or falling,
//                   past the revival's grace: a hide (Ultimate's VisibilityModule::set_whole) whose show never ran.
//   release_stuck   a fighter let go by its grabber (or out of an egg) that hasn't acted, been hit or died 480 ticks on.
//   anim_snap       a joint of the drawn pose turned more than 100 degrees (in the model's space) in one tick of one motion,
//                   outside its first ticks (the blend from the last motion).
//   prop_missing    a prop the draw code decides from the fighter's state (a copy hat, a held tool) has no model to draw.
//   cam_nan, cam_offscreen, cam_stuck  the game's match camera (Melee's, Brawl's: engine/frontend/matchcam.h) went
//                   non-finite, left a fighter in play outside the frame for 90 ticks, or held still for 600 ticks while the
//                   fighters moved.
//   fx_long_lived   an effect instance (named where the adapter names them: Brawl, Ultimate) alive for 1800 frames.
// A tick that takes longer than 30 s aborts the run with exit status 3 (a hang).
//
// Output: one JSON line per finding (its first occurrence; the counts at the end), one summary line per seed. A seed
// with findings writes its inputs as a replayable script into --record-dir: the tests' scenario lines
// ("<tick> <port> <buttons> <sx> <sy> <cx> <cy>", every port, ticks from the match's first; the app's SM_DEMO_SCRIPT
// reads the same lines) plus "place" and "probe" lines. --replay plays such a script with the same oracles; --shrink
// KEY (oracle:status, e.g. softlock:0x2A) neutralises stretches of its input while the finding stays and --write
// saves what is left.
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifndef SIGALRM   // (Windows: no SIGALRM, so no hang watchdog there; alarm does nothing)
#define alarm(s) ((void)(s), 0u)
#endif

#include "assetcache.h"
#include "brawl_cam.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "cpu.h"
#include "fuzz_adapt.h"
#include "fuzz_vfx.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "matchcam.h"
#include "melee_game.h"
#undef ATTR
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#undef ATTR
#include "sm_path.h"
#include "ult_audit.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_lua.h"

#define NPORTS 4               // the most ports a match has (Half n Half: 2 .. 4 players); s_np: this match's
#define PROBE_K 40              // ticks each probe branch runs
#define SOFTLOCK_TICKS 600      // ticks of ignored input before a softlock is reported
#define STUCK_TICKS 1200
#define FROZEN_TICKS 240
#define STILL_TICKS 180         // status, motion, frame and position all unchanged (frozen)
#define HELD_TICKS 400         // (a buried, egged, sung-to or disabled fighter is held by nobody for a while by design)
#define LOOP_WINDOW 300
#define LOOP_CHANGES 40
#define OBJ_LONG 1800
#define OBJ_STILL 600
#define OBJ_OFF 60
#define TAINT_TICKS 300         // findings are not reported this long after a forced place (the fuzzer's own doing)
#define CHECK_EVERY 16          // state hashes kept for the determinism check
#define MAX_FINDS 512
#define LAND_MAX 100            // landing lag: the longest in any game's tables is well under this (lag_overrun)
#define FLINCH_MAX 150          // a flinch (hitstun short of tumble): its knockback gives well under this
#define TELEPORT_UNITS 40.0F    // canonical units in one tick (x + y) faster than any move ...
#define TELEPORT_FLY_UNITS 80.0F   // ... or launch
#define TURN_GRACE 10           // ticks into a status a facing change is the status's own (a B-reverse, a turnaround)
#define PRESS_BUFFER 12         // a press this many ticks old can still begin a move (Ultimate's buffer keeps an attack command up to
                                // precede + 1 = 11 ticks, claim ult.input.buffer-life: an ftilt tilted back 7 ticks before the last one's
                                // cancel frame begins a new one turned toward the stick, claim ult.attack.stick-lr)
#define SNAP_DEG 100.0F         // a joint turning more than this in one tick (anim_snap)
#define SNAP_GRACE 12           // ticks after a motion change (the blend into it) not compared
#define INVULN_TICKS 60         // intangible or invincible while free for this long (stuck_invuln) ...
#define REVIVE_GRACE 240        // ... this long after a revival (its invincibility)
#define UNSEEN_TICKS 120        // the model not drawn while free for this long (unseen_free)
#define RELEASE_TICKS 480       // let go and not acting for this long (release_stuck)
#define CAM_OFF_TICKS 90        // a fighter in play outside the camera's frame (cam_offscreen)
#define CAM_STILL_TICKS 600     // the camera not moving while the fighters move (cam_stuck)
#define FX_LONG 1800            // an effect instance's age (fx_long_lived)

// --- options -------------------------------------------------------------------------------------------------

typedef struct Opts {
    s32 game;                   // SmGame
    char fighter[NPORTS][32];
    s32 kind[NPORTS];
    char stage[48];
    s32 stage_idx;
    u32 seed, nseeds;
    s32 opp_mode;               // OPP_*
    s32 passes;                 // times through the recipe list per seed
    long max_ticks;
    const char *record_dir;
    const char *record;         // --record FILE: write the (last) seed's script there whatever it found
    bool determinism;
    bool fx;                    // run the effects (--no-fx: not)
    const char *replay, *shrink, *write;
    long until;
    long trace_from, trace_to;  // --trace A:B: every tick's fighters and objects on stderr (calibrating an oracle by hand)
    bool quiet;
    const char *inject;         // --inject ORACLE: a test hook that plants what the oracle looks for (its proof, ctest fuzz_inject_*)
    bool audit;                 // --audit: the missing-request audit's tally (ult_audit.h) printed after each seed (fuzz.py --audit)
    bool no_probes;             // --no-probes: a replay without its probes (as the determinism check's; a nondeterminism's cause by --trace)
    bool no_audit;              // --no-audit: Ultimate's audit hooks off (no unrealised_fx oracle)
    // the interaction families (docs/FUZZ.md §8): --interact stage|char|item|all, and mixed-game matches (a port's or the
    // stage's game named with GAME:NAME; --cross when any differs)
    s32 family;                 // FAM_*
    s32 pgame[NPORTS];          // each port's game (O.game is port 0's: the report's)
    s32 stage_game;
    bool cross;                 // fighters or the stage of more than one game
    // the item families (docs/FUZZ.md §10): the match's item switch (MatchRules.items, 1 .. 5; 0 off as every other run)
    u8 items;
    // the stage cycle (--cycle GAME:STAGE,...: research/crossgame.md §23): the match's stage first, these after it, a swap due
    // every cycle_every ticks, waiting up to cycle_defer for a safe moment (0: forced at once when it isn't safe)
    s32 ncycle;
    s32 cycle_game[7], cycle_stage[7];
    char cycle_spec[256];
    u32 cycle_every, cycle_defer;
    // Half n Half (--hnh SPEC: docs/FUZZ.md §11): 2 .. 4 players, each a pair (fighter[p] its first pick, fighter2[p] its
    // second), stage the left world (side A), stage2 the right (side B)
    bool hnh;
    char hnh_spec[256];         // "GAME:F+GAME:F,GAME:F+GAME:F[,...]": the players' pairs
    char fighter2[NPORTS][32];
    s32 kind2[NPORTS], pgame2[NPORTS];
    char stage2[48];
    bool entry;                            // a script's "entry": the entrances and the countdown played, as the session starts a match (idle_ko)
    bool hnh_flip, hnh_entry;              // the homes flipped (B, A, B, A: a script's "hnh_homes_flipped", the session's lone player in slot 2)
    s32 stage2_game, stage2_idx;
} Opts;

enum { OPP_DUMMY, OPP_CPU, OPP_MASH, OPP_AUTO, OPP_TARGET };
static const char *const kOppName[] = { "dummy", "cpu", "mash", "auto", "target" };
enum { FAM_NONE, FAM_STAGE, FAM_CHAR, FAM_ITEM, FAM_ALL, FAM_PICKUP, FAM_XPATH, FAM_COUNT };
static const char *const kFamName[] = { "none", "stage", "char", "item", "all", "pickup", "xpath" };

static Opts O;
static s32 s_np = 2;            // the ports in play (2; a Half n Half match: its players, --hnh)
static MatchAssets *A;
static const FuzzAdapter *AD;
static Sim S, S2;
static u8 *s_snap, *s_snap2;

// --- the recorded script -------------------------------------------------------------------------------------

enum { EV_PLACE = 1, EV_PROBE = 2 };
typedef struct Ev { u32 tick; u8 kind; s8 port, facing; u8 _pad; f32 x, y; } Ev;
typedef struct FzScript {
    SmPad *pad;                 // [tick][NPORTS]
    long n, cap;
    Ev *ev;
    long nev, capev;
} FzScript;
static FzScript R;                // this run's (recorded, or loaded by --replay)

static void script_reset(FzScript *s) { s->n = 0, s->nev = 0; }
static void script_pads(FzScript *s, long t, const SmPad *p)
{
    if (t >= s->cap) {
        s->cap = s->cap ? s->cap * 2 : 1 << 16;
        while (s->cap <= t) s->cap *= 2;
        s->pad = realloc(s->pad, sizeof(SmPad) * NPORTS * (size_t)s->cap);
    }
    memcpy(&s->pad[t * NPORTS], p, sizeof(SmPad) * NPORTS);
    if (t + 1 > s->n) s->n = t + 1;
}
static void script_ev(FzScript *s, Ev e)
{
    if (s->nev == s->capev) {
        s->capev = s->capev ? s->capev * 2 : 256;
        s->ev = realloc(s->ev, sizeof(Ev) * (size_t)s->capev);
    }
    s->ev[s->nev++] = e;
}

static void pad_text(const SmPad *p, char *b, size_t n)
{
    char bt[24];
    int k = 0;
    static const struct { u16 bit; char c; } kB[] = { { SM_PAD_A, 'A' }, { SM_PAD_B, 'B' }, { SM_PAD_X, 'X' }, { SM_PAD_Y, 'Y' }, { SM_PAD_Z, 'Z' },
                                                      { SM_PAD_L, 'L' }, { SM_PAD_R, 'R' }, { SM_PAD_DU, 'u' }, { SM_PAD_DD, 'd' }, { SM_PAD_DL, 'l' },
                                                      { SM_PAD_DR, 'r' } };
    for (u32 i = 0; i < sizeof kB / sizeof kB[0]; i++)
        if (p->buttons & kB[i].bit) bt[k++] = kB[i].c;
    if (!k) bt[k++] = '-';
    bt[k] = 0;
    snprintf(b, n, "%s %d %d %d %d", bt, p->sx, p->sy, p->cx, p->cy);
}

static u16 buttons_of(const char *s)
{
    u16 b = 0;
    for (const char *c = s; *c; c++)
        b |= *c == 'A' ? SM_PAD_A : *c == 'B' ? SM_PAD_B : *c == 'X' ? SM_PAD_X : *c == 'Y' ? SM_PAD_Y : *c == 'Z' ? SM_PAD_Z : *c == 'L' ? SM_PAD_L
           : *c == 'R' ? SM_PAD_R : *c == 'U' ? SM_PAD_CU : *c == 'D' ? SM_PAD_CD : *c == 'u' ? SM_PAD_DU : *c == 'd' ? SM_PAD_DD
           : *c == 'l' ? SM_PAD_DL : *c == 'r' ? SM_PAD_DR : 0;
    return b;
}

static bool fz_pad_eq(const SmPad *a, const SmPad *b) { return !memcmp(a, b, sizeof *a); }

static bool script_write(const FzScript *s, const char *path, long upto, u32 seed, s32 opp)
{
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fprintf(f, "# smfuzz repro (docs/FUZZ.md): smfuzz --replay %s\n", path);
    fprintf(f, "game %s\nfighters %s %s\nstage %s\nseed %u\nopp %s\nskip_entry\n%s", AD->name, O.fighter[0], O.fighter[1], O.stage, seed,
            kOppName[opp], O.items ? "" : "items off\n");
    if (O.inject) fprintf(f, "inject %s\n", O.inject);
    if (O.family) fprintf(f, "interact %s\n", kFamName[O.family]);
    if (O.items) fprintf(f, "items_on %d\n", O.items);
    if (O.ncycle) fprintf(f, "cycle %s %u %u\n", O.cycle_spec, O.cycle_every, O.cycle_defer);
    if (O.hnh) fprintf(f, "hnh %s\nstage2 %s\n%s", O.hnh_spec, O.stage2, O.hnh_flip ? "hnh_homes_flipped\n" : "");
    if (O.hnh && O.hnh_entry) fprintf(f, "hnh_entry\n");
    long n = upto >= 0 && upto < s->n ? upto : s->n;
    long e = 0;
    SmPad last[NPORTS];
    memset(last, 0, sizeof last);
    for (long t = 0; t < n; t++) {
        for (; e < s->nev && s->ev[e].tick <= (u32)t; e++) {
            const Ev *v = &s->ev[e];
            if (v->kind == EV_PLACE) fprintf(f, "place %u %d %.9g %.9g %d\n", v->tick, v->port, v->x, v->y, v->facing);
            else fprintf(f, "probe %u %d\n", v->tick, v->port);
        }
        for (s32 p = 0; p < s_np; p++) {
            const SmPad *q = &s->pad[t * NPORTS + p];
            if (t == 0 || !fz_pad_eq(q, &last[p])) {
                char b[64];
                pad_text(q, b, sizeof b);
                fprintf(f, "%ld %d %s\n", t, p, b);
                last[p] = *q;
            }
        }
    }
    fprintf(f, "end %ld\n", n);
    fclose(f);
    return true;
}

// --- findings ------------------------------------------------------------------------------------------------

typedef struct Find { char key[192]; u32 count; } Find;
static Find s_find[MAX_FINDS];
static s32 s_nfind;
static u32 s_seed;
static s32 s_opp;
static long s_taint_until;      // findings are suppressed before this tick (a forced place)
static long s_nfound;           // this seed's findings (first occurrences)
static const char *s_want;      // --shrink: the finding key looked for
static long s_want_tick;        // where it showed (-1 none)

static void json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; s && *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', f);
        if ((unsigned char)*s >= 0x20) fputc(*s, f);
    }
    fputc('"', f);
}

// The adapter of an entity's own game (a mixed match's fighters are each read by their game's).
static const FuzzAdapter *ade(const Entity *e)
{
    const FuzzAdapter *a = e && e->game > 0 && e->game < SM_GAME_COUNT ? fuzz_adapter(e->game) : NULL;
    return a ? a : AD;
}

// A fighter's name for reports: its kind, prefixed with its game's name in a mixed match ("melee:fox").
static const char *fighter_name(const World *w, const Entity *e)
{
    const CharData *c = e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT ? world_char(w, e->fighter.chr) : NULL;
    const char *n = c && c->name ? c->name : "?";
    if (!O.cross) return n;
    static char b[4][64];
    static s32 k;
    char *o = b[k++ & 3];
    snprintf(o, sizeof b[0], "%s:%s", ade(e)->name, n);
    return o;
}

static const char *status_name(const World *w, const Entity *e)
{
    const FuzzAdapter *a = ade(e);
    const char *n = a && a->status_name ? a->status_name(w, e) : NULL;
    return n ? n : "";
}

// Report a finding about fighter `e` (or an object: e an article, `fe` its owner fighter or NULL). Deduplicated by
// (oracle, fighter, status, motion, what): the first one is printed with its tick, the rest counted.
static void find(const World *w, long t, const char *oracle, const Entity *e, const char *what, const char *fmt, ...)
    __attribute__((format(printf, 6, 7)));
static void find(const World *w, long t, const char *oracle, const Entity *e, const char *what, const char *fmt, ...)
{
    if (t < s_taint_until || t < 30) return;
    char detail[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(detail, sizeof detail, fmt, ap);
    va_end(ap);
    FuzzPose ps;
    memset(&ps, 0, sizeof ps);
    ps.motion = -1;
    bool fighter = e && e->kind == SM_KIND_FIGHTER;
    const bool named = fighter || (e && e->kind == SM_KIND_DORMANT);   // (a split's dormant body: an object of its is filed under it)
    if (fighter && ade(e)->pose) ade(e)->pose(w, e, &ps);
    char key[192];
    snprintf(key, sizeof key, "%s|%s|%d|%d|%s", oracle, named ? fighter_name(w, e) : "-", fighter ? e->sm.id : -1, ps.motion, what ? what : "");
    if (s_want) {   // --shrink / --replay looking for one: oracle:status (status in hex or decimal; '*' any)
        char o[64];
        const char *c = strchr(s_want, ':');
        snprintf(o, sizeof o, "%.*s", c ? (int)(c - s_want) : (int)strlen(s_want), s_want);
        bool st_any = !c || !strcmp(c + 1, "*");
        if (!strcmp(o, oracle) && (st_any || (fighter && strtol(c + 1, NULL, 0) == e->sm.id)) && s_want_tick < 0) s_want_tick = t;
    }
    for (s32 i = 0; i < s_nfind; i++)
        if (!strcmp(s_find[i].key, key)) {
            s_find[i].count++;
            return;
        }
    if (s_nfind < MAX_FINDS) {
        snprintf(s_find[s_nfind].key, sizeof s_find[0].key, "%s", key);
        s_find[s_nfind++].count = 1;
    }
    s_nfound++;
    if (O.quiet) return;
    FILE *f = stdout;
    fprintf(f, "{\"type\":\"finding\",\"oracle\":\"%s\",\"game\":\"%s\",\"p1\":\"%s\",\"p2\":\"%s\",\"stage\":\"%s\",\"seed\":%u,\"opp\":\"%s\",\"tick\":%ld",
            oracle, O.cross && e ? ade(e)->name : AD->name, O.fighter[0], O.fighter[1], O.stage, s_seed, kOppName[s_opp], t);
    if (O.cross) fprintf(f, ",\"cross\":true,\"games\":\"%s>%s@%s\"", fuzz_adapter((GameId)O.pgame[0])->name, fuzz_adapter((GameId)O.pgame[1])->name,
                         fuzz_adapter((GameId)O.stage_game)->name);
    if (O.family) fprintf(f, ",\"family\":\"%s\"", kFamName[O.family]);
    if (O.hnh) fprintf(f, ",\"family\":\"hnh\",\"hnh\":\"%s\",\"stage2\":\"%s\"", O.hnh_spec, O.stage2);
    if (e) {
        fprintf(f, ",\"fighter\":");
        json_str(f, named ? fighter_name(w, e) : "-");
        fprintf(f, ",\"port\":%d,\"status\":%d,\"status_name\":", fighter ? e->fighter.port : -1, fighter ? e->sm.id : -1);
        json_str(f, fighter ? status_name(w, e) : "");
        fprintf(f, ",\"motion\":%d,\"frame\":%.3f,\"pos\":[%.6g,%.6g]", ps.motion, (double)ps.frame, (double)e->posture.pos.x, (double)e->posture.pos.y);
    }
    if (what) {
        fprintf(f, ",\"what\":");
        json_str(f, what);
    }
    fprintf(f, ",\"detail\":");
    json_str(f, detail);
    fprintf(f, "}\n");
    fflush(f);
}

// --- unrealised_fx: the missing-request audit's findings (ult_audit.h, docs/FUZZ.md §9) -------------------------------------------
//
// Ultimate's scripts and status code ask for effects, sounds, articles and visual changes; the audit hooks classify each request by what
// became of it. A request no reader takes (unbound), whose asset isn't in the data (unresolved) or that resolved and never drew
// (unrealised) is reported the first time a seed sees it: the fighter that asked, what was asked for, where. Low confidence: presentation
// only, and some are by design (known.toml). The emitters of a drawn set that drew nothing are left to the audit's report (fuzz.py --audit).

typedef struct UaPend { u32 cat, cls; char fighter[24], name[96], site[24]; u64 hash, ctx; } UaPend;
static UaPend s_ua_pend[64];
static s32 s_ua_npend;

static const char *ua_label(u64 h)
{
    static UltLabels *labels;
    static bool tried;
    if (!tried) {
        tried = true;
        char p[1024];
        snprintf(p, sizeof p, "%s/ParamLabels.csv", sm_data_dir());
        labels = ult_labels_new();
        if (ult_labels_load_csv(labels, p) <= 0) ult_labels_free(labels), labels = NULL;
    }
    return labels && h ? ult_label(labels, h) : NULL;
}

static void ua_first(void *user, u32 cat, u32 cls, const char *fighter, u64 ctx, const char *name, u64 hash, const char *site)
{
    (void)user;
    if (cls != UA_UNBOUND && cls != UA_UNRESOLVED && cls != UA_UNREALISED) return;
    if (!strcmp(site, "vfx:emitter") || s_ua_npend >= (s32)SM_ARRAY_COUNT(s_ua_pend)) return;
    UaPend *p = &s_ua_pend[s_ua_npend++];
    p->cat = cat, p->cls = cls, p->hash = hash, p->ctx = ctx;
    snprintf(p->fighter, sizeof p->fighter, "%s", fighter);
    snprintf(p->name, sizeof p->name, "%s", name);
    snprintf(p->site, sizeof p->site, "%s", site);
}

static void ua_flush(const World *w, long t)
{
    for (s32 i = 0; i < s_ua_npend; i++) {
        const UaPend *p = &s_ua_pend[i];
        const Entity *e = NULL;
        for (s32 k = 0; k < w->nentities && !e; k++) {
            const Entity *o = &w->entities[k];
            if (o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, o)->base.name, p->fighter)) e = o;
        }
        char hb[24], what[160];
        const char *hl = ua_label(p->hash);
        if (!hl && p->hash) snprintf(hb, sizeof hb, "0x%010llx", (unsigned long long)p->hash), hl = hb;
        snprintf(what, sizeof what, "%s %s %s", ult_audit_cat_name(p->cat), ult_audit_cls_name(p->cls), p->cls == UA_UNRESOLVED || !p->name[0] ? (hl ? hl : "?") : p->name);
        const char *ml = p->ctx & UA_CTX_STATUS ? NULL : ua_label(p->ctx);
        find(w, t, "unrealised_fx", e, what, "%s asked %s%s%s at %s (%s%s)", p->fighter, p->name[0] ? p->name : "", hl && p->name[0] ? " " : "", hl ? hl : "", p->site,
             p->ctx & UA_CTX_STATUS ? "status/kind " : "motion ", ml ? ml : "");
    }
    s_ua_npend = 0;
}

// The audit on for an Ultimate match (the oracle's feed), reset per seed; --inject unrealised_fx plants an unresolved effect at tick 100.
static void ua_seed_start(void)
{
    s_ua_npend = 0;
    bool ult = false;
    for (s32 p = 0; p < NPORTS; p++) ult |= O.pgame[p] == SM_GAME_ULTIMATE;
    if (!ult || O.no_audit) return;
    ult_audit_enable(NULL);
    ult_audit_reset();
    ult_audit_on_first(ua_first, NULL);
}

static void ua_tick(const World *w, long t)
{
    if (!g_ult_audit) return;
    if (O.inject && !strcmp(O.inject, "unrealised_fx") && t == 100) {
        const Entity *e = player_active_c(w, 0);
        if (e && e->game == SM_GAME_ULTIMATE) ult_audit_note(UA_EFFECT, UA_UNRESOLVED, ult_char(w, e)->base.name, 0, "", ult_hash40("inject_missing_effect"), "inject");
    }
    if (s_ua_npend) ua_flush(w, t);
}

// --audit: the seed's tally on stdout (fuzz.py --audit aggregates the roster's).
static void ua_seed_end(void)
{
    if (O.audit && g_ult_audit) ult_audit_dump(stdout);
    fflush(stdout);
}

// --- the stage -----------------------------------------------------------------------------------------------

typedef struct StageInfo {
    bool ok;
    Vec2 ledge[2];              // [0] left, [1] right: the main floor's grabbable ends
    f32 cx, floor_y;
    StageRect blast;
    f32 unit;                   // game units in one canonical unit
    bool plat;                  // a drop-through platform: [plat_a, plat_b] (the lowest; platform recipes)
    Vec2 plat_a, plat_b;
    StageRect bounds;           // the collision geometry's extent (the interaction recipes: under the stage)
} StageInfo;
// The stage as each game of the match sees it (its own units: a mixed match's fighters keep their game's units, the
// stage's view is scaled for each). G is port 0's game's: the driver's placing, the effects and the camera use it;
// an entity's oracles use its own game's (gi).
// In a split (Half n Half) each side's stage has its own: GGS[side] (side B's read with side B's stage in place).
static StageInfo GGS[2][SM_GAME_COUNT];
#define GG (GGS[0])
#define G (GG[O.game])
static const StageInfo *gi(const Entity *e)
{
    if (e && e->side == 1 && e->game > 0 && e->game < SM_GAME_COUNT && GGS[1][e->game].ok) return &GGS[1][e->game];
    return e && e->game > 0 && e->game < SM_GAME_COUNT && GG[e->game].ok ? &GG[e->game] : &G;
}

// The highest solid floor under x (a polyline rising between its ends, a block standing on the main floor: SSB64 Peach's
// Castle's tower), or `none` when no solid floor spans x.
static f32 solid_floor_at(const Stage *st, f32 x, f32 none)
{
    f32 best = none;
    bool any = false;
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR || !stage_line_on(st, l) || stage_line_absent(st, l) || (stage_line_flags(st, l, 0) & SM_SURF_PASS)) continue;
        for (s32 sg = 0; sg < stage_line_nsegs(st, l); sg++) {
            Vec2 p = stage_line_vert(st, l, sg), q = stage_line_vert(st, l, sg + 1);
            if (p.x > q.x) { Vec2 c = p; p = q; q = c; }
            if (x < p.x || x > q.x || q.x - p.x < 0.001F) continue;
            f32 y = p.y + (q.y - p.y) * ((x - p.x) / (q.x - p.x));
            if (!any || y > best) best = y, any = true;
        }
    }
    return best;
}

static void stage_info_game(const World *w, GameId game, s32 side)
{
    StageInfo *gp = &GGS[side][game];
#undef G
#define G (*gp)
    memset(&G, 0, sizeof G);
    const Stage *s0 = world_stage_for(w, game);
    if (!s0) return;
    Stage st = world_stage_view_for(w, game);
    G.bounds = st.bounds;
    f32 best = -1.0F;
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        Vec2 a = stage_line_end(&st, l, false), b = stage_line_end(&st, l, true);
        if (b.x - a.x > best) {
            best = b.x - a.x;
            G.ledge[0] = a, G.ledge[1] = b;
        }
    }
    // (a main floor stored as several lines joined end to end, Brawl's Smashville: its ends are the chain's, not the longest
    // piece's; a ledge in the middle of the stage put RS_UNDER's fighter inside the stage's block)
    for (s32 l = 0, guard = 0; l < st.nlines && guard < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        Vec2 a = stage_line_end(&st, l, false), b = stage_line_end(&st, l, true);
        if (b.x - a.x != best) continue;
        for (s32 k = st.lines[l].prev; k >= 0 && k < st.nlines && guard++ < st.nlines && st.lines[k].kind == SM_LINE_FLOOR && stage_line_on(&st, k); k = st.lines[k].prev)
            G.ledge[0] = stage_line_end(&st, k, false);
        for (s32 k = st.lines[l].next; k >= 0 && k < st.nlines && guard++ < st.nlines && st.lines[k].kind == SM_LINE_FLOOR && stage_line_on(&st, k); k = st.lines[k].next)
            G.ledge[1] = stage_line_end(&st, k, true);
        break;
    }
    G.ok = best > 0.0F;
    G.cx = (G.ledge[0].x + G.ledge[1].x) * 0.5F;
    G.floor_y = G.ledge[0].y > G.ledge[1].y ? G.ledge[0].y : G.ledge[1].y;
    // (the highest solid floor over the centre: a polyline rising between its ends or a block standing on the main floor,
    // SSB64 Peach's Castle's tower; a fighter put at the centre stands on it, not inside it)
    {
        f32 y = solid_floor_at(&st, G.cx, G.floor_y);
        if (y > G.floor_y) G.floor_y = y;
    }
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l) || !(stage_line_flags(&st, l, 0) & SM_SURF_PASS)) continue;
        Vec2 a = stage_line_end(&st, l, false), b = stage_line_end(&st, l, true);
        if (b.x - a.x < 1.0F || a.y <= G.floor_y + 1.0F) continue;
        if (!G.plat || a.y < G.plat_a.y) G.plat = true, G.plat_a = a, G.plat_b = b;
    }
    G.blast = s0->blast;
    f32 sc = sm_game_scale(world_assets(w), game, w->rules.xg_size);
    G.unit = sc > 0.0F ? 1.0F / sc : 1.0F;
#undef G
#define G (GG[O.game])
}

static void stage_info(const World *w, const Entity *e)
{
    (void)e;
    memset(GGS, 0, sizeof GGS);
    for (s32 g = 1; g < SM_GAME_COUNT; g++)
        if (world_assets(w)->games[g]) stage_info_game(w, (GameId)g, 0);
    if (!w->split.on) return;
    // side B: its stage put in place for the reading and taken back out (the state's bytes are as they were)
    World *ww = (World *)w;
    split_side_as(ww, 1);
    for (s32 g = 1; g < SM_GAME_COUNT; g++)
        if (world_assets(w)->games[g]) stage_info_game(w, (GameId)g, 1);
    split_side_as(ww, 0);
}

// --- recipes -------------------------------------------------------------------------------------------------
// A step holds buttons and sticks for [at, at + len) of the recipe; x is forward-relative (+ toward the opponent, or
// toward the stage from a ledge or off the stage). rep > 0: the buttons are pressed only on the first half of each rep
// ticks (mashing).

typedef struct Step { u16 at, len; u16 b; s8 sx, sy, cx, cy; u8 rep; } Step;
enum { RS_GROUND, RS_LEDGE, RS_OFF, RS_MASH, RS_PLAT, RS_ABOVE,
       // the interaction families' starts (docs/FUZZ.md §8)
       RS_EDGE,      // on the stage at a ledge, facing out (forward: off the stage)
       RS_WALL,      // off the stage below a ledge, beside the stage's side, facing it
       RS_UNDER,     // under the stage, near a ledge, facing out
       RS_FLOOR,     // on a random floor of the stage (its moving floors, slopes and platforms included)
       RS_BLAST,     // near a side blast zone, facing the stage
       RS_BLASTTOP,  // just under the top blast zone above the stage
       RS_BLASTLOW,  // low off the stage, near the bottom blast zone
       RS_TRUMP,     // the opponent hangs on a ledge first; then placed to catch the same ledge
       RS_GUARD,     // the opponent hangs on a ledge first; then on the stage at that ledge facing out
       RS_FAR,       // on the stage 45 units from the opponent, facing it (projectiles, items)
       RS_ITEM };    // the item families: beside the nearest item the spawner made, facing it (waits for one; docs/FUZZ.md §10)
// flags or'ed into Recipe.start: random pads (a mash) for its length; the opponent shoots at it (a reflect, a shield)
#define RF_RND 0x80
#define RF_RECV 0x40
// the steps' timing drawn over 0 .. 39 ticks instead of 0 .. 3 (every step, the first too): a defence's lead, a grab's moment (xpath)
#define RF_WIDE 0x20
#define RSTART(r) ((r)->start & 0x1F)
typedef struct Recipe { const char *name; u8 start; u16 len; Step s[8]; } Recipe;

#define A_ SM_PAD_A
#define B_ SM_PAD_B
#define X_ SM_PAD_X
#define Z_ SM_PAD_Z
#define R_ SM_PAD_R
#define JUMP { 0, 5, X_, 0, 0, 0, 0, 0 }
static const Recipe kRecipes[] = {
    // ground normals
    { "jab", RS_GROUND, 30, { { 0, 2, A_, 0, 0, 0, 0, 0 } } },
    { "jab_combo", RS_GROUND, 50, { { 0, 2, A_, 0, 0, 0, 0, 0 }, { 8, 2, A_, 0, 0, 0, 0, 0 }, { 16, 2, A_, 0, 0, 0, 0, 0 }, { 24, 2, A_, 0, 0, 0, 0, 0 } } },
    { "jab_rapid", RS_GROUND, 80, { { 0, 70, A_, 0, 0, 0, 0, 4 } } },
    { "ftilt", RS_GROUND, 40, { { 0, 6, 0, 70, 0, 0, 0, 0 }, { 3, 3, A_, 70, 0, 0, 0, 0 } } },
    { "utilt", RS_GROUND, 40, { { 0, 6, 0, 0, 70, 0, 0, 0 }, { 3, 3, A_, 0, 70, 0, 0, 0 } } },
    { "dtilt", RS_GROUND, 40, { { 0, 8, 0, 0, -90, 0, 0, 0 }, { 4, 3, A_, 0, -90, 0, 0, 0 } } },
    { "dash_attack", RS_GROUND, 50, { { 0, 12, 0, 127, 0, 0, 0, 0 }, { 10, 3, A_, 127, 0, 0, 0, 0 } } },
    // smashes
    { "fsmash", RS_GROUND, 60, { { 0, 3, A_, 127, 0, 0, 0, 0 } } },
    { "bsmash_turn", RS_GROUND, 60, { { 0, 3, A_, -127, 0, 0, 0, 0 } } },
    { "usmash", RS_GROUND, 60, { { 0, 3, A_, 0, 127, 0, 0, 0 } } },
    { "dsmash", RS_GROUND, 60, { { 0, 3, A_, 0, -127, 0, 0, 0 } } },
    { "fsmash_cstick", RS_GROUND, 60, { { 0, 3, 0, 0, 0, 127, 0, 0 } } },
    { "dsmash_cstick", RS_GROUND, 60, { { 0, 3, 0, 0, 0, 0, -127, 0 } } },
    { "fsmash_charge", RS_GROUND, 110, { { 0, 3, A_, 127, 0, 0, 0, 0 }, { 3, 60, A_, 0, 0, 0, 0, 0 } } },
    { "usmash_charge", RS_GROUND, 110, { { 0, 3, A_, 0, 127, 0, 0, 0 }, { 3, 60, A_, 0, 0, 0, 0, 0 } } },
    { "dsmash_charge", RS_GROUND, 110, { { 0, 3, A_, 0, -127, 0, 0, 0 }, { 3, 60, A_, 0, 0, 0, 0, 0 } } },
    // specials on the ground
    { "nb", RS_GROUND, 70, { { 0, 2, B_, 0, 0, 0, 0, 0 } } },
    { "nb_hold", RS_GROUND, 150, { { 0, 120, B_, 0, 0, 0, 0, 0 } } },
    { "nb_twice", RS_GROUND, 90, { { 0, 2, B_, 0, 0, 0, 0, 0 }, { 30, 2, B_, 0, 0, 0, 0, 0 } } },
    { "nb_cancel", RS_GROUND, 80, { { 0, 2, B_, 0, 0, 0, 0, 0 }, { 25, 3, R_, 0, 0, 0, 0, 0 } } },
    { "sb_fwd", RS_GROUND, 90, { { 0, 3, B_, 127, 0, 0, 0, 0 } } },
    { "sb_back", RS_GROUND, 90, { { 0, 3, B_, -127, 0, 0, 0, 0 } } },
    { "sb_followup", RS_GROUND, 110, { { 0, 3, B_, 127, 0, 0, 0, 0 }, { 14, 2, B_, 127, 0, 0, 0, 0 }, { 28, 2, B_, 0, 127, 0, 0, 0 }, { 44, 2, B_, 0, 0, 0, 0, 0 } } },
    { "sb_hold", RS_GROUND, 130, { { 0, 100, B_, 127, 0, 0, 0, 0 } } },
    { "ub", RS_GROUND, 150, { { 0, 3, B_, 0, 127, 0, 0, 0 }, { 10, 60, 0, 60, 0, 0, 0, 0 } } },
    { "ub_mash", RS_GROUND, 150, { { 0, 80, B_, 0, 127, 0, 0, 4 } } },
    { "db", RS_GROUND, 100, { { 0, 3, B_, 0, -127, 0, 0, 0 } } },
    { "db_hold", RS_GROUND, 130, { { 0, 100, B_, 0, -127, 0, 0, 0 } } },
    { "db_twice", RS_GROUND, 100, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 30, 3, B_, 0, -127, 0, 0, 0 } } },
    // grabs and throws
    { "grab", RS_GROUND, 60, { { 0, 2, Z_, 0, 0, 0, 0, 0 } } },
    { "dash_grab", RS_GROUND, 70, { { 0, 12, 0, 127, 0, 0, 0, 0 }, { 10, 2, Z_, 127, 0, 0, 0, 0 } } },
    { "pummel", RS_GROUND, 80, { { 0, 2, Z_, 0, 0, 0, 0, 0 }, { 14, 2, A_, 0, 0, 0, 0, 0 }, { 28, 2, A_, 0, 0, 0, 0, 0 } } },
    { "fthrow", RS_GROUND, 120, { { 0, 2, Z_, 0, 0, 0, 0, 0 }, { 16, 4, 0, 127, 0, 0, 0, 0 } } },
    { "bthrow", RS_GROUND, 120, { { 0, 2, Z_, 0, 0, 0, 0, 0 }, { 16, 4, 0, -127, 0, 0, 0, 0 } } },
    { "uthrow", RS_GROUND, 120, { { 0, 2, Z_, 0, 0, 0, 0, 0 }, { 16, 4, 0, 0, 127, 0, 0, 0 } } },
    { "dthrow", RS_GROUND, 120, { { 0, 2, Z_, 0, 0, 0, 0, 0 }, { 16, 4, 0, 0, -127, 0, 0, 0 } } },
    { "grab_hold", RS_GROUND, 400, { { 0, 2, Z_, 0, 0, 0, 0, 0 } } },
    // shield and dodges
    { "shield", RS_GROUND, 80, { { 0, 60, R_, 0, 0, 0, 0, 0 } } },
    { "roll_f", RS_GROUND, 60, { { 0, 12, R_, 0, 0, 0, 0, 0 }, { 6, 4, R_, 127, 0, 0, 0, 0 } } },
    { "roll_b", RS_GROUND, 60, { { 0, 12, R_, 0, 0, 0, 0, 0 }, { 6, 4, R_, -127, 0, 0, 0, 0 } } },
    { "spotdodge", RS_GROUND, 60, { { 0, 12, R_, 0, 0, 0, 0, 0 }, { 6, 4, R_, 0, -127, 0, 0, 0 } } },
    { "shield_jump", RS_GROUND, 60, { { 0, 12, R_, 0, 0, 0, 0, 0 }, { 10, 3, X_ | R_, 0, 0, 0, 0, 0 } } },
    { "shield_grab", RS_GROUND, 70, { { 0, 12, R_, 0, 0, 0, 0, 0 }, { 10, 2, A_ | R_, 0, 0, 0, 0, 0 } } },
    { "shield_hold_long", RS_GROUND, 500, { { 0, 480, R_, 0, 0, 0, 0, 0 } } },
    // taunts and movement
    { "taunt_up", RS_GROUND, 160, { { 0, 2, SM_PAD_DU, 0, 0, 0, 0, 0 } } },
    { "taunt_side", RS_GROUND, 160, { { 0, 2, SM_PAD_DR, 0, 0, 0, 0, 0 } } },
    { "taunt_down", RS_GROUND, 160, { { 0, 2, SM_PAD_DD, 0, 0, 0, 0, 0 } } },
    { "crouch", RS_GROUND, 60, { { 0, 50, 0, 0, -127, 0, 0, 0 } } },
    { "run_turn", RS_GROUND, 60, { { 0, 20, 0, 127, 0, 0, 0, 0 }, { 20, 12, 0, -127, 0, 0, 0, 0 } } },
    { "dash_turn", RS_GROUND, 50, { { 0, 5, 0, 127, 0, 0, 0, 0 }, { 5, 10, 0, -127, 0, 0, 0, 0 } } },
    { "walk_turn", RS_GROUND, 60, { { 0, 20, 0, 50, 0, 0, 0, 0 }, { 20, 20, 0, -50, 0, 0, 0, 0 } } },
    { "crawl", RS_GROUND, 70, { { 0, 10, 0, 0, -127, 0, 0, 0 }, { 10, 40, 0, 95, -100, 0, 0, 0 } } },
    { "crawl_back", RS_GROUND, 70, { { 0, 10, 0, 0, -127, 0, 0, 0 }, { 10, 40, 0, -95, -100, 0, 0, 0 } } },
    { "taunt_left", RS_GROUND, 160, { { 0, 2, SM_PAD_DL, 0, 0, 0, 0, 0 } } },
    { "tech_mash", RS_GROUND, 240, { { 0, 240, R_, 0, 0, 0, 0, 20 } } },
    // the fighter's own items (Peach's turnips, Link's bombs, Diddy's banana ...): made with a special, then thrown,
    // dropped and picked up again (no-ops for a fighter whose specials make none)
    { "db_throw", RS_GROUND, 110, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 3, A_, 127, 0, 0, 0, 0 } } },
    { "db_throw_up", RS_GROUND, 110, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 3, A_, 0, 127, 0, 0, 0 } } },
    { "db_drop_pick", RS_GROUND, 170, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 2, Z_, 0, 0, 0, 0, 0 }, { 80, 2, A_, 0, 0, 0, 0, 0 }, { 115, 3, A_, 127, 0, 0, 0, 0 } } },
    { "nb_throw", RS_GROUND, 110, { { 0, 3, B_, 0, 0, 0, 0, 0 }, { 45, 3, A_, 127, 0, 0, 0, 0 } } },
    { "air_db_throw", RS_GROUND, 120, { JUMP, { 10, 3, B_, 0, -127, 0, 0, 0 }, { 40, 3, A_, 127, 0, 0, 0, 0 } } },
    { "db_dash_throw", RS_GROUND, 130, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 14, 0, 127, 0, 0, 0, 0 }, { 57, 3, A_, 127, 0, 0, 0, 0 } } },
    { "jc_usmash", RS_GROUND, 60, { { 0, 2, X_, 0, 0, 0, 0, 0 }, { 1, 3, 0, 0, 0, 0, 127, 0 } } },
    // aerials (a full hop first)
    { "nair", RS_GROUND, 90, { JUMP, { 12, 2, A_, 0, 0, 0, 0, 0 } } },
    { "fair", RS_GROUND, 90, { JUMP, { 12, 3, 0, 0, 0, 127, 0, 0 } } },
    { "bair", RS_GROUND, 90, { JUMP, { 12, 3, 0, 0, 0, -127, 0, 0 } } },
    { "uair", RS_GROUND, 90, { JUMP, { 12, 3, 0, 0, 0, 0, 127, 0 } } },
    { "dair", RS_GROUND, 90, { JUMP, { 12, 3, 0, 0, 0, 0, -127, 0 } } },
    { "sh_fair_ff", RS_GROUND, 70, { { 0, 2, X_, 0, 0, 0, 0, 0 }, { 5, 3, 0, 0, 0, 127, 0, 0 }, { 16, 10, 0, 0, -127, 0, 0, 0 } } },
    { "airdodge", RS_GROUND, 90, { JUMP, { 14, 3, R_, 0, 0, 0, 0, 0 } } },
    { "airdodge_dir", RS_GROUND, 90, { JUMP, { 14, 3, R_, 90, -90, 0, 0, 0 } } },
    { "air_nb", RS_GROUND, 110, { JUMP, { 12, 3, B_, 0, 0, 0, 0, 0 } } },
    { "air_sb", RS_GROUND, 110, { JUMP, { 12, 3, B_, 127, 0, 0, 0, 0 } } },
    { "air_sb_back", RS_GROUND, 110, { JUMP, { 12, 3, B_, -127, 0, 0, 0, 0 } } },
    { "air_ub", RS_GROUND, 150, { JUMP, { 12, 3, B_, 0, 127, 0, 0, 0 } } },
    { "air_db", RS_GROUND, 120, { JUMP, { 12, 3, B_, 0, -127, 0, 0, 0 } } },
    { "air_db_hold", RS_GROUND, 140, { JUMP, { 12, 100, B_, 0, -127, 0, 0, 0 } } },
    { "double_jump_ub", RS_GROUND, 160, { JUMP, { 22, 3, X_, 0, 0, 0, 0, 0 }, { 34, 3, B_, 0, 127, 0, 0, 0 } } },
    { "aerial_land", RS_GROUND, 70, { { 0, 2, X_, 0, 0, 0, 0, 0 }, { 6, 3, 0, 0, 0, 0, -127, 0 } } },
    // the ledge: placed to catch it, then a getup (or hang, or drop and recover)
    { "ledge_hang", RS_LEDGE, 700, { { 0, 0, 0, 0, 0, 0, 0, 0 } } },
    { "ledge_climb", RS_LEDGE, 80, { { 10, 4, 0, 127, 0, 0, 0, 0 } } },
    { "ledge_attack", RS_LEDGE, 80, { { 10, 2, A_, 0, 0, 0, 0, 0 } } },
    { "ledge_jump", RS_LEDGE, 80, { { 10, 3, X_, 0, 0, 0, 0, 0 } } },
    { "ledge_roll", RS_LEDGE, 80, { { 10, 3, R_, 0, 0, 0, 0, 0 } } },
    { "ledge_climb_late", RS_LEDGE, 220, { { 130, 4, 0, 127, 0, 0, 0, 0 } } },
    { "ledge_attack_late", RS_LEDGE, 220, { { 130, 2, A_, 0, 0, 0, 0, 0 } } },
    { "ledge_jump_aerial", RS_LEDGE, 110, { { 10, 3, X_, 0, 0, 0, 0, 0 }, { 24, 3, 0, 0, 0, 127, 0, 0 } } },
    { "ledge_drop_regrab", RS_LEDGE, 160, { { 10, 3, 0, 0, -127, 0, 0, 0 }, { 30, 3, X_, 0, 0, 0, 0, 0 }, { 33, 60, 0, 60, 0, 0, 0, 0 } } },
    { "ledge_drop_ub", RS_LEDGE, 160, { { 10, 4, 0, 0, -127, 0, 0, 0 }, { 26, 3, X_, 30, 0, 0, 0, 0 }, { 38, 3, B_, 0, 127, 0, 0, 0 }, { 41, 60, 0, 80, 0, 0, 0, 0 } } },
    // recoveries from off the stage
    { "recover_ub", RS_OFF, 200, { { 0, 3, X_, 100, 0, 0, 0, 0 }, { 12, 3, B_, 60, 110, 0, 0, 0 }, { 15, 120, 0, 100, 0, 0, 0, 0 } } },
    { "recover_sb", RS_OFF, 200, { { 0, 3, X_, 100, 0, 0, 0, 0 }, { 12, 3, B_, 127, 0, 0, 0, 0 }, { 15, 30, 0, 100, 0, 0, 0, 0 }, { 50, 3, B_, 0, 127, 0, 0, 0 } } },
    { "recover_airdodge", RS_OFF, 200, { { 0, 3, X_, 100, 0, 0, 0, 0 }, { 14, 3, R_, 90, 90, 0, 0, 0 }, { 17, 100, 0, 100, 0, 0, 0, 0 } } },
    // a drop-through platform (none on the default flat stages: fuzz.py's platform seed plays these on one with platforms)
    { "platform_drop", RS_PLAT, 90, { { 6, 3, 0, 0, -127, 0, 0, 0 } } },
    { "platform_drop_aerial", RS_PLAT, 100, { { 6, 3, 0, 0, -127, 0, 0, 0 }, { 16, 3, 0, 0, 0, 0, -127, 0 } } },
    { "platform_shield_drop", RS_PLAT, 90, { { 0, 20, R_, 0, 0, 0, 0, 0 }, { 14, 4, R_, 0, -127, 0, 0, 0 } } },
    // falling onto the opponent's head and jumping off it (the footstool: Brawl, Smash 4, Ultimate)
    { "footstool", RS_ABOVE, 90, { { 2, 40, X_, 0, 0, 0, 0, 6 } } },
    // random mashing
    { "mash", RS_MASH, 180, { { 0, 0, 0, 0, 0, 0, 0, 0 } } },
};
#define NRECIPES ((s32)(sizeof kRecipes / sizeof kRecipes[0]))

// --- the interaction families' recipes (--interact; docs/FUZZ.md §8) -------------------------------------------
// Forward-relative x as above: from RS_EDGE, RS_UNDER and RS_GUARD forward is off the stage, from RS_WALL and RS_BLAST
// toward it.

// stage and character: terrain under, beside and over the fighter, the stage's moving parts and its blast zones
static const Recipe kStageRecipes[] = {
    { "edge_dash_attack", RS_EDGE, 70, { { 0, 12, 0, 127, 0, 0, 0, 0 }, { 6, 3, A_, 127, 0, 0, 0, 0 } } },
    { "edge_fsmash", RS_EDGE, 60, { { 0, 3, A_, 127, 0, 0, 0, 0 } } },
    { "edge_dsmash", RS_EDGE, 60, { { 0, 3, A_, 0, -127, 0, 0, 0 } } },
    { "edge_roll", RS_EDGE, 60, { { 0, 12, R_, 0, 0, 0, 0, 0 }, { 6, 4, R_, 127, 0, 0, 0, 0 } } },
    { "edge_sb", RS_EDGE, 140, { { 0, 3, B_, 127, 0, 0, 0, 0 }, { 20, 110, 0, -90, 0, 0, 0, 0 } } },
    { "edge_nb", RS_EDGE, 90, { { 0, 2, B_, 0, 0, 0, 0, 0 } } },
    { "edge_ub", RS_EDGE, 160, { { 0, 3, B_, 0, 127, 0, 0, 0 }, { 10, 120, 0, -60, 0, 0, 0, 0 } } },
    { "edge_db", RS_EDGE, 110, { { 0, 3, B_, 0, -127, 0, 0, 0 } } },
    { "edge_walk_off_ub", RS_EDGE, 220, { { 0, 25, 0, 60, 0, 0, 0, 0 }, { 30, 3, X_, -60, 0, 0, 0, 0 }, { 45, 3, B_, -60, 110, 0, 0, 0 }, { 48, 150, 0, -80, 0, 0, 0, 0 } } },
    { "edge_mash", RS_EDGE | RF_RND, 160, { { 0, 0, 0, 0, 0, 0, 0, 0 } } },
    { "wall_ub", RS_WALL, 200, { { 0, 3, B_, 60, 110, 0, 0, 0 }, { 3, 160, 0, 100, 0, 0, 0, 0 } } },
    { "wall_ub_up", RS_WALL, 200, { { 0, 3, B_, 0, 127, 0, 0, 0 }, { 3, 160, 0, 127, 0, 0, 0, 0 } } },
    { "wall_sb", RS_WALL, 200, { { 0, 3, B_, 127, 0, 0, 0, 0 }, { 3, 40, 0, 127, 0, 0, 0, 0 }, { 60, 3, B_, 0, 127, 0, 0, 0 }, { 63, 120, 0, 100, 0, 0, 0, 0 } } },
    { "wall_airdodge", RS_WALL, 160, { { 0, 3, R_, 127, 40, 0, 0, 0 }, { 20, 120, 0, 100, 0, 0, 0, 0 } } },
    { "wall_nb", RS_WALL, 170, { { 0, 2, B_, 0, 0, 0, 0, 0 }, { 30, 3, B_, 60, 110, 0, 0, 0 }, { 33, 120, 0, 100, 0, 0, 0, 0 } } },
    { "wall_jump", RS_WALL, 200, { { 0, 6, 0, 127, 0, 0, 0, 0 }, { 6, 6, 0, -127, 0, 0, 0, 0 }, { 12, 6, 0, 127, 0, 0, 0, 0 }, { 18, 6, 0, -127, 0, 0, 0, 0 },
                                   { 30, 3, B_, 60, 110, 0, 0, 0 }, { 33, 150, 0, 100, 0, 0, 0, 0 } } },
    { "wall_fair", RS_WALL, 170, { { 0, 3, 0, 0, 0, 127, 0, 0 }, { 12, 3, X_, 0, 0, 0, 0, 0 }, { 22, 3, B_, 60, 110, 0, 0, 0 }, { 25, 130, 0, 100, 0, 0, 0, 0 } } },
    { "under_ub", RS_UNDER, 200, { { 0, 3, B_, 0, 127, 0, 0, 0 }, { 3, 150, 0, 40, 0, 0, 0, 0 } } },
    { "under_jump_uair", RS_UNDER, 170, { { 0, 3, X_, 0, 0, 0, 0, 0 }, { 8, 3, 0, 0, 0, 0, 127, 0 }, { 30, 3, B_, 127, 110, 0, 0, 0 }, { 33, 120, 0, 127, 0, 0, 0, 0 } } },
    { "under_sb_in", RS_UNDER, 170, { { 0, 3, B_, -127, 0, 0, 0, 0 }, { 40, 3, B_, 127, 110, 0, 0, 0 }, { 43, 120, 0, 127, 0, 0, 0, 0 } } },
    { "floor_wait", RS_FLOOR, 300, { { 0, 0, 0, 0, 0, 0, 0, 0 } } },
    { "floor_mash", RS_FLOOR | RF_RND, 240, { { 0, 0, 0, 0, 0, 0, 0, 0 } } },
    { "floor_dash", RS_FLOOR, 120, { { 0, 30, 0, 127, 0, 0, 0, 0 }, { 30, 30, 0, -127, 0, 0, 0, 0 }, { 60, 30, 0, 127, 0, 0, 0, 0 } } },
    { "floor_dsmash", RS_FLOOR, 70, { { 0, 3, A_, 0, -127, 0, 0, 0 } } },
    { "floor_ub", RS_FLOOR, 170, { { 0, 3, B_, 0, 127, 0, 0, 0 }, { 3, 130, 0, 60, 0, 0, 0, 0 } } },
    { "floor_sb", RS_FLOOR, 140, { { 0, 3, B_, 127, 0, 0, 0, 0 } } },
    { "floor_db", RS_FLOOR, 120, { { 0, 3, B_, 0, -127, 0, 0, 0 } } },
    { "floor_nb", RS_FLOOR, 90, { { 0, 3, B_, 0, 0, 0, 0, 0 } } },
    { "floor_drop", RS_FLOOR, 90, { { 0, 10, 0, 0, -127, 0, 0, 0 } } },
    { "floor_shield_roll", RS_FLOOR, 120, { { 0, 30, R_, 0, 0, 0, 0, 0 }, { 20, 4, R_, 127, 0, 0, 0, 0 } } },
    { "floor_jump_dair", RS_FLOOR, 110, { JUMP, { 12, 3, 0, 0, 0, 0, -127, 0 } } },
    { "blast_side_ub", RS_BLAST, 260, { { 0, 3, X_, 100, 0, 0, 0, 0 }, { 10, 3, B_, 60, 110, 0, 0, 0 }, { 13, 240, 0, 100, 0, 0, 0, 0 } } },
    { "blast_side_drift", RS_BLAST, 200, { { 0, 190, 0, -127, 0, 0, 0, 0 } } },
    { "blast_top_fall", RS_BLASTTOP, 260, { { 0, 250, 0, 0, -127, 0, 0, 0 } } },
    { "blast_top_ub", RS_BLASTTOP, 260, { { 0, 3, B_, 0, 127, 0, 0, 0 }, { 3, 250, 0, 0, 0, 0, 0, 0 } } },
    { "blast_low_ub", RS_BLASTLOW, 220, { { 0, 3, X_, 0, 0, 0, 0, 0 }, { 8, 3, B_, 60, 127, 0, 0, 0 }, { 11, 200, 0, 100, 0, 0, 0, 0 } } },
};
#define NSTAGE_RECIPES ((s32)(sizeof kStageRecipes / sizeof kStageRecipes[0]))

// character and character: the ledge shared (trump, edge guard) and moves chained onto a target in the state the
// first put it in (buried, asleep, frozen, down, grabbed again)
static const Recipe kCharRecipes[] = {
    { "trump", RS_TRUMP, 220, { { 0, 60, 0, 60, 0, 0, 0, 0 } } },
    { "trump_getup", RS_TRUMP, 180, { { 0, 60, 0, 60, 0, 0, 0, 0 }, { 70, 4, 0, 127, 0, 0, 0, 0 } } },
    { "trump_jump", RS_TRUMP, 180, { { 0, 60, 0, 60, 0, 0, 0, 0 }, { 70, 3, X_, 0, 0, 0, 0, 0 } } },
    { "trump_attack", RS_TRUMP, 180, { { 0, 60, 0, 60, 0, 0, 0, 0 }, { 70, 2, A_, 0, 0, 0, 0, 0 } } },
    { "guard_dtilt", RS_GUARD, 60, { { 0, 8, 0, 0, -90, 0, 0, 0 }, { 4, 3, A_, 0, -90, 0, 0, 0 } } },
    { "guard_dsmash", RS_GUARD, 70, { { 0, 3, A_, 0, -127, 0, 0, 0 } } },
    { "guard_fsmash", RS_GUARD, 70, { { 0, 3, A_, 127, 0, 0, 0, 0 } } },
    { "guard_db", RS_GUARD, 110, { { 0, 3, B_, 0, -127, 0, 0, 0 } } },
    { "guard_nb", RS_GUARD, 100, { { 0, 3, B_, 0, 0, 0, 0, 0 } } },
    { "guard_sb", RS_GUARD, 120, { { 0, 3, B_, 127, 0, 0, 0, 0 }, { 20, 90, 0, -100, 0, 0, 0, 0 } } },
    { "guard_grab", RS_GUARD, 60, { { 0, 2, Z_, 0, 0, 0, 0, 0 } } },
    { "guard_dair_off", RS_GUARD, 210, { { 0, 3, X_, 60, 0, 0, 0, 0 }, { 8, 3, 0, 0, 0, 0, -127, 0 }, { 30, 3, B_, -60, 110, 0, 0, 0 }, { 33, 160, 0, -100, 0, 0, 0, 0 } } },
    { "db_then_fsmash", RS_GROUND, 140, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 60, 3, A_, 127, 0, 0, 0, 0 } } },
    { "sb_then_dsmash", RS_GROUND, 140, { { 0, 3, B_, 127, 0, 0, 0, 0 }, { 60, 3, A_, 0, -127, 0, 0, 0 } } },
    { "nb_then_grab", RS_GROUND, 150, { { 0, 3, B_, 0, 0, 0, 0, 0 }, { 50, 2, Z_, 0, 0, 0, 0, 0 }, { 70, 4, 0, 127, 0, 0, 0, 0 } } },
    { "grab_regrab", RS_GROUND, 200, { { 0, 2, Z_, 0, 0, 0, 0, 0 }, { 16, 4, 0, 0, 127, 0, 0, 0 }, { 60, 2, Z_, 0, 0, 0, 0, 0 }, { 76, 4, 0, 127, 0, 0, 0, 0 } } },
    { "dsmash_jabs", RS_GROUND, 160, { { 0, 3, 0, 0, 0, 0, -127, 0 }, { 40, 2, A_, 0, 0, 0, 0, 0 }, { 60, 2, A_, 0, 0, 0, 0, 0 }, { 80, 2, A_, 0, 0, 0, 0, 0 } } },
    { "throw_then_chase", RS_GROUND, 180, { { 0, 2, Z_, 0, 0, 0, 0, 0 }, { 16, 4, 0, 127, 0, 0, 0, 0 }, { 50, 30, 0, 127, 0, 0, 0, 0 }, { 80, 3, A_, 0, 127, 0, 0, 0 } } },
    { "ub_onto", RS_GROUND, 160, { { 0, 3, B_, 0, 127, 0, 0, 0 }, { 3, 120, 0, 40, 0, 0, 0, 0 } } },
    { "close_mash", RS_GROUND | RF_RND, 240, { { 0, 0, 0, 0, 0, 0, 0, 0 } } },
};
#define NCHAR_RECIPES ((s32)(sizeof kCharRecipes / sizeof kCharRecipes[0]))

// article and character: shots, thrown items and held items against the opponent's shield, reflector, counter,
// absorber, its own shots and attacks; and the other way round (RF_RECV: the opponent shoots, this fighter answers)
static const Recipe kItemRecipes[] = {
    { "far_nb", RS_FAR, 90, { { 0, 2, B_, 0, 0, 0, 0, 0 } } },
    { "far_nb_hold", RS_FAR, 160, { { 0, 120, B_, 0, 0, 0, 0, 0 } } },
    { "far_nb_spam", RS_FAR, 220, { { 0, 200, B_, 0, 0, 0, 0, 24 } } },
    { "far_sb", RS_FAR, 110, { { 0, 3, B_, 127, 0, 0, 0, 0 } } },
    { "far_sb_hold", RS_FAR, 140, { { 0, 100, B_, 127, 0, 0, 0, 0 } } },
    { "far_ub", RS_FAR, 160, { { 0, 3, B_, 0, 127, 0, 0, 0 } } },
    { "far_db", RS_FAR, 110, { { 0, 3, B_, 0, -127, 0, 0, 0 } } },
    { "far_air_nb", RS_FAR, 110, { JUMP, { 10, 3, B_, 0, 0, 0, 0, 0 } } },
    { "far_air_sb", RS_FAR, 120, { JUMP, { 10, 3, B_, 127, 0, 0, 0, 0 } } },
    { "far_item_throw", RS_FAR, 120, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 3, A_, 127, 0, 0, 0, 0 } } },
    { "far_item_smash_throw", RS_FAR, 120, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 3, 0, 0, 0, 127, 0, 0 } } },
    { "far_item_up_throw", RS_FAR, 120, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 3, A_, 0, 127, 0, 0, 0 } } },
    { "far_nb_item_throw", RS_FAR, 120, { { 0, 3, B_, 0, 0, 0, 0, 0 }, { 45, 3, A_, 127, 0, 0, 0, 0 } } },
    { "far_air_item_throw", RS_FAR, 130, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 40, 3, X_, 0, 0, 0, 0, 0 }, { 50, 3, A_, 127, 0, 0, 0, 0 } } },
    { "far_fsmash", RS_FAR, 70, { { 0, 3, A_, 127, 0, 0, 0, 0 } } },
    { "far_jab", RS_FAR, 60, { { 0, 2, A_, 0, 0, 0, 0, 0 } } },
    { "item_walk_in_attack", RS_FAR, 170, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 50, 0, 70, 0, 0, 0, 0 }, { 100, 3, A_, 0, 0, 0, 0, 0 } } },
    { "item_hold_wait", RS_GROUND, 170, { { 0, 3, B_, 0, -127, 0, 0, 0 } } },
    { "item_hold_shield", RS_GROUND, 170, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 50, 100, R_, 0, 0, 0, 0, 0 } } },
    { "item_hold_grab", RS_GROUND, 170, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 50, 2, Z_, 0, 0, 0, 0, 0 }, { 70, 4, 0, 127, 0, 0, 0, 0 } } },
    { "item_drop_pick_shoot", RS_FAR, 200, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 2, Z_, 0, 0, 0, 0, 0 }, { 80, 2, A_, 0, 0, 0, 0, 0 }, { 115, 3, A_, 127, 0, 0, 0, 0 },
                                            { 150, 3, B_, 0, 0, 0, 0, 0 } } },
    { "recv_reflect_hold", RS_FAR | RF_RECV, 200, { { 0, 180, B_, 0, -127, 0, 0, 0 } } },
    { "recv_reflect_tap", RS_FAR | RF_RECV, 200, { { 20, 3, B_, 0, -127, 0, 0, 0 }, { 80, 3, B_, 0, -127, 0, 0, 0 }, { 140, 3, B_, 0, -127, 0, 0, 0 } } },
    { "recv_sb", RS_FAR | RF_RECV, 200, { { 20, 3, B_, 127, 0, 0, 0, 0 }, { 90, 3, B_, 127, 0, 0, 0, 0 } } },
    { "recv_nb_hold", RS_FAR | RF_RECV, 200, { { 0, 180, B_, 0, 0, 0, 0, 0 } } },
    { "recv_shield", RS_FAR | RF_RECV, 200, { { 0, 180, R_, 0, 0, 0, 0, 0 } } },
    { "recv_jab_rapid", RS_FAR | RF_RECV, 180, { { 0, 160, A_, 0, 0, 0, 0, 4 } } },
    { "recv_nb_trade", RS_FAR | RF_RECV, 200, { { 0, 190, B_, 0, 0, 0, 0, 30 } } },
    { "recv_walk_in", RS_FAR | RF_RECV, 160, { { 0, 140, 0, 50, 0, 0, 0, 0 } } },
    { "recv_jump_in", RS_FAR | RF_RECV, 140, { { 0, 3, X_, 60, 0, 0, 0, 0 }, { 3, 80, 0, 60, 0, 0, 0, 0 }, { 30, 3, 0, 0, 0, 127, 0, 0 } } },
    { "recv_db", RS_FAR | RF_RECV, 200, { { 30, 3, B_, 0, -127, 0, 0, 0 }, { 110, 3, B_, 0, -127, 0, 0, 0 } } },
};
#define NITEM_RECIPES ((s32)(sizeof kItemRecipes / sizeof kItemRecipes[0]))

// the match's items (--interact pickup, with --items N; docs/FUZZ.md §10): placed beside an item the spawner made, walked
// into and picked up (A), then thrown each way, smash-thrown, dropped, swung, fired, carried, held through a hit or a shield,
// thrown in the air; the opponent in a target state (attacking, shielding, the CPU picking items up too)
#define PICK { 0, 6, 0, 0, 0, 0, 0, 0 }, { 0, 6, 0, 60, 0, 0, 0, 0 }, { 6, 2, A_, 0, 0, 0, 0, 0 }
static const Recipe kPickRecipes[] = {
    { "pick_throw_f", RS_ITEM, 110, { PICK, { 40, 3, A_, 127, 0, 0, 0, 0 } } },
    { "pick_throw_b", RS_ITEM, 110, { PICK, { 40, 3, A_, -127, 0, 0, 0, 0 } } },
    { "pick_throw_u", RS_ITEM, 110, { PICK, { 40, 3, A_, 0, 127, 0, 0, 0 } } },
    { "pick_throw_d", RS_ITEM, 110, { PICK, { 40, 3, A_, 0, -127, 0, 0, 0 } } },
    { "pick_throw_cstick", RS_ITEM, 110, { PICK, { 40, 3, 0, 0, 0, 127, 0, 0 } } },
    { "pick_drop_z", RS_ITEM, 120, { PICK, { 40, 2, Z_, 0, 0, 0, 0, 0 }, { 80, 2, A_, 0, 0, 0, 0, 0 } } },
    { "pick_swing_jab", RS_ITEM, 120, { PICK, { 40, 2, A_, 0, 0, 0, 0, 0 }, { 62, 2, A_, 0, 0, 0, 0, 0 }, { 84, 2, A_, 0, 0, 0, 0, 0 } } },
    { "pick_swing_tilt", RS_ITEM, 110, { PICK, { 40, 6, 0, 70, 0, 0, 0, 0 }, { 43, 3, A_, 70, 0, 0, 0, 0 } } },
    { "pick_swing_dash", RS_ITEM, 120, { PICK, { 40, 14, 0, 127, 0, 0, 0, 0 }, { 52, 3, A_, 127, 0, 0, 0, 0 } } },
    { "pick_swing_usmash", RS_ITEM, 110, { PICK, { 40, 3, 0, 0, 0, 0, 127, 0 } } },
    { "pick_shoot", RS_ITEM, 200, { PICK, { 40, 150, A_, 0, 0, 0, 0, 8 } } },
    { "pick_shoot_air", RS_ITEM, 160, { PICK, { 40, 5, X_, 0, 0, 0, 0, 0 }, { 48, 90, A_, 0, 0, 0, 0, 8 } } },
    { "pick_air_throw", RS_ITEM, 130, { PICK, { 40, 5, X_, 0, 0, 0, 0, 0 }, { 54, 3, A_, 127, 0, 0, 0, 0 } } },
    { "pick_air_throw_down", RS_ITEM, 130, { PICK, { 40, 5, X_, 0, 0, 0, 0, 0 }, { 54, 3, A_, 0, -127, 0, 0, 0 } } },
    { "pick_air_z", RS_ITEM, 130, { PICK, { 40, 5, X_, 0, 0, 0, 0, 0 }, { 54, 2, Z_, 0, 0, 0, 0, 0 } } },
    { "pick_carry", RS_ITEM, 200, { PICK, { 30, 90, 0, 80, 0, 0, 0, 0 }, { 120, 5, X_, 80, 0, 0, 0, 0 }, { 140, 3, A_, 127, 0, 0, 0, 0 } } },
    { "pick_carry_turn", RS_ITEM, 200, { PICK, { 30, 40, 0, 60, 0, 0, 0, 0 }, { 70, 40, 0, -60, 0, 0, 0, 0 }, { 120, 2, Z_, 0, 0, 0, 0, 0 } } },
    { "pick_hold_shield", RS_ITEM, 170, { PICK, { 40, 80, R_, 0, 0, 0, 0, 0 }, { 130, 3, A_, 127, 0, 0, 0, 0 } } },
    { "pick_hold_hit", RS_ITEM, 200, { PICK } },
    { "pick_hold_special", RS_ITEM, 150, { PICK, { 40, 3, B_, 0, 0, 0, 0, 0 } } },
    { "pick_hold_ub", RS_ITEM, 180, { PICK, { 40, 3, B_, 0, 127, 0, 0, 0 } } },
    { "pick_hold_grab", RS_ITEM, 130, { PICK, { 40, 2, Z_ | R_, 0, 0, 0, 0, 0 } } },
    { "pick_hold_taunt", RS_ITEM, 170, { PICK, { 40, 2, SM_PAD_DU, 0, 0, 0, 0, 0 } } },
    { "pick_hold_roll", RS_ITEM, 130, { PICK, { 40, 12, R_, 0, 0, 0, 0, 0 }, { 46, 4, R_, 127, 0, 0, 0, 0 } } },
    { "pick_dash", RS_ITEM, 90, { { 0, 14, 0, 127, 0, 0, 0, 0 }, { 8, 3, A_, 127, 0, 0, 0, 0 } } },
    { "pick_jump_catch", RS_ITEM, 90, { { 0, 5, X_, 0, 0, 0, 0, 0 }, { 6, 30, 0, 60, 0, 0, 0, 0 }, { 14, 3, A_, 0, 0, 0, 0, 0 } } },
    { "pick_mash", RS_ITEM | RF_RND, 240, { { 0, 0, 0, 0, 0, 0, 0, 0 } } },
};
#undef PICK
#define NPICK_RECIPES ((s32)(sizeof kPickRecipes / sizeof kPickRecipes[0]))

// the cross-game paths (--interact xpath in a mixed match; docs/FUZZ.md §10): command grabs, counters, reflectors and
// absorbers, thrown items and bombs, each at a moment drawn over 40 ticks (RF_WIDE), so a defence meets the attack early,
// on time and late, and a grab meets its target mid-move
static const Recipe kXpathRecipes[] = {
    { "xp_sb_grab", RS_GROUND | RF_WIDE, 160, { { 1, 3, B_, 127, 0, 0, 0, 0 } } },
    { "xp_sb_grab_hold", RS_GROUND | RF_WIDE, 180, { { 1, 3, B_, 127, 0, 0, 0, 0 }, { 30, 60, 0, 127, 0, 0, 0, 0 }, { 60, 3, B_, 0, 0, 0, 0, 0 } } },
    { "xp_ub_grab", RS_GROUND | RF_WIDE, 180, { { 1, 3, B_, 0, 127, 0, 0, 0 }, { 10, 60, 0, 50, 0, 0, 0, 0 } } },
    { "xp_nb_grab", RS_GROUND | RF_WIDE, 180, { { 1, 3, B_, 0, 0, 0, 0, 0 }, { 50, 3, B_, 0, 0, 0, 0, 0 }, { 90, 3, 0, 127, 0, 0, 0, 0 } } },
    { "xp_nb_swallow", RS_GROUND | RF_WIDE, 200, { { 1, 30, B_, 0, 0, 0, 0, 0 }, { 50, 3, 0, 0, -127, 0, 0, 0 } } },
    { "xp_air_sb_grab", RS_GROUND | RF_WIDE, 160, { JUMP, { 10, 3, B_, 127, 0, 0, 0, 0 } } },
    { "xp_grab_throw", RS_GROUND | RF_WIDE, 140, { { 1, 2, Z_, 0, 0, 0, 0, 0 }, { 20, 4, 0, -127, 0, 0, 0, 0 } } },
    { "xp_counter_db", RS_GROUND | RF_WIDE, 120, { { 1, 3, B_, 0, -127, 0, 0, 0 } } },
    { "xp_counter_nb", RS_GROUND | RF_WIDE, 120, { { 1, 3, B_, 0, 0, 0, 0, 0 } } },
    { "xp_counter_sb", RS_GROUND | RF_WIDE, 120, { { 1, 3, B_, -127, 0, 0, 0, 0 } } },
    { "xp_counter_twice", RS_GROUND | RF_WIDE, 160, { { 1, 3, B_, 0, -127, 0, 0, 0 }, { 50, 3, B_, 0, -127, 0, 0, 0 } } },
    { "xp_counter_air", RS_GROUND | RF_WIDE, 140, { JUMP, { 10, 3, B_, 0, -127, 0, 0, 0 } } },
    { "xp_far_reflect", RS_FAR | RF_RECV | RF_WIDE, 160, { { 1, 3, B_, 0, -127, 0, 0, 0 }, { 60, 3, B_, 0, -127, 0, 0, 0 } } },
    { "xp_far_reflect_hold", RS_FAR | RF_RECV | RF_WIDE, 180, { { 1, 120, B_, 0, -127, 0, 0, 0 } } },
    { "xp_far_cape", RS_FAR | RF_RECV | RF_WIDE, 160, { { 1, 3, B_, 127, 0, 0, 0, 0 }, { 60, 3, B_, 127, 0, 0, 0, 0 } } },
    { "xp_far_counter", RS_FAR | RF_RECV | RF_WIDE, 160, { { 1, 3, B_, 0, -127, 0, 0, 0 }, { 50, 3, B_, 0, 0, 0, 0, 0 } } },
    { "xp_far_absorb_air", RS_FAR | RF_RECV | RF_WIDE, 170, { JUMP, { 6, 100, B_, 0, -127, 0, 0, 0 } } },
    { "xp_far_catch", RS_FAR | RF_RECV | RF_WIDE, 170, { { 1, 2, A_, 0, 0, 0, 0, 0 }, { 30, 2, A_, 0, 0, 0, 0, 0 }, { 60, 2, A_, 0, 0, 0, 0, 0 } } },
    { "xp_far_shield", RS_FAR | RF_RECV | RF_WIDE, 170, { { 1, 140, R_, 0, 0, 0, 0, 0 } } },
    { "xp_item_throw", RS_FAR | RF_WIDE, 130, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 3, A_, 127, 0, 0, 0, 0 } } },
    { "xp_item_smash_throw", RS_FAR | RF_WIDE, 130, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 3, 0, 0, 0, 127, 0, 0 } } },
    { "xp_item_up_throw", RS_GROUND | RF_WIDE, 130, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 45, 3, A_, 0, 127, 0, 0, 0 } } },
    { "xp_item_drop", RS_GROUND | RF_WIDE, 150, { { 0, 3, B_, 0, -127, 0, 0, 0 }, { 40, 2, Z_, 0, 0, 0, 0, 0 } } },
    { "xp_grenade", RS_FAR | RF_WIDE, 140, { { 0, 20, B_, 0, 0, 0, 0, 0 }, { 18, 6, 0, 100, 0, 0, 0, 0 } } },
    { "xp_close_mash", RS_GROUND | RF_RND, 200, { { 0, 0, 0, 0, 0, 0, 0, 0 } } },
};
#define NXPATH_RECIPES ((s32)(sizeof kXpathRecipes / sizeof kXpathRecipes[0]))

// The run's recipe list: kRecipes alone (no family), or the family's own plus the base recipes that fit it.
#define MAX_RL 512
static const Recipe *s_rl[MAX_RL];
static u8 s_rl_fam[MAX_RL];     // the family each entry plays as (FAM_*; the target states it draws)
static s32 s_nrl;

static void rl_add(const Recipe *r, u8 fam)
{
    if (s_nrl < MAX_RL) s_rl_fam[s_nrl] = fam, s_rl[s_nrl++] = r;
}

static bool base_fits(const Recipe *r, s32 fam)
{
    if (fam == FAM_STAGE) return RSTART(r) == RS_LEDGE || RSTART(r) == RS_OFF || RSTART(r) == RS_PLAT;
    if (fam == FAM_CHAR) return RSTART(r) == RS_GROUND || RSTART(r) == RS_ABOVE || RSTART(r) == RS_MASH;
    if (fam == FAM_PICKUP) return RSTART(r) == RS_MASH;
    if (fam == FAM_XPATH) return r == &kRecipes[0] || RSTART(r) == RS_MASH;   // (a jab: the counters' and reflectors' victims hit back)
    return false;
}

static void rl_build(void)
{
    s_nrl = 0;
    if (!O.family) {
        for (s32 i = 0; i < NRECIPES; i++) rl_add(&kRecipes[i], FAM_NONE);
        return;
    }
    for (s32 f = FAM_STAGE; f < FAM_COUNT; f++) {
        if (f == FAM_ALL || (O.family != f && (O.family != FAM_ALL || f > FAM_ITEM))) continue;
        const Recipe *own = f == FAM_STAGE ? kStageRecipes : f == FAM_CHAR ? kCharRecipes : f == FAM_ITEM ? kItemRecipes : f == FAM_PICKUP ? kPickRecipes : kXpathRecipes;
        s32 n = f == FAM_STAGE ? NSTAGE_RECIPES : f == FAM_CHAR ? NCHAR_RECIPES : f == FAM_ITEM ? NITEM_RECIPES : f == FAM_PICKUP ? NPICK_RECIPES : NXPATH_RECIPES;
        for (s32 i = 0; i < n; i++) rl_add(&own[i], (u8)f);
        for (s32 i = 0; i < NRECIPES; i++)
            if (base_fits(&kRecipes[i], f)) rl_add(&kRecipes[i], (u8)f);
    }
}

typedef struct Cover { u32 runs, effect, skipped; } Cover;
static Cover s_cover[MAX_RL];

static u32 hash3(u32 a, u32 b, u32 c)
{
    u32 h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu ^ (c + 0x165667B1u) * 0xC2B2AE35u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h;
}

// A seeded stream of held stick positions and button presses (xgamesim's random inputs).
static SmPad random_pad(u32 seed, long t, s32 slot)
{
    u32 seg = 0;
    long start = 0;
    for (long k = 0;; k++) {
        u32 len = 4 + hash3(seed, (u32)slot, (u32)k * 2u) % 16u;
        if (start + (long)len > t) {
            seg = (u32)k;
            break;
        }
        start += len;
    }
    u32 h = hash3(seed, (u32)slot, seg * 2u + 1u);
    SmPad p = { 0 };
    p.sx = (s8)((s32)(h & 0xFF) - 128);
    p.sy = (s8)((s32)((h >> 8) & 0xFF) - 128);
    if (((h >> 16) & 3) == 0) p.sx = p.sy = 0;
    u32 b = (h >> 18) & 15;
    bool first = t == start;
    if (b < 4 && first) p.buttons = SM_PAD_A;
    else if (b == 4 && first) p.buttons = SM_PAD_B;
    else if (b == 5 && first) p.buttons = SM_PAD_X;
    else if (b == 6) p.buttons = SM_PAD_R;
    else if (b == 7 && first) p.buttons = SM_PAD_Z;
    else if (b == 8 && first) p.cx = (s8)((h >> 24) & 1 ? 127 : -127);
    else if (b == 9 && first) p.cy = (s8)((h >> 25) & 1 ? 127 : -127);
    else if (b == 10 && first) p.buttons = (u16)(SM_PAD_DU << ((h >> 26) & 3));
    if (p.sx == -128) p.sx = -127;
    if (p.sy == -128) p.sy = -127;
    return p;
}

static void pad_finish(SmPad *p) { p->r = (p->buttons & SM_PAD_R) ? 255 : 0; }

static SmPad recipe_pad(const Recipe *r, long k, s32 dir, const s32 *jit)
{
    SmPad p = { 0 };
    for (s32 i = 0; i < 8; i++) {
        const Step *s = &r->s[i];
        if (!s->len) continue;
        long at = (long)s->at + (s->at ? jit[i] : 0);
        if (k < at || k >= at + s->len) continue;
        if (!s->rep || (k - at) % s->rep < (s->rep + 1) / 2) p.buttons |= s->b;
        if (s->sx) p.sx = (s8)(s->sx * dir);
        if (s->sy) p.sy = s->sy;
        if (s->cx) p.cx = (s8)(s->cx * dir);
        if (s->cy) p.cy = s->cy;
    }
    pad_finish(&p);
    return p;
}

// --- fighters ------------------------------------------------------------------------------------------------

static u8 klass_of(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return g && g->split && g->split->klass ? g->split->klass(w, e) : SM_SC_OTHER;
}

static bool class_free(u8 c)
{
    return c == SM_SC_WAIT || c == SM_SC_WALK || c == SM_SC_DASH || c == SM_SC_RUN || c == SM_SC_TURN || c == SM_SC_SQUAT || c == SM_SC_FALL ||
           c == SM_SC_JUMP || c == SM_SC_JUMP_AIR || c == SM_SC_SHIELD;
}

// States input can't act in by design (not softlocks while they last).
static bool class_excused(u8 c)
{
    return c == SM_SC_DAMAGE || c == SM_SC_DAMAGE_FLY || c == SM_SC_CAPTURE || c == SM_SC_THROWN || c == SM_SC_DEAD || c == SM_SC_REVIVE ||
           c == SM_SC_ENTRY || c == SM_SC_SHIELD_STUN;
}

static s32 hitlag_left(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    s32 h = g && g->xg && g->xg->hitlag_left ? g->xg->hitlag_left(w, e) : e->fighter.hitlag;
    return h > 1 ? h : 0;
}

static const Entity *active(const World *w, s32 port) { return player_active_c(w, port); }

static bool reviving(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return (g && g->reviving && g->reviving(w, e)) || (w->rules.enabled && e->fighter.port >= 0 && e->fighter.port < SM_MAX_PORTS && w->rules.out[e->fighter.port]);
}

static bool finite3(Vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z) && fabsf(v.x) < 1e6F && fabsf(v.y) < 1e6F; }

// --- the oracles' per-entity memory ------------------------------------------------------------------------------

typedef struct Track {
    s32 status;
    u8 cls;                     // its class and name as it began (the status durations' report)
    const char *name;
    long since;                 // tick the status began
    Vec3 pos;
    long still;                 // ticks airborne without moving
    long held;                  // ticks held with no grabber about
    long hitlag;
    long bind;                  // consecutive ticks of a bind pose
    long frozen;                // ticks with status, motion, frame and position unchanged
    s32 f_motion;
    s32 f_prev_status;          // FuzzPose.prev_status last tick
    bool f_turning;             // FuzzPose.turning last tick
    f32 f_frame;
    // objects
    u32 serial;
    long born;
    long obj_still, obj_off, orphan;
    s32 owner_status;
    u8 rep_long, rep_still, rep_off, rep_orphan;
    // the newer fighter oracles
    s32 facing;
    long land, dmg;             // ticks in landing lag / a flinch (lag_overrun)
    s32 dmg_hitstun;            // the flinch's hitstun at its start (SSB64, Melee keep it; 0 elsewhere)
    long untouch, revive_t;     // ticks intangible while free; the last tick it was reviving or entering
    long unseen;                // ticks not drawn while free (unseen_free)
    long released_at;           // the tick its grabber let it go (-1: not waiting to see it act)
    bool was_held;
    long motion_since;          // the tick its motion last changed (anim_snap)
    s32 snap_n;                 // joints in s_snapq (0: none yet)
    long cam_off;               // consecutive ticks outside the camera's frame
    bool prop_rep;
    long restart_t;             // the tick its status last began, or began again (a smash out of a smash: same status, the motion from frame 0)
    long flip_t;                // the last tick its facing changed
    bool flip_follow;           // that change was a partner taking its leader's facing from the follow ring
    long hitlag_t;              // the last tick it was in hitlag
    long fly_t;                 // the last tick it was launched (tumbling)
    f32 last_d;                 // its move in the tick before, canonical units (x + y)
    bool was_active;            // it was its port's active body last tick (a form that takes over moves in from its stand-by place)
} Track;
static Track s_tr[SM_MAX_ENTITIES];
static f32 s_snapm[SM_MAX_ENTITIES][SM_MAX_BONES][9];   // each fighter's drawn joints' rotations (unit rows), last tick
// The item families (--items): the items the spawner made (by serial) and how many a fighter came to hold.
static u32 s_items_seen, s_items_held;
static u32 s_item_serial[SM_MAX_ENTITIES];
static u8 s_item_held[SM_MAX_ENTITIES];
static u16 s_item_rest[SM_MAX_ENTITIES];   // ticks its position hasn't changed (landed: the item families walk to it)
static Vec3 s_item_pos[SM_MAX_ENTITIES];
static bool spawned_item(const World *w, const Entity *e);   // (the item families: an item of the match's spawner)
// The game of the stage in place: the match's, or with a stage cycle (--cycle) the one swapped in.
static s32 stage_game_now(const World *w) { return w && world_assets(w)->stage_game > 0 ? (s32)world_assets(w)->stage_game : O.stage_game; }
static s32 s_fx_stage_game;   // (the effects' oracles: stage_game_now at the last step)
static long s_place_tick = -1;                          // the last tick a place moved a fighter (not a move of its own)
static SmPad s_pads_now[NPORTS];   // this tick's pads (a held input may hold a frame by design: Yoshi's shield, a charge)
static long s_press_t[NPORTS];     // the last tick each port pressed a button (a move begun again)

typedef struct StatusStat { s32 chr, status; long max; u32 n; u8 cls; const char *name; } StatusStat;
static StatusStat s_stat[1024];
static s32 s_nstat;

static void stat_end(s32 chr, s32 status, long dur, u8 cls, const char *name)
{
    for (s32 i = 0; i < s_nstat; i++)
        if (s_stat[i].chr == chr && s_stat[i].status == status) {
            if (dur > s_stat[i].max) s_stat[i].max = dur;
            s_stat[i].n++;
            return;
        }
    if (s_nstat < 1024) s_stat[s_nstat++] = (StatusStat){ chr, status, dur, 1, cls, name };
}

static void track_reset(void)
{
    memset(s_tr, 0, sizeof s_tr);
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++) s_tr[i].status = -9999, s_tr[i].released_at = -1;
    s_place_tick = -1;
    for (s32 p = 0; p < NPORTS; p++) s_press_t[p] = -100;
}

// --- the newer fighter oracles' helpers -------------------------------------------------------------------------

static void quat_mul(const f32 a[4], const f32 b[4], f32 o[4])   // (x, y, z, w)
{
    f32 x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    f32 y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    f32 z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    f32 w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    o[0] = x, o[1] = y, o[2] = z, o[3] = w;
}

// The drawn pose's joints in the model's space (rotations only, parents first), into q.
static void model_rotations(const FuzzPose *fp, f32 (*q)[4])
{
    for (s32 j = 0; j < fp->njoints; j++) {
        const BonePose *b = &fp->bones[j];
        f32 l[4];
        if (b->flags & SM_BONE_QUAT) memcpy(l, b->r, sizeof l);
        else anim_euler_to_quat(b->r, l);
        f32 n = sqrtf(l[0] * l[0] + l[1] * l[1] + l[2] * l[2] + l[3] * l[3]);
        if (n > 1e-6F) l[0] /= n, l[1] /= n, l[2] /= n, l[3] /= n;
        s32 p = fp->skel && fp->skel->parent ? fp->skel->parent[j] : -1;
        if (p >= 0 && p < j) quat_mul(q[p], l, q[j]);
        else memcpy(q[j], l, sizeof l);
    }
}

static void quat_to_rows(const f32 q[4], Mat43 *m)
{
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    f32 r[3][3] = { { 1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w) },
                    { 2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w) },
                    { 2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y) } };
    for (s32 i = 0; i < 3; i++)
        for (s32 k = 0; k < 3; k++) m->m[i][k] = r[i][k];
}

// A matrix's 3x3 part with each row made unit (a scaled model's joints turn as the unscaled ones do).
static void rows_unit(const Mat43 *m, f32 o[9])
{
    for (s32 i = 0; i < 3; i++) {
        f32 l = sqrtf(m->m[i][0] * m->m[i][0] + m->m[i][1] * m->m[i][1] + m->m[i][2] * m->m[i][2]);
        f32 k = l > 1e-6F ? 1.0F / l : 0.0F;
        for (s32 c = 0; c < 3; c++) o[i * 3 + c] = m->m[i][c] * k;
    }
}

// Whether the fighter can be hit at all now: its body (scripted or timed) or every hurtbox it uses intangible or invincible.
static bool untouchable(const Entity *e)
{
    const HitBody *b = &e->hit.body;
    if (b->state >= SM_HURT_INVINCIBLE || b->timed >= SM_HURT_INVINCIBLE) return true;
    s32 used = 0, open = 0;
    for (u32 k = 0; k < SM_HURTBOXES; k++) {
        u8 st = e->hit.hurt[k].state;
        if (st == SM_HURT_NONE) continue;
        used++;
        open += st == SM_HURT_NORMAL;
    }
    return used > 0 && open == 0;
}

static bool has_hitstun_field(const Entity *e) { return e->game == SM_GAME_SSB64 || e->game == SM_GAME_MELEE; }

// --trace: one line per entity for ticks [trace_from, trace_to].
static void trace_tick(const World *w, long t, const SmPad *pads)
{
    static FILE *lua_tr;   // $SMFUZZ_LUA_TRACE=FILE: Ultimate's interpreted status code (its native calls) over the same ticks
    if (t == O.trace_from && !lua_tr && getenv("SMFUZZ_LUA_TRACE") && (lua_tr = fopen(getenv("SMFUZZ_LUA_TRACE"), "w"))) ult_lua_set_trace(lua_tr);
    if (t > O.trace_to && lua_tr) {
        ult_lua_set_trace(NULL);
        fclose(lua_tr);
        lua_tr = NULL;
    }
    if (t < O.trace_from || t > O.trace_to) return;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_FIGHTER) {
            FuzzPose ps;
            ade(e)->pose(w, e, &ps);
            const SmPad *p = e->fighter.port >= 0 && e->fighter.port < NPORTS && pads ? &pads[e->fighter.port] : NULL;
            char pt[64] = "";
            if (p) pad_text(p, pt, sizeof pt);
            fprintf(stderr, "t%ld e%d p%d %s st %d %s cls %s sit %d m %d f %.1f pos %.2f %.2f lr %+d hl %d posed %d/%d%s%s pad %s\n", t, i, e->fighter.port,
                    fighter_name(w, e), e->sm.id, status_name(w, e), split_class_name(klass_of(w, e)), e->situation, ps.motion, (double)ps.frame,
                    (double)e->posture.pos.x, (double)e->posture.pos.y, e->posture.facing, hitlag_left(w, e), ps.posed, ps.njoints, ps.clip_missing ? " NOCLIP" : "",
                    untouchable(e) ? " INV" : "", pt);
        } else if (e->kind == SM_KIND_ARTICLE || e->kind == SM_KIND_ITEM) {
            fprintf(stderr, "t%ld e%d %s kind %d serial %u owner %d st %d pos %.2f %.2f\n", t, i, e->kind == SM_KIND_ARTICLE ? "article" : "item",
                    e->kind == SM_KIND_ARTICLE ? e->art.kind : -1, e->link.serial, e->link.owner, e->sm.id, (double)e->posture.pos.x, (double)e->posture.pos.y);
        }
    }
}

// A partner whose facing is its leader's from the follow ring, as it was within its last 8 entries: the game's own rule,
// not a turn (Melee: ref: melee src/melee/ft/kinds/ftCommon/ftCo_0A01.c:ftCo_800B0AF4 sets Nana's facing_dir to the queued
// entry's in every state with MotionState x9_b0; Brawl: claim brawl.nana.close-in, ftPopo::updatePosture). Her leader turned
// (a turn, a launch, a place by the fuzzer) and she follows it a few frames later in whatever status she is in.
static bool takes_leader_facing(const World *w, const Entity *e)
{
    if (e->fighter.role != SM_BODY_PARTNER || e->fighter.port < 0 || e->fighter.port >= SM_MAX_PORTS) return false;
    for (u32 age = 0; age < 8; age++) {   // (the games read it 4 to 6 entries back)
        f32 f = player_follow_get(w, e->fighter.port, age)->facing;
        if (f != 0.0F && (f < 0.0F ? -1 : 1) == e->posture.facing) return true;
    }
    return false;
}

// The newer checks on a fighter after tick t's step (`tr` still holds the last tick's facing, position and pose; `fp` is
// this tick's drawn pose; `st_new`: its status changed this tick; `moved`: its position did).
static void fighter_oracles(const World *w, long t, const Entity *e, Track *tr, const FuzzPose *fp, u8 c, bool dead, bool st_new, bool moved)
{
    s32 hl = hitlag_left(w, e);
    bool placed = t == s_place_tick || t - s_place_tick <= 1;
    bool companion = e->fighter.role == SM_BODY_COMPANION;
    // a status begun again (the same status, its motion back near its start: Melee's smash out of a smash's end) counts as new
    // (or a new motion from its start just after a button press: an attack begun again out of its own cancel window, Ultimate's
    // ATTACK_S3 into ATTACK_S3 turned toward the stick)
    s32 pp0 = e->fighter.port;
    bool pressed = pp0 >= 0 && pp0 < NPORTS && t - s_press_t[pp0] <= PRESS_BUFFER;
    // (or left and begun again within the tick: the game's own previous status changed, Brawl's Appeal -> Wait -> Turn -> Appeal)
    bool rechained = fp->prev_status >= 0 && tr->f_prev_status >= 0 && fp->prev_status != tr->f_prev_status;
    if (st_new || rechained || (fp->motion == tr->f_motion && fp->frame + 0.5F < tr->f_frame && fp->frame < 3.0F) ||
        (pressed && fp->motion != tr->f_motion && fp->frame < 3.0F))
        tr->restart_t = t;
    long st_age = t - (tr->restart_t > tr->since ? tr->restart_t : tr->since);
    if (hl > 0) tr->hitlag_t = t;
    bool after_hit = t - tr->hitlag_t <= TURN_GRACE;   // (a hit, or Mario's Cape, reverses a fighter in or just after its hitlag)
    bool active = e->fighter.port >= 0 && player_active_c(w, e->fighter.port) == e;
    if (tr->facing && e->posture.facing != tr->facing) {
        tr->flip_t = t;
        tr->flip_follow = takes_leader_facing(w, e);
    }
    // landing lag and flinches past any table
    if (c == SM_SC_LAND && hl == 0 && !companion) {
        if (++tr->land == LAND_MAX) find(w, t, "lag_overrun", e, "landing", "landing lag for %d ticks", LAND_MAX);
    } else if (c != SM_SC_LAND) {
        tr->land = 0;
    }
    if (c == SM_SC_DAMAGE && hl > 0) tr->dmg = 0;   // (hit again: a new flinch, though the status may stay the same)
    if (c == SM_SC_DAMAGE && !companion) {   // (Luma's own controller keeps a status as a label: known.toml)
        if (!tr->dmg) tr->dmg_hitstun = hl > 0 || t - tr->hitlag_t <= 1 ? e->fighter.hitstun : 0;   // (the hitstun of the hit that began it; none for a flinch no hit began)
        long bound = FLINCH_MAX;
        if (has_hitstun_field(e) && tr->dmg_hitstun > 0 && tr->dmg_hitstun + 90 < bound) bound = tr->dmg_hitstun + 90;
        if (hl == 0 && ++tr->dmg == bound)
            find(w, t, "lag_overrun", e, "flinch", "in a flinch for %ld ticks (hitstun %d at its start)", bound, tr->dmg_hitstun);
    } else {
        tr->dmg = 0;
    }
    // facing changed in the middle of a status that doesn't turn
    // only where a turn is never part of the move: standing, moving, landing, shielding, the taunts, the normals, lying down
    // (a special may turn by design: a B-reverse, Falcon Dive's stick turn at its script flag, ftCaptainSpecialHiProcInterrupt;
    // so may a roll, a multi-jump, a throw, a hit; Mario's Cape reverses a fighter in its hitlag)
    bool turns = !(c == SM_SC_WAIT || c == SM_SC_WALK || c == SM_SC_DASH || c == SM_SC_RUN || c == SM_SC_SQUAT || c == SM_SC_FALL || c == SM_SC_FALL_SPECIAL ||
                   c == SM_SC_LAND || c == SM_SC_SHIELD || c == SM_SC_SHIELD_STUN || c == SM_SC_TAUNT || c == SM_SC_ATTACK || c == SM_SC_ATTACK_AIR ||
                   c == SM_SC_DOWN || c == SM_SC_JUMPSQUAT);
    if (tr->facing && e->posture.facing != tr->facing && !st_new && st_age > TURN_GRACE && !placed && !dead && !turns && !companion && !after_hit && !tr->flip_follow &&
        !fp->turning && !tr->f_turning)   // (the game's own turn module turns it at its middle step: by design)
        find(w, t, "facing_flip", e, NULL, "facing %+d to %+d %ld ticks into the status (class %s)", tr->facing, e->posture.facing, st_age, split_class_name(c));
    const f32 unit = gi(e)->unit;
    f32 moved_d = (sm_absf(e->posture.pos.x - tr->pos.x) + sm_absf(e->posture.pos.y - tr->pos.y)) / unit;   // (this tick's move: the next tick's `carried`)
    if (c == SM_SC_DAMAGE_FLY) tr->fly_t = t;
    // a jump in place faster than any move or launch
    // (a throw's own motion carries both fighters, Kirby's up throw leaps a screen high: the throws aren't judged)
    if (tr->facing && !placed && !dead && c != SM_SC_LEDGE && c != SM_SC_CAPTURE && c != SM_SC_THROWN && c != SM_SC_CATCH && c != SM_SC_ENTRY && c != SM_SC_REVIVE &&
        c != SM_SC_DAMAGE_FLY) {   // (a launch at the 99-stock matches' percents moves 50 units a tick and more by design)
        f32 d = (sm_absf(e->posture.pos.x - tr->pos.x) + sm_absf(e->posture.pos.y - tr->pos.y)) / unit;
        f32 lim = c == SM_SC_DAMAGE ? TELEPORT_FLY_UNITS : TELEPORT_UNITS;
        // (the launch's own speed goes on decaying in the status that leaves the tumble: Ultimate's air dodge out of a launch still moves 42 units the next tick, a step no larger than the
        // tick before's; a jump is a step much larger than the last)
        bool carried = t - tr->fly_t <= 60 && d <= tr->last_d * 1.1F;
        if (d > lim && isfinite(d) && tr->was_active && active && !companion && !carried)
            find(w, t, "teleport", e, NULL, "moved %.0f units in one tick from (%.1f, %.1f) (class %s, %ld ticks into the status)", (double)d, (double)tr->pos.x,
                 (double)tr->pos.y, split_class_name(c), st_age);
    }
    tr->last_d = isfinite(moved_d) ? moved_d : 0.0F;
    // can't be hit while free, past a revival's grace
    if (dead || c == SM_SC_REVIVE || c == SM_SC_ENTRY) tr->revive_t = t;
    bool free_c = class_free(c) && c != SM_SC_SHIELD;
    if (free_c && untouchable(e) && t - tr->revive_t > REVIVE_GRACE && hl == 0 && !companion) {
        if (++tr->untouch == INVULN_TICKS) find(w, t, "stuck_invuln", e, NULL, "intangible or invincible for %d ticks while free (class %s)", INVULN_TICKS, split_class_name(c));
    } else {
        tr->untouch = 0;
    }
    // not drawn while free: a script hid the model (Ultimate's VisibilityModule::set_whole(false)) and nothing showed it again
    // (--inject unseen_free: every fighter counts as hidden from tick 400, the oracle's proof)
    bool unseen = fp->hidden || (O.inject && !strcmp(O.inject, "unseen_free") && t >= 400);
    if (free_c && unseen && t - tr->revive_t > REVIVE_GRACE && !companion) {
        if (++tr->unseen == UNSEEN_TICKS) find(w, t, "unseen_free", e, NULL, "not drawn for %d ticks while free (class %s)", UNSEEN_TICKS, split_class_name(c));
    } else {
        tr->unseen = 0;
    }
    // let go and never acting
    if (c == SM_SC_CAPTURE || c == SM_SC_THROWN) {
        tr->was_held = true;
        tr->released_at = -1;
    } else if (tr->was_held && c != SM_SC_OTHER) {   // (a special catch's own victim statuses are class other: Donkey Kong's shoulder, an Inhale's
        tr->was_held = false;                         // mouth; the hold goes on there, a 700-tick cargo at high percent is no release)
        tr->released_at = t;
    }
    if (tr->released_at >= 0) {
        bool acted = class_free(c) || c == SM_SC_ATTACK || c == SM_SC_ATTACK_AIR || c == SM_SC_SPECIAL || c == SM_SC_CATCH || c == SM_SC_DODGE ||
                     c == SM_SC_LEDGE || c == SM_SC_TAUNT || c == SM_SC_JUMPSQUAT || c == SM_SC_SHIELD_STUN || dead;
        if (acted || placed || c == SM_SC_DOWN) tr->released_at = -1;   // (lying down waits for input by design)
        else if (t - tr->released_at >= RELEASE_TICKS && c != SM_SC_DAMAGE && c != SM_SC_DAMAGE_FLY) {
            find(w, t, "release_stuck", e, NULL, "let go %d ticks ago and hasn't acted (class %s)", RELEASE_TICKS, split_class_name(c));
            tr->released_at = -1;
        }
    }
    // the whole body turning in one tick in the middle of a motion, as drawn: the joints' world rotations the renderer takes
    // (FuzzAdapter.pose_world: Brawl, Smash 4, Ultimate), else the local pose composed down the skeleton (Melee's holds the
    // facing in its top joint: ftPartSetRotY)
    if (fp->motion != tr->f_motion) tr->motion_since = t;
    static Mat43 wm[SM_MAX_BONES];
    s32 nj = ade(e)->pose_world && fp->have_pose ? (s32)ade(e)->pose_world(w, e, wm) : 0;
    if (!nj && fp->bones && fp->njoints > 0 && fp->njoints <= SM_MAX_BONES) {
        static f32 q[SM_MAX_BONES][4];
        model_rotations(fp, q);
        nj = fp->njoints;
        for (s32 j = 0; j < nj; j++) quat_to_rows(q[j], &wm[j]);
    }
    if (nj > 0 && nj <= SM_MAX_BONES) {
        f32 (*cur)[9] = s_snapm[entity_index(w, e)];
        static f32 now[SM_MAX_BONES][9];
        for (s32 j = 0; j < nj; j++) rows_unit(&wm[j], now[j]);
        f32 df = fp->frame - tr->f_frame;
        if (tr->snap_n == nj && fp->motion == tr->f_motion && !st_new && st_age > SNAP_GRACE && df > 0.0F && df <= 2.5F && t - tr->motion_since > SNAP_GRACE && hl == 0 && !placed && !dead &&
            !fp->hidden && tr->facing && c != SM_SC_DAMAGE && c != SM_SC_DAMAGE_FLY && !companion) {   // (a hit from behind turns the body by design; Luma turns by its own controller)
            f32 cmax = 1.0F + 2.0F * cosf(SNAP_DEG * 0.0174533F);   // the trace of the turn between the two
            s32 nsnap = 0;
            f32 root_tr = 3.0F;
            for (s32 j = 0; j < nj; j++) {
                f32 trc = 0.0F;
                for (s32 k = 0; k < 9; k++) trc += cur[j][k] * now[j][k];
                nsnap += trc < cmax;
                if (j == 0) root_tr = trc;
            }
            // the whole body (the top joint and half the joints and more: the DK turn snap class); a limb or a single joint snapping is
            // most often the clip itself (Melee interpolates Euler angles through gimbal turns, Brawl draws the clip as it is)
            s32 need = nj / 2 > 3 ? nj / 2 : 3;
            // (with the facing flipped in a special: its turn window, by design, and the game's model turns at once too: Falcon Dive's;
            // Smash 4's model follows its facing a tick later, model_lr. A reversal by a hit, Mario's Cape, turns the body at once too)
            // A partner taking its leader's facing from the follow ring turns at once too (Nana: ftCo_800B0AF4, brawl.nana.close-in)
            bool by_turn = (t - tr->flip_t <= 1 && (c == SM_SC_SPECIAL || c == SM_SC_OTHER || tr->flip_follow)) || after_hit;
            if (root_tr < cmax && nsnap >= need && !by_turn) {
                f32 ca = (root_tr - 1.0F) * 0.5F;
                f32 deg = acosf(ca < -1.0F ? -1.0F : ca > 1.0F ? 1.0F : ca) * 57.29578F;
                find(w, t, "anim_snap", e, NULL, "the body turned %.0f degrees in one tick (%d of %d joints over %.0f) at frame %.1f of motion %d%s", (double)deg, nsnap, nj,
                     (double)SNAP_DEG, (double)fp->frame, fp->motion, e->posture.facing != tr->facing ? " (the facing flipped)" : "");
            }
        }
        memcpy(cur, now, sizeof(f32) * 9 * (size_t)nj);
        tr->snap_n = nj;
    } else {
        tr->snap_n = 0;
    }
    // props the draw code decides from the fighter's state
    char pm[96];
    if (ade(e)->prop_missing && !dead && !tr->prop_rep && ade(e)->prop_missing(w, e, pm, sizeof pm)) {
        tr->prop_rep = true;
        find(w, t, "prop_missing", e, pm, "%s", pm);
    }
    tr->facing = e->posture.facing;
    tr->was_active = active;
    (void)moved;
}

// --- the match camera (Melee's, Brawl's, Ultimate's: matchcam.h) --------------------------------------------------------------

static MatchCam s_cam;
static long s_cam_still, s_cam_rep_nan;
static Vec3 s_cam_eye, s_cam_at;
static f32 s_cam_moved;         // the fighters' movement while the camera held still

static void cam_reset(void)
{
    matchcam_reset(&s_cam);
    s_cam_still = 0, s_cam_rep_nan = 0, s_cam_moved = 0.0F;
}

static void cam_oracles(const World *w, long t)
{
    if (!matchcam_tick(&s_cam, w)) return;
    Vec3 eye, at;
    f32 fov;
    matchcam_view(&s_cam, 1.0F, &eye, &at, &fov);
    if (!isfinite(eye.x) || !isfinite(eye.y) || !isfinite(eye.z) || !isfinite(at.x) || !isfinite(at.y) || !isfinite(at.z) || !isfinite(fov) || fov <= 0.0F ||
        fov >= 179.0F) {
        if (!s_cam_rep_nan++) find(w, t, "cam_nan", NULL, "camera", "eye (%g, %g, %g) interest (%g, %g, %g) fov %g", (double)eye.x, (double)eye.y, (double)eye.z,
                                   (double)at.x, (double)at.y, (double)at.z, (double)fov);
        return;
    }
    // a stage whose camera is fixed (Melee's Poke Floats: its camera params' +0x4C, Camera_8002DDC4's fixed eye) doesn't follow
    // anyone by design: neither a fighter outside its frame nor its holding still is a finding
    MeleeCamStage mst;
    if (matchcam_stage(w, &mst) && mst.fixed) return;
    // Brawl's camera keeps its target inside the stage's camera limits (the block's L R T B: Pokemon Stadium's top 140): a fighter past
    // them is outside the frame by design (the game draws its bubble), not a finding (PB-X-SM4BRAWL: Fall_Special after an up special
    // 160 units up)
    BrawlCamStage bst;
    bool blim = brawl_cam_stage(w, &bst) || ult_cam_stage(w, NULL, &bst) || sm4_cam_stage(w, NULL, &bst);   // (Ultimate's and Smash 4's cameras are Brawl's controller: the same limits, the LVD's camera range)
    // the frame: a 16:9 view (a fighter outside it is outside a 4:3 one too), 5% to spare
    f32 fx = at.x - eye.x, fy = at.y - eye.y, fz = at.z - eye.z;
    f32 fl = sqrtf(fx * fx + fy * fy + fz * fz);
    if (fl < 1e-4F) return;
    fx /= fl, fy /= fl, fz /= fl;
    f32 rx = -fz, rz = fx;   // right = forward x up(0,1,0)
    f32 rl = sqrtf(rx * rx + rz * rz);
    if (rl < 1e-4F) return;
    rx /= rl, rz /= rl;
    f32 ux = -rz * fy, uy = rz * fx - rx * fz, uz = rx * fy;   // up = right x forward
    f32 th = tanf(fov * 0.5F * 0.0174533F) * 1.05F, tw = th * 16.0F / 9.0F;
    f32 moved = 0.0F;
    // (the camera works in the stage's game's units: a mixed match's other fighters are scaled into them, as matchcam.c does)
    s32 sgm = stage_game_now(w);
    const StageInfo *gs = sgm > 0 && GG[sgm].ok ? &GG[sgm] : &G;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        Track *tr = &s_tr[i];
        u8 c = klass_of(w, e);
        f32 k = gs->unit / gi(e)->unit;
        f32 px = e->posture.pos.x * k, py = e->posture.pos.y * k + 8.0F * gs->unit;
        // on or about the stage (the game's camera lets a fighter far off the stage go, by design: Melee's bubble)
        bool in_play = !reviving(w, e) && c != SM_SC_DEAD && c != SM_SC_REVIVE && c != SM_SC_ENTRY && px > gs->ledge[0].x - 40.0F * gs->unit &&
                       px < gs->ledge[1].x + 40.0F * gs->unit && py > gs->floor_y - 40.0F * gs->unit && py < gs->floor_y + 150.0F * gs->unit && e->fighter.role != SM_BODY_COMPANION &&
                       (!blim || (px >= bst.range[0] && px <= bst.range[1] && py <= bst.range[2] && py >= bst.range[3]));
        f32 dx = px - eye.x, dy = py - eye.y, dz = e->posture.pos.z * k - eye.z;
        f32 z = dx * fx + dy * fy + dz * fz, x = dx * rx + dz * rz, y = dx * ux + dy * uy + dz * uz;
        bool off = z <= 0.0F || sm_absf(x) > z * tw || sm_absf(y) > z * th;
        if (in_play && off && t >= s_taint_until) {
            if (++tr->cam_off == CAM_OFF_TICKS)
                find(w, t, "cam_offscreen", e, NULL, "outside the camera's frame for %d ticks (eye %.0f %.0f %.0f, interest %.0f %.0f, fov %.1f)", CAM_OFF_TICKS, (double)eye.x,
                     (double)eye.y, (double)eye.z, (double)at.x, (double)at.y, (double)fov);
        } else {
            tr->cam_off = 0;
        }
        if (in_play) moved += (sm_absf(e->posture.pos.x - e->posture.pos_prev.x) + sm_absf(e->posture.pos.y - e->posture.pos_prev.y)) * k;
    }
    bool still = sm_absf(eye.x - s_cam_eye.x) + sm_absf(eye.y - s_cam_eye.y) + sm_absf(eye.z - s_cam_eye.z) + sm_absf(at.x - s_cam_at.x) + sm_absf(at.y - s_cam_at.y) < 1e-4F;
    if (still) {
        s_cam_moved += moved;
        if (++s_cam_still == CAM_STILL_TICKS && s_cam_moved > 120.0F * gs->unit)
            find(w, t, "cam_stuck", NULL, "camera", "the camera held still for %d ticks while the fighters moved %.0f units", CAM_STILL_TICKS, (double)(s_cam_moved / gs->unit));
    } else {
        s_cam_still = 0, s_cam_moved = 0.0F;
    }
    s_cam_eye = eye, s_cam_at = at;
}

// The checks on the state after tick t's step.
static void oracles(World *w, long t)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        Track *tr = &s_tr[i];
        if (e->kind == SM_KIND_FIGHTER) {
            if (!finite3(e->posture.pos)) find(w, t, "nan", e, "position", "position %g %g", (double)e->posture.pos.x, (double)e->posture.pos.y);
            for (u32 k = 0; k < KIN_COUNT; k++)
                if (!finite3(e->kin.ch[k])) {
                    find(w, t, "nan", e, "velocity", "velocity channel %u", k);
                    break;
                }
            if (!isfinite(e->fighter.percent) || e->fighter.percent < 0.0F || e->fighter.percent > 1100.0F)
                find(w, t, "nan", e, "percent", "percent %g", (double)e->fighter.percent);
            u8 c = klass_of(w, e);
            bool dead = reviving(w, e) || c == SM_SC_DEAD;
            bool st_new = e->sm.id != tr->status;
            // status durations: the outliers are judged across the whole run (tools/fuzz/fuzz.py), the absolute cap here
            if (e->sm.id != tr->status) {
                if (tr->status != -9999) stat_end(e->fighter.chr, tr->status, t - tr->since, tr->cls, tr->name);
                tr->status = e->sm.id;
                tr->since = t;
                tr->cls = c;
                tr->name = status_name(w, e);
            } else if (t - tr->since == STUCK_TICKS && c != SM_SC_WAIT && c != SM_SC_SQUAT && !dead && e->fighter.role != SM_BODY_COMPANION) {
                find(w, t, "stuck_status", e, NULL, "one status for %d ticks (class %s)", STUCK_TICKS, split_class_name(c));
            }
            // the drawn pose, once a tick (the checks below and the bind pose share it)
            FuzzPose fp;
            ade(e)->pose(w, e, &fp);
            // frozen in the air
            bool moved = sm_absf(e->posture.pos.x - tr->pos.x) + sm_absf(e->posture.pos.y - tr->pos.y) > 1e-5F;
            if (e->situation == SM_AIR && !moved && !dead && c != SM_SC_CAPTURE && c != SM_SC_THROWN && c != SM_SC_LEDGE && c != SM_SC_ENTRY &&
                c != SM_SC_REVIVE && hitlag_left(w, e) == 0 && e->fighter.role != SM_BODY_COMPANION &&   // (Rosalina's Luma hovers by her)
                !fp.hidden) {   // (not drawn: a fighter in an Inhale's mouth waits there, still, until the hold runs out, 246 ticks at high percent; unseen_free
                                // is the oracle for a hidden fighter left free)
                if (++tr->still == FROZEN_TICKS) find(w, t, "frozen_air", e, NULL, "airborne without moving for %d ticks (class %s)", FROZEN_TICKS, split_class_name(c));
            } else {
                tr->still = 0;
            }
            fighter_oracles(w, t, e, tr, &fp, c, dead, st_new, moved);
            // frozen: nothing advances (the animation's frame included)
            s32 pp = e->fighter.port;
            bool idle_pad = pp < 0 || pp >= NPORTS || fz_pad_eq(&s_pads_now[pp], &(SmPad){ 0 });
            bool same = !moved && fp.motion == tr->f_motion && fp.frame == tr->f_frame && hitlag_left(w, e) == 0 && idle_pad;
            bool may_hold = dead || c == SM_SC_WAIT || c == SM_SC_SQUAT || c == SM_SC_SHIELD || c == SM_SC_LEDGE || c == SM_SC_DOWN ||
                            c == SM_SC_CAPTURE || c == SM_SC_ENTRY || c == SM_SC_REVIVE || e->fighter.role == SM_BODY_COMPANION;
            // holding someone who is held (a grab's wait, Bowser's Klaw): the hold's pose waits for the throw or the escape
            if (!may_hold && (c == SM_SC_CATCH || c == SM_SC_SPECIAL || c == SM_SC_OTHER))
                for (s32 j = 0; j < w->nentities && !may_hold; j++)
                    may_hold = j != i && w->entities[j].kind == SM_KIND_FIGHTER && klass_of(w, &w->entities[j]) == SM_SC_CAPTURE;
            if (same && !may_hold) {
                if (++tr->frozen == STILL_TICKS) find(w, t, "frozen", e, NULL, "status, motion %d, frame %.1f and position unchanged for %d ticks (class %s)", fp.motion,
                                                     (double)fp.frame, STILL_TICKS, split_class_name(c));
            } else {
                tr->frozen = 0;
            }
            tr->f_motion = fp.motion;
            tr->f_prev_status = fp.prev_status;
            tr->f_turning = fp.turning;
            tr->f_frame = fp.frame;
            tr->pos = e->posture.pos;
            // held with nobody holding
            if (c == SM_SC_CAPTURE || c == SM_SC_THROWN) {
                bool holder = false;
                for (s32 j = 0; j < w->nentities && !holder; j++) {
                    const Entity *o = &w->entities[j];
                    if (j == i || o->kind != SM_KIND_FIGHTER) continue;
                    u8 oc = klass_of(w, o);
                    holder = oc == SM_SC_CATCH || oc == SM_SC_SPECIAL || oc == SM_SC_ATTACK || oc == SM_SC_ATTACK_AIR || oc == SM_SC_OTHER;
                }
                if (!holder && ++tr->held == HELD_TICKS) find(w, t, "held_orphan", e, NULL, "held or thrown (class %s) with no fighter grabbing for %d ticks", split_class_name(c), HELD_TICKS);
                if (holder) tr->held = 0;
            } else {
                tr->held = 0;
            }
            s32 hl = hitlag_left(w, e);
            if (hl > 90 && ++tr->hitlag == 3) find(w, t, "stuck_hitlag", e, NULL, "hitlag %d", hl);
            if (hl <= 90) tr->hitlag = 0;
            // the drawn pose
            if (ade(e)->pose && !dead && c != SM_SC_ENTRY) {
                const FuzzPose ps = fp;
                // the pose decides where the game's is compared (Melee keeps the last pose when a clip is missing); a missing clip
                // where it isn't (SSB64, Smash 4: motion_missing below)
                bool bind = !ps.hidden && (ps.have_pose ? ps.njoints >= 10 && ps.posed <= (ps.njoints / 50 > 1 ? ps.njoints / 50 : 1)
                                                        : ps.clip_missing && e->game != SM_GAME_SSB64);
                if (bind && ++tr->bind == 3)
                    find(w, t, "bind_pose", e, ps.clip_missing ? "clip missing" : "rest pose", "motion %d frame %.1f: %d of %d joints off rest%s", ps.motion,
                         (double)ps.frame, ps.posed, ps.njoints, ps.clip_missing ? " (its clip is missing)" : "");
                if (!bind) tr->bind = 0;
                if (ps.clip_missing && (e->game == SM_GAME_SSB64 || e->game == SM_GAME_SM4SH) && !ps.hidden) find(w, t, "motion_missing", e, NULL, "motion %d has no clip", ps.motion);
            }
        } else if (e->kind == SM_KIND_ARTICLE || e->kind == SM_KIND_ITEM) {
            if (tr->serial != e->link.serial || tr->born == 0) {
                memset(tr, 0, sizeof *tr);
                tr->status = -9999;
                tr->serial = e->link.serial;
                tr->born = t ? t : 1;
                tr->pos = e->posture.pos;
                const Entity *ow = world_entity(w, e->link.owner);
                tr->owner_status = ow ? ow->sm.id : -1;
            }
            const Entity *ow = world_entity(w, e->link.owner);
            // the fighter the finding is filed under (a split's dormant body too: its articles fly on, §18.3, and are still its)
            const Entity *rep = ow && (ow->kind == SM_KIND_FIGHTER || ow->kind == SM_KIND_DORMANT) ? ow : NULL;
            const Entity *walk = ow;
            for (s32 k = 0; k < 4 && walk && walk->kind != SM_KIND_FIGHTER && walk->kind != SM_KIND_DORMANT; k++) walk = world_entity(w, walk->link.owner);
            if (!rep && walk && (walk->kind == SM_KIND_FIGHTER || walk->kind == SM_KIND_DORMANT)) rep = walk;
            char what[64];
            snprintf(what, sizeof what, "%s kind %d", e->kind == SM_KIND_ARTICLE ? "article" : "item", e->kind == SM_KIND_ARTICLE ? e->art.kind : e->sm.id);
            long age = t - tr->born;
            if (!finite3(e->posture.pos) && !tr->rep_off) {
                tr->rep_off = 1;
                find(w, t, "nan", rep ? rep : e, what, "object position %g %g", (double)e->posture.pos.x, (double)e->posture.pos.y);
            }
            if (e->link.owner != SM_NO_ENTITY && !ow) {
                if (++tr->orphan == 30 && !tr->rep_orphan) {
                    tr->rep_orphan = 1;
                    find(w, t, "obj_orphan", rep ? rep : e, what, "owner gone; age %ld at (%.1f, %.1f), spawned in owner status %d", age, (double)e->posture.pos.x,
                         (double)e->posture.pos.y, tr->owner_status);
                }
            }
            if (age == OBJ_LONG && !tr->rep_long && !spawned_item(w, e)) {   // (the spawner's items lie until their game removes them)
                tr->rep_long = 1;
                find(w, t, "obj_long_lived", rep ? rep : e, what, "alive %d ticks at (%.1f, %.1f), spawned in owner status %d", OBJ_LONG, (double)e->posture.pos.x,
                     (double)e->posture.pos.y, tr->owner_status);
            }
            bool moved = sm_absf(e->posture.pos.x - tr->pos.x) + sm_absf(e->posture.pos.y - tr->pos.y) > 1e-4F;
            tr->pos = e->posture.pos;
            f32 near = 1e30F;
            for (s32 j = 0; j < w->nentities; j++) {
                const Entity *o = &w->entities[j];
                if (o->kind != SM_KIND_FIGHTER) continue;
                f32 d = sm_absf(o->posture.pos.x - e->posture.pos.x) + sm_absf(o->posture.pos.y - e->posture.pos.y);
                if (d < near) near = d;
            }
            // (each article in its own game's units and stage view: a mixed match's other game's shots were judged by port 0's)
            const StageInfo *eg = gi(e);
            // (an item of the match's spawner lies on the stage until it expires, by design: --items)
            if (!moved && near > 60.0F * eg->unit && !spawned_item(w, e)) {
                if (++tr->obj_still == OBJ_STILL && !tr->rep_still) {
                    tr->rep_still = 1;
                    find(w, t, "obj_stuck", rep ? rep : e, what, "still for %d ticks at (%.1f, %.1f), %.0f units from the nearest fighter; age %ld", OBJ_STILL,
                         (double)e->posture.pos.x, (double)e->posture.pos.y, (double)near, age);
                }
            } else {
                tr->obj_still = 0;
            }
            f32 m = 20.0F * eg->unit;
            bool off = e->posture.pos.x < eg->blast.left - m || e->posture.pos.x > eg->blast.right + m || e->posture.pos.y < eg->blast.bottom - m ||
                       e->posture.pos.y > eg->blast.top + m;
            if (off && eg->ok) {
                if (++tr->obj_off == OBJ_OFF && !tr->rep_off) {
                    tr->rep_off = 1;
                    find(w, t, "obj_off_blast", rep ? rep : e, what, "past the blast zone for %d ticks at (%.1f, %.1f); age %ld", OBJ_OFF, (double)e->posture.pos.x,
                         (double)e->posture.pos.y, age);
                }
            } else {
                tr->obj_off = 0;
            }
        } else {
            tr->serial = 0;
            tr->born = 0;
            tr->status = -9999;
            tr->was_active = false, tr->facing = 0, tr->snap_n = 0;   // (a body out of the World, Melee's Sheik while Zelda plays: nothing to compare with when it comes back)
        }
    }
}

// --- the interaction oracles (--interact, mixed-game matches; docs/FUZZ.md §8) -----------------------------------
// On with a family or in a mixed match (s_ix), so the base runs and their regression scripts see what they always did.
//   floor_through, wall_through, ceil_through  a fighter crossed a solid line of the stage (as its game sees the stage)
//                   in one tick: from above a floor to 4 units below it (its feet), 4 units into a wall's solid side (the
//                   side point that meets it), up through a ceiling (its middle)
//                   (drop-through lines, Brawl's supersoft ones, the ledge and its getups, holds and throws aside)
//   ground_no_floor grounded for 10 ticks with no floor under it (its floor line gone, or 3 units and more off it)
//   ko_missed       past a side or the bottom blast zone (and 20 units more) for 30 ticks, neither dead nor reviving
//   hit_insane      a damage outcome with a non-finite or impossible value: damage, knockback, launch speed, hitstun
//                   or hitlag (any hit; "cross" in `what` when the two sides are of different games)
//   xg_kb_zero      (low confidence) a hit across games that did 3% or more and gave no knockback at all
//   xhold_bad       a hold across games (World.xholds) whose held fighter isn't held, is 60 units from its holder, or
//                   lasts 1500 ticks
//   catch_orphan    holding (a grab's class) for 300 ticks with no fighter held
//   obj_owner_bad   an article or item whose owner is itself or no fighter (a parked body included), article or item
//   reflect_bad     an article reflected 4 ticks ago that still flies at its reflector, the way it flew, under its old owner (a reflect
//                   that turns a shot round toward its reflector is the game's rule: Melee reverses the speed, it_80273030)
static bool s_ix;               // the interaction oracles are on
static long s_nhits, s_nxhits, s_ngrabs, s_nreflects, s_nclanks;   // (the summary: what met what)

typedef struct IxTrack {
    u32 serial;                 // the entity this slot tracked last tick (0 none)
    Vec2 pos, feet, mid;        // last tick: position, the collision shape's bottom and its middle
    f32 pos2;                   // (an article) its x the tick before last
    Diamond diam;               // (a fighter) its collision shape last tick
    long ground_bad, off_blast, catch_alone, ledge_t;
    s32 xhold_far;
} IxTrack;
static IxTrack s_ix_tr[SM_MAX_ENTITIES];
typedef struct IxReflect { u32 serial; s8 art, refl; s32 owner; long t; f32 x0, vx0; } IxReflect;   // vx0: its x speed as it was reflected (the tick before)
static IxReflect s_refl[16];
static long s_xhold_rep[SM_XHOLDS];

static void ix_reset(void)
{
    memset(s_ix_tr, 0, sizeof s_ix_tr);
    memset(s_refl, 0, sizeof s_refl);
    memset(s_xhold_rep, 0, sizeof s_xhold_rep);
    s_nhits = s_nxhits = s_ngrabs = s_nreflects = s_nclanks = 0;
}

static f32 seg_y_at(Vec2 a, Vec2 b, f32 x, bool *in)
{
    if (a.x > b.x) { Vec2 c = a; a = b; b = c; }
    *in = b.x - a.x > 0.001F && x > a.x && x < b.x;
    return *in ? a.y + (b.y - a.y) * ((x - a.x) / (b.x - a.x)) : 0.0F;
}
static f32 seg_x_at(Vec2 a, Vec2 b, f32 y, f32 margin, bool *in)
{
    if (a.y > b.y) { Vec2 c = a; a = b; b = c; }
    *in = b.y - a.y > 0.001F && y > a.y + margin && y < b.y - margin;
    return *in ? a.x + (b.x - a.x) * ((y - a.y) / (b.y - a.y)) : 0.0F;
}

// The --inject proofs of these oracles feed a made-up case through the same judgement.
static bool inj(const char *o) { return O.inject && !strcmp(O.inject, o); }

// A line of a drop-through platform's outline (its ceiling and sides: jumped through from below and the sides by design):
// a pass floor within 8 links along the line's chain either way.
static bool pass_outline(const Stage *st, s32 l)
{
    for (s32 dir = 0; dir < 2; dir++) {
        s32 k = l;
        for (s32 n = 0; n < 8; n++) {
            k = dir ? st->lines[k].next : st->lines[k].prev;
            if (k < 0 || k >= st->nlines || k == l) break;
            if (st->lines[k].kind == SM_LINE_FLOOR && (stage_line_flags(st, k, 0) & SM_SURF_PASS)) return true;
        }
    }
    return false;
}

// Fighter e crossed a solid line between last tick (p0: feet f0, middle m0) and now?
static void geo_check(World *w, long t, const Entity *e, const IxTrack *it, u8 c)
{
    const f32 u = gi(e)->unit, M = 4.0F * u;
    Vec2 f0 = it->feet, m0 = it->mid;
    Vec2 f1 = { e->posture.pos.x, e->posture.pos.y + e->coll.diamond.bottom };
    Vec2 m1 = { e->posture.pos.x, e->posture.pos.y + (e->coll.diamond.top + e->coll.diamond.bottom) * 0.5F };
    if (inj("floor_through") && t >= 400 && t % 50 == 0 && e == active(w, 0)) {   // (the proof: feet just above the main floor last tick, 10 units under it now)
        const StageInfo *g = gi(e);
        f32 x = (g->ledge[0].x + g->ledge[1].x) * 0.5F, yf = seg_y_at(g->ledge[0], g->ledge[1], x, &(bool){ false });
        f0 = (Vec2){ x, yf + 0.2F * u }, f1 = (Vec2){ x, yf - 10.0F * u };
    }
    // (a jump of more than TELEPORT_UNITS in the tick is the teleport oracle's: a respawn, a warp)
    if ((sm_absf(m1.x - m0.x) + sm_absf(m1.y - m0.y)) / u > TELEPORT_UNITS) return;
    GameId was = sim_view_ent(w, e);
    Stage st = world_stage_view(w);
    for (s32 l = 0; l < st.nlines; l++) {
        const StageLine *ln = &st.lines[l];
        if (!stage_line_on(&st, l) || stage_line_absent(&st, l)) continue;
        if (ln->kind != SM_LINE_FLOOR && pass_outline(&st, l)) continue;
        const StageObject *ob = ln->object >= 0 ? &st.objects[ln->object] : NULL;
        Vec2 dv = ob ? ob->vel : (Vec2){ 0, 0 };   // (a moving part: where the line was last tick)
        // (a part that jumped more than TELEPORT_UNITS in the tick, Melee Poke Floats' next float put in place: the line went through the
        // fighter, not the fighter through it)
        if ((sm_absf(dv.x) + sm_absf(dv.y)) / u > TELEPORT_UNITS) continue;
        for (s32 sg = 0; sg < stage_line_nsegs(&st, l); sg++) {
            u32 fl = stage_line_flags(&st, l, sg);
            if (fl & (SM_SURF_PASS | SM_SURF_SUPERSOFT)) continue;
            Vec2 a = stage_line_vert(&st, l, sg), b = stage_line_vert(&st, l, sg + 1);
            Vec2 a0 = { a.x - dv.x, a.y - dv.y }, b0 = { b.x - dv.x, b.y - dv.y };
            bool in0, in1;
            if (ln->kind == SM_LINE_FLOOR) {
                f32 y0 = seg_y_at(a0, b0, f0.x, &in0), y1 = seg_y_at(a, b, f1.x, &in1);
                if (in0 && in1 && f0.y >= y0 - 0.5F * u && f1.y < y1 - M) {
                    find(w, t, "floor_through", e, NULL, "through floor %d (%.1f, %.1f)-(%.1f, %.1f): feet %.1f above it, then %.1f below (class %s)", l, (double)a.x, (double)a.y,
                         (double)b.x, (double)b.y, (double)((f0.y - y0) / u), (double)((y1 - f1.y) / u), split_class_name(c));
                    goto done;
                }
            } else if (ln->kind == SM_LINE_CEIL) {
                // (a fighter on the floor is not stopped by a ceiling over it: a head that comes to reach one is the body's shape changing, not a crossing)
                if (e->situation != SM_AIR) continue;
                f32 t0y = it->pos.y + it->diam.top, t1y = e->posture.pos.y + e->coll.diamond.top;   // (the head: the top point meets a ceiling)
                f32 y0 = seg_y_at(a0, b0, m0.x, &in0), y1 = seg_y_at(a, b, m1.x, &in1);
                if (in0 && in1 && t0y <= y0 + 0.5F * u && t1y > y1 + M) {
                    find(w, t, "ceil_through", e, NULL, "up through ceiling %d (class %s)", l, split_class_name(c));
                    goto done;
                }
            } else {
                // into the solid side only (a right wall faces +x, sm_env.c seg_normal: the solid is at -x; a left wall's at +x):
                // a push back out of a wall is the game's own correction, not a crossing
                f32 sd = ln->kind == SM_LINE_RWALL ? -1.0F : 1.0F;
                // the body's side point that meets such a wall (sm_env.c: x + right against a left wall, x + left against a right
                // one, at side_y), last tick and now
                bool lw = ln->kind == SM_LINE_LWALL;
                Vec2 s0 = { it->pos.x + (lw ? it->diam.right : it->diam.left), it->pos.y + it->diam.side_y };
                Vec2 s1 = { e->posture.pos.x + (lw ? e->coll.diamond.right : e->coll.diamond.left), e->posture.pos.y + e->coll.diamond.side_y };
                f32 x0 = seg_x_at(a0, b0, s0.y, M, &in0), x1 = seg_x_at(a, b, s1.y, M, &in1);
                if (in0 && in1 && (s0.x - x0) * sd < -0.5F * u && (s1.x - x1) * sd > M) {
                    find(w, t, "wall_through", e, NULL, "through wall %d from %.1f to %.1f of it (class %s)", l, (double)((s0.x - x0) / u), (double)((s1.x - x1) / u), split_class_name(c));
                    goto done;
                }
            }
        }
    }
done:
    sim_view_as(w, was);
}

// One damage outcome's values: why it is impossible, or NULL.
static const char *hit_bad(const HitEvent *ev, f32 vscale)
{
    if (!isfinite(ev->damage) || ev->damage < -0.01F || ev->damage > 500.0F) return "damage";
    if (!isfinite(ev->knockback) || ev->knockback < -0.01F || ev->knockback > 5000.0F) return "knockback";
    if (!isfinite(ev->launch.x) || !isfinite(ev->launch.y) || (sm_absf(ev->launch.x) + sm_absf(ev->launch.y)) * vscale > 600.0F) return "launch";
    if (ev->hitstun > 1500) return "hitstun";
    if (ev->hitlag > 60 || ev->hitlag_attacker > 60) return "hitlag";
    return NULL;
}

static void ix_hits(World *w, long t)
{
    const HitLog *hl = &w->hitlog;
    u32 n = hl->n < SM_HIT_EVENTS ? hl->n : SM_HIT_EVENTS;
    for (u32 i = 0; i <= n; i++) {
        HitEvent fake;
        const HitEvent *ev;
        if (i == n) {   // (the proof: a made-up outcome with a non-finite knockback, on port 0's fighter)
            if (!inj("hit_insane") || t < 400 || t % 50) break;
            memset(&fake, 0, sizeof fake);
            fake.kind = SM_HEV_DAMAGE, fake.attacker = -1, fake.xg = -1;
            const Entity *me = active(w, 0);
            fake.victim = me ? (s8)entity_index(w, me) : -1;
            fake.knockback = NAN;
            ev = &fake;
        } else {
            ev = &hl->ev[i];
        }
        if (ev->kind == SM_HEV_HIT) s_nhits++, s_nxhits += ev->xg >= 0;
        if (ev->kind == SM_HEV_GRAB) s_ngrabs++;
        if (ev->kind == SM_HEV_CLANK) s_nclanks++;
        const Entity *vic = ev->victim >= 0 && ev->victim < w->nentities ? &w->entities[ev->victim] : NULL;
        const Entity *atk = ev->attacker >= 0 && ev->attacker < w->nentities ? &w->entities[ev->attacker] : NULL;
        if (ev->kind == SM_HEV_REFLECT) {
            s_nreflects++;
            if (atk && vic && atk->kind != SM_KIND_FIGHTER)
                for (s32 k = 0; k < 16; k++)
                    if (!s_refl[k].serial) {
                        s_refl[k] = (IxReflect){ atk->link.serial, ev->attacker, ev->victim, atk->link.owner, t, atk->posture.pos.x, s_ix_tr[ev->attacker].pos.x - s_ix_tr[ev->attacker].pos2 };
                        break;
                    }
        }
        if (ev->kind != SM_HEV_DAMAGE || !vic) continue;
        bool cross = ev->xg >= 0 || (atk && atk->game != vic->game);
        const char *why = hit_bad(ev, 1.0F / gi(vic)->unit);
        if (why)
            find(w, t, "hit_insane", vic, cross ? "cross" : NULL, "%s: damage %g knockback %g launch (%g, %g) hitstun %d hitlag %d/%d%s", why, (double)ev->damage, (double)ev->knockback,
                 (double)ev->launch.x, (double)ev->launch.y, ev->hitstun, ev->hitlag, ev->hitlag_attacker, cross ? " (across games)" : "");
        // (SSB64's event carries the knockback after its own modifiers: a hit in the hitlag of a stronger one only flashes, ftCommonDamageUpdateMain's last branch,
        // and armor takes off its resistance; the knockback the hit brought, before them, is game[SSB64_EV_KB_RAW]: a ROB laser in Ness's launch hitlag, FUZZ-FIX-B)
        const bool ssb64_mod = vic->game == SM_GAME_SSB64 && ev->game[SSB64_EV_KB_RAW] != 0;
        if (cross && ev->source == SM_HSRC_HIT && ev->damage >= 3.0F && ev->knockback <= 0.0F && ev->launch.x == 0.0F && ev->launch.y == 0.0F && !ssb64_mod)
            find(w, t, "xg_kb_zero", vic, atk ? ade(atk)->name : NULL, "a %.1f%% hit across games gave no knockback", (double)ev->damage);
    }
}

static void ix_oracles(World *w, long t)
{
    if (!s_ix) return;
    ix_hits(w, t);
    bool placed = t - s_place_tick <= 5;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        IxTrack *it = &s_ix_tr[i];
        bool fighter = e->kind == SM_KIND_FIGHTER;
        if (!fighter && e->kind != SM_KIND_ARTICLE && e->kind != SM_KIND_ITEM) {
            it->serial = 0;
            continue;
        }
        bool fresh = it->serial != e->link.serial + 1u;   // (serial + 1: 0 is a free slot, a fighter's serial may be 0)
        if (fresh) memset(it, 0, sizeof *it), it->ledge_t = -9999;
        if (!fighter) {
            const Entity *ow = world_entity(w, e->link.owner);
            if (e->link.owner != SM_NO_ENTITY && ow && (ow == e || (ow->kind != SM_KIND_FIGHTER && ow->kind != SM_KIND_ARTICLE && ow->kind != SM_KIND_ITEM && ow->kind != SM_KIND_DORMANT)) && !it->ground_bad) {
                it->ground_bad = 1;
                char what[48];
                snprintf(what, sizeof what, "%s kind %d", e->kind == SM_KIND_ARTICLE ? "article" : "item", e->kind == SM_KIND_ARTICLE ? e->art.kind : e->sm.id);
                find(w, t, "obj_owner_bad", e, what, "owner %d is %s (entity kind %d)", e->link.owner, ow == e ? "itself" : "not a fighter, article or item", (int)ow->kind);
            }
            it->pos2 = fresh ? e->posture.pos.x : it->pos.x;   // (an article: where it was the last two ticks, its speed before a reflect)
            it->pos = (Vec2){ e->posture.pos.x, e->posture.pos.y };
            it->serial = e->link.serial + 1u;
            continue;
        }
        u8 c = klass_of(w, e);
        bool dead = reviving(w, e) || c == SM_SC_DEAD || c == SM_SC_REVIVE || c == SM_SC_ENTRY;
        const StageInfo *g = gi(e);
        if (c == SM_SC_LEDGE) it->ledge_t = t;
        // through the stage
        bool held = c == SM_SC_CAPTURE || c == SM_SC_THROWN;
        if (!fresh && !placed && !dead && !held && t - it->ledge_t > 60 && e->fighter.role != SM_BODY_COMPANION) geo_check(w, t, e, it, c);
        // grounded on nothing
        bool gbad = false;
        if (e->situation == SM_GROUND && !dead && !held && c != SM_SC_LEDGE && !placed) {
            s32 l = e->coll.floor_line;
            GameId was = sim_view_ent(w, e);
            Stage st = world_stage_view(w);
            f32 dist = 0.0F;
            if (l < 0 || l >= st.nlines || !stage_line_on(&st, l) || stage_line_absent(&st, l)) gbad = true;
            else if (env_floor_project(w, l, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &dist, NULL, NULL) && sm_absf(dist) > 3.0F * g->unit) gbad = true;
            sim_view_as(w, was);
        }
        if (inj("ground_no_floor") && e == active(w, 0) && t >= 400 && t < 420) gbad = true;
        if (gbad) {
            if (++it->ground_bad == 10) find(w, t, "ground_no_floor", e, NULL, "grounded with no floor under it for 10 ticks (floor line %d, class %s)", e->coll.floor_line, split_class_name(c));
        } else {
            it->ground_bad = 0;
        }
        // past the blast zone and not KO'd
        f32 m = 20.0F * g->unit;
        // (the sides and the bottom only: past the top a fighter is KO'd only rising fast or launched, by each game's rule: Brawl's
        // Fighter::checkDead top_dead, claim brawl.ko.top; a fighter drifting above it falls back by design)
        bool off = g->ok && (e->posture.pos.x < g->blast.left - m || e->posture.pos.x > g->blast.right + m || e->posture.pos.y < g->blast.bottom - m);
        if (off && !dead && !held) {
            if (++it->off_blast == 30) find(w, t, "ko_missed", e, NULL, "past the blast zone for 30 ticks at (%.1f, %.1f), not KO'd (class %s)", (double)e->posture.pos.x, (double)e->posture.pos.y,
                                            split_class_name(c));
        } else {
            it->off_blast = 0;
        }
        // holding nobody
        if (c == SM_SC_CATCH) {
            bool any = false;
            for (s32 j = 0; j < w->nentities && !any; j++) any = j != i && w->entities[j].kind == SM_KIND_FIGHTER && klass_of(w, &w->entities[j]) == SM_SC_CAPTURE;
            if (!any && ++it->catch_alone == 300) find(w, t, "catch_orphan", e, NULL, "in a hold's class for 300 ticks with nobody held");
            if (any) it->catch_alone = 0;
        } else {
            it->catch_alone = 0;
        }
        it->serial = e->link.serial + 1u;
        it->pos = (Vec2){ e->posture.pos.x, e->posture.pos.y };
        it->feet = (Vec2){ e->posture.pos.x, e->posture.pos.y + e->coll.diamond.bottom };
        it->mid = (Vec2){ e->posture.pos.x, e->posture.pos.y + (e->coll.diamond.top + e->coll.diamond.bottom) * 0.5F };
        it->diam = e->coll.diamond;
    }
    // the holds across games
    for (s32 k = 0; k < SM_XHOLDS; k++) {
        const XHold *h = &w->xholds.h[k];
        if ((u32)k >= w->xholds.n || h->held < 0) {   // (the slots past n are free: zeroed, so held 0, not -1)
            s_xhold_rep[k] = 0;
            continue;
        }
        const Entity *hd = h->held < w->nentities ? &w->entities[h->held] : NULL, *ho = h->holder >= 0 && h->holder < w->nentities ? &w->entities[h->holder] : NULL;
        const char *why = NULL;
        char det[160] = "";
        if (!hd || !ho || hd->kind != SM_KIND_FIGHTER || ho->kind != SM_KIND_FIGHTER) why = "not two fighters";
        else {
            u8 hc = klass_of(w, hd);
            f32 dx = hd->posture.pos.x / gi(hd)->unit - ho->posture.pos.x / gi(ho)->unit, dy = hd->posture.pos.y / gi(hd)->unit - ho->posture.pos.y / gi(ho)->unit;
            f32 d = sm_absf(dx) + sm_absf(dy);
            IxTrack *it = &s_ix_tr[h->held];
            it->xhold_far = d > 60.0F ? it->xhold_far + 1 : 0;
            if (hc != SM_SC_CAPTURE && hc != SM_SC_THROWN && hc != SM_SC_OTHER) why = "the held fighter isn't held", snprintf(det, sizeof det, " (class %s)", split_class_name(hc));
            else if (it->xhold_far >= 3) why = "too far", snprintf(det, sizeof det, " (%.0f units)", (double)d);
            else if (w->tick - h->since > 1500) why = "too long";
        }
        if (why && !s_xhold_rep[k]) {
            s_xhold_rep[k] = 1;
            find(w, t, "xhold_bad", hd && hd->kind == SM_KIND_FIGHTER ? hd : NULL, why, "a hold across games: %s%s", why, det);
        }
    }
    // articles reflected 4 ticks ago
    for (s32 k = 0; k < 16; k++) {
        IxReflect *r = &s_refl[k];
        if (!r->serial || t - r->t < 4) continue;
        const Entity *a = r->art < w->nentities ? &w->entities[r->art] : NULL, *rf = r->refl < w->nentities ? &w->entities[r->refl] : NULL;
        if (a && rf && a->link.serial == r->serial && a->kind != SM_KIND_NONE && a->link.owner == r->owner) {
            f32 toward = (rf->posture.pos.x / gi(rf)->unit - r->x0 / gi(a)->unit) * (a->posture.pos.x - r->x0);
            if (toward > 0.0F && (a->posture.pos.x - r->x0) * r->vx0 > 0.0F && sm_absf(a->posture.pos.x - rf->posture.pos.x * gi(a)->unit / gi(rf)->unit) < sm_absf(r->x0 - rf->posture.pos.x * gi(a)->unit / gi(rf)->unit)) {
                char what[48];
                snprintf(what, sizeof what, "article kind %d", a->kind == SM_KIND_ARTICLE ? a->art.kind : a->sm.id);
                find(w, t, "reflect_bad", rf, what, "an article it reflected 4 ticks ago still flies at it, its owner unchanged");
            }
        }
        r->serial = 0;
    }
}

// --- the effects' oracles ---------------------------------------------------------------------------------------
// The effects are drawn in the stage's game's units (a mixed match's presentation scales every game's into them,
// sm_units_to_stage): this section's G is the stage's game's.
#undef G
#define G (GG[s_fx_stage_game > 0 && GG[s_fx_stage_game].ok ? s_fx_stage_game : O.game])

#define FX_EVERY 4              // ticks between draws
#define FX_CELL 8.0F            // canonical units: an effect left in place is a cell of the stage drawn into draw after draw
#define FX_CELLS 512
#define FX_TRIS 4096            // triangles looked at per draw at most (an even sample of the rest)
typedef struct FxCell { s32 kx, ky; long first, last; u8 rep; } FxCell;
static FxCell s_fxc[FX_CELLS];
static s32 s_nfxc;
static long s_fx_off_since;
static f32 s_fx_offx, s_fx_offy;   // the last point drawn past the blast zone (fx_off_blast's detail)
static bool s_fx_nan_rep, s_fx_off_rep;
static long s_fx_ops, s_fx_draws;   // (the summary's: the effects did draw)
static FuzzVfx *s_fx;
typedef struct FxLong { char name[48]; s32 ent; } FxLong;
static FxLong s_fxl[64];
static s32 s_nfxl;

static void fx_reset(void)
{
    s_nfxc = 0;
    s_fx_off_since = -1;
    s_fx_nan_rep = s_fx_off_rep = false;
    s_fx_ops = s_fx_draws = 0;
    s_nfxl = 0;
}

static f32 fx_nearest(const World *w, f32 x, f32 y)
{
    f32 near = 1e30F;
    for (s32 j = 0; j < w->nentities; j++) {
        const Entity *e = &w->entities[j];
        if (e->kind != SM_KIND_FIGHTER) continue;
        f32 k = G.unit / gi(e)->unit;   // (its game's units into the stage's)
        f32 d = sm_absf(e->posture.pos.x * k - x) + sm_absf(e->posture.pos.y * k - y);
        if (d < near) near = d;
    }
    return near;
}

// One drawn point of an effect (a triangle's centre, a model's place) into this draw's judgement.
static void fx_point(const World *w, long t, f32 cx, f32 cy, bool *off_any, s32 *seen, s32 *nseen)
{
    f32 m = 20.0F * G.unit;
    if (G.ok && (cx < G.blast.left - m || cx > G.blast.right + m || cy < G.blast.bottom - m || cy > G.blast.top + m)) *off_any = true, s_fx_offx = cx, s_fx_offy = cy;
    f32 near = fx_nearest(w, cx, cy);
    if (near < 60.0F * G.unit) return;
    s32 kx = (s32)floorf(cx / (FX_CELL * G.unit)), ky = (s32)floorf(cy / (FX_CELL * G.unit));
    s32 i = 0;
    for (; i < s_nfxc; i++)
        if (s_fxc[i].kx == kx && s_fxc[i].ky == ky) break;
    if (i == s_nfxc) {
        if (s_nfxc == FX_CELLS) return;
        s_fxc[s_nfxc++] = (FxCell){ kx, ky, t, t, 0 };
    }
    FxCell *k = &s_fxc[i];
    if (k->last == t) return;
    k->last = t;
    (void)seen, (void)nseen;
    if (k->last - k->first >= OBJ_STILL && !k->rep) {
        k->rep = 1;
        find(w, t, "fx_stuck", NULL, "fx", "an effect drawn around (%.1f, %.1f) for %ld ticks, %.0f units from the nearest fighter", (double)cx, (double)cy, k->last - k->first,
             (double)(near / G.unit));
    }
}

static void fx_oracles(const VfxDrawList *dl, const World *w, long t)
{
    if (!dl) return;
    bool off_any = false;
    s_fx_draws++;
    s_fx_ops += dl->nop;
    u32 ntri = 0;
    for (u32 o = 0; o < dl->nop; o++)
        if (dl->op[o].kind == VFX_OP_TRIS && dl->op[o].first + dl->op[o].count <= dl->nv) ntri += dl->op[o].count / 3;
    u32 stride = ntri > FX_TRIS ? (ntri + FX_TRIS - 1) / FX_TRIS : 1;
    u32 tri = 0;
    for (u32 o = 0; o < dl->nop; o++) {
        const VfxOp *op = &dl->op[o];
        if (op->kind == VFX_OP_TRIS) {
            if (!op->count || op->first + op->count > dl->nv) continue;
            // each triangle on its own: one op batches every particle of a state, from any number of effects
            for (u32 k = op->first; k + 2 < op->first + op->count; k += 3, tri++) {
                const f32 *a = dl->v[k].pos, *b = dl->v[k + 1].pos, *c = dl->v[k + 2].pos;
                bool bad = false;
                for (s32 q = 0; q < 3; q++) {
                    const f32 *pp = q == 0 ? a : q == 1 ? b : c;
                    if (!isfinite(pp[0]) || !isfinite(pp[1]) || !isfinite(pp[2]) || fabsf(pp[0]) > 1e6F || fabsf(pp[1]) > 1e6F) bad = true;
                }
                if (bad) {
                    if (!s_fx_nan_rep) find(w, t, "fx_nan", NULL, "fx", "an effect drawn with a non-finite or huge vertex (op %u, triangles)", o);
                    s_fx_nan_rep = true;
                    continue;
                }
                if (tri % stride) continue;
                fx_point(w, t, (a[0] + b[0] + c[0]) / 3.0F, (a[1] + b[1] + c[1]) / 3.0F, &off_any, NULL, NULL);
            }
        } else {
            if (!op->npal || op->pal_first >= dl->npal) continue;
            const Mat43 *mm = &dl->pal[op->pal_first];
            f32 cx = mm->m[3][0], cy = mm->m[3][1];
            if (!isfinite(cx) || !isfinite(cy) || fabsf(cx) > 1e6F || fabsf(cy) > 1e6F) {
                if (!s_fx_nan_rep) find(w, t, "fx_nan", NULL, "fx", "an effect drawn with a non-finite or huge vertex (op %u, model)", o);
                s_fx_nan_rep = true;
                continue;
            }
            fx_point(w, t, cx, cy, &off_any, NULL, NULL);
        }
    }
    // the test hook (--inject fx_stuck / fx_off_blast): a point drawn where the oracle must see it, every draw
    if (O.inject && !strcmp(O.inject, "fx_stuck")) fx_point(w, t, G.cx, G.blast.top - 20.0F * G.unit, &off_any, NULL, NULL);
    if (O.inject && !strcmp(O.inject, "fx_off_blast")) fx_point(w, t, G.blast.right + 60.0F * G.unit, G.floor_y, &off_any, NULL, NULL);
    // cells not drawn into lately are gone
    for (s32 i = 0; i < s_nfxc;)
        if (t - s_fxc[i].last > 2 * FX_EVERY && !s_fxc[i].rep) s_fxc[i] = s_fxc[--s_nfxc];
        else i++;
    // (a KO's blast is drawn from the blast line outward, by design, while the fighter is dead or reviving)
    for (s32 j = 0; j < w->nentities && off_any; j++) {
        const Entity *e = &w->entities[j];
        if (e->kind == SM_KIND_FIGHTER && (reviving(w, e) || klass_of(w, e) == SM_SC_DEAD || klass_of(w, e) == SM_SC_REVIVE)) off_any = false;
    }
    if (off_any) {
        if (s_fx_off_since < 0) s_fx_off_since = t;
        if (t - s_fx_off_since >= 120 && !s_fx_off_rep) {
            s_fx_off_rep = true;
            find(w, t, "fx_off_blast", NULL, "fx", "effects drawn past the blast zone for %ld ticks (one at (%.0f, %.0f); the blast zone x %.0f..%.0f, y %.0f..%.0f)", t - s_fx_off_since, (double)s_fx_offx, (double)s_fx_offy, (double)G.blast.left, (double)G.blast.right, (double)G.blast.bottom, (double)G.blast.top);
        }
    } else {
        s_fx_off_since = -1;
    }
}

// The instances the adapters name (Brawl, Ultimate): one alive for FX_LONG frames is reported once per (name, entity).
static void fx_instances(const World *w, long t)
{
    static FuzzFxInst in[256];
    u32 n = fuzz_vfx_instances(s_fx, in, 256);
    for (u32 i = 0; i < n; i++) {
        if (in[i].age < FX_LONG) continue;
        bool seen = false;
        for (s32 k = 0; k < s_nfxl && !seen; k++) seen = s_fxl[k].ent == in[i].ent && !strcmp(s_fxl[k].name, in[i].name);
        if (seen || s_nfxl == 64) continue;
        snprintf(s_fxl[s_nfxl].name, sizeof s_fxl[0].name, "%s", in[i].name);
        s_fxl[s_nfxl++].ent = in[i].ent;
        const Entity *e = in[i].ent >= 0 && in[i].ent < w->nentities ? &w->entities[in[i].ent] : NULL;
        const Entity *rep = e && e->kind == SM_KIND_FIGHTER ? e : NULL;
        char what[64];
        snprintf(what, sizeof what, "fx %s", in[i].name);
        find(w, t, "fx_long_lived", rep, what, "effect %s (entity %d%s) alive %u frames", in[i].name, in[i].ent, in[i].follow ? ", following it" : "", in[i].age);
    }
}

// The match's effects: before a step, after it (and the oracles every FX_EVERY ticks).
static void fx_begin(long t) { fuzz_vfx_step_begin(s_fx, (u64)t); }
static void fx_end(const World *w, long t)
{
    if (!s_fx) return;
    fuzz_vfx_step_end(s_fx, w, (u64)t);
    if (t % FX_EVERY == 0) fx_oracles(fuzz_vfx_draw(s_fx, w), w, t);
    if (t % 60 == 59) fx_instances(w, t);
}

static void fx_start(Sim *s)
{
    fx_reset();
    if (!O.fx) return;
    s_fx = fuzz_vfx_create(s, O.pgame, O.kind, s_np, G.cx, G.floor_y + 30.0F * G.unit, 250.0F * G.unit);
}

static void fx_stop(Sim *s)
{
    fuzz_vfx_free(s_fx, s);
    s_fx = NULL;
}

// --- probing: does input still change anything? ------------------------------------------------------------

#undef G
#define G (GG[O.game])

typedef struct Sig { s32 status; u8 sit; f32 x, y; } Sig;

static Sig sig_of(const World *w, s32 port)
{
    const Entity *e = active(w, port);
    Sig s = { -1, 0, 0, 0 };
    if (e) s = (Sig){ e->sm.id, (u8)e->situation, e->posture.pos.x, e->posture.pos.y };
    return s;
}

static SmPad probe_pad(s32 branch, long k, s32 dir)
{
    SmPad p = { 0 };
    switch (branch) {
    case 1: if (k < 4) p.buttons = SM_PAD_X; break;                       // jump
    case 2: p.buttons = SM_PAD_R; break;                                  // shield (an air dodge in the air)
    case 3: p.sx = (s8)(127 * dir); break;                                // a stick toward the stage's centre
    case 4: p.sx = (s8)(-127 * dir); break;                               // and away
    case 5: if (k < 2) p.buttons = SM_PAD_A; break;                       // an attack
    case 6: p.sy = 127; break;                                            // up (tap jump, a climb)
    default: break;
    }
    pad_finish(&p);
    return p;
}

// True when some input changes what `port`'s fighter does within PROBE_K ticks. The state is restored after.
static bool probe(Sim *s, s32 port)
{
    fuzz_vfx_enable(s_fx, false);
    const bool aud = g_ult_audit;   // (the probes' branches are not counted by the audit)
    g_ult_audit = false;
    sim_save(s, s_snap);
    const Entity *e = active(&s->world, port);
    s32 dir = e && e->posture.pos.x > gi(e)->cx ? -1 : 1;
    static Sig base[PROBE_K];
    bool resp = false;
    for (s32 b = 0; b <= 6 && !resp; b++) {
        if (b) sim_load(s, s_snap);
        for (long k = 0; k < PROBE_K; k++) {
            SmPad pads[NPORTS];
            memset(pads, 0, sizeof pads);
            pads[port] = probe_pad(b, k, dir);
            sim_step_pads(s, pads, s_np);
            Sig g = sig_of(&s->world, port);
            if (!b) base[k] = g;
            else if (memcmp(&g, &base[k], sizeof g)) {
                resp = true;
                break;
            }
        }
    }
    sim_load(s, s_snap);
    fuzz_vfx_enable(s_fx, true);
    g_ult_audit = aud;
    return resp;
}

// The softlock judge: the result of a probe of `port` at tick t (port 1: the interaction families' target).
static long s_unresp[NPORTS] = { -1, -1, -1, -1 };
#define s_unresp_since s_unresp[0]
static void probe_result(World *w, long t, s32 port, bool resp, bool *report)
{
    *report = false;
    if (port < 0 || port >= NPORTS) return;
    if (resp) {
        s_unresp[port] = -1;
        return;
    }
    if (s_unresp[port] < 0) s_unresp[port] = t;
    if (t - s_unresp[port] >= SOFTLOCK_TICKS) {
        const Entity *e = active(w, port);
        if (e) find(w, t, "softlock", e, NULL, "input ignored for %ld ticks (class %s, hitlag %d)", t - s_unresp[port], split_class_name(klass_of(w, e)), hitlag_left(w, e));
        s_unresp[port] = -1;
        *report = true;
    }
}

// --- the driver ----------------------------------------------------------------------------------------------

enum { PH_PREP, PH_LEDGE, PH_RUN, PH_SETTLE, PH_WAIT, PH_OPP_LEDGE };
// The opponent's state in an interaction recipe (--interact char/item): what port 1 holds or repeats while the recipe
// runs, so each move meets a target standing, shielding, in the air, attacking, in its own special, reflecting,
// countering, grabbing, teching, dodging, mashing or played by the CPU; hanging on the ledge (TG_LEDGE) for RS_TRUMP
// and RS_GUARD.
enum { TG_NONE, TG_STAND, TG_SHIELD, TG_CROUCH, TG_JUMP, TG_ATTACK, TG_NB, TG_SB, TG_UB, TG_DB, TG_REFLECT, TG_GRAB, TG_TECH, TG_DODGE, TG_MASH, TG_CPU,
       TG_FIRE, TG_LEDGE, TG_ITEMTHROW, TG_COUNT };
static const char *const kTgName[TG_COUNT] = { "-", "stand", "shield", "crouch", "jump", "attack", "nb", "sb", "ub", "db", "reflect", "grab", "tech", "dodge", "mash",
                                               "cpu", "fire", "ledge", "itemthrow" };
static const u8 kTgChar[] = { TG_STAND, TG_SHIELD, TG_CROUCH, TG_JUMP, TG_ATTACK, TG_NB, TG_SB, TG_UB, TG_DB, TG_REFLECT, TG_GRAB, TG_TECH, TG_DODGE, TG_MASH, TG_CPU };
static const u8 kTgItem[] = { TG_STAND, TG_SHIELD, TG_REFLECT, TG_DB, TG_SB, TG_FIRE, TG_JUMP, TG_ATTACK, TG_CPU, TG_NB };
static const u8 kTgPick[] = { TG_STAND, TG_SHIELD, TG_ATTACK, TG_JUMP, TG_CPU, TG_CPU, TG_MASH, TG_GRAB, TG_DODGE };
static const u8 kTgXpath[] = { TG_STAND, TG_SHIELD, TG_ATTACK, TG_ATTACK, TG_JUMP, TG_SB, TG_NB, TG_UB, TG_DB, TG_GRAB, TG_DODGE, TG_REFLECT, TG_CPU };
typedef struct Driver {
    s32 phase;
    long phase_at;
    s32 order[MAX_RL * 4];
    s32 norder, cur;            // index into order
    s32 recipe;                 // index into s_rl
    s32 dir;                    // forward
    s32 jit[8];
    long run_at;                // recipe tick 0
    s32 start_status;
    bool effect;
    long next_probe;
    long window_at, changes;    // the neutral window's status changes (status_loop)
    s32 last_status;
    bool loop_reported;
    CpuBrain brain;
    u32 rng;
    u8 target;                  // TG_*: the opponent's state for this recipe (interaction families)
    s32 side;                   // the ledge's side for RS_TRUMP / RS_GUARD
    u32 tg_count[TG_COUNT];     // (the summary: targets drawn)
    bool wait_opp;              // settling: port 0 answers, the target (port 1) doesn't yet
} Driver;
static Driver D;

static u32 drng(void)
{
    D.rng = D.rng * 1664525u + 1013904223u;
    return D.rng >> 8;
}

static void driver_init(u32 seed)
{
    memset(&D, 0, sizeof D);
    D.rng = hash3(seed, 0xF022u, 7u);
    cpu_reset(&D.brain);
    rl_build();
    for (s32 p = 0; p < O.passes && D.norder + s_nrl <= MAX_RL * 4; p++) {
        s32 base = D.norder;
        for (s32 i = 0; i < s_nrl; i++) D.order[D.norder++] = i;
        for (s32 i = D.norder - 1; i > base; i--) {
            s32 j = base + (s32)(drng() % (u32)(i - base + 1)), x = D.order[i];
            D.order[i] = D.order[j];
            D.order[j] = x;
        }
    }
    D.phase = PH_PREP;
    D.last_status = -9999;
}

// Port 0's units to port p's (a mixed match: each fighter is placed in its own game's units).
static f32 to_port(s32 p, f32 v) { return O.pgame[p] == O.game ? v : v * GG[O.pgame[p]].unit / G.unit; }

// The opponent's pad in a target state, k ticks into the recipe; `tw` +1/-1 toward port 0's fighter.
static SmPad target_pad(World *w, long t, long k, s32 tw)
{
    SmPad p = { 0 };
    switch (D.target) {
    case TG_SHIELD: p.buttons = R_; break;
    case TG_CROUCH: p.sy = -127; break;
    case TG_JUMP: if (k % 45 < 3) p.buttons = X_; break;
    case TG_ATTACK: if (k % 18 < 2) p.buttons = A_; break;
    case TG_NB: if (k % 30 < 2) p.buttons = B_; break;
    case TG_FIRE: if (k % 25 < 2) p.buttons = B_; break;
    case TG_SB: if (k % 60 < 3) p.buttons = B_, p.sx = (s8)(127 * tw); break;
    case TG_UB: if (k % 90 < 3) p.buttons = B_, p.sy = 127; break;
    case TG_DB: if (k % 60 < 3) p.buttons = B_, p.sy = -127; break;
    case TG_REFLECT: p.buttons = B_, p.sy = -127; break;
    case TG_GRAB: if (k % 40 < 2) p.buttons = Z_; break;
    case TG_ITEMTHROW: {   // its own item (a turnip, a bomb, a banana) pulled, then thrown at port 0's fighter, smash-thrown every other time
        long m = k % 80;
        if (m < 3) p.buttons = B_, p.sy = -127;
        else if (m >= 40 && m < 43) {
            if ((k / 80) & 1) p.cx = (s8)(127 * tw);
            else p.buttons = A_, p.sx = (s8)(127 * tw);
        }
        break;
    }
    case TG_TECH: if (k % 14 < 2) p.buttons = R_; break;
    case TG_DODGE: if (k % 40 < 4) p.buttons = R_, p.sy = -127; break;
    case TG_MASH: p = random_pad(s_seed ^ 0x55AA55AAu, t, 1); break;
    case TG_CPU: {
        PadFrame f = cpu_think(w, s_seed, 1, 9, &D.brain);
        memcpy(&p, &f, sizeof p);
        break;
    }
    default: break;
    }
    pad_finish(&p);
    return p;
}

static SmPad opp_pad(World *w, long t)
{
    SmPad p = { 0 };
    if (s_opp == OPP_CPU) {
        PadFrame f = cpu_think(w, s_seed, 1, 9, &D.brain);
        memcpy(&p, &f, sizeof p);
    } else if (s_opp == OPP_MASH) {
        p = random_pad(s_seed ^ 0x55AA55AAu, t, 1);
    } else if (s_opp == OPP_TARGET && D.phase == PH_RUN && D.target) {
        const Entity *me = active(w, 0), *op = active(w, 1);
        s32 tw = me && op && me->posture.pos.x / G.unit < op->posture.pos.x / gi(op)->unit ? -1 : 1;
        return target_pad(w, t, t - D.run_at, tw);
    } else if (s_opp == OPP_TARGET && D.phase == PH_OPP_LEDGE) {
        p.sx = (s8)(-40 * D.side);   // (toward the stage until it catches the ledge)
    }
    pad_finish(&p);
    return p;
}

// x, y in port 0's game's units (G): converted to the port's own.
static void place(Sim *s, long t, s32 port, f32 x, f32 y, s32 facing)
{
    x = to_port(port, x), y = to_port(port, y);
    if (sim_place_fighter(s, port, x, y, facing)) script_ev(&R, (Ev){ (u32)t, EV_PLACE, (s8)port, (s8)facing, 0, x, y });
    s_place_tick = t;
}

// Get both fighters out of whatever they are in (a forced place: a softlock, a stuck status, a recipe that never
// settles): both, as moving one alone would leave the other held by nobody. What follows for TAINT_TICKS is the
// fuzzer's doing and isn't reported.
static void rescue(Sim *s, long t)
{
    s_taint_until = t + TAINT_TICKS;
    place(s, t, 1, G.cx + 25.0F * G.unit, G.floor_y + G.unit, -1);
    place(s, t, 0, G.cx - 25.0F * G.unit, G.floor_y + G.unit, 1);
}

// A point on a random floor of the stage (port 0's view, now: moving floors where they are), true if there is one.
static bool random_floor(World *w, f32 *x, f32 *y)
{
    Stage st = world_stage_view_for(w, (GameId)O.game);
    s32 cand[256], n = 0;
    for (s32 l = 0; l < st.nlines && n < 256; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l) || stage_line_absent(&st, l)) continue;
        Vec2 a = stage_line_end(&st, l, false), b = stage_line_end(&st, l, true);
        if (b.x - a.x < 8.0F * G.unit) continue;
        cand[n++] = l;
    }
    if (!n) return false;
    s32 l = cand[drng() % (u32)n];
    Vec2 a = stage_line_end(&st, l, false), b = stage_line_end(&st, l, true);
    f32 f = 0.2F + 0.6F * (f32)(drng() % 1000u) / 1000.0F;
    *x = a.x + (b.x - a.x) * f;
    *y = a.y + (b.y - a.y) * f + 2.0F * G.unit;
    return true;
}

// The nearest item of the match's spawner that nobody holds, on the stage (between its ledges, over its floor less 60), in
// port 0's units: the item families' start (RS_ITEM).
static bool free_item(World *w, const Entity *me, Vec2 *at)
{
    f32 best = 1e30F;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if ((e->kind != SM_KIND_ITEM && e->kind != SM_KIND_ARTICLE) || !spawned_item(w, e) || e->link.owner != SM_NO_ENTITY || s_item_rest[i] < 8) continue;
        f32 x = e->posture.pos.x / gi(e)->unit * G.unit, y = e->posture.pos.y / gi(e)->unit * G.unit;
        if (!finite3(e->posture.pos) || x < G.ledge[0].x + 4.0F * G.unit || x > G.ledge[1].x - 4.0F * G.unit || y < G.floor_y - 60.0F * G.unit) continue;
        f32 d = me ? sm_absf(x - me->posture.pos.x / gi(me)->unit * G.unit) + sm_absf(y - me->posture.pos.y / gi(me)->unit * G.unit) : 0.0F;
        if (d < best) best = d, at->x = x, at->y = y;
    }
    return best < 1e30F;
}

// The target state for recipe i (interaction families): the CPU, a masher or nothing for the stage family's
static u8 draw_target(s32 i)
{
    const Recipe *r = s_rl[i];
    u8 fam = s_rl_fam[i];
    if (RSTART(r) == RS_TRUMP || RSTART(r) == RS_GUARD) return TG_LEDGE;
    if (fam == FAM_CHAR) return kTgChar[drng() % (u32)SM_ARRAY_COUNT(kTgChar)];
    if (fam == FAM_ITEM) {
        if ((r->start & RF_RECV) && drng() % 3u) return TG_FIRE;
        return kTgItem[drng() % (u32)SM_ARRAY_COUNT(kTgItem)];
    }
    if (fam == FAM_PICKUP) return kTgPick[drng() % (u32)SM_ARRAY_COUNT(kTgPick)];
    if (fam == FAM_XPATH) {
        if (r->start & RF_RECV) {
            u32 k = drng() % 4u;
            return k < 2 ? TG_FIRE : k == 2 ? TG_ITEMTHROW : TG_SB;
        }
        return kTgXpath[drng() % (u32)SM_ARRAY_COUNT(kTgXpath)];
    }
    return TG_NONE;
}

// Decide port 0's pad for tick t (and do the placing and probing that come before it). False: the run is over.
static bool drive(Sim *s, long t, SmPad *pads)
{
    World *w = &s->world;
    const Entity *me = active(w, 0), *op = active(w, 1);
    pads[1] = opp_pad(w, t);
    pads[0] = (SmPad){ 0 };
    if (!me) return true;
    u8 c = klass_of(w, me);
    long in_phase = t - D.phase_at;
    // the opponent stuck in one status (its finding is out): put it back on the stage, or every later finding of the run
    // is that incident's cascade
    if (op) {
        const Track *ot = &s_tr[entity_index(w, op)];
        u8 oc = klass_of(w, op);
        if (((t - ot->since >= STUCK_TICKS + 1 && oc != SM_SC_WAIT && oc != SM_SC_SQUAT) || ot->frozen >= STILL_TICKS) && !reviving(w, op)) rescue(s, t);
    }
    bool placing_opp = op && (s_opp != OPP_CPU || O.family);
    switch (D.phase) {
    case PH_PREP: {
        if (D.cur >= D.norder) return false;
        bool ready = class_free(c) && me->situation == SM_GROUND && !reviving(w, me) && hitlag_left(w, me) == 0;
        bool op_ok = !op || (class_free(klass_of(w, op)) && !reviving(w, op));
        if (!ready || (!op_ok && in_phase < 240)) {
            if (in_phase > 900 || (in_phase > 240 && !class_excused(c))) {
                // never settles (not a probe's business: the stuck oracles see it); move on with a forced place
                rescue(s, t);
                D.phase_at = t;
            }
            return true;
        }
        D.recipe = D.order[D.cur++];
        const Recipe *r = s_rl[D.recipe];
        Vec2 item = { 0, 0 };
        if (RSTART(r) == RS_ITEM && !free_item(w, me, &item) && in_phase < 600) {   // (no item on the stage yet: wait for the spawner)
            D.cur--;
            return true;
        }
        for (s32 i = 0; i < 8; i++) D.jit[i] = (s32)(drng() % ((r->start & RF_WIDE) ? 40u : 4u));
        s32 side = (drng() & 1) ? 1 : -1;
        if (O.family) {
            D.target = draw_target(D.recipe);
            D.tg_count[D.target]++;
        }
        bool opp_place = placing_opp && op_ok;
        if (RSTART(r) == RS_PLAT && !G.plat) {   // (a stage without platforms: not this recipe)
            s_cover[D.recipe].skipped++;
            s_cover[D.recipe].runs++;
            return true;
        }
        s32 out = side;   // a ledge's side: +1 right
        Vec2 l = G.ledge[out > 0 ? 1 : 0];
        f32 u = G.unit;
        D.phase = PH_RUN;
        if (RSTART(r) == RS_PLAT || RSTART(r) == RS_ABOVE) {
            f32 x = RSTART(r) == RS_PLAT ? (G.plat_a.x + G.plat_b.x) * 0.5F : G.cx;
            f32 y = RSTART(r) == RS_PLAT ? G.plat_a.y + u : G.floor_y + 22.0F * u;
            if (opp_place) place(s, t, 1, RSTART(r) == RS_ABOVE ? G.cx : G.cx + (f32)side * 30.0F * u, G.floor_y + u, -side);
            place(s, t, 0, x, y, side);
            D.dir = side;
        } else if (RSTART(r) == RS_GROUND || RSTART(r) == RS_MASH) {
            f32 ox = placing_opp ? G.cx : op ? op->posture.pos.x / gi(op)->unit * u : G.cx;
            f32 gap = (s_opp == OPP_DUMMY ? 12.0F : 18.0F) * u;
            f32 x = ox + (f32)side * gap;
            if (x < G.ledge[0].x + 10.0F * u || x > G.ledge[1].x - 10.0F * u) x = G.cx + (f32)side * gap, ox = G.cx;
            if (opp_place) place(s, t, 1, ox, G.floor_y + u, side);
            place(s, t, 0, x, G.floor_y + u, -side);
            D.dir = -side;
        } else if (RSTART(r) == RS_FAR) {
            f32 half = 22.0F * u, room = (G.ledge[1].x - G.ledge[0].x) * 0.5F - 8.0F * u;
            if (half > room) half = room > 6.0F * u ? room : 6.0F * u;
            if (opp_place) place(s, t, 1, G.cx + (f32)side * half, G.floor_y + u, -side);
            place(s, t, 0, G.cx - (f32)side * half, G.floor_y + u, side);
            D.dir = side;
        } else if (RSTART(r) == RS_ITEM) {
            // beside the item (8 units short of it, on its side nearer the stage's middle), facing it; the opponent beyond it
            Vec2 it = item;
            if (!free_item(w, me, &it)) it = (Vec2){ G.cx + (f32)side * 10.0F * u, G.floor_y };   // (none after the wait: walk where one would be)
            s32 f = it.x > G.cx ? 1 : -1;
            f32 x = it.x - (f32)f * 8.0F * u, ox = it.x + (f32)f * 18.0F * u;
            if (ox < G.ledge[0].x + 8.0F * u || ox > G.ledge[1].x - 8.0F * u) ox = it.x - (f32)f * 26.0F * u;
            if (opp_place) place(s, t, 1, ox, it.y + 2.0F * u, -f);
            place(s, t, 0, x, it.y + 2.0F * u, f);
            D.dir = f;
        } else if (RSTART(r) == RS_EDGE) {
            if (opp_place) place(s, t, 1, G.cx, G.floor_y + u, out);
            place(s, t, 0, l.x - (f32)out * 6.0F * u, l.y + u, out);
            D.dir = out;
        } else if (RSTART(r) == RS_WALL) {
            if (opp_place) place(s, t, 1, G.cx, G.floor_y + u, out);
            place(s, t, 0, l.x + (f32)out * 8.0F * u, l.y - 25.0F * u, -out);
            D.dir = -out;
        } else if (RSTART(r) == RS_UNDER) {
            if (opp_place) place(s, t, 1, G.cx, G.floor_y + u, out);
            f32 y = G.bounds.bottom < l.y - 40.0F * u ? G.bounds.bottom : l.y - 40.0F * u;
            place(s, t, 0, l.x - (f32)out * 12.0F * u, y - 32.0F * u, out);   // (32 under: the tallest body's head clear of the underside; 12 put heads into it and the games pushed them out sideways)
            D.dir = out;
        } else if (RSTART(r) == RS_FLOOR) {
            f32 x, y;
            if (!random_floor(w, &x, &y)) {
                s_cover[D.recipe].skipped++;
                s_cover[D.recipe].runs++;
                D.phase = PH_PREP;
                return true;
            }
            if (opp_place) place(s, t, 1, G.cx, G.floor_y + u, out);
            place(s, t, 0, x, y, side);
            D.dir = side;
        } else if (RSTART(r) == RS_BLAST || RSTART(r) == RS_BLASTTOP || RSTART(r) == RS_BLASTLOW) {
            if (opp_place) place(s, t, 1, G.cx, G.floor_y + u, out);
            if (RSTART(r) == RS_BLAST) place(s, t, 0, (out > 0 ? G.blast.right : G.blast.left) - (f32)out * 35.0F * u, G.floor_y + 40.0F * u, -out);
            else if (RSTART(r) == RS_BLASTTOP) place(s, t, 0, G.cx, G.blast.top - 30.0F * u, -out);
            else place(s, t, 0, l.x + (f32)out * 25.0F * u, G.blast.bottom + 50.0F * u, -out);
            D.dir = -out;
        } else if (RSTART(r) == RS_TRUMP || RSTART(r) == RS_GUARD) {
            // the opponent to the ledge first: it catches it (PH_OPP_LEDGE), then this fighter is placed
            if (!op || !opp_place) {
                s_cover[D.recipe].skipped++;
                s_cover[D.recipe].runs++;
                D.phase = PH_PREP;
                return true;
            }
            place(s, t, 0, G.cx - (f32)out * 20.0F * u, G.floor_y + u, out);
            place(s, t, 1, l.x + (f32)out * 6.0F * u, l.y - 10.0F * u, -out);
            D.side = out;
            D.phase = PH_OPP_LEDGE;
        } else {
            if (opp_place) place(s, t, 1, G.cx, G.floor_y + u, out);
            if (RSTART(r) == RS_LEDGE) place(s, t, 0, l.x + (f32)out * 6.0F * u, l.y - 10.0F * u, -out);
            else place(s, t, 0, l.x + (f32)out * 35.0F * u, l.y - 18.0F * u, -out);
            D.dir = -out;
            D.phase = RSTART(r) == RS_LEDGE ? PH_LEDGE : PH_RUN;
        }
        D.phase_at = t;
        D.run_at = t;
        D.start_status = me->sm.id;
        D.effect = false;
        s_cover[D.recipe].runs++;
        return true;
    }
    case PH_OPP_LEDGE: {
        const Recipe *r = s_rl[D.recipe];
        if (op && klass_of(w, op) == SM_SC_LEDGE) {
            s32 out = D.side;
            Vec2 l = G.ledge[out > 0 ? 1 : 0];
            if (RSTART(r) == RS_TRUMP) place(s, t, 0, l.x + (f32)out * 8.0F * G.unit, l.y - 4.0F * G.unit, -out), D.dir = -out;
            else place(s, t, 0, l.x - (f32)out * 8.0F * G.unit, l.y + G.unit, out), D.dir = out;
            D.phase = PH_RUN;
            D.phase_at = D.run_at = t;
            D.start_status = me->sm.id;
        } else if (in_phase > 120) {
            s_cover[D.recipe].skipped++;
            D.phase = PH_SETTLE;
            D.phase_at = t;
        }
        return true;
    }
    case PH_LEDGE:
        // hold toward the stage until the catch
        if (c == SM_SC_LEDGE) {
            D.phase = PH_RUN;
            D.phase_at = D.run_at = t;
            D.start_status = me->sm.id;
        } else if (in_phase > 120 || me->situation == SM_GROUND) {
            s_cover[D.recipe].skipped++;
            D.phase = PH_SETTLE;
            D.phase_at = t;
        } else {
            pads[0].sx = (s8)(40 * D.dir);
        }
        return true;
    case PH_RUN: {
        const Recipe *r = s_rl[D.recipe];
        long k = t - D.run_at;
        if (me->sm.id != D.start_status) D.effect = true;
        if (k >= r->len) {
            if (D.effect) s_cover[D.recipe].effect++;
            D.phase = PH_SETTLE;
            D.phase_at = t;
            D.next_probe = t;
            D.window_at = t;
            D.changes = 0;
            D.last_status = -9999;
            D.loop_reported = false;
            pads[1] = opp_pad(w, t);   // (the target's pad stops with the recipe)
            return true;
        }
        if (RSTART(r) == RS_MASH || (r->start & RF_RND)) pads[0] = random_pad(s_seed, t, 0);
        else pads[0] = recipe_pad(r, k, D.dir, D.jit);
        return true;
    }
    case PH_SETTLE:
    case PH_WAIT: {
        // nothing pressed; a probe once the fighter looks free (or every 60 ticks once it has been probed)
        if (me->sm.id != D.last_status && D.last_status != -9999) D.changes++;
        D.last_status = me->sm.id;
        if (t - D.window_at >= LOOP_WINDOW) {
            if (D.changes >= LOOP_CHANGES && !D.loop_reported && !class_excused(c)) {
                find(w, t, "status_loop", me, NULL, "%ld status changes in %d ticks of no input", D.changes, LOOP_WINDOW);
                D.loop_reported = true;
            }
            D.window_at = t;
            D.changes = 0;
        }
        bool excused = class_excused(c) || hitlag_left(w, me) > 0 || reviving(w, me);
        // (waiting on the target: port 0 answered, port 1 hasn't yet; its state decides what is excused)
        if (D.wait_opp && op) {
            u8 oc = klass_of(w, op);
            excused = class_excused(oc) || hitlag_left(w, op) > 0 || reviving(w, op);
        }
        bool due = D.phase == PH_SETTLE ? (class_free(c) || in_phase >= 300) : t >= D.next_probe;
        if (excused) {
            if (in_phase > 1500) {   // stuck in an excused state: the stuck oracles have it; move on
                s_unresp[0] = s_unresp[1] = -1;
                D.phase = PH_PREP;
                D.phase_at = t;
                D.wait_opp = false;
            }
            return true;
        }
        if (!due) return true;
        bool resp = true, rep = false;
        if (!D.wait_opp) {
            script_ev(&R, (Ev){ (u32)t, EV_PROBE, 0, 0, 0, 0, 0 });
            resp = probe(s, 0);
            probe_result(w, t, 0, resp, &rep);
        }
        if (resp && O.family && op && D.target && D.target != TG_CPU && D.target != TG_MASH) {
            // the target must be able to act again too (a grab, a throw, a counter or a reflect left it in a state its
            // game can't end): the next recipe waits for it as for port 0, probing it every 60 ticks
            u8 oc = klass_of(w, op);
            if (!class_excused(oc) && hitlag_left(w, op) == 0 && !reviving(w, op)) {
                script_ev(&R, (Ev){ (u32)t, EV_PROBE, 1, 0, 0, 0, 0 });
                bool orep = false, oresp = probe(s, 1);
                probe_result(w, t, 1, oresp, &orep);
                if (orep) rep = true;
                else if (!oresp) resp = false, D.wait_opp = true;
            }
        }
        if (rep) {
            // a softlock: get the fighters out (tainted: what follows is the fuzzer's doing)
            rescue(s, t);
            D.phase = PH_PREP;
            D.phase_at = t;
            D.wait_opp = false;
        } else if (resp) {
            D.phase = PH_PREP;
            D.phase_at = t;
            D.wait_opp = false;
            s_unresp[1] = -1;
        } else {
            D.phase = PH_WAIT;
            D.next_probe = t + 60;
        }
        return true;
    }
    }
    return true;
}

// --- a match -------------------------------------------------------------------------------------------------

// --- Half n Half (--hnh: docs/FUZZ.md §11) -----------------------------------------------------------------------
// The theme's mode (research/crossgame.md §18.10, §18.12): every player a pair, one body of each side, the two stages in
// one World and the line between them. The match is built as the session builds it (split_start_players: a player's first
// pick starts on side A when its place is even, B when odd), and played in rounds: an attacker and a victim drawn from
// the players, put where the mode's own moments happen (at the seam facing across it, at the seam with the victim in
// front to throw across, running over it, beside each other in one half, or off the stage to be KO'd and come back), the
// attacker playing a recipe weighted toward grabs, throws, command grabs and the four specials (on the ground and in
// the air), the victim standing, shielding, mashing, in its own special (a reflector), jumping, grabbing or attacking;
// the other players mash. Between rounds every player that isn't free is probed (the softlock oracle).
//
// The mode's oracles (hnh_oracles, on with --hnh beside every other one):
//   hnh_slept_locked   a body went dormant (its player switched to the other side) in a state the swap rules lock
//                      (holding, held, thrown, an attack, a special, a dodge, the ledge, an entrance, a KO or a revival)
//   hnh_dormant_holds  a dormant body still holds a fighter (its game's holding link), or a hold across games
//                      (World.xholds) names a dormant body as holder or held
//   hnh_holds_dormant  a fighter in play holds a body that has gone dormant
//   hnh_own_hit        a hit on a body by an article or item of the same player's other body
//   hnh_slept_holding  a body went dormant with an item or article still in its hand (SplitRules.holds; the swap lets it go)
//   hnh_dormant_hit    a hit whose attacker or victim is a dormant body
//   hnh_wake_hitbox    a woken body, free (standing, walking, falling ...) 2 to 30 ticks after its wake, with a hitbox out
//   hnh_side_changed   a body's side (Entity.side) changed: a body lives on its own half's stage for good
//   hnh_article_side   an article or item born on another side than its owner's
//   hnh_swap_missed    a player past the line by the margin, its body not locked (no pending swap), and no swap, 3 ticks
//   special_stuck      in a special's class (any of its statuses) for 1200 ticks with the special button not held
//   rollback_desync    a restore of the state 8 ticks back and the same 8 ticks played again (the netplay rule) ends on
//                      another state than the straight run (checked every 64 ticks)
//   (lower confidence) swap_starved  a swap pending 1500 ticks; hnh_dormant_article_hit  an article of a body dormant
//                      for 600 ticks hit someone (a dormant body's articles are kept by design, §18.3 rule 7)

#define HNH_SPECIAL_TICKS 1200
#define HNH_PENDING_TICKS 1500
#define HNH_ROLLBACK_EVERY 64
#define HNH_ROLLBACK_SPAN 8
#define HNH_ARTICLE_TICKS 600

enum { HM_PLAIN, HM_SEAM_IN, HM_SEAM_OUT, HM_CROSS, HM_NEAR, HM_KO, HM_COUNT };
static const char *const kHmName[HM_COUNT] = { "plain", "seam_in", "seam_out", "cross", "near", "ko" };
static const u8 kHmWeight[HM_COUNT] = { 1, 4, 3, 2, 2, 1 };
enum { HV_STAND, HV_SHIELD, HV_MASH, HV_SPECIAL, HV_JUMP, HV_GRAB, HV_ATTACK, HV_COUNT };
static const char *const kHvName[HV_COUNT] = { "stand", "shield", "mash", "special", "jump", "grab", "attack" };
static const u8 kHvWeight[HV_COUNT] = { 3, 2, 3, 3, 1, 1, 1 };
// The attacker's recipes (kRecipes by name) and their weights: grabs, throws, command grabs (the side and neutral specials:
// Bowser's, Ganondorf's, Ridley's, Incineroar's side B; Kirby's and Dedede's Inhale) and every special first.
static const struct { const char *name; u8 w; } kHnhRecipes[] = {
    { "grab", 4 }, { "dash_grab", 2 }, { "pummel", 3 }, { "fthrow", 4 }, { "bthrow", 4 }, { "uthrow", 3 }, { "dthrow", 3 }, { "grab_hold", 1 },
    { "shield_grab", 2 }, { "nb", 3 }, { "nb_hold", 2 }, { "nb_twice", 1 }, { "sb_fwd", 4 }, { "sb_back", 2 }, { "sb_hold", 2 }, { "sb_followup", 2 },
    { "ub", 3 }, { "ub_mash", 1 }, { "db", 3 }, { "db_hold", 1 }, { "db_twice", 1 }, { "air_nb", 2 }, { "air_sb", 3 }, { "air_sb_back", 1 },
    { "air_ub", 3 }, { "air_db", 2 }, { "air_db_hold", 1 }, { "double_jump_ub", 1 }, { "nb_throw", 1 }, { "db_throw", 1 }, { "jab", 1 },
    { "fsmash", 1 }, { "dash_attack", 1 }, { "nair", 1 }, { "fair", 1 }, { "mash", 2 },
};
#define NHNH_RECIPES ((s32)(sizeof kHnhRecipes / sizeof kHnhRecipes[0]))

enum { HP_PREP, HP_RUN, HP_SETTLE };
typedef struct HnhDriver {
    u32 rng;
    s32 phase;
    long phase_at, run_at;
    s32 atk, vic;               // the round's ports
    s32 recipe;                 // index into kHnhRecipes
    s32 dir;                    // the attacker's forward (its facing as placed)
    s32 toward;                 // the direction from the attacker to the line (HM_CROSS's run)
    s32 jit[8];
    u8 mode, vmode;
    s32 vdir;                   // the victim's special's stick
    u8 bystander[NPORTS];       // the others this round: 0 idle, 1 mash, 2 shield
    long last_probe;
    u32 rounds, modes[HM_COUNT], vmodes[HV_COUNT];
    u32 runs[NHNH_RECIPES], effect[NHNH_RECIPES];
    s32 start_status;
} HnhDriver;
static HnhDriver H;

typedef struct HnhTrack {
    bool body;                  // one of the players' bodies (from the start)
    s8 side0;                   // its side at the start
    u8 kind_prev;
    long woke_t, slept_t;       // the last tick it woke / went dormant
    f32 woke_y;                 // (canonical units) its height then (hnh_wake_launched)
    long special_since;         // the tick its special class began (-1 not in one)
    long b_t;                   // the last tick its port held B
    u32 serial;                 // (objects) the one seen last
    u8 rep;                     // reported bits (one finding of each per body)
} HnhTrack;
static HnhTrack s_htr[SM_MAX_ENTITIES];
#define HNH_IDLE_TICKS 240        // hnh_idle_ko: no input (and no place) this long before a KO
#define HNH_IDLE_HIT_TICKS 600    // ... and no hit this long (a long tumble off a far hit isn't a self-destruct)
#define HNH_WAKE_RISE 60.0F  // hnh_wake_launched: canonical units a woken idle body may rise
static long s_hpend[NPORTS], s_hmiss[NPORTS];
static s32 s_hbody[NPORTS];   // each player's active body last tick (hnh_oracles: the softlock count is the body's)
static long s_hin[NPORTS], s_hhit[NPORTS];   // each player's last tick with input / hit (hnh_idle_ko)
static u16 s_hkos[NPORTS];
static f32 s_hstart[NPORTS];
static char s_hstages[112];                 // "STAGE|STAGE2" (hnh_idle_ko's what: known.toml's entries name a stage)                // where a player started past the line (NaN: in its half)
static u8 s_hrev[SM_MAX_ENTITIES];          // each body reviving last tick (hnh_start_side at the revival's end)
static u8 *s_rb;                // the rollback check's snapshot
static long s_rb_t = -1;        // its tick (the state before that tick's step)
static long s_rb_checks, s_rb_bad;

static void apply_events(Sim *s, const FzScript *sc, long t, long *ei, bool probes, long until);

static u32 hrng(void)
{
    H.rng = H.rng * 1664525u + 1013904223u;
    return H.rng >> 8;
}
static f32 hfrac(void) { return (f32)(hrng() & 0xFFFF) / 65536.0F; }

static const Recipe *recipe_named(const char *n)
{
    for (s32 i = 0; i < NRECIPES; i++)
        if (!strcmp(kRecipes[i].name, n)) return &kRecipes[i];
    return NULL;
}

static u32 weighted(const u8 *w, s32 n)
{
    u32 tot = 0;
    for (s32 i = 0; i < n; i++) tot += w[i];
    u32 r = hrng() % (tot ? tot : 1);
    for (s32 i = 0; i < n; i++) {
        if (r < w[i]) return (u32)i;
        r -= w[i];
    }
    return 0;
}

static void hnh_reset(const World *w)
{
    memset(s_htr, 0, sizeof s_htr);
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++) s_htr[i].special_since = -1, s_htr[i].b_t = -1000;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_DORMANT) continue;
        s_htr[i].body = true, s_htr[i].side0 = (s8)e->side, s_htr[i].kind_prev = e->kind;
    }
    for (s32 p = 0; p < NPORTS; p++) s_hpend[p] = -1, s_hmiss[p] = 0, s_hbody[p] = -1, s_hin[p] = s_hhit[p] = -1000, s_hkos[p] = w->rules.kos[p], s_hstart[p] = __builtin_nanf("");
    memset(s_hrev, 0, sizeof s_hrev);
    snprintf(s_hstages, sizeof s_hstages, "%s|%s", O.stage, O.stage2);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_FIGHTER && e->fighter.port >= 0 && e->fighter.port < NPORTS && split_wanted_side(w, e) != split_side_of(w, e))
            s_hstart[e->fighter.port] = split_anchor(w, e);
    }
    s_rb_t = -1;
    s_rb_checks = s_rb_bad = 0;
}

static void hnh_driver_init(u32 seed)
{
    memset(&H, 0, sizeof H);
    H.rng = hash3(seed, 0x4A4Eu, 11u);
    H.phase = HP_PREP;
    H.atk = H.vic = -1;
}

// Put port p's body at canonical x on its own half's stage (the highest solid floor under x, else the main floor's height;
// dy canonical units up), facing f. (The main floor's height alone put a body inside a block standing on it: on SSB64 Peach's
// Castle the longest floor is the moving bridge under the tower, so floor_y was the tower's slope wherever the bridge's centre
// happened to be, and a body put over the tower's top started 93 native units (3 canonical) inside it; the decomp's wall rule pushed it
// to the tower's far wall in a tick, FUZZ-HNH's `teleport` row.)
static void hnh_place(Sim *s, long t, s32 p, f32 xc, f32 dy, s32 facing)
{
    World *w = &s->world;
    const Entity *e = active(w, p);
    if (!e || e->kind != SM_KIND_FIGHTER || reviving(w, e)) return;
    const StageInfo *g = gi(e);
    f32 sc = split_scale(w, e->game);
    if (sc <= 0.0F || !g->ok) return;
    f32 x = xc / sc;
    if (e->side) split_side_as(w, 1);   // (side B's stage put in place for the reading and taken back out, as stage_info does)
    Stage st = world_stage_view_for(w, e->game);
    f32 fy = solid_floor_at(&st, x, g->floor_y);
    if (e->side) split_side_as(w, 0);
    f32 y = fy + dy / sc;
    if (sim_place_fighter(s, p, x, y, facing)) script_ev(&R, (Ev){ (u32)t, EV_PLACE, (s8)p, (s8)facing, 0, x, y });
    s_place_tick = t;
}

// Every player back on its own half, apart (a stuck incident's cascade cut off; the TAINT_TICKS after it aren't reported).
static void hnh_rescue(Sim *s, long t)
{
    World *w = &s->world;
    s_taint_until = t + TAINT_TICKS;
    s32 n[2] = { 0, 0 };
    for (s32 p = 0; p < s_np; p++) {
        const Entity *e = active(w, p);
        if (!e || e->kind != SM_KIND_FIGHTER) continue;
        const s32 sd = e->side ? 1 : 0, sg = sd ? 1 : -1;
        hnh_place(s, t, p, w->split.line + (f32)sg * (20.0F + 10.0F * (f32)n[sd]++), 1.0F, -sg);
    }
}

static f32 canon_x(const World *w, const Entity *e) { return e->posture.pos.x * split_scale(w, e->game); }

// The round's placing, by its mode (canonical units around the line L; the attacker's half is the side of its body).
static void hnh_setup(Sim *s, long t)
{
    World *w = &s->world;
    const Entity *a = active(w, H.atk);
    const f32 L = w->split.line, m = w->split.margin;
    const s32 sg = a && a->side ? 1 : -1;   // from the line into the attacker's half
    switch (H.mode) {
    case HM_SEAM_IN:   // at the seam facing across it, the victim just over the line
        hnh_place(s, t, H.atk, L + (f32)sg * (0.5F + hfrac() * m * 0.8F), 1.0F, -sg);
        hnh_place(s, t, H.vic, L - (f32)sg * (4.0F + hfrac() * 8.0F), 1.0F, sg);
        H.dir = -sg;
        break;
    case HM_SEAM_OUT:   // at the seam facing away from it, the victim in front: a back throw sends it over the line
        hnh_place(s, t, H.atk, L + (f32)sg * (1.0F + hfrac() * 5.0F), 1.0F, sg);
        hnh_place(s, t, H.vic, L + (f32)sg * (10.0F + hfrac() * 6.0F), 1.0F, -sg);
        H.dir = sg;
        break;
    case HM_CROSS:   // short of the seam facing it, the victim over it: the move is played running across the line
        hnh_place(s, t, H.atk, L + (f32)sg * (12.0F + hfrac() * 18.0F), 1.0F, -sg);
        hnh_place(s, t, H.vic, L - (f32)sg * (4.0F + hfrac() * 16.0F), 1.0F, sg);
        H.dir = -sg;
        break;
    case HM_NEAR: {   // beside each other in the attacker's half (the victim's body of that side swapped in)
        f32 x = L + (f32)sg * (14.0F + hfrac() * 30.0F);
        s32 f = (hrng() & 1) ? 1 : -1;
        hnh_place(s, t, H.atk, x, 1.0F, f);
        hnh_place(s, t, H.vic, x + (f32)f * (8.0F + hfrac() * 6.0F), 1.0F, -f);
        H.dir = f;
        break;
    }
    case HM_KO: {   // off its stage's side, low: it falls past the bottom blast zone, is KO'd and comes back
        const StageInfo *g = a ? gi(a) : NULL;
        if (!a || !g || !g->ok) break;
        const f32 sc = split_scale(w, a->game);
        const s32 e = (hrng() & 1) ? 1 : 0;
        const f32 out = (e ? 1.0F : -1.0F) * 40.0F / sc;
        const f32 x = g->ledge[e].x + out, y = g->floor_y - (g->floor_y - g->blast.bottom) * 0.7F;
        if (sim_place_fighter(s, H.atk, x, y, e ? -1 : 1)) script_ev(&R, (Ev){ (u32)t, EV_PLACE, (s8)H.atk, (s8)(e ? -1 : 1), 0, x, y });
        s_place_tick = t;
        H.dir = e ? -1 : 1;
        break;
    }
    default: {
        const Entity *aa = active(w, H.atk), *vv = active(w, H.vic);
        H.dir = aa && vv && canon_x(w, aa) > canon_x(w, vv) ? -1 : 1;
        break;
    }
    }
    a = active(w, H.atk);
    H.toward = a && canon_x(w, a) < w->split.line ? 1 : -1;
}

static SmPad hnh_vic_pad(long t, long k)
{
    SmPad p = { 0 };
    switch (H.vmode) {
    case HV_SHIELD: p.buttons = SM_PAD_R; break;
    case HV_MASH: p = random_pad(s_seed ^ 0x3C3C3C3Cu, t, H.vic); break;
    case HV_SPECIAL:   // its own special (a reflector, a counter, a projectile of its own) as the attacker's move comes
        if (k >= 2 && k < 5) {
            p.buttons = SM_PAD_B;
            if (H.vdir == 1) p.sy = -127;
            else if (H.vdir == 2) p.sx = (s8)(127 * -H.dir);
            else if (H.vdir == 3) p.sy = 127;
        }
        break;
    case HV_JUMP: if (k < 4) p.buttons = SM_PAD_X; break;
    case HV_GRAB: if (k >= 2 && k < 4) p.buttons = SM_PAD_Z; break;
    case HV_ATTACK: if (k >= 2 && k < 4) p.buttons = SM_PAD_A; break;
    default: break;
    }
    pad_finish(&p);
    return p;
}

static SmPad hnh_bystander_pad(long t, s32 p)
{
    SmPad q = { 0 };
    if (H.bystander[p] == 1) q = random_pad(s_seed ^ (0x1234567u * (u32)(p + 1)), t, p);
    else if (H.bystander[p] == 2) q.buttons = SM_PAD_R;
    pad_finish(&q);
    return q;
}

static bool hnh_free(const World *w, s32 p)
{
    const Entity *e = active(w, p);
    return !e || (e->kind == SM_KIND_FIGHTER && class_free(klass_of(w, e)) && !reviving(w, e) && hitlag_left(w, e) == 0);
}

// The probes between rounds: every player in play that isn't free and isn't in a state input can't act in by design is
// probed every 60 ticks (recorded: a replay probes at the same ticks); a free one's softlock count starts again.
static void hnh_probes(Sim *s, long t)
{
    if (O.no_probes || t - H.last_probe < 60) return;
    H.last_probe = t;
    World *w = &s->world;
    for (s32 p = 0; p < s_np; p++) {
        const Entity *e = active(w, p);
        if (!e || e->kind != SM_KIND_FIGHTER) continue;
        u8 c = klass_of(w, e);
        if ((class_free(c) && hitlag_left(w, e) == 0) || reviving(w, e)) {
            s_unresp[p] = -1;
            continue;
        }
        if (class_excused(c)) continue;
        script_ev(&R, (Ev){ (u32)t, EV_PROBE, (s8)p, 0, 0, 0, 0 });
        bool rep;
        bool resp = probe(s, p);
        probe_result(w, t, p, resp, &rep);
        if (rep) hnh_rescue(s, t);
    }
}

static bool hnh_drive_round(Sim *s, long t, SmPad *pads);

// A held fighter mashes once it has been held HNH_HELD_MASH ticks, as a player would: a hold with no timer of its own (Donkey Kong's cargo
// in SSB64 and Melee is let go by the carried fighter's mashing alone) would otherwise last until the stuck rescue, and the stuck oracles
// would report the game's rule
#define HNH_HELD_MASH 300
static bool hnh_drive(Sim *s, long t, SmPad *pads)
{
    const bool r = hnh_drive_round(s, t, pads);
    World *w = &s->world;
    for (s32 p = 0; p < s_np; p++) {
        const Entity *e = active(w, p);
        if (!e || e->kind != SM_KIND_FIGHTER || klass_of(w, e) != SM_SC_CAPTURE || t - s_tr[entity_index(w, e)].since < HNH_HELD_MASH) continue;
        pads[p] = random_pad(s_seed ^ 0x5A5A0000u, t, p);
        pad_finish(&pads[p]);
    }
    return r;
}

static bool hnh_drive_round(Sim *s, long t, SmPad *pads)
{
    World *w = &s->world;
    for (s32 p = 0; p < s_np; p++) pads[p] = hnh_bystander_pad(t, p);
    // a player stuck in one status or frozen (its finding is out): everyone back on their halves
    for (s32 p = 0; p < s_np; p++) {
        const Entity *e = active(w, p);
        if (!e || e->kind != SM_KIND_FIGHTER || reviving(w, e)) continue;
        const Track *tr = &s_tr[entity_index(w, e)];
        u8 c = klass_of(w, e);
        if ((t - tr->since >= STUCK_TICKS + 1 && c != SM_SC_WAIT && c != SM_SC_SQUAT) || tr->frozen >= STILL_TICKS) {
            hnh_rescue(s, t);
            H.phase = HP_PREP, H.phase_at = t;
            return true;
        }
    }
    long in_phase = t - H.phase_at;
    switch (H.phase) {
    case HP_PREP: {
        if (H.atk < 0) {   // a new round: who, what, how
            H.atk = (s32)(hrng() % (u32)s_np);
            H.vic = (H.atk + 1 + (s32)(hrng() % (u32)(s_np - 1))) % s_np;
            u8 wr[NHNH_RECIPES];
            for (s32 i = 0; i < NHNH_RECIPES; i++) wr[i] = recipe_named(kHnhRecipes[i].name) ? kHnhRecipes[i].w : 0;
            H.recipe = (s32)weighted(wr, NHNH_RECIPES);
            H.mode = (u8)weighted(kHmWeight, HM_COUNT);
            H.vmode = (u8)weighted(kHvWeight, HV_COUNT);
            H.vdir = (s32)(hrng() % 4u);
            for (s32 i = 0; i < 8; i++) H.jit[i] = (s32)(hrng() % 4u);
            for (s32 p = 0; p < s_np; p++) H.bystander[p] = (u8)(hrng() % 3u);
        }
        pads[H.atk] = pads[H.vic] = (SmPad){ 0 };
        bool ready = hnh_free(w, H.atk) && (H.mode == HM_KO || H.mode == HM_PLAIN || hnh_free(w, H.vic));
        if (!ready) {
            hnh_probes(s, t);
            if (in_phase > 900) {
                hnh_rescue(s, t);
                H.phase_at = t;
            }
            return true;
        }
        hnh_setup(s, t);
        const Entity *a = active(w, H.atk);
        H.start_status = a ? a->sm.id : -1;
        H.phase = HP_RUN, H.phase_at = H.run_at = t;
        H.rounds++, H.modes[H.mode]++, H.vmodes[H.vmode]++, H.runs[H.recipe]++;
        return true;
    }
    case HP_RUN: {
        const Recipe *r = recipe_named(kHnhRecipes[H.recipe].name);
        long k = t - H.run_at;
        SmPad p = (r->start & RF_RND) || RSTART(r) == RS_MASH ? random_pad(s_seed, t, H.atk) : recipe_pad(r, k, H.dir, H.jit);
        if (H.mode == HM_CROSS && !p.sx) p.sx = (s8)(110 * H.toward);   // (the run over the line, the move played on the way)
        pad_finish(&p);
        pads[H.atk] = p;
        pads[H.vic] = hnh_vic_pad(t, k);
        const Entity *a = active(w, H.atk);
        if (a && a->sm.id != H.start_status) H.effect[H.recipe] |= 1u;
        if (k + 1 >= r->len) H.phase = HP_SETTLE, H.phase_at = t;
        return true;
    }
    case HP_SETTLE: default: {
        pads[H.atk] = (SmPad){ 0 };
        // a held victim mashes out half the time (the release), stands still the other (the throw or the timer)
        pads[H.vic] = (H.rounds & 1) ? random_pad(s_seed ^ 0x77u, t, H.vic) : (SmPad){ 0 };
        pad_finish(&pads[H.vic]);
        hnh_probes(s, t);
        bool done = true;
        for (s32 p = 0; p < s_np && done; p++)
            if (p == H.atk || p == H.vic) done = hnh_free(w, p);
        if ((done && in_phase >= 10) || in_phase > 1200) {
            if (!done) hnh_rescue(s, t);
            H.phase = HP_PREP, H.phase_at = t, H.atk = -1;
        }
        return true;
    }
    }
}

static const Entity *owner_fighter(World *w, const Entity *e)
{
    const Entity *o = world_entity(w, e->link.owner);
    for (s32 k = 0; k < 4 && o && o->kind != SM_KIND_FIGHTER && o->kind != SM_KIND_DORMANT; k++) o = world_entity(w, o->link.owner);
    return o && (o->kind == SM_KIND_FIGHTER || o->kind == SM_KIND_DORMANT) ? o : NULL;
}

static bool any_hitbox(const Entity *e)
{
    for (s32 k = 0; k < SM_HITBOXES; k++)
        if (e->hit.hb[k].state != SM_HB_OFF) return true;
    return false;
}

static s32 holding_of(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return g && g->xg && g->xg->holding ? g->xg->holding(w, e) : -1;
}

// A body's "game:kind" whether in play or dormant (fighter_name names the ones in play only).
static const char *body_name(const World *w, const Entity *e)
{
    const CharData *c = world_char(w, e->fighter.chr);
    static char b[2][64];
    static s32 k;
    char *o = b[k++ & 1];
    snprintf(o, sizeof b[0], "%s:%s", ade(e)->name, c && c->name ? c->name : "?");
    return o;
}

// idle_ko (a script with "entry", not a split's: hnh_idle_ko is that one's): a player KO'd with no input for IDLE_KO_TICKS and no hit
// for HNH_IDLE_HIT_TICKS, nothing placed either: a fighter that dies by itself as it comes in or stands idle (SSB64's Mario through
// Ultimate's Final Destination in his entrance, playtest 2026-12-30; tools/spawn_sweep.py sweeps every stage for it)
#define IDLE_KO_TICKS 240
static long s_ein[NPORTS], s_ehit[NPORTS];
static u16 s_ekos[NPORTS];
static void entry_oracles(World *w, long t, const SmPad *pads)
{
    if (!O.entry || O.hnh) return;
    if (t == 0)
        for (s32 p = 0; p < NPORTS; p++) s_ein[p] = s_ehit[p] = -1000, s_ekos[p] = 0;
    const HitLog *hl = &w->hitlog;
    for (u32 i = 0; i < (hl->n < SM_HIT_EVENTS ? hl->n : SM_HIT_EVENTS); i++) {
        const HitEvent *ev = &hl->ev[i];
        const Entity *vic = ev->victim >= 0 && ev->victim < w->nentities ? &w->entities[ev->victim] : NULL;
        if (vic && vic->kind == SM_KIND_FIGHTER && vic->fighter.port >= 0 && vic->fighter.port < NPORTS) s_ehit[vic->fighter.port] = t;
    }
    for (s32 p = 0; p < s_np && p < NPORTS; p++) {
        if (!fz_pad_eq(&pads[p], &(SmPad){ 0 })) s_ein[p] = t;
        if (w->rules.kos[p] == s_ekos[p]) continue;
        s_ekos[p] = w->rules.kos[p];
        const Entity *e = active(w, p);
        if (t - s_ein[p] > IDLE_KO_TICKS && t - s_ehit[p] > HNH_IDLE_HIT_TICKS && (s_place_tick < 0 || t - s_place_tick > IDLE_KO_TICKS))
            find(w, t, "idle_ko", e && e->kind == SM_KIND_FIGHTER ? e : NULL, "", "KO'd with no input for %ld ticks and no hit for %ld",
                 t - s_ein[p] > t ? t : t - s_ein[p], t - s_ehit[p] > t ? t : t - s_ehit[p]);
    }
}

static void hnh_oracles(World *w, long t)
{
    if (!O.hnh || !w->split.on) return;
    {   // $SMFUZZ_HNH_TRACE=N: every N ticks, each body and article (debugging a script; nothing else reads it)
        static long every = -1;
        if (every < 0) every = getenv("SMFUZZ_HNH_TRACE") ? atol(getenv("SMFUZZ_HNH_TRACE")) : 0;
        if (every > 0 && t % every == 0) {
            printf("t %ld line %.1f\n", t, (double)w->split.line);
            for (s32 i = 0; i < w->nentities; i++) {
                const Entity *e = &w->entities[i];
                if (e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT)
                    printf("  %d %s p%d side %u %s pos %.2f %.2f class %s (%s) holds %d pending %u\n", i, e->kind == SM_KIND_FIGHTER ? "body" : "dorm", e->fighter.port, e->side,
                           body_name(w, e), (double)e->posture.pos.x, (double)e->posture.pos.y, split_class_name(klass_of(w, e)), status_name(w, e), split_holds(w, e),
                           e->fighter.port >= 0 && e->fighter.port < SM_SPLIT_PORTS ? w->split.pending[e->fighter.port] : 0);
                else if (e->kind == SM_KIND_ARTICLE || e->kind == SM_KIND_ITEM) {
                    const Entity *of = owner_fighter(w, e);
                    printf("  %d art kind %d side %u owner %d pos %.2f %.2f hitbox %d\n", i, e->kind == SM_KIND_ARTICLE ? e->art.kind : e->sm.id, e->side,
                           of ? entity_index(w, of) : -1, (double)e->posture.pos.x, (double)e->posture.pos.y, any_hitbox(e));
                }
            }
        }
    }
    // the softlock count is the active body's: it starts again when the player swaps to its twin (the old body's stall isn't the
    // new one's) and on any tick the body is free, not only on the probes' (every 60 ticks): FUZZ-HNH's Brawl Sonic "softlock"
    // was Ike's shield break and dizziness (Shield_Break_Fly .. Furafura_End, ~520 ticks) carried over the swap to Sonic,
    // whose busy statuses at the next probe pushed it past SOFTLOCK_TICKS
    for (s32 p = 0; p < s_np && p < NPORTS; p++) {
        const Entity *e = active(w, p);
        const s32 at = e ? entity_index(w, e) : -1;
        if (at != s_hbody[p] || (e && e->kind == SM_KIND_FIGHTER && ((class_free(klass_of(w, e)) && hitlag_left(w, e) == 0) || reviving(w, e))))
            s_unresp[p] = -1;
        s_hbody[p] = at;
    }
    // the hits of the tick: none from or to a dormant body; a dormant body's articles hitting long after it switched out
    const HitLog *hl = &w->hitlog;
    u32 nh = hl->n < SM_HIT_EVENTS ? hl->n : SM_HIT_EVENTS;
    for (u32 i = 0; i < nh; i++) {
        const HitEvent *ev = &hl->ev[i];
        if (ev->kind != SM_HEV_DAMAGE && ev->kind != SM_HEV_HIT && ev->kind != SM_HEV_GRAB) continue;
        const Entity *vic = ev->victim >= 0 && ev->victim < w->nentities ? &w->entities[ev->victim] : NULL;
        const Entity *atk = ev->attacker >= 0 && ev->attacker < w->nentities ? &w->entities[ev->attacker] : NULL;
        // (dormant through the whole tick: a body hit in the tick may swap at its end, split_step running last, hitstun carrying)
        // (a contact only: a damage outcome names the hitter's owner, and a dormant body's articles fly on and hit by design, §18.3 rule 7)
        if (ev->kind != SM_HEV_DAMAGE && atk && atk->kind == SM_KIND_DORMANT && s_htr[ev->attacker].kind_prev == SM_KIND_DORMANT)
            find(w, t, "hnh_dormant_hit", vic, "attacker", "a hit (event kind %u) from a dormant body (entity %d)", ev->kind, ev->attacker);
        if (vic && (vic->kind == SM_KIND_FIGHTER || vic->kind == SM_KIND_DORMANT) && vic->fighter.port >= 0 && vic->fighter.port < NPORTS) s_hhit[vic->fighter.port] = t;
        if (vic && vic->kind == SM_KIND_DORMANT && s_htr[ev->victim].kind_prev == SM_KIND_DORMANT)
            find(w, t, "hnh_dormant_hit", atk && atk->kind == SM_KIND_FIGHTER ? atk : NULL, "victim", "a hit (event kind %u) on a dormant body (entity %d)", ev->kind, ev->victim);
        if (atk && (atk->kind == SM_KIND_ARTICLE || atk->kind == SM_KIND_ITEM) && vic && vic->kind == SM_KIND_FIGHTER && ev->kind != SM_HEV_DAMAGE) {
            const Entity *of = owner_fighter(w, atk);   // (a player's own things never hit its other body: sm_hit.c)
            if (of && of != vic && of->fighter.port == vic->fighter.port)
                find(w, t, "hnh_own_hit", vic, atk->kind == SM_KIND_ARTICLE ? "article" : "item", "hit by an object of the player's other body (kind %d)",
                     atk->kind == SM_KIND_ARTICLE ? atk->art.kind : atk->sm.id);
        }
        if (atk && (atk->kind == SM_KIND_ARTICLE || atk->kind == SM_KIND_ITEM)) {
            const Entity *of = owner_fighter(w, atk);
            if (of && of->kind == SM_KIND_DORMANT && t - s_htr[entity_index(w, of)].slept_t >= HNH_ARTICLE_TICKS)
                find(w, t, "hnh_dormant_article_hit", vic, atk->kind == SM_KIND_ARTICLE ? "article" : "item", "an object of a body dormant for %ld ticks hit (kind %d)",
                     t - s_htr[entity_index(w, of)].slept_t, atk->kind == SM_KIND_ARTICLE ? atk->art.kind : atk->sm.id);
        }
    }
    // the holds across games: both ends in play
    for (u32 k = 0; k < w->xholds.n && k < SM_XHOLDS; k++) {
        const XHold *h = &w->xholds.h[k];
        if (h->held < 0) continue;
        const Entity *hd = h->holder >= 0 && h->holder < w->nentities ? &w->entities[h->holder] : NULL;
        const Entity *he = h->held < w->nentities ? &w->entities[h->held] : NULL;
        if ((hd && hd->kind == SM_KIND_DORMANT) || (he && he->kind == SM_KIND_DORMANT))
            find(w, t, "hnh_dormant_holds", hd && hd->kind == SM_KIND_FIGHTER ? hd : he && he->kind == SM_KIND_FIGHTER ? he : NULL, "xhold",
                 "a hold across games with a dormant %s (holder %d, held %d)", hd && hd->kind == SM_KIND_DORMANT ? "holder" : "victim", h->holder, h->held);
    }
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        HnhTrack *ht = &s_htr[i];
        if (e->kind == SM_KIND_ARTICLE || e->kind == SM_KIND_ITEM) {
            if (ht->serial != e->link.serial + 1u) {   // born (or a new one in the slot): on its owner's side
                ht->serial = e->link.serial + 1u;
                const Entity *of = owner_fighter(w, e);
                if (of && of->side != e->side)
                    find(w, t, "hnh_article_side", of->kind == SM_KIND_FIGHTER ? of : NULL, e->kind == SM_KIND_ARTICLE ? "article" : "item",
                         "born on side %d, its owner's (%s) side %d (kind %d)", e->side, of->kind == SM_KIND_FIGHTER ? "in play" : "dormant", of->side,
                         e->kind == SM_KIND_ARTICLE ? e->art.kind : e->sm.id);
            }
            continue;
        }
        ht->serial = 0;
        if (!ht->body || (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_DORMANT)) continue;
        if (e->side != (u8)ht->side0 && !(ht->rep & 1u)) {
            ht->rep |= 1u;
            find(w, t, "hnh_side_changed", e->kind == SM_KIND_FIGHTER ? e : NULL, NULL, "a body's side went from %d to %d", ht->side0, e->side);
        }
        if (e->kind == SM_KIND_DORMANT) {
            if (ht->kind_prev == SM_KIND_FIGHTER) {   // it went dormant this tick: the state it sleeps in was swappable
                ht->slept_t = t;
                // (a release is the player's, not the body's: the one it slept after is no reason to act on waking; release_stuck counted the
                // sleep and fired on a wake into the carried landing)
                s_tr[i].released_at = -1, s_tr[i].was_held = false;
                u8 c = klass_of(w, e);
                char what[96];
                snprintf(what, sizeof what, "%s %d %s", body_name(w, e), e->sm.id, status_name(w, e));
                if (c == SM_SC_CATCH || c == SM_SC_CAPTURE || c == SM_SC_THROWN || c == SM_SC_ATTACK || c == SM_SC_ATTACK_AIR || c == SM_SC_SPECIAL ||
                    c == SM_SC_DODGE || c == SM_SC_LEDGE || c == SM_SC_ENTRY || c == SM_SC_DEAD || c == SM_SC_REVIVE)
                    find(w, t, "hnh_slept_locked", NULL, what, "went dormant in a locked state (class %s)", split_class_name(c));
                s32 v = holding_of(w, e);
                if (v >= 0) find(w, t, "hnh_dormant_holds", NULL, what, "went dormant holding entity %d", v);
                // (its held item is let go first, SplitRules.release: else it hangs at a hand that no longer moves, its hits live)
                if (split_holds(w, e)) find(w, t, "hnh_slept_holding", NULL, what, "went dormant with an item in its hand");
            }
            ht->kind_prev = e->kind;
            ht->special_since = -1;
            continue;
        }
        // in play
        if (ht->kind_prev == SM_KIND_DORMANT) {
            ht->woke_t = t;
            // (a respawn's invincibility carries to the twin, §18.11: its revival's grace with it, for stuck_invuln)
            const Entity *tw = split_twin_c(w, e);
            if (tw && s_tr[entity_index(w, tw)].revive_t > s_tr[i].revive_t) s_tr[i].revive_t = s_tr[entity_index(w, tw)].revive_t;
            ht->woke_y = e->posture.pos.y * split_scale(w, e->game);
            ht->rep &= (u8)~2u;
        }
        ht->kind_prev = e->kind;
        const s32 port = e->fighter.port;
        u8 c = klass_of(w, e);
        // a body that woke with no input since (nor in the 30 ticks before: a jump) and no hit for 240 (a carried knockback) doesn't
        // fly up free (a move of its own, a revival's platform: not this) (a teleport's move taken for its speed: a Melee entrance's
        // end swapped to an Ultimate Jigglypuff rose 860 units, playtest 2026-12-23; research/crossgame.md §18.14)
        if (ht->woke_t > 0 && t - ht->woke_t <= 90 && !(ht->rep & 2u) && class_free(c) && !reviving(w, e) && port >= 0 && port < NPORTS && s_hin[port] < ht->woke_t - 30 && s_hhit[port] < ht->woke_t - 240 && s_place_tick < ht->woke_t - 30 &&
            e->posture.pos.y * split_scale(w, e->game) - ht->woke_y > HNH_WAKE_RISE) {
            ht->rep |= 2u;
            find(w, t, "hnh_wake_launched", e, NULL, "rose %.0f units in the %ld ticks since it woke, no input and no hit", (double)(e->posture.pos.y * split_scale(w, e->game) - ht->woke_y),
                 t - ht->woke_t);
        }
        if (t - ht->woke_t >= 2 && t - ht->woke_t <= 30 && ht->woke_t > 0 && class_free(c) && any_hitbox(e))
            find(w, t, "hnh_wake_hitbox", e, NULL, "a hitbox out %ld ticks after the wake, free (class %s)", t - ht->woke_t, split_class_name(c));
        s32 v = holding_of(w, e);
        if (v >= 0 && v < w->nentities && w->entities[v].kind == SM_KIND_DORMANT)
            find(w, t, "hnh_holds_dormant", e, NULL, "holds entity %d, a dormant body (class %s)", v, split_class_name(c));
        // a special always ends (any of its statuses: a special's chain counts as one)
        if (port >= 0 && port < NPORTS && (s_pads_now[port].buttons & SM_PAD_B)) ht->b_t = t;
        if (c == SM_SC_SPECIAL) {
            if (ht->special_since < 0) ht->special_since = t;
            if (t - ht->special_since >= HNH_SPECIAL_TICKS && t - ht->b_t > 120 && !reviving(w, e)) {
                find(w, t, "special_stuck", e, NULL, "in its special's class for %ld ticks (B not held)", t - ht->special_since);
                ht->special_since = t;
            }
        } else {
            ht->special_since = -1;
        }
    }
    // each player starts and comes back in its own half (research/crossgame.md §18.14): at the start and as a revival ends, the
    // active body isn't past the line; and, in a hand-written script with the entrances (hnh_entry: idle players), a player that did
    // nothing for HNH_IDLE_TICKS (nothing placing anyone either), nobody hitting it for HNH_IDLE_HIT_TICKS, isn't KO'd (a
    // self-destruct: a start or a revival over the other half's pit, a swap into the other half's blast zone; not with the fuzz
    // driver's players, whose idle ones the games' own rules KO too, a Melee ledge hang's time running out)
    for (s32 p = 0; p < s_np && p < NPORTS; p++) {
        if (!(w->split.member >> p & 1u)) continue;
        const Entity *e = active(w, p);
        if (!fz_pad_eq(&s_pads_now[p], &(SmPad){ 0 })) s_hin[p] = t;
        if (w->rules.kos[p] != s_hkos[p]) {
            s_hkos[p] = w->rules.kos[p];
            if (O.hnh_entry && t - s_hin[p] > HNH_IDLE_TICKS && t - s_hhit[p] > HNH_IDLE_HIT_TICKS && t - s_place_tick > HNH_IDLE_TICKS)
                find(w, t, "hnh_idle_ko", e && e->kind == SM_KIND_FIGHTER ? e : NULL, s_hstages, "KO'd with no input for %ld ticks and no hit for %ld (%u swaps)",
                     t - s_hin[p] > t ? t : t - s_hin[p], t - s_hhit[p] > t ? t : t - s_hhit[p], (unsigned)w->split.swaps[p]);
        }
        if (!e || e->kind != SM_KIND_FIGHTER) continue;
        const s32 i = entity_index(w, e);
        const bool rv = klass_of(w, e) == SM_SC_REVIVE;   // (on the platform: not the dead statuses before it, at the KO's point)
        // (the start, before tick 0's step, seen by hnh_reset: reported at tick 30, find's first)
        if (t == 30 && s_hstart[p] == s_hstart[p])
            find(w, t, "hnh_start_side", e, "start", "started past the line (x %.1f, line %.1f)", (double)s_hstart[p], (double)w->split.line);
        // (a revival's at its first tick: the line moves while the platform waits)
        if (!s_hrev[i] && rv && t - s_place_tick > 5 && split_wanted_side(w, e) != split_side_of(w, e))
            find(w, t, "hnh_start_side", e, "revival", "comes back past the line (x %.1f, line %.1f, side %d)", (double)split_anchor(w, e), (double)w->split.line, e->side);
        s_hrev[i] = rv;
    }
    // the swaps: a player past the line and not locked swaps that tick; a pending one swaps once it can
    for (s32 p = 0; p < s_np; p++) {
        if (!(w->split.member >> p & 1u)) continue;
        const Entity *e = active(w, p);
        if (!e || e->kind != SM_KIND_FIGHTER) continue;
        if (w->split.pending[p]) {
            if (s_hpend[p] < 0) s_hpend[p] = t;
            if (t - s_hpend[p] == HNH_PENDING_TICKS)
                find(w, t, "swap_starved", e, NULL, "a swap pending for %d ticks (class %s)", HNH_PENDING_TICKS, split_class_name(klass_of(w, e)));
        } else {
            s_hpend[p] = -1;
        }
        bool missed = !w->split.pending[p] && split_wanted_side(w, e) != split_side_of(w, e);
        s_hmiss[p] = missed ? s_hmiss[p] + 1 : 0;
        if (s_hmiss[p] == 3)
            find(w, t, "hnh_swap_missed", e, NULL, "past the line (%.1f, line %.1f) on side %d for 3 ticks, nothing pending (class %s)", (double)split_anchor(w, e),
                 (double)w->split.line, split_side_of(w, e), split_class_name(klass_of(w, e)));
    }
}

// The netplay rule (a rollback): the state HNH_ROLLBACK_SPAN ticks back, loaded into the second Sim and played again with the
// same pads and events, ends where the straight run is. Called after the step of tick t.
static void hnh_rollback(Sim *s, long t)
{
    if (!O.hnh || !O.determinism) return;
    if (t % HNH_ROLLBACK_EVERY == 0) {   // (the state before tick t's step is gone: take it after, as of tick t + 1)
        if (!s_rb) s_rb = malloc(SIM_STATE_MAX);
        sim_save(s, s_rb);
        s_rb_t = t + 1;
        return;
    }
    if (s_rb_t < 0 || t != s_rb_t + HNH_ROLLBACK_SPAN - 1) return;
    sim_load(&S2, s_rb);
    long ei = 0;
    while (ei < R.nev && R.ev[ei].tick < (u32)s_rb_t) ei++;
    for (long k = s_rb_t; k <= t; k++) {
        apply_events(&S2, &R, k, &ei, false, 0);
        sim_step_pads(&S2, &R.pad[k * NPORTS], s_np);
    }
    s_rb_checks++;
    if (sim_checksum(&S2) != sim_checksum(s)) {
        s_rb_bad++;
        if (s_rb_bad == 1) find(&s->world, t, "rollback_desync", NULL, NULL, "the state of tick %ld played again to tick %ld differs from the straight run", s_rb_t, t);
    }
    s_rb_t = -1;
}

static bool start(Sim *s, u32 seed)
{
    if (O.hnh) {   // Half n Half: each player's pair, its first pick on its place's side (as the session starts it, fsession.c)
        sim_init(s, A, seed, SM_MAX_ENTITIES);
        SplitPlayer pl[NPORTS];
        for (s32 p = 0; p < s_np; p++) {
            const s32 c0 = asset_char_for(A, O.pgame[p], O.kind[p]), c1 = asset_char_for(A, O.pgame2[p], O.kind2[p]);
            if (c0 < 0 || c1 < 0) {
                fprintf(stderr, "smfuzz: a fighter of %s+%s isn't in the assets\n", O.fighter[p], O.fighter2[p]);
                return false;
            }
            const u8 home = (u8)((p & 1) ^ (O.hnh_flip ? 1 : 0));
            pl[p].port = p, pl[p].home = home;
            pl[p].chr[home] = (CharId)c0, pl[p].chr[1 - home] = (CharId)c1;
        }
        if (!split_start_players(s, pl, s_np, (SplitRule){ 0 })) {
            fprintf(stderr, "smfuzz: the Half n Half match didn't start\n");
            return false;
        }
        sim_rules_enable(s, 99);
        if (O.hnh_entry) sim_countdown_enable(s);
        return true;
    }
    sim_init(s, A, seed, SM_MAX_ENTITIES);
    SimSlot slots[NPORTS];
    for (s32 p = 0; p < s_np; p++) {
        s32 chr = asset_char_for(A, O.pgame[p], O.kind[p]);
        if (chr < 0) {
            fprintf(stderr, "smfuzz: fighter %s isn't in the assets\n", O.fighter[p]);
            return false;
        }
        slots[p] = (SimSlot){ (CharId)chr, p };
    }
    if (!sim_start_match(s, slots, s_np)) {
        fprintf(stderr, "smfuzz: the match didn't start\n");
        return false;
    }
    sim_rules_enable(s, 99);
    if (O.entry) sim_countdown_enable(s);
    s->world.rules.items = O.items;   // (the spawners read it at their first step)
    if (O.ncycle && !sim_cycle_enable(s, O.ncycle + 1, O.cycle_every, O.cycle_defer)) {
        fprintf(stderr, "smfuzz: the stage cycle didn't start\n");
        return false;
    }
    return true;
}

static volatile long s_tick;
static void on_alarm(int sig)
{
    (void)sig;
    char b[96];
    int n = snprintf(b, sizeof b, "smfuzz: HANG: a tick took over 30 s (tick %ld, seed %u)\n", s_tick, s_seed);
    write(2, b, (size_t)n);
    _exit(3);
}
static bool s_fuzzing;   // (fuzz_seed's loop runs: R holds this run's inputs up to s_tick)
static void on_crash(int sig)
{
    char b[96];
    int n = snprintf(b, sizeof b, "smfuzz: CRASH: signal %d at tick %ld (seed %u)\n", sig, s_tick, s_seed);
    write(2, b, (size_t)n);
    // the inputs up to the crash, best effort (not async-signal-safe: the process is going down anyway), so a crash can be replayed
    // and shrunk like any other finding (fuzz.py reads the script line)
    if (s_fuzzing && O.record_dir) {
        s_fuzzing = false;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s%s%s_%s_%s_%u_crash.txt", O.record_dir, AD->name, O.family ? "_" : "", O.family ? kFamName[O.family] : "", O.fighter[0],
                 O.fighter[1], s_seed);
        for (char *c = path + strlen(O.record_dir); *c; c++)
            if (*c == ':') *c = '-';
        if (script_write(&R, path, s_tick + 1, s_seed, s_opp)) {
            printf("{\"type\":\"script\",\"seed\":%u,\"path\":\"%s\"}\n", s_seed, path);
            fflush(stdout);
        }
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

static u64 *s_sums;
static long s_nsums;

// The stage cycle (--cycle): a swap at the end of this tick's step moved every body by the stages' offset and put the
// grounded ones on the new floor; the checks take it as a place (not a move of the fighters' own), and the stage's
// floors and ledges are read again at once.
static u32 s_cycle_swaps, s_cycle_seen;
static bool spawned_item(const World *w, const Entity *e)
{
    s32 i = (s32)(e - w->entities);
    return O.items && i >= 0 && i < SM_MAX_ENTITIES && s_item_serial[i] == e->link.serial && s_item_held[i] != 2;
}
static void items_after_step(const World *w)
{
    if (!O.items) return;
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ITEM && e->kind != SM_KIND_ARTICLE) continue;
        if (s_item_serial[i] != e->link.serial) {
            s_item_serial[i] = e->link.serial;
            s_item_held[i] = 0;
            if (e->link.owner == SM_NO_ENTITY) s_items_seen++;
            else s_item_held[i] = 2;   // (a fighter's own article: not the spawner's)
            s_item_rest[i] = 0;
        }
        bool still = e->posture.pos.x == s_item_pos[i].x && e->posture.pos.y == s_item_pos[i].y;
        s_item_rest[i] = still ? (u16)(s_item_rest[i] < 60000 ? s_item_rest[i] + 1 : s_item_rest[i]) : 0;
        s_item_pos[i] = e->posture.pos;
        const Entity *ow = world_entity((World *)w, e->link.owner);
        if (!s_item_held[i] && ow && ow->kind == SM_KIND_FIGHTER) s_item_held[i] = 1, s_items_held++;
    }
}
static void cycle_after_step(World *w, long t)
{
    if (!w->cycle.on || w->cycle.swaps == s_cycle_seen) return;
    s_cycle_seen = w->cycle.swaps;
    s_cycle_swaps++;
    s_place_tick = t;
    s_fx_stage_game = stage_game_now(w);
    stage_info(w, NULL);
}

// Apply the script's events at tick t (replays).
static void apply_events(Sim *s, const FzScript *sc, long t, long *ei, bool probes, long until)
{
    while (*ei < sc->nev && sc->ev[*ei].tick <= (u32)t) {
        const Ev *v = &sc->ev[(*ei)++];
        if (v->tick != (u32)t) continue;
        if (v->kind == EV_PLACE) sim_place_fighter(s, v->port, v->x, v->y, v->facing), s_place_tick = t;
        else if (probes && t < until) {
            // a fighter reviving, or out of the match (no stocks left), takes no input by design: the live drivers never probe
            // one (drive_*, hnh_probes), so a recorded probe that finds one there now (an engine change moved the match: an earlier
            // KO, the last stock gone) is skipped, its softlock count started again, as hnh_probes does
            const Entity *pe = active(&s->world, v->port);
            if (pe && pe->kind == SM_KIND_FIGHTER && reviving(&s->world, pe)) {
                if (v->port >= 0 && v->port < NPORTS) s_unresp[v->port] = -1;
                continue;
            }
            bool rep;
            bool resp = probe(s, v->port);
            probe_result(&s->world, t, v->port, resp, &rep);
            if (rep) s_taint_until = t + TAINT_TICKS;
        }
    }
}

// Replay R from tick 0 in `s` without probes; compare the state hashes with the recorded run's. Then, from the
// snapshot at the middle, in a fresh Sim. Returns the first differing tick, or -1.
static long determinism(long n)
{
    long mid = (n / 2) / CHECK_EVERY * CHECK_EVERY + CHECK_EVERY - 1;
    if (!start(&S2, s_seed)) return -1;
    long ei = 0, bad = -1;
    for (long t = 0; t < n; t++) {
        apply_events(&S2, &R, t, &ei, false, 0);
        sim_step_pads(&S2, &R.pad[t * NPORTS], s_np);
        if ((t % CHECK_EVERY) == CHECK_EVERY - 1) {
            if (sim_checksum(&S2) != s_sums[t / CHECK_EVERY] && bad < 0) bad = t;
            if (t == mid) sim_save(&S2, s_snap2);
        }
    }
    if (bad >= 0 || mid >= n) return bad;
    // the second half again from the snapshot, loaded into a Sim that played nothing
    if (!start(&S2, s_seed)) return -1;
    sim_load(&S2, s_snap2);
    ei = 0;
    while (ei < R.nev && R.ev[ei].tick <= (u32)mid) ei++;
    for (long t = mid + 1; t < n; t++) {
        apply_events(&S2, &R, t, &ei, false, 0);
        sim_step_pads(&S2, &R.pad[t * NPORTS], s_np);
        if ((t % CHECK_EVERY) == CHECK_EVERY - 1 && sim_checksum(&S2) != s_sums[t / CHECK_EVERY]) return t;
    }
    return -1;
}

static void summary(long ticks, double secs, long nondet)
{
    if (O.quiet) return;
    printf("{\"type\":\"summary\",\"family\":\"%s\",\"cross\":%s,\"hits\":%ld,\"xhits\":%ld,\"grabs\":%ld,\"reflects\":%ld,\"clanks\":%ld,\"game\":\"%s\",\"p1\":\"%s\",\"p2\":\"%s\",\"stage\":\"%s\",\"seed\":%u,\"opp\":\"%s\",\"ticks\":%ld,\"secs\":%.3f,"
           "\"findings\":%ld,\"nondeterminism\":%ld,\"fx_draws\":%ld,\"fx_ops\":%ld,\"recipes\":{",
           kFamName[O.family], O.cross ? "true" : "false", s_nhits, s_nxhits, s_ngrabs, s_nreflects, s_nclanks, AD->name, O.fighter[0], O.fighter[1], O.stage, s_seed,
           kOppName[s_opp], ticks, secs, s_nfound, nondet, s_fx_draws, s_fx_ops);
    bool first = true;
    for (s32 i = 0; i < s_nrl; i++) {
        if (!s_cover[i].runs && !s_cover[i].skipped) continue;
        printf("%s\"%s\":[%u,%u,%u]", first ? "" : ",", s_rl[i]->name, s_cover[i].runs, s_cover[i].effect, s_cover[i].skipped);
        first = false;
    }
    printf("}");
    if (O.family) {
        printf(",\"targets\":{");
        first = true;
        for (s32 i = 1; i < TG_COUNT; i++)
            if (D.tg_count[i]) printf("%s\"%s\":%u", first ? "" : ",", kTgName[i], D.tg_count[i]), first = false;
        printf("}");
    }
    if (O.ncycle) printf(",\"cycle\":[%u,%u]", s_cycle_swaps, S.world.cycle.forced);
    if (O.hnh) {   // the rounds by mode, the victims' states, the recipes played (runs, changed the status), the swaps, the rollback checks
        printf(",\"hnh\":{\"spec\":\"%s\",\"stage2\":\"%s\",\"rounds\":%u,\"modes\":{", O.hnh_spec, O.stage2, H.rounds);
        for (s32 i = 0; i < HM_COUNT; i++) printf("%s\"%s\":%u", i ? "," : "", kHmName[i], H.modes[i]);
        printf("},\"victims\":{");
        for (s32 i = 0; i < HV_COUNT; i++) printf("%s\"%s\":%u", i ? "," : "", kHvName[i], H.vmodes[i]);
        printf("},\"recipes\":{");
        first = true;
        for (s32 i = 0; i < NHNH_RECIPES; i++)
            if (H.runs[i]) printf("%s\"%s\":[%u,%u]", first ? "" : ",", kHnhRecipes[i].name, H.runs[i], H.effect[i]), first = false;
        printf("},\"swaps\":[");
        for (s32 p = 0; p < s_np; p++) printf("%s%u", p ? "," : "", S.world.split.swaps[p]);
        printf("],\"rollback\":[%ld,%ld]}", s_rb_checks, s_rb_bad);
    }
    if (O.items) printf(",\"items\":[%u,%u]", s_items_seen, s_items_held);
    printf(",\"counts\":{");
    for (s32 i = 0; i < s_nfind; i++) {
        printf("%s", i ? "," : "");
        json_str(stdout, s_find[i].key);
        printf(":%u", s_find[i].count);
    }
    // the longest stretch in each status, per fighter (fuzz.py finds the outliers across the roster)
    printf("},\"status_max\":[");
    first = true;
    for (s32 i = 0; i < s_nstat; i++) {
        const CharData *c = world_char(&S.world, (CharId)s_stat[i].chr);
        printf("%s[\"%s\",%d,%ld,%u,\"%s\",", first ? "" : ",", c && c->name ? c->name : "?", s_stat[i].status, s_stat[i].max, s_stat[i].n,
               split_class_name(s_stat[i].cls));
        json_str(stdout, s_stat[i].name ? s_stat[i].name : "");
        printf("]");
        first = false;
    }
    printf("]}\n");
    fflush(stdout);
}

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void seed_reset(u32 seed, s32 opp)
{
    s_seed = seed;
    s_opp = opp;
    s_nfind = 0;
    s_nfound = 0;
    s_nstat = 0;
    s_taint_until = 0;
    for (s32 p = 0; p < NPORTS; p++) s_unresp[p] = -1;
    memset(s_cover, 0, sizeof s_cover);
    track_reset();
    cam_reset();
    ix_reset();
    s_cycle_swaps = s_cycle_seen = 0;
    s_fx_stage_game = O.stage_game;
    s_items_seen = s_items_held = 0;
    memset(s_item_serial, 0, sizeof s_item_serial);
}

static int fuzz_seed(u32 seed)
{
    // (the character and item families play the opponent in its target states; the stage family as the base runs do)
    s32 opp = O.opp_mode == OPP_AUTO ? (O.family && O.family != FAM_STAGE ? OPP_TARGET : (s32)(seed % 3u)) : O.opp_mode;
    seed_reset(seed, opp);
    script_reset(&R);
    ua_seed_start();
    if (!start(&S, seed)) return 2;
    stage_info(&S.world, active(&S.world, 0));
    fx_start(&S);
    driver_init(seed);
    if (O.hnh) {
        hnh_reset(&S.world);
        hnh_driver_init(seed);
        if (O.determinism && !start(&S2, seed)) return 2;   // (the rollback check's second Sim)
    }
    double t0 = now_s();
    long cap = O.max_ticks;
    s_nsums = 0;
    s_sums = realloc(s_sums, sizeof(u64) * (size_t)(cap / CHECK_EVERY + 2));
    long t = 0;
    s_fuzzing = true;
    for (; t < cap; t++) {
        s_tick = t;
        if ((t & 63) == 0) alarm(30);
        SmPad pads[NPORTS];
        if (!(O.hnh ? hnh_drive(&S, t, pads) : drive(&S, t, pads))) break;
        script_pads(&R, t, pads);
        memcpy(s_pads_now, pads, sizeof s_pads_now);
        for (s32 p = 0; p < NPORTS; p++) if (pads[p].buttons || pads[p].cx || pads[p].cy) s_press_t[p] = t;   // (the C-stick attacks too)
        fx_begin(t);
        sim_step_pads(&S, pads, s_np);
        cycle_after_step(&S.world, t);
        items_after_step(&S.world);
        fx_end(&S.world, t);
        trace_tick(&S.world, t, pads);
        oracles(&S.world, t);
        ix_oracles(&S.world, t);
        hnh_oracles(&S.world, t);
        entry_oracles(&S.world, t, pads);
        ua_tick(&S.world, t);
        if (t % 30 == 29) stage_info(&S.world, NULL);   // (a moving stage: its main floor and platforms where they are now)
        if (!O.hnh) cam_oracles(&S.world, t);   // (a split's camera is the generic framing of both stages, not a game's: §11)
        if ((t % CHECK_EVERY) == CHECK_EVERY - 1) s_sums[s_nsums++] = sim_checksum(&S);
        hnh_rollback(&S, t);
    }
    alarm(0);
    s_fuzzing = false;
    fx_stop(&S);
    double secs = now_s() - t0;
    ua_seed_end();
    g_ult_audit = false;   // (the determinism replays are not counted)
    long nondet = -1;
    if (O.determinism) {
        alarm(120);
        nondet = determinism(t);
        alarm(0);
        if (nondet >= 0) {
            s_taint_until = 0;
            find(&S.world, nondet, "nondeterminism", NULL, NULL, "replaying the recorded inputs (or loading the halfway snapshot into a fresh Sim) differs at tick %ld", nondet);
        }
    }
    if (s_nfound && O.record_dir) {
        char path[1024];
        if (O.hnh) snprintf(path, sizeof path, "%s/hnh_%s_%s_%u.txt", O.record_dir, O.fighter[0], O.fighter[1], seed);
        else snprintf(path, sizeof path, "%s/%s%s%s_%s_%s_%u.txt", O.record_dir, AD->name, O.family ? "_" : "", O.family ? kFamName[O.family] : "", O.fighter[0], O.fighter[1], seed);
        for (char *c = path + strlen(O.record_dir); *c; c++)
            if (*c == ':') *c = '-';
        script_write(&R, path, t, seed, opp);
        if (!O.quiet) printf("{\"type\":\"script\",\"seed\":%u,\"path\":\"%s\"}\n", seed, path);
    }
    if (O.record) script_write(&R, O.record, t, seed, opp);
    summary(t, secs, nondet);
    return 0;
}

// --- replays -------------------------------------------------------------------------------------------------

static char s_cycle_line[256];
static bool script_load(const char *path, FzScript *s, u32 *seed, s32 *opp, long *end)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    script_reset(s);
    char ln[512];
    SmPad cur[NPORTS];
    memset(cur, 0, sizeof cur);
    long last = -1;
    *end = -1;
    while (fgets(ln, sizeof ln, f)) {
        char a[64], b[64];
        long tk;
        int pt, sx, sy, cx = 0, cy = 0;
        float x, y;
        int fc;
        if (sscanf(ln, "game %63s", a) == 1) {
            for (s32 g = 1; g < SM_GAME_COUNT; g++)
                if (fuzz_adapter((GameId)g) && !strcmp(fuzz_adapter((GameId)g)->name, a)) O.game = g;
        } else if (sscanf(ln, "fighters %63s %63s", a, b) == 2) {
            snprintf(O.fighter[0], sizeof O.fighter[0], "%s", a);
            snprintf(O.fighter[1], sizeof O.fighter[1], "%s", b);
        } else if (!strncmp(ln, "hnh_homes_flipped", 17)) {   // (a hand-written script's: side A's players at the odd ports)
            O.hnh_flip = true;
        } else if (!strncmp(ln, "entry", 5) && (ln[5] == '\n' || ln[5] == '\r' || ln[5] == 0 || ln[5] == ' ')) {   // (the entrances and the countdown)
            O.entry = true;
        } else if (!strncmp(ln, "hnh_entry", 9)) {   // (... the entrances and the countdown played, as the session starts a match)
            O.hnh_entry = true;
        } else if (sscanf(ln, "stage2 %47s", a) == 1) {   // (before "stage": its pattern reads "stage2 X" as stage "2")
            snprintf(O.stage2, sizeof O.stage2, "%s", a);
        } else if (sscanf(ln, "stage %47s", a) == 1) {
            snprintf(O.stage, sizeof O.stage, "%s", a);
        } else if (sscanf(ln, "seed %u", seed) == 1) {
        } else if (sscanf(ln, "opp %63s", a) == 1) {
            for (s32 k = 0; k <= OPP_TARGET; k++)
                if (k != OPP_AUTO && !strcmp(a, kOppName[k])) *opp = k;
        } else if (sscanf(ln, "interact %63s", a) == 1) {
            for (s32 k = 0; k < FAM_COUNT; k++)
                if (!strcmp(a, kFamName[k])) O.family = k;
        } else if (sscanf(ln, "hnh %255s", s_cycle_line) == 1) {
            O.hnh = true;
            snprintf(O.hnh_spec, sizeof O.hnh_spec, "%s", s_cycle_line);
        } else if (sscanf(ln, "items_on %d", &pt) == 1) {
            O.items = (u8)(pt >= 1 && pt <= 5 ? pt : 0);
        } else if (sscanf(ln, "cycle %255s %u %u", s_cycle_line, &O.cycle_every, &O.cycle_defer) == 3) {
            snprintf(O.cycle_spec, sizeof O.cycle_spec, "%s", s_cycle_line);
        } else if (sscanf(ln, "place %ld %d %f %f %d", &tk, &pt, &x, &y, &fc) == 5) {
            script_ev(s, (Ev){ (u32)tk, EV_PLACE, (s8)pt, (s8)fc, 0, x, y });
        } else if (sscanf(ln, "probe %ld %d", &tk, &pt) == 2) {
            script_ev(s, (Ev){ (u32)tk, EV_PROBE, (s8)pt, 0, 0, 0, 0 });
        } else if (sscanf(ln, "inject %63s", a) == 1) {
            static char inj[64];
            snprintf(inj, sizeof inj, "%s", a);
            O.inject = inj;
        } else if (sscanf(ln, "end %ld", &tk) == 1) {
            *end = tk;
        } else if (sscanf(ln, "%ld %d %63s %d %d %d %d", &tk, &pt, a, &sx, &sy, &cx, &cy) >= 5 && pt >= 0 && pt < NPORTS) {
            for (long t = last + 1; t < tk; t++) script_pads(s, t, cur);
            if (tk > last) last = tk - 1;
            SmPad p = { (s8)sx, (s8)sy, (s8)cx, (s8)cy, 0, 0, buttons_of(a) };
            pad_finish(&p);
            cur[pt] = p;
            script_pads(s, tk, cur);
            last = tk;
        }
    }
    fclose(f);
    if (*end > s->n)
        for (long t = s->n; t < *end; t++) script_pads(s, t, cur);
    return true;
}

// Play the script `sc` (until `until`), with the oracles. Returns the ticks played.
static long replay(const FzScript *sc, long until)
{
    seed_reset(s_seed, s_opp);
    ua_seed_start();
    if (!start(&S, s_seed)) return -1;
    stage_info(&S.world, active(&S.world, 0));
    fx_start(&S);
    if (O.hnh) hnh_reset(&S.world);
    long n = until >= 0 && until < sc->n ? until : sc->n, ei = 0, ei2 = 0;
    bool lockstep = getenv("SMFUZZ_LOCKSTEP") && start(&S2, s_seed);
    for (long t = 0; t < n; t++) {
        s_tick = t;
        if ((t & 63) == 0) alarm(30);
        apply_events(&S, sc, t, &ei, !O.no_probes, n);
        if (lockstep) {   // $SMFUZZ_LOCKSTEP: a second Sim without the probes, compared byte for byte (a nondeterminism's first differing field)
            apply_events(&S2, sc, t, &ei2, false, 0);
            sim_step_pads(&S2, &sc->pad[t * NPORTS], s_np);
        }
        memcpy(s_pads_now, &sc->pad[t * NPORTS], sizeof s_pads_now);
        for (s32 p = 0; p < NPORTS; p++) if (s_pads_now[p].buttons || s_pads_now[p].cx || s_pads_now[p].cy) s_press_t[p] = t;
        fx_begin(t);
        sim_step_pads(&S, &sc->pad[t * NPORTS], s_np);
        if (lockstep) {
            size_t sz = sim_state_size(&S);
            const u8 *x = (const u8 *)&S.world, *y = (const u8 *)&S2.world;
            for (size_t o = 0; o < sz; o++)
                if (x[o] != y[o]) {
                    size_t eo = offsetof(World, entities);
                    if (o >= eo && o < eo + sizeof S.world.entities)
                        fprintf(stderr, "smfuzz: lockstep: tick %ld differs at World+%zu: entity %zu (kind %d) +%zu\n", t, o, (o - eo) / sizeof(Entity),
                                S.world.entities[(o - eo) / sizeof(Entity)].kind, (o - eo) % sizeof(Entity));
                    else fprintf(stderr, "smfuzz: lockstep: tick %ld differs at World+%zu (entities at %zu..%zu)\n", t, o, eo, eo + sizeof S.world.entities);
                    lockstep = false;
                    break;
                }
        }
        cycle_after_step(&S.world, t);
        items_after_step(&S.world);   // (as the run does: a replay that skipped it filed a held spawner item as obj_long_lived)
        fx_end(&S.world, t);
        trace_tick(&S.world, t, &sc->pad[t * NPORTS]);
        oracles(&S.world, t);
        ix_oracles(&S.world, t);
        hnh_oracles(&S.world, t);
        entry_oracles(&S.world, t, &sc->pad[t * NPORTS]);
        ua_tick(&S.world, t);
        if (t % 30 == 29) stage_info(&S.world, NULL);   // (a moving stage: its main floor and platforms where they are now)
        if (!O.hnh) cam_oracles(&S.world, t);
        if (s_want && s_want_tick >= 0) {
            alarm(0);
            fx_stop(&S);
            return t + 1;
        }
    }
    alarm(0);
    fx_stop(&S);
    return n;
}

// Neutralise stretches of the script's input while the finding `want` still shows (ddmin over tick ranges).
static int shrink(FzScript *sc, long end)
{
    FzScript work = { 0 };
    s_want_tick = -1;
    O.quiet = true;
    replay(sc, end);
    long tf = s_want_tick;
    if (tf < 0) {
        fprintf(stderr, "smfuzz: --shrink: %s doesn't show in the replay\n", s_want);
        return 1;
    }
    long limit = tf + 1;
    fprintf(stderr, "smfuzz: %s at tick %ld; shrinking\n", s_want, tf);
    work.cap = 0;
    for (long t = 0; t < sc->n; t++) script_pads(&work, t, &sc->pad[t * NPORTS]);
    for (long e = 0; e < sc->nev; e++) script_ev(&work, sc->ev[e]);
    long tries = 0;
    double t0 = now_s();
    for (s32 parts = 2; parts <= 32 && now_s() - t0 < 60.0; parts *= 2) {   // (a minute at most: what is left is written)
        long len = (tf + parts - 1) / parts;
        for (s32 k = 0; k < parts; k++) {
            long a = (long)k * len, b = a + len < tf ? a + len : tf;
            if (a >= b) continue;
            bool any = false;
            for (long t = a; t < b && !any; t++)
                for (s32 p = 0; p < s_np; p++) any |= !fz_pad_eq(&work.pad[t * NPORTS + p], &(SmPad){ 0 });
            if (!any) continue;
            SmPad *keep = malloc(sizeof(SmPad) * NPORTS * (size_t)(b - a));
            memcpy(keep, &work.pad[a * NPORTS], sizeof(SmPad) * NPORTS * (size_t)(b - a));
            memset(&work.pad[a * NPORTS], 0, sizeof(SmPad) * NPORTS * (size_t)(b - a));
            s_want_tick = -1;
            replay(&work, limit + SOFTLOCK_TICKS);
            tries++;
            if (s_want_tick < 0) memcpy(&work.pad[a * NPORTS], keep, sizeof(SmPad) * NPORTS * (size_t)(b - a));
            else limit = s_want_tick + 1;
            free(keep);
        }
    }
    s_want_tick = -1;
    replay(&work, limit + SOFTLOCK_TICKS);
    long kept = 0;
    for (long t = 0; t < limit; t++)
        for (s32 p = 0; p < s_np; p++) kept += !fz_pad_eq(&work.pad[t * NPORTS + p], &(SmPad){ 0 });
    fprintf(stderr, "smfuzz: shrunk in %ld tries: the finding at tick %ld, %ld non-neutral pad ticks left\n", tries, s_want_tick, kept);
    if (O.write) {
        work.n = limit;
        script_write(&work, O.write, s_want_tick + 1, s_seed, s_opp);
    }
    printf("{\"type\":\"shrunk\",\"key\":\"%s\",\"tick\":%ld,\"kept\":%ld,\"tries\":%ld,\"path\":\"%s\"}\n", s_want, s_want_tick, kept, tries, O.write ? O.write : "");
    return s_want_tick >= 0 ? 0 : 1;
}

// --- setup ---------------------------------------------------------------------------------------------------

static s32 game_by_name(const char *n)
{
    for (s32 g = 1; g < SM_GAME_COUNT; g++)
        if (fuzz_adapter((GameId)g) && !strcmp(fuzz_adapter((GameId)g)->name, n)) return g;
    return -1;
}

// "GAME:NAME" or "NAME" (the default game's): the game and the bare name.
static bool split_spec(const char *spec, s32 defgame, s32 *game, char *name, size_t n)
{
    const char *c = strchr(spec, ':');
    if (!c) {
        *game = defgame;
        snprintf(name, n, "%s", spec);
        return defgame > 0;
    }
    char g[32];
    snprintf(g, sizeof g, "%.*s", (int)(c - spec), spec);
    *game = game_by_name(g);
    if (*game <= 0) {   // not a game's name: a name with a colon of its own (Ultimate's stage forms, 'fd:battle', 'kalos:end')
        *game = defgame;
        snprintf(name, n, "%s", spec);
        return defgame > 0;
    }
    snprintf(name, n, "%s", c + 1);
    return *game > 0;
}

static s32 kind_of(s32 game, const char *f)
{
    switch (game) {
    case SM_GAME_MELEE: return melee_kind_from_name(f);
    case SM_GAME_BRAWL:
        // the Pokemon Trainer's pick plays Squirtle first, the other two as forms (fsession.c: the Trainer isn't a body)
        if (!strcmp(f, "poketrainer")) f = "pokezenigame";
        for (s32 k = 0; k < BRAWL_NFIGHTERS; k++)
            if (!strcmp(kBrawlFighters[k].name, f)) return kBrawlFighters[k].kind;
        return -1;
    case SM_GAME_SSB64:
        for (s32 k = 0; k < SM_ARRAY_COUNT(kSSB64Chars); k++)
            if (!strcmp(kSSB64Chars[k].name, f)) return k;
        return -1;
    case SM_GAME_SM4SH:
        for (s32 k = 0; k < SM4SH_NKINDS_V117; k++)
            if (!strcmp(kSm4shKindNamesV117[k], f)) return k;
        return -1;
    case SM_GAME_ULTIMATE:
        for (s32 k = 0; k < ULT_NKINDS; k++)
            if (!strcmp(kUltKindNames[k], f)) return k;
        return -1;
    default: return -1;
    }
}

static const char *const kSSB64GrNames[] = { "castle", "sector", "jungle", "zebes", "hyrule", "yoster", "pupupu", "yamabuki", "inishie" };

static s32 stage_of(s32 game, const char *name)
{
    switch (game) {
    case SM_GAME_SSB64:
        for (s32 i = 0; i < SM_ARRAY_COUNT(kSSB64GrNames); i++)
            if (!strcmp(kSSB64GrNames[i], name)) return SSB64_GR_CASTLE + i;
        return -1;
    case SM_GAME_MELEE:
        for (s32 i = 0; i < MATCH_MELEE_STAGES; i++)
            if (!strcmp(match_melee_stage(i), name)) return i;
        return -1;
    case SM_GAME_BRAWL:
        for (s32 i = 0; i < MATCH_BRAWL_STAGES; i++)
            if (!strcmp(match_brawl_stage(i), name)) return i;
        return -1;
    case SM_GAME_SM4SH:
        for (s32 i = 0; i < MATCH_SM4SH_STAGES; i++)
            if (!strcmp(match_sm4sh_stage(i), name)) return i;
        return -1;
    case SM_GAME_ULTIMATE:
        for (s32 i = 0; i < MATCH_ULT_STAGES; i++)
            if (!strcmp(match_ult_stage(i), name)) return i;
        return -1;
    default: return -1;
    }
}

static const char *stage_name(s32 game, s32 i)
{
    switch (game) {
    case SM_GAME_SSB64: return i >= 0 && i < SM_ARRAY_COUNT(kSSB64GrNames) ? kSSB64GrNames[i] : NULL;
    case SM_GAME_MELEE: return match_melee_stage(i);
    case SM_GAME_BRAWL: return match_brawl_stage(i);
    case SM_GAME_SM4SH: return match_sm4sh_stage(i);
    case SM_GAME_ULTIMATE: return match_ult_stage(i);
    default: return NULL;
    }
}

static u32 mgame_of(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return MGAME_SSB64;
    case SM_GAME_MELEE: return MGAME_MELEE;
    case SM_GAME_BRAWL: return MGAME_BRAWL;
    case SM_GAME_SM4SH: return MGAME_SM4SH;
    default: return MGAME_ULTIMATE;
    }
}

static const GameModule *module_of(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return &kSSB64Game;
    case SM_GAME_MELEE: return &kMeleeGame;
    case SM_GAME_BRAWL: return &kBrawlGame;
    case SM_GAME_SM4SH: return &kSm4shGame;
    case SM_GAME_ULTIMATE: return &kUltGame;
    default: return NULL;
    }
}

static bool build_assets(void)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = O.stage_game;
    k.stage = O.stage_idx;
    k.ncycle = O.ncycle;
    for (s32 i = 0; i < O.ncycle; i++) k.cycle_game[i] = O.cycle_game[i], k.cycle_stage[i] = O.cycle_stage[i];
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    if (O.hnh) k.split_stage_game = O.stage2_game, k.split_stage = O.stage2_idx;
    for (s32 q = 0; q < s_np * (O.hnh ? 2 : 1); q++) {
        const s32 p = q % s_np;
        s32 kinds[SM_PLAYER_BODIES], nk = 0;
        kinds[nk++] = q < s_np ? O.kind[p] : O.kind2[p];
        const s32 game = q < s_np ? O.pgame[p] : O.pgame2[p];
        const GameModule *gm = module_of(game);
        SmBodySpec b[SM_PLAYER_BODIES];
        u32 nb = gm && gm->bodies ? gm->bodies(kinds[0], b, SM_PLAYER_BODIES - 1) : 0;
        for (u32 j = 0; j < nb; j++) kinds[nk++] = b[j].kind;
        for (s32 i = 0; i < nk; i++) {
            bool have = false;
            for (s32 j = 0; j < k.nchars; j++) have |= k.games[j] == game && k.kinds[j] == kinds[i];
            if (have || k.nchars >= MATCH_KEY_CHARS) continue;
            k.games[k.nchars] = game;
            k.kinds[k.nchars++] = kinds[i];
        }
    }
    char err[256];
    u64 hash = 0;
    double ms = 0;
    A = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!A) {
        fprintf(stderr, "smfuzz: assets: %s\n", err);
        return false;
    }
    fprintf(stderr, "smfuzz: assets built in %.0f ms\n", ms);
    return true;
}

// --hnh SPEC: "GAME:F+GAME:F,GAME:F+GAME:F[,...]", 2 .. 4 players' pairs (first pick + second); O.game the first's game.
static bool hnh_spec_parse(void)
{
    char buf[256];
    snprintf(buf, sizeof buf, "%s", O.hnh_spec);
    s32 n = 0;
    for (char *sv = NULL, *tk = strtok_r(buf, ",", &sv); tk; tk = strtok_r(NULL, ",", &sv)) {
        char *plus = strchr(tk, '+');
        if (!plus || n >= NPORTS || !strchr(tk, ':') || !strchr(plus + 1, ':')) return false;
        *plus = 0;
        snprintf(O.fighter[n], sizeof O.fighter[n], "%s", tk);
        snprintf(O.fighter2[n], sizeof O.fighter2[n], "%s", plus + 1);
        n++;
    }
    if (n < 2) return false;
    s_np = n;
    char nm[32];
    return split_spec(O.fighter[0], -1, &O.game, nm, sizeof nm);
}

// --hnh-refused GAME:NAME,...: the ones the Half n Half select screen refuses (its own rule, css_hnh_refuse), one a line with why.
static int hnh_refused(const char *list)
{
    char buf[4096];
    snprintf(buf, sizeof buf, "%s", list);
    for (char *sv = NULL, *tk = strtok_r(buf, ",", &sv); tk; tk = strtok_r(NULL, ",", &sv)) {
        s32 g;
        char nm[32];
        if (!split_spec(tk, -1, &g, nm, sizeof nm)) continue;
        const s32 kind = kind_of(g, nm);
        const char *why = kind < 0 ? "NO SUCH FIGHTER" : css_hnh_refuse((s32)mgame_of(g), kind);
        if (why) printf("%s\t%s\n", tk, why);
    }
    return 0;
}

#include "hnh_spawn.inc"
#include "xg_spawn.inc"
#include "xg_ko.inc"

static int usage(void)
{
    fprintf(stderr, "usage: smfuzz " GAMEDATA_USAGE " --game GAME --p FIGHTER [--opp FIGHTER] [--stage NAME] [--seed S] [--seeds N]\n"
                    "              [--opp-mode dummy|cpu|mash|auto] [--passes P] [--max-ticks T] [--record-dir DIR] [--record FILE] [--no-determinism] [--quiet]\n"
                    "              [--interact stage|char|item|all]   (the interaction families; GAME:NAME for another game's fighter or stage)\n"
                    "              [--inject ORACLE]   (a test hook: plants what that oracle looks for)\n"
                    "              [--hnh GAME:F+GAME:F,GAME:F+GAME:F[,...] --stage GAME:NAME --stage2 GAME:NAME]   (Half n Half: 2-4 players' pairs, docs/FUZZ.md §11)\n"
                    "       smfuzz --hnh-refused GAME:NAME,...   (the fighters the Half n Half select screen refuses)\n"
                    "              [--audit] [--no-audit]   (Ultimate: the missing-request audit's tally per seed / its hooks off)\n"
                    "       smfuzz --list-stages GAME\n"
                    "       smfuzz " GAMEDATA_USAGE " --hnh-spawn GAME[,GAME|all] [--ref GAME:STAGE] [--self] [--only GAME:STAGE,..] [--ticks T] [--resp T]\n"
                    "              [--shard I/N] [--expect-clean] [--quiet]   (the Half n Half spawn sweep: docs/FUZZ.md §11)\n"
                    "       smfuzz " GAMEDATA_USAGE " --spawn-sweep PLAN|- [--after T]   (the match-start sweep: docs/FUZZ.md, tools/spawn_sweep.py)\n"
                    "       smfuzz " GAMEDATA_USAGE " --ko-sweep PLAN|-   (the KO sweep: one KO = one stock, docs/FUZZ.md, tools/ko_sweep.py)\n"
                    "       smfuzz " GAMEDATA_USAGE " --replay SCRIPT [--until T] [--shrink ORACLE:STATUS --write OUT]\n");
    return 2;
}

int main(int argc, char **argv)
{
    memset(&O, 0, sizeof O);
    O.game = -1;
    O.seed = 1;
    O.nseeds = 1;
    O.opp_mode = OPP_AUTO;
    O.passes = 1;
    O.max_ticks = 60000;
    O.determinism = true;
    O.fx = true;
    O.until = -1;
    O.trace_from = O.trace_to = -1;
    GameDataPaths gp;
    memset(&gp, 0, sizeof gp);
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--hnh-spawn")) return hnh_spawn_main(argc, argv, &gp);
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--spawn-sweep")) return spawn_sweep_main(argc, argv, &gp);
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--ko-sweep")) return ko_sweep_main(argc, argv, &gp);
    const char *game = NULL;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&gp, argc, argv, &i)) continue;
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--game") && v) game = argv[++i];
        else if (!strcmp(a, "--p") && v) snprintf(O.fighter[0], sizeof O.fighter[0], "%s", argv[++i]);
        else if (!strcmp(a, "--opp") && v) snprintf(O.fighter[1], sizeof O.fighter[1], "%s", argv[++i]);
        else if (!strcmp(a, "--stage") && v) snprintf(O.stage, sizeof O.stage, "%s", argv[++i]);
        else if (!strcmp(a, "--seed") && v) O.seed = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(a, "--seeds") && v) O.nseeds = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(a, "--passes") && v) O.passes = atoi(argv[++i]);
        else if (!strcmp(a, "--max-ticks") && v) O.max_ticks = atol(argv[++i]);
        else if (!strcmp(a, "--record-dir") && v) O.record_dir = argv[++i];
        else if (!strcmp(a, "--record") && v) O.record = argv[++i];
        else if (!strcmp(a, "--no-determinism")) O.determinism = false;
        else if (!strcmp(a, "--no-fx")) O.fx = false;
        else if (!strcmp(a, "--no-probes")) O.no_probes = true;
        else if (!strcmp(a, "--items") && v) O.items = (u8)atoi(argv[++i]);
        else if (!strcmp(a, "--cycle") && v) snprintf(O.cycle_spec, sizeof O.cycle_spec, "%s", argv[++i]);
        else if (!strcmp(a, "--cycle-every") && v) O.cycle_every = (u32)atol(argv[++i]);
        else if (!strcmp(a, "--cycle-defer") && v) O.cycle_defer = (u32)atol(argv[++i]);
        else if (!strcmp(a, "--quiet")) O.quiet = true;
        else if (!strcmp(a, "--inject") && v) O.inject = argv[++i];
        else if (!strcmp(a, "--audit")) O.audit = true;
        else if (!strcmp(a, "--no-audit")) O.no_audit = true;
        else if (!strcmp(a, "--interact") && v) {
            const char *m = argv[++i];
            O.family = -1;
            for (s32 k = 1; k < FAM_COUNT; k++)
                if (!strcmp(m, kFamName[k])) O.family = k;
            if (O.family < 0) return usage();
        }
        else if (!strcmp(a, "--list-stages") && v) {
            s32 g = game_by_name(argv[++i]);
            for (s32 k = 0;; k++) {
                const char *n = stage_name(g, k);
                if (!n) break;
                printf("%s\n", n);
            }
            return 0;
        }
        else if (!strcmp(a, "--hnh") && v) O.hnh = true, snprintf(O.hnh_spec, sizeof O.hnh_spec, "%s", argv[++i]);
        else if (!strcmp(a, "--stage2") && v) snprintf(O.stage2, sizeof O.stage2, "%s", argv[++i]);
        else if (!strcmp(a, "--hnh-refused") && v) return hnh_refused(argv[++i]);
        else if (!strcmp(a, "--replay") && v) O.replay = argv[++i];
        else if (!strcmp(a, "--until") && v) O.until = atol(argv[++i]);
        else if (!strcmp(a, "--trace") && v) {
            const char *tv = argv[++i];
            O.trace_from = atol(tv);
            O.trace_to = strchr(tv, ':') ? atol(strchr(tv, ':') + 1) : O.trace_from + 60;
        }
        else if (!strcmp(a, "--shrink") && v) O.shrink = argv[++i];
        else if (!strcmp(a, "--write") && v) O.write = argv[++i];
        else if (!strcmp(a, "--opp-mode") && v) {
            const char *m = argv[++i];
            O.opp_mode = -1;
            for (s32 k = 0; k <= OPP_TARGET; k++)
                if (!strcmp(m, kOppName[k])) O.opp_mode = k;
            if (O.opp_mode < 0) return usage();
        } else return usage();
    }
#ifdef SIGALRM
    signal(SIGALRM, on_alarm);
#else
    (void)on_alarm;
#endif
#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(undefined_behavior_sanitizer)
#define SMFUZZ_SANITIZED 1
#endif
#endif
#ifndef SMFUZZ_SANITIZED   // (a sanitizer build reports crashes itself, with the stack)
    signal(SIGSEGV, on_crash);
#ifdef SIGBUS
    signal(SIGBUS, on_crash);
#endif
    signal(SIGABRT, on_crash);
    signal(SIGFPE, on_crash);
#else
    (void)on_crash;
#endif
    u32 seed = O.seed;
    s32 opp = O.opp_mode == OPP_AUTO ? OPP_DUMMY : O.opp_mode;
    long end = -1;
    if (O.replay) {
        if (!script_load(O.replay, &R, &seed, &opp, &end)) {
            fprintf(stderr, "smfuzz: can't read %s\n", O.replay);
            return 2;
        }
    } else {
        if (!game && !O.hnh) return usage();
        for (s32 g = 1; g < SM_GAME_COUNT && game; g++)
            if (fuzz_adapter((GameId)g) && !strcmp(fuzz_adapter((GameId)g)->name, game)) O.game = g;
    }
    if (O.hnh && !hnh_spec_parse()) return usage();
    AD = O.game > 0 ? fuzz_adapter((GameId)O.game) : NULL;
    if (!AD || !O.fighter[0][0]) return usage();
    if (!O.fighter[1][0]) snprintf(O.fighter[1], sizeof O.fighter[1], "%s", O.fighter[0]);
    if (!O.stage[0]) snprintf(O.stage, sizeof O.stage, "%s", AD->default_stage);
    // GAME:NAME: a port's fighter or the stage of another game (a mixed match)
    char fname[NPORTS][32], sname[48];
    for (s32 p = 0; p < s_np; p++)
        if (!split_spec(O.fighter[p], O.game, &O.pgame[p], fname[p], sizeof fname[p])) {
            fprintf(stderr, "smfuzz: bad fighter %s\n", O.fighter[p]);
            return 2;
        }
    if (!split_spec(O.stage, O.game, &O.stage_game, sname, sizeof sname)) {
        fprintf(stderr, "smfuzz: bad stage %s\n", O.stage);
        return 2;
    }
    O.game = O.pgame[0];
    AD = fuzz_adapter((GameId)O.game);
    O.cross = O.pgame[1] != O.game || O.stage_game != O.game || O.hnh;
    if (O.hnh) {   // the second picks and the right world's stage
        char n2[32], s2[48];
        if (!O.stage2[0]) snprintf(O.stage2, sizeof O.stage2, "%s", O.stage);
        for (s32 p = 0; p < s_np; p++)
            if (!split_spec(O.fighter2[p], O.game, &O.pgame2[p], n2, sizeof n2) || (O.kind2[p] = kind_of(O.pgame2[p], n2)) < 0) {
                fprintf(stderr, "smfuzz: bad fighter %s\n", O.fighter2[p]);
                return 2;
            }
        if (!split_spec(O.stage2, O.game, &O.stage2_game, s2, sizeof s2) || (O.stage2_idx = stage_of(O.stage2_game, s2)) < 0) {
            fprintf(stderr, "smfuzz: bad stage %s\n", O.stage2);
            return 2;
        }
        if (!strchr(O.stage, ':')) {   // (both stages named with their game in the scripts)
            char b[48];
            snprintf(b, sizeof b, "%s:%s", fuzz_adapter((GameId)O.stage_game)->name, sname);
            snprintf(O.stage, sizeof O.stage, "%s", b);
        }
        O.fx = false;        // (the effects are drawn in one game's units; a split's two stages and four games aren't: §11)
        O.no_audit = true;   // (Ultimate's missing-request audit has its own runs)
    }
    if (O.cross)   // (both ports named with their game in the reports and scripts)
        for (s32 p = 0; p < s_np; p++)
            if (!strchr(O.fighter[p], ':')) {
                char b[32];
                snprintf(b, sizeof b, "%s:%s", fuzz_adapter((GameId)O.pgame[p])->name, fname[p]);
                snprintf(O.fighter[p], sizeof O.fighter[p], "%s", b);
            }
    for (s32 p = 0; p < s_np; p++)
        if ((O.kind[p] = kind_of(O.pgame[p], fname[p])) < 0) {
            fprintf(stderr, "smfuzz: no %s fighter %s\n", fuzz_adapter((GameId)O.pgame[p])->name, fname[p]);
            return 2;
        }
    if ((O.stage_idx = stage_of(O.stage_game, sname)) < 0) {
        fprintf(stderr, "smfuzz: no %s stage %s\n", fuzz_adapter((GameId)O.stage_game)->name, sname);
        return 2;
    }
    if (O.cycle_spec[0]) {   // --cycle GAME:STAGE,GAME:STAGE (the stages after the match's own)
        char buf[256];
        snprintf(buf, sizeof buf, "%s", O.cycle_spec);
        O.ncycle = 0;
        for (char *tk = strtok(buf, ","); tk; tk = strtok(NULL, ",")) {
            char nm[48];
            s32 cg;
            if (O.ncycle >= 7 || !split_spec(tk, O.game, &cg, nm, sizeof nm) || (O.cycle_stage[O.ncycle] = stage_of(cg, nm)) < 0) {
                fprintf(stderr, "smfuzz: bad cycle stage %s\n", tk);
                return 2;
            }
            O.cycle_game[O.ncycle++] = cg;
        }
        if (!O.cycle_every) O.cycle_every = 600;
        O.cross = true;   // (the stage is another game's half the time: every check reads each body in its own game's view)
    }
    u32 want = 1u << mgame_of(O.stage_game);
    for (s32 i = 0; i < O.ncycle; i++) want |= 1u << mgame_of(O.cycle_game[i]);
    for (s32 p = 0; p < s_np; p++) want |= 1u << mgame_of(O.pgame[p]);
    if (O.hnh) {
        want |= 1u << mgame_of(O.stage2_game);
        for (s32 p = 0; p < s_np; p++) want |= 1u << mgame_of(O.pgame2[p]);
    }
    if ((gamedata_open(&gp, want) & want) != want) {
        fprintf(stderr, "smfuzz: SKIP (no game data for %s)\n", O.cross ? "one of the games" : AD->name);
        return 77;
    }
    s_ix = O.family || O.cross;
    if (!build_assets()) return 1;
    s_snap = malloc(SIM_STATE_MAX);
    s_snap2 = malloc(SIM_STATE_MAX);
    if (O.replay) {
        s_seed = seed;
        s_opp = opp;
        if (O.shrink) {
            s_want = O.shrink;
            return shrink(&R, end);
        }
        long n = replay(&R, O.until >= 0 ? O.until : end);
        summary(n, 0.0, -1);
        return 0;
    }
    int rc = 0;
    for (u32 k = 0; k < O.nseeds; k++) rc |= fuzz_seed(O.seed + k);
    return rc;
}
