// reportsend.h — saving a problem report (report.h) off the main thread: the zip is made by a thread of its own,
// the shell's report page (shell.c) and --send-report read its state.
//
// Nothing is uploaded: the zip is saved in <log folder>/reports (the app's own folder), and the page offers to open
// that folder so the player can send the file by hand.
#pragma once
#include <SDL3/SDL.h>

#include "report.h"

typedef enum ReportState {
    REPORT_IDLE,        // nothing asked
    REPORT_ZIPPING,
    REPORT_FAILED,      // `error` says why; `zip` (if non-empty) is kept
    REPORT_SAVED,       // `zip` is the saved report
} ReportState;

typedef struct ReportSend {
    SDL_Thread *thread;
    SDL_AtomicInt state;      // ReportState
    char dir[APPLOG_PATH_MAX];
    char zip[APPLOG_PATH_MAX];
    char about[2048];
    u64 zip_size;
    ReportPlan plan;
    char error[400];
} ReportSend;

// What a report would carry now (the confirm page's list and total).
void reportsend_plan(ReportSend *r, const char *log_dir);
// Start zipping `plan` (reportsend_plan's) into <log folder>/reports; it ends SAVED (or FAILED). `about` goes first in
// report.txt. False (error set, state FAILED) when there's nothing to save, and (nothing changed) while one is being made.
bool reportsend_start(ReportSend *r, const char *about);
// The folder the zips are kept in (<log folder>/reports); false when there is no log folder.
bool reportsend_folder(const ReportSend *r, char *out, size_t n);
// Show that folder in the system's file browser (SDL_OpenURL on its file:// URL). Only on the player's request.
bool reportsend_open_folder(const ReportSend *r);
// Any folder, the same way (the games page's import reports: importreport_dir). Created if missing.
bool reportsend_open_dir(const char *dir);
static inline ReportState reportsend_state(ReportSend *r) { return (ReportState)SDL_GetAtomicInt(&r->state); }
// Wait for the thread and go back to IDLE (the shell calls it only once FAILED or SAVED: the thread has ended).
void reportsend_reset(ReportSend *r);
