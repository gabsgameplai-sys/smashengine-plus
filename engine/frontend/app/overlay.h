// overlay.h — the local settings as the shell's SETTINGS page shows them (shell.h, FRONTEND §3.10): one table of rows, each in a
// section (a tab of the page) with its label, a one-line explanation and how its value steps. What was the F1 overlay; F1 now
// opens that page.
//
// Sections: VIDEO, AUDIO, NETWORK, FOLDERS, INTERFACE (the UI language), and DEBUG (the developer's layers and
// switches: shown when INTERFACE > DEBUG MODE is on; on by default in developer builds, $SM_SHELL_DEBUG overrides
// the default). VIDEO has SHOW HITBOXES (F4's setting) for everyone. Most rows are cyclers (left / right or A step
// the value); the rest (a text field, a page to open, a path to read) are drawn by the page itself from their kind
// (OverlayKind).
//
// Out of sim: it edits LocalSettings and never the Session.
#pragma once
#include "settings.h"

typedef struct Overlay {
    s32 row;
    bool dirty;        // settings changed since the page opened (saved when it closes)
} Overlay;

// (CONTROLS was a tab until 2026-12-17: its rows were the ports' keyboard halves and pad slots, a concept the shell no longer shows;
// the controls are HOME's devices strip and CONTROLS screen, FRONTEND §3.10 "Controller names")
typedef enum OverlaySection { OV_VIDEO, OV_AUDIO, OV_NETWORK, OV_FOLDERS, OV_INTERFACE, OV_DEBUG, OV_SECTIONS } OverlaySection;
extern const char *const kOverlaySectionNames[OV_SECTIONS];

typedef enum OverlayKind {
    OVK_CYCLE,         // a value stepped by overlay_change
    OVK_PORT,          // the hosted room's UDP port: a text field (the shell's host_port buffer)
    OVK_THEMES_DIR,    // the themes folder: a text field over LocalSettings.themes_dir
    OVK_GAMES,         // the game library: a button to the GAMES page
    OVK_CACHE,         // the import cache's folder (read only)
    OVK_SETTINGS_DIR,  // the settings' folder (read only)
    OVK_INRULE,        // the room's input rules: a summary, and a button to their page (ctlroom.h)
    OVK_STORAGE,       // the cache's use and the portraits' size: a summary, and a button to the STORAGE page (storage.h)
    OVK_MUSIC_PLAYER,  // the music player (SHELL_MUSIC): a button to its page (shell.c)
} OverlayKind;

// The rows of a section, in order (row ids for the calls below), up to cap. Returns the count.
s32 overlay_section_rows(s32 section, s32 *rows, s32 cap);
OverlayKind overlay_kind(s32 row);
// Row `row`'s label and current value, as shown (a non-cycler's value is "").
void overlay_describe(const LocalSettings *s, s32 row, char *label, char *value, size_t n);
// Its one-line explanation.
const char *overlay_help(s32 row);
// The language the settings page is drawn in (0 ENGLISH, 1 PORTUGUES BRASIL), from LocalSettings.ui_lang.
void overlay_set_language(s32 lang);
// A section's name as shown in the current language.
const char *overlay_section_name(s32 section);
// The settings page's own strings (title, hint, BACK, RESET TO DEFAULTS, its message) as shown in the current language.
const char *overlay_chrome(const char *en);
// Step row `row`'s value by d (-1 / +1); marks the settings dirty. Only for OVK_CYCLE rows.
void overlay_change(Overlay *o, LocalSettings *s, s32 row, s32 d);
