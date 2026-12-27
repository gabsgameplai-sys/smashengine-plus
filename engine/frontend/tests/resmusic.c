// frontend_resmusic — the victory screen's music cue (resmusic.h; data/victory/themes.toml), without game data:
//   1. the table parses: every game's fighters and results theme, from the repository's own file;
//   2. the cue per game for an example fighter (jingle id, the results theme after it), a theme shared by a series,
//      a form (Nana, Wario-Man) that takes its parent's, SSB64's table (its ids are for the sequencer to take);
//   3. the exceptions: a jingle whose stream loops replaces the results theme (Smash 4's Cloud; Ultimate's Cloud, Joker,
//      Sephiroth), a silent one has no jingle but the results theme (Kazuya), Melee has no results theme;
//   4. the cue for a finished match (resmusic_cue_of): the winner's own game's, in a mixed-game match; nothing without a winner
//      or in a no contest;
//   5. the clock (resmusic_phase_at: what plays n ticks after the start, for a viewer who joins late): the jingle for its
//      length, then the results theme (none: Melee), a looping jingle on for ever, a silent one straight to the results;
//      the start tick is the paper's landing and its stamp (deterministic, the same for the same match).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "resmusic.h"
#include "sm_path.h"
#include "ui/paperfx.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                            \
    do {                                                                                                                         \
        if (!(c)) {                                                                                                              \
            s_fail++;                                                                                                            \
            printf("  FAIL  ");                                                                                                  \
            printf(__VA_ARGS__);                                                                                                 \
            printf("\n");                                                                                                        \
        }                                                                                                                        \
    } while (0)

static ResMusic s_t;
static Manifest s_mf;

static bool cue(s32 game, const char *fighter, ResCue *c) { return resmusic_cue(&s_t, &s_mf, game, fighter, c); }

static void table(void)
{
    printf("1. the table\n");
    static const s32 want[MGAME_COUNT] = { 12, 28, 41, 65, 91 };
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        CHECK(s_t.game[g].present, "%s is in the table", kManifestGameKeys[g]);
        CHECK(s_t.game[g].nfighter == want[g], "%s maps %d fighters (want %d)", kManifestGameKeys[g], (int)s_t.game[g].nfighter, (int)want[g]);
    }
    CHECK(!strcmp(s_t.game[MGAME_BRAWL].results, "X08"), "Brawl's results theme X08 (%s)", s_t.game[MGAME_BRAWL].results);
    CHECK(!strcmp(s_t.game[MGAME_SM4SH].results, "CRS24_VS_Result"), "Smash 4's (%s)", s_t.game[MGAME_SM4SH].results);
    CHECK(!strcmp(s_t.game[MGAME_ULTIMATE].results, "crs24_vs_result"), "Ultimate's (%s)", s_t.game[MGAME_ULTIMATE].results);
    CHECK(!strcmp(s_t.game[MGAME_SSB64].results, "Results"), "SSB64's (%s)", s_t.game[MGAME_SSB64].results);
    CHECK(!s_t.game[MGAME_MELEE].results[0], "Melee has none (%s)", s_t.game[MGAME_MELEE].results);
    CHECK(s_t.game[MGAME_ULTIMATE].nreplace == 3 && s_t.game[MGAME_SM4SH].nreplace == 1, "the loop exceptions: %d, %d",
          (int)s_t.game[MGAME_ULTIMATE].nreplace, (int)s_t.game[MGAME_SM4SH].nreplace);
    CHECK(s_t.game[MGAME_ULTIMATE].nsilent == 1, "Kazuya is the silent one");
}

static void per_game(void)
{
    printf("2. the cue per game\n");
    ResCue c;
    static const struct { s32 game; const char *jingle, *results; } k[] = {
        { MGAME_SSB64, "WinMario", "Results" },        { MGAME_MELEE, "ff_mario", "" },
        { MGAME_BRAWL, "Z01", "X08" },                 { MGAME_SM4SH, "Z01_F_Mario", "CRS24_VS_Result" },
        { MGAME_ULTIMATE, "z01_f_mario", "crs24_vs_result" },
    };
    for (u32 i = 0; i < sizeof k / sizeof k[0]; i++) {
        CHECK(cue(k[i].game, "mario", &c), "%s: Mario has a cue", kManifestGameKeys[k[i].game]);
        CHECK(!strcmp(c.jingle, k[i].jingle) && !strcmp(c.results, k[i].results), "%s: jingle %s, results %s (want %s, %s)", kManifestGameKeys[k[i].game],
              c.jingle, c.results, k[i].jingle, k[i].results);
        CHECK(c.game == k[i].game && !c.jingle_loops, "%s: its game, not looping", kManifestGameKeys[k[i].game]);
        CHECK(k[i].game == MGAME_SSB64 || c.jingle_seconds > 1.0F, "%s: the jingle's length is known (%.2f)", kManifestGameKeys[k[i].game], (double)c.jingle_seconds);
    }
    ResCue a, b;
    cue(MGAME_MELEE, "mario", &a), cue(MGAME_MELEE, "luigi", &b);
    CHECK(!strcmp(a.jingle, b.jingle), "Melee: Mario and Luigi share ff_mario (%s, %s)", a.jingle, b.jingle);
    cue(MGAME_MELEE, "pikachu", &a), cue(MGAME_MELEE, "jigglypuff", &b);
    CHECK(!strcmp(a.jingle, b.jingle), "Melee: Pikachu and Jigglypuff share one (%s, %s)", a.jingle, b.jingle);
    cue(MGAME_SSB64, "pikachu", &a), cue(MGAME_SSB64, "jigglypuff", &b);
    CHECK(!strcmp(a.jingle, "WinPMonsters") && !strcmp(b.jingle, "WinPMonsters"), "SSB64: the Pokemon share WinPMonsters");
    // a form: Nana has her own entry in Melee; Wario-Man none in Brawl and takes Wario's
    cue(MGAME_MELEE, "nana", &a), cue(MGAME_MELEE, "ice_climbers", &b);
    CHECK(a.jingle[0] && !strcmp(a.jingle, b.jingle), "Melee: Nana plays the Ice Climbers' (%s, %s)", a.jingle, b.jingle);
    cue(MGAME_BRAWL, "wario_man", &a), cue(MGAME_BRAWL, "wario", &b);
    CHECK(a.jingle[0] && !strcmp(a.jingle, b.jingle), "Brawl: Wario-Man plays Wario's (%s, %s)", a.jingle, b.jingle);
    // no entry and no parent: nothing (Melee's hands); the game's default where it has one
    CHECK(!cue(MGAME_MELEE, "master_hand", &a), "Melee: Master Hand has no jingle and the game no results theme");
    CHECK(cue(MGAME_BRAWL, "master_hand", &a) && !a.jingle[0] && !strcmp(a.results, "X08"), "Brawl: a fighter with no jingle still gets the results theme");
    CHECK(!resmusic_cue(&s_t, &s_mf, MGAME_COUNT, "mario", &a), "a game out of range");
}

static void exceptions(void)
{
    printf("3. the exceptions\n");
    ResCue c;
    static const struct { s32 game; const char *id; } loops[] = { { MGAME_SM4SH, "cloud" }, { MGAME_ULTIMATE, "cloud" }, { MGAME_ULTIMATE, "joker" }, { MGAME_ULTIMATE, "sephiroth" } };
    for (u32 i = 0; i < sizeof loops / sizeof loops[0]; i++) {
        CHECK(cue(loops[i].game, loops[i].id, &c), "%s %s: a cue", kManifestGameKeys[loops[i].game], loops[i].id);
        CHECK(c.jingle[0] && c.jingle_loops && !c.results[0], "%s %s: a looping jingle (%s) and no results theme after it (%s)", kManifestGameKeys[loops[i].game],
              loops[i].id, c.jingle, c.results);
    }
    CHECK(cue(MGAME_ULTIMATE, "kazuya", &c) && !c.jingle[0] && !strcmp(c.results, "crs24_vs_result"), "Ultimate Kazuya: no music jingle (silent), the results theme at once (%s | %s)", c.jingle, c.results);
    CHECK(resmusic_phase_at(&c, 0) == RM_RESULTS, "Kazuya's clock starts on the results theme");
    CHECK(cue(MGAME_MELEE, "fox", &c) && c.jingle[0] && !c.results[0], "Melee: a jingle and no results theme");
}

static FsState *match(s32 g0, const char *f0, s32 g1, const char *f1, u8 winner)
{
    FsState *st = calloc(1, sizeof *st);
    st->desc.slot[0] = (MatchSlot){ 1, (u8)g0, (s16)manifest_find(&s_mf, f0), 0, 0, 0 };
    st->desc.slot[1] = (MatchSlot){ 1, (u8)g1, (s16)manifest_find(&s_mf, f1), 0, 0, 0 };
    st->stats.nplayers = 2;
    st->stats.out_order[winner == 0 ? 1 : 0] = 1;
    st->stats.nout = 1;
    st->stats.winner = winner;
    st->seed = 0x1234u, st->match_count = 3;
    return st;
}

static void of_match(void)
{
    printf("4. the cue for a finished match\n");
    ResCue c;
    FsState *st = match(MGAME_ULTIMATE, "cloud", MGAME_MELEE, "mario", 0);
    SessionContent sc;
    memset(&sc, 0, sizeof sc);
    sc.manifest = &s_mf;
    CHECK(resmusic_cue_of(&s_t, st, &sc, &c) && c.game == MGAME_ULTIMATE && !strcmp(c.jingle, "z85_f_cloud"), "a mixed match won by Ultimate's Cloud: his own game's (%s %s)", kManifestGameKeys[c.game], c.jingle);
    st->stats.winner = 1, st->stats.out_order[0] = 0, st->stats.out_order[1] = 0;
    st->stats.out_order[0] = 1, st->stats.out_order[1] = 0;
    CHECK(resmusic_cue_of(&s_t, st, &sc, &c) && c.game == MGAME_MELEE && !strcmp(c.jingle, "ff_mario") && !c.results[0], "won by Melee's Mario: Melee's, no results theme (%s %s)", kManifestGameKeys[c.game], c.jingle);
    st->stats.winner = 0xFF;
    CHECK(!resmusic_cue_of(&s_t, st, &sc, &c), "no winner: nothing");
    st->stats.winner = 1, st->stats.nplayers = 1;
    CHECK(!resmusic_cue_of(&s_t, st, &sc, &c), "no contest (one player): nothing");
    free(st);
}

static void clock_(void)
{
    printf("5. the clock\n");
    ResCue c;
    cue(MGAME_BRAWL, "mario", &c);   // Z01: 8.2 s = 492 ticks
    const u32 len = (u32)(c.jingle_seconds * 60.0F + 0.999F);
    CHECK(len > 400 && len < 600, "Z01's length in ticks: %u", (unsigned)len);
    CHECK(resmusic_phase_at(&c, 0) == RM_JINGLE && resmusic_phase_at(&c, len - 1) == RM_JINGLE, "the jingle plays for its length");
    CHECK(resmusic_phase_at(&c, len) == RM_RESULTS && resmusic_phase_at(&c, len + 5000) == RM_RESULTS, "then the results theme, on");
    cue(MGAME_MELEE, "mario", &c);
    CHECK(resmusic_phase_at(&c, 10) == RM_JINGLE && resmusic_phase_at(&c, 100000) == RM_NONE, "Melee: the jingle, then silence");
    cue(MGAME_ULTIMATE, "cloud", &c);
    CHECK(resmusic_phase_at(&c, 0) == RM_JINGLE && resmusic_phase_at(&c, 1000000) == RM_JINGLE, "a looping jingle plays on for ever");
    // the start: the paper's landing and its stamp, deterministic
    FsState *st = match(MGAME_BRAWL, "mario", MGAME_BRAWL, "luigi", 0);
    const u32 a = resmusic_start_tick(st), b = resmusic_start_tick(st);
    CHECK(a == b && a >= 22 && a <= 70, "the start tick is deterministic and in the paper's window (%u)", (unsigned)a);
    st->match_count = 9;
    const u32 seed = paper_seed(st->seed, st->match_count, st->stats.winner);
    CHECK(resmusic_start_tick(st) == paper_land_tick(paper_anim_of(seed)) + 2u, "it is paper_land_tick + 2");
    for (u32 m = 0; m < 16; m++) {   // every entrance's start is in the window
        st->match_count = m;
        const u32 s = resmusic_start_tick(st);
        CHECK(s >= 22 && s <= 70, "match %u starts at %u", (unsigned)m, (unsigned)s);
    }
    free(st);
    CHECK(resmusic_enabled(), "on unless $SM_RES_MUSIC=0");
    // a viewer joining at results tick N (before the start: waits; during the jingle: the jingle; after: the results theme)
    cue(MGAME_SM4SH, "mario", &c);
    const u32 start = 40, jl = (u32)(c.jingle_seconds * 60.0F + 0.999F);
    CHECK(resmusic_phase_at(&c, 0) == RM_JINGLE, "joining at the start: the jingle from the top");
    CHECK(resmusic_phase_at(&c, 100) == RM_JINGLE, "joining 100 ticks in: the jingle (from the top)");
    CHECK(resmusic_phase_at(&c, jl + 3) == RM_RESULTS, "joining after the jingle: the results theme (start %u, jingle %u ticks)", (unsigned)start, (unsigned)jl);
}

int main(void)
{
    char err[200] = "";
    if (resmusic_load(&s_t, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/fighters.toml", sm_data_dir());
    if (manifest_load(&s_mf, path, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    table();
    per_game();
    exceptions();
    of_match();
    clock_();
    printf(s_fail ? "frontend_resmusic: %d FAILED\n" : "frontend_resmusic: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
