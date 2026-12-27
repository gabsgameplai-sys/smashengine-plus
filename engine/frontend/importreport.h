// importreport.h — the import report: one text file per failed (or only partly usable) import of a game source,
// with everything a developer needs to add support for that copy or fix our handling of it (FRONTEND §3.8 "Import
// reports", research/import/formats.md "Reading an import report").
//
// The record (sm_importreport.h) is filled where the checks happen; this side writes it out. A report holds:
// the build (id, git revision), the platform (OS, CPU, GPU when the app has a renderer), the detection code's
// version; the source by its NAME only (never its folder), its kind, size and modification date, and for a folder
// its layout (names and sizes, depth-limited); what detection read (ids, versions, header fields, fingerprints)
// with a few raw header bytes (sm_importreport.h's limit); every check in order with what it expected and found;
// the import's steps; this attempt's lines from the app log; what the player saw (message, hint, error); and one
// line on what the outcome means.
//
// Privacy: the whole text is scrubbed before it is written: the source's path and its folder become <source> and
// <source folder>, the home folder <home>, the import cache <cache>, then the app log's own needles (applog.h);
// any absolute path left keeps only its last part. No game data: only the header bytes the record kept.
//
// Where: <cache>/import_reports/<YYYY-MM-DD>_<game key or "unknown">_<8 hex>.txt, the hex naming the source and
// the failure (its path, its status, the first failed check, the message): the same source failing the same way
// replaces its report, whatever the date. The folder keeps the newest IMPORTREPORT_KEEP.
//
// When: a source that is refused (unrecognized, needs keys, needs the update, an unsupported version), fails to
// open or prepare, is accepted although unverified, opens with fighters missing, or crashes the program while it
// imports (importreport_install_crash_hook). Never for a missing source (a drive not mounted) or a folder scan's
// non-game files. $SM_IMPORT_REPORT=all writes one for every import (a working copy's, to compare with a failing
// one); =off writes none.
#pragma once
#include "sm_importreport.h"
#include "sm_types.h"

#define IMPORTREPORT_FORMAT 1          // this file's layout; bump when a section changes
#define IMPORTREPORT_KEEP 50

typedef enum ImportReportKind {
    IREP_FAILED,     // refused or failed
    IREP_ACCEPTED,   // an unverified version the player accepted
    IREP_PARTIAL,    // opened, some of it left out
    IREP_CRASHED,    // the program crashed during the import
    IREP_OK,         // a working copy ($SM_IMPORT_REPORT=all)
} ImportReportKind;

typedef struct ImportOutcome {
    ImportReportKind kind;
    s32 game;                 // ManifestGame, -1 unknown
    const char *status;       // kLibraryStatusNames' word
    const char *title, *version, *format, *message, *hint, *error;
    bool overridable, accepted;
    s32 nfighters, navailable;
    const char *origin;       // "dropped or re-checked", "the saved list at start"
} ImportOutcome;

// Where reports go: importreport_set_dir's, else <cache root>/import_reports.
const char *importreport_dir(void);
void importreport_set_dir(const char *dir);
// The renderer's name for the platform line (the app, once its device exists); tools and tests have none.
void importreport_set_gpu(const char *gpu);
// $SM_IMPORT_REPORT: 1 "all", -1 "off", 0 otherwise (failures only).
s32 importreport_mode(void);

// Open a record for `source` on this thread (importreport_begin) and mark the app log's position for its lines.
ImportRecord *importreport_start(const char *source);
// Write r's report for outcome o. `keep_existing`: when this source's report for the same failure is already
// there, leave it (the start-up path: re-detecting a saved source every run doesn't rewrite it). Returns true
// with the file's name (no folder) in name when a report exists for it now; logs the file's name.
bool importreport_save(const ImportRecord *r, const ImportOutcome *o, bool keep_existing, char *name, size_t n);
// The report's text (tests, smlibrary): as importreport_save would write it, NUL-terminated, malloc'd.
char *importreport_render(const ImportRecord *r, const ImportOutcome *o);

// While a record is open on a thread, a crash on that thread (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT) writes
// its report (IREP_CRASHED, best effort) before the program dies as it would have. Install once (the app).
void importreport_install_crash_hook(void);

// The CPU's name and thread count ("Apple M2 Ultra, 24 threads"), for the platform line.
void importreport_cpu(char *out, size_t n);
