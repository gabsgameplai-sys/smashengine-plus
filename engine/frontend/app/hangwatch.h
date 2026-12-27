// hangwatch.h — what the main thread was doing while a frame ran long: its stack, sampled, in the run's log.
//
// The stutter log (stutter.h) says which phase of a long frame took the time (the tick, the render, the audio); this says where in
// the code. A watcher thread wakes every 10 ms; once the frame the main thread is in has run past the threshold it samples the main
// thread's stack every 10 ms until the frame ends, then writes one block:
//   hang: frame of 1248 ms at tick 8170 [results]: 118 samples, 3 stacks
//   hang:   112x: smashengine+0x2f1a30 ult_fs_read <- smashengine+0x2e04c4 bank_try <- ...
// the stacks grouped (identical stacks counted together), the most frequent first, at most four, each from the innermost frame
// out, as module+offset and the nearest symbol the module exports (macOS, Linux; on Windows the offset only:
// tools/dev/hangsym.py names them from the exe's symbol table, `nm`). A frame still running after 3 s is reported then too
// (a freeze that never ends still leaves its stack).
//
// Sampling: macOS suspends the thread (thread_suspend) and walks its frame pointers; Windows suspends it, copies its stack and
// unwinds the copy after resuming (RtlVirtualUnwind: the unwinder may take the loader's lock, which the suspended thread could
// hold). Nothing is allocated, locked or logged while the thread is suspended. Linux: not sampled (the line says so once).
//
// SM_HANGWATCH=0 turns it off; SM_HANGWATCH_MS=N sets the threshold (default 100). Presentation only: it reads no state.
#pragma once
#include "sm_types.h"

// Start watching the calling thread (the main thread), once.
void hangwatch_start(void);
// A new frame begins on the watched thread: `where` a literal (stutter_begin's place), `tick` the session tick.
void hangwatch_frame(const char *where, u64 tick);
// Stop the watcher (at exit).
void hangwatch_stop(void);
