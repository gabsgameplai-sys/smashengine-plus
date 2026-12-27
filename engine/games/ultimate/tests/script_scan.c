// script_scan.c — ult_script_scan.h on synthetic compiled game scripts (no game data): the Aegis's blade by ArticleModule::add_motion_partial in a
// callscript sub-script (claim ult.eflame.esword-open, Pyra's game_attacks4: callscript of the to_open sub-script at frame 6, of to_close at 42) and
// a box's AttackModule::set_optional_hit_effect, cleared by a later ATTACK of the same id (claim ult.vfx.optional-hit-effect).
#include "../ult_script_scan.h"

#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static uint32_t W[256], n;
static uint32_t fb(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }
static void op(uint32_t o, uint32_t na) { W[n++] = o << 24 | na; }
static void wait_abs(float f) { op(SOP_WAIT_ABS, 1), W[n++] = fb(f); }
static uint32_t call(void) { op(SOP_CALL, 1), W[n++] = 0; return n - 1; }   // (the target patched later)
// a SOP_GAME op: class, CRC, two words of its own, then (tag << 24 | high byte, low word) pairs, self first
static void game(uint32_t cls, uint32_t crc, uint32_t npair, const uint32_t *pairs)
{
    op(SOP_GAME, 4 + 2 * (1 + npair));
    W[n++] = cls, W[n++] = crc, W[n++] = 0, W[n++] = 0;
    W[n++] = (uint32_t)ULT_ARG_SELF << 24, W[n++] = 0;
    for (uint32_t k = 0; k < 2 * npair; k++) W[n++] = pairs[k];
}
#define H40(h) ((uint32_t)ULT_ARG_HASH40 << 24 | (uint32_t)((h) >> 32)), (uint32_t)(h)
#define CONST(v) ((uint32_t)ULT_ARG_CONST << 24), (uint32_t)(v)
#define INT(v) ((uint32_t)ULT_ARG_INT << 24), (uint32_t)(v)
#define F32(v) ((uint32_t)ULT_ARG_FLOAT << 24), fb(v)

enum { CRC_PARTIAL = 0x1111, CRC_OPT = 0x2222, CRC_ATTACK = 0x3333, CRC_OTHER = 0x4444 };
static const uint64_t TO_OPEN = 0x07439e926bull, TO_CLOSE = 0x08183db0f4ull, EXPL = 0x1b248dafafull, OTHER = 0x0123456789ull;

int main(void)
{
    // main: frame 6 callscript open; frame 18 ATTACK 0 + its optional effect, ATTACK 1 without; a negated is_excute guard around another optional
    // effect; frame 30 ATTACK 0 again (clears it); frame 42 callscript close; end. The sub-scripts after the end.
    wait_abs(6.0F);
    const uint32_t c_open = call();
    wait_abs(18.0F);
    game(ULT_SOP_HITBOX, CRC_ATTACK, 1, (const uint32_t[]){ INT(0) });
    game(ULT_SOP_HITBOX_MOD, CRC_OPT, 2, (const uint32_t[]){ INT(0), H40(EXPL) });
    game(ULT_SOP_HITBOX, CRC_ATTACK, 1, (const uint32_t[]){ INT(1) });
    op(SOP_IF_EXEC, 2);
    const uint32_t guard = n;
    W[n++] = 0, W[n++] = 1;   // (negated: skipped by the scan, as the vfx's)
    game(ULT_SOP_HITBOX_MOD, CRC_OPT, 2, (const uint32_t[]){ INT(1), H40(OTHER) });
    W[guard] = n;
    wait_abs(30.0F);
    game(ULT_SOP_HITBOX, CRC_ATTACK, 1, (const uint32_t[]){ INT(0) });
    wait_abs(42.0F);
    const uint32_t c_close = call();
    game(ULT_SOP_OTHER, CRC_OTHER, 0, NULL);
    op(SOP_END, 0);
    W[c_open] = n;
    game(ULT_SOP_ARTICLE, CRC_PARTIAL, 4, (const uint32_t[]){ CONST(0), CONST(1), H40(TO_OPEN), F32(5.0F) });
    op(SOP_RETURN, 0);
    W[c_close] = n;
    game(ULT_SOP_ARTICLE, CRC_PARTIAL, 4, (const uint32_t[]){ CONST(0), CONST(1), H40(TO_CLOSE), F32(3.33F) });
    op(SOP_RETURN, 0);

    uint64_t k = 0;
    float rate = 0.0F, at = -1.0F;
    CHECK(!ult_scan_partial(W, n, 5.0F, CRC_PARTIAL, &k, &rate, &at));   // (shut before the call)
    CHECK(ult_scan_partial(W, n, 6.0F, CRC_PARTIAL, &k, &rate, &at) && k == TO_OPEN && rate == 5.0F && at == 6.0F);
    CHECK(ult_scan_partial(W, n, 41.0F, CRC_PARTIAL, &k, &rate, &at) && k == TO_OPEN);
    CHECK(ult_scan_partial(W, n, 60.0F, CRC_PARTIAL, &k, &rate, &at) && k == TO_CLOSE && rate == 3.33F && at == 42.0F);

    CHECK(ult_scan_optional_hit(W, n, 17.0F, CRC_OPT, CRC_ATTACK, 0) == 0);
    CHECK(ult_scan_optional_hit(W, n, 18.5F, CRC_OPT, CRC_ATTACK, 0) == EXPL);
    CHECK(ult_scan_optional_hit(W, n, 18.5F, CRC_OPT, CRC_ATTACK, 1) == 0);    // (its only one is behind a negated guard)
    CHECK(ult_scan_optional_hit(W, n, 29.0F, CRC_OPT, CRC_ATTACK, 0) == EXPL);
    CHECK(ult_scan_optional_hit(W, n, 31.0F, CRC_OPT, CRC_ATTACK, 0) == 0);    // (a new box 0 at 30)
    {   // the script articles (claim ult.model.script-articles): generate_article(id, linked) at 4, a second asked for the same id at 5 keeps the first, generate_article_enable of
        // another id at 6, remove_exist of the first at 20; a call with a name that is neither is ignored
        enum { CRC_GEN = 0x5001, CRC_GEN2 = 0x5002, CRC_RM = 0x5003, CRC_RM2 = 0x5004 };
        const uint32_t crc[4] = { CRC_GEN, CRC_GEN2, CRC_RM, CRC_RM2 };
        n = 0;
        wait_abs(4.0F);
        game(ULT_SOP_ARTICLE, CRC_GEN, 3, (const uint32_t[]){ CONST(7), ((uint32_t)ULT_ARG_BOOL << 24), 1, INT(-1) });
        wait_abs(5.0F);
        game(ULT_SOP_ARTICLE, CRC_GEN, 3, (const uint32_t[]){ CONST(7), ((uint32_t)ULT_ARG_BOOL << 24), 0, INT(-1) });
        wait_abs(6.0F);
        game(ULT_SOP_ARTICLE, CRC_GEN2, 3, (const uint32_t[]){ CONST(9), ((uint32_t)ULT_ARG_BOOL << 24), 0, INT(-1) });
        game(ULT_SOP_OTHER, CRC_OTHER, 1, (const uint32_t[]){ CONST(11) });
        wait_abs(20.0F);
        game(ULT_SOP_ARTICLE, CRC_RM, 2, (const uint32_t[]){ CONST(7), INT(0) });
        op(SOP_END, 0);
        UltScanArt sa;
        CHECK(ult_scan_articles(W, n, 3.0F, crc, &sa, 8) == 0);
        CHECK(ult_scan_articles(W, n, 4.0F, crc, &sa, 8) == 1 && sa.id[0] == 7 && sa.linked[0] == 1 && sa.at[0] == 4.0F);
        CHECK(ult_scan_articles(W, n, 10.0F, crc, &sa, 8) == 2 && sa.id[1] == 9 && sa.linked[1] == 0 && sa.linked[0] == 1);   // (the second ask of 7 keeps the first's link and frame)
        CHECK(ult_scan_articles(W, n, 25.0F, crc, &sa, 8) == 1 && sa.id[0] == 9);   // (7 removed, 9 closed up)
        CHECK(ult_scan_articles(W, n, 10.0F, crc, &sa, 1) == 1 && sa.id[0] == 7);   // (the cap)
    }
    if (!fails) printf("script_scan: ok\n");
    return fails ? 1 : 0;
}
