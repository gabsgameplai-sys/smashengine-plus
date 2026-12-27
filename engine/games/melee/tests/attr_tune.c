// melee_attr_tune — lab-mode commits to Melee's fighter attributes (melee_tune.c), no game data:
//   1. a commit to the attribute block is refused until Melee registers its key space, and for an offset that is not a
//      tunable (a non-physics word: the hit-spark variant, a bone index, a mask byte); a float clamps to +-1000, a count to a small whole number;
//   2. a patched copy carries the committed value through the game's own accessors and leaves every other byte, and the
//      source block, alone; with nothing committed for the fighter the block is returned untouched (false);
//   3. an exact kind beats an all-kinds commit; another fighter's commit does not reach this one;
//   4. the result depends only on the table (the same commits in another order give the same bytes).
//
//   build/melee_attr_tune
#include <stdio.h>
#include <string.h>

#include "melee_game.h"
#include "sm_pack.h"
#include "sm_param.h"

static int s_fail;

static void expect(const char *what, double got, double want)
{
    bool ok = got == want;
    if (!ok) s_fail++;
    printf("  %s  %-62s got %g want %g\n", ok ? "PASS" : "FAIL", what, got, want);
}

#define K(field_off) SM_PK(SM_PK_MELEE_ATTR, field_off)

#define check(cond, what) expect(what, (cond) ? 1 : 0, 1)

static void put_f32(u8 *p, float f)
{
    u32 u;
    memcpy(&u, &f, 4);
    p[0] = (u8)(u >> 24), p[1] = (u8)(u >> 16), p[2] = (u8)(u >> 8), p[3] = (u8)u;
}

int main(void)
{
    enum { OFF_WALK_MAX = 0x8, OFF_FRICTION = 0x18, OFF_MAX_JUMPS = 0x58, OFF_HIT_SPARK = 0xA0, OFF_CAMERA_BONE = 0x16C, OFF_THROW_MASK = 0x180 };
    static ParamState p, q;
    static u8 base[ftCo_DatAttrs_SIZE], out[ftCo_DatAttrs_SIZE], out2[ftCo_DatAttrs_SIZE], before[ftCo_DatAttrs_SIZE];
    for (u32 i = 0; i + 4 <= sizeof base; i += 4) put_f32(base + i, 1.0F + (float)i);   // distinct words
    memset(base + OFF_MAX_JUMPS, 0, 4), base[OFF_MAX_JUMPS + 3] = 2;                     // max_jumps = 2 (an integer word)
    memcpy(before, base, sizeof base);
    const u32 fox = 1, falco = 20;

    printf("validation\n");
    expect("before registering: refused", sm_param_commit(&p, K(OFF_WALK_MAX), fox, 2.0F), SM_PC_BAD_SYM);
    melee_tune_register();
    expect("after registering: accepted", sm_param_commit(&p, K(OFF_WALK_MAX), fox, 2.0F), SM_PC_OK);
    expect("a non-tunable word is refused", sm_param_commit(&p, K(OFF_HIT_SPARK), fox, 1.0F), SM_PC_BAD_SYM);
    expect("a bone index is refused", sm_param_commit(&p, K(OFF_CAMERA_BONE), fox, 1.0F), SM_PC_BAD_SYM);
    expect("a mask byte is refused", sm_param_commit(&p, K(OFF_THROW_MASK), fox, 1.0F), SM_PC_BAD_SYM);
    expect("an offset past the block is refused", sm_param_commit(&p, K(0x400), fox, 1.0F), SM_PC_BAD_SYM);
    f32 got = 0;
    sm_param_commit(&p, K(OFF_FRICTION), fox, 5000.0F);
    sm_param_committed(&p, K(OFF_FRICTION), fox, &got);
    expect("a float clamps to +1000", got, 1000.0F);
    sm_param_commit(&p, K(OFF_MAX_JUMPS), fox, 3.4F);
    sm_param_committed(&p, K(OFF_MAX_JUMPS), fox, &got);
    expect("a count is a whole number", got, 3.0F);
    sm_param_commit(&p, K(OFF_MAX_JUMPS), fox, 99.0F);
    sm_param_committed(&p, K(OFF_MAX_JUMPS), fox, &got);
    expect("a count clamps to 16", got, 16.0F);
    sm_param_commit_clear(&p, K(OFF_FRICTION), fox);
    sm_param_commit(&p, K(OFF_MAX_JUMPS), fox, 4.0F);

    printf("the patched copy\n");
    expect("nothing committed for another kind: untouched", melee_attr_patch(&p, falco, base, out), 0);
    expect("committed for this kind: patched", melee_attr_patch(&p, fox, base, out), 1);
    expect("walk_max_vel through the accessor", ftCo_DatAttrs_walk_max_vel(out), 2.0);
    expect("max_jumps through the accessor", ftCo_DatAttrs_max_jumps(out), 4.0);
    expect("the source block is unchanged", memcmp(base, before, sizeof base) == 0, 1);
    int others = 1;
    for (u32 i = 0; i < sizeof base; i++)
        if (!(i >= OFF_WALK_MAX && i < OFF_WALK_MAX + 4) && !(i >= OFF_MAX_JUMPS && i < OFF_MAX_JUMPS + 4) && out[i] != base[i]) others = 0;
    expect("every other byte is the same", others, 1);

    printf("owners and order\n");
    memset(&p, 0, sizeof p), memset(&q, 0, sizeof q);
    sm_param_commit(&p, K(OFF_WALK_MAX), SM_PARAM_OWNER_ALL, 3.0F);
    sm_param_commit(&p, K(OFF_WALK_MAX), fox, 4.0F);
    sm_param_commit(&q, K(OFF_WALK_MAX), fox, 4.0F);
    sm_param_commit(&q, K(OFF_WALK_MAX), SM_PARAM_OWNER_ALL, 3.0F);
    melee_attr_patch(&p, fox, base, out), melee_attr_patch(&q, fox, base, out2);
    expect("an exact kind beats an all-kinds commit", ftCo_DatAttrs_walk_max_vel(out), 4.0);
    expect("commit order does not change the result", memcmp(out, out2, sizeof out) == 0, 1);
    melee_attr_patch(&p, falco, base, out);
    expect("another kind gets the all-kinds value", ftCo_DatAttrs_walk_max_vel(out), 3.0);

    printf("a match's pack under the edits\n");
    {
        SmPack pk;
        memset(&pk, 0, sizeof pk);
        sm_pack_set(&pk, K(OFF_WALK_MAX), SM_PARAM_OWNER_ALL, 5.0F);
        sm_pack_set(&pk, K(OFF_WALK_MAX), fox, 6.0F);
        sm_pack_set(&pk, K(OFF_MAX_JUMPS), falco, 3.0F);
        ParamState none;
        memset(&none, 0, sizeof none);
        const u8 *r = melee_attr_resolve(&pk, &none, fox, base);
        check(r != base && ftCo_DatAttrs_walk_max_vel(r) == 6.0F, "the pack's exact kind: fox walks at 6");
        check(melee_attr_resolve(&pk, &none, fox, base) == r, "the pack's block is built once and kept (the same pointer)");
        r = melee_attr_resolve(&pk, &none, falco, base);
        check(ftCo_DatAttrs_walk_max_vel(r) == 5.0F && ftCo_DatAttrs_max_jumps(r) == 3, "another kind: the all-kinds value, and its own max_jumps");
        check(memcmp(base, before, sizeof base) == 0, "the data is untouched");
        check(melee_attr_resolve(&pk, NULL, 7, base) != base, "a kind the all-kinds entry reaches is patched");
        SmPack empty;
        memset(&empty, 0, sizeof empty);
        check(melee_attr_resolve(&empty, &none, fox, base) == base && melee_attr_resolve(NULL, NULL, fox, base) == base, "no pack and no edits: the data itself");
        static ParamState ed;
        memset(&ed, 0, sizeof ed);
        sm_param_commit(&ed, K(OFF_WALK_MAX), fox, 9.0F);
        r = melee_attr_resolve(&pk, &ed, fox, base);
        check(ftCo_DatAttrs_walk_max_vel(r) == 9.0F, "an edit goes over the pack");
        r = melee_attr_resolve(&pk, &ed, falco, base);
        check(ftCo_DatAttrs_walk_max_vel(r) == 5.0F, "...for its own fighter only");
        SmPack pk2;
        memset(&pk2, 0, sizeof pk2);
        sm_pack_set(&pk2, K(OFF_WALK_MAX), fox, 1.0F);
        check(ftCo_DatAttrs_walk_max_vel(melee_attr_resolve(&pk2, &none, fox, base)) == 1.0F, "another pack: its own values, the cache starts over");
        sm_pack_free(&pk), sm_pack_free(&pk2);
    }

    printf("the browser's field list\n");
    {
        const u32 n = melee_attr_tunable_count();
        check(n == 93, "93 tunable fields: the 91 floats and the two counts");
        bool ok = true, uniq = true, sane = true;
        for (u32 i = 0; i < n; i++) {
            const char *nm, *nm2;
            u32 off, off2;
            bool cnt, cnt2;
            if (!melee_attr_tunable(i, &nm, &off, &cnt)) {
                ok = false;
                continue;
            }
            f32 probe = 1.0F;
            static ParamState tmp;
            memset(&tmp, 0, sizeof tmp);
            if (sm_param_commit(&tmp, K(off), 1, probe) != SM_PC_OK) ok = false;   // every listed field takes a commit
            for (u32 j = 0; j < i; j++)
                if (melee_attr_tunable(j, &nm2, &off2, &cnt2) && (off2 == off || !strcmp(nm, nm2))) uniq = false;
            if (cnt != (off == OFF_MAX_JUMPS || off == 0x98)) sane = false;
        }
        check(ok, "every listed field is accepted by a commit");
        check(uniq, "names and offsets are unique");
        check(sane, "exactly max_jumps and rapid_jab_window are counts");
        const char *nm;
        u32 off;
        bool cnt;
        check(!melee_attr_tunable(n, &nm, &off, &cnt), "past the end: none");
        check(melee_attr_read(base, OFF_WALK_MAX, false) == ftCo_DatAttrs_walk_max_vel(base) && melee_attr_read(base, OFF_MAX_JUMPS, true) == 2.0f,
              "melee_attr_read agrees with the generated accessors (a float and a count)");
    }

    printf("move parameters (hitbox arguments)\n");
    {
        const u32 off = 0x1c40;
#define MK(o, slot) SM_PK(SM_PK_MELEE_MOVE, ((o) >> 2) << 5 | (slot))
        static ParamState ps;
        memset(&ps, 0, sizeof ps);
        f32 got = 0;
        check(sm_param_commit(&ps, MK(off, MOVE_DAMAGE), fox, 12.4F) == SM_PC_OK && sm_param_committed(&ps, MK(off, MOVE_DAMAGE), fox, &got) && got == 12.0F,
              "a damage commit is accepted and made a whole number");
        sm_param_commit(&ps, MK(off, MOVE_DAMAGE), fox, 5000.0F);
        sm_param_committed(&ps, MK(off, MOVE_DAMAGE), fox, &got);
        check(got == 1023.0F, "damage clamps to its 10-bit field");
        sm_param_commit(&ps, MK(off, MOVE_ANGLE), fox, -3.0F);
        sm_param_committed(&ps, MK(off, MOVE_ANGLE), fox, &got);
        check(got == 0.0F, "an unsigned argument cannot go below 0");
        sm_param_commit(&ps, MK(off, MOVE_SHIELD_DAMAGE), fox, -3.0F);
        sm_param_committed(&ps, MK(off, MOVE_SHIELD_DAMAGE), fox, &got);
        check(got == -3.0F, "a signed one can");
        check(sm_param_commit(&ps, SM_PK(SM_PK_MELEE_MOVE, (off >> 2) << 5 | 15), fox, 1.0F) == SM_PC_BAD_SYM, "a slot past the last is refused");

        SmPack pk;
        memset(&pk, 0, sizeof pk);
        sm_pack_set(&pk, MK(off, MOVE_DAMAGE), SM_PARAM_OWNER_ALL, 7.0F);
        sm_pack_set(&pk, MK(off, MOVE_DAMAGE), falco, 9.0F);
        sm_pack_set(&pk, MK(off, MOVE_KB_BASE), fox, 40.0F);
        ParamState none;
        memset(&none, 0, sizeof none);
        check(melee_move_lookup(&pk, &none, fox, off, MOVE_DAMAGE, &got) && got == 7.0F, "the pack's all-kinds value");
        check(melee_move_lookup(&pk, &none, falco, off, MOVE_DAMAGE, &got) && got == 9.0F, "the pack's exact kind beats it");
        check(melee_move_lookup(&pk, &ps, fox, off, MOVE_DAMAGE, &got) && got == 1023.0F, "an edit beats the pack");
        check(melee_move_lookup(&pk, &ps, falco, off, MOVE_DAMAGE, &got) && got == 9.0F, "...for its own fighter only");
        check(melee_move_lookup(&pk, &none, fox, off, MOVE_KB_BASE, &got) && got == 40.0F, "another argument of the command");
        check(!melee_move_lookup(&pk, &none, fox, off + 4, MOVE_DAMAGE, &got), "another command: none");
        check(!melee_move_lookup(NULL, NULL, fox, off, MOVE_DAMAGE, &got), "no pack and no edits: none");

        const char *text = "version = 1\n[values]\n"
                           "\"melee.move.1c40.damage@fox\" = 14\n"
                           "\"melee.move.1c40.kb_base\" = 33\n"
                           "\"melee.move.1c41.damage@fox\" = 1\n"       // not word aligned: skipped
                           "\"melee.move.1c40.nothing@fox\" = 1\n";     // no such slot: skipped
        SmPack parsed;
        char err[160];
        check(sm_pack_parse(&parsed, text, strlen(text), err, sizeof err) == 0 && parsed.n == 2 && parsed.skipped == 2, "a pack names a hitbox argument as melee.move.<offset>.<slot>");
        check(melee_move_lookup(&parsed, &none, fox, 0x1c40, MOVE_DAMAGE, &got) && got == 14.0F, "and it resolves to the same key");
        char out_text[400];
        size_t ol = sm_pack_write(&parsed, out_text, sizeof out_text);
        check(strstr(out_text, "\"melee.move.1c40.damage@fox\" = 14") != NULL, "written back with its name");
        SmPack back;
        check(sm_pack_parse(&back, out_text, ol, err, sizeof err) == 0 && sm_pack_hash(&back) == sm_pack_hash(&parsed), "and read again to the same pack");
        check(!strcmp(melee_move_slot_name(MOVE_KB_GROWTH), "kb_growth"), "slot names");
        sm_pack_free(&back), sm_pack_free(&parsed), sm_pack_free(&pk);
    }

    printf("pack names\n");
    {
        SmPack pk;
        char err[160];
        const char *text =
            "version = 1\n[values]\n"
            "\"melee.attr.walk_max_vel@fox\" = 2.5\n"
            "\"melee.attr.max_jumps\" = 3\n"
            "\"melee.attr.hit_spark_variant@fox\" = 1\n"   // not a tunable: skipped
            "\"melee.attr.no_such_field@fox\" = 1\n";      // unknown: skipped
        expect("parses", sm_pack_parse(&pk, text, strlen(text), err, sizeof err), 0);
        expect("two entries, two skipped", pk.n == 2 && pk.skipped == 2, 1);
        f32 v = 0;
        expect("the fighter's name is its owner", sm_pack_find(&pk, K(OFF_WALK_MAX), fox, &v) && v == 2.5F, 1);
        expect("another fighter has none", sm_pack_find(&pk, K(OFF_WALK_MAX), falco, &v), 0);
        expect("no owner: every fighter", sm_pack_find(&pk, K(OFF_MAX_JUMPS), falco, &v) && v == 3.0F, 1);
        char out_text[512];
        size_t n = sm_pack_write(&pk, out_text, sizeof out_text);
        expect("writes the names back", strstr(out_text, "\"melee.attr.walk_max_vel@fox\" = 2.5") != NULL, 1);
        SmPack back;
        expect("and reads them again", sm_pack_parse(&back, out_text, n, err, sizeof err), 0);
        expect("same hash", sm_pack_hash(&back) == sm_pack_hash(&pk), 1);
        sm_pack_free(&back);
        sm_pack_free(&pk);
        const char *bad = "version = 1\n[values]\n\"melee.attr.walk_max_vel@nobody\" = 1\n";
        expect("an unknown fighter fails the load", sm_pack_parse(&pk, bad, strlen(bad), err, sizeof err), -1);
    }

    printf("%s\n", s_fail ? "FAILED" : "all passed");
    return s_fail ? 1 : 0;
}
