// ultimate_tune — lab-mode commits to Ultimate's parameters (ult_tune.c), no game data:
//   1. a commit to the three key spaces (fighter_param, vl.prc, ATTACK arguments) is refused until Ultimate registers them, and for
//      an index that is not a tunable (a fighter_param value outside the allow-list, an ATTACK event past the 20-bit ordinal) or a
//      NaN; a float clamps into its range and a count is a whole number;
//   2. with nothing committed every accessor hands back its argument bit for bit (and notes nothing); a commit changes the read
//      on the tick it is applied; an exact fighter beats an all-fighters commit; another fighter's commit does not reach this one;
//      a commit beats a pack; the result depends only on the table (the same commits in any order, and a table restored by a
//      memcpy, give the same reads);
//   3. an ATTACK event is found by the pointer its script op hands out: the same script with other arguments is another event;
//   4. names round-trip (key <-> "ult.fp.walk_speed_max", "ult.move.3.damage", "ult.vl.<group>.<name>") and a pack with them
//      writes and parses back to the same entries.
//
//   build/ultimate_tune
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "sm_pack.h"
#include "sm_param.h"
#include "sm_sim.h"
#include "ult_acmd.h"
#include "ult_game.h"
#include "ult_tune.h"

static int s_fail;

static void expect(const char *what, double got, double want)
{
    bool ok = got == want || (got != got && want != want);
    if (!ok) s_fail++;
    printf("  %s  %-70s got %g want %g\n", ok ? "PASS" : "FAIL", what, got, want);
}
#define check(cond, what) expect(what, (cond) ? 1 : 0, 1)

static f32 fp_of(const char *name, f32 *lo, f32 *hi)
{
    for (u32 i = 0; i < ult_tune_fp_count(); i++) {
        const char *n;
        bool whole;
        f32 l, h;
        if (ult_tune_fp_info(i, &n, &whole, &l, &h) && !strcmp(n, name)) return *lo = l, *hi = h, (f32)i;
    }
    return -1.0F;
}

static Sim s_sim;
static MatchAssets s_assets;
static UltChar s_fox, s_mario;
static Entity s_efox, s_emario;
static Script s_script;
static Script *s_scripts[4];
static u32 s_words[128];

static u32 pair_hi(u32 tag) { return tag << 24; }

static u32 build_attack_script(f32 damage, u32 angle)
{
    u32 *w = s_words;
    u32 n = 0;
    w[n++] = SM_SCRIPT_HDR(SOP_GAME, 1 + 3 + 2 * 23);
    w[n++] = ULT_SOP_HITBOX;
    w[n++] = ult_crc32("macros::ATTACK", 14);
    w[n++] = ULT_NO_TARGET;
    w[n++] = 0;
    for (u32 k = 0; k < 23; k++) {   // argument k: 0 self, 1 id, 2 part, 3 bone, 4 damage, 5 angle, ...
        u32 tag = k == 0 ? ULT_ARG_SELF : k == 4 ? ULT_ARG_FLOAT : k >= 13 && k <= 15 ? ULT_ARG_NONE : ULT_ARG_INT, lo = 0;
        if (k == 4) memcpy(&lo, &damage, 4);
        if (k == 5) lo = angle;
        if (k == 6) lo = 100;
        w[n++] = pair_hi(tag);
        w[n++] = lo;
    }
    s_script.name = "game_attack11";
    s_script.nwords = n;
    s_script.words = w;
    return n;
}

int main(void)
{
    const u32 FOX = 6, MARIO = 0;
    s_sim.magic = SIM_MAGIC;
    s_sim.assets = &s_assets;
    World *w = &s_sim.world;
    s_scripts[1] = &s_script;
    s_assets.scripts = (const Script **)s_scripts;
    s_assets.nscripts = 2;
    s_fox.base.kind = (s32)FOX, s_fox.base.name = "fox";
    s_mario.base.kind = (s32)MARIO, s_mario.base.name = "mario";
    s_assets.chars[0] = &s_fox.base, s_assets.chars[1] = &s_mario.base;
    s_efox.fighter.chr = 0, s_emario.fighter.chr = 1;

    printf("validation\n");
    ParamState p;
    memset(&p, 0, sizeof p);
    f32 lo, hi;
    const u32 walk = (u32)fp_of("walk_speed_max", &lo, &hi);
    const u32 jumps = (u32)fp_of("jump_count_max", &lo, &hi);
    check((s32)walk >= 0 && (s32)jumps >= 0, "the allow-list has walk_speed_max and jump_count_max");
    expect("before registering: refused", sm_param_commit(&p, ult_tune_fp_key(walk), FOX, 2.0F), SM_PC_BAD_SYM);
    ult_tune_register();
    expect("after registering: accepted", sm_param_commit(&p, ult_tune_fp_key(walk), FOX, 2.0F), SM_PC_OK);
    expect("a value outside the allow-list is refused", sm_param_commit(&p, ult_tune_fp_key(ult_tune_fp_count()), FOX, 1.0F), SM_PC_BAD_SYM);
    expect("NaN is refused", sm_param_commit(&p, ult_tune_fp_key(walk), FOX, NAN), SM_PC_BAD_VALUE);
    expect("an infinity is refused", sm_param_commit(&p, ult_tune_vl_key(5), FOX, INFINITY), SM_PC_BAD_VALUE);
    expect("an ATTACK event no fighter has is accepted (it reads nowhere)", sm_param_commit(&p, SM_PK(SM_PK_ULT_MOVE, (1u << 24) - 1), FOX, 1.0F), SM_PC_OK);
    f32 got = 0;
    sm_param_commit(&p, ult_tune_fp_key(walk), FOX, 5000.0F);
    sm_param_committed(&p, ult_tune_fp_key(walk), FOX, &got);
    fp_of("walk_speed_max", &lo, &hi);
    expect("a float clamps to its range", got, hi);
    sm_param_commit(&p, ult_tune_fp_key(jumps), FOX, 3.4F);
    sm_param_committed(&p, ult_tune_fp_key(jumps), FOX, &got);
    expect("a count is a whole number", got, 3.0F);
    sm_param_commit(&p, ult_tune_fp_key(jumps), FOX, 99.0F);
    sm_param_committed(&p, ult_tune_fp_key(jumps), FOX, &got);
    fp_of("jump_count_max", &lo, &hi);
    expect("a count clamps to its range", got, hi);
    sm_param_commit(&p, ult_tune_vl_key(77), FOX, -5000.0F);
    sm_param_committed(&p, ult_tune_vl_key(77), FOX, &got);
    expect("a vl.prc value clamps to -1000", got, -1000.0F);
    sm_param_commit(&p, ult_tune_move_key(2, ULT_MV_ANGLE), FOX, 45.6F);
    sm_param_committed(&p, ult_tune_move_key(2, ULT_MV_ANGLE), FOX, &got);
    expect("an angle is a whole number", got, 46.0F);
    sm_param_commit(&p, ult_tune_move_key(2, ULT_MV_DAMAGE), FOX, -3.0F);
    sm_param_committed(&p, ult_tune_move_key(2, ULT_MV_DAMAGE), FOX, &got);
    expect("a damage clamps to 0", got, 0.0F);

    printf("the accessors with nothing committed\n");
    memset(w, 0, sizeof *w);
    const u64 h_walk = ult_hash40("walk_speed_max");
    const f32 shipped = 1.523F;
    f32 r = ult_tune_fp(w, NULL, &s_fox, h_walk, shipped);
    check(memcmp(&r, &shipped, 4) == 0, "fighter_param: the table's value, bit for bit");
    const u64 vkey = ult_vl_key(ult_hash40("param_special_n"), ult_hash40("speed"));
    r = ult_tune_vl(w, NULL, &s_fox, vkey, 0.1F);
    check(r == 0.1F, "vl.prc: the table's value, bit for bit");
    build_attack_script(5.0F, 361);
    const u32 *ev0 = &s_words[2];
    r = ult_tune_move(w, &s_efox, ev0, ULT_MV_DAMAGE, 5.0F);
    check(r == 5.0F, "ATTACK: the script's literal");

    printf("a commit\n");
    ParamState *ps = &w->params;
    sm_param_commit(ps, ult_tune_fp_key(walk), FOX, 2.5F);
    expect("fighter_param: the committed value", ult_tune_fp(w, NULL, &s_fox, h_walk, shipped), 2.5F);
    expect("another fighter is untouched", ult_tune_fp(w, NULL, &s_mario, h_walk, shipped), shipped);
    sm_param_commit(ps, ult_tune_fp_key(walk), SM_PARAM_OWNER_ALL, 3.5F);
    expect("an exact fighter beats an all-fighters commit", ult_tune_fp(w, NULL, &s_fox, h_walk, shipped), 2.5F);
    expect("an all-fighters commit reaches the others", ult_tune_fp(w, NULL, &s_mario, h_walk, shipped), 3.5F);
    expect("a name that is not in the allow-list passes through", ult_tune_fp(w, NULL, &s_fox, ult_hash40("height"), 16.0F), 16.0F);
    ult_tune_vl_note(ult_hash40("param_special_n"), 0, ult_hash40("speed"), vkey);
    char nm[128];
    u32 vidx = 0;
    {
        const SmParamKeySpace *ks = sm_param_keyspace(SM_PK_ULT_VL);
        check(ks && ks->index("ult.vl.param_special_n.speed", &vidx), "a vl name parses to its index");
        sm_param_commit(ps, ult_tune_vl_key(vidx), FOX, 0.75F);
        expect("vl.prc: the committed value", ult_tune_vl(w, NULL, &s_fox, vkey, 0.1F), 0.75F);
        expect("vl.prc: another entry is untouched", ult_tune_vl(w, NULL, &s_fox, ult_vl_key(ult_hash40("param_special_n"), ult_hash40("life")), 80.0F), 80.0F);
        u32 back = 0;   // (without the label file a name is the hash: "ult.vl.0x<group>.0x<name>"; either text gives the index)
        check(ks->name(vidx, nm, sizeof nm) && !strncmp(nm, "ult.vl.", 7) && ks->index(nm, &back) && back == vidx, "the index names itself, and the name parses back to it");
    }
    // the event: found by the script op's pointer
    sm_param_commit(ps, ult_tune_move_key(0, ULT_MV_DAMAGE), FOX, 12.0F);
    s_fox.nmotions = 1;
    UltMotionDef md;
    memset(&md, 0, sizeof md);
    md.game = 1;
    s_fox.motions = &md;
    expect("ATTACK: the committed damage (event 0 of the fighter)", ult_tune_move(w, &s_efox, ev0, ULT_MV_DAMAGE, 5.0F), 12.0F);
    expect("ATTACK: another slot of the same event keeps the script's", ult_tune_move(w, &s_efox, ev0, ULT_MV_BKB, 40.0F), 40.0F);
    expect("ATTACK: a pointer that is no event keeps the script's", ult_tune_move(w, &s_efox, &s_words[3], ULT_MV_DAMAGE, 5.0F), 5.0F);
    expect("ATTACK: another fighter has no such event", ult_tune_move(w, &s_emario, ev0, ULT_MV_DAMAGE, 5.0F), 5.0F);
    expect("the browser counts the fighter's events", ult_tune_ev_count(w, &s_efox), 1);
    UltTuneEv info;
    check(ult_tune_ev_info(w, &s_efox, 0, &info) && !strcmp(info.script, "game_attack11") && info.has[ULT_MV_DAMAGE] && info.base[ULT_MV_DAMAGE] == 5.0F &&
              info.base[ULT_MV_ANGLE] == 361.0F && info.base[ULT_MV_KBG] == 100.0F && !info.has[ULT_MV_X2],
          "and shows its literals (damage 5, angle 361, growth 100), no capsule");
    expect("the browser's current value is the edit", ult_tune_ev_now(w, &s_efox, 0, ULT_MV_DAMAGE), 12.0F);

    printf("a pack, the table, and order\n");
    ParamState q;
    memset(&q, 0, sizeof q);
    SmPack pk;
    memset(&pk, 0, sizeof pk);
    sm_pack_set(&pk, ult_tune_fp_key(walk), FOX, 1.9F);
    s_sim.pack = &pk;
    memset(&w->params, 0, sizeof w->params);
    expect("a pack's value", ult_tune_fp(w, NULL, &s_fox, h_walk, shipped), 1.9F);
    sm_param_commit(&w->params, ult_tune_fp_key(walk), FOX, 2.2F);
    expect("a commit beats the pack", ult_tune_fp(w, NULL, &s_fox, h_walk, shipped), 2.2F);
    expect("the pack still reaches a fighter the commit does not", ult_tune_fp(w, NULL, &s_mario, h_walk, shipped), shipped);
    sm_param_commit(&q, ult_tune_fp_key(walk), FOX, 2.2F);
    sm_param_commit(&q, ult_tune_fp_key(jumps), FOX, 3.0F);
    ParamState q2;
    memset(&q2, 0, sizeof q2);
    sm_param_commit(&q2, ult_tune_fp_key(jumps), FOX, 3.0F);
    sm_param_commit(&q2, ult_tune_fp_key(walk), FOX, 2.2F);
    check(memcmp(&q, &q2, sizeof q) == 0, "the same commits in another order are the same bytes");
    ParamState saved = w->params;   // a rollback restores the table and with it every read
    sm_param_commit(&w->params, ult_tune_fp_key(walk), FOX, 4.0F);
    expect("after a later commit", ult_tune_fp(w, NULL, &s_fox, h_walk, shipped), 4.0F);
    w->params = saved;
    expect("after restoring the table", ult_tune_fp(w, NULL, &s_fox, h_walk, shipped), 2.2F);
    s_sim.pack = NULL;

    printf("names and a pack file\n");
    {
        const SmParamKeySpace *kf = sm_param_keyspace(SM_PK_ULT_FP), *km = sm_param_keyspace(SM_PK_ULT_MOVE);
        u32 i = 0;
        check(kf->name(walk, nm, sizeof nm) && !strcmp(nm, "ult.fp.walk_speed_max") && kf->index(nm, &i) && i == walk, "fighter_param: name and back");
        check(km->name(3u << 4 | ULT_MV_DAMAGE, nm, sizeof nm) && !strcmp(nm, "ult.move.3.damage") && km->index(nm, &i) && i == (3u << 4 | ULT_MV_DAMAGE), "ATTACK: name and back");
        check(!km->index("ult.move.3.nonsense", &i) && !kf->index("ult.fp.nonsense", &i), "an unknown name is refused");
        check(kf->owner_name(FOX, nm, sizeof nm) && !strcmp(nm, "fox") && kf->owner_index("mario", &i) && i == MARIO, "owners are the fighters' names");
        SmPack a, b;
        memset(&a, 0, sizeof a);
        snprintf(a.name, sizeof a.name, "t");
        sm_pack_set(&a, ult_tune_fp_key(walk), FOX, 2.0F);
        sm_pack_set(&a, ult_tune_move_key(3, ULT_MV_DAMAGE), MARIO, 7.0F);
        sm_pack_set(&a, ult_tune_vl_key(vidx), FOX, 0.5F);
        char text[2048], err[160];
        size_t len = sm_pack_write(&a, text, sizeof text);
        check(len < sizeof text && strstr(text, "ult.fp.walk_speed_max@fox") && strstr(text, "ult.move.3.damage@mario") && strstr(text, "ult.vl.") && strstr(text, "@fox"),
              "the pack file names every key and owner");
        check(sm_pack_parse(&b, text, len, err, sizeof err) == 0 && b.n == 3 && sm_pack_hash(&a) == sm_pack_hash(&b), "it parses back to the same pack");
        f32 v;
        check(sm_pack_find(&b, ult_tune_move_key(3, ULT_MV_DAMAGE), MARIO, &v) && v == 7.0F, "with its value for its owner");
        sm_pack_free(&a);
        sm_pack_free(&b);
    }
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
