// script_flow — differential test of brawl_script's If/Else/Else If/End If/And/Or translation.
//
// Random well-nested scripts of If / Else If / Else / End If / And / Or / marker events are built
// in a DataArena as a fake moveset, translated to IR, and run two ways for random requirement
// outcomes: (1) directly, by an interpreter that follows brawllib_rs script_runner.rs's model (a
// stack of blocks with an execute flag; And disables, Or re-enables while disabled, Else runs with
// !execute, nested blocks in a disabled region are skipped whole), and (2) by the core script VM
// (script_step), whose SOP_GAME branches are taken through a GameModule.script_flow hook that
// evaluates the requirements. The markers each run records must agree.
//
// It also checks the VM's other flow ops on a hand-built script: SOP_YIELD, SOP_LOOP_BREAK,
// SOP_WAIT_LOOP with a game-reported wrap (script_anim_wrapped) and SM_SOP_STOP.
//
//   build/brawl_script_flow [ITERATIONS]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_script.h"
#include "sm_sim.h"

enum { E_MARK, E_IF, E_ELSEIF, E_ELSE, E_ENDIF, E_AND, E_OR };

typedef struct Ev { int kind, arg; } Ev;   // arg: marker id or requirement index

static Ev s_ev[512];
static int s_n;
static unsigned s_rng = 12345;

static unsigned rnd(unsigned n)
{
    s_rng = s_rng * 1103515245u + 12345u;
    return (s_rng >> 16) % n;
}

static int s_req, s_mark;

static void gen_block(int depth, bool in_if);

static void gen_if(int depth)
{
    s_ev[s_n++] = (Ev){ E_IF, s_req++ };
    gen_block(depth + 1, true);
    int k = (int)rnd(3);
    if (k == 1) {
        s_ev[s_n++] = (Ev){ E_ELSE, 0 };
        gen_block(depth + 1, true);
    } else if (k == 2) {
        s_ev[s_n++] = (Ev){ E_ELSEIF, s_req++ };
        gen_block(depth + 1, true);
        if (rnd(2)) {
            s_ev[s_n++] = (Ev){ E_ELSE, 0 };
            gen_block(depth + 1, true);
        }
    }
    s_ev[s_n++] = (Ev){ E_ENDIF, 0 };
}

static void gen_block(int depth, bool in_if)
{
    int len = (int)rnd(5);
    for (int i = 0; i < len && s_n < 400; i++) {
        unsigned r = rnd(10);
        if (r < 4) s_ev[s_n++] = (Ev){ E_MARK, s_mark++ };
        else if (r < 6 && depth < 4) gen_if(depth);
        else if (r < 8 && in_if) s_ev[s_n++] = (Ev){ E_AND, s_req++ };
        else if (in_if) s_ev[s_n++] = (Ev){ E_OR, s_req++ };
        else s_ev[s_n++] = (Ev){ E_MARK, s_mark++ };
    }
}

// --- reference: brawllib_rs's block model over the flat event list --------------------------

static bool s_truth[512];
static int s_out_ref[512], s_nref;

// Index just past the matching End If of the If/Else If block starting at i (the If event).
static int skip_if(int i)
{
    int depth = 0;
    for (int k = i; k < s_n; k++) {
        if (s_ev[k].kind == E_IF) depth++;
        else if (s_ev[k].kind == E_ENDIF && --depth == 0) return k + 1;
    }
    return s_n;
}

// Run events [i, end) of one branch; returns nothing. `exec` is the branch's execute flag.
// An Else If region is an else-branch holding a nested If that shares the End If.
static int run_branch(int i, bool *exec, bool is_if);

// Run the If starting at s_ev[i] (E_IF or E_ELSEIF acting as If); returns the index after its End If
// (for an Else If, the index of the shared End If, which the outer If consumes).
static int run_if(int i)
{
    bool exec = s_truth[s_ev[i].arg];
    int k = run_branch(i + 1, &exec, true);   // stops at Else / Else If / End If of this level
    if (s_ev[k].kind == E_ELSE) {
        exec = !exec;
        k = run_branch(k + 1, &exec, true);
    } else if (s_ev[k].kind == E_ELSEIF) {
        bool ex2 = !exec;
        if (ex2) return run_if(k);   // the nested If runs; it ends at the shared End If
        // Disabled else-branch holding the nested If: skipped whole (Or can't reach inside it).
        int depth = 1;
        for (k = k + 1; k < s_n; k++) {
            if (s_ev[k].kind == E_IF) depth++;
            else if (s_ev[k].kind == E_ENDIF && --depth == 0) break;
        }
        return k + 1;
    }
    return k + 1;   // past End If
}

static int run_branch(int i, bool *exec, bool is_if)
{
    while (i < s_n) {
        Ev e = s_ev[i];
        if (e.kind == E_ELSE || e.kind == E_ELSEIF || e.kind == E_ENDIF) return i;
        if (!*exec) {
            if (e.kind == E_OR) *exec = s_truth[e.arg] && is_if;
            if (e.kind == E_IF) { i = skip_if(i); continue; }
            i++;
            continue;
        }
        switch (e.kind) {
        case E_MARK: s_out_ref[s_nref++] = e.arg; i++; break;
        case E_AND: if (!s_truth[e.arg] && is_if) *exec = false; i++; break;
        case E_OR: i++; break;
        case E_IF: i = run_if(i); break;
        default: i++; break;
        }
    }
    return i;
}

// --- IR run on the core VM --------------------------------------------------------------------

static int s_out_ir[512], s_nir;

// SOP_GAME args: [0] the raw event, [1] the branch target (a2), then (type, value) pairs.
static u32 test_flow(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs)
{
    (void)w, (void)e, (void)th, (void)nargs;
    if (op == BRAWL_SOP_IF || op == BRAWL_SOP_AND || op == BRAWL_SOP_OR) {
        bool truth = s_truth[args[3] & 0xFFFF];   // requirement arg: (type 6, value)
        if (!truth && args[1] != BRAWL_NO_TARGET) return args[1];
    } else if (op == BRAWL_SOP_VARIABLE) {
        s_out_ir[s_nir++] = (int)args[3];
    }
    return SM_SOP_NEXT;
}

static const GameModule kTestGame = { .name = "brawl-test", .id = SM_GAME_BRAWL, .script_flow = test_flow };

// A one-entity Sim whose match has `s` as its only script.
typedef struct VmRig { MatchAssets a; Sim sim; Entity *e; ScriptId sid; } VmRig;

static void rig_init(VmRig *r, const Script *s)
{
    match_assets_init(&r->a);
    match_assets_add_game(&r->a, &kTestGame);
    r->sid = match_assets_add_script(&r->a, s);
    sim_init(&r->sim, &r->a, 0, 1);
    r->e = world_spawn(&r->sim.world, SM_KIND_FIGHTER, &kTestGame);
}

static void run_ir(VmRig *r)
{
    ScriptThread *th = &r->e->scripts[0];
    script_start(th, r->sid, 1.0F, 0.0F, false);
    script_step(&r->sim.world, r->e, th, 1.0F, 0.0F);   // no waits: one step runs it all
}

// --- the VM's other flow ops ------------------------------------------------------------------

enum { T_MARK = 100, T_STOP = 101 };
static int s_marks[64], s_nmarks;

static u32 op_flow(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs)
{
    (void)w, (void)e, (void)nargs;
    if (op == T_MARK) s_marks[s_nmarks++] = (int)args[0];
    if (op == T_STOP) { th->script = 0; return SM_SOP_STOP; }
    return SM_SOP_NEXT;
}

static const GameModule kOpGame = { .name = "ops-test", .id = SM_GAME_BRAWL, .script_flow = op_flow };

#define MARK(n) SM_SCRIPT_HDR(SOP_GAME, 2), T_MARK, (n)

static int core_ops_test(void)
{
    static const u32 w[] = {
        MARK(1),                                  // 0
        SM_SCRIPT_HDR(SOP_YIELD, 0),              // 3
        MARK(2),                                  // 4
        SM_SCRIPT_HDR(SOP_LOOP_BEGIN, 1), 0,      // 7: forever
        MARK(3),                                  // 9
        SM_SCRIPT_HDR(SOP_LOOP_BREAK, 1), 15,     // 12
        SM_SCRIPT_HDR(SOP_LOOP_END, 0),           // 14
        MARK(4),                                  // 15
        SM_SCRIPT_HDR(SOP_WAIT_LOOP, 1), 2,       // 18: the game reports the wrap
        MARK(5),                                  // 20
        SM_SCRIPT_HDR(SOP_LOOP_BEGIN, 1), 3,      // 23
        MARK(6),                                  // 25
        SM_SCRIPT_HDR(SOP_LOOP_END, 0),           // 28
        SM_SCRIPT_HDR(SOP_GAME, 1), T_STOP,       // 29
        MARK(7),                                  // 31: never reached
        SM_SCRIPT_HDR(SOP_END, 0),                // 34
    };
    u32 *words = malloc(sizeof w);
    memcpy(words, w, sizeof w);
    Script *s = calloc(1, sizeof *s);
    s->name = "ops";
    s->nwords = SM_ARRAY_COUNT(w);
    s->words = words;
    MatchAssets a;
    match_assets_init(&a);
    match_assets_add_game(&a, &kOpGame);
    ScriptId sid = match_assets_add_script(&a, s);
    static Sim sim;
    sim_init(&sim, &a, 0, 1);
    Entity *e = world_spawn(&sim.world, SM_KIND_FIGHTER, &kOpGame);
    ScriptThread *th = &e->scripts[0];
    script_start(th, sid, 1.0F, 0.0F, false);
    int fails = 0;
    // Each step: the frame the thread sees, whether a wrap is reported first, the marks after it.
    static const struct { f32 frame; bool wrap; int marks; } steps[] = {
        { 0.0F, false, 1 },   // mark 1, yield
        { 1.0F, false, 4 },   // mark 2; loop: mark 3, break; mark 4; wait for a reported wrap
        { 0.0F, false, 4 },   // frame 0 without a reported wrap: still waiting
        { 5.0F, true, 8 },    // reported wrap: mark 5, three 6s, the stop op
        { 6.0F, false, 8 },   // stopped: nothing more
    };
    for (int i = 0; i < SM_ARRAY_COUNT(steps); i++) {
        if (steps[i].wrap) script_anim_wrapped(th);
        script_step(&sim.world, e, th, 1.0F, steps[i].frame);
        if (s_nmarks != steps[i].marks) {
            printf("core ops: step %d: %d marks, expected %d\n", i, s_nmarks, steps[i].marks);
            fails++;
        }
    }
    static const int want[] = { 1, 2, 3, 4, 5, 6, 6, 6 };
    if (s_nmarks != 8 || memcmp(s_marks, want, sizeof want)) {
        printf("core ops: marks");
        for (int i = 0; i < s_nmarks; i++) printf(" %d", s_marks[i]);
        printf(" (expected 1 2 3 4 5 6 6 6)\n");
        fails++;
    }
    match_assets_free(&a);
    return fails;
}

// --- building the fake moveset ----------------------------------------------------------------

static DataAddr build(DataArena *ar, BrawlMoveset *ms)
{
    u8 buf[512 * 8 + 512 * 8 + 16];
    memset(buf, 0, sizeof buf);
    u32 ev_off = 0, arg_off = (u32)(s_n + 1) * 8;
    // The data starts at the arena address `base`; arguments follow the events.
    DataAddr base = SM_DATA_BASE + ((ar->used + 15u) & ~15u);
    for (int i = 0; i < s_n; i++) {
        u32 word, argc = 0;
        switch (s_ev[i].kind) {
        case E_MARK: word = 0x12000100u; argc = 1; break;   // "Basic Variable Set" (1 arg here)
        case E_IF: word = 0x000A0100u; argc = 1; break;
        case E_ELSEIF: word = 0x000D0100u; argc = 1; break;
        case E_ELSE: word = 0x000E0000u; break;
        case E_ENDIF: word = 0x000F0000u; break;
        case E_AND: word = 0x000B0100u; argc = 1; break;
        default: word = 0x000C0100u; argc = 1; break;
        }
        be_w32(buf + ev_off, word);
        be_w32(buf + ev_off + 4, argc ? base + arg_off : 0);
        if (argc) {
            be_w32(buf + arg_off, s_ev[i].kind == E_MARK ? 0 : 6);
            be_w32(buf + arg_off + 4, (u32)s_ev[i].arg);
            arg_off += 8;
        }
        ev_off += 8;
    }
    // terminator already zero at ev_off
    DataAddr at = data_arena_add(ar, buf, arg_off);
    memset(ms, 0, sizeof *ms);
    ms->data = at;
    ms->data_size = arg_off;
    return at;
}

int main(int argc, char **argv)
{
    int iters = argc > 1 ? atoi(argv[1]) : 20000;
    DataArena ar;
    data_arena_init(&ar, 1u << 20);
    int fails = 0, checked = 0;
    for (int it = 0; it < iters; it++) {
        s_n = s_req = s_mark = 0;
        gen_block(0, false);
        ar.used = 0;
        BrawlMoveset ms;
        DataAddr at = build(&ar, &ms);
        BrawlScriptCtx ctx = { &ar, &ms, NULL, NULL, "test", 0 };
        BrawlScriptDiag d = { 0 };
        const Script *s = brawl_script_translate(&ctx, at, "t", &d);
        static VmRig rig;
        rig_init(&rig, s);   // the rig's assets own s from here
        for (int trial = 0; trial < 8; trial++) {
            for (int r = 0; r < s_req; r++) s_truth[r] = rnd(2);
            s_nref = s_nir = 0;
            bool exec = true;
            run_branch(0, &exec, false);
            run_ir(&rig);
            checked++;
            if (s_nref != s_nir || memcmp(s_out_ref, s_out_ir, sizeof(int) * (size_t)s_nref)) {
                if (fails++ < 3) {
                    printf("mismatch (iteration %d):\n  events:", it);
                    for (int i = 0; i < s_n; i++) {
                        static const char *const k[] = { "M", "IF", "ELIF", "ELSE", "END", "AND", "OR" };
                        printf(" %s%d", k[s_ev[i].kind], s_ev[i].kind == E_ELSE || s_ev[i].kind == E_ENDIF ? -1 : s_ev[i].arg);
                    }
                    printf("\n  truth:");
                    for (int r = 0; r < s_req; r++) printf(" %d", s_truth[r]);
                    printf("\n  ref:");
                    for (int i = 0; i < s_nref; i++) printf(" %d", s_out_ref[i]);
                    printf("\n  ir: ");
                    for (int i = 0; i < s_nir; i++) printf(" %d", s_out_ir[i]);
                    printf("\n");
                    brawl_script_dump(stdout, s);
                }
            }
        }
        if (d.unbalanced) { fails++; printf("iteration %d: translator reports unbalanced\n", it); }
        match_assets_free(&rig.a);
    }
    fails += core_ops_test();
    printf("%s: %d runs, %d mismatches\n", fails ? "FAIL" : "PASS", checked, fails);
    data_arena_free(&ar);
    return fails != 0;
}
