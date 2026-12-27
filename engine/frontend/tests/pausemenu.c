// frontend_pausemenu — the match's pause menu (ui/pausemenu.h), no game data:
//   1. it opens on RESUME; the D-pad steps the rows (wrapping); the stick doesn't (it is the pause camera's);
//   2. A on LAB MODE stays paused and counts it with the owner's stream (the app's toggle); A on RESUME resumes, A on QUIT quits;
//      START and B resume and Z quits from any row; a system frame does nothing;
//   3. the draw: no stroke-font text (every line in the UI faces), no "PAUSED", LAB MODE's ON / OFF from the app's flag;
//   4. the rows' rectangles and the hit test agree.
//
//   build/frontend_pausemenu
#include <stdio.h>
#include <string.h>

#include "ui/pausemenu.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static bool s_lab = true;   // the menu has its LAB MODE row (pausemenu_has_lab)

// One tick of the owner's input with press edges as the session takes them.
static PauseOutcome press(MenuState *m, u16 buttons, s8 sy)
{
    PadFrame in[UI_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    const s32 o = m->pause_owner;
    in[o].buttons = buttons, in[o].sy = sy;
    PauseOutcome r = pausemenu_step(m, &in[o], ui_pressed(m, in, o), s_lab);
    ui_end_tick(m, in, UI_MAX_PLAYERS);
    return r;
}
static s32 row(const MenuState *m) { return m->pause_row & PAUSE_ROW_MASK; }

static bool draw_has(const UiDrawList *dl, const char *text)
{
    for (s32 i = 0; i < dl->count; i++)
        if (dl->cmd[i].kind == UI_CMD_TEXT && !strcmp(dl->cmd[i].text, text)) return true;
    return false;
}

int main(void)
{
    static MenuState m;
    memset(&m, 0, sizeof m);
    m.paused = 1, m.pause_owner = 2;
    pausemenu_open(&m);
    check(row(&m) == PAUSE_ROW_RESUME, "opens on RESUME");

    check(press(&m, PAD_DDOWN, 0) == PAUSE_STAY && row(&m) == PAUSE_ROW_LAB, "D-pad down: LAB MODE");
    check(press(&m, PAD_DDOWN, 0) == PAUSE_STAY && row(&m) == PAUSE_ROW_LAB, "held: no repeat");
    check(press(&m, 0, 0) == PAUSE_STAY && press(&m, PAD_DDOWN, 0) == PAUSE_STAY && row(&m) == PAUSE_ROW_QUIT, "down again: QUIT");
    press(&m, 0, 0);
    check(press(&m, PAD_DDOWN, 0) == PAUSE_STAY && row(&m) == PAUSE_ROW_RESUME, "down from the last row wraps to the first");
    press(&m, 0, 0);
    check(press(&m, PAD_DUP, 0) == PAUSE_STAY && row(&m) == PAUSE_ROW_QUIT, "up from the first row wraps to the last");
    press(&m, 0, 0);
    check(press(&m, 0, 127) == PAUSE_STAY && row(&m) == PAUSE_ROW_QUIT && press(&m, 0, -127) == PAUSE_STAY && row(&m) == PAUSE_ROW_QUIT,
          "the stick moves no row (the camera's)");
    press(&m, 0, 0);
    press(&m, PAD_DUP, 0);
    press(&m, 0, 0);
    check(row(&m) == PAUSE_ROW_LAB, "back on LAB MODE");

    const u8 seq = m.pause_lab;
    check(press(&m, PAD_A, 0) == PAUSE_STAY && m.pause_lab == (u8)(seq + 1) && m.pause_lab_by == 2 && m.paused,
          "A on LAB MODE: stays paused, counted with the owner's stream");
    check(press(&m, PAD_A, 0) == PAUSE_STAY && m.pause_lab == (u8)(seq + 1), "held A: counted once");
    press(&m, 0, 0);
    check(press(&m, PAD_A, 0) == PAUSE_STAY && m.pause_lab == (u8)(seq + 2), "A again: counted again (the app toggles back)");
    press(&m, 0, 0);

    {
        PadFrame sys = pad_sys(PAD_SYS_READY);
        sys.buttons |= PAD_START | PAD_A;
        check(pausemenu_step(&m, &sys, PAD_START | PAD_A, true) == PAUSE_STAY && row(&m) == PAUSE_ROW_LAB, "a system frame does nothing");
    }
    check(press(&m, PAD_Z, 0) == PAUSE_QUIT, "Z quits from any row");
    press(&m, 0, 0);
    check(press(&m, PAD_START, 0) == PAUSE_RESUME, "START resumes");
    press(&m, 0, 0);
    check(press(&m, PAD_B, 0) == PAUSE_RESUME, "B resumes");
    press(&m, 0, 0);
    pausemenu_open(&m);
    check(press(&m, PAD_A, 0) == PAUSE_RESUME, "A on RESUME resumes");
    press(&m, 0, 0);
    press(&m, PAD_DUP, 0);
    press(&m, 0, 0);
    check(press(&m, PAD_A, 0) == PAUSE_QUIT, "A on QUIT quits");
    press(&m, 0, 0);

    static UiDrawList dl;
    dl.count = 0;
    pausemenu_draw(&m, &dl, false, -1, false, true);
    bool faces = true;
    s32 texts = 0;
    for (s32 i = 0; i < dl.count; i++)
        if (dl.cmd[i].kind == UI_CMD_TEXT) texts++, faces &= dl.cmd[i].arg[0] != UI_FACE_STROKE;
    check(texts > 0 && faces, "every line of the menu is in a UI face");
    check(!draw_has(&dl, "PAUSED"), "no placeholder PAUSED");
#if defined(SM_DEV_TOOLS) && SM_DEV_TOOLS
    check(draw_has(&dl, "LAB MODE") && draw_has(&dl, "OFF") && !draw_has(&dl, "ON"), "LAB MODE: OFF with the panel down");
#else
    check(draw_has(&dl, "LAB MODE") && draw_has(&dl, "N/A") && !draw_has(&dl, "OFF"), "LAB MODE (a room's row without lab mode): N/A");
#endif
    check(draw_has(&dl, "P3"), "the owner's tag");
    dl.count = 0;
    pausemenu_draw(&m, &dl, true, -1, true, true);
#if defined(SM_DEV_TOOLS) && SM_DEV_TOOLS
    check(draw_has(&dl, "ON") && !draw_has(&dl, "OFF"), "LAB MODE: ON with the panel up");
#endif

    bool hits = true;
    for (s32 r = 0; r < PAUSE_ROWS; r++) {
        UiRect b = pausemenu_row_rect(r, true);
        hits &= pausemenu_row_at(b.x + b.w * 0.5F, b.y + b.h * 0.5F, true) == r;
    }
    check(hits && pausemenu_row_at(2.0F, 2.0F, true) < 0, "the rows' hit test");

    // Without the LAB MODE row (a build without SM_DEV_TOOLS, a local match): the D-pad passes it, the rows close up.
    s_lab = false;
    pausemenu_open(&m);
    press(&m, 0, 0);
    check(press(&m, PAD_DDOWN, 0) == PAUSE_STAY && row(&m) == PAUSE_ROW_QUIT, "no lab row: down from RESUME is QUIT");
    press(&m, 0, 0);
    check(press(&m, PAD_DUP, 0) == PAUSE_STAY && row(&m) == PAUSE_ROW_RESUME, "no lab row: up from QUIT is RESUME");
    press(&m, 0, 0);
    dl.count = 0;
    pausemenu_draw(&m, &dl, false, -1, false, false);
    check(!draw_has(&dl, "LAB MODE") && draw_has(&dl, "RESUME") && draw_has(&dl, "QUIT TO CHARACTER SELECT"), "no lab row: not drawn");
    {
        const UiRect q = pausemenu_row_rect(PAUSE_ROW_QUIT, false), l = pausemenu_row_rect(PAUSE_ROW_LAB, true);
        check(q.y == l.y && pausemenu_row_at(q.x + q.w * 0.5F, q.y + q.h * 0.5F, false) == PAUSE_ROW_QUIT && pausemenu_row_rect(PAUSE_ROW_LAB, false).w == 0.0F,
              "no lab row: QUIT takes its place");
    }
    s_lab = true;

    printf(s_fail ? "frontend_pausemenu: %d FAILED\n" : "frontend_pausemenu: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
