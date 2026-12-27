// au_own.h — which thread may touch the live audio state (the app's mixers, its players and the game adapters behind them).
//
// The main thread owns it. The app (engine/frontend/app/audioown.h) may give it up for a stretch of a frame that touches no
// audio, an "away" section (the importer's deliveries and model uploads, the GPU's swap, a frame's draw): meanwhile the
// audio device's own thread may mix the next few milliseconds itself when the main thread is late, so a long load doesn't
// empty the device's queue. Every entry to that state calls AU_OWN() first: on the main thread inside an away section it
// takes the state back (waiting at most for a mix in progress, about a millisecond) and keeps it until the section ends.
// Everywhere else (any other thread, the main thread outside a section, a tool or a test that never installs the hook) it
// is one thread-local read.
//
// Presentation only: nothing here reaches the sim, and an offline render (a WAV, a test) never gives the audio away.
#pragma once
#include <stdbool.h>

// The app's: called by AU_OWN() on the thread that gave the audio away (`who`: the entry's name, for the log).
typedef void (*AuOwnTake)(const char *who);
void au_own_set_hook(AuOwnTake take);
// The app's, on its main thread: this thread has given the audio away (true) or holds it again (false).
void au_own_set_away(bool away);
void au_own_take_slow(const char *who);

#ifndef __cplusplus
extern _Thread_local bool au_own_away_;
static inline void au_own_take(const char *who)
{
    if (au_own_away_) au_own_take_slow(who);
}
#define AU_OWN() au_own_take(__func__)
#endif
