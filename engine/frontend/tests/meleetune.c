// frontend_meleetune — Melee's fighter attributes tuned through lab mode and a param pack, on the real game data (SKIPs without
// the Melee disc): a Melee match through the frontend session, Fox holding the stick to one side, the position he reaches.
//
//   frontend_meleetune [--iso melee.iso]
//
//   1. baseline: the attribute block reads as shipped, and Fox covers some distance in 90 ticks of walking;
//   2. an edit committed in play (fsession_apply_commits, the call a room's commit ends in): dash_max_velocity doubled, Fox goes
//      farther; the block the sim reads (melee_attr_now) shows it and the shipped one (melee_attr_shipped) does not change;
//   3. a pack bound to the match with the same value: Fox ends exactly where the edit run did (the two paths agree);
//   4. an edit over a pack: the edit wins; Falco's block, the other fighter's, is untouched by either;
//   5. a restore of an earlier tick, then a resim with the commit replayed, gives the same bytes as playing straight through.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "melee_game.h"
#include "melee_script.h"
#include "packlib.h"
#include "sm_cache.h"
#include "sm_imagepath.h"

#define TICKS 90
#define JAB_TICKS 260
#define COMMIT_AT 5   // the match tick the edit is committed on (before the stick goes over at 10)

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
    f32 fox_x, falco_x;
    f32 dash_now_fox, dash_now_falco, dash_shipped_fox;
    u8 *state;   // the final snapshot
    bool ok;
} Result;

static u32 s_off;      // walk_max_vel's offset in the attribute block. With the stick held from the start Fox walks (fast walk, 1.6 a tick):
                       // he is still in his entrance when the stick goes over, so there is no dash flick.
static u32 s_kind_fox;
static u32 s_commit_key;   // the key the run's commit uses
static int s_scn;          // 0: both walk; 1: Fox walks to Falco and jabs him
static f32 s_falco_pct;    // Falco's damage at the end of the last run

// Play `ticks` match ticks. `commit_at` >= 0: commit walk_max_vel = value on that match tick for Fox's lane.
// `resim_from` >= 0: after the run, restore the snapshot taken at that match tick and replay to the end (the result is the replay's).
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
    d.stage = (s16)bot_stage_index(&s_content, MGAME_MELEE, 0);
    d.stage_game = MGAME_MELEE;
    d.pack = pack_hash;
    static const char *const names[2] = { "fox", "falco" };
    for (s32 p = 0; p < 2; p++) {
        s32 kind = melee_kind_from_name(names[p]);
        s32 ro = session_roster_find(&s_content, MGAME_MELEE, kind);
        d.slot[p].active = ro >= 0;
        d.slot[p].game = MGAME_MELEE;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].kind = (s16)kind;
    }
    fsession_start_loading(&s_run, &d);
    size_t sz = fsession_state_size();
    u8 *snap = malloc(sz);
    u8 *mid = malloc(sz);
    s32 mt = -1, t = 0, t_mid = -1;
    PadFrame ins[2000][SESSION_MAX_PLAYERS];
    memset(ins, 0, sizeof ins);
    SessionCommit commits[2000];
    bool has_commit[2000];
    memset(has_commit, 0, sizeof has_commit);
    for (int guard = 0; guard < 1500 && mt < (s_scn == 1 ? JAB_TICKS : TICKS); guard++, t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (s_run.st.phase == SESSION_MATCH) {
            mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
            if (s_scn == 0 && mt >= 10) in[0].sx = 127, in[1].sx = -127;   // Fox walks right, Falco left
            if (s_scn == 1 && mt >= 10) {   // Fox walks up to Falco, who stands, and jabs every 12 ticks
                const World *w0 = &s_run.sim.world;
                f32 dx = w0->entities[1].posture.pos.x - w0->entities[0].posture.pos.x;
                if (dx > 22.0f) in[0].sx = 127;
                else if (mt % 12 == 0) in[0].buttons = PAD_A;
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
        fsession_save(&s_run, snap);   // (the straight-through result)
        fsession_load(&s_run, mid);
        s32 mt2 = resim_from;
        for (s32 tt = t_mid; tt < t; tt++, mt2++) {
            if (mt2 < 2000 && has_commit[mt2]) fsession_apply_commits(&s_run, &commits[mt2], 1);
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
    s_falco_pct = w->entities[1].fighter.percent;
    for (s32 i = 0; i < w->nentities; i++) {
        u32 kind;
        const char *nm;
        if (!melee_fighter_info(w, &w->entities[i], &kind, &nm)) continue;
        const u8 *now = melee_attr_now(w, &w->entities[i]), *ship = melee_attr_shipped(w, &w->entities[i]);
        if (!strcmp(nm, "fox")) r.fox_x = w->entities[i].posture.pos.x, r.dash_now_fox = melee_attr_read(now, s_off, false), r.dash_shipped_fox = melee_attr_read(ship, s_off, false);
        if (!strcmp(nm, "falco")) r.falco_x = w->entities[i].posture.pos.x, r.dash_now_falco = melee_attr_read(now, s_off, false);
    }
    free(snap);
    free(mid);
    return r;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool given = false;
    for (int i = 1; i < argc; i++) given |= !strcmp(argv[i], "--iso"), gamedata_arg(&paths, argc, argv, &i);
    struct stat st;
    const char *dflt = SM_IMAGE_MELEE();
    if (!given && stat(dflt, &st) == 0) {
        char *av[3] = { argv[0], (char *)"--iso", (char *)dflt };
        int i = 1;
        gamedata_arg(&paths, 3, av, &i);
    }
    u32 games = gamedata_open(&paths, 1u << MGAME_MELEE);
    if (!(games & (1u << MGAME_MELEE))) {
        printf("SKIP: no Melee disc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    melee_tune_register();
    for (u32 i = 0, n = melee_attr_tunable_count(); i < n; i++) {
        const char *nm;
        u32 off;
        bool cnt;
        if (melee_attr_tunable(i, &nm, &off, &cnt) && !strcmp(nm, "walk_max_vel")) s_off = off;
    }
    s_kind_fox = (u32)melee_kind_from_name("fox");

    s_commit_key = SM_PK(SM_PK_MELEE_ATTR, s_off);
    printf("baseline\n");
    Result base = run(NULL, 0, -1, 0, -1);
    check(base.dash_now_fox == base.dash_shipped_fox && base.dash_shipped_fox > 0, "the attribute block reads as shipped");
    check(base.fox_x > 0 && base.falco_x < 0, "Fox walked right and Falco left");
    printf("  Fox x %.2f, Falco x %.2f; walk_max_vel %.4g\n", (double)base.fox_x, (double)base.falco_x, (double)base.dash_shipped_fox);

    printf("an edit committed in play\n");
    const f32 ship = base.dash_shipped_fox, doubled = ship * 2.0f;
    Result ed = run(NULL, 0, COMMIT_AT, doubled, -1);
    check(ed.dash_now_fox == doubled, "the block the sim reads has the edit");
    check(ed.dash_shipped_fox == ship, "the shipped block is untouched");
    check(ed.fox_x > base.fox_x + 1.0f, "Fox goes farther");
    check(ed.dash_now_falco == base.dash_now_falco, "Falco's block, another kind, is untouched (his position is not the test: Fox now walks into him)");

    printf("a pack with the same value\n");
    char root[160], user[200];
    snprintf(root, sizeof root, "/tmp/sm_meleetune_%d", (int)getpid());
    snprintf(user, sizeof user, "%s/user", root);
    sm_cache_mkdirs(user);
    char text[400];
    snprintf(text, sizeof text, "version = 1\nname = \"Fast Fox\"\ngame = \"melee\"\n[values]\n\"melee.attr.walk_max_vel@fox\" = %.9g\n", (double)doubled);
    char path[240];
    snprintf(path, sizeof path, "%s/fast-fox.toml", user);
    FILE *f = fopen(path, "wb");
    fputs(text, f);
    fclose(f);
    PackStore *ps = packstore_new(user, NULL, NULL);
    const PackEntry *pe = packlib_find_id(packstore_lib(ps), "fast-fox");
    check(pe && pe->n == 1, "the pack parses with Melee's own names");
    u64 H = pe ? pe->hash : 0;
    Result pk = run(ps, H, -1, 0, -1);
    check(pk.dash_now_fox == doubled && pk.dash_shipped_fox == ship, "the block reads the pack's value, the shipped one is untouched");
    check(pk.fox_x == ed.fox_x || (pk.fox_x - ed.fox_x < 0.01f && ed.fox_x - pk.fox_x < 0.01f), "Fox ends where the edit run left him");
    printf("  pack Fox x %.4f, edit Fox x %.4f\n", (double)pk.fox_x, (double)ed.fox_x);
    check(pk.dash_now_falco == base.dash_now_falco, "Falco's block is untouched by Fox's entry");
    check(pk.falco_x == ed.falco_x, "and Falco ends where the edit run left him (both routes give the same match)");

    printf("an edit over a pack\n");
    Result both = run(ps, H, COMMIT_AT, ship * 3.0f, -1);
    check(both.dash_now_fox == ship * 3.0f, "the edit wins over the pack");
    check(both.fox_x > ed.fox_x, "Fox goes farther than with the pack alone");

    printf("a rollback replays the commit\n");
    Result rb = run(NULL, 0, COMMIT_AT, doubled, 3);
    check(rb.ok, "restoring an earlier tick and replaying (with the commit) gives the same bytes");
    check(rb.fox_x == ed.fox_x, "and the same place as the straight run");

    // --- a hitbox argument: Fox's first jab, damage ---
    printf("a hitbox argument (Fox's jab)\n");
    s_scn = 1;
    Result jb = run(NULL, 0, -1, 0, -1);
    const World *w = &s_run.sim.world;
    MeleeMoveBox jab = { 0 };
    char jab_name[96] = "";
    bool found = false;
    for (u32 a = 0, n = melee_move_count(w, &w->entities[0]); a < n && !found; a++) {
        const char *nm = melee_move_name(w, &w->entities[0], a);
        if (!strstr(nm, "Attack11")) continue;
        MeleeMoveBox boxes[16];
        u32 nb = melee_move_boxes(w, &w->entities[0], a, boxes, 16);
        for (u32 i = 0; i < nb && !found; i++)
            if (boxes[i].op == MELEE_SOP_HITBOX) jab = boxes[i], found = true, snprintf(jab_name, sizeof jab_name, "%s", nm);
    }
    check(found, "Fox's first jab (Attack11) has a hitbox command in its script");
    printf("  %s: command at file offset 0x%x, damage %u, angle %u, kb base %u, kb growth %u\n", jab_name, (unsigned)jab.off,
           (unsigned)jab.base[MOVE_DAMAGE], (unsigned)jab.base[MOVE_ANGLE], (unsigned)jab.base[MOVE_KB_BASE], (unsigned)jab.base[MOVE_KB_GROWTH]);
    check(jb.ok && s_falco_pct > 0, "baseline: the jabs land on Falco");
    f32 base_pct = s_falco_pct;
    printf("  Falco took %.0f%%\n", (double)base_pct);
    const f32 new_dmg = (f32)jab.base[MOVE_DAMAGE] + 9.0f;
    s_commit_key = SM_PK(SM_PK_MELEE_MOVE, (jab.off >> 2) << 5 | MOVE_DAMAGE);
    run(NULL, 0, COMMIT_AT, new_dmg, -1);
    f32 edit_pct = s_falco_pct;
    printf("  with the jab's damage %u -> %.0f: Falco took %.0f%%\n", (unsigned)jab.base[MOVE_DAMAGE], (double)new_dmg, (double)edit_pct);
    check(edit_pct > base_pct, "committing a higher damage for that command: Falco takes more");
    {
        const MeleeMoveBox *bx = &jab;
        (void)bx;
        // the effective value the browser would show, in a match with the edit and one without
        check(melee_move_effective(&s_run.sim.world, &s_run.sim.world.entities[0], &jab, MOVE_DAMAGE) == (u32)new_dmg, "the browser reads the edited damage back");
    }
    // the same value in a pack
    char ptext[400];
    snprintf(ptext, sizeof ptext, "version = 1\nname = \"Strong Jab\"\n[values]\n\"melee.move.%x.damage@fox\" = %.0f\n", (unsigned)jab.off, (double)new_dmg);
    snprintf(path, sizeof path, "%s/strong-jab.toml", user);
    f = fopen(path, "wb");
    fputs(ptext, f);
    fclose(f);
    packstore_rescan(ps);
    const PackEntry *pj = packlib_find_id(packstore_lib(ps), "strong-jab");
    check(pj && pj->n == 1, "a pack names the command as melee.move.<offset>.damage");
    run(ps, pj ? pj->hash : 0, -1, 0, -1);
    printf("  the same value in a pack: Falco took %.0f%%\n", (double)s_falco_pct);
    check(s_falco_pct == edit_pct, "the pack gives exactly the same match as the edit");
    // a different command's value does not change this jab
    s_commit_key = SM_PK(SM_PK_MELEE_MOVE, ((jab.off + 4) >> 2) << 5 | MOVE_DAMAGE);
    run(NULL, 0, COMMIT_AT, 200.0f, -1);
    check(s_falco_pct == base_pct, "an edit for another command leaves it alone");
    // a rollback that replays the commit
    s_commit_key = SM_PK(SM_PK_MELEE_MOVE, (jab.off >> 2) << 5 | MOVE_DAMAGE);
    Result rbj = run(NULL, 0, COMMIT_AT, new_dmg, 3);
    check(rbj.ok && s_falco_pct == edit_pct, "a rollback that replays the commit gives the same bytes and the same damage");
    (void)jb;
    s_scn = 0;

    packstore_free(ps);
    char cmd[200];
    snprintf(cmd, sizeof cmd, "rm -rf %s", root);
    if (system(cmd)) {}
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
