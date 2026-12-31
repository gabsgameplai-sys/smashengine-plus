// nightpool.h — the night victory screen's own images and jingles (FRONTEND §3.10 "The night victory screen"): files the user adds, one
// of each picked at random per match. Kept in <night pack>/victory/night/: images/ (PNG, JPG, BMP, TGA) and jingles/ (WAV, MP3, OGG, OPUS); every
// file there is in the pool unless night.toml switches it off (`off = "<kind>/<file>"` lines). The image goes into the night picture's
// image layer (nightpic.cpp), the jingle plays from the victory screen's first tick (audio.c). The pick is a function of the synced
// session seed and match counter: peers with the same files pick the same. Presentation only.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_types.h"
#include "theme.h"   // (SongLib: the song library's songs can be jingles)

#ifdef __cplusplus
extern "C" {
#endif

enum { NIGHT_IMAGE, NIGHT_JINGLE, NIGHT_KINDS };
#define NIGHT_MAX 128
#define NIGHT_NAME_MAX 160

typedef struct NightEntry {
    char name[NIGHT_NAME_MAX];   // the file's name in its folder
    bool on;
} NightEntry;

// The folder of a kind ("<night pack>/victory/night/images"); nightpool_import makes it when missing.
const char *nightpool_dir(s32 kind);
// The kind's files, sorted by name; returns how many. Read from disk each call (cheap: a folder listing).
s32 nightpool_list(s32 kind, NightEntry *out, s32 max);
// The file a match uses (a full path into out), from the kind's switched-on files; false when there are none. `scene` tells apart the
// picks within one match (the image of each KO scene: its pose tick; the jingle: 0). The reroll (nightpool_reroll) is mixed in too.
bool nightpool_pick(s32 kind, u32 session_seed, u32 match_count, u32 scene, char *out, size_t n);
// ...only among the files allow() passes (a night variation's jingles, nightvar.h); false when none is left.
bool nightpool_pick_if(s32 kind, u32 session_seed, u32 match_count, u32 scene, bool (*allow)(const char *name, void *user), void *user, char *out, size_t n);
// Library songs as jingles: a variation's or playlist's jingle list may name a song of the song library (songs.toml, FRONTEND §3.12) as
// "song:<id>" (the night bumps: "song:bump_0053"). They are NOT in the pool by default: a library song is a candidate only when a filter
// lists it by name (the `named` callback of nightpool_pick_jingle_if); an empty filter leaves the pool the jingles/ folder, as before.
// The app hands over its library (main.c themes_load); NULL: none.
void nightpool_set_songlib(const SongLib *lib);
bool nightpool_is_song_ref(const char *ref);   // "song:<id>"
// A jingle reference's audio file: a pool file name (jingles/<name>) or "song:<id>" (the library's file); false when it isn't there.
bool nightpool_jingle_path(const char *ref, char *path, size_t n);
// The song a "song:<id>" reference names, NULL for a pool file name or a song the library doesn't have (title / artist / art for the studio).
const SongLibSong *nightpool_jingle_song(const char *ref);
const SongLib *nightpool_songlib(void);   // the library handed to nightpool_set_songlib (NULL: none)
bool nightpool_song_art_path(const char *ref, char *path, size_t n);   // a library song's art file (full path); false without art
// A night jingle: the switched-on jingles/ files allow() passes, plus the library songs both allow() and named() pass. ref gets the chosen
// reference name ("<file>" or "song:<id>"), path its audio file. False when none is left.
bool nightpool_pick_jingle_if(u32 session_seed, u32 match_count, bool (*allow)(const char *ref, void *user), bool (*named)(const char *ref, void *user),
                              void *user, char *ref, size_t nref, char *path, size_t npath);
// The jingle the night screen is playing now (audio.c records its pick): its reference name (the key of per-song data such as the beat
// markers) and file path. False when none. nightpool_jingle_set(NULL, NULL) forgets it.
void nightpool_jingle_set(const char *ref, const char *path);
bool nightpool_jingle_ref(char *ref, size_t nref, char *path, size_t npath);
u32 nightpool_reroll_count(void);   // (nightpool_reroll's count, 0 in live play: the variation's pick mixes it in too)
// Another draw from now on (the victory studio's every PLAY / replay of a match: its images and jingle picked again). Live play never
// calls it, so peers with the same files keep picking alike. Bumps the version (users holding a pick drop it).
void nightpool_reroll(void);
// A file copied into the pool (its kind by extension); false (err) when the extension isn't one or the copy fails. *kind gets it.
bool nightpool_import(const char *path, s32 *kind, char *err, size_t errlen);
bool nightpool_remove(s32 kind, const char *name);
void nightpool_set_on(s32 kind, const char *name, bool on);
// Bumped by every change (import, removal, a switch): users that cache a pick compare it.
u32 nightpool_version(void);
void nightpool_touch(void);   // bump it without a change to the pool (a playlist or sidecar was saved)
const char *nightpool_kind_name(s32 kind);   // "image", "jingle"

#ifdef __cplusplus
}
#endif
