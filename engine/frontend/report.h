// report.h — the problem report a playtester sends by hand (the shell's SAVE A REPORT, the app's --send-report): the
// newest logs, match recordings and desync dumps from the log folder (applog.h) in one zip, saved in
// <log folder>/reports. Nothing is uploaded.
// Headless: the plan and the zip are here; the app makes the zip on a thread (app/reportsend.h).
#pragma once
#include "applog.h"

#define REPORT_LOGS 3          // the newest logs (this run's first)
#define REPORT_RECORDINGS 2    // the newest netplay match recordings (match_*.smrep, netplay.h record_dir)
#define REPORT_DUMPS 4         // the newest desync dumps (desync_*.smds, each with its .txt)
#define REPORT_IMPORTS 3       // the newest import reports (importreport.h), when the app adds them (report_plan_imports)
#define REPORT_MAX_ITEMS (REPORT_LOGS + REPORT_RECORDINGS + 2 * REPORT_DUMPS + REPORT_IMPORTS)
#define REPORT_KEEP 5          // zips kept in <log folder>/reports
#define REPORT_PREFIX "report_"
#define RECORDING_PREFIX "match_"

typedef struct ReportItem {
    char path[APPLOG_PATH_MAX];
    char name[160];   // in the zip: logs/..., recordings/..., desync/...
    u64 size;
} ReportItem;

typedef struct ReportPlan {
    ReportItem item[REPORT_MAX_ITEMS];
    s32 n;
    u64 total;        // bytes before compression
} ReportPlan;

// What a report from the log folder `dir` would hold. Returns the item count.
s32 report_plan(const char *dir, ReportPlan *p);
// Add the newest import reports in `dir` (importreport_dir) to a plan, as imports/<name>. Returns the item count.
s32 report_plan_imports(const char *dir, ReportPlan *p);
// The zip: report.txt (`about`: the build, the OS, the time; then the file list) and every item, deflated
// (stored without zlib). Written to `out_path`; *zip_size its size.
bool report_zip(const ReportPlan *p, const char *about, const char *out_path, u64 *zip_size, char *err, size_t errlen);
