// devkeys.h — the developer keys' gate (FRONTEND §5.20 "Developer tools and the release build", the player's decision of
// 2026-12-28: players pressed these keys by accident).
//
// The developer keys are F2 (rewind), F3 (the inspector), F5 / F6 (the inspector's pause and step), F7 (the debug framing) and the
// playtest router's keys (F8, Shift / Ctrl+F8, F9, Shift / Ctrl+F9, Shift+F2..F4, F10, F12 with any modifiers: docs/PLAYTEST.md)
// and the performance overlay's (Shift+F11 cycles it, Ctrl+F11 zeroes its counters: perfhud.h; they also act in a run started with
// $SM_PERF_HUD set, a player's machine chasing a stutter).
// They act in a developer build (SM_DEV_TOOLS) and, in any other build, only when $SM_DEV_KEYS=1 was set when the app started
// ($SM_DEV_KEYS=0 turns them off in a developer build too: what a player's run does, for a look or a capture). The
// same gate shows the settings' DEBUG tab and lets the settings those keys and that tab change (game_camera, the debug layers, the
// portrait test effect) take effect; a run without it uses their defaults, so a player who once pressed F7 is not stuck with it.
// The HUD's placeholder text (the tick counter, the key hint: hud.c hud_build) shows only with them too.
// Everyone keeps F1 (settings), F4 (the hitbox display) and F11 (fullscreen). The playtest notes' push-to-talk follows
// SM_PLAYTEST_NOTES (notes.h), not this gate.
#pragma once
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_scancode.h>
#include <stdbool.h>

// Whether a run of a build with (dev_build) or without the developer tools, started with this $SM_DEV_KEYS value (NULL: unset),
// has the developer keys: "0" never; else a developer build always, any other only with "1" (any value but empty).
bool devkeys_resolve(bool dev_build, const char *env);
// This run's answer: devkeys_resolve for this build and $SM_DEV_KEYS, read once at the first call (the app calls it at start).
bool devkeys_on(void);
// The key, with these modifiers held, is a developer key (the list above). F1, F4 alone (or with Ctrl / Alt) and F11 alone (or with Alt) are not.
bool devkeys_is_dev(SDL_Scancode sc, SDL_Keymod mod);
// Whether a key event may act in a run whose developer keys are `on`: every key when they are, else only the players' keys.
static inline bool devkeys_allowed(bool on, SDL_Scancode sc, SDL_Keymod mod) { return on || !devkeys_is_dev(sc, mod); }
