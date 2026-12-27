// cinesync.h — how a song is kept on a picture's clock without being heard to (the MLG final blow's, app/audio.c mlg_music). The measured error is noisy:
// the picture's clock moves in whole ticks and the device empties the queue in blocks, so it jitters by some 20 ms either way with nothing wrong.
// Chasing it bends the pitch all the time. So: the error is smoothed over half a second, inside a deadband the song plays at exactly its own speed,
// outside it the speed is bent by at most 1 % (17 cents) until the error is gone, and only an error that large and that lasting (the game was
// paused or stalled) jumps. A pure function of its inputs (app/tests/cinesync.c).
#pragma once
#include "sm_types.h"

#define CINESYNC_DEAD 0.030    // seconds of smoothed error left alone
#define CINESYNC_DONE 0.006    // a correction runs until it is back under this
#define CINESYNC_TAU 0.5       // the smoothing's time constant
#define CINESYNC_JUMP 0.200    // a raw error past this ...
#define CINESYNC_JUMP_FOR 0.15 // ... for this long is a jump

typedef struct CineSync {
    f64 err;      // the smoothed error (seconds; + the song is late)
    f64 far;      // how long the raw error has been past CINESYNC_JUMP
    bool slew;    // correcting
} CineSync;

// One measurement: the song is err_s behind the picture (negative: ahead), dt seconds after the last one. Returns the speed to play at; *jump: seek to
// the picture's place now (the state is cleared).
static inline f32 cinesync_step(CineSync *c, f64 err_s, f64 dt, bool *jump)
{
    *jump = false;
    if (dt < 0.0) dt = 0.0;
    if (dt > 0.1) dt = 0.1;
    const f64 mag = err_s < 0.0 ? -err_s : err_s;
    c->far = mag > CINESYNC_JUMP ? c->far + dt : 0.0;
    if (c->far >= CINESYNC_JUMP_FOR) {
        *c = (CineSync){ 0 };
        *jump = true;
        return 1.0F;
    }
    c->err += (err_s - c->err) * (dt / (CINESYNC_TAU + dt));
    const f64 e = c->err < 0.0 ? -c->err : c->err;
    if (e > CINESYNC_DEAD) c->slew = true;
    else if (e < CINESYNC_DONE) c->slew = false;
    if (!c->slew) return 1.0F;
    const f64 r = e > 0.1 ? 0.010 : 0.005;
    return (f32)(1.0 + (c->err < 0.0 ? -r : r));
}
