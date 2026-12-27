// sm_path.h — where a program's own files are: the directory of the running executable, and the
// data/ directory (fighters.toml) the frontend and its tools read. A packaged build (Windows,
// tools/windows/build.sh) keeps data/ and ultx.exe next to the exe, a macOS app bundle keeps data/ in
// Contents/Resources (tools/ship/ship.sh); a build tree reads the source tree's (SM_SOURCE_DIR). Tool-side, never sim code.
#pragma once
#include "sm_types.h"

#include <stddef.h>

// The running executable's directory, '/'-separated, no trailing slash. False where unknown.
bool sm_exe_dir(char *out, size_t n);
// "<exe dir>/data" when it holds fighters.toml (macOS: also "<exe dir>/../Resources/data"), else SM_SOURCE_DIR "/data".
// The string is static.
const char *sm_data_dir(void);
// The program runs from a package (its data/ found next to it, as above), not from a build tree.
bool sm_packaged(void);
