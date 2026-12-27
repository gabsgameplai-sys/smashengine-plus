// applog.h — the per-run log file a playtester sends back (Settings > SEND REPORT, report.h). Headless (no
// SDL): the app and smpeer use it alike.
//
// One file per run under the per-user log folder (applog_default_dir): %LOCALAPPDATA%\smashengine\logs on
// Windows, ~/Library/Application Support/smashengine/logs on macOS, $XDG_DATA_HOME/smashengine/logs (else
// ~/.local/share/...) elsewhere: beside the folder SDL_GetPrefPath("smashengine", "frontend") gives the
// settings. Named smashengine_<YYYY-MM-DD_HH-MM-SS>.log; a netplay room's code is appended once known
// (applog_room: the file is renamed, ..._ABCD.log). Each folder keeps the newest APPLOG_KEEP of each kind
// (applog_rotate: logs, match recordings, desync dumps).
//
// The tee (applog_tee_start): stdout and stderr go through a pipe that a thread copies to the console they
// went to before and, scrubbed, to the file, so everything printf / fprintf / SDL_Log prints lands in it
// (SDL_Log reaches stderr through the app's log output function). Lines are written as they complete.
//
// Scrubbing. Nothing written carries the user's paths or keys: every registered needle is replaced by its tag
// (the home folder by <home>, a game image by <rom:melee>, its folder by <romdir:melee>, a key file by
// <keys>; a key's VALUE by <key>, never written), longest needle first, '/' and '\' alike and (Windows)
// ignoring case; a run of 32 or more hex digits (a 128-bit key printed by accident) becomes <hex>.
#pragma once
#include <stdio.h>

#include "sm_types.h"

#define APPLOG_KEEP 20
#define APPLOG_PREFIX "smashengine_"

// The per-user log folder (not created). False when the platform's variables are missing.
bool applog_default_dir(char *out, size_t n);
// "YYYY-MM-DD_HH-MM-SS", local time now.
void applog_stamp(char *out, size_t n);

// --- scrubbing -------------------------------------------------------------------------------------
// Register a needle (a path or a value) and the tag that replaces it. Paths shorter than 4 characters
// are ignored (a root or a drive). Re-registering a needle replaces its tag.
void applog_scrub_add(const char *needle, const char *tag);
// The home folder ($HOME / %USERPROFILE%), the key variables' values and key-file variables'
// paths, the per-user data folders. Called by applog_open; tests call it on their own.
void applog_scrub_defaults(void);
void applog_scrub_clear(void);
// The game library's list (library.txt): every source as <rom>, its folder as <romdir>, before the library
// prints anything. applog_scrub_image then names an opened game's image <rom:KEY> and its folder <romdir:KEY>.
void applog_scrub_library(const char *list_path);
void applog_scrub_image(const char *game_key, const char *path);
// Scrub `in` (n bytes) into out (NUL-terminated, truncated to cap). Returns the length written.
size_t applog_scrub(const char *in, size_t n, char *out, size_t cap);

// --- the file --------------------------------------------------------------------------------------
// Open a new log in `dir` (created; NULL = applog_default_dir), rotate the folder's logs, write the
// header (build id, git revision, OS, the command line scrubbed) and register the default needles.
// Returns the file's path, NULL when it can't be opened (the run goes on without one).
const char *applog_open(const char *dir, int argc, char **argv);
const char *applog_path(void);     // "" before applog_open
const char *applog_dir(void);      // the folder in use, "" before
// The file's size so far (what's been written: the import reports read their attempt's lines from there), -1 with no file.
s64 applog_tell(void);
// Append (scrubbed): complete lines are written at once, a partial one waits for its newline.
void applog_write(const char *buf, size_t n);
void applog_printf(const char *fmt, ...);
// A netplay room's code: the file is renamed to end in it (the first two rooms of a run).
void applog_room(const char *code);
// Flush and close (stops the tee first).
void applog_close(void);

// stdout and stderr through the tee (above). False when the pipe can't be made (the file then gets only
// applog_write's lines). applog_tee_stop puts them back, the tee's last bytes written.
bool applog_tee_start(void);
void applog_tee_stop(void);

// --- the folder -------------------------------------------------------------------------------------
// Delete all but the newest `keep` files in dir whose names start with `prefix` and end with `ext`
// (names sort by their timestamp). Returns how many were deleted.
s32 applog_rotate(const char *dir, const char *prefix, const char *ext, s32 keep);
// The files in dir with that prefix and ext, newest first: up to cap full paths into out. Returns
// the count.
#define APPLOG_PATH_MAX 1024
s32 applog_list(const char *dir, const char *prefix, const char *ext, char (*out)[APPLOG_PATH_MAX], s32 cap);

// The build, for headers and the title screen: "0x45" (NETPLAY_BUILD_ID's low bits), the git revision
// ("abc1234" or "abc1234+" when the tree had changes; "" unknown).
const char *applog_build_short(void);
const char *applog_git_rev(void);
// "macOS 15.5 arm64", "Windows 10.0.26100 x64", "Linux 6.8 x86_64".
void applog_os(char *out, size_t n);
