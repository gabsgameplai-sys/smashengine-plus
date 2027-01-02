// devkeys.c — the developer keys' gate (devkeys.h).
#include "devkeys.h"

#include <SDL3/SDL_stdinc.h>
#include <string.h>

bool devkeys_resolve(bool dev_build, const char *env)
{
    if (env && !strcmp(env, "0")) return false;   // (SM_DEV_KEYS=0: off in any build, a developer's look at a player's run)
    return dev_build || (env && env[0]);
}

bool devkeys_on(void)
{
    static int on = -1;   // (read once: the environment of the app's start)
    if (on < 0) {
#if defined(SM_DEV_TOOLS) && SM_DEV_TOOLS
        const bool dev = true;
#else
        const bool dev = false;
#endif
        on = devkeys_resolve(dev, SDL_getenv("SM_DEV_KEYS")) ? 1 : 0;
    }
    return on != 0;
}

bool devkeys_is_dev(SDL_Scancode sc, SDL_Keymod mod)
{
    switch (sc) {
    case SDL_SCANCODE_F2:    // rewind; Shift: P2's CPU
    case SDL_SCANCODE_F3:    // the inspector; Shift: P3's CPU
    case SDL_SCANCODE_F5:    // the inspector's pause
    case SDL_SCANCODE_F6:    // ... and step
    case SDL_SCANCODE_F7:    // the debug framing
    case SDL_SCANCODE_F8:    // the playtest's place, Shift / Ctrl: the rotating opponents
    case SDL_SCANCODE_F9:    // the playtest's marker, Shift / Ctrl: its sound
    case SDL_SCANCODE_F10:   // every CPU
    case SDL_SCANCODE_F12:   // the playtest's speed
        return true;
    case SDL_SCANCODE_F4: return (mod & SDL_KMOD_SHIFT) != 0;   // (Shift+F4: P4's CPU; F4 alone is the hitbox display, everyone's)
    case SDL_SCANCODE_F11: return (mod & (SDL_KMOD_SHIFT | SDL_KMOD_CTRL)) != 0;   // (Shift / Ctrl+F11: the performance overlay, perfhud.h; F11 alone fullscreen)
    default: return false;
    }
}
