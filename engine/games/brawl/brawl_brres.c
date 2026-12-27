// brawl_brres.c — see brawl_brres.h.
#include "brawl_brres.h"

#include <stdlib.h>
#include <string.h>

#include "sm_be.h"

#define DEG2RAD 0.0174532925199432958f

static bool in(const BrawlBres *b, const u8 *p, u32 n)
{
    return p >= b->p && p <= b->p + b->size && n <= (u32)(b->p + b->size - p);
}

bool brawl_bres_open(BrawlBres *b, const u8 *p, u32 size)
{
    b->p = p;
    b->size = size;
    if (size < 0x10 || memcmp(p, "bres", 4)) return false;
    u32 root = be_u16(p + 0xC);
    return root + 0x10 <= size && !memcmp(p + root, "root", 4);
}

// Dictionary entry i (1-based, entry 0 is the tree root).
static bool dict_entry(const BrawlBres *b, const u8 *dict, u32 i, const char **name, const u8 **data)
{
    if (!in(b, dict, 8) || i > be_u32(dict + 4) || !in(b, dict + 8 + 16 * i, 16)) return false;
    const u8 *e = dict + 8 + 16 * i;
    s32 ns = be_s32(e + 8), ds = be_s32(e + 12);
    *name = (ns && in(b, dict + ns, 1)) ? (const char *)dict + ns : "";
    *data = in(b, dict + ds, 4) ? dict + ds : NULL;
    return true;
}

static const u8 *folder_dict(const BrawlBres *b, const char *folder)
{
    const u8 *root = b->p + be_u16(b->p + 0xC) + 8;
    if (!in(b, root, 8)) return NULL;
    u32 n = be_u32(root + 4);
    for (u32 i = 1; i <= n; i++) {
        const char *nm;
        const u8 *d;
        if (dict_entry(b, root, i, &nm, &d) && d && !strcmp(nm, folder)) return d;
    }
    return NULL;
}

int brawl_bres_count(const BrawlBres *b, const char *folder)
{
    const u8 *d = folder_dict(b, folder);
    return d ? (int)be_u32(d + 4) : 0;
}

const u8 *brawl_bres_file(const BrawlBres *b, const char *folder, int i, const char **name, u32 *size)
{
    const u8 *d = folder_dict(b, folder), *f;
    const char *nm;
    if (!d || !dict_entry(b, d, (u32)i + 1, &nm, &f) || !f || !in(b, f, 8)) return NULL;
    u32 sz = be_u32(f + 4);
    if (!in(b, f, sz)) return NULL;
    if (name) *name = nm;
    if (size) *size = sz;
    return f;
}

const u8 *brawl_bres_find(const BrawlBres *b, const char *folder, const char *name, u32 *size)
{
    int n = brawl_bres_count(b, folder);
    for (int i = 0; i < n; i++) {
        const char *nm;
        const u8 *f = brawl_bres_file(b, folder, i, &nm, size);
        if (f && !strcmp(nm, name)) return f;
    }
    return NULL;
}

bool brawl_skeleton_load(const BrawlBres *b, const char *model, BrawlSkeleton *out)
{
    memset(out, 0, sizeof *out);
    out->trans_n = out->top_n = -1;
    u32 msize;
    const char *mname = model;
    const u8 *m = model ? brawl_bres_find(b, "3DModels(NW4R)", model, &msize)
                        : brawl_bres_file(b, "3DModels(NW4R)", 0, &mname, &msize);
    if (!m || memcmp(m, "MDL0", 4) || msize < 0x40) return false;
    // Offsets inside the model are checked against the whole file: names live in the BRRES's
    // string table after every resource.
    const BrawlBres mb = *b;
    strncpy(out->model, mname, sizeof out->model - 1);
    out->mdl_version = be_u32(m + 8);
    const u8 *dict = m + be_s32(m + 0x14);
    if (!in(&mb, dict, 8)) return false;
    u32 n = be_u32(dict + 4);
    // Node ids index the bones; collect them first.
    u32 maxid = 0;
    for (u32 i = 1; i <= n; i++) {
        const char *nm;
        const u8 *node;
        if (dict_entry(&mb, dict, i, &nm, &node) && node && in(&mb, node, 0x70) && be_u32(node + 0xC) + 1 > maxid)
            maxid = be_u32(node + 0xC) + 1;
    }
    if (maxid == 0 || maxid > 4096) return false;
    out->nbones = maxid;
    out->bone = calloc(maxid, sizeof *out->bone);
    const u8 **addr = calloc(maxid, sizeof *addr);
    for (u32 i = 0; i < maxid; i++) out->bone[i].parent = -1;
    for (u32 i = 1; i <= n; i++) {
        const char *nm;
        const u8 *node;
        if (!dict_entry(&mb, dict, i, &nm, &node) || !node || !in(&mb, node, 0x70)) continue;
        u32 id = be_u32(node + 0xC);
        BrawlBone *bn = &out->bone[id];
        addr[id] = node;
        strncpy(bn->name, nm, sizeof bn->name - 1);
        bn->flags = be_u32(node + 0x14);
        bn->scale = v3(be_f32(node + 0x20), be_f32(node + 0x24), be_f32(node + 0x28));
        bn->rot_deg = v3(be_f32(node + 0x2C), be_f32(node + 0x30), be_f32(node + 0x34));
        bn->trans = v3(be_f32(node + 0x38), be_f32(node + 0x3C), be_f32(node + 0x40));
        if (!strcmp(nm, "TransN")) out->trans_n = (s32)id;
        if (!strcmp(nm, "TopN")) out->top_n = (s32)id;
    }
    for (u32 i = 0; i < maxid; i++) {
        if (!addr[i]) continue;
        s32 po = be_s32(addr[i] + 0x5C);
        if (!po) continue;
        for (u32 j = 0; j < maxid; j++)
            if (addr[j] == addr[i] + po) { out->bone[i].parent = (s32)j; break; }
    }
    free(addr);
    return true;
}

void brawl_skeleton_free(BrawlSkeleton *s)
{
    free(s->bone);
    memset(s, 0, sizeof *s);
}

s32 brawl_skeleton_find(const BrawlSkeleton *s, const char *bone)
{
    for (u32 i = 0; i < s->nbones; i++)
        if (!strcmp(s->bone[i].name, bone)) return (s32)i;
    return -1;
}

Skeleton brawl_skeleton_core(const BrawlSkeleton *s)
{
    Skeleton k = { 0 };
    k.njoints = (u16)s->nbones;
    // the parents, then the nodes' flags in the same block (freed with `parent`): ResNodeData flags, 0x20 = segment scale compensate
    u32 foff = (s->nbones * (u32)sizeof(s16) + 3u) & ~3u;
    u8 *blk = calloc(1, foff + s->nbones * sizeof(u32) + 4);
    s16 *parent = (s16 *)blk;
    u32 *flags = (u32 *)(blk + foff);
    Vec3 *t = calloc(s->nbones, sizeof *t), *r = calloc(s->nbones, sizeof *r), *sc = calloc(s->nbones, sizeof *sc);
    for (u32 i = 0; i < s->nbones; i++) {
        parent[i] = (s16)s->bone[i].parent;
        flags[i] = s->bone[i].flags | 0x80000000u;   // (BRAWL_NODE_DRAWONLY: brawl_skel.h)
        t[i] = s->bone[i].trans;
        r[i] = v3(s->bone[i].rot_deg.x * DEG2RAD, s->bone[i].rot_deg.y * DEG2RAD, s->bone[i].rot_deg.z * DEG2RAD);
        sc[i] = s->bone[i].scale;
    }
    k.parent = parent;
    k.rest_translate = t;
    k.rest_rotate = r;
    k.rest_scale = sc;
    k.flags = flags;
    return k;
}
