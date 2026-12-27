// frontend_sm4shtune — Smash 4's fighter parameters and hitbox arguments tuned through lab mode and a param pack, on the real game
// data (SKIPs without the Smash 4 archive): a Smash 4 match through the frontend session, Fox holding the stick to one side,
// then jabbing Mario.
//
//   frontend_sm4shtune [--sm4sh-wua WUA]
//
//   1. baseline: the parameter reads as loaded, Fox covers some distance in TICKS ticks of walking, and twice over (no commit =
//      the same match, byte for byte);
//   2. an edit committed in play (fsession_apply_commits, the call a room's commit ends in): Fox's walk speed doubled, he goes
//      farther; the value the sim reads shows it and the loaded one does not change; another fighter's stays;
//   3. a pack bound to the match with the same value: Fox ends exactly where the edit run did; an edit over a pack: the edit wins;
//   4. a restore of an earlier tick, then a resim with the commit replayed, gives the same bytes as playing straight through;
//   5. a malformed commit (a refused key, a NaN, an owner nobody has) changes nothing;
//   6. a hitbox argument: the recorder names the jab's commands, a committed damage makes Mario take more, the same value in a pack
//      gives the same match, a commit for another command changes nothing, and a rollback that replays it is byte-identical;
//   7. a common parameter and a value of a vl group are read through their accessors (recorded, committed).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "labctl.h"
#include "packlib.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_tune.h"
#include "sm_cache.h"
#include "sm_imagepath.h"

#define TICKS 40
#define JAB_TICKS 300   // (Fox's taps run the jab series into his rapid jab, which carries Mario off the stage by 450: the run ends first)
#define COMMIT_AT 5   // the match tick the edit is committed on (before the stick goes over)
#define START_AT 120  // the match tick the fighters take the stick (the entrance is over)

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
    f32 fox_x0, mario_x0, fox_x, mario_x, mario_pct;   // (the x's at START_AT too)
    f32 walk_now_fox, walk_now_mario, walk_shipped_fox;
    bool ok;
} Result;

static u32 s_kind_fox, s_kind_mario;
static u32 s_commit_key, s_commit_owner;   // the commit the run makes
static int s_scn;                          // 0: both walk; 1: Fox walks to Mario and jabs him
static int s_record;                       // the recorder runs
static u8 *s_final;                        // the last run's final snapshot
static size_t s_final_size;

static const Entity *fighter_named(const World *w, const char *name)
{
    for (s32 i = 0; i < w->nentities; i++) {
        u32 owner;
        const char *nm;
        if (sm4sh_fighter_info(w, &w->entities[i], &owner, &nm) && !strcmp(nm, name)) return &w->entities[i];
    }
    return NULL;
}

static f32 shipped_fp(const World *w, const Entity *e, u32 field) { return sm4sh_char(w, e)->fp[field]; }

static f32 mario_pct_now(void)
{
    const Entity *m = fighter_named(&s_run.sim.world, "mario");
    return m ? m->fighter.percent : -1.0f;
}

// Play the match. `commit_at` >= 0: commit (s_commit_key, s_commit_owner) = value on that match tick. `resim_from` >= 0: after the run, restore the
// snapshot taken at that match tick and replay to the end (the result is the replay's).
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
    sm_param_enable(s_record != 0);
    sm_param_clear();
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 777;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_SM4SH, 0);
    d.stage_game = MGAME_SM4SH;
    d.pack = pack_hash;
    const u32 kinds[2] = { s_kind_fox, s_kind_mario };
    for (s32 p = 0; p < 2; p++) {
        s32 ro = session_roster_find(&s_content, MGAME_SM4SH, (s32)kinds[p]);
        d.slot[p].active = ro >= 0;
        d.slot[p].game = MGAME_SM4SH;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].kind = (s16)kinds[p];
    }
    fsession_start_loading(&s_run, &d);
    size_t sz = fsession_state_size();
    u8 *snap = malloc(sz);
    u8 *mid = malloc(sz);
    s32 mt = -1, t = 0, t_mid = -1;
    static PadFrame ins[3000][SESSION_MAX_PLAYERS];
    memset(ins, 0, sizeof ins);
    static SessionCommit commits[3000];
    static bool has_commit[3000];
    memset(has_commit, 0, sizeof has_commit);
    const s32 end = START_AT + (s_scn == 1 ? JAB_TICKS : TICKS);
    for (int guard = 0; guard < 2800 && mt < end; guard++, t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (s_run.st.phase == SESSION_MATCH) {
            mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
            if (mt == START_AT) {
                const Entity *f0 = fighter_named(&s_run.sim.world, "fox"), *m0 = fighter_named(&s_run.sim.world, "mario");
                if (f0 && m0) r.fox_x0 = f0->posture.pos.x, r.mario_x0 = m0->posture.pos.x;
            }
            if (s_scn == 0 && mt >= START_AT) in[0].sx = 40, in[1].sx = -40;   // Fox walks right, Mario left
            if (s_scn == 1 && mt >= START_AT) {   // Fox walks up to Mario, who stands, and jabs every 12 ticks
                const World *w0 = &s_run.sim.world;
                const Entity *fx = fighter_named(w0, "fox"), *ma = fighter_named(w0, "mario");
                if (fx && ma) {
                    f32 dx = ma->posture.pos.x - fx->posture.pos.x;
                    if (dx > 16.0f) in[0].sx = 70;
                    else if (dx < -16.0f) in[0].sx = -70;
                    else if (mt % 12 == 0) in[0].buttons = PAD_A;
                }
            }
            if (mt == commit_at) {
                u32 bits;
                memcpy(&bits, &value, 4);
                commits[mt] = (SessionCommit){ 0, s_commit_key, s_commit_owner, bits };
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
    fsession_save(&s_run, snap);
    if (resim_from >= 0 && t_mid >= 0) {   // back to the saved tick, the same inputs and the commit replayed at its tick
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
    const Entity *fx = fighter_named(w, "fox"), *ma = fighter_named(w, "mario");
    if (fx && ma) {
        r.fox_x = fx->posture.pos.x, r.mario_x = ma->posture.pos.x, r.mario_pct = ma->fighter.percent;
        r.walk_now_fox = sm4sh_fp(w, fx, SM4SH_FP_WALK_MAX), r.walk_now_mario = sm4sh_fp(w, ma, SM4SH_FP_WALK_MAX);
        r.walk_shipped_fox = shipped_fp(w, fx, SM4SH_FP_WALK_MAX);
    }
    free(s_final);
    s_final = snap, s_final_size = sz;
    free(mid);
    return r;
}

static void write_pack(const char *dir, const char *id, const char *text)
{
    char path[300];
    snprintf(path, sizeof path, "%s/%s.toml", dir, id);
    FILE *f = fopen(path, "wb");
    fputs(text, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool given = false;
    for (int i = 1; i < argc; i++) given |= !strcmp(argv[i], "--sm4sh-wua"), gamedata_arg(&paths, argc, argv, &i);
    struct stat st;
    const char *dflt = SM_IMAGE_SM4SH();
    if (!given && stat(dflt, &st) == 0) {
        char *av[3] = { argv[0], (char *)"--sm4sh-wua", (char *)dflt };
        int i = 1;
        gamedata_arg(&paths, 3, av, &i);
    }
    u32 games = gamedata_open(&paths, 1u << MGAME_SM4SH);
    if (!(games & (1u << MGAME_SM4SH))) {
        printf("SKIP: no Smash 4 archive\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    sm4sh_tune_register();
    const Sm4shKinds *kt = sm4sh_kinds_for(SM4SH_NKINDS_V117);
    s_kind_fox = (u32)sm4sh_kind_by_name(kt, "fox"), s_kind_mario = (u32)sm4sh_kind_by_name(kt, "mario");
    const u32 fox_owner = s_kind_fox;

    s_commit_key = SM_PK(SM_PK_SM4SH_FP, SM4SH_FP_WALK_MAX), s_commit_owner = fox_owner;
    printf("baseline\n");
    Result base = run(NULL, 0, -1, 0, -1);
    u8 *base_state = malloc(s_final_size);
    memcpy(base_state, s_final, s_final_size);
    check(base.walk_now_fox == base.walk_shipped_fox && base.walk_shipped_fox > 0, "the parameter reads as loaded");
    printf("  Fox x %.2f -> %.2f, Mario x %.2f -> %.2f; walk_max %.4g\n", (double)base.fox_x0, (double)base.fox_x, (double)base.mario_x0, (double)base.mario_x,
           (double)base.walk_shipped_fox);
    check(fabsf(base.fox_x - base.fox_x0) > 1.0f && fabsf(base.mario_x - base.mario_x0) > 1.0f, "both fighters walked");
    {   // (the same match twice: no commit, no change)
        Result again = run(NULL, 0, -1, 0, -1);
        check(again.fox_x == base.fox_x && !memcmp(s_final, base_state, s_final_size), "no commit: the same match, byte for byte");
    }

    printf("an edit committed in play\n");
    const f32 ship = base.walk_shipped_fox, doubled = ship * 2.0f;
    Result ed = run(NULL, 0, COMMIT_AT, doubled, -1);
    check(ed.walk_now_fox == doubled, "the value the sim reads has the edit");
    check(ed.walk_shipped_fox == ship, "the loaded one is untouched");
    check(ed.walk_now_mario == base.walk_now_mario, "Mario's, another fighter's, is untouched");
    check(fabsf(ed.fox_x - base.fox_x) > 0.5f, "Fox ends somewhere else");
    printf("  Fox x %.2f with walk_max %.4g\n", (double)ed.fox_x, (double)doubled);

    printf("a pack with the same value\n");
    char root[160], user[200];
    snprintf(root, sizeof root, "/tmp/sm_sm4shtune_%d", (int)getpid());
    snprintf(user, sizeof user, "%s/user", root);
    sm_cache_mkdirs(user);
    const SmParamKeySpace *fpk = sm_param_keyspace(SM_PK_SM4SH_FP);
    char fpname[128], text[600];
    fpk->name(SM4SH_FP_WALK_MAX, fpname, sizeof fpname);
    snprintf(text, sizeof text, "version = 1\nname = \"Fast Fox\"\ngame = \"sm4sh\"\n[values]\n\"%s@fox\" = %.9g\n", fpname, (double)doubled);
    write_pack(user, "fast-fox", text);
    PackStore *ps = packstore_new(user, NULL, NULL);
    const PackEntry *pe = packlib_find_id(packstore_lib(ps), "fast-fox");
    check(pe && pe->n == 1, "the pack parses with Smash 4's own names");
    const u64 H = pe ? pe->hash : 0;
    Result pk = run(ps, H, -1, 0, -1);
    check(pk.walk_now_fox == doubled && pk.walk_shipped_fox == ship, "the sim reads the pack's value, the loaded one is untouched");
    check(pk.fox_x == ed.fox_x && pk.mario_x == ed.mario_x, "Fox and Mario end where the edit run left them");
    printf("an edit over a pack\n");
    Result both = run(ps, H, COMMIT_AT, ship * 3.0f, -1);
    check(both.walk_now_fox == ship * 3.0f && both.fox_x != ed.fox_x, "the edit wins over the pack");

    printf("a rollback replays the commit\n");
    Result rb = run(NULL, 0, COMMIT_AT, doubled, START_AT - 10);
    check(rb.ok, "restoring an earlier tick and replaying (with the commit) gives the same bytes");
    check(rb.fox_x == ed.fox_x, "and the same place as the straight run");

    printf("a malformed commit\n");
    {
        s_commit_key = SM_PK(SM_PK_SM4SH_FP, 0), s_commit_owner = fox_owner;   // the kind field: refused
        Result bad = run(NULL, 0, COMMIT_AT, 5.0f, -1);
        check(bad.fox_x == base.fox_x && !memcmp(s_final, base_state, s_final_size), "a commit the check refuses is ignored: the same match as the baseline");
        s_commit_key = SM_PK(SM_PK_SM4SH_FP, SM4SH_FP_WALK_MAX);
        Result nan = run(NULL, 0, COMMIT_AT, (f32)__builtin_nan(""), -1);
        check(nan.fox_x == base.fox_x && !memcmp(s_final, base_state, s_final_size), "a NaN is ignored too");
        s_commit_owner = 0xEEEE;   // an owner no fighter has
        Result stray = run(NULL, 0, COMMIT_AT, doubled, -1);
        check(stray.fox_x == base.fox_x, "a commit for an owner that is not in the match changes nothing");
        s_commit_owner = fox_owner;
    }

    // --- a hitbox argument: what the recorder names for Fox's jab, then its damage ---
    printf("a hitbox argument (Fox's jab)\n");
    s_scn = 1;
    s_record = 1;
    Result jb = run(NULL, 0, -1, 0, -1);
    const f32 base_pct = jb.mario_pct;
    static SmParamRec rec[4096];
    u32 nrec = sm_param_recent(rec, 4096);
    u32 dmg_keys[16], nd = 0;
    f32 dmg_val[16];
    u32 seen = 0;
    for (u32 i = 0; i < nrec; i++) {
        if (sm_param_game(rec[i].id) != SM_PARAM_GAME_SM4SH) continue;
        const u32 tab = sm_param_table(rec[i].id), idx = sm_param_index(rec[i].id);
        seen++;
        if (tab == SM_PK_SM4SH_MOVE && sm_param_owner(rec[i].id) == fox_owner && (idx & 31u) == 0 && nd < 16)
            dmg_keys[nd] = SM_PK(SM_PK_SM4SH_MOVE, idx), dmg_val[nd] = rec[i].last, nd++;
    }
    s_record = 0;
    sm_param_enable(false);
    printf("  the recorder holds %u Smash 4 parameters; Fox's hitbox commands with a damage: %u\n", (unsigned)seen, (unsigned)nd);
    check(base_pct > 0 && nd > 0, "the jabs land on Mario and the recorder names Fox's hitbox commands");
    if (nd) {
        char nm[128], ow[48];
        u32 key, cown;
        const SmParamId sid = sm_param_id(SM_PARAM_GAME_SM4SH, fox_owner, SM_PK_SM4SH_MOVE, dmg_keys[0] & 0xFFFFFFu);
        bool ed1 = lab_recent_describe(sid, nm, sizeof nm, ow, sizeof ow, &key, &cown);
        printf("  e.g. %s, owner %s, damage %g\n", nm, ow, (double)dmg_val[0]);
        check(ed1 && key == dmg_keys[0] && cown == fox_owner && !strcmp(ow, "fox") && !strncmp(nm, "sm4sh.move.", 11), "the list shows it as an editable Smash 4 command of fox");
        printf("  Mario took %.1f%% with the shipped damage\n", (double)base_pct);
        // each of the jab's damage commands +9, one run each: the one that is the move that hit changes the damage
        f32 pct_edit = base_pct;
        u32 hit_key = 0;
        f32 hit_val = 0;
        for (u32 i = 0; i < nd; i++) {
            s_commit_key = dmg_keys[i];
            run(NULL, 0, COMMIT_AT, dmg_val[i] + 9.0f, -1);
            if (mario_pct_now() > pct_edit) pct_edit = mario_pct_now(), hit_key = dmg_keys[i], hit_val = dmg_val[i] + 9.0f;
        }
        printf("  with +9 to one of %u commands: Mario took %.1f%%\n", (unsigned)nd, (double)pct_edit);
        check(pct_edit > base_pct && hit_key, "committing a higher damage for one of the jab's commands: Mario takes more");
        char mname[128];
        sm_param_keyspace(SM_PK_SM4SH_MOVE)->name(hit_key & 0xFFFFFFu, mname, sizeof mname);
        snprintf(text, sizeof text, "version = 1\nname = \"Strong Jab\"\ngame = \"sm4sh\"\n[values]\n\"%s@fox\" = %.9g\n", mname, (double)hit_val);
        write_pack(user, "strong-jab", text);
        packstore_rescan(ps);
        const PackEntry *pj = packlib_find_id(packstore_lib(ps), "strong-jab");
        check(pj && pj->n == 1, "a pack names the command as sm4sh.move.<offset>.damage");
        run(ps, pj ? pj->hash : 0, -1, 0, -1);
        check(mario_pct_now() == pct_edit, "the pack gives the same damage as the edit");
        s_commit_key = hit_key;
        Result rbj = run(NULL, 0, COMMIT_AT, hit_val, START_AT + 5);
        check(rbj.ok && rbj.mario_pct == pct_edit, "a rollback that replays the commit gives the same bytes and the same damage");
        s_commit_key = SM_PK(SM_PK_SM4SH_MOVE, (hit_key & 0xFFFFFFu) + (32u * 600u));   // 600 commands further on: nothing runs it
        Result oth = run(NULL, 0, COMMIT_AT, 200.0f, -1);
        check(oth.mario_pct == base_pct && oth.fox_x == jb.fox_x && oth.mario_x == jb.mario_x, "an edit for a command nothing runs leaves the match as it was (the commit itself is in the snapshot)");
    }
    s_scn = 0;

    // --- a common parameter and a vl value: recorded, and a commit changes what is read ---
    printf("a common parameter and a vl group value\n");
    {
        s_record = 1;
        run(NULL, 0, -1, 0, -1);
        static SmParamRec r2[4096];
        u32 n2 = sm_param_recent(r2, 4096), ncp = 0, nfp = 0;
        for (u32 i = 0; i < n2; i++) {
            if (sm_param_game(r2[i].id) != SM_PARAM_GAME_SM4SH) continue;
            const u32 tab = sm_param_table(r2[i].id);
            ncp += tab == SM_PK_SM4SH_CP;
            nfp += tab == SM_PK_SM4SH_FP;
        }
        s_record = 0;
        sm_param_enable(false);
        printf("  the walk read %u fighter parameters and %u common ones\n", (unsigned)nfp, (unsigned)ncp);
        check(nfp > 0 && ncp > 0, "a walk records fighter and common parameters");
        World *w = &s_run.sim.world;
        const Entity *fx = fighter_named(w, "fox");
        sm_param_commit(&w->params, SM_PK(SM_PK_SM4SH_CP, SM4SH_CP_PRECEDE), SM_PARAM_COMMON, 3.0f);
        check(sm4sh_cp(w, fx, SM4SH_CP_PRECEDE) == 3.0f, "a committed common parameter reads back through sm4sh_cp");
        memset(&w->params, 0, sizeof w->params);
        const Sm4shChar *ch = sm4sh_char(w, fx);
        if (ch->nvl > 14 && ch->vl[14].v && ch->vl[14].per > 1) {
            const f32 ship14 = sm4sh_vl(w, fx, ch, 14, 1);
            sm_param_commit(&w->params, SM_PK(SM_PK_SM4SH_FP, (1u << 23) | 14u << 16 | 1u), fox_owner, ship14 + 1.0f);
            check(sm4sh_vl(w, fx, ch, 14, 1) == ship14 + 1.0f && ch->vl[14].v[1] == ship14, "a committed vl value reads back through sm4sh_vl, the loaded group is untouched");
            memset(&w->params, 0, sizeof w->params);
        }
    }

    free(s_final);
    free(base_state);
    packstore_free(ps);
    char cmd[200];
    snprintf(cmd, sizeof cmd, "rm -rf %s", root);
    if (system(cmd)) {}
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
