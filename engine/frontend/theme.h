// theme.h — UI themes on disk (research/ui/party_flow.md; the format: data/themes/README.md).
//
// A theme is a folder with a theme.toml (a TOML subset, like data/fighters.toml) and the images and sound
// files it names. Themes are presentation only: nothing here reaches the sim. The synced flow sees what
// SessionTheme carries (fsession.h: the featured stages, the songs and clips to choose from, labels),
// which this file produces (theme_lib_set) and the content table carries to every peer and spectator.
//
// Where. Every subfolder of each directory scanned: the user's content folder (theme_user_dir: the setting
// `themes_dir`, else $SM_THEMES_DIR, else a shipped package's own content/ beside its data/ (tools/ship/ship.sh), else
// "<import cache root>/themes": sm_cache.h's default
// root on macOS, %LOCALAPPDATA%\smashengine\cache\themes on Windows), the samples shipped in data/themes
// (sm_data_dir: generated tones and procedural backgrounds only) and, when the night pack is there (sm_path.h), its night-only themes
// in data_night/themes. The user's files are only ever read.
//
// Identity. A theme's id is its theme.toml's hash (sm_hash64 of the bytes): two machines have "the same
// theme" when their definitions are byte-identical. Its files are named by index in the definition's
// order (every path once), each with its content hash; netplay agrees on the files every peer has with
// matching hashes (netplay.h), so the room never plays a clip someone lacks.
//
// The definition (keys; unknown ones are errors, so a typo fails loudly; `victory`, the removed victory-song pool,
// is read and ignored so older themes still load):
//   name = "Sine Party"                     the display name
//   background = "rainbow"                  a preset (kThemeBgNames), an image file ("bg.png") or a video
//                                           ("bg.mp4": looped, muted; the grid's waves read its brightness)
//   random_art = "rand.mp4"                 the character select's Random button shows it on its right (cropped to
//                                           fit): an image (.png, .jpg) or a video (looped, muted; its [fallbacks]
//                                           still where it can't play); none: a drawn "?" pattern
//   requires = ["brawl"]                    offered only in a room whose content has every one of these games (a
//                                           background drawn from one game's files); the room's games are not narrowed
//   menu_music = "menu.ogg"                 played on the menus (and kept in a match when chosen); a video's
//                                           sound plays
//   menu_music = "shell"                    no song of its own: the shell's song (data/menu_music.txt) plays on, uninterrupted, through the
//                                           room's character and stage selects (app/audio.c menu_music); a match plays its stage's music
//   menu_track = "melee:menu01"             a game's own track, "<game>:<track id>" (the stage and music
//                                           inventory's id, as data/picks.toml names it), played on the character
//                                           and stage selects from the user's files by that game's sound (app/audio.c);
//                                           menu_music wins when both are given. Local presentation: nothing synced
//   [[featured]]                            up to 8, in order
//   stage = "ssb64:dreamland"               <game>:<stage>: the stage's name as the stage select
//                                           shows it, lower case, letters and digits only, or its id
//   tracks = [...]                          read and ignored since 2026-12-22 (it gave the stage the theme's own tracks): a stage's
//                                           music is the game's and the night playlist's under every theme (FRONTEND §3.12
//                                           "Music (2026-12-23)")
//   [sounds]                                sound replacement (themesnd.h): key = "file"
//   hit = "airhorn.wav"                     a category (hit, voice, step, sfx, all) or "<game>:<id>"
//   [fallbacks]                             what plays instead of a video when it can't (a build without video,
//   "win2.mp4" = ["win2.png", "win2.ogg"]   a peer's video the setting blocks or still arriving, a decode
//                                           error): a still image and/or an audio file, either may be left out
//   [[costume]]                             a costume rule (up to 8; the last one taking a region wins): the
//   targets = ["skin", "body"]              fighters' texture regions recoloured (FRONTEND §3.18, skinlabel.h):
//   color = "#2f6bff"                       tags of data/skins/labels.toml, a group ("skin", "clothing") or
//   mode = "force"                          "group.*" or "group.part"; "skin" also takes the body of a species
//   keep_shading = true                     without skin; exclude = [...] the same; mode natural (within what
//   exclude = ["mark.*"]                    the official costumes do), bold (to their and the mods' extremes)
//                                           or force; keep_shading (default true) keeps each pixel's lightness
//   [[props]]  kind = "suit" (set = ...),      on every fighter in a match (app/suitdraw.h); the other keys
//              kind = "sunglasses" / "glasses"  are kept as written (style = "shades" / "round")
//   night_only = true                       a weird theme: offered only while the room is at night (SessionTheme.night_only)
//   stage = "melee:last"                    a weird theme's set stage: the room skips the stage select and goes straight
//   stage_alt = ["ultimate:end", ..]        there; a room without that stage takes the first alternative it has (up to 7;
//                                           none: the stage select as usual). Keys as [[featured]] names stages
//   music = ["song:some_song"]              the set stage's music: one of these (up to 8, drawn per match; none here: the
//                                           stage's own music); "menu": the theme's menu song goes on into the match
//                                           (the one drawn for the select screen's visit, from menu_music / menu_alt)
//   menu_alt = "second.ogg"                 a second menu song, drawn menu_alt_chance (0..1, default 0.5) of the visits to
//   menu_alt_chance = 0.2                   the select screen (one draw per visit from the room's synced state; the same
//                                           song through LOADING and the match; a player without one file: the room plays the other)
//   ko_cinematic = "mlg"                    the final blow plays this cinematic (ui/mlgcine.h; synced: it paces the match)
//   victory_screen = "dance"                the theme's own night victory screen in place of the night variations (app/weeb_victor.h: the winner
//                                           dancing their taunt's opening in a ping-pong loop before a wall). Local presentation, nothing synced
//   victory_song = "song:capirinha"         the song that screen plays, looping (a library song; not one of the theme's files)
//   victory_bpm = 85.5                      the song's tempo (one forward pass of the dance a beat or two), measured once with the engine's
//   victory_beat = 0.07                     beat tracker (rhythm_beats.h), and its first beat in seconds
//   victory_pass = 0.5                      beats a forward pass of the dance takes (0.25 .. 4; default: a beat or two, whichever suits the motion)
//   sound_pack = "pack.toml"                clips layered over the games' own sounds, and the cinematic's and victory
//                                           screen's music (data/themes/README.md "Sound packs"): local presentation, the
//                                           pack and its clips aren't among the theme's agreed files
//   cell_window = "ultimate_flame"            a game backdrop (the names `background` takes, no look) shown through the select screen's cells
//                                             over `background`: each hexagon is a window onto it, cut tight to its outline (cssview.c draw_windows;
//                                             the CSS only, SDL_GPU; local presentation, nothing synced)
//   css_disco = true                        the select screen's disco box: one player box at a time, a random one, gets a turning rainbow
//                                             behind its fighter for a few seconds, then another (cssview.c draw_disco; local presentation)
//   narrator = "Daniel"                     a voice folder (data_night/victory/voice/<voice>/, app/narrator.h): its clips replace the games'
//                                           announcers in a match and speak the victory screen's lines. Local presentation, never
//                                           synced, not among the agreed files; a machine without the clips keeps the announcers
//   unlisted = true                         in no theme list: only --theme names it (the special events' themes, and the
//                                           shipped themes kept out of the release's list: data/themes/README.md)
//   group = "default"                       where the theme lists put it (research/ui/ship_plan.md "Themes"): "default" (the
//                                           default themes), "weird" or "special" (special game modes); none: the user's
//                                           own, listed after the default themes. theme_lib_set orders by group, then order
//   order = 3                               its place in its group (0..999, default 500), then by name
//   game_mode = "rhythm"                    the Rhythm Game (app/rhgame.h): a song select replaces the stage select, the match plays the song
//   placeholder = true                      planned but not made yet: listed as unfinished (COMING SOON), out of the shuffle
//   description = "Coming soon: ..."        a line about the theme (UTF-8, up to 95 bytes; the theme list shows it)
//   [stage_mod]                             what a weird theme does to the stage's look (presentation only; app/stagemod.h):
//   tint = "#3a2a5a"   tint_amount = 0.3    a colour laid over the match scene and how much of it (0..1),
//   light = 0.6        vignette = 0.5       the scene's brightness (1 as it is) and its darkened edges (0..1),
//   hide = ["stage"]                        parts left out ("stage": the stage and its background, the fighters alone)
//   silhouette = true                       the stage as a flat dark silhouette with a bright rim (from its collision), the theme's background behind
//   rim = "#8dff2e"                         the silhouette's rim and glow colour (default a cold white-blue)
//   sfx_pitch = 0.8                         the games' sounds on the set stage played at this rate (0.5..2: lower and slower below 1),
//                                           the music, the narrator and the menus' sounds left as they are (app_audio_set_game_pitch)
//   [chaos]                                 a hectic, edited look in the match (presentation only; app/mlgchaos.h), each 0..2 (1 the default
//   shake = 1   hue = 1   blasts = 1        when the table is there, 0 off): a hand-held camera kicked by hits, the hit fighter's colours cycling
//                                           through the rainbow, and the attacker's game's big explosions behind every hit
//   songs = [...]                           read and ignored since 2026-12-22 (it made library songs this theme's own on their
//                                           stages): a match's library songs are the night playlist's (playlist.toml) under every
//                                           theme (theme_lib_scan). A weird theme's set stage plays its `music` instead
//   [[song]]                                a song's metadata (up to 32; FRONTEND §3.12 "Song metadata"):
//   file = "menu.ogg"                       one of the theme's files, or "song:<id>" (fields given here win
//   title = "Gourmet Race"                  over the library's); title and artist/source are UTF-8, shown
//   artist = "Hideki Sakamoto - Kirby Air Ride"   upper case in the UI font (theme_song_text)
//   art = "art/gourmet.png"                 its album art (PNG or JPEG), shown by the popup
//   stages, weight, day, night              read and ignored since 2026-12-22: where a song plays and its share of the pool are
//                                           songs.toml's alone (the same under every theme)
//   start = 83.5                            where it starts playing, seconds into the file (the player seeks
//                                           there: nothing is cut; without an end a loop comes back to the file's
//                                           beginning; a start past the end plays from the beginning)
//   end = 182.5                             where it stops, seconds into the file (> start, within the file): the
//                                           player fades it out over its last half second there, or, where the
//                                           song loops, comes back to `start` (a short fade across the seam);
//                                           it never plays past it. Nothing is cut from the file
// Song library refs: anywhere a sound file is named (menu_music, music, [[song]] file),
// "song:<id>" names a song of the content folder's library (theme_songlib_*): songs.toml in the first folder
// theme_lib_scan scans (the user content folder), for every theme it loads, the samples' too; theme_load alone
// uses the folder that holds the theme's folder. Its file, title, artist, art and stages. Its art becomes one of the theme's files
// ("song:<id>:art"), after the definition's own. The theme's id then covers the library entries it uses, so two
// peers have "the same theme" only when those agree too.
// Audio: WAV, OGG (Vorbis) and MP3 (au_clip.h decodes them); images: PNG or JPEG (the CSS agent's); video: MP4,
// M4V, MOV, WebM and MKV (app/video.h: H.264, HEVC, VP8, VP9, AV1 with AAC, MP3, Opus, Vorbis, FLAC or PCM).
#pragma once
#include "credits.h"
#include "fsession.h"

#define THEME_MAX_LIB 64   // (the library: the shipped themes, hidden ones too, and the player's own; a folder past it is skipped with a note. 32 once dropped the alphabetically last ones: ultimate, weeb_trash)
#define THEME_MAX_SOUNDS 32
#define THEME_MAX_KV 16
#define THEME_MAX_PROPS 8
#define THEME_PATH_MAX 128
#define THEME_MAX_FALLBACKS 16
#define THEME_MAX_COSTUME 8
#define THEME_COSTUME_TAGS 12

// What a file is, by its extension.
typedef enum ThemeFileKind { THEME_FILE_OTHER, THEME_FILE_AUDIO, THEME_FILE_IMAGE, THEME_FILE_VIDEO } ThemeFileKind;
ThemeFileKind theme_file_kind(const char *path);
// "game:<game>:<track>" (menu_music, tracks, [[song]] file): a game's own track read from the user's files of that game
// when it plays (app/gamesong.h; the track id as the stage-track popup's picks name it: Melee's hps name, Brawl's BRSTM
// stem, Smash 4's snd_bgm_ bank id). Audio; no file in the theme's folder, so its content hash is the reference's own
// (every peer agrees; a room without the game plays nothing for it: pair it with requires). Its game and track.
bool theme_game_ref(const char *path, s32 *game, char *song, size_t n);

typedef struct ThemeKV { char key[32]; char value[96]; } ThemeKV;
typedef struct ThemeFeatured { char stage[48]; } ThemeFeatured;   // (its `tracks` are ignored since 2026-12-22)
typedef struct ThemeProp { s32 n; ThemeKV kv[THEME_MAX_KV]; } ThemeProp;
// A [[costume]] rule as written (models.c turns it into an SkRule; presentation only).
typedef struct ThemeCostume {
    s32 ntargets, nexclude;
    char targets[THEME_COSTUME_TAGS][24];
    char exclude[THEME_COSTUME_TAGS][24];
    char color[8];                     // "#rrggbb"
    char mode[8];                      // natural (default), bold, force
    bool keep_shading;                 // default true
} ThemeCostume;

// A definition's songs: its [[song]] blocks (THEME_MAX_SONGS at most) and the library's songs it names, the night playlist's among
// them (theme_lib_scan offers those to every theme): room for both, so a theme's own blocks never crowd a playlist song out. The
// synced view (SessionTheme) keeps THEME_MAX_SONGS with metadata and THEME_MAX_PLAYLIST playlist songs.
#define THEME_MAX_META (THEME_MAX_SONGS * 2)
#define THEME_SONG_STAGES 8
#define THEME_SONG_STR 64
// A song's metadata: a [[song]] block, or a library song the definition names (theme_load).
typedef struct ThemeSong {
    s32 file;                          // the song's file index
    char title[THEME_SONG_STR];        // as written (UTF-8); empty: none
    char artist[THEME_SONG_STR];
    s32 art;                           // its art's file index, -1 none
    bool lib;                          // filled from the library
    bool has_start;                    // `start` given (a [[song]] block's overrides its library song's)
    f32 start;                         // where it starts playing, in seconds (the player seeks there; 0 the beginning)
    bool has_end;                      // `end` given (likewise)
    f32 end;                           // where it stops, in seconds (> start): a short fade out, or a loop back to start
    u16 end_line;                      // the `end` line (a [[song]] block's own; smsong parse reports an end past the file there)
} ThemeSong;

// A weird theme's [stage_mod] (presentation only: app/stagemod.h draws it; nothing synced reads it).
enum { THEME_HIDE_STAGE = 1u << 0 };
enum { THEME_VICTORY_DEFAULT, THEME_VICTORY_DANCE };   // ThemeDef.victory_screen
typedef struct ThemeStageMod {
    bool on;                           // the table is there
    u8 tint[3];                        // tint = "#rrggbb"
    f32 tint_amount;                   // 0..1 (default 0: no tint)
    f32 light;                         // 0..1.5, the scene's brightness (default 1)
    f32 vignette;                      // 0..1, the edges darkened (default 0)
    u32 hide;                          // THEME_HIDE_*
    bool silhouette;                   // the stage drawn as a flat dark silhouette with a bright rim on its upper edges (app/stagemod.h)
    f32 glass;                         // glass = 0..1: how much of the background shows through the silhouette (default 0: solid)
    bool has_rim;                      // rim = "#rrggbb" given: the silhouette's rim and glow colour (default a cold white-blue)
    u8 rim[3];
    f32 sfx_pitch;                     // sfx_pitch = 0.5..2: the games' sounds' pitch on the set stage, not the music (app_audio_set_game_pitch; 0: not given, 1)
} ThemeStageMod;

// A theme's [chaos] (presentation only: app/mlgchaos.h; nothing synced reads it). Strengths 0..2, 1 by default once the table is there.
typedef struct ThemeChaos {
    bool on;                           // the table is there
    f32 shake;                         // the camera's hand-held wobble and its kicks on hits
    f32 hue;                           // the hit fighter's rainbow (its length and amount)
    f32 blasts;                        // the explosions behind hits (their size)
} ThemeChaos;


// A theme's group in the lists (theme.toml `group`; research/ui/ship_plan.md "Themes"), in list order: the default themes,
// the user's own (no group), the weird themes (night only), the special game modes (night only).
enum { THEME_GROUP_DEFAULT, THEME_GROUP_USER, THEME_GROUP_WEIRD, THEME_GROUP_SPECIAL, THEME_GROUPS };
extern const char *const kThemeGroupNames[THEME_GROUPS];   // the lists' headers: "DEFAULT THEMES", "YOUR THEMES", "WEIRD", "SPECIAL MODES"

typedef struct ThemeDef {
    char name[48];
    char background[THEME_PATH_MAX];   // as written
    u8 bg;                             // THEME_BG_*
    s32 bg_file;                       // THEME_BG_IMAGE: its file index, else -1
    s32 random_art;                    // random_art: the Random button's image or video, its file index, else -1
    s32 menu;                          // the menu music's file index, -1 none
    bool menu_shell;                   // menu_music = "shell": no song of its own; the shell's song keeps playing in the room's selects (local presentation, not synced)
    s32 menu_alt;                      // menu_alt: a second menu song (file index, -1 none) played menu_alt_chance of the visits to the select screen
    f32 menu_alt_chance;               // 0..1 (default 0.5 when menu_alt is given): party_menu_file draws between the two per visit
    s32 menu_track_game;               // menu_track: its game (ManifestGame), -1 none
    char menu_track[48];               // ... and the track id within it ("menu01", "X02", "crs2_01_menu")
    u32 games;                         // games = ["ultimate", ..]: the games this theme's rooms load (ManifestGame bits; 0: all of them)
    u32 requires;                      // requires = ["brawl", ..]: the games a room's content must have for the theme to be offered
                                       // (ManifestGame bits; 0: any). Unlike `games` it never narrows the room's games
    u8 css_poster;                     // character_select: 0 default, 1 "ultimate_launch" (the poster layout), 2 "train" (the train layout), 3 "profile" (the profile layout)
    bool train_rel;                    // train_scale = "relative": the train layout's figures at their true relative sizes (the
                                       // relative-scale bakes, portraitbake --relative); "fit" (default): every figure the row's height
    s32 nfeatured;
    ThemeFeatured featured[THEME_MAX_FEATURED];
    s32 nsounds;
    struct { char key[32]; s32 file; } sounds[THEME_MAX_SOUNDS];
    s32 nfallbacks;
    struct { s32 video, still, audio; } fallbacks[THEME_MAX_FALLBACKS];   // [fallbacks]: file indices, -1 none
    s32 ncostume;
    ThemeCostume costume[THEME_MAX_COSTUME];   // [[costume]] (a [costume] table is one rule too)
    s32 nprops;
    ThemeProp props[THEME_MAX_PROPS];  // [[props]]: the same
    s32 nsongs;
    ThemeSong songs[THEME_MAX_META];   // [[song]] blocks, then (theme_load) the library songs named elsewhere
    s32 noffer;
    s32 offer[THEME_MAX_META];         // the night playlist's songs in its order (theme_lib_scan, playlist.toml): file indices
    s32 ncredit;
    CreditDecl credit[CREDIT_DECL_MAX];   // [[credit]]: attribution cards (credits.h); local presentation, nothing here is synced
    // a weird theme (night_only, stage, stage_alt, music, [stage_mod]; data/themes/README.md "Weird themes")
    bool night_only;
    s32 nset;
    char set[THEME_MAX_SET][48];       // the set stage, then the alternatives ("<game>:<stage>")
    s32 nmusic;
    s32 music[THEME_SET_TRACKS];       // the set stage's tracks: file indices
    u8 cine;                           // ko_cinematic: THEME_CINE_* (fsession.h)
    u8 wide;                           // wide = 1.4: the wide rule's factor in hundredths (sm_wide.h; 0 off), World.rules.wide in this theme's matches
    u8 mode;                           // game_mode = "half_n_half": THEME_MODE_* (fsession.h), the room's special mode
    char sound_pack[THEME_PATH_MAX];   // sound_pack: the pack's path in the folder ("" none), never one of `files`
    bool css_disco;                    // css_disco = true: the select screen's disco box (cssview.c draw_disco; local presentation)
    char cell_window[32];              // cell_window: a game backdrop (a theme background name) shown through the select screen's cells ("" none), never one of `files`
    char narrator[32];                 // narrator: a voice folder name ("" none), never one of `files`
    u8 victory_screen;                 // victory_screen: THEME_VICTORY_* (the theme's own night victory screen; local presentation)
    char victory_song[64];             // victory_song: the song it plays, "song:<id>" ("" none), never one of `files`
    f32 victory_bpm;                   // victory_bpm: that song's tempo (0: unknown, the dance at its own pace)
    f32 victory_beat;                  // victory_beat: its first beat, seconds into the song
    f32 victory_pass;                  // victory_pass: beats a forward pass of the dance (0: a beat or two, whichever suits the motion)
    ThemeStageMod stage_mod;
    ThemeChaos chaos;                  // [chaos]
    bool unlisted;                     // `unlisted = true`: in no theme list, shuffle or draw (theme_lib_set leaves it out) unless the room starts on it (--theme)
    u8 group;                          // group = ...: THEME_GROUP_* (theme_lib_set's order, the theme lists' headers)
    s16 order;                         // order = N: the place in the group (default 500)
    bool rhythm;                       // `game_mode = "rhythm"`: the Rhythm Game's mode (app/rhgame.h): a song select in place of the stage select, the song's chart judged
    bool placeholder;                  // `placeholder = true`: a planned theme not made yet (listed as unfinished, never shuffled to)
    char description[96];              // description = "...": a line about it
    s32 nfiles;
    char files[THEME_MAX_FILES][THEME_PATH_MAX];   // relative to the folder, in first-mention order
} ThemeDef;

typedef struct Theme {
    char dir[512];                     // the folder
    char folder[64];                   // its name
    u64 id;                            // theme.toml's hash
    ThemeDef def;
    u64 fhash[THEME_MAX_FILES];        // each file's content hash, 0 when it is missing
    u64 fsize[THEME_MAX_FILES];
    bool sample;                       // shipped (data/themes)
    char libdir[512];                  // the content folder whose songs.toml the "song:" files came from
    char lpath[THEME_MAX_FILES][THEME_PATH_MAX];   // a library file's path under libdir ("" for the theme's own)
} Theme;

typedef struct ThemeLib {
    s32 n;
    Theme *t[THEME_MAX_LIB];
    char errors[512];                  // the last few definitions that didn't load, for the log
} ThemeLib;

// Parse a definition. 0, or -1 with "line N: ..." in err. File paths must be relative, without "..".
int theme_parse(ThemeDef *d, const char *text, char *err, size_t errlen);
// Load one folder (its theme.toml and its files' hashes). 0, or -1 with err.
int theme_load(Theme *t, const char *dir, char *err, size_t errlen);
// The user's content folder (see above): `setting` when not empty, else $SM_THEMES_DIR, else a package's content/
// (sm_packaged: beside its data/), else under the import cache's root. Returns out.
const char *theme_user_dir(const char *setting, char *out, size_t n);
// The samples' folder (data/themes next to fighters.toml).
const char *theme_sample_dir(char *out, size_t n);
// The night pack's themes (sm_path.h: data_night/themes), the night-only ones; "" when the pack is absent. Returns out.
const char *theme_night_dir(char *out, size_t n);
// A shipped theme's folder by its folder name: data/themes/<folder>, else the night pack's (when present). False when neither has it.
bool theme_shipped_folder(const char *folder, char *out, size_t n);
// A library file (songs.toml's `file` or `art`, relative to the content folder `libdir`): "<libdir>/<rel>", or the night pack's copy
// ("<night>/content/<rel>") when the content folder lacks it and the pack has it (a shipped bundle's night-only songs). Returns out.
const char *theme_lib_path(const char *libdir, const char *rel, char *out, size_t n);
// Scan the folders (each subfolder with a theme.toml is a theme; a theme whose id is already in is skipped).
// The first folder's songs.toml is every theme's library, and its playlist.toml's songs are every theme's night playlist (the
// same under every theme: FRONTEND §3.12 "Music (2026-12-23)"). Returns the count. theme_lib_free releases them.
s32 theme_lib_scan(ThemeLib *lib, const char *const *dirs, s32 ndirs);
void theme_lib_free(ThemeLib *lib);
const Theme *theme_lib_find(const ThemeLib *lib, u64 id);
// A theme by its display name or folder name (case-insensitive): its id, 0 none.
u64 theme_lib_named(const ThemeLib *lib, const char *name);
// The synced view of the library (ordered by group, then `order`, then name; at most SESSION_MAX_THEMES): every file it has.
// `first`: the theme the room starts on, by id (0: by name, the first). An unlisted theme is in it only as `first`.
void theme_lib_set(const ThemeLib *lib, SessionThemeSet *set, u64 first);
// One theme's SessionTheme (its files: the present ones).
void theme_session(const Theme *t, SessionTheme *out);
// A file's bytes (heap; NULL when missing). The user's files are only read.
u8 *theme_file_read(const Theme *t, s32 file, size_t *len);
// The theme player's loudness gains in the import cache ("themes"/"gain", item "<content hash>-<length>", a f32):
// app/themeplay.c reads and writes them; tools/music's smsong precomputes them for imported songs.
#define THEME_GAIN_VERSION 1u
// A video file's fallbacks ([fallbacks]): its still image and its audio file (-1 none). False when it has none.
bool theme_fallback(const ThemeDef *d, s32 video, s32 *still, s32 *audio);
// A file's label as the popups show it ("airhorn_long.wav" -> "AIRHORN LONG"; "song:gourmet_race" -> "GOURMET RACE").
void theme_file_label(const char *path, char *out, size_t n);
// A file's path on disk (the theme's folder, or the library's for a "song:" file). False when unresolved.
bool theme_file_path(const Theme *t, s32 file, char *out, size_t n);
// A theme's song metadata for a file (NULL none).
const ThemeSong *theme_song(const ThemeDef *d, s32 file);
// Song text as the UI font draws it: Latin folded to upper-case ASCII (accents dropped, dashes and quotes made plain,
// full-width letters and digits made ASCII), other printable code points (kana, kanji, full-width punctuation, symbols)
// kept as UTF-8 for the text layer's fallback font, controls and zero-width marks left out; spaces collapsed, cut to
// n - 1 bytes without splitting a code point.
void theme_song_text(const char *utf8, char *out, size_t n);

// --- the song library (songs.toml in the content folder; FRONTEND §3.12 "Song metadata") ----------------
//   version = 1
//   [song.gourmet_race]                     a song: id = letters, digits, '_' and '-'
//   file = "songs/gourmet_race.ogg"         its audio, relative to the content folder (WAV, OGG or MP3)
//   title = "Gourmet Race"
//   artist = "Hideki Sakamoto - Kirby Air Ride"
//   art = "songs/gourmet_race.png"          optional (PNG or JPEG)
//   url = "https://..."                     optional: the source, a clickable link on the now-playing card
//   credit = "Arranged by X, CC BY 4.0"     optional: a free credit line shown there
//   stages = ["melee:battlefield"]          read and ignored since 2026-12-23 (as `weight`, `day`, `night`): a match plays
//                                           the stage's game music, at night maybe a song of the night playlist (below)
//   start = 83.5                            optional: where it starts playing (seconds; a [[song]] block's wins)
//   end = 182.5                             optional: where it stops (seconds, after start; a [[song]] block's wins)
//   [track."melee:hyaku"]                   a game track's metadata (a picks.toml stage track): overrides
//   title = "Battlefield"                   what the engine knows of it (the inventory's title, the game's
//   artist = "Super Smash Bros. Melee"      name); art = an image file, as above
// Unknown keys are errors (the line is reported); a missing file is an empty library.
#define SONGLIB_MAX 256
typedef struct SongLibSong {
    char id[48];
    char file[THEME_PATH_MAX];
    char title[THEME_SONG_STR], artist[THEME_SONG_STR];
    char art[THEME_PATH_MAX];
    bool has_start;
    f32 start;                         // `start = 12.5`: seconds into the file it starts playing from
    bool has_end;
    f32 end;                           // `end = 182.5`: seconds into the file it stops at (> start)
    u16 end_line;                      // its line in songs.toml
    char url[CREDIT_URL];              // optional: where the song comes from (credits.h: the now-playing card's source link)
    char credit[CREDIT_NAME];          // optional: a free credit line (who made it, the licence)
} SongLibSong;
typedef struct SongLibTrack {
    char key[64];                      // "<game>:<track id>"
    char title[THEME_SONG_STR], artist[THEME_SONG_STR];
    char art[THEME_PATH_MAX];
    char url[CREDIT_URL];              // optional, as SongLibSong
    char credit[CREDIT_NAME];
} SongLibTrack;
typedef struct SongLibInv SongLibInv;
typedef struct SongLib {
    char dir[512];                     // the content folder
    s32 nsongs, ntracks;
    SongLibSong songs[SONGLIB_MAX];
    SongLibTrack tracks[SONGLIB_MAX];
    char inventory[512];               // the inventory's data folder (game track titles), "" none
    SongLibInv *inv[MGAME_COUNT];      // its titles, read on first use
} SongLib;
// The night playlist (playlist.toml beside songs.toml in the content folder; FRONTEND §3.12 "Music (2026-12-23)"): the songs a match
// at night may play instead of the stage's game music, each as likely (party_music_pick), the same under every theme:
//   version = 1
//   night = [                               library song ids (songs.toml [song.<id>]), in order, at most THEME_MAX_PLAYLIST;
//     "gourmet_race",                       one the library lacks is left out when the themes load (logged)
//   ]
// Parse a playlist.toml text: the ids into ids (at most max, once each). 0, or -1 with "line N: ..." in err.
int theme_playlist_parse(const char *text, char (*ids)[48], s32 max, s32 *n, char *err, size_t errlen);
// Load <dir>/playlist.toml (a missing file: an empty playlist, 0). 0, or -1 with err.
int theme_playlist_load(const char *dir, char (*ids)[48], s32 max, s32 *n, char *err, size_t errlen);
// Parse a songs.toml text. 0, or -1 with "line N: ..." in err.
int theme_songlib_parse(SongLib *lib, const char *text, char *err, size_t errlen);
// Load <dir>/songs.toml (heap; theme_songlib_free). NULL only when it exists and doesn't parse (err set).
SongLib *theme_songlib_load(const char *dir, char *err, size_t errlen);
void theme_songlib_free(SongLib *lib);
const SongLibSong *theme_songlib_song(const SongLib *lib, const char *id);
// Where game track titles come from when songs.toml has none: the stage and music inventory's records
// (<dir>/<game>.json, tools/inventory: the games' own title tables), read on first use. The default is the
// import cache's inventory/data.
void theme_songlib_set_inventory(SongLib *lib, const char *dir);
// A picked game track's metadata (picks.h): songs.toml's [track."<game>:<id>"], else data/music/track_equiv.toml's title
// (gamedata_track_title: every track the matches play, also on a player's machine without the inventory), else the inventory's;
// the artist defaults to the game's name; art 0 when songs.toml names an image that is here, else -1. False
// when nothing is known beyond the id (out then holds the id as the title and the game as the artist).
bool theme_songlib_track(SongLib *lib, s32 game, const char *id, SessionSong *out);
// A song's credit card (credits.h) for the now-playing display: the library's url and credit line for a game track, or for the
// song whose title and artist (as the SessionSong holds them, capitalised or not) match. False when the library has no url or credit
// for it (the card is then only the title and artist).
bool theme_songlib_track_credit(const SongLib *lib, s32 game, const char *id, CreditCard *out);
bool theme_songlib_song_credit(const SongLib *lib, const char *title, const char *artist, CreditCard *out);
// That track's art file on disk (false none).
bool theme_songlib_track_art(const SongLib *lib, s32 game, const char *id, char *out, size_t n);
