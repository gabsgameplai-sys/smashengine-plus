// eyeline.c — the eyeline anchors' file, matrices and the sunglasses mesh (eyeline.h). Presentation tooling only.
#include "eyeline.h"

#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI_F 3.14159265F

// --- the anchor ------------------------------------------------------------------------------------------------------

void eye_anchor_clear(EyeAnchor *a)
{
    memset(a, 0, sizeof *a);
    a->slot = -1;
    a->scale = 1.0F;
    a->up[1] = 1.0F, a->fwd[2] = 1.0F;
    a->width = 1.0F;
    snprintf(a->how, sizeof a->how, "auto");
}

bool eye_anchor_tweaked(const EyeAnchor *a)
{
    for (int i = 0; i < 3; i++)
        if (fabsf(a->off[i]) > 1e-6F || fabsf(a->rot[i]) > 1e-6F) return true;
    return fabsf(a->scale - 1.0F) > 1e-6F || a->has_world || a->has_reslot;
}

static void v_norm(f32 v[3])
{
    f32 l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-12F) v[0] /= l, v[1] /= l, v[2] /= l;
}

static void v_cross(const f32 a[3], const f32 b[3], f32 o[3])
{
    o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0];
}

void eye_anchor_matrix(const EyeAnchor *a, Mat43 *out)
{
    // the frame: right = up x fwd (the glasses' +x), orthonormalized with fwd leading
    f32 fwd[3] = { a->fwd[0], a->fwd[1], a->fwd[2] }, up[3] = { a->up[0], a->up[1], a->up[2] };
    v_norm(fwd);
    f32 d = up[0] * fwd[0] + up[1] * fwd[1] + up[2] * fwd[2];
    for (int i = 0; i < 3; i++) up[i] -= fwd[i] * d;
    v_norm(up);
    f32 right[3];
    v_cross(up, fwd, right);
    v_norm(right);
    // the tweak (the glasses' own space): yaw about y, then pitch about x, then roll about z; scale; offset
    const f32 pit = a->rot[0] * PI_F / 180.0F, yaw = a->rot[1] * PI_F / 180.0F, rol = a->rot[2] * PI_F / 180.0F;
    f32 R[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };   // rows: the tweaked basis (x, y, z) in the glasses' space
    for (int k = 0; k < 3; k++) {
        f32 x = R[k][0], y = R[k][1], z = R[k][2], t;
        t = x * cosf(yaw) + z * sinf(yaw), z = -x * sinf(yaw) + z * cosf(yaw), x = t;     // yaw (y)
        t = y * cosf(pit) - z * sinf(pit), z = y * sinf(pit) + z * cosf(pit), y = t;      // pitch (x)
        t = x * cosf(rol) - y * sinf(rol), y = x * sinf(rol) + y * cosf(rol), x = t;      // roll (z)
        R[k][0] = x, R[k][1] = y, R[k][2] = z;
    }
    const f32 s = a->scale * a->width;
    // each tweaked basis row, in the slot's space (the frame's rows combined), and the offset
    const f32 *F[3] = { right, up, fwd };
    for (int k = 0; k < 3; k++)
        for (int j = 0; j < 3; j++) out->m[k][j] = (R[k][0] * F[0][j] + R[k][1] * F[1][j] + R[k][2] * F[2][j]) * s;
    for (int j = 0; j < 3; j++)
        out->m[3][j] = a->pos[j] + (a->off[0] * F[0][j] + a->off[1] * F[1][j] + a->off[2] * F[2][j]) * a->width;
}

// --- the file --------------------------------------------------------------------------------------------------------

typedef struct EyeEntry {
    char name[40], cos[16];
    EyeAnchor a;
    char *extra;   // lines the reader didn't take (comments, other keys), written back as they were
    char *raw;     // the block as read (its header to its last non-blank line): written back verbatim while the anchor is the one read
    EyeAnchor ra;  // the anchor as read (eyefile_save: unchanged, the raw block)
} EyeEntry;

struct EyeFile {
    char *head;    // the comment lines before the first entry
    EyeEntry *e;
    int n, cap;
};

void eye_costume_key(const char *label, char *out, size_t n)
{
    size_t k = 0;
    if (label[0] == 'c' && isdigit((unsigned char)label[1])) {
        out[k++] = 'c';
        for (const char *p = label + 1; isdigit((unsigned char)*p) && k + 1 < n; p++) out[k++] = *p;
        out[k] = 0;
        return;
    }
    for (const char *p = label; *p && k + 1 < n; p++) out[k++] = isalnum((unsigned char)*p) || *p == '-' ? *p : '_';
    out[k] = 0;
}

static EyeEntry *file_find(const EyeFile *f, const char *name, const char *cos)
{
    for (int i = 0; i < f->n; i++)
        if (!strcmp(f->e[i].name, name) && !strcmp(f->e[i].cos, cos ? cos : "")) return &f->e[i];
    return NULL;
}

EyeAnchor *eyefile_get(EyeFile *f, const char *fighter, const char *costume)
{
    EyeEntry *e = file_find(f, fighter, costume);
    return e ? &e->a : NULL;
}

static bool off_id(const f32 v[3]) { return fabsf(v[0]) < 1e-6F && fabsf(v[1]) < 1e-6F && fabsf(v[2]) < 1e-6F; }
static bool same3(const f32 a[3], const f32 b[3]) { return fabsf(a[0] - b[0]) < 1e-5F && fabsf(a[1] - b[1]) < 1e-5F && fabsf(a[2] - b[2]) < 1e-5F; }

bool eyefile_resolve(EyeFile *f, const char *fighter, const char *costume, EyeAnchor *out, bool *own)
{
    EyeAnchor *base = eyefile_get(f, fighter, NULL);
    EyeAnchor *c = costume && costume[0] ? eyefile_get(f, fighter, costume) : NULL;
    if (own) *own = c != NULL;
    if (!c && !base) return false;
    *out = c ? *c : *base;
    if (c && base && !c->no_inherit) {
        if (off_id(out->off)) memcpy(out->off, base->off, sizeof out->off);
        if (off_id(out->rot)) memcpy(out->rot, base->rot, sizeof out->rot);
        if (fabsf(out->scale - 1.0F) < 1e-6F) out->scale = base->scale;
    }
    return true;
}

void eye_anchor_uninherit(EyeAnchor *a, const EyeAnchor *base)
{
    if (!base || a->no_inherit) return;   // (inherit = false: its tweaks are its own, whatever the fighter's)
    if (same3(a->off, base->off)) memset(a->off, 0, sizeof a->off);
    if (same3(a->rot, base->rot)) memset(a->rot, 0, sizeof a->rot);
    if (fabsf(a->scale - base->scale) < 1e-5F) a->scale = 1.0F;
}

EyeAnchor *eyefile_put(EyeFile *f, const char *fighter, const char *costume)
{
    EyeEntry *e = file_find(f, fighter, costume);
    if (!e) {
        if (f->n == f->cap) {
            f->cap = f->cap ? f->cap * 2 : 64;
            f->e = (EyeEntry *)realloc(f->e, sizeof(EyeEntry) * (size_t)f->cap);
        }
        e = &f->e[f->n++];
        memset(e, 0, sizeof *e);
        snprintf(e->name, sizeof e->name, "%s", fighter);
        snprintf(e->cos, sizeof e->cos, "%s", costume ? costume : "");
        eye_anchor_clear(&e->a);
    }
    e->a.set = true;
    return &e->a;
}

void eyefile_remove(EyeFile *f, const char *fighter, const char *costume)
{
    EyeEntry *e = file_find(f, fighter, costume);
    if (!e) return;
    free(e->extra), free(e->raw);
    memmove(e, e + 1, sizeof(EyeEntry) * (size_t)(f->n - 1 - (int)(e - f->e)));
    f->n--;
}

void eyefile_free(EyeFile *f)
{
    if (!f) return;
    for (int i = 0; i < f->n; i++) free(f->e[i].extra), free(f->e[i].raw);
    free(f->e), free(f->head), free(f);
}

static void append(char **dst, const char *line)
{
    size_t a = *dst ? strlen(*dst) : 0, b = strlen(line);
    *dst = (char *)realloc(*dst, a + b + 2);
    memcpy(*dst + a, line, b);
    (*dst)[a + b] = '\n', (*dst)[a + b + 1] = 0;
}

// "[a, b, c]" into up to n numbers; returns the count.
static int parse_arr(const char *s, f32 *out, int n)
{
    while (*s && *s != '[') s++;
    if (*s != '[') return 0;
    s++;
    int k = 0;
    while (*s && *s != ']' && k < n) {
        char *end;
        double v = strtod(s, &end);
        if (end == s) break;
        out[k++] = (f32)v;
        s = end;
        while (*s == ',' || *s == ' ' || *s == '\t') s++;
    }
    return k;
}

static bool take_key(EyeAnchor *a, const char *key, const char *val)
{
    f32 t[3];
    if (!strcmp(key, "slot")) a->slot = atoi(val);
    else if (!strcmp(key, "pos")) { if (parse_arr(val, t, 3) == 3) memcpy(a->pos, t, sizeof t); }
    else if (!strcmp(key, "fwd")) { if (parse_arr(val, t, 3) == 3) memcpy(a->fwd, t, sizeof t); }
    else if (!strcmp(key, "up")) { if (parse_arr(val, t, 3) == 3) memcpy(a->up, t, sizeof t); }
    else if (!strcmp(key, "off")) { if (parse_arr(val, t, 3) == 3) memcpy(a->off, t, sizeof t); }
    else if (!strcmp(key, "rot")) { if (parse_arr(val, t, 3) == 3) memcpy(a->rot, t, sizeof t); }
    else if (!strcmp(key, "world")) { if (parse_arr(val, t, 3) == 3) memcpy(a->world, t, sizeof t), a->has_world = true; }
    else if (!strcmp(key, "world_fwd")) { if (parse_arr(val, t, 3) == 3) memcpy(a->world_fwd, t, sizeof t), a->has_world_fwd = true; }
    else if (!strcmp(key, "reslot")) a->has_reslot = true, a->reslot = strstr(val, "auto") ? -1 : atoi(val);
    else if (!strcmp(key, "width")) a->width = (f32)atof(val), a->has_width = true;
    else if (!strcmp(key, "drift")) a->drift = (f32)atof(val);
    else if (!strcmp(key, "scale")) a->scale = (f32)atof(val);
    else if (!strcmp(key, "eyes")) a->eyes = atoi(val);
    else if (!strcmp(key, "inherit")) a->no_inherit = strstr(val, "false") != NULL;
    else if (!strcmp(key, "how")) {
        const char *q = strchr(val, '"');
        if (!q) return true;
        q++;
        size_t k = 0;
        while (*q && *q != '"' && k + 1 < sizeof a->how) a->how[k++] = *q++;
        a->how[k] = 0;
    } else return false;
    return true;
}

// Whether two anchors say the same (every field the file holds).
static bool anchor_same(const EyeAnchor *a, const EyeAnchor *b)
{
    return a->set == b->set && a->slot == b->slot && !memcmp(a->pos, b->pos, sizeof a->pos) && !memcmp(a->fwd, b->fwd, sizeof a->fwd) &&
           !memcmp(a->up, b->up, sizeof a->up) && a->has_width == b->has_width && a->width == b->width && a->drift == b->drift && a->eyes == b->eyes &&
           !strcmp(a->how, b->how) && a->no_inherit == b->no_inherit && !memcmp(a->off, b->off, sizeof a->off) && !memcmp(a->rot, b->rot, sizeof a->rot) &&
           a->scale == b->scale && a->has_world == b->has_world && a->has_world_fwd == b->has_world_fwd && (!a->has_world || !memcmp(a->world, b->world, sizeof a->world)) &&
           (!a->has_world_fwd || !memcmp(a->world_fwd, b->world_fwd, sizeof a->world_fwd)) && a->has_reslot == b->has_reslot && (!a->has_reslot || a->reslot == b->reslot);
}

// The block just read: its raw text and its anchor as read kept (eyefile_save writes it back verbatim while unchanged).
static void raw_close(EyeFile *f, EyeEntry *cur, char **raw)
{
    (void)f;
    if (cur && *raw) free(cur->raw), cur->raw = *raw, cur->ra = cur->a, *raw = NULL;
    free(*raw), *raw = NULL;
}

EyeFile *eyefile_load(const char *path)
{
    EyeFile *f = (EyeFile *)calloc(1, sizeof *f);
    FILE *fp = fopen(path, "rb");
    if (!fp) return f;
    char line[1024];
    EyeEntry *cur = NULL;
    char *raw = NULL;   // the current block's lines as read (blank lines held back until a line follows them)
    int blanks = 0;
    while (fgets(line, sizeof line, fp)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        const char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '[') raw_close(f, cur, &raw), blanks = 0;
        if (cur || *p == '[') {
            if (!*p) {
                blanks++;
            } else {
                for (; blanks > 0; blanks--) append(&raw, "");
                append(&raw, line);
            }
        }
        if (*p == '[') {
            char name[64] = "";
            size_t k = 0;
            for (p++; *p && *p != ']' && k + 1 < sizeof name; p++) name[k++] = *p;
            name[k] = 0;
            char *dot = strchr(name, '.');
            if (dot) *dot = 0;
            EyeAnchor *a = eyefile_put(f, name, dot ? dot + 1 : NULL);
            cur = (EyeEntry *)((char *)a - offsetof(EyeEntry, a));
            continue;
        }
        if (!cur) {
            if (*p || f->head) append(&f->head, line);
            continue;
        }
        if (!*p || *p == '#') {
            if (*p) append(&cur->extra, line);
            continue;
        }
        char key[48];
        size_t k = 0;
        while (*p && *p != '=' && *p != ' ' && *p != '\t' && k + 1 < sizeof key) key[k++] = *p++;
        key[k] = 0;
        while (*p && *p != '=') p++;
        if (*p == '=') p++;
        if (!take_key(&cur->a, key, p)) append(&cur->extra, line);
    }
    raw_close(f, cur, &raw);
    fclose(fp);
    return f;
}

static void put3(FILE *fp, const char *key, const f32 v[3])
{
    fprintf(fp, "%s = [%.6g, %.6g, %.6g]\n", key, (double)v[0], (double)v[1], (double)v[2]);
}

bool eyefile_save(const EyeFile *f, const char *path)
{
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return false;
    if (f->head) fputs(f->head, fp);
    for (int i = 0; i < f->n; i++) {
        const EyeEntry *e = &f->e[i];
        const EyeAnchor *a = &e->a;
        const size_t hl = f->head ? strlen(f->head) : 0;
        if (i || (f->head && !(hl >= 2 && f->head[hl - 1] == '\n' && f->head[hl - 2] == '\n'))) fputc('\n', fp);   // (a head with its blank line: none more)
        if (e->raw && anchor_same(a, &e->ra)) {   // (unchanged: as it was read, its key order and number formats too)
            fputs(e->raw, fp);
            continue;
        }
        if (e->cos[0]) fprintf(fp, "[%s.%s]\n", e->name, e->cos);
        else fprintf(fp, "[%s]\n", e->name);
        if (a->slot >= 0) fprintf(fp, "slot = %d\n", (int)a->slot);
        put3(fp, "pos", a->pos);
        put3(fp, "fwd", a->fwd);
        put3(fp, "up", a->up);
        fprintf(fp, "width = %.6g\n", (double)a->width);
        fprintf(fp, "drift = %.4f\n", (double)a->drift);
        fprintf(fp, "eyes = %d\n", (int)a->eyes);
        fprintf(fp, "how = \"%s\"\n", a->how);
        // (a costume's block leaves out the tweaks at identity: they inherit the fighter's, eyefile_resolve)
        if (!e->cos[0] || !off_id(a->off)) put3(fp, "off", a->off);
        if (!e->cos[0] || !off_id(a->rot)) put3(fp, "rot", a->rot);
        if (!e->cos[0] || fabsf(a->scale - 1.0F) > 1e-6F) fprintf(fp, "scale = %.6g\n", (double)a->scale);
        if (e->cos[0] && a->no_inherit) fprintf(fp, "inherit = false\n");
        if (a->has_world) put3(fp, "world", a->world);
        if (a->has_world_fwd) put3(fp, "world_fwd", a->world_fwd);
        if (a->has_reslot && a->reslot < 0) fprintf(fp, "reslot = \"auto\"\n");
        else if (a->has_reslot) fprintf(fp, "reslot = %d\n", (int)a->reslot);
        if (e->extra) fputs(e->extra, fp);
    }
    bool ok = fflush(fp) == 0;
    ok = fclose(fp) == 0 && ok;
    if (ok) ok = rename(tmp, path) == 0;
    else remove(tmp);
    return ok;
}

// --- the sunglasses --------------------------------------------------------------------------------------------------

#define WRAP 0.22F      // the curve of the sunglasses' wrap: z drops by WRAP * x^2
#define RWRAP 0.12F     // the round glasses' (a flatter front, still clear of the cheeks where the sunglasses sat)
#define ZF 0.10F        // the frame's front
#define ZB 0.0F         // its back
#define ZL 0.055F       // the lens recess (the inner wall's bottom)
#define ZLENS 0.065F    // the lens' plane
#define NSEG 28         // a lens contour's segments

typedef struct GBuf { f32 *v; u32 n, cap; } GBuf;   // vertices of (position, normal)

static f32 s_wrap = WRAP;   // the wrap of the build under way (eye_glasses_build_style sets it)

static void gpush(GBuf *b, const f32 p[3], const f32 n[3])
{
    if (b->n == b->cap) b->cap = b->cap ? b->cap * 2 : 1024, b->v = (f32 *)realloc(b->v, sizeof(f32) * 6 * b->cap);
    f32 *o = b->v + (size_t)b->n * 6;
    // the wrap: the surface bends back toward the ears; a normal turns with it (inverse transpose of z -= wrap x^2)
    o[0] = p[0], o[1] = p[1], o[2] = p[2] - s_wrap * p[0] * p[0];
    f32 nn[3] = { n[0] + 2.0F * s_wrap * p[0] * n[2], n[1], n[2] };
    v_norm(nn);
    o[3] = nn[0], o[4] = nn[1], o[5] = nn[2];
    b->n++;
}

static void gtri(GBuf *b, const f32 *a, const f32 *c, const f32 *d, const f32 n[3])
{
    gpush(b, a, n), gpush(b, c, n), gpush(b, d, n);
}

static void gquad(GBuf *b, const f32 *a, const f32 *c, const f32 *d, const f32 *e, const f32 n[3])
{
    gtri(b, a, c, d, n), gtri(b, a, d, e, n);
}

static f32 spow(f32 c, f32 e) { return (c < 0 ? -1.0F : 1.0F) * powf(fabsf(c), e); }

// A lens' contour point i (a rounded trapezoid, wider at the top): half width ha, half height hb, centre (cx, dy).
static void contour(f32 cx, f32 ha, f32 hb, f32 dy, int i, f32 *x, f32 *y)
{
    const f32 t = 2.0F * PI_F * (f32)i / (f32)NSEG, e = 2.0F / 3.4F;
    f32 px = ha * spow(cosf(t), e), py = hb * spow(sinf(t), e);
    px *= 1.0F + 0.10F * (py / hb);
    *x = cx + px, *y = py + dy;
}

// A box (x0..x1, y0..y1, z0..z1), its front, top, bottom and ends; the x range cut into nx pieces so the wrap curves it.
static void gbox(GBuf *b, f32 x0, f32 x1, f32 y0, f32 y1, f32 z0, f32 z1, int nx)
{
    static const f32 nf[3] = { 0, 0, 1 }, nt[3] = { 0, 1, 0 }, nb[3] = { 0, -1, 0 }, nl[3] = { -1, 0, 0 }, nr[3] = { 1, 0, 0 };
    for (int i = 0; i < nx; i++) {
        const f32 a = x0 + (x1 - x0) * (f32)i / (f32)nx, c = x0 + (x1 - x0) * (f32)(i + 1) / (f32)nx;
        { const f32 p0[3] = { a, y0, z1 }, p1[3] = { c, y0, z1 }, p2[3] = { c, y1, z1 }, p3[3] = { a, y1, z1 }; gquad(b, p0, p1, p2, p3, nf); }
        { const f32 p0[3] = { a, y1, z1 }, p1[3] = { c, y1, z1 }, p2[3] = { c, y1, z0 }, p3[3] = { a, y1, z0 }; gquad(b, p0, p1, p2, p3, nt); }
        { const f32 p0[3] = { a, y0, z0 }, p1[3] = { c, y0, z0 }, p2[3] = { c, y0, z1 }, p3[3] = { a, y0, z1 }; gquad(b, p0, p1, p2, p3, nb); }
    }
    { const f32 p0[3] = { x0, y0, z0 }, p1[3] = { x0, y0, z1 }, p2[3] = { x0, y1, z1 }, p3[3] = { x0, y1, z0 }; gquad(b, p0, p1, p2, p3, nl); }
    { const f32 p0[3] = { x1, y0, z1 }, p1[3] = { x1, y0, z0 }, p2[3] = { x1, y1, z0 }, p3[3] = { x1, y1, z1 }; gquad(b, p0, p1, p2, p3, nr); }
}

static void gring(GBuf *fr, GBuf *lens, f32 cx)
{
    f32 O[NSEG + 1][2], I[NSEG + 1][2];
    for (int i = 0; i <= NSEG; i++) {
        contour(cx, 0.43F, 0.30F, 0.0F, i % NSEG, &O[i][0], &O[i][1]);
        contour(cx, 0.37F, 0.235F, -0.015F, i % NSEG, &I[i][0], &I[i][1]);
    }
    static const f32 nf[3] = { 0, 0, 1 };
    for (int i = 0; i < NSEG; i++) {
        const f32 *o0 = O[i], *o1 = O[i + 1], *i0 = I[i], *i1 = I[i + 1];
        {   // the front face
            const f32 a[3] = { o0[0], o0[1], ZF }, c[3] = { o1[0], o1[1], ZF }, d[3] = { i1[0], i1[1], ZF }, e[3] = { i0[0], i0[1], ZF };
            gquad(fr, a, c, d, e, nf);
        }
        {   // the outer wall (outward: (dy, -dx))
            f32 n[3] = { o1[1] - o0[1], -(o1[0] - o0[0]), 0 };
            v_norm(n);
            const f32 a[3] = { o0[0], o0[1], ZF }, c[3] = { o0[0], o0[1], ZB }, d[3] = { o1[0], o1[1], ZB }, e[3] = { o1[0], o1[1], ZF };
            gquad(fr, a, c, d, e, n);
        }
        {   // the inner wall (inward)
            f32 n[3] = { -(i1[1] - i0[1]), i1[0] - i0[0], 0 };
            v_norm(n);
            const f32 a[3] = { i0[0], i0[1], ZF }, c[3] = { i1[0], i1[1], ZF }, d[3] = { i1[0], i1[1], ZL }, e[3] = { i0[0], i0[1], ZL };
            gquad(fr, a, c, d, e, n);
        }
        {   // the lens: a fan from the lens' centre
            const f32 ctr[3] = { cx, -0.015F, ZLENS }, a[3] = { i0[0], i0[1], ZLENS }, c[3] = { i1[0], i1[1], ZLENS };
            gtri(lens, ctr, a, c, nf);
        }
    }
}

static void draw_defaults(RmDraw *d)
{
    memset(d, 0, sizeof *d);
    for (int k = 0; k < RM_MAPS; k++) d->tex[k] = -1, d->texmtx[k][0] = d->texmtx[k][4] = 1.0F;
    d->amb[0] = d->amb[1] = d->amb[2] = d->amb[3] = 255;
    d->nstages = 1;
}

static void fill_verts(RmModel *rm, const GBuf *b, const u8 col[4])
{
    RmVertex *v = rm_push_verts(rm, b->n);
    for (u32 i = 0; i < b->n; i++) {
        memset(&v[i], 0, sizeof v[i]);
        memcpy(v[i].pos, b->v + (size_t)i * 6, sizeof v[i].pos);
        for (int k = 0; k < 3; k++) v[i].nrm[k] = (s8)lrintf(b->v[(size_t)i * 6 + 3 + (size_t)k] * 127.0F);
        memcpy(v[i].color, col, 4);
    }
}

static void eye_shades_build(RmModel *rm)
{
    s_wrap = WRAP;
    GBuf fr = { 0 }, ln = { 0 };
    gring(&fr, &ln, -0.5F);
    gring(&fr, &ln, 0.5F);
    gbox(&fr, -0.93F, 0.93F, 0.20F, 0.31F, ZB, ZF + 0.005F, 18);   // the thick top bar
    gbox(&fr, -0.13F, 0.13F, 0.02F, 0.12F, 0.02F, 0.095F, 4);      // the bridge
    // the temples, back toward the ears: a fighter seen in profile still shows the glasses (the front alone is edge-on and sinks
    // behind the nose and the hair)
    gbox(&fr, 0.86F, 0.93F, 0.15F, 0.25F, -0.80F, ZB + 0.02F, 1);
    gbox(&fr, -0.93F, -0.86F, 0.15F, 0.25F, -0.80F, ZB + 0.02F, 1);
    rm_init(rm);
    const u32 part = rm_part_begin(rm);
    {   // the frame: opaque, lit black (a faint highlight)
        RmDraw *d = rm_push_draw(rm);
        draw_defaults(d);
        d->flags = RM_STAGED | RM_ZTEST | RM_ZWRITE;
        d->layer = 0;
        d->chan = RM_CHAN_LIT_VTX;
        d->shininess = 18.0F;
        RmStage *st = &d->stage[0];
        st->map = -1;
        st->cin[0] = RM_IN_RAS1C, st->cin[1] = st->cin[2] = RM_IN_ZERO, st->cin[3] = RM_IN_RAS0C;   // lit colour + the highlight
        st->ain[3] = RM_IN_ONE;
        st->cclamp = st->aclamp = 1;
        d->first = rm->nv;
        const u8 col[4] = { 30, 30, 34, 255 };
        fill_verts(rm, &fr, col);
        d->count = fr.n;
    }
    {   // the lenses: dark tinted glass, translucent, a hint of reflection
        RmDraw *d = rm_push_draw(rm);
        draw_defaults(d);
        d->flags = RM_STAGED | RM_ZTEST | RM_BLEND;
        d->layer = 1;
        d->chan = RM_CHAN_LIT_VTX;
        d->shininess = 40.0F;
        RmStage *st = &d->stage[0];
        st->map = -1;
        st->cin[0] = RM_IN_RAS1C, st->cin[1] = st->cin[2] = RM_IN_ZERO, st->cin[3] = RM_IN_RAS0C;
        st->ain[3] = RM_IN_KA;
        st->cclamp = st->aclamp = 1;
        st->k[0] = st->k[1] = st->k[2] = 0, st->k[3] = 175;
        d->first = rm->nv;
        const u8 col[4] = { 40, 56, 82, 255 };
        fill_verts(rm, &ln, col);
        d->count = ln.n;
    }
    rm_part_end(rm, part);
    free(fr.v), free(ln.v);
}

// --- the round glasses ----------------------------------------------------------------------------------------------
// Thin round metal rims, a keyhole bridge, temples back toward the ears, clear lenses with a faint blue tint and a painted highlight.
// The same units and frame as the sunglasses (the eye span; lens centres at x = +-0.5; +y up, +z out of the face) and the same depth
// (the front at z ~0.1, the temples to -0.8), so an anchor tuned for the sunglasses puts these on the same eyes.

#define RR 0.40F        // a rim's radius (to the tube's centre): the lens circles nearly meet at the bridge
#define RT 0.032F       // the rim's tube radius (thin, but a few pixels on a small fighter at match zoom)
#define RZ 0.075F       // the rims' plane
#define RLZ 0.068F      // the lens' plane (just behind the rim's centre)
#define RSEG 40         // a rim's segments
#define RSIDE 8         // a tube's sides

// A tube of radius r along the polyline p[0..n) (closed: back to p[0]); its cross-section's frame from the tangent and +z (+y for a
// tangent along z). Smooth normals; no end caps (the ends sit in a rim or in the head).
static void gtube(GBuf *b, const f32 (*p)[3], int n, f32 r, bool closed)
{
    f32(*ring)[RSIDE][6] = (f32(*)[RSIDE][6])malloc(sizeof(f32) * 6 * RSIDE * (size_t)n);
    for (int i = 0; i < n; i++) {
        const int ia = closed ? (i + n - 1) % n : (i > 0 ? i - 1 : 0), ib = closed ? (i + 1) % n : (i < n - 1 ? i + 1 : n - 1);
        f32 t[3] = { p[ib][0] - p[ia][0], p[ib][1] - p[ia][1], p[ib][2] - p[ia][2] };
        v_norm(t);
        const f32 ref[3] = { 0, fabsf(t[2]) > 0.9F ? 1.0F : 0.0F, fabsf(t[2]) > 0.9F ? 0.0F : 1.0F };
        f32 bn[3], nn[3];
        v_cross(t, ref, bn), v_norm(bn);
        v_cross(bn, t, nn), v_norm(nn);
        for (int k = 0; k < RSIDE; k++) {
            const f32 a = 2.0F * PI_F * (f32)k / (f32)RSIDE, c = cosf(a), sn = sinf(a);
            f32 *o = ring[i][k];
            for (int j = 0; j < 3; j++) o[3 + j] = c * nn[j] + sn * bn[j], o[j] = p[i][j] + r * o[3 + j];
        }
    }
    for (int i = 0; i < (closed ? n : n - 1); i++) {
        const int i1 = (i + 1) % n;
        for (int k = 0; k < RSIDE; k++) {
            const int k1 = (k + 1) % RSIDE;
            const f32 *a = ring[i][k], *c = ring[i1][k], *d = ring[i1][k1], *e = ring[i][k1];
            gpush(b, a, a + 3), gpush(b, c, c + 3), gpush(b, d, d + 3);
            gpush(b, a, a + 3), gpush(b, d, d + 3), gpush(b, e, e + 3);
        }
    }
    free(ring);
}

static void round_lens(GBuf *fr, GBuf *ln, GBuf *hl, f32 cx)
{
    f32 rim[RSEG][3];
    for (int i = 0; i < RSEG; i++) {
        const f32 a = 2.0F * PI_F * (f32)i / (f32)RSEG;
        rim[i][0] = cx + RR * cosf(a), rim[i][1] = RR * sinf(a), rim[i][2] = RZ;
    }
    gtube(fr, (const f32(*)[3])rim, RSEG, RT, true);
    static const f32 nf[3] = { 0, 0, 1 };
    for (int i = 0; i < RSEG; i++) {   // the lens: a fan to the rim's inside
        const f32 a0 = 2.0F * PI_F * (f32)i / (f32)RSEG, a1 = 2.0F * PI_F * (f32)(i + 1) / (f32)RSEG, rl = RR - 0.5F * RT;
        const f32 c[3] = { cx, 0, RLZ }, p0[3] = { cx + rl * cosf(a0), rl * sinf(a0), RLZ }, p1[3] = { cx + rl * cosf(a1), rl * sinf(a1), RLZ };
        gtri(ln, c, p0, p1, nf);
    }
    // the highlight: a crescent on the lens' upper left (the light from above the camera), and a small one lower right
    for (int pass = 0; pass < 2; pass++) {
        const f32 a0 = pass ? -0.62F * PI_F : 0.56F * PI_F, a1 = pass ? -0.38F * PI_F : 0.86F * PI_F;
        const f32 r0 = pass ? 0.27F : 0.24F, r1 = pass ? 0.31F : 0.32F;
        const int ns = 8;
        for (int i = 0; i < ns; i++) {
            const f32 ta = a0 + (a1 - a0) * (f32)i / (f32)ns, tb = a0 + (a1 - a0) * (f32)(i + 1) / (f32)ns;
            // (tapered at the ends: the band narrows to a point)
            const f32 wa = sinf(PI_F * (f32)i / (f32)ns), wb = sinf(PI_F * (f32)(i + 1) / (f32)ns), rm = 0.5F * (r0 + r1), hw = 0.5F * (r1 - r0);
            const f32 z = RLZ + 0.004F;
            const f32 p0[3] = { cx + (rm - hw * wa) * cosf(ta), (rm - hw * wa) * sinf(ta), z }, p1[3] = { cx + (rm + hw * wa) * cosf(ta), (rm + hw * wa) * sinf(ta), z };
            const f32 p2[3] = { cx + (rm + hw * wb) * cosf(tb), (rm + hw * wb) * sinf(tb), z }, p3[3] = { cx + (rm - hw * wb) * cosf(tb), (rm - hw * wb) * sinf(tb), z };
            gquad(hl, p0, p1, p2, p3, nf);
        }
    }
}

static void eye_round_build(RmModel *rm)
{
    s_wrap = RWRAP;
    GBuf fr = { 0 }, ln = { 0 }, hl = { 0 };
    round_lens(&fr, &ln, &hl, -0.5F);
    round_lens(&fr, &ln, &hl, 0.5F);
    {   // the bridge: a low arch between the rims' inner tops (the keyhole of round frames)
        f32 br[9][3];
        for (int i = 0; i < 9; i++) {
            const f32 u = (f32)i / 8.0F, x = -0.13F + 0.26F * u;
            br[i][0] = x, br[i][1] = 0.13F + 0.07F * sinf(PI_F * u), br[i][2] = RZ + 0.012F * sinf(PI_F * u);
        }
        gtube(&fr, (const f32(*)[3])br, 9, RT * 0.85F, false);
    }
    for (int side = -1; side <= 1; side += 2) {   // the end pieces and the temples, back toward the ears (seen in profile)
        const f32 sx = (f32)side;
        const f32 tp[5][3] = { { sx * 0.86F, 0.14F, RZ }, { sx * 0.92F, 0.13F, RZ - 0.02F }, { sx * 0.95F, 0.12F, RZ - 0.10F },
                               { sx * 0.96F, 0.09F, -0.45F }, { sx * 0.96F, 0.04F, -0.80F } };
        gtube(&fr, tp, 5, RT * 0.85F, false);
    }
    rm_init(rm);
    const u32 part = rm_part_begin(rm);
    {   // the rims, the bridge and the temples: opaque dark metal, lit, a bright highlight
        RmDraw *d = rm_push_draw(rm);
        draw_defaults(d);
        d->flags = RM_STAGED | RM_ZTEST | RM_ZWRITE;
        d->layer = 0;
        d->chan = RM_CHAN_LIT_VTX;
        d->shininess = 48.0F;
        RmStage *st = &d->stage[0];
        st->map = -1;
        st->cin[0] = RM_IN_RAS1C, st->cin[1] = st->cin[2] = RM_IN_ZERO, st->cin[3] = RM_IN_RAS0C;
        st->ain[3] = RM_IN_ONE;
        st->cclamp = st->aclamp = 1;
        d->first = rm->nv;
        const u8 col[4] = { 52, 44, 40, 255 };
        fill_verts(rm, &fr, col);
        d->count = fr.n;
    }
    {   // the lenses: clear glass with a faint blue tint, a little reflection
        RmDraw *d = rm_push_draw(rm);
        draw_defaults(d);
        d->flags = RM_STAGED | RM_ZTEST | RM_BLEND;
        d->layer = 1;
        d->chan = RM_CHAN_LIT_VTX;
        d->shininess = 60.0F;
        RmStage *st = &d->stage[0];
        st->map = -1;
        st->cin[0] = RM_IN_RAS1C, st->cin[1] = st->cin[2] = RM_IN_ZERO, st->cin[3] = RM_IN_RAS0C;
        st->ain[3] = RM_IN_KA;
        st->cclamp = st->aclamp = 1;
        st->k[0] = st->k[1] = st->k[2] = 0, st->k[3] = 46;
        d->first = rm->nv;
        const u8 col[4] = { 190, 215, 240, 255 };
        fill_verts(rm, &ln, col);
        d->count = ln.n;
    }
    {   // the highlight: painted on, unlit white, half see-through (it reads at any light)
        RmDraw *d = rm_push_draw(rm);
        draw_defaults(d);
        d->flags = RM_STAGED | RM_ZTEST | RM_BLEND;
        d->layer = 2;
        d->chan = RM_CHAN_VTX;
        RmStage *st = &d->stage[0];
        st->map = -1;
        st->cin[0] = st->cin[1] = st->cin[2] = RM_IN_ZERO, st->cin[3] = RM_IN_RAS0C;
        st->ain[3] = RM_IN_KA;
        st->cclamp = st->aclamp = 1;
        st->k[0] = st->k[1] = st->k[2] = 0, st->k[3] = 150;
        d->first = rm->nv;
        const u8 col[4] = { 255, 255, 255, 255 };
        fill_verts(rm, &hl, col);
        d->count = hl.n;
    }
    rm_part_end(rm, part);
    free(fr.v), free(ln.v), free(hl.v);
}

void eye_glasses_build_style(RmModel *rm, int style)
{
    if (style == EYE_GLASSES_ROUND) eye_round_build(rm);
    else eye_shades_build(rm);
}

void eye_glasses_build(RmModel *rm) { eye_shades_build(rm); }

int eye_glasses_style_parse(const char *s)
{
    if (s && !strcmp(s, "round")) return EYE_GLASSES_ROUND;
    if (s && !strcmp(s, "shades")) return EYE_GLASSES_SHADES;
    return -1;
}

const char *eye_glasses_style_name(int style) { return style == EYE_GLASSES_ROUND ? "round" : "shades"; }

// --- a bitmap font ---------------------------------------------------------------------------------------------------

typedef struct Glyph { char c; const char *rows; } Glyph;   // seven rows of five columns, '#' set

static const Glyph kFont[] = {
    { '0', ".###.#...##..###.#.###..##...#.###." },
    { '1', "..#...##....#....#....#....#...###." },
    { '2', ".###.#...#....#...#...#...#...#####" },
    { '3', "####.....#....#.###.....#....#####." },
    { '4', "...#...##..#.#.#..#.#####...#....#." },
    { '5', "######....####.....#....##...#.###." },
    { '6', "..##..#...#....####.#...##...#.###." },
    { '7', "#####....#...#...#...#....#....#..." },
    { '8', ".###.#...##...#.###.#...##...#.###." },
    { '9', ".###.#...##...#.####....#...#..##.." },
    { 'A', ".###.#...##...#######...##...##...#" },
    { 'B', "####.#...##...#####.#...##...#####." },
    { 'C', ".###.#...##....#....#....#...#.###." },
    { 'D', "###..#..#.#...##...##...##..#.###.." },
    { 'E', "######....#....####.#....#....#####" },
    { 'F', "######....#....####.#....#....#...." },
    { 'G', ".###.#...##....#.####...##...#.####" },
    { 'H', "#...##...##...#######...##...##...#" },
    { 'I', ".###...#....#....#....#....#...###." },
    { 'J', "..###...#....#....#....#.#..#..##.." },
    { 'K', "#...##..#.#.#..##...#.#..#..#.#...#" },
    { 'L', "#....#....#....#....#....#....#####" },
    { 'M', "#...###.###.#.##.#.##...##...##...#" },
    { 'N', "#...##...###..##.#.##..###...##...#" },
    { 'O', ".###.#...##...##...##...##...#.###." },
    { 'P', "####.#...##...#####.#....#....#...." },
    { 'Q', ".###.#...##...##...##.#.##..#..##.#" },
    { 'R', "####.#...##...#####.#.#..#..#.#...#" },
    { 'S', ".#####....#.....###.....#....#####." },
    { 'T', "#####..#....#....#....#....#....#.." },
    { 'U', "#...##...##...##...##...##...#.###." },
    { 'V', "#...##...##...##...##...#.#.#...#.." },
    { 'W', "#...##...##...##.#.##.#.###.###...#" },
    { 'X', "#...##...#.#.#...#...#.#.#...##...#" },
    { 'Y', "#...##...#.#.#...#....#....#....#.." },
    { 'Z', "#####....#...#...#...#...#....#####" },
    { '.', "................................#.." },
    { '-', "...............#####..............." },
    { '_', "..............................#####" },
    { ':', ".......#...................#......." },
    { '(', "...#...#...#....#....#.....#.....#." },
    { ')', ".#.....#.....#....#....#...#...#..." },
    { '/', "....#....#...#...#...#...#....#...." },
    { '+', ".......#....#..#####..#....#......." },
    { '=', "..........#####.....#####.........." },
};

s32 eye_text(u8 *rgba, s32 w, s32 h, s32 x, s32 y, s32 scale, const char *s, const u8 rgb[3])
{
    s32 x0 = x;
    for (; *s; s++, x += 6 * scale) {
        char c = (char)toupper((unsigned char)*s);
        const Glyph *g = NULL;
        for (size_t i = 0; i < sizeof kFont / sizeof kFont[0]; i++)
            if (kFont[i].c == c) g = &kFont[i];
        if (!g) continue;
        for (s32 r = 0; r < 7; r++)
            for (s32 col = 0; col < 5; col++) {
                if (g->rows[r * 5 + col] != '#') continue;
                for (s32 sy = 0; sy < scale; sy++)
                    for (s32 sx = 0; sx < scale; sx++) {
                        s32 px = x + col * scale + sx, py = y + r * scale + sy;
                        if (px < 0 || px >= w || py < 0 || py >= h) continue;
                        u8 *o = rgba + ((size_t)py * (size_t)w + (size_t)px) * 4;
                        o[0] = rgb[0], o[1] = rgb[1], o[2] = rgb[2], o[3] = 255;
                    }
            }
    }
    return x - x0;
}
