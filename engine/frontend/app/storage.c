// storage.c — SETTINGS > FOLDERS > STORAGE (storage.h).
#include "storage.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bakedart.h"
#include "bakeport.h"
#include "cachestore.h"
#include "gameprep.h"
#include "library.h"
#include "reportsend.h"
#include "shellw.h"
#include "sm_cache.h"

enum { JOB_NONE, JOB_MEASURE, JOB_CLEAR };
enum { CONFIRM_NONE, CONFIRM_RERENDER, CONFIRM_CLEAR, CONFIRM_PRUNE };

static struct {
    LocalSettings *ls;
    bool quiet;               // (a headless or scripted run: OPEN FOLDER opens nothing)
    // the thread: one job at a time
    SDL_Thread *th;
    SDL_Mutex *mu;
    s32 job;                  // JOB_* running (main thread's view; the thread's result under mu)
    s32 job_what, job_game;   // a clear's cachestore action and game (-1 all)
    bool done;                // the thread finished (main thread joins it)
    CacheUsage use, use_next; // the last measure; the thread's newest (under mu)
    bool have_use;
    CacheFreed freed;         // the clear's
    bool want_measure;        // a measure asked for while a job ran
    // the page
    s32 confirm, confirm_game;
    bool focus_modal;         // the box just opened: the focus to its CANCEL
    bool match;
    char status[200];
    bool status_bad;
    u64 status_ns;
} S;

static void status(bool bad, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(S.status, sizeof S.status, fmt, ap);
    va_end(ap);
    S.status_bad = bad, S.status_ns = SDL_GetTicksNS();
    SDL_Log("storage: %s", S.status);
}

static int job_main(void *u)
{
    (void)u;
    CacheFreed f = { 0 };
    if (S.job == JOB_CLEAR) cachestore_clear(S.job_what, S.job_game, &f);
    CacheUsage m;
    cachestore_measure(&m);   // (after every action too: the page's numbers are what's there now)
    SDL_LockMutex(S.mu);
    S.use_next = m, S.freed = f, S.done = true;
    SDL_UnlockMutex(S.mu);
    return 0;
}

static bool job_start(s32 job, s32 what, s32 game)
{
    if (S.job != JOB_NONE) {
        if (job == JOB_MEASURE) S.want_measure = true;
        return false;
    }
    if (job == JOB_CLEAR) gameprep_hold(true);   // (no bake writes while entries go: one running is stopped, as for a match)
    S.job = job, S.job_what = what, S.job_game = game, S.done = false;
    S.th = SDL_CreateThread(job_main, "storage", NULL);
    if (!S.th) {
        S.job = JOB_NONE;
        if (job == JOB_CLEAR) gameprep_hold(false);
        status(true, "COULDN'T START: %s", SDL_GetError());
        return false;
    }
    return true;
}

void storage_init(LocalSettings *ls)
{
    memset(&S, 0, sizeof S);
    S.ls = ls;
    S.mu = SDL_CreateMutex();
    S.confirm_game = -1;
    if (ls) bakeport_set_res((u32)ls->portrait_size, ls->portrait_size_from != 0);
}

void storage_set_quiet(bool q) { S.quiet = q; }

void storage_shutdown(void)
{
    if (S.th) SDL_WaitThread(S.th, NULL), S.th = NULL;
    if (S.job == JOB_CLEAR) gameprep_hold(false);
    if (S.mu) SDL_DestroyMutex(S.mu);
    memset(&S, 0, sizeof S);
}

void storage_frame(bool match)
{
    S.match = match;
    if (S.ls && gameprep_take_settled() && S.ls->portrait_size_from) {   // (the new size's bakes are made: no stand-ins from here)
        S.ls->portrait_size_from = 0;
        bakeport_set_res((u32)S.ls->portrait_size, false);
        gameprep_resize(false);
        settings_save(S.ls);
    }
    if (S.job == JOB_NONE || !S.mu) return;
    SDL_LockMutex(S.mu);
    const bool done = S.done;
    SDL_UnlockMutex(S.mu);
    if (!done) return;
    SDL_WaitThread(S.th, NULL);
    S.th = NULL;
    const s32 job = S.job, what = S.job_what, game = S.job_game;
    S.job = JOB_NONE;
    S.use = S.use_next, S.have_use = S.use.ok;
    if (job == JOB_CLEAR) {
        // the in-memory copies that name a deleted file let go of it (bakedart: its bake ids and the bakes' stamps), then the bakes
        // made again (gameprep: every phase of that game), the runner free again
        if (what == CS_CLEAR_PORTRAITS || what == CS_CLEAR_GAME) bakedart_forget_game(game), gameprep_rebake(game);
        gameprep_hold(false);
        char b[32];
        const char *who = game >= 0 ? kCacheGameNames[game] : "EVERY GAME";
        cachestore_bytes_text(S.freed.bytes, b, sizeof b);
        if (what == CS_PRUNE) status(false, "PRUNED: %s FREED (%llu OLD COPIES)", b, (unsigned long long)S.freed.files);
        else if (what == CS_CLEAR_PORTRAITS)
            status(false, "%s: %s OF PORTRAITS DELETED (%llu FILES). THEY ARE BEING MADE AGAIN IN THE BACKGROUND", who, b, (unsigned long long)S.freed.files);
        else if (what == CS_CLEAR_GAME)
            status(false, "%s: %s OF GAME DATA AND PORTRAITS DELETED (%llu FILES). THEY ARE MADE AGAIN IN THE BACKGROUND", who, b,
                   (unsigned long long)S.freed.files);
        else status(false, "%s: %s OF GAME DATA DELETED (%llu FILES). IT IS MADE AGAIN WHEN IT IS NEXT NEEDED", who, b, (unsigned long long)S.freed.files);
        if (S.freed.failed) status(true, "%s (%llu FILES COULD NOT BE REMOVED)", S.status, (unsigned long long)S.freed.failed);
    }
    if (S.want_measure) S.want_measure = false, job_start(JOB_MEASURE, 0, -1);
}

void storage_open(Shell *sh)
{
    S.confirm = CONFIRM_NONE;
    job_start(JOB_MEASURE, 0, -1);
    if (sh) shell_open(sh, SHELL_STORAGE);
}

const char *storage_summary(char *out, size_t n)
{
    char b[32];
    if (S.have_use) snprintf(out, n, "%s IN USE: OPEN", cachestore_bytes_text(S.use.total, b, sizeof b));
    else snprintf(out, n, "SIZES AND SPACE USED: OPEN");
    return out;
}

void storage_set_size(LocalSettings *ls, s32 res)
{
    if (!ls || bake_size_index((u32)res) < 0 || res == ls->portrait_size) return;
    const s32 was = ls->portrait_size;
    ls->portrait_size_from = ls->portrait_size_from && ls->portrait_size_from != res ? ls->portrait_size_from : was;   // (most bakes' size)
    ls->portrait_size = res;
    bakeport_set_res((u32)res, true);
    gameprep_resize(true);
    SDL_Log("storage: the portrait size is %d (from %d): re-baking in the background", (int)res, (int)was);
}

void storage_open_folder(void)
{
    const char *r = sm_cache_root();
    if (!r) return;
    if (S.quiet) {
        SDL_Log("storage: (a headless run) would open %s", r);
        return;
    }
    reportsend_open_dir(r);
}

// --- the page -------------------------------------------------------------------------------------------------------------------

// A button whose stop has its own label (the driver's), its face another (the same word in every row).
static bool sbutton(Shell *sh, UiDrawList *dl, UiRect r, const char *face, const char *stop, bool enabled)
{
    const s32 id = shw_stop(sh, r, stop);
    const bool foc = shw_focused(sh, id);
    shw_frame(dl, r, shw_col(!enabled ? SHW_BTN_OFF : foc ? SHW_BTN_FOCUS : SHW_BTN), shw_col(foc && enabled ? SHW_ACCENT : SHW_FRAME));
    f32 h = r.h * 0.45F;
    if (h > 3.6F) h = 3.6F;
    f32 tw = shw_sub_w(face, h);
    if (tw > r.w - 3.0F) h *= (r.w - 3.0F) / tw, tw = r.w - 3.0F;
    shw_sub(dl, r.x + (r.w - tw) * 0.5F, r.y + (r.h - h) * 0.5F, h, shw_col(enabled ? SHW_TEXT : SHW_FAINT), face);
    const bool hit = enabled && (shw_clicked(sh, r) || (foc && sh->accept));
    if (hit) shell_sfx(sh, UISFX_CLICK);
    return hit;
}

static void num(UiDrawList *dl, f32 xr, f32 y, f32 h, u32 col, u64 b, bool dash)
{
    char t[32];
    if (dash && !b) snprintf(t, sizeof t, "-");
    else cachestore_bytes_text(b, t, sizeof t);
    shw_text(dl, xr - shw_text_w(t, h), y, h, col, t);
}

// Why an action on `game` (-1: every game) can't run now; NULL when it can.
static const char *refused(s32 game)
{
    if (S.job == JOB_CLEAR) return "WAIT: THE LAST ONE IS STILL BEING DONE";
    if (S.match) return "NOT DURING A MATCH: LEAVE IT FIRST";
    LibraryEntry le[LIBRARY_MAX];
    const s32 n = library_list(le, LIBRARY_MAX);
    for (s32 i = 0; i < n; i++)
        if (le[i].state == LIB_BUSY && (game < 0 || le[i].game == game)) return "NOT WHILE A GAME IS BEING IMPORTED: WAIT FOR IT TO FINISH";
    return NULL;
}

static void ask(s32 what, s32 game)
{
    const char *why = refused(what == CONFIRM_PRUNE ? -1 : game);
    if (why) {
        status(true, "%s", why);
        return;
    }
    S.confirm = what, S.confirm_game = game, S.focus_modal = true;
}

const char *storage_reset_game(s32 game)
{
    if (game < 0 || game >= CS_GAMES) return "no such game";
    const char *why = refused(game);
    if (why) return why;
    if (!job_start(JOB_CLEAR, CS_CLEAR_GAME, game)) return "COULDN'T START";
    return NULL;
}

// The size cycler's words: "MEDIUM 768: ABOUT 2.4 GB".
static void size_text(s32 res, char *out, size_t n)
{
    const s32 i = bake_size_index((u32)res);
    char b[32] = "";
    if (S.have_use) {
        const u32 made = (u32)(S.ls->portrait_size_from ? S.ls->portrait_size_from : S.ls->portrait_size);   // (the size most bakes are at)
        cachestore_bytes_text(cachestore_bakes_at(&S.use, -1, made, (u32)res), b, sizeof b);
    }
    if (b[0]) snprintf(out, n, "%s %d: ABOUT %s", i >= 0 ? kBakeSizeNames[i] : "?", (int)res, b);
    else snprintf(out, n, "%s %d", i >= 0 ? kBakeSizeNames[i] : "?", (int)res);
}

static bool confirm_box(Shell *sh, UiDrawList *dl)
{
    const UiRect box = { 50.0F, 54.0F, 220.0F, 62.0F };
    shw_frame(dl, box, shw_col(SHW_PANEL), shw_col(SHW_ACCENT));
    const s32 g = S.confirm_game;
    const char *who = g >= 0 ? kCacheGameNames[g] : "EVERY GAME";
    char t1[160], t2[200], b[32];
    if (S.confirm == CONFIRM_PRUNE) {
        snprintf(t1, sizeof t1, "PRUNE OLD COPIES?");
        snprintf(t2, sizeof t2, "DELETES %s OF PORTRAITS THAT A NEWER COPY REPLACED. NOTHING YOU SEE CHANGES.",
                 cachestore_bytes_text(S.use.stale, b, sizeof b));
    } else {
        u64 bytes = 0;
        for (s32 k = 0; k < CS_GAMES; k++)
            if (g < 0 || k == g) bytes += S.use.bytes[k][S.confirm == CONFIRM_RERENDER ? CS_PORTRAITS : CS_IMPORTED];
        cachestore_bytes_text(bytes, b, sizeof b);
        if (S.confirm == CONFIRM_RERENDER) {
            snprintf(t1, sizeof t1, "RE-RENDER %s'S PORTRAITS?", who);
            snprintf(t2, sizeof t2, "DELETES %s OF PORTRAITS. THEY ARE MADE AGAIN IN THE BACKGROUND; THE SELECT SCREEN SHOWS THE OFFICIAL "
                                    "ART AND WAITS FOR THE GRID MEANWHILE.", b);
        } else {
            snprintf(t1, sizeof t1, "CLEAR %s'S IMPORTED DATA?", who);
            snprintf(t2, sizeof t2, "DELETES %s OF MODELS, STAGES, SOUNDS AND PICTURES MADE FROM YOUR GAME FILES. EACH IS MADE AGAIN WHEN "
                                    "NEXT NEEDED (THE FIRST LOADS ARE SLOWER). YOUR GAME FILES ARE NOT TOUCHED.", b);
        }
    }
    shw_sub(dl, box.x + 5.0F, box.y + 5.0F, 4.4F, shw_col(SHW_TEXT), t1);
    shw_wrapped(dl, box.x + 5.0F, box.y + 14.0F, box.w - 10.0F, 3.0F, shw_col(SHW_DIM), t2, 5);
    const UiRect cancel = { box.x + 20.0F, box.y + box.h - 14.0F, 80.0F, 9.0F }, ok = { box.x + box.w - 100.0F, cancel.y, 80.0F, 9.0F };
    const bool no = shw_button(sh, dl, cancel, "CANCEL", true);
    const bool yes = shw_button(sh, dl, ok, S.confirm == CONFIRM_PRUNE ? "PRUNE" : "DELETE", true);
    if (no || sh->back) {
        S.confirm = CONFIRM_NONE;
        return false;
    }
    if (yes) {
        const char *why = refused(S.confirm == CONFIRM_PRUNE ? -1 : g);   // (asked again: a match may have started meanwhile)
        if (why) status(true, "%s", why);
        else job_start(JOB_CLEAR, S.confirm == CONFIRM_PRUNE ? CS_PRUNE : S.confirm == CONFIRM_RERENDER ? CS_CLEAR_PORTRAITS : CS_CLEAR_IMPORTED,
                       S.confirm == CONFIRM_PRUNE ? -1 : g);
        S.confirm = CONFIRM_NONE;
    }
    return true;
}

bool storage_page(Shell *sh, UiDrawList *dl, const f32 vis[4])
{
    (void)vis;
    const u32 text = shw_col(SHW_TEXT), dim = shw_col(SHW_DIM), faint = shw_col(SHW_FAINT);
    shw_title(dl, 8.0F, 6.0F, 8.0F, text, "STORAGE");
    shw_text_fit(dl, 8.0F, 16.0F, 254.0F, 2.8F, faint,
                 "WHAT THE APP MADE FROM YOUR GAME FILES. YOUR GAME FILES, SETTINGS, RECORDINGS AND THEMES ARE NEVER TOUCHED HERE");
    const bool modal = S.confirm != CONFIRM_NONE;
    if (!modal && (shw_button(sh, dl, (UiRect){ 270.0F, 5.0F, 42.0F, 9.0F }, "BACK", true) || (sh->back && sh->editing < 0))) return true;
    LocalSettings *ls = S.ls ? S.ls : sh->ls;
    if (!S.ls) S.ls = ls;
    // the portrait size
    f32 y = 23.0F;
    {
        char v[96];
        size_text(ls->portrait_size, v, sizeof v);
        const UiRect r = { 8.0F, y, 150.0F, 9.0F };
        if (!modal) {
            const s32 d = shw_cycler(sh, dl, r, "PORTRAIT SIZE", v);
            if (d) {
                s32 i = bake_size_index((u32)ls->portrait_size);
                i = ((i < 0 ? 0 : i) + d + BAKE_SIZES) % BAKE_SIZES;   // (right, or A: the next smaller; LARGE after the smallest)
                storage_set_size(ls, (s32)kBakeSizes[i]);
                sh->settings.dirty = true;
            }
        } else {
            shw_frame(dl, r, shw_col(SHW_PANEL), shw_col(SHW_FRAME));
            shw_text_fit(dl, r.x + 2.0F, r.y + 2.8F, r.w - 4.0F, 3.2F, dim, v);
        }
        shw_text_fit(dl, 163.0F, y + 0.6F, 149.0F, 2.6F, dim, "MEDIUM: ABOUT HALF THE SPACE, QUICKER TO MAKE, A LITTLE SOFTER UP CLOSE.");
        shw_text_fit(dl, 163.0F, y + 4.6F, 149.0F, 2.6F, dim, "A CHANGE RE-RENDERS IN THE BACKGROUND: THE OLD ONES SHOW UNTIL THEN");
    }
    y += 11.0F;
    {   // a size moving in: how far the re-bake is
        char line[200] = "";
        size_t k = 0;
        if (ls->portrait_size_from) {
            k += (size_t)snprintf(line, sizeof line, "RE-RENDERING AT %d:", (int)ls->portrait_size);
            for (s32 g = 0; g < CS_GAMES && k < sizeof line; g++) {
                GamePrep gp;
                gameprep_get(g, &gp);
                if (!gp.open) continue;
                k += (size_t)snprintf(line + k, sizeof line - k, "  %s %d/%d", kCacheGameNames[g], (int)(gp.grid_have + gp.all_have),
                                      (int)(gp.grid_total + gp.all_total));
            }
        }
        if (line[0]) shw_text_fit(dl, 8.0F, y, 304.0F, 2.8F, shw_col(SHW_ACCENT), line);
        else if (S.have_use) {   // every offered size's estimate for the games here, side by side
            k = (size_t)snprintf(line, sizeof line, "THE GAMES HERE AT EACH SIZE:");
            for (s32 i = 0; i < BAKE_SIZES && k < sizeof line; i++) {
                char v[64];
                size_text((s32)kBakeSizes[i], v, sizeof v);
                k += (size_t)snprintf(line + k, sizeof line - k, "   %s", v);
            }
            shw_text_fit(dl, 8.0F, y, 304.0F, 2.8F, dim, line);
        }
    }
    y += 5.0F;
    // the table: per game its kinds and total, its two actions
    const f32 xn = 8.0F, xp = 74.0F, xd = 108.0F, xe = 142.0F, xt = 172.0F, xb1 = 182.0F, xb2 = 248.0F, rh = 8.6F;
    shw_text(dl, xn, y, 2.6F, faint, "GAME");
    shw_text(dl, xp - shw_text_w("PORTRAITS", 2.6F), y, 2.6F, faint, "PORTRAITS");
    shw_text(dl, xd - shw_text_w("GAME DATA", 2.6F), y, 2.6F, faint, "GAME DATA");
    shw_text(dl, xe - shw_text_w("EXTRACTED", 2.6F), y, 2.6F, faint, "EXTRACTED");
    shw_text(dl, xt - shw_text_w("TOTAL", 2.6F), y, 2.6F, faint, "TOTAL");
    y += 4.2F;
    const bool have = S.have_use;
    for (s32 g = 0; g < CS_GAMES; g++, y += rh) {
        if (g) uidl_line(dl, xn, y - 0.7F, 312.0F, y - 0.7F, faint);
        shw_sub(dl, xn, y + 1.8F, 3.4F, text, kCacheGameNames[g]);
        if (have) {
            num(dl, xp, y + 2.2F, 3.0F, dim, S.use.bytes[g][CS_PORTRAITS], true);
            num(dl, xd, y + 2.2F, 3.0F, dim, S.use.bytes[g][CS_IMPORTED], true);
            if (g == 4) num(dl, xe, y + 2.2F, 3.0F, dim, S.use.bytes[g][CS_EXTRACTED], true);
            num(dl, xt, y + 2.2F, 3.0F, text, S.use.game_total[g], true);
        }
        if (!modal) {
            char st[32];
            snprintf(st, sizeof st, "RE-RENDER %s", kCacheGameNames[g]);
            if (sbutton(sh, dl, (UiRect){ xb1, y + 0.6F, 62.0F, 7.0F }, "RE-RENDER PORTRAITS", st, have && S.use.bytes[g][CS_PORTRAITS]))
                ask(CONFIRM_RERENDER, g);
            snprintf(st, sizeof st, "CLEAR %s", kCacheGameNames[g]);
            if (sbutton(sh, dl, (UiRect){ xb2, y + 0.6F, 64.0F, 7.0F }, "CLEAR GAME DATA", st, have && S.use.bytes[g][CS_IMPORTED]))
                ask(CONFIRM_CLEAR, g);
        }
    }
    uidl_line(dl, xn, y - 0.7F, 312.0F, y - 0.7F, faint);
    shw_text(dl, xn, y + 1.6F, 3.0F, dim, "SHARED (PICTURES, SHADERS)");
    if (have) num(dl, xt, y + 1.6F, 3.0F, dim, S.use.other, true);
    y += 6.0F;
    shw_sub(dl, xn, y + 1.0F, 3.6F, text, "TOTAL");
    if (have) num(dl, xt, y + 1.0F, 3.4F, shw_col(SHW_ACCENT), S.use.total, false);
    else shw_text(dl, xt - shw_text_w("MEASURING...", 3.0F), y + 1.2F, 3.0F, dim, "MEASURING...");
    if (!modal) {   // every game at once, and the prune
        bool any_p = false, any_d = false;
        for (s32 g = 0; g < CS_GAMES; g++) any_p = any_p || S.use.bytes[g][CS_PORTRAITS], any_d = any_d || S.use.bytes[g][CS_IMPORTED];
        if (sbutton(sh, dl, (UiRect){ xb1, y, 62.0F, 7.0F }, "RE-RENDER ALL", "RE-RENDER ALL", have && any_p)) ask(CONFIRM_RERENDER, -1);
        if (sbutton(sh, dl, (UiRect){ xb2, y, 64.0F, 7.0F }, "CLEAR ALL GAME DATA", "CLEAR ALL", have && any_d)) ask(CONFIRM_CLEAR, -1);
    }
    y += 11.0F;
    {
        char face[64], b[32];
        if (have && !S.use.stale) snprintf(face, sizeof face, "NO OLD COPIES TO PRUNE");
        else snprintf(face, sizeof face, have ? "PRUNE OLD COPIES: FREES %s" : "PRUNE OLD COPIES", cachestore_bytes_text(S.use.stale, b, sizeof b));
        if (!modal && sbutton(sh, dl, (UiRect){ xn, y, 110.0F, 8.0F }, face, "PRUNE OLD COPIES", have && S.use.stale)) ask(CONFIRM_PRUNE, -1);
        shw_text_fit(dl, xn + 114.0F, y + 2.6F, 190.0F, 2.6F, faint, "COPIES OF PORTRAITS A NEWER ONE REPLACED (BAKES MADE BEFORE A CHANGE)");
    }
    y += 11.0F;
    {   // the folder
        const char *root = sm_cache_root();
        shw_sub(dl, xn, y + 1.8F, 3.2F, text, "CACHE FOLDER");
        shw_frame(dl, (UiRect){ 50.0F, y, 200.0F, 8.0F }, shw_col(SHW_PANEL), shw_col(SHW_FRAME));
        shw_text_fit(dl, 52.0F, y + 2.5F, 196.0F, 3.0F, dim, root ? root : "NONE: THE CACHE IS OFF FOR THIS RUN");
        if (!modal && sbutton(sh, dl, (UiRect){ 254.0F, y, 58.0F, 8.0F }, "OPEN FOLDER", "OPEN FOLDER", root != NULL)) storage_open_folder();
    }
    y += 12.0F;
    if (S.job != JOB_NONE) shw_text_fit(dl, xn, y, 304.0F, 3.0F, shw_col(SHW_ACCENT), S.job == JOB_CLEAR ? "DELETING..." : "MEASURING...");
    else if (S.status[0] && SDL_GetTicksNS() - S.status_ns < 30000000000ull)
        shw_wrapped(dl, xn, y, 304.0F, 3.0F, shw_col(S.status_bad ? SHW_BAD : SHW_GOOD), S.status, 2);
    shw_text_fit(dl, 8.0F, 172.0F, 304.0F, 2.5F, faint,
                 "EVERYTHING HERE IS MADE AGAIN FROM YOUR GAME FILES WHEN NEEDED: DELETING IT ONLY COSTS TIME.  B: BACK");
    if (modal) {
        if (S.focus_modal) sh->focus = sh->nstops, sh->focus_hidden = false, S.focus_modal = false;   // (CANCEL: the box's first stop)
        confirm_box(sh, dl);
    }
    return false;
}
