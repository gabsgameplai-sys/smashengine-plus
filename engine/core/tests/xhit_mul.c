// core_xhit_mul — the per-pair multipliers at the cross-game hit boundary (sm_xhit.h xg_pair_scale; parameters xg.hit.*,
// owner = (attacker's game, victim's game)) and the developer override that sets them (sm_param.h), no game data:
//   1. at the defaults an XHit is untouched, byte for byte;
//   2. an override names one pair: that pair's XHit scales (damage; knockback by growth and base, not wkb or kb_damage;
//      hitlag by hitlag_mul and the rounded count; shield damage), the reverse pair and the others do not;
//   3. a same-game pair is never scaled, even by a bare (all owners) override;
//   4. an exact owner beats a bare one; values clamp into the parameter's range;
// (the environment string's parser is exercised by the xgamesim runs in research/param_census_engine.md.)
//
//   build/core_xhit_mul
#include <stdio.h>
#include <string.h>

#include "sm_param.h"
#include "sm_sim.h"
#include "sm_xhit.h"

static int s_fail;

static void expect(const char *what, f32 got, f32 want)
{
    bool ok = got == want;
    if (!ok) s_fail++;
    printf("  %s  %-58s got %g want %g\n", ok ? "PASS" : "FAIL", what, (double)got, (double)want);
}

static XHit sample(void)
{
    XHit h;
    memset(&h, 0, sizeof h);
    h.damage = 10.0F, h.kb_damage = 9.0F;
    h.kbg = 80.0F, h.bkb = 30.0F, h.wkb = 20.0F, h.kb_mul = 1.25F;
    h.hitlag_mul = 1.5F, h.hitlag = 7;
    h.shield_damage = 3.0F;
    return h;
}

int main(void)
{
    static Sim sim;
    World *w = &sim.world;
    sim.magic = SIM_MAGIC;
    Entity m, b, m2;   // a Melee fighter, a Brawl fighter, another Melee fighter
    memset(&m, 0, sizeof m), memset(&b, 0, sizeof b), memset(&m2, 0, sizeof m2);
    m.game = m2.game = SM_GAME_MELEE;
    b.game = SM_GAME_BRAWL;

    printf("defaults\n");
    sm_param_override_clear();
    XHit h = sample(), ref = sample();
    xg_pair_scale(w, &m, &b, &h);
    expect("untouched byte for byte", memcmp(&h, &ref, sizeof h) == 0 ? 1.0F : 0.0F, 1.0F);

    printf("one pair (Melee attacks Brawl)\n");
    u32 mb = sm_param_pair(SM_GAME_MELEE, SM_GAME_BRAWL);
    sm_param_override_set("xg.hit.damage_mul", (s32)mb, 2.0F);
    sm_param_override_set("xg.hit.kb_mul", (s32)mb, 1.5F);
    sm_param_override_set("xg.hit.hitlag_mul", (s32)mb, 0.5F);
    sm_param_override_set("xg.hit.shield_damage_mul", (s32)mb, 3.0F);
    h = sample();
    xg_pair_scale(w, &m, &b, &h);
    expect("damage", h.damage, 20.0F);
    expect("kb_damage stays", h.kb_damage, 9.0F);
    expect("kbg", h.kbg, 120.0F);
    expect("bkb", h.bkb, 45.0F);
    expect("wkb stays", h.wkb, 20.0F);
    expect("XHit.kb_mul untouched (no double application)", h.kb_mul, 1.25F);
    expect("hitlag_mul", h.hitlag_mul, 0.75F);
    expect("hitlag 7 * 0.5 rounds to 4", (f32)h.hitlag, 4.0F);
    expect("shield damage", h.shield_damage, 9.0F);
    expect("hitlag factor read by a victim game", xg_hit_hitlag_mul(w, &m, &b), 0.5F);
    h = sample();
    xg_pair_scale(w, &b, &m, &h);
    expect("the reverse pair (Brawl attacks Melee) untouched", memcmp(&h, &ref, sizeof h) == 0 ? 1.0F : 0.0F, 1.0F);
    expect("reverse pair's hitlag factor", xg_hit_hitlag_mul(w, &b, &m), 1.0F);
    h = sample();
    xg_pair_scale(w, &m, &m2, &h);
    expect("a same-game pair untouched", memcmp(&h, &ref, sizeof h) == 0 ? 1.0F : 0.0F, 1.0F);

    printf("hitlag rounding\n");
    sm_param_override_set("xg.hit.hitlag_mul", (s32)mb, 0.1F);
    h = sample();
    xg_pair_scale(w, &m, &b, &h);
    expect("7 * 0.1 stays at least 1", (f32)h.hitlag, 1.0F);
    h = sample();
    h.hitlag = 0;
    xg_pair_scale(w, &m, &b, &h);
    expect("0 stays 0", (f32)h.hitlag, 0.0F);
    sm_param_override_set("xg.hit.hitlag_mul", (s32)mb, 0.0F);
    h = sample();
    xg_pair_scale(w, &m, &b, &h);
    expect("m = 0 gives 0", (f32)h.hitlag, 0.0F);
    expect("m = 0: hitlag_mul tiny and positive", h.hitlag_mul > 0.0F && h.hitlag_mul < 1e-5F ? 1.0F : 0.0F, 1.0F);
    sm_param_override_set("xg.hit.hitlag_mul", (s32)mb, 2.0F);
    h = sample();
    xg_pair_scale(w, &m, &b, &h);
    expect("7 * 2 = 14", (f32)h.hitlag, 14.0F);

    printf("bare override, exact owner first, clamp\n");
    sm_param_override_clear();
    sm_param_override_set("xg.hit.damage_mul", -1, 3.0F);
    sm_param_override_set("xg.hit.damage_mul", (s32)mb, 0.5F);
    h = sample();
    xg_pair_scale(w, &m, &b, &h);
    expect("Melee -> Brawl takes its exact owner (0.5)", h.damage, 5.0F);
    h = sample();
    xg_pair_scale(w, &b, &m, &h);
    expect("Brawl -> Melee takes the bare one (3)", h.damage, 30.0F);
    h = sample();
    xg_pair_scale(w, &m, &m2, &h);
    expect("same game: still untouched", h.damage, 10.0F);
    sm_param_override_set("xg.hit.damage_mul", -1, 1000.0F);
    h = sample();
    xg_pair_scale(w, &b, &m, &h);
    expect("clamped to the parameter's maximum", h.damage, 10.0F * kSmParams[SM_P_XG_HIT_DAMAGE_MUL].max);

    printf("cleared\n");
    sm_param_override_clear();
    h = sample();
    xg_pair_scale(w, &m, &b, &h);
    expect("back to the defaults", memcmp(&h, &ref, sizeof h) == 0 ? 1.0F : 0.0F, 1.0F);
    expect("sm_param_f is the default again", sm_param_f(SM_P_XG_HIT_KB_MUL, mb, 0), 1.0F);

    printf(s_fail ? "xhit_mul: %d FAILED\n" : "xhit_mul: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
