// themelook.h — per-theme overrides of the character select's look and style (FRONTEND 3.13 "Per-theme look").
//
// Three tiers shape the select screen: the background preset (data/css/bg), the look (data/css/look.toml, look.h) and
// the style (data/css/style.txt, CssStyle). The look and the style are global files; a theme's folder may hold
// look.toml (the look's own format) and style.txt (the style's: `key = value` lines) whose keys replace the global
// ones while that theme is active, and only then. The effective look and style are rebuilt from the global files on every
// theme change, so nothing leaks from one theme to the next.
//
// Pure C, no GL: tested headless (app/tests/themelook.c). Local presentation only: nothing here is synced.
#ifndef THEMELOOK_H
#define THEMELOOK_H

#include "look.h"

enum { CSS_TH_LOOK = 1, CSS_TH_STYLE = 2 };   // the two tiers a save or a reset covers (a bit mask)

typedef struct ThemeLook {
    char look_path[1024], style_path[1024];   // the global files
    CssLook glook;                 // the global look (the file's)
    CssStyle gstyle;               // the global style (defaults where the file is missing)
    char dir[512], name[64];       // the active theme's folder and name ("": none)
    CssLook over;                  // its look overrides as saved (sparse)
    CssStyle sover;                // its style overrides as saved (the keys in sset)
    u32 sset;                      // bit per style key
    CssLook snap_look;             // the effective values when last applied or saved: what an edit is measured from
    CssStyle snap_style;
} ThemeLook;

// The style's key names, in the order of the bit masks.
s32 css_style_key_count(void);
f32 *css_style_key_ptr(CssStyle *st, s32 i);
const f32 *css_style_key_cptr(const CssStyle *st, s32 i);
// Style files: write the keys of `mask` (a bit per key; all ones: every key); read a file over `st`, returning the keys it
// named (0 and `st` untouched: no file).
bool css_style_write_file(const CssStyle *st, u32 mask, const char *path, const char *what);
u32 css_style_read_file(CssStyle *st, const char *path);

// Read the global files (a missing one: the defaults), no theme active, `eff` / `est` the effective values.
void themelook_init(ThemeLook *t, const char *look_path, const char *style_path, CssLook *eff, CssStyle *est);
// A theme became active (dir "": none; the global values alone): its files are read and the effective values rebuilt.
void themelook_set_theme(ThemeLook *t, const char *dir, const char *name, CssLook *eff, CssStyle *est);
// The keys the theme's saved overrides name, and the keys whose effective value differs from the global one (saved or being edited).
bool themelook_look_marked(const ThemeLook *t, s32 k);
bool themelook_style_marked(const ThemeLook *t, s32 i);
bool themelook_look_differs(const ThemeLook *t, const CssLook *eff, s32 k);
bool themelook_style_differs(const ThemeLook *t, const CssStyle *est, s32 i);
// Save the keys of the effective values that differ from the global ones into the theme's folder (a file with nothing to
// say is removed). which: CSS_TH_LOOK, CSS_TH_STYLE.
bool themelook_save_theme(ThemeLook *t, const CssLook *eff, const CssStyle *est, s32 which, char *err, size_t en);
// Save the edits made since the theme was applied (or last saved) to the global files. The theme keeps the overrides it had
// that weren't edited, and drops the ones that now equal the global value.
bool themelook_save_global(ThemeLook *t, const CssLook *eff, const CssStyle *est, s32 which, char *err, size_t en);
// The theme's override files removed (which) and the effective values rebuilt.
void themelook_reset(ThemeLook *t, s32 which, CssLook *eff, CssStyle *est);
// The files read again: the edits not saved are dropped.
void themelook_reload(ThemeLook *t, CssLook *eff, CssStyle *est);

#endif
