// reportsend.c — see reportsend.h.
#include "reportsend.h"

#include "importreport.h"

#include <stdio.h>
#include <string.h>

void reportsend_plan(ReportSend *r, const char *log_dir)
{
    snprintf(r->dir, sizeof r->dir, "%s", log_dir ? log_dir : "");
    if (r->dir[0]) report_plan(r->dir, &r->plan);
    else memset(&r->plan, 0, sizeof r->plan);
    report_plan_imports(importreport_dir(), &r->plan);   // (the newest import reports: a failed import's details travel with the logs)
}

bool reportsend_folder(const ReportSend *r, char *out, size_t n)
{
    if (!r->dir[0]) return false;
    return snprintf(out, n, "%s/reports", r->dir) < (int)n;
}

bool reportsend_open_folder(const ReportSend *r)
{
    char dir[APPLOG_PATH_MAX + 16];
    if (!reportsend_folder(r, dir, sizeof dir)) return false;
    return reportsend_open_dir(dir);
}

bool reportsend_open_dir(const char *dir)
{
    char url[APPLOG_PATH_MAX * 3 + 64];
    if (!dir || !dir[0]) return false;
    SDL_CreateDirectory(dir);
    // file:// and the path ('\' as '/', a Windows drive after a third '/'), anything outside the unreserved set
    // percent-encoded (a space, a '#')
    size_t o = (size_t)snprintf(url, sizeof url, "file://%s", dir[0] == '/' ? "" : "/");
    for (const char *c = dir; *c && o + 4 < sizeof url; c++) {
        u8 ch = (u8)*c;
        if (ch == '\\') ch = '/';
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || strchr("/-._~:", ch)) url[o++] = (char)ch;
        else o += (size_t)snprintf(url + o, sizeof url - o, "%%%02X", ch);
    }
    url[o] = 0;
    SDL_Log("report: opening %s", url);
    if (!SDL_OpenURL(url)) {
        SDL_Log("report: couldn't open the folder (%s)", SDL_GetError());
        return false;
    }
    return true;
}

static int save_main(void *user)
{
    ReportSend *r = user;
    char err[300];
    // the zip, kept in <log folder>/reports (the newest REPORT_KEEP)
    char reports[APPLOG_PATH_MAX + 16], stamp[40];
    snprintf(reports, sizeof reports, "%s/reports", r->dir);
    SDL_CreateDirectory(reports);
    applog_rotate(reports, REPORT_PREFIX, ".zip", REPORT_KEEP - 1);
    applog_stamp(stamp, sizeof stamp);
    snprintf(r->zip, sizeof r->zip, "%s/" REPORT_PREFIX "%s.zip", reports, stamp);
    if (!report_zip(&r->plan, r->about, r->zip, &r->zip_size, err, sizeof err)) {
        r->zip[0] = 0;
        snprintf(r->error, sizeof r->error, "%s", err);
        SDL_Log("report: %s", r->error);
        SDL_SetAtomicInt(&r->state, REPORT_FAILED);
        return 1;
    }
    SDL_Log("report: saved %s (%llu bytes)", r->zip, (unsigned long long)r->zip_size);
    SDL_SetAtomicInt(&r->state, REPORT_SAVED);
    return 0;
}

bool reportsend_start(ReportSend *r, const char *about)
{
    ReportState st = reportsend_state(r);
    if (st == REPORT_ZIPPING) return false;   // (one at a time)
    reportsend_reset(r);
    r->error[0] = r->zip[0] = 0;
    r->zip_size = 0;
    snprintf(r->about, sizeof r->about, "%s", about ? about : "");
    if (!r->plan.n) {
        snprintf(r->error, sizeof r->error, "nothing to save: no log in %s", r->dir[0] ? r->dir : "(no log folder)");
        SDL_SetAtomicInt(&r->state, REPORT_FAILED);
        return false;
    }
    SDL_SetAtomicInt(&r->state, REPORT_ZIPPING);
    r->thread = SDL_CreateThread(save_main, "report", r);
    if (!r->thread) {
        snprintf(r->error, sizeof r->error, "couldn't start saving it (%s)", SDL_GetError());
        SDL_SetAtomicInt(&r->state, REPORT_FAILED);
        return false;
    }
    return true;
}

void reportsend_reset(ReportSend *r)
{
    if (r->thread) SDL_WaitThread(r->thread, NULL);
    r->thread = NULL;
    SDL_SetAtomicInt(&r->state, REPORT_IDLE);
}
