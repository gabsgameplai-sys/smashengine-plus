// app_devkeys — the developer keys' gate (devkeys.h): which keys act in a run with and without the developer keys, and this
// build's answer for its environment. Run as `app_devkeys on|off`: the answer the run expects from devkeys_on(). ctest builds it
// twice: as configured, and (app_devkeys_player) with devkeys.c compiled as a build without SM_DEV_TOOLS, run without and with
// SM_DEV_KEYS=1 in its environment.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "devkeys.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok: %s\n", msg); } while (0)

typedef struct Key { SDL_Scancode sc; SDL_Keymod mod; const char *name; bool dev; } Key;
static const Key kKeys[] = {
    { SDL_SCANCODE_F1, 0, "F1 settings", false },
    { SDL_SCANCODE_F2, 0, "F2 rewind", true },
    { SDL_SCANCODE_F3, 0, "F3 inspector", true },
    { SDL_SCANCODE_F4, 0, "F4 hitboxes", false },
    { SDL_SCANCODE_F4, SDL_KMOD_CTRL, "Ctrl+F4 hitboxes", false },
    { SDL_SCANCODE_F5, 0, "F5 pause", true },
    { SDL_SCANCODE_F6, 0, "F6 step", true },
    { SDL_SCANCODE_F7, 0, "F7 camera", true },
    { SDL_SCANCODE_F8, 0, "F8 place", true },
    { SDL_SCANCODE_F8, SDL_KMOD_LSHIFT, "Shift+F8 rotate", true },
    { SDL_SCANCODE_F8, SDL_KMOD_LCTRL, "Ctrl+F8 rotate", true },
    { SDL_SCANCODE_F9, 0, "F9 marker", true },
    { SDL_SCANCODE_F9, SDL_KMOD_RSHIFT, "Shift+F9 sound", true },
    { SDL_SCANCODE_F9, SDL_KMOD_RCTRL, "Ctrl+F9 sound", true },
    { SDL_SCANCODE_F2, SDL_KMOD_LSHIFT, "Shift+F2 P2 CPU", true },
    { SDL_SCANCODE_F3, SDL_KMOD_LSHIFT, "Shift+F3 P3 CPU", true },
    { SDL_SCANCODE_F4, SDL_KMOD_LSHIFT, "Shift+F4 P4 CPU", true },
    { SDL_SCANCODE_F10, 0, "F10 every CPU", true },
    { SDL_SCANCODE_F11, 0, "F11 fullscreen", false },
    { SDL_SCANCODE_F11, SDL_KMOD_LALT, "Alt+F11 fullscreen", false },
    { SDL_SCANCODE_F11, SDL_KMOD_LSHIFT, "Shift+F11 performance overlay", true },
    { SDL_SCANCODE_F11, SDL_KMOD_RCTRL, "Ctrl+F11 overlay counters", true },
    { SDL_SCANCODE_F12, 0, "F12 speed", true },
    { SDL_SCANCODE_F12, SDL_KMOD_LSHIFT | SDL_KMOD_LCTRL, "Ctrl+Shift+F12 faster", true },
    { SDL_SCANCODE_ESCAPE, 0, "Escape", false },
    { SDL_SCANCODE_A, 0, "A", false },
};

int main(int argc, char **argv)
{
    char msg[160];
    // the rule: a developer build always (unless "0"); any other only with a value but "0"
    CHECK(devkeys_resolve(true, NULL), "a developer build: on");
    CHECK(devkeys_resolve(true, "1"), "a developer build, SM_DEV_KEYS=1: on");
    CHECK(!devkeys_resolve(true, "0"), "a developer build, SM_DEV_KEYS=0: off (a player's run)");
    CHECK(!devkeys_resolve(false, NULL), "a player's build: off");
    CHECK(!devkeys_resolve(false, ""), "a player's build, SM_DEV_KEYS empty: off");
    CHECK(!devkeys_resolve(false, "0"), "a player's build, SM_DEV_KEYS=0: off");
    CHECK(devkeys_resolve(false, "1"), "a player's build, SM_DEV_KEYS=1: on");
    // the keys: with the developer keys off only the players' act; with them on, all
    for (size_t i = 0; i < sizeof kKeys / sizeof kKeys[0]; i++) {
        const Key *k = &kKeys[i];
        snprintf(msg, sizeof msg, "%s is %s", k->name, k->dev ? "a developer key" : "everyone's");
        CHECK(devkeys_is_dev(k->sc, k->mod) == k->dev, msg);
        snprintf(msg, sizeof msg, "%s %s without the developer keys", k->name, k->dev ? "ignored" : "acts");
        CHECK(devkeys_allowed(false, k->sc, k->mod) == !k->dev, msg);
        snprintf(msg, sizeof msg, "%s acts with them", k->name);
        CHECK(devkeys_allowed(true, k->sc, k->mod), msg);
    }
    // this build's answer for this run's environment
    if (argc > 1) {
        const bool want = !strcmp(argv[1], "on");
        const bool on = devkeys_on();
        snprintf(msg, sizeof msg, "this run's developer keys are %s (SM_DEV_KEYS=%s)", want ? "on" : "off",
                 getenv("SM_DEV_KEYS") ? getenv("SM_DEV_KEYS") : "(unset)");
        CHECK(on == want, msg);
        const SDL_Scancode dev[] = { SDL_SCANCODE_F2, SDL_SCANCODE_F3, SDL_SCANCODE_F5, SDL_SCANCODE_F6, SDL_SCANCODE_F7 };
        for (size_t i = 0; i < sizeof dev / sizeof dev[0]; i++) {
            snprintf(msg, sizeof msg, "F%d %s in this run", (int)(dev[i] - SDL_SCANCODE_F1) + 1, want ? "honoured" : "ignored");
            CHECK(devkeys_allowed(on, dev[i], 0) == want, msg);
        }
        CHECK(devkeys_allowed(on, SDL_SCANCODE_F4, 0) && devkeys_allowed(on, SDL_SCANCODE_F1, 0) && devkeys_allowed(on, SDL_SCANCODE_F11, 0),
              "F1, F4 and F11 act in this run");
    }
    printf(fails ? "app_devkeys: %d FAILED\n" : "app_devkeys: all passed\n", fails);
    return fails ? 1 : 0;
}
