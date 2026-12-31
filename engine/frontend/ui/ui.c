// ui.c — synced-menu substrate helpers. Sim code: deterministic f32, no libm (see ui.h).
#include "ui.h"

f32 ui_axis(s8 v)
{
    f32 s = (f32)v * (1.0F / (f32)127);
    f32 a = s < 0.0F ? -s : s;
    if (a <= UI_STICK_DEADZONE) return 0.0F;
    a = (a - UI_STICK_DEADZONE) * (1.0F / (1.0F - UI_STICK_DEADZONE));
    if (a > 1.0F) a = 1.0F;
    return s < 0.0F ? -a : a;
}

void ui_move_cursor(MenuState *m, const PadFrame *in, s32 i) { ui_move_cursor_k(m, in, i, 1.0F); }

void ui_move_cursor_k(MenuState *m, const PadFrame *in, s32 i, f32 k)
{
    f32 dx = ui_axis(in[i].sx), dy = ui_axis(in[i].sy);
    if (in[i].buttons & PAD_DLEFT) dx = -1.0F;
    if (in[i].buttons & PAD_DRIGHT) dx = 1.0F;
    if (in[i].buttons & PAD_DUP) dy = 1.0F;
    if (in[i].buttons & PAD_DDOWN) dy = -1.0F;
    f32 x = m->cursor_x[i] + dx * (UI_CURSOR_SPEED * k);
    f32 y = m->cursor_y[i] - dy * (UI_CURSOR_SPEED * k); // stick +y is up, UI +y is down
    if (x < 0.0F) x = 0.0F;
    if (x > UI_SPACE_W) x = UI_SPACE_W;
    if (y < 0.0F) y = 0.0F;
    if (y > UI_SPACE_H) y = UI_SPACE_H;
    m->cursor_x[i] = x;
    m->cursor_y[i] = y;
}

u32 ui_player_color(s32 i)
{
    static const u32 k[UI_MAX_PLAYERS] = {
        0xFF4848E8u, // r | g<<8 | b<<16 | a<<24: (232,72,72)
        0xFFE87848u, // (72,120,232)
        0xFF30D0F0u, // (240,208,48)
        0xFF58C858u, // (88,200,88)
    };
    return k[i & 3];
}
