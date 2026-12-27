// crashlog.h — what a crash leaves in the run's log (applog.h).
//
// When the program dies of a fault (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP, SIGABRT; on Windows an
// unhandled exception, or abort), the handler appends a CRASH block to the log file itself, opened again by
// its path (the tee's thread may never copy what is still in its pipe):
//   - the signal or exception code, the faulting address and the program counter;
//   - the crashing thread's name (the main thread, a worker, the audio callback);
//   - what the app was doing: the frame's place ("css", "match", "loading": stutter_begin's) and its tick;
//   - the stack, each frame as module+offset and its symbol when the module exports one, and the main
//     image's load address, so `atos -o smashengine -l <base> <pc>...` (macOS) or
//     `addr2line -f -e smashengine <offset>...` (Linux) turns it into files and lines;
//   - on Windows, also a minidump beside the log (smashengine_<stamp>.dmp, the newest few kept).
// Then the previous handler runs (the import report's, importreport.h) and the signal is raised again with
// its default action, so the system's own crash report is still written.
// On Windows the import report comes through crashlog_set_hook instead (a CRT signal() handler for SIGSEGV sits in
// the C runtime's own exception filter, ahead of SetUnhandledExceptionFilter's: with one installed this log never
// saw a crash, and the CRT's default action then exit()ed with every other thread still running, which could stall
// with the window gone). After the CRASH block and the minidump the process is ended at once (TerminateProcess):
// nothing waits on a lock another thread holds.
//
// Best effort: formatting inside a signal handler isn't async-signal-safe, but the program is going down
// and the report is worth the try. Paths are never written: modules by their file name only.
#pragma once
#include "sm_types.h"

// Install the handlers (after applog_open, so the log's path is known; harmless without a log: stderr only).
void crashlog_install(void);
// A function the crash report calls after its own block (Windows; elsewhere the signal chain does it): the import
// report's (importreport_install_crash_hook). sig: SIGSEGV for an exception, SIGABRT for abort.
void crashlog_set_hook(void (*fn)(int sig));
// What the program is doing now: a string that outlives the call (a literal) and a tick. stutter_begin
// calls it every frame.
void crashlog_where(const char *where, u64 tick);
