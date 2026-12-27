// audioown.h — the live audio state between the main thread and the audio device's thread (au_own.h has the rule).
//
// The main thread holds the state from audioown_init on. audioown_away_begin / _end bracket a stretch that touches no audio
// state (they nest); inside one the device's thread may take the state with audioown_try (never waiting) and mix ahead when
// the main thread is late (audio.c). An entry to the state inside a section (AU_OWN) takes it back until the section ends.
// Before audioown_init (an offline render, a tool) every call here does nothing.
//
// $SM_AUDIO_OWNLOG=1: the entries that took the state back are counted by name and listed at the end (audioown_report).
#pragma once
#include <stdbool.h>

#include "sm_types.h"

void audioown_init(void);        // the main thread, once the live device is open
void audioown_away_begin(void);  // the main thread
void audioown_away_end(void);
bool audioown_try(void);         // the device's thread: true when it now holds the state (audioown_drop after)
void audioown_drop(void);

typedef struct AudioOwnStats {
    u64 sections;    // away sections begun (outermost)
    u64 reclaims;    // ...that an entry to the audio state ended early
    u64 wait_ns;     // the main thread's waits for a mix in progress, in all
    u64 wait_max_ns;
} AudioOwnStats;
void audioown_report(void);   // the log's lines (the app's exit)
