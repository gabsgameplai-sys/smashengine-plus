// frontend_picks — data/picks.toml (picks.h, FRONTEND §3.16): the parser, the stage lists it gives, the stages'
// own tracks in the stage-track popup and the content table, and the netplay bytes.
//
//   frontend_picks
//
// Checks:
//   A. the parser: the repo's data/picks.toml; a stage with tracks but missing from `stages` is picked (after the
//      listed ones); comments, multi-line arrays, quoted keys, pack sources, unknown keys and tables tolerated;
//      a wrong version and syntax errors refused at their line;
//   B. on a hand-made content: the picked stages in file order, a pick that doesn't load left out, a game not in
//      the file untouched, a game none of whose picks loads keeps everything, the default stage kept or moved;
//      the popup's options (the own tracks after the theme's) and labels; picks_encode / picks_decode;
//   C. with the game data (skipped without it): every game's stage select offers exactly the picked stages that
//      play, in file order; Smash 4's five picks and Ultimate's two all play; the content table carries the
//      tracks;
//   D. song metadata (FRONTEND §3.12 "Song metadata"): the UI font's folding, songs.toml and theme.toml's
//      [[song]] (errors at their line; `songs`, featured `tracks` and a block's `stages` / pool keys read and ignored), a
//      library song in a theme folder (its file and art read from the library, the id covering the entry, a missing entry),
//      the night playlist carried by every theme in its order (playlist.toml's parser), its songs in the track popup, the labels, the
//      artist line and the art square; picked game tracks' titles (songs.toml, the inventory's JSON), the picks
//      bytes v2 (v1 when they don't fit), and the content table v12;
//   E. the stage select's stage list (data/stage_select.toml) and its grid (run_e);
//   F. a match's music (FRONTEND §3.12 "Music (2026-12-23)"): the game's odds, the night playlist's coin, draw statistics, peers alike;
//   G. the games' picked tracks by day (FRONTEND §3.12 "Picked tracks by day"): `tracks`, data/music/track_equiv.toml's parser and
//      errors, the copies' order, a content of Ultimate alone taking Ultimate's copies (each kept in its own game's list, the rest
//      dropped), the per-game lists, the bytes (0x08) and their fit in the content round, the content table v27 (each pick's list),
//      the match's day coin (party_music_pick: about half of 40,000 draws a pick of the stage's game, each candidate within 1 % of
//      party_music_pool's chance, peers alike; none at night, under a weird theme, the Subspace Army or on a weird set stage), the
//      stage-track popup's picks, the music display's title without the inventory.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "fsession.h"
#include "gamedata.h"
#include "picks.h"
#include "sm_cache.h"
#include "theme.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                            \
    do {                                                                                                                         \
        if (!(c)) {                                                                                                              \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                          \
            printf(__VA_ARGS__);                                                                                                 \
            printf("\n");                                                                                                        \
            s_fail++;                                                                                                            \
        }                                                                                                                        \
    } while (0)

static Picks s_p;

static int parse(const char *t, char *err, size_t n) { return picks_parse(&s_p, t, strlen(t), err, n); }

static void run_a(void)
{
    char err[200];
    CHECK(picks_load(&s_p, SM_SOURCE_DIR "/data/picks.toml", err, sizeof err) == 0, "data/picks.toml: %s", err);
    const PicksSource *s = picks_source(&s_p, "sm4sh");
    // the player's eight (2026-12-21: "lets limit it to these stages for simplicity"), each a stage the engine offers
    CHECK(s && s->nstages == 8, "sm4sh: the player's eight stages are picked (%d)", s ? (int)s->nstages : -1);
    for (s32 k = 0; s && k < s->nstages; k++) {
        bool found = false;
        for (s32 i = 0; i < MATCH_SM4SH_STAGES && !found; i++) {
            char id[64];
            found = match_sm4sh_stage(i) && picks_stage_id(MGAME_SM4SH, i, id, sizeof id) && !strcmp(s->stages[k].id, id);
        }
        CHECK(found, "Smash 4 pick %s is no stage the engine offers", s->stages[k].id);
    }
    // every Smash 4 stage the engine offers has a folder, an inventory id, and no other stage's folder
    for (s32 i = 0; i < MATCH_SM4SH_STAGES; i++) {
        char id[64];
        CHECK(match_sm4sh_stage(i) && picks_stage_id(MGAME_SM4SH, i, id, sizeof id), "Smash 4 stage %d has no folder", (int)i);
        if (!match_sm4sh_stage(i)) continue;
        for (s32 j = 0; j < i; j++) CHECK(strcmp(match_sm4sh_stage(i), match_sm4sh_stage(j)), "Smash 4 stage %d repeats %d", (int)i, (int)j);
    }
    CHECK(!match_sm4sh_stage(MATCH_SM4SH_STAGES), "no Smash 4 stage past the table");
    static const char *const want[] = { "BattleField_f", "End_f", "Gw3", "Miiverse", "PunchOut" };
    for (s32 i = 0; s && i < 5 && i < s->nstages; i++) CHECK(!strcmp(s->stages[i].id, want[i]), "sm4sh stage %d: %s", (int)i, s->stages[i].id);
    CHECK(s && s->nstages > 4 && s->stages[4].listed && s->stages[4].ntracks == 1 && !strcmp(s->stages[4].tracks[0], "R21_WPO_MinorCircuit"),
          "PunchOut is listed with its track");
    const PicksSource *m = picks_source(&s_p, "melee");
    CHECK(m && m->nstages == 9 && m->stages[0].ntracks == 2 && !strcmp(m->stages[0].tracks[1], "sp_zako"), "melee: battle's two tracks");

    // the tolerance: tracks without the stage in `stages`, comments, arrays across lines, quoted keys, a pack
    const char *t = "# picks\nversion = 1\n\n[sm4sh]   # Smash 4\nstages = [\n  \"End_f\", # FD\n  \"Gw3\",\n]\ntracks = []\n"
                    "odd = \"x\"\n[sm4sh.stage_tracks]\nPunchOut = [\"R21_WPO_MinorCircuit\", \"sm4sh:X\"]\n\"End_f\" = [\"CRS03_Shuuten\"]\n"
                    "[sm4sh.other]\nk = [\"v\"]\n[rex]\nstages = [\"STGX\"]\n";
    CHECK(parse(t, err, sizeof err) == 0, "tolerant text: %s", err);
    s = picks_source(&s_p, "sm4sh");
    CHECK(s && s->nstages == 3 && !strcmp(s->stages[2].id, "PunchOut") && !s->stages[2].listed && s->stages[2].ntracks == 2,
          "PunchOut picked after the listed stages");
    CHECK(s && s->stages[0].ntracks == 1 && !strcmp(s->stages[0].tracks[0], "CRS03_Shuuten"), "a quoted key's tracks");
    CHECK(picks_source(&s_p, "rex") != NULL, "a pack source is kept");

    CHECK(parse("version = 2\n", err, sizeof err) == -1 && strstr(err, "version 2"), "version 2 refused: %s", err);
    CHECK(parse("version = 1\n[melee]\nstages = [\"a\" \"b\"]\n", err, sizeof err) == -1 && strstr(err, "line 3"), "a missing comma: %s", err);
    CHECK(parse("version = 1\n[melee]\nstages = [\"a b\"]\n", err, sizeof err) == -1, "whitespace in an id refused");
    CHECK(parse("version = 1\n[melee\n", err, sizeof err) == -1 && strstr(err, "line 2"), "an open table name: %s", err);
    CHECK(parse("[melee]\nstages = []\n", err, sizeof err) == -1, "no version refused");
}

// A content of two games by hand: Smash 4's stages by match_sm4sh_stage index, Ultimate's by match_ult_stage.
static void hand_content(SessionContent *c)
{
    memset(c, 0, sizeof *c);
    c->games = 1u << MGAME_SM4SH | 1u << MGAME_ULTIMATE | 1u << MGAME_MELEE;
    for (s32 g = 0; g < MGAME_COUNT; g++) c->default_stage[g] = -1;
    for (s32 i = 0; i < MATCH_MELEE_STAGES; i++) c->stages[c->nstages++] = (SessionStage){ .game = MGAME_MELEE, .gkind = i, .ok = true };
    for (s32 i = 0; i < MATCH_SM4SH_STAGES; i++) c->stages[c->nstages++] = (SessionStage){ .game = MGAME_SM4SH, .gkind = i, .ok = true };
    for (s32 i = 0; i < MATCH_ULT_STAGES; i++) c->stages[c->nstages++] = (SessionStage){ .game = MGAME_ULTIMATE, .gkind = i, .ok = true };
    c->default_stage[MGAME_MELEE] = 0;
    c->default_stage[MGAME_SM4SH] = MATCH_MELEE_STAGES;
    c->default_stage[MGAME_ULTIMATE] = MATCH_MELEE_STAGES + MATCH_SM4SH_STAGES;
    c->default_game = MGAME_MELEE;
    for (s32 i = 0; i < c->nstages; i++) snprintf(c->stages[i].label, sizeof c->stages[i].label, "S%d", (int)i);
}

static s32 find_sm4sh(const char *name)
{
    for (s32 i = 0; i < MATCH_SM4SH_STAGES; i++)
        if (!strcmp(match_sm4sh_stage(i), name)) return i;
    return -1;
}

static void run_b(void)
{
    char err[200];
    // Smash 4: Gw3 (its Omega form), then FD, then a stage the engine lacks; Ultimate: none plays; Melee untouched
    const char *t = "version = 1\n[sm4sh]\nstages = [\"Gw3\", \"End_f\", \"NoSuchStage\"]\n[sm4sh.stage_tracks]\n"
                    "Gw3 = [\"R04_GW_FlatZone2\", \"ultimate:other\", \"sm4sh:A01_Second\"]\n"
                    "[ultimate]\nstages = [\"nowhere\"]\n";
    CHECK(parse(t, err, sizeof err) == 0, "B: %s", err);
    SessionContent *c = malloc(sizeof *c);
    hand_content(c);
    s32 gw3 = find_sm4sh("end/Gw3"), nmelee = MATCH_MELEE_STAGES, nult = MATCH_ULT_STAGES;
    CHECK(gw3 >= 0, "Smash 4 lists end/Gw3");
    SessionPicks *sp = malloc(sizeof *sp), *rt = malloc(sizeof *rt);
    picks_resolve(&s_p, c, sp);
    CHECK(sp->games == 1u << MGAME_SM4SH && sp->n[MGAME_SM4SH] == 2, "resolved: Smash 4 only, two stages (games %x n %d)",
          (unsigned)sp->games, (int)sp->n[MGAME_SM4SH]);
    CHECK(sp->st[MGAME_SM4SH][0].gkind == gw3 && sp->st[MGAME_SM4SH][0].ntracks == 2 &&
              !strcmp(sp->st[MGAME_SM4SH][0].tracks[1], "A01_Second"),
          "Gw3 first with its own two tracks (another source's left out)");
    u8 bytes[1024];
    size_t nb = picks_encode(sp, bytes, sizeof bytes);
    CHECK(nb > 2 && picks_decode(bytes, nb, rt) && !memcmp(rt->n, sp->n, sizeof rt->n) && rt->games == sp->games &&
              !strcmp(rt->st[MGAME_SM4SH][0].tracks[0], "R04_GW_FlatZone2"),
          "encode / decode round trip");
    CHECK(!picks_decode(bytes, nb - 1, rt) && rt->games == 0, "a truncated encoding is refused");
    CHECK(picks_decode(bytes, 0, rt) && rt->games == 0, "no bytes: no picks");
    CHECK(picks_encode(sp, bytes, 4) == 0, "too small a buffer: 0");

    session_content_apply_picks(c, sp);
    CHECK(c->nstages == nmelee + 2 + nult, "Melee's %d, Smash 4's two, Ultimate's %d (%d)", (int)nmelee, (int)nult, (int)c->nstages);
    CHECK(c->stages[nmelee].game == MGAME_SM4SH && c->stages[nmelee].gkind == gw3 && c->stages[nmelee].ntracks == 2,
          "Smash 4's first stage is Gw3 with its tracks");
    CHECK(c->stages[nmelee + 1].gkind == find_sm4sh("End_f") && c->stages[nmelee + 1].ntracks == 0, "then FD");
    CHECK(c->default_stage[MGAME_SM4SH] == nmelee + 1, "the default stage (FD) kept: %d", (int)c->default_stage[MGAME_SM4SH]);
    CHECK(c->default_stage[MGAME_MELEE] == 0 && c->default_stage[MGAME_ULTIMATE] == nmelee + 2, "the others' defaults");

    // a default stage that isn't picked moves to the first pick; a pick that doesn't load is left out
    hand_content(c);
    c->stages[MATCH_MELEE_STAGES + find_sm4sh("End_f")].ok = false;
    picks_resolve(&s_p, c, sp);
    CHECK(sp->n[MGAME_SM4SH] == 1, "a stage that doesn't load is left out");
    session_content_apply_picks(c, sp);
    CHECK(c->nstages == nmelee + 1 + nult && c->default_stage[MGAME_SM4SH] == nmelee, "the default moves to Gw3");

    // the popup: the theme-less stage-track options are the own tracks; labels name them
    hand_content(c);
    picks_resolve(&s_p, c, sp);
    session_content_apply_picks(c, sp);
    FsState st;
    memset(&st, 0, sizeof st);
    st.party.theme = PARTY_NONE;
    st.party.picker = -1;
    u8 opt[PARTY_MAX_OPTS];
    s32 n = party_track_options(&st, c, nmelee, opt);
    CHECK(n == 2 && opt[0] == (PARTY_TRACK_GAME | 1) && opt[1] == (PARTY_TRACK_GAME | 2), "Gw3's options: its two tracks (%d)", (int)n);
    st.menus.stage = (s16)nmelee;
    char lab[64];
    party_option_label(&st, c, PARTY_POPUP_TRACK, opt[0], lab, sizeof lab);
    CHECK(!strcmp(lab, "SM4SH: R04 GW FLATZONE2"), "label: %s", lab);
    n = party_track_options(&st, c, nmelee + 1, opt);
    CHECK(n == 0, "FD has no own tracks and Smash 4's own pick isn't offered (%d)", (int)n);
    n = party_track_options(&st, c, 0, opt);
    CHECK(n == 1 && opt[0] == PARTY_TRACK_GAME, "Melee's stage without picks: the game's own music (%d)", (int)n);
    free(sp);
    free(rt);
    free(c);
}

// The stage select of a game-g roster offers exactly `want` (content stages), in that order, on g's own tab (every other game's tab
// is offered too: no stage restriction by the roster).
static void check_offered(const SessionContent *c, s32 g, const s32 *want, s32 nwant)
{
    FsState st;
    memset(&st, 0, sizeof st);
    st.party.theme = PARTY_NONE;
    st.party.picker = 0;
    st.menus.active[0] = 1;
    st.menus.game[0] = (u8)g;
    st.menus.stage = -1;
    s32 got[SESSION_MAX_STAGES], ng = 0, others = 0, other_ok = 0;
    for (s32 i = 0; i < c->nstages; i++) {
        if (c->stages[i].game != g) {
            other_ok += c->stages[i].ok && !session_stage_event_only(&c->stages[i]);
            others += stagesel_page_of(&st, c, i) >= 0;
        } else if (stagesel_page_of(&st, c, i) >= 0) got[ng++] = i;
    }
    CHECK(others == other_ok, "%s: every other game's stage is offered too (%d of %d)", session_game_label(g), (int)others, (int)other_ok);
    bool same = ng == nwant;
    for (s32 i = 0; same && i < ng; i++) same = got[i] == want[i] && c->stages[got[i]].ok;
    CHECK(same, "%s: the stage select offers %d stages, the picks give %d", session_game_label(g), (int)ng, (int)nwant);
    printf("  %s:", session_game_label(g));
    for (s32 i = 0; i < ng; i++) printf(" %s%s", c->stages[got[i]].label, c->stages[got[i]].ntracks ? "*" : "");
    printf("\n");
}

static void run_c(void)
{
    static Manifest m;
    char err[300];
    u32 have = gamedata_open(NULL, GAMEDATA_ALL_GAMES);
    if (!have) {
        printf("C: SKIP (no game data)\n");
        return;
    }
    if (manifest_load(&m, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) printf("(no manifest: %s)\n", err);
    gamedata_build_parts(&m, have);
    SessionContent *all = malloc(sizeof *all), *c = malloc(sizeof *c), *back = malloc(sizeof *back);
    gamedata_set_picks(NULL);
    CHECK(gamedata_content(all, &m, 0, err, sizeof err) == 0, "content: %s", err);
    CHECK(picks_load(&s_p, SM_SOURCE_DIR "/data/picks.toml", err, sizeof err) == 0, "%s", err);
    gamedata_set_picks(&s_p);
    CHECK(gamedata_content(c, &m, 0, err, sizeof err) == 0, "content with picks: %s", err);
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(c->games >> g & 1u)) continue;
        // expected: the file's picks of g whose stage the full content has and loads, in file order
        const PicksSource *s = picks_source(&s_p, kManifestGameKeys[g]);
        s32 want[SESSION_MAX_STAGES], nw = 0;
        for (s32 k = 0; s && k < s->nstages; k++) {
            for (s32 i = 0; i < all->nstages; i++) {
                char id[PICKS_ID_MAX], a[PICKS_ID_MAX], b[PICKS_ID_MAX];
                if (all->stages[i].game != g || !all->stages[i].ok || !picks_stage_id(g, all->stages[i].gkind, id, sizeof id)) continue;
                theme_stage_norm(id, a, sizeof a);
                theme_stage_norm(s->stages[k].id, b, sizeof b);
                if (strcmp(a, b)) continue;
                for (s32 j = 0; j < c->nstages; j++)
                    if (c->stages[j].game == g && c->stages[j].gkind == all->stages[i].gkind) want[nw++] = j;
                break;
            }
        }
        if (!nw)   // a game none of whose picks plays: all its stages
            for (s32 i = 0; i < c->nstages; i++)
                if (c->stages[i].game == g) want[nw++] = i;
        check_offered(c, g, want, nw);
        if (g == MGAME_SM4SH) CHECK(nw == 8, "Smash 4: the eight picks play (%d)", (int)nw);
        if (g == MGAME_ULTIMATE) CHECK(nw == 6, "Ultimate: Battlefield, FD, Dream Land, Lylat Cruise, Yoshi's Island and WarioWare play (Flat Zone X and Boxing Ring out of rotation, 2026-12-21) (%d)", (int)nw);
    }
    // the content table carries the stages' own tracks
    static u8 table[SESSION_TABLE_MAX];
    size_t tn = session_content_table(c, table, sizeof table);
    CHECK(tn <= sizeof table && session_content_from_table(back, &m, table, tn, err, sizeof err) == 0, "table: %s", err);
    bool same = back->nstages == c->nstages;
    for (s32 i = 0; same && i < c->nstages; i++) {
        same = back->stages[i].ntracks == c->stages[i].ntracks && back->stages[i].gkind == c->stages[i].gkind;
        for (s32 k = 0; same && k < c->stages[i].ntracks; k++) same = !strcmp(back->stages[i].tracks[k], c->stages[i].tracks[k]);
    }
    CHECK(same, "the table's stages and tracks come back alike");
    gamedata_set_picks(NULL);
    free(all);
    free(c);
    free(back);
    gamedata_close();
}

// --- D: song metadata (FRONTEND §3.12 "Song metadata") -------------------------------------------------------

static const char *song_tmp(void)
{
#ifdef _WIN32
    static char p[512];
    snprintf(p, sizeof p, "%s/smashengine_songs_test", getenv("TEMP") ? getenv("TEMP") : ".");
    return p;
#else
    return "/tmp/smashengine/music/songs_test";
#endif
}

static bool put_file(const char *dir, const char *name, const void *b, size_t n)
{
    char p[700];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    char d[700];
    snprintf(d, sizeof d, "%s", p);
    char *sl = strrchr(d, '/');
    if (sl) *sl = 0;
    if (!sm_cache_mkdirs(d)) return false;
    FILE *f = fopen(p, "wb");
    if (!f) return false;
    bool ok = fwrite(b, 1, n, f) == n;
    fclose(f);
    return ok;
}
static bool put_text(const char *dir, const char *name, const char *t) { return put_file(dir, name, t, strlen(t)); }

static s32 melee_stage(const SessionContent *c, const char *id)
{
    char have[64];
    for (s32 i = 0; i < c->nstages; i++)
        if (c->stages[i].game == MGAME_MELEE && picks_stage_id(MGAME_MELEE, c->stages[i].gkind, have, sizeof have) && !strcmp(have, id)) return i;
    return -1;
}

// A content folder's theme as the app loads it (theme_lib_scan: the folder's songs.toml offered to every theme), by its folder name.
static bool scan_theme(const char *content, const char *folder, Theme *out)
{
    ThemeLib *tl = calloc(1, sizeof *tl);
    const char *dirs[1] = { content };
    theme_lib_scan(tl, dirs, 1);
    bool found = false;
    for (s32 i = 0; i < tl->n && !found; i++)
        if (!strcmp(tl->t[i]->folder, folder)) *out = *tl->t[i], found = true;
    theme_lib_free(tl);
    free(tl);
    return found;
}

static void run_d(void)
{
    char err[200], out[SONG_TEXT];
    // the UI font's text: upper-case ASCII, accents and typography folded
    theme_song_text("Hideki Sakamoto \xE2\x80\x94 Kirby Air Ride", out, sizeof out);
    CHECK(!strcmp(out, "HIDEKI SAKAMOTO - KIRBY AIR RIDE"), "fold: %s", out);
    theme_song_text("  Pok\xC3\xA9mon   Stadium \xE2\x80\x9CRemix\xE2\x80\x9D\xE2\x80\xA6 ", out, sizeof out);
    CHECK(!strcmp(out, "POKEMON STADIUM \"REMIX\"..."), "fold: %s", out);
    theme_song_text("\xC5\x92uvre \xEF\xBC\xA6\xEF\xBD\x95\xEF\xBD\x8C\xEF\xBD\x8C \xE6\x97\xA5\xE6\x9C\xAC \xC5\x81\xC3\xB3" "d\xC5\xBA", out, sizeof out);
    CHECK(!strcmp(out, "OEUVRE FULL \xE6\x97\xA5\xE6\x9C\xAC LODZ"), "fold: %s", out);
    // Japanese and symbols are kept for the fallback font (full-width punctuation too, full-width letters fold); controls and
    // zero-width marks go; a cut never splits a code point
    theme_song_text("\xE3\x8B\xB0\xE8\xB2\xAC\xE4\xBB\xBB\xEF\xBC\x8F\xE9\x87\x8D\xE9\x9F\xB3\xE3\x83\x86\xE3\x83\x88SV", out, sizeof out);
    CHECK(!strcmp(out, "\xE3\x8B\xB0\xE8\xB2\xAC\xE4\xBB\xBB\xEF\xBC\x8F\xE9\x87\x8D\xE9\x9F\xB3\xE3\x83\x86\xE3\x83\x88SV"), "kana: %s", out);
    theme_song_text("BoroBoro\xE2\x98\x86\xE2\x80\x8B\x01", out, sizeof out);
    CHECK(!strcmp(out, "BOROBORO\xE2\x98\x86"), "star: %s", out);
    theme_song_text("AB\xE3\x83\x86\xE3\x83\x88", out, 8);   // (room for AB and one katakana)
    CHECK(!strcmp(out, "AB\xE3\x83\x86"), "cut cp: %s", out);
    theme_song_text("a very long title that goes on and on past the forty bytes", out, 12);
    CHECK(!strcmp(out, "A VERY LONG"), "cut: '%s'", out);

    // songs.toml: songs and track overrides; errors at their line
    SongLib *lib = calloc(1, sizeof *lib);
    const char *lt = "# songs\nversion = 1\n\n[song.gourmet_race]\nfile = \"songs/gourmet.wav\"\ntitle = \"Gourmet Race\"\n"
                     "artist = \"Hideki Sakamoto \xE2\x80\x94 Kirby Air Ride\"\nart = \"songs/gourmet.png\"\nstages = [\"melee:battle\", \"ssb64:dreamland\"]\n"
                     "[track.\"melee:hyaku\"]\ntitle = \"Battlefield (Melee)\"\nartist = \"Shogo Sakai\"\n";
    CHECK(theme_songlib_parse(lib, lt, err, sizeof err) == 0, "songs.toml: %s", err);
    const SongLibSong *ls = theme_songlib_song(lib, "gourmet_race");
    CHECK(lib->nsongs == 1 && lib->ntracks == 1 && ls && !strcmp(ls->art, "songs/gourmet.png"), "the library's entries (its `stages` read and ignored)");
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.x]\nfile = \"a.wav\"\nmood = \"happy\"\n", err, sizeof err) != 0 && strstr(err, "line 4"),
          "an unknown key fails at its line (%s)", err);
    CHECK(theme_songlib_parse(lib, "version = 2\n", err, sizeof err) != 0, "another version is refused");
    CHECK(theme_songlib_parse(lib, "[song.x]\nfile = \"../a.wav\"\n", err, sizeof err) != 0, "a file outside the folder is refused");
    CHECK(theme_songlib_parse(lib, "[song.x]\ntitle = \"t\"\n", err, sizeof err) != 0 && strstr(err, "no file"), "a song needs a file");
    CHECK(theme_songlib_parse(lib, "[track.\"n64:x\"]\ntitle = \"t\"\n", err, sizeof err) != 0, "a track's game must be known");

    // theme.toml: [[song]] blocks (no library needed to parse); old files unchanged. `songs`, a featured stage's `tracks` and a block's
    // `stages` / pool keys are read (their syntax checked) and ignored (a match plays the game's music and the night playlist)
    ThemeDef *d = malloc(sizeof *d);
    const char *tt = "name = \"Songs\"\nmenu_music = \"menu.wav\"\nsongs = [\"song:gourmet_race\"]\n"
                     "[[song]]\nfile = \"menu.wav\"\ntitle = \"Menu Theme\"\nartist = \"Me\"\nart = \"menu.png\"\n"
                     "[[song]]\nfile = \"stage.wav\"\ntitle = \"Stage Song\"\nstages = [\"melee:pstadium\"]\nweight = 3\n"
                     "[[featured]]\nstage = \"melee:pstadium\"\ntracks = [\"stage.wav\"]\n";
    CHECK(theme_parse(d, tt, err, sizeof err) == 0, "theme with songs: %s", err);
    CHECK(d->nsongs == 2 && d->noffer == 0 && d->nfiles == 3 && d->nfeatured == 1 &&
              theme_file_kind("song:gourmet_race") == THEME_FILE_AUDIO,
          "two [[song]] blocks; `songs`, the block's stages and weight, the featured tracks ignored (%d files)", (int)d->nfiles);
    CHECK(theme_parse(d, "name = \"x\"\n[[song]]\ntitle = \"t\"\n", err, sizeof err) != 0 && strstr(err, "no file"), "[[song]] needs a file");
    CHECK(theme_parse(d, "name = \"x\"\n[[song]]\nfile = \"a.wav\"\nart = \"a.wav\"\n", err, sizeof err) != 0 && strstr(err, "line 4"),
          "art must be an image (%s)", err);
    CHECK(theme_parse(d, "name = \"x\"\nsongs = [\"a\", 3]\n", err, sizeof err) != 0 && strstr(err, "line 2"), "an ignored key's bad list is still refused (%s)", err);
    CHECK(theme_parse(d, "name = \"x\"\nmenu_music = \"song:../x\"\n", err, sizeof err) != 0, "a bad library ref is refused");
    // `start`: seconds into the file a song starts from (the player seeks there); a [[song]] block's overrides the
    // library song's, and a library song without its own block inherits it
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"a.mp3\"\nstart = 83.5\n[song.b]\nfile = \"b.mp3\"\n", err, sizeof err) == 0 &&
              theme_songlib_song(lib, "a")->has_start && theme_songlib_song(lib, "a")->start == 83.5F && !theme_songlib_song(lib, "b")->has_start,
          "a library song's start (%s)", err);
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"a.mp3\"\nstart = \"1:23\"\n", err, sizeof err) != 0 && strstr(err, "line 4"),
          "a start is a plain number (%s)", err);
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"a.mp3\"\nstart = -2\n", err, sizeof err) != 0, "a start isn't negative");
    CHECK(theme_parse(d, "name = \"x\"\nmenu_music = \"m.ogg\"\n[[song]]\nfile = \"m.ogg\"\nstart = 12.25\n", err, sizeof err) == 0 &&
              theme_song(d, 0) && theme_song(d, 0)->has_start && theme_song(d, 0)->start == 12.25F,
          "a [[song]] block's start (%s)", err);
    CHECK(theme_parse(d, "name = \"x\"\n[[song]]\nfile = \"m.ogg\"\nstart = 1e9\n", err, sizeof err) != 0, "a start under a day");
    // `end`: where it stops (seconds; after its start, checked on the later of the two lines; a [[song]] block's wins)
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"a.mp3\"\nstart = 10\nend = 95.5\n[song.b]\nfile = \"b.mp3\"\nend = 3\n", err, sizeof err) == 0 &&
              theme_songlib_song(lib, "a")->has_end && theme_songlib_song(lib, "a")->end == 95.5F && theme_songlib_song(lib, "a")->end_line == 5 &&
              theme_songlib_song(lib, "b")->has_end && !theme_songlib_song(lib, "b")->has_start,
          "a library song's end (%s)", err);
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"a.mp3\"\nstart = 10\nend = 10\n", err, sizeof err) != 0 && strstr(err, "line 5") && strstr(err, "after its start"),
          "an end at its start fails at its line (%s)", err);
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"a.mp3\"\nend = 4\ntitle = \"A\"\nstart = 8\n", err, sizeof err) != 0 && strstr(err, "line 6"),
          "a start after its end fails on the later line (%s)", err);
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"a.mp3\"\nend = 0\n", err, sizeof err) != 0 && strstr(err, "line 4"), "an end of 0 fails (%s)", err);
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"a.mp3\"\nend = \"3:10\"\n", err, sizeof err) != 0 && strstr(err, "line 4"), "an end is a plain number (%s)", err);
    CHECK(theme_parse(d, "name = \"x\"\nmenu_music = \"m.ogg\"\n[[song]]\nfile = \"m.ogg\"\nstart = 12.25\nend = 70\n", err, sizeof err) == 0 &&
              theme_song(d, 0) && theme_song(d, 0)->has_end && theme_song(d, 0)->end == 70.0F && theme_song(d, 0)->end_line == 6,
          "a [[song]] block's end (%s)", err);
    CHECK(theme_parse(d, "name = \"x\"\n[[song]]\nfile = \"m.ogg\"\nstart = 12\nend = 5\n", err, sizeof err) != 0 && strstr(err, "line 5"),
          "a [[song]] end before its start fails at its line (%s)", err);
    CHECK(theme_parse(d, "name = \"x\"\n[[song]]\nfile = \"m.ogg\"\nend = -1\n", err, sizeof err) != 0 && strstr(err, "line 4"), "a negative end fails (%s)", err);
    // the train layout's figure sizes (train_scale: fit, the default, or relative)
    CHECK(theme_parse(d, "name = \"x\"\ncharacter_select = \"train\"\n", err, sizeof err) == 0 && d->css_poster == 2 && !d->train_rel, "train: fit by default (%s)", err);
    CHECK(theme_parse(d, "name = \"x\"\ncharacter_select = \"train\"\ntrain_scale = \"relative\"\n", err, sizeof err) == 0 && d->train_rel,
          "train_scale = \"relative\" (%s)", err);
    CHECK(theme_parse(d, "name = \"x\"\ntrain_scale = \"huge\"\n", err, sizeof err) != 0 && strstr(err, "train_scale"), "a bad train_scale is refused");

    // a content folder: songs.toml and its files, a theme naming a library song
    const char *dir = song_tmp();
    char tdir[600];
    snprintf(tdir, sizeof tdir, "%s/songs_theme", dir);
    static const u8 wav[44] = { 'R', 'I', 'F', 'F', 36, 0, 0, 0, 'W', 'A', 'V', 'E' };
    static const u8 png[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    bool made = put_text(dir, "songs.toml", lt) && put_text(dir, "playlist.toml", "version = 1\nnight = [\"gourmet_race\"]\n") && put_file(dir, "songs/gourmet.wav", wav, sizeof wav) && put_file(dir, "songs/gourmet.png", png, sizeof png) &&
                put_text(tdir, "theme.toml", tt) && put_file(tdir, "menu.wav", wav, sizeof wav) && put_file(tdir, "win.wav", wav, sizeof wav) &&
                put_file(tdir, "stage.wav", wav, sizeof wav) && put_file(tdir, "menu.png", png, sizeof png);
    CHECK(made, "the test folder %s", dir);
    Theme *t = malloc(sizeof *t), *t2 = malloc(sizeof *t2);
    CHECK(scan_theme(dir, "songs_theme", t), "load %s", tdir);
    s32 gr = -1, art = -1;
    for (s32 i = 0; i < t->def.nfiles; i++) {
        if (!strcmp(t->def.files[i], "song:gourmet_race")) gr = i;
        if (!strcmp(t->def.files[i], "song:gourmet_race:art")) art = i;
    }
    char path[700];
    const ThemeSong *sg = theme_song(&t->def, gr);
    CHECK(gr >= 0 && art > gr && t->fhash[gr] && t->fhash[art] && theme_file_path(t, art, path, sizeof path) && strstr(path, "songs/gourmet.png"),
          "the library song and its art are the theme's files, read from the library");
    CHECK(sg && sg->lib && sg->art == art && !strcmp(sg->title, "Gourmet Race") && t->def.noffer == 1 && t->def.offer[0] == gr,
          "its metadata from the library; the night playlist's song");
    // the id covers the library entry: another artist there, another theme
    char lt2[1024];
    snprintf(lt2, sizeof lt2, "%s", lt);
    char *a = strstr(lt2, "Hideki");
    if (a) a[0] = 'h';
    put_text(dir, "songs.toml", lt2);
    CHECK(scan_theme(dir, "songs_theme", t2) && t2->id != t->id, "a changed library entry changes the theme's id");
    put_text(dir, "songs.toml", "version = 1\n");
    CHECK(scan_theme(dir, "songs_theme", t2) && t2->id != t->id && gr >= 0 && t2->def.nfiles <= gr, "a song gone from the library: the theme doesn't name it");
    put_text(dir, "songs.toml", lt);

    // the synced view: metadata, and the night playlist (the theme's own block's `stages` ignored)
    SessionThemeSet *set = calloc(1, sizeof *set);
    set->n = 1;
    theme_session(t, &set->t[0]);
    SessionContent *c = malloc(sizeof *c);
    hand_content(c);
    s32 bf = melee_stage(c, "battle"), ps = melee_stage(c, "pstadium");
    CHECK(bf >= 0 && ps >= 0, "Melee's battle and pstadium in the hand content");
    session_content_attach_themes(c, set);
    const SessionTheme *st0 = &c->themes[0];
    CHECK(c->nthemes == 1 && st0->nplay == 1 && st0->play[0] == gr, "the playlist's one song (%d)", c->nthemes ? (int)st0->nplay : -1);
    FsState fs;
    memset(&fs, 0, sizeof fs);
    fs.party.theme = 0;
    fs.party.picker = -1;
    fs.menus.stage = (s16)bf;
    u8 opt[PARTY_MAX_OPTS];
    s32 n = party_track_options(&fs, c, bf, opt);
    CHECK(n == 3 && opt[0] == PARTY_TRACK_MENU && opt[1] == (PARTY_TRACK_THEME | gr) && opt[2] == PARTY_TRACK_GAME,
          "Battlefield: the menu music, the playlist's song, the game's own (%d)", (int)n);
    SessionSong sm;
    char lab[64];
    CHECK(party_option_song(&fs, c, PARTY_POPUP_TRACK, opt[1], &sm) && !strcmp(sm.title, "GOURMET RACE") &&
              !strcmp(sm.artist, "HIDEKI SAKAMOTO - KIRBY AIR RIDE") && sm.art == art,
          "the song's metadata: %s / %s / %d", sm.title, sm.artist, (int)sm.art);
    party_option_label(&fs, c, PARTY_POPUP_TRACK, opt[1], lab, sizeof lab);
    CHECK(!strcmp(lab, "GOURMET RACE"), "its label is its title: %s", lab);
    CHECK(party_option_song(&fs, c, PARTY_POPUP_TRACK, opt[0], &sm) && !strcmp(sm.title, "KEEP THE MENU MUSIC") && !strcmp(sm.artist, "MENU THEME"),
          "keep the menu music names the menu song (%s)", sm.artist);
    CHECK(!party_option_song(&fs, c, PARTY_POPUP_TRACK, opt[2], &sm), "the game's own pick has no metadata");
    // the album art: where, and from which file, for each option (a small square at its row's right end)
    fs.party.popup = PARTY_POPUP_TRACK;
    fs.party.nopt = (u8)n;
    memcpy(fs.party.opt, opt, (size_t)n);
    fs.party.cursor = 0;
    f32 x, y, w, h, px, py, pw, ph;
    PartyArt src;
    CHECK(party_art_rect(&fs, c, 1, &x, &y, &w, &h, &src) && src.theme == 0 && src.file == art && w > 8.0F && w < 20.0F && w == h,
          "the song's row has a small cover, not just the highlighted one (%.1f)", (double)w);
    CHECK(party_popup_rect(&fs, c, &px, &py, &pw, &ph) && x + w <= px + pw - 4.0F && x > px + pw - 30.0F && pw <= 190.0F,
          "at the right end of a full-width row; no big square beside the list");
    CHECK(!party_art_rect(&fs, c, 2, &x, &y, &w, &h, &src), "the game's own music has none");
    n = party_track_options(&fs, c, ps, opt);
    CHECK(n == 3 && opt[0] == PARTY_TRACK_MENU && opt[1] == (PARTY_TRACK_THEME | gr) && opt[2] == PARTY_TRACK_GAME,
          "Pokemon Stadium: the menu music, the playlist's song, the game's own; not the theme's [[song]] or featured track (%d)", (int)n);
    UiDrawList *dl = malloc(sizeof *dl);
    dl->count = 0;
    fs.party.cursor = 0;
    party_emit(&fs, c, dl);
    bool artist_line = false;
    for (s32 i = 0; i < dl->count; i++) artist_line |= dl->cmd[i].kind == UI_CMD_TEXT && !strcmp(dl->cmd[i].text, "HIDEKI SAKAMOTO - KIRBY AIR RIDE");
    CHECK(artist_line, "the popup draws the artist under the title");
    // an old theme: the narrow layout, as before
    SessionTheme old = *st0;
    c->themes[0].nsongs = 0;
    CHECK(party_popup_rect(&fs, c, &px, &py, &pw, &ph) && pw == 190.0F, "without metadata the panel is as it was (%g)", (double)pw);
    c->themes[0] = old;

    // picked game tracks: songs.toml's override, else the inventory's title, the game as the artist
    put_text(dir, "inv/melee.json", "{\"source\":\"melee\",\"stages\":[{\"id\":\"battle\",\"tracks\":[\"hyaku\"]}],"
                                    "\"tracks\":[{\"id\":\"hyaku\",\"title\":\"Battlefield\"},{\"id\":\"sp_zako\",\"loop\":[1.5,2],"
                                    "\"title\":\"Multi-Man Melee \\u00e9\\ud83c\\udfb5\",\"notes\":\"x\\\"y\"}],\"gaps\":[]}");
    SongLib *sl = theme_songlib_load(dir, err, sizeof err);
    char inv[600];
    snprintf(inv, sizeof inv, "%s/inv", dir);
    theme_songlib_set_inventory(sl, inv);
    CHECK(sl && theme_songlib_track(sl, MGAME_MELEE, "sp_zako", &sm) && !strcmp(sm.title, "MULTI-MAN MELEE E\xF0\x9F\x8E\xB5") &&   // (the emoji kept: a symbol, for the fallback font)
              !strcmp(sm.artist, "SUPER SMASH BROS. MELEE") && sm.art == -1,
          "the inventory's title (%s / %s)", sm.title, sm.artist);
    CHECK(sl && theme_songlib_track(sl, MGAME_MELEE, "hyaku", &sm) && !strcmp(sm.title, "BATTLEFIELD (MELEE)") && !strcmp(sm.artist, "SHOGO SAKAI"),
          "songs.toml's override wins (%s / %s)", sm.title, sm.artist);
    CHECK(sl && !theme_songlib_track(sl, MGAME_MELEE, "nope_x", &sm) && !strcmp(sm.title, "NOPE X"), "an unknown track: its id (%s)", sm.title);
    CHECK(parse("version = 1\n[melee]\nstages = [\"battle\"]\n[melee.stage_tracks]\nbattle = [\"hyaku\", \"sp_zako\"]\n", err, sizeof err) == 0, "D picks: %s", err);
    SessionPicks *sp = malloc(sizeof *sp), *rt = malloc(sizeof *rt);
    hand_content(c);
    picks_resolve(&s_p, c, sp);
    picks_set_meta(sp, sl);
    CHECK(!strcmp(sp->st[MGAME_MELEE][0].meta[1].title, "MULTI-MAN MELEE E\xF0\x9F\x8E\xB5"), "the picks carry the titles");
    u8 bytes[2048];
    size_t nb = picks_encode(sp, bytes, sizeof bytes);
    CHECK(nb && bytes[0] == 2 && picks_decode(bytes, nb, rt) && !memcmp(&rt->st[MGAME_MELEE][0].meta, &sp->st[MGAME_MELEE][0].meta, sizeof rt->st[0][0].meta),
          "v2 bytes round-trip the metadata");
    size_t nv1 = picks_encode(sp, bytes, nb - 1);   // (too small for the titles: v1 without them)
    CHECK(nv1 && bytes[0] == 1 && picks_decode(bytes, nv1, rt) && rt->games == sp->games && !rt->st[MGAME_MELEE][0].meta[0].title[0] &&
              rt->st[MGAME_MELEE][0].meta[0].art == -1,
          "too small for the titles: version 1, ids only");
    session_content_apply_picks(c, sp);
    bf = melee_stage(c, "battle");
    fs.party.theme = PARTY_NONE;
    fs.menus.stage = (s16)bf;
    n = party_track_options(&fs, c, bf, opt);
    party_option_label(&fs, c, PARTY_POPUP_TRACK, opt[0], lab, sizeof lab);
    CHECK(n == 2 && !strcmp(lab, "BATTLEFIELD (MELEE)") && party_option_song(&fs, c, PARTY_POPUP_TRACK, opt[0], &sm) && !strcmp(sm.artist, "SHOGO SAKAI"),
          "the popup shows the picked track's title and artist (%s)", lab);
    // the content table carries it all (v12)
    u8 *tb = malloc(SESSION_TABLE_MAX);
    session_content_attach_themes(c, set);
    c->ncells = 1;
    for (s32 g = 0; g < MGAME_COUNT; g++) c->cells[0].entry[g] = -1;
    c->cells[0].fighter = -1;
    c->css_cols = 1;
    size_t tn = session_content_table(c, tb, SESSION_TABLE_MAX);
    SessionContent *c2 = malloc(sizeof *c2);
    CHECK(session_content_from_table(c2, NULL, tb, tn, err, sizeof err) == 0, "table: %s", err);
    CHECK(!memcmp(&c2->stages[bf].tmeta, &c->stages[bf].tmeta, sizeof c->stages[bf].tmeta), "the table carries the stage tracks' metadata");
    CHECK(c2->nthemes == 1 && c2->themes[0].nsongs == c->themes[0].nsongs && !memcmp(c2->themes[0].song, c->themes[0].song, sizeof c->themes[0].song) &&
              c2->themes[0].nplay == c->themes[0].nplay && !memcmp(c2->themes[0].play, c->themes[0].play, sizeof c->themes[0].play),
          "the table carries the theme's songs and its playlist");
    free(c2);
    free(tb);
    free(dl);
    free(sp);
    free(rt);
    theme_songlib_free(sl);
    free(set);
    free(c);
    free(t);
    free(t2);
    free(d);
    free(lib);

    // The night playlist (playlist.toml) is every theme's of every folder scanned, in its order (a theme's `songs` claims nothing, a
    // song's `stages` mean nothing, an id the library lacks is left out); a song not on it isn't offered.
    {
        char fold[600], ta[640], tb2[640];
        snprintf(fold, sizeof fold, "%s/offered", dir);
        snprintf(ta, sizeof ta, "%s/a", fold), snprintf(tb2, sizeof tb2, "%s/b", fold);
        const char *ul = "version = 1\n[song.listed]\nfile = \"songs/c.wav\"\nstages = [\"melee:battle\"]\n"
                         "[song.free]\nfile = \"songs/f.wav\"\n[song.nostage]\nfile = \"songs/n.wav\"\nstages = [\"melee:battle\"]\n";
        bool ok = put_text(fold, "songs.toml", ul) && put_text(fold, "playlist.toml", "version = 1\n# night\nnight = [\n  \"free\",  # first\n  \"ghost\",\n  \"listed\",\n]\n") &&
                  put_file(fold, "songs/c.wav", wav, sizeof wav) && put_file(fold, "songs/f.wav", wav, sizeof wav) &&
                  put_file(fold, "songs/n.wav", wav, sizeof wav) && put_text(ta, "theme.toml", "name = \"A\"\nsongs = [\"song:nostage\"]\n") &&
                  put_text(tb2, "theme.toml", "name = \"B\"\n");
        CHECK(ok, "the offered-songs folder");
        ThemeLib *tl = calloc(1, sizeof *tl);
        const char *dirs[1] = { fold };
        CHECK(theme_lib_scan(tl, dirs, 1) == 2, "two themes scanned (%d)", (int)tl->n);
        s32 listed = 0, free_ = 0, nostage = 0;
        for (s32 i = 0; i < tl->n; i++) {
            const ThemeDef *td = &tl->t[i]->def;
            for (s32 j = 0; j < td->noffer; j++) {
                const char *f = td->files[td->offer[j]];
                listed += !strcmp(f, "song:listed"), free_ += !strcmp(f, "song:free"), nostage += !strcmp(f, "song:nostage");
            }
        }
        CHECK(listed == 2 && free_ == 2 && nostage == 0, "A and B both carry the playlist's two songs (A's `songs` claims nothing); not the one with stages alone");
        theme_lib_free(tl);
        // a second folder (as the samples are, with no songs.toml of its own): the first folder's library and playlist are its too
        char fold2[640], tc[700], td2[700];
        snprintf(fold2, sizeof fold2, "%s/offered_samples", dir);
        snprintf(tc, sizeof tc, "%s/c", fold2), snprintf(td2, sizeof td2, "%s/d", fold2);
        CHECK(put_text(tc, "theme.toml", "name = \"C\"\nmenu_music = \"song:listed\"\n") && put_text(td2, "theme.toml", "name = \"D\"\nsongs = [\"song:free\"]\n"),
              "the second folder");
        const char *dirs2[2] = { fold, fold2 };
        CHECK(theme_lib_scan(tl, dirs2, 2) == 4, "four themes over two folders (%d)", (int)tl->n);
        bool same = true, c_vic = false;
        u64 id_b = 0;
        for (s32 i = 0; i < tl->n; i++) {
            const Theme *t = tl->t[i];
            const ThemeDef *td = &t->def;
            SessionTheme o;
            theme_session(t, &o);
            same &= o.nplay == 2;
            for (s32 k = 0; k < o.nplay && k < 2; k++) same &= !strcmp(td->files[o.play[k]], k ? "song:listed" : "song:free");   // (the playlist's order)
            if (!strcmp(t->folder, "c") && td->menu >= 0) {
                char vp[800];
                c_vic = theme_file_path(t, td->menu, vp, sizeof vp) && strstr(vp, "/offered/songs/c.wav") && t->fhash[td->menu];
            }
            if (!strcmp(t->folder, "b")) id_b = t->id;
        }
        CHECK(same, "every theme of both folders has the same playlist, in its order (the id the library lacks left out)");
        CHECK(c_vic, "its \"song:\" menu music resolves to the first folder's library");
        theme_lib_free(tl);
        // another order is another playlist: the themes' ids change (peers with other playlists don't share a theme)
        put_text(fold, "playlist.toml", "version = 1\nnight = [\"listed\", \"free\"]\n");
        theme_lib_scan(tl, dirs, 1);
        u64 id_b2 = 0;
        for (s32 i = 0; i < tl->n; i++)
            if (!strcmp(tl->t[i]->folder, "b")) id_b2 = tl->t[i]->id;
        CHECK(id_b && id_b2 && id_b2 != id_b, "the playlist's order is in the theme's id");
        theme_lib_free(tl);
        free(tl);
        // playlist.toml's parser: its errors at their line
        char ids[THEME_MAX_PLAYLIST][48];
        s32 np = 0;
        CHECK(theme_playlist_parse("version = 1\nnight = [\"a\", \"b\", \"a\"]\n", ids, THEME_MAX_PLAYLIST, &np, err, sizeof err) == 0 && np == 2,
              "a repeated id once (%s, %d)", err, (int)np);
        CHECK(theme_playlist_parse("version = 1\nnight = [\"a b\"]\n", ids, THEME_MAX_PLAYLIST, &np, err, sizeof err) != 0 && strstr(err, "line 2"),
              "a bad id fails at its line (%s)", err);
        CHECK(theme_playlist_parse("version = 1\nday = []\n", ids, THEME_MAX_PLAYLIST, &np, err, sizeof err) != 0 && strstr(err, "line 2"),
              "an unknown key fails (%s)", err);
        CHECK(theme_playlist_parse("night = []\n", ids, THEME_MAX_PLAYLIST, &np, err, sizeof err) != 0, "no version fails");
        CHECK(theme_playlist_parse("version = 1\nnight = [\n\"a\",\n\n", ids, THEME_MAX_PLAYLIST, &np, err, sizeof err) != 0, "an open list fails");
    }
}

// E. the stage select's stage list (data/stage_select.toml, picks.h StageList; FRONTEND §3.12 "The stacks"): the repo's file parses
// (30-45 stacks), errors refused; resolved against a hand-made content (a game it lacks and a stage it doesn't have left out, a stack
// with nothing left dropped); a stacked stage kept where the picks leave it out; the picks bytes with the stacks; the grid: a stack's
// tile picks its first stage the match can be played on, any of its stages finds the tile, Random picks a tile's stage.
static s32 content_index(const SessionContent *c, s32 g, s32 gkind)
{
    for (s32 i = 0; i < c->nstages; i++)
        if (c->stages[i].game == g && c->stages[i].gkind == gkind) return i;
    return -1;
}

static s32 ult_index(const char *name)
{
    for (s32 i = 0; i < MATCH_ULT_STAGES; i++)
        if (!strcmp(match_ult_stage(i), name)) return i;
    return -1;
}

static void run_e(void)
{
    char err[200];
    StageList *l = malloc(sizeof *l);
    CHECK(stagelist_load(l, SM_SOURCE_DIR "/data/stage_select.toml", err, sizeof err) == 0, "data/stage_select.toml: %s", err);
    CHECK(l->n >= 30 && l->n <= 45, "data/stage_select.toml: %d stacks (about 30-40 asked for)", (int)l->n);
    s32 sm4 = 0;
    for (s32 i = 0; i < l->n; i++)
        for (s32 k = 0; k < l->s[i].nkeys; k++) sm4 += !strncmp(l->s[i].keys[k], "sm4sh:", 6);
    CHECK(sm4 == 8, "Smash 4 adds its eight stages (%d)", (int)sm4);
    const char *bad[] = { "[[stack]]\nstages = []\n", "version = 1\n[[stack]]\nname = \"x\"\n", "version = 1\n[[stack]]\nstages = [\"battle\"]\n",
                          "version = 1\n[stacks]\n", "version = 2\n" };
    for (u32 i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(stagelist_parse(l, bad[i], strlen(bad[i]), err, sizeof err) == -1 && l->n == 0, "refused: %s", bad[i]);
    const char *t = "version = 1  # a comment\n\n[[stack]]\nstages = [\"melee:battle\", \"sm4sh:BattleField_f\",\n  \"ultimate:battle_field\"]\n"
                    "[[stack]]\nstages = [\"ultimate:end\", \"melee:last\", \"melee:story\"]\n"
                    "[[stack]]\nstages = [\"brawl:FINAL\"]\n[[stack]]\nstages = [\"melee:nosuch\", \"zelda:hyrule\"]\n"
                    "[[stack]]\nstages = [\"ultimate:Small BF\"]\n";
    CHECK(stagelist_parse(l, t, strlen(t), err, sizeof err) == 0 && l->n == 5, "E: %s", err);
    // the picks govern Smash 4 (its Gw3 and FD), so its Battlefield is kept only by the stack
    const char *pk = "version = 1\n[sm4sh]\nstages = [\"Gw3\", \"End_f\"]\n";
    CHECK(parse(pk, err, sizeof err) == 0, "E picks: %s", err);
    SessionContent *c = malloc(sizeof *c);
    SessionPicks *sp = malloc(sizeof *sp), *rt = malloc(sizeof *rt);
    hand_content(c);
    snprintf(c->stages[MATCH_MELEE_STAGES + MATCH_SM4SH_STAGES + ult_index("battlefield_s")].label, sizeof c->stages[0].label, "SMALL BF");
    picks_resolve(&s_p, c, sp);
    stagelist_resolve(l, c, sp);
    CHECK(sp->nstacks == 3 && sp->stack_n[0] == 3 && sp->stack_n[1] == 2 && sp->stack_n[2] == 1,
          "three stacks (Brawl's and the unknown ones dropped, a second Melee stage left out): %d", (int)sp->nstacks);
    CHECK(sp->stack_game[2][0] == MGAME_ULTIMATE && sp->stack_gkind[2][0] == ult_index("battlefield_s"), "a stage by its label");
    u8 bytes[2048];
    size_t nb = picks_encode(sp, bytes, sizeof bytes);
    CHECK(nb > 2 && picks_decode(bytes, nb, rt) && rt->nstacks == 3 && !memcmp(rt->stack_n, sp->stack_n, sizeof rt->stack_n) &&
              !memcmp(rt->stack_gkind, sp->stack_gkind, sizeof rt->stack_gkind) && rt->n[MGAME_SM4SH] == 2,
          "encode / decode with the stacks");
    CHECK(!picks_decode(bytes, nb - 1, rt), "a truncated encoding is refused");
    session_content_apply_picks(c, sp);
    const s32 sbf = content_index(c, MGAME_SM4SH, find_sm4sh("BattleField_f")), mbf = content_index(c, MGAME_MELEE, 1);
    CHECK(sbf >= 0 && content_index(c, MGAME_SM4SH, find_sm4sh("end/PunchOut")) < 0, "Smash 4: its picks and the stacked Battlefield");
    CHECK(c->nstacks == 3 && c->stacks[0][0] == mbf && c->stacks[0][1] == sbf && c->stacks[0][2] == content_index(c, MGAME_ULTIMATE, 1) &&
              c->stacks[0][3] == -1,
          "the content's stacks are its stage indices in the file's order");
    // the tabs: every game's stages on its own tab whatever the roster (2026-12-20: no stage restriction); a Melee match shows
    // Melee's Battlefield on Melee's tab, Smash 4's (stacked with it) on Smash 4's
    FsState st;
    memset(&st, 0, sizeof st);
    st.party.theme = PARTY_NONE;
    st.party.picker = 0;
    st.party.page = MGAME_MELEE;
    st.menus.active[0] = 1;
    st.menus.game[0] = MGAME_MELEE;
    st.menus.stage = -1;
    UiRect a = stagesel_cell_rect(&st, c, mbf), b = stagesel_cell_rect(&st, c, sbf);
    CHECK(a.w > 0.0F && b.w <= 0.0F && stagesel_page_of(&st, c, sbf) == MGAME_SM4SH,
          "Melee's Battlefield a tile on Melee's tab, Smash 4's on Smash 4's (a Melee roster)");
    CHECK(css_stage_offered(&st.menus, c, sbf) && !css_stage_native(&st.menus, c, sbf) && css_stage_native(&st.menus, c, mbf),
          "another game's stage is offered to a one-game roster (not its own strip)");
    CHECK(stagesel_page_of(&st, c, mbf) == MGAME_MELEE, "a stage's page is its game's tab");
    CHECK(stagesel_page_of(&st, c, content_index(c, MGAME_MELEE, 2)) == MGAME_MELEE, "a stage in no stack has its tile too");
    const s32 r = stagesel_random_stage(&st, c);
    CHECK(r >= 0 && c->stages[r].game == MGAME_MELEE, "Random picks one of the tab's stages (%d)", (int)r);
    stagesel_open(&st, c);
    UiDrawList *dl = calloc(1, sizeof *dl);
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    st.menus.cursor_x[0] = a.x + a.w * 0.5F, st.menus.cursor_y[0] = a.y + a.h * 0.5F;
    st.phase = SESSION_STAGE;
    s32 got = -1;
    for (s32 f = 0; f < 4 && got < 0; f++) {   // A on Battlefield's tile (a press: down, then up)
        in[0].buttons = f & 1 ? 0 : PAD_A;
        dl->count = 0;
        got = stagesel_step(&st, c, in, false, dl);
        st.menus.prev_buttons[0] = in[0].buttons;
    }
    CHECK(got == mbf, "A on the tile picks Melee's Battlefield (%d)", (int)got);
    CHECK(st.party.page == MGAME_MELEE, "the screen opens on P1's game's tab");
    for (s32 f = 0; f < 2; f++) {   // R: the next live tab (every game's is live)
        in[0].buttons = f & 1 ? 0 : PAD_R;
        dl->count = 0;
        (void)stagesel_step(&st, c, in, false, dl);
        st.menus.prev_buttons[0] = in[0].buttons;
    }
    CHECK(st.party.page != MGAME_MELEE && st.party.page < MGAME_COUNT, "R on a Melee roster's screen goes on to another game's tab (%d)",
          (int)st.party.page);
    const s32 r2 = stagesel_random_stage(&st, c);
    CHECK(r2 >= 0 && c->stages[r2].game == st.party.page, "Random on that tab picks one of its stages (%d)", (int)r2);
    for (s32 f = 0; f < 2; f++) {   // L: back to Melee's
        in[0].buttons = f & 1 ? 0 : PAD_L;
        dl->count = 0;
        (void)stagesel_step(&st, c, in, false, dl);
        st.menus.prev_buttons[0] = in[0].buttons;
    }
    CHECK(st.party.page == MGAME_MELEE, "L comes back to Melee's tab");
    // a mix: P1 on Smash 4, P2 on Melee, the last stage Melee's: the screen opens on P1's game's tab, not the stage's or the match game's
    st.menus.active[1] = 1;
    st.menus.game[0] = MGAME_SM4SH;
    st.menus.game[1] = MGAME_MELEE;
    st.menus.stage = (s16)mbf;
    st.phase = SESSION_STAGE;
    stagesel_open(&st, c);
    CHECK(st.party.page == MGAME_SM4SH, "a mix opens on P1's game's tab (%d)", (int)st.party.page);
    st.menus.active[0] = 0;   // P1 not joined: the lowest joined port's
    stagesel_open(&st, c);
    CHECK(st.party.page == MGAME_MELEE, "without P1, the lowest joined port's game's tab (%d)", (int)st.party.page);
    // the earlier layout still offers each stage on its own
    c->flags |= SESSION_CONTENT_SSS_CLASSIC;
    CHECK(stagesel_page_of(&st, c, content_index(c, MGAME_MELEE, 2)) >= 0, "the classic layout: every offered stage");
    free(dl);
    free(sp);
    free(rt);
    free(c);
    free(l);
}

// --- F: a match's music (FRONTEND §3.12 "Music (2026-12-23)") -----------------------------------------------------------------------

// Draws over many seeds and match counts for one mode; each candidate's count against party_music_pool's chance (within 1 % of all
// draws), and nothing drawn from outside the list.
static void check_draws(const SessionContent *c, FsState *fs, s32 stage, bool night, const char *what)
{
    u8 opt[PARTY_MAX_POOL];
    u32 ppm[PARTY_MAX_POOL];
    const s32 n = party_music_pool(fs, c, stage, night, opt, ppm);
    enum { DRAWS = 40000 };
    s32 count[PARTY_MAX_POOL] = { 0 }, other = 0;
    u32 sum = 0;
    fs->room.night = night ? 1 : 0;
    for (u32 i = 0; i < DRAWS; i++) {
        fs->seed = 0x9E3779B9u * (i / 64u + 1u);
        fs->match_count = i % 64u;
        const u8 o = party_music_pick(fs, c, stage);
        s32 k = -1;
        for (s32 j = 0; j < n; j++)
            if (opt[j] == o) k = j;
        if (k < 0) other++;
        else count[k]++;
    }
    bool ok = other == 0 && n > 0;
    for (s32 k = 0; k < n; k++) {
        const double want = (double)ppm[k] / 1e6, got = (double)count[k] / DRAWS;
        sum += ppm[k];
        ok &= got > want - 0.01 && got < want + 0.01;
        if (!ok) {
            printf("  %s: candidate %d (opt %02x) drawn %.4f, the chance %.4f\n", what, (int)k, (unsigned)opt[k], got, want);
            break;
        }
    }
    ok &= sum > 999000u && sum <= 1000000u;
    CHECK(ok, "%s: the draws over %d seeds follow the chances (%d outside the list; the chances sum to %u)", what, (int)DRAWS, (int)other, (unsigned)sum);
}

static int gs_parse(GameSongs *gs, const char *t, char *err, size_t n) { return gamesongs_parse(gs, t, strlen(t), err, n); }

// A theme of a scanned library by its label in the content (-1 none).
static s32 theme_at(const SessionContent *c, const char *label)
{
    for (s32 i = 0; i < c->nthemes; i++)
        if (!strcmp(c->themes[i].label, label)) return i;
    return -1;
}

// What option o of the room's theme names: "game:<n>" or the theme file's name ("song:<id>").
static void opt_name(const ThemeLib *tl, const SessionContent *c, s32 theme, u8 o, char *out, size_t n)
{
    if (PARTY_TRACK_KIND(o) == PARTY_TRACK_GAME) {
        snprintf(out, n, "game:%u", (unsigned)PARTY_TRACK_INDEX(o));
        return;
    }
    const Theme *t = theme >= 0 ? theme_lib_find(tl, c->themes[theme].id) : NULL;
    snprintf(out, n, "%s", t && (s32)PARTY_TRACK_INDEX(o) < t->def.nfiles ? t->def.files[PARTY_TRACK_INDEX(o)] : "?");
}

static void run_f(void)
{
    char err[200];
    GameSongs *gs = malloc(sizeof *gs);
    // the file: odds; the 2026-12-22 pool's weight, day, night and "*" read (their values checked) and ignored; errors at their line
    const char *gt = "version = 1\n# a comment\n[sm4sh.Gw3]\nR04_GW_FlatZone2 = { odds = 3 }\nA01_Second = { odds = 1, night = false }\n"
                     "[sm4sh.End_f]\n\"*\" = { day = false, weight = 2.5 }\n[sm4sh.PunchOut]\nR21 = { odds = 5 }\n";
    CHECK(gamesongs_parse(gs, gt, strlen(gt), err, sizeof err) == 0 && gs->n == 4, "game_songs: %s (%d)", err, (int)gs->n);
    CHECK(gs->s[0].has_odds && gs->s[0].odds == 3 && gs->s[1].odds == 1 && !gs->s[2].has_odds && !strcmp(gs->s[2].track, "*"), "the odds parsed");
    CHECK(gs_parse(gs, "version = 1\n[melee.battle]\nhyaku = { odds = 1, loud = 2 }\n", err, sizeof err) && strstr(err, "line 3"),
          "an unknown key fails at its line (%s)", err);
    CHECK(gs_parse(gs, "version = 1\n[melee.battle]\nhyaku = { weight = 70 }\n", err, sizeof err) && strstr(err, "65.535"),
          "an ignored weight past 65.535 still fails (%s)", err);
    CHECK(gs_parse(gs, "version = 1\n[melee.battle]\nhyaku = { day = 1 }\n", err, sizeof err) && strstr(err, "true or false"), "day = 1 fails (%s)", err);
    CHECK(gs_parse(gs, "version = 1\n[mario.battle]\n", err, sizeof err) && strstr(err, "a table is"), "an unknown game fails (%s)", err);
    CHECK(gs_parse(gs, "version = 2\n", err, sizeof err) && strstr(err, "version 2"), "version 2 refused (%s)", err);
    CHECK(gamesongs_load(gs, SM_SOURCE_DIR "/data/music/game_songs.toml", err, sizeof err) == 0 && gs->n >= 6, "data/music/game_songs.toml: %s", err);
    gamesongs_parse(gs, gt, strlen(gt), err, sizeof err);

    // the picks take the shares: Gw3's two by their odds (3:1 -> 750, 250); FD has no picked tracks; the Boxing Ring's odds name one
    // track of three: equal shares (all 0)
    const char *t = "version = 1\n[sm4sh]\nstages = [\"Gw3\", \"End_f\", \"PunchOut\"]\n[sm4sh.stage_tracks]\n"
                    "Gw3 = [\"R04_GW_FlatZone2\", \"A01_Second\"]\nPunchOut = [\"R21\", \"R22\", \"R23\"]\n";
    CHECK(parse(t, err, sizeof err) == 0, "F picks: %s", err);
    SessionContent *c = malloc(sizeof *c);
    SessionPicks *sp = malloc(sizeof *sp), *rt = malloc(sizeof *rt);
    hand_content(c);
    picks_resolve(&s_p, c, sp);
    picks_set_music(sp, gs);
    const SessionPickStage *g3 = &sp->st[MGAME_SM4SH][0], *po = &sp->st[MGAME_SM4SH][2];
    CHECK(g3->tw[0] == 750 && g3->tw[1] == 250, "Gw3: the odds normalised to 1 together (%u, %u)", (unsigned)g3->tw[0], (unsigned)g3->tw[1]);
    CHECK(po->tw[0] == 0 && po->tw[1] == 0 && po->tw[2] == 0, "odds on only some of a stage's tracks: equal shares (all 0)");
    u8 bytes[2048];
    size_t nb = picks_encode(sp, bytes, sizeof bytes);
    CHECK(nb && (bytes[0] & 0x40) && !(bytes[0] & 0x20) && picks_decode(bytes, nb, rt) && !memcmp(rt->st[MGAME_SM4SH][0].tw, g3->tw, sizeof g3->tw),
          "the picks bytes carry the shares (0x40)");
    CHECK(!picks_decode(bytes, nb - 1, rt), "a truncated shares section is refused");
    bytes[0] = (u8)((bytes[0] & ~0x40u) | 0x20u);
    CHECK(!picks_decode(bytes, nb, rt), "the 2026-12-22 pool's section (0x20) is refused");
    session_content_apply_picks(c, sp);
    const s32 sgw3 = MATCH_MELEE_STAGES, sfd = MATCH_MELEE_STAGES + 1, spo = MATCH_MELEE_STAGES + 2;
    CHECK(c->stages[sgw3].tw[0] == 750 && c->stages[sgw3].tw[1] == 250 && c->stages[sfd].ntracks == 0, "the content's stages take them");

    // no theme: the game music by day and at night
    FsState fs;
    memset(&fs, 0, sizeof fs);
    fs.party.theme = PARTY_NONE;
    fs.party.picker = -1;
    u8 opt[PARTY_MAX_POOL];
    u32 ppm[PARTY_MAX_POOL];
    s32 n = party_music_pool(&fs, c, spo, true, opt, ppm);
    CHECK(n == 3 && opt[0] == (PARTY_TRACK_GAME | 1) && opt[2] == (PARTY_TRACK_GAME | 3) && ppm[0] == 333333 && ppm[2] == 333333,
          "Boxing Ring at night without a theme: its three tracks, a third each (%d)", (int)n);
    n = party_music_pool(&fs, c, sfd, true, opt, ppm);
    CHECK(n == 1 && opt[0] == PARTY_TRACK_GAME && ppm[0] == 1000000, "FD: the game's own pick, always");
    n = party_music_pool(&fs, c, sgw3, false, opt, ppm);
    CHECK(n == 2 && ppm[0] == 750000 && ppm[1] == 250000, "Gw3 by day: 75 / 25 %% (%u, %u)", (unsigned)ppm[0], (unsigned)ppm[1]);
    check_draws(c, &fs, sgw3, false, "Gw3 by day (750 / 250)");
    check_draws(c, &fs, sgw3, true, "Gw3 at night without a theme (no playlist: 750 / 250)");
    check_draws(c, &fs, spo, false, "Boxing Ring (three equal)");
    check_draws(c, &fs, sfd, true, "FD (the game's own pick)");

    // songs.toml's keys of before (stages, weight, day, night): read, their values checked, nothing kept
    SongLib *lib = calloc(1, sizeof *lib);
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"a.mp3\"\nstages = [\"sm4sh:gw3\"]\nweight = 0.25\nnight = false\n[song.b]\nfile = \"b.mp3\"\n",
                              err, sizeof err) == 0 && lib->nsongs == 2,
          "songs.toml: the old keys read and ignored (%s)", err);
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"a.mp3\"\nday = 1\n", err, sizeof err) && strstr(err, "line 4"),
          "day = 1 still fails at its line (%s)", err);
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"a.mp3\"\nweight = -1\n", err, sizeof err) && strstr(err, "line 4"),
          "a negative weight still fails (%s)", err);
    free(lib);

    // a content folder: three library songs, a night playlist of two (in its order: moon, then old), a plain theme, a theme with every
    // stage-music key of before, a weird theme with a set stage
    char dir[600], tdir[640];
    snprintf(dir, sizeof dir, "%s/pool", song_tmp());
    snprintf(tdir, sizeof tdir, "%s/pool_theme", dir);
    static const u8 wav[44] = { 'R', 'I', 'F', 'F', 36, 0, 0, 0, 'W', 'A', 'V', 'E' };
    const char *lt = "version = 1\n[song.old]\nfile = \"songs/old.wav\"\ntitle = \"Old\"\nstages = [\"sm4sh:gw3\"]\n"
                     "[song.moon]\nfile = \"songs/moon.wav\"\ntitle = \"Moon\"\nweight = 2\nday = false\n"
                     "[song.off]\nfile = \"songs/off.wav\"\ntitle = \"Off\"\nstages = [\"sm4sh:gw3\"]\n";
    static const char *const busy_toml = "name = \"Busy\"\nmenu_music = \"own.wav\"\nsongs = [\"song:old\", \"own.wav\"]\n"
                                         "[[featured]]\nstage = \"sm4sh:gw3\"\ntracks = [\"own.wav\"]\n"
                                         "[[song]]\nfile = \"own.wav\"\ntitle = \"Own\"\nstages = [\"sm4sh:gw3\", \"sm4sh:end_f\"]\nweight = 5\n"
                                         "[[song]]\nfile = \"song:off\"\nstages = [\"sm4sh:end_f\"]\nweight = 9\n";
    static const char *const weird_toml = "name = \"Weird\"\nnight_only = true\ngroup = \"weird\"\nstage = \"sm4sh:gw3\"\nmusic = [\"set.wav\"]\n";
    char bdir[700], wdir[700];
    snprintf(bdir, sizeof bdir, "%s/busy", dir), snprintf(wdir, sizeof wdir, "%s/weird", dir);
    bool made = put_text(dir, "songs.toml", lt) && put_text(dir, "playlist.toml", "version = 1\nnight = [\"moon\", \"old\"]\n") &&
                put_file(dir, "songs/old.wav", wav, sizeof wav) && put_file(dir, "songs/moon.wav", wav, sizeof wav) &&
                put_file(dir, "songs/off.wav", wav, sizeof wav) && put_text(tdir, "theme.toml", "name = \"Pool\"\n") &&
                put_text(bdir, "theme.toml", busy_toml) && put_file(bdir, "own.wav", wav, sizeof wav) && put_text(wdir, "theme.toml", weird_toml) &&
                put_file(wdir, "set.wav", wav, sizeof wav);
    CHECK(made, "the test folder %s", dir);
    ThemeLib *tl = calloc(1, sizeof *tl);
    SessionThemeSet *set = calloc(1, sizeof *set);
    const char *dirs[1] = { dir };
    CHECK(theme_lib_scan(tl, dirs, 1) == 3, "three themes (%d)", (int)tl->n);
    theme_lib_set(tl, set, 0);
    session_content_attach_themes(c, set);
    const s32 plain = theme_at(c, "POOL"), busy = theme_at(c, "BUSY"), weird = theme_at(c, "WEIRD");
    CHECK(plain >= 0 && busy >= 0 && weird >= 0, "the three themes in the content (%d %d %d)", (int)plain, (int)busy, (int)weird);
    fs.party.theme = (u8)plain;
    char nm[64];
    n = party_music_pool(&fs, c, sgw3, true, opt, ppm);
    bool shape = n == 4 && ppm[0] == 375000 && ppm[1] == 125000 && ppm[2] == 250000 && ppm[3] == 250000;
    opt_name(tl, c, plain, opt[2], nm, sizeof nm);
    shape &= !strcmp(nm, "song:moon");
    opt_name(tl, c, plain, opt[3], nm, sizeof nm);
    shape &= !strcmp(nm, "song:old");
    CHECK(shape, "Gw3 at night: the game's two at half their shares (37.5 / 12.5 %%), the playlist's two at 25 %% each, moon first (%d)", (int)n);
    n = party_music_pool(&fs, c, sgw3, false, opt, ppm);
    CHECK(n == 2 && ppm[0] == 750000, "Gw3 by day: the game's alone (%d)", (int)n);
    check_draws(c, &fs, sgw3, true, "Gw3 at night: half the game's, half the playlist's");
    check_draws(c, &fs, sgw3, false, "Gw3 by day under a theme: the game's only");
    check_draws(c, &fs, sfd, true, "FD at night: 50 % the game's own pick, 25 % each playlist song");
    check_draws(c, &fs, spo, true, "Boxing Ring at night: 16.7 % each track, 25 % each song");
    // every normal theme draws alike: the busy theme's old keys mean nothing, and a weird theme's other stages draw the same; only
    // its set stage plays its own music (party_weird_track)
    bool equal = true;
    for (s32 night = 0; night < 2 && equal; night++)
        for (s32 stg = 0; stg < c->nstages && equal; stg++)
            for (s32 other = 0; other < 2 && equal; other++) {
                fs.room.night = (u8)night;
                for (u32 i = 0; i < 64 && equal; i++) {
                    fs.seed = 0x51ED270Bu * (i + 1u);
                    fs.match_count = i;
                    char a[64], b2[64];
                    fs.party.theme = (u8)plain;
                    opt_name(tl, c, plain, party_music_pick(&fs, c, stg), a, sizeof a);
                    const s32 ot = other ? weird : busy;
                    fs.party.theme = (u8)ot;
                    opt_name(tl, c, ot, party_music_pick(&fs, c, stg), b2, sizeof b2);
                    equal &= !strcmp(a, b2);
                    if (!equal) printf("  stage %d (%s) at %s, seed %u: %s under the plain theme, %s under theme %d\n", (int)stg, c->stages[stg].label,
                                       night ? "night" : "day", (unsigned)fs.seed, a, b2, (int)ot);
                }
            }
    CHECK(equal, "every stage's draw, by day and at night, is the same under the busy and the weird theme as under the plain one");
    u8 tr = 0;
    fs.party.theme = (u8)weird;
    fs.room.night = 1;
    const Theme *wt = theme_lib_find(tl, c->themes[weird].id);
    CHECK(wt && party_weird_track(&fs, c, &tr) && PARTY_TRACK_KIND(tr) == PARTY_TRACK_THEME && !strcmp(wt->def.files[PARTY_TRACK_INDEX(tr)], "set.wav"),
          "the weird theme's set stage plays its own music (set.wav), untouched");

    // two peers (each its own copy of the folder, scanned apart) draw the same song for every seed
    {
        char dir2[640], t2[700], b2[700], w2[700];
        snprintf(dir2, sizeof dir2, "%s/pool_peer", song_tmp());
        snprintf(t2, sizeof t2, "%s/pool_theme", dir2), snprintf(b2, sizeof b2, "%s/busy", dir2), snprintf(w2, sizeof w2, "%s/weird", dir2);
        CHECK(put_text(dir2, "songs.toml", lt) && put_text(dir2, "playlist.toml", "version = 1\nnight = [\"moon\", \"old\"]\n") &&
                  put_file(dir2, "songs/old.wav", wav, sizeof wav) && put_file(dir2, "songs/moon.wav", wav, sizeof wav) &&
                  put_file(dir2, "songs/off.wav", wav, sizeof wav) && put_text(t2, "theme.toml", "name = \"Pool\"\n") &&
                  put_text(b2, "theme.toml", busy_toml) && put_file(b2, "own.wav", wav, sizeof wav) && put_text(w2, "theme.toml", weird_toml) &&
                  put_file(w2, "set.wav", wav, sizeof wav),
              "the other peer's folder");
        ThemeLib *tl2 = calloc(1, sizeof *tl2);
        SessionThemeSet *set2 = calloc(1, sizeof *set2);
        const char *d2[1] = { dir2 };
        theme_lib_scan(tl2, d2, 1);
        theme_lib_set(tl2, set2, 0);
        SessionContent *cp = malloc(sizeof *cp);
        *cp = *c;
        session_content_attach_themes(cp, set2);
        const s32 plain2 = theme_at(cp, "POOL");
        bool agree = plain2 >= 0 && cp->themes[plain2].id == c->themes[plain].id;
        FsState f2 = fs;
        for (u32 i = 0; i < 2000 && agree; i++) {
            fs.seed = f2.seed = 0x2545F491u * (i + 7u);
            fs.match_count = f2.match_count = i % 9u;
            fs.room.night = f2.room.night = (u8)(i & 1u);
            fs.party.theme = (u8)plain, f2.party.theme = (u8)plain2;
            const s32 stg = (s32)(i % (u32)c->nstages);
            char a[64], b3[64];
            opt_name(tl, c, plain, party_music_pick(&fs, c, stg), a, sizeof a);
            opt_name(tl2, cp, plain2, party_music_pick(&f2, cp, stg), b3, sizeof b3);
            agree &= !strcmp(a, b3);
        }
        CHECK(agree, "two peers with the same folder share the theme and draw the same song for 2000 seeds");
        theme_lib_free(tl2);
        free(tl2);
        free(set2);
        free(cp);
    }

    // the table carries the playlist and the shares (v25)
    u8 *tb = malloc(SESSION_TABLE_MAX);
    c->ncells = 1;
    for (s32 g = 0; g < MGAME_COUNT; g++) c->cells[0].entry[g] = -1;
    c->cells[0].fighter = -1;
    c->css_cols = 1;
    size_t tn = session_content_table(c, tb, SESSION_TABLE_MAX);
    SessionContent *c2 = malloc(sizeof *c2);
    CHECK(session_content_from_table(c2, NULL, tb, tn, err, sizeof err) == 0, "table: %s", err);
    bool same = c2->nstages == c->nstages && c2->nthemes == c->nthemes;
    for (s32 i = 0; same && i < c->nthemes; i++) same &= c2->themes[i].nplay == c->themes[i].nplay && !memcmp(c2->themes[i].play, c->themes[i].play, c->themes[i].nplay);
    for (s32 i = 0; same && i < c->nstages; i++)
        for (s32 k = 0; k < c->stages[i].ntracks; k++) same &= c2->stages[i].tw[k] == c->stages[i].tw[k];
    CHECK(same && c2->themes[plain].nplay == 2, "the table carries each theme's playlist and each stage's shares");
    free(c2);
    free(tb);

    // a playlist song a peer lacks leaves the playlist; none left (or an empty / missing playlist.toml): the game music at night too
    SessionThemeSet *cut = malloc(sizeof *cut);
    *cut = *set;
    for (s32 i = 0; i < cut->n; i++)
        for (s32 k = 0; k < cut->t[i].nplay; k++)
            if (k == 0) cut->t[i].files &= ~(1ull << cut->t[i].play[k]);
    session_content_attach_themes(c, cut);
    fs.party.theme = (u8)theme_at(c, "POOL");
    n = party_music_pool(&fs, c, sfd, true, opt, ppm);
    opt_name(tl, c, fs.party.theme, opt[1], nm, sizeof nm);
    CHECK(n == 2 && ppm[1] == 500000 && !strcmp(nm, "song:old"), "moon missing at a peer: the playlist is old alone, at 50 %% (%d)", (int)n);
    for (s32 i = 0; i < cut->n; i++) cut->t[i].files &= ~(1ull << cut->t[i].play[1]);
    session_content_attach_themes(c, cut);
    fs.party.theme = (u8)theme_at(c, "POOL");
    CHECK(c->themes[fs.party.theme].nplay == 0, "neither song at every peer: no playlist");
    check_draws(c, &fs, sgw3, true, "Gw3 at night with no playlist left: the game's only (750 / 250)");
    free(cut);
    theme_lib_free(tl);
    for (s32 empty = 0; empty < 2; empty++) {
        put_text(dir, "playlist.toml", empty ? "version = 1\nnight = []\n" : "version = 1\nnight = [\"ghost\"]\n");
        theme_lib_scan(tl, dirs, 1);
        theme_lib_set(tl, set, 0);
        session_content_attach_themes(c, set);
        fs.party.theme = (u8)theme_at(c, "POOL");
        n = party_music_pool(&fs, c, sgw3, true, opt, ppm);
        CHECK(n == 2 && ppm[0] == 750000, "%s: Gw3 at night plays the game's (%d)", empty ? "an empty playlist" : "a playlist of a song the library lacks", (int)n);
        check_draws(c, &fs, sgw3, true, empty ? "an empty playlist at night" : "an unknown song's playlist at night");
        theme_lib_free(tl);
    }
    free(tl);
    free(set);
    free(sp);
    free(rt);
    free(c);
    free(gs);
}

// G. the games' picked tracks by day (FRONTEND §3.12 "Picked tracks by day"): picks.toml's `tracks`, the songs' copies in the other
// games (data/music/track_equiv.toml), a content keeping the copies its games have, the bytes, the content table v27 and the match's
// day draw.
static TrackEquiv s_te;

static s32 css_find(const SessionContent *c, s32 g, const char *id)
{
    for (s32 i = 0; i < c->ncss_picks; i++)
        if (c->css_picks[i].game == (u8)g && !strcmp(c->css_picks[i].id, id)) return i;
    return -1;
}

static void run_g(void)
{
    char err[200];
    // the parser keeps `tracks` (once each); a bad id fails at its line
    CHECK(parse("version = 1\n[melee]\ntracks = [\"menu3\", \"hyaku\", \"menu3\"]\n[brawl]\ntracks = [\n  \"X02\",\n]\n", err, sizeof err) == 0, "G: %s", err);
    const PicksSource *ms = picks_source(&s_p, "melee"), *bs = picks_source(&s_p, "brawl");
    CHECK(ms && ms->ntracks == 2 && !strcmp(ms->tracks[1], "hyaku") && bs && bs->ntracks == 1 && !strcmp(bs->tracks[0], "X02"),
          "tracks parsed, a repeat once (%d)", ms ? (int)ms->ntracks : -1);
    CHECK(parse("version = 1\n[melee]\ntracks = [\"a b\"]\n", err, sizeof err) && strstr(err, "line 3"), "a track id with a space fails (%s)", err);
    CHECK(parse("version = 1\n[melee]\ntracks = [\"brawl:X02\"]\n", err, sizeof err) && strstr(err, "line 3"), "a track ref with a source fails (%s)", err);
    CHECK(picks_load(&s_p, SM_SOURCE_DIR "/data/picks.toml", err, sizeof err) == 0, "data/picks.toml: %s", err);
    const PicksSource *g4[4] = { picks_source(&s_p, "melee"), picks_source(&s_p, "brawl"), picks_source(&s_p, "sm4sh"), picks_source(&s_p, "ultimate") };
    CHECK(g4[0] && g4[1] && g4[2] && g4[3] && g4[0]->ntracks == 16 && g4[1]->ntracks == 64 && g4[2]->ntracks == 53 && g4[3]->ntracks == 61,
          "the player's picks: 16 Melee, 64 Brawl, 53 Smash 4, 61 Ultimate tracks");

    // the table: songs, their tracks and titles; errors at their line
    const char *tt = "version = 1\n# a comment\n[[song]]\ntracks = [\"melee:flatzone\", \"brawl:W14\", \"ultimate:w14_gw_flatzone\"]\n"
                     "titles = [\"Flat Zone\", \"Flat Zone (Melee)\", \"Flat Zone\"]\n\n[[song]]\ntracks = [\"melee:inis2_01\"]\n"
                     "titles = [\"Mushroom Kingdom (Alt)\"]\n[[song]]\ntracks = [\"brawl:W14\", \"sm4sh:Other\", \"sm4sh:Twice\"]\n";
    CHECK(trackequiv_parse(&s_te, tt, strlen(tt), err, sizeof err) == 0 && s_te.n == 3, "track_equiv: %s (%d)", err, (int)s_te.n);
    s32 at = -1;
    const TrackEquivSong *fz = trackequiv_find(&s_te, MGAME_BRAWL, "W14", &at);
    CHECK(fz == &s_te.s[0] && at == 1 && fz->n == 3 && fz->game[2] == MGAME_ULTIMATE && !strcmp(fz->title[1], "Flat Zone (Melee)"), "a song's tracks and titles");
    CHECK(s_te.s[2].n == 1 && !strcmp(s_te.s[2].id[0], "Other"), "a track in another song, and a game twice in one: left out");
    char title[SONG_TEXT];
    CHECK(trackequiv_title(&s_te, MGAME_MELEE, "inis2_01", title, sizeof title) && !strcmp(title, "Mushroom Kingdom (Alt)"), "a lone track's title");
    CHECK(!trackequiv_title(&s_te, MGAME_SM4SH, "Other", title, sizeof title), "no titles: none");
    CHECK(!trackequiv_find(&s_te, MGAME_MELEE, "FLATZONE", NULL), "ids compare exactly");
    CHECK(trackequiv_parse(&s_te, "version = 1\n[[song]]\ntracks = [\"mario:x\"]\n", 41, err, sizeof err) && strstr(err, "line 3"), "an unknown game fails (%s)", err);
    const char *bt = "version = 1\n[[song]]\ntracks = [\"melee:a\", \"brawl:b\"]\ntitles = [\"A\"]\n";
    CHECK(trackequiv_parse(&s_te, bt, strlen(bt), err, sizeof err) && strstr(err, "line 4"), "titles that don't pair fail (%s)", err);
    bt = "version = 1\n[[song]]\ntracks = [\"melee:a\"]\nloop = [\"1\"]\n";
    CHECK(trackequiv_parse(&s_te, bt, strlen(bt), err, sizeof err) && strstr(err, "line 4"), "an unknown key fails (%s)", err);
    CHECK(trackequiv_parse(&s_te, "version = 2\n", 12, err, sizeof err) && strstr(err, "version 2"), "version 2 refused (%s)", err);
    CHECK(trackequiv_load(&s_te, SM_SOURCE_DIR "/data/music/track_equiv.toml", err, sizeof err) == 0 && s_te.n > 500, "data/music/track_equiv.toml: %s (%d)",
          err, (int)s_te.n);

    // the picks with their copies: the pick first, then newest game first
    SessionPicks *sp = malloc(sizeof *sp), *rt = malloc(sizeof *rt);
    memset(sp, 0, sizeof *sp);
    picks_set_css(sp, &s_p, &s_te);
    CHECK(sp->ncss == 16 + 64 + 53 + 61, "every track pick (%d)", (int)sp->ncss);
    const SessionCssPick *p0 = NULL;
    for (s32 i = 0; i < sp->ncss && !p0; i++)
        if (sp->css[i].t[0].game == MGAME_MELEE && !strcmp(sp->css[i].t[0].id, "flatzone")) p0 = &sp->css[i];
    CHECK(p0 && p0->n == 4 && p0->t[1].game == MGAME_ULTIMATE && !strcmp(p0->t[1].id, "w14_gw_flatzone") && p0->t[2].game == MGAME_SM4SH &&
              p0->t[3].game == MGAME_BRAWL && !strcmp(p0->t[3].id, "W14"),
          "Melee's Flat Zone: its own, then Ultimate's, Smash 4's and Brawl's copies");

    // only Ultimate here: Melee's, Brawl's and Smash 4's picks that Ultimate also has play from Ultimate, the rest are dropped
    SessionContent *c = malloc(sizeof *c);
    hand_content(c);
    c->games = 1u << MGAME_ULTIMATE;
    session_content_apply_picks(c, sp);
    bool all_ult = c->ncss_picks > 61;
    s32 inlist[MGAME_COUNT] = { 0 };
    for (s32 i = 0; i < c->ncss_picks; i++) all_ult &= c->css_picks[i].game == MGAME_ULTIMATE, inlist[c->css_picks[i].list]++;
    CHECK(all_ult, "Ultimate alone: every pick an Ultimate track, more than its own 61 (%d)", (int)c->ncss_picks);
    CHECK(inlist[MGAME_ULTIMATE] == 61 && inlist[MGAME_MELEE] > 0 && inlist[MGAME_BRAWL] > 0 && inlist[MGAME_SM4SH] > 0,
          "each copy kept in its own game's list (Ultimate %d, Melee %d, Brawl %d, Smash 4 %d)", (int)inlist[MGAME_ULTIMATE],
          (int)inlist[MGAME_MELEE], (int)inlist[MGAME_BRAWL], (int)inlist[MGAME_SM4SH]);
    CHECK(c->css_picks[css_find(c, MGAME_ULTIMATE, "w14_gw_flatzone")].list == MGAME_MELEE, "Melee's Flat Zone: Ultimate's copy, in Melee's list");
    printf("G: Ultimate alone: its own list %d, the copies of Melee's %d, Brawl's %d, Smash 4's %d\n", (int)inlist[MGAME_ULTIMATE],
           (int)inlist[MGAME_MELEE], (int)inlist[MGAME_BRAWL], (int)inlist[MGAME_SM4SH]);
    {   // an Ultimate stage draws from Ultimate's list alone (the copies in the other lists are for those games' stages)
        FsState fu;
        memset(&fu, 0, sizeof fu);
        fu.party.theme = PARTY_NONE;
        const s32 us = MATCH_MELEE_STAGES + MATCH_SM4SH_STAGES;
        bool own = party_stage_picks(&fu, c, us, false) == 61;
        for (s32 k = 0; k < 61 && own; k++) own = party_stage_pick(c, us, k) && party_stage_pick(c, us, k)->list == MGAME_ULTIMATE;
        CHECK(own, "Ultimate alone: an Ultimate stage's day picks are Ultimate's 61");
    }
    CHECK(css_find(c, MGAME_ULTIMATE, "w14_gw_flatzone") >= 0 && css_find(c, MGAME_ULTIMATE, "r09_1080_goldenforest") >= 0 &&
              css_find(c, MGAME_ULTIMATE, "a40_drm_chill_ver2") >= 0,
          "Melee's Flat Zone, Brawl's Golden Forest and Smash 4's Chill Ver. 2 resolve to Ultimate's copies");
    s32 kiss = 0;
    for (s32 i = 0; i < c->ncss_picks; i++) kiss += !strcmp(c->css_picks[i].id, "i09_gx_shotgunkiss");
    CHECK(kiss == 2, "Smash 4's Shotgun Kiss and Ultimate's own pick of it: once in each list (%d)", (int)kiss);
    CHECK(css_find(c, MGAME_ULTIMATE, "inis2_01") < 0 && css_find(c, MGAME_MELEE, "inis2_01") < 0, "a Melee pick Ultimate lacks is dropped");
    printf("G: Ultimate alone keeps %d of the %d picks\n", (int)c->ncss_picks, (int)sp->ncss);
    // every game here: each pick its own game's
    hand_content(c);
    c->games = 1u << MGAME_MELEE | 1u << MGAME_BRAWL | 1u << MGAME_SM4SH | 1u << MGAME_ULTIMATE;
    session_content_apply_picks(c, sp);
    CHECK(c->ncss_picks == sp->ncss && css_find(c, MGAME_MELEE, "flatzone") == 2 && css_find(c, MGAME_BRAWL, "A02") == 16,
          "every game here: every pick from its own game, in order (%d)", (int)c->ncss_picks);
    memset(inlist, 0, sizeof inlist);
    bool own_game = true;
    for (s32 i = 0; i < c->ncss_picks; i++) inlist[c->css_picks[i].list]++, own_game &= c->css_picks[i].list == c->css_picks[i].game;
    CHECK(own_game && inlist[MGAME_MELEE] == 16 && inlist[MGAME_BRAWL] == 64 && inlist[MGAME_SM4SH] == 53 && inlist[MGAME_ULTIMATE] == 61,
          "the per-game lists: 16 Melee, 64 Brawl, 53 Smash 4, 61 Ultimate, each its own game's");
    // Melee and Brawl only: Smash 4's Golden Forest plays Brawl's
    hand_content(c);
    c->games = 1u << MGAME_MELEE | 1u << MGAME_BRAWL;
    session_content_apply_picks(c, sp);
    CHECK(css_find(c, MGAME_BRAWL, "R09") >= 0 && css_find(c, MGAME_BRAWL, "I09") >= 0, "Melee and Brawl: Smash 4's and Ultimate's Golden Forest / Shotgun Kiss from Brawl");

    // the bytes: | 0x08, round trip, truncation refused, and the whole list fits the content round's chunks
    u8 *bytes = malloc(32768);
    size_t nb = picks_encode(sp, bytes, 32768);
    CHECK(nb && (bytes[0] & 0x08) && picks_decode(bytes, nb, rt) && rt->ncss == sp->ncss && !memcmp(rt->css, sp->css, sizeof sp->css),
          "the picks bytes carry the picked tracks (0x08; %u bytes)", (unsigned)nb);
    CHECK(!picks_decode(bytes, nb - 1, rt) && rt->ncss == 0, "a truncated css section is refused");
    printf("G: the player's picks are %u bytes (the content round carries %u)\n", (unsigned)nb, (unsigned)((480 - 1) * 24));
    CHECK(nb <= (480 - 1) * 24, "they fit NP_PICKS_CHUNKS (24) exchanges (%u bytes)", (unsigned)nb);
    size_t small = picks_encode(sp, bytes, 64);
    CHECK(small && !(bytes[0] & 0x08) && picks_decode(bytes, small, rt) && rt->ncss == 0, "too small: without the picked tracks");

    // the content table v27 carries them, each with its list
    hand_content(c);
    c->games = 1u << MGAME_ULTIMATE | 1u << MGAME_MELEE;
    session_content_apply_picks(c, sp);
    c->ncells = 1;
    for (s32 g = 0; g < MGAME_COUNT; g++) c->cells[0].entry[g] = -1;
    c->cells[0].fighter = -1;
    c->css_cols = 1;
    u8 *tb = malloc(SESSION_TABLE_MAX);
    size_t tn = session_content_table(c, tb, SESSION_TABLE_MAX);
    SessionContent *c2 = malloc(sizeof *c2);
    CHECK(session_content_from_table(c2, NULL, tb, tn, err, sizeof err) == 0, "table: %s", err);
    CHECK(c2->ncss_picks == c->ncss_picks && !memcmp(c2->css_picks, c->css_picks, sizeof c->css_picks[0] * (size_t)c->ncss_picks),
          "the table carries the picked tracks with their lists (%d)", (int)c2->ncss_picks);

    // the match's day draw (party_music_pick): a Melee and a Brawl stage, every game here
    hand_content(c);
    c->games = 1u << MGAME_MELEE | 1u << MGAME_BRAWL | 1u << MGAME_SM4SH | 1u << MGAME_ULTIMATE;
    const s32 mst = 0, bst = c->nstages;
    c->stages[c->nstages++] = (SessionStage){ .game = MGAME_BRAWL, .gkind = 0, .ok = true };
    c->stages[mst].ntracks = 2;   // (Melee's stage with two picked stage tracks, 88 / 12, as its Battlefield)
    snprintf(c->stages[mst].tracks[0], SESSION_TRACK_ID, "sp_zako");
    snprintf(c->stages[mst].tracks[1], SESSION_TRACK_ID, "hyaku");
    c->stages[mst].tw[0] = 880, c->stages[mst].tw[1] = 120;
    session_content_apply_picks(c, sp);
    c->nthemes = 3;
    memset(c->themes, 0, sizeof c->themes[0] * 3);
    c->themes[1].night_only = 1;
    c->themes[2].mode = THEME_MODE_PVE;
    for (s32 i = 0; i < 3; i++) c->themes[i].menu = c->themes[i].menu_alt = -1;
    c->themes[0].nplay = 2, c->themes[0].play[0] = 0, c->themes[0].play[1] = 1;   // (a night playlist: night keeps it)
    FsState fs, peer;
    memset(&fs, 0, sizeof fs);
    fs.party.theme = 0;
    fs.phase = SESSION_STAGE;
    const s32 stg[2] = { mst, bst }, want[2] = { 16, 64 };
    const u8 sg[2] = { MGAME_MELEE, MGAME_BRAWL };
    for (s32 w = 0; w < 2; w++) {
        u8 opt[PARTY_MAX_POOL];
        u32 ppm[PARTY_MAX_POOL];
        const s32 n = party_music_pool(&fs, c, stg[w], false, opt, ppm);
        CHECK(party_stage_picks(&fs, c, stg[w], false) == want[w] && n == want[w] + (w ? 1 : 2), "%s stage: its game's %d picks in the day pool (%d)",
              w ? "Brawl's" : "Melee's", (int)want[w], (int)n);
        s32 count[PARTY_MAX_POOL] = { 0 }, picks = 0, other = 0;
        bool alike = true, stage_game = true;
        const s32 draws = 40000;
        for (s32 v = 0; v < draws; v++) {
            fs.seed = 0x5EEDu + (u32)(v / 200) * 7919u, fs.match_count = (u32)(v % 200);
            const u8 tr = party_music_pick(&fs, c, stg[w]);
            peer = fs;
            alike &= party_music_pick(&peer, c, stg[w]) == tr;
            if (PARTY_TRACK_KIND(tr) == PARTY_TRACK_PICK) {
                picks++;
                const SessionCssTrack *pk = party_stage_pick(c, stg[w], PARTY_TRACK_INDEX(tr));
                stage_game &= pk && pk->list == sg[w] && pk->game == sg[w];
            }
            s32 k = 0;
            while (k < n && opt[k] != tr) k++;
            if (k < n) count[k]++;
            else other++;
        }
        double worst = 0.0;
        for (s32 k = 0; k < n; k++) {
            const double d = (double)count[k] / draws - ppm[k] / 1e6;
            worst = d < 0 ? (-d > worst ? -d : worst) : (d > worst ? d : worst);
        }
        const double share = (double)picks / draws;
        printf("G: %s stage by day: %d of %d draws a pick (%.2f %%), each candidate within %.3f %% of the pool (game %u + %u ppm, picks %u ppm each)\n",
               w ? "Brawl's" : "Melee's", (int)picks, (int)draws, share * 100.0, worst * 100.0, (unsigned)ppm[0], w ? 0u : (unsigned)ppm[1],
               (unsigned)ppm[n - 1]);
        CHECK(alike, "a peer with the same state draws the same");
        CHECK(stage_game, "every pick drawn is from the stage's game's list");
        CHECK(!other, "nothing outside the pool (%d)", (int)other);
        CHECK(share > 0.49 && share < 0.51, "the day coin: about half the draws a pick (%.4f)", share);
        CHECK(worst < 0.01, "every candidate within 1 %% of party_music_pool's chance (%.4f)", worst);
        CHECK(ppm[n - 1] == 500000u / (u32)want[w], "each pick 500000 / %d ppm (%u)", (int)want[w], (unsigned)ppm[n - 1]);
    }
    CHECK(party_stage_picks(&fs, c, MATCH_MELEE_STAGES, false) == 53 && party_stage_picks(&fs, c, MATCH_MELEE_STAGES + MATCH_SM4SH_STAGES, false) == 61,
          "a Smash 4 stage draws Smash 4's 53, an Ultimate one Ultimate's 61");
    // none at night (the playlist's side then), under a weird (night-only) theme, the Subspace Army, or with no picks for the game
    s32 bad = 0, night_play = 0;
    for (s32 v = 0; v < 2000; v++) {
        fs.seed = 77u, fs.match_count = (u32)v;
        fs.room.night = 1;
        fs.party.theme = 0;
        const u8 nt = party_music_pick(&fs, c, mst);
        bad += PARTY_TRACK_KIND(nt) == PARTY_TRACK_PICK, night_play += PARTY_TRACK_KIND(nt) == PARTY_TRACK_THEME;
        fs.party.theme = 1;
        bad += PARTY_TRACK_KIND(party_music_pick(&fs, c, mst)) == PARTY_TRACK_PICK;
        fs.room.night = 0;
        bad += PARTY_TRACK_KIND(party_music_pick(&fs, c, mst)) == PARTY_TRACK_PICK;   // (by day not offered: still its own rule)
        fs.party.theme = 2;
        bad += PARTY_TRACK_KIND(party_music_pick(&fs, c, mst)) == PARTY_TRACK_PICK;
    }
    CHECK(!bad && night_play > 900 && night_play < 1100, "no pick at night, under a weird theme or the Subspace Army (%d); the night's playlist half (%d)",
          (int)bad, (int)night_play);
    fs.party.theme = PARTY_NONE;
    CHECK(party_stage_picks(&fs, c, mst, false) == 16, "no theme: the picks still draw by day");
    {   // the popup offers the stage's game's picks after its own music, while they fit (by day or night)
        u8 opt[PARTY_MAX_OPTS];
        fs.party.theme = 0;
        fs.room.night = 1;
        const s32 n = party_track_options(&fs, c, mst, opt);
        CHECK(n == PARTY_MAX_OPTS && opt[n - 1] == (PARTY_TRACK_PICK | (PARTY_MAX_OPTS - 1 - 2 - 2)), "the popup: the menu-less playlist, Melee's two, then its picks (%d)",
              (int)n);
        char lab[64];
        fs.menus.stage = (s16)mst;
        party_option_label(&fs, c, PARTY_POPUP_TRACK, (u8)(PARTY_TRACK_PICK | 0), lab, sizeof lab);
        CHECK(!strcmp(lab, "MELEE: 1P QK"), "a pick's popup label (%s)", lab);
        fs.room.night = 0;
    }
    // the table's copy draws alike (a second peer's content)
    u8 *tb2 = malloc(SESSION_TABLE_MAX);
    c->ncells = 1;
    for (s32 g = 0; g < MGAME_COUNT; g++) c->cells[0].entry[g] = -1;
    c->cells[0].fighter = -1;
    c->css_cols = 1;
    const size_t tn2 = session_content_table(c, tb2, SESSION_TABLE_MAX);
    CHECK(session_content_from_table(c2, NULL, tb2, tn2, err, sizeof err) == 0, "table: %s", err);
    bool same = true;
    for (s32 v = 0; v < 4000 && same; v++) {
        fs.seed = 0xABCu + (u32)v * 31u, fs.match_count = (u32)v;
        same = party_music_pick(&fs, c, bst) == party_music_pick(&fs, c2, bst);
    }
    CHECK(same, "the content table's copy draws the same");
    free(tb2);
    c->ncss_picks = 0;
    fs.party.theme = 0;
    CHECK(party_stage_picks(&fs, c, mst, false) == 0, "no picks: none");
    // the music display's title on a machine without the inventory: the table's (theme_songlib_track through gamedata_track_title)
    CHECK(gamedata_load_track_equiv(SM_SOURCE_DIR "/data/music/track_equiv.toml", NULL), "gamedata loads the table");
    SongLib *sl = theme_songlib_load("/nonexistent_songs_dir", err, sizeof err);
    SessionSong sm;
    if (sl) theme_songlib_set_inventory(sl, "/nonexistent_inventory_dir");
    CHECK(sl && theme_songlib_track(sl, MGAME_ULTIMATE, "w32_mtr2_fourside", &sm) && !strcmp(sm.title, "FOURSIDE (MELEE)") &&
              !strcmp(sm.artist, "SUPER SMASH BROS. ULTIMATE"),
          "no inventory: the drawn track's title from the table (%s / %s)", sm.title, sm.artist);
    // every picked track and every stage's own picked one has a title from the table, none a raw code (the music display, its
    // card, the popup and smsong pool name them through theme_songlib_track: songs.toml, then this table, then the inventory)
    CHECK(picks_load(&s_p, SM_SOURCE_DIR "/data/picks.toml", err, sizeof err) == 0, "data/picks.toml: %s", err);
    s32 named = 0, raw = 0;
    for (s32 i = 0; sl && i < s_p.nsources; i++) {
        const PicksSource *src = &s_p.src[i];
        s32 g = -1;
        for (s32 k = 0; k < MGAME_COUNT; k++)
            if (!strcmp(kManifestGameKeys[k], src->key)) g = k;
        if (g < 0) continue;
        for (s32 k = 0; k < src->ntracks + src->nstages * PICKS_MAX_REFS; k++) {
            const char *id = NULL;
            if (k < src->ntracks) id = src->tracks[k];
            else {
                const PicksStage *ps = &src->stages[(k - src->ntracks) / PICKS_MAX_REFS];
                const s32 r = (k - src->ntracks) % PICKS_MAX_REFS;
                if (r < ps->ntracks) id = strchr(ps->tracks[r], ':') ? NULL : ps->tracks[r];
            }
            if (!id) continue;
            char tt[SONG_TEXT];
            const bool have = gamedata_track_title(g, id, tt, sizeof tt) && theme_songlib_track(sl, g, id, &sm);
            // (a code: "R03_ELECTRO", "A24_SMB_Chijyou_Chika", "a70_smm_title", or the id itself, "D05"; "Fourside" is a title)
            const bool code = !have || strchr(tt, '_') || !strcmp(tt, id);
            named += !code;
            if (code) raw++, printf("G: %s:%s shows as \"%s\"\n", src->key, id, sm.title);
        }
    }
    printf("G: %d picked and stage tracks named from the table, %d as a code\n", (int)named, (int)raw);
    CHECK(named > 190 && raw == 0, "no picked or stage track shows a raw code (%d named, %d codes)", (int)named, (int)raw);
    {   // the stage-track popup names a pick by the table's title
        SessionContent *pc = malloc(sizeof *pc);
        hand_content(pc);
        pc->games = 1u << MGAME_MELEE;
        session_content_apply_picks(pc, sp);
        FsState ps;
        memset(&ps, 0, sizeof ps);
        ps.party.theme = PARTY_NONE;
        char lab[64];
        party_option_label(&ps, pc, PARTY_POPUP_TRACK, (u8)(PARTY_TRACK_PICK | 0), lab, sizeof lab);
        CHECK(!strcmp(lab, "ALL-STAR REST AREA"), "the popup names Melee's first pick by its title (%s)", lab);
        free(pc);
    }
    theme_songlib_free(sl);
    gamedata_load_track_equiv("/nonexistent_equiv.toml", NULL);
    free(c2);
    free(tb);
    free(bytes);
    free(c);
    free(sp);
    free(rt);
}

int main(void)
{
    run_a();
    run_b();
    run_e();
    run_d();
    run_f();
    run_g();
    run_c();
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
