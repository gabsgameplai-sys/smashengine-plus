// frontend_shellcap — the device screen's controller capture (shellcap.h): while captured the pad's menu input is
// swallowed, START and the other releases give it back, the mouse and keyboard are never blocked.
#include <stdio.h>

#include "shellcap.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    if (!ok) {
        printf("  FAIL  %s\n", what);
        s_fail++;
    }
}

int main(void)
{
    ShellCapture c = { false };
    check(shellcap_event(&c, SHCAP_PAD_NAV) && !c.on, "outside capture the pad navigates");
    check(!shellcap_event(&c, SHCAP_PAD_START) && c.on, "START outside capture captures, and is not a menu event");
    check(!shellcap_event(&c, SHCAP_PAD_NAV), "captured: the pad's navigation is swallowed");
    check(shellcap_event(&c, SHCAP_ACTIVATE) && c.on, "activating the panel again stays captured");
    check(!shellcap_event(&c, SHCAP_PAD_START) && !c.on, "START releases");
    check(shellcap_event(&c, SHCAP_PAD_NAV), "released: the pad navigates again");
    shellcap_event(&c, SHCAP_ACTIVATE);
    check(c.on, "A / a click on the panel captures");
    check(shellcap_event(&c, SHCAP_CLICK_OUT) && !c.on, "a click outside releases and is a menu event");
    shellcap_event(&c, SHCAP_ACTIVATE);
    check(shellcap_event(&c, SHCAP_KEY_NAV) && !c.on, "the keyboard moving the focus releases");
    check(shellcap_event(&c, SHCAP_OPEN_MOUSE) && c.on, "opened by a mouse click: captured");
    check(shellcap_event(&c, SHCAP_LEAVE) && !c.on, "leaving the screen releases");
    shellcap_event(&c, SHCAP_OPEN_MOUSE);
    check(shellcap_event(&c, SHCAP_OPEN_OTHER) && !c.on, "opened any other way: not captured");
    if (s_fail) return 1;
    printf("frontend_shellcap: ok\n");
    return 0;
}
