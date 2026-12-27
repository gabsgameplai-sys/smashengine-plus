// sm_gamefile.c — see sm_gamefile.h.
#include "sm_gamefile.h"

#include "sm_assets.h"   // SM_GAME_*

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

static const char *const kNames[SM_GAME_COUNT] = { "?", "SSB64", "Melee", "Brawl", "Smash 4", "Ultimate" };

static atomic_flag s_mu = ATOMIC_FLAG_INIT;
static atomic_uint s_serial;
static atomic_uint s_lost_bits;   // (bit per game: sm_gamefile_lost_now without the lock)
static struct {
    bool lost, back;   // back: the lost path is there again (sm_gamefile_watch), not yet read
    char path[512], why[128];
    u64 next_retry_ms, next_watch_ms;
} s_g[SM_GAME_COUNT];

static void lock(void)
{
    while (atomic_flag_test_and_set_explicit(&s_mu, memory_order_acquire)) {}
}
static void unlock(void) { atomic_flag_clear_explicit(&s_mu, memory_order_release); }

static u64 now_ms(void)
{
#ifdef _WIN32
    return (u64)GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000u + (u64)ts.tv_nsec / 1000000u;
#endif
}

void sm_gamefile_lost(s32 game, const char *path, const char *why)
{
    if (game <= SM_GAME_NONE || game >= SM_GAME_COUNT) return;
    lock();
    bool first = !s_g[game].lost;
    if (first) {
        s_g[game].lost = true, s_g[game].back = false;
        snprintf(s_g[game].path, sizeof s_g[game].path, "%s", path ? path : "");
        snprintf(s_g[game].why, sizeof s_g[game].why, "%s", why ? why : "");
    }
    unlock();
    if (!first) return;
    atomic_fetch_or(&s_lost_bits, 1u << game);
    atomic_fetch_add(&s_serial, 1u);
    fprintf(stderr, "gamefile: %s: its files can't be read (%s%s%s): what it still needs loads without it until they are back\n",
            kNames[game], path ? path : "?", why && *why ? ": " : "", why ? why : "");
}

void sm_gamefile_found(s32 game)
{
    if (game <= SM_GAME_NONE || game >= SM_GAME_COUNT) return;
    lock();
    bool was = s_g[game].lost;
    s_g[game].lost = false;
    unlock();
    if (!was) return;
    atomic_fetch_and(&s_lost_bits, ~(1u << game));
    atomic_fetch_add(&s_serial, 1u);
    fprintf(stderr, "gamefile: %s: its files can be read again\n", kNames[game]);
}

bool sm_gamefile_is_lost(s32 game, char *path, size_t pathlen, char *why, size_t whylen)
{
    if (game <= SM_GAME_NONE || game >= SM_GAME_COUNT) return false;
    lock();
    bool l = s_g[game].lost;
    if (path && pathlen) snprintf(path, pathlen, "%s", l ? s_g[game].path : "");
    if (why && whylen) snprintf(why, whylen, "%s", l ? s_g[game].why : "");
    unlock();
    return l;
}

u32 sm_gamefile_serial(void) { return atomic_load(&s_serial); }

bool sm_gamefile_lost_now(s32 game) { return game > SM_GAME_NONE && game < SM_GAME_COUNT && (atomic_load(&s_lost_bits) >> game & 1u); }

bool sm_gamefile_present(const char *path)
{
    struct stat st;
    return path && *path && stat(path, &st) == 0;
}

bool sm_gamefile_retry_due(s32 game, u32 ms)
{
    if (game <= SM_GAME_NONE || game >= SM_GAME_COUNT) return false;
    u64 t = now_ms();
    lock();
    bool due = t >= s_g[game].next_retry_ms;
    if (due) s_g[game].next_retry_ms = t + ms;
    unlock();
    return due;
}

void sm_gamefile_watch(void)
{
    const u64 t = now_ms();
    for (s32 g = SM_GAME_NONE + 1; g < SM_GAME_COUNT; g++) {
        char path[512];
        lock();
        const bool due = s_g[g].lost && t >= s_g[g].next_watch_ms;
        if (due) s_g[g].next_watch_ms = t + 2000u;
        snprintf(path, sizeof path, "%s", s_g[g].path);
        unlock();
        if (!due) continue;
        const bool here = sm_gamefile_present(path);
        lock();
        const bool news = s_g[g].lost && here && !s_g[g].back;
        s_g[g].back = s_g[g].lost && here;
        if (news) s_g[g].next_retry_ms = 0;   // (the next read reopens it at once)
        unlock();
        if (news) atomic_fetch_add(&s_serial, 1u);   // (what failed meanwhile is tried again: that read says found)
    }
}

void sm_gamefile_reset(void)
{
    lock();
    memset(s_g, 0, sizeof s_g);
    atomic_store(&s_lost_bits, 0u);
    unlock();
    atomic_fetch_add(&s_serial, 1u);
}
