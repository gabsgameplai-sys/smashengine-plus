// sm_importreport.h — what an import of a game source saw and checked, recorded where it happens (FRONTEND §3.8
// "Import reports"). Not sim code: detection and the game openers call it outside any tick.
//
// The game library starts a record around each detection or import of a source (importreport_begin) and ends it
// (importreport_end); the detectors (libdetect.c), the openers (sm4sh_disc.c, sm4sh_open, gamedata_open_game),
// the first-run preparation (ultprep.c) and the content checks (fsession.c) add to it as they go:
//   - importreport_note: a value read ("disc id = GALE01"), in the order read;
//   - importreport_check: a check made, with what it expected and what it found (returns `ok`, so it can sit in
//     the condition it records);
//   - importreport_bytes: a few raw header bytes (at most IMPORTREPORT_MAX_BYTES a call: metadata such as a disc
//     or ROM header, never code or assets);
//   - importreport_step: a step of the import ("opening", "extracting move scripts 37/99").
// The frontend's importreport.h turns a finished record into a text report when the import failed.
//
// Cost: every call returns at once when no record is open on the calling thread (a tool, a test, the sim's own
// reads), and with one open it appends a line to memory. Nothing is written to disk here.
//
// Threads: one record per thread (the importer's worker that runs the job, or the main thread at start-up).
// A begin while one is open on the thread nests: the inner end returns NULL and the outer record keeps going.
#pragma once
#include <stdarg.h>
#include <stddef.h>

#include "sm_types.h"

#if defined(__GNUC__) || defined(__clang__)
#define IMPORTREPORT_PRINTF(f, a) __attribute__((format(printf, f, a)))
#else
#define IMPORTREPORT_PRINTF(f, a)
#endif

#define IMPORTREPORT_MAX_BYTES 0x60   // raw bytes per importreport_bytes call
#define IMPORTREPORT_MAX_DUMPS 8      // importreport_bytes calls kept per record
#define IMPORTREPORT_MAX_CHECKS 256

typedef struct ImportCheck {
    char what[64];
    char expected[112];
    char found[176];
    bool ok;
    u32 seq;            // the order among notes, checks and steps (one counter)
} ImportCheck;

typedef struct ImportText {   // a growing text buffer of lines (capped: past it, a line saying so)
    char *s;
    size_t n, cap, limit;
    bool cut;
} ImportText;

typedef struct ImportRecord {
    char source[1024];          // the path as given (the report prints its name only)
    ImportText seen;            // notes, "key = value" lines
    ImportText bytes;           // hex dumps
    ImportText steps;           // "step" lines
    ImportCheck *checks;
    u32 nchecks, ndumps, seq;
    s32 depth;
    s64 mark;                   // the frontend's: the app log's size when the record began (-1: no log)
    f64 start_s;                // wall clock when it began (seconds since the epoch)
} ImportRecord;

// Open a record on this thread for `source` (nests: see above). Returns the record (NULL only without memory).
ImportRecord *importreport_begin(const char *source);
// This thread's open record, NULL when none.
ImportRecord *importreport_current(void);
static inline bool importreport_active(void) { return importreport_current() != NULL; }
void importreport_note(const char *fmt, ...) IMPORTREPORT_PRINTF(1, 2);
bool importreport_check(bool ok, const char *what, const char *expected, const char *found_fmt, ...) IMPORTREPORT_PRINTF(4, 5);
void importreport_bytes(const char *what, u64 offset, const void *b, size_t n);
void importreport_step(const char *fmt, ...) IMPORTREPORT_PRINTF(1, 2);
// Close this thread's record: the outermost end returns it (the caller frees it with importreport_free), an inner
// one NULL.
ImportRecord *importreport_end(void);
void importreport_free(ImportRecord *r);
// The first failed check, NULL when every check passed.
const ImportCheck *importreport_first_failed(const ImportRecord *r);
