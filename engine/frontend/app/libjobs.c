// libjobs.c — see libjobs.h.
#include "libjobs.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gamedata.h"
#include "importer.h"
#include "importreport.h"
#include "library.h"
#include "sm_lock.h"

typedef struct LibTask {
    ImportTask t;   // first
    LibraryJob *job;
} LibTask;

static Importer *s_imp;
static u64 s_key;
#define MAX_CONTENTS 16
static SessionContent *s_contents[MAX_CONTENTS];   // every content a local session was given (kept for rewinds)
static s32 s_ncontents;
static SessionContent *s_latest;                  // the newest content, for the app's next session
static bool s_latest_pending;                     // not yet copied into the app's content

static void run(ImportTask *t) { library_job_run(((LibTask *)t)->job); }
static void done(ImportTask *t)
{
    library_job_done(((LibTask *)t)->job);
    free(t);
}
static void drop(ImportTask *t) { done(t); }   // (sticky: never dropped; a cancelled job reports so)

static void submit(void *user, LibraryJob *job)
{
    (void)user;
    LibTask *lt = calloc(1, sizeof *lt);
    lt->job = job;
    lt->t.run = run;
    lt->t.done = done;
    lt->t.drop = drop;
    lt->t.key = 0x4C49424A00000000ull | ++s_key;
    lt->t.domain = SM_LOCK_LIBRARY_JOBS;
    if (!importer_submit(s_imp, &lt->t, IQ_PRIO_IDLE + 5, true)) {   // table full: run it here
        run(&lt->t);
        done(&lt->t);
    }
}

void libjobs_init(const Manifest *m, const char *list)
{
    char *dir = SDL_GetPrefPath("smashengine", "frontend");
    char path[1024];
    if (list) snprintf(path, sizeof path, "%s", list);
    else snprintf(path, sizeof path, "%slibrary.txt", dir ? dir : "");
    SDL_free(dir);
    importreport_install_crash_hook();   // (a crash while a source imports still leaves its report: importreport.h)
    library_init(path, m);
    SDL_Log("library: %s (%d sources; import reports in %s)", path, (int)library_count(), importreport_dir());
}

void libjobs_attach(Importer *imp)
{
    s_imp = imp;
    library_set_runner(imp ? submit : NULL, NULL);
}

bool libjobs_frame(FSession *local, bool netplay, SessionContent *content, AssetCache *cache, const Manifest *m)
{
    if (library_take_content_change()) {
        cache->can_build = true;   // a game's data is open now (asset builds were off without any)
        SessionContent *c = malloc(sizeof *c);
        char err[256];
        if (gamedata_content(c, m, content->flags, err, sizeof err)) {
            SDL_Log("library: the new content didn't assemble: %s", err);
            free(c);
        } else {
            free(s_latest);
            s_latest = c;
            s_latest_pending = true;
            if (local && s_ncontents < MAX_CONTENTS) {
                // The local session's copy (kept: a rewind may step it); in effect at its next character select.
                SessionContent *lc = malloc(sizeof *lc);
                *lc = *c;
                s_contents[s_ncontents++] = lc;
                fsession_schedule_content(local, lc, local->st.content_epoch + 1, local->st.tick);
                SDL_Log("library: %d cells (games %x) at the next character select", (int)c->ncells, c->games);
            }
        }
    }
    // The app's own content (a new session's; netplay negotiates from the parts) follows once no session runs.
    if (s_latest_pending && !local && !netplay) {
        *content = *s_latest;
        s_latest_pending = false;
        return true;
    }
    return false;
}

void libjobs_shutdown(void)
{
    library_set_runner(NULL, NULL);
    library_shutdown();
    for (s32 i = 0; i < s_ncontents; i++) free(s_contents[i]);
    s_ncontents = 0;
    free(s_latest);
    s_latest = NULL;
}
