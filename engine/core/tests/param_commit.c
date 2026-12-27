// core_param_commit — the lab mode's committed parameters (sm_param.h "committed parameters"), no game data:
//   1. a commit is validated: unknown symbol, NaN and infinity are refused; a value clamps into [min, max];
//   2. the table is sorted by (sym, owner), so the same commits in any order are the same bytes, and a clear leaves
//      a zeroed tail (equal tables are equal bytes, which the desync checksum relies on);
//   3. the capacity is fixed: a new entry past it is refused, a replacement is not;
//   4. sm_param_f sees the bound table: an exact owner beats an all-owners commit, which beats the developer override,
//      which beats the default; unbound (outside a tick) it sees none of it;
//   5. restoring a saved copy of the table (what a rollback does with the World) undoes a commit.
//
//   build/core_param_commit
#include <stdio.h>
#include <string.h>

#include "sm_param.h"
#include "sm_sim.h"

static int s_fail;

static void expect(const char *what, f32 got, f32 want)
{
    bool ok = got == want;
    if (!ok) s_fail++;
    printf("  %s  %-62s got %g want %g\n", ok ? "PASS" : "FAIL", what, (double)got, (double)want);
}

static void expect_i(const char *what, int got, int want) { expect(what, (f32)got, (f32)want); }

int main(void)
{
    const u32 sym = SM_P_XG_HIT_KB_MUL;
    const SmParamDef *d = &kSmParams[sym];
    const u32 pair_a = sm_param_pair(SM_GAME_MELEE, SM_GAME_BRAWL), pair_b = sm_param_pair(SM_GAME_BRAWL, SM_GAME_MELEE);
    static ParamState p, q;
    f32 out = 0;

    printf("validation\n");
    expect_i("unknown symbol refused", sm_param_commit(&p, SM_P_COUNT, pair_a, 1.0F), SM_PC_BAD_SYM);
    expect_i("symbol 0 refused", sm_param_commit(&p, 0, pair_a, 1.0F), SM_PC_BAD_SYM);
    f32 zero = 0.0F;
    expect_i("NaN refused", sm_param_commit(&p, sym, pair_a, zero / zero), SM_PC_BAD_VALUE);
    expect_i("+Inf refused", sm_param_commit(&p, sym, pair_a, 1.0F / zero), SM_PC_BAD_VALUE);
    expect_i("nothing was stored", (int)p.n, 0);
    expect_i("above max accepted", sm_param_commit(&p, sym, pair_a, d->max + 100.0F), SM_PC_OK);
    sm_param_committed(&p, sym, pair_a, &out);
    expect("...and clamped to max", out, d->max);
    sm_param_commit(&p, sym, pair_a, d->min - 100.0F);
    sm_param_committed(&p, sym, pair_a, &out);
    expect("below min clamped to min", out, d->min);

    printf("order independence, clear\n");
    memset(&p, 0, sizeof p), memset(&q, 0, sizeof q);
    sm_param_commit(&p, sym, pair_b, 1.5F), sm_param_commit(&p, sym, SM_PARAM_OWNER_ALL, 1.25F), sm_param_commit(&p, sym, pair_a, 2.0F);
    sm_param_commit(&q, sym, pair_a, 2.0F), sm_param_commit(&q, sym, SM_PARAM_OWNER_ALL, 1.25F), sm_param_commit(&q, sym, pair_b, 1.5F);
    expect_i("any commit order gives the same bytes", memcmp(&p, &q, sizeof p) == 0, 1);
    sm_param_commit_clear(&p, sym, pair_a), sm_param_commit_clear(&p, sym, SM_PARAM_OWNER_ALL), sm_param_commit_clear(&p, sym, pair_b);
    memset(&q, 0, sizeof q);
    expect_i("clearing everything is the empty table, byte for byte", memcmp(&p, &q, sizeof p) == 0, 1);
    expect_i("clearing an absent entry says so", sm_param_commit_clear(&p, sym, pair_a), 0);

    printf("capacity\n");
    memset(&p, 0, sizeof p);
    u32 owner = 0;
    while (p.n < SM_PARAM_COMMIT_CAP) sm_param_commit(&p, sym, owner++, 1.0F);
    expect_i("a new entry past the cap is refused", sm_param_commit(&p, sym, owner, 1.0F), SM_PC_FULL);
    expect_i("a replacement at the cap is not", sm_param_commit(&p, sym, 0, 2.0F), SM_PC_OK);

    printf("precedence in sm_param_f\n");
    memset(&p, 0, sizeof p);
    sm_param_override_clear();
    sm_param_bind(&p);
    expect("default", sm_param_f(sym, pair_a, 0), d->def);
    sm_param_override_set(d->name, -1, 1.1F);
    expect("developer override beats the default", sm_param_f(sym, pair_a, 0), 1.1F);
    sm_param_commit(&p, sym, SM_PARAM_OWNER_ALL, 1.3F);
    expect("an all-owners commit beats the developer override", sm_param_f(sym, pair_a, 0), 1.3F);
    sm_param_commit(&p, sym, pair_a, 1.7F);
    expect("an exact owner beats an all-owners commit", sm_param_f(sym, pair_a, 0), 1.7F);
    expect("another owner still gets the all-owners value", sm_param_f(sym, pair_b, 0), 1.3F);
    sm_param_bind(NULL);
    expect("unbound (outside a tick): the developer override only", sm_param_f(sym, pair_a, 0), 1.1F);

    printf("rollback\n");
    sm_param_override_clear();
    memset(&p, 0, sizeof p);
    sm_param_commit(&p, sym, pair_a, 1.2F);
    memcpy(&q, &p, sizeof p);                  // the snapshot at tick T
    sm_param_commit(&p, sym, pair_a, 1.9F);    // a commit after T
    sm_param_bind(&p);
    expect("after the commit", sm_param_f(sym, pair_a, 0), 1.9F);
    memcpy(&p, &q, sizeof p);                  // roll back to T
    expect("a restored snapshot undoes it", sm_param_f(sym, pair_a, 0), 1.2F);
    sm_param_bind(NULL);

    printf("%s\n", s_fail ? "FAILED" : "all passed");
    return s_fail ? 1 : 0;
}
