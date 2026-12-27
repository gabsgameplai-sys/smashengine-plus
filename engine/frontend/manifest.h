// manifest.h — the fighter identity manifest, data/fighters.toml (FRONTEND §3.6).
//
// Canonical fighter ids with per-game aliases. Loaded once at startup into immutable tables;
// ids resolve to indices at load, so nothing downstream compares strings per tick.
#pragma once
#include <stddef.h>

#include "sm_types.h"

#define MANIFEST_MAX_FIGHTERS 256
#define MANIFEST_ID_MAX 48
#define MANIFEST_NAME_MAX 40
#define MANIFEST_KIND_MAX 24

// In SmGame order (sm_assets.h: SmGame = ManifestGame + 1).
typedef enum ManifestGame { MGAME_SSB64, MGAME_MELEE, MGAME_BRAWL, MGAME_SM4SH, MGAME_ULTIMATE, MGAME_COUNT } ManifestGame;
extern const char *const kManifestGameKeys[MGAME_COUNT]; // "ssb64", "melee", "brawl", "sm4sh", "ultimate"

// How far the engine runs a fighter in one game (the `status` of its game table). Only what the
// game module can't tell by itself: SSB64's module knows its own fighters; Melee's runs any
// fighter on generic data, so the manifest says which ones are offered.
typedef enum ManifestStatus {
    MSTATUS_NONE,        // not stated: the game module decides
    MSTATUS_VERIFIED,    // its trace scenarios pass (tests/<game>)
    MSTATUS_UNVERIFIED,  // runs on its generic data (movement, normals, grabs); not trace-checked
    MSTATUS_BROKEN,      // does not load or run: never offered
} ManifestStatus;
extern const char *const kManifestStatusNames[4]; // "", "verified", "unverified", "broken"

// How far a fighter's special moves are trace-checked in one game (the `specials` of its game
// table), apart from `status`, which is about the fighter's common moveset.
typedef enum ManifestSpecials {
    MSPECIALS_NONE,      // not stated: no special move of this fighter is trace-checked
    MSPECIALS_VERIFIED,  // every special move's trace scenarios pass (tests/<game>/specials_*)
    MSPECIALS_PARTIAL,   // some do (the manifest comment says which)
    MSPECIALS_APPROX,    // they run on approximate code (templates, not trace-checked; smoke-tested)
} ManifestSpecials;
extern const char *const kManifestSpecialsNames[4]; // "", "verified", "partial", "approximate"

typedef struct ManifestFighter {
    char id[MANIFEST_ID_MAX];
    char name[MANIFEST_NAME_MAX];
    char kind[MGAME_COUNT][MANIFEST_KIND_MAX];     // "" = not in that game
    char partner[MGAME_COUNT][MANIFEST_KIND_MAX];
    u8 status[MGAME_COUNT];                        // ManifestStatus
    u8 specials[MGAME_COUNT];                      // ManifestSpecials
    char forms_of[MANIFEST_ID_MAX], echo_of[MANIFEST_ID_MAX], base[MANIFEST_ID_MAX];
    bool playable;
    bool has_anchor;
    f32 anchor[2];
} ManifestFighter;

typedef struct Manifest {
    s32 count;
    ManifestFighter f[MANIFEST_MAX_FIGHTERS];
} Manifest;

// Parse a manifest from text (a TOML subset: [fighter.<id>] tables whose values are strings,
// booleans, [number, number] and one-line inline tables of strings). Returns 0, or -1 with a
// "line N: ..." message in err.
int manifest_parse(Manifest *m, const char *text, char *err, size_t errlen);
int manifest_load(Manifest *m, const char *path, char *err, size_t errlen);

s32 manifest_find(const Manifest *m, const char *id);                          // -1 if absent
s32 manifest_find_kind(const Manifest *m, ManifestGame g, const char *kind);   // -1 if absent
