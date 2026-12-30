// daynight.c — see daynight.h.
#include "daynight.h"

#include <stdio.h>
#include <string.h>

#include "icons_uiux.h"   // (UI/UX Icons: the sun and the moon)
#include "settings.h"
#include "shellw.h"
#include "theme.h"

// The sun or the moon (UI/UX Icons, solid, regular; icons_uiux.h, tools/art/gen_uiux_icons.py) as filled triangles on a 24x24 box
// centred on cx, cy and `size` units wide.
static void day_night_icon(UiDrawList *dl, f32 cx, f32 cy, bool night, bool lit, f32 size, bool dim)
{
    // (the sun and the moon share one monochrome colour, the moon's)
    u32 col = lit ? ui_rgba(214, 226, 255, 255) : ui_rgba(170, 188, 236, 255);
    if (dim) col = (col & 0x00FFFFFFu) | (0x70u << 24);   // (not the mode now, or read-only: faded)
    const float *v = night ? kUiux_moon : kUiux_sun;
    const s32 n = night ? UIUX_MOON_TRIS : UIUX_SUN_TRIS;
    const f32 k = size / 24.0F, ox = cx - 12.0F * k, oy = cy - 12.0F * k;
    for (s32 i = 0; i < n; i++, v += 6)
        uidl_tri(dl, ox + v[0] * k, oy + v[1] * k, ox + v[2] * k, oy + v[3] * k, ox + v[4] * k, oy + v[5] * k, col, 0);
}

static bool activated(Shell *sh, s32 id, UiRect r)
{
    const bool hit = (sh->clicked && shw_hovered(sh, r)) || (shw_focused(sh, id) && sh->accept);
    if (hit) shell_sfx(sh, UISFX_CLICK);
    return hit;
}

// A small toggle: its stop named `label`, showing `text`, lit when `on`; true when activated (and `can`).
static bool toggle_text(Shell *sh, UiDrawList *dl, UiRect r, const char *label, const char *text, bool on, bool can)
{
    const s32 id = shw_stop(sh, r, label);
    const bool foc = shw_focused(sh, id);
    shw_frame(dl, r, on ? shw_col(SHW_BTN_FOCUS) : can ? shw_col(SHW_BTN) : shw_col(SHW_BTN_OFF),
              foc && can ? shw_col(SHW_ACCENT) : on ? shw_col(SHW_ACCENT) : shw_col(SHW_FRAME));
    const f32 h = r.h * 0.5F;
    const f32 tw = shw_text_w(text, h);
    shw_text(dl, r.x + (r.w - tw) * 0.5F, r.y + (r.h - h) * 0.5F, h, on ? shw_col(SHW_TEXT) : shw_col(SHW_DIM), text);
    return can && activated(sh, id, r);
}
// ... showing its label.
static bool toggle(Shell *sh, UiDrawList *dl, UiRect r, const char *label, bool on, bool can) { return toggle_text(sh, dl, r, label, label, on, can); }

bool daynight_first_night(LocalSettings *ls)
{
    if (ls->night_warned) return false;
    ls->night_warned = true;
    return true;
}

// DAY or NIGHT picked (`night`): the setting before a session, the session's request in one.
static ShellAction pick(Shell *sh, const ShellSession *ss, bool night)
{
    ShellAction act = SHELL_ACT_NONE;
    shell_sfx(sh, UISFX_DAYNIGHT);
    if (ss->night_mode == SHELL_NIGHT_SETTING) sh->ls->night = night, sh->settings.dirty = true;
    else sh->night_to = night, act = SHELL_ACT_NIGHT;
    // (debug mode, $SM_SHELL_DEBUG: every time, and night_warned is left alone, so the popup can be looked at again)
    if (night && (sh->debug || daynight_first_night(sh->ls))) {
        sh->night_popup = true, sh->night_popup_stop = -1;
        shell_sfx(sh, UISFX_WARNING);   // (the warning's sound replaces the press's)
        if (!sh->debug) sh->settings.dirty = true;
        printf("night: the first night's popup (copyright-strike warning) opened\n");
        fflush(stdout);
    }
    return act;
}

// A theme row picked (`i`, a ShellSession.rot_name index): the current theme. Before a session the room's first theme
// (LocalSettings.theme, as HOME's THEME cycler); in a local session or as a room's host the room's, now (SHELL_ACT_THEME).
static ShellAction select_theme(Shell *sh, const ShellSession *ss, s32 i)
{
    const char *name = ss->rot_name[i] ? ss->rot_name[i] : "";
    printf("themes: %s picked as the current theme\n", name);
    fflush(stdout);
    if (ss->night_mode == SHELL_NIGHT_SETTING) {
        snprintf(sh->ls->theme, sizeof sh->ls->theme, "%s", name);
        sh->settings.dirty = true;
        return SHELL_ACT_NONE;
    }
    sh->theme_to = i;
    return SHELL_ACT_THEME;
}

// The theme rotation: SHUFFLE / REPEAT, then a row per theme listed (night-only ones only at night). A row picks its theme as
// the current one (a light ring marks it); the tick box on its right margin, a stop of its own, puts it in or out of the shuffle.
static ShellAction rotation(Shell *sh, const ShellSession *ss, UiDrawList *dl, bool night, f32 x, f32 y, f32 w, f32 bottom)
{
    ShellAction act = SHELL_ACT_NONE;
    if (ss->rot_n <= 0) return act;
    const bool can = ss->night_mode != SHELL_NIGHT_READ;
    const bool repeat = can ? sh->ls->theme_repeat : ss->rot_repeat;
    shw_text(dl, x, y, 2.8F, shw_col(SHW_DIM), can ? "THEMES" : "THEMES (THE HOST'S)");
    y += 4.0F;
    const f32 hw = (w - 2.0F) * 0.5F;
    if (toggle(sh, dl, (UiRect){ x, y, hw, 6.0F }, "SHUFFLE", !repeat, can)) sh->ls->theme_repeat = false, sh->settings.dirty = true;
    if (toggle(sh, dl, (UiRect){ x + hw + 2.0F, y, hw, 6.0F }, "REPEAT", repeat, can)) sh->ls->theme_repeat = true, sh->settings.dirty = true;
    y += 8.0F;
    // the rows listed, and how many of them are in the rotation (the last one can't be taken out; a placeholder is never in it)
    s32 rows[SHELL_ROT_MAX], n = 0, non = 0;
    for (s32 i = 0; i < ss->rot_n && i < SHELL_ROT_MAX; i++) {
        if (((ss->rot_night >> i) & 1u) && !night) continue;
        const bool soon = ((ss->rot_soon >> i) & 1u) != 0;
        const bool on = !soon && (can ? !settings_theme_off(sh->ls, ss->rot_name[i]) : ((ss->rot_on >> i) & 1u) != 0);
        rows[n++] = i, non += on;
    }
    // the list's items: a header where the group changes (research/ui/ship_plan.md "Themes": default, weird, special modes),
    // then the group's rows. -1 - g: group g's header, else a rows[] index
    s32 items[2 * SHELL_ROT_MAX], ni = 0, last_group = -1;
    for (s32 k = 0; k < n; k++) {
        const s32 g = ss->rot_group[rows[k]];
        if (g != last_group) items[ni++] = -1 - g, last_group = g;
        items[ni++] = k;
    }
    const f32 rh = 6.0F, hh = 4.2F, gap = 1.0F;
    const f32 desc_h = 7.0F;   // (room under the list for the focused or hovered row's description)
    const f32 room = bottom - desc_h - y + gap;
    // how many items fit from `from` (headers are shorter than rows)
    s32 fit = 0;
    for (f32 used = 0.0F; sh->rot_scroll + fit < ni; fit++) {
        used += (items[sh->rot_scroll + fit] < 0 ? hh : rh) + gap;
        if (used > room) break;
    }
    const bool scroll = sh->rot_scroll > 0 || sh->rot_scroll + fit < ni;
    if (scroll) {   // (a row for the arrows)
        fit = 0;
        for (f32 used = rh + gap; sh->rot_scroll + fit < ni; fit++) {
            used += (items[sh->rot_scroll + fit] < 0 ? hh : rh) + gap;
            if (used > room) break;
        }
        if (fit < 1) fit = 1;
    }
    if (sh->rot_scroll > ni - fit) sh->rot_scroll = ni - fit;
    if (sh->rot_scroll < 0) sh->rot_scroll = 0;
    if (fit > 1 && sh->rot_scroll + fit <= ni && items[sh->rot_scroll + fit - 1] < 0) fit--;   // (a header last, its rows below: left for the next page)
    const char *desc = NULL;
    UiRect ring = { 0.0F, 0.0F, 0.0F, 0.0F };
    u32 ring_col = 0;
    for (s32 j = sh->rot_scroll; j < ni && j < sh->rot_scroll + fit; j++) {
        if (items[j] < 0) {   // a group's header: its name, small and dim, with a rule after it
            const s32 g = -1 - items[j];
            const char *hn = g >= 0 && g < THEME_GROUPS ? kThemeGroupNames[g] : "";
            const f32 th = 2.2F;
            shw_text(dl, x + 0.5F, y + hh - th - 0.6F, th, shw_col(SHW_DIM), hn);
            const f32 lx = x + 0.5F + shw_text_w(hn, th) + 1.5F;
            if (lx < x + w) uidl_rect(dl, lx, y + hh - 0.6F - th * 0.5F, x + w - lx, 0.25F, shw_col(SHW_FRAME));
            y += hh + gap;
            continue;
        }
        const s32 i = rows[items[j]];
        const char *name = ss->rot_name[i] ? ss->rot_name[i] : "";
        const bool soon = ((ss->rot_soon >> i) & 1u) != 0;   // a planned theme not made yet: COMING SOON, no tick
        const bool on = !soon && (can ? !settings_theme_off(sh->ls, name) : ((ss->rot_on >> i) & 1u) != 0);
        const bool now = ((ss->rot_now >> i) & 1u) != 0;
        const UiRect r = { x, y, w, rh };
        const f32 bz = 6.0F;   // the tick box's zone on the right margin (its own stop: the rest of the row picks the theme)
        const UiRect rr = { r.x, r.y, r.w - bz, rh }, br = { r.x + r.w - bz, r.y, bz, rh };
        char label[SHELL_STOP_LABEL_LEN];
        snprintf(label, sizeof label, "THEME:%s", name);
        const s32 id = shw_stop(sh, rr, label);
        s32 bid = -1;
        if (!soon) {
            snprintf(label, sizeof label, "THEME TICK:%s", name);
            bid = shw_stop(sh, br, label);
        }
        const bool foc = shw_focused(sh, id), bfoc = bid >= 0 && shw_focused(sh, bid);
        if ((foc || bfoc || shw_hovered(sh, r)) && ss->rot_desc[i]) desc = ss->rot_desc[i];
        if (now) {   // the current theme: a light, near-white ring just outside the row (the focus keeps the accent on the frame); drawn
            // after the last row, so no row below covers its bottom side
            ring = (UiRect){ r.x - 0.7F, r.y - 0.7F, r.w + 1.4F, r.h + 1.4F };
            ring_col = can ? ui_rgba(236, 242, 255, 235) : ui_rgba(236, 242, 255, 140);
        }
        shw_frame(dl, r, can && !soon ? shw_col(SHW_BTN) : shw_col(SHW_BTN_OFF), foc && can ? shw_col(SHW_ACCENT) : shw_col(SHW_FRAME));
        const f32 b = 3.4F, bx = r.x + r.w - 1.5F - b, by = r.y + (rh - b) * 0.5F;
        f32 tx = r.x + 1.5F, tr = bx - 1.6F;
        if (soon) {   // no tick box: SOON in its place, the theme out of the shuffle
            const f32 sh_ = 2.0F, sw = shw_text_w("SOON", sh_);
            shw_text(dl, r.x + r.w - 1.5F - sw, r.y + (rh - sh_) * 0.5F, sh_, shw_col(SHW_ACCENT), "SOON");
            tr = r.x + r.w - 1.5F - sw - 1.4F;
        } else {   // the tick box, on the right margin
            uidl_border(dl, bx, by, b, b, can ? shw_col(SHW_TEXT) : shw_col(SHW_DIM));
            if (on) uidl_rect(dl, bx + 0.8F, by + 0.8F, b - 1.6F, b - 1.6F, can ? shw_col(SHW_ACCENT) : shw_col(SHW_DIM));
            if (bfoc && can) uidl_border(dl, bx - 0.8F, by - 0.8F, b + 1.6F, b + 1.6F, shw_col(SHW_ACCENT));
        }
        if ((ss->rot_night >> i) & 1u) {   // night-only: a small moon, left of the box
            day_night_icon(dl, tr - 1.8F, r.y + rh * 0.5F, true, false, 3.6F, false);
            tr -= 4.8F;
        }
        shw_text_fit(dl, tx, r.y + (rh - 2.6F) * 0.5F, tr - tx, 2.6F, on ? shw_col(SHW_TEXT) : shw_col(SHW_FAINT), name);
        if (can && activated(sh, id, rr) && !now) act = select_theme(sh, ss, i), shell_sfx(sh, UISFX_DAYNIGHT);
        if (can && bid >= 0 && activated(sh, bid, br) && !(on && non <= 1)) {   // (the last ticked one stays: the shuffle needs one)
            settings_theme_set_off(sh->ls, name, on);
            sh->settings.dirty = true;
        }
        y += rh + gap;
    }
    if (ring.w > 0.0F) uidl_border_w(dl, ring.x, ring.y, ring.w, ring.h, ring_col, 0.5F);
    if (scroll) {   // (the stops keep their labels for the driver; the buttons show arrows' words short enough for the face)
        const f32 aw = (w - 2.0F) * 0.5F;
        if (toggle_text(sh, dl, (UiRect){ x, y, aw, rh }, "THEMES UP", "UP", false, sh->rot_scroll > 0)) sh->rot_scroll--;
        if (toggle_text(sh, dl, (UiRect){ x + aw + 2.0F, y, aw, rh }, "THEMES DOWN", "DOWN", false, sh->rot_scroll < ni - fit)) sh->rot_scroll++;
        if (sh->wheel_up && shw_hovered(sh, (UiRect){ x, 0.0F, w, bottom })) sh->rot_scroll--;
        if (sh->wheel_down && shw_hovered(sh, (UiRect){ x, 0.0F, w, bottom })) sh->rot_scroll++;
        y += rh + gap;
    }
    if (desc)   // the focused or hovered row's line about it (a placeholder's "coming soon")
        shw_wrapped(dl, x + 0.5F, y + 0.8F, w - 1.0F, 2.2F, shw_col(SHW_DIM), desc, 2);
    return act;
}

ShellAction daynight_panel(Shell *sh, const ShellSession *ss, UiDrawList *dl)
{
    ShellAction act = SHELL_ACT_NONE;
    // (no night pack on this machine: day only, LocalSettings.night left as it is in the file; no pair at all, the list in its place)
    const bool night = !ss->no_night_pack && (ss->night_mode == SHELL_NIGHT_SETTING ? sh->ls->night : ss->night);
    const bool can = ss->night_mode != SHELL_NIGHT_READ;   // (a room's guests and spectators only see the shared value)
    const bool blocked = ss->night_block && ss->night_block[0];   // (the host's NIGHT while someone in the room lacks the pack)
    f32 list_y = 19.0F;
    for (s32 k = 0; k < 2 && !ss->no_night_pack; k++) {   // DAY, then NIGHT, on the window's top right edge
        const bool is_night = k == 1, on = is_night == night, can_k = can && !(is_night && blocked);
        const UiRect r = { 290.0F + 13.0F * (f32)k, 5.0F, 11.0F, 11.0F };
        const s32 id = shw_stop(sh, r, is_night ? "NIGHT" : "DAY");
        const bool foc = shw_focused(sh, id);
        shw_frame(dl, r, !can_k ? shw_col(SHW_BTN_OFF) : foc ? shw_col(SHW_BTN_FOCUS) : shw_col(SHW_BTN),
                  on ? shw_col(SHW_ACCENT) : foc && can_k ? shw_col(SHW_ACCENT) : shw_col(SHW_FRAME));
        if (on) uidl_border(dl, r.x - 0.6F, r.y - 0.6F, r.w + 1.2F, r.h + 1.2F, shw_col(SHW_ACCENT));   // (the mode now: a second ring)
        day_night_icon(dl, r.x + r.w * 0.5F, r.y + r.h * 0.5F, is_night, on && can_k, 8.0F, !on || !can_k);
        if (can_k && !on && activated(sh, id, r)) act = pick(sh, ss, is_night);
    }
    if (ss->no_night_pack) list_y = 5.0F;
    else if (blocked) {   // who keeps the room at day, under the pair (right-aligned to it)
        const f32 th = 2.2F, tw = shw_text_w(ss->night_block, th);
        shw_text(dl, 314.0F - tw, 17.2F, th, shw_col(SHW_DIM), ss->night_block);
        list_y = 21.0F;
    }
    sh->rot_c0 = dl->count, sh->rot_s0 = sh->nstops;
    // The list rests hidden outside a session (shell.c side_fade): while it is hidden or still fading in, a click or A on it only
    // reveals it (the hover or the focus has done that already), and nothing under it is hit: it overlaps no other control.
    const bool gate = !ss->running && sh->side_alpha[2] < 0.6F;
    const bool g_click = sh->clicked, g_accept = sh->accept, g_up = sh->wheel_up, g_down = sh->wheel_down;
    if (gate) sh->clicked = sh->accept = sh->wheel_up = sh->wheel_down = false;
    const ShellAction ract = rotation(sh, ss, dl, night, 246.0F, list_y, 68.0F, 168.0F);   // (down to the build line)
    if (gate) sh->clicked = g_click, sh->accept = g_accept, sh->wheel_up = g_up, sh->wheel_down = g_down;
    return act != SHELL_ACT_NONE ? act : ract;
}

void daynight_hold(Shell *sh, DaynightHeld *h)
{
    *h = (DaynightHeld){ sh->mouse_moved, sh->clicked, sh->accept, sh->back, sh->enter, sh->alt, sh->wheel_up, sh->wheel_down, sh->mouse_down,
                         sh->nav_dy, sh->nav_dx, sh->page, sh->key };
    sh->mouse_moved = sh->clicked = sh->accept = sh->back = sh->enter = sh->alt = sh->wheel_up = sh->wheel_down = sh->mouse_down = false;
    sh->nav_dy = sh->nav_dx = sh->page = sh->key = 0;
    if (sh->night_popup_stop >= 0) sh->focus = sh->night_popup_stop, sh->focus_hidden = false;   // (the popup's OK keeps the focus)
}

void daynight_popup(Shell *sh, const DaynightHeld *h, UiDrawList *dl)
{
    sh->mouse_moved = h->mouse_moved, sh->clicked = h->clicked, sh->accept = h->accept, sh->back = h->back, sh->enter = h->enter;
    uidl_rect(dl, -200.0F, -200.0F, 720.0F, 580.0F, ui_rgba(0, 0, 0, 150));   // (HOME dimmed under it, past the visible edges)
    const UiRect p = { 92.0F, 50.0F, 136.0F, 66.0F };
    shw_frame(dl, p, shw_col(SHW_PANEL), shw_col(SHW_ACCENT));
    day_night_icon(dl, p.x + 8.0F, p.y + 8.0F, true, true, 9.0F, false);
    shw_title(dl, p.x + 15.0F, p.y + 4.5F, 6.0F, shw_col(SHW_TEXT), "NIGHT MODE");
    shw_wrapped(dl, p.x + 5.0F, p.y + 16.0F, p.w - 10.0F, 3.2F, shw_col(SHW_TEXT),
                "NIGHT MODE TURNS ON MEMEY FEATURES AND MUSIC THAT CAN GET A STREAM COPYRIGHT-STRUCK.", 3);
    shw_wrapped(dl, p.x + 5.0F, p.y + 31.0F, p.w - 10.0F, 3.2F, shw_col(SHW_DIM),
                "STREAMING? TURN THE MUSIC DOWN WITH THE MUSIC SLIDER (BOTTOM LEFT), OR SWITCH BACK TO DAY.", 3);
    const bool slider = sh->music_rect[2] > 0.0F;
    if (slider) {   // the MUSIC slider, ringed, and a line from the popup to it
        const f32 *m = sh->music_rect;
        uidl_border_w(dl, m[0] - 1.0F, m[1] - 1.0F, m[2] + 2.0F, m[3] + 2.0F, shw_col(SHW_ACCENT), 0.8F);
        const f32 ax = p.x, ay = p.y + p.h - 4.0F, bx = m[0] + m[2] + 1.5F, by = m[1] + m[3] * 0.5F;
        const s32 c0 = dl->count;   // (the line and its head: one layer, no darker overlap where they meet in a see-through accent)
        uidl_line_w(dl, ax, ay, bx + 2.0F, by, shw_col(SHW_ACCENT), 0.6F);
        uidl_tri(dl, bx, by, bx + 3.2F, by - 1.6F, bx + 3.2F, by + 1.6F, shw_col(SHW_ACCENT), 0);
        uidl_layer(dl, c0, (u32)c0 + 1u);
    }
    const UiRect ok = { p.x + p.w * 0.5F - 16.0F, p.y + p.h - 12.0F, 32.0F, 8.0F };
    const s32 before = sh->nstops;
    const bool hit = shw_button(sh, dl, ok, "OK", true);
    sh->night_popup_stop = before;
    sh->focus = before, sh->focus_hidden = false;   // (the popup holds the focus: HOME's stops are inert under it)
    if (hit || sh->back) {
        sh->night_popup = false;
        sh->back = false;   // (B closes the popup, nothing else)
        printf("night: the first night's popup closed\n");
        fflush(stdout);
    }
}
