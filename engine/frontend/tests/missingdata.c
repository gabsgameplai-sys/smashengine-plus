// frontend_missingdata — game files and cache files going missing (FRONTEND "Game files and cache files going missing").
// No game data needed: every file is made here, in a scratch folder.
//
//   frontend_missingdata
//
// Checks:
//   1. sm_gamefile: a loss is kept once per game (the first file and reason), its serial moves on a loss and a recovery only;
//   2. datamiss: a loss and a recovery each make one line, a match that can't load one line per LOADING; the words name the
//      file's last part, never a full path, and never how game data is obtained;
//   3. startup: library_detect on a missing source, an empty file, an unreadable one, an N64 ROM cut short, a GameCube image cut
//      short (its file table past the end) and a data.arc cut short: each named as such, none LIB_OK;
//   4. Melee's disc reader refuses an image whose file table lies past its end (gciso_open), rather than reading zeros;
//   5. the library keeps a missing source's game (its #game line), so the games page puts it on that game's card;
//   6. a room's LOADING whose ready frames say "can't load" (pad_sys_ready_noload) goes back to the character select instead of
//      starting the match.
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "datamiss.h"
#include "fsession.h"
#include "importreport.h"
#include "library.h"
#include "melee_iso.h"
#include "sm_assets.h"
#include "sm_cache.h"
#include "sm_gamefile.h"

#define DIR "/tmp/smashengine/missingdata/test"

static int s_fail;
#define CHECK(c, ...)                                         \
    do {                                                      \
        if (!(c)) {                                           \
            s_fail++;                                         \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);       \
            printf(__VA_ARGS__);                              \
            printf("\n");                                     \
        }                                                     \
    } while (0)

static void be32w(u8 *p, u32 v) { p[0] = (u8)(v >> 24), p[1] = (u8)(v >> 16), p[2] = (u8)(v >> 8), p[3] = (u8)v; }
static void le32w(u8 *p, u32 v) { p[0] = (u8)v, p[1] = (u8)(v >> 8), p[2] = (u8)(v >> 16), p[3] = (u8)(v >> 24); }

// A file of `size` bytes starting with `head` (the rest zeros).
static void write_file(const char *rel, const void *head, size_t n, size_t size)
{
    char p[512];
    snprintf(p, sizeof p, DIR "/%s", rel);
    FILE *f = fopen(p, "wb");
    if (!f) { printf("can't write %s\n", p); exit(1); }
    if (n) fwrite(head, 1, n, f);
    if (size > n) fseek(f, (long)(size - 1), SEEK_SET), fputc(0, f);
    fclose(f);
}

static bool no_full_path(const char *t) { return !strstr(t, DIR) && !strstr(t, "/tmp/"); }

// Words a player-facing line never uses (CLAUDE.md: never how game data is obtained).
static bool plain_words(const char *t)
{
    static const char *const kBad[] = { "decrypt", "dump", "key", "rip" };
    char low[512];
    size_t i = 0;
    for (; t[i] && i < sizeof low - 1; i++) low[i] = (char)(t[i] >= 'A' && t[i] <= 'Z' ? t[i] + 32 : t[i]);
    low[i] = 0;
    for (size_t k = 0; k < sizeof kBad / sizeof kBad[0]; k++)
        if (strstr(low, kBad[k])) return false;
    return true;
}

// --- 1, 2 -----------------------------------------------------------------------------------------------

static void losses(void)
{
    sm_gamefile_reset();
    const u32 s0 = sm_gamefile_serial();
    CHECK(!sm_gamefile_is_lost(SM_GAME_MELEE, NULL, 0, NULL, 0), "nothing lost at first");
    sm_gamefile_lost(SM_GAME_MELEE, "/Volumes/Games/melee.iso", "a read failed");
    sm_gamefile_lost(SM_GAME_MELEE, "/Volumes/Games/other.iso", "again");   // (the first is kept)
    char path[256], why[128];
    CHECK(sm_gamefile_is_lost(SM_GAME_MELEE, path, sizeof path, why, sizeof why) && !strcmp(path, "/Volumes/Games/melee.iso"),
          "the first loss kept (%s)", path);
    CHECK(sm_gamefile_serial() == s0 + 1, "one serial step for a loss said twice (%u)", (unsigned)(sm_gamefile_serial() - s0));
    CHECK(!sm_gamefile_is_lost(SM_GAME_BRAWL, NULL, 0, NULL, 0), "another game untouched");

    DataMiss m = { 0 };
    const u64 t = 1000000000ull;
    CHECK(datamiss_poll(&m, t), "a loss makes a line");
    const char *l = datamiss_line(&m, t);
    CHECK(l && strstr(l, "MELEE.ISO") && no_full_path(l) && plain_words(l), "the loss's line: %s", l ? l : "(none)");
    CHECK(!datamiss_poll(&m, t + 1), "said once");
    CHECK(datamiss_line(&m, t + DATAMISS_SHOW_NS + 1) == NULL, "gone after its time");
    sm_gamefile_found(SM_GAME_MELEE);
    CHECK(!sm_gamefile_is_lost(SM_GAME_MELEE, NULL, 0, NULL, 0) && sm_gamefile_serial() == s0 + 2, "found again");
    CHECK(datamiss_poll(&m, t + 2) && (l = datamiss_line(&m, t + 2)) && plain_words(l), "the recovery's line: %s", l ? l : "(none)");

    datamiss_load_failed(&m, MGAME_BRAWL, "fighter/Fighter.pac unreadable", 500, t + 3);
    l = datamiss_line(&m, t + 3);
    CHECK(l && strstr(l, "CAN'T LOAD") && plain_words(l), "a load failure's line: %s", l ? l : "(none)");
    char before[240];
    snprintf(before, sizeof before, "%s", m.line);
    const u64 until = m.until_ns;
    datamiss_load_failed(&m, MGAME_BRAWL, "fighter/Fighter.pac unreadable", 500, t + 4);
    CHECK(m.until_ns == until && !strcmp(before, m.line), "said once per LOADING");
    datamiss_load_failed(&m, MGAME_BRAWL, "fighter/Fighter.pac unreadable", 900, t + 5);
    CHECK(m.until_ns != until, "said again for the next LOADING");

    char hint[256];
    datamiss_card_hint(MGAME_SM4SH, "/Volumes/Games/smash_wiiu_dlc.wua", hint, sizeof hint);
    CHECK(strstr(hint, "smash_wiiu_dlc.wua") && no_full_path(hint) && plain_words(hint), "the card's hint: %s", hint);
    sm_gamefile_reset();
}

// --- 3, 4 -----------------------------------------------------------------------------------------------

static void detect(const char *rel, LibDetect *d)
{
    char p[512];
    snprintf(p, sizeof p, DIR "/%s", rel);
    memset(d, 0, sizeof *d);
    library_detect(p, d);
    printf("  %-18s %-9s %s | %s\n", rel, d->game >= 0 ? kManifestGameKeys[d->game] : "-", kLibraryStatusNames[d->status], d->message);
}

static void gc_header(u8 *h, u32 fst_off, u32 fst_size)
{
    memset(h, 0, 0x440);
    memcpy(h, "GALE01", 6);
    be32w(h + 0x1C, 0xC2339F3Du);
    memcpy(h + 0x20, "Super Smash Bros Melee", 22);
    be32w(h + 0x420, 0x1E800u);   // main.dol
    be32w(h + 0x424, fst_off), be32w(h + 0x428, fst_size), be32w(h + 0x42C, fst_size);
}

static void startup(void)
{
    LibDetect d;
    detect("gone/smash_64.z64", &d);
    CHECK(d.status == LIB_MISSING, "a missing source: %s", kLibraryStatusNames[d.status]);

    write_file("empty.iso", NULL, 0, 0);
    detect("empty.iso", &d);
    CHECK(d.status != LIB_OK && strstr(d.message, "empty"), "an empty file: %s", d.message);

    write_file("noperm.wua", "x", 1, 4096);
    chmod(DIR "/noperm.wua", 0);
    if (access(DIR "/noperm.wua", R_OK) == 0) printf("  (running with every permission: the unreadable case is skipped)\n");
    else {
        detect("noperm.wua", &d);
        CHECK(d.status == LIB_MISSING && strstr(d.message, "can't be read") && d.hint[0], "an unreadable file: %s / %s", d.message, d.hint);
    }
    chmod(DIR "/noperm.wua", 0644);

    u8 h[0x440] = { 0 };
    be32w(h, 0x80371240u);
    memcpy(h + 0x20, "SMASH BROTHERS", 14);
    memcpy(h + 0x3B, "NALE", 4);
    write_file("cut.z64", h, 0x40, 4u << 20);
    detect("cut.z64", &d);
    CHECK(d.game == MGAME_SSB64 && d.status != LIB_OK && strstr(d.message, "cut short"), "an N64 ROM cut short: %s", d.message);

    gc_header(h, 0x456E00u, 0x7529u);   // (the file table where a whole disc keeps it)
    write_file("cut.iso", h, 0x440, 2u << 20);
    detect("cut.iso", &d);
    CHECK(d.game == MGAME_MELEE && d.status != LIB_OK && !d.overridable && strstr(d.message, "cut short"), "a disc image cut short: %s",
          d.message);
    char err[256] = "";
    char p[512];
    snprintf(p, sizeof p, DIR "/cut.iso");
    GcIso *iso = gciso_open(p, err, sizeof err);
    CHECK(!iso, "gciso_open refuses an image whose file table is past its end");
    if (iso) gciso_close(iso);
    else printf("  gciso_open: %s\n", err);

    mkdir(DIR "/romfs", 0755);
    u8 a[0x38] = { 0 };
    le32w(a, 0x76543210u), le32w(a + 4, 0xABCDEF98u);
    for (int i = 1; i < 6; i++) le32w(a + 8 * i, 0x40000000u + (u32)i * 0x1000u);   // (tables a GB in)
    write_file("romfs/data.arc", a, sizeof a, 1u << 20);
    detect("romfs", &d);
    CHECK(d.game == MGAME_ULTIMATE && d.status != LIB_OK && strstr(d.message, "cut short"), "a data.arc cut short: %s", d.message);
}

// --- 5 --------------------------------------------------------------------------------------------------

static void remembered(void)
{
    const char *lp = DIR "/library.txt";
    FILE *f = fopen(lp, "w");
    fprintf(f, "source\t" DIR "/gone/melee.iso\n#game\tmelee\t" DIR "/gone/melee.iso\n");
    fclose(f);
    library_init(lp, NULL);
    library_wait_idle(10e3);
    LibrarySource e;
    CHECK(library_count() == 1 && library_source_at(0, &e) && e.status == LIB_MISSING && e.game == MGAME_MELEE,
          "a missing source keeps its game (%d entries, game %d, %s)", (int)library_count(), (int)e.game, kLibraryStatusNames[e.status]);
    CHECK(strstr(e.hint, "melee.iso") && no_full_path(e.hint) && plain_words(e.hint), "its hint: %s", e.hint);
    LibraryEntry le[LIBRARY_MAX];
    const s32 n = library_list(le, LIBRARY_MAX);
    bool on_card = false;
    for (s32 i = 0; i < n; i++) on_card |= le[i].game == MGAME_MELEE && le[i].id == e.id;
    CHECK(on_card, "it is listed on Melee's card");
    library_shutdown();
    // a source learnt with no #game line gets one written once it is detected (here: a game cut short, recognised)
    f = fopen(lp, "w");
    fprintf(f, "source\t" DIR "/cut.iso\n");
    fclose(f);
    library_init(lp, NULL);
    library_wait_idle(10e3);
    library_shutdown();
    char line[600], all[2048] = "";
    f = fopen(lp, "r");
    while (f && fgets(line, sizeof line, f)) strncat(all, line, sizeof all - strlen(all) - 1);
    if (f) fclose(f);
    CHECK(strstr(all, "#game\tmelee\t"), "the list keeps a detected source's game:\n%s", all);
}

// --- 6 --------------------------------------------------------------------------------------------------

static const MatchAssets *no_assets(void *user, const MatchKey *k)
{
    (void)user, (void)k;
    return NULL;
}

// LOADING with both streams' ready frames; `cant` sends P2's as "can't load". Returns the phase after the window.
static s32 run_loading(bool cant, bool *started)
{
    static SessionContent c;   // (no game: the loading screen's labels read "?")
    FSession *s = calloc(1, sizeof *s);
    fsession_init(s, &c, (FSessionAssets){ no_assets, NULL }, 7);
    fsession_set_room(s, 3u);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.stage = -1;
    fsession_start_loading(s, &d);
    PadFrame in[SESSION_MAX_PLAYERS];
    *started = false;
    for (int t = 0; t < FSESSION_LOAD_TICKS + 10 && s->st.phase == SESSION_LOADING; t++) {
        memset(in, 0, sizeof in);
        in[0] = pad_sys(PAD_SYS_READY);
        in[1] = cant ? pad_sys_ready_noload() : pad_sys(PAD_SYS_READY);
        const u64 before = s->st.tick;
        fsession_step(s, in);
        (void)before;
    }
    // begin_match without assets: the session leaves LOADING for the match (or holds); either way not the select screen
    *started = s->st.phase != SESSION_LOADING && s->st.phase != SESSION_CSS;
    const s32 ph = (s32)s->st.phase;
    const bool back = s->st.phase == SESSION_CSS && s->st.menus.css_phase == CSS_READY;
    fsession_free(s);
    free(s);
    return back ? -1 : ph;
}

static void loading_back(void)
{
    bool started = false;
    const s32 r = run_loading(true, &started);
    CHECK(r == -1 && !started, "a LOADING a peer can't load goes back to the character select, the players still locked (phase %d)", (int)r);
    const s32 r2 = run_loading(false, &started);
    CHECK(r2 != -1, "control: with every peer ready it doesn't go back (phase %d)", (int)r2);
}

int main(void)
{
    sm_cache_mkdirs(DIR);
    sm_cache_set_enabled(false);
    importreport_set_dir(DIR "/reports");
    sm_cache_mkdirs(DIR "/reports");
    losses();
    startup();
    remembered();
    loading_back();
    if (s_fail) {
        printf("frontend_missingdata: %d FAILED\n", s_fail);
        return 1;
    }
    printf("frontend_missingdata: ok\n");
    return 0;
}
