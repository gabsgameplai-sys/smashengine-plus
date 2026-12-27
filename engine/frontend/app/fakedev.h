// fakedev.h — the mockup's debug overrides for HOME (set from the debug panel, read by the shell): the devices strip
// and the now-playing card.
#pragma once
#include <stdbool.h>

typedef struct FakeDevices {
    bool on;      // draw the counts below instead of the connected devices
    int gc;       // GameCube controllers, 0..4
    int pad;      // generic pads with A B X Y, 0..8
    int ps;       // generic pads with PlayStation symbols, 0..8
    bool keys;    // a keyboard
} FakeDevices;

// The song the game is playing (the game will fill this in; the mockup has no game), and how the card is laid out.
typedef struct FakeNowPlaying {
    bool on;          // a song is playing
    int variant;      // the layout, 0..NP_VARIANTS-1 (shell.c)
    char title[48];
    char artist[48];
    int art_seed;     // the placeholder album art
} FakeNowPlaying;
