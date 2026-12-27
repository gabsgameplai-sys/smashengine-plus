// datamiss.h — what the player is told when a game's files or the import cache's go missing (FRONTEND "Game files and cache
// files going missing").
//
// Two sources: a game's files lost while it is open (sm_gamefile.h, reported by its file layer), and a match that can't load
// (its assets' build failed: the game's files or a damaged cache entry). Each becomes one line, shown once over whatever is on
// screen (the shell, the select screens, a match) for a few seconds, and kept for the games page. The text names the file by
// its last part (never a full path) and says what to do; it never says how game data is obtained.
//
// Main thread only.
#pragma once
#include "sm_types.h"

#define DATAMISS_SHOW_NS 8000000000ull   // how long a line stays on screen

typedef struct DataMiss {
    u32 serial;          // sm_gamefile_serial last seen
    u32 lost;            // games (ManifestGame bits) whose files are lost now
    char line[240];      // the newest line ("" none)
    u64 until_ns;        // shown until then
    u64 load_said;       // the LOADING (its phase tick + 1) whose failure was said
} DataMiss;

// Once a frame: a new loss or recovery makes a line. Returns true when the line changed.
bool datamiss_poll(DataMiss *m, u64 now_ns);
// A match that can't load: game (ManifestGame, -1 unknown) and its build's error. Said once per LOADING (`loading` its phase tick).
void datamiss_load_failed(DataMiss *m, s32 game, const char *err, u64 loading, u64 now_ns);
// The line to show now, NULL when none.
const char *datamiss_line(const DataMiss *m, u64 now_ns);

// The words (tests, the games page): a lost game's line from its file's path and the failure ("MELEE'S FILES CAN'T BE READ
// (MELEE.ISO): ..."), a load failure's, and the games page's card hint for a lost game.
void datamiss_lost_text(s32 game, const char *path, char *out, size_t n);
void datamiss_found_text(s32 game, char *out, size_t n);
void datamiss_load_text(s32 game, const char *err, char *out, size_t n);
void datamiss_card_hint(s32 game, const char *path, char *out, size_t n);
// A path's last part in capitals (the UI's type), "" for none.
void datamiss_file_name(const char *path, char *out, size_t n);
