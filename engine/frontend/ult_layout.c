// ult_layout.c — see ult_layout.h. Formats as the files have them (little-endian, Switch ui2d v8 / v9); the field
// layouts were read off Ultimate's own layouts (claim ult.layout.format).
#include "ult_layout.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static f32 rdf(const u8 *p)
{
    u32 v = rd32(p);
    f32 f;
    memcpy(&f, &v, 4);
    return f;
}
static void cstr(char *dst, size_t cap, const u8 *src, size_t avail)
{
    size_t n = 0;
    while (n + 1 < cap && n < avail && src[n]) n++;
    memcpy(dst, src, n);
    dst[n] = 0;
}

// ---- SARC ----

const u8 *ul_sarc_find(const u8 *b, u32 n, const char *name, u32 *size)
{
    if (!b || n < 0x20 || memcmp(b, "SARC", 4)) return NULL;
    u32 hl = rd16(b + 4), data = rd32(b + 0x0C);
    if (hl + 12 > n || memcmp(b + hl, "SFAT", 4)) return NULL;
    u32 cnt = rd16(b + hl + 6);
    u32 fnt = hl + 12 + 16 * cnt;
    if (fnt + 8 > n || memcmp(b + fnt, "SFNT", 4)) return NULL;
    const size_t len = strlen(name);
    for (u32 i = 0; i < cnt; i++) {
        const u8 *e = b + hl + 12 + 16 * i;
        u32 attr = rd32(e + 4), s = rd32(e + 8), t = rd32(e + 12);
        if (!(attr & 0x01000000)) continue;
        u32 no = fnt + 8 + (attr & 0xFFFF) * 4;
        if (no + len + 1 > n || memcmp(b + no, name, len) || b[no + len]) continue;
        if (s > t || data + t > n) return NULL;
        *size = t - s;
        return b + data + s;
    }
    return NULL;
}

// ---- BNTX: a texture's index by name (the decode is ult_tex.h's) ----

s32 ul_bntx_find(const u8 *d, u32 n, const char *name)
{
    if (!d || n < 0x30 || memcmp(d, "BNTX", 4)) return -1;
    const u32 cnt = rd32(d + 0x24), arr = rd32(d + 0x28);
    const size_t len = strlen(name);
    for (u32 i = 0; i < cnt && (u64)arr + 8ull * (i + 1) <= n; i++) {
        u32 bo = rd32(d + arr + 8 * i);
        if ((u64)bo + 0x68 > n) continue;
        u32 no = rd32(d + bo + 0x60);
        if ((u64)no + 2 > n) continue;
        u32 l = rd16(d + no);
        if ((u64)no + 2 + l <= n && l == len && !memcmp(d + no + 2, name, len)) return (s32)i;
    }
    return -1;
}

// ---- BFLYT ----

static u8 wrap_of(u8 v)
{
    // nn::ui2d's packed byte: wrap in bits 0-1 (0 clamp, 1 repeat, 2 mirror), the filter above
    switch (v & 3) {
    case 1: return RM_WRAP_REPEAT;
    case 2: return RM_WRAP_MIRROR;
    default: return RM_WRAP_CLAMP;
    }
}

static bool mat_parse(const u8 *m, size_t avail, UlMat *o)
{
    if (avail < 44) return false;
    memset(o, 0, sizeof *o);
    cstr(o->name, sizeof o->name, m, 28);
    u32 fl = rd32(m + 28);
    memcpy(o->black, m + 36, 4), memcpy(o->white, m + 40, 4);
    u32 ntex = fl & 3, nmtx = (fl >> 2) & 3, ntcg = (fl >> 4) & 3, ntev = (fl >> 6) & 7;
    size_t q = 44;
    o->ntex = (u8)ntex, o->nsrt = (u8)nmtx;
    for (u32 i = 0; i < ntex; i++, q += 4) {
        if (q + 4 > avail) return false;
        o->tex[i] = rd16(m + q);
        o->wrap[i][0] = wrap_of(m[q + 2]), o->wrap[i][1] = wrap_of(m[q + 3]);
    }
    for (u32 i = 0; i < 3; i++) o->srt[i] = (UlTexSrt){ { 0, 0 }, 0, { 1, 1 } };
    for (u32 i = 0; i < nmtx; i++, q += 20) {
        if (q + 20 > avail) return false;
        o->srt[i] = (UlTexSrt){ { rdf(m + q), rdf(m + q + 4) }, rdf(m + q + 8), { rdf(m + q + 12), rdf(m + q + 16) } };
    }
    s8 projmap[3] = { -1, -1, -1 };   // the k-th projection's map (the parameters follow in the projections' order)
    u32 nproj = 0;
    for (u32 i = 0; i < ntcg; i++, q += 16) {   // texture coordinate generators (16 bytes from v8): type, source
        if (q + 16 > avail) return false;
        // source 0..2 a UV set; 3 orthogonal, 4 pane-based, 5 perspective projection (read as UV set 0, but the
        // pane-based one's size: proj below)
        if (i < 3) o->texcoord[i] = m[q + 1] <= 2 ? m[q + 1] : 0;
        if (m[q + 1] >= 3 && m[q + 1] <= 5 && nproj < 3) {
            if (i < 3 && m[q + 1] == 4) projmap[nproj] = (s8)i;
            nproj++;
        }
    }
    o->tev_c = UL_TEV_MODULATE, o->tev_a = UL_TEV_MODULATE;
    for (u32 i = 0; i < ntev; i++, q += 4) {
        if (q + 4 > avail) return false;
        if (i == 0) o->tev_c = m[q], o->tev_a = m[q + 1];
    }
    if (fl & (1u << 9)) q += 8;   // alpha compare
    o->blend = UL_BLEND_DEFAULT;
    if (fl & (1u << 10)) {
        if (q + 4 > avail) return false;
        // op (0 off, 1 add), source, destination factors (1 one, 4 source alpha, 5 its inverse)
        const u8 op = m[q], src = m[q + 1], dst = m[q + 2];
        o->blend = op == 0 ? UL_BLEND_OFF : dst == 1 ? UL_BLEND_ADD : (src == 4 && dst == 5) ? UL_BLEND_ALPHA : UL_BLEND_ALPHA;
        q += 4;
    }
    o->indirect = (fl & (1u << 14)) != 0 && ntex >= 2;
    // then: the alpha blend mode (bit 12, 4 bytes), the indirect parameters (bit 14: rotate, scale x y), the projections'
    // parameters (bits 15-16 their count: translate x y, scale x y, flags; 20 bytes each). Materials with the fields
    // above bit 17 (the detailed combiners) are left as UV set 0: their order isn't read.
    if (fl & (1u << 12)) q += 4;
    if (fl & (1u << 14)) q += 12;
    const u32 npar = (fl >> 15) & 3;
    if ((fl >> 18) == 0 && npar == nproj) {
        for (u32 k = 0; k < npar; k++, q += 20) {
            if (q + 20 > avail) return false;
            const s8 i = projmap[k];
            if (i < 0) continue;
            o->proj[i] = true;
            o->proj_t[i][0] = rdf(m + q), o->proj_t[i][1] = rdf(m + q + 4);
            o->proj_s[i][0] = rdf(m + q + 8), o->proj_s[i][1] = rdf(m + q + 12);
            o->proj_flag[i] = m[q + 16];
        }
    }
    return true;
}

void ul_layout_free(UlLayout *l)
{
    free(l->tex);
    free(l->mat);
    free(l->pane);
    free(l->text);
    free(l->win);
    memset(l, 0, sizeof *l);
}

static u8 pane_kind(const u8 *s)
{
    if (!memcmp(s, "pan1", 4)) return UL_PANE_NULL;
    if (!memcmp(s, "pic1", 4)) return UL_PANE_PIC;
    if (!memcmp(s, "bnd1", 4)) return UL_PANE_BOUNDS;
    if (!memcmp(s, "txt1", 4)) return UL_PANE_TEXT;
    if (!memcmp(s, "wnd1", 4)) return UL_PANE_WINDOW;
    if (!memcmp(s, "prt1", 4)) return UL_PANE_PARTS;
    if (!memcmp(s, "scr1", 4) || !memcmp(s, "ali1", 4)) return UL_PANE_OTHER;
    return 0xFF;
}

// A text pane's box (s: the txt1 section, sz its size; nn::ui2d ResTextBox after the pane's 0x4C bytes): the string's
// length, the material, the font, the text's place and alignment, flags (bit 0 the shadow), the italic ratio, the string's
// offset, the two vertex colours, the font size, the character and line spaces, the message label's offset, the shadow's
// offset, scale, colours and italic ratio. The offsets count from the section's start.
static void text_parse(const u8 *s, u32 sz, UlText *t)
{
    memset(t, 0, sizeof *t);
    const u8 *d = s + 8 + 0x4C;
    const u32 nbytes = rd16(d + 2);
    t->mat = rd16(d + 4);
    t->pos = d[8], t->align = d[9], t->shadow = (d[10] & 1) != 0;
    const u32 so = rd32(d + 16), io = rd32(d + 44);
    memcpy(t->top, d + 20, 4), memcpy(t->bottom, d + 24, 4);
    t->font[0] = rdf(d + 28), t->font[1] = rdf(d + 32);
    t->cspace = rdf(d + 36), t->lspace = rdf(d + 40);
    t->shadow_off[0] = rdf(d + 48), t->shadow_off[1] = rdf(d + 52);
    memcpy(t->shadow_col[0], d + 64, 4), memcpy(t->shadow_col[1], d + 68, 4);
    u32 k = 0;
    for (u32 i = 0; so && so + 2 * i + 2 <= sz && 2 * i + 2 <= nbytes && k + 1 < sizeof t->str; i++) {
        const u32 c = rd16(s + so + 2 * i);
        if (!c) break;
        t->str[k++] = c < 0x80 ? (char)c : '?';
    }
    t->str[k] = 0;
    if (io && io < sz) cstr(t->id, sizeof t->id, s + io, sz - io);
}

// A window pane (s: the wnd1 section; nn::ui2d ResWindow after the pane's 0x4C bytes): the inflation, the frame sizes, the
// frame count and flags (bit 1 the content's vertex colours on everything, bits 2-3 the kind, bit 4 no content), the offsets
// of the content (vertex colours, material, UV sets) and of the frames' table (each: material, flip).
static void window_parse(const u8 *s, u32 sz, UlWindow *w, UlPane *p)
{
    memset(w, 0, sizeof *w);
    const u8 *d = s + 8 + 0x4C;
    for (int k = 0; k < 4; k++) w->inflate[k] = (s16)rd16(d + 2 * k), w->frame[k] = rd16(d + 8 + 2 * k);
    w->nframe = d[16] > 8 ? 8 : d[16];
    const u8 fl = d[17];
    w->vc_all = (fl & 2) != 0, w->kind = (u8)((fl >> 2) & 3), w->no_content = (fl & 0x10) != 0;
    if (w->kind > UL_WND_HORIZONTAL_NO_CONTENT) w->kind = UL_WND_AROUND;
    const u32 co = rd32(d + 20), fo = rd32(d + 24);
    for (int k = 0; k < 8; k++) w->fmat[k] = -1;
    static const f32 kUv[4][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
    memcpy(p->uv[0], kUv, sizeof kUv);
    if (co && co + 20 <= sz) {
        memcpy(p->vc, s + co, 16);
        p->mat = rd16(s + co + 16);
        u32 nuv = s[co + 18];
        if (nuv > 3) nuv = 3;
        if (co + 20 + 32 * nuv > sz) nuv = 0;
        p->nuv = (u8)nuv;
        for (u32 k = 0; k < nuv; k++)
            for (u32 c = 0; c < 4; c++) p->uv[k][c][0] = rdf(s + co + 20 + 32 * k + 8 * c), p->uv[k][c][1] = rdf(s + co + 24 + 32 * k + 8 * c);
    }
    for (u32 k = 0; k < w->nframe && fo && fo + 4 * k + 4 <= sz; k++) {
        const u32 o = rd32(s + fo + 4 * k);
        if (!o || o + 4 > sz) continue;
        w->fmat[k] = rd16(s + o), w->flip[k] = s[o + 2];
    }
}

bool ul_layout_parse(const u8 *b, u32 n, UlLayout *l)
{
    memset(l, 0, sizeof *l);
    if (!b || n < 0x14 || memcmp(b, "FLYT", 4) || rd32(b + 8) < 0x08000000u) return false;
    u32 o = rd16(b + 6), nsec = rd16(b + 0x10);
    s32 stack[64], depth = 0, last = -1;
    stack[0] = -1;
    u32 cap = 0;
    bool ok = true;
    for (u32 si = 0; si < nsec && o + 8 <= n && ok; si++) {
        const u8 *s = b + o;
        u32 sz = rd32(s + 4);
        if (sz < 8 || o + sz > n) break;
        u8 kind = pane_kind(s);
        if (!memcmp(s, "lyt1", 4) && sz >= 20) {
            l->w = rdf(s + 12), l->h = rdf(s + 16);
        } else if (!memcmp(s, "txl1", 4) && sz >= 12) {
            u32 cnt = rd16(s + 8);
            free(l->tex);
            l->tex = calloc(cnt ? cnt : 1, sizeof *l->tex);
            if (!l->tex) return false;
            for (u32 i = 0; i < cnt && 12 + 4 * i + 4 <= sz; i++) {
                u32 so = 12 + rd32(s + 12 + 4 * i);
                if (so < sz) cstr(l->tex[i], sizeof l->tex[i], s + so, sz - so);
            }
            l->ntex = cnt;
        } else if (!memcmp(s, "mat1", 4) && sz >= 12) {
            u32 cnt = rd16(s + 8);
            free(l->mat);
            l->mat = calloc(cnt ? cnt : 1, sizeof *l->mat);
            if (!l->mat) return false;
            for (u32 i = 0; i < cnt && ok; i++) {
                if (12 + 4 * (i + 1) > sz) { ok = false; break; }
                u32 mo = rd32(s + 12 + 4 * i), me = i + 1 < cnt && 12 + 4 * (i + 2) <= sz ? rd32(s + 12 + 4 * (i + 1)) : sz;
                if (mo >= sz || me > sz || me < mo || !mat_parse(s + mo, me - mo, &l->mat[i])) ok = false;
            }
            l->nmat = cnt;
        } else if (kind != 0xFF) {
            if (sz < 8 + 0x4C) { ok = false; break; }
            if (l->npane == cap) {
                cap = cap ? cap * 2 : 64;
                UlPane *np = realloc(l->pane, cap * sizeof *np);
                if (!np) { ok = false; break; }
                l->pane = np;
            }
            UlPane *p = &l->pane[l->npane];
            memset(p, 0, sizeof *p);
            const u8 *d = s + 8;
            p->kind = kind;
            p->flags = d[0], p->origin = d[1], p->alpha = d[2];
            cstr(p->name, sizeof p->name, d + 4, 24);
            for (int k = 0; k < 3; k++) p->t[k] = rdf(d + 0x24 + 4 * k), p->r[k] = rdf(d + 0x30 + 4 * k);
            p->s[0] = rdf(d + 0x3C), p->s[1] = rdf(d + 0x40);
            p->size[0] = rdf(d + 0x44), p->size[1] = rdf(d + 0x48);
            p->parent = stack[depth];
            p->mat = -1;
            memset(p->vc, 255, sizeof p->vc);
            if (kind == UL_PANE_PIC && sz >= 8 + 0x60) {
                memcpy(p->vc, d + 0x4C, 16);
                p->mat = rd16(d + 0x5C);
                u32 nuv = d[0x5E];
                if (nuv > 3) nuv = 3;
                if (8 + 0x60 + 32 * nuv > sz) nuv = 0;
                p->nuv = (u8)nuv;
                for (u32 k = 0; k < nuv; k++)
                    for (u32 c = 0; c < 4; c++) p->uv[k][c][0] = rdf(d + 0x60 + 32 * k + 8 * c), p->uv[k][c][1] = rdf(d + 0x64 + 32 * k + 8 * c);
                if (!nuv) {   // (the unit square)
                    static const f32 kUv[4][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
                    memcpy(p->uv[0], kUv, sizeof kUv);
                }
            }
            p->ext = -1;
            if (kind == UL_PANE_TEXT && sz >= 8 + 0x4C + 0x50) {
                UlText *nt = realloc(l->text, (l->ntext + 1) * sizeof *nt);
                if (!nt) { ok = false; break; }
                l->text = nt;
                text_parse(s, sz, &l->text[l->ntext]);
                p->ext = (s32)l->ntext++;
            } else if (kind == UL_PANE_WINDOW && sz >= 8 + 0x4C + 28) {
                UlWindow *nw = realloc(l->win, (l->nwin + 1) * sizeof *nw);
                if (!nw) { ok = false; break; }
                l->win = nw;
                window_parse(s, sz, &l->win[l->nwin], p);
                p->ext = (s32)l->nwin++;
            }
            last = (s32)l->npane++;
        } else if (!memcmp(s, "pas1", 4)) {
            if (depth + 1 < 64) stack[++depth] = last;
        } else if (!memcmp(s, "pae1", 4)) {
            if (depth > 0) depth--;
        }
        o += sz;
    }
    for (u32 i = 0; ok && i < l->npane; i++) {
        UlPane *p = &l->pane[i];
        if (p->mat >= (s32)l->nmat) p->mat = -1;
    }
    for (u32 i = 0; ok && i < l->ntext; i++)
        if (l->text[i].mat >= (s32)l->nmat) l->text[i].mat = -1;
    for (u32 i = 0; ok && i < l->nwin; i++)
        for (int k = 0; k < 8; k++)
            if (l->win[i].fmat[k] >= (s32)l->nmat) l->win[i].fmat[k] = -1;
    for (u32 i = 0; ok && i < l->nmat; i++)
        for (u32 k = 0; k < l->mat[i].ntex; k++)
            if (l->mat[i].tex[k] >= l->ntex) l->mat[i].ntex = (u8)k;   // (a broken reference: the maps before it)
    if (!ok || !l->npane) {
        ul_layout_free(l);
        return false;
    }
    return true;
}

s32 ul_find_pane(const UlLayout *l, const char *name)
{
    for (u32 i = 0; i < l->npane; i++)
        if (!strcmp(l->pane[i].name, name)) return (s32)i;
    return -1;
}

s32 ul_find_mat(const UlLayout *l, const char *name)
{
    for (u32 i = 0; i < l->nmat; i++)
        if (!strcmp(l->mat[i].name, name)) return (s32)i;
    return -1;
}

// ---- BFLAN ----

void ul_anim_free(UlAnim *a)
{
    free(a->tex);
    free(a->tr);
    free(a->key);
    memset(a, 0, sizeof *a);
}

static s32 tag_of(const u8 *m, bool *mat)
{
    static const struct { char m[5]; s32 tag; bool mat; } kTags[] = {
        { "FLPA", UL_TAG_PANE_SRT, false },  { "FLVI", UL_TAG_VIS, false },     { "FLVC", UL_TAG_VTX_COLOR, false },
        { "FLMC", UL_TAG_MAT_COLOR, true },  { "FLTS", UL_TAG_TEX_SRT, true },  { "FLTP", UL_TAG_TEX_PATTERN, true },
    };
    for (u32 i = 0; i < sizeof kTags / sizeof kTags[0]; i++)
        if (!memcmp(m, kTags[i].m, 4)) {
            *mat = kTags[i].mat;
            return kTags[i].tag;
        }
    return -1;
}

static bool push_track(UlAnim *a, u32 *cap_tr, const UlTrack *t)
{
    if (a->ntr == *cap_tr) {
        *cap_tr = *cap_tr ? *cap_tr * 2 : 32;
        UlTrack *n = realloc(a->tr, *cap_tr * sizeof *n);
        if (!n) return false;
        a->tr = n;
    }
    a->tr[a->ntr++] = *t;
    return true;
}

static bool push_keys(UlAnim *a, u32 *cap_key, u32 nk)
{
    while (a->nkey + nk > *cap_key) {
        *cap_key = *cap_key ? *cap_key * 2 : 256;
        UlKey *n = realloc(a->key, *cap_key * sizeof *n);
        if (!n) return false;
        a->key = n;
    }
    return true;
}

bool ul_anim_parse(const u8 *b, u32 n, const UlLayout *l, UlAnim *a)
{
    memset(a, 0, sizeof *a);
    if (!b || n < 0x14 || memcmp(b, "FLAN", 4)) return false;
    u32 o = rd16(b + 6), nsec = rd16(b + 0x10);
    u32 cap_tr = 0, cap_key = 0;
    bool found = false;
    for (u32 si = 0; si < nsec && o + 8 <= n; si++) {
        const u8 *s = b + o;
        u32 sz = rd32(s + 4);
        if (sz < 8 || o + sz > n) break;
        if (!memcmp(s, "pai1", 4) && sz >= 0x14) {
            found = true;
            a->frames = rd16(s + 8);
            a->loop = s[0x0A] != 0;
            u32 ntex = rd16(s + 0x0C), ncont = rd16(s + 0x0E), co = rd32(s + 0x10);
            a->tex = calloc(ntex ? ntex : 1, sizeof *a->tex);
            if (!a->tex) goto fail;
            for (u32 i = 0; i < ntex && 0x14 + 4 * (i + 1) <= sz; i++) {
                u32 so = 0x14 + rd32(s + 0x14 + 4 * i);
                if (so < sz) cstr(a->tex[i], sizeof a->tex[i], s + so, sz - so);
            }
            a->ntex = ntex;
            for (u32 ci = 0; ci < ncont && co + 4 * (ci + 1) <= sz; ci++) {
                u32 c = rd32(s + co + 4 * ci);
                if (c + 32 > sz) continue;
                const u8 *cp = s + c;
                char name[29];
                cstr(name, sizeof name, cp, 28);
                u32 ntag = cp[28];
                for (u32 ti = 0; ti < ntag && c + 32 + 4 * (ti + 1) <= sz; ti++) {
                    u32 tg = c + rd32(cp + 32 + 4 * ti);
                    if (tg + 8 > sz) continue;
                    bool is_mat = false;
                    s32 tag = tag_of(s + tg, &is_mat);
                    u32 ne = s[tg + 4];
                    if (tag < 0) continue;
                    s32 target = is_mat ? ul_find_mat(l, name) : ul_find_pane(l, name);
                    if (target < 0) {
                        a->unbound++;
                        continue;
                    }
                    for (u32 ei = 0; ei < ne && tg + 8 + 4 * (ei + 1) <= sz; ei++) {
                        u32 en = tg + rd32(s + tg + 8 + 4 * ei);
                        if (en + 12 > sz) continue;
                        u32 idx = s[en], what = s[en + 1], dt = s[en + 2], nk = rd16(s + en + 4), ko = en + rd32(s + en + 8);
                        // key sizes: Hermite (2) frame, value, slope; step (1) frame, u16 value; constant (0) frame, value
                        u32 ksz = dt == 2 ? 12 : 8;
                        if (!nk || ko + ksz * nk > sz || dt > 2) continue;
                        if (!push_keys(a, &cap_key, nk)) goto fail;
                        UlTrack t = { target, (u8)tag, (u8)idx, (u8)what, dt != 2, a->nkey, nk };
                        for (u32 k = 0; k < nk; k++) {
                            const u8 *kp = s + ko + ksz * k;
                            UlKey *key = &a->key[a->nkey + k];
                            key->frame = rdf(kp);
                            key->value = dt == 2 ? rdf(kp + 4) : dt == 1 ? (f32)rd16(kp + 4) : rdf(kp + 4);
                            key->slope = dt == 2 ? rdf(kp + 8) : 0.0F;
                        }
                        a->nkey += nk;
                        if (!push_track(a, &cap_tr, &t)) goto fail;
                    }
                }
            }
        }
        o += sz;
    }
    if (found) return true;
fail:
    ul_anim_free(a);
    return false;
}

f32 ul_curve_at(const UlKey *k, u32 n, bool step, f32 f)
{
    if (!n) return 0.0F;
    if (f <= k[0].frame) return k[0].value;
    if (f >= k[n - 1].frame) return k[n - 1].value;
    // the last key at or before f (keys at one frame: the later one), then the segment to the next
    u32 i = 0;
    while (i + 1 < n && k[i + 1].frame <= f) i++;
    if (step || i + 1 >= n) return k[i].value;
    const UlKey *a = &k[i], *b = &k[i + 1];
    f32 d = b->frame - a->frame;
    if (d <= 0.0F) return b->value;
    f32 t = (f - a->frame) / d, t2 = t * t, t3 = t2 * t;
    return a->value * (2 * t3 - 3 * t2 + 1) + b->value * (-2 * t3 + 3 * t2) + (a->slope * (t3 - 2 * t2 + t) + b->slope * (t3 - t2)) * d;
}

// ---- state ----

bool ul_state_init(const UlLayout *l, UlState *s)
{
    s->pane = calloc(l->npane ? l->npane : 1, sizeof *s->pane);
    s->mat = calloc(l->nmat ? l->nmat : 1, sizeof *s->mat);
    if (!s->pane || !s->mat) {
        ul_state_free(s);
        return false;
    }
    ul_state_reset(l, s);
    return true;
}

void ul_state_free(UlState *s)
{
    free(s->pane);
    free(s->mat);
    memset(s, 0, sizeof *s);
}

void ul_state_reset(const UlLayout *l, UlState *s)
{
    for (u32 i = 0; i < l->npane; i++) {
        const UlPane *p = &l->pane[i];
        UlPaneState *q = &s->pane[i];
        memcpy(q->t, p->t, sizeof q->t), memcpy(q->r, p->r, sizeof q->r);
        memcpy(q->s, p->s, sizeof q->s), memcpy(q->size, p->size, sizeof q->size);
        for (int c = 0; c < 4; c++)
            for (int k = 0; k < 4; k++) q->vc[c][k] = p->vc[c][k];
        q->alpha = p->alpha;
        q->visible = (p->flags & UL_PANEF_VISIBLE) != 0;
    }
    for (u32 i = 0; i < l->nmat; i++) {
        const UlMat *m = &l->mat[i];
        UlMatState *q = &s->mat[i];
        for (int k = 0; k < 4; k++) q->black[k] = m->black[k], q->white[k] = m->white[k];
        memcpy(q->srt, m->srt, sizeof q->srt);
        for (int k = 0; k < 3; k++) q->pattern[k] = -1, q->pattern_of[k] = NULL;
    }
}

void ul_anim_apply(const UlAnim *a, f32 frame, UlState *s)
{
    if (!a) return;
    const f32 len = (f32)a->frames;
    if (a->loop && len > 0.0F) {
        frame = fmodf(frame, len);
        if (frame < 0.0F) frame += len;
    } else {
        if (frame < 0.0F) frame = 0.0F;
        if (frame > len) frame = len;
    }
    for (u32 i = 0; i < a->ntr; i++) {
        const UlTrack *t = &a->tr[i];
        const f32 v = ul_curve_at(a->key + t->key, t->nkey, t->step, frame);
        switch (t->tag) {
        case UL_TAG_PANE_SRT: {
            UlPaneState *p = &s->pane[t->target];
            if (t->what < 3) p->t[t->what] = v;
            else if (t->what < 6) p->r[t->what - 3] = v;
            else if (t->what < 8) p->s[t->what - 6] = v;
            else if (t->what < 10) p->size[t->what - 8] = v;
            break;
        }
        case UL_TAG_VIS: s->pane[t->target].visible = v != 0.0F; break;
        case UL_TAG_VTX_COLOR: {
            UlPaneState *p = &s->pane[t->target];
            if (t->what < 16) p->vc[t->what / 4][t->what % 4] = v;
            else if (t->what == 16) p->alpha = v;
            break;
        }
        case UL_TAG_MAT_COLOR: {
            UlMatState *m = &s->mat[t->target];
            if (t->what < 4) m->black[t->what] = v;
            else if (t->what < 8) m->white[t->what - 4] = v;
            break;
        }
        case UL_TAG_TEX_SRT: {
            if (t->index >= 3) break;
            UlTexSrt *q = &s->mat[t->target].srt[t->index];
            if (t->what < 2) q->t[t->what] = v;
            else if (t->what == 2) q->rot = v;
            else if (t->what < 5) q->s[t->what - 3] = v;
            break;
        }
        case UL_TAG_TEX_PATTERN: {
            if (t->index >= 3 || t->what != 0) break;
            s32 k = (s32)v;
            if (k >= 0 && (u32)k < a->ntex) s->mat[t->target].pattern[t->index] = k, s->mat[t->target].pattern_of[t->index] = a;
            break;
        }
        }
    }
}

// ---- geometry ----

static void mat_identity(Mat43 *m)
{
    memset(m, 0, sizeof *m);
    m->m[0][0] = m->m[1][1] = m->m[2][2] = 1.0F;
}

// The pane's rectangle relative to its translate point, from its origin: x0, y0 (y up) with the size w, h.
static void rect_origin(u8 origin, f32 w, f32 h, f32 *x0, f32 *y0)
{
    const u32 ox = origin & 3, oy = (origin >> 2) & 3;
    *x0 = ox == 1 ? 0.0F : ox == 2 ? -w : -0.5F * w;
    *y0 = oy == 1 ? -h : oy == 2 ? 0.0F : -0.5F * h;
}

void ul_world(const UlLayout *l, const UlState *s, Mat43 *world, f32 *alpha, bool *visible)
{
    const f32 deg = 3.14159265F / 180.0F;
    for (u32 i = 0; i < l->npane; i++) {
        const UlPane *p = &l->pane[i];
        const UlPaneState *q = &s->pane[i];
        // local = scale, rotate X, Y, Z, translate (row vectors: p S Rx Ry Rz T)
        f32 cx = cosf(q->r[0] * deg), sx = sinf(q->r[0] * deg), cy = cosf(q->r[1] * deg), sy = sinf(q->r[1] * deg);
        f32 cz = cosf(q->r[2] * deg), sz = sinf(q->r[2] * deg);
        // R = Rx Ry Rz (rows)
        f32 r[3][3] = {
            { cy * cz, cy * sz, -sy },
            { sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy },
            { cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy },
        };
        Mat43 loc;
        mat_identity(&loc);
        for (int k = 0; k < 3; k++) loc.m[0][k] = r[0][k] * q->s[0], loc.m[1][k] = r[1][k] * q->s[1], loc.m[2][k] = r[2][k];
        f32 tx = q->t[0], ty = q->t[1];
        if (p->parent >= 0) {   // the parent's point the translate is measured from (its origin's bits 4-7)
            const UlPaneState *pq = &s->pane[p->parent];
            const u32 px = (p->origin >> 4) & 3, py = (p->origin >> 6) & 3;
            tx += px == 1 ? -0.5F * pq->size[0] : px == 2 ? 0.5F * pq->size[0] : 0.0F;
            ty += py == 1 ? 0.5F * pq->size[1] : py == 2 ? -0.5F * pq->size[1] : 0.0F;
        }
        loc.m[3][0] = tx, loc.m[3][1] = ty, loc.m[3][2] = q->t[2];
        f32 a = q->alpha / 255.0F;
        bool vis = q->visible;
        if (p->parent >= 0 && (u32)p->parent < i) {
            mat43_mul(&world[i], &world[p->parent], &loc);
            // nn::ui2d's influenced alpha: the nearest ancestor that passes its alpha on gives its whole one (the panes
            // between pass on what they were given, not their own)
            for (s32 k = p->parent; k >= 0; k = l->pane[k].parent)
                if (l->pane[k].flags & UL_PANEF_PASS_ALPHA) {
                    a *= alpha[k];
                    break;
                }
            vis = vis && visible[p->parent];
        } else {
            world[i] = loc;
        }
        alpha[i] = a;
        visible[i] = vis;
    }
}

void ul_pic_matrix(const UlLayout *l, const UlState *s, s32 pane, const Mat43 *world, Mat43 *out)
{
    const UlPaneState *q = &s->pane[pane];
    f32 x0, y0;
    rect_origin(l->pane[pane].origin, q->size[0], q->size[1], &x0, &y0);
    // the unit quad (0..1, y up) -> the rectangle, then the world
    Mat43 r;
    mat_identity(&r);
    r.m[0][0] = q->size[0], r.m[1][1] = q->size[1];
    r.m[3][0] = x0, r.m[3][1] = y0;
    mat43_mul(out, &world[pane], &r);
}

void ul_part_matrix(const UlLayout *l, const UlModel *m, const UlState *s, u32 part, const Mat43 *world, Mat43 *out)
{
    const s32 pane = m->pic_pane[part];
    if (l->pane[pane].kind != UL_PANE_WINDOW) {
        ul_pic_matrix(l, s, pane, world, out);
        return;
    }
    const UlPaneState *q = &s->pane[pane];
    f32 x0, y0, r[4];
    rect_origin(l->pane[pane].origin, q->size[0], q->size[1], &x0, &y0);
    if (!ul_window_piece(l, pane, m->part_piece[part], q->size[0], q->size[1], r)) r[0] = r[1] = r[2] = r[3] = 0.0F;
    // the piece's rectangle (from the pane's top-left, down) -> y up from the pane's bottom-left corner
    Mat43 t;
    mat_identity(&t);
    t.m[0][0] = r[2], t.m[1][1] = r[3];
    t.m[3][0] = x0 + r[0], t.m[3][1] = y0 + q->size[1] - r[1] - r[3];
    mat43_mul(out, &world[pane], &t);
}

void ul_pane_rect(const UlLayout *l, const UlState *s, s32 pane, const Mat43 *world, f32 out[4])
{
    Mat43 m;
    ul_pic_matrix(l, s, pane, world, &m);
    out[0] = out[1] = 1e30F, out[2] = out[3] = -1e30F;
    for (int c = 0; c < 4; c++) {
        Vec3 v = mat43_apply(&m, (Vec3){ (f32)(c & 1), (f32)(c >> 1), 0.0F });
        if (v.x < out[0]) out[0] = v.x;
        if (v.y < out[1]) out[1] = v.y;
        if (v.x > out[2]) out[2] = v.x;
        if (v.y > out[3]) out[3] = v.y;
    }
}

s32 ul_clip_of(const UlLayout *l, s32 pane)
{
    for (s32 k = l->pane[pane].parent; k >= 0; k = l->pane[k].parent)
        if (l->pane[k].clip) return k;
    return -1;
}

void ul_texsrt_mtx(const UlTexSrt *t, f32 out[6])
{
    const f32 a = t->rot * (3.14159265F / 180.0F), c = cosf(a), s = sinf(a);
    // nn::ui2d: about the centre (0.5, 0.5): scale, rotate, then the translate
    const f32 a0 = c * t->s[0], a1 = -s * t->s[1], b0 = s * t->s[0], b1 = c * t->s[1];
    out[0] = a0, out[1] = a1, out[2] = t->t[0] + 0.5F - a0 * 0.5F - a1 * 0.5F;
    out[3] = b0, out[4] = b1, out[5] = t->t[1] + 0.5F - b0 * 0.5F - b1 * 0.5F;
}

// ---- the render model ----

void ul_model_free(UlModel *m)
{
    rm_free(&m->rm);
    free(m->pic_pane);
    free(m->part_mat);
    free(m->part_piece);
    free(m->part_of);
    free(m->texname);
    free(m->texsize);
    memset(m, 0, sizeof *m);
}

s32 ul_model_tex(const UlModel *m, const char *name)
{
    for (u32 i = 0; i < m->ntexname; i++)
        if (!strcmp(m->texname[i], name)) return (s32)i;
    return -1;
}

typedef struct TexAdd { UlModel *m; UlTexDecode decode; void *user; u32 cap; } TexAdd;

static s32 tex_add(TexAdd *c, const char *name, bool dedupe)
{
    UlModel *m = c->m;
    s32 have = dedupe ? ul_model_tex(m, name) : -1;
    if (have >= 0) return have;
    if (m->ntexname == c->cap) {
        c->cap = c->cap ? c->cap * 2 : 32;
        char (*n)[64] = realloc(m->texname, c->cap * sizeof *n);
        if (!n) return -1;
        m->texname = n;
        u16 (*z)[2] = realloc(m->texsize, c->cap * sizeof *z);
        if (!z) return -1;
        m->texsize = z;
    }
    RmImage im;
    memset(&im, 0, sizeof im);
    const bool ok = c->decode(c->user, name, &im) && im.rgba && im.w && im.h;
    // every name gets a model texture (one white texel when it can't be decoded), so model index = name index
    u8 *px = ok ? im.rgba : malloc(4);
    if (!px) return -1;
    if (!ok) px[0] = px[1] = px[2] = px[3] = 255, m->missing++;
    const u32 key = rm_hash(2166136261u, name, strlen(name));
    s32 k = rm_add_texture(&m->rm, key ^ m->ntexname, ok ? im.w : 1, ok ? im.h : 1, px);
    if (k != (s32)m->ntexname) return -1;
    snprintf(m->texname[m->ntexname], sizeof m->texname[0], "%s", name);
    m->texsize[m->ntexname][0] = ok ? im.w : 1, m->texsize[m->ntexname][1] = ok ? im.h : 1;
    m->ntexname++;
    return ok ? k : -1;
}

static void stage_set(RmStage *st, u8 a, u8 b, u8 c, u8 d, u8 aa, u8 ab, u8 ac, u8 ad, s8 map)
{
    memset(st, 0, sizeof *st);
    st->cin[0] = a, st->cin[1] = b, st->cin[2] = c, st->cin[3] = d;
    st->ain[0] = aa, st->ain[1] = ab, st->ain[2] = ac, st->ain[3] = ad;
    st->cop = st->aop = RM_OP_ADD;
    st->cclamp = st->aclamp = 1;
    st->map = map;
}

// One part: a unit quad (its corners' UV sets `uv` (TL TR BL BR) and vertex colours `vc`) drawn with material `mat` (-1 none),
// for pane `pane` (a window's piece `piece`).
static bool part_add(UlModel *m, const UlLayout *l, s32 pane, s32 mat, const f32 (*uv)[4][2], u8 nuv, const u8 (*vc)[4], u8 piece)
{
    const u32 part = rm_part_begin(&m->rm);
    const UlMat *mt = mat >= 0 ? &l->mat[mat] : NULL;
    RmVertex *v = rm_push_verts(&m->rm, 6);
    if (!v) return false;
    // the unit quad (y up: TL at (0, 1)), two triangles TL BL TR, TR BL BR
    static const u8 kCorner[6] = { 0, 2, 1, 1, 2, 3 };
    for (u32 k = 0; k < 6; k++) {
        const u32 c = kCorner[k];
        RmVertex *x = &v[k];
        memset(x, 0, sizeof *x);
        x->pos[0] = (f32)(c & 1), x->pos[1] = (c & 2) ? 0.0F : 1.0F;
        memcpy(x->uv0, uv[0][c], sizeof x->uv0);
        memcpy(x->uv1, uv[nuv > 1 ? 1 : 0][c], sizeof x->uv1);
        memcpy(x->uv2, uv[nuv > 2 ? 2 : 0][c], sizeof x->uv2);
        memcpy(x->color, vc[c], 4);
        x->bone = (u16)part;
    }
    RmDraw *d = rm_push_draw(&m->rm);
    if (!d) return false;
    memset(d, 0, sizeof *d);
    d->first = m->rm.nv - 6, d->count = 6;
    for (u32 k = 0; k < RM_MAPS; k++) {
        d->tex[k] = -1;
        d->texmtx[k][0] = d->texmtx[k][4] = 1.0F;
        d->wrap[k][0] = d->wrap[k][1] = RM_WRAP_CLAMP;
    }
    d->flags = RM_STAGED | RM_BLEND;
    d->layer = 1;
    d->chan = RM_CHAN_VTX;
    d->blend_src = RM_BF_SRC_ALPHA, d->blend_dst = RM_BF_INV_SRC_ALPHA;
    const u32 nmap = mt ? (u32)mt->ntex - (mt->indirect ? 1u : 0u) : 0u;
    for (u32 k = 0; k < nmap && k < 2; k++) {
        d->tex[k] = (s32)mt->tex[k];
        d->wrap[k][0] = mt->wrap[k][0], d->wrap[k][1] = mt->wrap[k][1];
        d->texgen[k] = mt->texcoord[k] == 1 ? RM_TG_UV1 : mt->texcoord[k] == 2 ? RM_TG_UV2 : RM_TG_UV0;
        if (k < mt->nsrt) ul_texsrt_mtx(&mt->srt[k], d->texmtx[k]);
        if (piece) d->wrap[k][0] = d->wrap[k][1] = RM_WRAP_CLAMP;   // (a window's frame: its UVs run past the texture to stretch its edge)
    }
    if (mt && mt->blend == UL_BLEND_ADD) d->blend_dst = RM_BF_ONE;
    // the program (ult_layout.h UL_STAGE_*)
    d->nstages = UL_STAGES;
    const u8 S = RM_IN_STAGEC;
    if (nmap >= 1) stage_set(&d->stage[0], RM_IN_ZERO, RM_IN_TEXC, RM_IN_ONE, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXC, RM_IN_ONE, RM_IN_ZERO, 0);
    else stage_set(&d->stage[0], RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE, -1);
    // the second map: d op ((1 - c) a + c b) per the combine mode
    u8 c4[4] = { RM_IN_ZERO, (u8)(S + 0), RM_IN_ONE, RM_IN_ZERO }, a4[4] = { RM_IN_ZERO, (u8)(S + 0), RM_IN_ONE, RM_IN_ZERO };
    s8 map1 = -1;
    if (nmap >= 2) {
        map1 = 1;
        const u8 modes[2] = { mt->tev_c, mt->tev_a };
        u8 *io[2] = { c4, a4 };
        for (int g = 0; g < 2; g++) {
            u8 *x = io[g];
            switch (modes[g]) {
            case UL_TEV_REPLACE: x[0] = RM_IN_ZERO, x[1] = RM_IN_TEXC, x[2] = RM_IN_ONE, x[3] = RM_IN_ZERO; break;
            case UL_TEV_ADD: x[0] = RM_IN_ZERO, x[1] = RM_IN_TEXC, x[2] = RM_IN_ONE, x[3] = (u8)(S + 0); break;
            case UL_TEV_MODULATE: x[0] = RM_IN_ZERO, x[1] = (u8)(S + 0), x[2] = RM_IN_TEXC, x[3] = RM_IN_ZERO; break;
            default: break;   // (the indirect modes: the first map as it is; other modes approximated alike)
            }
        }
    }
    stage_set(&d->stage[1], c4[0], c4[1], c4[2], c4[3], a4[0], a4[1], a4[2], a4[3], map1);
    // black x (1 - X), + white x X
    stage_set(&d->stage[UL_STAGE_BLACK], RM_IN_KC, RM_IN_ZERO, (u8)(S + 1), RM_IN_ZERO, RM_IN_KC, RM_IN_ZERO, (u8)(S + 1), RM_IN_ZERO, -1);
    stage_set(&d->stage[UL_STAGE_WHITE], RM_IN_ZERO, RM_IN_KC, (u8)(S + 1), (u8)(S + UL_STAGE_BLACK), RM_IN_ZERO, RM_IN_KC, (u8)(S + 1),
              (u8)(S + UL_STAGE_BLACK), -1);
    stage_set(&d->stage[4], RM_IN_ZERO, (u8)(S + UL_STAGE_WHITE), RM_IN_RAS0C, RM_IN_ZERO, RM_IN_ZERO, (u8)(S + UL_STAGE_WHITE), RM_IN_RAS0C,
              RM_IN_ZERO, -1);
    stage_set(&d->stage[UL_STAGE_PANE], RM_IN_ZERO, (u8)(S + 4), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, (u8)(S + 4), RM_IN_KC, RM_IN_ZERO, -1);
    if (mt) memcpy(d->stage[UL_STAGE_BLACK].k, mt->black, 4), memcpy(d->stage[UL_STAGE_WHITE].k, mt->white, 4);
    else memset(d->stage[UL_STAGE_WHITE].k, 255, 4);
    memset(d->stage[UL_STAGE_PANE].k, 255, 4);
    rm_part_end(&m->rm, part);
    if (m->part_of[pane] < 0) m->part_of[pane] = (s32)part;
    m->pic_pane[m->npic] = pane, m->part_mat[m->npic] = mat, m->part_piece[m->npic] = piece;
    m->npic++;
    return true;
}

// A window piece's UVs: the material's first texture laid at its own size from the piece's corner (clamped past its edge:
// the edge's texels stretch), flipped as the frame says.
static void piece_uv(const UlModel *m, const UlLayout *l, s32 mat, u8 flip, f32 pw, f32 ph, f32 uv[4][2])
{
    f32 U = 1.0F, V = 1.0F;
    if (mat >= 0 && l->mat[mat].ntex && m->texsize && l->mat[mat].tex[0] < m->ntexname) {
        const u16 *ts = m->texsize[l->mat[mat].tex[0]];
        if (ts[0] && ts[1]) U = pw / (f32)ts[0], V = ph / (f32)ts[1];
    }
    for (int c = 0; c < 4; c++) {
        f32 u = (c & 1) ? U : 0.0F, v = (c & 2) ? V : 0.0F;
        switch (flip) {
        case 1: u = U - u; break;                    // horizontal
        case 2: v = V - v; break;                    // vertical
        case 4: u = U - u, v = V - v; break;         // 180
        case 3: { const f32 t = u; u = v; v = U - t; } break;   // 90 (approximated: square pieces)
        case 5: { const f32 t = u; u = V - v; v = t; } break;   // 270
        default: break;
        }
        uv[c][0] = u, uv[c][1] = v;
    }
}

bool ul_window_piece(const UlLayout *l, s32 pane, u32 piece, f32 w, f32 h, f32 out[4])
{
    const UlPane *p = &l->pane[pane];
    if (p->kind != UL_PANE_WINDOW || p->ext < 0) return false;
    const UlWindow *wd = &l->win[p->ext];
    const f32 L = wd->frame[0], R = wd->frame[1], T = wd->frame[2], B = wd->frame[3];
    f32 r[4] = { 0, 0, 0, 0 };
    if (wd->kind != UL_WND_AROUND) {   // left and right frames, the content between (none: the left frame reaches the right one)
        const bool nc = wd->kind == UL_WND_HORIZONTAL_NO_CONTENT;
        if (piece == 0) {
            if (nc || wd->no_content) return false;
            r[0] = L, r[1] = 0, r[2] = w - L - R, r[3] = h;
        } else if (piece == 1) {
            r[0] = 0, r[1] = 0, r[2] = nc ? w - R : L, r[3] = h;
        } else if (piece == 2) {
            r[0] = w - R, r[1] = 0, r[2] = R, r[3] = h;
        } else {
            return false;
        }
    } else if (piece == 0) {   // the content: inside the frames, out by the inflation
        if (wd->no_content) return false;
        r[0] = L - wd->inflate[0], r[1] = T - wd->inflate[2];
        r[2] = w - L - R + wd->inflate[0] + wd->inflate[1], r[3] = h - T - B + wd->inflate[2] + wd->inflate[3];
    } else if (wd->nframe < 8) {   // one or four frames: the corners turned around the content (LT, RT, LB, RB)
        switch (piece) {
        case 1: r[0] = 0, r[1] = 0, r[2] = w - R, r[3] = T; break;
        case 2: r[0] = w - R, r[1] = 0, r[2] = R, r[3] = h - B; break;
        case 3: r[0] = 0, r[1] = T, r[2] = L, r[3] = h - T; break;
        case 4: r[0] = L, r[1] = h - B, r[2] = w - L, r[3] = B; break;
        default: return false;
        }
    } else {   // eight: the corners LT RT LB RB at their sizes, the edges L R T B between
        switch (piece) {
        case 1: r[0] = 0, r[1] = 0, r[2] = L, r[3] = T; break;
        case 2: r[0] = w - R, r[1] = 0, r[2] = R, r[3] = T; break;
        case 3: r[0] = 0, r[1] = h - B, r[2] = L, r[3] = B; break;
        case 4: r[0] = w - R, r[1] = h - B, r[2] = R, r[3] = B; break;
        case 5: r[0] = 0, r[1] = T, r[2] = L, r[3] = h - T - B; break;
        case 6: r[0] = w - R, r[1] = T, r[2] = R, r[3] = h - T - B; break;
        case 7: r[0] = L, r[1] = 0, r[2] = w - L - R, r[3] = T; break;
        case 8: r[0] = L, r[1] = h - B, r[2] = w - L - R, r[3] = B; break;
        default: return false;
        }
    }
    if (r[2] <= 0.0F || r[3] <= 0.0F) return false;
    memcpy(out, r, sizeof r);
    return true;
}

// A window's parts: its content, then its frames (ul_window_piece), at the pane's own size.
static bool window_add(UlModel *m, const UlLayout *l, s32 pane)
{
    const UlPane *p = &l->pane[pane];
    const UlWindow *wd = &l->win[p->ext];
    static const u8 kWhite[4][4] = { { 255, 255, 255, 255 }, { 255, 255, 255, 255 }, { 255, 255, 255, 255 }, { 255, 255, 255, 255 } };
    f32 r[4];
    if (ul_window_piece(l, pane, 0, p->size[0], p->size[1], r) && !part_add(m, l, pane, p->mat, (const f32(*)[4][2])p->uv, p->nuv, (const u8(*)[4])p->vc, 0))
        return false;
    // the frame flipped for each piece when one picture serves them all (around: LT none, RT horizontal, LB vertical, RB 180)
    static const u8 kFlip1[5] = { 0, 0, 1, 2, 4 };
    for (u32 k = 1; k <= 8; k++) {
        if (!ul_window_piece(l, pane, k, p->size[0], p->size[1], r)) continue;
        const bool one = wd->nframe <= 1;
        const s32 mat = one ? wd->fmat[0] : wd->fmat[k - 1];
        if (mat < 0) continue;
        const u8 flip = one ? (wd->kind == UL_WND_AROUND ? kFlip1[k] : k == 2 ? 1 : 0) : wd->flip[k - 1];
        f32 uv[3][4][2];
        piece_uv(m, l, mat, flip, r[2], r[3], uv[0]);
        if (!part_add(m, l, pane, mat, (const f32(*)[4][2])uv, 1, wd->vc_all ? (const u8(*)[4])p->vc : kWhite, (u8)k)) return false;
    }
    return true;
}

bool ul_model_build(const UlLayout *l, const UlAnim *const *anims, u32 nanim, UlTexDecode decode, void *user, UlModel *m,
                    char *err, size_t errlen)
{
    memset(m, 0, sizeof *m);
    rm_init(&m->rm);
    TexAdd tc = { m, decode, user, 0 };
    const u32 nparts = (l->npane ? l->npane : 1) + 9 * l->nwin;
    m->part_of = malloc((l->npane ? l->npane : 1) * sizeof *m->part_of);
    m->pic_pane = malloc(nparts * sizeof *m->pic_pane);
    m->part_mat = malloc(nparts * sizeof *m->part_mat);
    m->part_piece = malloc(nparts);
    if (!m->part_of || !m->pic_pane || !m->part_mat || !m->part_piece) goto fail;
    // the textures: the layout's list (by index), then the animations' patterns
    for (u32 i = 0; i < l->ntex; i++) tex_add(&tc, l->tex[i], false);
    if (m->ntexname != l->ntex) {
        snprintf(err, errlen, "layout textures: out of memory");
        goto fail;
    }
    for (u32 k = 0; k < nanim; k++)
        for (u32 i = 0; anims[k] && i < anims[k]->ntex; i++) tex_add(&tc, anims[k]->tex[i], true);
    for (u32 i = 0; i < l->npane; i++) m->part_of[i] = -1;
    for (u32 i = 0; i < l->npane; i++) {
        const UlPane *p = &l->pane[i];
        if (p->kind == UL_PANE_PIC) {
            if (!part_add(m, l, (s32)i, p->mat, (const f32(*)[4][2])p->uv, p->nuv, (const u8(*)[4])p->vc, 0)) goto fail;
        } else if (p->kind == UL_PANE_WINDOW && p->ext >= 0) {
            if (!window_add(m, l, (s32)i)) goto fail;
        }
    }
    return true;
fail:
    if (err && !err[0]) snprintf(err, errlen, "layout model: out of memory");
    ul_model_free(m);
    return false;
}

// A pane-based projection's texture matrix (UV set 0 -> the texture's coordinates), ahead of the map's SRT `srt`: the
// pane's rectangle in its own layout pixels (from its translate point, y up) through the projection, whose size is the
// texture's own (or the pane's, the layout's by its flags) times its scale, centred on the translate point + its
// translate. UV set 0 is read as the rectangle's corners (an affine map, any UVs). ADJUST_SR (the projection following
// the pane's scale and rotation) is what drawing in the pane's own space gives; without it the game's projection would
// stay unrotated: not done (no HUD picture rotates).
static void proj_mtx(const UlLayout *l, const UlPane *p, const UlPaneState *q, const UlMat *mt, u32 k, const u16 tsize[2],
                     const f32 srt[6], f32 out[6])
{
    f32 tw = (f32)tsize[0], th = (f32)tsize[1];
    if (mt->proj_flag[k] & UL_PROJ_FIT_PANE) tw = q->size[0], th = q->size[1];
    else if (mt->proj_flag[k] & UL_PROJ_FIT_LAYOUT) tw = l->w, th = l->h;
    tw *= mt->proj_s[k][0], th *= mt->proj_s[k][1];
    if (tw == 0.0F || th == 0.0F) {
        memcpy(out, srt, 6 * sizeof *out);
        return;
    }
    // UV set 0 -> (a, b): the rectangle's fraction from its top-left corner, right and down
    const f32 *t0 = p->uv[0][0], *t1 = p->uv[0][1], *t2 = p->uv[0][2];
    const f32 e1x = t1[0] - t0[0], e1y = t1[1] - t0[1], e2x = t2[0] - t0[0], e2y = t2[1] - t0[1];
    const f32 det = e1x * e2y - e2x * e1y;
    f32 ia[3] = { 1, 0, 0 }, ib[3] = { 0, 1, 0 };   // a = ia . (u, v, 1), b = ib . (u, v, 1)
    if (det != 0.0F) {
        ia[0] = e2y / det, ia[1] = -e2x / det, ia[2] = -(ia[0] * t0[0] + ia[1] * t0[1]);
        ib[0] = -e1y / det, ib[1] = e1x / det, ib[2] = -(ib[0] * t0[0] + ib[1] * t0[1]);
    }
    f32 x0, y0;
    rect_origin(p->origin, q->size[0], q->size[1], &x0, &y0);
    // s = (x0 + a w - tx) / tw + 0.5, t = 0.5 - (y0 + (1 - b) h - ty) / th (the texture's t runs down)
    const f32 w = q->size[0], h = q->size[1];
    const f32 sa = w / tw, sc = (x0 - mt->proj_t[k][0]) / tw + 0.5F;
    const f32 tb = h / th, tc = 0.5F - (y0 + h - mt->proj_t[k][1]) / th;
    const f32 P[6] = { sa * ia[0], sa * ia[1], sa * ia[2] + sc, tb * ib[0], tb * ib[1], tb * ib[2] + tc };
    // out = srt . P (2x3 affine matrices)
    out[0] = srt[0] * P[0] + srt[1] * P[3], out[1] = srt[0] * P[1] + srt[1] * P[4], out[2] = srt[0] * P[2] + srt[1] * P[5] + srt[2];
    out[3] = srt[3] * P[0] + srt[4] * P[3], out[4] = srt[3] * P[1] + srt[4] * P[4], out[5] = srt[3] * P[2] + srt[4] * P[5] + srt[5];
}

// A material colour channel (0..255) from linear light to the sRGB encoding: the game's ui2d mixes the black / white colours with the
// texture in linear light (the BFLAN's colour keys are linear values: Inkling's ink tank, matcol (255, 96.6, 28.4), shows as
// (255, 166, 93) in the game's frames, which is their encoding exactly; Steve's division, black (7, 8, 6), shows as (46, 49, 43))
static f32 lin_to_enc(f32 v)
{
    const f32 c = v < 0.0F ? 0.0F : v > 255.0F ? 1.0F : v / 255.0F;
    return 255.0F * (c <= 0.0031308F ? 12.92F * c : 1.055F * powf(c, 1.0F / 2.4F) - 0.055F);
}

void ul_draw_state(const UlLayout *l, const UlModel *m, const UlState *s, u32 part, const f32 *alpha, UlDrawState *o)
{
    memset(o, 0, sizeof *o);
    const s32 pi = m->pic_pane[part];
    const UlPane *p = &l->pane[pi];
    const UlPaneState *q = &s->pane[pi];
    // the pane colour: the animated vertex colours over the built ones (their mean ratio) x the pane's alpha
    f32 ratio[4] = { 1, 1, 1, 1 };
    for (int k = 0; k < 4; k++) {
        f32 num = 0, den = 0;
        for (int c = 0; c < 4; c++) num += q->vc[c][k], den += p->vc[c][k];
        ratio[k] = den > 0.0F ? num / den : num > 0.0F ? 1.0F : 0.0F;
        if (ratio[k] > 1.0F) ratio[k] = 1.0F;
    }
    f32 a = alpha[pi] * ratio[3];
    for (int k = 0; k < 3; k++) {
        f32 v = ratio[k] * 255.0F + 0.5F;
        o->pane[k] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
    f32 av = a * 255.0F + 0.5F;
    o->pane[3] = (u8)(av < 0 ? 0 : av > 255 ? 255 : av);
    for (int k = 0; k < 3; k++) {
        o->tex[k] = -1;
        o->texmtx[k][0] = o->texmtx[k][4] = 1.0F;
    }
    const s32 mi = m->part_mat ? m->part_mat[part] : p->mat;
    if (mi < 0) {
        memset(o->white, 255, 4);
        return;
    }
    const UlMat *mt = &l->mat[mi];
    const UlMatState *ms = &s->mat[mi];
    // (the colours' RGB are linear in the game: encoded here, as the player draws on encoded values; claim ult.layout.colour. Not an
    // indirect material's: the player draws those unwarped with the second map's combine approximated, and the signs' fire overlays
    // (info_center's go_fire_00 / _01, count_N_fire) come out washed out encoded, nearer the game's frames as they are: GO!'s
    // letters average G 123-128 in the game, 147-151 unencoded, 172-177 encoded. The HUD's layouts have no indirect material.)
    const bool enc = !mt->indirect;
    for (int k = 0; k < 4; k++) {
        f32 b = (enc && k < 3 ? lin_to_enc(ms->black[k]) : ms->black[k]) + 0.5F, w = (enc && k < 3 ? lin_to_enc(ms->white[k]) : ms->white[k]) + 0.5F;
        o->black[k] = (u8)(b < 0 ? 0 : b > 255 ? 255 : b);
        o->white[k] = (u8)(w < 0 ? 0 : w > 255 ? 255 : w);
    }
    const u32 nmap = (u32)mt->ntex - (mt->indirect ? 1u : 0u);
    for (u32 k = 0; k < nmap && k < 2; k++) {
        o->tex[k] = (s32)mt->tex[k];
        if (ms->pattern[k] >= 0 && ms->pattern_of[k]) {
            s32 t = ul_model_tex(m, ms->pattern_of[k]->tex[ms->pattern[k]]);
            if (t >= 0) o->tex[k] = t;
        }
        if (k < mt->nsrt) ul_texsrt_mtx(&ms->srt[k], o->texmtx[k]);
        if (mt->proj[k] && m->texsize && o->tex[k] >= 0 && (u32)o->tex[k] < m->ntexname) {
            f32 srt[6];
            memcpy(srt, o->texmtx[k], sizeof srt);
            proj_mtx(l, p, q, mt, k, m->texsize[o->tex[k]], srt, o->texmtx[k]);
        }
    }
}
