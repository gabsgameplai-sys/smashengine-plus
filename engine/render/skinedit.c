// skinedit.c — see skinedit.h. Tooling, never sim code.
#include "skinedit.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rm_png.h"   // rm_mkdirs

// --- text helpers --------------------------------------------------------------------------------------------

typedef struct Buf { char *p; size_t n, cap; } Buf;

static void bput(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void bput(Buf *b, const char *fmt, ...)
{
    for (;;) {
        va_list ap;
        va_start(ap, fmt);
        size_t room = b->cap - b->n;
        int k = vsnprintf(b->p ? b->p + b->n : NULL, b->p ? room : 0, fmt, ap);
        va_end(ap);
        if (k < 0) return;
        if (b->p && (size_t)k < room) {
            b->n += (size_t)k;
            return;
        }
        size_t want = b->n + (size_t)k + 1;
        b->cap = b->cap ? b->cap : 256;
        while (b->cap < want) b->cap *= 2;
        b->p = realloc(b->p, b->cap);
    }
}

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *s = malloc(n > 0 ? (size_t)n + 1 : 1);
    size_t got = n > 0 ? fread(s, 1, (size_t)n, f) : 0;
    s[got] = 0;
    fclose(f);
    return s;
}

// Write a file through a temporary beside it (a crash never leaves half a file).
static bool write_file(const char *path, const char *text, char *err, size_t errlen)
{
    char dir[1024], tmp[1100];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) *slash = 0, rm_mkdirs(dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        snprintf(err, errlen, "%s: %s", tmp, strerror(errno));
        return false;
    }
    size_t n = strlen(text);
    bool ok = fwrite(text, 1, n, f) == n;
    ok &= fclose(f) == 0;
    if (!ok || rename(tmp, path) != 0) {
        snprintf(err, errlen, "%s: %s", path, strerror(errno));
        remove(tmp);
        return false;
    }
    return true;
}

// --- the document ----------------------------------------------------------------------------------------------

void sk_edit_init(SkEditDoc *d) { memset(d, 0, sizeof *d); }

static const char *line_end(const char *p)
{
    while (*p && *p != '\n') p++;
    return p;
}

static const char *skip_sp(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r') p++;
    return p;
}

int sk_edit_parse(SkEditDoc *d, const SkTaxonomy *t, const char *text, char *err, size_t errlen)
{
    sk_edit_init(d);
    SkOverrides *o = malloc(sizeof *o);
    if (sk_overrides_parse(o, t, text, err, errlen)) {
        free(o);
        return -1;
    }
    d->has_species = o->has_species, d->species = o->species;
    d->n = o->n;
    memcpy(d->o, o->o, sizeof d->o[0] * (size_t)o->n);
    free(o);
    // the comments: the leading block, and the lines just above each [[table]]
    Buf pend = { 0 };
    bool in_header = true;
    s32 entry = 0;
    for (const char *p = text; *p;) {
        const char *e = line_end(p), *q = skip_sp(p);
        size_t len = (size_t)(e - p);
        if (*q == '#') {
            if (in_header) {
                size_t h = strlen(d->header);
                if (h + len + 2 < sizeof d->header) memcpy(d->header + h, p, len), d->header[h + len] = '\n', d->header[h + len + 1] = 0;
            } else {
                bput(&pend, "%.*s\n", (int)len, p);
            }
        } else if (q == e || *q == '\n') {
            in_header = false;   // a blank line ends the leading block
        } else if (q[0] == '[' && q[1] == '[') {
            in_header = false;
            if (entry < d->n && pend.n) {
                size_t k = pend.n < SK_EDIT_COMMENT - 1 ? pend.n : SK_EDIT_COMMENT - 1;
                memcpy(d->comment[entry], pend.p, k);
                d->comment[entry][k] = 0;
            }
            pend.n = 0;
            entry++;
        } else {
            in_header = false;
            pend.n = 0;   // (a comment above a key belongs to no entry)
        }
        p = *e ? e + 1 : e;
    }
    free(pend.p);
    // trailing newlines of the comments are the writer's
    for (s32 i = 0; i < d->n; i++) {
        size_t k = strlen(d->comment[i]);
        while (k && d->comment[i][k - 1] == '\n') d->comment[i][--k] = 0;
    }
    size_t h = strlen(d->header);
    while (h && d->header[h - 1] == '\n') d->header[--h] = 0;
    return 0;
}

bool sk_edit_load(SkEditDoc *d, const SkTaxonomy *t, const char *game, const char *fighter, char *err, size_t errlen)
{
    sk_edit_init(d);
    char path[1024];
    snprintf(path, sizeof path, "%s/%s/%s.toml", sk_skins_dir(), game, fighter);
    char *text = read_file(path);
    if (!text) return true;
    int r = sk_edit_parse(d, t, text, err, errlen);
    free(text);
    return r == 0;
}

static int kind_rank(u8 k) { return k == SK_OV_TEXTURE ? 0 : k == SK_OV_MATERIAL ? 1 : k == SK_OV_MESH ? 2 : 3; }

static bool same_key(const SkOverride *a, const SkOverride *b)
{
    return a->kind == b->kind && !strcmp(a->name, b->name) && (a->kind != SK_OV_REGION || (a->island == b->island && a->cluster == b->cluster));
}

static int cmp_entry(const SkOverride *a, const SkOverride *b)
{
    int r = kind_rank(a->kind) - kind_rank(b->kind);
    if (r) return r;
    r = strcmp(a->name, b->name);
    if (r) return r;
    if (a->kind != SK_OV_REGION) return 0;
    if (a->island != b->island) return a->island < b->island ? -1 : 1;
    return a->cluster < b->cluster ? -1 : a->cluster > b->cluster ? 1 : 0;
}

void sk_edit_normalize(SkEditDoc *d)
{
    // dedupe: the last entry of a key stays (its comment: the first one written that has one)
    s32 n = 0;
    for (s32 i = 0; i < d->n; i++) {
        bool later = false;
        for (s32 j = i + 1; j < d->n && !later; j++) later = same_key(&d->o[i], &d->o[j]);
        if (later) {
            for (s32 j = i + 1; j < d->n; j++)
                if (same_key(&d->o[i], &d->o[j])) {
                    if (!d->comment[j][0] && d->comment[i][0]) memcpy(d->comment[j], d->comment[i], SK_EDIT_COMMENT);
                    break;
                }
            continue;
        }
        if (n != i) d->o[n] = d->o[i], memcpy(d->comment[n], d->comment[i], SK_EDIT_COMMENT);
        n++;
    }
    d->n = n;
    // a stable insertion sort (the order of equal keys can't matter: they were deduped)
    for (s32 a = 1; a < d->n; a++)
        for (s32 b = a; b > 0 && cmp_entry(&d->o[b], &d->o[b - 1]) < 0; b--) {
            SkOverride x = d->o[b];
            d->o[b] = d->o[b - 1], d->o[b - 1] = x;
            char c[SK_EDIT_COMMENT];
            memcpy(c, d->comment[b], sizeof c), memcpy(d->comment[b], d->comment[b - 1], sizeof c), memcpy(d->comment[b - 1], c, sizeof c);
        }
    for (s32 i = d->n; i < SK_MAX_OVERRIDES; i++) memset(&d->o[i], 0, sizeof d->o[i]), d->comment[i][0] = 0;
}

s32 sk_edit_find(const SkEditDoc *d, u8 kind, const char *name, s16 island, s16 cluster)
{
    SkOverride k = { kind, 0, island, cluster, "" };
    snprintf(k.name, sizeof k.name, "%s", name);
    for (s32 i = d->n - 1; i >= 0; i--)
        if (same_key(&d->o[i], &k)) return i;
    return -1;
}

static void remove_at(SkEditDoc *d, s32 i)
{
    for (s32 j = i; j + 1 < d->n; j++) d->o[j] = d->o[j + 1], memcpy(d->comment[j], d->comment[j + 1], SK_EDIT_COMMENT);
    d->n--;
    memset(&d->o[d->n], 0, sizeof d->o[0]);
    d->comment[d->n][0] = 0;
}

bool sk_edit_set(SkEditDoc *d, u8 kind, const char *name, s16 island, s16 cluster, u8 label)
{
    if (!name || !name[0] || (kind == SK_OV_REGION && island < 0)) return false;
    if (kind != SK_OV_REGION) island = cluster = -1;
    bool changed = false;
    // what this one takes over: a texture's regions, an island's clusters
    if (label) {
        for (s32 i = d->n - 1; i >= 0; i--) {
            const SkOverride *e = &d->o[i];
            bool under = e->kind == SK_OV_REGION && !strcmp(e->name, name) &&
                         ((kind == SK_OV_TEXTURE) || (kind == SK_OV_REGION && cluster < 0 && e->island == island && e->cluster >= 0));
            if (under) remove_at(d, i), changed = true;
        }
    }
    s32 at = sk_edit_find(d, kind, name, island, cluster);
    if (!label) {
        if (at >= 0) remove_at(d, at), changed = true;
    } else if (at >= 0) {
        if (d->o[at].label != label) d->o[at].label = label, changed = true;
    } else if (d->n < SK_MAX_OVERRIDES) {
        SkOverride *e = &d->o[d->n];
        memset(e, 0, sizeof *e);
        e->kind = kind, e->label = label, e->island = island, e->cluster = cluster;
        snprintf(e->name, sizeof e->name, "%s", name);
        d->comment[d->n][0] = 0;
        d->n++;
        changed = true;
    }
    sk_edit_normalize(d);
    return changed;
}

const char *sk_species_format(const SkTaxonomy *t, SkSpecies sp, char *out, size_t n)
{
    snprintf(out, n, "%s%s%s%s", sp.kind < SK_NSPECIES ? kSkSpeciesNames[sp.kind] : "human",
             sp.skin && sp.kind >= SK_CREATURE ? " +skin" : "", sp.body ? " " : "", sp.body ? sk_label_name(t, sp.body) : "");
    return out;
}

bool sk_edit_equal(const SkEditDoc *a, const SkEditDoc *b)
{
    if (a->has_species != b->has_species || a->n != b->n) return false;
    if (a->has_species && (a->species.kind != b->species.kind || a->species.skin != b->species.skin || a->species.body != b->species.body))
        return false;
    for (s32 i = 0; i < a->n; i++)
        if (!same_key(&a->o[i], &b->o[i]) || a->o[i].label != b->o[i].label || strcmp(a->comment[i], b->comment[i])) return false;
    return !strcmp(a->header, b->header);
}

static void put_comment(Buf *b, const char *c)
{
    if (!c[0]) return;
    for (const char *p = c; *p;) {
        const char *e = line_end(p);
        const char *q = skip_sp(p);
        bput(b, "%s%.*s\n", *q == '#' ? "" : "# ", (int)(e - p), p);
        p = *e ? e + 1 : e;
    }
}

char *sk_edit_write(const SkEditDoc *src, const SkTaxonomy *t, const char *title)
{
    SkEditDoc *d = malloc(sizeof *d);
    *d = *src;
    sk_edit_normalize(d);
    Buf b = { 0 };
    if (d->header[0]) put_comment(&b, d->header);
    else if (title && title[0]) bput(&b, "# %s: corrections over the auto labels (data/skins/README.md).\n", title);
    else bput(&b, "# Corrections over the auto labels (data/skins/README.md).\n");
    bput(&b, "version = 1\n");
    if (d->has_species) {
        char sp[96];
        bput(&b, "species = \"%s\"\n", sk_species_format(t, d->species, sp, sizeof sp));
    }
    for (s32 i = 0; i < d->n; i++) {
        const SkOverride *e = &d->o[i];
        bput(&b, "\n");
        put_comment(&b, d->comment[i]);
        switch (e->kind) {
        case SK_OV_TEXTURE: bput(&b, "[[texture]]\nname = \"%s\"\n", e->name); break;
        case SK_OV_MATERIAL: bput(&b, "[[material]]\nname = \"%s\"\n", e->name); break;
        case SK_OV_MESH: bput(&b, "[[mesh]]\nname = \"%s\"\n", e->name); break;
        default:
            bput(&b, "[[region]]\ntexture = \"%s\"\nisland = %d\n", e->name, (int)e->island);
            if (e->cluster >= 0) bput(&b, "cluster = %d\n", (int)e->cluster);
            break;
        }
        bput(&b, "label = \"%s\"\n", sk_label_name(t, e->label));
    }
    free(d);
    return b.p;
}

bool sk_edit_save(const SkEditDoc *d, const SkTaxonomy *t, const char *game, const char *fighter, const char *title, char *err,
                  size_t errlen)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s/%s.toml", sk_skins_dir(), game, fighter);
    if (!d->n && !d->has_species) {   // nothing to correct: no file
        if (remove(path) != 0 && errno != ENOENT) {
            snprintf(err, errlen, "%s: %s", path, strerror(errno));
            return false;
        }
        return true;
    }
    char *text = sk_edit_write(d, t, title);
    // the labeller must read back what it wrote
    SkOverrides *o = malloc(sizeof *o);
    char e2[256];
    bool ok = sk_overrides_parse(o, t, text, e2, sizeof e2) == 0;
    free(o);
    if (!ok) snprintf(err, errlen, "the written file doesn't parse: %s", e2);
    else ok = write_file(path, text, err, errlen);
    free(text);
    return ok;
}

// --- undo ------------------------------------------------------------------------------------------------------

void sk_hist_free(SkEditHistory *h)
{
    for (s32 i = 0; i < h->n; i++) free(h->snap[i]);
    memset(h, 0, sizeof *h);
}

void sk_hist_reset(SkEditHistory *h, const SkEditDoc *d)
{
    sk_hist_free(h);
    h->snap[0] = malloc(sizeof *d);
    *h->snap[0] = *d;
    h->n = 1, h->cur = 0;
}

void sk_hist_push(SkEditHistory *h, const SkEditDoc *d)
{
    if (h->n && sk_edit_equal(h->snap[h->cur], d)) return;
    for (s32 i = h->cur + 1; i < h->n; i++) free(h->snap[i]);   // the redo branch goes
    h->n = h->n ? h->cur + 1 : 0;
    if (h->n == SK_EDIT_UNDO) {   // the oldest goes
        free(h->snap[0]);
        memmove(h->snap, h->snap + 1, sizeof h->snap[0] * (SK_EDIT_UNDO - 1));
        h->n--;
    }
    h->snap[h->n] = malloc(sizeof *d);
    *h->snap[h->n] = *d;
    h->cur = h->n++;
}

bool sk_hist_undo(SkEditHistory *h, SkEditDoc *d)
{
    if (h->cur <= 0) return false;
    *d = *h->snap[--h->cur];
    return true;
}

bool sk_hist_redo(SkEditHistory *h, SkEditDoc *d)
{
    if (h->cur + 1 >= h->n) return false;
    *d = *h->snap[++h->cur];
    return true;
}

// --- cells -----------------------------------------------------------------------------------------------------

void sk_cells_free(SkCells *c)
{
    for (u32 k = 0; k < c->ntex; k++) {
        SkCellTex *x = &c->t[k];
        free(x->base), free(x->region), free(x->area), free(x->eff), free(x->src), free(x->mesh), free(x->mat);
    }
    free(c->t);
    memset(c, 0, sizeof *c);
}

void sk_cells_build(SkCells *c, const SkLabels *l)
{
    memset(c, 0, sizeof *c);
    c->ntex = l->ntex;
    c->t = calloc(l->ntex ? l->ntex : 1, sizeof *c->t);
    for (u32 k = 0; k < l->ntex; k++) {
        const SkTexMap *m = &l->tex[k];
        SkCellTex *x = &c->t[k];
        x->ncells = ((u32)m->nislands + 1) * SK_MAX_CLUSTERS;
        x->base = calloc(x->ncells, 1), x->region = calloc(x->ncells, 1), x->area = calloc(x->ncells, sizeof *x->area);
        x->eff = calloc(x->ncells, 1), x->src = calloc(x->ncells, 1);
        x->mesh = calloc((size_t)m->nislands + 1, sizeof *x->mesh), x->mat = calloc((size_t)m->nislands + 1, sizeof *x->mat);
        if (!m->island || !m->cluster || !m->ids) continue;
        u32 n = (u32)m->w * m->h;
        for (u32 p = 0; p < n; p++) {
            u32 is = m->island[p], cl = m->cluster[p];
            if (!is || is > m->nislands || cl >= SK_MAX_CLUSTERS) continue;
            u32 ci = SK_CELL(is, cl);
            if (!x->area[ci]++) {
                u8 r = m->ids[p];
                x->region[ci] = r;
                x->base[ci] = r && r <= l->nreg ? l->reg[r].label : 0;
            }
        }
    }
}

typedef struct DomCtx { u32 *tri_at; u32 tri; } DomCtx;
static void dom_px(void *user, u32 texel)
{
    DomCtx *c = user;
    c->tri_at[texel] = c->tri;
}

void sk_cells_dominant(SkCells *c, const SkLabels *l, u32 k, const SkDrawIn *draws, u32 ndraws)
{
    if (k >= c->ntex || k >= l->ntex || !l->tex[k].island) return;
    const SkTexMap *m = &l->tex[k];
    SkCellTex *x = &c->t[k];
    u32 w = m->w, h = m->h, n = w * h;
    u32 *draw_at = malloc(sizeof *draw_at * (n ? n : 1));
    memset(draw_at, 0xFF, sizeof *draw_at * (n ? n : 1));
    DomCtx dc = { draw_at, 0 };
    for (u32 d = 0; d < ndraws; d++) {
        dc.tri = d;
        for (u32 i = 0; i < draws[d].ntri; i++) {
            const f32 *q = draws[d].uv + (size_t)i * 6;
            sk_raster(q[0] * (f32)w, q[1] * (f32)h, q[2] * (f32)w, q[3] * (f32)h, q[4] * (f32)w, q[5] * (f32)h, w, h, dom_px, &dc);
        }
    }
    u32 ni = (u32)m->nislands + 1;
    u32 *cnt = calloc((size_t)ni * (ndraws ? ndraws : 1), sizeof *cnt);
    for (u32 p = 0; p < n; p++) {
        u32 is = m->island[p];
        if (!is || is >= ni || draw_at[p] >= ndraws) continue;
        cnt[(size_t)is * ndraws + draw_at[p]]++;
    }
    for (u32 is = 1; is < ni; is++) {
        u32 best = 0, bd = 0xFFFFFFFFu;
        for (u32 d = 0; d < ndraws; d++)
            if (cnt[(size_t)is * ndraws + d] > best) best = cnt[(size_t)is * ndraws + d], bd = d;
        x->mesh[is] = bd < ndraws ? draws[bd].mesh : NULL;
        x->mat[is] = bd < ndraws ? draws[bd].material : NULL;
    }
    free(cnt);
    free(draw_at);
}

void sk_cells_apply(SkCells *c, const SkLabels *l, const SkEditDoc *d)
{
    for (u32 k = 0; k < c->ntex && k < l->ntex; k++) {
        SkCellTex *x = &c->t[k];
        const char *tex = l->tex[k].name;
        u32 ni = x->ncells / SK_MAX_CLUSTERS;
        for (u32 is = 1; is < ni; is++)
            for (u32 cl = 0; cl < SK_MAX_CLUSTERS; cl++) {
                u32 ci = SK_CELL(is, cl);
                if (!x->area[ci]) continue;
                u8 label = x->base[ci], src = SK_CELL_AUTO;
                u8 r = x->region[ci];
                bool saved = r && r <= l->nreg && (l->reg[r].flags & SK_REG_OVERRIDE);
                if (saved) src = SK_CELL_SAVED;
                bool hit_any = false;
                for (s32 i = 0; d && i < d->n; i++) {
                    const SkOverride *e = &d->o[i];
                    bool hit = false;
                    if (e->kind == SK_OV_TEXTURE) hit = !strcmp(e->name, tex);
                    else if (e->kind == SK_OV_REGION) hit = !strcmp(e->name, tex) && e->island == (s16)is && (e->cluster < 0 || e->cluster == (s16)cl);
                    else if (e->kind == SK_OV_MESH) hit = x->mesh[is] && !strcmp(e->name, x->mesh[is]);
                    else if (e->kind == SK_OV_MATERIAL) hit = x->mat[is] && !strcmp(e->name, x->mat[is]);
                    if (hit) label = e->label, hit_any = true;
                }
                if (hit_any) src = SK_CELL_EDIT;
                else if (saved) src = SK_CELL_STALE;
                // a saved override still in the document reads as the document's
                x->eff[ci] = label, x->src[ci] = src;
            }
    }
}

bool sk_cell_at(const SkLabels *l, u32 k, u32 x, u32 y, u16 *island, u8 *cluster)
{
    if (k >= l->ntex) return false;
    const SkTexMap *m = &l->tex[k];
    if (!m->island || x >= m->w || y >= m->h) return false;
    u32 p = y * m->w + x;
    if (!m->island[p]) return false;
    *island = m->island[p];
    *cluster = m->cluster ? m->cluster[p] : 0;
    return true;
}

// --- review ----------------------------------------------------------------------------------------------------

static const char *const kReviewNames[3] = { "", "ok", "fix" };

int sk_review_parse(SkReview *r, const char *text, char *err, size_t errlen)
{
    memset(r, 0, sizeof *r);
    int line = 0;
    for (const char *p = text; *p;) {
        const char *e = line_end(p), *q = skip_sp(p);
        line++;
        if (*q != '#' && *q != '\n' && q != e && *q != '[') {
            char key[64] = "", val[16] = "";
            const char *k = q;
            size_t kl;
            if (*k == '"') {
                const char *z = strchr(k + 1, '"');
                if (!z || z > e) return snprintf(err, errlen, "line %d: unterminated key", line), -1;
                kl = (size_t)(z - k - 1), k++, q = z + 1;
            } else {
                while (q < e && *q != ' ' && *q != '=' && *q != '\t') q++;
                kl = (size_t)(q - k);
            }
            q = skip_sp(q);
            if (*q != '=') return snprintf(err, errlen, "line %d: expected =", line), -1;
            q = skip_sp(q + 1);
            if (*q == '"') {
                const char *z = strchr(q + 1, '"');
                if (!z || z > e) return snprintf(err, errlen, "line %d: unterminated value", line), -1;
                snprintf(val, sizeof val, "%.*s", (int)(z - q - 1), q + 1);
            } else {
                const char *z = q;
                while (z < e && *z != ' ' && *z != '#' && *z != '\r') z++;
                snprintf(val, sizeof val, "%.*s", (int)(z - q), q);
            }
            snprintf(key, sizeof key, "%.*s", (int)kl, k);
            if (!strcmp(key, "version")) {
                if (strcmp(val, "1")) return snprintf(err, errlen, "line %d: version 1 only", line), -1;
            } else {
                u8 st = !strcmp(val, "ok") ? SK_REVIEW_OK : !strcmp(val, "fix") ? SK_REVIEW_FIX : 255;
                if (st == 255) return snprintf(err, errlen, "line %d: \"ok\" or \"fix\"", line), -1;
                sk_review_set(r, key, st);
            }
        }
        p = *e ? e + 1 : e;
    }
    return 0;
}

char *sk_review_write(const SkReview *r, const char *game)
{
    Buf b = { 0 };
    bput(&b, "# The skin studio's review of %s's auto labels (FRONTEND §3.18): \"ok\" looked right, \"fix\" needs overrides.\n",
         game);
    bput(&b, "version = 1\n\n[review]\n");
    // sorted by name (a stable file)
    s32 order[SK_REVIEW_MAX];
    for (s32 i = 0; i < r->n; i++) order[i] = i;
    for (s32 a = 1; a < r->n; a++)
        for (s32 c = a; c > 0 && strcmp(r->e[order[c]].fighter, r->e[order[c - 1]].fighter) < 0; c--) {
            s32 x = order[c];
            order[c] = order[c - 1], order[c - 1] = x;
        }
    for (s32 i = 0; i < r->n; i++) {
        const char *f = r->e[order[i]].fighter;
        if (!r->e[order[i]].state) continue;
        bool bare = true;
        for (const char *p = f; *p; p++) bare &= (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_';
        bput(&b, bare ? "%s = \"%s\"\n" : "\"%s\" = \"%s\"\n", f, kReviewNames[r->e[order[i]].state]);
    }
    return b.p;
}

bool sk_review_load(SkReview *r, const char *game)
{
    memset(r, 0, sizeof *r);
    char path[1024], err[160];
    snprintf(path, sizeof path, "%s/%s/review.toml", sk_skins_dir(), game);
    char *text = read_file(path);
    if (!text) return true;
    int ok = sk_review_parse(r, text, err, sizeof err);
    if (ok) fprintf(stderr, "skinedit: %s: %s\n", path, err);
    free(text);
    return ok == 0;
}

bool sk_review_save(const SkReview *r, const char *game, char *err, size_t errlen)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s/review.toml", sk_skins_dir(), game);
    char *text = sk_review_write(r, game);
    bool ok = write_file(path, text, err, errlen);
    free(text);
    return ok;
}

u8 sk_review_get(const SkReview *r, const char *fighter)
{
    for (s32 i = 0; i < r->n; i++)
        if (!strcmp(r->e[i].fighter, fighter)) return r->e[i].state;
    return SK_REVIEW_NONE;
}

void sk_review_set(SkReview *r, const char *fighter, u8 state)
{
    for (s32 i = 0; i < r->n; i++)
        if (!strcmp(r->e[i].fighter, fighter)) {
            r->e[i].state = state;
            return;
        }
    if (r->n >= SK_REVIEW_MAX) return;
    snprintf(r->e[r->n].fighter, sizeof r->e[r->n].fighter, "%s", fighter);
    r->e[r->n++].state = state;
}
