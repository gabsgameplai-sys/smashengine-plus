// frontend_ssb64rules — SSB64's side of the mechanic rules (research/rules/knobs.md) moved by a param pack. SKIPs without the ROM.
//
//   frontend_ssb64rules [--rom PATH]
//
//   1. the default is SSB64's own: a short-hopped neutral air with and without Z presses, played with no pack and with a pack that sets
//      every rule to its sentinel, gives the same World bytes;
//   2. SSB64's Z-cancel (a Z press in the aerial's last 10 frames: a plain landing, not LandingAir) shortens the landing;
//      rule.lcancel.window 0 takes it away; rule.landing.lag_mul 2 plays LandingAir twice as long;
//   3. part 2 (each scenario's World bytes also unchanged at the sentinels): rule.ledge.regrab_frames replaces the 30-frame lockout a
//      drop from the ledge starts; rule.shield.stun_mode 1 / 2 give Mario's forward smash on Fox's shield Brawl's / Melee's shieldstun.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "ssb64_game.h"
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
static f32 s_low = 250.0F;   // (the height below which the aerial starts)

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

typedef struct Out {
    u64 sum;
    s32 land;    // ticks in LandingAirN
    bool seen;
    bool zc;     // it was a plain landing (a Z-cancel)
    // part 2
    bool caught;     // (SC_LEDGE) Fox caught the ledge
    s32 regrab;      // his regrab lockout on the first tick after he let go
    s32 setoff;      // (SC_SHIELD) ticks in the first GuardSetOff
} Out;

enum { SC_AERIAL, SC_LEDGE, SC_SHIELD, SC_N };

// Fox short-hops, a neutral air at once, L tapped every other tick while it lasts when `press`; the landing's length.
// SC_LEDGE: Fox runs off the stage, is put back over the edge facing it and catches the ledge, then drops (stick down);
// SC_SHIELD: Fox shields, Mario walks up and forward-smashes the shield.
static Out run_scn(PackStore *packs, u64 hash, bool press, s32 scn)
{
    Out o;
    memset(&o, 0, sizeof o);
    o.regrab = -1;
    s_content.pack_hash = hash;
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    FSessionAssets fa = { get_assets, &s_cache };
    memset(&s_run, 0, sizeof s_run);
    fsession_init(&s_run, &s_content, fa, 99);
    fsession_set_packs(&s_run, packs);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 777;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_SSB64, 0);
    if (scn == SC_LEDGE)   // (Dream Land: plain ledges over open air)
        for (s32 i = 0; i < s_content.nstages; i++)
            if (s_content.stages[i].game == MGAME_SSB64 && (strstr(s_content.stages[i].label, "ream") || strstr(s_content.stages[i].label, "REAM"))) d.stage = (s16)i;
    d.stage_game = MGAME_SSB64;
    d.pack = hash;
    s32 kinds[2] = { -1, -1 };
    for (s32 r = 0; r < s_content.nroster; r++) {
        if (s_content.roster[r].game != MGAME_SSB64) continue;
        if (!strcmp(s_content.roster[r].label, "FOX")) kinds[0] = s_content.roster[r].kind;
        if (!strcmp(s_content.roster[r].label, "MARIO")) kinds[1] = s_content.roster[r].kind;
    }
    for (s32 p = 0; p < 2; p++) {
        s32 ro = session_roster_find(&s_content, MGAME_SSB64, kinds[p]);
        d.slot[p].active = ro >= 0;
        d.slot[p].game = MGAME_SSB64;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].kind = (s16)kinds[p];
    }
    fsession_start_loading(&s_run, &d);
    s32 mt = -1;
    bool attacked = false, done = false, moved = false, dropped = false, sdone = false;
    s32 stop_t = -1;
    f32 prev_y = 1.0e9F;
    const f32 low = s_low;
    f32 ground = 0.0F;
    for (int guard = 0; guard < 2000 && mt < (scn == SC_AERIAL ? 160 : 300); guard++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (s_run.st.phase == SESSION_MATCH) {
            mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
            const Entity *fx = &s_run.sim.world.entities[0], *mo = &s_run.sim.world.entities[1];
            const s32 st = fx->sm.id;
            if (scn == SC_LEDGE) {
                // (Fox starts at Dream Land's centre facing Mario, to the left (scVSBattleGetStartPlayerLR): he runs off the left edge)
                if (!moved) in[0].sx = -127;
                if (!moved && mt > 40 && fx->situation == SM_AIR) {   // (SSB64's units are about ten times Brawl's)
                    Entity *f = &s_run.sim.world.entities[0];
                    f->posture.pos.x += 60.0F;
                    f->posture.pos.y += 60.0F;
                    f->posture.facing = 1;
                    f->kin.ch[KIN_SELF].x = f->kin.ch[KIN_SELF].y = 0.0F;
                    moved = true;
                }
                if (st == SSB64_ST_CLIFFWAIT) o.caught = true;
                if (o.caught && st == SSB64_ST_CLIFFWAIT && !dropped) in[0].sy = -127;
                if (o.caught && st != SSB64_ST_CLIFFWAIT && st != SSB64_ST_CLIFFCATCH && !dropped)
                    dropped = true, o.regrab = ssb64_ext((Entity *)fx)->cliffcatch_wait;
                goto step;
            }
            if (scn == SC_SHIELD) {
                const f32 dx = fx->posture.pos.x - mo->posture.pos.x, adx = dx < 0.0F ? -dx : dx;
                if (mt >= 30) in[0].buttons = PAD_L;   // (the shield in both of SSB64's layouts)
                if (adx > 300.0F && !attacked && stop_t < 0) in[1].sx = dx > 0.0F ? 80 : -80;
                else if (!attacked && mt > 40 && stop_t < 0) stop_t = mt;
                else if (!attacked && stop_t >= 0 && mt == stop_t + 6) in[1].sx = dx > 0.0F ? 127 : -127, in[1].buttons = PAD_A, attacked = true;   // a smash
                if (st == SSB64_ST_GUARDSETOFF && !sdone) o.setoff++;
                else if (o.setoff > 0) sdone = true;
                goto step;
            }
            if (mt == 30) in[0].buttons = PAD_X, ground = fx->posture.pos.y;
            // a neutral air on the way down, low enough that it is still out when Fox lands (the landing flag set)
            const bool falling = fx->posture.pos.y < prev_y;
            prev_y = fx->posture.pos.y;
            if ((st == SSB64_ST_JUMPF || st == SSB64_ST_JUMPB || st == SSB64_ST_FALL) && falling && fx->posture.pos.y < ground + low && !attacked)
                in[0].buttons = PAD_A, attacked = true;
            if (press && st == SSB64_ST_ATTACKAIRN && mt % 2 == 0) in[0].buttons |= PAD_L;   // (the N64 Z in both layouts)
            // the landing: LandingAirN, or (a Z-cancel) the plain LandingLight / LandingHeavy
            const bool plain = st == SSB64_ST_LANDINGLIGHT || st == SSB64_ST_LANDINGHEAVY;
            if (((st >= SSB64_ST_LANDINGAIRN && st <= SSB64_ST_LANDINGAIRNULL) || plain) && attacked && !done) o.seen = true, o.land++, o.zc = plain;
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
    snprintf(text, sizeof text, "version = 1\nname = \"%s\"\ngame = \"ssb64\"\n[values]\n%s", id, values);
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
    u32 games = gamedata_open(&paths, 1u << MGAME_SSB64);
    if (!(games & (1u << MGAME_SSB64))) {
        printf("SKIP: no SSB64 ROM\nok\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    snprintf(s_user, sizeof s_user, "/tmp/sm_ssb64rules_%d", (int)getpid());
    sm_cache_mkdirs(s_user);

    printf("the default is SSB64's own\n");
    char vals[2000] = "";
    for (u32 sym = 1; sym < SM_P_COUNT; sym++)
        if (sm_param_is_rule(sym)) {
            char line[120];
            snprintf(line, sizeof line, "\"%s@ssb64\" = %g\n", kSmParams[sym].name, (double)kSmParams[sym].def);
            strncat(vals, line, sizeof vals - strlen(vals) - 1);
        }
    PackStore *ps = NULL;
    u64 h = make_pack("sentinels", vals, &ps);
    Out lc = run(NULL, 0, true), full = run(NULL, 0, false);
    check(h && run(ps, h, true).sum == lc.sum && run(ps, h, false).sum == full.sum, "every rule at its sentinel: the same World bytes");
    check(run_scn(NULL, 0, false, SC_LEDGE).sum == run_scn(ps, h, false, SC_LEDGE).sum, "a ledge catch and drop: the same World bytes");
    check(run_scn(NULL, 0, false, SC_SHIELD).sum == run_scn(ps, h, false, SC_SHIELD).sum, "a shield hit: the same World bytes");
    packstore_free(ps);

    printf("Z-cancel and landing lag\n");
    printf("  (landing: %d ticks%s; with Z: %d ticks%s)\n", full.land, full.zc ? " plain" : "", lc.land, lc.zc ? " plain" : "");
    check(full.seen && lc.seen && !full.zc && lc.zc && lc.land < full.land, "SSB64's own Z-cancel: a plain, shorter landing");
    h = make_pack("nozc", "\"rule.lcancel.window@ssb64\" = 0\n", &ps);
    Out off = run(ps, h, true);
    packstore_free(ps);
    check(!off.zc && off.land == full.land, "rule.lcancel.window 0: the press changes nothing");
    h = make_pack("lagmul", "\"rule.landing.lag_mul@ssb64\" = 2\n", &ps);
    Out dbl = run(ps, h, false);
    packstore_free(ps);
    printf("  (window 0: %d, landing x2: %d)\n", off.land, dbl.land);
    check(dbl.land >= 2 * full.land - 2 && dbl.land <= 2 * full.land + 2, "rule.landing.lag_mul 2 doubles LandingAir");

    printf("ledge\n");
    Out l0 = run_scn(NULL, 0, false, SC_LEDGE);
    h = make_pack("regrab", "\"rule.ledge.regrab_frames@ssb64\" = 45\n", &ps);
    Out l1 = run_scn(ps, h, false, SC_LEDGE);
    packstore_free(ps);
    printf("  (the regrab lockout after the drop: SSB64 %d, rule 45: %d)\n", l0.regrab, l1.regrab);
    check(l0.caught && l1.caught, "Fox catches the ledge in both");
    check(l0.regrab >= 28 && l0.regrab <= 30 && l1.regrab >= 43 && l1.regrab <= 45, "rule.ledge.regrab_frames 45 replaces SSB64's 30");

    printf("shieldstun\n");
    Out g0 = run_scn(NULL, 0, false, SC_SHIELD);
    h = make_pack("stunb", "\"rule.shield.stun_mode@ssb64\" = 1\n", &ps);
    Out g1 = run_scn(ps, h, false, SC_SHIELD);
    packstore_free(ps);
    h = make_pack("stunm", "\"rule.shield.stun_mode@ssb64\" = 2\n", &ps);
    Out g2 = run_scn(ps, h, false, SC_SHIELD);
    packstore_free(ps);
    printf("  (GuardSetOff: SSB64 %d ticks, Brawl's formula %d, Melee's %d)\n", g0.setoff, g1.setoff, g2.setoff);
    check(g0.setoff > 0 && g1.setoff > 0 && g2.setoff > 0, "Mario's forward smash hits Fox's shield in every run");
    check(g1.setoff < g0.setoff && g2.setoff < g0.setoff && g1.setoff != g2.setoff, "rule.shield.stun_mode 1 / 2: Brawl's / Melee's (shorter) shieldstun");


    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", s_user);
    if (system(cmd) != 0) printf("  (could not remove %s)\n", s_user);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
