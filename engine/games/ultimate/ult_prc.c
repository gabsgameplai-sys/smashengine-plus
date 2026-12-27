// ult_prc.c — see ult_prc.h.
#include "ult_prc.h"

#include <stdlib.h>
#include <string.h>

static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u64 le64(const u8 *p) { return (u64)le32(p) | (u64)le32(p + 4) << 32; }

typedef struct Rd {
    const u8 *d;
    u32 size, ref_start, param_start, nhash;
    u64 *hash;
    UltPrc *out;
    bool bad;
    char *err;
    size_t errlen;
    int depth;
} Rd;

static bool fail(Rd *r, const char *msg, u32 at)
{
    if (!r->bad) snprintf(r->err, r->errlen, "%s at 0x%x", msg, at);
    r->bad = true;
    return false;
}

static bool read_param(Rd *r, u32 pos, UltParam *p)
{
    memset(p, 0, sizeof *p);
    if (r->bad) return false;
    if (pos >= r->size) return fail(r, "param past the end", pos);
    if (++r->depth > 64) return fail(r, "params nested too deep", pos);
    const u8 *q = r->d + pos;
    u32 left = r->size - pos;
    u8 t = q[0];
    static const u8 need[13] = { 0, 2, 2, 2, 3, 3, 5, 5, 5, 5, 5, 5, 9 };
    if (t < 1 || t > 12) { r->depth--; return fail(r, "bad param type", pos); }
    if (left < need[t]) { r->depth--; return fail(r, "truncated param", pos); }
    p->type = t;
    r->out->nparams++;
    switch (t) {
    case ULT_P_BOOL: p->i = q[1] != 0; break;
    case ULT_P_I8: p->i = (s8)q[1]; break;
    case ULT_P_U8: p->i = q[1]; break;
    case ULT_P_I16: p->i = (s16)le16(q + 1); break;
    case ULT_P_U16: p->i = le16(q + 1); break;
    case ULT_P_I32: p->i = (s32)le32(q + 1); break;
    case ULT_P_U32: p->i = le32(q + 1); break;
    case ULT_P_F32: { u32 u = le32(q + 1); memcpy(&p->f, &u, 4); p->i = (s64)p->f; break; }
    case ULT_P_HASH: {
        u32 k = le32(q + 1);
        if (k >= r->nhash) { r->depth--; return fail(r, "hash index out of range", pos); }
        p->h = r->hash[k];
        break;
    }
    case ULT_P_STR: {
        u32 at = r->ref_start + le32(q + 1);
        if (at >= r->size || !memchr(r->d + at, 0, r->size - at)) { r->depth--; return fail(r, "bad string", pos); }
        p->s = (const char *)r->d + at;
        break;
    }
    case ULT_P_LIST: {
        u32 n = le32(q + 1);
        if (n > (left - 5) / 4) { r->depth--; return fail(r, "list too long", pos); }
        p->n = n;
        p->kid = calloc(n ? n : 1, sizeof *p->kid);
        for (u32 i = 0; i < n && !r->bad; i++) read_param(r, pos + le32(q + 5 + 4 * i), &p->kid[i]);
        break;
    }
    case ULT_P_STRUCT: {
        u32 n = le32(q + 1), ref = r->ref_start + le32(q + 5);
        if (ref > r->size || n > (r->size - ref) / 8) { r->depth--; return fail(r, "bad struct table", pos); }
        p->n = n;
        p->kid = calloc(n ? n : 1, sizeof *p->kid);
        p->key = calloc(n ? n : 1, sizeof *p->key);
        // Members in hash-index order.
        u32 *order = malloc(sizeof *order * (n ? n : 1));
        for (u32 i = 0; i < n; i++) order[i] = i;
        for (u32 i = 1; i < n; i++)
            for (u32 j = i; j > 0 && le32(r->d + ref + 8 * order[j - 1]) > le32(r->d + ref + 8 * order[j]); j--) {
                u32 t2 = order[j]; order[j] = order[j - 1]; order[j - 1] = t2;
            }
        for (u32 i = 0; i < n && !r->bad; i++) {
            const u8 *e = r->d + ref + 8 * order[i];
            u32 hk = le32(e);
            if (hk >= r->nhash) { fail(r, "struct key out of range", pos); break; }
            p->key[i] = r->hash[hk];
            read_param(r, pos + le32(e + 4), &p->kid[i]);
        }
        free(order);
        break;
    }
    }
    r->depth--;
    return !r->bad;
}

static void free_param(UltParam *p)
{
    for (u32 i = 0; i < p->n && p->kid; i++) free_param(&p->kid[i]);
    free(p->kid);
    free(p->key);
    memset(p, 0, sizeof *p);
}

bool ult_prc_parse(const u8 *d, u32 size, UltPrc *out, char *err, size_t errlen)
{
    char scratch[128];
    if (!err) err = scratch, errlen = sizeof scratch;
    memset(out, 0, sizeof *out);
    if (size < 16 || memcmp(d, "paracobn", 8)) { snprintf(err, errlen, "not a param file"); return false; }
    u32 hsize = le32(d + 8), rsize = le32(d + 12);
    if ((u64)16 + hsize + rsize >= size) { snprintf(err, errlen, "bad table sizes"); return false; }
    out->bytes = malloc(size);
    memcpy(out->bytes, d, size);
    out->size = size;
    Rd r = { .d = out->bytes, .size = size, .ref_start = 16 + hsize, .param_start = 16 + hsize + rsize, .nhash = hsize / 8,
             .out = out, .err = err, .errlen = errlen };
    r.hash = malloc(sizeof *r.hash * (r.nhash ? r.nhash : 1));
    for (u32 i = 0; i < r.nhash; i++) r.hash[i] = le64(out->bytes + 16 + 8 * i);
    if (out->bytes[r.param_start] != ULT_P_STRUCT) fail(&r, "root is not a struct", r.param_start);
    else read_param(&r, r.param_start, &out->root);
    free(r.hash);
    if (r.bad) { ult_prc_free(out); return false; }
    return true;
}

void ult_prc_free(UltPrc *p)
{
    free_param(&p->root);
    free(p->bytes);
    memset(p, 0, sizeof *p);
}

const UltParam *ult_prc_get(const UltParam *st, u64 key)
{
    if (!st || st->type != ULT_P_STRUCT) return NULL;
    for (u32 i = 0; i < st->n; i++)
        if (st->key[i] == key) return &st->kid[i];
    return NULL;
}

const UltParam *ult_prc_getn(const UltParam *st, const char *name) { return ult_prc_get(st, ult_hash40(name)); }

const UltParam *ult_prc_at(const UltParam *list, u32 i)
{
    if (!list || list->type != ULT_P_LIST || i >= list->n) return NULL;
    return &list->kid[i];
}

f32 ult_prc_num(const UltParam *p)
{
    if (!p) return 0;
    if (p->type == ULT_P_F32) return p->f;
    if (p->type >= ULT_P_BOOL && p->type <= ULT_P_U32) return (f32)p->i;
    return 0;
}

s64 ult_prc_int(const UltParam *p)
{
    if (!p) return 0;
    if (p->type >= ULT_P_BOOL && p->type <= ULT_P_F32) return p->i;
    return 0;
}

const char *ult_prc_type_name(u8 t)
{
    static const char *const k[] = { "?", "bool", "i8", "u8", "i16", "u16", "i32", "u32", "f32", "hash40", "string", "list", "struct" };
    return t <= ULT_P_STRUCT ? k[t] : "?";
}

// --- output -------------------------------------------------------------------------------------

static void jstr(FILE *o, const char *s)
{
    fputc('"', o);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', o);
        if ((unsigned char)*s < 0x20) continue;
        fputc(*s, o);
    }
    fputc('"', o);
}

static void jfloat(FILE *o, f32 f)
{
    char b[48];
    // The shortest decimal that reads back as the same f32 ("2.402", not "2.40199995").
    for (int prec = 6; prec <= 9; prec++) {
        snprintf(b, sizeof b, "%.*g", prec, f);
        if ((f32)strtod(b, NULL) == f) break;
    }
    if (!strpbrk(b, ".eEn")) strcat(b, ".0");   // "n": nan/inf are written as-is (not valid JSON; never seen)
    fputs(b, o);
}

static void indent_to(FILE *o, int n) { for (int i = 0; i < n; i++) fputs("  ", o); }

static bool is_leaf(const UltParam *p) { return p->type != ULT_P_LIST && p->type != ULT_P_STRUCT; }

void ult_prc_write_json(FILE *o, const UltParam *p, const UltLabels *labels, int ind)
{
    char hb[32];
    switch (p->type) {
    case ULT_P_BOOL: fputs(p->i ? "true" : "false", o); break;
    case ULT_P_F32: jfloat(o, p->f); break;
    case ULT_P_HASH: jstr(o, ult_label_or_hex(labels, p->h, hb, sizeof hb)); break;
    case ULT_P_STR: jstr(o, p->s); break;
    case ULT_P_LIST: {
        bool flat = true;
        for (u32 i = 0; i < p->n; i++) flat &= is_leaf(&p->kid[i]);
        fputc('[', o);
        for (u32 i = 0; i < p->n; i++) {
            if (i) fputs(flat ? ", " : ",", o);
            if (!flat) { fputc('\n', o); indent_to(o, ind + 1); }
            ult_prc_write_json(o, &p->kid[i], labels, ind + 1);
        }
        if (!flat && p->n) { fputc('\n', o); indent_to(o, ind); }
        fputc(']', o);
        break;
    }
    case ULT_P_STRUCT:
        fputc('{', o);
        for (u32 i = 0; i < p->n; i++) {
            fputs(i ? ",\n" : "\n", o);
            indent_to(o, ind + 1);
            jstr(o, ult_label_or_hex(labels, p->key[i], hb, sizeof hb));
            fputs(": ", o);
            ult_prc_write_json(o, &p->kid[i], labels, ind + 1);
        }
        if (p->n) { fputc('\n', o); indent_to(o, ind); }
        fputc('}', o);
        break;
    default: fprintf(o, "%lld", (long long)p->i); break;
    }
}

void ult_prc_dump(FILE *o, const UltParam *p, const UltLabels *labels, int depth, const char *name)
{
    char hb[32];
    indent_to(o, depth);
    fprintf(o, "%-7s %s", ult_prc_type_name(p->type), name ? name : "");
    switch (p->type) {
    case ULT_P_F32: fprintf(o, " = %.9g\n", p->f); break;
    case ULT_P_HASH: fprintf(o, " = %s\n", ult_label_or_hex(labels, p->h, hb, sizeof hb)); break;
    case ULT_P_STR: fprintf(o, " = \"%s\"\n", p->s); break;
    case ULT_P_LIST:
        fprintf(o, " [%u]\n", p->n);
        for (u32 i = 0; i < p->n; i++) {
            char nb[16];
            snprintf(nb, sizeof nb, "[%u]", i);
            ult_prc_dump(o, &p->kid[i], labels, depth + 1, nb);
        }
        break;
    case ULT_P_STRUCT:
        fprintf(o, " {%u}\n", p->n);
        for (u32 i = 0; i < p->n; i++) ult_prc_dump(o, &p->kid[i], labels, depth + 1, ult_label_or_hex(labels, p->key[i], hb, sizeof hb));
        break;
    default: fprintf(o, " = %lld\n", (long long)p->i); break;
    }
}
