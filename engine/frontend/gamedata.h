// gamedata.h — opening each game's own data for the frontend (the SSB64 ROM, the Melee and Brawl
// discs, Smash 4's Cemu archive, Ultimate's data.arc).
//
// Match setup reads it (content, MatchAssets, models); the sim never does. A game's path comes from
// the caller (GameDataPaths, filled from the command line by gamedata_arg), else its environment
// variable ($SSB64_ROM, $MELEE_ISO, $BRAWL_ISO, $SM4SH_WUA, $ULT_ARC), else the game library's
// active source (library.h, once library_init ran). With none of them the game is absent: there is
// no compiled-in location (a player's app finds games only through what they add or name).
//
// Smash 4's input is a .wua (base game, the 1.1.7 update and the DLC) or a folder of extracted titles
// (sm4sh_disc.h). Ultimate's data.arc
// is the patched romfs's (13.0.2); its files come through the module's extraction cache under the import
// cache's root (<root>/ultimate/arc, filled by ultx on first use) and its ACMD from <root>/ultimate/acmd
// (`ultx acmd`, which the library's import runs: ultprep.h).
#pragma once
#include "manifest.h"
#include "sm_types.h"

// Per ManifestGame, the image the caller named (NULL: the environment, then the library).
typedef struct GameDataPaths { const char *path[MGAME_COUNT]; } GameDataPaths;

// The command-line flags that name images: --rom (SSB64), --iso or --melee-iso (Melee), --brawl-iso,
// --sm4sh-wua (Smash 4), --ult-arc (Ultimate).
// If argv[*i] is one of them (with its value), stores it, advances *i past the value and returns true.
bool gamedata_arg(GameDataPaths *p, int argc, char **argv, int *i);
#define GAMEDATA_USAGE "[--rom ROM] [--iso MELEE_ISO] [--brawl-iso BRAWL_ISO] [--sm4sh-wua WUA] [--ult-arc DATA_ARC]"
// Every game's bit (the default --games).
#define GAMEDATA_ALL_GAMES ((1u << MGAME_COUNT) - 1u)

// The path gamedata_open uses for a game (p may be NULL): the flag, else the environment variable, else
// the game library's active source for it (library.h, when the app loaded one), else NULL (absent).
const char *gamedata_path(const GameDataPaths *p, s32 game);
typedef enum GameDataOrigin { GAMEDATA_FROM_FLAG, GAMEDATA_FROM_ENV, GAMEDATA_FROM_LIBRARY, GAMEDATA_FROM_NONE } GameDataOrigin;
GameDataOrigin gamedata_origin(const GameDataPaths *p, s32 game);
// Open the data of each game in `want` (bits of ManifestGame). Returns the bits of those that
// opened; each one that didn't is reported on stderr.
u32 gamedata_open(const GameDataPaths *p, u32 want);
void gamedata_close(void);
// Open one game from `path` (gamedata_open's step; the library's import runs it on an importer thread with
// the game's lock held). 0, or 1 with err. A game already open from another path isn't reopened (1).
// Ultimate is never opened without its preparation for this very data.arc (ultprep.h: the label lists that name its fighters,
// the move scripts): whoever opens it (the start-up path, a tool, the library's import) runs what's missing first.
int gamedata_open_game(s32 game, const char *path, char *err, size_t errlen);
bool gamedata_is_open(s32 game);
const char *gamedata_open_path(s32 game);   // NULL when not open

// The local content (FRONTEND §3.8 "Game library"): each open game's part (session_content_part_load),
// built where its data is safe to read (an importer thread with the game's lock, or at start-up) and
//published on the main thread. The session content is their
// assembly (gamedata_content), or, in netplay, what every peer's parts agree on (netplay.h).
struct SessionContent;
struct SessionContent *gamedata_build_part(s32 game, const Manifest *m);   // heap; NULL if not open
void gamedata_publish_part(s32 game, struct SessionContent *part);       // takes ownership
const struct SessionContent *gamedata_part(s32 game);
// Why the game's last part left the game out (a short line: "another version of the game") and what to do about it, "" when it
// didn't or nothing said. Set by session_content_part_load's game loaders (gamedata_left_out), read by the library's card.
const char *gamedata_left_out_why(s32 game);
const char *gamedata_left_out_hint(s32 game);
void gamedata_left_out(s32 game, const char *why, const char *hint);
void gamedata_parts(const struct SessionContent *parts[MGAME_COUNT]);   // (the games the mask keeps)
// The games a content is assembled from (a theme's `games`; ManifestGame bits, 0: all). Every assembly (a local session's, a netplay
// host's room, the library's rebuilds) goes through gamedata_parts, so it holds for them all; a joining peer offers all its games and
// the room's content is the intersection, so the host's mask rules.
void gamedata_set_game_mask(u32 games);
u32 gamedata_game_mask(void);
// Build and publish the parts of the open games in `games` now (start-up). Returns those with a usable one.
u32 gamedata_build_parts(const Manifest *m, u32 games);
// Every published part assembled (session_content_assemble without a filter), with this machine's UI themes
// (gamedata_set_themes; research/ui/party_flow.md). 0, or -1 with err.
int gamedata_content(struct SessionContent *c, const Manifest *m, u32 flags, char *err, size_t errlen);
// This machine's UI themes (theme.h's theme_lib_set: what its folders hold; copied), which gamedata_content
// attaches and netplay offers (NULL: none). `first` in it is the theme a local session starts on.
struct SessionThemeSet;
void gamedata_set_themes(const struct SessionThemeSet *set);
const struct SessionThemeSet *gamedata_themes(void);
// This machine's stage and track picks (data/picks.toml, picks.h; copied; NULL: none, every stage offered),
// which gamedata_content applies and a netplay host offers its room. gamedata_resolve_picks: them resolved
// against a content (logs the picks it leaves out), false with none.
struct Picks;
struct SessionPicks;
void gamedata_set_picks(const struct Picks *p);
const struct Picks *gamedata_picks(void);
bool gamedata_resolve_picks(const struct SessionContent *c, struct SessionPicks *out);
// The song library (theme.h: the user's songs.toml, and the inventory's titles) the picked tracks' metadata
// comes from when they are resolved (kept by pointer; NULL: none, the popup shows their ids).
struct SongLib;
void gamedata_set_songs(struct SongLib *lib);
// Load the picks: `path`, else <data_dir>/picks.toml when it exists (none: every stage). A file that doesn't
// parse is logged and ignored. False only when an explicit path fails.
bool gamedata_load_picks(const char *path, const char *data_dir);
// The game songs' odds (data/music/game_songs.toml, picks.h GameSongs; FRONTEND §3.12 "Music (2026-12-23)"), applied as the
// picks resolve: `path`, else <data_dir>/music/game_songs.toml when it exists (none: the defaults). gamedata_load_picks loads them too
// (beside the picks). False only when an explicit path fails.
bool gamedata_load_game_songs(const char *path, const char *data_dir);
// The same song in several games, and the music's titles (data/music/track_equiv.toml, picks.h TrackEquiv; FRONTEND §3.12 "Picked
// tracks by day", "Song metadata"): the picks take their copies from it as they resolve, and gamedata_track_title names a track. `path`, else <data_dir>/music/track_equiv.toml when
// it exists (none: no copies). gamedata_load_picks loads it too. False only when an explicit path fails.
struct TrackEquiv;
bool gamedata_load_track_equiv(const char *path, const char *data_dir);
const struct TrackEquiv *gamedata_track_equiv(void);
// A game track's title from that table (the music display's fallback when songs.toml and the inventory have none). False: none.
bool gamedata_track_title(s32 game, const char *id, char *out, size_t n);
// The stage select's stage list (data/stage_select.toml, picks.h StageList; copied; NULL: none, no stacks), resolved with the picks
// (gamedata_resolve_picks) so it rides the host's picks. Load: `path`, else <data_dir>/stage_select.toml when it exists. A file
// that doesn't parse is logged and ignored. False only when an explicit path fails.
struct StageList;
void gamedata_set_stage_list(const struct StageList *l);
const struct StageList *gamedata_stage_list(void);
bool gamedata_load_stage_list(const char *path, const char *data_dir);
// "ssb64,melee,brawl,sm4sh,ultimate" -> game bits (0 on an unknown name).
u32 gamedata_parse_games(const char *list);
// One game's name -> ManifestGame, -1 if it isn't exactly one known game.
s32 gamedata_parse_game(const char *name);
