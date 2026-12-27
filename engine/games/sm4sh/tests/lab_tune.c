// sm4sh_lab_tune — lab-mode commits to Smash 4's parameters (sm4sh_tune.c), no game data:
//   1. before the key spaces are registered a commit is refused; after, a fighter_param field, a common parameter, a vl value and a
//      hitbox argument are accepted, and the sim's floor holds (a kind, the stance flip, a slot or group that does not exist are
//      refused; a weight, a size, a count and a divisor are bounded; a NaN or infinity is refused);
//   2. names round trip (key -> name -> key, owner -> text -> owner), a pack written and parsed again is the same pack and its
//      value reaches the accessor, a malformed entry (an unknown name, an owner that is not a fighter) is skipped;
//   3. the accessors' slow paths: nothing committed reads the loaded value; a commit changes it for its fighter only, an
//      all-owners one for every fighter, the exact owner beats the all-owners one, a commit beats the pack, a vl value goes through
//      the group's layout; the result depends only on the World's table (a cleared table is the loaded value again);
//   4. the recorder lists what was read (name, owner as the fighter's name, shipped value) and the editor's range holds the shipped value.
//
//   build/sm4sh_lab_tune
#include <stdio.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_tune.h"
#include "sm_pack.h"
#include "sm_param.h"

static int s_fail;

static void expect(const char *what, double got, double want)
{
    bool ok = got == want;
    if (!ok) s_fail++;
    printf("  %s  %-70s got %g want %g\n", ok ? "PASS" : "FAIL", what, got, want);
}
#define check(cond, what) expect(what, (cond) ? 1 : 0, 1)

static Sim s_sim;   // (a World is embedded in a Sim: the accessors reach the pack through it)

#define FP(k) SM_PK(SM_PK_SM4SH_FP, k)
#define CP(k) SM_PK(SM_PK_SM4SH_CP, k)
#define VL(g, flat) SM_PK(SM_PK_SM4SH_FP, (1u << 23) | (u32)(g) << 16 | (u32)(flat))
#define MV(off, slot) SM_PK(SM_PK_SM4SH_MOVE, (u32)((off) >> 2) << 5 | (slot))

int main(void)
{
    World *w = &s_sim.world;
    const u32 mario = (u32)sm4sh_kind_by_name(sm4sh_kinds_for(SM4SH_NKINDS_V117), "mario"), fox = (u32)sm4sh_kind_by_name(sm4sh_kinds_for(SM4SH_NKINDS_V117), "fox");
    static ParamState p;
    f32 got = 0;

    printf("validation\n");
    expect("before registering: refused", sm_param_commit(&p, FP(SM4SH_FP_WALK_MAX), mario, 2.0F), SM_PC_BAD_SYM);
    sm4sh_tune_register();
    sm4sh_tune_register();   // (idempotent)
    expect("a fighter_param field", sm_param_commit(&p, FP(SM4SH_FP_WALK_MAX), mario, 2.0F), SM_PC_OK);
    expect("a common parameter", sm_param_commit(&p, CP(SM4SH_CP_PRECEDE), SM_PARAM_COMMON, 12.0F), SM_PC_OK);
    expect("a vl value (group 14, flat 2)", sm_param_commit(&p, VL(14, 2), fox, 0.5F), SM_PC_OK);
    expect("a hitbox argument", sm_param_commit(&p, MV(0x1c40, 0), fox, 9.0F), SM_PC_OK);
    expect("the kind field is refused", sm_param_commit(&p, FP(0), mario, 3.0F), SM_PC_BAD_SYM);
    expect("the stance flip is refused", sm_param_commit(&p, FP(SM4SH_FP_FLIP), mario, 1.0F), SM_PC_BAD_SYM);
    expect("a field past the entry is refused", sm_param_commit(&p, FP(400), mario, 1.0F), SM_PC_BAD_SYM);
    expect("a common value past the file is refused", sm_param_commit(&p, CP(1024), SM_PARAM_COMMON, 1.0F), SM_PC_BAD_SYM);
    expect("vl group 0 (the motions') is refused", sm_param_commit(&p, VL(0, 3), fox, 1.0F), SM_PC_BAD_SYM);
    expect("a hitbox slot that does not exist is refused", sm_param_commit(&p, MV(0x20, 16), fox, 1.0F), SM_PC_BAD_SYM);
    expect("NaN is refused", sm_param_commit(&p, FP(SM4SH_FP_WALK_MAX), mario, (f32)__builtin_nan("")), SM_PC_BAD_VALUE);
    expect("infinity is refused", sm_param_commit(&p, FP(SM4SH_FP_WALK_MAX), mario, (f32)__builtin_inf()), SM_PC_BAD_VALUE);
    sm_param_commit(&p, FP(SM4SH_FP_WALK_MAX), mario, 9.0e6F);
    sm_param_committed(&p, FP(SM4SH_FP_WALK_MAX), mario, &got);
    expect("a float clamps to +1e4", got, 1.0e4F);
    sm_param_commit(&p, FP(SM4SH_FP_WEIGHT), mario, -50.0F);
    sm_param_committed(&p, FP(SM4SH_FP_WEIGHT), mario, &got);
    expect("weight is at least 1 (the knockback divides by weight + 100)", got, 1.0F);
    sm_param_commit(&p, FP(SM4SH_FP_SIZE), mario, 0.0F);
    sm_param_committed(&p, FP(SM4SH_FP_SIZE), mario, &got);
    expect("size is at least 0.01", got, 0.01F);
    sm_param_commit(&p, FP(SM4SH_FP_JUMPS), mario, 3.4F);
    sm_param_committed(&p, FP(SM4SH_FP_JUMPS), mario, &got);
    expect("the jump count is a whole number", got, 3.0F);
    sm_param_commit(&p, FP(SM4SH_FP_JUMPS), mario, 99.0F);
    sm_param_committed(&p, FP(SM4SH_FP_JUMPS), mario, &got);
    expect("and at most 15", got, 15.0F);
    sm_param_commit(&p, CP(119), SM_PARAM_COMMON, 0.0F);
    sm_param_committed(&p, CP(119), SM_PARAM_COMMON, &got);
    expect("a common divisor (the ledge's intangibility ramp) is at least 0.01", got, 0.01F);
    sm_param_commit(&p, MV(0x1c40, 1), fox, 361.7F);
    sm_param_committed(&p, MV(0x1c40, 1), fox, &got);
    expect("an angle is a whole number", got, 362.0F);
    sm_param_commit(&p, MV(0x1c40, 0), fox, 99999.0F);
    sm_param_committed(&p, MV(0x1c40, 0), fox, &got);
    expect("a damage clamps to 1000", got, 1000.0F);

    printf("names\n");
    static const u32 keys[] = { FP(SM4SH_FP_WALK_MAX), FP(SM4SH_FP_WEIGHT), FP(300), CP(SM4SH_CP_PRECEDE), CP(577), VL(14, 2), VL(60, 699), MV(0x1c40, 0),
                                MV(0xB808, 12), MV(0x20, 15), MV(0x1c40, 5) | (1u << 23) };
    int names_ok = 1;
    for (u32 i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        const SmParamKeySpace *ks = sm_param_keyspace(keys[i] >> SM_PK_SHIFT);
        char nm[128];
        u32 idx = 0;
        if (!ks || !ks->name((keys[i] & 0xFFFFFFu), nm, sizeof nm) || !ks->index(nm, &idx) || idx != (keys[i] & 0xFFFFFFu)) {
            names_ok = 0;
            printf("    key %08x: name '%s' did not round trip\n", (unsigned)keys[i], nm);
        }
    }
    check(names_ok, "every key's name gives the key back");
    {
        char nm[128];
        u32 idx;
        const SmParamKeySpace *fpk = sm_param_keyspace(SM_PK_SM4SH_FP);
        fpk->name(SM4SH_FP_WEIGHT, nm, sizeof nm);
        printf("    weight is \"%s\"\n", nm);
        check(!strncmp(nm, "sm4sh.fp.33", 11), "a field's name carries its number first");
        check(fpk->index("sm4sh.fp.33.anything_else", &idx) && idx == 33, "the label after the number is not read back (a relabelled field keeps its entries)");
        check(!fpk->index("sm4sh.fp.0", &idx), "the kind field has no name to commit to");
        check(!fpk->index("sm4sh.vl.0.4", &idx), "nor does vl group 0");
        check(sm_param_keyspace(SM_PK_SM4SH_MOVE)->index("sm4sh.move.common.20.size", &idx) && idx == ((1u << 23) | (0x20u >> 2) << 5 | 5), "a common-file command's name");
        u32 o = 0;
        char ot[48];
        check(fpk->owner_index("mario", &o) && o == mario && fpk->owner_name(o, ot, sizeof ot) && !strcmp(ot, "mario"), "an owner is a fighter's name");
        check(fpk->owner_index("fox.w1", &o) && o == (fox | 2u << 8) && fpk->owner_name(o, ot, sizeof ot) && !strcmp(ot, "fox.w1"), "a weapon's boxes: fox.w1 is his second weapon");
        check(!fpk->owner_index("nobody", &o), "an unknown fighter is not an owner");
        check(!fpk->owner_name(SM_PARAM_COMMON, ot, sizeof ot), "the common owner is left to the pack's own 'common'");
    }

    printf("a pack\n");
    {
        SmPack pk;
        char err[160];
        const char *txt = "version = 1\nname = \"Heavy Mario\"\ngame = \"sm4sh\"\n[values]\n\"sm4sh.fp.33@mario\" = 150\n\"sm4sh.cp.0@common\" = 14\n"
                          "\"sm4sh.vl.14.2@fox\" = 0.25\n\"sm4sh.move.1c40.damage@fox\" = 12\n\"sm4sh.move.common.20.size@common\" = 4.5\n"
                          "\"sm4sh.fp.0@mario\" = 7\n\"sm4sh.nothing@mario\" = 1\n";
        check(sm_pack_parse(&pk, txt, strlen(txt), err, sizeof err) == 0, "the pack parses with Smash 4's own names");
        printf("    %u entries, %u skipped\n", (unsigned)pk.n, (unsigned)pk.skipped);
        expect("five entries read", pk.n, 5);
        expect("the kind field and an unknown name are skipped", pk.skipped, 2);
        {
            const char *bad = "version = 1\n[values]\n\"sm4sh.fp.33@nobody\" = 1\n";
            SmPack bp;
            check(sm_pack_parse(&bp, bad, strlen(bad), err, sizeof err) != 0 && bp.n == 0, "an owner that is not a fighter refuses the whole pack");
            const char *nan = "version = 1\n[values]\n\"sm4sh.fp.33@mario\" = nan\n";
            check(sm_pack_parse(&bp, nan, strlen(nan), err, sizeof err) != 0 || bp.n == 0, "so does a value that is not a number");
        }
        check(sm_pack_find(&pk, FP(SM4SH_FP_WEIGHT), mario, &got) && got == 150.0F, "a fighter_param value");
        check(sm_pack_find(&pk, VL(14, 2), fox, &got) && got == 0.25F, "a vl value");
        check(sm_pack_find(&pk, MV(0x20, 5) | (1u << 23), SM_PARAM_COMMON, &got) && got == 4.5F, "a common-file command's argument");
        char buf[2048];
        size_t n = sm_pack_write(&pk, buf, sizeof buf);
        SmPack back;
        check(n < sizeof buf && sm_pack_parse(&back, buf, n, err, sizeof err) == 0, "it writes and parses again");
        check(sm_pack_hash(&back) == sm_pack_hash(&pk) && back.n == pk.n, "to the same pack (same hash)");
        sm_pack_free(&back);

        printf("the accessors\n");
        static Sm4shChar c, c2;
        static f32 fpv[400], cpv[800], vlv[16], vlv2[16];
        static u8 isint[16];
        for (u32 i = 0; i < 400; i++) fpv[i] = (f32)i * 0.5F;
        for (u32 i = 0; i < 800; i++) cpv[i] = (f32)i;
        for (u32 i = 0; i < 16; i++) vlv[i] = 10.0F + (f32)i, vlv2[i] = 100.0F + (f32)i;
        static Sm4shVlGroup grp[20], grp2[20];
        grp[14] = (Sm4shVlGroup){ 4, 4, vlv, isint };
        grp2[14] = (Sm4shVlGroup){ 4, 4, vlv2, isint };
        c.base.kind = 3, c.tune_owner = mario, c.nfp = 400, c.ncp = 800, c.fp = fpv, c.cp = cpv, c.nvl = 20, c.vl = grp;
        c2.base.kind = 9, c2.tune_owner = fox, c2.nfp = 400, c2.ncp = 800, c2.fp = fpv, c2.cp = cpv, c2.nvl = 20, c2.vl = grp2;
        memset(&p, 0, sizeof p);
        expect("nothing committed: the loaded fp", sm4sh_tune_fp(w, NULL, &c, 33, fpv[33]), fpv[33]);
        expect("nothing committed: the loaded vl", sm4sh_vl(w, NULL, &c, 14, 6), 16.0);
        expect("a vl read outside the group is 0", sm4sh_vl(w, NULL, &c, 14, 16), 0.0);
        expect("and outside the groups", sm4sh_vl(w, NULL, &c, 40, 0), 0.0);
        sm_param_commit(&w->params, FP(33), mario, 120.0F);
        sm_param_commit(&w->params, CP(5), SM_PARAM_COMMON, 77.0F);
        sm_param_commit(&w->params, VL(14, 6), fox, 3.5F);
        expect("a commit changes the fp read", sm4sh_tune_fp(w, NULL, &c, 33, fpv[33]), 120.0);
        expect("another fighter's is untouched", sm4sh_tune_fp(w, NULL, &c2, 33, fpv[33]), fpv[33]);
        expect("another field is untouched", sm4sh_tune_fp(w, NULL, &c, 34, fpv[34]), fpv[34]);
        expect("a common commit", sm4sh_tune_cp(w, NULL, 5, cpv[5]), 77.0);
        expect("the common one reaches every fighter (it has no owner)", sm4sh_tune_cp(w, NULL, 5, cpv[5]), 77.0);
        expect("a vl commit changes that value for its fighter", sm4sh_vl(w, NULL, &c2, 14, 6), 3.5);
        expect("not another fighter's group", sm4sh_vl(w, NULL, &c, 14, 6), 16.0);
        expect("and not its neighbours", sm4sh_vl(w, NULL, &c2, 14, 7), 107.0);
        sm_param_commit(&w->params, FP(33), SM_PARAM_OWNER_ALL, 90.0F);
        expect("an all-owners commit reaches the others", sm4sh_tune_fp(w, NULL, &c2, 33, fpv[33]), 90.0);
        expect("the exact owner beats it", sm4sh_tune_fp(w, NULL, &c, 33, fpv[33]), 120.0);
        sm_param_commit_clear(&w->params, FP(33), mario);
        sm_param_commit_clear(&w->params, FP(33), SM_PARAM_OWNER_ALL);
        sm_param_commit_clear(&w->params, CP(5), SM_PARAM_COMMON);
        sm_param_commit_clear(&w->params, VL(14, 6), fox);
        expect("cleared: the loaded fp again", sm4sh_tune_fp(w, NULL, &c, 33, fpv[33]), fpv[33]);
        expect("cleared: the loaded vl again", sm4sh_vl(w, NULL, &c2, 14, 6), 106.0);
        s_sim.pack = &pk;
        expect("a pack's fp value", sm4sh_tune_fp(w, NULL, &c, 33, fpv[33]), 150.0);
        expect("a pack's common value", sm4sh_tune_cp(w, NULL, 0, cpv[0]), 14.0);
        expect("a pack's vl value", sm4sh_vl(w, NULL, &c2, 14, 2), 0.25);
        sm_param_commit(&w->params, FP(33), mario, 60.0F);
        expect("a commit beats the pack", sm4sh_tune_fp(w, NULL, &c, 33, fpv[33]), 60.0);
        s_sim.pack = NULL;
        sm_pack_free(&pk);
    }

    printf("the recorder\n");
    {
        static Sm4shChar c;
        static f32 fpv[400], cpv[8];
        for (u32 i = 0; i < 400; i++) fpv[i] = 1.0F + (f32)i;
        c.tune_owner = fox, c.nfp = 400, c.fp = fpv, c.ncp = 8, c.cp = cpv;
        memset(&w->params, 0, sizeof w->params);
        sm_param_enable(true);
        sm_param_clear();
        w->tick = 5;
        sm4sh_tune_fp(w, NULL, &c, SM4SH_FP_WEIGHT, fpv[SM4SH_FP_WEIGHT]);
        sm_param_commit(&w->params, FP(SM4SH_FP_WEIGHT), fox, 50.0F);
        w->tick = 6;
        f32 v = sm4sh_tune_fp(w, NULL, &c, SM4SH_FP_WEIGHT, fpv[SM4SH_FP_WEIGHT]);
        SmParamRec rec[8];
        u32 n = sm_param_recent(rec, 8);
        check(n == 1 && sm_param_game(rec[0].id) == SM_PARAM_GAME_SM4SH && sm_param_table(rec[0].id) == SM_PK_SM4SH_FP && sm_param_owner(rec[0].id) == fox,
              "one parameter listed, as Smash 4's fighter_param of Fox");
        expect("its last value is the edited one", rec[0].last, 50.0);
        expect("read on two ticks", rec[0].ticks, 2);
        f32 ship = 0, lo = 0, hi = 0;
        bool whole = true;
        check(sm4sh_tune_shipped(FP(SM4SH_FP_WEIGHT), fox, &ship) && ship == fpv[SM4SH_FP_WEIGHT], "the shipped value is what the data held before the edit");
        check(sm4sh_tune_range(FP(SM4SH_FP_WEIGHT), ship, &lo, &hi, &whole) && lo <= ship && ship <= hi && lo >= 1.0F && !whole, "the editor's range holds it, inside the sim's floor");
        check(sm4sh_tune_range(FP(SM4SH_FP_JUMPS), 2.0F, &lo, &hi, &whole) && whole && hi <= 15.0F, "a count's range is whole numbers within the sim's 15");
        (void)v;
        sm_param_enable(false);
        sm_param_clear();
    }

    printf("%s\n", s_fail ? "FAILED" : "all passed");
    return s_fail ? 1 : 0;
}
