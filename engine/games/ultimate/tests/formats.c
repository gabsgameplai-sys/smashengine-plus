// ultimate_formats — the Ultimate importer's parsers on synthetic inputs (no game data needed):
// hash40, a hand-built .prc, and the ACMD prototype's control flow on a hand-written script.
#include <stdio.h>
#include <string.h>

#include "ult_acmd.h"
#include "ult_hash.h"
#include "ult_prc.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

static void w32(u8 *p, u32 v) { p[0] = (u8)v, p[1] = (u8)(v >> 8), p[2] = (u8)(v >> 16), p[3] = (u8)(v >> 24); }
static void w64(u8 *p, u64 v) { w32(p, (u32)v), w32(p + 4, (u32)(v >> 32)); }

static void test_hash40(void)
{
    // motion_list.bin starts with hash40("motion") = 0x06f5fea1e8 (bytes e8 a1 fe f5 06 ...).
    CHECK(ult_hash40("motion") == 0x06f5fea1e8ull);
    CHECK(ult_hash40_len(ult_hash40("fighter_kind_fox")) == 16);
    CHECK(ult_crc32("123456789", 9) == 0xCBF43926u);   // the CRC-32 check value
    UltLabels *l = ult_labels_new();
    u64 h = ult_labels_add(l, "walk_speed_max");
    CHECK(ult_label(l, h) && !strcmp(ult_label(l, h), "walk_speed_max"));
    char b[32];
    CHECK(!strcmp(ult_label_or_hex(l, 0x0123456789ull, b, sizeof b), "0x0123456789"));
    ult_labels_free(l);
}

static void test_prc(void)
{
    // root struct {a: f32 1.5, b: list [i32 7, hash40 "x"]}
    u8 f[256];
    memset(f, 0, sizeof f);
    memcpy(f, "paracobn", 8);
    u64 ha = ult_hash40("a"), hb = ult_hash40("b"), hx = ult_hash40("x");
    u32 hsize = 3 * 8, rsize = 16;
    w32(f + 8, hsize), w32(f + 12, rsize);
    w64(f + 16, ha), w64(f + 24, hb), w64(f + 32, hx);
    u32 ref = 16 + hsize;                          // ref table: struct members (hash index, offset)
    u32 root = ref + rsize;
    f[root] = ULT_P_STRUCT, w32(f + root + 1, 2), w32(f + root + 5, 0);
    u32 pa = 9, pb = 14;                           // member offsets from the struct's type byte
    w32(f + ref, 0), w32(f + ref + 4, pa);
    w32(f + ref + 8, 1), w32(f + ref + 12, pb);
    f[root + pa] = ULT_P_F32;
    f32 v = 1.5F;
    memcpy(f + root + pa + 1, &v, 4);
    u32 lb = root + pb;
    f[lb] = ULT_P_LIST, w32(f + lb + 1, 2), w32(f + lb + 5, 13), w32(f + lb + 9, 18);
    f[lb + 13] = ULT_P_I32, w32(f + lb + 14, 7);
    f[lb + 18] = ULT_P_HASH, w32(f + lb + 19, 2);
    UltPrc p;
    char err[128];
    bool ok = ult_prc_parse(f, lb + 23 + 1, &p, err, sizeof err);
    CHECK(ok);
    if (!ok) { printf("  %s\n", err); return; }
    CHECK(ult_prc_num(ult_prc_getn(&p.root, "a")) == 1.5F);
    const UltParam *list = ult_prc_getn(&p.root, "b");
    CHECK(list && list->type == ULT_P_LIST && list->n == 2);
    CHECK(ult_prc_int(ult_prc_at(list, 0)) == 7);
    CHECK(ult_prc_at(list, 1)->type == ULT_P_HASH && ult_prc_at(list, 1)->h == hx);
    ult_prc_free(&p);
    // A truncated file is rejected, not read past its end.
    CHECK(!ult_prc_parse(f, lb + 10, &p, err, sizeof err));
}

static void test_acmd(void)
{
    static const char kText[] =
        "unsafe extern \"C\" fn game_test(agent: &mut L2CAgentBase) {\n"
        "    frame(agent.lua_state_agent, 4.0);\n"
        "    execute(agent.lua_state_agent, 4.0);\n"
        "    if macros::is_excute(agent) {\n"
        "        macros::ATTACK(agent, 0, 0, Hash40::new(\"top\"), 9.0, 361, 100, 0, 10, 4.2, 0.0, 0.0, 0.0, None, None, None);\n"
        "    }\n"
        "    for _ in 0..3 {\n"
        "        wait(agent.lua_state_agent, 1.0);\n"
        "    }\n"
        "    if WorkModule::is_flag(agent.module_accessor, *K_FLAG) {\n"
        "        AttackModule::clear_all(agent.module_accessor); /* TODO: x */\n"
        "    } else if WorkModule::get_int(agent.module_accessor, *K_INT) == 2 {\n"
        "        // TODO: game_ScrewCommon();\n"
        "    } else {\n"
        "        loop {\n"
        "            wait_loop_clear(agent.lua_state_agent);\n"
        "        }\n"
        "    }\n"
        "}\n";
    UltAcmdFile f;
    UltAcmdDiag d;
    memset(&d, 0, sizeof d);
    CHECK(ult_acmd_translate(kText, NULL, &f, &d));
    CHECK(f.n == 1 && f.s[0].category == ULT_CAT_GAME);
    CHECK(d.unparsed == 0 && d.unbalanced == 0 && d.common_calls == 1 && d.const_unresolved == 2);
    // Walk the IR: the op sequence and every branch target landing on an instruction.
    const Script *s = f.s[0].script;
    u32 ops[64], at[64], n = 0;
    bool starts[1024] = { 0 };
    for (u32 pc = 0; pc < s->nwords && n < 64; pc += 1 + SM_SCRIPT_NARGS(s->words[pc])) {
        starts[pc] = true;
        at[n] = pc;
        ops[n++] = SM_SCRIPT_OP(s->words[pc]) == SOP_GAME ? 100 + s->words[pc + 1] : SM_SCRIPT_OP(s->words[pc]);
    }
    starts[s->nwords] = true;
    const u32 want[] = { SOP_WAIT_ABS, SOP_EXEC_AT, SOP_IF_EXEC, 100 + ULT_SOP_HITBOX, SOP_LOOP_BEGIN, SOP_WAIT_REL, SOP_LOOP_END,
                         100 + ULT_SOP_IF, 100 + ULT_SOP_HITBOX_MOD, SOP_GOTO, 100 + ULT_SOP_IF, 100 + ULT_SOP_COMMON, SOP_GOTO,
                         SOP_LOOP_BEGIN, SOP_WAIT_LOOP, SOP_LOOP_END, SOP_END };
    CHECK(n == SM_ARRAY_COUNT(want));
    for (u32 i = 0; i < n && i < SM_ARRAY_COUNT(want); i++) CHECK(ops[i] == want[i]);
    for (u32 i = 0; i < n; i++) {
        const u32 *a = &s->words[at[i] + 1];
        u32 op = SM_SCRIPT_OP(s->words[at[i]]);
        if (op == SOP_GOTO || op == SOP_IF_EXEC) CHECK(a[0] <= s->nwords && starts[a[0]]);
        if (op == SOP_GAME && (a[0] == ULT_SOP_IF || a[0] == ULT_SOP_EXCUTE)) CHECK(a[2] <= s->nwords && starts[a[2]]);
    }
    f32 w;
    memcpy(&w, &s->words[1], 4);
    CHECK(w == 3.0F);   // frame 4 -> WAIT_ABS 3 (claim ult.acmd.frame)
    memcpy(&w, &s->words[at[1] + 1], 4);
    CHECK(w == 3.0F);   // execute 4 -> EXEC_AT 3, frame(4)'s frame (claim ult.acmd.execute)
    CHECK(s->words[at[2] + 1] == at[4]);   // the is_excute block ends before the loop
    CHECK(s->words[at[4] + 1] == 3);   // for _ in 0..3

    // The same script as tools/ultimate_acmd_extract.py writes it from the game's code: the two
    // translators must give word-identical IR (acmdcmp relies on it).
    static const char kExt[] =
        "script game game_test 0x0 fox 0x0\n"
        "  0 frame f:4.0\n"
        "  1 call execute self f:4.0\n"
        "  2 call macros::is_excute self\n"
        "  3 jmp_if (not (r 2)) 5\n"
        "  4 call macros::ATTACK self i:0 i:0 h:0x031ed91fca f:9.0 i:361 i:100 i:0 i:10 f:4.2 f:0.0 f:0.0 f:0.0 nil nil nil\n"
        "  5 loop 3\n"
        "  6 wait f:1.0\n"
        "  7 endloop\n"
        "  8 call WorkModule::is_flag self c:K_FLAG\n"
        "  9 jmp_if (not (cmp == (r 8) b:1)) 12\n"
        "  10 call AttackModule::clear_all self\n"
        "  11 goto 19\n"
        "  12 call WorkModule::get_int self c:K_INT\n"
        "  13 jmp_if (not (cmp == i:2 (r 12))) 16\n"
        "  14 common game_ScrewCommon\n"
        "  15 goto 19\n"
        "  16 loop 0\n"
        "  17 call wait_loop_clear self\n"
        "  18 endloop\n"
        "end\n";
    UltAcmdFile x;
    UltAcmdDiag dx;
    memset(&dx, 0, sizeof dx);
    CHECK(ult_acmd_translate_ext(kExt, NULL, NULL, &x, &dx));
    CHECK(x.n == 1 && !strcmp(x.s[0].agent, "fox") && dx.unknown_ops == 0 && dx.fused_conds == 3);
    CHECK(x.n == 1 && x.s[0].script->nwords == s->nwords &&
          !memcmp(x.s[0].script->words, s->words, sizeof *s->words * s->nwords));
    // A result used more than once goes through a local; a jump out of a loop pops it.
    static const char kExt2[] =
        "script game game_t2 0x0 fox 0x0\n"
        "  0 call WorkModule::get_int self c:K_INT\n"
        "  1 call macros::FOO self (r 0)\n"
        "  2 jmp_if (cmp > (r 0) i:3) 7\n"
        "  3 loop 0\n"
        "  4 wait f:1.0\n"
        "  5 jmp_if (not (r 0)) 7\n"
        "  6 endloop\n"
        "end\n";
    UltAcmdFile x2;
    memset(&dx, 0, sizeof dx);
    CHECK(ult_acmd_translate_ext(kExt2, NULL, NULL, &x2, &dx));
    CHECK(dx.local_conds == 2 && dx.loop_exits == 1 && dx.op_count[ULT_SOP_LOCAL] == 1 && dx.unknown_ops == 0);
    // Both are the core's SOP_IF_LOCAL on slot 0: `> 3` (its jump when it holds: stay when !(> 3),
    // i.e. <= 3) and `!r0` (stay when r0 holds: TRUE).
    u32 nif = 0, tests[2] = { 0, 0 };
    const Script *s2 = x2.s[0].script;
    for (u32 pc = 0; pc < s2->nwords; pc += 1 + SM_SCRIPT_NARGS(s2->words[pc]))
        if (SM_SCRIPT_OP(s2->words[pc]) == SOP_IF_LOCAL && nif < 2) {
            CHECK(s2->words[pc + 1] == 0);
            tests[nif++] = s2->words[pc + 2];
        }
    CHECK(nif == 2 && tests[0] == SM_LTEST_LE && tests[1] == SM_LTEST_TRUE);
    ult_acmd_file_free(&x2);

    // The dump's form of a condition on a local, and a negated is_excute.
    static const char kText3[] =
        "unsafe extern \"C\" fn game_t3(agent: &mut L2CAgentBase) {\n"
        "    let v = WorkModule::get_int(agent.module_accessor, *K_INT);\n"
        "    if v == 2 {\n"
        "        AttackModule::clear_all(agent.module_accessor);\n"
        "    }\n"
        "    if !macros::is_excute(agent) {\n"
        "        AttackModule::clear_all(agent.module_accessor);\n"
        "    }\n"
        "}\n";
    UltAcmdFile x3;
    memset(&d, 0, sizeof d);
    CHECK(ult_acmd_translate(kText3, NULL, &x3, &d));
    CHECK(d.local_conds == 1 && d.max_locals == 1 && d.unparsed == 0);
    const Script *s3 = x3.s[0].script;
    bool saw_local = false, saw_neg = false;
    for (u32 pc = 0; pc < s3->nwords; pc += 1 + SM_SCRIPT_NARGS(s3->words[pc])) {
        u32 h = s3->words[pc];
        if (SM_SCRIPT_OP(h) == SOP_IF_LOCAL) saw_local = s3->words[pc + 2] == SM_LTEST_EQ && s3->words[pc + 4] == 2;
        if (SM_SCRIPT_OP(h) == SOP_IF_EXEC) saw_neg = SM_SCRIPT_NARGS(h) == 2 && s3->words[pc + 2] == 1;
    }
    CHECK(saw_local && saw_neg);
    ult_acmd_file_free(&x3);
    ult_acmd_file_free(&x);
    ult_acmd_file_free(&f);
}

int main(void)
{
    test_hash40();
    test_prc();
    test_acmd();
    printf("%s: %d failures\n", s_fail ? "FAIL" : "PASS", s_fail);
    return s_fail ? 1 : 0;
}
