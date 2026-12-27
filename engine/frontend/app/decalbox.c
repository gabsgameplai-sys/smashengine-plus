// decalbox.c — data/suits/decal_boxes.toml read and rewritten in place (decalbox.h). Presentation only.
#include "decalbox.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct DbBlock {
    char key[96];     // "game.fighter"
    char *text;       // the block as read: its header line to the next block's (its trailing blank lines too)
    bool fresh;       // made by decalbox_put (blank lines put around it)
} DbBlock;

struct DecalBoxFile {
    char *head;       // the text before the first block
    DbBlock *b;
    int n, cap;
};

static const char *const kGames[5] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

static char *dupn(const char *s, size_t n)
{
    char *o = (char *)malloc(n + 1);
    memcpy(o, s, n);
    o[n] = 0;
    return o;
}

// A header line "[game.fighter]" (leading blanks allowed): its key into out.
static bool header(const char *line, char *out, size_t n)
{
    while (*line == ' ' || *line == '\t') line++;
    if (*line != '[') return false;
    size_t k = 0;
    for (line++; *line && *line != ']' && *line != '\n' && k + 1 < n; line++) out[k++] = *line;
    out[k] = 0;
    return *line == ']' && strchr(out, '.') != NULL;
}

DecalBoxFile *decalbox_parse(const char *text)
{
    DecalBoxFile *f = (DecalBoxFile *)calloc(1, sizeof *f);
    if (!text) text = "";
    const char *p = text, *start = NULL;   // start: the current block's header
    char key[96] = "";
    for (;;) {
        const char *eol = strchr(p, '\n');
        const char *next = eol ? eol + 1 : p + strlen(p);
        char k[96];
        const bool end = !*p, hd = !end && header(p, k, sizeof k);
        if (hd || end) {
            if (start) {
                if (f->n == f->cap) f->cap = f->cap ? f->cap * 2 : 128, f->b = (DbBlock *)realloc(f->b, sizeof *f->b * (size_t)f->cap);
                DbBlock *b = &f->b[f->n++];
                memset(b, 0, sizeof *b);
                snprintf(b->key, sizeof b->key, "%s", key);
                b->text = dupn(start, (size_t)(p - start));
            } else {
                f->head = dupn(text, (size_t)(p - text));
            }
            if (end) break;
            start = p;
            snprintf(key, sizeof key, "%s", k);
        }
        p = next;
    }
    return f;
}

DecalBoxFile *decalbox_load(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return decalbox_parse("");
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    char *s = (char *)malloc(n > 0 ? (size_t)n + 1 : 1);
    size_t got = n > 0 ? fread(s, 1, (size_t)n, fp) : 0;
    s[got] = 0;
    fclose(fp);
    DecalBoxFile *f = decalbox_parse(s);
    free(s);
    return f;
}

void decalbox_free(DecalBoxFile *f)
{
    if (!f) return;
    for (int i = 0; i < f->n; i++) free(f->b[i].text);
    free(f->b), free(f->head), free(f);
}

int decalbox_count(const DecalBoxFile *f) { return f ? f->n : 0; }
const char *decalbox_key(const DecalBoxFile *f, int i) { return f && i >= 0 && i < f->n ? f->b[i].key : ""; }

static int find(const DecalBoxFile *f, const char *game, const char *fighter)
{
    char k[96];
    snprintf(k, sizeof k, "%s.%s", game, fighter);
    for (int i = 0; i < f->n; i++)
        if (!strcmp(f->b[i].key, k)) return i;
    return -1;
}

// A line's key ("front"), its value after '=' (NULL: not a key line).
static const char *line_key(const char *line, char *key, size_t n)
{
    while (*line == ' ' || *line == '\t') line++;
    if (!isalpha((unsigned char)*line)) return NULL;
    size_t k = 0;
    while ((isalnum((unsigned char)*line) || *line == '_') && k + 1 < n) key[k++] = *line++;
    key[k] = 0;
    while (*line == ' ' || *line == '\t') line++;
    return *line == '=' ? line + 1 : NULL;
}

// ["a", "b"] into names.
static s32 parse_names(const char *v, char (*out)[32], s32 max)
{
    s32 n = 0;
    const char *p = strchr(v, '[');
    if (!p) return 0;
    for (p++; *p && *p != ']' && n < max;) {
        const char *q = strchr(p, '"');
        if (!q) break;
        const char *e = strchr(q + 1, '"');
        if (!e) break;
        size_t l = (size_t)(e - q - 1);
        if (l && l < 32) memcpy(out[n], q + 1, l), out[n][l] = 0, n++;
        p = e + 1;
        while (*p == ',' || *p == ' ' || *p == '\t') p++;
    }
    return n;
}

static void parse_block(const char *text, DecalBox *b)
{
    memset(b, 0, sizeof *b);
    b->side = 'f';
    for (const char *p = text; *p;) {
        const char *eol = strchr(p, '\n');
        size_t l = eol ? (size_t)(eol - p) : strlen(p);
        char line[1024];
        if (l >= sizeof line) l = sizeof line - 1;
        memcpy(line, p, l), line[l] = 0;
        p = eol ? eol + 1 : p + strlen(p);
        char key[32];
        const char *v = line_key(line, key, sizeof key);
        if (!v) continue;
        if (!strcmp(key, "side")) b->side = strstr(v, "both") ? '2' : strstr(v, "back") ? 'b' : 'f';
        else if (!strcmp(key, "skip")) b->skip = strstr(v, "true") != NULL;
        else if (!strcmp(key, "front") || !strcmp(key, "back")) {
            const int k = key[0] == 'b';
            f32 *q = b->box[k];
            b->has[k] = sscanf(v, " [ %f , %f , %f , %f ]", &q[0], &q[1], &q[2], &q[3]) == 4 && q[2] > q[0] && q[3] > q[1];
        } else if (!strcmp(key, "cut")) b->ncut = parse_names(v, b->cut, DECALBOX_JOINTS);
        else if (!strcmp(key, "keep")) b->nkeep = parse_names(v, b->keep, DECALBOX_JOINTS);
    }
}

bool decalbox_get(const DecalBoxFile *f, const char *game, const char *fighter, DecalBox *out)
{
    const int i = f ? find(f, game, fighter) : -1;
    if (i < 0) {
        memset(out, 0, sizeof *out);
        out->side = 'f';
        return false;
    }
    parse_block(f->b[i].text, out);
    return true;
}

char decalbox_side(const DecalBox *b)
{
    char s = b->side;
    if (s == '2' && !(b->has[0] && b->has[1])) s = b->has[1] ? 'b' : 'f';
    if (s == 'f' && !b->has[0] && b->has[1]) s = 'b';
    if (s == 'b' && !b->has[1] && b->has[0]) s = 'f';
    return b->has[0] || b->has[1] ? s : 0;
}

void decalbox_num(char *out, size_t n, f32 v)
{
    if (v > -1e-9F && v < 1e-9F) {
        snprintf(out, n, "0");
        return;
    }
    snprintf(out, n, "%.4f", (double)v);
    char *dot = strchr(out, '.');
    if (!dot) return;
    size_t l = strlen(out);
    while (l && out[l - 1] == '0') out[--l] = 0;
    if (l && out[l - 1] == '.') out[--l] = 0;
    if (!strcmp(out, "-0")) snprintf(out, n, "0");
}

// The line for a key ("" when the block says nothing of it).
static void key_line(const DecalBox *b, const char *key, char *out, size_t n)
{
    out[0] = 0;
    const bool any = b->has[0] || b->has[1];
    if (!strcmp(key, "side")) {
        if (any) snprintf(out, n, "side = \"%s\"", b->side == '2' ? "both" : b->side == 'b' ? "back" : "front");
    } else if (!strcmp(key, "front") || !strcmp(key, "back")) {
        const int k = key[0] == 'b';
        if (!b->has[k]) return;
        char v[4][24];
        for (int j = 0; j < 4; j++) decalbox_num(v[j], sizeof v[j], b->box[k][j]);
        snprintf(out, n, "%s = [%s, %s, %s, %s]", key, v[0], v[1], v[2], v[3]);
    } else if (!strcmp(key, "skip")) {
        if (b->skip) snprintf(out, n, "skip = true");
    } else if (!strcmp(key, "cut") || !strcmp(key, "keep")) {
        const bool cut = key[0] == 'c';
        const s32 m = cut ? b->ncut : b->nkeep;
        if (!m) return;
        size_t o = (size_t)snprintf(out, n, "%s = [", key);
        for (s32 i = 0; i < m && o < n; i++) o += (size_t)snprintf(out + o, n - o, "%s\"%s\"", i ? ", " : "", cut ? b->cut[i] : b->keep[i]);
        if (o < n) snprintf(out + o, n - o, "]");
    }
}

static const char *const kKeys[6] = { "side", "front", "back", "skip", "cut", "keep" };

static void sb_add(char **s, size_t *len, size_t *cap, const char *t, size_t n)
{
    if (*len + n + 1 > *cap) {
        *cap = (*len + n + 1) * 2;
        *s = (char *)realloc(*s, *cap);
    }
    memcpy(*s + *len, t, n);
    *len += n;
    (*s)[*len] = 0;
}

// The block's text with the six keys set from b: a key's line replaced where it is, taken out when it has nothing to say, a new one
// after the last of the block's key lines (else at its end, before its trailing blank lines).
static char *rewrite(const char *text, const DecalBox *b)
{
    // the lines (their trailing blank lines apart)
    size_t tl = strlen(text);
    size_t body = tl;
    while (body > 0 && text[body - 1] == '\n') {   // (the trailing newlines: the last line's own and the blank lines after it)
        size_t k = body - 1;
        if (k > 0 && text[k - 1] == '\n') body = k;
        else break;
    }
    char *out = NULL;
    size_t len = 0, cap = 0;
    bool done[6] = { false };
    char ln[1024];
    // the last key line's end: where new keys go (no key lines: the block's end)
    size_t ins = body;
    for (size_t p = 0; p < body;) {
        const char *eol = (const char *)memchr(text + p, '\n', body - p);
        size_t e = eol ? (size_t)(eol - text) : body;
        size_t l = e - p < sizeof ln - 1 ? e - p : sizeof ln - 1;
        memcpy(ln, text + p, l), ln[l] = 0;
        char key[32];
        if (line_key(ln, key, sizeof key)) ins = eol ? e + 1 : body;
        p = eol ? e + 1 : body;
    }
    for (size_t p = 0; p < body;) {
        const char *eol = (const char *)memchr(text + p, '\n', body - p);
        size_t e = eol ? (size_t)(eol - text) : body;
        size_t l = e - p < sizeof ln - 1 ? e - p : sizeof ln - 1;
        memcpy(ln, text + p, l), ln[l] = 0;
        char key[32];
        const char *v = line_key(ln, key, sizeof key);
        int ki = -1;
        for (int k = 0; v && k < 6; k++)
            if (!strcmp(key, kKeys[k])) ki = k;
        if (ki >= 0) {
            if (!done[ki]) {
                char nl[1100];
                key_line(b, kKeys[ki], nl, sizeof nl);
                if (nl[0]) sb_add(&out, &len, &cap, nl, strlen(nl)), sb_add(&out, &len, &cap, "\n", 1);
                done[ki] = true;
            }
        } else {
            sb_add(&out, &len, &cap, text + p, e - p);
            sb_add(&out, &len, &cap, "\n", 1);
        }
        p = eol ? e + 1 : body;
        if (p == ins || (p >= body && ins >= body)) {   // (the keys the block didn't have)
            for (int k = 0; k < 6; k++) {
                if (done[k]) continue;
                char nl[1100];
                key_line(b, kKeys[k], nl, sizeof nl);
                if (nl[0]) sb_add(&out, &len, &cap, nl, strlen(nl)), sb_add(&out, &len, &cap, "\n", 1);
                done[k] = true;
            }
            ins = (size_t)-1;
        }
    }
    // the trailing blank lines as they were
    size_t nl0 = 0;
    for (size_t k = body; k < tl; k++) nl0 += text[k] == '\n';
    for (size_t k = 0; k < nl0; k++) sb_add(&out, &len, &cap, "\n", 1);
    if (!out) sb_add(&out, &len, &cap, "", 0);
    return out;
}

static int game_rank(const char *key)
{
    for (int g = 0; g < 5; g++) {
        const size_t l = strlen(kGames[g]);
        if (!strncmp(key, kGames[g], l) && key[l] == '.') return g;
    }
    return 99;
}

static int key_cmp(const char *a, const char *b)
{
    const int ga = game_rank(a), gb = game_rank(b);
    return ga != gb ? ga - gb : strcmp(a, b);
}

void decalbox_put(DecalBoxFile *f, const char *game, const char *fighter, const DecalBox *b, const char *comment)
{
    int i = find(f, game, fighter);
    if (i < 0) {   // a new block in its sorted place
        char k[96];
        snprintf(k, sizeof k, "%s.%s", game, fighter);
        int at = f->n;
        for (int j = 0; j < f->n; j++)
            if (key_cmp(k, f->b[j].key) < 0) {
                at = j;
                break;
            }
        if (f->n == f->cap) f->cap = f->cap ? f->cap * 2 : 128, f->b = (DbBlock *)realloc(f->b, sizeof *f->b * (size_t)f->cap);
        memmove(&f->b[at + 1], &f->b[at], sizeof *f->b * (size_t)(f->n - at));
        f->n++;
        DbBlock *nb = &f->b[at];
        memset(nb, 0, sizeof *nb);
        snprintf(nb->key, sizeof nb->key, "%s", k);
        char t[400];
        if (comment && comment[0]) snprintf(t, sizeof t, "[%s]\n# %s\n", k, comment);
        else snprintf(t, sizeof t, "[%s]\n", k);
        nb->text = dupn(t, strlen(t));
        nb->fresh = true;
        i = at;
    }
    char *t = rewrite(f->b[i].text, b);
    free(f->b[i].text);
    f->b[i].text = t;
}

char *decalbox_text(const DecalBoxFile *f)
{
    char *out = NULL;
    size_t len = 0, cap = 0;
    sb_add(&out, &len, &cap, f->head ? f->head : "", f->head ? strlen(f->head) : 0);
    for (int i = 0; i < f->n; i++) {
        const DbBlock *b = &f->b[i];
        const bool sep = b->fresh || (i > 0 && f->b[i - 1].fresh);   // (a block put in: a blank line before it)
        if (sep && len > 0) {
            if (out[len - 1] != '\n') sb_add(&out, &len, &cap, "\n", 1);
            if (len < 2 || out[len - 2] != '\n') sb_add(&out, &len, &cap, "\n", 1);
        }
        sb_add(&out, &len, &cap, b->text, strlen(b->text));
    }
    return out;
}

bool decalbox_save(const DecalBoxFile *f, const char *path)
{
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return false;
    char *t = decalbox_text(f);
    const size_t n = strlen(t);
    bool ok = fwrite(t, 1, n, fp) == n;
    free(t);
    ok = fclose(fp) == 0 && ok;
    if (ok) ok = rename(tmp, path) == 0;
    else remove(tmp);
    return ok;
}
