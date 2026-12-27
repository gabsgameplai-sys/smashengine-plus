// frontend_shellin — the shell's claim on local input (shellin.h, FRONTEND §3.10): nothing pressed
// while the shell is open, or to summon it, reaches the session.
//
// Checks: a plain START passes; L + START held one tick short of the summon never summons and never
// lets START through (not even when L is let go first); held the full time it summons on exactly that
// tick; an analog R press counts as R; the shell open gives neutral frames; a button held as the shell
// closes stays out until released and then works again; other streams are untouched by one's combo.
#include <stdio.h>
#include <string.h>

#include "shellin.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    if (!ok) {
        printf("  FAIL  %s\n", what);
        s_fail++;
    }
}

static PadFrame pad(u16 buttons, u8 l, u8 r)
{
    PadFrame f;
    memset(&f, 0, sizeof f);
    f.buttons = buttons;
    f.l = l;
    f.r = r;
    return f;
}

int main(void)
{
    ShellInput si;
    memset(&si, 0, sizeof si);
    PadFrame p[4];

    // a plain START
    p[0] = pad(PAD_START, 0, 0);
    check(!shellin_filter(&si, false, p, 1) && p[0].buttons == PAD_START, "a plain START passes");
    p[0] = pad(0, 0, 0);
    shellin_filter(&si, false, p, 1);

    // L + START one tick short: no summon, no START, then L let go first: still no START
    bool summoned = false, leaked = false;
    for (s32 t = 0; t < SHELL_SUMMON_TICKS - 1; t++) {
        p[0] = pad(PAD_L | PAD_START, 255, 0);
        summoned |= shellin_filter(&si, false, p, 1);
        leaked |= (p[0].buttons & PAD_START) != 0;
        check((p[0].buttons & PAD_L) != 0, "L itself still reaches the session (a shield)");
    }
    for (s32 t = 0; t < 5; t++) {
        p[0] = pad(PAD_START, 0, 0);
        summoned |= shellin_filter(&si, false, p, 1);
        leaked |= (p[0].buttons & PAD_START) != 0;
    }
    check(!summoned, "a short hold doesn't summon");
    check(!leaked, "START held with L never reaches the session");
    p[0] = pad(0, 0, 0);
    shellin_filter(&si, false, p, 1);
    p[0] = pad(PAD_START, 0, 0);
    shellin_filter(&si, false, p, 1);
    check(p[0].buttons == PAD_START, "START works again once released");
    p[0] = pad(0, 0, 0);
    shellin_filter(&si, false, p, 1);

    // analog R + START, the full hold, on stream 2; stream 1 presses A meanwhile
    s32 at = -1;
    bool other_ok = true;
    for (s32 t = 0; t < SHELL_SUMMON_TICKS + 5; t++) {
        p[0] = pad(0, 0, 0);
        p[1] = pad(PAD_A, 0, 0);
        p[2] = pad(PAD_START, 0, 230);
        p[3] = pad(0, 0, 0);
        if (shellin_filter(&si, false, p, 4) && at < 0) at = t + 1;
        other_ok &= p[1].buttons == PAD_A && !(p[2].buttons & PAD_START);
    }
    check(at == SHELL_SUMMON_TICKS, "R (analog) + START summons on the 30th tick");
    check(other_ok, "another stream is untouched");

    // the shell open: neutral; closing with A held: A masked until released
    bool neutral = true;
    for (s32 t = 0; t < 10; t++) {
        p[0] = pad(PAD_A | PAD_B, 0, 0);
        p[0].sx = 100;
        p[1] = pad(PAD_START, 0, 0);
        shellin_filter(&si, true, p, 2);
        neutral &= !p[0].buttons && !p[0].sx && !p[1].buttons;
    }
    check(neutral, "the open shell sends neutral frames");
    p[0] = pad(PAD_A, 0, 0);
    p[0].sx = 50;
    p[1] = pad(0, 0, 0);
    shellin_filter(&si, false, p, 2);
    check(p[0].buttons == 0 && p[0].sx == 50, "A held through the close stays out (the stick passes)");
    p[0] = pad(0, 0, 0);
    shellin_filter(&si, false, p, 2);
    p[0] = pad(PAD_A, 0, 0);
    shellin_filter(&si, false, p, 2);
    check(p[0].buttons == PAD_A, "a fresh A after the release passes");

    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
