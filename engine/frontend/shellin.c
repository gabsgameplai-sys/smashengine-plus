// shellin.c — see shellin.h.
#include "shellin.h"

bool shellin_filter(ShellInput *si, bool shell_open, PadFrame *pads, s32 n)
{
    bool summon = false;
    if (n > SHELL_STREAMS) n = SHELL_STREAMS;
    for (s32 i = 0; i < n; i++) {
        PadFrame *f = &pads[i];
        if (shell_open) {
            si->masked[i] = f->buttons;   // whatever is held now stays out after the shell closes
            si->hold[i] = 0;
            memset(f, 0, sizeof *f);
            continue;
        }
        si->masked[i] &= f->buttons;      // released buttons come back
        bool lr = (f->buttons & (PAD_L | PAD_R)) || f->l >= SHELL_TRIGGER_ANALOG || f->r >= SHELL_TRIGGER_ANALOG;
        if (lr && (f->buttons & PAD_START)) {
            si->masked[i] |= PAD_START;
            if (++si->hold[i] == SHELL_SUMMON_TICKS) summon = true;
        } else {
            si->hold[i] = 0;
        }
        f->buttons &= (u16)~si->masked[i];
    }
    return summon;
}
