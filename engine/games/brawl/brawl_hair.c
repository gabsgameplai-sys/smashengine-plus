// brawl_hair.c — see brawl_hair.h.
#include "brawl_hair.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_arc.h"
#include "brawl_disc.h"
#include "brawl_files.h"
#include "brawl_fighters.h"
#include "sm_stage.h"

#define BH_MAX_BONES 512
#define BH_MAX_NODES 64
#define BH_MAX_COLL 8

// Constants of the position-based solver (tuned against the emulator, not the game's: divergence brawl.hair.solver).
// The game's step (ph2ndaryWorld::operationGravity, read from the lifted code; claim brawl.hair.pendulum): no velocity, only
// positions. A segment's root follows its parent's tip; its tip stays where it was, is pulled down by 0.098 * mass in world
// units (the float literal at the r2-30516 pool slot, times the body's mass, times 1.0 at normal game speed) and is brought
// back to the segment's length from the root. A follower line (claim brawl.hair.follow-lines) skips the gravity and is drawn part
// of the way from its animated direction to the simulated one. The limits shape the drawn direction, and the drawn segment is then
// written back as the line's state (updateMatrixForMyPosture).
static const f32 kGravity = 0.098F;

// --- a Havok 4.0.0 packfile (big endian), just far enough to read bodies and ragdoll constraints --------------

typedef struct HkFix { u32 src, dst; } HkFix;
typedef struct HkFile {
    const u8 *d;
    u32 size;
    u32 data;            // the __data__ section's absolute start
    HkFix *fix;          // local and global fixups of the data section (pointer at src -> object at dst), by src
    u32 nfix;
    u32 *obj, *cls;      // objects (offset in the data section) and their class name (offset in the names section)
    u32 nobj;
    u32 names;           // the __classnames__ section's absolute start
} HkFile;

static u32 rd32(const u8 *d, u32 o) { return (u32)d[o] << 24 | (u32)d[o + 1] << 16 | (u32)d[o + 2] << 8 | d[o + 3]; }
static f32 rdf(const u8 *d, u32 o)
{
    u32 v = rd32(d, o);
    f32 f;
    memcpy(&f, &v, 4);
    return f;
}

static int fix_cmp(const void *a, const void *b)
{
    u32 x = ((const HkFix *)a)->src, y = ((const HkFix *)b)->src;
    return x < y ? -1 : x > y;
}

static void hk_free(HkFile *f)
{
    free(f->fix);
    free(f->obj);
    free(f->cls);
    memset(f, 0, sizeof *f);
}

static bool hk_open(HkFile *f, const u8 *d, u32 size)
{
    memset(f, 0, sizeof *f);
    if (size < 0x100 || rd32(d, 0) != 0x57E0E057u || rd32(d, 4) != 0x10C0C010u || rd32(d, 0x14) < 2 || rd32(d, 0x14) > 8) return false;
    u32 nsec = rd32(d, 0x14);
    u32 s_abs = 0, s_loc = 0, s_glob = 0, s_virt = 0, s_exp = 0;
    bool have = false;
    for (u32 i = 0; i < nsec; i++) {
        u32 o = 0x40 + 0x30 * i;
        if (o + 0x30 > size) return false;
        const char *name = (const char *)d + o;
        if (!strncmp(name, "__classnames__", 15)) f->names = rd32(d, o + 20);
        if (!strncmp(name, "__data__", 9)) {
            s_abs = rd32(d, o + 20), s_loc = rd32(d, o + 24), s_glob = rd32(d, o + 28), s_virt = rd32(d, o + 32), s_exp = rd32(d, o + 36);
            have = true;
        }
    }
    if (!have || !f->names || s_abs >= size || s_abs + s_exp > size || s_loc > s_glob || s_glob > s_virt || s_virt > s_exp) return false;
    f->d = d;
    f->size = size;
    f->data = s_abs;
    u32 cap = (s_virt - s_loc) / 8 + 8;
    f->fix = malloc(sizeof *f->fix * cap);
    for (u32 p = s_loc; p + 8 <= s_glob && f->nfix < cap; p += 8) {
        u32 a = rd32(d, s_abs + p), b = rd32(d, s_abs + p + 4);
        if (a == 0xFFFFFFFFu) break;
        f->fix[f->nfix++] = (HkFix){ a, b };
    }
    for (u32 p = s_glob; p + 12 <= s_virt && f->nfix < cap; p += 12) {
        u32 a = rd32(d, s_abs + p), b = rd32(d, s_abs + p + 8);
        if (a == 0xFFFFFFFFu) break;
        f->fix[f->nfix++] = (HkFix){ a, b };
    }
    qsort(f->fix, f->nfix, sizeof *f->fix, fix_cmp);
    u32 ocap = (s_exp - s_virt) / 12 + 1;
    f->obj = malloc(sizeof *f->obj * ocap);
    f->cls = malloc(sizeof *f->cls * ocap);
    for (u32 p = s_virt; p + 12 <= s_exp; p += 12) {
        u32 a = rd32(d, s_abs + p), c = rd32(d, s_abs + p + 8);
        if (a == 0xFFFFFFFFu) break;
        f->obj[f->nobj] = a;
        f->cls[f->nobj++] = c;
    }
    return true;
}

// The object `src` points at (offset in the data section), or 0xFFFFFFFF.
static u32 hk_ptr(const HkFile *f, u32 src)
{
    u32 lo = 0, hi = f->nfix;
    while (lo < hi) {
        u32 m = (lo + hi) / 2;
        if (f->fix[m].src < src) lo = m + 1;
        else hi = m;
    }
    return lo < f->nfix && f->fix[lo].src == src ? f->fix[lo].dst : 0xFFFFFFFFu;
}

static const char *hk_class(const HkFile *f, u32 i) { return (const char *)f->d + f->names + f->cls[i]; }

static const char *hk_str(const HkFile *f, u32 src)
{
    u32 t = hk_ptr(f, src);
    if (t == 0xFFFFFFFFu || f->data + t >= f->size) return NULL;
    const char *s = (const char *)f->d + f->data + t;
    return memchr(s, 0, f->size - (f->data + t)) ? s : NULL;
}

// --- the description -----------------------------------------------------------------------------------------

typedef struct HairNode {
    s16 bone;
    u8 sim;                       // a segment that swings (else an anchor on the animated skeleton)
    u8 follow;                    // a follower line: no gravity, drawn `blend` of the way from the animated to the simulated direction
    f32 blend;
    f32 mass;                   // the rigid body's mass: the game's gravity step per tick is kGravity * mass
    f32 cone, pmin, pmax;         // limits against the parent bone's axes (radians): the cone half angle, the plane angle's range
    s8 coll;                      // the sphere its tip is kept out of (BrawlHairDesc.coll), or -1
    f32 radius;                   // the segment's own shape radius (ph2ndaryLine +0x7c)
    u8 ground;                    // its tip is kept on the stage's side of its lines (ph2ndaryLine +0x1f4; off for the capes and Hair[A-D]N)
    s8 copy;                      // a skirt panel drawn as a copy of this node (sameZelda / samePeach), or -1
    u8 pre;                       // under the fighter's pre-collision node: stepped twice a frame (claim brawl.hair.pre-collision)
} HairNode;

// A Havok file's collision sphere (ph2ndaryController +0x2c, ph2ndaryWorld::chCollisionRigidBody's rigid body): the first fixed
// body (mass 0) that is no constraint's parent, e.g. Peach's ragdoll_NeckN. Its centre is its shape's first vertex (a translate
// shape's translation) in the bone's frame; its radius the shape's, times the bone matrix's y scale.
typedef struct HairColl {
    s16 bone;
    Vec3 ofs;
    f32 radius;
} HairColl;

struct BrawlHairDesc {
    u32 nbones;
    u32 nnodes, nsim, npre;
    HairNode node[BH_MAX_NODES];
    HairColl coll[BH_MAX_COLL];
    u32 ncoll;
    s16 *node_of;                 // [nbones] node index or -1
    u8 *affected;                 // [nbones] a node's bone or below one
    s16 *aff;                     // affected bones, ascending
    u32 naff;
    s16 *child1;                  // [nbones] the first child bone (lowest index) or -1
    s16 *parent;                  // [nbones]
};

static bool is_ancestor(const BrawlMdl *m, s32 anc, s32 b)
{
    for (s32 j = m->bone[b].parent, n = 0; j >= 0 && n < 256; j = m->bone[j].parent, n++)
        if (j == anc) return true;
    return false;
}

static s32 body_bone(const BrawlMdl *m, const char *name)
{
    if (!name) return -1;
    if (!strncmp(name, "ragdoll_", 8)) name += 8;
    return brawl_mdl_find_bone(m, name);
}

// One Havok file's chains into d (bodies by name onto bones; constraints onto the child bone).
static void add_file(BrawlHairDesc *d, const BrawlMdl *mdl, const u8 *buf, u32 size)
{
    HkFile f;
    if (!hk_open(&f, buf, size)) return;
    u32 parents[BH_MAX_NODES * 2];   // the bodies some constraint names as its parent (entity B; ph2ndaryLine +0x200 children)
    u32 nparents = 0;
    for (u32 i = 0; i < f.nobj; i++) {
        if (strcmp(hk_class(&f, i), "hkConstraintInstance")) continue;
        u32 pb = hk_ptr(&f, f.obj[i] + 0x18);
        if (pb != 0xFFFFFFFFu && nparents < BH_MAX_NODES * 2) parents[nparents++] = pb;
    }
    s32 coll = -1;
    for (u32 i = 0; i < f.nobj && coll < 0; i++) {
        // ph2ndaryContainer::__ct's last loop: the first line of mass 0 with no children gets +0x1a8 (the collider)
        if (strcmp(hk_class(&f, i), "hkRigidBody")) continue;
        u32 o = f.obj[i];
        if (f.data + o + 0x180 > f.size || rdf(buf, f.data + o + 0x17c) != 0.0F) continue;
        bool parent = false;
        for (u32 k = 0; k < nparents; k++) parent |= parents[k] == o;
        if (parent) continue;
        s32 bone = body_bone(mdl, hk_str(&f, o + 0x10));
        u32 sh = hk_ptr(&f, o + 0x1c);   // hkCdBody's shape
        if (bone < 0 || sh == 0xFFFFFFFFu || f.data + sh + 0x30 > f.size || d->ncoll >= BH_MAX_COLL) break;
        const char *cls = NULL;
        for (u32 k = 0; k < f.nobj; k++)
            if (f.obj[k] == sh) cls = hk_class(&f, k);
        if (!cls) break;
        HairColl *c = &d->coll[d->ncoll];
        *c = (HairColl){ .bone = (s16)bone, .radius = rdf(buf, f.data + sh + 0xc) };   // hkConvexShape::m_radius
        // getFirstVertex (vf38): a sphere's is its centre (0); a translate shape adds its translation (+0x20) to its child's
        if (!strcmp(cls, "hkConvexTranslateShape")) c->ofs = (Vec3){ rdf(buf, f.data + sh + 0x20), rdf(buf, f.data + sh + 0x24), rdf(buf, f.data + sh + 0x28) };
        else if (strcmp(cls, "hkSphereShape")) break;   // (no other collider shape in the vanilla files)
        coll = (s32)d->ncoll++;
    }
    for (u32 i = 0; i < f.nobj; i++) {
        if (strcmp(hk_class(&f, i), "hkConstraintInstance")) continue;
        u32 o = f.obj[i];
        u32 ea = hk_ptr(&f, o + 0x14), eb = hk_ptr(&f, o + 0x18), dat = hk_ptr(&f, o + 0x0C);
        if (ea == 0xFFFFFFFFu || eb == 0xFFFFFFFFu || dat == 0xFFFFFFFFu) continue;
        s32 ba = body_bone(mdl, hk_str(&f, ea + 0x10)), bb = body_bone(mdl, hk_str(&f, eb + 0x10));
        if (ba < 0 || bb < 0 || ba == bb) continue;
        // entity A is the child (its pivot is the origin), B the parent: by the skeleton, either way round
        s32 child = ba, par = bb;
        if (is_ancestor(mdl, ba, bb)) child = bb, par = ba;
        else if (!is_ancestor(mdl, bb, ba)) continue;
        f32 cone = 3.14159265F, pmin = -1.5707964F, pmax = 1.5707964F;
        u32 dend = f.data + dat + 0x140;
        if (dend > f.size) dend = f.size;
        for (u32 a = f.data + dat + 0x90; a + 0x14 <= dend; a += 4) {
            // hkConeLimitConstraintAtom: type 0x0010, enabled, twist axis in A | ref axis in B, measurement mode | min, max, tau
            if (buf[a] == 0x00 && buf[a + 1] == 0x10 && buf[a + 2] == 1) {
                u8 mode = buf[a + 5];
                f32 mn = rdf(buf, a + 8), mx = rdf(buf, a + 12);
                if (mode == 0) cone = mx;
                else if (mode == 1) pmin = mn, pmax = mx;
            }
        }
        s32 nodes[2] = { -1, -1 };
        s32 bones[2] = { par, child };
        for (int k = 0; k < 2; k++) {
            for (u32 n = 0; n < d->nnodes; n++)
                if (d->node[n].bone == bones[k]) nodes[k] = (s32)n;
            if (nodes[k] < 0 && d->nnodes < BH_MAX_NODES) {
                nodes[k] = (s32)d->nnodes++;
                d->node[nodes[k]] = (HairNode){ .bone = (s16)bones[k], .mass = 5.0F, .cone = 3.14159265F, .pmin = -1.5707964F, .pmax = 1.5707964F, .coll = -1, .copy = -1 };
            }
        }
        if (nodes[1] < 0 || d->node[nodes[1]].sim) continue;
        d->node[nodes[1]].sim = 1;
        {   // hkRigidBody's motion keeps the inverse mass at +0x17c (the game reads it with hkMotion::getMass)
            u32 ce = child == ba ? ea : eb;
            f32 inv = f.data + ce + 0x180 <= f.size ? rdf(buf, f.data + ce + 0x17c) : 0.0F;
            if (inv > 0.01F && inv < 10.0F) d->node[nodes[1]].mass = 1.0F / inv;
            // The body's local centre of mass (its motion's hkSweptTransform::m_centerOfMassLocal, +0x130) is not a centre of mass
            // here: ph2ndaryContainer::__ct copies it to the line (+0xc0 x, +0xc4 y) and zeroes the body's. A y other than 0 makes
            // the line a follower (no gravity; drawn at x of the way from the animated direction to the simulated one), claim
            // brawl.hair.follow-lines.
            if (f.data + ce + 0x138 <= f.size) {
                f32 cx = rdf(buf, f.data + ce + 0x130), cy = rdf(buf, f.data + ce + 0x134);
                if (fabsf(cy) >= 9e-05F && cx == cx) {
                    d->node[nodes[1]].follow = 1;
                    d->node[nodes[1]].blend = cx;
                }
            }
        }
        {   // chCollisionRigidBody runs for a line with a friction other than 0 (hkEntity's material +0x60 -> cinfo +0x9c -> line
            // +0xb8) and +0x1f6 set (cleared for the names RBndn* / LBndn*), against its container's collider
            u32 ce = child == ba ? ea : eb;
            const char *nm = mdl->bone[child].name;
            u32 sh = hk_ptr(&f, ce + 0x1c);
            if (f.data + ce + 0x64 <= f.size && rdf(buf, f.data + ce + 0x60) != 0.0F && strncmp(nm, "RBndn", 5) && strncmp(nm, "LBndn", 5) && sh != 0xFFFFFFFFu &&
                f.data + sh + 0x10 <= f.size) {
                d->node[nodes[1]].coll = (s8)coll;
                d->node[nodes[1]].radius = rdf(buf, f.data + sh + 0xc);
            }
        }
        {   // chCollisionGround2 runs for a line with +0x1f4 set: ph2ndaryContainer::__ct clears it for the bodies whose name begins with
            // CMant, RMant, LMant (the capes) or HairAN .. HairDN (Peach's and Zelda's hair; Zelda's second segment is spelled HariBN in
            // the data, so it keeps the floor), the strings at 0x8059dbb0
            static const char *const kNoGround[] = { "CMant", "RMant", "LMant", "HairAN", "HairBN", "HairCN", "HairDN" };
            const char *nm = mdl->bone[child].name;
            d->node[nodes[1]].ground = 1;
            for (u32 k = 0; k < sizeof kNoGround / sizeof *kNoGround; k++)
                if (!strncmp(nm, kNoGround[k], strlen(kNoGround[k]))) d->node[nodes[1]].ground = 0;
        }
        d->node[nodes[1]].cone = cone;
        d->node[nodes[1]].pmin = pmin;
        d->node[nodes[1]].pmax = pmax;
    }
    hk_free(&f);
}

static BrawlHairDesc *hair_finish(BrawlHairDesc *d, const BrawlMdl *mdl)
{
    for (u32 n = 0; n < d->nnodes; n++) d->nsim += d->node[n].sim;
    if (!d->nsim) {
        free(d);
        return NULL;
    }
    u32 nb = d->nbones;
    d->node_of = malloc(sizeof *d->node_of * nb);
    d->affected = calloc(nb, 1);
    d->aff = malloc(sizeof *d->aff * nb);
    d->child1 = malloc(sizeof *d->child1 * nb);
    d->parent = malloc(sizeof *d->parent * nb);
    for (u32 b = 0; b < nb; b++) d->node_of[b] = -1, d->child1[b] = -1, d->parent[b] = (s16)mdl->bone[b].parent;
    for (u32 n = 0; n < d->nnodes; n++) d->node_of[d->node[n].bone] = (s16)n;
    for (s32 b = (s32)nb - 1; b >= 0; b--)
        if (mdl->bone[b].parent >= 0) d->child1[mdl->bone[b].parent] = (s16)b;   // the lowest index ends up last written
    bool ordered = true;
    for (u32 b = 0; b < nb; b++) {
        s32 q = mdl->bone[b].parent;
        if (q >= (s32)b) ordered = false;   // a parent precedes its children, or this does not work
        if ((d->node_of[b] >= 0 && d->node[d->node_of[b]].sim) || (q >= 0 && d->affected[q])) d->affected[b] = 1;   // the swinging bones and what hangs off them
    }
    if (!ordered) {
        brawl_hair_desc_free(d);
        return NULL;
    }
    for (u32 b = 0; b < nb; b++)
        if (d->affected[b]) d->aff[d->naff++] = (s16)b;
    // The skirts' copied panels (ph2ndaryWorld::operationExecute, claim brawl.hair.skirt-copy): ph2ndaryContainer::__ct gives the skirt
    // rings' root lines a code by name (+0x1f0: Zelda's SkirtF3N .. SkirtFL3N 1 .. 8, Peach's SkirtFN3 .. SkirtFLN3 9 .. 16). A root of
    // even code is not stepped; after the step sameZelda (codes 1 -> 2, 3 -> 4, 5 -> 6, 7 -> 8) copies the drawn matrix of the line after
    // the odd root onto the line after the even one, moved by the difference of the two roots' tips, and samePeach does the same for the
    // two lines after them. So the front-right, back-right, back-left and front-left panels swing as the front, right, back and left do.
    static const struct { const char *lead, *copy; u8 depth; } kSame[] = {
        { "SkirtF3N", "SkirtFR3N", 1 }, { "SkirtSR3N", "SkirtBR3N", 1 }, { "SkirtB3N", "SkirtBL3N", 1 }, { "SkirtSL3N", "SkirtFL3N", 1 },
        { "SkirtFN3", "SkirtFRN3", 2 }, { "SkirtSRN3", "SkirtBRN3", 2 }, { "SkirtBN3", "SkirtBLN3", 2 }, { "SkirtSLN3", "SkirtFLN3", 2 },
    };
    for (u32 i = 0; i < sizeof kSame / sizeof *kSame; i++) {
        s32 lb = brawl_mdl_find_bone(mdl, kSame[i].lead), cb = brawl_mdl_find_bone(mdl, kSame[i].copy);
        if (lb < 0 || cb < 0 || d->node_of[lb] < 0 || d->node_of[cb] < 0) continue;
        for (u32 k = 0; k < kSame[i].depth; k++) {
            lb = d->child1[lb], cb = d->child1[cb];
            if (lb < 0 || cb < 0) break;
            s32 ln = d->node_of[lb], cn = d->node_of[cb];
            if (ln < 0 || cn < 0 || !d->node[ln].sim || !d->node[cn].sim) break;
            d->node[cn].copy = (s8)ln;
        }
    }
    return d;
}

BrawlHairDesc *brawl_hair_desc_load(const struct BrawlFs *fs, const struct BrawlFighterFiles *ff, const BrawlMdl *mdl)
{
    if (!fs || !ff || !mdl || !mdl->nbones || mdl->nbones > BH_MAX_BONES) return NULL;
    // R.O.B.'s cord (Bane1N..8N, eight pendulum lines of mass 8.8 .. 6 under 30 degree cones) holds its animated arc from his back to his base in the game's
    // frames (sp_rob_taunt_side, hits_rob_dash's dash attack); our solver let it drop straight down and dangle off his body (the playtest of 2026-12-03: "not
    // attached to the bottom, flails"). What keeps it in the game is not lifted: it is drawn as animated (divergence brawl.rob.cord-animated)
    if (!strcmp(ff->dir, "robot")) return NULL;
    BrawlArtFiles etc;
    if (!brawl_etc_open(fs, ff, &etc)) return NULL;
    BrawlHairDesc *d = calloc(1, sizeof *d);
    d->nbones = mdl->nbones;
    for (u32 i = 0; i < etc.etc.nchildren; i++) {
        const BrawlArcChild *ch = &etc.etc.child[i];
        if (ch->type != 1 || ch->index > 9) continue;   // the fighter's own; the articles' chains (index 12 and up) name other models' bones
        u32 sz;
        u8 *owned;
        const u8 *b = brawl_arc_child_bytes(&etc.etc, i, &sz, &owned);
        if (b && sz > 0x100 && rd32(b, 0) == 0x57E0E057u) add_file(d, mdl, b, sz);
        free(owned);
    }
    brawl_art_files_close(&etc);
    d = hair_finish(d, mdl);
    // The pre-collision node (claim brawl.hair.pre-collision): the fighter's code names one node (soPhysicsModuleImpl::set2ndPreCollisionNode,
    // ph2ndaryController::setAwake) whose line and the lines below it soPhysicsModuleImpl::setUpMtx2ndPreCollision steps once more each
    // frame, in StageObject::processUpdate, before the step every line takes in processHit (call1Line -> operationAwakeExecute ->
    // operationGravity). Zelda's hair, Lucario's tail and Sonic's lower quill hang that much nearer the vertical while they move. The three
    // nodes are what the probe's lines show (+0x1a0 of the line operationAwakeExecute steps); no other fighter's code asks for one.
    static const struct { const char *dir, *bone; } kPre[] = { { "zelda", "HairAN" }, { "lucario", "TailbaseN" }, { "sonic", "DStingNa" } };
    for (u32 k = 0; d && k < sizeof kPre / sizeof kPre[0]; k++) {
        if (strcmp(ff->dir, kPre[k].dir)) continue;
        s32 pb = brawl_mdl_find_bone(mdl, kPre[k].bone);
        for (u32 n = 0; pb >= 0 && n < d->nnodes; n++)
            d->npre += d->node[n].pre = d->node[n].sim && (d->node[n].bone == pb || is_ancestor(mdl, pb, d->node[n].bone));
    }
    return d;
}

// The chains of one Havok file read straight from memory (an item's own: the Rip Stick flower's stalk, ItmCommonBrres child "W"). NULL: none.
BrawlHairDesc *brawl_hair_desc_load_havok(const u8 *bytes, u32 size, const BrawlMdl *mdl)
{
    if (!bytes || !mdl || !mdl->nbones || mdl->nbones > BH_MAX_BONES || size < 0x100 || rd32(bytes, 0) != 0x57E0E057u) return NULL;
    BrawlHairDesc *d = calloc(1, sizeof *d);
    d->nbones = mdl->nbones;
    add_file(d, mdl, bytes, size);
    return hair_finish(d, mdl);
}

void brawl_hair_desc_free(BrawlHairDesc *d)
{
    if (!d) return;
    free(d->node_of);
    free(d->affected);
    free(d->aff);
    free(d->child1);
    free(d->parent);
    free(d);
}

void brawl_hair_desc_dump(const BrawlHairDesc *d, const BrawlMdl *mdl, FILE *out)
{
    if (!d) {
        fprintf(out, "  hair: none\n");
        return;
    }
    fprintf(out, "  hair: %u nodes, %u swing, %u bones affected\n", d->nnodes, d->nsim, d->naff);
    for (u32 n = 0; n < d->nnodes; n++) {
        const HairNode *nd = &d->node[n];
        fprintf(out, "    %-16s %s", mdl->bone[nd->bone].name, nd->sim ? "swings" : "anchor");
        if (nd->sim)
            fprintf(out, " under %s: mass %.2f cone %.0f plane %.0f..%.0f", mdl->bone[d->parent[nd->bone]].name, (double)nd->mass,
                    (double)nd->cone * 57.29578, (double)nd->pmin * 57.29578, (double)nd->pmax * 57.29578);
        if (nd->follow) fprintf(out, " follows (blend %.3f)", (double)nd->blend);
        if (nd->pre) fprintf(out, " pre-collision");
        if (nd->sim) {   // the bone the segment points at (its lowest-numbered child), and how many children it has
            u32 nc = 0;
            for (u32 b = 0; b < d->nbones; b++) nc += d->parent[b] == nd->bone;
            fprintf(out, " toward %s (%u children)", d->child1[nd->bone] >= 0 ? mdl->bone[d->child1[nd->bone]].name : "-", nc);
        }
        if (nd->sim && nd->coll >= 0) fprintf(out, " collides (radius %.2f) with %s", (double)nd->radius, mdl->bone[d->coll[nd->coll].bone].name);
        if (nd->sim && nd->ground) fprintf(out, " floor");
        if (nd->copy >= 0) {   // (and how far its bind frame is turned from the source's: the copy takes the source's turn)
            const RmMtx34 *a = &mdl->bone[nd->bone].bind, *b = &mdl->bone[d->node[nd->copy].bone].bind;
            f32 tr = 0.0F;
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) tr += a->m[j][i] * b->m[j][i];
            f32 la = 0.0F, lb = 0.0F;
            for (int i = 0; i < 3; i++) la += a->m[i][0] * a->m[i][0], lb += b->m[i][0] * b->m[i][0];
            f32 c = (tr / sqrtf(la * lb) - 1.0F) * 0.5F;
            fprintf(out, " copies %s (bind frames %.0f deg apart)", mdl->bone[d->node[nd->copy].bone].name, (double)(acosf(c > 1.0F ? 1.0F : c < -1.0F ? -1.0F : c) * 57.29578F));
        }
        fprintf(out, "\n");
    }
    for (u32 c = 0; c < d->ncoll; c++)
        fprintf(out, "    sphere on %-10s at (%.2f %.2f %.2f) radius %.2f\n", mdl->bone[d->coll[c].bone].name, (double)d->coll[c].ofs.x, (double)d->coll[c].ofs.y,
                (double)d->coll[c].ofs.z, (double)d->coll[c].radius);
}

// --- small vector and matrix helpers (RmMtx34: rows of the 3x3 and the translation) ------------------------------

static Vec3 vadd(Vec3 a, Vec3 b) { return (Vec3){ a.x + b.x, a.y + b.y, a.z + b.z }; }
static Vec3 vsub(Vec3 a, Vec3 b) { return (Vec3){ a.x - b.x, a.y - b.y, a.z - b.z }; }
static Vec3 vmul(Vec3 a, f32 s) { return (Vec3){ a.x * s, a.y * s, a.z * s }; }
static f32 vdot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static f32 vlen(Vec3 a) { return sqrtf(vdot(a, a)); }
static Vec3 vnorm(Vec3 a, Vec3 dflt)
{
    f32 l = vlen(a);
    return l > 1e-8F ? vmul(a, 1.0F / l) : dflt;
}
static Vec3 vcross(Vec3 a, Vec3 b) { return (Vec3){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }

static Vec3 mpos(const RmMtx34 *m) { return (Vec3){ m->m[0][3], m->m[1][3], m->m[2][3] }; }
static Vec3 mrot(const RmMtx34 *m, Vec3 v)
{
    return (Vec3){ m->m[0][0] * v.x + m->m[0][1] * v.y + m->m[0][2] * v.z, m->m[1][0] * v.x + m->m[1][1] * v.y + m->m[1][2] * v.z,
                   m->m[2][0] * v.x + m->m[2][1] * v.y + m->m[2][2] * v.z };
}
static Vec3 mpoint(const RmMtx34 *m, Vec3 p) { return vadd(mrot(m, p), mpos(m)); }

// a * b
static void mcat(const RmMtx34 *a, const RmMtx34 *b, RmMtx34 *o)
{
    RmMtx34 r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) {
            f32 v = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] + a->m[i][2] * b->m[2][j];
            r.m[i][j] = j == 3 ? v + a->m[i][3] : v;
        }
    *o = r;
}

// The inverse of an affine matrix with an invertible 3x3.
static void minv(const RmMtx34 *a, RmMtx34 *o)
{
    const f32 (*m)[4] = a->m;
    f32 c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2], c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    f32 det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    f32 id = fabsf(det) > 1e-12F ? 1.0F / det : 0.0F;
    RmMtx34 r;
    r.m[0][0] = c00 * id;
    r.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id;
    r.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id;
    r.m[1][0] = c01 * id;
    r.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id;
    r.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
    r.m[2][0] = c02 * id;
    r.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
    r.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
    for (int i = 0; i < 3; i++) r.m[i][3] = -(r.m[i][0] * m[0][3] + r.m[i][1] * m[1][3] + r.m[i][2] * m[2][3]);
    *o = r;
}

// The turn (about the origin) taking unit `a` to unit `b` by the shortest arc, applied to matrix m's 3x3 (left side).
static void turn_rows(RmMtx34 *m, Vec3 a, Vec3 b)
{
    Vec3 ax = vcross(a, b);
    f32 s = vlen(ax), c = vdot(a, b);
    if (s < 1e-7F && c > 0.0F) return;
    if (s < 1e-7F) {   // opposite: any perpendicular
        ax = fabsf(a.x) < 0.9F ? vcross(a, (Vec3){ 1, 0, 0 }) : vcross(a, (Vec3){ 0, 1, 0 });
        s = vlen(ax);
    }
    ax = vmul(ax, 1.0F / s);
    f32 k = 1.0F - c;
    f32 R[3][3] = { { c + ax.x * ax.x * k, ax.x * ax.y * k - ax.z * s, ax.x * ax.z * k + ax.y * s },
                    { ax.y * ax.x * k + ax.z * s, c + ax.y * ax.y * k, ax.y * ax.z * k - ax.x * s },
                    { ax.z * ax.x * k - ax.y * s, ax.z * ax.y * k + ax.x * s, c + ax.z * ax.z * k } };
    f32 t[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) t[i][j] = R[i][0] * m->m[0][j] + R[i][1] * m->m[1][j] + R[i][2] * m->m[2][j];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) m->m[i][j] = t[i][j];
}

// --- the stage's lines (ph2ndaryWorld::chCollisionGround2) -------------------------------------------------------

typedef struct HairGround {
    const Stage *st;
    f32 ik;   // stage units -> the fighter's
} HairGround;

static Vec2 g_vert(const HairGround *g, s32 l, s32 k)
{
    Vec2 v = stage_line_vert(g->st, l, k);
    return (Vec2){ v.x * g->ik, v.y * g->ik };
}

// The unit normal of a segment toward the line's open side (sm_stage.h: floors +y, ceilings -y, RWALL +x, LWALL -x).
static Vec2 g_normal(Vec2 a, Vec2 b, u8 kind)
{
    Vec2 n = { -(b.y - a.y), b.x - a.x };
    f32 l = sqrtf(n.x * n.x + n.y * n.y);
    if (l < 1e-8F) return (Vec2){ 0, 1 };
    n.x /= l, n.y /= l;
    bool flip = kind == SM_LINE_FLOOR ? n.y < 0.0F : kind == SM_LINE_CEIL ? n.y > 0.0F : kind == SM_LINE_RWALL ? n.x < 0.0F : n.x > 0.0F;
    return flip ? (Vec2){ -n.x, -n.y } : n;
}

// Whether segments p0-p1 and q0-q1 cross (clSegment2D::checkIntersect).
static bool g_cross(Vec2 p0, Vec2 p1, Vec2 q0, Vec2 q1)
{
    f32 d1x = p1.x - p0.x, d1y = p1.y - p0.y, d2x = q1.x - q0.x, d2y = q1.y - q0.y;
    f32 den = d1x * d2y - d1y * d2x;
    if (fabsf(den) < 1e-12F) return false;
    f32 ex = q0.x - p0.x, ey = q0.y - p0.y;
    f32 s = (ex * d2y - ey * d2x) / den, t = (ex * d1y - ey * d1x) / den;
    return s >= 0.0F && s <= 1.0F && t >= 0.0F && t <= 1.0F;
}

// The points of the circle (c, r) on the line through a and b, as parameters along a -> b (correctCollisionSlope / Level / Vertical:
// the same quadratic, written per line slope in the game). False: the circle misses the line.
static bool g_circle(Vec2 a, Vec2 b, Vec2 c, f32 r, f32 s[2])
{
    f32 dx = b.x - a.x, dy = b.y - a.y, dd = dx * dx + dy * dy;
    if (dd < 1e-10F) return false;
    f32 fx = a.x - c.x, fy = a.y - c.y;
    f32 B = fx * dx + fy * dy, C = fx * fx + fy * fy - r * r, disc = B * B - dd * C;
    if (disc < 0.0F) return false;
    f32 q = sqrtf(disc);
    s[0] = (-B + q) / dd, s[1] = (-B - q) / dd;
    return true;
}

// The segment that continues line l's segment k past its end e (the next segment of the polyline, or a linked line's), or false.
static bool g_neighbour(const HairGround *g, s32 l, s32 k, Vec2 e, s32 *ol, s32 *ok)
{
    const StageLine *L = &g->st->lines[l];
    s32 cand[4][2] = { { l, k - 1 }, { l, k + 1 }, { L->prev, -1 }, { L->next, -1 } };
    for (int i = 0; i < 4; i++) {
        s32 cl = cand[i][0];
        if (cl < 0 || cl >= g->st->nlines || stage_line_absent(g->st, cl)) continue;
        s32 n = stage_line_nsegs(g->st, cl), k0 = 0, k1 = n;   // a linked line: any of its segments; this line: the one named
        if (i < 2) k0 = cand[i][1], k1 = cand[i][1] + 1;
        for (s32 ck = k0 < 0 ? 0 : k0; ck < k1 && ck < n; ck++) {
            if (cl == l && ck == k) continue;
            Vec2 a = g_vert(g, cl, ck), b = g_vert(g, cl, ck + 1);
            if (fabsf(a.x - e.x) + fabsf(a.y - e.y) < 0.01F || fabsf(b.x - e.x) + fabsf(b.y - e.y) < 0.01F) {
                *ol = cl, *ok = ck;
                return true;
            }
        }
    }
    return false;
}

// ph2ndaryWorld::chCollisionGround2 (@800879fc), in the stage's plane (x, y; z is kept): a line whose segment root -> tip crosses a stage
// line from its open side (the segment's direction against the line's normal) puts its tip where the circle about the root through the
// tip meets that line: of the two meeting points, each moved 0.1 off the line along its normal, the one nearer the tip's place a tick ago.
// A point past the line's end is taken on the line that continues it, else at the segment's length from the root toward the end (the
// game's corner cases, simplified: divergence brawl.hair.solver). Every crossed line is tested; the last one decides.
static void ground_push(const HairGround *g, Vec3 root, Vec3 *tip, Vec3 prev, f32 len)
{
    Vec2 r = { root.x, root.y }, t = { tip->x, tip->y };
    f32 R = sqrtf((t.x - r.x) * (t.x - r.x) + (t.y - r.y) * (t.y - r.y));
    if (R < 1e-5F) return;
    f32 x0 = (r.x < t.x ? r.x : t.x) - 0.5F, x1 = (r.x < t.x ? t.x : r.x) + 0.5F;
    f32 y0 = (r.y < t.y ? r.y : t.y) - 0.5F, y1 = (r.y < t.y ? t.y : r.y) + 0.5F;
    bool hit = false;
    Vec2 cand[2] = { { 0, 0 }, { 0, 0 } };
    for (s32 l = 0; l < g->st->nlines; l++) {
        if (stage_line_absent(g->st, l)) continue;
        u8 kind = g->st->lines[l].kind;
        for (s32 k = 0; k < stage_line_nsegs(g->st, l); k++) {
            Vec2 a = g_vert(g, l, k), b = g_vert(g, l, k + 1);
            if ((a.x < x0 && b.x < x0) || (a.x > x1 && b.x > x1) || (a.y < y0 && b.y < y0) || (a.y > y1 && b.y > y1)) continue;
            Vec2 n = g_normal(a, b, kind);
            if ((t.x - r.x) * n.x + (t.y - r.y) * n.y > 0.0F || !g_cross(r, t, a, b)) continue;
            f32 s[2];
            if (!g_circle(a, b, r, R, s)) continue;
            f32 dl = sqrtf((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y)), tol = 0.2F / dl;   // (clCircle2D of radius 0.2)
            for (int i = 0; i < 2; i++) {
                Vec2 p = { a.x + (b.x - a.x) * s[i], a.y + (b.y - a.y) * s[i] }, pn = n;
                if (s[i] < -tol || s[i] > 1.0F + tol) {
                    Vec2 e = s[i] < 0.0F ? a : b;
                    s32 ol, ok;
                    bool done = false;
                    if (g_neighbour(g, l, k, e, &ol, &ok)) {
                        Vec2 na = g_vert(g, ol, ok), nb = g_vert(g, ol, ok + 1);
                        f32 ns[2];
                        if (g_circle(na, nb, r, R, ns)) {
                            f32 nl = sqrtf((nb.x - na.x) * (nb.x - na.x) + (nb.y - na.y) * (nb.y - na.y)), ntol = 0.2F / nl, best = 1e30F;
                            for (int j = 0; j < 2; j++) {
                                if (ns[j] < -ntol || ns[j] > 1.0F + ntol) continue;
                                Vec2 q = { na.x + (nb.x - na.x) * ns[j], na.y + (nb.y - na.y) * ns[j] };
                                f32 dq = (q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y);
                                if (dq < best) best = dq, cand[i] = q, done = true;
                            }
                            if (done) pn = g_normal(na, nb, g->st->lines[ol].kind);
                        }
                    }
                    if (!done) {
                        f32 ex = e.x - r.x, ey = e.y - r.y, el = sqrtf(ex * ex + ey * ey);
                        cand[i] = el > 1e-6F ? (Vec2){ r.x + ex / el * len, r.y + ey / el * len } : e;
                    }
                } else cand[i] = p;
                cand[i].x += pn.x * 0.1F, cand[i].y += pn.y * 0.1F;
            }
            hit = true;
        }
    }
    if (!hit) return;
    f32 d0 = (cand[0].x - prev.x) * (cand[0].x - prev.x) + (cand[0].y - prev.y) * (cand[0].y - prev.y);
    f32 d1 = (cand[1].x - prev.x) * (cand[1].x - prev.x) + (cand[1].y - prev.y) * (cand[1].y - prev.y);
    Vec2 c = d0 < d1 ? cand[0] : cand[1];
    tip->x = c.x, tip->y = c.y;
}

// --- the state and the step ---------------------------------------------------------------------------------

struct BrawlHair {
    bool init, has_prev;
    u32 tick;
    const BrawlHairDesc *desc;
    Vec3 tip[BH_MAX_NODES], tipv[BH_MAX_NODES];   // each node's tip (the segment's far end; tipv is only the rest-pose copy)
    Vec3 root;                                    // the first chain bone's position a tick ago (a jump restarts)
    RmMtx34 *cur, *prev;                          // [ncap]: the poses of the description in use (its naff)
    u32 ncap;
    // the wind (claim brawl.hair.wind): this tick's areas, and the gusts' state (the game's is ph2ndaryWorld's +0x58 .. +0x68, one for the
    // whole world; here one per fighter, with this module's own random numbers: the game's randf draws are not reproduced)
    const BrawlWindArea *wind;
    u32 nwind;
    f32 g_rf;                                     // +0x58: the gusts' random factor (1 +- jitter %)
    u32 g_last, g_ma, g_dur;                      // +0x5c: the factor's last draw; ma / +0x64: the on / off phase's start and length
    bool g_on;                                    // +0x68
    u32 g_rng;
};

BrawlHair *brawl_hair_new(void)
{
    return calloc(1, sizeof(BrawlHair));
}
void brawl_hair_free(BrawlHair *h)
{
    if (!h) return;
    free(h->cur);
    free(h->prev);
    free(h);
}

enum { POSE_REST, POSE_STEP, POSE_HOLD, POSE_PRE };   // (POSE_PRE: the pre-collision lines step, the others hold)

static f32 g_rand(BrawlHair *h)   // [0, 1)
{
    h->g_rng = h->g_rng * 1664525u + 1013904223u;
    return (f32)(h->g_rng >> 8) / 16777216.0F;
}
static s32 g_randi(BrawlHair *h, s32 n) { return n > 0 ? (s32)(g_rand(h) * (f32)n) : 0; }

// One area's push on a line's tip this frame (ph2ndaryWorld::getNodeWindArray @800895b4, read from the lifted code and its asm; claim
// brawl.hair.wind): the area's direction times 6 x its strength, plus a gust turning at the period's rate whose size wavers by a quarter
// over 2.3 periods, plus a random jitter every other frame; nothing while the gusts are off (for periods other than 1000, 300 and
// 120.01 they come and go); divided by the line's mass. `frame` is the game frame (getGameFrameForPhysics), `value` the strength the
// strongest area is chosen by (the function's return: 6 x strength + the gust's size).
static Vec3 wind_area(BrawlHair *h, const BrawlWindArea *a, Vec3 tip, f32 mass, u32 frame, f32 *value)
{
    f32 s = a->strength, dx, dy;
    if (a->angle == 361.0F) {   // away from the box's centre, stronger with the distance (kind 13)
        f32 ex = tip.x - a->cx, ey = tip.y - a->cy, d = sqrtf(ex * ex + ey * ey);
        dx = d > 0.0F ? ex / d : 0.0F, dy = d > 0.0F ? ey / d : 0.0F;
        s = a->strength + d * a->falloff;
        if (s < 0.0F) s = 0.0F;
    } else {
        f32 r = a->angle * 0.017453292F;
        dx = cosf(r), dy = sinf(r);
    }
    s *= 6.0F;
    s32 j = a->jitter > 100 ? 100 : a->jitter < 0 ? 0 : a->jitter;
    f32 P = a->period, amp = a->amp, f27 = 0.0F, f31 = 0.0F;
    u32 r29 = 0;
    if (P >= 1.0F) {
        u32 e5 = frame - h->g_last, win = (u32)(P * h->g_rf);
        if (e5 < win && frame >= h->g_last) {   // the gust's phase: the frames since the factor's draw plus a term of the tip's place
            s32 r24 = (s32)(tip.x + tip.y);
            if (r24 < 0) r24 = -r24;
            u32 div = (u32)(s32)(80.0F * amp);
            u32 pw = (u32)P;
            r29 = pw ? (e5 + (div ? (u32)r24 * win / div : 0u)) % pw : 0u;
        } else {
            f32 rf = h->g_rf + 0.02F * P * g_rand(h) - 0.01F * P, lo = 0.01F * (f32)(100 - j), hi = 0.01F * (f32)(100 + j);
            h->g_rf = rf < lo ? lo : rf > hi ? hi : rf;
            h->g_last = frame;
        }
        amp *= h->g_rf;
        u32 w2 = (u32)(P * h->g_rf), w3 = (u32)(2.3F * P);
        if (w2) f31 = 0.017453292F * (f32)(r29 * 360u / w2);
        if (w3) f27 = 0.017453292F * (f32)((frame % w3) * 360u / w3);
    }
    *value = s + amp;
    if (!(P == 1000.0F || P == 300.0F || P == 120.01F)) {   // the gusts' on / off phases
        u32 e12 = frame - h->g_ma;
        if (!(e12 < h->g_dur + r29 % 10u) || frame < h->g_ma) {
            h->g_ma = frame;
            if (h->g_on) {
                f32 r = g_rand(h);
                h->g_dur = (u32)g_randi(h, (s32)(0.5F * ((1.0F - r * r) * P))) + 4u;
                h->g_on = false;
            } else {
                h->g_dur = (u32)g_randi(h, 3 * (s32)P);
                h->g_on = true;
            }
        }
        if (!h->g_on) return (Vec3){ 0, 0, 0 };
    }
    f32 g = amp * (1.0F + 0.25F * cosf(f27));
    f32 wx = dx * s + cosf(f31) * g, wy = dy * s + sinf(f31) * g;
    if ((frame & 1u) == 0 && j > 1) {
        s32 t = g_randi(h, j * j);
        wx += (f32)((t / j) % j - j / 2) / 34.0F;
        wy += (f32)(t % j - j / 2) / 34.0F;
    }
    f32 k = 1.0F / (mass != 0.0F ? mass : 5.0F);
    return (Vec3){ wx * k, wy * k, 0.0F };
}

// ph2ndaryWorld::setNodeWindArray @800893f0: the strongest of the areas whose box holds the line's root (x, y) pushes its tip.
static Vec3 wind_push(BrawlHair *h, f32 mass, Vec3 root, Vec3 tip)
{
    Vec3 best = { 0, 0, 0 };
    f32 bv = 0.0F;
    for (u32 i = 0; i < h->nwind; i++) {
        const BrawlWindArea *a = &h->wind[i];
        if (root.x < a->x0 || root.x > a->x1 || root.y < a->y0 || root.y > a->y1) continue;
        f32 v = 0.0F;
        Vec3 p = wind_area(h, a, tip, mass, h->tick, &v);
        if (v > bv) bv = v, best = p;
    }
    return best;
}

// The pose of the chains over the animated pose cw, into out[naff]: the tips at rest, stepped, or held.
static void pose(BrawlHair *h, const BrawlHairDesc *d, const RmMtx34 *cw, const HairGround *gr, int mode0, RmMtx34 *out)
{
    static RmMtx34 nm[BH_MAX_BONES];   // the chains' bones' new matrices (render thread only)
    for (u32 k = 0; k < d->naff; k++) {
        s32 b = d->aff[k];
        s32 q = d->parent[b];
        bool sim = d->node_of[b] >= 0 && d->node[d->node_of[b]].sim;
        const RmMtx34 *Mq = q >= 0 ? (d->affected[q] ? &nm[q] : &cw[q]) : NULL;
        if (!Mq || (!sim && !d->affected[q])) {
            nm[b] = cw[b];
            continue;
        }
        RmMtx34 inv, rel;
        minv(&cw[q], &inv);
        mcat(&inv, &cw[b], &rel);
        if (!sim) {
            mcat(Mq, &rel, &nm[b]);
            continue;
        }
        s32 n = d->node_of[b];
        const HairNode *nd = &d->node[n];
        const int mode = mode0 == POSE_PRE ? (nd->pre ? POSE_STEP : POSE_HOLD) : mode0;
        // the segment's axis (toward its first child) and length, from the animated pose
        s32 c = d->child1[b];
        Vec3 pb = mpos(&cw[b]);
        Vec3 axis = { 1, 0, 0 };
        f32 alen;
        RmMtx34 ib;
        minv(&cw[b], &ib);
        if (c >= 0) {
            Vec3 v = vsub(mpos(&cw[c]), pb);
            alen = vlen(v);
            axis = vnorm(mrot(&ib, v), axis);
        } else {   // a tip: along its parent's axis, as long as its own link
            alen = vlen(vsub(pb, mpos(&cw[q])));
            axis = vnorm(mrot(&ib, vsub(pb, mpos(&cw[q]))), axis);
        }
        // the parent bone's axis, in its new frame
        s32 qc = d->child1[q];
        Vec3 qaxis = { 1, 0, 0 };
        if (qc >= 0) {
            RmMtx34 iq;
            minv(&cw[q], &iq);
            qaxis = vnorm(mrot(&iq, vsub(mpos(&cw[qc]), mpos(&cw[q]))), qaxis);
        }
        Vec3 P = mpoint(Mq, (Vec3){ rel.m[0][3], rel.m[1][3], rel.m[2][3] });
        RmMtx34 R;   // the frame the bone would have if it did not swing
        mcat(Mq, &rel, &R);
        R.m[0][3] = R.m[1][3] = R.m[2][3] = 0.0F;
        Vec3 xb = vnorm(mrot(&R, axis), (Vec3){ 1, 0, 0 });
        // The simulated segment starts at its parent line's simulated tip (operationGravity: root +0x40 = the parent's +0x34), not at
        // the drawn bone, which the parent's limits and blend may have moved. (Drawing from the drawn bone made Peach's and Zelda's
        // hair fan out in a C: each segment re-hung from a clamped parent.) The body collision is the data's one sphere per file
        // (below), not a torso capsule: the capsule we once had pushed Peach's hair over her shoulder.
        s32 qn = d->node_of[q];
        Vec3 Ps = mode != POSE_REST && qn >= 0 && d->node[qn].sim ? h->tip[qn] : P;
        Vec3 T, T0;
        if (mode == POSE_REST) {
            T = vadd(P, vmul(xb, alen));
            h->tip[n] = h->tipv[n] = T;
        } else {
            T = T0 = h->tip[n];
            if (mode == POSE_STEP && h->nwind) T = vadd(T, wind_push(h, nd->mass, Ps, T));   // the wind, before the gravity (setNodeWindArray)
            if (mode == POSE_STEP && !nd->follow) T.y -= kGravity * nd->mass;   // (a follower line takes no gravity: the |c4| test)
        }
        Vec3 x = vnorm(vsub(T, Ps), xb);
        if (mode == POSE_STEP && alen > 1e-5F && nd->coll >= 0) {
            // ph2ndaryWorld::chCollisionRigidBody (@80088fb8), after the gravity and length step: a tip inside the collider's sphere
            // (its radius times the bone's y scale, plus the line's own radius) goes to the sphere's surface along the centre->tip
            // line; if that left it further from the root than the segment's length it is pulled back to that length and tested
            // again (4 tries at most); otherwise it stays where the push put it.
            const HairColl *hc = &d->coll[nd->coll];
            const RmMtx34 *Mc = &cw[hc->bone];
            Vec3 C = mpoint(Mc, hc->ofs);
            f32 R = hc->radius * vlen((Vec3){ Mc->m[0][1], Mc->m[1][1], Mc->m[2][1] }) + nd->radius;   // gfNowLoading::setup2's y
            Vec3 tc = vadd(Ps, vmul(x, alen));
            for (int it = 0; it < 4; it++) {
                Vec3 e = vsub(tc, C);
                f32 el = vlen(e);
                if (el >= R) break;
                tc = vadd(C, vmul(vnorm(e, (Vec3){ 0, 1, 0 }), R));
                Vec3 r = vsub(tc, Ps);
                if (vlen(r) <= alen) break;
                tc = vadd(Ps, vmul(vnorm(r, x), alen));
            }
            x = vnorm(vsub(tc, Ps), x);
        }
        if (mode == POSE_STEP && alen > 1e-5F && nd->ground && gr) {   // then chCollisionGround2 (claim brawl.hair.ground)
            Vec3 tc = vadd(Ps, vmul(x, alen));
            ground_push(gr, Ps, &tc, T0, alen);
            x = vnorm(vsub(tc, Ps), x);
        }
        if (mode != POSE_REST && alen > 1e-5F) {
            // A follower is drawn `blend` of the way from the animated direction to the simulated one (operationGravity @80085954:
            // A + c0 * (S - A), both of the segment's length, in the parent's frame), then limited like the others.
            if (nd->follow) x = vnorm(vadd(xb, vmul(vsub(x, xb), nd->blend)), xb);
            // The limits' reference axes are the joint's frame in the parent (hkRagdollConstraintData's transformB): the child's
            // own rest x axis (cone, measurement mode 0) and rest y axis (plane, mode 1), not the parent's own axes. The child's
            // rest frame is the animated one (the parent's new frame times the bone's local pose): R.
            Vec3 xpar = xb;
            Vec3 ypar = vnorm((Vec3){ R.m[0][1], R.m[1][1], R.m[2][1] }, (Vec3){ 0, 1, 0 });
            for (int it = 0; it < 2; it++) {
                f32 cs = vdot(x, xpar);
                cs = cs > 1.0F ? 1.0F : cs < -1.0F ? -1.0F : cs;
                if (acosf(cs) > nd->cone) {
                    Vec3 perp = vnorm(vsub(x, vmul(xpar, cs)), vcross(xpar, ypar));
                    x = vadd(vmul(xpar, cosf(nd->cone)), vmul(perp, sinf(nd->cone)));
                }
                f32 dy = vdot(x, ypar), lo = sinf(nd->pmin), hi = sinf(nd->pmax);
                if (dy > hi) x = vnorm(vadd(x, vmul(ypar, hi - dy)), x);
                else if (dy < lo) x = vnorm(vadd(x, vmul(ypar, lo - dy)), x);
            }
            // The state is the drawn segment: ph2ndaryLine::updateMatrixForMyPosture (@80085f9c) puts the tip (+0x34) and root
            // (+0x40) back on the drawn matrix after the blend and the limits, which is also what pulls a follower back to its pose.
            if (mode == POSE_STEP) h->tip[n] = vadd(P, vmul(x, alen));
        }
        turn_rows(&R, xb, x);
        R.m[0][3] = P.x;
        R.m[1][3] = P.y;
        R.m[2][3] = P.z;
        nm[b] = R;
    }
    // The copied skirt panels (sameZelda / samePeach, claim brawl.hair.skirt-copy): the source's drawn matrix, moved by the difference of
    // the two rings' roots' tips (the panels' animated root points), and what hangs below them again from their new frames.
    for (u32 k = 0; k < d->naff; k++) {
        s32 b = d->aff[k], q = d->parent[b], n = d->node_of[b];
        if (n >= 0 && d->node[n].copy >= 0) {
            s32 src = d->node[n].copy, sb = d->node[src].bone;
            s32 fr = b, lr = sb;   // the first copied line of each chain (its root point is the ring root's tip)
            while (d->parent[fr] >= 0 && d->node_of[d->parent[fr]] >= 0 && d->node[d->node_of[d->parent[fr]]].copy >= 0) fr = d->parent[fr];
            while (d->parent[lr] >= 0 && d->node_of[d->parent[lr]] >= 0 && d->node[d->node_of[d->parent[lr]]].sim) lr = d->parent[lr];
            Vec3 dv = vsub(mpos(&cw[fr]), mpos(&cw[lr]));
            nm[b] = nm[sb];
            nm[b].m[0][3] += dv.x, nm[b].m[1][3] += dv.y, nm[b].m[2][3] += dv.z;
            h->tip[n] = vadd(h->tip[src], dv);
        } else if (q >= 0 && d->affected[q] && !(n >= 0 && d->node[n].sim)) {
            RmMtx34 inv, rel;
            minv(&cw[q], &inv);
            mcat(&inv, &cw[b], &rel);
            mcat(&nm[q], &rel, &nm[b]);
        }
    }
    for (u32 k = 0; k < d->naff; k++) out[k] = nm[d->aff[k]];
}

void brawl_hair_update(BrawlHair *h, const BrawlHairDesc *d, const BrawlMdl *mdl, u32 tick, bool frozen, const RmMtx34 *cw, const Stage *ground,
                       f32 ground_k, const BrawlWindArea *wind, u32 nwind)
{
    HairGround gr = { ground, ground_k > 0.0F ? 1.0F / ground_k : 1.0F };
    if (!h || !d || mdl->nbones != d->nbones) return;
    if (!h->cur || d->naff > h->ncap) {   // (sized for the description in use: another one, a costume or model of more bones, may follow)
        free(h->cur), free(h->prev);
        h->cur = calloc(d->naff, sizeof *h->cur);
        h->prev = calloc(d->naff, sizeof *h->prev);
        h->ncap = h->cur && h->prev ? d->naff : 0;
        h->init = false;
        if (!h->ncap) return;
    }
    Vec3 root = mpos(&cw[d->aff[0]]);
    Vec3 dr = vsub(root, h->root);
    bool jump = vdot(dr, dr) > 40.0F * 40.0F;   // a respawn or a stage's warp: the chains start over
    if (!h->init || h->desc != d || jump || tick < h->tick || tick > h->tick + 8) {   // (a few skipped frames step on the pose we have)
        h->init = true;
        h->desc = d;
        pose(h, d, cw, NULL, POSE_REST, h->cur);
        memcpy(h->prev, h->cur, sizeof *h->cur * d->naff);
        h->has_prev = false;
        h->tick = tick;
        h->root = root;
        return;
    }
    if (tick == h->tick) return;
    u32 steps = tick - h->tick;
    h->tick = tick;
    h->root = root;
    h->has_prev = true;
    h->wind = wind;
    h->nwind = wind ? nwind : 0;
    if (!h->g_rf) h->g_rf = 1.0F, h->g_rng = 0x9E3779B9u ^ (u32)(uintptr_t)h;
    for (u32 k = 0; k < steps; k++) {
        memcpy(h->prev, h->cur, sizeof *h->cur * d->naff);
        if (!frozen && d->npre) pose(h, d, cw, ground && ground->nlines ? &gr : NULL, POSE_PRE, h->cur);   // (claim brawl.hair.pre-collision)
        pose(h, d, cw, ground && ground->nlines ? &gr : NULL, frozen ? POSE_HOLD : POSE_STEP, h->cur);
    }
    h->wind = NULL;
    h->nwind = 0;
}

void brawl_hair_apply(const BrawlHair *h, const BrawlHairDesc *d, f32 alpha, RmMtx34 *world)
{
    if (!h || !h->init || h->desc != d) return;
    for (u32 k = 0; k < d->naff; k++) {
        const RmMtx34 *c = &h->cur[k], *p = h->has_prev ? &h->prev[k] : c;
        RmMtx34 *o = &world[d->aff[k]];
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 4; j++) o->m[i][j] = p->m[i][j] + (c->m[i][j] - p->m[i][j]) * alpha;
    }
}
