// suitedit.c — data/suits/<game>.toml and sets.toml rewritten in place (suitedit.h). Presentation tooling only.
#include "suitedit.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct StBlock {
    char key[96];     // the header's name
    char *text;       // the block as read: its header line to the next header (its trailing blank lines too)
} StBlock;

struct SuitText {
    char *head;       // the text before the first block
    StBlock *b;
    int n, cap;
};

static char *dupn(const char *s, size_t n)
{
    char *o = (char *)malloc(n + 1);
    memcpy(o, s, n);
    o[n] = 0;
    return o;
}

typedef struct Sb { char *s; size_t len, cap; } Sb;

static void sb_add(Sb *b, const char *t, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        b->cap = (b->len + n + 1) * 2;
        b->s = (char *)realloc(b->s, b->cap);
    }
    memcpy(b->s + b->len, t, n);
    b->len += n;
    b->s[b->len] = 0;
}

static void sb_str(Sb *b, const char *t) { sb_add(b, t, strlen(t)); }

static char *sb_done(Sb *b)
{
    if (!b->s) sb_add(b, "", 0);
    return b->s;
}

// A header line "[name]" (leading blanks allowed): its name into out.
static bool header(const char *line, char *out, size_t n)
{
    while (*line == ' ' || *line == '\t') line++;
    if (*line != '[' || line[1] == '[') return false;
    size_t k = 0;
    for (line++; *line && *line != ']' && *line != '\n' && k + 1 < n; line++) out[k++] = *line;
    out[k] = 0;
    return *line == ']' && k > 0;
}

SuitText *suittext_parse(const char *text)
{
    SuitText *t = (SuitText *)calloc(1, sizeof *t);
    if (!text) text = "";
    const char *p = text, *start = NULL;
    char key[96] = "";
    for (;;) {
        const char *eol = strchr(p, '\n');
        const char *next = eol ? eol + 1 : p + strlen(p);
        char k[96];
        const bool end = !*p, hd = !end && header(p, k, sizeof k);
        if (hd || end) {
            if (start) {
                if (t->n == t->cap) t->cap = t->cap ? t->cap * 2 : 128, t->b = (StBlock *)realloc(t->b, sizeof *t->b * (size_t)t->cap);
                StBlock *b = &t->b[t->n++];
                memset(b, 0, sizeof *b);
                snprintf(b->key, sizeof b->key, "%s", key);
                b->text = dupn(start, (size_t)(p - start));
            } else {
                t->head = dupn(text, (size_t)(p - text));
            }
            if (end) break;
            start = p;
            snprintf(key, sizeof key, "%s", k);
        }
        p = next;
    }
    return t;
}

SuitText *suittext_load(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return suittext_parse("");
    fseek(fp, 0, SEEK_END);
    const long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    char *s = (char *)malloc(n > 0 ? (size_t)n + 1 : 1);
    const size_t got = n > 0 ? fread(s, 1, (size_t)n, fp) : 0;
    s[got] = 0;
    fclose(fp);
    SuitText *t = suittext_parse(s);
    free(s);
    return t;
}

void suittext_free(SuitText *t)
{
    if (!t) return;
    for (int i = 0; i < t->n; i++) free(t->b[i].text);
    free(t->b), free(t->head), free(t);
}

int suittext_count(const SuitText *t) { return t ? t->n : 0; }
const char *suittext_key(const SuitText *t, int i) { return t && i >= 0 && i < t->n ? t->b[i].key : ""; }

static int find(const SuitText *t, const char *key)
{
    for (int i = 0; t && i < t->n; i++)
        if (!strcmp(t->b[i].key, key)) return i;
    return -1;
}

bool suittext_has(const SuitText *t, const char *key) { return find(t, key) >= 0; }

char *suittext_text(const SuitText *t)
{
    Sb b = { 0 };
    if (t->head) sb_str(&b, t->head);
    for (int i = 0; i < t->n; i++) sb_str(&b, t->b[i].text);
    return sb_done(&b);
}

bool suittext_save(const SuitText *t, const char *path)
{
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return false;
    char *s = suittext_text(t);
    const size_t n = strlen(s);
    bool ok = fwrite(s, 1, n, fp) == n;
    free(s);
    ok = fclose(fp) == 0 && ok;
    if (ok) ok = rename(tmp, path) == 0;
    else remove(tmp);
    return ok;
}

void suittext_remove(SuitText *t, const char *key)
{
    const int i = find(t, key);
    if (i < 0) return;
    free(t->b[i].text);
    memmove(&t->b[i], &t->b[i + 1], sizeof *t->b * (size_t)(t->n - 1 - i));
    t->n--;
    // (the block before it was separated from it by its own trailing blank line: the last block keeps one newline, as the files end)
    if (i == t->n && i > 0) {
        char *s = t->b[i - 1].text;
        size_t l = strlen(s);
        while (l > 1 && s[l - 1] == '\n' && s[l - 2] == '\n') s[--l] = 0;
    }
}

// A line's key ("offset"); NULL: not a key line.
static const char *line_key(const char *line, char *key, size_t n)
{
    while (*line == ' ' || *line == '\t') line++;
    if (!isalpha((unsigned char)*line) && *line != '_') return NULL;
    size_t k = 0;
    while ((isalnum((unsigned char)*line) || *line == '_') && k + 1 < n) key[k++] = *line++;
    key[k] = 0;
    while (*line == ' ' || *line == '\t') line++;
    return *line == '=' ? line + 1 : NULL;
}

static int key_rank(const char *key, const char *const *order, int norder)
{
    for (int i = 0; i < norder; i++)
        if (!strcmp(key, order[i])) return i;
    return -1;
}

// The block's text with `key` set to `line` ("" taken out): its line replaced where it is (a second one of the key dropped), else put after
// the last line of a key before it in `order` (none: before the block's first key line; no key lines: after its header and comments).
static char *set_key(const char *text, const char *key, const char *line, const char *const *order, int norder)
{
    const size_t tl = strlen(text);
    size_t body = tl;   // (the trailing blank lines apart)
    while (body > 1 && text[body - 1] == '\n' && text[body - 2] == '\n') body--;
    const int rk = key_rank(key, order, norder);
    // where a new line goes
    size_t ins = (size_t)-1, first_key = (size_t)-1, last_text = 0;
    bool present = false;
    char ln[16384], k[64];
    for (size_t p = 0; p < body;) {
        const char *eol = (const char *)memchr(text + p, '\n', body - p);
        const size_t e = eol ? (size_t)(eol - text) : body;
        const size_t l = e - p < sizeof ln - 1 ? e - p : sizeof ln - 1;
        memcpy(ln, text + p, l), ln[l] = 0;
        const size_t next = eol ? e + 1 : body;
        if (line_key(ln, k, sizeof k)) {
            if (first_key == (size_t)-1) first_key = p;
            if (!strcmp(k, key)) present = true;
            const int r = key_rank(k, order, norder);
            if (r >= 0 && rk >= 0 && r < rk) ins = next;
        }
        if (l) last_text = next;
        p = next;
    }
    if (ins == (size_t)-1) ins = first_key != (size_t)-1 ? first_key : last_text;
    Sb out = { 0 };
    bool done = present ? false : !line[0];
    for (size_t p = 0; p < body;) {
        if (!done && !present && p == ins) {
            sb_str(&out, line), sb_add(&out, "\n", 1);
            done = true;
        }
        const char *eol = (const char *)memchr(text + p, '\n', body - p);
        const size_t e = eol ? (size_t)(eol - text) : body;
        const size_t l = e - p < sizeof ln - 1 ? e - p : sizeof ln - 1;
        memcpy(ln, text + p, l), ln[l] = 0;
        const size_t next = eol ? e + 1 : body;
        if (line_key(ln, k, sizeof k) && !strcmp(k, key)) {
            if (!done && line[0]) sb_str(&out, line), sb_add(&out, "\n", 1);
            done = true;
        } else {
            sb_add(&out, text + p, next - p);
        }
        p = next;
    }
    if (!done && line[0]) {   // (at the block's end)
        if (out.len && out.s[out.len - 1] != '\n') sb_add(&out, "\n", 1);
        sb_str(&out, line), sb_add(&out, "\n", 1);
    }
    sb_add(&out, text + body, tl - body);
    return sb_done(&out);
}

static void block_set(StBlock *b, const char *key, const char *line, const char *const *order, int norder)
{
    char *t = set_key(b->text, key, line, order, norder);
    free(b->text);
    b->text = t;
}

// A new block "[key]\n" (with a comment when given) put at `at`, a blank line between it and its neighbours.
static StBlock *insert_block(SuitText *t, int at, const char *key, const char *comment)
{
    if (t->n == t->cap) t->cap = t->cap ? t->cap * 2 : 128, t->b = (StBlock *)realloc(t->b, sizeof *t->b * (size_t)t->cap);
    memmove(&t->b[at + 1], &t->b[at], sizeof *t->b * (size_t)(t->n - at));
    t->n++;
    StBlock *nb = &t->b[at];
    memset(nb, 0, sizeof *nb);
    snprintf(nb->key, sizeof nb->key, "%s", key);
    char s[600];
    if (comment && comment[0]) snprintf(s, sizeof s, "[%s]\n# %s\n%s", key, comment, at + 1 < t->n ? "\n" : "");
    else snprintf(s, sizeof s, "[%s]\n%s", key, at + 1 < t->n ? "\n" : "");
    nb->text = dupn(s, strlen(s));
    // the text before it ends with a blank line
    char **prev = at > 0 ? &t->b[at - 1].text : &t->head;
    if (*prev && (*prev)[0]) {
        const size_t l = strlen(*prev);
        const char *add = (*prev)[l - 1] != '\n' ? "\n\n" : l < 2 || (*prev)[l - 2] != '\n' ? "\n" : "";
        if (add[0]) {
            *prev = (char *)realloc(*prev, l + strlen(add) + 1);
            memcpy(*prev + l, add, strlen(add) + 1);
        }
    }
    return nb;
}

// --- <game>.toml ------------------------------------------------------------------------------------------------------------

static void entry_key(char *out, size_t n, const char *fighter, const char *costume)
{
    if (costume && costume[0]) snprintf(out, n, "%s.%s", fighter, costume);
    else snprintf(out, n, "%s", fighter);
}

bool suittext_entry(const SuitText *t, const char *fighter, const char *costume, SuitEntry *out)
{
    char k[96];
    entry_key(k, sizeof k, fighter, costume);
    const int i = find(t, k);
    suit_entry_clear(out);
    if (i < 0) return false;
    SuitFile *f = suitfile_parse(t->b[i].text);
    SuitEntry *e = suitfile_get(f, fighter, costume);
    if (e) *out = *e;
    suitfile_free(f);
    return e != NULL;
}

bool suittext_resolve(const SuitText *t, const char *fighter, const char *costume, SuitEntry *out, bool *own)
{
    char *s = suittext_text(t);
    SuitFile *f = suitfile_parse(s);
    free(s);
    const bool ok = suitfile_resolve(f, fighter, costume, out, own);
    suitfile_free(f);
    return ok;
}

void suittext_put_entry(SuitText *t, const char *fighter, const char *costume, const SuitEntry *was, const SuitEntry *now, const SuitEntry *base)
{
    char k[96];
    entry_key(k, sizeof k, fighter, costume);
    const bool cos = costume && costume[0];
    int i = find(t, k);
    if (i < 0) {   // after the fighter's last block (its costumes'), else at the end
        int at = t->n;
        const size_t fl = strlen(fighter);
        for (int j = 0; j < t->n; j++)
            if (!strcmp(t->b[j].key, fighter) || (!strncmp(t->b[j].key, fighter, fl) && t->b[j].key[fl] == '.')) at = j + 1;
        insert_block(t, at, k, NULL);
        i = at;
        was = NULL;
    }
    static char a[8192], b[8192], c[8192];
    for (int q = 0; q < SUIT_ENTRY_KEYS; q++) {
        const char *key = kSuitEntryKey[q];
        suit_entry_line(now, cos, key, b, sizeof b);
        if (was) {
            suit_entry_line(was, cos, key, a, sizeof a);
            if (!strcmp(a, b)) continue;
        } else if (cos && base && suit_entry_key_inherits(key)) {
            suit_entry_line(base, true, key, c, sizeof c);
            if (!strcmp(c, b)) continue;   // (inherited as it is)
        } else if (!b[0]) {
            continue;
        }
        block_set(&t->b[i], key, b, kSuitEntryKey, SUIT_ENTRY_KEYS);
    }
}

// --- sets.toml ------------------------------------------------------------------------------------------------------------

static const char *const kSetKeys[SUIT_DECALS + 1] = { "shirt_front", "shirt_back", "pants_front", "cuff", "belt", "skirt_hem", "color" };

void suit_set_line(const SuitSet *s, const char *key, char *out, size_t n)
{
    out[0] = 0;
    if (!strcmp(key, "color")) {
        char c[8];
        snprintf(c, sizeof c, "#%02x%02x%02x", s->color[0], s->color[1], s->color[2]);
        if (strcmp(c, SUIT_COLOR_DEFAULT)) snprintf(out, n, "color = \"%s\"", c);
        return;
    }
    for (int k = 0; k < SUIT_DECALS; k++)
        if (!strcmp(key, kSuitDecalName[k]) && s->file[k][0]) snprintf(out, n, "%s = \"%s\"", key, s->file[k]);
}

void suittext_put_set(SuitText *t, const SuitSet *was, const SuitSet *now)
{
    char k[96];
    snprintf(k, sizeof k, "set.%s", now->name);
    int i = find(t, k);
    if (i < 0) insert_block(t, t->n, k, NULL), i = t->n - 1, was = NULL;
    char a[200], b[200];
    for (int q = 0; q < SUIT_DECALS + 1; q++) {
        suit_set_line(now, kSetKeys[q], b, sizeof b);
        if (was) {
            suit_set_line(was, kSetKeys[q], a, sizeof a);
            if (!strcmp(a, b)) continue;
        } else if (!b[0]) {
            continue;
        }
        block_set(&t->b[i], kSetKeys[q], b, kSetKeys, SUIT_DECALS + 1);
    }
}

void suittext_put_tuning(SuitText *t, const SuitTuning *was, const SuitTuning *now)
{
    char a[120], b[120];
    int i = find(t, "tuning");
    for (int q = 0; q < SUIT_TUNING_KEYS; q++) {
        suit_tuning_line(now, q, b, sizeof b);
        suit_tuning_line(was ? was : &kSuitTuningDefault, q, a, sizeof a);
        if (!strcmp(a, b) && (i >= 0 || !b[0])) continue;
        if (i < 0)
            insert_block(t, t->n, "tuning",
                         "The global knobs (data/suits/README.md \"Tuning\"): what a fighter's entry doesn't say and the generated skirt's motion"),
                i = t->n - 1;
        block_set(&t->b[i], kSuitTuningKey[q], b, kSuitTuningKey, SUIT_TUNING_KEYS);
    }
}
