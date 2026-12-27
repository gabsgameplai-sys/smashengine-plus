// sm4sh_param.c — see sm4sh_param.h.
#include "sm4sh_param.h"

#include <stdlib.h>
#include <string.h>

#include "sm_be.h"

typedef struct Vals { Sm4shParamValue *v; u32 n, cap; } Vals;

static void push(Vals *a, Sm4shParamValue v)
{
    if (a->n == a->cap) a->v = realloc(a->v, sizeof *a->v * (a->cap = a->cap ? a->cap * 2 : 64));
    a->v[a->n++] = v;
}

static void close_group(Sm4shParams *p, s32 count, Vals *a)
{
    if (!a->n) return;
    p->g = realloc(p->g, sizeof *p->g * (p->ngroups + 1));
    Sm4shParamGroup *g = &p->g[p->ngroups++];
    g->count = count;
    g->nvalues = a->n;
    g->v = a->v;
    g->per_entry = count > 0 ? a->n / (u32)count : a->n;
    if (count > 0 && a->n % (u32)count) p->uneven = true;
    a->v = NULL;
    a->n = a->cap = 0;
}

bool sm4sh_params_parse(const u8 *d, u32 n, Sm4shParams *out)
{
    memset(out, 0, sizeof *out);
    if (n < 8 || be_u32(d) != 0xFFFF0000u) return false;
    // Strings are rare; keep them in one buffer, referenced by offset until the end.
    size_t scap = 0, sn = 0;
    char *sb = NULL;
    Vals a = { 0 };
    s32 count = 0;
    u32 p = 8;
    while (p < n) {
        u8 t = d[p++];
        Sm4shParamValue v = { t, 0, 0.0F, NULL };
        u32 need = t == SM4SH_P_S8 || t == SM4SH_P_U8 ? 1 : t == SM4SH_P_S16 || t == SM4SH_P_U16 ? 2 : 4;
        if (t < SM4SH_P_S8 || (t > SM4SH_P_STR && t != SM4SH_P_GROUP) || p + need > n) goto bad;
        switch (t) {
        case SM4SH_P_S8: v.i = be_s8(d + p); break;
        case SM4SH_P_U8: v.i = d[p]; break;
        case SM4SH_P_S16: v.i = be_s16(d + p); break;
        case SM4SH_P_U16: v.i = be_u16(d + p); break;
        case SM4SH_P_S32: v.i = be_s32(d + p); break;
        case SM4SH_P_U32: v.i = be_u32(d + p); break;
        case SM4SH_P_F32: v.f = be_f32(d + p); break;
        case SM4SH_P_STR: {
            s32 len = be_s32(d + p);
            if (len < 0 || p + 4 + (u32)len > n) goto bad;
            if (sn + (size_t)len + 1 > scap) sb = realloc(sb, scap = (sn + (size_t)len + 1) * 2);
            memcpy(sb + sn, d + p + 4, (size_t)len);
            sb[sn + (size_t)len] = 0;
            v.i = (s64)sn;   // offset for now
            sn += (size_t)len + 1;
            need = 4 + (u32)len;
            break;
        }
        case SM4SH_P_GROUP:
            close_group(out, count, &a);
            count = be_s32(d + p);
            p += 4;
            continue;
        }
        p += need;
        push(&a, v);
    }
    close_group(out, count, &a);
    out->strings = sb;
    for (u32 gi = 0; gi < out->ngroups; gi++)
        for (u32 k = 0; k < out->g[gi].nvalues; k++)
            if (out->g[gi].v[k].type == SM4SH_P_STR) out->g[gi].v[k].s = sb + out->g[gi].v[k].i;
    return true;
bad:
    free(a.v);
    free(sb);
    sm4sh_params_free(out);
    return false;
}

void sm4sh_params_free(Sm4shParams *p)
{
    for (u32 i = 0; i < p->ngroups; i++) free(p->g[i].v);
    free(p->g);
    free(p->strings);
    memset(p, 0, sizeof *p);
}

double sm4sh_param_num(const Sm4shParamValue *v)
{
    return v->type == SM4SH_P_F32 ? (double)v->f : (double)v->i;
}

const Sm4shParamValue *sm4sh_param_at(const Sm4shParams *p, u32 group, u32 entry, u32 field)
{
    if (group >= p->ngroups) return NULL;
    const Sm4shParamGroup *g = &p->g[group];
    if (field >= g->per_entry) return NULL;
    u64 i = (u64)entry * g->per_entry + field;
    return i < g->nvalues ? &g->v[i] : NULL;
}

const char *sm4sh_param_type_name(u8 type)
{
    static const char *const k[] = { "?", "s8", "u8", "s16", "u16", "s32", "u32", "f32", "str" };
    return type <= SM4SH_P_STR ? k[type] : type == SM4SH_P_GROUP ? "group" : "?";
}
