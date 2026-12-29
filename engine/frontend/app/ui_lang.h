// ui_lang.h — the interface's English <-> portugues brasil strings.
//
// The whole shell UI draws through one text funnel (shell.c: shtxt_face), so one lookup there translates
// every label, row name, help line and message the interface shows, in whatever language the user picked
// on SETTINGS > INTERFACE. A string that is not in the table (a character's or stage's name, a value the
// user typed, a file name) is drawn exactly as it came in: names and user data are never translated.
#pragma once

// The interface language: 0 ENGLISH, 1 PORTUGUES BRASIL (LocalSettings.ui_lang).
void ui_lang_set(int lang);

// The translation of s in the current interface language, or s itself when there is none.
const char *ui_tr(const char *s);