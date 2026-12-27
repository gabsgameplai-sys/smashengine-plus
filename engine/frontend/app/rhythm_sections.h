// rhythm_sections.h — the rhythm studio's SECTION NOTES (FRONTEND.md "The rhythm studio", the takes screen): free text on a span of a song
// ("chorus: double kicks here", "fill at 2:31, try lane 4"), the charter's own annotations while recording and picking takes. Pure, no SDL.
// Presentation tooling: nothing here reaches a chart's play, a session, the sim or netplay.
//
// Saved beside the takes as <chart>.takes/notes.toml (never inside the chart):
//
//   # The rhythm studio's section notes (FRONTEND.md "The rhythm studio"): ...
//   format = 1
//
//   [[section]]
//   start = 151.250                # song seconds (at 1x)
//   end = 158.000                  # == start: a point note
//   text = "fill at 2:31\ntry lane 4"
//
// `text` is a TOML basic string (UTF-8; \n, \t, \", \\ and \uXXXX escapes written for control characters); reading also takes literal
// '...' and multi-line """...""" / '''...''' strings, so a hand-edited file reads. An end before the start is swapped; a missing end is the
// start. A note may lie past the song's end (kept as written: the studio clamps only its drawing).
#pragma once
#include <stddef.h>

#include "sm_types.h"

#define RH_SECTIONS_FORMAT 1
#define RH_SECTIONS_MAX 4096        // notes in a file
#define RH_SECTION_TEXT_MAX 65536   // bytes of one note's text

typedef struct RhSection {
    f64 start_ms, end_ms;   // song ms, start_ms <= end_ms
    char *text;             // UTF-8, heap (never NULL once parsed or set through rh_section_set_text)
} RhSection;

typedef struct RhSections {
    RhSection *v;   // heap
    s32 n, cap;
} RhSections;

void rh_sections_free(RhSections *s);
// One more note (its text copied); false: out of memory or RH_SECTIONS_MAX reached.
bool rh_sections_add(RhSections *s, f64 start_ms, f64 end_ms, const char *text);
// Sorted by start, then end (a stable order: equal notes keep theirs).
void rh_sections_sort(RhSections *s);

// The file's text (malloc'd), the notes in their order. NULL: out of memory.
char *rh_sections_text(const RhSections *s);
// Parsed into *s (freed first). 0, or -1 with a message in err ("line N: ...").
int rh_sections_parse(RhSections *s, const char *text, char *err, size_t errlen);

// <path> read: a missing file is no notes (0). -1: unreadable or doesn't parse (err).
int rh_sections_load(RhSections *s, const char *path, char *err, size_t errlen);
// <path> written atomically (<path>.tmp, then renamed over it); no notes removes the file. False: can't write (err).
bool rh_sections_save(const RhSections *s, const char *path, char *err, size_t errlen);
