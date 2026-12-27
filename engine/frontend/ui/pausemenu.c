// pausemenu.c — the match's pause menu (pausemenu.h). Sim code: the input step reads only the owner's frame and MenuState;
// the draw is the UI's pose (rebuilt every tick, never snapshotted).
#include "pausemenu.h"
#include <string.h>

// --- layout (UI units, 320x180) ---------------------------------------------------------------------

#define PM_X 8.0F         // the panel, low on the left: the pause camera's view stays clear
#define PM_W 112.0F
#define PM_Y 94.0F
#define PM_HEAD 17.0F     // its header (the owner's tag and the title)
#define PM_ROW_H 12.0F
#define PM_ROW_GAP 3.0F
#define PM_PAD 6.0F       // the rows' inset from the panel's sides
#define PM_FOOT 15.0F     // the controls' two lines under the rows (the menu's, the camera's)

static const char *const kRowLabel[PAUSE_ROWS] = { "RESUME", "LAB MODE", "QUIT TO CHARACTER SELECT" };

UiRect pausemenu_row_rect(s32 row, bool lab)
{
    if (row < 0 || row >= PAUSE_ROWS || (!lab && row == PAUSE_ROW_LAB)) return (UiRect){ 0.0F, 0.0F, 0.0F, 0.0F };
    const s32 slot = !lab && row > PAUSE_ROW_LAB ? row - 1 : row;   // (without LAB MODE the rows close up)
    return (UiRect){ PM_X + PM_PAD, PM_Y + PM_HEAD + 4.0F + (f32)slot * (PM_ROW_H + PM_ROW_GAP), PM_W - 2.0F * PM_PAD, PM_ROW_H };
}

s32 pausemenu_row_at(f32 x, f32 y, bool lab)
{
    for (s32 r = 0; r < PAUSE_ROWS; r++)
        if ((lab || r != PAUSE_ROW_LAB) && ui_hit(pausemenu_row_rect(r, lab), x, y)) return r;
    return -1;
}

// --- input ------------------------------------------------------------------------------------------

void pausemenu_open(MenuState *m)
{
    m->pause_row = PAUSE_ROW_RESUME;
}

PauseOutcome pausemenu_step(MenuState *m, const PadFrame *owner, u16 pressed, bool lab)
{
    if ((owner->buttons & PAD_SYS_MASK) == PAD_SYS_MASK) return PAUSE_STAY;   // a system frame is neutral
    if (pressed & (PAD_START | PAD_B)) return PAUSE_RESUME;
    if (pressed & PAD_Z) return PAUSE_QUIT;
    // the rows on the D-pad only: the stick, the C-stick, L / R and X / Y are the pause camera's (pausecam.h)
    s32 row = m->pause_row & PAUSE_ROW_MASK, step = (pressed & PAD_DUP) ? -1 : (pressed & PAD_DDOWN) ? 1 : 0;
    if (row >= PAUSE_ROWS) row = PAUSE_ROW_RESUME;
    if (step) row = (row + step + PAUSE_ROWS) % PAUSE_ROWS;
    if (step && !lab && row == PAUSE_ROW_LAB) row = (row + step + PAUSE_ROWS) % PAUSE_ROWS;   // (no LAB MODE row: passed)
    m->pause_row = (u8)row;
    if (!(pressed & PAD_A)) return PAUSE_STAY;
    switch (row) {
    case PAUSE_ROW_LAB:
        m->pause_lab++;
        m->pause_lab_by = (u8)m->pause_owner;
        return PAUSE_STAY;
    case PAUSE_ROW_QUIT: return PAUSE_QUIT;
    default: return PAUSE_RESUME;
    }
}

// --- draw -------------------------------------------------------------------------------------------

// The shell's palette (app/shell_colors.h shell_colors_default) and its faces: the pause menu looks like the shell's and the
// stage select's menus. Widths are estimates (the stage select's: about uidl_text_w's per capital, Michroma wider), so no
// renderer is asked from the tick.
#define C_PANEL ui_rgba(22, 24, 36, 240)
#define C_FRAME ui_rgba(78, 82, 120, 255)
#define C_BTN ui_rgba(34, 37, 56, 255)
#define C_BTN_FOCUS ui_rgba(60, 68, 110, 255)
#define C_TEXT ui_rgba(232, 232, 242, 255)
#define C_DIM ui_rgba(140, 142, 165, 255)
#define C_ON ui_rgba(110, 210, 130, 255)

static f32 body_w(const char *s, f32 h) { return uidl_text_w(s, h); }

static void body_fit(UiDrawList *dl, f32 x, f32 y, f32 w, f32 h_max, u32 col, const char *s)
{
    f32 h = h_max, tw = body_w(s, 1.0F);
    if (tw * h > w && tw > 0.0F) h = w / tw;
    uidl_text_face(dl, UI_FACE_BODY, x, y + (h_max - h) * 0.5F, h, col, s);
}

void pausemenu_draw(const MenuState *m, UiDrawList *dl, bool lab_on, s32 hover, bool pan, bool lab)
{
    const s32 o = m->pause_owner >= 0 ? m->pause_owner : 0;
    const u32 accent = ui_player_color(o);
    // (no dimming over the match: the player's playtest, 2026-12-20 "remove the slight tint on the pause screen")

    const UiRect last = pausemenu_row_rect(PAUSE_ROWS - 1, lab);
    const f32 ph = last.y + last.h + PM_FOOT - PM_Y;
    uidl_rect(dl, PM_X - 1.0F, PM_Y - 1.0F, PM_W + 2.0F, ph + 2.0F, ui_rgba(0, 0, 0, 90));   // a soft edge
    uidl_rect(dl, PM_X, PM_Y, PM_W, ph, C_PANEL);
    uidl_border(dl, PM_X, PM_Y, PM_W, ph, C_FRAME);
    uidl_rect(dl, PM_X, PM_Y, PM_W, 1.2F, accent);   // the owner's colour along the top

    {   // the header: the owner's tag, then the title
        char tag[4] = { 'P', (char)('1' + o), 0, 0 };
        const f32 th = 4.0F, tw = body_w(tag, th) + 3.0F, ty = PM_Y + 5.5F;
        uidl_rect(dl, PM_X + PM_PAD, ty - 1.2F, tw, th + 2.4F, accent);
        uidl_text_face(dl, UI_FACE_BODY, PM_X + PM_PAD + 1.5F, ty, th, ui_rgba(255, 255, 255, 255), tag);
        uidl_text_face(dl, UI_FACE_TITLE, PM_X + PM_PAD + tw + 3.0F, ty, th, C_TEXT, "PAUSE");
        uidl_line(dl, PM_X + PM_PAD, PM_Y + PM_HEAD, PM_X + PM_W - PM_PAD, PM_Y + PM_HEAD, C_FRAME);
    }
    for (s32 r = 0; r < PAUSE_ROWS; r++) {
        if (!lab && r == PAUSE_ROW_LAB) continue;
        const UiRect b = pausemenu_row_rect(r, lab);
        const bool sel = (m->pause_row & PAUSE_ROW_MASK) == r, hot = hover == r;
        uidl_rect(dl, b.x, b.y, b.w, b.h, sel ? C_BTN_FOCUS : C_BTN);
        uidl_border(dl, b.x, b.y, b.w, b.h, sel ? accent : hot ? C_DIM : C_FRAME);
        if (sel) uidl_rect(dl, b.x, b.y, 1.4F, b.h, accent);
        const f32 h = 4.6F, ty = b.y + (b.h - h) * 0.5F;
        if (r == PAUSE_ROW_LAB) {   // its value on the right: this machine's panel
#if defined(SM_DEV_TOOLS) && SM_DEV_TOOLS
            const char *v = lab_on ? "ON" : "OFF";
#else
            const char *v = "N/A";   // (a room's row: lab mode is not in this build)
#endif
            const f32 vw = body_w(v, h);
            uidl_text_face(dl, UI_FACE_BODY, b.x + b.w - 4.0F - vw, ty, h, lab_on ? C_ON : C_DIM, v);
            body_fit(dl, b.x + 4.0F, ty, b.w - vw - 12.0F, h, sel || hot ? C_TEXT : C_DIM, kRowLabel[r]);
        } else {
            body_fit(dl, b.x + 4.0F, ty, b.w - 8.0F, h, sel || hot ? C_TEXT : C_DIM, kRowLabel[r]);
        }
    }
    {   // the controls, small, under the rows: the menu's, then the camera's (the C-stick's pan where the game has it)
        const char *hint[2] = { "A SELECT    START RESUME    Z QUIT", pan ? "STICK TURN  C MOVE  X/Y ZOOM  L/R PLAYER" : "STICK TURN    X/Y ZOOM    L/R PLAYER" };
        const f32 h = 2.8F;
        for (s32 i = 0; i < 2; i++) {
            f32 w = body_w(hint[i], h), hh = h;
            if (w > PM_W - 4.0F) hh = h * (PM_W - 4.0F) / w, w = PM_W - 4.0F;
            uidl_text_face(dl, UI_FACE_BODY, PM_X + (PM_W - w) * 0.5F, last.y + last.h + 3.0F + (f32)i * 5.5F, hh, C_DIM, hint[i]);
        }
    }
}
