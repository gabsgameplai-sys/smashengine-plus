// smlibrary.c — the game library from the command line (library.h).
//
//   smlibrary [--cache-dir DIR | --no-cache] detect PATH...      what each path is (library_detect)
//   smlibrary [--cache-dir DIR] [--list FILE] import PATH...     add them to a library list and import
//                                                                 them (first-run preparation included),
//                                                                 printing progress; then the entries
//   smlibrary [--list FILE] list                                 the saved list's entries
//   smlibrary [--cache-dir DIR | --no-cache] report PATH...      the import report detection would write for each
//                                                                 path (importreport.h), printed, not saved
//
// Exit status: 0 ok, 1 usage or (detect) a path that isn't a usable game, (import) a failed import.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gamedata.h"
#include "importreport.h"
#include "library.h"
#include "sm_cache.h"
#include "sm_path.h"

static int usage(void)
{
    fprintf(stderr, "usage: smlibrary " SM_CACHE_USAGE " [--list FILE] [-v] (detect PATH... | import PATH... | list | report PATH...)\n");
    return 1;
}

static void print_detect(const char *path, const LibDetect *d)
{
    printf("%s\n  game %s  status %s%s\n  title \"%s\"  version \"%s\"  format \"%s\"\n  message: %s\n", path,
           d->game >= 0 ? kManifestGameKeys[d->game] : "-", kLibraryStatusNames[d->status], d->overridable ? " (overridable)" : "",
           d->title, d->version, d->format, d->message);
    if (d->hint[0]) printf("  hint: %s\n", d->hint);
    if (d->fingerprint) printf("  fingerprint 0x%016llx\n", (unsigned long long)d->fingerprint);
    if (strcmp(d->open_path, path)) printf("  opens %s\n", d->open_path);
}

static void print_entry(const LibrarySource *e)
{
    printf("[%u] %s\n  game %s  status %s%s%s  %s %s (%s)\n  %s\n", e->id, e->path, e->game >= 0 ? kManifestGameKeys[e->game] : "-",
           kLibraryStatusNames[e->status], e->active ? " active" : "", e->external ? " external" : "", e->title, e->version, e->format,
           e->message);
    if (e->hint[0]) printf("  hint: %s\n", e->hint);
    if (e->nfighters) printf("  fighters: %d of %d available\n", (int)e->navailable, (int)e->nfighters);
    if (e->report[0]) printf("  import report: %s/%s\n", importreport_dir(), e->report);
}

static void on_change(void *user, u32 id)
{
    (void)user;
    LibrarySource e;
    if (!library_source_find(id, &e)) return;
    if (e.status == LIB_IMPORTING || e.status == LIB_CHECKING) printf("  [%u] %s %3.0f%% %s\n", id, kLibraryStatusNames[e.status], e.progress * 100.0F, e.step);
    else printf("  [%u] %s: %s\n", id, kLibraryStatusNames[e.status], e.message);
    fflush(stdout);
}

// The app's preferences folder, as SDL_GetPrefPath("smashengine", "frontend") names it (the app keeps its
// library.txt there), with a trailing separator. Without SDL, so this tool builds with the non-frontend tree.
static void app_pref_dir(char *out, size_t n)
{
#ifdef _WIN32
    const char *base = getenv("APPDATA");
    snprintf(out, n, "%s\\smashengine\\frontend\\", base ? base : ".");
#elif defined(__APPLE__)
    const char *home = getenv("HOME");
    snprintf(out, n, "%s/Library/Application Support/smashengine/frontend/", home ? home : ".");
#else
    const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    if (xdg && *xdg) snprintf(out, n, "%s/smashengine/frontend/", xdg);
    else snprintf(out, n, "%s/.local/share/smashengine/frontend/", home ? home : ".");
#endif
}

int main(int argc, char **argv)
{
    const char *list = NULL, *cmd = NULL;
    bool verbose = false;
    int i = 1;
    for (; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--list") && i + 1 < argc) list = argv[++i];
        else if (!strcmp(argv[i], "-v")) verbose = true;
        else if (argv[i][0] == '-') return usage();
        else {
            cmd = argv[i++];
            break;
        }
    }
    if (!cmd) return usage();
    if (!strcmp(cmd, "detect")) {
        int bad = 0;
        for (; i < argc; i++) {
            LibDetect d;
            library_detect(argv[i], &d);
            print_detect(argv[i], &d);
            bad |= d.status != LIB_OK;
        }
        return bad;
    }
    if (!strcmp(cmd, "report")) {
        for (; i < argc; i++) {
            LibDetect d;
            importreport_start(argv[i]);
            importreport_note("library.job = smlibrary report (detection only)");
            library_detect(argv[i], &d);
            ImportRecord *r = importreport_end();
            ImportOutcome o = { .kind = d.status == LIB_OK ? IREP_OK : IREP_FAILED, .game = d.game, .status = kLibraryStatusNames[d.status],
                                .title = d.title, .version = d.version, .format = d.format, .message = d.message, .hint = d.hint,
                                .overridable = d.overridable, .origin = "smlibrary report" };
            char *t = importreport_render(r, &o);
            fputs(t ? t : "", stdout);
            free(t);
            importreport_free(r);
        }
        return 0;
    }
    static Manifest m;
    char err[256], path[1024];
    snprintf(path, sizeof path, "%s/fighters.toml", sm_data_dir());
    if (manifest_load(&m, path, err, sizeof err)) fprintf(stderr, "manifest: %s\n", err);
    // The app's own list by default (app/libjobs.c: the SDL pref path's library.txt), so an import here
    // shows up in the app; --list FILE for another.
    char deflist[1024];
    if (!list) {
        app_pref_dir(deflist, sizeof deflist);
        size_t k = strlen(deflist);
        snprintf(deflist + k, sizeof deflist - k, "library.txt");
        list = deflist;
        if (verbose) fprintf(stderr, "library: %s\n", list);
    }
    library_init(list, &m);
    if (!strcmp(cmd, "list")) {
        for (s32 k = 0; k < library_count(); k++) {
            LibrarySource e;
            if (library_source_at(k, &e)) print_entry(&e);
        }
        library_shutdown();
        return 0;
    }
    if (!strcmp(cmd, "import")) {
        library_set_listener(on_change, NULL);
        int bad = 0;
        for (; i < argc; i++)
            if (!library_add(argv[i], err, sizeof err)) fprintf(stderr, "%s: %s\n", argv[i], err), bad = 1;
        library_wait_idle(3600e3);
        for (s32 k = 0; k < library_count(); k++) {
            LibrarySource e;
            if (!library_source_at(k, &e)) continue;
            print_entry(&e);
            bad |= e.status != LIB_OK;
        }
        library_shutdown();
        return bad;
    }
    return usage();
}
