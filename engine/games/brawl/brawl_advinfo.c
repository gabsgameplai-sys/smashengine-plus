// brawl_advinfo.c — see brawl_advinfo.h.
#include "brawl_advinfo.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_anim.h"
#include "brawl_arc.h"
#include "brawl_brres.h"
#include "brawl_disc.h"
#include "brawl_enemy.h"
#include "brawl_game.h"
#include "brawl_mdl0.h"
#include "brawl_model.h"

#define ADV_ARCHIVE "menu2/if_adv_mngr_en.pac"
#define ADV_MODELS 1          // the archive's BRRES of the level interface's models (child type 1, index 1)
#define ADV_SCENE 11          // its SCN0 "Info" (12: "InfoWide", the same camera)
#define ADV_NAMES "menu/msg/adv_enemy_name_en.msbin"
#define PANEL_MODEL "InfAdvEnemy0000_TopN"
#define BAR_MODEL "InfAdvEnemy0001_TopN"
#define POS_MODEL "InfAdvPos_TopN"
#define PANEL_PX 24.0F        // the panel image's texels per scene unit (the card's own texture has 10)

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u16 be16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }

// The archive's model BRRES (and the scene's), the archive kept open for them.
typedef struct AdvFile {
    u8 *file;
    BrawlArc arc;
    bool have_arc;
    u8 *own_models, *own_scene;
    BrawlBres models, scene;
    bool have_models, have_scene;
} AdvFile;

static void adv_close(AdvFile *f)
{
    free(f->own_models);
    free(f->own_scene);
    if (f->have_arc) brawl_arc_free(&f->arc);
    free(f->file);
    memset(f, 0, sizeof *f);
}

static bool adv_open(AdvFile *f)
{
    memset(f, 0, sizeof *f);
    const BrawlFs *fs = brawl_fs();
    u32 size = 0;
    f->file = fs ? brawl_fs_read(fs, ADV_ARCHIVE, &size) : NULL;
    if (!f->file || !brawl_arc_parse(f->file, size, &f->arc)) return adv_close(f), false;
    f->have_arc = true;
    int im = brawl_arc_find(&f->arc, 1, ADV_MODELS), is = brawl_arc_find(&f->arc, 1, ADV_SCENE);
    u32 sz = 0;
    const u8 *b = im >= 0 ? brawl_arc_child_bytes(&f->arc, (u32)im, &sz, &f->own_models) : NULL;
    f->have_models = b && brawl_bres_open(&f->models, b, sz);
    b = is >= 0 ? brawl_arc_child_bytes(&f->arc, (u32)is, &sz, &f->own_scene) : NULL;
    f->have_scene = b && brawl_bres_open(&f->scene, b, sz);
    if (!f->have_models) return adv_close(f), false;
    return true;
}

// A BRRES dictionary's entry i (1-based) by name: its data, NULL if absent (ResDic: u32 size, u32 count, then 16-byte entries
// from the root, each {u16 ref, u16 flag, u16 left, u16 right, s32 name, s32 data}, offsets from the dictionary).
static const u8 *dict_find(const BrawlBres *b, const u8 *dict, const char *name)
{
    if (!dict || dict < b->p || dict + 8 > b->p + b->size) return NULL;
    u32 n = be32(dict + 4);
    for (u32 i = 1; i <= n; i++) {
        const u8 *e = dict + 8 + 16 * i;
        if (e + 16 > b->p + b->size) return NULL;
        s32 no = (s32)be32(e + 8), dof = (s32)be32(e + 12);
        const u8 *nm = dict + no, *data = dict + dof;
        if (nm < b->p || nm >= b->p + b->size || data < b->p || data >= b->p + b->size) continue;
        if (!strncmp((const char *)nm, name, (size_t)(b->p + b->size - nm))) return data;
    }
    return NULL;
}

// A CLR0's colour of material `mat`, target `t` (0 the material colour, 7 TEV konst 0) at frame `fr` (ogws g3d_resanmclr.h:
// 0x10 the material dictionary, 0x1C u16 frames; each material {s32 name, u32 flags: 2 bits a target (exists, constant),
// then per existing target {u32 mask, u32 colour or an offset to one RGBA a frame}}). The result keeps the masked bits of
// `col` (ResAnmClr::GetAnmResult). False when it doesn't animate that target.
static bool clr0_color(const BrawlBres *b, const u8 *c, const char *mat, int t, s32 fr, u8 col[4])
{
    if (!c || c + 0x24 > b->p + b->size || memcmp(c, "CLR0", 4)) return false;
    const u8 *m = dict_find(b, c + (s32)be32(c + 0x10), mat);
    if (!m || m + 8 > b->p + b->size) return false;
    s32 frames = be16(c + 0x1C);
    if (fr >= frames) fr = frames - 1;
    if (fr < 0) fr = 0;
    u32 flags = be32(m + 4);
    const u8 *a = m + 8;
    for (int k = 0; k < 11; k++, flags >>= 2) {
        if (!(flags & 1)) continue;
        if (a + 8 > b->p + b->size) return false;
        if (k == t) {
            u32 mask = be32(a), v;
            if (flags & 2) {
                v = be32(a + 4);
            } else {
                const u8 *fp = a + 4 + (s32)be32(a + 4) + 4 * fr;
                if (fp < b->p || fp + 4 > b->p + b->size) return false;
                v = be32(fp);
            }
            u32 o = (u32)col[0] << 24 | (u32)col[1] << 16 | (u32)col[2] << 8 | col[3];
            o = (o & mask) | (v & ~mask);
            col[0] = (u8)(o >> 24), col[1] = (u8)(o >> 16), col[2] = (u8)(o >> 8), col[3] = (u8)o;
            return true;
        }
        a += 8;
    }
    return false;
}

// A joint's translation from the clip at `fr` (its rest value where the clip doesn't move it).
static Vec2 clip_trans(const Clip *cl, s32 joint, f32 fr, Vec2 rest)
{
    Vec2 r = rest;
    for (u32 i = 0; cl && i < cl->ntracks; i++) {
        const AnimTrack *tr = &cl->tracks[i];
        if (tr->joint != joint) continue;
        if (tr->channel == SM_CH_TRA_X) r.x = anim_track_eval(tr, fr);
        else if (tr->channel == SM_CH_TRA_Y) r.y = anim_track_eval(tr, fr);
    }
    return r;
}

static void anim_keys(const BrawlBres *b, const BrawlSkeleton *sk, s32 en, Vec2 rest, const char *name, BrawlZakoKey *keys, s32 n)
{
    u32 cs = 0, ks = 0;
    const u8 *chr = brawl_bres_find(b, "AnmChr(NW4R)", name, &cs);
    const u8 *clr = brawl_bres_find(b, "AnmClr(NW4R)", name, &ks);
    const Clip *cl = chr ? brawl_clip_load(b, chr, cs, sk, NULL) : NULL;
    for (s32 f = 0; f < n; f++) {
        BrawlZakoKey *k = &keys[f];
        Vec2 t = clip_trans(cl, en, (f32)f, rest);
        k->dx = t.x - rest.x, k->dy = t.y - rest.y;
        u8 mat[4] = { 255, 255, 255, 255 }, kon[4] = { 0, 0, 0, 0 }, card[4] = { 255, 255, 255, 255 };
        clr0_color(b, clr, "enemyBaseMat", 0, f, mat);
        clr0_color(b, clr, "enemyMat", 7, f, kon);   // (the card's: the frame's is the same but in the defeat's first 10 frames, a blue on its white)
        clr0_color(b, clr, "enemyMat", 0, f, card);
        memcpy(k->mat, mat, 4);
        memcpy(k->konst, kon, 3);
        k->card_a = card[3];
    }
    if (cl) brawl_clip_free(cl);
}

static Vec2 bone_t(const BrawlSkeleton *sk, const char *name, bool *ok)
{
    s32 i = brawl_skeleton_find(sk, name);
    if (i < 0) {
        *ok = false;
        return (Vec2){ 0.0F, 0.0F };
    }
    return (Vec2){ sk->bone[i].trans.x, sk->bone[i].trans.y };
}

// A model's draws' rest bounds and (bar) its vertices' middle x, through the import.
static bool model_open(const AdvFile *f, const char *name, BrawlMdl *md, RmModel *rm, const BrawlTexLib *tl)
{
    u32 ms = 0;
    const u8 *m = brawl_bres_find(&f->models, "3DModels(NW4R)", name, &ms);
    char err[128];
    memset(md, 0, sizeof *md);
    rm_init(rm);
    if (!m || !brawl_mdl_open(md, &f->models, m, ms, err, sizeof err)) return false;
    if (!brawl_mdl_import(md, rm, tl)) {
        brawl_mdl_close(md);
        rm_free(rm);
        return false;
    }
    return true;
}

bool brawl_zako_layout_load(BrawlZakoLayout *out)
{
    memset(out, 0, sizeof *out);
    AdvFile f;
    if (!adv_open(&f)) return false;
    bool ok = true;
    // the camera (SCN0 camera 0: aimed at the origin from z 136.5, 20 degrees)
    out->cam_dist = 136.5F, out->cam_fovy = 20.0F;
    const char *sn;
    u32 ss = 0;
    const u8 *scn = f.have_scene ? brawl_bres_file(&f.scene, "AnmScn(NW4R)", 0, &sn, &ss) : NULL;
    BrawlSceneCamera cam;
    if (scn && brawl_scn_camera(&f.scene, scn, 0, 0.0F, &cam)) out->cam_dist = fabsf(cam.pos.z - cam.target.z), out->cam_fovy = cam.fovy;
    else ok = false;
    // the locator: pos01 / pos02 at its CHR0's frame 0 (4:3) and 1 (16:9)
    BrawlSkeleton sk;
    if (brawl_skeleton_load(&f.models, POS_MODEL, &sk)) {
        u32 cs = 0;
        const u8 *chr = brawl_bres_find(&f.models, "AnmChr(NW4R)", POS_MODEL "__0", &cs);
        const Clip *cl = chr ? brawl_clip_load(&f.models, chr, cs, &sk, NULL) : NULL;
        for (s32 p = 0; p < 2; p++) {
            char nm[8];
            snprintf(nm, sizeof nm, "pos%02d", (int)p + 1);
            s32 j = brawl_skeleton_find(&sk, nm);
            if (j < 0) {
                ok = false;
                continue;
            }
            Vec2 rest = { sk.bone[j].trans.x, sk.bone[j].trans.y };
            for (s32 w = 0; w < 2; w++) out->loc[w][p] = clip_trans(cl, j, (f32)w, rest);
        }
        if (cl) brawl_clip_free(cl);
        brawl_skeleton_free(&sk);
    } else {
        ok = false;
    }
    // the panel: its nodes and animations
    if (brawl_skeleton_load(&f.models, PANEL_MODEL, &sk)) {
        out->enemy_n = bone_t(&sk, "enemyN", &ok);
        out->bar_at = bone_t(&sk, "pos00", &ok);
        s32 en = brawl_skeleton_find(&sk, "enemyN");
        anim_keys(&f.models, &sk, en, out->enemy_n, PANEL_MODEL "__1", out->hit, BRAWL_ZAKO_HIT_FRAMES);
        anim_keys(&f.models, &sk, en, out->enemy_n, PANEL_MODEL "__0", out->death, BRAWL_ZAKO_DEATH_FRAMES);
        brawl_skeleton_free(&sk);
    } else {
        ok = false;
    }
    // the panel image's extent (the draws' rest bounds, from enemyN) and the bar's shape
    BrawlTexLib *tl = calloc(1, sizeof *tl);
    BrawlMdl md;
    RmModel rm;
    if (tl && model_open(&f, PANEL_MODEL, &md, &rm, tl)) {
        Vec2 lo = { 1e9F, 1e9F }, hi = { -1e9F, -1e9F };
        for (u32 i = 0; i < md.ndraws; i++) {
            const BrawlMdlDraw *d = &md.draw[i];
            lo.x = fminf(lo.x, d->bmin.x), lo.y = fminf(lo.y, d->bmin.y), hi.x = fmaxf(hi.x, d->bmax.x), hi.y = fmaxf(hi.y, d->bmax.y);
        }
        out->img0 = (Vec2){ lo.x - out->enemy_n.x, lo.y - out->enemy_n.y };
        out->img1 = (Vec2){ hi.x - out->enemy_n.x, hi.y - out->enemy_n.y };
        ok = ok && md.ndraws > 0;
        brawl_mdl_close(&md);
        rm_free(&rm);
    } else {
        ok = false;
    }
    if (tl && model_open(&f, BAR_MODEL, &md, &rm, tl)) {
        f32 lo = 1e9F, hi = -1e9F, sx = 0.0F;
        for (u32 v = 0; v < rm.nv; v++) lo = fminf(lo, rm.v[v].pos[1]), hi = fmaxf(hi, rm.v[v].pos[1]), sx += rm.v[v].pos[0];
        out->bar_h0 = lo, out->bar_h1 = hi, out->bar_lead = rm.nv ? sx / (f32)rm.nv : 0.0F;
        ok = ok && rm.nv > 0;
        brawl_mdl_close(&md);
        rm_free(&rm);
    } else {
        ok = false;
    }
    free(tl);
    adv_close(&f);
    return ok;
}

// --- the panel image -----------------------------------------------------------------------------------------------------

// The enemy's card: the AdvMenuEnemy.NNN texture of its model archive (the kind's child 2k + 1 of its home archive); a boss's icon,
// AdvMenuBoss.NNN, the same way (`prefix`).
static bool card_load_prefix(s32 kind, const char *prefix, RmImage *out);
static bool card_load(s32 kind, RmImage *out) { return card_load_prefix(kind, "AdvMenuEnemy.", out); }
static bool card_load_prefix(s32 kind, const char *prefix, RmImage *out)
{
    memset(out, 0, sizeof *out);
    const BrawlFs *fs = brawl_fs();
    if (!fs || kind < 0) return false;
    kind = brawl_enemy_base_kind(kind);
    BrawlEnemyHome home;
    if (!brawl_enemy_home_open(fs, kind, &home)) return false;
    bool ok = false;
    int ib = brawl_arc_find(home.home, 1, 2 * kind + 1);
    u32 bsz = 0;
    u8 *own = NULL;
    const u8 *bb = ib >= 0 ? brawl_arc_child_bytes(home.home, (u32)ib, &bsz, &own) : NULL;
    BrawlArc brr;
    if (bb && brawl_arc_parse(bb, bsz, &brr)) {
        for (u32 i = 0; !ok && i < brr.nchildren; i++) {
            if (brr.child[i].type != 2 && brr.child[i].type != 3) continue;
            u32 sz;
            u8 *owned = NULL;
            const u8 *b = brawl_arc_child_bytes(&brr, i, &sz, &owned);
            BrawlBres br;
            if (b && brawl_bres_open(&br, b, sz)) {
                int n = brawl_bres_count(&br, "Textures(NW4R)");
                for (int t = 0; !ok && t < n; t++) {
                    const char *nm = NULL;
                    u32 ts = 0, ps = 0;
                    const u8 *tex = brawl_bres_file(&br, "Textures(NW4R)", t, &nm, &ts);
                    if (!tex || !nm || strncmp(nm, prefix, strlen(prefix))) continue;
                    const u8 *plt = brawl_bres_find(&br, "Palettes(NW4R)", nm, &ps);
                    ok = brawl_tex0_decode(tex, ts, plt, ps, out);
                }
            }
            free(owned);
        }
        brawl_arc_free(&brr);
    }
    free(own);
    brawl_enemy_home_close(&home);
    return ok;
}

static f32 wrap_coord(f32 s, u8 mode)
{
    if (mode == RM_WRAP_CLAMP) return s < 0.0F ? 0.0F : s > 1.0F ? 1.0F : s;
    if (mode == RM_WRAP_MIRROR) {
        f32 p = s - 2.0F * floorf(s * 0.5F);   // [0, 2)
        return p > 1.0F ? 2.0F - p : p;
    }
    return s - floorf(s);
}

// Bilinear sample of a straight-alpha RGBA image at (s, t) in [0, 1] (texel centres at (i + 0.5) / w).
static void sample(const u8 *rgba, u32 w, u32 h, f32 s, f32 t, u8 wrap_s, u8 wrap_t, f32 out[4])
{
    f32 x = s * (f32)w - 0.5F, y = t * (f32)h - 0.5F;
    s32 x0 = (s32)floorf(x), y0 = (s32)floorf(y);
    f32 fx = x - (f32)x0, fy = y - (f32)y0;
    for (int c = 0; c < 4; c++) out[c] = 0.0F;
    for (int k = 0; k < 4; k++) {
        s32 xi = x0 + (k & 1), yi = y0 + (k >> 1);
        f32 wk = ((k & 1) ? fx : 1.0F - fx) * ((k >> 1) ? fy : 1.0F - fy);
        // wrap the texel index the way the coordinate wraps
        f32 su = wrap_coord(((f32)xi + 0.5F) / (f32)w, wrap_s), tv = wrap_coord(((f32)yi + 0.5F) / (f32)h, wrap_t);
        u32 xx = (u32)(su * (f32)w), yy = (u32)(tv * (f32)h);
        if (xx >= w) xx = w - 1;
        if (yy >= h) yy = h - 1;
        const u8 *p = rgba + 4 * ((size_t)yy * w + xx);
        for (int c = 0; c < 4; c++) out[c] += wk * (f32)p[c];
    }
}

bool brawl_zako_panel_image(s32 kind, bool lit, RmImage *out)
{
    memset(out, 0, sizeof *out);
    AdvFile f;
    if (!adv_open(&f)) return false;
    BrawlTexLib *tl = calloc(1, sizeof *tl);
    BrawlMdl md;
    RmModel rm;
    BrawlSkeleton sk;
    bool ok = false;
    if (tl) brawl_texlib_add(tl, &f.models);
    if (tl && brawl_skeleton_load(&f.models, PANEL_MODEL, &sk)) {
        bool have = true;
        Vec2 en = bone_t(&sk, "enemyN", &have);
        if (have && model_open(&f, PANEL_MODEL, &md, &rm, tl)) {
            RmImage card;
            bool have_card = card_load(kind, &card);
            Vec2 lo = { 1e9F, 1e9F }, hi = { -1e9F, -1e9F };
            for (u32 i = 0; i < md.ndraws; i++)
                lo.x = fminf(lo.x, md.draw[i].bmin.x), lo.y = fminf(lo.y, md.draw[i].bmin.y), hi.x = fmaxf(hi.x, md.draw[i].bmax.x), hi.y = fmaxf(hi.y, md.draw[i].bmax.y);
            u32 w = (u32)ceilf((hi.x - lo.x) * PANEL_PX), h = (u32)ceilf((hi.y - lo.y) * PANEL_PX);
            f32 *acc = w && h && w < 1024 && h < 1024 ? calloc((size_t)w * h * 4, sizeof *acc) : NULL;
            if (acc) {
                // the draws in their order (the frame, then the card over it), each triangle filled with its texture through its
                // matrix and wrap, blended over what is there; vertices are in their node's space, the nodes (base, enemy) under enemyN
                for (u32 i = 0; i < md.ndraws; i++) {
                    const BrawlMdlDraw *d = &md.draw[i];
                    if (d->part < 0) continue;
                    s32 vn = d->vis < sk.nbones ? (s32)d->vis : -1;
                    Vec2 off = { en.x, en.y };   // the node's rest place in the model (its parent enemyN's plus its own)
                    if (vn >= 0 && sk.bone[vn].parent >= 0) off.x += sk.bone[vn].trans.x, off.y += sk.bone[vn].trans.y;
                    bool is_card = !strcmp(d->mat_name, "enemyMat");
                    const RmPart *pt = &rm.p[d->part];
                    for (u32 q = 0; q < pt->ndraws; q++) {
                        const RmDraw *rd = &rm.d[pt->first_draw + q];
                        const u8 *tex = NULL;
                        u32 tw = 0, th = 0;
                        if (is_card && have_card) tex = card.rgba, tw = card.w, th = card.h;
                        else if (rd->tex[0] >= 0 && (u32)rd->tex[0] < rm.nt) tex = rm.t[rd->tex[0]].rgba, tw = rm.t[rd->tex[0]].w, th = rm.t[rd->tex[0]].h;
                        if (!tex || !tw || !th) continue;
                        const f32 *tm = rd->texmtx[0];
                        for (u32 v = rd->first; v + 2 < rd->first + rd->count; v += 3) {
                            const RmVertex *tv[3] = { &rm.v[v], &rm.v[v + 1], &rm.v[v + 2] };
                            f32 px[3], py[3];
                            for (int k = 0; k < 3; k++) px[k] = (tv[k]->pos[0] + off.x - lo.x) * PANEL_PX, py[k] = (hi.y - (tv[k]->pos[1] + off.y)) * PANEL_PX;
                            f32 area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
                            if (fabsf(area) < 1e-6F) continue;
                            s32 x0 = (s32)floorf(fminf(px[0], fminf(px[1], px[2]))), x1 = (s32)ceilf(fmaxf(px[0], fmaxf(px[1], px[2])));
                            s32 y0 = (s32)floorf(fminf(py[0], fminf(py[1], py[2]))), y1 = (s32)ceilf(fmaxf(py[0], fmaxf(py[1], py[2])));
                            if (x0 < 0) x0 = 0;
                            if (y0 < 0) y0 = 0;
                            if (x1 > (s32)w) x1 = (s32)w;
                            if (y1 > (s32)h) y1 = (s32)h;
                            for (s32 yy = y0; yy < y1; yy++)
                                for (s32 xx = x0; xx < x1; xx++) {
                                    f32 cx = (f32)xx + 0.5F, cy = (f32)yy + 0.5F;
                                    f32 b1 = ((cx - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (cy - py[0])) / area;
                                    f32 b2 = ((px[1] - px[0]) * (cy - py[0]) - (cx - px[0]) * (py[1] - py[0])) / area;
                                    f32 b0 = 1.0F - b1 - b2;
                                    if (b0 < -1e-4F || b1 < -1e-4F || b2 < -1e-4F) continue;
                                    f32 u = b0 * tv[0]->uv0[0] + b1 * tv[1]->uv0[0] + b2 * tv[2]->uv0[0];
                                    f32 vv = b0 * tv[0]->uv0[1] + b1 * tv[1]->uv0[1] + b2 * tv[2]->uv0[1];
                                    f32 s = tm[0] * u + tm[1] * vv + tm[2], t = tm[3] * u + tm[4] * vv + tm[5];
                                    f32 c[4];
                                    sample(tex, tw, th, wrap_coord(s, rd->wrap[0][0]), wrap_coord(t, rd->wrap[0][1]), rd->wrap[0][0], rd->wrap[0][1], c);
                                    f32 *o = &acc[4 * ((size_t)yy * w + (size_t)xx)];
                                    f32 a = c[3] / 255.0F, oa = o[3];
                                    f32 na = a + oa * (1.0F - a);
                                    for (int k = 0; k < 3; k++) o[k] = na > 0.0F ? (c[k] * a + o[k] * oa * (1.0F - a)) / na : 0.0F;
                                    o[3] = na;
                                }
                        }
                    }
                }
                out->w = (u16)w, out->h = (u16)h;
                out->rgba = malloc((size_t)w * h * 4);
                if (out->rgba) {
                    for (size_t p = 0; p < (size_t)w * h; p++) {
                        for (int k = 0; k < 3; k++) {
                            f32 v = lit ? 255.0F : acc[4 * p + k];
                            out->rgba[4 * p + k] = (u8)(v < 0.0F ? 0.0F : v > 255.0F ? 255.0F : v + 0.5F);
                        }
                        f32 a = acc[4 * p + 3] * 255.0F;
                        out->rgba[4 * p + 3] = (u8)(a > 255.0F ? 255.0F : a + 0.5F);
                    }
                    ok = true;
                }
                free(acc);
            }
            if (have_card) rm_image_free(&card);
            brawl_mdl_close(&md);
            rm_free(&rm);
        }
        brawl_skeleton_free(&sk);
    }
    free(tl);
    adv_close(&f);
    if (!ok) {
        rm_image_free(out);
        memset(out, 0, sizeof *out);
    }
    return ok;
}

bool brawl_zako_bar_image(RmImage *out)
{
    memset(out, 0, sizeof *out);
    BrawlMenuFile *f = brawl_menu_file_open(brawl_fs(), ADV_ARCHIVE);
    bool ok = f && brawl_menu_file_image(f, "AdvMenuEnemyGage0", out);
    brawl_menu_file_close(f);
    return ok;
}

// --- the name ------------------------------------------------------------------------------------------------------------

s32 brawl_zako_name_id(const BrawlEnemyData *d)
{
    if (!d) return -1;
    s32 v;
    memcpy(&v, &d->own[24], sizeof v);   // (the block is read as floats: the word's bits are the integer)
    return v;
}

bool brawl_zako_name(s32 id, char *out, size_t cap)
{
    if (!cap) return false;
    out[0] = 0;
    const BrawlFs *fs = brawl_fs();
    u32 size = 0;
    u8 *d = fs && id >= 0 ? brawl_fs_read(fs, ADV_NAMES, &size) : NULL;
    if (!d || size < 8) return free(d), false;
    // a MiscData message table: u32 offsets (the first is the table's size), then each message's bytes (0x12 starts a colour
    // code of 7 bytes, 0x13 ends one; the text is UTF-8)
    u32 first = be32(d), n = first / 4;
    bool ok = false;
    if (first >= 4 && first <= size && !(first & 3) && (u32)id < n) {
        u32 a = be32(d + 4 * (u32)id), b = (u32)id + 1 < n ? be32(d + 4 * ((u32)id + 1)) : size;
        size_t o = 0;
        for (u32 p = a; a <= size && b <= size && p < b && o + 1 < cap; p++) {
            u8 c = d[p];
            if (!c) break;
            if (c == 0x12) p += 6;
            else if (c >= 0x20) out[o++] = (char)c;
        }
        out[o] = 0;
        ok = o > 0;
    }
    free(d);
    return ok;
}

bool brawl_zako_kind_hidden(s32 kind)
{
    // ref: sora_adv_stage m40:1693c, the list at m40 .data 0x806c1090 (as the module loads in the probe image): 46, 51..56, 58..60
    static const s32 kHidden[] = { 46, 51, 52, 53, 54, 55, 56, 58, 59, 60 };
    for (u32 i = 0; i < sizeof kHidden / sizeof kHidden[0]; i++)
        if (kind == kHidden[i]) return true;
    return false;
}


// --- the bosses' gauge ---------------------------------------------------------------------------------------------------

#define BOSS_PANEL "InfAdvBoss0000_TopN"
#define BOSS_BAR "InfAdvBoss0001_TopN"
#define BOSS_SCENE_WIDE 12    // the archive's SCN0 "InfoWide" BRRES (the 16:9 camera: its own aspect)
#define BOSS_PX 24.0F         // the gauge images' texels per scene unit (the icon's own texture has 10)

bool brawl_boss_kind_gauged(s32 kind)
{
    // ref: sora_adv_stage m40:15da0 / m40:16090 (stAdventureInfoEmBoss): the list at m40 .data 0x8104cf14 (53, 54, 55, 56, 58, 59), Petey (46,
    // two gauges) and the hands (59, 60) by name
    return kind == 46 || (kind >= 53 && kind <= 56) || (kind >= 58 && kind <= 60);
}

// A joint's rest place in its model: its own translation and its parents' (the gauge's nodes neither turn nor scale in x / y).
static Vec2 joint_at(const BrawlSkeleton *sk, s32 j)
{
    Vec2 p = { 0.0F, 0.0F };
    for (s32 hop = 0; j >= 0 && (u32)j < sk->nbones && hop < 64; hop++, j = sk->bone[j].parent) p.x += sk->bone[j].trans.x, p.y += sk->bone[j].trans.y;
    return p;
}

static Vec2 joint_named(const BrawlSkeleton *sk, const char *name, bool *ok)
{
    s32 j = brawl_skeleton_find(sk, name);
    if (j < 0) *ok = false;
    return j < 0 ? (Vec2){ 0.0F, 0.0F } : joint_at(sk, j);
}

// One material's look in a rasterization: its texture swapped for `swap` (or NULL: its own) and a konst colour added (TEV konst 0:
// the panel's frame and icon add it, ref: InfAdvBoss0000_TopN__0's CLR0 target 7).
typedef struct RastMat {
    const char *name;
    const RmImage *swap;
    u8 konst[3];
} RastMat;

// Rasterizes a model's draws in their order, every vertex at its joint's rest place (joint `over_j`'s x replaced by `over_x`: the bar's
// rightN), each triangle filled with its texture through its matrix and wrap, the material's konst added, blended over what is
// there. The image spans the vertices' bounds (lo, hi: model units), BOSS_PX texels a unit; `out` NULL gives the bounds only.
static bool raster_model(const AdvFile *f, const char *name, s32 over_j, f32 over_x, const RastMat *mats, u32 nmats, Vec2 *lo_out, Vec2 *hi_out,
                         RmImage *out)
{
    BrawlTexLib *tl = calloc(1, sizeof *tl);
    BrawlSkeleton sk;
    BrawlMdl md;
    RmModel rm;
    bool ok = false;
    if (!tl) return false;
    brawl_texlib_add(tl, &f->models);
    if (!brawl_skeleton_load(&f->models, name, &sk)) return free(tl), false;
    if (!model_open(f, name, &md, &rm, tl)) {
        brawl_skeleton_free(&sk);
        free(tl);
        return false;
    }
    // each palette slot's joint (the gauge's vertices are each on one node)
    s32 slot_j[64];
    for (u32 q = 0; q < 64; q++) slot_j[q] = q < md.skin.nslots && md.skin.slot[q].n ? (s32)md.skin.infl[md.skin.slot[q].first].joint : 0;
    Vec2 lo = { 1e9F, 1e9F }, hi = { -1e9F, -1e9F };
#define VTX_AT(vx, px_, py_)                                                                                                          \
    do {                                                                                                                              \
        s32 jj = (vx)->bone < 64 ? slot_j[(vx)->bone] : 0;                                                                            \
        Vec2 ja = joint_at(&sk, jj);                                                                                                  \
        if (jj == over_j) ja.x += over_x - sk.bone[jj].trans.x;                                                                      \
        (px_) = (vx)->pos[0] + ja.x, (py_) = (vx)->pos[1] + ja.y;                                                                     \
    } while (0)
    for (u32 i = 0; i < md.ndraws; i++) {
        const BrawlMdlDraw *d = &md.draw[i];
        if (d->part < 0) continue;
        const RmPart *pt = &rm.p[d->part];
        for (u32 q = 0; q < pt->ndraws; q++) {
            const RmDraw *rd = &rm.d[pt->first_draw + q];
            for (u32 v = rd->first; v < rd->first + rd->count; v++) {
                f32 x, y;
                VTX_AT(&rm.v[v], x, y);
                lo.x = fminf(lo.x, x), lo.y = fminf(lo.y, y), hi.x = fmaxf(hi.x, x), hi.y = fmaxf(hi.y, y);
            }
        }
    }
    if (lo_out) *lo_out = lo;
    if (hi_out) *hi_out = hi;
    ok = hi.x > lo.x && hi.y > lo.y;
    if (ok && out) {
        memset(out, 0, sizeof *out);
        u32 w = (u32)ceilf((hi.x - lo.x) * BOSS_PX), h = (u32)ceilf((hi.y - lo.y) * BOSS_PX);
        f32 *acc = w && h && w <= 4096 && h <= 1024 ? calloc((size_t)w * h * 4, sizeof *acc) : NULL;
        ok = acc != NULL;
        for (u32 i = 0; ok && i < md.ndraws; i++) {
            const BrawlMdlDraw *d = &md.draw[i];
            if (d->part < 0) continue;
            const RastMat *rmat = NULL;
            for (u32 k = 0; k < nmats; k++)
                if (!strcmp(d->mat_name, mats[k].name)) rmat = &mats[k];
            const RmPart *pt = &rm.p[d->part];
            for (u32 q = 0; q < pt->ndraws; q++) {
                const RmDraw *rd = &rm.d[pt->first_draw + q];
                const u8 *tex = NULL;
                u32 tw = 0, th = 0;
                if (rmat && rmat->swap && rmat->swap->rgba) tex = rmat->swap->rgba, tw = rmat->swap->w, th = rmat->swap->h;
                else if (rd->tex[0] >= 0 && (u32)rd->tex[0] < rm.nt) tex = rm.t[rd->tex[0]].rgba, tw = rm.t[rd->tex[0]].w, th = rm.t[rd->tex[0]].h;
                if (!tex || !tw || !th) continue;
                const f32 *tm = rd->texmtx[0];
                for (u32 v = rd->first; v + 2 < rd->first + rd->count; v += 3) {
                    const RmVertex *tv[3] = { &rm.v[v], &rm.v[v + 1], &rm.v[v + 2] };
                    f32 px[3], py[3];
                    for (int k = 0; k < 3; k++) {
                        f32 x, y;
                        VTX_AT(tv[k], x, y);
                        px[k] = (x - lo.x) * BOSS_PX, py[k] = (hi.y - y) * BOSS_PX;
                    }
                    f32 area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
                    if (fabsf(area) < 1e-6F) continue;
                    s32 x0 = (s32)floorf(fminf(px[0], fminf(px[1], px[2]))), x1 = (s32)ceilf(fmaxf(px[0], fmaxf(px[1], px[2])));
                    s32 y0 = (s32)floorf(fminf(py[0], fminf(py[1], py[2]))), y1 = (s32)ceilf(fmaxf(py[0], fmaxf(py[1], py[2])));
                    if (x0 < 0) x0 = 0;
                    if (y0 < 0) y0 = 0;
                    if (x1 > (s32)w) x1 = (s32)w;
                    if (y1 > (s32)h) y1 = (s32)h;
                    for (s32 yy = y0; yy < y1; yy++)
                        for (s32 xx = x0; xx < x1; xx++) {
                            f32 cx = (f32)xx + 0.5F, cy = (f32)yy + 0.5F;
                            f32 b1 = ((cx - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (cy - py[0])) / area;
                            f32 b2 = ((px[1] - px[0]) * (cy - py[0]) - (cx - px[0]) * (py[1] - py[0])) / area;
                            f32 b0 = 1.0F - b1 - b2;
                            if (b0 < -1e-4F || b1 < -1e-4F || b2 < -1e-4F) continue;
                            f32 c[4];
                            for (int mp = 0; mp < 2; mp++) {
                                // map 0 the colour; map 1, where the material has one, its alpha mask (the icon's rounded corners:
                                // AdvMenuEnemyBase2 through the first UV set, the icon through the second)
                                if (mp == 1 && (rd->tex[1] < 0 || (u32)rd->tex[1] >= rm.nt)) break;
                                const f32 *ua[3];
                                for (int k = 0; k < 3; k++) {
                                    ua[k] = rm_vertex_uv(tv[k], rd->texgen[mp]);
                                    if (!ua[k]) ua[k] = tv[k]->uv0;
                                }
                                const f32 *mm = mp ? rd->texmtx[1] : tm;
                                f32 u = b0 * ua[0][0] + b1 * ua[1][0] + b2 * ua[2][0];
                                f32 vv = b0 * ua[0][1] + b1 * ua[1][1] + b2 * ua[2][1];
                                f32 s = mm[0] * u + mm[1] * vv + mm[2], t = mm[3] * u + mm[4] * vv + mm[5];
                                if (mp == 0) {
                                    sample(tex, tw, th, wrap_coord(s, rd->wrap[0][0]), wrap_coord(t, rd->wrap[0][1]), rd->wrap[0][0], rd->wrap[0][1], c);
                                } else {
                                    const RmTexture *mt = &rm.t[rd->tex[1]];
                                    f32 m4[4];
                                    sample(mt->rgba, mt->w, mt->h, wrap_coord(s, rd->wrap[1][0]), wrap_coord(t, rd->wrap[1][1]), rd->wrap[1][0], rd->wrap[1][1], m4);
                                    c[3] *= m4[3] / 255.0F;
                                }
                            }
                            if (rmat)
                                for (int k = 0; k < 3; k++) c[k] = fminf(255.0F, c[k] + (f32)rmat->konst[k]);
                            f32 *o = &acc[4 * ((size_t)yy * w + (size_t)xx)];
                            f32 a = c[3] / 255.0F, oa = o[3];
                            f32 na = a + oa * (1.0F - a);
                            for (int k = 0; k < 3; k++) o[k] = na > 0.0F ? (c[k] * a + o[k] * oa * (1.0F - a)) / na : 0.0F;
                            o[3] = na;
                        }
                }
            }
        }
        if (ok) {
            out->w = (u16)w, out->h = (u16)h;
            out->rgba = malloc((size_t)w * h * 4);
            ok = out->rgba != NULL;
            for (size_t p = 0; ok && p < (size_t)w * h; p++) {
                for (int k = 0; k < 3; k++) {
                    f32 v = acc[4 * p + k];
                    out->rgba[4 * p + k] = (u8)(v < 0.0F ? 0.0F : v > 255.0F ? 255.0F : v + 0.5F);
                }
                f32 a = acc[4 * p + 3] * 255.0F;
                out->rgba[4 * p + 3] = (u8)(a > 255.0F ? 255.0F : a + 0.5F);
            }
        }
        free(acc);
    }
#undef VTX_AT
    brawl_mdl_close(&md);
    rm_free(&rm);
    brawl_skeleton_free(&sk);
    free(tl);
    return ok;
}

// The hit's konst colours at `frame` (TEV konst 0 of the frame, lambert42, and the icon, lambert40: the frame's dark red edge at rest,
// both flashing red), from InfAdvBoss0000_TopN__0's CLR0.
static void boss_konst(const AdvFile *f, s32 frame, u8 kframe[3], u8 kicon[3])
{
    u32 ks = 0;
    const u8 *clr = brawl_bres_find(&f->models, "AnmClr(NW4R)", BOSS_PANEL "__0", &ks);
    u8 a[4] = { 0x42, 0x0F, 0x10, 0 }, b[4] = { 0, 0, 0, 0 };   // (frame 0's, should the file not animate them)
    clr0_color(&f->models, clr, "lambert42", 7, frame, a);
    clr0_color(&f->models, clr, "lambert40", 7, frame, b);
    memcpy(kframe, a, 3);
    memcpy(kicon, b, 3);
}

static bool scene_camera(const AdvFile *f, s32 child, BrawlSceneCamera *cam)
{
    int is = brawl_arc_find(&f->arc, 1, child);
    u32 sz = 0;
    u8 *own = NULL;
    const u8 *b = is >= 0 ? brawl_arc_child_bytes(&f->arc, (u32)is, &sz, &own) : NULL;
    BrawlBres br;
    bool ok = false;
    if (b && brawl_bres_open(&br, b, sz)) {
        const char *sn;
        u32 ss = 0;
        const u8 *scn = brawl_bres_file(&br, "AnmScn(NW4R)", 0, &sn, &ss);
        ok = scn && brawl_scn_camera(&br, scn, 0, 0.0F, cam);
    }
    free(own);
    return ok;
}

bool brawl_boss_layout_load(BrawlBossLayout *out)
{
    memset(out, 0, sizeof *out);
    AdvFile f;
    if (!adv_open(&f)) return false;
    bool ok = true;
    // the cameras (ref: IfAdvMngr's scenes; the aspect is each scene's own: wider than the frame's at 4:3, 1.269)
    out->cam_dist = 136.5F, out->cam_fovy = 20.0F, out->cam_aspect[0] = 1.269F, out->cam_aspect[1] = 1.732F;
    BrawlSceneCamera cam;
    if (scene_camera(&f, ADV_SCENE, &cam)) out->cam_dist = fabsf(cam.pos.z - cam.target.z), out->cam_fovy = cam.fovy, out->cam_aspect[0] = cam.aspect;
    else ok = false;
    if (scene_camera(&f, BOSS_SCENE_WIDE, &cam)) out->cam_aspect[1] = cam.aspect;
    else ok = false;
    // the locator: pos06 over its CHR0's frames 2..9 (4:3) and 10..17 (16:9) (IfAdvBoss::main)
    BrawlSkeleton sk;
    if (brawl_skeleton_load(&f.models, POS_MODEL, &sk)) {
        u32 cs = 0;
        const u8 *chr = brawl_bres_find(&f.models, "AnmChr(NW4R)", POS_MODEL "__0", &cs);
        const Clip *cl = chr ? brawl_clip_load(&f.models, chr, cs, &sk, NULL) : NULL;
        s32 j = brawl_skeleton_find(&sk, "pos06");
        ok = ok && cl && j >= 0;
        if (j >= 0) {
            Vec2 rest = { sk.bone[j].trans.x, sk.bone[j].trans.y };
            for (s32 w = 0; w < 2; w++)
                for (s32 k = 0; k < BRAWL_BOSS_ENTRY_FRAMES; k++) out->at[w][k] = clip_trans(cl, j, (f32)(w ? 10 + k : 2 + k), rest);
        }
        if (cl) brawl_clip_free(cl);
        brawl_skeleton_free(&sk);
    } else {
        ok = false;
    }
    // the panel's nodes and its two animations
    if (brawl_skeleton_load(&f.models, BOSS_PANEL, &sk)) {
        out->icon_n = joint_named(&sk, "bossiconN", &ok);
        out->bar_at = joint_named(&sk, "pos00", &ok);
        Vec2 tn = joint_named(&sk, "textN0", &ok), tr = joint_named(&sk, "textR0", &ok), tl = joint_named(&sk, "textL0", &ok);
        out->text_at = (Vec2){ fminf(tr.x, tl.x), tn.y };
        s32 ic = brawl_skeleton_find(&sk, "bossiconN");
        for (s32 a = 0; a < 2 && ic >= 0; a++) {
            const char *nm = a ? BOSS_PANEL "__1" : BOSS_PANEL "__0";
            BrawlBossKey *keys = a ? out->death : out->hit;
            s32 n = a ? BRAWL_BOSS_DEATH_FRAMES : BRAWL_BOSS_HIT_FRAMES;
            u32 cs = 0, ks = 0;
            const u8 *chr = brawl_bres_find(&f.models, "AnmChr(NW4R)", nm, &cs);
            const u8 *clr = brawl_bres_find(&f.models, "AnmClr(NW4R)", nm, &ks);
            const Clip *cl = chr ? brawl_clip_load(&f.models, chr, cs, &sk, NULL) : NULL;
            ok = ok && cl && clr;
            Vec2 rest = { sk.bone[ic].trans.x, sk.bone[ic].trans.y };
            for (s32 fr = 0; fr < n; fr++) {
                BrawlBossKey *k = &keys[fr];
                Vec2 t = clip_trans(cl, ic, (f32)fr, rest);
                k->dx = t.x - rest.x, k->dy = t.y - rest.y, k->sx = sk.bone[ic].scale.x, k->sy = sk.bone[ic].scale.y;
                for (u32 i = 0; cl && i < cl->ntracks; i++) {
                    const AnimTrack *tr2 = &cl->tracks[i];
                    if (tr2->joint != ic) continue;
                    if (tr2->channel == SM_CH_SCA_X) k->sx = anim_track_eval(tr2, (f32)fr);
                    else if (tr2->channel == SM_CH_SCA_Y) k->sy = anim_track_eval(tr2, (f32)fr);
                }
                u8 col[4] = { 255, 255, 255, 255 };
                clr0_color(&f.models, clr, "lambert42", 0, fr, col);   // (the frame's alpha; the icon's konst alpha fades the same)
                k->alpha = col[3];
            }
            if (cl) brawl_clip_free(cl);
        }
        brawl_skeleton_free(&sk);
    } else {
        ok = false;
    }
    // the images' extents: the panel's from bossiconN, the bar's from its leftN at full length
    Vec2 lo, hi;
    if (raster_model(&f, BOSS_PANEL, -1, 0.0F, NULL, 0, &lo, &hi, NULL)) {
        out->img0 = (Vec2){ lo.x - out->icon_n.x, lo.y - out->icon_n.y };
        out->img1 = (Vec2){ hi.x - out->icon_n.x, hi.y - out->icon_n.y };
    } else {
        ok = false;
    }
    if (brawl_skeleton_load(&f.models, BOSS_BAR, &sk)) {
        s32 rn = brawl_skeleton_find(&sk, "rightN");
        Vec2 left = joint_named(&sk, "leftN", &ok);
        if (rn >= 0 && raster_model(&f, BOSS_BAR, rn, BRAWL_BOSS_BAR_FULL, NULL, 0, &lo, &hi, NULL)) {
            out->bar_y0 = lo.y - left.y, out->bar_y1 = hi.y - left.y;
            out->cap_l = left.x - lo.x, out->cap_r = hi.x - (left.x + BRAWL_BOSS_BAR_FULL);
        } else {
            ok = false;
        }
        brawl_skeleton_free(&sk);
    } else {
        ok = false;
    }
    adv_close(&f);
    return ok;
}

bool brawl_boss_panel_image(s32 kind, s32 frame, RmImage *out)
{
    memset(out, 0, sizeof *out);
    if (frame < 0 || frame > BRAWL_BOSS_DEFEAT_LOOK) return false;
    RmImage icon;
    if (!card_load_prefix(kind, "AdvMenuBoss.", &icon)) return false;
    AdvFile f;
    bool ok = false;
    if (adv_open(&f)) {
        RastMat mats[2] = { { "lambert42", NULL, { 0, 0, 0 } }, { "lambert40", &icon, { 0, 0, 0 } } };
        if (frame < BRAWL_BOSS_HIT_FRAMES) boss_konst(&f, frame, mats[0].konst, mats[1].konst);
        ok = raster_model(&f, BOSS_PANEL, -1, 0.0F, mats, 2, NULL, NULL, out);
        adv_close(&f);
    }
    rm_image_free(&icon);
    return ok;
}

bool brawl_boss_bar_image(s32 piece, RmImage *out)
{
    memset(out, 0, sizeof *out);
    if (piece < 0 || piece > 2) return false;
    AdvFile f;
    if (!adv_open(&f)) return false;
    BrawlSkeleton sk;
    bool ok = false;
    RmImage whole;
    memset(&whole, 0, sizeof whole);
    Vec2 lo, hi;
    if (brawl_skeleton_load(&f.models, BOSS_BAR, &sk)) {
        s32 rn = brawl_skeleton_find(&sk, "rightN"), ln = brawl_skeleton_find(&sk, "leftN");
        if (rn >= 0 && ln >= 0 && raster_model(&f, BOSS_BAR, rn, BRAWL_BOSS_BAR_FULL, NULL, 0, &lo, &hi, &whole)) {
            // the columns at leftN and rightN cut it (the rim's ends keep their size, the middle stretches: the game's vertices are on
            // those two nodes)
            f32 lx = joint_at(&sk, ln).x;
            s32 c0 = (s32)lroundf((lx - lo.x) * BOSS_PX), c1 = (s32)lroundf((lx + BRAWL_BOSS_BAR_FULL - lo.x) * BOSS_PX);
            if (c0 < 1) c0 = 1;
            if (c1 > (s32)whole.w - 1) c1 = (s32)whole.w - 1;
            s32 a = piece == 0 ? 0 : piece == 1 ? c0 : c1, b = piece == 0 ? c0 : piece == 1 ? c1 : (s32)whole.w;
            if (b > a) {
                out->w = (u16)(b - a), out->h = whole.h;
                out->rgba = malloc((size_t)out->w * out->h * 4);
                for (u32 y = 0; out->rgba && y < whole.h; y++)
                    memcpy(out->rgba + (size_t)y * out->w * 4, whole.rgba + ((size_t)y * whole.w + (size_t)a) * 4, (size_t)out->w * 4);
                ok = out->rgba != NULL;
            }
        }
        brawl_skeleton_free(&sk);
    }
    rm_image_free(&whole);
    adv_close(&f);
    if (!ok) memset(out, 0, sizeof *out);
    return ok;
}
