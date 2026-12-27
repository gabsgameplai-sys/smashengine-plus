// shellcap.c — see shellcap.h.
#include "shellcap.h"

bool shellcap_event(ShellCapture *c, ShellCapEvent e)
{
    switch (e) {
    case SHCAP_PAD_NAV: return !c->on;
    case SHCAP_PAD_START: c->on = !c->on; return false;
    case SHCAP_ACTIVATE: c->on = true; return true;
    case SHCAP_CLICK_OUT:
    case SHCAP_KEY_NAV:
    case SHCAP_OPEN_OTHER:
    case SHCAP_LEAVE: c->on = false; return true;
    case SHCAP_OPEN_MOUSE: c->on = true; return true;
    }
    return true;
}
