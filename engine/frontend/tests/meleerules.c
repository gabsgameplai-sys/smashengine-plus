// frontend_meleerules — Melee's side of the mechanic rules (research/rules/knobs.md) moved by a param pack. SKIPs without the Melee disc.
//
//   frontend_meleerules [--melee-iso PATH]
//
//   1. the default is Melee's own: a short-hopped neutral air with and without L presses, played with no pack and with a pack that sets
//      every rule to its sentinel, gives the same World bytes;
//   2. Melee's L-cancel halves the landing lag; rule.lcancel.window 0 takes it away (Brawl's rule); rule.lcancel.lag_mul sets the
//      factor; rule.landing.lag_mul scales the lag;
//   3. part 2 (each scenario's World bytes also unchanged at the sentinels): the meteor cancel's arming (rule.meteor_cancel.angle_min /
//      _max take in a hit Melee's 260..280 leaves out, rule.meteor_cancel.start sets its delay); rule.trip.chance 1 trips a dash;
//      rule.airdodge.mode 1 makes the wavedash an air dodge in place (no special landing, no slide); rule.shield.stun_mode 1 gives
//      Brawl's (shorter) shieldstun to Falco's forward smash.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "melee_game.h"
#include "packlib.h"
#include "sm_cache.h"
#include "sm_pack.h"
#include "sm_param.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run;
static char s_user[256];

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

typedef struct Out {
    u64 sum;
    s32 land;    // ticks in LandingAirN
    bool seen;
    bool caught; // (the ledge scenario) Fox caught the ledge
    s32 intangible;   // his intangible frames on the catch
    // part 2
    bool hit;          // Fox was hit (a damage state)
    s32 kb_angle;      // the hit's angle
    s32 meteor, delay; // mv.co.damage.x1A / x1B on his first damage tick
    bool tripped;      // a down bound out of the dash
    bool lfs;          // LandingFallSpecial after the air dodge
    bool dodged;
    f32 slide;         // x moved from the dodge to 40 ticks after it
    s32 setoff;        // ticks in the first GuardSetOff
} Out;

enum { SC_AERIAL, SC_LEDGE, SC_HIT, SC_TRIP, SC_DODGE, SC_SHIELD, SC_N };

// Fox short-hops, a neutral air at once, L tapped every other tick while it lasts when `press`; the landing's length. The other
// scenarios: SC_LEDGE Fox falls onto the ledge; SC_HIT Falco walks up to Fox and down-tilts him; SC_TRIP Fox dashes; SC_DODGE Fox
// jumps and air dodges down and forward at once (a wavedash); SC_SHIELD Fox shields Falco's forward smash.
static Out run_scn(PackStore *packs, u64 hash, bool press, s32 scn)
{
    const bool ledge = scn == SC_LEDGE;
    Out o;
    memset(&o, 0, sizeof o);
    s_content.pack_hash = hash;
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    FSessionAssets fa = { get_assets, &s_cache };
    memset(&s_run, 0, sizeof s_run);
    fsession_init(&s_run, &s_content, fa, 99);
    fsession_set_packs(&s_run, packs);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 777;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_MELEE, 0);
    d.stage_game = MGAME_MELEE;
    d.pack = hash;
    const s32 kinds[2] = { melee_kind_from_name("fox"), melee_kind_from_name("falco") };
    for (s32 p = 0; p < 2; p++) {
        s32 ro = session_roster_find(&s_content, MGAME_MELEE, kinds[p]);
        d.slot[p].active = ro >= 0;
        d.slot[p].game = MGAME_MELEE;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].kind = (s16)kinds[p];
    }
    fsession_start_loading(&s_run, &d);
    s32 mt = -1, dodge_t = -1, prev = -1;
    f32 dodge_x = 0.0F;
    bool attacked = false, done = false, moved = false, hurt = false, sdone = false;
    for (int guard = 0; guard < 2000 && mt < (scn == SC_SHIELD || scn == SC_HIT ? 260 : 160); guard++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (s_run.st.phase == SESSION_MATCH) {
            mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
            const Entity *fx = &s_run.sim.world.entities[0], *fc = &s_run.sim.world.entities[1];
            const s32 st = fx->sm.id;
            const bool entered = st != prev;
            prev = st;
            if (scn >= SC_HIT) {
                const f32 dx = fx->posture.pos.x - fc->posture.pos.x, adx = dx < 0.0F ? -dx : dx;
                if (scn == SC_HIT || scn == SC_SHIELD) {   // Falco walks up to Fox, then the attack once
                    if (adx > (scn == SC_HIT ? 12.0F : 16.0F) && !attacked) in[1].sx = dx > 0.0F ? 80 : -80;
                    else if (!attacked && mt > 40) {
                        if (scn == SC_HIT) in[1].sy = -60, in[1].buttons = PAD_A;   // a down tilt
                        else in[1].cx = dx > 0.0F ? 127 : -127;                       // a forward smash
                        attacked = true;
                    }
                    if (scn == SC_SHIELD && mt >= 30) in[0].buttons = PAD_L;
                }
                if (scn == SC_HIT && st >= MS_DAMAGEHI1 && st <= MS_DAMAGEFLYROLL && !hurt) {
                    hurt = o.hit = true;
                    o.kb_angle = melee_cext(fx)->h.kb_angle;
                    o.meteor = fx->sm.vars[0x1A], o.delay = fx->sm.vars[0x1B];
                }
                if (scn == SC_TRIP) {
                    if (mt >= 30 && mt < 34) in[0].sx = 127;
                    if (st == MS_DOWNBOUNDD || st == MS_DOWNBOUNDU) o.tripped = true;
                }
                if (scn == SC_DODGE) {
                    if (mt >= 30 && mt < 34) in[0].buttons = PAD_X;
                    if ((st == MS_JUMPF || st == MS_JUMPB) && dodge_t < 0)
                        in[0].buttons = PAD_L, in[0].sx = 127, in[0].sy = -127, dodge_t = mt, dodge_x = fx->posture.pos.x;
                    if (st == MS_ESCAPEAIR) o.dodged = true;
                    if (st == MS_LANDINGFALLSPECIAL) o.lfs = true;
                    if (dodge_t >= 0 && mt == dodge_t + 40) o.slide = fx->posture.pos.x - dodge_x;
                }
                if (scn == SC_SHIELD) {
                    if (st == MS_GUARDSETOFF && !sdone) o.setoff++;
                    else if (o.setoff > 0) sdone = true;
                }
                (void)entered;
                goto step;
            }
            if (ledge) {   // run right off the stage; on the first airborne tick put Fox back over the edge facing it: he falls onto the ledge
                if (!moved) in[0].sx = 127;
                if (!moved && mt > 40 && fx->situation == SM_AIR) {
                    Entity *f = &s_run.sim.world.entities[0];
                    f->posture.pos.y += 4.0F;
                    f->posture.facing = -1;
                    moved = true;
                }
                if (st == MS_CLIFFWAIT && !o.caught) o.caught = true, o.intangible = fx->hit.body.intangible;
                goto step;
            }
            if (mt == 30) in[0].buttons = PAD_X;
            if ((st == MS_JUMPF || st == MS_JUMPB) && !attacked) in[0].buttons = PAD_A, attacked = true;
            if (press && st == MS_ATTACKAIRN && mt % 2 == 0) in[0].buttons |= PAD_L;
            if (st == MS_LANDINGAIRN && !done) o.seen = true, o.land++;
            else if (o.land > 0) done = true;
        }
    step:;
        MatchKey k;
        if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
        fsession_step(&s_run, in);
        if (s_run.st.phase == SESSION_MATCH) mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
    }
    o.sum = sim_checksum(&s_run.sim);
    return o;
}

static Out run(PackStore *packs, u64 hash, bool press) { return run_scn(packs, hash, press, SC_AERIAL); }

static u64 make_pack(const char *id, const char *values, PackStore **store)
{
    char path[400], text[2400];
    snprintf(text, sizeof text, "version = 1\nname = \"%s\"\ngame = \"melee\"\n[values]\n%s", id, values);
    snprintf(path, sizeof path, "%s/%s.toml", s_user, id);
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fputs(text, f);
    fclose(f);
    *store = packstore_new(s_user, NULL, NULL);
    const PackEntry *pe = packlib_find_id(packstore_lib(*store), id);
    return pe ? pe->hash : 0;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_MELEE);
    if (!(games & (1u << MGAME_MELEE))) {
        printf("SKIP: no Melee disc\nok\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    snprintf(s_user, sizeof s_user, "/tmp/sm_meleerules_%d", (int)getpid());
    sm_cache_mkdirs(s_user);

    printf("the default is Melee's own\n");
    char vals[2000] = "";
    for (u32 sym = 1; sym < SM_P_COUNT; sym++)
        if (sm_param_is_rule(sym)) {
            char line[120];
            snprintf(line, sizeof line, "\"%s@melee\" = %g\n", kSmParams[sym].name, (double)kSmParams[sym].def);
            strncat(vals, line, sizeof vals - strlen(vals) - 1);
        }
    PackStore *ps = NULL;
    u64 h = make_pack("sentinels", vals, &ps);
    Out lc = run(NULL, 0, true), full = run(NULL, 0, false);
    check(h && run(ps, h, true).sum == lc.sum && run(ps, h, false).sum == full.sum, "every rule at its sentinel: the same World bytes");
    static const char *names[SC_N] = { "", "a ledge catch", "a hit", "a dash", "a wavedash", "a shield hit" };
    for (s32 scn = SC_LEDGE; scn < SC_N; scn++) {
        char what[120];
        snprintf(what, sizeof what, "%s: the same World bytes", names[scn]);
        check(run_scn(NULL, 0, false, scn).sum == run_scn(ps, h, false, scn).sum, what);
    }
    packstore_free(ps);

    printf("L-cancel and landing lag\n");
    printf("  (LandingAirN: %d ticks, L-cancelled %d)\n", full.land, lc.land);
    check(full.seen && lc.seen && lc.land < full.land && lc.land >= full.land / 2 - 1 && lc.land <= full.land / 2 + 1,
          "Melee's own L-cancel halves the landing lag");
    h = make_pack("nolc", "\"rule.lcancel.window@melee\" = 0\n", &ps);
    Out off = run(ps, h, true);
    packstore_free(ps);
    check(off.land == full.land, "rule.lcancel.window 0 (Brawl's rule): the press changes nothing");
    h = make_pack("third", "\"rule.lcancel.lag_mul@melee\" = 0.25\n", &ps);
    Out q = run(ps, h, true);
    packstore_free(ps);
    check(q.land < lc.land && q.land >= full.land / 4 - 1 && q.land <= full.land / 4 + 1, "rule.lcancel.lag_mul 0.25: a quarter of it");
    h = make_pack("lagmul", "\"rule.landing.lag_mul@melee\" = 2\n", &ps);
    Out dbl = run(ps, h, false);
    packstore_free(ps);
    printf("  (window 0: %d, lag_mul 0.25: %d, landing x2: %d)\n", off.land, q.land, dbl.land);
    check(dbl.land >= 2 * full.land - 2 && dbl.land <= 2 * full.land + 2, "rule.landing.lag_mul 2 doubles it");

    printf("ledge\n");
    Out l0 = run_scn(NULL, 0, false, SC_LEDGE);
    h = make_pack("ledge", "\"rule.ledge.intangible_frames@melee\" = 5\n\"rule.ledge.regrab_frames@melee\" = 40\n", &ps);
    Out l1 = run_scn(ps, h, false, SC_LEDGE);
    packstore_free(ps);
    printf("  (intangible frames on the catch: Melee %d, rule 5: %d)\n", l0.intangible, l1.intangible);
    check(l0.caught && l1.caught, "Fox catches the ledge in both");
    check(l0.intangible > 5 && l1.intangible >= 4 && l1.intangible <= 5, "rule.ledge.intangible_frames 5 replaces Melee's");

    printf("meteor cancel's arming\n");
    Out m0 = run_scn(NULL, 0, false, SC_HIT);
    h = make_pack("meteor", "\"rule.meteor_cancel.angle_min@melee\" = 0\n\"rule.meteor_cancel.angle_max@melee\" = 360\n"
                            "\"rule.meteor_cancel.start@melee\" = 16\n\"rule.meteor_cancel.lockout@melee\" = 0\n", &ps);
    Out m1 = run_scn(ps, h, false, SC_HIT);
    packstore_free(ps);
    printf("  (the down tilt's angle %d: Melee armed %d / delay %d, rules 0..360 and 16: armed %d / delay %d)\n", m0.kb_angle, m0.meteor, m0.delay,
           m1.meteor, m1.delay);
    check(m0.hit && m1.hit && m0.kb_angle != 361 && (m0.kb_angle < 260 || m0.kb_angle > 280), "Falco's down tilt hits Fox at an angle Melee's range leaves out");
    check(m0.meteor == 0 && m1.meteor == 1 && m1.delay == 16, "rule.meteor_cancel.angle_min / _max take it in; rule.meteor_cancel.start sets the delay");

    printf("tripping\n");
    Out t0 = run_scn(NULL, 0, false, SC_TRIP);
    h = make_pack("trip", "\"rule.trip.chance@melee\" = 1\n", &ps);
    Out t1 = run_scn(ps, h, false, SC_TRIP);
    packstore_free(ps);
    check(!t0.tripped && t1.tripped, "rule.trip.chance 1: the dash trips (Melee's own: never)");

    printf("air dodge\n");
    Out d0 = run_scn(NULL, 0, false, SC_DODGE);
    h = make_pack("dodge", "\"rule.airdodge.mode@melee\" = 1\n", &ps);
    Out d1 = run_scn(ps, h, false, SC_DODGE);
    packstore_free(ps);
    printf("  (x moved in 40 ticks: Melee %.2f, Brawl-style %.2f)\n", (double)d0.slide, (double)d1.slide);
    check(d0.dodged && d1.dodged && d0.lfs && !d1.lfs, "rule.airdodge.mode 1: no special landing");
    check(d1.slide < d0.slide * 0.5F, "and no wavedash slide");

    printf("shieldstun\n");
    Out g0 = run_scn(NULL, 0, false, SC_SHIELD);
    h = make_pack("stun", "\"rule.shield.stun_mode@melee\" = 1\n", &ps);
    Out g1 = run_scn(ps, h, false, SC_SHIELD);
    packstore_free(ps);
    printf("  (GuardSetOff: Melee %d ticks, Brawl's formula %d)\n", g0.setoff, g1.setoff);
    check(g0.setoff > 0 && g1.setoff > 0 && g1.setoff < g0.setoff, "rule.shield.stun_mode 1: Brawl's shorter shieldstun");


    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", s_user);
    if (system(cmd) != 0) printf("  (could not remove %s)\n", s_user);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
