// sm_path.h — where a program's own files are: the directory of the running executable, and the
// data/ directory (fighters.toml) the frontend and its tools read. A packaged build (Windows,
// tools/windows/build.sh) keeps data/ and ultx.exe next to the exe, a macOS app bundle keeps data/ in
// Contents/Resources (tools/ship/ship.sh); a build tree reads the source tree's (SM_SOURCE_DIR). Tool-side, never sim code.
#pragma once
#include "sm_types.h"

#include <stddef.h>

// The source tree's path (SM_SOURCE_DIR: CMakeLists.txt's SM_RUNTIME_SOURCE_DIR), "." where none was given. A fixed-size
// array rather than string literals, so programs built from the same sources in two worktrees differ only in these bytes
// (tools/suitecache.py masks them: the suites' pass cache). Use it, not SM_SOURCE_DIR, in anything a sim links.
extern const char sm_source_dir[1024];
// The running executable's directory, '/'-separated, no trailing slash. False where unknown.
bool sm_exe_dir(char *out, size_t n);
// "<exe dir>/data" when it holds fighters.toml (macOS: also "<exe dir>/../Resources/data"), else sm_source_dir + "/data".
// The string is static.
const char *sm_data_dir(void);
// The program runs from a package (its data/ found next to it, as above), not from a build tree.
bool sm_packaged(void);

// The night pack (FRONTEND §3.10 "The night pack"): night mode's own files (the night-only themes, the night menu songs, the night
// victory screen's tables, the narrator voices, the night-only library songs) in a folder of their own, data_night/, beside data/
// (the repo's beside its data/, a package's beside its data/: on macOS in the app's Contents/Resources). The player puts it there by
// hand; data_night/night.toml with `format = SM_NIGHT_PACK_FORMAT` marks it as present and whole. Without it night mode is hidden.
#define SM_NIGHT_PACK_FORMAT 1
#define SM_NIGHT_PACK_FORMAT_S "1"
// "<data/'s parent>/data_night", there or not ($SM_NIGHT_PACK=<dir> names another folder: tests). The string is static.
const char *sm_night_dir(void);
// The pack is present and valid (checked once, at the first call; $SM_NIGHT_PACK=0: absent whatever is there).
bool sm_night_pack(void);
// Its files (night.toml and everything under the folder), counted at that check; 0 when absent.
s32 sm_night_pack_files(void);
// Checks a folder as the pack: 1 present (*files counted when files is given), 0 no folder or no night.toml, -1 a night.toml without
// the right `format` line.
s32 sm_night_pack_check(const char *dir, s32 *files);
// A data file that may be the pack's: "<night dir>/<rel>" when the pack is present and holds it, else "<data dir>/<rel>". Returns out.
const char *sm_night_path(const char *rel, char *out, size_t n);
