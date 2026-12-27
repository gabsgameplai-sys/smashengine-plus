#include "artfaces.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_fighters.h"

#define DEF_TX 0.5F
#define DEF_TY 0.3F

void artfaces_init(ArtFaces *a)
{
    memset(a, 0, sizeof *a);
    a->target[0] = DEF_TX, a->target[1] = DEF_TY;
}

static const char *ws(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

// Up to n numbers of a "[a, b]" list; the count, -1 if malformed.
static int list(const char *l, f32 *v, int n)
{
    if (*l != '[') return -1;
    l++;
    int k = 0;
    while (*(l = ws(l)) && *l != ']') {
        char *e;
        if (k >= n) return -1;
        v[k] = strtof(l, &e);
        if (e == l) return -1;
        k++;
        l = ws(e);
        if (*l == ',') l++;
    }
    return *l == ']' ? k : -1;
}

ArtFace *artfaces_table(ArtFaces *a, const char *id, s32 costume)
{
    for (s32 i = 0; i < a->n; i++)
        if (a->t[i].costume == costume && !strcmp(a->t[i].id, id)) return &a->t[i];
    if (a->n >= ARTFACE_MAX) return NULL;
    ArtFace *t = &a->t[a->n++];
    memset(t, 0, sizeof *t);
    snprintf(t->id, sizeof t->id, "%s", id);
    t->costume = (s16)costume, t->kind = -1, t->zoom = 1.0F;
    return t;
}

const ArtFace *artfaces_find(const ArtFaces *a, const char *id, s32 costume)
{
    for (s32 i = 0; i < a->n; i++)
        if (a->t[i].costume == costume && !strcmp(a->t[i].id, id)) return &a->t[i];
    return NULL;
}

void artfaces_prune(ArtFaces *a)
{
    s32 k = 0;
    for (s32 i = 0; i < a->n; i++)
        if (a->t[i].set) a->t[k++] = a->t[i];
    a->n = k;
}

int artfaces_parse(ArtFaces *a, const char *text, char *err, size_t errlen)
{
    artfaces_init(a);
    ArtFace *cur = NULL;
    bool global = false;
    int line = 0;
    for (const char *p = text; *p;) {
        line++;
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        char buf[256];
        snprintf(buf, sizeof buf, "%.*s", (int)(n < sizeof buf ? n : sizeof buf - 1), p);
        p += n + (e ? 1 : 0);
        char *hash = strchr(buf, '#');
        if (hash) *hash = 0;
        const char *l = ws(buf);
        if (!*l || *l == '\r') continue;
        if (*l == '[') {
            char name[96];
            const char *c = l + 1;
            size_t k = 0;
            while (*c && *c != ']' && k + 1 < sizeof name) name[k++] = *c++;
            name[k] = 0;
            if (*c != ']') goto bad;
            if (!strcmp(name, "global")) {
                global = true, cur = NULL;
                continue;
            }
            global = false;
            s32 cost = -1;
            char *dot = strrchr(name, '.');
            if (dot && dot[1] == 'c' && dot[2]) cost = atoi(dot + 2), *dot = 0;
            cur = artfaces_table(a, name, cost);
            if (!cur) {
                snprintf(err, errlen, "line %d: too many tables", line);
                return -1;
            }
            continue;
        }
        char key[24];
        size_t k = 0;
        while (*l && *l != ' ' && *l != '=' && *l != '\t' && k + 1 < sizeof key) key[k++] = *l++;
        key[k] = 0;
        l = ws(l);
        if (*l != '=') goto bad;
        l = ws(l + 1);
        f32 v[2];
        if (global && !strcmp(key, "layers")) {
            a->nlayer = 0;
            if (*l != '[') goto bad;
            const char *q = l + 1;
            while (*(q = ws(q)) && *q != ']') {
                if (*q != '"') goto bad;
                q++;
                size_t k2 = 0;
                char id[ARTFACE_ID_MAX];
                while (*q && *q != '"' && k2 + 1 < sizeof id) id[k2++] = *q++;
                id[k2] = 0;
                if (*q != '"') goto bad;
                q = ws(q + 1);
                if (*q == ',') q++;
                if (a->nlayer < ARTMASK_MAX) snprintf(a->layer[a->nlayer++], ARTFACE_ID_MAX, "%s", id);
            }
        } else if (global && !strcmp(key, "target")) {
            if (list(l, v, 2) != 2) goto bad;
            a->target[0] = v[0], a->target[1] = v[1];
        } else if (cur && !strcmp(key, "face")) {
            if (list(l, v, 2) != 2) goto bad;
            cur->face[0] = v[0], cur->face[1] = v[1], cur->set |= AF_FACE;
        } else if (cur && !strcmp(key, "offset")) {
            if (list(l, v, 2) != 2) goto bad;
            cur->off[0] = v[0], cur->off[1] = v[1], cur->set |= AF_OFFSET;
        } else if (cur && !strcmp(key, "zoom")) {
            char *ep;
            f32 z = strtof(l, &ep);
            if (ep == l) goto bad;
            cur->zoom = z < 0.2F ? 0.2F : z > 8.0F ? 8.0F : z, cur->set |= AF_ZOOM;
        } else {
            snprintf(err, errlen, "line %d: unknown key \"%s\"", line, key);
            return -1;
        }
        continue;
    bad:
        snprintf(err, errlen, "line %d: malformed", line);
        return -1;
    }
    return 0;
}

int artfaces_load(ArtFaces *a, const char *path, char *err, size_t errlen)
{
    artfaces_init(a);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = malloc((size_t)n + 1);
    if (!t) {
        fclose(f);
        return 0;
    }
    n = (long)fread(t, 1, (size_t)n, f);
    t[n] = 0;
    fclose(f);
    int r = artfaces_parse(a, t, err, errlen);
    free(t);
    return r;
}

static const char *num(char *b, f32 v)
{
    snprintf(b, 24, "%.4f", (double)v);
    char *e = b + strlen(b) - 1;
    while (e > b && *e == '0') *e-- = 0;
    if (*e == '.') *e = 0;
    return b;
}

static int cmp_t(const void *x, const void *y)
{
    const ArtFace *a = x, *b = y;
    int k = strcmp(a->id, b->id);
    return k ? k : (a->costume > b->costume) - (a->costume < b->costume);
}

char *artfaces_text(const ArtFaces *a)
{
    size_t cap = 4096 + (size_t)a->n * 200, len = 0;
    char *o = malloc(cap);
    if (!o) return NULL;
#define PUT(...) len += (size_t)snprintf(o + len, cap - len, __VA_ARGS__)
    char b1[24], b2[24];
    PUT("# faces.toml — where the face is in the official artwork (import/artfaces.h), edited by the art studio (--art-studio).\n");
    PUT("[global]\ntarget = [%s, %s]\n", num(b1, a->target[0]), num(b2, a->target[1]));
    if (a->nlayer) {
        PUT("layers = [");
        for (s32 i = 0; i < a->nlayer; i++) PUT(i ? ", \"%s\"" : "\"%s\"", a->layer[i]);
        PUT("]\n");
    }
    ArtFace *s = malloc(sizeof *s * (size_t)(a->n ? a->n : 1));
    memcpy(s, a->t, sizeof *s * (size_t)a->n);
    qsort(s, (size_t)a->n, sizeof *s, cmp_t);
    for (s32 i = 0; i < a->n; i++) {
        const ArtFace *t = &s[i];
        if (!t->set) continue;
        if (t->costume >= 0) PUT("\n[%s.c%d]\n", t->id, (int)t->costume);
        else PUT("\n[%s]\n", t->id);
        if (t->set & AF_FACE) PUT("face = [%s, %s]\n", num(b1, t->face[0]), num(b2, t->face[1]));
        if (t->set & AF_ZOOM) PUT("zoom = %s\n", num(b1, t->zoom));
        if (t->set & AF_OFFSET) PUT("offset = [%s, %s]\n", num(b1, t->off[0]), num(b2, t->off[1]));
    }
#undef PUT
    free(s);
    return o;
}

bool artfaces_save(const ArtFaces *a, const char *path, char *err, size_t errlen)
{
    char *t = artfaces_text(a);
    if (!t) return false;
    FILE *f = fopen(path, "wb");
    if (!f) {
        snprintf(err, errlen, "can't write %s", path);
        free(t);
        return false;
    }
    fwrite(t, 1, strlen(t), f);
    fclose(f);
    free(t);
    return true;
}

void artfaces_bind(ArtFaces *a, const Manifest *mf)
{
    for (s32 i = 0; i < a->n; i++) {
        a->t[i].kind = -1;
        s32 fi = mf ? manifest_find(mf, a->t[i].id) : -1;
        // (the kind table itself: ult_kind_from_name only answers once the game is open, after the faces are loaded)
        if (fi >= 0 && mf->f[fi].kind[MGAME_ULTIMATE][0])
            for (s32 k = 0; k < ULT_NKINDS; k++)
                if (kUltKindNames[k] && !strcmp(kUltKindNames[k], mf->f[fi].kind[MGAME_ULTIMATE])) a->t[i].kind = k;
    }
}

static void resolve_into(const ArtFaces *a, const ArtFace *base, const ArtFace *cost, ArtFaceParams *o)
{
    memset(o, 0, sizeof *o);
    o->zoom = 1.0F, o->target[0] = a->target[0], o->target[1] = a->target[1];
    const ArtFace *c[2] = { base, cost };
    for (int k = 0; k < 2; k++) {
        if (!c[k]) continue;
        if (c[k]->set & AF_FACE) o->face[0] = c[k]->face[0], o->face[1] = c[k]->face[1], o->on = true;
        if (c[k]->set & AF_ZOOM) o->zoom = c[k]->zoom;
        if (c[k]->set & AF_OFFSET) o->off[0] = c[k]->off[0], o->off[1] = c[k]->off[1];
    }
}

void artfaces_resolve(const ArtFaces *a, const char *id, s32 costume, ArtFaceParams *out)
{
    resolve_into(a, artfaces_find(a, id, -1), artfaces_find(a, id, costume), out);
}

bool artfaces_for_kind(const ArtFaces *a, s32 kind, s32 costume, ArtFaceParams *out)
{
    const ArtFace *b = NULL, *c = NULL;
    for (s32 i = 0; i < a->n; i++) {
        if (a->t[i].kind != kind) continue;
        if (a->t[i].costume < 0) b = &a->t[i];
        else if (a->t[i].costume == costume) c = &a->t[i];
    }
    resolve_into(a, b, c, out);
    return out->on;
}

void artface_window(const ArtFaceParams *p, f32 ia, f32 ra, f32 uv[4])
{
    // the cover fit: the whole render along the short side, the cell's share of the other
    f32 ww = 1.0F, wh = 1.0F;
    if (ra > 0.0F && ia > ra) ww = ra / ia;
    else if (ra > 0.0F && ia < ra) wh = ia / ra;
    const f32 z = p->zoom > 0.05F ? p->zoom : 1.0F;
    ww /= z, wh /= z;
    // the face at the target, then the art moved by the offset
    const f32 u0 = p->face[0] - p->target[0] * ww - p->off[0] * ww, v0 = p->face[1] - p->target[1] * wh - p->off[1] * wh;
    uv[0] = u0, uv[1] = v0, uv[2] = u0 + ww, uv[3] = v0 + wh;
}

void artface_fit(f32 uv[4], f32 clip[4])
{
    const f32 w = uv[2] - uv[0], h = uv[3] - uv[1], cw = clip[2] - clip[0], ch = clip[3] - clip[1];
    if (w <= 0.0F || h <= 0.0F) return;
    if (uv[0] < 0.0F) clip[0] += (0.0F - uv[0]) / w * cw, uv[0] = 0.0F;
    if (uv[2] > 1.0F) clip[2] -= (uv[2] - 1.0F) / w * cw, uv[2] = 1.0F;
    if (uv[1] < 0.0F) clip[1] += (0.0F - uv[1]) / h * ch, uv[1] = 0.0F;
    if (uv[3] > 1.0F) clip[3] -= (uv[3] - 1.0F) / h * ch, uv[3] = 1.0F;
}

// ---- the masks ------------------------------------------------------------------------------------------------------------


ArtMask *artmask_find(ArtMasks *k, const char *id)
{
    for (s32 i = 0; i < k->n; i++)
        if (!strcmp(k->m[i].id, id)) return &k->m[i];
    return NULL;
}

ArtMask *artmask_get(ArtMasks *k, const char *id, f32 ia)
{
    ArtMask *m = artmask_find(k, id);
    if (m) return m;
    if (k->n >= ARTMASK_MAX || ia <= 0.0F) return NULL;
    m = &k->m[k->n++];
    memset(m, 0, sizeof *m);
    snprintf(m->id, sizeof m->id, "%s", id);
    m->kind = -1;
    m->kind = -1;
    m->w = ARTMASK_W, m->h = (u16)(ARTMASK_W / ia + 0.5F);
    if (m->h < 8) m->h = 8;
    m->a = calloc((size_t)m->w * m->h, 1);
    return m;
}

bool artmask_empty(const ArtMask *m)
{
    for (size_t i = 0; m && m->a && i < (size_t)m->w * m->h; i++)
        if (m->a[i]) return false;
    return true;
}

void artmasks_bind(ArtMasks *k, const Manifest *mf)
{
    for (s32 i = 0; i < k->n; i++) {
        k->m[i].kind = -1;
        const s32 fi = mf ? manifest_find(mf, k->m[i].id) : -1;
        if (fi >= 0 && mf->f[fi].kind[MGAME_ULTIMATE][0])
            for (s32 q = 0; q < ULT_NKINDS; q++)
                if (kUltKindNames[q] && !strcmp(kUltKindNames[q], mf->f[fi].kind[MGAME_ULTIMATE])) k->m[i].kind = q;
    }
}

const ArtMask *artmask_for_kind(const ArtMasks *k, s32 kind)
{
    for (s32 i = 0; k && i < k->n; i++)
        if (k->m[i].kind == kind && !artmask_empty(&k->m[i])) return &k->m[i];
    return NULL;
}

static void mask_path(char *out, size_t n, const char *faces_path, const char *id)
{
    snprintf(out, n, "%s", faces_path);
    char *sl = strrchr(out, '/');
    if (sl) *sl = 0;
    else out[0] = '.', out[1] = 0;
    size_t l = strlen(out);
    snprintf(out + l, n - l, "/masks/%s.pgm", id);
}

void artmasks_load(ArtMasks *k, const char *faces_path, const Manifest *mf)
{
    for (s32 f = 0; mf && f < mf->count; f++) {
        if (!mf->f[f].kind[MGAME_ULTIMATE][0]) continue;
        char path[1100];
        mask_path(path, sizeof path, faces_path, mf->f[f].id);
        FILE *fp = fopen(path, "rb");
        if (!fp) continue;
        unsigned w = 0, h = 0, mx = 0;
        if (fscanf(fp, "P5 %u %u %u", &w, &h, &mx) == 3 && w > 0 && h > 0 && w <= 1024 && h <= 4096 && mx == 255 && fgetc(fp) != EOF) {
            ArtMask *m = artmask_get(k, mf->f[f].id, 1.0F);
            if (m) {
                free(m->a);
                m->w = (u16)w, m->h = (u16)h;
                m->a = malloc((size_t)w * h);
                if (m->a && fread(m->a, 1, (size_t)w * h, fp) != (size_t)w * h) memset(m->a, 0, (size_t)w * h);
            }
        }
        fclose(fp);
    }
    artmasks_bind(k, mf);
    k->gen++;
}

void artmasks_save(const ArtMasks *k, const char *faces_path)
{
    char dir[1100];
    snprintf(dir, sizeof dir, "%s", faces_path);
    char *sl = strrchr(dir, '/');
    if (sl) *sl = 0;
    char md[1200];
    snprintf(md, sizeof md, "%s/masks", dir);
    char cmd[1400];
    snprintf(cmd, sizeof cmd, "mkdir -p \"%s\"", md);
    if (system(cmd)) return;
    for (s32 i = 0; i < k->n; i++) {
        char path[1300];
        mask_path(path, sizeof path, faces_path, k->m[i].id);
        if (artmask_empty(&k->m[i])) {
            remove(path);
            continue;
        }
        FILE *fp = fopen(path, "wb");
        if (!fp) continue;
        fprintf(fp, "P5\n%u %u\n255\n", (unsigned)k->m[i].w, (unsigned)k->m[i].h);
        fwrite(k->m[i].a, 1, (size_t)k->m[i].w * k->m[i].h, fp);
        fclose(fp);
    }
}

s32 artfaces_layer(const ArtFaces *a, const char *id, s32 reading)
{
    for (s32 i = 0; i < a->nlayer; i++)
        if (!strcmp(a->layer[i], id)) return i;
    return 1000 + reading;
}
