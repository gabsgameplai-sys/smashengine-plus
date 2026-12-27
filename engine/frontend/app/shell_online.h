// shell_online.h — the shell's online pages and its on-screen keyboard (shell_online.c), for shell.c.
#pragma once
#include "shell.h"
#include "uidl.h"

ShellAction online_page(Shell *sh, const ShellSession *ss, UiDrawList *dl);   // SHELL_ONLINE: PLAY LAN
ShellAction host_page(Shell *sh, const ShellSession *ss, UiDrawList *dl);     // SHELL_HOSTROOM
ShellAction join_page(Shell *sh, const ShellSession *ss, UiDrawList *dl);     // SHELL_JOINROOM
ShellAction room_page(Shell *sh, const ShellSession *ss, UiDrawList *dl);     // SHELL_ROOM

// The on-screen keyboard, while a text field is being typed into: shell_osk_input turns this frame's pad input (and a
// click on a key) into typed characters before the page draws; shell_osk_draw draws it over the page.
void shell_osk_input(Shell *sh);
void shell_osk_draw(Shell *sh, UiDrawList *dl);
