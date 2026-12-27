// loadtrace.h — how long the app takes from its process start to a playable match, by phase (docs/PLAYTEST.md
// "Our app's load"). Presentation and diagnostics only: nothing here reaches the simulation.
//
// loadtrace_mark("what") notes a moment: the time since the process started (the OS's start time where it gives
// one, macOS and Linux; else the first call) and since the mark before. The marks are printed as they happen with
// SM_LOADTRACE=1 (or --load-trace), and loadtrace_summary() prints one line with all of them (the app: at the
// match's start, always). Thread-safe: marks may come from worker threads (their order is then the clock's).
#pragma once
#include "sm_types.h"

bool loadtrace_enabled(void);
// Milliseconds since this process started.
f64 loadtrace_ms(void);
// A moment of the load (the string is copied, at most 47 bytes kept).
void loadtrace_mark(const char *what);
// A phase that ran from start_ms to now (e.g. on a worker): its own line, "what (D ms, from S)".
void loadtrace_span(const char *what, f64 start_ms);
// One line, "load: <tag> T ms | a +12, b +340, ..." of every mark so far (each with the time since the one before),
// then the marks are cleared (the next match's load starts its own list). Printed once per call.
void loadtrace_summary(const char *tag);
// The marks so far into out ("a 12, b 352, ..."; absolute ms), for tests.
void loadtrace_format(char *out, size_t n);
