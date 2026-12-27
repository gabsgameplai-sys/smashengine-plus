// core_tiebreak — the tiebreak rule's draws (sm_world.h, research/port_priority.md), no game data:
//   1. FAITHFUL returns the game's own pick, always, and orders a phase by index;
//   2. RANDOM is symmetric in the pair, a pure function of (seed, tick, kind, pair), and over many
//      seeds and ticks gives each side about half of the ties;
//   3. the grab phase's order and the key sort are permutations, index order under FAITHFUL;
//   4. same-frame ledge marks count only on their own frame and only under RANDOM;
//   5. sim_rules_enable keeps the rule and its seed.
//
//   build/core_tiebreak
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_sim.h"

static int s_fail;

static void expect(const char *what, long got, long want)
{
    bool ok = got == want;
    if (!ok) s_fail++;
    printf("  %s  %-64s got %ld want %ld\n", ok ? "PASS" : "FAIL", what, got, want);
}

static Sim s_sim;   // only its World is read: the draws need no assets

int main(void)
{
    World *w = &s_sim.world;
    s_sim.magic = SIM_MAGIC;
    w->nentities = 6;

    printf("faithful\n");
    w->rules.tiebreak = SM_TIEBREAK_FAITHFUL;
    w->rules.seed = 1234;
    long same = 0;
    for (u32 t = 0; t < 200; t++) {
        w->tick = t;
        same += sm_tiebreak(w, 0, 1, SM_TIE_GRAB) == 0 && sm_tiebreak(w, 3, 1, SM_TIE_LEDGE) == 3;
        same += !sm_tiebreak_swap(w, 0, 1, SM_TIE_PUSH) && !sm_tiebreak_prefer(w, 0, 1, SM_TIE_TRAJECTORY);
    }
    expect("the game's pick every time", same, 400);
    s32 order[SM_MAX_ENTITIES];
    sm_tiebreak_order(w, SM_TIE_GRAB, order);
    long in_order = 0;
    for (s32 i = 0; i < w->nentities; i++) in_order += order[i] == i;
    expect("a phase in index order", in_order, w->nentities);
    expect("key = the index", (long)sm_tiebreak_key(w, SM_TIE_KO, 3), 3);

    printf("random\n");
    w->rules.tiebreak = SM_TIEBREAK_RANDOM;
    long lo_wins = 0, n = 0, symmetric = 0, repeat = 0, kinds_differ = 0;
    for (u32 seed = 1; seed <= 50; seed++)
        for (u32 t = 0; t < 40; t++) {
            w->rules.seed = seed;
            w->tick = t;
            s32 a = sm_tiebreak(w, 0, 1, SM_TIE_GRAB), b = sm_tiebreak(w, 1, 0, SM_TIE_GRAB);
            symmetric += a == b;
            repeat += sm_tiebreak(w, 0, 1, SM_TIE_GRAB) == a;
            kinds_differ += sm_tiebreak(w, 0, 1, SM_TIE_LEDGE) != a;
            lo_wins += a == 0;
            n++;
        }
    expect("(a, b) and (b, a) draw the same winner", symmetric, n);
    expect("the same draw again", repeat, n);
    expect("the lower one wins 40-60% of 2000 ties", lo_wins > n * 4 / 10 && lo_wins < n * 6 / 10, 1);
    expect("another tie kind draws independently (some differ)", kinds_differ > n / 4, 1);
    w->rules.seed = 7;
    w->tick = 11;
    bool sw = sm_tiebreak_swap(w, 2, 4, SM_TIE_PUSH);
    expect("swap is symmetric", sm_tiebreak_swap(w, 4, 2, SM_TIE_PUSH), sw);
    expect("swap agrees with the winner", sw, sm_tiebreak(w, 2, 4, SM_TIE_PUSH) == 4);
    sm_tiebreak_order(w, SM_TIE_GRAB, order);
    u32 seen = 0;
    for (s32 i = 0; i < w->nentities; i++) seen |= 1u << order[i];
    expect("the drawn order is a permutation", seen, (1u << w->nentities) - 1u);
    long sorted = 0;
    for (s32 i = 1; i < w->nentities; i++) sorted += sm_tiebreak_key(w, SM_TIE_GRAB, order[i - 1]) <= sm_tiebreak_key(w, SM_TIE_GRAB, order[i]);
    expect("... sorted by key", sorted, w->nentities - 1);
    // Three tied candidates scanned in order with sm_tiebreak_prefer: each wins about a third.
    long wins[3] = { 0 };
    for (u32 seed = 1; seed <= 3000; seed++) {
        w->rules.seed = seed;
        s32 best = 0;
        for (s32 c = 1; c < 3; c++)
            if (sm_tiebreak_prefer(w, best, c, SM_TIE_TRAJECTORY)) best = c;
        wins[best]++;
    }
    expect("3-way tie: each wins 25-42%", wins[0] > 750 && wins[0] < 1250 && wins[1] > 750 && wins[1] < 1250 && wins[2] > 750 && wins[2] < 1250, 1);

    printf("ledge marks\n");
    Entity *a = &w->entities[0], *b = &w->entities[1];
    a->kind = b->kind = SM_KIND_FIGHTER;
    w->tick = 100;
    sm_ledge_catch_mark(w, a);
    expect("marked: caught now", sm_ledge_caught_now(w, a), 1);
    expect("unmarked: not", sm_ledge_caught_now(w, b), 0);
    w->tick = 101;
    expect("the next frame: not now", sm_ledge_caught_now(w, a), 0);
    expect("no tie with an earlier catch", sm_ledge_tie(w, a, b), 0);
    w->tick = 100;
    long b_takes = 0;
    for (u32 seed = 1; seed <= 400; seed++) {
        w->rules.seed = seed;
        b_takes += sm_ledge_tie(w, a, b);
    }
    expect("a same-frame tie goes to the later catcher 35-65%", b_takes > 140 && b_takes < 260, 1);
    w->rules.tiebreak = SM_TIEBREAK_FAITHFUL;
    b->fighter.ledge_tick = 0;
    sm_ledge_catch_mark(w, b);
    expect("FAITHFUL marks nothing", b->fighter.ledge_tick, 0);
    expect("FAITHFUL never gives the ledge away", sm_ledge_tie(w, a, b), 0);

    printf("rules\n");
    sim_set_tiebreak(&s_sim, SM_TIEBREAK_RANDOM, 99);
    sim_rules_enable(&s_sim, 4);
    expect("sim_rules_enable keeps the rule", w->rules.tiebreak, SM_TIEBREAK_RANDOM);
    expect("... and its seed", (long)w->rules.seed, 99);
    expect("... and sets the stocks", w->rules.stocks[3], 4);

    printf(s_fail ? "FAIL (%d)\n" : "OK\n", s_fail);
    return s_fail ? 1 : 0;
}
