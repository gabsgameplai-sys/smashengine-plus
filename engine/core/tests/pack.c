// core_pack — param packs (sm_pack.h), no game data, engine parameters only:
//   1. a file parses to sorted entries: an exact owner ("name@0302"), "common", and no owner (every owner); the header keys
//      are read; comments outside quotes are ignored, a '#' inside quotes is not;
//   2. an unknown name is skipped and counted, an out-of-range value is clamped and counted;
//   3. a malformed file fails with a line number and leaves an empty pack: NaN, a repeated entry, a bad owner, a missing or
//      unsupported version, an unknown table or key, an unterminated quote;
//   4. write then parse gives the same entries and the same hash; the hash ignores the name and description but not a value;
//   5. a bound pack is read by sm_param_f: it beats the developer override and the default, the match's edits beat it, an exact
//      owner beats an all-owners entry, and unbound (outside a tick) it is not seen;
//   6. sm_pack_find prefers the exact owner; set, unset and fold (a match's edits into a pack) validate as a commit does;
//   7. the [controls] section (the controller options a pack takes over, research/ui/controls_plan.md §4.3.1): "buffer = true"
//      takes the buffer over; an option no pack can take over and an unknown name are skipped and counted; a value that is
//      not true / false fails; it survives write then parse, it changes the hash, and a pack without it hashes as before.
//
//   build/core_pack
#include <stdio.h>
#include <string.h>

#include "sm_inopts.h"
#include "sm_pack.h"
#include "sm_sim.h"

static int s_fail;

static void expect(const char *what, double got, double want)
{
    bool ok = got == want;
    if (!ok) s_fail++;
    printf("  %s  %-62s got %g want %g\n", ok ? "PASS" : "FAIL", what, got, want);
}

static int parse(SmPack *p, const char *text, char *err)
{
    err[0] = 0;
    return sm_pack_parse(p, text, strlen(text), err, 160);
}

static int fails(const char *what, const char *text, const char *want_in_err)
{
    SmPack p;
    char err[160];
    int rc = parse(&p, text, err);
    bool ok = rc != 0 && strstr(err, want_in_err) && p.n == 0 && !p.e;
    if (!ok) s_fail++;
    printf("  %s  %-30s -> \"%s\"\n", ok ? "PASS" : "FAIL", what, err);
    return rc;
}

int main(void)
{
    const u32 mb = sm_param_pair(SM_GAME_MELEE, SM_GAME_BRAWL);
    SmPack p, q;
    char err[160];

    printf("parse\n");
    char good[1024];
    snprintf(good, sizeof good,
        "# a pack\n"
        "version = 1\n"
        "name = \"Test # pack\"   # the hash inside quotes is part of the name\n"
        "game = \"brawl\"\n"
        "description = \"two lines of text\"\n"
        "\n"
        "[values]\n"
        "\"xg.hit.kb_mul@%04X\" = 1.5\n"
        "\"xg.hit.kb_mul\" = 1.25     # every other owner\n"
        "\"xg.hit.damage_mul@common\" = 2\n"
        "\"xg.hit.hitlag_mul\" = 99    # past the range: clamped\n"
        "\"no.such.parameter\" = 3     # unknown: skipped\n", (unsigned)mb);
    expect("parses", parse(&p, good, err), 0);
    expect("name keeps a '#' inside quotes", strcmp(p.name, "Test # pack"), 0);
    expect("game", strcmp(p.game, "brawl"), 0);
    expect("four entries (one skipped)", p.n, 4);
    expect("skipped counted", p.skipped, 1);
    expect("clamped counted", p.clamped, 1);
    f32 v = 0;
    expect("exact owner", sm_pack_find(&p, SM_P_XG_HIT_KB_MUL, mb, &v) && v == 1.5F, 1);
    expect("another owner gets the all-owners value", sm_pack_find(&p, SM_P_XG_HIT_KB_MUL, sm_param_pair(SM_GAME_BRAWL, SM_GAME_MELEE), &v) && v == 1.25F, 1);
    expect("common owner", sm_pack_find(&p, SM_P_XG_HIT_DAMAGE_MUL, SM_PARAM_COMMON, &v) && v == 2.0F, 1);
    sm_pack_find(&p, SM_P_XG_HIT_HITLAG_MUL, 7, &v);
    expect("an out-of-range value is clamped to the max", v, kSmParams[SM_P_XG_HIT_HITLAG_MUL].max);
    expect("a parameter the pack lacks", sm_pack_find(&p, SM_P_XG_HOLD_BASE, 0, &v), 0);
    int sorted = 1;
    for (u32 i = 1; i < p.n; i++)
        if (p.e[i - 1].sym > p.e[i].sym || (p.e[i - 1].sym == p.e[i].sym && p.e[i - 1].owner >= p.e[i].owner)) sorted = 0;
    expect("entries are sorted, without repeats", sorted, 1);

    printf("malformed files\n");
    fails("NaN", "version = 1\n[values]\n\"xg.hit.kb_mul\" = nan\n", "not a usable value");
    fails("not a number", "version = 1\n[values]\n\"xg.hit.kb_mul\" = fast\n", "not a number");
    fails("repeated entry", "version = 1\n[values]\n\"xg.hit.kb_mul\" = 1\n\"xg.hit.kb_mul\" = 2\n", "set twice");
    fails("bad owner", "version = 1\n[values]\n\"xg.hit.kb_mul@zz\" = 1\n", "not an owner");
    fails("no version", "name = \"x\"\n", "no version");
    fails("future version", "version = 2\n", "unsupported pack version");
    fails("unknown table", "version = 1\n[other]\n", "unknown table");
    fails("unknown key", "version = 1\nspeed = 3\n", "unknown key");
    fails("unterminated quote", "version = 1\n[values]\n\"xg.hit.kb_mul = 1\n", "line 3");
    fails("line number", "version = 1\n[values]\n\n\"xg.hit.kb_mul\" = ??\n", "line 4");

    printf("write, hash\n");
    char out[2048];
    size_t len = sm_pack_write(&p, out, sizeof out);
    expect("the text fits", len < sizeof out, 1);
    expect("write then parse", sm_pack_parse(&q, out, len, err, sizeof err), 0);
    expect("same entry count", q.n, p.n);
    expect("same bytes", memcmp(q.e, p.e, p.n * sizeof *p.e) == 0, 1);
    expect("same hash", sm_pack_hash(&q) == sm_pack_hash(&p), 1);
    expect("round trip keeps the name", strcmp(q.name, p.name), 0);
    snprintf(q.name, sizeof q.name, "Another name");
    snprintf(q.description, sizeof q.description, "...");
    expect("the hash ignores name and description", sm_pack_hash(&q) == sm_pack_hash(&p), 1);
    sm_pack_set(&q, SM_P_XG_HIT_KB_MUL, mb, 1.75F);
    expect("but not a value", sm_pack_hash(&q) != sm_pack_hash(&p), 1);
    char tiny[16];
    expect("a short buffer reports the needed length", sm_pack_write(&p, tiny, sizeof tiny) == len, 1);
    SmPack empty;
    memset(&empty, 0, sizeof empty);
    expect("an empty pack hashes, and differently from a non-empty one", sm_pack_hash(&empty) != sm_pack_hash(&p), 1);

    printf("[controls]\n");
    {
        const u64 h0 = sm_pack_hash(&p);
        char ctl[1400];
        snprintf(ctl, sizeof ctl, "%s\n[controls]\nbuffer = true   # the players' buffer in a pack\nucf = true\nwarp_drive = true\n", good);
        SmPack c;
        expect("a pack with [controls] parses", parse(&c, ctl, err), 0);
        expect("it takes the buffer over", c.controls, SM_INOPT_BIT(SM_INOPT_BUFFER));
        expect("UCF (no \"in a pack\" value) and an unknown name skipped and counted", c.skipped, 3);
        expect("the values are the same", c.n == p.n && !memcmp(c.e, p.e, p.n * sizeof *p.e), 1);
        expect("the section changes the hash", sm_pack_hash(&c) != h0, 1);
        char cout[2048];
        size_t cl = sm_pack_write(&c, cout, sizeof cout);
        SmPack cb;
        expect("write then parse", sm_pack_parse(&cb, cout, cl, err, sizeof err), 0);
        expect("...keeps [controls]", cb.controls, c.controls);
        expect("...and the hash", sm_pack_hash(&cb) == sm_pack_hash(&c), 1);
        SmPack cc;
        expect("a copy keeps [controls]", sm_pack_copy(&cc, &c) && cc.controls == c.controls && sm_pack_hash(&cc) == sm_pack_hash(&c), 1);
        snprintf(ctl, sizeof ctl, "%s\n[controls]\nbuffer = false\n", good);
        SmPack off;
        expect("buffer = false: nothing taken over", parse(&off, ctl, err) == 0 && off.controls == 0 && sm_pack_hash(&off) == h0, 1);
        expect("the text of a pack without it has no [controls]", strstr(out, "[controls]") == NULL, 1);
        fails("controls value", "version = 1\n[controls]\nbuffer = 3\n", "true or false");
        sm_pack_free(&c);
        sm_pack_free(&cb);
        sm_pack_free(&cc);
        sm_pack_free(&off);
    }

    printf("set, unset, fold\n");
    expect("an unknown key is refused", sm_pack_set(&q, SM_P_COUNT + 5, 0, 1.0F), SM_PC_BAD_SYM);
    float zero = 0.0F;
    expect("NaN is refused", sm_pack_set(&q, SM_P_XG_HIT_KB_MUL, 1, zero / zero), SM_PC_BAD_VALUE);
    u32 n0 = q.n;
    expect("unset an entry", sm_pack_unset(&q, SM_P_XG_HIT_KB_MUL, mb), 1);
    expect("...it is gone", q.n, n0 - 1);
    expect("unset an absent entry", sm_pack_unset(&q, SM_P_XG_HIT_KB_MUL, mb), 0);
    static ParamState edits;
    sm_param_commit(&edits, SM_P_XG_HIT_KB_MUL, mb, 3.0F);
    sm_param_commit(&edits, SM_P_XG_HOLD_BASE, SM_PARAM_COMMON, 40.0F);
    expect("fold applies every edit", sm_pack_fold(&q, &edits), 2);
    sm_pack_find(&q, SM_P_XG_HIT_KB_MUL, mb, &v);
    expect("a folded edit replaces the pack's value", v, 3.0F);
    expect("a folded edit adds a new entry", sm_pack_find(&q, SM_P_XG_HOLD_BASE, SM_PARAM_COMMON, &v) && v == 40.0F, 1);

    printf("a bound pack in sm_param_f\n");
    {
        SmPack bp;
        memset(&bp, 0, sizeof bp);
        sm_pack_set(&bp, SM_P_XG_HIT_KB_MUL, SM_PARAM_OWNER_ALL, 1.4f);
        sm_pack_set(&bp, SM_P_XG_HIT_KB_MUL, mb, 1.8f);
        sm_param_override_clear();
        const u32 other = sm_param_pair(SM_GAME_BRAWL, SM_GAME_MELEE);
        expect("unbound: the default", sm_param_f(SM_P_XG_HIT_KB_MUL, mb, 0), kSmParams[SM_P_XG_HIT_KB_MUL].def);
        sm_pack_bind(&bp);
        expect("bound: the exact owner's entry", sm_param_f(SM_P_XG_HIT_KB_MUL, mb, 0), 1.8f);
        expect("bound: another owner gets the all-owners entry", sm_param_f(SM_P_XG_HIT_KB_MUL, other, 0), 1.4f);
        expect("bound: a parameter the pack lacks keeps its default", sm_param_f(SM_P_XG_HIT_DAMAGE_MUL, mb, 0), kSmParams[SM_P_XG_HIT_DAMAGE_MUL].def);
        sm_param_override_set("xg.hit.kb_mul", -1, 1.1f);
        expect("the pack beats the developer override", sm_param_f(SM_P_XG_HIT_KB_MUL, mb, 0), 1.8f);
        sm_param_override_clear();
        static ParamState ed;
        memset(&ed, 0, sizeof ed);
        sm_param_commit(&ed, SM_P_XG_HIT_KB_MUL, mb, 2.2f);
        sm_param_bind(&ed);
        expect("the match's edits beat the pack", sm_param_f(SM_P_XG_HIT_KB_MUL, mb, 0), 2.2f);
        expect("...for their own owner only", sm_param_f(SM_P_XG_HIT_KB_MUL, other, 0), 1.4f);
        sm_param_bind(NULL);
        SmPack empty;
        memset(&empty, 0, sizeof empty);
        sm_pack_bind(&empty);
        expect("an empty pack is no pack", sm_param_f(SM_P_XG_HIT_KB_MUL, mb, 0), kSmParams[SM_P_XG_HIT_KB_MUL].def);
        sm_pack_bind(NULL);
        expect("unbound again", sm_param_f(SM_P_XG_HIT_KB_MUL, mb, 0), kSmParams[SM_P_XG_HIT_KB_MUL].def);
        sm_pack_free(&bp);
    }

    sm_pack_free(&p), sm_pack_free(&q);
    expect("free leaves it empty", p.n == 0 && p.e == NULL, 1);
    printf("%s\n", s_fail ? "FAILED" : "all passed");
    return s_fail ? 1 : 0;
}
