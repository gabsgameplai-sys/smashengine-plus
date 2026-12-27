// ult_stage.c — see ult_stage.h.
#include "ult_stage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_be.h"

const UltStageDef kUltLegalStages[] = {
    { "battlefield", "Battlefield", "battlefield", "battlefield_00.lvd", "battle_field" },
    // FD: its own end_00.lvd holds only four "Floating4Plates" collisions; spawns and blast zone are
    // in the Omega-form file every stage shares. The main floor is in neither: it is the main body
    // of stage/common/shared/param/battle_common.lvd (ult.stage.fd-floor; ult_match.c builds FD so).
    { "fd", "Final Destination", "end", "stage/common/shared/param/end_common.lvd", NULL },
    { "smashville", "Smashville", "animal_village", "xvillage00.lvd", NULL },
    { "town", "Town and City", "animal_city", "village2_00.lvd", NULL },
    { "ps2", "Pokemon Stadium 2", "poke_stadium2", "xstadium_00.lvd", NULL },
    { "kalos", "Kalos Pokemon League", "poke_kalos", "kalos_00.lvd", NULL },
    { "battlefield_s", "Small Battlefield", "battlefield_s", "battlefield_s_00.lvd", NULL },
    { "ps1", "Pokemon Stadium", "poke_stadium", "poke_stadium_00.lvd", NULL },
    { "lylat", "Lylat Cruise", "fox_lylatcruise", "xstarfox_00.lvd", NULL },
    { "unova", "Unova Pokemon League", "poke_unova", "plasma_00.lvd", NULL },
    { "yoshis_story", "Yoshi's Story", "yoshi_cartboard", "yoshi_cartboard_00.lvd", NULL },
    { "greens", "Green Greens", "kirby_greens", "kirby_greens_00.lvd", NULL },
    { "norfair", "Norfair", "metroid_norfair", "xnorfair_00.lvd", NULL },
    // Dream Land (N64): three static drop-through platforms over a solid main body, no moving collision (claim ult.stage.dl-collision)
    { "dreamland", "Dream Land (N64)", "kirby_pupupu64", "pupupuland64_f00.lvd", NULL },
    // The SSB64 / Melee stages Ultimate has its own versions of (PB-U-STG64; research/ultimate/stages.md). Folder names are the game's
    // (claim ult.stage.folders-64melee); each LVD is the stage's normal form.
    { "castle64", "Peach's Castle (64)", "mario_castle64", "peachcastle64_f00.lvd", NULL },
    { "jungle64", "Kongo Jungle (64)", "dk_jungle", "64jungle_00.lvd", NULL },
    { "hyrule64", "Hyrule Castle (64)", "zelda_hyrule", "hyrule64_f00.lvd", NULL },
    { "happytree", "Super Happy Tree", "yoshi_story", "yoshi_story_00.lvd", NULL },
    { "saffron", "Saffron City", "poke_yamabuki", "poke_yamabuki_00.lvd", NULL },
    { "mk64", "Mushroom Kingdom (64)", "mario_past64", "mario_past64_00.lvd", NULL },
    { "fountain", "Fountain of Dreams", "kirby_fountain", "kirby_fountain_00.lvd", NULL },
    { "kongofalls", "Kongo Falls", "dk_waterfall", "dk_waterfall_00.lvd", NULL },
    // The Brawl / Smash 4 stages' Ultimate versions (PB-U-STGBX; stages.md): Yoshi's Island (Brawl), WarioWare, Flat Zone X (gw3_00 is the form
    // the match opens in; gw3_01..04 the others), Boxing Ring (Super Boxing Ring).
    { "yoshis_island", "Yoshi's Island", "yoshi_island", "xcrayon_00.lvd", NULL },
    { "warioware", "WarioWare, Inc.", "wario_madein", "xmadein_00.lvd", NULL },
    { "flatzonex", "Flat Zone X", "flatzonex", "gw3_00.lvd", NULL },
    { "boxing", "Boxing Ring", "punchoutsb", "punchout_00.lvd", NULL },
};
const int kUltNumLegalStages = SM_ARRAY_COUNT(kUltLegalStages);

UltForm ult_stage_form(const char *name, char *base, size_t n)
{
    UltForm f = ULT_FORM_NORMAL;
    size_t len = name ? strlen(name) : 0;
    const char *colon = name ? strchr(name, ':') : NULL;
    if (colon) {
        len = (size_t)(colon - name);
        f = !strcmp(colon + 1, "battle") ? ULT_FORM_BATTLE : !strcmp(colon + 1, "end") ? ULT_FORM_END : ULT_FORM_NORMAL;
    }
    // the game's own spelling too: StageID battle_<folder> is the Battlefield form, end_<folder> the Omega form (names.rs; the scenarios'
    // `stage` line is shared with the probe, which takes the StageID's name)
    if (!colon && name) {
        const bool b = !strncmp(name, "battle_", 7), e = !strncmp(name, "end_", 4);
        const char *rest = name + (b ? 7 : 4);
        for (int i = 0; (b || e) && i < kUltNumLegalStages; i++)
            if (!strcmp(rest, kUltLegalStages[i].folder) || !strcmp(rest, kUltLegalStages[i].id)) {
                if (base && n) snprintf(base, n, "%s", rest);
                return b ? ULT_FORM_BATTLE : ULT_FORM_END;
            }
    }
    if (base && n) snprintf(base, n, "%.*s", (int)len, name ? name : "");
    return f;
}

const char *ult_stage_base(const char *name)
{
    static char ring[8][48];
    static unsigned next;
    char *b = ring[next++ & 7];
    ult_stage_form(name, b, sizeof ring[0]);
    return b;
}

const UltStageDef *ult_stage_def(const char *s)
{
    char id[48];
    ult_stage_form(s, id, sizeof id);
    for (int i = 0; i < kUltNumLegalStages; i++)
        if (!strcmp(id, kUltLegalStages[i].id) || !strcmp(id, kUltLegalStages[i].folder)) return &kUltLegalStages[i];
    return NULL;
}

bool ult_stage_form_lvd(const UltStageDef *def, UltForm form, char *out, size_t n)
{
    if (form != ULT_FORM_BATTLE) return false;
    // Final Destination has no battle folder: its Battlefield form is the shared body with the three plates (claim ult.stage.form-battle)
    if (!strcmp(def->folder, "end")) return snprintf(out, n, "stage/common/shared/param/battle_common.lvd") < (int)n;
    // Battlefield and Small Battlefield are themselves the Battlefield form (no battle folder: their normal LVD is the shared shape)
    if (!strcmp(def->folder, "battlefield") || !strcmp(def->folder, "battlefield_s"))
        return snprintf(out, n, "stage/%s/normal/param/%s", def->folder, def->lvd) < (int)n;
    return snprintf(out, n, "stage/%s/battle/param/%s", def->folder, def->lvd) < (int)n;
}

// --- reader -------------------------------------------------------------------------------------

typedef struct Rd { const u8 *d; u32 n, p; bool bad; UltStageInfo *info; } Rd;

static bool need(Rd *r, u32 k) { if (r->p + k > r->n) r->bad = true; return !r->bad; }
static u8 rb(Rd *r) { return need(r, 1) ? r->d[r->p++] : 0; }
static u32 ru(Rd *r) { if (!need(r, 4)) return 0; u32 v = be_u32(r->d + r->p); r->p += 4; return v; }
static f32 rf(Rd *r) { if (!need(r, 4)) return 0; f32 v = be_f32(r->d + r->p); r->p += 4; return v; }
static u64 rq(Rd *r) { u64 hi = ru(r); return hi << 32 | ru(r); }
static void skip(Rd *r, u32 k) { if (need(r, k)) r->p += k; }

static bool version(Rd *r, u8 v, u8 lo, u8 hi)
{
    if (v < lo || v > hi) { if (!r->bad) r->info->unknown_versions++; r->bad = true; }
    return !r->bad;
}

static void fixed_string(Rd *r, u32 n, char *out, size_t outn)
{
    version(r, rb(r), 1, 1);
    if (!need(r, n)) return;
    if (out) {
        size_t k = 0;
        while (k < n && k + 1 < outn && r->d[r->p + k]) out[k] = (char)r->d[r->p + k], k++;
        out[k] = 0;
    }
    r->p += n;
}

static Vec2 vec2(Rd *r) { version(r, rb(r), 1, 1); Vec2 v; v.x = rf(r); v.y = rf(r); return v; }
static Vec3 vec3(Rd *r)
{
    version(r, rb(r), 1, 1);
    Vec3 v;
    v.x = rf(r), v.y = rf(r), v.z = rf(r);
    return v;
}

static void meta_info(Rd *r, char *name, size_t n)
{
    version(r, rb(r), 1, 1);
    version(r, rb(r), 1, 1);   // VersionInfo
    skip(r, 8);
    fixed_string(r, 56, name, n);
}

typedef struct Base { char name[57], dynamic[65], joint[65]; Vec3 dyn_off; } Base;

static void base(Rd *r, Base *b)
{
    memset(b, 0, sizeof *b);
    u8 v = rb(r);
    if (!version(r, v, 1, 4)) return;
    meta_info(r, b->name, sizeof b->name);
    fixed_string(r, 64, b->dynamic, sizeof b->dynamic);
    if (v >= 2) b->dyn_off = vec3(r);
    if (v >= 3) {
        rb(r);               // is_dynamic
        version(r, rb(r), 1, 1), ru(r);   // instance id
        vec3(r);             // instance offset
    }
    if (v >= 4) {
        ru(r);               // joint index
        fixed_string(r, 64, b->joint, sizeof b->joint);
    }
}

static u32 array_count(Rd *r)
{
    version(r, rb(r), 1, 1);
    u32 n = ru(r);
    if (n > 100000) r->bad = true;
    return r->bad ? 0 : n;
}

// --- geometry -----------------------------------------------------------------------------------

typedef struct Grow { s32 capv, capl, capo, capp; } Grow;

static void *grow(void *p, s32 *cap, s32 need_n, size_t sz)
{
    if (need_n <= *cap) return p;
    while (*cap < need_n) *cap = *cap ? *cap * 2 : 64;
    return realloc(p, sz * (size_t)*cap);
}

static int kind_from_normal(Vec2 n)
{
    f32 ax = n.x < 0 ? -n.x : n.x, ay = n.y < 0 ? -n.y : n.y;
    if (ay >= ax) return n.y > 0 ? SM_LINE_FLOOR : SM_LINE_CEIL;
    return n.x > 0 ? SM_LINE_RWALL : SM_LINE_LWALL;
}

// Kind overrides: bit 11 floor, bit 10 ceiling (lvd-rs calls them "under" and "upper"; the data says
// otherwise, see ult.stage.kind-bits), bit 8 a +x-facing wall, bit 9 a -x-facing one.
enum { A_RIGHT = 8, A_LEFT = 9, A_CEIL = 10, A_FLOOR = 11, A_THROUGH = 13, A_HANG_L = 14, A_HANG_R = 15 };
#define BIT(f, b) (((f) >> (b)) & 1)

static void add_point(Stage *st, Grow *g, Vec2 p, s32 kind, s32 index)
{
    st->points = grow(st->points, &g->capp, st->npoints + 1, sizeof *st->points);
    st->points[st->npoints++] = (StagePoint){ v3(p.x, p.y, 0), kind, index, kind };
}

static void collision(Rd *r, Stage *st, Grow *g, UltStageInfo *info)
{
    u8 v = rb(r);
    if (!version(r, v, 1, 4)) return;
    Base b;
    if (v == 1) memset(&b, 0, sizeof b), meta_info(r, b.name, sizeof b.name);
    else base(r, &b);
    u32 cflags = ru(r);
    u32 nv = array_count(r);
    Vec2 *pts = malloc(sizeof *pts * (nv ? nv : 1));
    for (u32 i = 0; i < nv; i++) pts[i] = vec2(r);
    u32 nn = array_count(r);
    Vec2 *nrm = malloc(sizeof *nrm * (nn ? nn : 1));
    for (u32 i = 0; i < nn; i++) nrm[i] = vec2(r);
    u32 ncl = array_count(r);
    struct { Vec2 p; f32 lr; s32 seg; } *cl = malloc(sizeof *cl * (ncl ? ncl : 1));
    for (u32 i = 0; i < ncl; i++) {
        u8 cv = rb(r);
        if (!version(r, cv, 1, 3)) break;
        Base cb;
        if (cv >= 2) base(r, &cb);
        cl[i].p = vec2(r);
        cl[i].lr = rf(r);
        cl[i].seg = cv >= 3 ? (s32)ru(r) : -1;
    }
    u32 na = 0;
    struct { u32 material; u64 flags; } *at = NULL;
    if (v >= 3) {
        na = array_count(r);
        at = malloc(sizeof *at * (na ? na : 1));
        for (u32 i = 0; i < na; i++) {
            version(r, rb(r), 1, 1);
            at[i].material = ru(r);
            at[i].flags = rq(r);
        }
    }
    if (v >= 4) {
        u32 ng = array_count(r);
        for (u32 i = 0; i < ng && !r->bad; i++) {
            u8 gv = rb(r);
            if (!version(r, gv, 1, 2)) break;
            Base gb;
            base(r, &gb);
            ru(r);
            fixed_string(r, 64, NULL, 0);
            if (gv >= 2) skip(r, 24);
        }
    }
    if (r->bad) { free(pts); free(nrm); free(cl); free(at); return; }
    info->ncollisions++;
    info->ncliffs += ncl;
    bool through = cflags & 1;
    if (through) info->npass++;
    bool dynamic = (cflags >> 16) & 1;   // bound to the model bone named b.dynamic
    if (dynamic) {
        if (info->ndyn < ULT_STAGE_MAX_DYN) {
            UltStageDyn *dy = &info->dyn[info->ndyn++];
            dy->object = st->nobjects;
            snprintf(dy->bone, sizeof dy->bone, "%s", b.dynamic[0] ? b.dynamic : b.joint);
            snprintf(dy->name, sizeof dy->name, "%s", b.name);
            dy->off = b.dyn_off;
        }
        info->dynamic_collisions++;
    }
    st->objects = grow(st->objects, &g->capo, st->nobjects + 1, sizeof *st->objects);
    s32 obj = st->nobjects++;
    st->objects[obj] = (StageObject){ .binding = dynamic ? obj : -1 };
    s32 nseg = (s32)nv - 1, l0 = st->nlines, v0 = st->nverts;
    bool closed = nv > 2 && pts[0].x == pts[nv - 1].x && pts[0].y == pts[nv - 1].y;
    st->verts = grow(st->verts, &g->capv, st->nverts + 2 * (nseg > 0 ? nseg : 0), sizeof *st->verts);
    st->lines = grow(st->lines, &g->capl, st->nlines + (nseg > 0 ? nseg : 0), sizeof *st->lines);
    // A segment whose stored normal is missing or zero takes the geometric one, (-dy, dx) along the chain, turned outward for a closed shape wound
    // counter-clockwise: Fountain of Dreams' main body has 30 zero normals (claim ult.stage.lvd-zero-normal), which read as ceilings had no floor
    f32 area2 = 0.0F;
    if (closed)
        for (s32 k = 0; k < nseg; k++) area2 += pts[k].x * pts[k + 1].y - pts[k + 1].x * pts[k].y;
    const f32 turn = area2 > 0.0F ? -1.0F : 1.0F;
    for (s32 k = 0; k < nseg; k++) {
        Vec2 a = pts[k], bb = pts[k + 1];
        Vec2 n = (u32)k < nn ? nrm[k] : (Vec2){ 0.0F, 0.0F };
        if (n.x == 0.0F && n.y == 0.0F) {
            n = (Vec2){ -(bb.y - a.y) * turn, (bb.x - a.x) * turn };
            info->zero_normals++;
        }
        u64 fl = (u32)k < na ? at[k].flags : 0;
        u32 material = (u32)k < na ? at[k].material : 0;
        int kn = kind_from_normal(n), kf = -1, nk = 0;
        for (int bit = 0; bit < 4; bit++)
            if (BIT(fl, A_RIGHT + bit)) info->bit_vs_normal[bit][kn]++;
        if (BIT(fl, A_FLOOR)) kf = SM_LINE_FLOOR, nk++;
        if (BIT(fl, A_CEIL)) kf = SM_LINE_CEIL, nk++;
        if (BIT(fl, A_RIGHT)) kf = SM_LINE_RWALL, nk++;
        if (BIT(fl, A_LEFT)) kf = SM_LINE_LWALL, nk++;
        int kind = nk == 1 ? kf : kn;
        if (nk != 1) info->kind_from_normal++;
        else if (kf != kn) info->kind_mismatch++;
        u32 surf = 0;
        if (through || BIT(fl, A_THROUGH)) surf |= SM_SURF_PASS;
        if (BIT(fl, A_HANG_L)) surf |= SM_SURF_LEDGE_L;
        if (BIT(fl, A_HANG_R)) surf |= SM_SURF_LEDGE_R;
        if (surf & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R)) info->nledges++;
        u32 raw = (u32)fl;   // bits 0..31 (bits 32..63 are reserved in every file seen)
        StageVertex *vx = &st->verts[st->nverts];
        vx[0] = (StageVertex){ a, surf, material, raw };
        vx[1] = (StageVertex){ bb, 0, material, raw };
        StageLine *ln = &st->lines[st->nlines];
        memset(ln, 0, sizeof *ln);
        ln->v0 = st->nverts;
        ln->nverts = 2;
        ln->kind = (u8)kind;
        ln->object = obj;
        bool horiz = kind == SM_LINE_FLOOR || kind == SM_LINE_CEIL;
        bool start_low = horiz ? a.x <= bb.x : a.y <= bb.y;
        s32 before = k > 0 ? l0 + k - 1 : (closed ? l0 + nseg - 1 : -1);
        s32 after = k + 1 < nseg ? l0 + k + 1 : (closed ? l0 : -1);
        ln->prev = start_low ? before : after;
        ln->next = start_low ? after : before;
        st->nverts += 2;
        st->nlines++;
        info->nsegments++;
    }
    for (u32 i = 0; i < ncl; i++) {
        s32 s = cl[i].seg;
        if (s < 0 || s >= nseg) { info->cliff_mismatch++; continue; }
        u32 want = cl[i].lr < 0 ? SM_SURF_LEDGE_L : SM_SURF_LEDGE_R;
        if (!(st->verts[v0 + 2 * s].flags & want)) info->cliff_mismatch++;
    }
    free(pts);
    free(nrm);
    free(cl);
    free(at);
}

static bool point(Rd *r, Vec2 *p)
{
    u8 v = rb(r);
    if (!version(r, v, 1, 2)) return false;
    Base b;
    if (v == 1) meta_info(r, b.name, sizeof b.name);
    else base(r, &b);
    *p = vec2(r);
    return !r->bad;
}

static bool region(Rd *r, StageRect *rc)
{
    u8 v = rb(r);
    if (!version(r, v, 1, 2)) return false;
    Base b;
    if (v == 1) meta_info(r, b.name, sizeof b.name);
    else base(r, &b);
    version(r, rb(r), 1, 1);
    rc->left = rf(r), rc->right = rf(r), rc->top = rf(r), rc->bottom = rf(r);
    return !r->bad;
}

bool ult_stage_parse(const u8 *d, u32 size, Stage *st, UltStageInfo *info)
{
    UltStageInfo scratch;
    if (!info) info = &scratch;
    char path[256];
    memcpy(path, info->path, sizeof path);
    memset(info, 0, sizeof *info);
    memcpy(info->path, path, sizeof path);
    memset(st, 0, sizeof *st);
    st->game = "ultimate";
    Rd r = { d, size, 0, false, info };
    if (ru(&r) != 1) return false;
    info->version = rb(&r);
    if (info->version < 1 || info->version > 13) { info->unknown_versions++; return false; }
    version(&r, rb(&r), 1, 1);
    if (!need(&r, 4) || memcmp(d + r.p, "LVD1", 4)) return false;
    r.p += 4;
    Grow g = { 0 };
    u32 nc = array_count(&r);
    for (u32 c = 0; c < nc && !r.bad; c++) collision(&r, st, &g, info);
    for (int sec = 0; sec < 2 && !r.bad; sec++) {
        u32 n = array_count(&r);
        for (u32 i = 0; i < n && !r.bad; i++) {
            Vec2 p;
            if (!point(&r, &p)) break;
            add_point(st, &g, p, sec == 0 ? SM_POINT_SPAWN : SM_POINT_RESPAWN, (s32)i);
            if (sec == 0) info->nspawns++;
            else info->nrespawns++;
        }
    }
    for (int sec = 0; sec < 2 && !r.bad; sec++) {
        u32 n = array_count(&r);
        for (u32 i = 0; i < n && !r.bad; i++) {
            StageRect rc;
            if (!region(&r, &rc)) break;
            if (i == 0 && sec == 0) st->camera = rc, info->have_camera = true;
            if (i == 0 && sec == 1) st->blast = rc, info->have_blast = true;
        }
    }
    if (r.bad) { ult_stage_free(st); return false; }
    for (s32 i = 0; i < st->nverts; i++) {
        Vec2 p = st->verts[i].pos;
        if (i == 0 || p.x < st->bounds.left) st->bounds.left = p.x;
        if (i == 0 || p.x > st->bounds.right) st->bounds.right = p.x;
        if (i == 0 || p.y > st->bounds.top) st->bounds.top = p.y;
        if (i == 0 || p.y < st->bounds.bottom) st->bounds.bottom = p.y;
    }
    stage_finalize(st);
    return true;
}

bool ult_stage_load(UltFs *fs, const UltStageDef *def, const char *lvd, Stage *st, UltStageInfo *info)
{
    UltStageInfo scratch;
    if (!info) info = &scratch;
    memset(info, 0, sizeof *info);
    const char *file = lvd ? lvd : def->lvd;
    if (strchr(file, '/')) snprintf(info->path, sizeof info->path, "%s", file);   // a full archive path
    else snprintf(info->path, sizeof info->path, "stage/%s/normal/param/%s", def->folder, file);
    u32 n;
    u8 *b = ult_fs_read(fs, info->path, &n);
    if (!b) { memset(st, 0, sizeof *st); return false; }
    bool ok = ult_stage_parse(b, n, st, info);
    free(b);
    return ok;
}

void ult_stage_free(Stage *st)
{
    free(st->verts);
    free(st->lines);
    free(st->objects);
    free(st->points);
    memset(st, 0, sizeof *st);
}
