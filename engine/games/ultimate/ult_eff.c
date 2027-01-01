// ult_eff.c — see ult_eff.h. Render-side.
#include "ult_eff.h"
#include "sm_envonce.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_hash.h"
#include "ult_tex.h"
#include "ult_vfx_rules.h"

static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u64 rd64(const u8 *p) { return (u64)rd32(p) | (u64)rd32(p + 4) << 32; }
static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }

#define NONE 0xFFFFFFFFu

u32 ult_eff_rd32(const UltEffEmitter *m, u32 off) { return rd32(m->d + off); }

static void copy_name(char *out, const u8 *p, size_t max)
{
    size_t n = 0;
    while (n + 1 < ULT_EFF_NAME && p + n < p + max && p[n]) out[n] = (char)p[n], n++;
    out[n] = 0;
}

// The sections at `o` and its siblings: calls f for each (sig at the section start).
static bool sec_ok(const UltEff *e, u64 o) { return o + 0x20 <= e->size; }

// One EMTR section at `em` as the next emitter of set `st` (parent: UltEff.em index of the emitter it is a child of, -1 none). False: out of bounds.
static bool add_emitter(UltEff *e, u32 *capem, UltEffSet *st, u64 em, s32 parent)
{
    const u8 *buf = e->buf;
    const size_t size = e->size;
    u64 bd = em + rd32(buf + em + 20);
    if (bd + ULT_EFF_REC > size) return false;
    if (e->nem == *capem) e->em = realloc(e->em, sizeof *e->em * (*capem = *capem ? *capem * 2 : 256));
    UltEffEmitter *m = &e->em[e->nem++];
    memset(m, 0, sizeof *m);
    copy_name(m->name, buf + bd + 0x10, 0x40);
    m->d = buf + bd;
    m->sec = (u32)em;
    m->set = e->nset - 1;
    m->parent = parent;
    st->count++;
    // the attribute sections (header word +0x10): the emitter animations
    for (u64 at = rd32(buf + em + 0x10) != NONE ? em + rd32(buf + em + 0x10) : 0; at && sec_ok(e, at);) {
        static const char kSig[ULT_EA_N][5] = { "EAC0", "EAC1", "EAA0", "EAA1", "EAET", "EAER", "EAES", "EATR", "EAPL", "EASL", "EAOV", "EADV", "EASS" };
        const u8 *q = buf + at;
        const u32 bin = rd32(q + 0x14), sz = rd32(q + 4);
        for (u32 k = 0; k < ULT_EA_FSPN; k++)
            if (!memcmp(q, kSig[k], 4) && bin >= 0x20 && bin + 12 <= sz && at + sz <= size && rd32(q + bin + 4) <= (sz - bin - 12) / 16) m->ea[k] = q + bin;
        // (claim ult.vfx.stripe-kinds: EP01 .. EP03 are ribbons; EP04 wraps ordinary particles in a box)
        if (!memcmp(q, "CSDP", 4) && bin >= 0x20 && bin + 128 <= sz && at + sz <= size) m->csdp = q + bin;   // (PB-W-UFX-SOFT2: word 12 the box fade's width)
        if (!memcmp(q, "EP0", 3) && q[3] >= '1' && q[3] <= '3' && bin >= 0x20 && bin + 40 <= sz && at + sz <= size) m->stripe = (u8)(q[3] - '0'), m->ep = q + bin;
        {   // the field sections: their payload (claim ult.vfx.fields)
            // (PB-W-UFX-NOISE: the curl and wave fields, with the payload sizes they read)
            // (PB-W-UFX-RENDER: and the collision field)
            static const char kFld[8][5] = { "FSPN", "FMAG", "FCOV", "FPAD", "FRN1", "FCLN", "FRND", "FCOL" };
            static const u32 kFldMin[8] = { 20, 20, 20, 20, 20, 0x24, 0x3C, 20 };
            for (u32 k = 0; k < 8; k++)
                if (!memcmp(q, kFld[k], 4) && bin >= 0x20 && bin + kFldMin[k] <= sz && at + sz <= size) m->ea[ULT_EA_FSPN + k] = q + bin;
        }
        const u32 anx = rd32(q + 12);
        if (anx == NONE || anx == 0) break;
        at += anx;
    }
    return true;
}

UltEff *ult_eff_parse(u8 *buf, size_t size, char *err, size_t errlen)
{
    if (size < 0x20 || memcmp(buf, "EFFN", 4)) {
        snprintf(err, errlen, "not an EFFN package");
        return NULL;
    }
    u32 nh = (u32)(u16)rd16(buf + 8), nmod = rd16(buf + 10), ng = rd16(buf + 12), al = rd16(buf + 14);
    u64 base = (u64)al * 0x1000u;
    if (al == 0xFFFF || base + 0x40 > size || memcmp(buf + base, "VFXB", 4)) {
        snprintf(err, errlen, "no VFXB resource (alignment %u)", al);
        return NULL;
    }
    UltEff *e = calloc(1, sizeof *e);
    e->buf = buf;
    e->size = size;
    e->base = (u32)base;
    // handles, group elements, model entries, names
    u64 o = 0x10;
    e->nh = nh;
    e->h = calloc(nh ? nh : 1, sizeof *e->h);
    if (o + 16ull * nh + 4ull * ng + nmod > size) goto bad;
    for (u32 i = 0; i < nh; i++, o += 16) {
        e->h[i].flags = rd32(buf + o);
        e->h[i].set = (s32)rd32(buf + o + 4) - 1;
        e->h[i].model = (s32)rd32(buf + o + 8) - 1;
        e->h[i].grp_start = rd16(buf + o + 12);
        e->h[i].grp_count = rd16(buf + o + 14);
    }
    const u8 *grp = buf + o;
    o += 4ull * ng + nmod;
    for (u32 i = 0; i < nh; i++) {
        size_t n = strnlen((const char *)buf + o, size - o);
        if (o + n >= size) goto bad;
        copy_name(e->h[i].name, buf + o, n);
        char lo[ULT_EFF_NAME];
        size_t k = 0;
        for (; e->h[i].name[k]; k++) lo[k] = (char)tolower((unsigned char)e->h[i].name[k]);
        lo[k] = 0;
        e->h[i].hash = ult_hash40(lo);
        o += n + 1;
    }
    // the effect models' names follow the handles' (one byte per model before the names: 0 or 1, not read)
    e->nmodel = nmod;
    e->mname = calloc(nmod ? nmod : 1, sizeof *e->mname);
    for (u32 i = 0; i < nmod; i++) {
        size_t n = strnlen((const char *)buf + o, size - o);
        if (o + n >= size) goto bad;
        copy_name(e->mname[i], buf + o, n);
        o += n + 1;
    }
    for (u32 i = 0; i < nh; i++)
        if (e->h[i].model >= (s32)nmod) e->h[i].model = -1;
    // PB-W-UFX-MODELS2 (claim ult.eff.group-joint): one name per group element follows the models' (the joint of the handle's model the element rides, "" none),
    // and the element word's low half is the model frame it starts on. Unreadable names (past the resource) leave them "".
    e->ngel = ng;
    e->gel_set = calloc(ng ? ng : 1, sizeof *e->gel_set);
    e->gel_frame = calloc(ng ? ng : 1, sizeof *e->gel_frame);
    e->gel_joint = calloc(ng ? ng : 1, sizeof *e->gel_joint);
    for (u32 k = 0; k < ng; k++) {
        e->gel_frame[k] = (u16)(rd32(grp + 4 * k) & 0xFFFFu);
        e->gel_set[k] = -1;
    }
    for (u32 k = 0; k < ng && o < base; k++) {
        size_t n = strnlen((const char *)buf + o, base - o);
        if (o + n >= base) break;
        copy_name(e->gel_joint[k], buf + o, n);
        o += n + 1;
    }
    // sections
    u64 s = base + rd16(buf + base + 0x16);
    u64 esta = 0, grtf = 0, g3pr = 0;
    for (int guard = 0; guard < 16 && sec_ok(e, s); guard++) {
        const u8 *h = buf + s;
        if (!memcmp(h, "ESTA", 4)) esta = s;
        else if (!memcmp(h, "GRTF", 4)) grtf = s;
        else if (!memcmp(h, "G3PR", 4)) g3pr = s;
        u32 nx = rd32(h + 12);
        if (nx == NONE || nx == 0) break;
        s += nx;
    }
    if (!esta) goto bad;
    // emitter sets and emitters
    u32 capset = 0, capem = 0;
    u64 es = esta + rd32(buf + esta + 8);
    for (int guard = 0; guard < 4096 && sec_ok(e, es) && !memcmp(buf + es, "ESET", 4); guard++) {
        if (e->nset == capset) e->set = realloc(e->set, sizeof *e->set * (capset = capset ? capset * 2 : 64));
        UltEffSet *st = &e->set[e->nset++];
        memset(st, 0, sizeof *st);
        copy_name(st->name, buf + es + 0x30, 0x40);
        st->first = e->nem;
        // The set's own emitters, then their children: a child is an EMTR section in its parent's child chain (header word +8). Children stand after the
        // set's own emitters, so those keep their indices (claim ult.vfx.child-emitter: 227 children in 41 packages).
        const u32 ch = rd32(buf + es + 8);
        for (u64 em = es + ch; ch != NONE && sec_ok(e, em) && !memcmp(buf + em, "EMTR", 4);) {
            if (!add_emitter(e, &capem, st, em, -1)) goto bad;
            const u32 enx = rd32(buf + em + 12);
            if (enx == NONE || enx == 0) break;
            em += enx;
        }
        for (u32 t = 0, ntop = st->count; t < ntop; t++) {
            const u64 ps = e->em[st->first + t].sec;
            const u32 pc = rd32(buf + ps + 8);
            u64 em = ps + pc;
            for (int g = 0; pc != NONE && pc && g < 64 && sec_ok(e, em) && !memcmp(buf + em, "EMTR", 4); g++) {
                if (!add_emitter(e, &capem, st, em, (s32)(st->first + t))) goto bad;
                st = &e->set[e->nset - 1];
                const u32 enx = rd32(buf + em + 12);
                if (enx == NONE || enx == 0) break;
                em += enx;
            }
        }
        u32 nx = rd32(buf + es + 12);
        if (nx == NONE || nx == 0) break;
        es += nx;
    }
    for (u32 i = 0; i < nh; i++)
        if (e->h[i].set >= (s32)e->nset) e->h[i].set = -1;
    for (u32 k = 0; k < ng; k++) e->gel_set[k] = ult_eff_group_set(grp, ng, 1, k, e->nset);
    // the handles' group elements (claim ult.eff.handle-group; 49 handles in 17 packages): more emitter sets started with the handle
    for (u32 i = 0; i < nh && !SM_ENV_ONCE("SM_ULTFX_NOGROUP"); i++) {
        UltEffHandle *hd = &e->h[i];
        for (u32 k = 0; k < hd->grp_count; k++) {
            const s32 si = ult_eff_group_set(grp, ng, hd->grp_start, k, e->nset);
            if (si < 0) continue;
            if (hd->set < 0) hd->set = si;
            else if (si != hd->set && hd->nextra < ULT_EFF_EXTRA) hd->extra[hd->nextra++] = si;
        }
    }
    // textures: the GRTF's binary data is the BNTX, its GTNT child names the ids
    if (grtf) {
        u32 bd = rd32(buf + grtf + 20);
        if (bd != NONE && grtf + bd + 0x40 <= size && !memcmp(buf + grtf + bd, "BNTX", 4)) {
            e->bntx = buf + grtf + bd;
            e->bntx_size = (u32)(size - (grtf + bd));
        }
        u32 ch = rd32(buf + grtf + 8);
        if (ch != NONE && sec_ok(e, grtf + ch) && !memcmp(buf + grtf + ch, "GTNT", 4)) {
            u64 g = grtf + ch;
            u32 gb = rd32(buf + g + 20);
            u64 p = g + gb;
            // BNTX names by index
            u32 cnt = e->bntx ? rd32(e->bntx + 0x24) : 0;
            char (*bn)[ULT_EFF_NAME] = calloc(cnt ? cnt : 1, sizeof *bn);
            for (u32 i = 0; i < cnt; i++) {
                RmImage im;
                (void)im;
                u64 arr = rd64(e->bntx + 0x28);
                if (arr + 8ull * (i + 1) > e->bntx_size) break;
                u64 bo = rd64(e->bntx + arr + 8ull * i);
                if (bo + 0x80 > e->bntx_size) continue;
                u64 name = rd64(e->bntx + bo + 0x60);
                if (name + 2 >= e->bntx_size) continue;
                u32 n = rd16(e->bntx + name);
                if (n >= ULT_EFF_NAME) n = ULT_EFF_NAME - 1;
                if (name + 2 + n <= e->bntx_size) memcpy(bn[i], e->bntx + name + 2, n);
            }
            u32 capt = 0;
            for (int guard = 0; guard < 8192 && p + 0x18 <= size; guard++) {
                u64 id = rd64(buf + p);
                u32 nxt = rd32(buf + p + 8), len = rd32(buf + p + 12);
                if (len == 0 || len > 200 || p + 16 + len > size) break;
                if (e->ntex == capt) e->tex = realloc(e->tex, sizeof *e->tex * (capt = capt ? capt * 2 : 64));
                UltEffTexture *t = &e->tex[e->ntex++];
                memset(t, 0, sizeof *t);
                t->id = id;
                copy_name(t->name, buf + p + 16, len);
                t->index = -1;
                for (u32 i = 0; i < cnt; i++)
                    if (!strcmp(bn[i], t->name)) t->index = (s32)i;
                if (!nxt) break;
                p += nxt;
            }
            free(bn);
        }
    }
    if (g3pr) {
        u32 bd = rd32(buf + g3pr + 20);
        if (bd != NONE && g3pr + bd < size) e->g3pr_sec = (u32)g3pr, e->g3pr = buf + g3pr + bd, e->g3pr_size = (u32)(size - (g3pr + bd));
    }
    return e;
bad:
    snprintf(err, errlen, "malformed package");
    e->buf = NULL;   // not ours yet
    ult_eff_free(e);
    return NULL;
}

static void mesh_free_one(UltEffMesh *m);

bool ult_eff_handle_rigged(const UltEff *e, u32 h)
{
    if (!e || h >= e->nh || e->h[h].model < 0 || !e->h[h].grp_start) return false;
    for (u32 k = 0; k < e->h[h].grp_count; k++) {
        const u32 g = e->h[h].grp_start - 1u + k;
        if (g < e->ngel && e->gel_joint[g][0] && e->gel_set[g] >= 0) return true;
    }
    return false;
}

void ult_eff_free(UltEff *e)
{
    if (!e) return;
    free(e->buf);
    free(e->h);
    free(e->mname);
    free(e->gel_set), free(e->gel_frame), free(e->gel_joint);
    free(e->set);
    free(e->em);
    for (u32 i = 0; i < e->nmesh; i++) mesh_free_one(&e->mesh[i]);
    free(e->mesh);
    free(e->tex);
    free(e);
}

s32 ult_eff_find(const UltEff *e, u64 hash)
{
    for (u32 i = 0; i < e->nh; i++)
        if (e->h[i].hash == hash) return (s32)i;
    return -1;
}

// The samplers (0x20 bytes each from 0x9F0): u64 texture id (all ones: unused), wrap modes, lod terms.
s32 ult_eff_emitter_tex(const UltEff *e, const UltEffEmitter *m, u32 k)
{
    if (k > 2) return -1;
    u64 id = rd64(m->d + 0x9F0 + 0x20 * k);
    if (id == ~0ull) return -1;
    for (u32 i = 0; i < e->ntex; i++)
        if (e->tex[i].id == id) return (s32)i;
    return -1;
}

bool ult_eff_tex_grey_alpha(const UltEff *e, u32 t)
{
    u8 src[4];
    if (t >= e->ntex || e->tex[t].index < 0 || !e->bntx || !ult_bntx_channels(e->bntx, e->bntx_size, (u32)e->tex[t].index, src)) return false;
    return src[0] >= 2 && src[0] <= 5 && src[1] == src[0] && src[2] == src[0] && src[3] >= 2 && src[3] <= 5 && src[3] != src[0];
}

bool ult_eff_tex_decode(const UltEff *e, u32 t, RmImage *out, char *err, size_t errlen)
{
    if (t >= e->ntex || e->tex[t].index < 0 || !e->bntx) {
        snprintf(err, errlen, "no such texture");
        return false;
    }
    return ult_bntx_decode(e->bntx, e->bntx_size, (u32)e->tex[t].index, out, NULL, err, errlen);
}

// ---- the primitive models (G3PR) -----------------------------------------------------------------------------
// claim ult.eff.g3pr-mesh (tier 4, read from ef_end.eff and checked on ef_common): the G3PR section's child G3NT lists one 0x18-byte entry per model
// (u64 id, u32 next, u32 8, an attribute map); the id is the word 0x8C8 of a mesh emitter's record, and the entries are in the order of the models of the
// section's binary data, a Switch BFRES (version 0.9: FRES header, FMDL 0x78 apiece at +0x28 of it, 5 at 0xDC). A model's shapes (FSHP, 0x60 apiece) point to their
// FVTX (attributes _p0 position, _n0 normal, _c0 colour, _u0 uv: 16-byte records name / u16 format / u16 offset / u16 buffer, the buffers' size and stride arrays
// at FVTX +0x30 / +0x38, the vertices at pool + FVTX +0x48) and to a mesh (u16 indices at pool + mesh +0x20, count at +0x2C). The memory pool starts at the
// BFRES' relocation table's second section (position 0x2000 in the files read; found from the _RLT).

static f32 half_f(u16 h)
{
    const u32 s = (u32)(h >> 15) << 31;
    u32 e = (h >> 10) & 31, m = h & 1023, o;
    if (!e) {
        if (!m) o = s;
        else {
            f32 f = (f32)m * (1.0F / 16777216.0F);
            memcpy(&o, &f, 4);
            o |= s;
        }
    } else if (e == 31) o = s | 0x7F800000u | m << 13;
    else o = s | (e + 112) << 23 | m << 13;
    f32 f;
    memcpy(&f, &o, 4);
    return f;
}

static bool in_buf(const u8 *base, size_t size, u64 off, u64 len) { return off <= size && len <= size - off; }

static void mesh_free_one(UltEffMesh *m)
{
    free(m->pos);
    free(m->uv);
    free(m->col);
    free(m->idx);
}

static int s_fmdl_why;   // load_fmdl: which check refused the model (SM_EFF_MESHDBG)
static bool fmdl_fail(int why) { s_fmdl_why = why; return false; }

static bool load_fmdl(const u8 *b, size_t n, u64 f, u64 pool, UltEffMesh *out)
{
    if (!in_buf(b, n, f, 0x78) || memcmp(b + f, "FMDL", 4)) return fmdl_fail(1);
    u64 nm = rd64(b + f + 8);
    if (in_buf(b, n, nm, 2)) {
        u32 l = rd16(b + nm);
        if (l >= ULT_EFF_NAME) l = ULT_EFF_NAME - 1;
        if (in_buf(b, n, nm + 2, l)) memcpy(out->name, b + nm + 2, l), out->name[l] = 0;
    }
    u32 nshp = rd16(b + f + 0x6A);
    u64 shp = rd64(b + f + 0x28);
    if (!nshp || nshp > 16 || !in_buf(b, n, shp, 0x60ull * nshp)) return fmdl_fail(2);
    u32 capv = 0, capi = 0;
    for (u32 si = 0; si < nshp; si++) {
        u64 h = shp + 0x60ull * si;
        u64 vt = rd64(b + h + 0x10), ms = rd64(b + h + 0x18);
        if (memcmp(b + h, "FSHP", 4) || !in_buf(b, n, vt, 0x58) || !in_buf(b, n, ms, 0x38) || memcmp(b + vt, "FVTX", 4)) return fmdl_fail(3);
        u32 nattr = b[vt + 0x4C], vc = rd32(b + vt + 0x50), voff = rd32(b + vt + 0x48);
        u64 at = rd64(b + vt + 8), stp = rd64(b + vt + 0x38);
        if (!nattr || nattr > 16 || vc == 0 || vc > 65536 || !in_buf(b, n, at, 16ull * nattr) || !in_buf(b, n, stp, 4)) return fmdl_fail(4);
        const u32 stride = rd32(b + stp);
        if (!stride || !in_buf(b, n, pool + voff, (u64)stride * vc)) return fmdl_fail(5);
        int op = -1, ou = -1, oc = -1;
        u32 fu = 0, fp = 0, fc = 0;
        for (u32 a = 0; a < nattr; a++) {
            u64 r = at + 16ull * a, nmo = rd64(b + r);
            if (!in_buf(b, n, nmo, 5)) return fmdl_fail(6);
            const char *an = (const char *)b + nmo + 2;
            u32 fmt = rd16(b + r + 8), off = rd16(b + r + 12);
            if (SM_ENV_ONCE("SM_EFF_MESHDBG")) fprintf(stderr, "g3pr  attr %.4s fmt %04x off %u stride %u (%s)\n", an, fmt, off, stride, out->name);
            // the position: 0x1805 three f32, or 0x1505 four halves (claim ult.eff.g3pr-half-pos: 253 emitters' models, the hit sets' impact fans and the
            // direction arrow among them, were "not found" because only f32 positions were read)
            if (!strncmp(an, "_p0", 3) && (fmt == 0x1805 || (fmt == 0x1505 && !SM_ENV_ONCE("SM_EFF_NOHALFPOS")))) op = (int)off, fp = fmt;
            else if (!strncmp(an, "_u0", 3)) ou = (int)off, fu = fmt;
            else if (!strncmp(an, "_c0", 3) && (fmt == 0x0B01 || (fmt == 0x1505 && !SM_ENV_ONCE("SM_EFF_NOHALFCOL")))) oc = (int)off, fc = fmt;
        }
        if (op < 0) return fmdl_fail(7);
        const u32 icnt = rd32(b + ms + 0x2C), ifmt = rd32(b + ms + 0x28), ioff = rd32(b + ms + 0x20);
        const u32 isz = ifmt == 2 ? 4 : ifmt == 1 ? 2 : 1;
        if (icnt == 0 || icnt % 3 || icnt > 100000 || rd32(b + ms + 0x24) != 3 || !in_buf(b, n, pool + ioff, (u64)icnt * isz)) return fmdl_fail(8);
        if (out->nv + vc > capv) {
            capv = out->nv + vc;
            out->pos = realloc(out->pos, sizeof *out->pos * capv);
            out->uv = realloc(out->uv, sizeof *out->uv * capv);
            out->col = realloc(out->col, sizeof *out->col * capv);
        }
        for (u32 i = 0; i < vc; i++) {
            const u8 *v = b + pool + voff + (u64)stride * i;
            f32 *P = out->pos[out->nv + i], *T = out->uv[out->nv + i];
            for (int k = 0; k < 3; k++) {
                if (fp == 0x1505) {
                    P[k] = half_f(rd16(v + op + 2 * k));
                    continue;
                }
                u32 w = rd32(v + op + 4 * k);
                memcpy(&P[k], &w, 4);
            }
            T[0] = T[1] = 0.0F;
            if (ou >= 0) {
                const u8 *q = v + ou;
                if (fu == 0x1201) T[0] = (f32)rd16(q) / 65535.0F, T[1] = (f32)rd16(q + 2) / 65535.0F;
                else if (fu == 0x1202) T[0] = (f32)(s16)rd16(q) / 32767.0F, T[1] = (f32)(s16)rd16(q + 2) / 32767.0F;
                else if (fu == 0x1205) T[0] = half_f(rd16(q)), T[1] = half_f(rd16(q + 2));
                else if (fu == 0x0901) T[0] = (f32)q[0] / 255.0F, T[1] = (f32)q[1] / 255.0F;
                // (PT1230b, claim ult.eff.g3pr-snorm8-uv: 0x0902 is two signed bytes over 127, as 0x1202 is two signed halves over 32767; Kirby's Final Cutter
                // wave (p_kirbyfinalcutter_body1, KIRBY_FCUT body / body_echo) carries its uv so: unread, its uv was 0 everywhere and the blue wave drew nothing)
                else if (fu == 0x0902 && !SM_ENV_ONCE("SM_EFF_NOSNORM8UV")) T[0] = fmaxf((f32)(s8)q[0] / 127.0F, -1.0F), T[1] = fmaxf((f32)(s8)q[1] / 127.0F, -1.0F);
                else if (fu == 0x1705 && !SM_ENV_ONCE("SM_EFF_NOF32UV")) memcpy(&T[0], q, 4), memcpy(&T[1], q + 4, 4);
            }
            // (claim ult.eff.g3pr-wide-formats: the uv as two f32 (0x1705) and the colour as four halves (0x1505), as Samus's entrance models carry them
            // (p_samusentry_glassflare1 / grass1 / body1): unread, the flare's uv was 0 everywhere and its side glows drew as flat slabs)
            for (int k = 0; k < 4; k++) {
                if (oc >= 0 && fc == 0x1505) {
                    const f32 hv = half_f(rd16(v + oc + 2 * k)) * 255.0F + 0.5F;
                    out->col[out->nv + i][k] = (u8)(hv <= 0.0F ? 0 : hv >= 255.0F ? 255 : (u32)hv);
                } else out->col[out->nv + i][k] = oc >= 0 ? v[oc + k] : 255;
            }
        }
        // PB-U-STEVE3 (claim ult.eff.g3pr-black-colour): a shape whose colour channel is black at every vertex carries no colour: the crafting / Monado Arts
        // gauge (p_shulkmonadartsgauge_gauge1, Steve's and Shulk's packages, the only such model of the packages read) is drawn in its emitters' colours in the
        // game (Steve's green fill, the dark slot); multiplied by black it drew black. SM_EFF_BLACKCOL=1: kept black.
        if (oc >= 0 && vc && !SM_ENV_ONCE("SM_EFF_BLACKCOL")) {
            bool black = true;
            for (u32 i = 0; i < vc && black; i++) black = !out->col[out->nv + i][0] && !out->col[out->nv + i][1] && !out->col[out->nv + i][2];
            for (u32 i = 0; i < vc && black; i++) out->col[out->nv + i][0] = out->col[out->nv + i][1] = out->col[out->nv + i][2] = 255;
        }
        if (out->ni + icnt > capi) out->idx = realloc(out->idx, sizeof *out->idx * (capi = out->ni + icnt));
        for (u32 i = 0; i < icnt; i++) {
            const u8 *q = b + pool + ioff + (u64)isz * i;
            u32 ix = ifmt == 2 ? rd32(q) : ifmt == 1 ? rd16(q) : q[0];
            if (ix >= vc) return fmdl_fail(9);
            out->idx[out->ni + i] = out->nv + ix;
        }
        out->nv += vc;
        out->ni += icnt;
    }
    return true;
}

static void load_meshes(UltEff *e)
{
    e->mesh_tried = true;
    if (!e->g3pr || !e->g3pr_sec) return;
    const u8 *b = e->g3pr;
    size_t n = e->g3pr_size;
    if (n < 0x100 || memcmp(b, "FRES", 4)) return;
    u32 nmod = rd16(b + 0xDC);
    u64 arr = rd64(b + 0x28);
    if (!nmod || nmod > 256) return;
    // the id list: the G3NT child of the section
    const u8 *sec = e->buf + e->g3pr_sec;
    u32 ch = rd32(sec + 8);
    if (ch == NONE || !in_buf(e->buf, e->size, (u64)e->g3pr_sec + ch, 0x40) || memcmp(sec + ch, "G3NT", 4)) return;
    const u8 *g = sec + ch;
    u32 gb = rd32(g + 20);
    u32 ids[256], ni = 0;
    for (u64 p = (u64)e->g3pr_sec + ch + gb; ni < 256 && in_buf(e->buf, e->size, p, 0x18); ni++) {
        ids[ni] = rd32(e->buf + p);
        u32 nx = rd32(e->buf + p + 8);
        if (!nx) {
            ni++;
            break;
        }
        p += nx;
    }
    // the memory pool: the second section of the relocation table (the index buffers; the vertex buffers follow at the offsets the FVTXes give)
    u64 pool = 0;
    for (u64 o = 0x100; o + 0x40 < n && o < 0x400000; o += 0x10)   // (the _RLT sits after the header part: 0xC120 in ef_end)
        if (!memcmp(b + o, "_RLT", 4) && rd32(b + o + 4) == o) {
            if (rd32(b + o + 8) >= 2) pool = rd32(b + o + 0x10 + 0x18 + 8);
            break;
        }
    if (!pool) return;
    e->mesh = calloc(nmod, sizeof *e->mesh);
    for (u32 i = 0; i < nmod && i < ni; i++) {
        UltEffMesh *m = &e->mesh[e->nmesh];
        m->id = ids[i];
        if (load_fmdl(b, n, arr + 0x78ull * i, pool, m)) e->nmesh++;
        else {
            if (SM_ENV_ONCE("SM_EFF_MESHDBG")) fprintf(stderr, "g3pr model %u id %08x: not read (check %d)\n", i, ids[i], s_fmdl_why);
            mesh_free_one(m), memset(m, 0, sizeof *m);
        }
    }
    if (SM_ENV_ONCE("SM_EFF_MESHDBG")) fprintf(stderr, "g3pr %u models, %u ids, %u read\n", nmod, ni, e->nmesh);
}

const UltEffMesh *ult_eff_mesh(UltEff *e, u32 id)
{
    if (!e->mesh_tried) load_meshes(e);
    for (u32 i = 0; i < e->nmesh; i++)
        if (e->mesh[i].id == id) return &e->mesh[i];
    return NULL;
}
