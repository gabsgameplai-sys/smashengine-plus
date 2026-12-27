// ult_exefs.h — tables the game keeps in its executable rather than in data.arc, read at run time from the user's own extracted
// executable (exefs/main, an NSO) and never stored by the engine.
//
// Where the executable is looked for, in order: $SM_ULT_EXEFS (the main file itself, or a folder holding main or exefs/main), then
// beside the data.arc the match loader opened (<arc folder>/exefs/main, <arc folder>/../exefs/main, <arc folder>/main), the same
// places the library check reads the build id from (engine/frontend/libdetect.c). Only 13.0.2's executable is read: each table is
// checked against its CRC-32 and refused when it differs. Presentation only (the effects layer); never sim state.
#pragma once
#include <stdint.h>

// The particle curl-noise table (claim ult.vfx.curl-noise): n x n x n cells of three signed bytes (x, y, z; the value / 127), cell
// (i, j, k) at 3 x ((i x n + j) x n + k). NULL when no usable executable was found (the curl field is then not evaluated). Loaded once.
const int8_t *ult_exefs_curl_table(uint32_t *n);
