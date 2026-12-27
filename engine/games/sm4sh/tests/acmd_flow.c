// acmd_flow — sm4sh_script's ACMD translation, run through the core VM (no game data needed).
//
// A synthetic big-endian ACMD file exercises FRAME/WAIT timing, Set_Loop + the closing Goto,
// IS_FLAG + True/Else, a CALL into a "common" file, and a looping motion's Loop_Rest + JUMP(self).
// ON_FLAG(n) commands are markers: the test's script_op records the tick each one runs on.
//
//   build/sm4sh_acmd_flow
#include <stdio.h>
#include <string.h>

#include "sm4sh_script.h"
#include "sm_be.h"
#include "sm_entity.h"
#include "sm_assets.h"
#include "sm_sim.h"
#include "sm_world.h"

enum {
    FRAME = 0x42ACFE7Du, WAIT = 0x4B7B6E51u, SET_LOOP = 0x0EB375E3u, GOTO = 0x38A3EC78u, CALL = 0xFA1BC28Au,
    JUMP = 0x9126EBA2u, LOOP_REST = 0xCD25726Bu, END = 0x5766F889u, ELSE = 0x895B9275u, TRUE_ = 0xA5BD4F32u,
    ON_FLAG = 0x661B30DAu, IS_FLAG = 0xA21BC6EAu,
};

typedef struct File { u8 b[4096]; u32 n; u32 nscripts; u32 table; } File;

static void w32(File *f, u32 v) { be_w32(f->b + f->n, v); f->n += 4; }
static void wf(File *f, f32 v) { u32 u; memcpy(&u, &v, 4); w32(f, u); }

static void begin(File *f, u32 nscripts)
{
    memset(f, 0, sizeof *f);
    memcpy(f->b, "ACMD", 4);
    be_w32(f->b + 4, 2);   // version 2, byte 4 = 0: big-endian
    be_w32(f->b + 8, nscripts);
    f->n = 0x10 + 8 * nscripts;
    f->table = 0x10;
}

static void script(File *f, u32 hash)
{
    be_w32(f->b + f->table, hash);
    be_w32(f->b + f->table + 4, f->n);
    f->table += 8;
}

static int s_fail;
static int s_tick[16];

static void op(World *w, Entity *e, u32 sop, const u32 *args, u32 nargs)
{
    (void)w, (void)e;
    // args: a1 opcode, a2 target, params
    if (sop == SM4SH_SOP_VARIABLE && args[0] == ON_FLAG && nargs >= 3 && args[2] < 16 && s_tick[args[2]] < 0)
        s_tick[args[2]] = (int)((Entity *)e)->anim.time;   // the test stores the tick in anim.time
}

static void expect(const char *what, long got, long want)
{
    bool ok = got == want;
    if (!ok) s_fail++;
    printf("  %s  %-52s got %ld want %ld\n", ok ? "PASS" : "FAIL", what, got, want);
}

int main(void)
{
    const u32 HA = 0x11111111u, HL = 0x22222222u, HC = 0x33333333u;
    File f, c;
    // --- the common file: HC = ON_FLAG(6); Script_End
    begin(&c, 1);
    script(&c, HC);
    w32(&c, ON_FLAG), w32(&c, 6);
    w32(&c, END);
    // --- the fighter file
    begin(&f, 2);
    script(&f, HA);
    w32(&f, FRAME), wf(&f, 3.0F);       // -> motion frame 2
    w32(&f, ON_FLAG), w32(&f, 1);
    w32(&f, WAIT), wf(&f, 2.0F);        // -> frame 4
    w32(&f, ON_FLAG), w32(&f, 2);
    w32(&f, SET_LOOP), w32(&f, 2);      // twice: frames 5 and 6
    u32 body = f.n;
    w32(&f, WAIT), wf(&f, 1.0F);
    w32(&f, ON_FLAG), w32(&f, 3);
    u32 go = f.n;
    w32(&f, GOTO), w32(&f, (u32)((s32)(body - go) / 4));
    w32(&f, IS_FLAG), w32(&f, 0x21000009u);
    u32 t = f.n;
    w32(&f, TRUE_), w32(&f, 0);         // patched: True + ON_FLAG(4) + Else = 6 words
    w32(&f, ON_FLAG), w32(&f, 4);
    u32 el = f.n;
    w32(&f, ELSE), w32(&f, 4);          // Else + ON_FLAG(5)
    be_w32(f.b + t + 4, (el + 8 - t) / 4);
    w32(&f, ON_FLAG), w32(&f, 5);
    w32(&f, CALL), w32(&f, HC);         // into the common file
    w32(&f, FRAME), wf(&f, 20.0F);      // -> frame 19
    w32(&f, ON_FLAG), w32(&f, 7);
    w32(&f, END);
    script(&f, HL);                      // a looping motion's script
    u32 hl = f.n;
    (void)hl;
    w32(&f, FRAME), wf(&f, 3.0F);       // like real scripts: Loop_Rest comes after the frame-0 tick
    w32(&f, ON_FLAG), w32(&f, 8);
    w32(&f, LOOP_REST);
    w32(&f, JUMP), w32(&f, HL);
    w32(&f, END);

    Sm4shAcmdFile af, ac;
    if (!sm4sh_acmd_open(f.b, f.n, &af) || !sm4sh_acmd_open(c.b, c.n, &ac)) { puts("FAIL: open"); return 1; }
    Sm4shScriptDiag d;
    const Script *sa = sm4sh_script_translate(&af, &ac, HA, "A", &d);
    printf("script A: %u commands, calls %u (%u common), bad targets %u\n", d.commands, d.calls, d.common_calls, d.bad_targets);
    sm4sh_script_dump(stdout, sa);
    expect("bad targets", d.bad_targets, 0);
    expect("calls resolved into the common file", d.common_calls, 1);

    // IF's false target must be the else block (ON_FLAG 5); Else's GOTO must skip it.
    long if_target = -1, else_goto = -1, on5 = -1, after5 = -1;
    for (u32 pc = 0; pc < sa->nwords;) {
        u32 h = sa->words[pc], o = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        const u32 *a = &sa->words[pc + 1];
        if (o == SOP_GAME && a[0] == SM4SH_SOP_IF) if_target = a[2];
        if (o == SOP_GAME && a[1] == ON_FLAG && a[3] == 5) on5 = pc, after5 = pc + 1 + n;
        if (o == SOP_GOTO && else_goto < 0 && on5 < 0 && if_target >= 0) else_goto = a[0];
        pc += 1 + n;
    }
    expect("True's false target = the else block", if_target, on5);
    expect("Else jumps past the else block", else_goto, after5);

    // Timing through the core VM. The core doesn't branch on game ops, so the then-block runs.
    // A minimal match: this test's op handler as the Smash 4 module, the scripts as assets.
    static GameModule mod;
    mod.name = "sm4sh";
    mod.id = SM_GAME_SM4SH;
    mod.script_op = op;
    static MatchAssets as;
    match_assets_init(&as);
    match_assets_add_game(&as, &mod);
    ScriptId sa_id = match_assets_add_script(&as, sa);
    static Sim sim;
    sim_init(&sim, &as, 0, 1);
    Entity e;
    memset(&e, 0, sizeof e);
    e.game = SM_GAME_SM4SH;
    memset(s_tick, -1, sizeof s_tick);
    ScriptThread th;
    script_start(&th, sa_id, 1.0F, 0.0F, false);
    for (int tick = 0; tick < 30; tick++) {
        e.anim.time = (f32)tick;
        script_step(&sim.world, &e, &th, 1.0F, (f32)tick);
    }
    expect("FRAME(3) runs on motion frame 2", s_tick[1], 2);
    expect("WAIT(2) after it: frame 4", s_tick[2], 4);
    expect("Set_Loop body: first pass frame 5", s_tick[3], 5);
    expect("then-block (VM doesn't branch): frame 6 (loop's 2nd pass)", s_tick[4], 6);
    expect("else block skipped by the Else GOTO", s_tick[5], -1);
    expect("CALL into common: frame 6", s_tick[6], 6);
    expect("FRAME(20) runs on frame 19", s_tick[7], 19);

    // Looping script: Loop_Rest waits for the wrap, JUMP(self) restarts. Animation of 5 frames.
    const Script *sl = sm4sh_script_translate(&af, &ac, HL, "L", &d);
    sm4sh_script_dump(stdout, sl);
    int runs = 0, last = -1, gaps_ok = 1;
    memset(s_tick, -1, sizeof s_tick);
    script_start(&th, match_assets_add_script(&as, sl), 1.0F, 0.0F, false);
    for (int tick = 0; tick < 16; tick++) {
        f32 fr = (f32)(tick % 5);
        e.anim.time = (f32)tick;
        s_tick[8] = -1;
        script_step(&sim.world, &e, &th, 1.0F, fr);
        if (s_tick[8] >= 0) {
            if (last >= 0 && tick - last != 5) gaps_ok = 0;
            last = tick;
            runs++;
        }
    }
    expect("looping script runs once per animation cycle (ticks 2,7,12)", runs, 3);
    expect("  ...5 ticks apart", gaps_ok, 1);
    sm4sh_script_free(sa);
    sm4sh_script_free(sl);
    printf("%s: %d failures\n", s_fail ? "FAIL" : "PASS", s_fail);
    return s_fail ? 1 : 0;
}
