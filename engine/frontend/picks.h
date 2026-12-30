// picks.h — the user's stage and track picks (data/picks.toml; FRONTEND §3.16, the format in
// tools/inventory/page/README.md "picks.toml, version 1"), and the stage list they give a content.
//
// The file: a strict TOML subset (comments, [table] / [table.sub] headers, key = string, integer or array of
// strings, arrays across lines). `version = 1`, then one table per source ("ssb64", "melee", ..., the packs):
//   stages = [ids]                the stages the stage select offers, in this order
//   tracks = [ids]                tracks picked on their own: by day a match on the game's stages may play one (picks_set_css below)
//   [<source>.stage_tracks]       id = [track refs]: the stage's own tracks in its stage-track popup; a ref is a
//                                 bare track id of the same source or "<source>:<id>"
// A source the engine doesn't have is ignored with a warning. A stage
// with tracks but missing from `stages` is treated as picked (after the listed ones), with a warning: the
// user picked its music, so they want it offered.
//
// The stage list (picks_resolve, session_content_apply_picks): per game the file names, its picked stages
// that the content has and loads, in file order; a pick the engine can't play yet is left out with a log
// line. A game not in the file (or whose picks all fail to play) keeps every stage it has. Ids are the
// inventory's: the game's own internal names (picks_stage_id gives a content stage's).
//
// Netplay (netplay.h): the host's resolved picks (SessionPicks, as picks_encode's bytes) govern the room:
// every peer applies them to the content it agreed on, so the stage list rides the content table.
#pragma once
#include "fsession.h"

#define PICKS_ID_MAX 64
#define PICKS_MAX_SOURCES 16
#define PICKS_MAX_STAGES 64
#define PICKS_MAX_REFS 8
#define PICKS_MAX_TRACKS 128                     // a source's `tracks`

typedef struct PicksStage {
    char id[PICKS_ID_MAX];
    bool listed;                                 // in `stages` (false: only in stage_tracks)
    s32 ntracks;
    char tracks[PICKS_MAX_REFS][PICKS_ID_MAX];   // as written (a bare id or "<source>:<id>")
} PicksStage;

typedef struct PicksSource {
    char key[16];
    s32 nstages;
    PicksStage stages[PICKS_MAX_STAGES];         // `stages` order, then stage_tracks-only ones
    s32 ntracks;                                 // `tracks`, in the file's order (one listed twice: once)
    char tracks[PICKS_MAX_TRACKS][PICKS_ID_MAX];
} PicksSource;

typedef struct Picks {
    s32 version;
    s32 nsources;
    PicksSource src[PICKS_MAX_SOURCES];
} Picks;

// Parse a picks.toml text (warnings to stderr). 0, or -1 with err (a syntax error at its line, a version
// other than 1).
int picks_parse(Picks *p, const char *text, size_t len, char *err, size_t errlen);
// Read and parse a file. 0, or -1 with err (missing, unreadable, malformed).
int picks_load(Picks *p, const char *path, char *err, size_t errlen);
const PicksSource *picks_source(const Picks *p, const char *key);

// A content stage's pick id (the inventory's id for it): SSB64 nGRKind<Name>'s Name ("Pupupu"), Melee's
// stage name, Brawl's disc name up to its first '_' ("VILLAGE_00_en" -> "VILLAGE"), Smash 4's
// folder (an Omega form "end/Gw3" -> "Gw3"), Ultimate's ui_stage_db name ("end", "battle_field").
// False if the stage has none.
bool picks_stage_id(s32 game, s32 gkind, char *out, size_t n);

// --- the same song in several games (data/music/track_equiv.toml; FRONTEND §3.12 "Picked tracks by day") -------------------------
// Written by tools/inventory/track_equiv.py from the inventory's records (its rules: the tracks' titles, codes and loop lengths), so
// a player's machine needs no inventory. The same TOML subset:
//   version = 1
//   [[song]]
//   tracks = ["melee:flatzone", "brawl:W14", "sm4sh:W14_GW_FlatZone", "ultimate:w14_gw_flatzone"]   "<game>:<id>", one per game
//   titles = ["Flat Zone", "Flat Zone (Melee)", "Flat Zone", "Flat Zone"]                            each one's title (optional)
// A song with one track only gives that track its title. A track in two songs, or two tracks of one game in a song: the later
// one is left out, with a warning.
#define TRACKEQUIV_MAX 1024
typedef struct TrackEquivSong {
    u8 n;
    u8 game[MGAME_COUNT];                  // ManifestGame, in the file's order
    char id[MGAME_COUNT][SESSION_TRACK_ID];
    char title[MGAME_COUNT][SONG_TEXT];    // "" none
} TrackEquivSong;
typedef struct TrackEquiv {
    s32 n;
    TrackEquivSong s[TRACKEQUIV_MAX];
} TrackEquiv;
int trackequiv_parse(TrackEquiv *t, const char *text, size_t len, char *err, size_t errlen);
int trackequiv_load(TrackEquiv *t, const char *path, char *err, size_t errlen);   // a missing file: -1 with err "...: can't open"
// The song a game's track is in (ids compared exactly), and its place in it; NULL none.
const TrackEquivSong *trackequiv_find(const TrackEquiv *t, s32 game, const char *id, s32 *at);
// That track's title from the table (false: none).
bool trackequiv_title(const TrackEquiv *t, s32 game, const char *id, char *out, size_t n);

// A select-screen pick: the copies of its song (SessionCssTrack: a game and its track id), the pick's own first.
typedef struct SessionCssPick {
    u8 n;
    SessionCssTrack t[MGAME_COUNT];
} SessionCssPick;

// The resolved picks: per game, the stages a content's list keeps, in order, each with its own tracks.
#define SESSION_PICKS_MAX 64
typedef struct SessionPickStage {
    s32 gkind;
    u8 ntracks;
    char tracks[SESSION_STAGE_TRACKS][SESSION_TRACK_ID];   // track ids of the stage's game
    SessionSong meta[SESSION_STAGE_TRACKS];                // each one's title, artist and art flag (picks_set_meta)
    u16 tw[SESSION_STAGE_TRACKS];                          // each track's share of the game music (SessionStage.tw; picks_set_music)
} SessionPickStage;
typedef struct SessionPicks {
    u32 games;                                           // bit per game whose list the picks give
    s32 n[MGAME_COUNT];
    SessionPickStage st[MGAME_COUNT][SESSION_PICKS_MAX];
    // the stage select's stacks (the stage list below, stagelist_resolve): per stack its stages in the file's order, at most one per
    // game, by (game, gkind)
    s32 nstacks;
    u8 stack_n[SESSION_MAX_STACKS];
    u8 stack_game[SESSION_MAX_STACKS][MGAME_COUNT];
    s16 stack_gkind[SESSION_MAX_STACKS][MGAME_COUNT];
    // the games' picked tracks (picks_set_css): every source's `tracks`, in file order (melee, brawl, ..., as the file lists
    // them), each with the games' copies of the same song (track_equiv.toml): the pick first, then the others newest game first.
    // A content keeps per pick the first copy whose game it has (session_content_apply_picks: SessionContent.css_picks).
    s32 ncss;
    SessionCssPick css[SESSION_CSS_PICKS];
} SessionPicks;

// Resolve a file against a content (its stages: what this machine has and loads); logs each pick left out.
void picks_resolve(const Picks *p, const SessionContent *c, SessionPicks *out);
// The games' picked tracks into out->css (the rest of out untouched): every game source's `tracks` with their copies from
// `te` (NULL: none, each pick only its own game's). Not against a content: every peer keeps what its agreed content has.
void picks_set_css(SessionPicks *out, const Picks *p, const TrackEquiv *te);
// --- the stage select's stage list (data/stage_select.toml; FRONTEND §3.12 "The stacks", research/ui/stage_select.md) ---------------
// The tiles of the stage select in screen order, each a "stack": the same stage in several games. The file, in the same TOML subset:
//   version = 1
//   [[stack]]
//   stages = ["melee:battle", "brawl:BATTLEFIELD", "sm4sh:BattleField_f", "ultimate:battle_field"]
// A key is "<game>:<id>" (the game's kManifestGameKeys name; the id as picks_stage_id gives it, or the stage's label, case and
// punctuation ignored). Order matters: for now a stack picks the first of its stages the match can be played on. A key whose game
// the content lacks, or whose stage it doesn't play, is left out; a stack with none left is not shown. The list keeps the stages
// it names in the content even where picks.toml leaves them out (session_content_apply_picks).
#define STAGELIST_KEYS 8
typedef struct StageListStack {
    s32 nkeys;
    char keys[STAGELIST_KEYS][PICKS_ID_MAX];
} StageListStack;
typedef struct StageList {
    s32 n;
    StageListStack s[SESSION_MAX_STACKS];
} StageList;
int stagelist_parse(StageList *l, const char *text, size_t len, char *err, size_t errlen);
int stagelist_load(StageList *l, const char *path, char *err, size_t errlen);
// A stage render's file (the stage select's tiles: FRONTEND §3.12 "Stage renders"; baked by tools/ui/stagebake.py from the user's
// files): "<cache root>/stage_render/<game key>/<id>.png", the id picks_stage_id's in lower-case letters and digits ("battle_field"
// -> "battlefield"). False without a cache root or an id.
bool stage_render_path(s32 game, s32 gkind, char *out, size_t n);
// Resolve the list against a content (what this machine has and plays) into p's stacks (the rest of p untouched); logs what's left
// out. NULL: no stacks.
void stagelist_resolve(const StageList *l, const SessionContent *c, SessionPicks *p);

// Apply resolved picks to an assembled content (before session_content_attach_themes: the featured stages
// resolve against the result): each governed game's stages become its picks that c has and loads, in order,
// with their tracks; its default stage is kept if picked, else its first pick. A governed game none of whose
// picks c loads keeps all its stages. And the games' picked tracks (SessionContent.css_picks): per pick its first copy
// whose game c has, once each; a pick no game of c has is left out. NULL or empty: nothing changes. Deterministic in (c, p).
void session_content_apply_picks(SessionContent *c, const SessionPicks *p);
// The tracks' metadata (FRONTEND §3.12 "Song metadata"): each picked track's title, artist and art flag from a
// song library (theme.h: songs.toml's [track] entries, the inventory's titles, the game's name). The host's
// travel with the picks, so every peer shows the host's text.
struct SongLib;
void picks_set_meta(SessionPicks *p, struct SongLib *lib);
// --- the game songs' odds (data/music/game_songs.toml; FRONTEND §3.12 "Music (2026-12-23)") ---------------------------------------
// The game songs' odds (data/music/game_songs.toml; FRONTEND §3.12 "Music (2026-12-23)"): the same TOML subset plus one-line
// inline tables of numbers and booleans:
//   version = 1
//   [melee.battle]                         a stage: "<game>.<stage id>" (picks_stage_id's, as picks.toml names it)
//   sp_zako = { odds = 88 }                a picked track (picks.toml stage_tracks): the game's own odds, relative to the stage's
//   hyaku = { odds = 12 }                  other picked tracks
// `weight`, `day` and `night` in a table and a "*" key (the game's own pick) are the music pool's of 2026-12-22: read (their values
// checked) and ignored. Ids and numbers only: no game data. A stage or track the file doesn't name: equal shares.
#define GAMESONGS_MAX 512
typedef struct GameSong {
    u8 game;                       // ManifestGame
    char stage[PICKS_ID_MAX];
    char track[SESSION_TRACK_ID];  // "*": the game's own pick (ignored)
    bool has_odds;
    u32 odds;                      // the game's own odds (relative)
    s32 line;
} GameSong;
typedef struct GameSongs {
    s32 n;
    GameSong s[GAMESONGS_MAX];
} GameSongs;
int gamesongs_parse(GameSongs *gs, const char *text, size_t len, char *err, size_t errlen);
int gamesongs_load(GameSongs *gs, const char *path, char *err, size_t errlen);   // a missing file: -1 with err "...: can't open"
// Each picked stage's track shares from the file's odds (NULL: none, equal shares): a stage whose picked tracks all have odds gets
// MUSIC_W_ONE * odds / total each (rounded down), any other 0s (equal shares: party_music_pick).
void picks_set_music(SessionPicks *p, const GameSongs *gs);

// The resolved picks as bytes (netplay): u8 version 2 (| 0x10 when the stacks follow the games: u8 nstacks, per stack u8 n, then n x
// (u8 game, u16 gkind)); | 0x40 when the game music's shares follow everything: per game in the bits, per stage ntracks x u16;
// | 0x08 when the games' picked tracks follow those: u16 ncss, per pick u8 n, then n x (u8 game, u8 length, bytes);
// 0x20, the 2026-12-22 pool's layout, is refused), u8 game bits; per game in them u8 n, then per stage
// u16 gkind, u8 ntracks, each track (u8 length, bytes, then its title and artist as (u8 length, bytes) and s8
// art). When that doesn't fit `cap`, version 1 without the metadata; then without the picked tracks. Returns the length
// (0 when even that doesn't fit).
size_t picks_encode(const SessionPicks *p, u8 *out, size_t cap);
// The reverse; false on malformed bytes (out is then empty). An empty input decodes as no picks.
bool picks_decode(const u8 *b, size_t n, SessionPicks *out);
