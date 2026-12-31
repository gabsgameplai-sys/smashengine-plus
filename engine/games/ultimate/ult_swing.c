// ult_swing.c — Ultimate's swing bones, render side only (ult_swing.h). Render-side math (libm), never sim code.
#include "ult_swing.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_fs.h"
#include "ult_hash.h"
#include "ult_model.h"
#include "ult_prc.h"

// The step's scales (claim ult.swing.solver, fitted by eye to Eden shots of the gfx_cloth_* scenarios; the game's own are in the
// unlifted solver): per tick the velocity is kept 1 / (1 + airresistance x K_AIR), the tip is pulled goalstrength x K_GOAL of the way to
// its animated place (at most all of it), and gravity is fallspeedscale x localgravity x K_GRAV world units a tick squared.
static f32 K_AIR = 0.1F, K_GOAL = 1.0F / 600.0F, K_GRAV = 0.08F;
// At most this share of the velocity is kept a tick, whatever the airresistance: a chain with none (Sora's keychain: airresistance 0, goalstrength 1,
// localgravity 0.1 .. 0.4) otherwise swings for ever, where the game's hangs straight down from the pommel and settles (PT1230b, the 2026-12-30 playtest's
// Sora note 1; sidebyside gfx_cloth_trail 300 .. 470). SM_ULT_SWING_KEEPMAX overrides it, for fitting.
static f32 K_KEEP = 0.9F;
static bool s_nolimit, s_nocoll, s_noblend;   // SM_ULT_SWING_NOLIMIT / _NOCOLL: without the angle limits / the colliders (comparisons)
static void swing_tune(void)   // SM_ULT_SWING_K="air,goal,grav": the scales, for fitting
{
    static bool done;
    if (done) return;
    done = true;
    s_nolimit = getenv("SM_ULT_SWING_NOLIMIT") != NULL;
    const char *s = getenv("SM_ULT_SWING_K");
    if (s) sscanf(s, "%f,%f,%f", &K_AIR, &K_GOAL, &K_GRAV);
    if ((s = getenv("SM_ULT_SWING_KEEPMAX"))) K_KEEP = (f32)atof(s);
}
#define MAX_CHAIN 64     // joints a chain
#define MAX_NODE_COLL 24 // colliders a joint

enum { SC_SPHERE, SC_CAPSULE, SC_ELLIPSOID, SC_PLANE };

typedef struct SwColl {
    u64 name;
    u8 kind;
    s16 b0, b1;              // its bones (b1: a capsule's end)
    f32 c0[3], c1[3];        // offsets in their frames (the ellipsoid's / sphere's centre, the capsule's ends)
    f32 r0, r1;              // radii (the capsule's at either end)
    f32 inv[3][3];           // the ellipsoid's local -> unit sphere (rotation then 1 / scale), in the bone's frame
    f32 n[3], dist;          // the plane's normal in the bone's frame and its distance along it
} SwColl;

typedef struct SwNode {
    s16 bone, parent;        // model bones: the joint and the one it hangs from
    f32 tip[3];              // the segment's end in the joint's frame (its next joint's rest offset)
    f32 air, goal, grav, rtip;
    f32 lim[4];              // min / max angle about y, about z (radians); a range of 360 degrees or more is free
    u16 coll0, ncoll;        // colliders: desc->cidx[coll0 ..]
} SwNode;

typedef struct SwChain { u16 first, n; } SwChain;
typedef struct SwConn { u16 a, b; f32 len; } SwConn;   // two nodes' tips held within len (model units)

typedef struct SwBlend {      // one motion's (swingblend.prc) per node: the physics' share, the forces
    u64 anim;
    f32 *rate;
    u8 *flags;                // 1 gravity, 2 angle limit, 4 collision
} SwBlend;

struct UltSwingDesc {
    u32 nnodes, nchains, ncoll, ncidx, nconn, nblend;
    SwNode *node;
    SwChain *chain;
    SwColl *coll;
    u16 *cidx;
    SwConn *conn;
    SwBlend *blend;
    u32 nbones;
    s16 *parent;              // [nbones] the model's parents (parents come first)
    u16 *node_of;             // [nbones] node index + 1, 0 none
};

struct UltSwing {
    const UltSwingDesc *d;
    bool ok;
    u32 tick;
    u32 n;
    f32 (*p)[3], (*pp)[3];    // each node's tip: this tick's place and the last
    f32 (*q0)[4], (*q1)[4];   // each node's turn off the animated pose: the last tick's and this tick's (x, y, z, w)
    RmMtx34 *anchor;          // each chain's anchor joint (the first node's parent) as last seen
};

// ---- small vector / matrix helpers (RmMtx34: rows, the fourth column the place) ----------------------------------------------------
static void xf_point(const RmMtx34 *m, const f32 v[3], f32 o[3])
{
    for (int r = 0; r < 3; r++) o[r] = m->m[r][0] * v[0] + m->m[r][1] * v[1] + m->m[r][2] * v[2] + m->m[r][3];
}
static void xf_dir(const RmMtx34 *m, const f32 v[3], f32 o[3])
{
    for (int r = 0; r < 3; r++) o[r] = m->m[r][0] * v[0] + m->m[r][1] * v[1] + m->m[r][2] * v[2];
}
static f32 dot3(const f32 a[3], const f32 b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static f32 len3(const f32 a[3]) { return sqrtf(dot3(a, a)); }
static RmMtx34 m_mul(const RmMtx34 *a, const RmMtx34 *b)
{
    RmMtx34 o;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) o.m[r][c] = a->m[r][0] * b->m[0][c] + a->m[r][1] * b->m[1][c] + a->m[r][2] * b->m[2][c] + (c == 3 ? a->m[r][3] : 0.0F);
    return o;
}
static f32 det3(const RmMtx34 *a)
{
    return a->m[0][0] * (a->m[1][1] * a->m[2][2] - a->m[1][2] * a->m[2][1]) - a->m[0][1] * (a->m[1][0] * a->m[2][2] - a->m[1][2] * a->m[2][0]) +
           a->m[0][2] * (a->m[1][0] * a->m[2][1] - a->m[1][1] * a->m[2][0]);
}
static RmMtx34 m_inv(const RmMtx34 *a)
{
    RmMtx34 o;
    f32 d = det3(a);
    f32 id = fabsf(d) > 1e-12F ? 1.0F / d : 0.0F;
    o.m[0][0] = (a->m[1][1] * a->m[2][2] - a->m[1][2] * a->m[2][1]) * id;
    o.m[0][1] = (a->m[0][2] * a->m[2][1] - a->m[0][1] * a->m[2][2]) * id;
    o.m[0][2] = (a->m[0][1] * a->m[1][2] - a->m[0][2] * a->m[1][1]) * id;
    o.m[1][0] = (a->m[1][2] * a->m[2][0] - a->m[1][0] * a->m[2][2]) * id;
    o.m[1][1] = (a->m[0][0] * a->m[2][2] - a->m[0][2] * a->m[2][0]) * id;
    o.m[1][2] = (a->m[0][2] * a->m[1][0] - a->m[0][0] * a->m[1][2]) * id;
    o.m[2][0] = (a->m[1][0] * a->m[2][1] - a->m[1][1] * a->m[2][0]) * id;
    o.m[2][1] = (a->m[0][1] * a->m[2][0] - a->m[0][0] * a->m[2][1]) * id;
    o.m[2][2] = (a->m[0][0] * a->m[1][1] - a->m[0][1] * a->m[1][0]) * id;
    for (int r = 0; r < 3; r++) o.m[r][3] = -(o.m[r][0] * a->m[0][3] + o.m[r][1] * a->m[1][3] + o.m[r][2] * a->m[2][3]);
    return o;
}
// The turn taking unit u to unit v (a quaternion x, y, z, w)
static void q_between(const f32 u[3], const f32 v[3], f32 q[4])
{
    f32 c[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
    f32 w = 1.0F + dot3(u, v);
    if (w < 1e-6F) {   // (opposite: half a turn about any axis normal to u)
        f32 a[3] = { 0.0F, -u[2], u[1] };
        if (dot3(a, a) < 1e-6F) a[0] = -u[2], a[1] = 0.0F, a[2] = u[0];
        f32 l = len3(a);
        q[0] = a[0] / l, q[1] = a[1] / l, q[2] = a[2] / l, q[3] = 0.0F;
        return;
    }
    f32 l = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + w * w);
    q[0] = c[0] / l, q[1] = c[1] / l, q[2] = c[2] / l, q[3] = w / l;
}
static void q_nlerp(const f32 a[4], const f32 b[4], f32 t, f32 o[4])
{
    f32 s = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0.0F ? -1.0F : 1.0F, l = 0.0F;
    for (int k = 0; k < 4; k++) o[k] = a[k] + (b[k] * s - a[k]) * t, l += o[k] * o[k];
    l = l > 0.0F ? 1.0F / sqrtf(l) : 0.0F;
    for (int k = 0; k < 4; k++) o[k] *= l;
}
static void q_mat(const f32 q[4], f32 r[3][3])
{
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    r[0][0] = 1 - 2 * (y * y + z * z), r[0][1] = 2 * (x * y - z * w), r[0][2] = 2 * (x * z + y * w);
    r[1][0] = 2 * (x * y + z * w), r[1][1] = 1 - 2 * (x * x + z * z), r[1][2] = 2 * (y * z - x * w);
    r[2][0] = 2 * (x * z - y * w), r[2][1] = 2 * (y * z + x * w), r[2][2] = 1 - 2 * (x * x + y * y);
}
// m turned by q about its own place
static void turn_about(RmMtx34 *m, const f32 q[4])
{
    f32 r[3][3];
    q_mat(q, r);
    RmMtx34 o = *m;
    for (int i = 0; i < 3; i++)
        for (int c = 0; c < 3; c++) o.m[i][c] = r[i][0] * m->m[0][c] + r[i][1] * m->m[1][c] + r[i][2] * m->m[2][c];
    *m = o;
}

// ---- the data ------------------------------------------------------------------------------------------------------------------------
static UltPrc *read_prc(UltFs *fs, const char *path)
{
    u32 n = 0;
    u8 *b = ult_fs_read(fs, path, &n);
    if (!b) return NULL;
    UltPrc *p = calloc(1, sizeof *p);
    char err[128];
    bool ok = p && ult_prc_parse(b, n, p, err, sizeof err);
    free(b);
    if (!ok) {
        free(p);
        return NULL;
    }
    return p;
}
static f32 pf(const UltParam *st, const char *k, f32 def)
{
    const UltParam *p = ult_prc_getn(st, k);
    return p && p->type != ULT_P_STRUCT && p->type != ULT_P_LIST && p->type != ULT_P_NONE ? ult_prc_num(p) : def;
}
static u64 ph(const UltParam *st, const char *k)
{
    const UltParam *p = ult_prc_getn(st, k);
    return p && p->type == ULT_P_HASH ? p->h : 0;
}
static s16 bone_of(const UltModel *m, u64 h)
{
    if (!h) return -1;
    for (u32 b = 0; b < m->nbones; b++)
        if (m->bone[b].hash == h) return (s16)b;
    return -1;
}
static void local_t(const UltModel *m, s16 b, f32 o[3]) { o[0] = m->bone[b].local.m[0][3], o[1] = m->bone[b].local.m[1][3], o[2] = m->bone[b].local.m[2][3]; }

static void euler_xyz(const f32 deg[3], f32 r[3][3])   // (rx then ry then rz: R = Rz Ry Rx)
{
    const f32 k = 3.14159265F / 180.0F;
    f32 cx = cosf(deg[0] * k), sx = sinf(deg[0] * k), cy = cosf(deg[1] * k), sy = sinf(deg[1] * k), cz = cosf(deg[2] * k), sz = sinf(deg[2] * k);
    r[0][0] = cy * cz, r[0][1] = sx * sy * cz - cx * sz, r[0][2] = cx * sy * cz + sx * sz;
    r[1][0] = cy * sz, r[1][1] = sx * sy * sz + cx * cz, r[1][2] = cx * sy * sz - sx * cz;
    r[2][0] = -sy, r[2][1] = sx * cy, r[2][2] = cx * cy;
}

static void load_colls(UltSwingDesc *d, const UltParam *root, const UltModel *m)
{
    static const char *const kLists[] = { "spheres", "ovals", "ellipsoids", "capsules", "planes" };
    u32 cap = 0;
    for (u32 li = 0; li < 5; li++) {
        const UltParam *l = ult_prc_getn(root, kLists[li]);
        cap += l && l->type == ULT_P_LIST ? l->n : 0;
    }
    d->coll = calloc(cap ? cap : 1, sizeof *d->coll);
    for (u32 li = 0; li < 5; li++) {
        const UltParam *l = ult_prc_getn(root, kLists[li]);
        if (!l || l->type != ULT_P_LIST) continue;
        for (u32 i = 0; i < l->n; i++) {
            const UltParam *s = ult_prc_at(l, i);
            SwColl c;
            memset(&c, 0, sizeof c);
            c.name = ph(s, "name");
            if (li == 0) {   // spheres: bonename, cx cy cz, radius
                c.kind = SC_SPHERE, c.b0 = bone_of(m, ph(s, "bonename"));
                c.c0[0] = pf(s, "cx", 0), c.c0[1] = pf(s, "cy", 0), c.c0[2] = pf(s, "cz", 0), c.r0 = pf(s, "radius", 0);
            } else if (li == 1 || li == 2) {   // ovals / ellipsoids: bonename, cx cy cz, rx ry rz (degrees), sx sy sz
                c.kind = SC_ELLIPSOID, c.b0 = bone_of(m, ph(s, "bonename"));
                c.c0[0] = pf(s, "cx", 0), c.c0[1] = pf(s, "cy", 0), c.c0[2] = pf(s, "cz", 0);
                f32 deg[3] = { pf(s, "rx", 0), pf(s, "ry", 0), pf(s, "rz", 0) }, sc[3] = { pf(s, "sx", 1), pf(s, "sy", 1), pf(s, "sz", 1) }, r[3][3];
                euler_xyz(deg, r);
                for (int a = 0; a < 3; a++)   // inv = S^-1 R^T
                    for (int b = 0; b < 3; b++) c.inv[a][b] = r[b][a] / (sc[a] > 1e-4F ? sc[a] : 1e-4F);
                c.r0 = sc[0] < sc[1] ? (sc[0] < sc[2] ? sc[0] : sc[2]) : (sc[1] < sc[2] ? sc[1] : sc[2]);   // (its smallest half axis: the node's radius in its space)
            } else if (li == 3) {   // capsules: start / end bonename and offsets, radii
                c.kind = SC_CAPSULE, c.b0 = bone_of(m, ph(s, "start_bonename")), c.b1 = bone_of(m, ph(s, "end_bonename"));
                c.c0[0] = pf(s, "start_offset_x", 0), c.c0[1] = pf(s, "start_offset_y", 0), c.c0[2] = pf(s, "start_offset_z", 0);
                c.c1[0] = pf(s, "end_offset_x", 0), c.c1[1] = pf(s, "end_offset_y", 0), c.c1[2] = pf(s, "end_offset_z", 0);
                c.r0 = pf(s, "start_radius", 0), c.r1 = pf(s, "end_radius", 0);
                if (c.b1 < 0) c.b1 = c.b0;
            } else {   // planes: bonename, nx ny nz, distance
                c.kind = SC_PLANE, c.b0 = bone_of(m, ph(s, "bonename"));
                c.n[0] = pf(s, "nx", 0), c.n[1] = pf(s, "ny", 1), c.n[2] = pf(s, "nz", 0), c.dist = pf(s, "distance", 0);
            }
            if (c.b0 >= 0) d->coll[d->ncoll++] = c;
        }
    }
}

static void load_blend(UltSwingDesc *d, UltFs *fs, const char *name, const UltModel *m)
{
    char path[160];
    snprintf(path, sizeof path, "fighter/%s/motion/body/c00/swingblend.prc", name);
    UltPrc *p = read_prc(fs, path);
    if (!p) return;
    d->blend = calloc(p->root.n ? p->root.n : 1, sizeof *d->blend);
    for (u32 i = 0; i < p->root.n; i++) {
        const UltParam *s = &p->root.kid[i];
        if (s->type != ULT_P_STRUCT || p->root.key[i] == ult_hash40("default") || p->root.key[i] == ult_hash40("default_thrown")) continue;
        const UltParam *bl = ult_prc_getn(s, "bones");
        if (!bl || bl->type != ULT_P_LIST) continue;
        SwBlend *b = &d->blend[d->nblend];
        b->anim = p->root.key[i];
        b->rate = malloc(sizeof *b->rate * d->nnodes), b->flags = malloc(d->nnodes);
        for (u32 k = 0; k < d->nnodes; k++) b->rate[k] = 1.0F, b->flags[k] = 7;
        for (u32 j = 0; j < bl->n; j++) {
            const UltParam *e = ult_prc_at(bl, j);
            s16 bone = bone_of(m, ph(e, "name"));
            if (bone < 0 || !d->node_of[bone]) continue;
            u32 k = d->node_of[bone] - 1u;
            b->rate[k] = pf(e, "blend_rate", 1.0F);
            const UltParam *g = ult_prc_getn(e, "enable_gravity"), *a = ult_prc_getn(e, "enable_angle_limit"), *c = ult_prc_getn(e, "enable_collision");
            b->flags[k] = (u8)((!g || g->i ? 1 : 0) | (!a || a->i ? 2 : 0) | (!c || c->i ? 4 : 0));
        }
        d->nblend++;
    }
    ult_prc_free(p);
    free(p);
}

UltSwingDesc *ult_swing_desc_load(UltFs *fs, const char *name, const UltModel *m)
{
    if (!fs || !name || !m || !m->nbones || strchr(name, '/')) return NULL;
    swing_tune();
    char path[160];
    snprintf(path, sizeof path, "fighter/%s/motion/body/c00/swing.prc", name);
    UltPrc *p = read_prc(fs, path);
    if (!p) return NULL;
    const UltParam *sb = ult_prc_getn(&p->root, "swingbones");
    UltSwingDesc *d = calloc(1, sizeof *d);
    d->nbones = m->nbones;
    d->node_of = calloc(m->nbones, sizeof *d->node_of);
    d->parent = malloc(sizeof *d->parent * m->nbones);
    for (u32 b = 0; b < m->nbones; b++) d->parent[b] = (s16)m->bone[b].parent;
    load_colls(d, &p->root, m);
    u32 ccap = 0;
    for (u32 i = 0; sb && sb->type == ULT_P_LIST && i < sb->n; i++) {
        const UltParam *ch = ult_prc_at(sb, i);
        s16 b0 = bone_of(m, ph(ch, "start_bonename")), b1 = bone_of(m, ph(ch, "end_bonename"));
        if (b0 < 0 || b1 < 0) continue;
        s16 list[MAX_CHAIN];
        u32 n = 0;
        for (s16 b = b1; b >= 0 && n < MAX_CHAIN; b = (s16)m->bone[b].parent) {
            list[n++] = b;
            if (b == b0) break;
        }
        if (!n || list[n - 1] != b0) continue;   // (the end does not hang from the start)
        const UltParam *pl = ult_prc_getn(ch, "params");
        d->node = realloc(d->node, sizeof *d->node * (d->nnodes + n));
        d->chain = realloc(d->chain, sizeof *d->chain * (d->nchains + 1));
        SwChain *c = &d->chain[d->nchains++];
        c->first = (u16)d->nnodes, c->n = (u16)n;
        for (u32 k = 0; k < n; k++) {
            s16 b = list[n - 1 - k];
            SwNode *nd = &d->node[d->nnodes++];
            memset(nd, 0, sizeof *nd);
            nd->bone = b, nd->parent = (s16)m->bone[b].parent;
            d->node_of[b] = (u16)(d->nnodes);
            // the segment's end: the next joint of the chain, else the end joint's own child (its _null), else the last segment's length on
            s16 nx = k + 1 < n ? list[n - 2 - k] : -1;
            if (nx < 0)
                for (u32 q = 0; q < m->nbones; q++)
                    if (m->bone[q].parent == b) { nx = (s16)q; break; }
            if (nx >= 0) local_t(m, nx, nd->tip);
            else if (k > 0) memcpy(nd->tip, d->node[d->nnodes - 2].tip, sizeof nd->tip);
            const UltParam *pr = pl && pl->type == ULT_P_LIST && pl->n ? ult_prc_at(pl, k < pl->n ? k : pl->n - 1) : NULL;
            const f32 rad = 3.14159265F / 180.0F;
            nd->air = pr ? pf(pr, "airresistance", 10) : 10, nd->goal = pr ? pf(pr, "goalstrength", 10) : 10;
            nd->grav = pr ? pf(pr, "fallspeedscale", 4) * pf(pr, "localgravity", 1) : 4;
            nd->rtip = pr ? pf(pr, "collisionsizetip", 0) : 0;
            nd->lim[0] = (pr ? pf(pr, "minangley", -180) : -180) * rad, nd->lim[1] = (pr ? pf(pr, "maxangley", 180) : 180) * rad;
            nd->lim[2] = (pr ? pf(pr, "minanglez", -180) : -180) * rad, nd->lim[3] = (pr ? pf(pr, "maxanglez", 180) : 180) * rad;
            const UltParam *cl = pr ? ult_prc_getn(pr, "collisions") : NULL;
            nd->coll0 = (u16)d->ncidx;
            for (u32 j = 0; cl && cl->type == ULT_P_LIST && j < cl->n && nd->ncoll < MAX_NODE_COLL; j++) {
                const UltParam *h = ult_prc_at(cl, j);
                for (u32 q = 0; h && q < d->ncoll; q++)
                    if (d->coll[q].name == h->h) {
                        if (d->ncidx >= ccap) d->cidx = realloc(d->cidx, sizeof *d->cidx * (ccap = ccap * 2 + 32));
                        d->cidx[d->ncidx++] = (u16)q, nd->ncoll++;
                        break;
                    }
            }
        }
    }
    // connections between neighbouring chains' joints (skirts, aprons): the two joints' tips
    const UltParam *cn = ult_prc_getn(&p->root, "connections");
    for (u32 i = 0; cn && cn->type == ULT_P_LIST && i < cn->n; i++) {
        const UltParam *s = ult_prc_at(cn, i);
        s16 a = bone_of(m, ph(s, "start_bonename")), b = bone_of(m, ph(s, "end_bonename"));
        if (a < 0 || b < 0 || !d->node_of[a] || !d->node_of[b]) continue;
        d->conn = realloc(d->conn, sizeof *d->conn * (d->nconn + 1));
        d->conn[d->nconn++] = (SwConn){ (u16)(d->node_of[a] - 1u), (u16)(d->node_of[b] - 1u), pf(s, "length", 0) };
    }
    ult_prc_free(p);
    free(p);
    if (!d->nnodes) {
        ult_swing_desc_free(d);
        return NULL;
    }
    load_blend(d, fs, name, m);
    if (getenv("SM_ULT_SWING_DUMP")) {
        fprintf(stderr, "ult_swing %s: %u chains, %u joints, %u colliders, %u connections, %u motion blends\n", name, d->nchains, d->nnodes, d->ncoll, d->nconn, d->nblend);
        for (u32 c = 0; c < d->nchains; c++) {
            fprintf(stderr, "  chain");
            for (u32 k = 0; k < d->chain[c].n; k++) {
                const SwNode *nd = &d->node[d->chain[c].first + k];
                fprintf(stderr, " %s(%.2f,%.2f,%.2f a%.0f g%.0f f%.1f c%u)", m->bone[nd->bone].name, (double)nd->tip[0], (double)nd->tip[1], (double)nd->tip[2], (double)nd->air,
                        (double)nd->goal, (double)nd->grav, nd->ncoll);
            }
            fprintf(stderr, "\n");
        }
    }
    return d;
}

void ult_swing_desc_free(UltSwingDesc *d)
{
    if (!d) return;
    for (u32 i = 0; i < d->nblend; i++) free(d->blend[i].rate), free(d->blend[i].flags);
    free(d->blend), free(d->node), free(d->chain), free(d->coll), free(d->cidx), free(d->conn), free(d->node_of), free(d->parent), free(d);
}

u32 ult_swing_desc_nodes(const UltSwingDesc *d) { return d ? d->nnodes : 0; }

UltSwing *ult_swing_new(void) { return calloc(1, sizeof(UltSwing)); }

void ult_swing_free(UltSwing *h)
{
    if (!h) return;
    free(h->p), free(h->pp), free(h->q0), free(h->q1), free(h->anchor), free(h);
}

// ---- the step ------------------------------------------------------------------------------------------------------------------------
static f32 world_scale(const RmMtx34 *m) { return sqrtf(m->m[0][0] * m->m[0][0] + m->m[1][0] * m->m[1][0] + m->m[2][0] * m->m[2][0]); }

static void push_out(const UltSwingDesc *d, const SwNode *nd, const RmMtx34 *world, f32 x[3])
{
    for (u32 j = 0; j < nd->ncoll; j++) {
        const SwColl *c = &d->coll[d->cidx[nd->coll0 + j]];
        const RmMtx34 *b0 = &world[c->b0];
        const f32 s = world_scale(b0);
        if (c->kind == SC_SPHERE || c->kind == SC_CAPSULE) {
            f32 a[3], q[3], r = c->r0;
            xf_point(b0, c->c0, a);
            if (c->kind == SC_CAPSULE) {
                f32 e[3], ab[3], ax[3];
                xf_point(&world[c->b1], c->c1, e);
                for (int k = 0; k < 3; k++) ab[k] = e[k] - a[k], ax[k] = x[k] - a[k];
                f32 l2 = dot3(ab, ab), t = l2 > 1e-8F ? dot3(ax, ab) / l2 : 0.0F;
                t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
                for (int k = 0; k < 3; k++) a[k] += ab[k] * t;
                r = c->r0 + (c->r1 - c->r0) * t;
            }
            r = (r + nd->rtip) * s;
            for (int k = 0; k < 3; k++) q[k] = x[k] - a[k];
            f32 l = len3(q);
            if (l < r && l > 1e-6F)
                for (int k = 0; k < 3; k++) x[k] = a[k] + q[k] * (r / l);
        } else if (c->kind == SC_ELLIPSOID) {
            RmMtx34 ib = m_inv(b0);
            f32 lx[3], u[3];
            xf_point(&ib, x, lx);
            for (int k = 0; k < 3; k++) lx[k] -= c->c0[k];
            for (int a = 0; a < 3; a++) u[a] = c->inv[a][0] * lx[0] + c->inv[a][1] * lx[1] + c->inv[a][2] * lx[2];
            f32 l = len3(u), r = 1.0F + (c->r0 > 1e-4F ? nd->rtip / c->r0 : 0.0F);
            if (l < r && l > 1e-6F) {
                for (int k = 0; k < 3; k++) u[k] *= r / l;
                // back: local = R S u + c
                f32 su[3], rr[3][3];
                for (int a = 0; a < 3; a++) {   // (inv = S^-1 R^T: R S = inv^-1, built from inv's rows)
                    f32 n2 = c->inv[a][0] * c->inv[a][0] + c->inv[a][1] * c->inv[a][1] + c->inv[a][2] * c->inv[a][2];
                    f32 sa = n2 > 1e-12F ? 1.0F / sqrtf(n2) : 0.0F;   // (row a of inv is R^T's row a / s_a)
                    su[a] = u[a] * sa;
                    for (int b = 0; b < 3; b++) rr[b][a] = c->inv[a][b] * sa;   // R's column a
                }
                f32 o[3];
                for (int a = 0; a < 3; a++) o[a] = rr[a][0] * su[0] + rr[a][1] * su[1] + rr[a][2] * su[2] + c->c0[a];
                xf_point(b0, o, x);
            }
        } else {   // plane: the tip stays on the side the normal points to, distance away from the joint
            f32 n[3], o[3];
            xf_dir(b0, c->n, n);
            f32 nl = len3(n);
            if (nl < 1e-6F) continue;
            for (int k = 0; k < 3; k++) n[k] /= nl, o[k] = x[k] - b0->m[k][3];
            f32 sd = dot3(o, n) - c->dist * s, r = nd->rtip * s;
            if (sd < r)
                for (int k = 0; k < 3; k++) x[k] += n[k] * (r - sd);
        }
    }
}

// The angle limits about the joint's y and z, measured from the animated direction (tip) in the joint's frame
static void limit(const SwNode *nd, const RmMtx34 *F, const f32 o[3], f32 x[3])
{
    if (nd->lim[1] - nd->lim[0] >= 6.2831F && nd->lim[3] - nd->lim[2] >= 6.2831F) return;
    RmMtx34 iF = m_inv(F);
    f32 v[3], dl[3];
    for (int k = 0; k < 3; k++) v[k] = x[k] - o[k];
    f32 lw = len3(v);
    xf_dir(&iF, v, dl);
    const f32 *t = nd->tip;
    f32 az0 = atan2f(t[1], t[0]), ay0 = atan2f(-t[2], sqrtf(t[0] * t[0] + t[1] * t[1]));
    f32 az = atan2f(dl[1], dl[0]) - az0, ay = atan2f(-dl[2], sqrtf(dl[0] * dl[0] + dl[1] * dl[1])) - ay0;
    while (az > 3.14159265F) az -= 6.2831853F;
    while (az < -3.14159265F) az += 6.2831853F;
    f32 cz = az < nd->lim[2] ? nd->lim[2] : az > nd->lim[3] ? nd->lim[3] : az, cy = ay < nd->lim[0] ? nd->lim[0] : ay > nd->lim[1] ? nd->lim[1] : ay;
    if (cz == az && cy == ay) return;
    az = cz + az0, ay = cy + ay0;
    f32 nl[3] = { cosf(ay) * cosf(az), cosf(ay) * sinf(az), -sinf(ay) }, nw[3];
    xf_dir(F, nl, nw);
    f32 l = len3(nw);
    if (l < 1e-6F) return;
    for (int k = 0; k < 3; k++) x[k] = o[k] + nw[k] * (lw / l);
}

static void set_len(const f32 o[3], f32 x[3], f32 len)
{
    f32 v[3] = { x[0] - o[0], x[1] - o[1], x[2] - o[2] }, l = len3(v);
    if (l < 1e-6F) return;
    for (int k = 0; k < 3; k++) x[k] = o[k] + v[k] * (len / l);
}

static void restart(UltSwing *h, const UltSwingDesc *d, const RmMtx34 *world)
{
    for (u32 i = 0; i < d->nnodes; i++) {
        xf_point(&world[d->node[i].bone], d->node[i].tip, h->p[i]);
        memcpy(h->pp[i], h->p[i], sizeof h->p[i]);
        h->q0[i][0] = h->q0[i][1] = h->q0[i][2] = 0.0F, h->q0[i][3] = 1.0F;
        memcpy(h->q1[i], h->q0[i], sizeof h->q0[i]);
    }
    for (u32 c = 0; c < d->nchains; c++) {
        s16 pa = d->node[d->chain[c].first].parent;
        h->anchor[c] = pa >= 0 ? world[pa] : world[d->node[d->chain[c].first].bone];
    }
}

// A joint hung from its parent as drawn: dw[parent] x (the animated parent's inverse x the animated joint). Bones in order (parents first):
// the swing joints get `turn` (the node index), the others follow a moved parent.
static void follow(const UltSwingDesc *d, const RmMtx34 *world, RmMtx34 *dw, u8 *moved, u32 b)
{
    s16 p = d->parent[b];
    if (p >= 0 && moved[p]) {
        RmMtx34 ip = m_inv(&world[p]), rel = m_mul(&ip, &world[b]);
        dw[b] = m_mul(&dw[p], &rel);
        moved[b] = 1;
    } else dw[b] = world[b];
}

// The turn taking the joint's hung frame F's animated segment onto its tip x
static void aim(const SwNode *nd, RmMtx34 *F, const f32 x[3], f32 rate, f32 q[4])
{
    f32 o[3] = { F->m[0][3], F->m[1][3], F->m[2][3] }, g[3], u[3], v[3];
    xf_point(F, nd->tip, g);
    for (int a = 0; a < 3; a++) u[a] = g[a] - o[a], v[a] = x[a] - o[a];
    f32 lu = len3(u), lv = len3(v);
    q[0] = q[1] = q[2] = 0.0F, q[3] = 1.0F;
    if (lu > 1e-6F && lv > 1e-6F) {
        for (int a = 0; a < 3; a++) u[a] /= lu, v[a] /= lv;
        q_between(u, v, q);
    }
    if (rate < 1.0F) {
        static const f32 id[4] = { 0, 0, 0, 1 };
        q_nlerp(id, q, rate < 0.0F ? 0.0F : rate, q);
    }
    turn_about(F, q);
}

static void swing_step(UltSwing *h, const UltSwingDesc *d, const RmMtx34 *world, u32 nbones, const SwBlend *bl);

// The ticks a draw may find passed since the last one and still step through: a frame that came late (a slow frame, a busy machine, a slow
// build) runs two or more sim ticks before it draws, and the chains take one step per tick with the pose of the tick drawn. Before PT1228 any gap
// restarted the chains at the animated pose: on a build whose frames often took two ticks, the hair, skirts and capes snapped back and fell
// again every few frames (the playtest of 2026-12-28: Peach's skirt "jittering around", Rosalina's and Zelda's hair and skirts "wonky").
// A longer gap (a pause, a seek) or a tick going back (a rollback, a replay's seek) still restarts.
#define SWING_MAX_GAP 8u

void ult_swing_update(UltSwing *h, const UltSwingDesc *d, u32 tick, bool frozen, bool reset, const RmMtx34 *world, u32 nbones, u64 anim)
{
    if (!h || !d || nbones != d->nbones || nbones > 1024) return;
    if (h->d != d || h->n != d->nnodes) {
        free(h->p), free(h->pp), free(h->q0), free(h->q1), free(h->anchor);
        h->n = d->nnodes, h->d = d, h->ok = false;
        h->p = malloc(sizeof *h->p * h->n), h->pp = malloc(sizeof *h->pp * h->n), h->q0 = malloc(sizeof *h->q0 * h->n), h->q1 = malloc(sizeof *h->q1 * h->n);
        h->anchor = malloc(sizeof *h->anchor * (d->nchains ? d->nchains : 1));
    }
    if (h->ok && tick == h->tick && !reset) return;
    if (!h->ok || reset || tick < h->tick || tick - h->tick > (getenv("SM_ULT_SWING_GAP1") ? 1u : SWING_MAX_GAP)) {   // (SM_ULT_SWING_GAP1=1: any gap restarts, as before)
        restart(h, d, world);
        h->ok = true, h->tick = tick;
        return;
    }
    const u32 steps = tick - h->tick;
    h->tick = tick;
    memcpy(h->q0, h->q1, sizeof *h->q0 * h->n);
    if (frozen) return;
    const SwBlend *bl = NULL;
    for (u32 i = 0; anim && !s_noblend && i < d->nblend; i++)
        if (d->blend[i].anim == anim) { bl = &d->blend[i]; break; }
    for (u32 k = 0; k < steps; k++) swing_step(h, d, world, nbones, bl);
}

// One tick of the chains over the pose `world`
static void swing_step(UltSwing *h, const UltSwingDesc *d, const RmMtx34 *world, u32 nbones, const SwBlend *bl)
{
    // the anchors' moves: a turn over (a mirroring fighter's facing) or a jump carries a chain's state with its anchor
    for (u32 c = 0; c < d->nchains; c++) {
        const SwChain *ch = &d->chain[c];
        s16 pa = d->node[ch->first].parent;
        const RmMtx34 *an = &world[pa >= 0 ? pa : d->node[ch->first].bone];
        f32 dx = an->m[0][3] - h->anchor[c].m[0][3], dy = an->m[1][3] - h->anchor[c].m[1][3], dz = an->m[2][3] - h->anchor[c].m[2][3];
        const f32 s = world_scale(an);
        if ((det3(an) < 0.0F) != (det3(&h->anchor[c]) < 0.0F) || dx * dx + dy * dy + dz * dz > (30.0F * s) * (30.0F * s)) {
            RmMtx34 ia = m_inv(&h->anchor[c]), M = m_mul(an, &ia);
            for (u32 k = 0; k < ch->n; k++) {
                f32 t[3];
                xf_point(&M, h->p[ch->first + k], t), memcpy(h->p[ch->first + k], t, sizeof t);
                xf_point(&M, h->pp[ch->first + k], t), memcpy(h->pp[ch->first + k], t, sizeof t);
            }
        }
        h->anchor[c] = *an;
    }
    static RmMtx34 dw[1024];
    static u8 moved[1024];
    memset(moved, 0, nbones);
    for (u32 b = 0; b < nbones; b++) {
        follow(d, world, dw, moved, b);
        if (!d->node_of[b]) continue;
        const u32 i = d->node_of[b] - 1u;
        const SwNode *nd = &d->node[i];
        const u8 fl = bl ? bl->flags[i] : 7;
        RmMtx34 *F = &dw[b];
        f32 o[3] = { F->m[0][3], F->m[1][3], F->m[2][3] }, g[3], x[3];
        xf_point(F, nd->tip, g);
        f32 gl[3] = { g[0] - o[0], g[1] - o[1], g[2] - o[2] }, len = len3(gl);
        const f32 ws = world_scale(F);
        f32 keep = 1.0F / (1.0F + nd->air * K_AIR), pull = nd->goal * K_GOAL;
        keep = keep > K_KEEP ? K_KEEP : keep;
        pull = pull > 1.0F ? 1.0F : pull;
        for (int a = 0; a < 3; a++) x[a] = h->p[i][a] + (h->p[i][a] - h->pp[i][a]) * keep;
        if (fl & 1) x[1] -= nd->grav * K_GRAV * ws;
        for (int a = 0; a < 3; a++) x[a] += (g[a] - x[a]) * pull;
        set_len(o, x, len);
        if ((fl & 2) && !s_nolimit) limit(nd, F, o, x);
        if ((fl & 4) && !s_nocoll) {
            push_out(d, nd, dw, x);
            set_len(o, x, len);
        }
        memcpy(h->pp[i], h->p[i], sizeof x);
        memcpy(h->p[i], x, sizeof x);
        f32 q[4];
        aim(nd, F, x, 1.0F, q);
        moved[b] = 1;
    }
    // the connections: two tips kept within the length (half each way); the lengths again on the next pass
    for (u32 j = 0; j < d->nconn; j++) {
        const SwConn *cn = &d->conn[j];
        f32 *a = h->p[cn->a], *b = h->p[cn->b], v[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        f32 l = len3(v), lim = cn->len * world_scale(&world[d->node[cn->a].bone]);
        if (l > lim && l > 1e-6F) {
            f32 k = 0.5F * (l - lim) / l;
            for (int q = 0; q < 3; q++) a[q] += v[q] * k, b[q] -= v[q] * k;
        }
    }
    // the turns drawn: each joint aimed at its tip from its parent as drawn (the motion's blend rate between the animation and the physics)
    memset(moved, 0, nbones);
    for (u32 b = 0; b < nbones; b++) {
        follow(d, world, dw, moved, b);
        if (!d->node_of[b]) continue;
        const u32 i = d->node_of[b] - 1u;
        RmMtx34 *F = &dw[b];
        f32 o[3] = { F->m[0][3], F->m[1][3], F->m[2][3] }, g[3];
        xf_point(F, d->node[i].tip, g);
        f32 gl[3] = { g[0] - o[0], g[1] - o[1], g[2] - o[2] };
        set_len(o, h->p[i], len3(gl));
        aim(&d->node[i], F, h->p[i], bl ? bl->rate[i] : 1.0F, h->q1[i]);
        moved[b] = 1;
    }
}

void ult_swing_apply(const UltSwing *h, const UltSwingDesc *d, f32 alpha, RmMtx34 *world, u32 nbones)
{
    if (!h || !d || !h->ok || h->d != d || nbones != d->nbones || nbones > 1024) return;
    static RmMtx34 orig[1024];
    static u8 moved[1024];
    memcpy(orig, world, sizeof *orig * nbones);
    memset(moved, 0, nbones);
    for (u32 b = 0; b < nbones; b++) {
        follow(d, orig, world, moved, b);   // (world: the drawn frames so far; orig: the animated)
        if (!d->node_of[b]) continue;
        const u32 i = d->node_of[b] - 1u;
        f32 q[4];
        q_nlerp(h->q0[i], h->q1[i], alpha, q);
        turn_about(&world[b], q);
        moved[b] = 1;
    }
}
