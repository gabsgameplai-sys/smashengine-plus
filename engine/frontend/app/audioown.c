// audioown.c — the live audio state's lock (audioown.h).
#include "audioown.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#include "au_own.h"

static SDL_Mutex *s_mu;
static bool s_held;   // the main thread holds s_mu (main thread only)
static s32 s_depth;   // away sections open (main thread only)
static AudioOwnStats s_st;
static int s_log = -1;
static struct { const char *who; u64 n; } s_by[32];
static s32 s_nby;

static void take(const char *who)
{
    if (s_held || !s_mu) {
        au_own_set_away(false);
        return;
    }
    const u64 t0 = SDL_GetTicksNS();
    SDL_LockMutex(s_mu);
    const u64 w = SDL_GetTicksNS() - t0;
    s_held = true;
    au_own_set_away(false);
    s_st.reclaims++, s_st.wait_ns += w;
    if (w > s_st.wait_max_ns) s_st.wait_max_ns = w;
    if (s_log < 0) s_log = SDL_getenv("SM_AUDIO_OWNLOG") && atoi(SDL_getenv("SM_AUDIO_OWNLOG")) != 0;
    if (s_log && who) {
        s32 i = 0;
        while (i < s_nby && strcmp(s_by[i].who, who)) i++;
        if (i == s_nby && s_nby < (s32)SM_ARRAY_COUNT(s_by)) s_by[s_nby++].who = who;
        if (i < s_nby) s_by[i].n++;
    }
}

void audioown_init(void)
{
    if (s_mu) return;
    s_mu = SDL_CreateMutex();
    if (!s_mu) return;
    SDL_LockMutex(s_mu);
    s_held = true;
    au_own_set_hook(take);
}

void audioown_away_begin(void)
{
    if (!s_mu || s_depth++) return;
    s_st.sections++;
    if (s_held) {
        s_held = false;
        au_own_set_away(true);
        SDL_UnlockMutex(s_mu);
    }
}

void audioown_away_end(void)
{
    if (!s_mu || !s_depth || --s_depth) return;
    au_own_set_away(false);
    if (!s_held) {   // (else an entry took it back inside the section: counted there)
        SDL_LockMutex(s_mu);
        s_held = true;
    }
}

bool audioown_try(void) { return s_mu && SDL_TryLockMutex(s_mu); }
void audioown_drop(void) { SDL_UnlockMutex(s_mu); }

void audioown_report(void)
{
    if (!s_mu) return;
    SDL_Log("audio: away sections %llu, %llu ended early by an entry to the audio (waits %.2f ms in all, the longest %.3f ms)", (unsigned long long)s_st.sections,
            (unsigned long long)s_st.reclaims, (double)s_st.wait_ns * 1e-6, (double)s_st.wait_max_ns * 1e-6);
    for (s32 i = 0; i < s_nby; i++) SDL_Log("audio:   taken back by %s: %llu", s_by[i].who, (unsigned long long)s_by[i].n);
}
