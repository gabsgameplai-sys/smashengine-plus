// themeedit.h — writing a theme's [[costume]] rules back into its theme.toml (the skin studio's theme editor,
// FRONTEND §3.18 "Skin studio"). Presentation tooling: nothing here reaches the session.
//
// The rewrite keeps everything that isn't a costume rule byte for byte (the name, background, featured stages,
// sounds, props and their comments); the rules go where the first one was (at the end when there was none), in
// the given order. A rule unchanged from the file's (orig[i] names it, its fields equal) keeps its own text,
// comments included; the others are written plainly. A rule's span is its [costume] / [[costume]] table with the
// comment lines right above its header.
#pragma once
#include "theme.h"

// The rules' file text (heap; free it). orig[i]: the index of rules[i] among the text's own rules (theme_parse's
// order), -1 a new or changed one (orig may be NULL: all written plainly).
char *theme_costume_rewrite(const char *text, const ThemeCostume *rules, const s32 *orig, s32 n);
// One rule as the editor writes it (appended to *out, heap, growing; *len its length).
void theme_costume_format(const ThemeCostume *c, char **out, size_t *len);
// A new theme's text: its name and rules.
char *theme_new_text(const char *name, const ThemeCostume *rules, s32 n);
// Whether two rules say the same.
bool theme_costume_equal(const ThemeCostume *a, const ThemeCostume *b);
