// rotation.h — the playtest's rotating opponents (docs/PLAYTEST.md "Rotating the opponents"), the queue logic alone.
//
// `smdev verify GAME FIGHTER --rotate`: P1 is the fighter under test and P2-P4 are the next three of a list (the game's
// roster, or --rotate-list). A rotation command moves to the next three (or back to the previous three); the list wraps.
// Our app (a match restart with the batch's fighters) and smdev (the emulator's match restart) each apply the same rule,
// so both sides always stand the same three: the batch is a function of the list's length and the router's batch position
// (padrouter status `rotate=`: next commands minus previous ones), nothing else. Pure arithmetic: no state, no allocation,
// shared by the app and the tests (tools/playtest/tests/plan_test.c); tools/dev/smdev_verify.py has the same rule in Python
// (rotation_batch), checked against the same table in tools/dev/test_smdev.py.
#pragma once

#define ROT_OPPONENTS 3   // P2..P4

// The batches of a list of n entries: three each, the last one wrapping round to the list's start when n isn't a multiple of
// three (so every batch has three opponents; a list of fewer than three repeats entries). 0 for an empty list.
static inline int rot_batches(int n) { return n < 1 ? 0 : (n + ROT_OPPONENTS - 1) / ROT_OPPONENTS; }

// The batch a router position `net` (any integer, negative included) is on: net modulo the batch count, never negative.
static inline int rot_batch_of(int n, int net)
{
    int b = rot_batches(n);
    if (b < 1) return 0;
    int m = net % b;
    return m < 0 ? m + b : m;
}

// The list indices of batch `batch`'s three opponents (P2, P3, P4), wrapping round the list.
static inline void rot_batch_entries(int n, int batch, int out[ROT_OPPONENTS])
{
    for (int i = 0; i < ROT_OPPONENTS; i++) out[i] = n < 1 ? 0 : (batch * ROT_OPPONENTS + i) % n;
}
