// shellsong.h — which song the shell (the start menu before any game's session) plays: the draw over a small table.
// The table is data/menu_music.txt, one group a line: "<weight> [night] <file> [<file> ...]". A group's weight is its share of the
// draws among the groups that have a file on this machine; the files of a group share it evenly. A group tagged "night" is drawn
// only while night mode is on, and never for the first song after the app opens (shellsong_day_mask). The files are in
// data/menu_music/ (Ogg Vorbis; tools/themes/menu_music_import.py writes them from the player's own files, they are never
// committed). With none of them present nothing is chosen and the shell keeps the installed games' own menu tracks.
// A song's album art is the file beside it with the same name and ".jpg" (launcher.ogg: launcher.jpg; the importer takes it from the
// source video's picture). It shows on the now-playing display and its card; without that file the display keeps its placeholder.
// Presentation only, local: the draw uses whatever random numbers the caller has; it reaches no session, sim or wire.
// Pure (no SDL, no files): audio.c reads the file and checks which songs exist.
#pragma once
#include <stddef.h>

#include "sm_types.h"

#define SHELLSONG_MAX 32          // songs in the table
#define SHELLSONG_GROUPS 8
#define SHELLSONG_NAME 64

// What the table says about a song, for the now-playing display and its credit card (credits.h); each field may be empty.
typedef struct ShellSongInfo {
    char title[SHELLSONG_NAME], artist[SHELLSONG_NAME];
    char url[200];                          // where the song can be found (a clickable link on the card)
    char licence[SHELLSONG_NAME];
} ShellSongInfo;

typedef struct ShellSongs {
    s32 n;                                  // songs
    char file[SHELLSONG_MAX][SHELLSONG_NAME];
    u8 group[SHELLSONG_MAX];                // each song's group
    ShellSongInfo info[SHELLSONG_MAX];      // each song's "info" line, if it has one
    s32 ngroups;
    u32 weight[SHELLSONG_GROUPS];
    u8 night[SHELLSONG_GROUPS];             // the group is tagged "night": drawn only in night mode
    u8 day[SHELLSONG_GROUPS];               // the group is tagged "day": drawn only in day mode (never the first song either)
} ShellSongs;

// An optional line after the groups names a song's details, fields split by '|' (empty ones allowed):
//   info <file> | <title> | <artist> | <url> | <licence>
// (an info line for a file no group lists is ignored; a file listed twice takes the last). Where a url can't be told from the
// song's own metadata (a YouTube id in the source's file name is one place it can), it is given here.
// Parse the table's text ('#' starts a comment; a line that isn't "<weight> <file>..." is skipped; names with a path part are skipped).
void shellsong_parse(ShellSongs *t, const char *text);
// The name of a song file's album art: `file` with its extension (if any) replaced by ".jpg" (launcher.ogg: launcher.jpg). False
// when it doesn't fit in `n`.
bool shellsong_art_name(const char *file, char *out, size_t n);
// The song for the 64-bit random number r: an index into t->file, or -1 when none of the songs in `present` (bit i: file i is
// there) exists. Groups without a present song take no share.
s32 shellsong_pick(const ShellSongs *t, u32 present, u64 r);
// The songs a draw may take, as a mask the caller ands into `present` (bit i: song i): shellsong_day_mask a day draw's (the groups not
// tagged "night"), shellsong_night_mask a night draw's (not tagged "day"), shellsong_plain_mask the first song after the app opens
// (the untagged groups: the launcher's song).
u32 shellsong_day_mask(const ShellSongs *t);
u32 shellsong_night_mask(const ShellSongs *t);
u32 shellsong_plain_mask(const ShellSongs *t);
