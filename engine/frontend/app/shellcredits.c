// shellcredits.c — the shell's attribution cards and their modal (shellcredits.h; the registry: credits.h).
#include "shellcredits.h"

#include <stdio.h>
#include <string.h>

#include "credits.h"

#define CARD_H 8.8F
#define CARD_GAP 1.0F

// ASCII letters capitalised; other UTF-8 (a song's Japanese name) kept, and a cut keeps whole code points.
static void upper(char *dst, size_t n, const char *src)
{
    size_t k = 0;
    for (; src && src[k] && k + 1 < n; k++) dst[k] = (char)(src[k] >= 'a' && src[k] <= 'z' ? src[k] - 32 : src[k]);
    if (src && src[k])
        while (k && ((unsigned char)src[k] & 0xC0) == 0x80) k--;
    dst[k] = 0;
}

static void thumb(Shell *sh, UiDrawList *dl, UiRect r, const CreditCard *c, bool register_it)
{
    shw_frame(dl, r, shw_col(SHW_BTN_OFF), shw_col(SHW_FRAME));
    if (c->image[0]) {
        if (register_it && sh->ncredit_thumb < (s32)(sizeof sh->credit_thumb / sizeof sh->credit_thumb[0])) {
            sh->credit_thumb[sh->ncredit_thumb].r[0] = r.x + 0.3F, sh->credit_thumb[sh->ncredit_thumb].r[1] = r.y + 0.3F;
            sh->credit_thumb[sh->ncredit_thumb].r[2] = r.w - 0.6F, sh->credit_thumb[sh->ncredit_thumb].r[3] = r.h - 0.6F;
            sh->credit_thumb[sh->ncredit_thumb++].key = credit_image_key(c->image);
        }
        return;   // (the picture goes over the empty frame)
    }
    char one[5] = { '?', 0 };   // no picture: the title's first letter (its whole code point)
    if (c->title[0]) {
        size_t n = 1;
        while (n < 4 && ((unsigned char)c->title[n] & 0xC0) == 0x80) n++;
        memcpy(one, c->title, n), one[n] = 0;
        if (one[0] >= 'a' && one[0] <= 'z') one[0] -= 32;
    }
    const f32 th = r.h * 0.55F;
    shw_text(dl, r.x + (r.w - shw_text_w(one, th)) * 0.5F, r.y + (r.h - th) * 0.5F, th, shw_col(SHW_DIM), one);
}

void shcredit_stack(Shell *sh, UiDrawList *dl, f32 x, f32 bottom, f32 w)
{
    const CreditCard *cards[CREDIT_SHOW];
    const s32 total = credit_stack(cards, CREDIT_SHOW);
    const s32 shown = total < CREDIT_SHOW ? total : CREDIT_SHOW;
    f32 y = bottom;
    for (s32 i = 0; i < shown; i++) {
        const CreditCard *c = cards[i];
        y -= CARD_H;
        const UiRect r = { x, y, w, CARD_H };
        char label[SHELL_STOP_LABEL_LEN], up[CREDIT_TITLE], key[8 + CREDIT_TITLE];
        upper(up, sizeof up, c->title);
        snprintf(key, sizeof key, "CREDIT:%.24s", up);
        snprintf(label, sizeof label, "%s", key);
        const s32 id = shw_stop(sh, r, label);
        const bool foc = shw_focused(sh, id);
        shw_frame(dl, r, shw_col(SHW_PANEL), foc ? shw_col(SHW_ACCENT) : shw_col(SHW_FRAME));
        thumb(sh, dl, (UiRect){ x + 1.1F, y + 1.1F, CARD_H - 2.2F, CARD_H - 2.2F }, c, !sh->credit_modal);
        const f32 tx = x + CARD_H + 0.6F, tw = w - CARD_H - 2.0F;
        const char *sub = c->artist[0] ? c->artist : c->author[0] ? c->author : "CREDITS";
        char us[CREDIT_NAME];
        upper(us, sizeof us, sub);
        shw_text_fit(dl, tx, y + 1.0F, tw, 2.4F, shw_col(SHW_TEXT), up);
        shw_text_fit(dl, tx, y + 5.2F, tw, 1.8F, shw_col(SHW_DIM), us);
        char owner[CREDIT_OWNER], cid[CREDIT_ID];
        if ((shw_clicked(sh, r) || (foc && sh->accept)) && !sh->credit_modal && credit_stack_key(i, owner, cid)) shcredit_open(sh, owner, cid);
        y -= CARD_GAP;
    }
    if (total > shown) {   // the rest, counted
        char more[24];
        snprintf(more, sizeof more, "+%d MORE", (int)(total - shown));
        shw_text(dl, x + 1.0F, y - 2.6F, 2.2F, shw_col(SHW_DIM), more);
    }
}

// The cards of the pictures a select screen shows (owner "weeb", weebart.h), above the TV's slot: a thumbnail, the character, the series; a click opens
// the post's link. A session's shell is closed, so these (like the TV's) are drawn on their own, not in the stack.
static void art_cards_closed(Shell *sh, UiDrawList *dl, const f32 vis[4])
{
    const CreditCard *cards[CREDIT_MAX];
    const s32 total = credit_stack(cards, CREDIT_MAX);
    f32 y = vis[3] - 3.0F - CARD_H - (credit_find("tv", "now") ? CARD_H + CARD_GAP : 0.0F);
    s32 shown = 0;
    for (s32 i = 0; i < total && i < CREDIT_MAX && shown < CREDIT_SHOW; i++) {
        char owner[CREDIT_OWNER], cid[CREDIT_ID];
        if (!credit_stack_key(i, owner, cid) || strcmp(owner, "weeb")) continue;
        const CreditCard *c = cards[i];
        const UiRect r = { vis[0] + 24.0F, y, 58.0F, CARD_H };   // (narrower than the TV's: clear of the first player's box)
        const bool hot = shw_hovered(sh, r);
        shw_frame(dl, r, shw_col(SHW_PANEL), hot ? shw_col(SHW_ACCENT) : shw_col(SHW_FRAME));
        thumb(sh, dl, (UiRect){ r.x + 1.1F, r.y + 1.1F, CARD_H - 2.2F, CARD_H - 2.2F }, c, true);
        char up[CREDIT_TITLE], us[CREDIT_NAME + 16];
        upper(up, sizeof up, c->title);
        const char *ser = c->nlines ? c->lines[0] : "";   // (the series: the card's first line)
        snprintf(us, sizeof us, "%s  /  CLICK TO OPEN", ser);
        upper(us, sizeof us, us);
        const f32 tx = r.x + CARD_H + 0.4F, tw = r.w - CARD_H - 1.4F;
        shw_text_fit(dl, tx, r.y + 1.0F, tw, 2.4F, shw_col(SHW_TEXT), up);
        shw_text_fit(dl, tx, r.y + 5.2F, tw, 1.8F, shw_col(SHW_DIM), us);
        if (shw_clicked(sh, r) && c->nurl) credit_open_url(c->url[0]);
        y -= CARD_H + CARD_GAP, shown++;
    }
}

void shcredit_tv_closed(Shell *sh, UiDrawList *dl, const f32 vis[4])
{
    art_cards_closed(sh, dl, vis);
    const CreditCard *c = credit_find("tv", "now");
    if (!c) return;
    const UiRect r = { vis[0] + 24.0F, vis[3] - 3.0F - CARD_H, 72.0F, CARD_H };
    const bool hot = shw_hovered(sh, r);
    shw_frame(dl, r, shw_col(SHW_PANEL), hot ? shw_col(SHW_ACCENT) : shw_col(SHW_FRAME));
    char up[CREDIT_TITLE], us[CREDIT_NAME + 16];
    upper(up, sizeof up, c->title);
    snprintf(us, sizeof us, "%s  /  CLICK TO OPEN", c->artist[0] ? c->artist : "TV");
    upper(us, sizeof us, us);
    shw_text(dl, r.x + 1.1F, r.y + 1.0F, 1.6F, shw_col(SHW_ACCENT), "ON TV");
    shw_text_fit(dl, r.x + 1.1F + 9.0F, r.y + 0.8F, r.w - 11.0F, 2.4F, shw_col(SHW_TEXT), up);
    shw_text_fit(dl, r.x + 1.1F, r.y + 5.2F, r.w - 2.2F, 1.8F, shw_col(SHW_DIM), us);
    if (shw_clicked(sh, r) && c->nurl) credit_open_url(c->url[0]);
}

void shcredit_now_stop(Shell *sh, UiDrawList *dl, UiRect r)
{
    const s32 id = shw_stop(sh, r, "NOW PLAYING");
    const bool foc = shw_focused(sh, id);
    if (foc && !sh->credit_modal) uidl_border(dl, r.x - 0.5F, r.y - 0.5F, r.w + 1.0F, r.h + 1.0F, shw_col(SHW_ACCENT));
    if (!sh->credit_modal && (shw_clicked(sh, r) || (foc && sh->accept)) && credit_now()) shcredit_open(sh, "music", "now");
}

bool shcredit_open(Shell *sh, const char *owner, const char *id)
{
    if (!credit_find(owner, id)) return false;
    snprintf(sh->credit_owner, sizeof sh->credit_owner, "%s", owner);
    snprintf(sh->credit_id, sizeof sh->credit_id, "%s", id);
    sh->credit_modal = true;
    sh->credit_sel = 0;
    return true;
}

void shcredit_hold(Shell *sh, ShcreditHeld *h)
{
    *h = (ShcreditHeld){ sh->mouse_moved, sh->clicked, sh->accept, sh->back, sh->enter, sh->alt, sh->wheel_up, sh->wheel_down, sh->mouse_down,
                         sh->nav_dy, sh->nav_dx, sh->page, sh->key };
    sh->mouse_moved = sh->clicked = sh->accept = sh->back = sh->enter = sh->alt = sh->wheel_up = sh->wheel_down = sh->mouse_down = false;
    sh->nav_dy = sh->nav_dx = sh->page = sh->key = 0;
}

static f32 field(UiDrawList *dl, f32 x, f32 y, f32 w, const char *name, const char *value)
{
    char u[CREDIT_LINE * 2];
    upper(u, sizeof u, value);
    shw_text(dl, x, y, 2.4F, shw_col(SHW_DIM), name);
    shw_text_fit(dl, x + 17.0F, y - 0.2F, w - 17.0F, 2.8F, shw_col(SHW_TEXT), u);
    return 4.2F;
}

void shcredit_modal(Shell *sh, const ShcreditHeld *h, UiDrawList *dl)
{
    sh->mouse_moved = h->mouse_moved, sh->clicked = h->clicked, sh->accept = h->accept, sh->back = h->back, sh->enter = h->enter;
    const CreditCard *c = credit_find(sh->credit_owner, sh->credit_id);
    if (!c || sh->back) {   // (it went away, or back)
        sh->credit_modal = false;
        sh->back = false;
        return;
    }
    char title[CREDIT_TITLE];
    upper(title, sizeof title, c->title);
    // the rows: fields, notes, free lines (wrapped, two lines at most each), then the links
    s32 nrows = 0;
    f32 body = 0.0F;
    body += c->artist[0] ? 4.2F : 0.0F;
    body += c->author[0] ? 4.2F : 0.0F;
    body += c->licence[0] ? 4.2F : 0.0F;
    body += c->notes[0] ? 8.0F : 0.0F;
    body += (f32)c->nlines * 4.4F;
    body += (f32)c->nurl * 6.4F;
    if (!c->nurl && !c->artist[0] && !c->author[0] && !c->licence[0] && !c->notes[0] && !c->nlines) body += 4.2F;   // ("NO SOURCE LISTED")
    const bool pic = c->image[0] != 0;
    const f32 pw = 150.0F, ph0 = 14.0F + body + 3.0F + 12.0F;
    const f32 ph = pic && ph0 < 56.0F ? 56.0F : ph0;
    const UiRect p = { 160.0F - pw * 0.5F, 90.0F - ph * 0.5F, pw, ph };
    uidl_rect(dl, -200.0F, -200.0F, 720.0F, 580.0F, ui_rgba(0, 0, 0, 160));   // (HOME dimmed under it, past the visible edges)
    shw_frame(dl, p, shw_col(SHW_PANEL), shw_col(SHW_ACCENT));
    f32 ix = p.x + 5.0F;
    if (pic) {
        const UiRect ir = { p.x + 5.0F, p.y + 5.0F, 30.0F, 30.0F };
        shw_frame(dl, ir, shw_col(SHW_BTN_OFF), shw_col(SHW_FRAME));
        if (sh->ncredit_thumb < (s32)(sizeof sh->credit_thumb / sizeof sh->credit_thumb[0])) {
            sh->credit_thumb[sh->ncredit_thumb].r[0] = ir.x + 0.3F, sh->credit_thumb[sh->ncredit_thumb].r[1] = ir.y + 0.3F;
            sh->credit_thumb[sh->ncredit_thumb].r[2] = ir.w - 0.6F, sh->credit_thumb[sh->ncredit_thumb].r[3] = ir.h - 0.6F;
            sh->credit_thumb[sh->ncredit_thumb++].key = credit_image_key(c->image);
        }
        ix += 33.0F;
    }
    const f32 iw = p.x + p.w - 5.0F - ix;
    f32 y = p.y + 5.0F;
    {
        f32 th = 5.0F, tw = shw_title_w(title, th);
        if (tw > iw && tw > 0.0F) th *= iw / tw;
        shw_title(dl, ix, y, th, shw_col(SHW_TEXT), title);
    }
    y += 9.0F;
    if (c->artist[0]) y += field(dl, ix, y, iw, "ARTIST", c->artist);
    if (c->author[0]) y += field(dl, ix, y, iw, "AUTHOR", c->author);
    if (c->licence[0]) y += field(dl, ix, y, iw, "LICENCE", c->licence);
    if (c->notes[0]) {
        char u[CREDIT_LINE * 2];
        upper(u, sizeof u, c->notes);
        shw_wrapped(dl, ix, y, iw, 2.6F, shw_col(SHW_DIM), u, 2);
        y += 8.0F;
    }
    for (s32 i = 0; i < c->nlines; i++) {
        char u[CREDIT_LINE];
        upper(u, sizeof u, c->lines[i]);
        shw_text_fit(dl, ix, y, iw, 2.8F, shw_col(SHW_TEXT), u);
        y += 4.4F;
    }
    if (!c->nurl && !c->artist[0] && !c->author[0] && !c->licence[0] && !c->notes[0] && !c->nlines) {
        shw_text(dl, ix, y, 2.6F, shw_col(SHW_DIM), "NO SOURCE LISTED YET");
        y += 4.2F;
    }
    (void)nrows;
    // the links (each a stop: a click or select opens it in the browser) and CLOSE; up / down move between them
    const s32 items = c->nurl + 1;
    if (h->nav_dy) sh->credit_sel = (sh->credit_sel + h->nav_dy + items) % items;
    if (sh->credit_sel >= items) sh->credit_sel = items - 1;
    const s32 base = sh->nstops;
    bool close = false;
    char open_url[CREDIT_URL] = "";
    f32 ry = y + 1.0F;
    for (s32 i = 0; i < c->nurl; i++) {
        const UiRect r = { ix, ry, iw, 5.4F };
        char label[SHELL_STOP_LABEL_LEN];
        snprintf(label, sizeof label, "CREDIT LINK %d", (int)i + 1);
        shw_stop(sh, r, label);
        if (sh->mouse_moved && shw_hovered(sh, r)) sh->credit_sel = i;
        const bool foc = sh->credit_sel == i;
        shw_frame(dl, r, foc ? shw_col(SHW_BTN_FOCUS) : shw_col(SHW_BTN), foc ? shw_col(SHW_ACCENT) : shw_col(SHW_FRAME));
        shw_text(dl, r.x + 1.2F, r.y + 1.5F, 2.4F, shw_col(SHW_DIM), "OPEN");
        shw_text_fit(dl, r.x + 14.0F, r.y + 1.3F, r.w - 15.0F, 2.8F, shw_col(SHW_TEXT), c->url[i]);
        if ((shw_clicked(sh, r)) || (foc && sh->accept)) snprintf(open_url, sizeof open_url, "%s", c->url[i]);
        ry += 6.4F;
    }
    {
        const UiRect r = { p.x + p.w - 5.0F - 30.0F, p.y + p.h - 5.0F - 7.0F, 30.0F, 7.0F };
        shw_stop(sh, r, "CREDIT CLOSE");
        if (sh->mouse_moved && shw_hovered(sh, r)) sh->credit_sel = c->nurl;
        const bool foc = sh->credit_sel == c->nurl;
        shw_frame(dl, r, foc ? shw_col(SHW_BTN_FOCUS) : shw_col(SHW_BTN), foc ? shw_col(SHW_ACCENT) : shw_col(SHW_FRAME));
        const f32 th = 3.0F;
        shw_text(dl, r.x + (r.w - shw_text_w("CLOSE", th)) * 0.5F, r.y + (r.h - th) * 0.5F, th, shw_col(SHW_TEXT), "CLOSE");
        if (shw_clicked(sh, r) || (foc && sh->accept)) close = true;
        if (c->nurl) shw_text(dl, p.x + 5.0F, r.y + 2.2F, 2.2F, shw_col(SHW_FAINT), "A LINK OPENS IN YOUR BROWSER");
    }
    sh->focus = base + sh->credit_sel, sh->focus_hidden = false;
    if (sh->clicked && !shw_hovered(sh, p)) close = true;   // (a click outside)
    if (open_url[0]) credit_open_url(open_url);
    if (close) sh->credit_modal = false;
}
