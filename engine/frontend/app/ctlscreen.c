// ctlscreen.c — see ctlscreen.h.
#include "ctlscreen.h"

#include <stdio.h>
#include <string.h>

#include "settings.h"
#include "shellw.h"

static struct {
    char dir[1024];
    // the edit session
    bool on;
    CtlPos pos;              // CPOS_NONE: no device (the command line's screen)
    CtlDevType type;
    char name[CTLN_LEN];     // "" unnamed
    CtlProfile lay;
    bool dirty;              // unnamed changes not kept anywhere yet
    bool armed;              // a close was refused once: the next one discards
    char err[300];           // the layout's file didn't read (the defaults are shown)
    // the name entry
    bool entry, entry_leaving;
    char buf[16];
    // the names (re-read when stale)
    char names[CTLN_MAX][CTLN_LEN];
    s32 n, list_age;
    // the screen
    s32 tab, copy_to;
    bool del;                // DELETE's confirmation is open
    ShellScreen back_to;
    const SmInputRule *room;
    bool changed;
} S = { .tab = CTLP_TAB_ALL, .copy_to = CTLP_TAB_GAME(MGAME_MELEE), .back_to = SHELL_HOME };

static void need_dir(void)
{
    if (!S.dir[0]) settings_dir(S.dir, sizeof S.dir);
}

s32 ctlnames_list(Shell *sh, char names[][CTLN_LEN], s32 max)
{
    (void)sh;
    need_dir();
    if (S.list_age <= 0) S.n = ctln_list(S.dir, S.names, CTLN_MAX), S.list_age = 30;
    S.list_age--;
    const s32 n = S.n < max ? S.n : max;
    memcpy(names, S.names, (size_t)n * CTLN_LEN);
    return n;
}

static void relist(void) { S.list_age = 0; }

// The session's layout from its name (or the defaults), nothing unsaved.
static void load(void)
{
    need_dir();
    S.err[0] = 0;
    if (S.name[0]) ctln_load(S.dir, S.name, S.type, &S.lay, S.err, sizeof S.err);
    else ctlp_init(&S.lay, "");
    S.dirty = S.armed = false;
}

void ctledit_begin(Shell *sh, CtlPos pos, CtlDevType type)
{
    if (S.on && ctlpos_eq(S.pos, pos) && S.type == type) return;
    need_dir();
    S.on = true, S.pos = pos, S.type = type, S.entry = false, S.del = false;
    if (ctlpos_valid(pos)) snprintf(S.name, sizeof S.name, "%s", ctlpos_name(&sh->ls->names, pos));
    else {   // (no device: the first name, else unnamed)
        char names[CTLN_MAX][CTLN_LEN];
        const s32 n = ctlnames_list(sh, names, CTLN_MAX);
        bool keep = false;
        for (s32 i = 0; i < n; i++) keep |= !strcmp(names[i], S.name);
        if (!keep) snprintf(S.name, sizeof S.name, "%s", n ? names[0] : "");
    }
    load();
}

bool ctledit_on(CtlPos pos) { return S.on && ctlpos_eq(S.pos, pos); }
CtlProfile *ctledit_layout(void) { return &S.lay; }
const char *ctledit_name(void) { return S.name; }

void ctledit_touch(Shell *sh)
{
    if (!S.name[0]) {
        S.dirty = true, S.armed = false;
        return;
    }
    char err[300];
    if (ctln_save(S.dir, S.name, S.type, &S.lay, err, sizeof err) != 0) shell_message(sh, err);
    S.changed = true;
}

static void open_entry(Shell *sh, bool leaving)
{
    S.entry = true, S.entry_leaving = leaving;
    S.buf[0] = 0;
    sh->focus = 0;
    sh->editing = 0;   // (the name field is the panel's first stop: typing starts at once; a pad gets the on-screen keyboard)
}

bool ctledit_leave(Shell *sh)
{
    if (!S.on || S.name[0] || !S.dirty) return true;
    if (!S.armed) {
        S.armed = true;
        open_entry(sh, true);
        return false;
    }
    load();   // (the second close: the changes go)
    shell_message(sh, "CHANGES DISCARDED");
    return true;
}

void ctledit_new_name(Shell *sh) { open_entry(sh, false); }

void ctlnames_assign(Shell *sh, CtlPos pos, const char *name)
{
    if (ctlpos_valid(pos) && !ctlpos_set_name(&sh->ls->names, pos, name)) {
        shell_message(sh, "TOO MANY NAMED CONTROLLERS: UNSET ONE FIRST");
        return;
    }
    settings_save(sh->ls);   // (at once: HOME has no page to leave)
    S.changed = true;
    if (S.on && ctlpos_eq(S.pos, pos)) {
        snprintf(S.name, sizeof S.name, "%s", name ? name : "");
        load();
    }
}

// The name entry's OK: a new name holding the layouts the position plays with now (this type's as edited), put on the position.
static bool finish_entry(Shell *sh)
{
    char name[CTLN_LEN], err[300];
    ctln_clean(S.buf, name);
    if (!ctln_ok(name)) {
        shell_message(sh, "A NAME: 1 TO 4 LETTERS OR DIGITS");
        return false;
    }
    if (ctln_exists(S.dir, name)) {
        shell_message(sh, "THAT NAME EXISTS: PICK IT FROM THE NAME LIST, OR TYPE ANOTHER");
        return false;
    }
    CtlProfile from[CTLD_TYPES];
    for (s32 t = 0; t < CTLD_TYPES; t++) {
        if (t == (s32)S.type) from[t] = S.lay;
        else if (!S.name[0] || ctln_load(S.dir, S.name, (CtlDevType)t, &from[t], err, sizeof err) != 0) ctlp_init(&from[t], "");
    }
    if (ctln_create(S.dir, name, from, err, sizeof err) != 0) {
        shell_message(sh, err);
        return false;
    }
    relist();
    if (ctlpos_valid(S.pos)) ctlnames_assign(sh, S.pos, name);
    snprintf(S.name, sizeof S.name, "%s", name);
    load();
    S.changed = true;
    char m[64];
    snprintf(m, sizeof m, "%s MADE", name);
    shell_message(sh, m);
    return true;
}

s32 ctledit_modal(Shell *sh, UiDrawList *dl)
{
    if (!S.entry) return 0;
    uidl_rect(dl, -200.0F, -200.0F, 720.0F, 580.0F, ui_rgba(0, 0, 0, 140));   // (the page dimmed under it)
    const UiRect p = { 85.0F, 40.0F, 150.0F, 58.0F };
    shw_frame(dl, p, shw_col(SHW_PANEL), shw_col(SHW_ACCENT));
    shw_title(dl, p.x + 4.0F, p.y + 4.0F, 5.0F, shw_col(SHW_TEXT), S.entry_leaving ? "NAME YOUR CHANGES" : "NEW NAME");
    char pt[64];
    if (ctlpos_valid(S.pos)) ctlpos_title(S.pos, pt, sizeof pt);
    else snprintf(pt, sizeof pt, "NO DEVICE");
    char line[160];
    snprintf(line, sizeof line, S.entry_leaving ? "TO KEEP THEM, NAME THIS %s LAYOUT (%s). CLOSE AGAIN TO DISCARD THEM"
                                                : "1 TO 4 LETTERS OR DIGITS, FOR %s LAYOUTS (%s)", ctld_type_title(S.type), pt);
    shw_wrapped(dl, p.x + 4.0F, p.y + 12.0F, p.w - 8.0F, 2.8F, shw_col(SHW_DIM), line, 2);
    shw_textfield(sh, dl, (UiRect){ p.x + 4.0F, p.y + 22.0F, p.w - 8.0F, 9.0F }, "NAME", S.buf, sizeof S.buf);
    {   // (upper case letters and digits, 4 at most: cleaned as typed)
        char c[CTLN_LEN];
        ctln_clean(S.buf, c);
        snprintf(S.buf, sizeof S.buf, "%s", c);
    }
    const bool typed_enter = sh->editing < 0 && sh->enter && !sh->esc;
    if (shw_button(sh, dl, (UiRect){ p.x + 4.0F, p.y + 36.0F, 66.0F, 9.0F }, "OK", S.buf[0] != 0) || (typed_enter && S.buf[0])) {
        if (finish_entry(sh)) {
            S.entry = false, sh->editing = -1;
            return S.entry_leaving ? 2 : 1;
        }
        return 1;
    }
    if (shw_button(sh, dl, (UiRect){ p.x + p.w - 70.0F, p.y + 36.0F, 66.0F, 9.0F }, S.entry_leaving ? "DISCARD" : "CANCEL", true) ||
        sh->back || sh->esc) {   // (Esc while typing too: a close; a pad's B on the on-screen keyboard is its DONE)
        sh->back = sh->esc = false;
        S.entry = false, sh->editing = -1;
        if (S.entry_leaving) {   // (the second close: discard and leave)
            load();
            shell_message(sh, "CHANGES DISCARDED");
            return 2;
        }
        return 1;
    }
    shw_text_fit(dl, p.x + 4.0F, p.y + 49.0F, p.w - 8.0F, 2.4F, shw_col(SHW_FAINT), "A PAD: THE ON-SCREEN KEYBOARD.  ENTER OR OK: DONE");
    return 1;
}

void ctlscreen_open(Shell *sh)
{
    need_dir();
    S.back_to = sh->open && sh->screen == SHELL_DEVICE ? SHELL_DEVICE : SHELL_HOME;
    if (!S.on || S.back_to == SHELL_HOME) ctledit_begin(sh, (CtlPos){ 0 }, S.on ? S.type : CTLD_GC);
    S.del = false;
    relist();
    shell_open(sh, SHELL_CONTROLS);
}

ShellScreen ctlscreen_return_screen(void) { return S.back_to; }

bool ctlscreen_take_changed(void)
{
    bool c = S.changed;
    S.changed = false;
    return c;
}

void ctlscreen_set_tab(s32 tab)
{
    if (tab >= 0 && tab < CTLP_TABS) S.tab = tab;
}

void ctlscreen_set_room_rule(const SmInputRule *r) { S.room = r; }

// --- widgets -----------------------------------------------------------------------------------------------------------------

bool ctlw_tabs(Shell *sh, UiDrawList *dl, UiRect r, s32 *tab)
{
    const s32 old = *tab;
    if (sh->page) *tab = ((*tab + sh->page) % CTLP_TABS + CTLP_TABS) % CTLP_TABS;
    const f32 w = r.w / (f32)CTLP_TABS;
    for (s32 t = 0; t < CTLP_TABS; t++) {
        UiRect c = { r.x + w * (f32)t, r.y, w - 1.0F, r.h };
        const s32 id = shw_stop(sh, c, ctlt_tab_title(t));
        const bool foc = shw_focused(sh, id), on = t == *tab;
        shw_frame(dl, c, on ? shw_col(SHW_BTN_FOCUS) : foc ? shw_col(SHW_BTN) : shw_col(SHW_PANEL),
                  on || foc ? shw_col(SHW_ACCENT) : shw_col(SHW_FRAME));
        if (on) uidl_rect(dl, c.x, c.y + c.h - 0.8F, c.w, 0.8F, shw_col(SHW_ACCENT));
        const char *s = ctlt_tab_title(t);
        f32 h = r.h * 0.48F, tw = shw_sub_w(s, h);
        if (tw > c.w - 2.0F) h *= (c.w - 2.0F) / tw, tw = c.w - 2.0F;
        shw_sub(dl, c.x + (c.w - tw) * 0.5F, c.y + (c.h - h) * 0.5F, h, on ? shw_col(SHW_ACCENT) : foc ? shw_col(SHW_TEXT) : shw_col(SHW_DIM), s);
        if (shw_clicked(sh, c) || (foc && (sh->accept || sh->nav_dx))) *tab = foc && sh->nav_dx ? ((t + sh->nav_dx) % CTLP_TABS + CTLP_TABS) % CTLP_TABS : t;
    }
    return *tab != old;
}

// A small square reset button (the override's x) at the right end of a row; true when taken.
static bool reset_x(Shell *sh, UiDrawList *dl, UiRect row, const char *what)
{
    char lab[SHELL_STOP_LABEL_LEN];
    snprintf(lab, sizeof lab, "RESET %s", what);
    const f32 s = row.h - 1.6F;
    UiRect x = { row.x + row.w - s - 0.8F, row.y + 0.8F, s, s };
    const s32 id = shw_stop(sh, x, lab);
    const bool foc = shw_focused(sh, id);
    shw_frame(dl, x, foc ? shw_col(SHW_BTN_FOCUS) : shw_col(SHW_BTN), foc ? shw_col(SHW_ACCENT) : shw_col(SHW_FRAME));
    const f32 m = s * 0.28F;
    const u32 c = foc ? shw_col(SHW_ACCENT) : shw_col(SHW_DIM);
    const s32 c0 = dl->count;   // (the cross: one layer, so a see-through theme colour has no darker dot where its strokes meet)
    uidl_line(dl, x.x + m, x.y + m, x.x + s - m, x.y + s - m, c);
    uidl_line(dl, x.x + s - m, x.y + m, x.x + m, x.y + s - m, c);
    uidl_layer(dl, c0, (u32)c0 + 1u);
    return shw_clicked(sh, x) || (foc && sh->accept);
}

// One editable value row: name on the left, the value on the right; a game tab shows inheritance. Returns the new value to set,
// -1 unchanged, -2 reset (the override dropped).
static s32 value_row(Shell *sh, UiDrawList *dl, UiRect r, const CtlProfile *p, s32 tab, CtlField f, const char *label, f32 split,
                     const char *locked)
{
    // (a field the All games tab doesn't show, Brawl's SHIELD, isn't "from All games": its unset value is the default)
    const bool game_tab = tab != CTLP_TAB_ALL, over = ctlp_overridden(p, tab, f), inherited = game_tab && !over && ctlt_row(CTLP_TAB_ALL, f);
    const s32 v = ctlp_get(p, tab, f);
    UiRect body = r;
    if (over) body.w -= r.h;   // (room for the x)
    const s32 id = shw_stop(sh, body, label);
    const bool foc = shw_focused(sh, id);
    shw_frame(dl, r, foc ? shw_col(SHW_BTN_FOCUS) : shw_col(SHW_BTN), foc ? shw_col(SHW_ACCENT) : shw_col(SHW_FRAME));
    if (over) uidl_rect(dl, r.x, r.y, 0.9F, r.h, shw_col(SHW_ACCENT));   // (an override: highlighted)
    const f32 th = r.h * 0.5F > 3.2F ? 3.2F : r.h * 0.5F, ty = r.y + (r.h - th) * 0.5F;
    shw_text_fit(dl, r.x + 2.0F, ty, r.w * split - 3.0F, th, foc ? shw_col(SHW_TEXT) : shw_col(SHW_DIM), label);
    char val[96], shown[128];
    if (locked) snprintf(shown, sizeof shown, "%s", locked);
    else {
        ctlt_value_text(tab, f, v, val, sizeof val);
        snprintf(shown, sizeof shown, inherited ? "%s  - ALL GAMES" : "%s", val);
    }
    const u32 vc = locked ? shw_col(SHW_FAINT) : over ? shw_col(SHW_ACCENT) : inherited ? shw_col(SHW_FAINT) : shw_col(SHW_TEXT);
    shw_text_fit(dl, r.x + r.w * split, ty, body.x + body.w - r.x - r.w * split - 1.5F, th, vc, shown);
    s32 out = -1;
    if (over && reset_x(sh, dl, r, label)) out = -2;
    if (locked) return -1;
    if (foc && sh->alt && game_tab && over) return -2;
    if (foc && sh->alt && !game_tab && v) return 0;   // (the All games tab: back to the default)
    s32 dir = 0;
    if (foc && sh->nav_dx) dir = sh->nav_dx;
    else if (shw_clicked(sh, body) || (foc && sh->accept)) dir = 1;
    if (dir) out = ctlt_step(tab, f, v, dir);
    return out;
}

static bool apply_row(Shell *sh, CtlProfile *p, s32 tab, CtlField f, s32 nv)
{
    if (nv == -1) return false;
    if (nv == -2) ctlp_reset(p, tab, f);
    else if (!ctlp_set(p, tab, f, nv)) return false;
    (void)sh;
    return true;
}

bool ctlw_pad(Shell *sh, UiDrawList *dl, UiRect r, CtlProfile *p, s32 tab)
{
    shw_frame(dl, r, shw_col(SHW_PANEL), shw_col(SHW_FRAME));
    shw_sub(dl, r.x + 2.0F, r.y + 1.5F, 3.0F, shw_col(SHW_DIM), "LAYOUT");
    shw_text_fit(dl, r.x + 6.0F + shw_sub_w("LAYOUT", 3.0F), r.y + 1.9F, r.w - 8.0F - shw_sub_w("LAYOUT", 3.0F), 2.4F, shw_col(SHW_FAINT), "EACH BUTTON'S ACTION: THIS COMPUTER, BEFORE THE WIRE");
    // the GameCube controller in the middle, the buttons in two columns round it (left: L and the D-pad; right: R, Z, the face
    // buttons and the C-stick, as they sit on the pad)
    const f32 colw = (r.w - 6.0F) * 0.36F, artw = r.w - 6.0F - 2.0F * colw;
    UiRect art = { r.x + 3.0F + colw, r.y + 8.0F, artw, r.h - 10.0F };
    shw_art_gc(dl, art, shw_col(SHW_FAINT));
    static const CtlField kLeft[] = { CTL_F_MAP_L, CTL_F_MAP_DUP, CTL_F_MAP_DLEFT, CTL_F_MAP_DRIGHT, CTL_F_MAP_DDOWN };
    static const CtlField kRight[] = { CTL_F_MAP_R, CTL_F_MAP_Z, CTL_F_MAP_Y, CTL_F_MAP_X, CTL_F_MAP_A, CTL_F_MAP_B };
    const f32 pitch = (r.h - 10.0F) / 7.0F, rh = pitch * 0.84F, gap = pitch - rh, y0 = r.y + 9.0F;
    bool ch = false;
    for (s32 side = 0; side < 2; side++) {
        const CtlField *l = side ? kRight : kLeft;
        const s32 n = side ? (s32)(sizeof kRight / sizeof kRight[0]) : (s32)(sizeof kLeft / sizeof kLeft[0]);
        const f32 x = side ? r.x + r.w - 3.0F - colw : r.x + 3.0F;
        for (s32 i = 0; i < n; i++) {
            UiRect row = { x, y0 + (f32)i * (rh + gap), colw, rh };
            s32 nv = value_row(sh, dl, row, p, tab, l[i], ctlt_button_name(l[i]), 0.3F, NULL);
            ch |= apply_row(sh, p, tab, l[i], nv);
        }
    }
    {   // the C-stick: what it does is the GAMEPLAY option C-STICK (a sim option), shown here
        UiRect row = { r.x + r.w - 3.0F - colw, y0 + 6.0F * (rh + gap), colw, rh };
        shw_frame(dl, row, shw_col(SHW_PANEL), shw_col(SHW_FRAME));
        char val[96];
        ctlt_value_text(tab, CTL_F_CSTICK, ctlp_get(p, tab, CTL_F_CSTICK), val, sizeof val);
        shw_text_fit(dl, row.x + 2.0F, row.y + (rh - 3.0F) * 0.5F, colw * 0.3F - 3.0F, 3.0F, shw_col(SHW_DIM), "C");
        shw_text_fit(dl, row.x + colw * 0.3F, row.y + (rh - 3.0F) * 0.5F, colw * 0.7F - 2.0F, 3.0F, shw_col(SHW_FAINT), val);
    }
    {   // the main stick, not remappable
        UiRect row = { r.x + 3.0F, y0 + 5.0F * (rh + gap), colw, rh };
        shw_frame(dl, row, shw_col(SHW_PANEL), shw_col(SHW_FRAME));
        shw_text_fit(dl, row.x + 2.0F, row.y + (rh - 3.0F) * 0.5F, colw - 4.0F, 3.0F, shw_col(SHW_FAINT), "STICK: MOVE (DEADZONE: BUTTONS)");
    }
    return ch;
}

static const char *room_lock(const SmInputRule *room, CtlField f, char *out, size_t n)
{
    if (!room || !ctlp_field_is_sim(f) || !sm_inrule_sets(room, (SmInOpt)f)) return NULL;
    const SmInOpt o = sm_inrule_option((SmInOpt)f);   // (the buffer in a pack: the buffer's rule)
    if (room->mode[o] == SM_INRULE_DEFAULT) snprintf(out, n, "SET BY ROOM: GAME DEFAULT");
    else {
        char v[64];
        ctlt_value_text(CTLP_TAB_ALL, (CtlField)o, room->value[o], v, sizeof v);
        snprintf(out, n, "SET BY ROOM: %s", v);
    }
    return out;
}

bool ctlw_option(Shell *sh, UiDrawList *dl, UiRect r, CtlProfile *p, s32 tab, const CtltRow *row, const SmInputRule *room)
{
    char lock[96];
    s32 nv = value_row(sh, dl, r, p, tab, row->field, row->label, 0.42F, room_lock(room, row->field, lock, sizeof lock));
    return apply_row(sh, p, tab, row->field, nv);
}

// --- the page ---------------------------------------------------------------------------------------------------------------

static void delete_panel(Shell *sh, UiDrawList *dl)
{
    UiRect p = { 90.0F, 60.0F, 140.0F, 40.0F };
    shw_frame(dl, p, shw_col(SHW_PANEL), shw_col(SHW_BAD));
    char t[96];
    snprintf(t, sizeof t, "DELETE %s?", S.name);
    shw_text_fit(dl, p.x + 4.0F, p.y + 5.0F, p.w - 8.0F, 5.0F, shw_col(SHW_TEXT), t);
    shw_text_fit(dl, p.x + 4.0F, p.y + 13.0F, p.w - 8.0F, 2.8F, shw_col(SHW_DIM), "EVERY LAYOUT OF IT GOES; CONTROLLERS WEARING IT SHOW + AGAIN");
    if (shw_button(sh, dl, (UiRect){ p.x + p.w - 64.0F, p.y + 24.0F, 60.0F, 9.0F }, "CANCEL", true) || sh->back) S.del = false, sh->back = false;
    else if (shw_button(sh, dl, (UiRect){ p.x + 4.0F, p.y + 24.0F, 60.0F, 9.0F }, "CONFIRM DELETE", S.name[0] != 0)) {
        char err[300];
        if (ctln_delete(S.dir, S.name, err, sizeof err) != 0) shell_message(sh, err);
        if (ctlpos_rename_all(&sh->ls->names, S.name, NULL)) settings_save(sh->ls);
        S.changed = true, S.del = false;
        relist();
        S.name[0] = 0;
        if (!ctlpos_valid(S.pos)) {   // (no device: on to the first name left)
            char names[CTLN_MAX][CTLN_LEN];
            if (ctlnames_list(sh, names, CTLN_MAX)) snprintf(S.name, sizeof S.name, "%s", names[0]);
        }
        load();
    }
}

bool ctlscreen_page(Shell *sh, UiDrawList *dl, const f32 vis[4])
{
    (void)vis;
    shw_title(dl, 8.0F, 6.0F, 8.0F, shw_col(SHW_TEXT), "CONTROLS");
    if (!S.on) ctledit_begin(sh, (CtlPos){ 0 }, CTLD_GC);
    const s32 m = ctledit_modal(sh, dl);
    if (m == 2) return true;
    if (m == 1) return false;
    if (S.del) {
        delete_panel(sh, dl);
        return false;
    }
    if (shw_button(sh, dl, (UiRect){ 270.0F, 5.0F, 42.0F, 9.0F }, "BACK", true) || sh->back) {
        if (S.back_to == SHELL_DEVICE) return true;   // (the device page's session goes on: it asks for a name when IT is left)
        sh->back = false;
        return ctledit_leave(sh);
    }

    // whose layout: the name (on the device's position, or stepped through with no device) and the controller type
    {
        const bool dev = ctlpos_valid(S.pos);
        char v[48];
        snprintf(v, sizeof v, "%s", S.name[0] ? S.name : "+ (UNNAMED)");
        if (dev) {
            const UiRect nb = { 8.0F, 17.0F, 60.0F, 7.0F };
            shw_frame(dl, nb, shw_col(SHW_PANEL), shw_col(SHW_FRAME));
            shw_text(dl, nb.x + 2.0F, nb.y + 2.0F, 2.8F, shw_col(SHW_DIM), "NAME");
            if (shw_button(sh, dl, (UiRect){ nb.x + 16.0F, nb.y, nb.w - 16.0F, nb.h }, v, true))
                shell_names_popup(sh, S.pos, (UiRect){ nb.x + 16.0F, nb.y + nb.h, nb.w - 16.0F, 0.0F }, false);
            char pt[64], t[96];
            snprintf(t, sizeof t, "%s LAYOUT  -  %s", ctld_type_title(S.type), ctlpos_title(S.pos, pt, sizeof pt));
            shw_text_fit(dl, 71.0F, 19.0F, 61.0F, 3.0F, shw_col(SHW_DIM), t);
        } else {
            char names[CTLN_MAX][CTLN_LEN];
            const s32 n = ctlnames_list(sh, names, CTLN_MAX);
            s32 d = shw_cycler(sh, dl, (UiRect){ 8.0F, 17.0F, 60.0F, 7.0F }, "NAME", v);
            if (d && n > 0 && ctledit_leave(sh)) {
                s32 at = -1;
                for (s32 i = 0; i < n; i++)
                    if (!strcmp(names[i], S.name)) at = i;
                at = ((at + d) % n + n) % n;
                snprintf(S.name, sizeof S.name, "%s", names[at]);
                load();
            }
            d = shw_cycler(sh, dl, (UiRect){ 70.0F, 17.0F, 60.0F, 7.0F }, "TYPE", ctld_type_title(S.type));
            if (d && ctledit_leave(sh)) {
                S.type = (CtlDevType)(((s32)S.type + d + CTLD_TYPES) % CTLD_TYPES);
                load();
            }
        }
        if (shw_button(sh, dl, (UiRect){ 134.0F, 17.0F, 18.0F, 7.0F }, "NEW", true)) ctledit_new_name(sh);
        if (shw_button(sh, dl, (UiRect){ 154.0F, 17.0F, 22.0F, 7.0F }, "DELETE", S.name[0] != 0)) S.del = true, sh->focus = 0;
        if (!S.name[0]) shw_text_fit(dl, 180.0F, 19.0F, 86.0F, 2.6F, shw_col(SHW_ACCENT), "UNNAMED: NAME IT TO KEEP CHANGES");
        if (S.err[0]) shw_text_fit(dl, 180.0F, 24.0F, 130.0F, 2.4F, shw_col(SHW_BAD), S.err);
    }
    ctlw_tabs(sh, dl, (UiRect){ 8.0F, 27.0F, 304.0F, 8.0F }, &S.tab);
    bool ch = ctlw_pad(sh, dl, (UiRect){ 8.0F, 38.0F, 160.0F, 84.0F }, &S.lay, S.tab);

    // the options: BUTTONS (local), then GAMEPLAY (synced)
    const CtltRow *rows;
    const s32 n = ctlt_rows(S.tab, &rows);
    const f32 ox = 172.0F, ow = 140.0F, rh = 6.4F;
    f32 y = 38.0F;
    const char *note = NULL;
    for (s32 g = CTLT_GROUP_BUTTONS; g <= CTLT_GROUP_GAMEPLAY; g++) {
        if (g == CTLT_GROUP_BUTTONS) shw_text(dl, ox, y, 2.9F, shw_col(SHW_DIM), "BUTTONS  -  THIS COMPUTER");
        else {
            shw_text(dl, ox, y, 2.9F, shw_col(SHW_DIM), "GAMEPLAY");
            const f32 mx = ox + shw_text_w("GAMEPLAY", 2.9F) + 3.0F;   // the "sent to the room" marker
            shw_frame(dl, (UiRect){ mx, y - 0.4F, shw_text_w("SENT TO THE ROOM", 2.3F) + 3.0F, 3.6F }, shw_col(SHW_BTN), shw_col(SHW_GOOD));
            shw_text(dl, mx + 1.5F, y + 0.25F, 2.3F, shw_col(SHW_GOOD), "SENT TO THE ROOM");
        }
        y += 4.6F;
        for (s32 i = 0; i < n; i++) {
            if ((s32)rows[i].group != g) continue;
            const s32 before = sh->nstops;
            ch |= ctlw_option(sh, dl, (UiRect){ ox, y, ow, rh - 0.8F }, &S.lay, S.tab, &rows[i], S.room);
            if (sh->focus >= before && sh->focus < sh->nstops && !sh->focus_hidden) note = rows[i].note;
            y += rh;
        }
        y += 2.0F;
    }
    if (note) shw_text_fit(dl, ox, y, ow, 2.5F, shw_col(SHW_FAINT), note);

    // the tab's own actions
    const f32 by = 126.0F;
    if (S.tab != CTLP_TAB_ALL) {
        shw_text_fit(dl, 8.0F, by, 160.0F, 2.7F, shw_col(SHW_DIM), "DIM: FROM ALL GAMES.  HIGHLIGHTED: SET HERE (ITS X, DELETE OR A PAD'S WEST BUTTON RESETS IT)");
        if (S.copy_to == S.tab || S.copy_to == CTLP_TAB_ALL) S.copy_to = S.tab % (CTLP_TABS - 1) + 1;
        s32 d = shw_cycler(sh, dl, (UiRect){ 8.0F, by + 5.0F, 104.0F, 7.0F }, "COPY OVERRIDES TO", ctlt_tab_title(S.copy_to));
        if (d) {
            do S.copy_to = ((S.copy_to - 1 + d) % (CTLP_TABS - 1) + (CTLP_TABS - 1)) % (CTLP_TABS - 1) + 1;
            while (S.copy_to == S.tab);
        }
        if (shw_button(sh, dl, (UiRect){ 114.0F, by + 5.0F, 54.0F, 7.0F }, "COPY OVERRIDES", S.lay.tab[S.tab].set != 0)) {
            ctlp_copy_overrides(&S.lay, S.tab, S.copy_to);
            ch = true;
            char msg[96];
            snprintf(msg, sizeof msg, "%s NOW HAS %s'S OVERRIDES", ctlt_tab_title(S.copy_to), ctlt_tab_title(S.tab));
            shell_message(sh, msg);
        }
        if (shw_button(sh, dl, (UiRect){ 8.0F, by + 14.0F, 80.0F, 7.0F }, "RESET TAB TO ALL GAMES", S.lay.tab[S.tab].set != 0)) {
            ctlp_reset_tab(&S.lay, S.tab);
            ch = true;
        }
    } else {
        shw_text_fit(dl, 8.0F, by, 160.0F, 2.7F, shw_col(SHW_DIM), "THE BASE EVERY GAME USES: A GAME'S TAB OVERRIDES ANY OF IT");
    }
    shw_text_fit(dl, 8.0F, 172.0F, 304.0F, 2.5F, shw_col(SHW_FAINT),
                 S.name[0] ? "Q / E OR THE SHOULDERS: TABS.  LEFT / RIGHT OR A: CHANGE.  B: BACK.  SAVED AS YOU GO"
                           : "Q / E OR THE SHOULDERS: TABS.  LEFT / RIGHT OR A: CHANGE.  B: BACK (CHANGES ASK FOR A NAME)");
    if (ch) ctledit_touch(sh);
    return false;
}
