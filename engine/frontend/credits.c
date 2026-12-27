// credits.c — attribution cards (credits.h).
#include "credits.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_filepack.h"

// --- the registry ---------------------------------------------------------------------------------------------

typedef struct Entry {
    char owner[CREDIT_OWNER];
    char id[CREDIT_ID];
    u32 seq;                     // the order of arrival: a push of an existing card keeps it
    CreditCard card;
} Entry;

static Entry s_e[CREDIT_MAX];
static s32 s_n;
static u32 s_seq, s_rev;

static void copy(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src ? src : ""); }

static s32 find(const char *owner, const char *id)
{
    for (s32 i = 0; i < s_n; i++)
        if (!strcmp(s_e[i].owner, owner) && !strcmp(s_e[i].id, id)) return i;
    return -1;
}

bool credit_push(const char *owner, const char *id, const CreditCard *card)
{
    if (!owner || !*owner || !id || !*id || !card || !card->title[0]) return false;
    s32 i = find(owner, id);
    if (i < 0) {
        if (s_n >= CREDIT_MAX) return false;
        i = s_n++;
        copy(s_e[i].owner, sizeof s_e[i].owner, owner);
        copy(s_e[i].id, sizeof s_e[i].id, id);
        s_e[i].seq = ++s_seq;
    } else if (!memcmp(&s_e[i].card, card, sizeof *card)) {
        return true;   // (nothing changed: no revision)
    }
    s_e[i].card = *card;
    s_e[i].card.nurl = s_e[i].card.nurl < 0 ? 0 : s_e[i].card.nurl > CREDIT_URLS ? CREDIT_URLS : s_e[i].card.nurl;
    s_e[i].card.nlines = s_e[i].card.nlines < 0 ? 0 : s_e[i].card.nlines > CREDIT_LINES ? CREDIT_LINES : s_e[i].card.nlines;
    s_rev++;
    return true;
}

static void erase(s32 i)
{
    memmove(&s_e[i], &s_e[i + 1], (size_t)(s_n - i - 1) * sizeof s_e[0]);
    s_n--;
    s_rev++;
}

void credit_remove(const char *owner, const char *id)
{
    if (!owner || !id) return;
    const s32 i = find(owner, id);
    if (i >= 0) erase(i);
}

void credit_clear(const char *owner)
{
    if (!owner) return;
    for (s32 i = s_n - 1; i >= 0; i--)
        if (!strcmp(s_e[i].owner, owner)) erase(i);
}

// The stack's order: indices of the non-"now" cards, newest (highest seq) first.
static s32 order(s32 *idx)
{
    s32 n = 0;
    for (s32 i = 0; i < s_n; i++)
        if (!s_e[i].card.now) idx[n++] = i;
    for (s32 a = 1; a < n; a++) {   // (insertion sort: few cards)
        s32 v = idx[a], b = a - 1;
        while (b >= 0 && s_e[idx[b]].seq < s_e[v].seq) idx[b + 1] = idx[b], b--;
        idx[b + 1] = v;
    }
    return n;
}

s32 credit_stack(const CreditCard **out, s32 max)
{
    s32 idx[CREDIT_MAX];
    const s32 n = order(idx);
    for (s32 i = 0; i < n && i < max; i++) out[i] = &s_e[idx[i]].card;
    return n;
}

bool credit_stack_key(s32 i, char *owner, char *id)
{
    s32 idx[CREDIT_MAX];
    const s32 n = order(idx);
    if (i < 0 || i >= n) return false;
    copy(owner, CREDIT_OWNER, s_e[idx[i]].owner);
    copy(id, CREDIT_ID, s_e[idx[i]].id);
    return true;
}

const CreditCard *credit_find(const char *owner, const char *id)
{
    const s32 i = owner && id ? find(owner, id) : -1;
    return i >= 0 ? &s_e[i].card : NULL;
}

const CreditCard *credit_now(void)
{
    const CreditCard *best = NULL;
    u32 seq = 0;
    for (s32 i = 0; i < s_n; i++)
        if (s_e[i].card.now && s_e[i].seq >= seq) best = &s_e[i].card, seq = s_e[i].seq;
    return best;
}

u32 credit_revision(void) { return s_rev; }

void credit_reset(void)
{
    s_n = 0;
    s_rev++;
    memset(s_e, 0, sizeof s_e);
}

u64 credit_image_key(const char *path)
{
    if (!path || !*path) return 0;
    u64 h = 1469598103934665603ull ^ 0x43524544ull;
    for (const char *c = path; *c; c++) h = (h ^ (u8)*c) * 1099511628211ull;
    return h ? h : 1;
}

bool credit_image_path(u64 key, char *out, size_t n)
{
    for (s32 i = 0; key && i < s_n; i++)
        if (s_e[i].card.image[0] && credit_image_key(s_e[i].card.image) == key) return snprintf(out, n, "%s", s_e[i].card.image), true;
    return false;
}

// --- declarations -----------------------------------------------------------------------------------------------

static int bad(char *err, size_t n, const char *msg)
{
    snprintf(err, n, "%s", msg);
    return -1;
}

int credit_decl_set(CreditDecl *d, const char *key, const char *value, char *err, size_t errlen)
{
    CreditCard *c = &d->card;
    if (!strcmp(key, "title")) {
        if (strlen(value) >= sizeof c->title) return bad(err, errlen, "a credit's title is 47 characters at most");
        copy(c->title, sizeof c->title, value);
    } else if (!strcmp(key, "image")) {
        if (strlen(value) >= sizeof c->image) return bad(err, errlen, "image path too long");
        copy(c->image, sizeof c->image, value);
    } else if (!strcmp(key, "for")) {
        if (strlen(value) >= sizeof d->key) return bad(err, errlen, "for: name too long");
        copy(d->key, sizeof d->key, value);
    } else if (!strcmp(key, "artist")) {
        copy(c->artist, sizeof c->artist, value);
    } else if (!strcmp(key, "author")) {
        copy(c->author, sizeof c->author, value);
    } else if (!strcmp(key, "licence") || !strcmp(key, "license")) {
        copy(c->licence, sizeof c->licence, value);
    } else if (!strcmp(key, "notes")) {
        copy(c->notes, sizeof c->notes, value);
    } else if (!strcmp(key, "url") || !strcmp(key, "urls")) {
        if (c->nurl >= CREDIT_URLS) return bad(err, errlen, "too many urls (3 at most)");
        if (strlen(value) >= CREDIT_URL) return bad(err, errlen, "url too long");
        if (strncmp(value, "http://", 7) && strncmp(value, "https://", 8)) return bad(err, errlen, "a url starts with http:// or https://");
        copy(c->url[c->nurl++], CREDIT_URL, value);
    } else if (!strcmp(key, "lines")) {
        if (c->nlines >= CREDIT_LINES) return bad(err, errlen, "too many lines (5 at most)");
        copy(c->lines[c->nlines++], CREDIT_LINE, value);
    } else {
        return 0;
    }
    return 1;
}

typedef struct Rd { const char *p; int line; } Rd;

static void ws(Rd *r) { while (*r->p == ' ' || *r->p == '\t' || *r->p == '\r') r->p++; }

static int rd_string(Rd *r, char *out, size_t n, char *err, size_t errlen)
{
    ws(r);
    if (*r->p != '"') return bad(err, errlen, "expected a \"string\"");
    r->p++;
    size_t k = 0;
    while (*r->p && *r->p != '"' && *r->p != '\n') {
        char c = *r->p++;
        if (c == '\\' && *r->p && *r->p != '\n') c = *r->p++;
        if (k + 1 >= n) return bad(err, errlen, "string too long");
        out[k++] = c;
    }
    if (*r->p != '"') return bad(err, errlen, "unterminated string");
    r->p++;
    out[k] = 0;
    return 0;
}

s32 credit_decl_parse(const char *text, CreditDecl *out, s32 max, char *err, size_t errlen)
{
    Rd r = { text ? text : "", 1 };
    s32 n = 0;
    bool in = false;
    char msg[96];
    while (*r.p) {
        ws(&r);
        if (*r.p == '\n') { r.p++, r.line++; continue; }
        if (*r.p == '#' || !*r.p) {
            while (*r.p && *r.p != '\n') r.p++;
            continue;
        }
        if (*r.p == '[') {
            in = !strncmp(r.p, "[[credit]]", 10);
            if (in) {
                if (n >= max) { snprintf(err, errlen, "line %d: too many [[credit]] blocks (%d at most)", r.line, (int)max); return -1; }
                memset(&out[n++], 0, sizeof out[0]);
            }
            while (*r.p && *r.p != '\n') r.p++;
            continue;
        }
        char key[32];
        size_t k = 0;
        while (isalnum((unsigned char)*r.p) || *r.p == '_' || *r.p == '-') {
            if (k + 1 < sizeof key) key[k++] = *r.p;
            r.p++;
        }
        key[k] = 0;
        ws(&r);
        if (*r.p != '=') { while (*r.p && *r.p != '\n') r.p++; continue; }   // (a line this reader doesn't know: skipped)
        r.p++;
        ws(&r);
        if (!in) { while (*r.p && *r.p != '\n') r.p++; continue; }   // (another table's key)
        char val[CREDIT_PATH + 8];
        if (*r.p == '[') {   // a list of strings on one line
            r.p++;
            for (;;) {
                ws(&r);
                if (*r.p == ']') { r.p++; break; }
                if (rd_string(&r, val, sizeof val, msg, sizeof msg) || credit_decl_set(&out[n - 1], key, val, msg, sizeof msg) < 0) goto fail;
                ws(&r);
                if (*r.p == ',') r.p++;
                else if (*r.p != ']') { snprintf(msg, sizeof msg, "expected ',' or ']'"); goto fail; }
            }
        } else {
            if (rd_string(&r, val, sizeof val, msg, sizeof msg)) goto fail;
            if (credit_decl_set(&out[n - 1], key, val, msg, sizeof msg) < 0) goto fail;
        }
        while (*r.p && *r.p != '\n') r.p++;
        continue;
    fail:
        snprintf(err, errlen, "line %d: %s", r.line, msg);
        return -1;
    }
    for (s32 i = 0; i < n; i++)
        if (!out[i].card.title[0]) { snprintf(err, errlen, "[[credit]] %d has no title", (int)i + 1); return -1; }
    return n;
}

// --- the hooks ----------------------------------------------------------------------------------------------------

static struct {
    char dir[512];
    CreditDecl d[CREDIT_DECL_MAX];
    s32 n;
} s_th;

static bool rel_ok(const char *p)
{
    if (!p[0] || p[0] == '/' || p[0] == '\\' || strchr(p, ':') || strchr(p, '\\')) return false;
    for (const char *c = p; *c; c++)
        if (c[0] == '.' && c[1] == '.' && (c == p || c[-1] == '/') && (c[2] == '/' || !c[2])) return false;
    return true;
}

static const char *base(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static bool file_here(const char *path)   // (loose, or in a pack: sm_filepack.h)
{
    return smfile_exists(path);
}

static void resolve(CreditCard *c, const char *dir)
{
    char rel[CREDIT_PATH];
    copy(rel, sizeof rel, c->image);
    c->image[0] = 0;
    if (rel[0] && rel_ok(rel)) snprintf(c->image, sizeof c->image, "%s/%s", dir, rel);
}

void credit_theme_clear(void)
{
    credit_clear("theme");
    memset(&s_th, 0, sizeof s_th);
}

void credit_theme_set(const char *dir, const CreditDecl *d, s32 n)
{
    credit_theme_clear();
    if (!dir || !d || n <= 0) return;
    copy(s_th.dir, sizeof s_th.dir, dir);
    s_th.n = n < CREDIT_DECL_MAX ? n : CREDIT_DECL_MAX;
    memcpy(s_th.d, d, (size_t)s_th.n * sizeof s_th.d[0]);
    for (s32 i = 0; i < s_th.n; i++) {
        resolve(&s_th.d[i].card, s_th.dir);
        if (s_th.d[i].key[0]) continue;   // (keyed: pushed when its image shows)
        char id[CREDIT_ID];
        snprintf(id, sizeof id, "s%d", (int)i);
        credit_push("theme", id, &s_th.d[i].card);
    }
}

bool credit_image_show(const char *slot, const char *image)
{
    if (!slot || !*slot) return false;
    char id[CREDIT_ID];
    snprintf(id, sizeof id, "img:%s", slot);
    const char *shown = image ? base(image) : "";
    for (s32 i = 0; i < s_th.n && *shown; i++) {
        if (!s_th.d[i].key[0] || strcmp(base(s_th.d[i].key), shown)) continue;
        CreditCard c = s_th.d[i].card;
        if (!c.image[0] && image && image[0] == '/' && file_here(image)) copy(c.image, sizeof c.image, image);   // (the shown picture itself)
        if (!c.image[0] && rel_ok(s_th.d[i].key)) {
            snprintf(c.image, sizeof c.image, "%s/%s", s_th.dir, s_th.d[i].key);
            if (!file_here(c.image)) c.image[0] = 0;
        }
        return credit_push("theme", id, &c);
    }
    credit_remove("theme", id);
    return false;
}

void credit_image_hide(const char *slot)
{
    if (!slot || !*slot) return;
    char id[CREDIT_ID];
    snprintf(id, sizeof id, "img:%s", slot);
    credit_remove("theme", id);
}

// --- opening a URL -----------------------------------------------------------------------------------------------

static CreditUrlOpener s_open;
static char s_last[CREDIT_URL];

void credit_set_url_opener(CreditUrlOpener fn) { s_open = fn; }

bool credit_open_url(const char *url)
{
    copy(s_last, sizeof s_last, url);
    if (!url || (strncmp(url, "http://", 7) && strncmp(url, "https://", 8))) return false;
    if (!s_open || getenv("SM_CREDIT_NO_OPEN")) {
        printf("credits: would open %s\n", url);
        fflush(stdout);
        return false;
    }
    return s_open(url);
}

