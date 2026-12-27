// shellcap.h — the device screen's controller capture (FRONTEND §3.10 "The device screen"). SDL-free, so it is unit
// tested (engine/frontend/tests/shellcap.c); the shell keeps one and routes its input through it.
//
// While the live display is captured, the pad's buttons only light the display: its D-pad, A, B, shoulders and west
// button never reach the menu. START releases it (and captures again when pressed outside capture); a click outside
// the panel, or the keyboard moving the focus, releases it as well. The mouse and keyboard are never blocked.
#pragma once
#include <stdbool.h>

typedef struct ShellCapture {
    bool on;
} ShellCapture;

typedef enum ShellCapEvent {
    SHCAP_PAD_NAV,      // a pad's menu input (D-pad, A, B, shoulders, west)
    SHCAP_PAD_START,    // a pad's START
    SHCAP_ACTIVATE,     // A / Enter / a click on the live panel
    SHCAP_CLICK_OUT,    // a click anywhere but the panel
    SHCAP_KEY_NAV,      // the keyboard moved the focus (Tab, up, down)
    SHCAP_OPEN_MOUSE,   // the screen was opened with a mouse click on a pad
    SHCAP_OPEN_OTHER,   // ... or any other way (a pad, the keyboard, a script)
    SHCAP_LEAVE         // the screen closed, the device vanished, or it is not a pad
} ShellCapEvent;

// Applies the event; true when the menu should see it, false when the capture swallowed it.
bool shellcap_event(ShellCapture *c, ShellCapEvent e);
