// mods.h — the mods screen (FRONTEND §3.10 "The mods screen").
//
// A shell screen (shell.h SHELL_MODS), opened from HOME below GAMES. It lists the mods the shell knows
// (for now: Project REX). Each mod shows a padlock while it is not installed: the user downloads the mod's
// file and drags & drops it onto the window; the app copies it into data/mods/<id>.zip and the padlock
// turns into an unlock mark. Presentation only: local, never synced. A mod is "installed" for as long as
// its file sits in data/mods/, so the unlock survives restarts.
#pragma once
#include "shell.h"

// One mod the shell knows: its id (the dropped file's stem, and data/mods/<id>.zip) and its labels.
typedef struct Mod {
    const char *id;       // "project_rex"
    const char *name;     // "PROJECT REX"
    const char *locked;   // shown while not installed
    const char *unlocked; // shown once data/mods/<id>.zip exists
    const char *hint;     // what to do while it is locked
} Mod;

// The mods page: draws into `dl` and handles the shell's input; true when it was left (BACK, B, Esc).
bool mods_page(Shell *sh, UiDrawList *dl, const f32 vis[4]);
// Drop `path` (an SDL_EVENT_DROP_FILE path) onto the mods screen: when its stem names a known mod, the
// file is copied into data/mods/<id>.zip and the mod unlocks. False when the path is not a mod file.
bool mods_drop_file(const char *path, char *err, size_t errlen);
// True when `id`'s file is present in data/mods/ (the mod is unlocked).
bool mod_installed(const char *id);

// The known mods and their count (defined in mods.c; the page draws them).
extern const Mod kMods[];
extern const s32 MOD_COUNT;
