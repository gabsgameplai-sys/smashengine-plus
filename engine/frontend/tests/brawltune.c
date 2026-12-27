// frontend_brawltune — Brawl's parameters tuned through lab mode and a param pack (engine/games/brawl/brawl_tune.c). Part 1 needs no game
// data; part 2 SKIPs without the Brawl files (a match through the frontend session, Fox walking, then jabbing Marth).
//
//   frontend_brawltune [--brawl-iso DIR]
//
//   1. the key spaces: what a commit accepts (an IC float or int by its number, a hitbox argument), what it clamps and what it refuses
//      (a state or a table that is not tunable, NaN, a slot past the last), every name round-trips, and a pack names the values and
//      writes back to the same text;
//   2. baseline: the recorder lists the reads; nothing committed reads as shipped;
//   3. an edit committed in play (fsession_apply_commits, the call a room's commit ends in): Fox's run_initial_velocity doubled, the read
//      changes on the tick of the commit, he walks farther, the data is unchanged; another fighter's read is not;
//   4. a pack with the same value gives exactly the same match; an edit over a pack wins;
//   5. a common parameter (an owner of SM_PARAM_COMMON) and one of Fox's specials' constants are read tuned;
//   6. a rollback to before the commit, resimulated with the commit replayed, gives the same bytes;
//   7. Fox's first jab: the damage argument of its hitbox command, committed higher, Marth takes more; a pack gives the same match; the
//      same edit for another event leaves it alone; a rollback replaying the commit gives the same bytes.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bot.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "fsession.h"
#include "gamedata.h"
#include "labctl.h"
#include "packlib.h"
#include "sm_cache.h"
#include "sm_pack.h"
#include "sm_param.h"

#define TICKS 90
#define JAB_TICKS 330
#define COMMIT_AT 5

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

// --- 1. the key spaces (no game data) ---------------------------------------------------------------------------------------------

static bool name_roundtrips(u32 space, u32 index)
{
    const SmParamKeySpace *ks = sm_param_keyspace(space);
    char nm[96];
    u32 back = ~0u;
    return ks && ks->name(index, nm, sizeof nm) && ks->index(nm, &back) && back == index;
}

static void key_spaces(void)
{
    brawl_tune_register();
    printf("the key spaces\n");
    check(sm_param_keyspace(SM_PK_BRAWL_IC_F) && sm_param_keyspace(SM_PK_BRAWL_IC_I) && sm_param_keyspace(SM_PK_BRAWL_MOVE), "all three are registered");
    f32 v = 2.5F;
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_F, 3013), &v) == SM_PC_OK && v == 2.5F, "an attribute float (3013) is accepted as it is");
    v = 1.0e9F;
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_F, 3013), &v) == SM_PC_OK && v == 100000.0F, "a float is clamped into the floor");
    v = 0.4F;
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_F, 2002), &v) == SM_PC_OK && sm_param_validate(SM_PK(SM_PK_BRAWL_IC_F, 3117), &v) == SM_PC_OK &&
              sm_param_validate(SM_PK(SM_PK_BRAWL_IC_F, 4010), &v) == SM_PC_OK,
          "a common parameter and a special's constant are accepted");
    v = 3.6F;
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_I, 23002), &v) == SM_PC_OK && v == 4.0F, "an int is rounded to a whole number");
    v = -3.6F;
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_I, 24001), &v) == SM_PC_OK && v == -4.0F, "... also below zero");
    v = 1.0F;
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_F, 3000), &v) == SM_PC_BAD_SYM, "IC 3000 (not an attribute) is refused");
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_F, 1004), &v) == SM_PC_BAD_SYM, "a variable (1004: the move's speed) is refused");
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_F, 20001), &v) == SM_PC_BAD_SYM, "state (20001) is refused");
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_F, 3499), &v) == SM_PC_BAD_SYM && sm_param_validate(SM_PK(SM_PK_BRAWL_IC_F, 4296), &v) == SM_PC_BAD_SYM,
          "past the last common / special float is refused");
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_I, 23014), &v) == SM_PC_BAD_SYM && sm_param_validate(SM_PK(SM_PK_BRAWL_IC_I, 23026), &v) == SM_PC_BAD_SYM,
          "the node index (23014) and the throw flags (23026) are refused");
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_I, 23180), &v) == SM_PC_BAD_SYM, "a character constant (23180) is refused");
    v = NAN;
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_F, 3013), &v) == SM_PC_BAD_VALUE, "NaN is refused");
    v = INFINITY;
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_IC_I, 23002), &v) == SM_PC_BAD_VALUE, "infinity is refused");
    // a hitbox argument: index = slot << 4 | argument
    v = 1.0F;
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_MOVE, (0x1C40u >> 3) << 4 | 0), &v) == SM_PC_OK, "a hitbox damage is accepted");
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_MOVE, (0x1C40u >> 3) << 4 | 14), &v) == SM_PC_BAD_SYM, "an argument past the last is refused");
    v = 5000.0F;
    sm_param_validate(SM_PK(SM_PK_BRAWL_MOVE, 7u << 4 | 0), &v);
    check(v == 1023.0F, "a damage is clamped to 1023");
    v = 0.123456F;
    check(sm_param_validate(SM_PK(SM_PK_BRAWL_MOVE, 7u << 4 | 6), &v) == SM_PC_OK && v == 0.123456F, "a size keeps its fraction (it is a scalar)");
    v = 1.7F;
    sm_param_validate(SM_PK(SM_PK_BRAWL_MOVE, 7u << 4 | 3), &v);
    check(v == 2.0F, "a knockback growth is whole");
    bool rt = true;
    for (u32 ic = 3001; ic < 3117; ic++) rt &= name_roundtrips(SM_PK_BRAWL_IC_F, ic);
    for (u32 ic = 2002; ic < 2042; ic++) rt &= name_roundtrips(SM_PK_BRAWL_IC_F, ic);
    for (u32 ic = 3117; ic < 3117 + 382; ic++) rt &= name_roundtrips(SM_PK_BRAWL_IC_F, ic);
    for (u32 ic = 4000; ic < 4296; ic++) rt &= name_roundtrips(SM_PK_BRAWL_IC_F, ic);
    for (u32 ic = 23001; ic < 23030; ic++)
        if (ic != 23014 && ic != 23026) rt &= name_roundtrips(SM_PK_BRAWL_IC_I, ic);
    for (u32 ic = 23030; ic < 23171; ic++) rt &= name_roundtrips(SM_PK_BRAWL_IC_I, ic);
    for (u32 ic = 22001; ic < 22006; ic++) rt &= name_roundtrips(SM_PK_BRAWL_IC_I, ic);
    for (u32 ic = 24000; ic < 24080; ic++) rt &= name_roundtrips(SM_PK_BRAWL_IC_I, ic);
    for (u32 t = 0; t < 14; t++) rt &= name_roundtrips(SM_PK_BRAWL_MOVE, (0x1C40u >> 3) << 4 | t) && name_roundtrips(SM_PK_BRAWL_MOVE, 0x7FFFFu << 4 | t);
    check(rt, "every tunable index has a name that reads back as the same index");
    char nm[96];
    sm_param_keyspace(SM_PK_BRAWL_IC_F)->name(3002, nm, sizeof nm);
    printf("  (IC 3002 is named %s)\n", nm);
    check(!strncmp(nm, "brawl.attr.", 11), "an attribute is named by the data's field");
    u32 own = 0;
    check(sm_param_keyspace(SM_PK_BRAWL_IC_F)->owner_index("fox", &own) && own == 6, "the owner 'fox' is ftKind 6");
    check(sm_param_keyspace(SM_PK_BRAWL_IC_F)->owner_index("common", &own) && own == SM_PARAM_COMMON, "the owner 'common'");

    // a pack names the values, keeps them and writes back to the same text
    char text[600];
    char name_a[96];
    sm_param_keyspace(SM_PK_BRAWL_IC_F)->name(3002, name_a, sizeof name_a);
    snprintf(text, sizeof text,
             "version = 1\nname = \"t\"\ngame = \"brawl\"\n[values]\n\"%s@fox\" = 1.5\n\"brawl.ic.f2002@common\" = 0.8\n\"brawl.ic.i24001@fox\" = 7\n"
             "\"brawl.move.1c40.damage@fox\" = 12\n\"brawl.move.20.kb_growth\" = 90\n\"brawl.ic.f3000@fox\" = 1\n",
             name_a);
    SmPack pk;
    char err[160];
    int rc = sm_pack_parse(&pk, text, strlen(text), err, sizeof err);
    check(rc == 0 && pk.n == 5 && pk.skipped == 1, "a pack with the five names parses; the one that is not tunable is skipped");
    f32 f;
    check(sm_pack_find(&pk, SM_PK(SM_PK_BRAWL_IC_F, 3002), 6, &f) && f == 1.5F, "an attribute for fox");
    check(!sm_pack_find(&pk, SM_PK(SM_PK_BRAWL_IC_F, 3002), 7, &f), "... not for another fighter");
    check(sm_pack_find(&pk, SM_PK(SM_PK_BRAWL_IC_F, 2002), SM_PARAM_COMMON, &f) && f == 0.8F, "a common parameter");
    check(sm_pack_find(&pk, SM_PK(SM_PK_BRAWL_IC_I, 24001), 6, &f) && f == 7.0F, "a special's int");
    check(sm_pack_find(&pk, SM_PK(SM_PK_BRAWL_MOVE, (0x1C40u >> 3) << 4 | 0), 6, &f) && f == 12.0F, "a hitbox damage");
    check(sm_pack_find(&pk, SM_PK(SM_PK_BRAWL_MOVE, (0x20u >> 3) << 4 | 3), 33, &f) && f == 90.0F, "a hitbox argument for every owner");
    char out[1200];
    size_t len = sm_pack_write(&pk, out, sizeof out);
    SmPack pk2;
    check(len < sizeof out && sm_pack_parse(&pk2, out, len, err, sizeof err) == 0 && pk2.n == pk.n && sm_pack_hash(&pk2) == sm_pack_hash(&pk),
          "the pack writes back and parses to the same hash");
    sm_pack_free(&pk);
    sm_pack_free(&pk2);
    // the commit table
    ParamState ps;
    memset(&ps, 0, sizeof ps);
    f = 1.0F;
    check(sm_param_commit(&ps, SM_PK(SM_PK_BRAWL_IC_F, 3000), 6, f) == SM_PC_BAD_SYM && ps.n == 0, "a commit for a state is refused and stores nothing");
    f = NAN;
    check(sm_param_commit(&ps, SM_PK(SM_PK_BRAWL_IC_F, 3013), 6, f) == SM_PC_BAD_VALUE && ps.n == 0, "a NaN commit is refused");
    f = 2.0F;
    check(sm_param_commit(&ps, SM_PK(SM_PK_BRAWL_IC_F, 3013), 6, f) == SM_PC_OK && ps.n == 1, "a good commit is stored");
}

// --- 2.. the match ----------------------------------------------------------------------------------------------------------------

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

typedef struct Result {
    f32 fox_x, marth_x, marth_pct;
    f32 read_fox, read_marth, read_common, read_special, read_after_commit;
    s32 read_special_i;
    bool ok;
} Result;

static int s_scn;           // 0: Fox walks right; 1: Fox walks to Marth and jabs
static u32 s_ic;            // the IC number the run reads (and the commit's key, with s_space)
static u32 s_space, s_owner;
static u32 s_key;           // the commit key
static u32 s_fox, s_marth;  // ftKinds

static const Entity *find_kind(const World *w, u32 kind)
{
    for (s32 i = 0; i < w->nentities; i++) {
        u32 k;
        const char *nm;
        if (brawl_tune_fighter(w, &w->entities[i], &k, &nm) && k == kind) return &w->entities[i];
    }
    return NULL;
}

// Play `JAB_TICKS` / `TICKS`. `commit_at` >= 0: commit s_key = value for s_owner on that match tick. `resim_from` >= 0: restore the snapshot of that
// match tick afterwards and replay (the result is the replay's).
static Result run(PackStore *packs, u64 pack_hash, s32 commit_at, f32 value, s32 resim_from)
{
    Result r;
    memset(&r, 0, sizeof r);
    s_content.pack_hash = pack_hash;
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    FSessionAssets fa = { get_assets, &s_cache };
    memset(&s_run, 0, sizeof s_run);
    fsession_init(&s_run, &s_content, fa, 99);
    fsession_set_packs(&s_run, packs);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 778;   // (a seed whose Brawl start draw keeps port 0 on the left: the scenarios are scripted for that side)
    d.stage = (s16)bot_stage_index(&s_content, MGAME_BRAWL, 0);
    d.stage_game = MGAME_BRAWL;
    d.pack = pack_hash;
    const u32 kinds[2] = { s_fox, s_marth };
    for (s32 p = 0; p < 2; p++) {
        s32 ro = session_roster_find(&s_content, MGAME_BRAWL, (s32)kinds[p]);
        d.slot[p].active = ro >= 0;
        d.slot[p].game = MGAME_BRAWL;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].kind = (s16)kinds[p];
    }
    fsession_start_loading(&s_run, &d);
    size_t sz = fsession_state_size();
    u8 *snap = malloc(sz), *mid = malloc(sz);
    s32 mt = -1, t = 0, t_mid = -1;
    static PadFrame ins[3000][SESSION_MAX_PLAYERS];
    memset(ins, 0, sizeof ins);
    static SessionCommit commits[3000];
    static bool has_commit[3000];
    memset(has_commit, 0, sizeof has_commit);
    for (int guard = 0; guard < 2400 && mt < (s_scn == 1 ? JAB_TICKS : TICKS); guard++, t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (s_run.st.phase == SESSION_MATCH) {
            mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
            if (s_scn == 0 && mt >= 10) in[0].sx = 127;
            if (s_scn == 1 && mt >= 60) {   // Fox walks up to Marth, who stands, and jabs every 14 ticks
                const World *w0 = &s_run.sim.world;
                const Entity *fx = find_kind(w0, s_fox), *mr = find_kind(w0, s_marth);
                if (fx && mr) {
                    f32 dx = mr->posture.pos.x - fx->posture.pos.x;
                    if (dx < 0.0F) dx = -dx;
                    if (dx > 14.0F) in[0].sx = (mr->posture.pos.x > fx->posture.pos.x) ? 127 : -127;
                    else if (mt % 14 == 0) in[0].buttons = PAD_A;
                }
            }
            if (mt == commit_at) {
                u32 bits;
                memcpy(&bits, &value, 4);
                commits[mt] = (SessionCommit){ 0, s_key, s_owner, bits };
                has_commit[mt] = true;
                const World *w0 = &s_run.sim.world;
                const Entity *fx = find_kind(w0, s_fox);
                const bool is_int = s_space == SM_PK_BRAWL_IC_I;
                if (fx) {
                    f32 before = is_int ? (f32)brawl_ic_basic_i((World *)w0, (Entity *)fx, (s32)s_ic) : brawl_ic_basic_f((World *)w0, (Entity *)fx, (s32)s_ic);
                    fsession_apply_commits(&s_run, &commits[mt], 1);
                    f32 after = is_int ? (f32)brawl_ic_basic_i((World *)w0, (Entity *)fx, (s32)s_ic) : brawl_ic_basic_f((World *)w0, (Entity *)fx, (s32)s_ic);
                    r.read_after_commit = after - before;   // the change on the very tick of the commit
                } else {
                    fsession_apply_commits(&s_run, &commits[mt], 1);
                }
            }
            if (mt == resim_from) fsession_save(&s_run, mid), t_mid = t;
        }
        memcpy(ins[t], in, sizeof in);
        MatchKey k;
        if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
        fsession_step(&s_run, in);
        if (s_run.st.phase == SESSION_MATCH) mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
    }
    if (resim_from >= 0 && t_mid >= 0) {
        fsession_save(&s_run, snap);
        fsession_load(&s_run, mid);
        s32 mt2 = resim_from;
        for (s32 tt = t_mid; tt < t; tt++, mt2++) {
            if (mt2 < 3000 && has_commit[mt2]) fsession_apply_commits(&s_run, &commits[mt2], 1);
            fsession_step(&s_run, ins[tt]);
        }
        u8 *again = malloc(sz);
        fsession_save(&s_run, again);
        r.ok = memcmp(again, snap, sz) == 0;
        free(again);
    } else {
        r.ok = resim_from < 0;
    }
    World *w = &s_run.sim.world;
    const Entity *fx = find_kind(w, s_fox), *mr = find_kind(w, s_marth);
    if (fx) r.fox_x = fx->posture.pos.x;
    if (mr) r.marth_x = mr->posture.pos.x, r.marth_pct = mr->fighter.percent;
    if (fx && mr) {
        r.read_fox = s_space == SM_PK_BRAWL_IC_I ? (f32)brawl_ic_basic_i(w, (Entity *)fx, (s32)s_ic) : brawl_ic_basic_f(w, (Entity *)fx, (s32)s_ic);
        r.read_marth = s_space == SM_PK_BRAWL_IC_I ? (f32)brawl_ic_basic_i(w, (Entity *)mr, (s32)s_ic) : brawl_ic_basic_f(w, (Entity *)mr, (s32)s_ic);
        r.read_common = brawl_ic_basic_f(w, (Entity *)fx, 2002);
        r.read_special = brawl_ic_basic_f(w, (Entity *)fx, 4001);
        r.read_special_i = brawl_ic_basic_i(w, (Entity *)fx, 24001);
    }
    free(snap);
    free(mid);
    return r;
}

static u32 find_attr_ic(const char *field)
{
    char nm[96];
    for (u32 ic = 3001; ic < 3117; ic++)
        if (sm_param_keyspace(SM_PK_BRAWL_IC_F)->name(ic, nm, sizeof nm) && !strcmp(nm + 11, field)) return ic;
    return 0;
}

// --stress: every parameter the match reads, committed to the floor's extremes (and zero), must leave the match running (finite positions,
// no crash): a malformed commit from a peer can carry any value the floor lets through.
static void stress(void)
{
    s_scn = 1;
    sm_param_enable(true);
    sm_param_clear();
    s_space = SM_PK_BRAWL_IC_F, s_ic = 3003, s_owner = s_fox, s_key = SM_PK(SM_PK_BRAWL_IC_F, 3003);
    run(NULL, 0, -1, 0, -1);
    static SmParamRec recs[8192];
    u32 n = sm_param_recent(recs, 8192);
    static struct { u32 key, owner; } list[8192];
    u32 nl = 0;
    for (u32 i = 0; i < n; i++) {
        char nm[96], ow[48];
        u32 key, cown;
        if (sm_param_game(recs[i].id) == SM_PARAM_GAME_BRAWL && lab_recent_describe(recs[i].id, nm, sizeof nm, ow, sizeof ow, &key, &cown) && nl < 8192)
            list[nl].key = key, list[nl].owner = cown, nl++;
    }
    sm_param_enable(false);
    printf("stress: %u editable parameters read\n", (unsigned)nl);
    static const f32 vals[3] = { 0.0F, 1.0e9F, -1.0e9F };
    u32 bad = 0, runs = 0;
    for (u32 i = 0; i < nl; i++)
        for (int v = 0; v < 3; v++) {
            s_key = list[i].key, s_owner = list[i].owner, s_space = s_key >> SM_PK_SHIFT, s_ic = 3003;
            f32 val = vals[v];
            if (sm_param_validate(s_key, &val) != SM_PC_OK) continue;
            Result r = run(NULL, 0, COMMIT_AT, val, -1);
            runs++;
            if (!(r.fox_x == r.fox_x) || !(r.marth_pct == r.marth_pct) || fabsf(r.fox_x) > 1.0e7F) {
                char nm[96];
                sm_param_keyspace(s_space)->name(s_key & 0xFFFFFFu, nm, sizeof nm);
                printf("  BAD %s = %g (owner %x): fox x %g, marth %% %g\n", nm, (double)val, (unsigned)s_owner, (double)r.fox_x, (double)r.marth_pct);
                bad++;
            }
        }
    printf("stress: %u runs, %u not finite\n", (unsigned)runs, (unsigned)bad);
    s_fail += bad != 0;
}

int main(int argc, char **argv)
{
    key_spaces();
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_BRAWL);
    if (!(games & (1u << MGAME_BRAWL))) {
        printf("SKIP the match part: no Brawl files\n");
        printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
        return s_fail != 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    s_fox = (u32)brawl_kind_from_name("fox");
    s_marth = (u32)brawl_kind_from_name("marth");

    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--stress")) return stress(), printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail), s_fail != 0;
    s_ic = find_attr_ic("run_initial_velocity");
    check(s_ic != 0, "run_initial_velocity is a named attribute");
    s_space = SM_PK_BRAWL_IC_F, s_owner = s_fox, s_key = SM_PK(SM_PK_BRAWL_IC_F, s_ic);
    printf("baseline (IC %u)\n", (unsigned)s_ic);
    Result base = run(NULL, 0, -1, 0, -1);
    check(base.read_fox > 0 && base.fox_x > 0, "Fox's read is the shipped value and he walked right");
    check(base.read_fox != base.read_marth || base.read_marth > 0, "Marth reads his own value");
    printf("  Fox x %.2f, run_initial_velocity Fox %.4g, Marth %.4g\n", (double)base.fox_x, (double)base.read_fox, (double)base.read_marth);

    printf("an edit committed in play\n");
    const f32 ship = base.read_fox, doubled = ship * 2.0F;
    Result ed = run(NULL, 0, COMMIT_AT, doubled, -1);
    check(ed.read_fox == doubled, "the read has the edit");
    check(ed.read_after_commit == doubled - ship, "the read changed on the tick of the commit, by exactly the edit");
    check(ed.read_marth == base.read_marth, "Marth's read, another kind, is untouched");
    check(ed.fox_x > base.fox_x + 1.0F, "Fox goes farther");

    printf("a pack with the same value\n");
    char root[160], user[200];
    snprintf(root, sizeof root, "/tmp/sm_brawltune_%d", (int)getpid());
    snprintf(user, sizeof user, "%s/user", root);
    sm_cache_mkdirs(user);
    char nm[96], text[400], path[240];
    sm_param_keyspace(SM_PK_BRAWL_IC_F)->name(s_ic, nm, sizeof nm);
    snprintf(text, sizeof text, "version = 1\nname = \"Fast Fox\"\ngame = \"brawl\"\n[values]\n\"%s@fox\" = %.9g\n", nm, (double)doubled);
    snprintf(path, sizeof path, "%s/fast-fox.toml", user);
    FILE *f = fopen(path, "wb");
    fputs(text, f);
    fclose(f);
    PackStore *ps = packstore_new(user, NULL, NULL);
    const PackEntry *pe = packlib_find_id(packstore_lib(ps), "fast-fox");
    check(pe && pe->n == 1, "the pack parses with Brawl's own names");
    const u64 H = pe ? pe->hash : 0;
    Result pk = run(ps, H, -1, 0, -1);
    check(pk.read_fox == doubled, "the read has the pack's value");
    check(pk.fox_x == ed.fox_x, "Fox ends exactly where the edit run left him");
    printf("an edit over a pack\n");
    Result both = run(ps, H, COMMIT_AT, ship * 3.0F, -1);
    check(both.read_fox == ship * 3.0F && both.fox_x > ed.fox_x, "the edit wins over the pack");

    printf("a rollback replays the commit\n");
    Result rb = run(NULL, 0, COMMIT_AT, doubled, 3);
    check(rb.ok && rb.fox_x == ed.fox_x, "restoring an earlier tick and replaying (with the commit) gives the same bytes and place");

    printf("a common parameter and a special's constants\n");
    s_ic = 2002, s_space = SM_PK_BRAWL_IC_F, s_owner = SM_PARAM_COMMON, s_key = SM_PK(SM_PK_BRAWL_IC_F, 2002);
    Result cm = run(NULL, 0, COMMIT_AT, 0.75F, -1);
    check(base.read_common != 0.75F && cm.read_common == 0.75F && cm.read_fox == 0.75F && cm.read_marth == 0.75F, "a common commit changes every fighter's read");
    check(cm.read_after_commit == 0.75F - base.read_common, "... on the tick of the commit");
    s_ic = 4001, s_owner = s_fox, s_key = SM_PK(SM_PK_BRAWL_IC_F, 4001);
    Result sp = run(NULL, 0, COMMIT_AT, 3.25F, -1);
    check(sp.read_special == 3.25F && sp.read_marth != 3.25F, "Fox's own special constant (IC 4001) is his alone");
    s_ic = 24001, s_space = SM_PK_BRAWL_IC_I, s_key = SM_PK(SM_PK_BRAWL_IC_I, 24001);
    Result si = run(NULL, 0, COMMIT_AT, 9.0F, -1);
    check(si.read_special_i == 9, "an int special (IC 24001) is read as the commit says");
    // one for every owner
    s_space = SM_PK_BRAWL_IC_F, s_ic = find_attr_ic("run_initial_velocity"), s_key = SM_PK(SM_PK_BRAWL_IC_F, s_ic), s_owner = SM_PARAM_OWNER_ALL;
    Result all = run(NULL, 0, COMMIT_AT, 1.0F, -1);
    check(all.read_fox == 1.0F && all.read_marth == 1.0F, "an all-owners commit reaches both fighters");

    // --- a hitbox argument: Fox's jab ---
    printf("a hitbox argument (Fox's jab)\n");
    s_scn = 1, s_owner = s_fox;
    sm_param_enable(true);
    sm_param_clear();
    Result jb = run(NULL, 0, -1, 0, -1);
    SmParamRec recs[2048];
    u32 nrec = sm_param_recent(recs, 2048);
    u32 dmg_key = 0, other_key = 0;
    f32 dmg_val = 0;
    for (u32 i = 0; i < nrec; i++) {   // Fox's hitbox damage reads: the jab's is the one read first (smallest slot of those read around the first contact)
        SmParamId id = recs[i].id;
        if (sm_param_game(id) != SM_PARAM_GAME_BRAWL || sm_param_table(id) != SM_PARAM_T_MOVE || sm_param_owner(id) != s_fox) continue;
        u32 ix = sm_param_index(id), ki = brawl_tune_move_key(ix);
        if (ki == 0xFFFFFFFFu || (ki & 15u) != 0) continue;   // damages only
        const char *lb = recs[i].label ? sm_param_label_text(recs[i].label) : "";
        if (!strstr(lb, "Attack11")) continue;
        if (!dmg_key) dmg_key = ki, dmg_val = recs[i].last;
        else if (!other_key && ki != dmg_key) other_key = ki;
    }
    check(dmg_key != 0, "the recorder lists Fox's jab (Attack11) hitbox damage as an editable move argument");
    char mname[96] = "";
    sm_param_keyspace(SM_PK_BRAWL_MOVE)->name(dmg_key, mname, sizeof mname);
    printf("  %s = %.0f; Marth took %.1f%%\n", mname, (double)dmg_val, (double)jb.marth_pct);
    check(jb.marth_pct > 0.0F, "baseline: the jabs land on Marth");
    sm_param_enable(false);
    const f32 base_pct = jb.marth_pct;
    const f32 new_dmg = dmg_val + 9.0F;
    s_space = SM_PK_BRAWL_MOVE, s_key = SM_PK(SM_PK_BRAWL_MOVE, dmg_key), s_ic = 3013;
    Result ej = run(NULL, 0, COMMIT_AT, new_dmg, -1);
    printf("  with the jab's damage %.0f -> %.0f: Marth took %.1f%%\n", (double)dmg_val, (double)new_dmg, (double)ej.marth_pct);
    check(ej.marth_pct > base_pct, "committing a higher damage for that command: Marth takes more");
    snprintf(text, sizeof text, "version = 1\nname = \"Strong Jab\"\n[values]\n\"%s@fox\" = %.0f\n", mname, (double)new_dmg);
    snprintf(path, sizeof path, "%s/strong-jab.toml", user);
    f = fopen(path, "wb");
    fputs(text, f);
    fclose(f);
    packstore_rescan(ps);
    const PackEntry *pj = packlib_find_id(packstore_lib(ps), "strong-jab");
    check(pj && pj->n == 1, "a pack names the command as brawl.move.<offset>.damage");
    Result pj_r = run(ps, pj ? pj->hash : 0, -1, 0, -1);
    check(pj_r.marth_pct == ej.marth_pct && pj_r.fox_x == ej.fox_x, "the pack gives exactly the same match as the edit");
    if (other_key) {
        s_key = SM_PK(SM_PK_BRAWL_MOVE, other_key);
        Result oj = run(NULL, 0, COMMIT_AT, 200.0F, -1);
        printf("  (another jab command's damage set to 200: Marth took %.1f%%)\n", (double)oj.marth_pct);
    }
    s_key = SM_PK(SM_PK_BRAWL_MOVE, dmg_key ^ (1u << 4));   // the next event slot, which is not a hitbox of this move
    Result nj = run(NULL, 0, COMMIT_AT, 200.0F, -1);
    check(nj.marth_pct == base_pct, "an edit for an event that is not one of Fox's jab leaves it alone");
    s_key = SM_PK(SM_PK_BRAWL_MOVE, dmg_key);
    Result rbj = run(NULL, 0, COMMIT_AT, new_dmg, 3);
    check(rbj.ok && rbj.marth_pct == ej.marth_pct, "a rollback that replays the commit gives the same bytes and the same damage");
    // a commit then cleared leaves nothing: no commit = the baseline, byte for byte
    s_scn = 0;
    s_space = SM_PK_BRAWL_IC_F, s_ic = find_attr_ic("run_initial_velocity"), s_key = SM_PK(SM_PK_BRAWL_IC_F, s_ic), s_owner = s_fox;
    Result same = run(NULL, 0, COMMIT_AT, ship, -1);   // the shipped value as a commit: the same match as none
    check(same.fox_x == base.fox_x, "a commit of the shipped value plays the same match as no commit");

    packstore_free(ps);
    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf %s", root);
    if (system(cmd)) {}
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
