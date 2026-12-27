// frontend_ulttune — Ultimate's parameters tuned through lab mode and a param pack, on the real game data (SKIPs without data.arc):
// an Ultimate match through the frontend session, Fox and Mario.
//
//   frontend_ulttune [--ult-arc data.arc]
//
//   1. baseline: the accessors read as shipped, and Fox runs some distance in the scripted ticks;
//   2. a fighter_param edit committed in play (fsession_apply_commits, the call a room's commit ends in): run_speed_max doubled,
//      Fox goes farther; the value the sim reads (ult_tune_fp_now) shows it and the table's (ult_tune_fp_shipped) does not;
//   3. a pack with the same value: Fox ends exactly where the edit run did; an edit over a pack: the edit wins; Mario is untouched;
//   4. a restore of an earlier tick, then a resim with the commit replayed, gives the same bytes as playing straight through;
//   5. an ATTACK argument (Fox's first jab, damage): committed, Mario takes more; in a pack, exactly the same; another event's
//      edit leaves the jab alone; a rollback replays it;
//   6. a vl.prc value reads back through the game's own accessor (ult_vl) on the tick it is committed;
//   7. a malformed commit (NaN, an index the space does not know) is refused and leaves the table as it was.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "packlib.h"
#include "sm_cache.h"
#include "sm_imagepath.h"
#include "ult_game.h"
#include "ult_tune.h"

#define TICKS 236
#define JAB_TICKS 900
#define RUN_FROM 220   // the match tick the stick goes over (the entrance is over by then)
#define COMMIT_AT 5

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run;
static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

typedef struct Result {
    f32 fox_x, mario_x, mario_pct;
    f32 now_fox, now_mario, shipped_fox;   // the fighter_param value under test, as the sim reads it and as the table holds it
    bool ok;
} Result;

static u32 s_idx;          // the fighter_param entry under test (run_speed_max)
static u32 s_kind_fox;
static u32 s_commit_key;   // the key the run's commit uses
static int s_scn;          // 0: both run apart (Fox left); 1: Fox runs to Mario and jabs him

static const Entity *find(const World *w, const char *name)
{
    for (s32 i = 0; i < w->nentities; i++) {
        u32 kind;
        const char *nm;
        if (ult_tune_fighter_info(w, &w->entities[i], &kind, &nm) && !strcmp(nm, name)) return &w->entities[i];
    }
    return NULL;
}

// Play the match. `commit_at` >= 0: commit s_commit_key = value for Fox on that match tick. `resim_from` >= 0: after the run, restore the
// snapshot taken at that match tick and replay to the end (ok says the replay equals the straight run).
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
    d.seed = 777;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_ULTIMATE, 0);
    d.stage_game = MGAME_ULTIMATE;
    d.pack = pack_hash;
    static const char *const names[2] = { "fox", "mario" };
    for (s32 p = 0; p < 2; p++) {
        s32 kind = ult_kind_from_name(names[p]);
        s32 ro = session_roster_find(&s_content, MGAME_ULTIMATE, kind);
        d.slot[p].active = ro >= 0;
        d.slot[p].game = MGAME_ULTIMATE;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].kind = (s16)kind;
    }
    fsession_start_loading(&s_run, &d);
    size_t sz = fsession_state_size();
    u8 *snap = malloc(sz);
    u8 *mid = malloc(sz);
    s32 mt = -1, t = 0, t_mid = -1;
    f32 side = 1.0f;
    const s32 end = s_scn == 1 ? JAB_TICKS : TICKS;
    static PadFrame ins[3000][SESSION_MAX_PLAYERS];
    static SessionCommit commits[3000];
    static bool has_commit[3000];
    memset(ins, 0, sizeof ins);
    memset(has_commit, 0, sizeof has_commit);
    for (int guard = 0; guard < 2500 && mt < end; guard++, t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (s_run.st.phase == SESSION_MATCH) {
            mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
            // (side: +1 when Fox starts on the left; Ultimate puts a 1v1's port 0 on the right (ult_game.c start_point): the script mirrored)
            const World *w0 = &s_run.sim.world;
            const Entity *f0 = find(w0, "fox"), *m0 = find(w0, "mario");
            if (mt == RUN_FROM - 1 && f0 && m0) side = f0->posture.pos.x > m0->posture.pos.x ? -1.0f : 1.0f;
            if (s_scn == 0 && mt >= RUN_FROM) in[0].sx = (s8)(-127 * side), in[1].sx = (s8)(127 * side);   // Fox runs out, Mario the other way (apart: no jostle)
            if (s_scn == 1 && mt >= RUN_FROM) {   // Fox runs up to Mario, who stands, and jabs every 14 ticks
                f32 dx = f0 && m0 ? (m0->posture.pos.x - f0->posture.pos.x) * side : 0.0f;
                if (dx > 14.0f) in[0].sx = (s8)(127 * side);
                else if (mt % 14 == 0) in[0].buttons = PAD_A;
            }
            if (mt == commit_at) {
                u32 bits;
                memcpy(&bits, &value, 4);
                commits[mt] = (SessionCommit){ 0, s_commit_key, s_kind_fox, bits };
                has_commit[mt] = true;
                fsession_apply_commits(&s_run, &commits[mt], 1);
            }
            if (mt == resim_from) fsession_save(&s_run, mid), t_mid = t;
        }
        memcpy(ins[t], in, sizeof in);
        MatchKey k;
        if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
        fsession_step(&s_run, in);
        if (s_run.st.phase == SESSION_MATCH) mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
    }
    if (resim_from >= 0 && t_mid >= 0) {   // back to the saved tick, the same inputs and the commit replayed at its tick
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
    const World *w = &s_run.sim.world;
    const Entity *fox = find(w, "fox"), *mario = find(w, "mario");
    if (fox && mario) {
        r.fox_x = fox->posture.pos.x * side, r.mario_x = mario->posture.pos.x * side,   // (on the left-start side's axis)
        r.mario_pct = mario->fighter.percent;
        r.now_fox = ult_tune_fp_now(w, fox, s_idx), r.shipped_fox = ult_tune_fp_shipped(w, fox, s_idx), r.now_mario = ult_tune_fp_now(w, mario, s_idx);
    }
    free(snap);
    free(mid);
    return r;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool given = false;
    for (int i = 1; i < argc; i++) given |= !strcmp(argv[i], "--ult-arc"), gamedata_arg(&paths, argc, argv, &i);
    struct stat st;
    const char *dflt = SM_IMAGE_ULT();
    if (!given && stat(dflt, &st) == 0) {
        char *av[3] = { argv[0], (char *)"--ult-arc", (char *)dflt };
        int i = 1;
        gamedata_arg(&paths, 3, av, &i);
    }
    u32 games = gamedata_open(&paths, 1u << MGAME_ULTIMATE);
    if (!(games & (1u << MGAME_ULTIMATE))) {
        printf("SKIP: no Ultimate data.arc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);

    printf("validation before any Ultimate fighter loads\n");
    {
        ParamState ps;
        memset(&ps, 0, sizeof ps);
        f32 nan = NAN;
        check(sm_param_commit(&ps, SM_PK(SM_PK_ULT_FP, 0), 6, 1.0F) == SM_PC_BAD_SYM || sm_param_keyspace(SM_PK_ULT_FP), "(refused until registered, or registered already)");
        ult_tune_register();
        check(sm_param_commit(&ps, SM_PK(SM_PK_ULT_FP, 0), 6, nan) == SM_PC_BAD_VALUE, "a NaN commit is refused");
        check(sm_param_commit(&ps, SM_PK(SM_PK_ULT_FP, 5000), 6, 1.0F) == SM_PC_BAD_SYM, "a fighter_param index the allow-list does not know is refused");
        check(ps.n == 0, "the table is as it was");
    }

    for (u32 i = 0, n = ult_tune_fp_count(); i < n; i++) {
        const char *nm;
        bool whole;
        f32 lo, hi;
        if (ult_tune_fp_info(i, &nm, &whole, &lo, &hi) && !strcmp(nm, "run_speed_max")) s_idx = i;
    }
    s_kind_fox = (u32)ult_kind_from_name("fox");
    s_commit_key = ult_tune_fp_key(s_idx);

    printf("baseline\n");
    Result base = run(NULL, 0, -1, 0, -1);
    check(base.now_fox == base.shipped_fox && base.shipped_fox > 0, "run_speed_max reads as shipped");
    check(base.fox_x < 0 && base.mario_x > 0, "Fox ran left and Mario right");
    printf("  Fox x %.2f, Mario x %.2f; run_speed_max %.4g\n", (double)base.fox_x, (double)base.mario_x, (double)base.shipped_fox);

    printf("an edit committed in play\n");
    const f32 ship = base.shipped_fox, doubled = ship * 2.0f;
    Result ed = run(NULL, 0, COMMIT_AT, doubled, -1);
    check(ed.now_fox == doubled, "the value the sim reads has the edit");
    check(ed.shipped_fox == ship, "the table's value is untouched");
    check(ed.fox_x < base.fox_x - 1.0f, "Fox goes farther");
    check(ed.now_mario == base.now_mario, "Mario, another fighter, is untouched");
    printf("  edit Fox x %.2f\n", (double)ed.fox_x);

    printf("a pack with the same value\n");
    char root[160], user[200];
    snprintf(root, sizeof root, "/tmp/sm_ulttune_%d", (int)getpid());
    snprintf(user, sizeof user, "%s/user", root);
    sm_cache_mkdirs(user);
    char text[400], path[240];
    snprintf(text, sizeof text, "version = 1\nname = \"Fast Fox\"\ngame = \"ultimate\"\n[values]\n\"ult.fp.run_speed_max@fox\" = %.9g\n", (double)doubled);
    snprintf(path, sizeof path, "%s/fast-fox.toml", user);
    FILE *f = fopen(path, "wb");
    fputs(text, f);
    fclose(f);
    PackStore *ps = packstore_new(user, NULL, NULL);
    const PackEntry *pe = packlib_find_id(packstore_lib(ps), "fast-fox");
    check(pe && pe->n == 1, "the pack parses with Ultimate's own names");
    const u64 H = pe ? pe->hash : 0;
    Result pk = run(ps, H, -1, 0, -1);
    check(pk.now_fox == doubled && pk.shipped_fox == ship, "the sim reads the pack's value, the table's is untouched");
    check(pk.fox_x == ed.fox_x && pk.mario_x == ed.mario_x, "the match ends exactly where the edit run did");
    check(pk.now_mario == base.now_mario, "Mario is untouched by Fox's entry");

    printf("an edit over a pack\n");
    Result both = run(ps, H, COMMIT_AT, ship * 3.0f, -1);
    check(both.now_fox == ship * 3.0f, "the edit wins over the pack");
    check(both.fox_x < ed.fox_x, "Fox goes farther than with the pack alone");

    printf("a rollback replays the commit\n");
    Result rb = run(NULL, 0, COMMIT_AT, doubled, 3);
    check(rb.ok, "restoring an earlier tick and replaying (with the commit) gives the same bytes");
    check(rb.fox_x == ed.fox_x, "and the same place as the straight run");

    // --- a hitbox argument: Fox's first jab, damage ---
    printf("an ATTACK argument (Fox's jab)\n");
    s_scn = 1;
    Result jb = run(NULL, 0, -1, 0, -1);
    const World *w = &s_run.sim.world;
    const Entity *fox = find(w, "fox");
    s32 jab_ord = -1;
    u32 nev = fox ? ult_tune_ev_count(w, fox) : 0;
    UltTuneEv jab;
    memset(&jab, 0, sizeof jab);
    for (u32 i = 0; i < nev && jab_ord < 0; i++) {
        UltTuneEv ev;
        if (ult_tune_ev_info(w, fox, i, &ev) && strstr(ev.script, "attack11") && ev.has[ULT_MV_DAMAGE]) jab_ord = (s32)i, jab = ev;
    }
    printf("  Fox has %u ATTACK events\n", (unsigned)nev);
    char want[24];   // (the scripts are named by hash here: "0x<hash40>" in ten hex places)
    snprintf(want, sizeof want, "0x%010llx", (unsigned long long)ult_h40("game_attack11"));
    for (u32 i = 0; i < nev && jab_ord < 0; i++) {
        UltTuneEv ev;
        if (ult_tune_ev_info(w, fox, i, &ev) && !strcmp(ev.script, want) && ev.has[ULT_MV_DAMAGE]) jab_ord = (s32)i, jab = ev;
    }
    check(jab_ord >= 0, "Fox's first jab (game_attack11) has an ATTACK event with a literal damage");
    if (jab_ord < 0) return 1;
    printf("  %s event %d (hitbox %u, word %u): damage %g, angle %g, kbg %g, bkb %g, size %g\n", jab.script, (int)jab_ord, (unsigned)jab.hitbox,
           (unsigned)jab.pc, (double)jab.base[ULT_MV_DAMAGE], (double)jab.base[ULT_MV_ANGLE], (double)jab.base[ULT_MV_KBG],
           (double)jab.base[ULT_MV_BKB], (double)jab.base[ULT_MV_SIZE]);
    check(jb.ok && jb.mario_pct > 0, "baseline: the jabs land on Mario");
    const f32 base_pct = jb.mario_pct;
    printf("  Mario took %.2f%%\n", (double)base_pct);
    const f32 new_dmg = jab.base[ULT_MV_DAMAGE] + 1.2f;
    s_commit_key = ult_tune_move_key((u32)jab_ord, ULT_MV_DAMAGE);
    Result md = run(NULL, 0, COMMIT_AT, new_dmg, -1);
    printf("  with the jab's damage %g -> %g: Mario took %.2f%%\n", (double)jab.base[ULT_MV_DAMAGE], (double)new_dmg, (double)md.mario_pct);
    check(md.mario_pct > base_pct, "committing a higher damage for that event: Mario takes more");
    check(ult_tune_ev_now(&s_run.sim.world, find(&s_run.sim.world, "fox"), (u32)jab_ord, ULT_MV_DAMAGE) == new_dmg, "the browser reads the edited damage back");
    char ptext[400];
    snprintf(ptext, sizeof ptext, "version = 1\nname = \"Strong Jab\"\n[values]\n\"ult.move.%x.damage@fox\" = %.9g\n", (unsigned)jab_ord, (double)new_dmg);
    snprintf(path, sizeof path, "%s/strong-jab.toml", user);
    f = fopen(path, "wb");
    fputs(ptext, f);
    fclose(f);
    packstore_rescan(ps);
    const PackEntry *pj = packlib_find_id(packstore_lib(ps), "strong-jab");
    check(pj && pj->n == 1, "a pack names the event as ult.move.<ordinal>.damage");
    Result mp = run(ps, pj ? pj->hash : 0, -1, 0, -1);
    printf("  the same value in a pack: Mario took %.2f%%\n", (double)mp.mario_pct);
    check(mp.mario_pct == md.mario_pct, "the pack gives exactly the same match as the edit");
    s_commit_key = ult_tune_move_key((u32)jab_ord + 1, ULT_MV_DAMAGE);
    Result other = run(NULL, 0, COMMIT_AT, 200.0f, -1);
    check(other.mario_pct == base_pct, "an edit for another event leaves the jab alone");
    s_commit_key = ult_tune_move_key((u32)jab_ord, ULT_MV_DAMAGE);
    Result rbj = run(NULL, 0, COMMIT_AT, new_dmg, 3);
    check(rbj.ok && rbj.mario_pct == md.mario_pct, "a rollback that replays the commit gives the same bytes and the same damage");
    s_scn = 0;

    // --- a vl.prc value read through the game's own accessor ---
    printf("a vl.prc value\n");
    {
        run(NULL, 0, -1, 0, -1);
        const World *w2 = &s_run.sim.world;
        const Entity *fx = find(w2, "fox");
        char nm[128] = "";
        u32 index = 0, pick = 0;
        f32 sh = 0, now = 0;
        bool found = false;
        for (u32 i = 0, n = ult_tune_vl_count(w2, fx); i < n && !found; i++)
            if (ult_tune_vl_entry(w2, fx, i, nm, sizeof nm, &index, &sh, &now) && strstr(nm, "param_blaster_bullet") && sh > 0.0f) found = true, pick = i;
        printf("  %u vl.prc values; picked %s = %g\n", (unsigned)ult_tune_vl_count(w2, fx), found ? nm : "(none)", (double)sh);
        check(found, "Fox has a blaster bullet value in vl.prc");
        if (found) {
            ult_tune_vl_entry(w2, fx, pick, nm, sizeof nm, &index, &sh, &now);
            // "ult.vl.<group>.<name>": the sim reads it by those names
            char grp[64], nam[64];
            const char *g = nm + 7, *dot = strchr(g, '.');
            snprintf(grp, sizeof grp, "%.*s", (int)(dot - g), g);
            snprintf(nam, sizeof nam, "%s", dot + 1);
            s_commit_key = ult_tune_vl_key(index);
            run(NULL, 0, COMMIT_AT, sh * 2.0f, -1);
            const World *w3 = &s_run.sim.world;
            const Entity *fx3 = find(w3, "fox");
            f32 read = ult_vl(w3, fx3, grp, nam);
            printf("  shipped %g, the sim reads %g\n", (double)sh, (double)read);
            check(read == sh * 2.0f, "ult_vl (the accessor every param_* read goes through) returns the committed value");
            check(ult_vl(w3, find(w3, "mario"), grp, nam) != sh * 2.0f || sh == 0.0f, "Mario's own value is not the edit");
            // the registry names the key back, and the name parses to the same key
            const SmParamKeySpace *ks = sm_param_keyspace(SM_PK_ULT_VL);
            u32 back = 0;
            check(ks && ks->index(nm, &back) && back == index, "the name parses back to the same key");
        }
    }

    packstore_free(ps);
    char cmd[200];
    snprintf(cmd, sizeof cmd, "rm -rf %s", root);
    if (system(cmd)) {}
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
