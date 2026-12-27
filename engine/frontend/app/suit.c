// suit.c — the suits' regions, files, shell, details and skirt (suit.h). Presentation tooling only.
#include "suit.h"

#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rm_soft.h"
#include "sm_wide.h"
#include "stb_image.h"   // (app/css: cssview.c holds the implementation)
#include "smimg.h"       // (the pictures loose or in a pack)
#include "weebcut.h"

#define PI_F 3.14159265F

const char *const kSuitDecalName[SUIT_DECALS] = { "shirt_front", "shirt_back", "pants_front", "cuff", "belt", "skirt_hem" };
const char *const kSuitClassName[SUIT_CLASSES] = { "other", "head", "neck", "torso", "arm", "hand", "hip", "leg", "foot", "cloth" };

void suit_decal_size(s32 slot, s32 *w, s32 *h)
{
    *w = 512;
    *h = slot == SUIT_D_CUFF || slot == SUIT_D_BELT || slot == SUIT_D_SKIRT_HEM ? 128 : 512;
}

s32 suit_class_region(s32 cls)
{
    switch (cls) {
    case SUIT_C_TORSO:
    case SUIT_C_ARM: return SUIT_R_SHIRT;
    case SUIT_C_HIP:
    case SUIT_C_LEG: return SUIT_R_PANTS;
    default: return SUIT_R_NONE;
    }
}

// --- small vectors -----------------------------------------------------------------------------------------------------

typedef struct V3 { f32 x, y, z; } V3;
static V3 sv3(f32 x, f32 y, f32 z) { V3 r = { x, y, z }; return r; }
static V3 vadd(V3 a, V3 b) { return sv3(a.x + b.x, a.y + b.y, a.z + b.z); }
static V3 vsub(V3 a, V3 b) { return sv3(a.x - b.x, a.y - b.y, a.z - b.z); }
static V3 vmul(V3 a, f32 s) { return sv3(a.x * s, a.y * s, a.z * s); }
static f32 vdot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 vcross(V3 a, V3 b) { return sv3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static f32 vlen(V3 a) { return sqrtf(vdot(a, a)); }
static V3 vnorm(V3 a, V3 dflt)
{
    f32 l = vlen(a);
    return l > 1e-12F ? vmul(a, 1.0F / l) : dflt;
}
static V3 vf(const f32 *p) { return sv3(p[0], p[1], p[2]); }
static void fv(f32 *o, V3 a) { o[0] = a.x, o[1] = a.y, o[2] = a.z; }

static V3 m43_apply(const Mat43 *m, V3 p)
{
    return sv3(p.x * m->m[0][0] + p.y * m->m[1][0] + p.z * m->m[2][0] + m->m[3][0], p.x * m->m[0][1] + p.y * m->m[1][1] + p.z * m->m[2][1] + m->m[3][1],
              p.x * m->m[0][2] + p.y * m->m[1][2] + p.z * m->m[2][2] + m->m[3][2]);
}

// The inverse of an affine Mat43 (false: singular).
static bool m43_inverse(const Mat43 *m, Mat43 *o)
{
    // columns of the linear part A (A p = p.x m[0] + p.y m[1] + p.z m[2]): A[r][c] = m[c][r]
    const f32 a = m->m[0][0], b = m->m[1][0], c = m->m[2][0];
    const f32 d = m->m[0][1], e = m->m[1][1], f = m->m[2][1];
    const f32 g = m->m[0][2], h = m->m[1][2], i = m->m[2][2];
    const f32 A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    const f32 det = a * A + b * B + c * C;
    if (fabsf(det) < 1e-20F) return false;
    const f32 k = 1.0F / det;
    f32 inv[3][3] = { { A * k, -(b * i - c * h) * k, (b * f - c * e) * k },
                      { B * k, (a * i - c * g) * k, -(a * f - c * d) * k },
                      { C * k, -(a * h - b * g) * k, (a * e - b * d) * k } };
    for (int r = 0; r < 3; r++)
        for (int cc = 0; cc < 3; cc++) o->m[cc][r] = inv[r][cc];
    const V3 t = vf(m->m[3]);
    for (int r = 0; r < 3; r++) o->m[3][r] = -(inv[r][0] * t.x + inv[r][1] * t.y + inv[r][2] * t.z);
    return true;
}

static V3 mtx_pos(const RmMtx34 *m) { return sv3(m->m[0][3], m->m[1][3], m->m[2][3]); }
static V3 mtx_apply(const RmMtx34 *m, V3 p)
{
    return sv3(m->m[0][0] * p.x + m->m[0][1] * p.y + m->m[0][2] * p.z + m->m[0][3], m->m[1][0] * p.x + m->m[1][1] * p.y + m->m[1][2] * p.z + m->m[1][3],
              m->m[2][0] * p.x + m->m[2][1] * p.y + m->m[2][2] * p.z + m->m[2][3]);
}
static V3 mtx_rot(const RmMtx34 *m, V3 p)
{
    return sv3(m->m[0][0] * p.x + m->m[0][1] * p.y + m->m[0][2] * p.z, m->m[1][0] * p.x + m->m[1][1] * p.y + m->m[1][2] * p.z,
              m->m[2][0] * p.x + m->m[2][1] * p.y + m->m[2][2] * p.z);
}
static bool mtx_inverse(const RmMtx34 *m, RmMtx34 *o)
{
    Mat43 a, b;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) a.m[c][r] = m->m[r][c];
    if (!m43_inverse(&a, &b)) return false;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) o->m[r][c] = b.m[c][r];
    return true;
}

// --- the joints' classes -----------------------------------------------------------------------------------------------

typedef struct Pat { const char *s; u8 cls; } Pat;
// Earlier patterns win (cloth before the body parts it hangs from: "S_SkirtL" isn't a leg). Lower-case substrings of the games'
// bone names (Ultimate's "ShoulderL", Brawl's and Smash 4's "LShoulderJ", Melee's parts, the Japanese helper names "kata", "hiza",
// "TateM": the shield Link and Toon Link hold in Brawl, not a hand the sleeve's cuff rule would shell).
static const Pat kPats[] = {
    { "skirt", SUIT_C_CLOTH }, { "cape", SUIT_C_CLOTH }, { "mant", SUIT_C_CLOTH }, { "cloak", SUIT_C_CLOTH }, { "cloth", SUIT_C_CLOTH },
    { "coat", SUIT_C_CLOTH }, { "tabard", SUIT_C_CLOTH }, { "scarf", SUIT_C_CLOTH }, { "muffler", SUIT_C_CLOTH }, { "dress", SUIT_C_CLOTH },
    { "frill", SUIT_C_CLOTH }, { "ribbon", SUIT_C_CLOTH }, { "sash", SUIT_C_CLOTH }, { "sode", SUIT_C_CLOTH }, { "suso", SUIT_C_CLOTH },
    { "shirttail", SUIT_C_CLOTH }, { "tunic", SUIT_C_CLOTH }, { "robe", SUIT_C_CLOTH }, { "apron", SUIT_C_CLOTH }, { "maekake", SUIT_C_CLOTH },
    { "scabbard", SUIT_C_OTHER }, { "sheath", SUIT_C_OTHER }, { "saya", SUIT_C_OTHER }, { "hilt", SUIT_C_OTHER }, { "holster", SUIT_C_OTHER },
    { "quiver", SUIT_C_OTHER }, { "queiver", SUIT_C_OTHER }, { "tail", SUIT_C_OTHER }, { "wing", SUIT_C_OTHER }, { "sword", SUIT_C_OTHER }, { "weapon", SUIT_C_OTHER }, { "shield", SUIT_C_OTHER }, { "tatem", SUIT_C_OTHER },
    { "throw", SUIT_C_OTHER }, { "have", SUIT_C_OTHER }, { "gun", SUIT_C_OTHER },
    { "hair", SUIT_C_HEAD }, { "kami", SUIT_C_HEAD }, { "head", SUIT_C_HEAD }, { "jaw", SUIT_C_HEAD }, { "mouth", SUIT_C_HEAD },
    { "eye", SUIT_C_HEAD }, { "face", SUIT_C_HEAD }, { "brow", SUIT_C_HEAD }, { "nose", SUIT_C_HEAD }, { "tongue", SUIT_C_HEAD },
    { "cheek", SUIT_C_HEAD }, { "ear", SUIT_C_HEAD }, { "lip", SUIT_C_HEAD },
    { "neck", SUIT_C_NECK }, { "kubi", SUIT_C_NECK },
    { "finger", SUIT_C_HAND }, { "thumb", SUIT_C_HAND }, { "hand", SUIT_C_HAND }, { "1st", SUIT_C_HAND }, { "2nd", SUIT_C_HAND },
    { "3rd", SUIT_C_HAND }, { "4th", SUIT_C_HAND }, { "index", SUIT_C_HAND }, { "pinky", SUIT_C_HAND }, { "palm", SUIT_C_HAND },
    { "toe", SUIT_C_FOOT }, { "foot", SUIT_C_FOOT }, { "heel", SUIT_C_FOOT },
    { "clavicle", SUIT_C_ARM }, { "shoulder", SUIT_C_ARM }, { "elbow", SUIT_C_ARM }, { "forearm", SUIT_C_ARM }, { "arm", SUIT_C_ARM },
    { "kata", SUIT_C_ARM }, { "hiji", SUIT_C_ARM }, { "ude", SUIT_C_ARM },
    { "thigh", SUIT_C_LEG }, { "knee", SUIT_C_LEG }, { "leg", SUIT_C_LEG }, { "hiza", SUIT_C_LEG }, { "momo", SUIT_C_LEG },
    { "hip", SUIT_C_HIP }, { "pelvis", SUIT_C_HIP }, { "koshi", SUIT_C_HIP },
    { "bust", SUIT_C_TORSO }, { "spine", SUIT_C_TORSO }, { "chest", SUIT_C_TORSO }, { "waist", SUIT_C_TORSO }, { "stomach", SUIT_C_TORSO },
    { "belly", SUIT_C_TORSO }, { "breast", SUIT_C_TORSO }, { "mune", SUIT_C_TORSO }, { "body", SUIT_C_TORSO }, { "spn", SUIT_C_TORSO },
};

static bool nameless(const char *n)
{
    if (strncmp(n, "joint", 5)) return false;
    for (const char *p = n + 5; *p; p++)
        if (!isdigit((unsigned char)*p)) return false;
    return n[5] != 0;
}

s32 suit_classes_from_names(const char (*name)[32], const s16 *parent, s32 nj, u8 *cls)
{
    s32 named = 0;
    for (s32 j = 0; j < nj; j++) {
        char lo[32];
        size_t k = 0;
        for (; name[j][k] && k + 1 < sizeof lo; k++) lo[k] = (char)tolower((unsigned char)name[j][k]);
        lo[k] = 0;
        s32 c = -1;
        // Smash 4's swinging chains ("SWG_LFLeg0__swing", "SWG_FMaedare0__swing", "SWG_BHem0__swing"): the physics' cloth, whatever
        // body part they hang by ("swing" isn't a wing, "LFLeg" Marth's front panel, not a leg), but hair and a cap (the head's), a
        // tail and a bag (other); a chain hung from the head is the head's (Zero Suit Samus's ponytail)
        if (!strncmp(lo, "swg_", 4) && strstr(lo, "__swing")) {   // (not the "__shit" collision shapes beside them)
            const bool on_head = parent[j] >= 0 && parent[j] < j && (cls[parent[j]] == SUIT_C_HEAD || cls[parent[j]] == SUIT_C_NECK);
            if (on_head || strstr(lo, "hair") || strstr(lo, "kami") || strstr(lo, "cap") || strstr(lo, "hat")) c = SUIT_C_HEAD;   // (a ponytail too)
            else if (strstr(lo, "tail") || strstr(lo, "shipo") || strstr(lo, "shippo") || strstr(lo, "bag") || strstr(lo, "tsubasa")) c = SUIT_C_OTHER;
            else c = SUIT_C_CLOTH;
        }
        for (size_t i = 0; i < sizeof kPats / sizeof kPats[0] && c < 0; i++)
            if (strstr(lo, kPats[i].s)) c = kPats[i].cls;
        // "ear" and "lip" are short: only as a word's start after a separator or the name's start ("EarL", "S_Ear", not "Clear", "Flip")
        if ((c == SUIT_C_HEAD) && (strstr(lo, "ear") || strstr(lo, "lip")) && !strstr(lo, "head") && !strstr(lo, "hair") && !strstr(lo, "eye") &&
            !strstr(lo, "face") && !strstr(lo, "jaw") && !strstr(lo, "mouth") && !strstr(lo, "brow") && !strstr(lo, "nose") &&
            !strstr(lo, "cheek") && !strstr(lo, "tongue") && !strstr(lo, "kami")) {
            const char *e = strstr(lo, "ear") ? strstr(lo, "ear") : strstr(lo, "lip");
            if (e != lo && e[-1] != '_') c = -1;
        }
        if (c >= 0) named++;
        else if (nameless(name[j])) c = SUIT_C_OTHER;   // (Melee's extra joints: capes, hair, props)
        else if (parent[j] >= 0 && parent[j] < j) c = cls[parent[j]];
        else if (parent[j] >= 0) c = -1;
        else c = SUIT_C_OTHER;
        cls[j] = (u8)(c < 0 ? 255 : c);
    }
    // parents after their children (not the usual order): settle the unknowns
    for (int pass = 0; pass < 4; pass++)
        for (s32 j = 0; j < nj; j++)
            if (cls[j] == 255) cls[j] = parent[j] >= 0 && parent[j] < nj && cls[parent[j]] != 255 ? cls[parent[j]] : (pass == 3 ? SUIT_C_OTHER : 255);
    // Melee: a nameless joint under a named one is the fighter's own (a cape, hair, a prop); everything nameless: no names at all
    bool any_named = named > 0;
    if (!any_named) return 0;
    return named;
}

static s32 depth_of(const s16 *parent, s32 nj, s32 j)
{
    s32 d = 0;
    while (j >= 0 && j < nj && d < 512) j = parent[j], d++;
    return d;
}

// A joint's subtree marked with a class (children found by scanning: the trees are small).
static void mark_subtree(const s16 *parent, s32 nj, s32 root, u8 cls, u8 *out)
{
    s32 *stack = malloc(sizeof *stack * (size_t)nj);
    s32 ns = 0;
    stack[ns++] = root;
    while (ns) {
        const s32 k = stack[--ns];
        out[k] = cls;
        for (s32 c = 0; c < nj && ns < nj; c++)
            if (parent[c] == k) stack[ns++] = c;
    }
    free(stack);
}

bool suit_classes_topology(const s16 *parent, s32 nj, const f32 (*jpos)[3], const u32 *vcount, const f32 *vmin_y, const f32 (*vsum)[3], s32 head,
                           f32 floor_y, f32 height, const f32 fwd[3], u8 *cls)
{
    for (s32 j = 0; j < nj; j++) cls[j] = SUIT_C_OTHER;
    if (head < 0 || head >= nj || height <= 0) return false;
    // subtree stats: vertices, the lowest one, their sum (the centroid)
    u32 *sub_n = calloc((size_t)nj, sizeof *sub_n);
    f32 *sub_min = malloc(sizeof *sub_min * (size_t)nj);
    V3 *sub_s = calloc((size_t)nj, sizeof *sub_s);
    for (s32 j = 0; j < nj; j++) sub_n[j] = vcount[j], sub_min[j] = vcount[j] ? vmin_y[j] : 1e30F, sub_s[j] = vf(vsum[j]);
    s32 maxd = 0;
    s32 *dep = malloc(sizeof *dep * (size_t)nj);
    for (s32 j = 0; j < nj; j++) dep[j] = depth_of(parent, nj, j), maxd = dep[j] > maxd ? dep[j] : maxd;
    for (s32 d = maxd; d > 0; d--)
        for (s32 j = 0; j < nj; j++)
            if (dep[j] == d && parent[j] >= 0 && parent[j] < nj) {
                sub_n[parent[j]] += sub_n[j], sub_s[parent[j]] = vadd(sub_s[parent[j]], sub_s[j]);
                if (sub_min[j] < sub_min[parent[j]]) sub_min[parent[j]] = sub_min[j];
            }
    u8 *on_spine = calloc((size_t)nj, 1);
    for (s32 j = head, g = 0; j >= 0 && j < nj && g < 512; j = parent[j], g++) on_spine[j] = 1;
    const V3 F = vnorm(sv3(fwd[0], 0, fwd[2]), sv3(0, 0, 1)), R = vnorm(vcross(sv3(0, 1, 0), F), sv3(1, 0, 0));
    const V3 hp = vf(jpos[head]);
    // the branches off the spine: legs reach the floor, arms leave it high. Limbs come in mirrored pairs: of each kind the pair most
    // alike (as many joints, about as many vertices) and heaviest, apart from each other; the rest hanging to the floor is cloth (a
    // dress's chains), the rest up high other (a cape, a tail, a wing)
    (void)hp, (void)F, (void)R;
    s32 cand[2][64], nc[2] = { 0, 0 };
    u32 *sub_j = calloc((size_t)nj, sizeof *sub_j);
    for (s32 j = 0; j < nj; j++)
        for (s32 q = j, g = 0; q >= 0 && q < nj && g < 512; q = parent[q], g++) sub_j[q]++;
    for (s32 j = 0; j < nj; j++) {
        if (on_spine[j] || parent[j] < 0 || parent[j] >= nj || !on_spine[parent[j]] || sub_n[j] < 4) continue;
        // (a branch reaching the floor from up high can be an arm too: a hammer held down to the floor, Melee's Popo; the legs are
        // picked first, the arms from what is left)
        if (sub_min[j] < floor_y + 0.14F * height && jpos[j][1] < floor_y + 0.62F * height && nc[0] < 64) cand[0][nc[0]++] = j;
        if (jpos[j][1] > floor_y + 0.3F * height && nc[1] < 64) cand[1][nc[1]++] = j;
    }
    s32 leg[2] = { -1, -1 }, arm[2] = { -1, -1 };
    for (int kind = 0; kind < 2; kind++) {
        f32 best = 0;
        s32 *out = kind ? arm : leg;
        for (s32 a = 0; a < nc[kind]; a++)
            for (s32 b = a + 1; b < nc[kind]; b++) {
                const s32 ja = cand[kind][a], jb = cand[kind][b];
                if (kind && (ja == leg[0] || ja == leg[1] || jb == leg[0] || jb == leg[1])) continue;
                const f32 na = (f32)sub_n[ja], nb = (f32)sub_n[jb];
                const V3 ca = vmul(sub_s[ja], 1.0F / na), cb = vmul(sub_s[jb], 1.0F / nb);
                if (vlen(vsub(ca, cb)) < 0.06F * height) continue;   // (apart: not a joint's two layers)
                // (no test of sides: a side stance has its legs and arms one in front of the other, and the face's way isn't the
                // body's; a cape or a dress's chain is told from a limb by its shape: another count of joints, of vertices)
                if (fabsf(jpos[ja][1] - jpos[jb][1]) > 0.15F * height) continue;   // (limbs of a pair leave at about one height)
                // (joint counts a little apart still pair: a hand holding a hammer has a joint more, Melee's Popo; a short flap
                // beside an arm doesn't)
                const f32 jr = (f32)(sub_j[ja] < sub_j[jb] ? sub_j[ja] : sub_j[jb]) / (f32)(sub_j[ja] > sub_j[jb] ? sub_j[ja] : sub_j[jb]);
                const f32 sc = (na + nb) * fminf(na, nb) / fmaxf(na, nb) * (sub_j[ja] == sub_j[jb] ? 1.0F : fminf(0.4F + 0.5F * jr * jr, 0.9F));
                if (sc > best) best = sc, out[0] = ja, out[1] = jb;
            }
    }
    free(sub_j);
    s32 leg_branch = -1, arm_branch = -1;   // the spine joints the legs and the arms leave from (the deepest)
    for (int s = 0; s < 2; s++) {
        if (leg[s] >= 0 && (leg_branch < 0 || dep[parent[leg[s]]] > dep[leg_branch])) leg_branch = parent[leg[s]];
        if (arm[s] >= 0 && (arm_branch < 0 || dep[parent[arm[s]]] > dep[arm_branch])) arm_branch = parent[arm[s]];
    }
    // every other branch off the spine: hanging toward the floor from above the hips is cloth (a cape), as are three or more hanging
    // from the hips (a dress's chains; one there is a tail), else other
    u32 hip_hang = 0;
    for (s32 j = 0; j < nj; j++)
        if (!on_spine[j] && parent[j] >= 0 && parent[j] < nj && parent[j] == leg_branch && j != leg[0] && j != leg[1] && sub_n[j] &&
            sub_min[j] < floor_y + 0.45F * height)
            hip_hang++;
    for (s32 j = 0; j < nj; j++) {
        if (on_spine[j] || parent[j] < 0 || parent[j] >= nj || !on_spine[parent[j]] || j == leg[0] || j == leg[1] || j == arm[0] || j == arm[1]) continue;
        u32 nsub = 0;   // (a joint or two of its own: the body's (a belly, a pocket), taking the spine joint's class below)
        for (s32 k = 0; k < nj; k++)
            for (s32 q = k, g = 0; q >= 0 && q < nj && g < 512; q = parent[q], g++)
                if (q == j) {
                    nsub++;
                    break;
                }
        if (nsub <= 2) {
            mark_subtree(parent, nj, j, 255, cls);
            continue;
        }
        const bool hangs = sub_n[j] && sub_min[j] < floor_y + 0.45F * height && jpos[j][1] < hp.y && (parent[j] != leg_branch || hip_hang >= 3);
        mark_subtree(parent, nj, j, hangs ? SUIT_C_CLOTH : SUIT_C_OTHER, cls);
    }
    for (int s = 0; s < 2; s++) {
        if (leg[s] >= 0) {   // a leg: its joints, the ones near the floor the foot
            mark_subtree(parent, nj, leg[s], SUIT_C_LEG, cls);
            for (s32 k = 0; k < nj; k++) {
                s32 q = k;
                for (int g = 0; g < 64 && q >= 0 && q != leg[s]; g++) q = parent[q];
                // (the joint near the floor, or one whose own vertices sit low: the shoe the ankle carries)
                if (q == leg[s] && (jpos[k][1] < floor_y + 0.07F * height || (vcount[k] && vsum[k][1] / (f32)vcount[k] < floor_y + 0.085F * height)))
                    cls[k] = SUIT_C_FOOT;
            }
        }
        if (arm[s] >= 0) {   // an arm: the last joint with vertices down its heaviest chain is the hand, with all below it
            mark_subtree(parent, nj, arm[s], SUIT_C_ARM, cls);
            // (or the joint the fingers branch from: three children or more, the deepest such down the chain, as a forearm's roll
            // joints can branch off the wrist too: Melee's Zelda)
            s32 k = arm[s], hand = -1, fork = -1;
            for (int g = 0; g < 64 && k >= 0; g++) {
                if (vcount[k] && fork < 0) hand = k;
                s32 best = -1, nkids = 0;
                u32 bn = 0;
                for (s32 c = 0; c < nj; c++)
                    if (parent[c] == k) {
                        nkids++;
                        if (sub_n[c] > bn) bn = sub_n[c], best = c;
                    }
                if (nkids >= 3 && g > 0) fork = k;
                k = best;
            }
            if (fork >= 0) hand = fork;
            if (hand >= 0 && hand != arm[s]) mark_subtree(parent, nj, hand, SUIT_C_HAND, cls);
        }
    }
    // the spine's own joints
    for (s32 j = 0; j < nj; j++) {
        if (!on_spine[j]) continue;
        if (j == head) cls[j] = SUIT_C_HEAD;
        else if (leg_branch >= 0 && dep[j] < dep[leg_branch]) cls[j] = SUIT_C_OTHER;   // above the hips in the tree: the root's frames
        else if (j == leg_branch) cls[j] = SUIT_C_HIP;
        else if (arm_branch >= 0 && dep[j] <= dep[arm_branch]) cls[j] = SUIT_C_TORSO;
        else cls[j] = SUIT_C_NECK;
    }
    {   // below the head: the head, but for limbs hung from it (a head carried on the chest's joint, SSB64's Captain Falcon: the
        // arms leave from it, and it is the torso; the caller cuts the face off by height)
        u8 *keep = malloc((size_t)nj);
        for (s32 j = 0; j < nj; j++) keep[j] = cls[j] == SUIT_C_ARM || cls[j] == SUIT_C_HAND;
        bool limbs = false;
        for (s32 j = 0; j < nj; j++) {
            if (!keep[j]) continue;
            for (s32 q = j, g = 0; q >= 0 && q < nj && g < 512; q = parent[q], g++)
                if (q == head) limbs = true;
        }
        u8 *h = malloc((size_t)nj);
        memcpy(h, cls, (size_t)nj);
        mark_subtree(parent, nj, head, SUIT_C_HEAD, h);
        for (s32 j = 0; j < nj; j++) cls[j] = keep[j] ? cls[j] : h[j];
        if (limbs) cls[head] = SUIT_C_TORSO;
        free(keep), free(h);
    }
    for (int pass = 0; pass < 3; pass++)   // (the body's small branches: their spine joint's class)
        for (s32 j = 0; j < nj; j++)
            if (cls[j] == 255) cls[j] = parent[j] >= 0 && parent[j] < nj && cls[parent[j]] != 255 ? cls[parent[j]] : (pass == 2 ? SUIT_C_OTHER : 255);
    if (leg_branch >= 0 && vcount[leg_branch] == 0)   // (the hips carry nothing: the joint above them is the body, the shirt)
        for (s32 j = 0; j < nj; j++)
            if (on_spine[j] && parent[j] == leg_branch) cls[j] = SUIT_C_TORSO;
    free(sub_n), free(sub_min), free(sub_s), free(dep), free(on_spine);
    return leg[0] >= 0 && leg[1] >= 0 && arm[0] >= 0 && arm[1] >= 0;
}

// --- the file ----------------------------------------------------------------------------------------------------------

void suit_facing_turn(const SuitEntry *e, f32 fwd[3])
{
    if (e->facing == 0.0F) return;
    const f32 a = e->facing * PI_F / 180.0F, c = cosf(a), s = sinf(a), x = fwd[0], z = fwd[2];
    fwd[0] = x * c + z * s, fwd[2] = -x * s + z * c;   // (about +y, counter-clockwise seen from above)
}

bool suit_body_facing(const RmModel *rm, const Mat43 *pal, const Mat43 *rest_pal, u32 npal, const u8 *vclass, f32 out[3])
{
    // the torso's vertices at both poses, about their centres (the turn about +y that best takes the one onto the other, least squares
    // in the floor's plane: arg of sum conj(b) w with b, w as x + iz)
    V3 cb = sv3(0, 0, 0), cw = sv3(0, 0, 0);
    u32 n = 0;
    for (u32 i = 0; i < rm->nv; i++) {
        const RmVertex *v = &rm->v[i];
        if (v->bone >= npal || vclass[i] != SUIT_C_TORSO) continue;
        cb = vadd(cb, m43_apply(&rest_pal[v->bone], vf(v->pos))), cw = vadd(cw, m43_apply(&pal[v->bone], vf(v->pos))), n++;
    }
    if (n < 12) return false;
    cb = vmul(cb, 1.0F / (f32)n), cw = vmul(cw, 1.0F / (f32)n);
    f64 sc = 0, ss = 0, sn = 0;
    for (u32 i = 0; i < rm->nv; i++) {
        const RmVertex *v = &rm->v[i];
        if (v->bone >= npal || vclass[i] != SUIT_C_TORSO) continue;
        const V3 b = vsub(m43_apply(&rest_pal[v->bone], vf(v->pos)), cb), w = vsub(m43_apply(&pal[v->bone], vf(v->pos)), cw);
        sc += (f64)(b.x * w.x + b.z * w.z), ss += (f64)(b.x * w.z - b.z * w.x);
        sn += sqrt((f64)(b.x * b.x + b.z * b.z) * (f64)(w.x * w.x + w.z * w.z));
    }
    // (a torso that changes its shape more than it turns, or is too thin across to say: no answer)
    if (sn <= 0.0 || sqrt(sc * sc + ss * ss) < 0.5 * sn) return false;
    const f32 phi = (f32)atan2(ss, sc);
    out[0] = -sinf(phi), out[1] = 0.0F, out[2] = cosf(phi);   // (+z, the bind pose's front, turned by phi)
    return true;
}

bool suit_body_facing_game(const char *game) { return game && !strcmp(game, "brawl") && !getenv("SUIT_FACE_FACING"); }   // (SUIT_FACE_FACING=1: the face's, to compare)

void suit_entry_clear(SuitEntry *e)
{
    memset(e, 0, sizeof *e);
    snprintf(e->how, sizeof e->how, "auto");
    snprintf(e->body, sizeof e->body, "humanoid");
    e->smooth = -1;
}

bool suit_entry_tweaked(const SuitEntry *e)
{
    if (!strcmp(e->how, "manual")) return true;
    for (int s = 0; s < SUIT_DECALS; s++)
        if (e->decal[s][2] != 0.0F) return true;
    return e->nbare || e->tee_front[2] != 0.0F || e->tee_rot_set || e->tee_hem != 0.0F || e->tee_oversize > 0.0F || e->facing != 0.0F || e->tee_band[0] > 0.0F ||
           e->tee_band[1] > 0.0F || e->decal_place[2] != 0.0F;
}

typedef struct SuitRec {
    char name[40], cos[16];
    SuitEntry e;
    char *note;    // the "# " lines right after the header (the batch's notes)
    char *extra;   // other lines, kept as they were
} SuitRec;

struct SuitFile {
    char *head;
    SuitRec *r;
    int n, cap;
};

static SuitRec *rec_find(const SuitFile *f, const char *name, const char *cos)
{
    for (int i = 0; i < f->n; i++)
        if (!strcmp(f->r[i].name, name) && !strcmp(f->r[i].cos, cos ? cos : "")) return &f->r[i];
    return NULL;
}

SuitEntry *suitfile_get(SuitFile *f, const char *fighter, const char *costume)
{
    SuitRec *r = rec_find(f, fighter, costume);
    return r ? &r->e : NULL;
}

SuitEntry *suitfile_put(SuitFile *f, const char *fighter, const char *costume)
{
    SuitRec *r = rec_find(f, fighter, costume);
    if (!r) {
        if (f->n == f->cap) f->cap = f->cap ? f->cap * 2 : 64, f->r = realloc(f->r, sizeof(SuitRec) * (size_t)f->cap);
        r = &f->r[f->n++];
        memset(r, 0, sizeof *r);
        snprintf(r->name, sizeof r->name, "%s", fighter);
        snprintf(r->cos, sizeof r->cos, "%s", costume ? costume : "");
        suit_entry_clear(&r->e);
    }
    r->e.set = true;
    return &r->e;
}

void suitfile_note(SuitFile *f, const char *fighter, const char *costume, const char *note)
{
    SuitRec *r = rec_find(f, fighter, costume);
    if (!r) return;
    free(r->note);
    r->note = NULL;
    if (!note || !note[0]) return;
    size_t n = strlen(note);
    r->note = malloc(n + 4);
    snprintf(r->note, n + 4, "# %s\n", note);
}

void suitfile_free(SuitFile *f)
{
    if (!f) return;
    for (int i = 0; i < f->n; i++) free(f->r[i].note), free(f->r[i].extra);
    free(f->r), free(f->head), free(f);
}

static void append(char **dst, const char *line)
{
    size_t a = *dst ? strlen(*dst) : 0, b = strlen(line);
    *dst = realloc(*dst, a + b + 2);
    memcpy(*dst + a, line, b);
    (*dst)[a + b] = '\n', (*dst)[a + b + 1] = 0;
}

static int parse_nums(const char *s, f32 *out, int n)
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

// ["a", "b"] into up to max names of size sz; returns the count.
static int parse_strs(const char *s, char *out, size_t sz, int max)
{
    int k = 0;
    while (*s && *s != '[') s++;
    if (*s != '[') return 0;
    for (s++; *s && *s != ']';) {
        if (*s != '"') {
            s++;
            continue;
        }
        s++;
        size_t i = 0;
        char tmp[128];
        while (*s && *s != '"' && i + 1 < sizeof tmp) tmp[i++] = *s++;
        tmp[i] = 0;
        if (*s == '"') s++;
        if (k < max) snprintf(out + (size_t)k * sz, sz, "%s", tmp), k++;
    }
    return k;
}

static void parse_str(const char *val, char *out, size_t n)
{
    const char *q = strchr(val, '"');
    out[0] = 0;
    if (!q) return;
    q++;
    size_t k = 0;
    while (*q && *q != '"' && k + 1 < n) out[k++] = *q++;
    out[k] = 0;
}

bool suit_entry_take_key(SuitEntry *e, const char *key, const char *val)
{
    if (!strcmp(key, "how")) parse_str(val, e->how, sizeof e->how);
    else if (!strcmp(key, "body")) parse_str(val, e->body, sizeof e->body);
    else if (!strcmp(key, "shirt")) e->nshirt = parse_strs(val, &e->shirt[0][0], sizeof e->shirt[0], SUIT_LIST);
    else if (!strcmp(key, "pants")) e->npants = parse_strs(val, &e->pants[0][0], sizeof e->pants[0], SUIT_LIST);
    else if (!strcmp(key, "none")) e->nnone = parse_strs(val, &e->none[0][0], sizeof e->none[0], SUIT_LIST);
    else if (!strcmp(key, "hide")) e->nhide = parse_strs(val, &e->hide[0][0], sizeof e->hide[0], SUIT_LIST);
    else if (!strcmp(key, "bare")) e->nbare = parse_strs(val, &e->bare[0][0], sizeof e->bare[0], SUIT_LIST);
    else if (!strcmp(key, "cut_above")) e->cut_above = (f32)atof(val);
    else if (!strcmp(key, "cut_below")) e->cut_below = (f32)atof(val);
    else if (!strcmp(key, "skirt")) e->skirt = strstr(val, "true") != NULL;
    else if (!strcmp(key, "keep_cloth")) e->keep_cloth = strstr(val, "true") != NULL;
    else if (!strcmp(key, "offset")) e->offset = (f32)atof(val);
    else if (!strcmp(key, "smooth")) e->smooth = atoi(val);
    else if (!strcmp(key, "inherit")) e->no_inherit = strstr(val, "false") != NULL;
    else if (!strcmp(key, "tee_front")) {
        f32 t[4] = { 0, 0, 1, 0 };
        const int n = parse_nums(val, t, 4);
        if (n >= 1) memcpy(e->tee_front, t, sizeof e->tee_front);
        if (e->tee_front[2] == 0.0F) e->tee_front[2] = 1.0F;
        if (n >= 4) e->tee_rot = (((s32)lrintf(t[3] / 90.0F) % 4) + 4) % 4 * 90, e->tee_rot_set = true;
    } else if (!strcmp(key, "decal_place")) {
        f32 t[3] = { 0, 0, 1 };
        if (parse_nums(val, t, 3) >= 1) memcpy(e->decal_place, t, sizeof e->decal_place);
        if (e->decal_place[2] == 0.0F) e->decal_place[2] = 1.0F;
    } else if (!strcmp(key, "tee_hem")) e->tee_hem = (f32)atof(val);
    else if (!strcmp(key, "facing")) e->facing = (f32)atof(val);
    else if (!strcmp(key, "tee_band")) parse_nums(val, e->tee_band, 2);
    else if (!strcmp(key, "tee_oversize")) e->tee_oversize = (f32)atof(val);
    else {
        for (int s = 0; s < SUIT_DECALS; s++)
            if (!strcmp(key, kSuitDecalName[s])) {
                f32 t[3] = { 0, 0, 1 };
                if (parse_nums(val, t, 3) >= 1) memcpy(e->decal[s], t, sizeof t);
                if (e->decal[s][2] == 0.0F) e->decal[s][2] = 1.0F;
                return true;
            }
        return false;
    }
    return true;
}

SuitFile *suitfile_load(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return calloc(1, sizeof(SuitFile));
    fseek(fp, 0, SEEK_END);
    const long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    char *text = malloc(n > 0 ? (size_t)n + 1 : 1);
    const size_t got = n > 0 ? fread(text, 1, (size_t)n, fp) : 0;
    text[got] = 0;
    fclose(fp);
    SuitFile *f = suitfile_parse(text);
    free(text);
    return f;
}

SuitFile *suitfile_parse(const char *text)
{
    SuitFile *f = calloc(1, sizeof *f);
    static char line[16384];
    SuitRec *cur = NULL;
    bool in_note = false;
    for (const char *q = text ? text : ""; *q;) {
        const char *eol = strchr(q, '\n');
        size_t len = eol ? (size_t)(eol - q) + 1 : strlen(q);
        if (len >= sizeof line) len = sizeof line - 1;
        memcpy(line, q, len), line[len] = 0;
        q = eol ? eol + 1 : q + strlen(q);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        const char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '[') {
            char name[64] = "";
            size_t k = 0;
            for (p++; *p && *p != ']' && k + 1 < sizeof name; p++) name[k++] = *p;
            name[k] = 0;
            char *dot = strchr(name, '.');
            if (dot) *dot = 0;
            SuitEntry *e = suitfile_put(f, name, dot ? dot + 1 : NULL);
            cur = (SuitRec *)((char *)e - offsetof(SuitRec, e));
            in_note = true;
            continue;
        }
        if (!cur) {
            if (*p || f->head) append(&f->head, line);
            continue;
        }
        if (!*p) continue;
        if (*p == '#') {
            append(in_note ? &cur->note : &cur->extra, line);
            continue;
        }
        in_note = false;
        char key[48];
        size_t k = 0;
        while (*p && *p != '=' && *p != ' ' && *p != '\t' && k + 1 < sizeof key) key[k++] = *p++;
        key[k] = 0;
        while (*p && *p != '=') p++;
        if (*p == '=') p++;
        if (!suit_entry_take_key(&cur->e, key, p)) append(&cur->extra, line);
    }
    return f;
}

const char *const kSuitEntryKey[SUIT_ENTRY_KEYS] = { "how",         "body",        "shirt",       "pants",       "none",      "hide",      "bare",
                                                      "cut_above",   "cut_below",   "skirt",       "keep_cloth",  "offset",    "smooth",    "facing",
                                                      "shirt_front", "shirt_back",  "pants_front", "cuff",        "belt",      "skirt_hem", "tee_front",
                                                      "decal_place", "tee_hem",     "tee_oversize", "tee_band",   "inherit" };

bool suit_entry_key_inherits(const char *key)
{
    return strcmp(key, "how") && strcmp(key, "body") && strcmp(key, "skirt") && strcmp(key, "keep_cloth") && strcmp(key, "inherit");
}

static void put_list(char *out, size_t n, const char *key, const char *names, size_t sz, int cnt)
{
    size_t o = (size_t)snprintf(out, n, "%s = [", key);
    for (int i = 0; i < cnt && o < n; i++) o += (size_t)snprintf(out + o, n - o, "%s\"%s\"", i ? ", " : "", names + (size_t)i * sz);
    if (o < n) snprintf(out + o, n - o, "]");
}

void suit_entry_line(const SuitEntry *e, bool costume, const char *key, char *out, size_t n)
{
    out[0] = 0;
    if (!strcmp(key, "how")) snprintf(out, n, "how = \"%s\"", e->how);
    else if (!strcmp(key, "body")) snprintf(out, n, "body = \"%s\"", e->body);
    else if (!strcmp(key, "shirt")) {
        if (e->nshirt || !costume) put_list(out, n, key, &e->shirt[0][0], sizeof e->shirt[0], e->nshirt);
    } else if (!strcmp(key, "pants")) {
        if (e->npants || !costume) put_list(out, n, key, &e->pants[0][0], sizeof e->pants[0], e->npants);
    } else if (!strcmp(key, "none")) {
        if (e->nnone || !costume) put_list(out, n, key, &e->none[0][0], sizeof e->none[0], e->nnone);
    } else if (!strcmp(key, "hide")) {
        if (e->nhide || !costume) put_list(out, n, key, &e->hide[0][0], sizeof e->hide[0], e->nhide);
    } else if (!strcmp(key, "bare")) {
        if (e->nbare) put_list(out, n, key, &e->bare[0][0], sizeof e->bare[0], e->nbare);
    } else if (!strcmp(key, "cut_above")) {
        if (e->cut_above > 0) snprintf(out, n, "cut_above = %.3f", (double)e->cut_above);
    } else if (!strcmp(key, "cut_below")) {
        if (e->cut_below > 0) snprintf(out, n, "cut_below = %.3f", (double)e->cut_below);
    } else if (!strcmp(key, "skirt")) {
        if (e->skirt || !costume) snprintf(out, n, "skirt = %s", e->skirt ? "true" : "false");
    } else if (!strcmp(key, "keep_cloth")) {
        if (e->keep_cloth) snprintf(out, n, "keep_cloth = true");
    } else if (!strcmp(key, "offset")) {
        if (e->offset > 0) snprintf(out, n, "offset = %.4f", (double)e->offset);
    } else if (!strcmp(key, "smooth")) {
        if (e->smooth >= 0) snprintf(out, n, "smooth = %d", (int)e->smooth);
    } else if (!strcmp(key, "facing")) {
        if (e->facing != 0.0F) snprintf(out, n, "facing = %g", (double)e->facing);
    } else if (!strcmp(key, "tee_front")) {
        if (e->tee_front[2] != 0.0F || e->tee_rot_set) {
            const f32 sc = e->tee_front[2] != 0.0F ? e->tee_front[2] : 1.0F;
            if (e->tee_rot_set)
                snprintf(out, n, "tee_front = [%.3f, %.3f, %.3f, %d]", (double)e->tee_front[0], (double)e->tee_front[1], (double)sc, (int)e->tee_rot);
            else snprintf(out, n, "tee_front = [%.3f, %.3f, %.3f]", (double)e->tee_front[0], (double)e->tee_front[1], (double)sc);
        }
    } else if (!strcmp(key, "decal_place")) {
        if (e->decal_place[2] != 0.0F)
            snprintf(out, n, "decal_place = [%.3f, %.3f, %.3f]", (double)e->decal_place[0], (double)e->decal_place[1], (double)e->decal_place[2]);
    } else if (!strcmp(key, "tee_hem")) {
        if (e->tee_hem != 0.0F) snprintf(out, n, "tee_hem = %.3f", (double)e->tee_hem);
    } else if (!strcmp(key, "tee_oversize")) {
        if (e->tee_oversize > 0.0F) snprintf(out, n, "tee_oversize = %.3f", (double)e->tee_oversize);
    } else if (!strcmp(key, "tee_band")) {
        if (e->tee_band[0] > 0.0F || e->tee_band[1] > 0.0F) snprintf(out, n, "tee_band = [%.3f, %.3f]", (double)e->tee_band[0], (double)e->tee_band[1]);
    } else if (!strcmp(key, "inherit")) {
        if (costume && e->no_inherit) snprintf(out, n, "inherit = false");
    } else {
        for (int s = 0; s < SUIT_DECALS; s++)
            if (!strcmp(key, kSuitDecalName[s]) && e->decal[s][2] != 0.0F)
                snprintf(out, n, "%s = [%.3f, %.3f, %.3f]", kSuitDecalName[s], (double)e->decal[s][0], (double)e->decal[s][1], (double)e->decal[s][2]);
    }
}

bool suitfile_save(const SuitFile *f, const char *path)
{
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return false;
    if (f->head) fputs(f->head, fp);
    static char ln[8192];
    for (int i = 0; i < f->n; i++) {
        const SuitRec *r = &f->r[i];
        if (i || f->head) fputc('\n', fp);
        if (r->cos[0]) fprintf(fp, "[%s.%s]\n", r->name, r->cos);
        else fprintf(fp, "[%s]\n", r->name);
        if (r->note) fputs(r->note, fp);
        for (int k = 0; k < SUIT_ENTRY_KEYS; k++) {
            suit_entry_line(&r->e, r->cos[0] != 0, kSuitEntryKey[k], ln, sizeof ln);
            if (ln[0]) fprintf(fp, "%s\n", ln);
        }
        if (r->extra) fputs(r->extra, fp);
    }
    bool ok = fflush(fp) == 0;
    ok = fclose(fp) == 0 && ok;
    if (ok) ok = rename(tmp, path) == 0;
    else remove(tmp);
    return ok;
}

bool suitfile_resolve(SuitFile *f, const char *fighter, const char *costume, SuitEntry *out, bool *own)
{
    SuitEntry *base = suitfile_get(f, fighter, NULL);
    SuitEntry *c = costume && costume[0] ? suitfile_get(f, fighter, costume) : NULL;
    if (own) *own = c != NULL;
    if (!c && !base) return false;
    *out = c ? *c : *base;
    if (c && base && !c->no_inherit) {
        if (!out->nshirt && !out->npants && !out->nnone) {
            memcpy(out->shirt, base->shirt, sizeof out->shirt), memcpy(out->pants, base->pants, sizeof out->pants);
            memcpy(out->none, base->none, sizeof out->none);
            out->nshirt = base->nshirt, out->npants = base->npants, out->nnone = base->nnone;
        }
        if (!out->nhide) memcpy(out->hide, base->hide, sizeof out->hide), out->nhide = base->nhide;
        if (!out->nbare) memcpy(out->bare, base->bare, sizeof out->bare), out->nbare = base->nbare;
        if (out->offset <= 0) out->offset = base->offset;
        if (out->smooth < 0) out->smooth = base->smooth;
        if (out->cut_above <= 0) out->cut_above = base->cut_above;
        if (out->cut_below <= 0) out->cut_below = base->cut_below;
        for (int s = 0; s < SUIT_DECALS; s++)
            if (out->decal[s][2] == 0.0F) memcpy(out->decal[s], base->decal[s], sizeof out->decal[s]);
        if (out->tee_front[2] == 0.0F) memcpy(out->tee_front, base->tee_front, sizeof out->tee_front);
        if (!out->tee_rot_set) out->tee_rot = base->tee_rot, out->tee_rot_set = base->tee_rot_set;
        if (out->tee_hem == 0.0F) out->tee_hem = base->tee_hem;
        if (out->decal_place[2] == 0.0F) memcpy(out->decal_place, base->decal_place, sizeof out->decal_place);
        if (out->facing == 0.0F) out->facing = base->facing;
        if (out->tee_band[0] <= 0.0F && out->tee_band[1] <= 0.0F) memcpy(out->tee_band, base->tee_band, sizeof out->tee_band);
        if (out->tee_oversize <= 0.0F) out->tee_oversize = base->tee_oversize;
    }
    return true;
}

static s32 list_region(const SuitEntry *e, const char *n)
{
    for (int i = 0; i < e->nnone; i++)
        if (!strcmp(e->none[i], n)) return SUIT_R_NONE;
    for (int i = 0; i < e->nshirt; i++)
        if (!strcmp(e->shirt[i], n)) return SUIT_R_SHIRT;
    for (int i = 0; i < e->npants; i++)
        if (!strcmp(e->pants[i], n)) return SUIT_R_PANTS;
    return -1;
}

void suit_joint_regions(const SuitEntry *e, const char (*name)[32], const s16 *parent, s32 nj, u8 *region)
{
    for (s32 j = 0; j < nj; j++) {
        s32 r = -1;
        for (s32 k = j, g = 0; k >= 0 && k < nj && g < 512 && r < 0; k = parent[k], g++) r = list_region(e, name[k]);
        region[j] = (u8)(r < 0 ? SUIT_R_NONE : r);
    }
}

void suit_entry_from_classes(SuitEntry *e, const char (*name)[32], const s16 *parent, s32 nj, const u8 *cls)
{
    e->nshirt = e->npants = e->nnone = 0;
    snprintf(e->body, sizeof e->body, "humanoid");
    for (s32 j = 0; j < nj; j++) {
        const s32 r = suit_class_region(cls[j]);
        const s32 pr = parent[j] >= 0 && parent[j] < nj ? suit_class_region(cls[parent[j]]) : SUIT_R_NONE;
        if (r == pr) continue;
        if (r == SUIT_R_SHIRT && e->nshirt < SUIT_LIST) snprintf(e->shirt[e->nshirt++], 32, "%s", name[j]);
        else if (r == SUIT_R_PANTS && e->npants < SUIT_LIST) snprintf(e->pants[e->npants++], 32, "%s", name[j]);
        else if (r == SUIT_R_NONE && e->nnone < SUIT_LIST) snprintf(e->none[e->nnone++], 32, "%s", name[j]);
    }
}

// --- the sets ------------------------------------------------------------------------------------------------------------

static void set_default(SuitSet *s, const char *name)
{
    memset(s, 0, sizeof *s);
    snprintf(s->name, sizeof s->name, "%s", name);
    s->color[0] = 30, s->color[1] = 30, s->color[2] = 34;
}

const SuitTuning kSuitTuningDefault = { SUIT_OFFSET_DEFAULT, SUIT_SMOOTH_DEFAULT, 0.04F, 0.62F, 21.77F, 0.0035F, 0.86F, 0.07F };
const char *const kSuitTuningKey[SUIT_TUNING_KEYS] = { "offset", "smooth", "cover", "skirt_length", "skirt_flare", "skirt_gravity", "skirt_damping", "skirt_stiffness" };

f32 suit_tuning_get(const SuitTuning *t, int k)
{
    switch (k) {
    case 0: return t->offset;
    case 1: return (f32)t->smooth;
    case 2: return t->cover;
    case 3: return t->skirt_length;
    case 4: return t->skirt_flare;
    case 5: return t->skirt_gravity;
    case 6: return t->skirt_damping;
    case 7: return t->skirt_stiffness;
    default: return 0.0F;
    }
}

void suit_tuning_put(SuitTuning *t, int k, f32 v)
{
    switch (k) {
    case 0: t->offset = v; break;
    case 1: t->smooth = (s32)lrintf(v); break;
    case 2: t->cover = v; break;
    case 3: t->skirt_length = v; break;
    case 4: t->skirt_flare = v; break;
    case 5: t->skirt_gravity = v; break;
    case 6: t->skirt_damping = v; break;
    case 7: t->skirt_stiffness = v; break;
    default: break;
    }
}

void suit_tuning_line(const SuitTuning *t, int k, char *out, size_t n)
{
    out[0] = 0;
    if (k < 0 || k >= SUIT_TUNING_KEYS) return;
    const f32 v = suit_tuning_get(t, k), d = suit_tuning_get(&kSuitTuningDefault, k);
    if (fabsf(v - d) <= 1e-6F * fmaxf(1.0F, fabsf(d))) return;
    if (k == 1) snprintf(out, n, "%s = %d", kSuitTuningKey[k], (int)t->smooth);
    else snprintf(out, n, "%s = %g", kSuitTuningKey[k], (double)v);
}

void suit_sets_load(SuitSets *ss, const char *path)
{
    memset(ss, 0, sizeof *ss);
    set_default(&ss->set[ss->n++], "plain");
    ss->tuning = kSuitTuningDefault;
    FILE *fp = fopen(path, "rb");
    if (!fp) return;
    char line[1024];
    SuitSet *cur = NULL;
    bool tuning = false;
    while (fgets(line, sizeof line, fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || !*p) continue;
        if (*p == '[') {
            cur = NULL;
            tuning = !strncmp(p, "[tuning]", 8);
            if (strncmp(p, "[set.", 5)) continue;
            char name[32];
            size_t k = 0;
            for (p += 5; *p && *p != ']' && k + 1 < sizeof name; p++) name[k++] = *p;
            name[k] = 0;
            cur = (SuitSet *)suit_sets_find(ss, name);
            if (!cur && ss->n < SUIT_MAX_SETS) cur = &ss->set[ss->n++], set_default(cur, name);
            continue;
        }
        if (!cur && !tuning) continue;
        char key[48];
        size_t k = 0;
        while (*p && *p != '=' && *p != ' ' && *p != '\t' && k + 1 < sizeof key) key[k++] = *p++;
        key[k] = 0;
        while (*p && *p != '=') p++;
        if (*p == '=') p++;
        if (tuning) {   // [tuning]: the global knobs (numbers; a value out of its sense is left at the default)
            for (int t = 0; t < SUIT_TUNING_KEYS; t++) {
                if (strcmp(key, kSuitTuningKey[t])) continue;
                const f32 v = (f32)atof(p);
                if (t == 1 ? v >= 0.0F && v <= 64.0F : t == 6 || t == 7 ? v >= 0.0F && v <= 1.0F : v >= 0.0F && v < 1e4F) suit_tuning_put(&ss->tuning, t, v);
            }
            continue;
        }
        char val[96];
        parse_str(p, val, sizeof val);
        if (!strcmp(key, "color")) {
            unsigned r, g, b;
            if (val[0] == '#' && sscanf(val + 1, "%02x%02x%02x", &r, &g, &b) == 3) cur->color[0] = (u8)r, cur->color[1] = (u8)g, cur->color[2] = (u8)b;
            continue;
        }
        for (int s = 0; s < SUIT_DECALS; s++)
            if (!strcmp(key, kSuitDecalName[s])) snprintf(cur->file[s], sizeof cur->file[s], "%s", val);
    }
    fclose(fp);
}

const SuitSet *suit_sets_find(const SuitSets *s, const char *name)
{
    for (s32 i = 0; i < s->n; i++)
        if (!strcmp(s->set[i].name, name)) return &s->set[i];
    return NULL;
}

u8 *suit_cut_load(const char *cut, const char *image, s32 *w, s32 *h)
{
    int iw, ih, n;
    size_t len = 0;
    u8 *cb = cut && cut[0] ? smfile_read(cut, &len) : NULL;   // (loose or packed: read once, for the look and the decode)
    if (!cb || len > 0x7fffffff || !stbi_info_from_memory(cb, (int)len, &iw, &ih, &n)) {
        free(cb);
        return NULL;
    }
    if (!weebcut_is_mask_name(cut) && n != 1 && n != 2) {   // (the old form: the RGBA itself)
        u8 *rgba = stbi_load_from_memory(cb, (int)len, w, h, &n, 4);
        free(cb);
        return rgba;
    }
    int mw, mh, pw, ph;
    u8 *mask = stbi_load_from_memory(cb, (int)len, &mw, &mh, &n, 1);
    free(cb);
    u8 *pic = mask && image && image[0] ? smimg_load(image, &pw, &ph, &n, 4) : NULL;
    if (!pic || pw != mw || ph != mh) {   // (no picture, or not the mask's: no cut-out; the caller draws the picture whole)
        if (pic) stbi_image_free(pic);
        if (mask) stbi_image_free(mask);
        return NULL;
    }
    weebcut_join(pic, mask, pw, ph);
    stbi_image_free(mask);
    *w = pw, *h = ph;
    return pic;
}

static u8 *detail_load(const char *path, const char *image, s32 slot, s32 *w, s32 *h, bool fit, f32 *aspect, bool alpha)
{
    int iw, ih, n;
    u8 *src = alpha ? suit_cut_load(path, image, &iw, &ih) : smimg_load(path, &iw, &ih, &n, 4);
    if (!src) return NULL;
    s32 W, H;
    suit_decal_size(slot, &W, &H);
    u8 *o = malloc((size_t)W * H * 4);
    // nearest sample to the slot's size; magenta (within 40 per channel) see-through
    if (aspect) *aspect = (f32)iw / (f32)ih;
    for (s32 y = 0; y < H; y++)
        for (s32 x = 0; x < W; x++) {
            if (fit) {   // a photograph-like picture: the whole picture on the slot's square (the shell crops it to its frame), bilinear
                u8 *d = o + ((size_t)y * W + x) * 4;
                const f32 u = ((f32)x + 0.5F) * (f32)iw / (f32)W - 0.5F, v = ((f32)y + 0.5F) * (f32)ih / (f32)H - 0.5F;
                {
                    const f32 uu = u < 0 ? 0 : u, vv = v < 0 ? 0 : v;
                    s32 x0 = (s32)uu, y0 = (s32)vv;
                    if (x0 > iw - 1) x0 = iw - 1;
                    if (y0 > ih - 1) y0 = ih - 1;
                    const s32 x1 = x0 + 1 < iw ? x0 + 1 : x0, y1 = y0 + 1 < ih ? y0 + 1 : y0;
                    const f32 ax = uu - (f32)x0, ay = vv - (f32)y0;
                    for (s32 c = 0; c < (alpha ? 4 : 3); c++) {   // (a cut-out: its matte too)
                        const f32 t = src[((size_t)y0 * iw + x0) * 4 + c] * (1 - ax) + src[((size_t)y0 * iw + x1) * 4 + c] * ax;
                        const f32 b = src[((size_t)y1 * iw + x0) * 4 + c] * (1 - ax) + src[((size_t)y1 * iw + x1) * 4 + c] * ax;
                        d[c] = (u8)(t * (1 - ay) + b * ay + 0.5F);
                    }
                    if (!alpha) d[3] = 255;
                }
                if (x == 0 || y == 0 || x == W - 1 || y == H - 1) d[3] = 0;
                continue;
            }
            const s32 sx = (s32)((x + 0.5F) * iw / W), sy = (s32)((y + 0.5F) * ih / H);
            const u8 *q = src + ((size_t)(sy < ih ? sy : ih - 1) * iw + (size_t)(sx < iw ? sx : iw - 1)) * 4;
            u8 *d = o + ((size_t)y * W + x) * 4;
            const bool key = q[0] >= 170 && q[2] >= 170 && q[1] <= 70 && abs((int)q[0] - (int)q[2]) <= 40;   // (the templates' guide magenta too)
            d[0] = q[0], d[1] = q[1], d[2] = q[2], d[3] = key || q[3] < 128 ? 0 : 255;
            if (x == 0 || y == 0 || x == W - 1 || y == H - 1) d[3] = 0;   // (clamped edges show nothing)
        }
    stbi_image_free(src);
    // the see-through texels take the colour of the nearest drawn ones (a few rounds of spreading): no pink fringe when filtered
    u8 *done = malloc((size_t)W * H);
    for (s32 i = 0; i < W * H; i++) done[i] = o[(size_t)i * 4 + 3] != 0;
    for (int round = 0; round < 6; round++) {
        u8 *nd = malloc((size_t)W * H);
        memcpy(nd, done, (size_t)W * H);
        for (s32 y = 0; y < H; y++)
            for (s32 x = 0; x < W; x++) {
                if (done[y * W + x]) continue;
                int sum[3] = { 0, 0, 0 }, cnt = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        const s32 X = x + dx, Y = y + dy;
                        if (X < 0 || Y < 0 || X >= W || Y >= H || !done[Y * W + X]) continue;
                        const u8 *q = o + ((size_t)Y * W + X) * 4;
                        sum[0] += q[0], sum[1] += q[1], sum[2] += q[2], cnt++;
                    }
                if (!cnt) continue;
                u8 *d = o + ((size_t)y * W + x) * 4;
                d[0] = (u8)(sum[0] / cnt), d[1] = (u8)(sum[1] / cnt), d[2] = (u8)(sum[2] / cnt);
                nd[y * W + x] = 1;
            }
        free(done);
        done = nd;
    }
    // what stayed unreached: the suit's dark (never pink)
    for (s32 i = 0; i < W * H; i++)
        if (!done[i]) o[(size_t)i * 4] = o[(size_t)i * 4 + 1] = o[(size_t)i * 4 + 2] = 30;
    free(done);
    *w = W, *h = H;
    return o;
}

u8 *suit_detail_load(const char *path, s32 slot, s32 *w, s32 *h) { return detail_load(path, NULL, slot, w, h, false, NULL, false); }
u8 *suit_detail_load_photo(const char *path, s32 slot, s32 *w, s32 *h, f32 *aspect) { return detail_load(path, NULL, slot, w, h, true, aspect, false); }
u8 *suit_detail_load_cutout(const char *cut, const char *image, s32 slot, s32 *w, s32 *h, f32 *aspect)
{
    return detail_load(cut, image, slot, w, h, true, aspect, true);
}

// --- the shell -----------------------------------------------------------------------------------------------------------

typedef struct Tri { u32 v[3]; u32 p[3]; u32 part, draw; u8 flip; } Tri;

// A point hash (positions welded on a fine grid).
typedef struct PHash { s32 *key; u32 *val; u32 cap; } PHash;
static u32 ph_slot(const PHash *h, const s32 k[3])
{
    u32 x = (u32)k[0] * 73856093u ^ (u32)k[1] * 19349663u ^ (u32)k[2] * 83492791u;
    return x & (h->cap - 1);
}
static u32 ph_get(PHash *h, const s32 k[3], u32 next, bool *made)
{
    u32 i = ph_slot(h, k);
    for (;;) {
        if (h->val[i] == 0xFFFFFFFFu) {
            memcpy(&h->key[i * 3], k, sizeof(s32) * 3);
            h->val[i] = next;
            *made = true;
            return next;
        }
        if (!memcmp(&h->key[i * 3], k, sizeof(s32) * 3)) {
            *made = false;
            return h->val[i];
        }
        i = (i + 1) & (h->cap - 1);
    }
}

// An edge hash: (a, b) a < b -> its triangles (all), its shell triangles and the last shell triangle.
typedef struct EHash { u64 *key; u32 *all, *cnt; u32 *tri; u32 cap; } EHash;
static u32 eh_slot(const EHash *h, u64 k) { return (u32)((k * 0x9E3779B97F4A7C15ull) >> 40) & (h->cap - 1); }
static void eh_add(EHash *h, u32 a, u32 b, u32 t, bool shell)
{
    const u64 k = a < b ? (u64)a << 32 | b : (u64)b << 32 | a;
    u32 i = eh_slot(h, k);
    for (;;) {
        if (!h->all[i]) {
            h->key[i] = k, h->all[i] = 1, h->cnt[i] = shell, h->tri[i] = t;
            return;
        }
        if (h->key[i] == k) {
            h->all[i]++;
            if (shell) h->cnt[i]++, h->tri[i] = t;
            return;
        }
        i = (i + 1) & (h->cap - 1);
    }
}

typedef struct VBuf { RmVertex *v; u32 n, cap; } VBuf;
static RmVertex *vb_push(VBuf *b)
{
    if (b->n == b->cap) b->cap = b->cap ? b->cap * 2 : 768, b->v = realloc(b->v, sizeof(RmVertex) * b->cap);
    RmVertex *o = &b->v[b->n++];
    memset(o, 0, sizeof *o);
    return o;
}

static void draw_defaults(RmDraw *d)
{
    memset(d, 0, sizeof *d);
    for (int k = 0; k < RM_MAPS; k++) d->tex[k] = -1, d->texmtx[k][0] = d->texmtx[k][4] = 1.0F;
    d->amb[0] = d->amb[1] = d->amb[2] = d->amb[3] = 255;
    d->nstages = 1;
}

static void shell_material(RmDraw *d)
{
    draw_defaults(d);
    d->flags = RM_STAGED | RM_ZTEST | RM_ZWRITE;
    d->layer = 0;
    d->chan = RM_CHAN_LIT_VTX;
    d->shininess = 8.0F;
    RmStage *st = &d->stage[0];
    st->map = -1;
    st->cin[0] = RM_IN_ZERO, st->cin[1] = RM_IN_RAS1C, st->cin[2] = RM_IN_KC, st->cin[3] = RM_IN_RAS0C;   // lit colour + a faint sheen (k x the highlight)
    st->k[0] = st->k[1] = st->k[2] = 40, st->k[3] = 255;
    st->ain[3] = RM_IN_ONE;
    st->cclamp = st->aclamp = 1;
}

static void decal_material(RmDraw *d, s32 tex)
{
    draw_defaults(d);
    d->flags = RM_STAGED | RM_ZTEST | RM_ZWRITE | RM_ALPHA_TEST | RM_DECAL;
    d->alpha_ref = 0.5F;
    d->layer = 2;
    d->chan = RM_CHAN_LIT_VTX;
    d->tex[0] = tex;
    d->texgen[0] = RM_TG_UV0;
    d->wrap[0][0] = d->wrap[0][1] = RM_WRAP_CLAMP;
    RmStage *st = &d->stage[0];
    st->map = 0;
    st->cin[0] = RM_IN_ZERO, st->cin[1] = RM_IN_TEXC, st->cin[2] = RM_IN_RAS0C, st->cin[3] = RM_IN_ZERO;   // the texel, lit
    st->ain[0] = st->ain[1] = st->ain[2] = RM_IN_ZERO, st->ain[3] = RM_IN_TEXA;
    st->cclamp = st->aclamp = 1;
}

static f32 pctl(f32 *a, u32 n, f32 q)
{
    if (!n) return 0;
    // (a partial sort is enough for a few thousand values: a plain insertion sort of a copy)
    f32 *s = malloc(sizeof *s * n);
    memcpy(s, a, sizeof *s * n);
    for (u32 i = 1; i < n; i++) {
        f32 x = s[i];
        u32 j = i;
        while (j > 0 && s[j - 1] > x) s[j] = s[j - 1], j--;
        s[j] = x;
    }
    u32 k = (u32)(q * (f32)(n - 1) + 0.5F);
    f32 r = s[k < n ? k : n - 1];
    free(s);
    return r;
}

static void nrm8(s8 *o, V3 n)
{
    o[0] = (s8)lrintf(n.x * 127.0F), o[1] = (s8)lrintf(n.y * 127.0F), o[2] = (s8)lrintf(n.z * 127.0F), o[3] = 0;
}

typedef struct Build {
    const SuitShellIn *in;
    Tri *t;
    u32 nt;
    u32 np;                       // points
    V3 *x, *s, *n;                // the point's body position, shell position, normal
    u8 *reg, *cls, *ring;         // region, class, distance from the shell's edge (0..3)
    u8 *used;                     // in a shell triangle
    u32 *nb_first, *nb;           // neighbours (CSR)
    u8 *tin;                      // [nt] 1: a shell triangle
    u8 *treg;                     // [nt] its region
    Mat43 *inv;                   // [npal] the inverse palette (lazily)
    u8 *inv_ok;
} Build;

static const Mat43 *inv_of(Build *b, u32 slot)
{
    if (!b->inv_ok[slot]) b->inv_ok[slot] = m43_inverse(&b->in->pal[slot], &b->inv[slot]) ? 1 : 2;
    return b->inv_ok[slot] == 1 ? &b->inv[slot] : NULL;
}

// A shell vertex for corner k of triangle t at world position w with world normal nw, in the corner's slot space.
static bool emit(Build *b, VBuf *vb, const Tri *t, int k, V3 w, V3 nw, const u8 col[4], f32 u, f32 v)
{
    const RmVertex *src = &b->in->rm->v[t->v[k]];
    const Mat43 *iv = inv_of(b, src->bone);
    if (!iv) return false;
    RmVertex *o = vb_push(vb);
    fv(o->pos, m43_apply(iv, w));
    // the normal into the slot's space: the transpose of the slot's linear part
    const Mat43 *m = &b->in->pal[src->bone];
    V3 nl = sv3(nw.x * m->m[0][0] + nw.y * m->m[0][1] + nw.z * m->m[0][2], nw.x * m->m[1][0] + nw.y * m->m[1][1] + nw.z * m->m[1][2],
               nw.x * m->m[2][0] + nw.y * m->m[2][1] + nw.z * m->m[2][2]);
    nrm8(o->nrm, vnorm(nl, sv3(0, 1, 0)));
    memcpy(o->color, col, 4);
    o->uv0[0] = u, o->uv0[1] = v;
    o->bone = src->bone;
    return true;
}

// A polygon corner being clipped: shell and body positions, normal, the triangle corner whose slot it takes.
typedef struct CV { V3 s, x, n; int k; } CV;

static int clip_poly(const CV *in, int n, f32 y, bool keep_below, CV *out)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        const CV *a = &in[i], *b = &in[(i + 1) % n];
        const bool ia = keep_below ? a->x.y <= y : a->x.y >= y, ib = keep_below ? b->x.y <= y : b->x.y >= y;
        if (ia) out[m++] = *a;
        if (ia != ib) {
            const f32 t = (y - a->x.y) / (b->x.y - a->x.y);
            CV c;
            c.s = vadd(a->s, vmul(vsub(b->s, a->s), t)), c.x = vadd(a->x, vmul(vsub(b->x, a->x), t));
            c.n = vnorm(vadd(a->n, vmul(vsub(b->n, a->n), t)), a->n);
            c.k = t < 0.5F ? a->k : b->k;
            out[m++] = c;
        }
    }
    return m;
}

static bool emit(Build *b, VBuf *vb, const Tri *t, int k, V3 w, V3 nw, const u8 col[4], f32 u, f32 v);

// A shell triangle, cut by the input's planes (in->cut_above_y / cut_below_y on the body's heights), each cut edge closed by a lip.
static bool clip_emit(Build *b, VBuf *vb, const Tri *t, const u8 *col, f32 off, bool lips, SuitShellInfo *info)
{
    CV poly[8], tmp[8];
    int n = 3;
    for (int k = 0; k < 3; k++) poly[k].s = b->s[t->p[k]], poly[k].x = b->x[t->p[k]], poly[k].n = b->n[t->p[k]], poly[k].k = k;
    const SuitShellIn *in = b->in;
    bool cut = false;
    if (in->cut_above_y > in->cut_below_y) {
        f32 lo = 1e30F, hi = -1e30F;
        for (int k = 0; k < 3; k++) lo = fminf(lo, poly[k].x.y), hi = fmaxf(hi, poly[k].x.y);
        if (lo > in->cut_above_y || hi < in->cut_below_y) return true;   // (wholly outside: nothing, and that's fine)
        if (hi > in->cut_above_y) n = clip_poly(poly, n, in->cut_above_y, true, tmp), memcpy(poly, tmp, sizeof(CV) * (size_t)n), cut = true;
        if (n >= 3 && lo < in->cut_below_y) n = clip_poly(poly, n, in->cut_below_y, false, tmp), memcpy(poly, tmp, sizeof(CV) * (size_t)n), cut = true;
    }
    if (n < 3) return true;
    for (int i = 1; i + 1 < n; i++)
        if (!emit(b, vb, t, poly[0].k, poly[0].s, poly[0].n, col, 0, 0) || !emit(b, vb, t, poly[i].k, poly[i].s, poly[i].n, col, 0, 0) ||
            !emit(b, vb, t, poly[i + 1].k, poly[i + 1].s, poly[i + 1].n, col, 0, 0))
            return false;
    if (!cut || !lips) return true;
    // the lips along the cut: edges whose two ends lie on a plane
    for (int i = 0; i < n; i++) {
        const CV *a = &poly[i], *c = &poly[(i + 1) % n];
        const bool on_a = fabsf(a->x.y - in->cut_above_y) < 1e-5F * in->height || fabsf(a->x.y - in->cut_below_y) < 1e-5F * in->height;
        const bool on_c = fabsf(c->x.y - in->cut_above_y) < 1e-5F * in->height || fabsf(c->x.y - in->cut_below_y) < 1e-5F * in->height;
        if (!on_a || !on_c) continue;
        const V3 ia = vsub(a->x, vmul(a->n, 0.35F * off)), ic = vsub(c->x, vmul(c->n, 0.35F * off));
        if (!emit(b, vb, t, a->k, a->s, a->n, col, 0, 0) || !emit(b, vb, t, c->k, c->s, c->n, col, 0, 0) || !emit(b, vb, t, c->k, ic, c->n, col, 0, 0) ||
            !emit(b, vb, t, a->k, a->s, a->n, col, 0, 0) || !emit(b, vb, t, c->k, ic, c->n, col, 0, 0) || !emit(b, vb, t, a->k, ia, a->n, col, 0, 0))
            return false;
        info->tris_lip += 2;
    }
    return true;
}

static const u8 kRegionCol[SUIT_REGIONS][4] = { { 200, 200, 200, 255 }, { 70, 130, 255, 255 }, { 60, 220, 110, 255 } };

// The UV of point s in a decal frame; false outside the band's angular seam for a cylinder.
static void frame_uv(const SuitDecalFrame *f, V3 s, f32 *u, f32 *v)
{
    if (!f->cyl) {
        V3 d = vsub(s, vf(f->o));
        *u = vdot(d, vf(f->x)) / (f->w * f->w);
        *v = vdot(d, vf(f->y)) / (f->h * f->h);
        return;
    }
    V3 ax = vf(f->y), ref = vf(f->x);
    V3 d = vsub(s, vf(f->o));
    const f32 along = vdot(d, ax);
    V3 rad = vsub(d, vmul(ax, along));
    V3 side = vcross(ax, ref);
    *u = 0.5F + atan2f(vdot(rad, side), vdot(rad, ref)) / (2.0F * PI_F);
    *v = along / f->h;
}

// A frame's (u, v) as the picture's: turned by the frame's rot, then its crop (uv; du 0: the whole picture).
static void frame_img_uv(const SuitDecalFrame *f, f32 *u, f32 *v)
{
    const f32 a = *u, b = *v;
    switch (f->rot) {
    case 90: *u = 1.0F - b, *v = a; break;    // (the picture's top along the frame's left)
    case 180: *u = 1.0F - a, *v = 1.0F - b; break;
    case 270: *u = b, *v = 1.0F - a; break;
    default: break;
    }
    if (f->uv[2] > 0.0F) *u = f->uv[0] + *u * f->uv[2], *v = f->uv[1] + *v * f->uv[3];
}

// A vertex at world position w (normal nw) on palette slot `slot` (the tee's hem: every vertex on the hips' slot).
static bool emit_slot(Build *b, VBuf *vb, u32 slot, V3 w, V3 nw, const u8 col[4], f32 u, f32 v)
{
    const Mat43 *iv = inv_of(b, slot);
    if (!iv) return false;
    RmVertex *o = vb_push(vb);
    fv(o->pos, m43_apply(iv, w));
    const Mat43 *m = &b->in->pal[slot];
    V3 nl = sv3(nw.x * m->m[0][0] + nw.y * m->m[0][1] + nw.z * m->m[0][2], nw.x * m->m[1][0] + nw.y * m->m[1][1] + nw.z * m->m[1][2],
               nw.x * m->m[2][0] + nw.y * m->m[2][1] + nw.z * m->m[2][2]);
    nrm8(o->nrm, vnorm(nl, sv3(0, 1, 0)));
    memcpy(o->color, col, 4);
    o->uv0[0] = u, o->uv0[1] = v;
    o->bone = (u16)slot;
    return true;
}

// The convex hull of n points on the floor plane (x, z of each), counter-clockwise into h; returns its size (monotone chain).
static u32 hull2(V3 *pt, u32 n, V3 *h)
{
    for (u32 i = 1; i < n; i++) {   // (by x, then z: an insertion sort, the slices are small)
        V3 x = pt[i];
        u32 j = i;
        while (j > 0 && (pt[j - 1].x > x.x || (pt[j - 1].x == x.x && pt[j - 1].z > x.z))) pt[j] = pt[j - 1], j--;
        pt[j] = x;
    }
    if (n < 3) {
        for (u32 i = 0; i < n; i++) h[i] = pt[i];
        return n;
    }
    u32 k = 0;
#define HCROSS(o, a, b) (((a).x - (o).x) * ((b).z - (o).z) - ((a).z - (o).z) * ((b).x - (o).x))
    for (u32 i = 0; i < n; i++) {
        while (k >= 2 && HCROSS(h[k - 2], h[k - 1], pt[i]) <= 0.0F) k--;
        h[k++] = pt[i];
    }
    for (u32 i = n - 1, t = k + 1; i-- > 0;) {
        while (k >= t && HCROSS(h[k - 2], h[k - 1], pt[i]) <= 0.0F) k--;
        h[k++] = pt[i];
    }
#undef HCROSS
    return k - 1;
}

// The distance from c along direction (dx, dz) to a convex polygon's edge (the floor plane); < 0: none met.
static f32 hull_ray(const V3 *h, u32 nh, V3 c, f32 dx, f32 dz)
{
    f32 best = -1.0F;
    for (u32 i = 0; i < nh; i++) {
        const V3 a = h[i], b = h[(i + 1) % nh];
        const f32 ex = b.x - a.x, ez = b.z - a.z, den = dx * ez - dz * ex;
        if (fabsf(den) < 1e-12F) continue;
        const f32 wx = a.x - c.x, wz = a.z - c.z;
        const f32 t = (wx * ez - wz * ex) / den, s = (wx * dz - wz * dx) / den;
        if (t > 0.0F && s >= -1e-4F && s <= 1.0F + 1e-4F && t > best) best = t;
    }
    return best;
}

#define HEM_RINGS 8
#define HEM_SECTORS 36

bool suit_shell_build(const SuitShellIn *in, RmModel *out, SuitShellInfo *info)
{
    memset(info, 0, sizeof *info);
    rm_init(out);
    const RmModel *rm = in->rm;
    const f32 H = in->height > 1e-6F ? in->height : 1.0F;
    Build B;
    memset(&B, 0, sizeof B);
    B.in = in;
    // the triangles of the shown parts
    u32 cap = 0;
    for (u32 pi = 0; pi < in->nparts; pi++) {
        if (in->parts[pi] >= rm->np) continue;
        const RmPart *pt = &rm->p[in->parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) cap += rm->d[pt->first_draw + di].count / 3;
    }
    B.t = malloc(sizeof(Tri) * (cap ? cap : 1));
    for (u32 pi = 0; pi < in->nparts; pi++) {
        if (in->parts[pi] >= rm->np) continue;
        const RmPart *pt = &rm->p[in->parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const u32 dn = pt->first_draw + di;
            if (in->draw_hidden && in->draw_hidden[dn]) continue;
            const RmDraw *d = &rm->d[dn];
            if (d->flags & (RM_BILLBOARD | RM_POINT)) continue;   // (effects: not a body's surface)
            for (u32 i = 0; i + 2 < d->count; i += 3) {
                Tri *t = &B.t[B.nt];
                bool ok = true;
                for (int k = 0; k < 3; k++) {
                    t->v[k] = d->first + i + (u32)k;
                    if (rm->v[t->v[k]].bone >= in->npal) ok = false;
                }
                if (!ok) continue;
                t->part = in->parts[pi], t->draw = dn, t->flip = 0;
                B.nt++;
            }
        }
    }
    info->tris_in = B.nt;
    for (u32 i = 0; i < B.nt; i++) info->tris_in_shown += !in->part_shown || in->part_shown[B.t[i].part];
    if (!B.nt) {
        free(B.t);
        return false;
    }
    // weld the corners into points
    PHash ph;
    ph.cap = 1;
    while (ph.cap < B.nt * 6) ph.cap <<= 1;
    ph.key = malloc(sizeof(s32) * 3 * ph.cap), ph.val = malloc(sizeof(u32) * ph.cap);
    memset(ph.val, 0xFF, sizeof(u32) * ph.cap);
    const f32 q = 1.0F / (H * 4e-4F);   // (a part's seam a hair apart still welds)
    B.x = malloc(sizeof(V3) * B.nt * 3);
    u32 (*vote)[SUIT_REGIONS] = calloc((size_t)B.nt * 3, sizeof *vote);
    u32 (*cvote)[SUIT_CLASSES] = calloc((size_t)B.nt * 3, sizeof *cvote);
    for (u32 i = 0; i < B.nt; i++)
        for (int k = 0; k < 3; k++) {
            const RmVertex *vx = &rm->v[B.t[i].v[k]];
            V3 w = m43_apply(&in->pal[vx->bone], vf(vx->pos));
            s32 key[3] = { (s32)lrintf(w.x * q), (s32)lrintf(w.y * q), (s32)lrintf(w.z * q) };
            bool made;
            u32 p = ph_get(&ph, key, B.np, &made);
            if (made) B.x[B.np++] = w;
            B.t[i].p[k] = p;
            const u8 r = in->vregion[B.t[i].v[k]];
            vote[p][r < SUIT_REGIONS ? r : 0]++;
            const u8 c = in->vclass[B.t[i].v[k]];
            cvote[p][c < SUIT_CLASSES ? c : 0]++;
        }
    free(ph.key), free(ph.val);
    const u32 P = B.np;
    info->points = P;
    B.reg = malloc(P), B.cls = malloc(P), B.ring = malloc(P), B.used = calloc(P, 1);
    for (u32 p = 0; p < P; p++) {
        u32 best = 0;
        for (int r = 1; r < SUIT_REGIONS; r++)
            if (vote[p][r] > vote[p][best] || (vote[p][r] == vote[p][best] && best == SUIT_R_NONE)) best = (u32)r;
        if (!vote[p][best]) best = SUIT_R_NONE;
        B.reg[p] = (u8)best;
        u32 bc = 0;
        for (int c = 1; c < SUIT_CLASSES; c++)
            if (cvote[p][c] > cvote[p][bc]) bc = (u32)c;
        B.cls[p] = (u8)bc;
    }
    free(vote), free(cvote);
    // neighbours (CSR over the triangles' edges, duplicates kept: a weight)
    B.nb_first = calloc(P + 1, sizeof(u32));
    for (u32 i = 0; i < B.nt; i++)
        for (int k = 0; k < 3; k++) B.nb_first[B.t[i].p[k] + 1] += 2;
    for (u32 p = 0; p < P; p++) B.nb_first[p + 1] += B.nb_first[p];
    B.nb = malloc(sizeof(u32) * (B.nb_first[P] ? B.nb_first[P] : 1));
    {
        u32 *fill = calloc(P, sizeof(u32));
        for (u32 i = 0; i < B.nt; i++)
            for (int k = 0; k < 3; k++) {
                const u32 a = B.t[i].p[k];
                B.nb[B.nb_first[a] + fill[a]++] = B.t[i].p[(k + 1) % 3];
                B.nb[B.nb_first[a] + fill[a]++] = B.t[i].p[(k + 2) % 3];
            }
        free(fill);
    }
    // the regions smoothed: a point flips to what most of its neighbours are (twice)
    {
        u8 *nr = malloc(P);
        for (int it = 0; it < 3; it++) {
            for (u32 p = 0; p < P; p++) {
                u32 c[SUIT_REGIONS] = { 0, 0, 0 }, tot = 0;
                for (u32 e = B.nb_first[p]; e < B.nb_first[p + 1]; e++) c[B.reg[B.nb[e]]]++, tot++;
                nr[p] = B.reg[p];
                for (int r = 0; r < SUIT_REGIONS; r++)
                    if (r != B.reg[p] && c[r] * 10 > tot * 7) nr[p] = (u8)r;
            }
            memcpy(B.reg, nr, P);
        }
        free(nr);
    }
    // speckles (small shell islands) dropped, small holes (inside the torso, arms, hips, legs) filled
    {
        u32 *comp = malloc(sizeof(u32) * P), *stack = malloc(sizeof(u32) * P);
        u32 nshell = 0;
        for (u32 p = 0; p < P; p++) nshell += B.reg[p] != SUIT_R_NONE;
        for (int pass = 0; pass < 2; pass++) {
            memset(comp, 0xFF, sizeof(u32) * P);
            for (u32 p0 = 0; p0 < P; p0++) {
                const bool shell = B.reg[p0] != SUIT_R_NONE;
                if (comp[p0] != 0xFFFFFFFFu || shell != (pass == 0)) continue;
                u32 ns = 0, n = 0, from = 0;
                bool body_only = true;
                u32 rcount[SUIT_REGIONS] = { 0, 0, 0 };
                stack[ns++] = p0, comp[p0] = p0;
                // (the component's members are collected in stack order: reused below)
                u32 *mem = malloc(sizeof(u32) * 64);
                u32 nmem = 0, capm = 64;
                while (from < ns) {
                    const u32 p = stack[from++];
                    n++;
                    if (nmem == capm) capm *= 2, mem = realloc(mem, sizeof(u32) * capm);
                    mem[nmem++] = p;
                    const u8 c = B.cls[p];
                    if (c != SUIT_C_TORSO && c != SUIT_C_ARM && c != SUIT_C_HIP && c != SUIT_C_LEG) body_only = false;
                    for (u32 e = B.nb_first[p]; e < B.nb_first[p + 1]; e++) {
                        const u32 o = B.nb[e];
                        const bool os = B.reg[o] != SUIT_R_NONE;
                        if (os != shell) {
                            rcount[B.reg[o]]++;
                            continue;
                        }
                        if (comp[o] == 0xFFFFFFFFu) comp[o] = p0, stack[ns++] = o;
                    }
                }
                // (a piece of its own, a button, a strap: kept; so is an island as long as a limb's segment, a low-poly model's
                // rigid piece beside its hand: SSB64's)
                V3 lo = B.x[mem[0]], hi = B.x[mem[0]];
                for (u32 i = 1; i < nmem; i++) {
                    const V3 x = B.x[mem[i]];
                    lo = sv3(fminf(lo.x, x.x), fminf(lo.y, x.y), fminf(lo.z, x.z)), hi = sv3(fmaxf(hi.x, x.x), fmaxf(hi.y, x.y), fmaxf(hi.z, x.z));
                }
                const bool small = vlen(vsub(hi, lo)) < 0.08F * H;
                if (pass == 0 && n < 24 && n * 50 < nshell && rcount[SUIT_R_NONE] > 0 && small) {
                    for (u32 i = 0; i < nmem; i++) B.reg[mem[i]] = SUIT_R_NONE;
                } else if (pass == 1 && n < 24 && body_only && rcount[SUIT_R_NONE] == 0 && (rcount[SUIT_R_SHIRT] || rcount[SUIT_R_PANTS])) {
                    const u8 r = rcount[SUIT_R_SHIRT] >= rcount[SUIT_R_PANTS] ? SUIT_R_SHIRT : SUIT_R_PANTS;
                    for (u32 i = 0; i < nmem; i++) B.reg[mem[i]] = r;
                }
                free(mem);
            }
        }
        free(comp), free(stack);
    }
    // the waist (the shirt meets the pants) and the hips' ring there
    {
        f32 sy = 0;
        u32 c = 0;
        for (u32 p = 0; p < P; p++) {
            if (B.reg[p] != SUIT_R_SHIRT || B.cls[p] == SUIT_C_ARM) continue;
            for (u32 e = B.nb_first[p]; e < B.nb_first[p + 1]; e++)
                if (B.reg[B.nb[e]] == SUIT_R_PANTS) {
                    sy += B.x[p].y, c++;
                    break;
                }
        }
        if (c) info->waist_y = sy / (f32)c;
        else {   // no pants met: the torso's bottom (or the hips' top)
            f32 *ys = malloc(sizeof(f32) * P);
            u32 n = 0;
            for (u32 p = 0; p < P; p++)
                if (B.cls[p] == SUIT_C_TORSO) ys[n++] = B.x[p].y;
            if (!n)
                for (u32 p = 0; p < P; p++)
                    if (B.cls[p] == SUIT_C_HIP) ys[n++] = B.x[p].y;
            info->waist_y = n ? pctl(ys, n, n == 0 ? 0 : 0.05F) : in->floor_y + 0.5F * H;
            free(ys);
        }
        V3 hc = sv3(0, 0, 0);
        u32 hn = 0;
        for (u32 p = 0; p < P; p++)
            if ((B.cls[p] == SUIT_C_HIP || B.cls[p] == SUIT_C_TORSO) && fabsf(B.x[p].y - info->waist_y) < 0.04F * H) hc = vadd(hc, B.x[p]), hn++;
        if (hn) {
            hc = vmul(hc, 1.0F / (f32)hn);
            f32 r = 0;
            for (u32 p = 0; p < P; p++)
                if ((B.cls[p] == SUIT_C_HIP || B.cls[p] == SUIT_C_TORSO) && fabsf(B.x[p].y - info->waist_y) < 0.04F * H)
                    r += sqrtf((B.x[p].x - hc.x) * (B.x[p].x - hc.x) + (B.x[p].z - hc.z) * (B.x[p].z - hc.z));
            info->hip_r = r / (f32)hn;
        }
        info->hip_c[0] = hc.x, info->hip_c[1] = info->waist_y, info->hip_c[2] = hc.z;
    }
    // the tee's hem: one piece over the hips from just above the waist (tucked under the shirt's shell) down to the hem, each ring the
    // convex hull of the body there (the hips and both legs: no gap between the legs) pushed out like the shell, never narrower going
    // down (a tee falls straight from the hips), on the hips' palette slot (the slot most of the hips' corners are on)
    info->hem_y = info->waist_y;
    bool hem_on = false;
    u32 hem_slot = 0, hem_part = 0;
    V3 hem_c = sv3(0, 0, 0);
    V3 hem_x[HEM_RINGS][HEM_SECTORS], hem_nv[HEM_RINGS][HEM_SECTORS];
    f32 hem_ytop = info->waist_y;
    if (in->tee && in->tee_hem > 0.0F && info->waist_y > in->floor_y) {
        const f32 hy = info->waist_y - in->tee_hem * (info->waist_y - in->floor_y);
        hem_ytop = info->waist_y + 0.03F * H;
        u32 *vs = calloc(in->npal ? in->npal : 1, sizeof(u32)), *vh = calloc(in->npal ? in->npal : 1, sizeof(u32)), *vp = calloc(rm->np ? rm->np : 1, sizeof(u32)),
            *va = calloc(rm->np ? rm->np : 1, sizeof(u32));
        for (u32 i = 0; i < B.nt; i++)
            for (int k = 0; k < 3; k++) {
                const u32 p = B.t[i].p[k];
                if (B.reg[p] == SUIT_R_NONE || (B.reg[p] != SUIT_R_PANTS && B.cls[p] != SUIT_C_HIP)) continue;   // (none: out of the suit, a tail)
                if (B.x[p].y < hy || B.x[p].y > hem_ytop) continue;
                const u32 bo = rm->v[B.t[i].v[k]].bone;
                if (bo < in->npal) vs[bo]++, vh[bo] += B.cls[p] == SUIT_C_HIP;   // (the hips' own corners first: the legs swing)
                if (B.t[i].part < rm->np) va[B.t[i].part]++, vp[B.t[i].part] += !in->part_shown || in->part_shown[B.t[i].part];
            }   // (a part shown at the reference pose: a hidden one, SSB64's other detail level, would take the hem out of sight)
        u32 best = 0;
        for (u32 k = 0; k < in->npal; k++)
            if (vh[k] > best) best = vh[k], hem_slot = k;
        for (u32 k = 0; k < in->npal && !best; k++)   // (no hips' corners: the slot most of the region's are on)
            if (vs[k] > best) best = vs[k], hem_slot = k;
        u32 bp = 0;
        for (u32 k = 0; k < rm->np; k++)
            if (vp[k] > bp) bp = vp[k], hem_part = k;
        for (u32 k = 0; k < rm->np && !bp; k++)   // (none of them shown: any)
            if (va[k] > bp) bp = va[k], hem_part = k;
        free(vs), free(vh), free(vp), free(va);
        // the rings' points: the body (not the shell) between the hem and the waist, pants and hips (and the torso at the top)
        V3 *pt = malloc(sizeof(V3) * (P ? P : 1)), *hu = malloc(sizeof(V3) * (P + 1));
        f32 *dx = malloc(sizeof(f32) * (P ? P : 1)), *dz = malloc(sizeof(f32) * (P ? P : 1));
        u32 nall = 0;
        for (u32 p = 0; p < P; p++) {
            const bool hips = B.reg[p] == SUIT_R_PANTS || B.cls[p] == SUIT_C_HIP;
            if ((hips || B.cls[p] == SUIT_C_TORSO) && B.x[p].y >= hy - 0.02F * H && B.x[p].y <= hem_ytop + 0.02F * H && B.reg[p] != SUIT_R_NONE)
                dx[nall] = B.x[p].x, dz[nall] = B.x[p].z, nall++;
        }
        if (best && nall >= 12) {
            hem_c = sv3(pctl(dx, nall, 0.5F), 0, pctl(dz, nall, 0.5F));   // (the median: a stray piece in the region doesn't pull it)
            const f32 dy = (hem_ytop - hy) / (f32)(HEM_RINGS - 1);
            f32 rad[HEM_RINGS][HEM_SECTORS];
            V3 rc[HEM_RINGS];   // (each ring about its own hull's middle: a centre outside a ring's hull would measure its far side)
            for (int r = 0; r < HEM_RINGS; r++) {
                const f32 y = hem_ytop - dy * (f32)r;
                u32 n = 0;
                for (u32 p = 0; p < P; p++) {
                    if (B.reg[p] == SUIT_R_NONE) continue;
                    const bool hips = B.reg[p] == SUIT_R_PANTS || B.cls[p] == SUIT_C_HIP || (B.cls[p] == SUIT_C_TORSO && y >= info->waist_y - 0.02F * H);
                    if (!hips || fabsf(B.x[p].y - y) > dy) continue;
                    pt[n++] = B.x[p];
                }
                // a stray piece far off the hips (a prop or a flap in the region: Olimar's) left out: past 2.5 times the median distance
                if (n >= 6) {
                    for (u32 i = 0; i < n; i++) dx[i] = sqrtf((pt[i].x - hem_c.x) * (pt[i].x - hem_c.x) + (pt[i].z - hem_c.z) * (pt[i].z - hem_c.z));
                    const f32 lim = 2.5F * pctl(dx, n, 0.5F) + 0.02F * H;
                    u32 m = 0;
                    for (u32 i = 0; i < n; i++)
                        if (dx[i] <= lim) pt[m++] = pt[i];
                    n = m;
                }
                const u32 nh = n >= 3 ? hull2(pt, n, hu) : 0;
                rc[r] = r ? rc[r - 1] : hem_c;
                if (nh >= 3) {
                    V3 m = sv3(0, 0, 0);
                    for (u32 i = 0; i < nh; i++) m = vadd(m, hu[i]);
                    rc[r] = sv3(m.x / (f32)nh, 0, m.z / (f32)nh);
                }
                for (int k = 0; k < HEM_SECTORS; k++) {
                    const f32 a = 2.0F * PI_F * (f32)k / (f32)HEM_SECTORS;
                    rad[r][k] = nh >= 3 ? hull_ray(hu, nh, rc[r], cosf(a), sinf(a)) : -1.0F;
                }
            }
            // rings with nothing (or a hull the centre is outside of) take the ring above's; then never narrower going down
            for (int r = 0; r < HEM_RINGS; r++)
                for (int k = 0; k < HEM_SECTORS; k++) {
                    if (rad[r][k] > 0.0F) continue;
                    f32 m = -1.0F;
                    for (int j = 0; j < HEM_SECTORS; j++) m = fmaxf(m, rad[r][j]);
                    rad[r][k] = m > 0.0F ? m : r > 0 ? rad[r - 1][k] : -1.0F;
                }
            for (int r = HEM_RINGS - 2; r >= 0; r--)   // (the top rings with nothing, a sparse mesh's: the first ring below that has some)
                if (rad[r][0] <= 0.0F) memcpy(rad[r], rad[r + 1], sizeof rad[r]), rc[r] = rc[r + 1];
            bool ok = true;
            for (int r = 0; r < HEM_RINGS; r++)
                for (int k = 0; k < HEM_SECTORS; k++) ok = ok && rad[r][k] > 0.0F;
            if (ok) {
                for (int r = 1; r < HEM_RINGS; r++)
                    for (int k = 0; k < HEM_SECTORS; k++) rad[r][k] = fmaxf(rad[r][k], rad[r - 1][k]);
                for (int it = 0; it < 2; it++)   // (round: each sector toward its neighbours, never in)
                    for (int r = 0; r < HEM_RINGS; r++) {
                        f32 nr[HEM_SECTORS];
                        for (int k = 0; k < HEM_SECTORS; k++)
                            nr[k] = fmaxf(rad[r][k], 0.25F * rad[r][(k + HEM_SECTORS - 1) % HEM_SECTORS] + 0.5F * rad[r][k] + 0.25F * rad[r][(k + 1) % HEM_SECTORS]);
                        memcpy(rad[r], nr, sizeof nr);
                    }
                for (int r = 0; r < HEM_RINGS; r++) {
                    const f32 y = hem_ytop - dy * (f32)r;
                    for (int k = 0; k < HEM_SECTORS; k++) {
                        const f32 a = 2.0F * PI_F * (f32)k / (f32)HEM_SECTORS;
                        const V3 d = sv3(cosf(a), 0, sinf(a));
                        hem_x[r][k] = vadd(sv3(rc[r].x, y, rc[r].z), vmul(d, rad[r][k] + in->offset));
                        hem_nv[r][k] = d;
                    }
                }
                hem_on = true;
                info->hem_y = hy;
                if (getenv("SUIT_DEBUG")) fprintf(stderr, "suitdbg hem: slot %u part %u, waist %.3f hem %.3f (of the height), centre %.2f %.2f\n", hem_slot, hem_part,
                                                  (double)((info->waist_y - in->floor_y) / H), (double)((hy - in->floor_y) / H), (double)hem_c.x, (double)hem_c.z);
            }
        }
        free(pt), free(hu), free(dx), free(dz);
    }
    // under a skirt the pants go (after the waist is found where they meet the shirt)
    if (!in->pants)
        for (u32 p = 0; p < P; p++)
            if (B.reg[p] == SUIT_R_PANTS) B.reg[p] = SUIT_R_NONE;
    // the shell's triangles: two corners or more in a region
    B.tin = calloc(B.nt, 1), B.treg = calloc(B.nt, 1);
    for (u32 i = 0; i < B.nt; i++) {
        u32 c[SUIT_REGIONS] = { 0, 0, 0 };
        for (int k = 0; k < 3; k++) c[B.reg[B.t[i].p[k]]]++;
        if (c[SUIT_R_SHIRT] + c[SUIT_R_PANTS] >= 2) {
            B.tin[i] = 1;
            B.treg[i] = c[SUIT_R_SHIRT] >= c[SUIT_R_PANTS] ? SUIT_R_SHIRT : SUIT_R_PANTS;
            for (int k = 0; k < 3; k++) B.used[B.t[i].p[k]] = 1;
            info->tris_shell++;
            if (!in->part_shown || in->part_shown[B.t[i].part]) info->tris_shell_shown++;
        }
    }
    if (!info->tris_shell) {
        free(B.t), free(B.x), free(B.reg), free(B.cls), free(B.ring), free(B.used), free(B.nb_first), free(B.nb), free(B.tin), free(B.treg);
        return false;
    }
    for (u32 p = 0; p < P; p++) info->points_shell += B.used[p];
    // a draw wound the other way (its faces turned in: Melee's Samus): its triangles' normals turned out. Outward is away from
    // the draw's own centre (a limb, a plate curving round the body); only a clear majority turns a draw.
    {
        V3 *dc = calloc(rm->nd ? rm->nd : 1, sizeof(V3));
        f32 *dw = calloc(rm->nd ? rm->nd : 1, sizeof(f32)), *ds = calloc(rm->nd ? rm->nd : 1, sizeof(f32)), *da = calloc(rm->nd ? rm->nd : 1, sizeof(f32));
        for (u32 i = 0; i < B.nt; i++) {
            const V3 c = vmul(vadd(vadd(B.x[B.t[i].p[0]], B.x[B.t[i].p[1]]), B.x[B.t[i].p[2]]), 1.0F / 3.0F);
            dc[B.t[i].draw] = vadd(dc[B.t[i].draw], c), dw[B.t[i].draw] += 1.0F;
        }
        for (u32 i = 0; i < B.nt; i++) {
            const u32 dn = B.t[i].draw;
            const V3 a = B.x[B.t[i].p[0]], b = B.x[B.t[i].p[1]], c = B.x[B.t[i].p[2]];
            const V3 fn = vcross(vsub(b, a), vsub(c, a)), r = vsub(vmul(vadd(vadd(a, b), c), 1.0F / 3.0F), vmul(dc[dn], 1.0F / dw[dn]));
            ds[dn] += vdot(fn, r), da[dn] += vlen(fn) * vlen(r);
        }
        for (u32 i = 0; i < B.nt; i++) B.t[i].flip = ds[B.t[i].draw] < -0.15F * da[B.t[i].draw];
        // ... unless the model's own normals (made for its lighting, so outward) say otherwise: each triangle against its corners'
        // normals through the pose's palette. That is what a mirrored joint needs (Melee's Samus: one leg's plates wound the other
        // way, a draw too small for the centre test); a draw without normals (SSB64's unlit ones) keeps the centre's answer.
        for (u32 i = 0; i < B.nt; i++) {
            const RmDraw *d = &rm->d[B.t[i].draw];
            const bool n64 = (d->flags & RM_LIT) != 0;
            V3 sn = sv3(0, 0, 0);
            for (int k = 0; k < 3; k++) {
                const RmVertex *vx = &rm->v[B.t[i].v[k]];
                const s8 *nb = n64 ? (const s8 *)vx->color : vx->nrm;
                const V3 nl = sv3((f32)nb[0], (f32)nb[1], (f32)nb[2]);
                if (vdot(nl, nl) < 100.0F) continue;   // (no normal)
                const Mat43 *m = &in->pal[vx->bone];
                sn = vadd(sn, sv3(nl.x * m->m[0][0] + nl.y * m->m[1][0] + nl.z * m->m[2][0], nl.x * m->m[0][1] + nl.y * m->m[1][1] + nl.z * m->m[2][1],
                                  nl.x * m->m[0][2] + nl.y * m->m[1][2] + nl.z * m->m[2][2]));
            }
            const V3 a = B.x[B.t[i].p[0]], b = B.x[B.t[i].p[1]], c = B.x[B.t[i].p[2]];
            const V3 fn = vcross(vsub(b, a), vsub(c, a));
            const f32 l = vlen(fn) * vlen(sn);
            if (l < 1e-12F) continue;
            const f32 cs = vdot(fn, sn) / l;
            if (cs < -0.3F) B.t[i].flip = 1;
            else if (cs > 0.3F) B.t[i].flip = 0;
        }
        if (getenv("SUIT_DEBUG_DRAWS")) {
            u32 *nin = calloc(rm->nd ? rm->nd : 1, sizeof(u32));
            for (u32 i = 0; i < B.nt; i++) nin[B.t[i].draw] += B.tin[i];
            for (u32 dn = 0; dn < rm->nd; dn++)
                if (dw[dn] > 0)
                    fprintf(stderr, "suitdbg draw %u: %u tris, %u shelled, winding %.2f\n", dn, (u32)dw[dn], nin[dn],
                            (double)(ds[dn] / fmaxf(da[dn], 1e-12F)));
            free(nin);
        }
        free(dc), free(dw), free(ds), free(da);
    }
    // normals (area-weighted over every triangle at the point)
    B.n = calloc(P, sizeof(V3));
    for (u32 i = 0; i < B.nt; i++) {
        const V3 a = B.x[B.t[i].p[0]], b = B.x[B.t[i].p[1]], c = B.x[B.t[i].p[2]];
        const V3 fn = vmul(vcross(vsub(b, a), vsub(c, a)), B.t[i].flip ? -1.0F : 1.0F);   // (length: twice the area)
        for (int k = 0; k < 3; k++) B.n[B.t[i].p[k]] = vadd(B.n[B.t[i].p[k]], fn);
    }
    for (u32 p = 0; p < P; p++) B.n[p] = vnorm(B.n[p], sv3(0, 1, 0));
    // the normals smoothed over the shell (two passes): the push reads as cloth, not every crease
    {
        V3 *nn = malloc(sizeof(V3) * P);
        for (int it = 0; it < 2; it++) {
            for (u32 p = 0; p < P; p++) {
                V3 s = B.n[p];
                for (u32 e = B.nb_first[p]; e < B.nb_first[p + 1]; e++) s = vadd(s, vmul(B.n[B.nb[e]], 0.5F));
                nn[p] = vnorm(s, B.n[p]);
            }
            memcpy(B.n, nn, sizeof(V3) * P);
        }
        free(nn);
    }
    // the shell's edges: boundary edges (one shell triangle) and the points on them, then each point's ring distance
    EHash eh;
    eh.cap = 1;
    while (eh.cap < B.nt * 4) eh.cap <<= 1;
    eh.key = malloc(sizeof(u64) * eh.cap), eh.all = calloc(eh.cap, sizeof(u32)), eh.cnt = calloc(eh.cap, sizeof(u32)), eh.tri = malloc(sizeof(u32) * eh.cap);
    for (u32 i = 0; i < B.nt; i++)
        for (int k = 0; k < 3; k++) eh_add(&eh, B.t[i].p[k], B.t[i].p[(k + 1) % 3], i, B.tin[i] != 0);
    memset(B.ring, 3, P);
    for (u32 i = 0; i < eh.cap; i++)
        if (eh.cnt[i] == 1 && eh.all[i] >= 2) B.ring[(u32)(eh.key[i] >> 32)] = 0, B.ring[(u32)eh.key[i]] = 0;   // (where the shell meets the bare body:
                                                                                                                // a mesh's own open edge, a seam, keeps the push)
    for (u32 p = 0; p < P; p++)
        if (B.used[p] && B.reg[p] == SUIT_R_NONE) B.ring[p] = 0;
    for (int r = 1; r < 3; r++)
        for (u32 p = 0; p < P; p++) {
            if (!B.used[p] || B.ring[p] < r) continue;
            for (u32 e = B.nb_first[p]; e < B.nb_first[p + 1]; e++)
                if (B.ring[B.nb[e]] == r - 1) {
                    B.ring[p] = (u8)r;
                    break;
                }
        }
    // the push, tapered toward the edges, then smoothed over the shell's own points, never closer to the body than half the push
    const f32 off = in->offset;
    static const f32 kTaper[4] = { 0.40F, 0.75F, 0.95F, 1.0F };
    B.s = malloc(sizeof(V3) * P);
    for (u32 p = 0; p < P; p++) B.s[p] = vadd(B.x[p], vmul(B.n[p], off * kTaper[B.ring[p]]));
    {
        V3 *ns = malloc(sizeof(V3) * P);
        for (s32 it = 0; it < in->smooth; it++) {
            for (u32 p = 0; p < P; p++) {
                ns[p] = B.s[p];
                if (!B.used[p]) continue;
                V3 sum = sv3(0, 0, 0);
                u32 c = 0;
                for (u32 e = B.nb_first[p]; e < B.nb_first[p + 1]; e++) {
                    const u32 o = B.nb[e];
                    if (!B.used[o]) continue;
                    if (B.ring[p] == 0 && B.ring[o] != 0) continue;   // (an edge smooths along the edge: the cuff stays round)
                    sum = vadd(sum, B.s[o]), c++;
                }
                // (along the normal only: the bumps even out, nothing slides along the body away from what it covers)
                if (c) ns[p] = vadd(B.s[p], vmul(B.n[p], 0.5F * vdot(vsub(vmul(sum, 1.0F / (f32)c), B.s[p]), B.n[p])));
            }
            for (u32 p = 0; p < P; p++) {
                V3 s = ns[p];
                if (B.used[p]) {
                    const f32 lo = 0.5F * off * kTaper[B.ring[p]];
                    const f32 d = vdot(vsub(s, B.x[p]), B.n[p]);
                    if (d < lo) s = vadd(s, vmul(B.n[p], lo - d));
                    V3 dd = vsub(s, B.x[p]);
                    const f32 l = vlen(dd);
                    if (l > 3.0F * off) s = vadd(B.x[p], vmul(dd, 3.0F * off / l));
                }
                B.s[p] = s;
            }
        }
        free(ns);
    }
    // the details' frames
    V3 F = vnorm(sv3(in->fwd[0], 0, in->fwd[2]), sv3(0, 0, 1));
    if (!in->fwd_body) {   // the torso's own facing where it is clearly wider than deep (a turned stance)
        f32 sxx = 0, sxz = 0, szz = 0, mx = 0, mz = 0;
        u32 n = 0;
        for (u32 p = 0; p < P; p++)
            if (B.used[p] && B.cls[p] == SUIT_C_TORSO) mx += B.x[p].x, mz += B.x[p].z, n++;
        if (n > 12) {
            mx /= (f32)n, mz /= (f32)n;
            for (u32 p = 0; p < P; p++)
                if (B.used[p] && B.cls[p] == SUIT_C_TORSO) {
                    const f32 dx = B.x[p].x - mx, dz = B.x[p].z - mz;
                    sxx += dx * dx, sxz += dx * dz, szz += dz * dz;
                }
            const f32 tr = sxx + szz, det = sxx * szz - sxz * sxz, disc = sqrtf(fmaxf(tr * tr * 0.25F - det, 0.0F));
            const f32 l1 = tr * 0.5F + disc, l2 = tr * 0.5F - disc;   // l2: the depth's variance
            if (l2 > 1e-12F && l1 > 1.6F * l2) {
                V3 d = fabsf(sxz) > 1e-12F ? vnorm(sv3(sxz, 0, l2 - sxx), F) : (sxx < szz ? sv3(1, 0, 0) : sv3(0, 0, 1));
                if (vdot(d, F) < 0) d = vmul(d, -1.0F);
                if (getenv("SUIT_DEBUG"))
                    fprintf(stderr, "suitdbg torso: faces %.0f degrees from the facing (width/depth variance %.2f; a `facing` hint)\n",
                            (double)(atan2f(vdot(vcross(F, d), sv3(0, 1, 0)), vdot(d, F)) * 57.2958F), (double)(l1 / l2));
                if (vdot(d, F) > (in->tee ? 0.87F : 0.5F)) F = d;   // (within 60 degrees of the face's way; the tee's picture within 30: a torso
                                                                     //  with hair or a cape on it can be widest the wrong way, Inkling's)
            }
        }
    }
    if (getenv("SUIT_DEBUG")) fprintf(stderr, "suitdbg facing: in %.2f %.2f -> %.2f %.2f\n", (double)in->fwd[0], (double)in->fwd[2], (double)F.x, (double)F.z);
    const V3 UP = sv3(0, 1, 0), R = vnorm(vcross(UP, F), sv3(1, 0, 0));
    f32 *tmpa = malloc(sizeof(f32) * P), *tmpb = malloc(sizeof(f32) * P);
    V3 tc = sv3(0, 0, 0), pc = sv3(0, 0, 0);
    u32 ntc = 0, npc = 0;
    for (u32 p = 0; p < P; p++) {
        if (!B.used[p]) continue;
        if (B.cls[p] == SUIT_C_TORSO && B.reg[p] == SUIT_R_SHIRT) tc = vadd(tc, B.s[p]), ntc++;
        if ((B.cls[p] == SUIT_C_HIP || B.cls[p] == SUIT_C_LEG) && B.reg[p] == SUIT_R_PANTS) pc = vadd(pc, B.s[p]), npc++;
    }
    if (ntc) tc = vmul(tc, 1.0F / (f32)ntc);
    if (npc) pc = vmul(pc, 1.0F / (f32)npc);
    for (int slot = 0; slot < SUIT_DECALS; slot++) {
        SuitDecalFrame *fr = &info->frame[slot];
        const f32 *tw = in->decal_tweak[slot];
        const f32 tx = tw[2] != 0.0F ? tw[0] : 0.0F, ty = tw[2] != 0.0F ? tw[1] : 0.0F, ts = tw[2] != 0.0F ? tw[2] : 1.0F;
        if (slot == SUIT_D_SHIRT_FRONT || slot == SUIT_D_SHIRT_BACK || slot == SUIT_D_PANTS_FRONT) {
            const bool pants = slot == SUIT_D_PANTS_FRONT;
            if (pants ? npc < 8 || !in->pants : ntc < 8) continue;
            const V3 c = pants ? pc : tc;
            u32 na = 0, nb = 0;
            for (u32 p = 0; p < P; p++) {
                if (!B.used[p]) continue;
                const bool mine = pants ? (B.cls[p] == SUIT_C_HIP || B.cls[p] == SUIT_C_LEG) && B.reg[p] == SUIT_R_PANTS
                                        : B.cls[p] == SUIT_C_TORSO && B.reg[p] == SUIT_R_SHIRT;
                if (!mine || B.x[p].y > in->cut_above_y || B.x[p].y < in->cut_below_y) continue;   // (within the cuts)
                tmpa[na++] = vdot(vsub(B.s[p], c), R);
                tmpb[nb++] = B.s[p].y;
            }
            f32 x0 = pctl(tmpa, na, 0.04F), x1 = pctl(tmpa, na, 0.96F);
            f32 ytop = pants ? info->waist_y : pctl(tmpb, nb, 0.97F), ybot = pants ? pctl(tmpb, nb, 0.03F) : info->waist_y;
            if (slot == SUIT_D_SHIRT_FRONT && hem_on) ybot = info->hem_y + 0.02F * H;   // (the tee: the picture down to its hem)
            if (ytop - ybot < 0.02F * H) ybot = ytop - 0.02F * H;
            // the tweak: the centre moved (x right, y up, in the frame's size), the extent scaled
            f32 cx = (x0 + x1) * 0.5F + tx * (x1 - x0), cy = (ytop + ybot) * 0.5F + ty * (ytop - ybot);
            f32 hw = (x1 - x0) * 0.5F * ts, hh = (ytop - ybot) * 0.5F * ts;
            if (in->decal_aspect[slot] > 0.0F) hw *= 0.75F;   // (a photograph: the chest, not the arms' roots)
            const V3 f = slot == SUIT_D_SHIRT_BACK ? vmul(F, -1.0F) : F;
            const V3 r = slot == SUIT_D_SHIRT_BACK ? vmul(R, -1.0F) : R;
            if (slot == SUIT_D_SHIRT_BACK) cx = -cx;
            fr->on = true, fr->cyl = false;
            fr->w = 2.0F * hw, fr->h = 2.0F * hh;
            V3 o = vadd(vadd(sv3(c.x, 0, c.z), vmul(r, cx - hw)), sv3(0, cy + hh, 0));
            fv(fr->o, o), fv(fr->x, vmul(r, fr->w)), fv(fr->y, vmul(sv3(0, -1, 0), fr->h)), fv(fr->z, f);
            fr->uv[0] = 0.0F, fr->uv[1] = 0.0F, fr->uv[2] = 1.0F, fr->uv[3] = 1.0F;
            fr->rot = 0;
            if (in->decal_aspect[slot] > 0.0F && fr->h > 1e-6F && fr->w > 1e-6F) {   // a photograph: cover-fit, cropped toward the top centre (a portrait's face)
                const f32 ia = in->decal_aspect[slot];
                // the turn: the file's (tee_front's 4th number), else the shape's: on a band body (round, its face on it: Kirby's) the
                // picture's long side along the frame's, a tall picture on its side across a wide band (a humanoid's never: its frame is tall)
                if (slot == SUIT_D_SHIRT_FRONT && in->tee_rot >= 0) fr->rot = in->tee_rot;
                else if (in->tee_round && ((fr->w > 1.15F * fr->h && ia < 1.0F) || (fr->h > 1.15F * fr->w && ia > 1.0F))) fr->rot = 90;
                const f32 fa = fr->rot == 90 || fr->rot == 270 ? fr->h / fr->w : fr->w / fr->h;   // (the frame in the picture's turn)
                if (fa > ia) {   // (frame wider than the picture: a band centred at 40% down: where a portrait's face is)
                    fr->uv[3] = ia / fa;
                    fr->uv[1] = fminf(fmaxf(0.40F - 0.5F * fr->uv[3], 0.0F), 1.0F - fr->uv[3]);
                }
                else fr->uv[2] = fa / ia, fr->uv[0] = (1.0F - fr->uv[2]) * 0.5F;
            }
        } else if (slot == SUIT_D_BELT) {
            if (!ntc && !npc) continue;
            const f32 bh = 0.07F * H * ts;
            const f32 top = info->waist_y + bh * 0.5F + ty * bh;
            fr->on = true, fr->cyl = true, fr->h = bh, fr->w = info->hip_r;
            fv(fr->o, sv3(info->hip_c[0], top, info->hip_c[2]));
            fv(fr->x, F), fv(fr->y, sv3(0, -1, 0)), fv(fr->z, F);
        }
        // (the cuffs: one frame per arm, made below where the triangles are)
    }
    // the cuffs' frames: the arm's axis from the elbow to the wrist, the band ending where the sleeve's shell ends
    SuitDecalFrame cuff[2];
    memset(cuff, 0, sizeof cuff);
    for (s32 a = 0; a < in->narms && a < 2; a++) {
        const V3 W = vf(in->arm[a][0]), E = vf(in->arm[a][1]);
        V3 ax = vsub(W, E);
        const f32 L = vlen(ax);
        if (L < 1e-5F) continue;
        ax = vmul(ax, 1.0F / L);
        f32 tmax = -1e30F;
        for (u32 p = 0; p < P; p++) {
            if (!B.used[p] || B.cls[p] != SUIT_C_ARM || B.reg[p] != SUIT_R_SHIRT) continue;
            V3 d = vsub(B.s[p], W);
            const f32 t = vdot(d, ax);
            const f32 rad = vlen(vsub(d, vmul(ax, t)));
            if (t > -L && rad < 0.6F * L && t > tmax) tmax = t;
        }
        if (tmax < -1e29F) continue;
        const f32 *tw = in->decal_tweak[SUIT_D_CUFF];
        const f32 ts = tw[2] != 0.0F ? tw[2] : 1.0F, ty = tw[2] != 0.0F ? tw[1] : 0.0F;
        const f32 bh = fminf(0.05F * H * ts, 0.6F * L);
        V3 ref = vsub(UP, vmul(ax, vdot(UP, ax)));
        if (vlen(ref) < 0.2F) ref = vsub(F, vmul(ax, vdot(F, ax)));
        ref = vnorm(ref, sv3(0, 1, 0));
        SuitDecalFrame *fr = &cuff[a];
        fr->on = true, fr->cyl = true, fr->h = bh, fr->w = L;
        fv(fr->o, vadd(W, vmul(ax, tmax - bh - ty * bh)));
        fv(fr->x, ref), fv(fr->y, ax), fv(fr->z, ref);
    }
    if (cuff[0].on) info->frame[SUIT_D_CUFF] = cuff[0];
    // the output: per part, the shell (with its lips), then each detail's copy of its triangles
    const u8 basecol[4] = { in->color[0], in->color[1], in->color[2], 255 };
    const u8 white[4] = { 255, 255, 255, 255 };
    s32 dtex[SUIT_DECALS];
    for (int s = 0; s < SUIT_DECALS; s++) {
        dtex[s] = -1;
        if (!in->decal_rgba[s] || in->decal_w[s] <= 0 || in->decal_h[s] <= 0) continue;
        const size_t bytes = (size_t)in->decal_w[s] * (size_t)in->decal_h[s] * 4;
        u8 *cp = malloc(bytes);
        memcpy(cp, in->decal_rgba[s], bytes);
        dtex[s] = rm_add_texture(out, rm_hash(0x5017u + (u32)s, cp, bytes), (u16)in->decal_w[s], (u16)in->decal_h[s], cp);
    }
    B.inv = malloc(sizeof(Mat43) * in->npal), B.inv_ok = calloc(in->npal, 1);
    VBuf vb = { 0 };
    V3 *cover = malloc(sizeof(V3) * P);   // (the cover's positions, per triangle)
    for (u32 part = 0; part < rm->np; part++) {
        const u32 pid = rm_part_begin(out);
        (void)pid;
        // the shell (cut at the cut planes, with a lip down into the body along the cut)
        const u32 first = vb.n;
        for (u32 i = 0; i < B.nt; i++) {
            if (!B.tin[i] || B.t[i].part != part) continue;
            const Tri *t = &B.t[i];
            const u8 *col = in->colorize ? kRegionCol[B.treg[i]] : basecol;
            const u32 mark = vb.n;
            if (!clip_emit(&B, &vb, t, col, off, true, info)) vb.n = mark;
        }
        // the lips: each boundary edge closed down into the body (no gap at a cuff, the collar, the waist, an ankle)
        for (u32 i = 0; i < eh.cap; i++) {
            if (eh.cnt[i] != 1) continue;
            const u32 ti = eh.tri[i];
            if (B.t[ti].part != part) continue;
            const Tri *t = &B.t[ti];
            const u32 pa = (u32)(eh.key[i] >> 32), pb = (u32)eh.key[i];
            if (fmaxf(B.x[pa].y, B.x[pb].y) > in->cut_above_y || fminf(B.x[pa].y, B.x[pb].y) < in->cut_below_y) continue;   // (cut away)
            int ka = 0, kb = 0;
            for (int k = 0; k < 3; k++) ka = t->p[k] == pa ? k : ka, kb = t->p[k] == pb ? k : kb;
            const V3 ia = vsub(B.x[pa], vmul(B.n[pa], 0.35F * off)), ib = vsub(B.x[pb], vmul(B.n[pb], 0.35F * off));
            const u8 *col = in->colorize ? kRegionCol[B.treg[ti]] : basecol;
            const u32 mark = vb.n;
            bool ok = emit(&B, &vb, t, ka, B.s[pa], B.n[pa], col, 0, 0) && emit(&B, &vb, t, kb, B.s[pb], B.n[pb], col, 0, 0) &&
                      emit(&B, &vb, t, kb, ib, B.n[pb], col, 0, 0) && emit(&B, &vb, t, ka, B.s[pa], B.n[pa], col, 0, 0) &&
                      emit(&B, &vb, t, kb, ib, B.n[pb], col, 0, 0) && emit(&B, &vb, t, ka, ia, B.n[pa], col, 0, 0);
            if (!ok) vb.n = mark;
            else info->tris_lip += 2;
        }
        // the tee's hem (in the hips' part): the rings' quads, and at the bottom a turn-up inside (no edge seen from below)
        if (hem_on && part == hem_part) {
            const u8 *col = in->colorize ? kRegionCol[SUIT_R_SHIRT] : basecol;
            for (int r = 0; r + 1 < HEM_RINGS; r++)
                for (int k = 0; k < HEM_SECTORS; k++) {
                    const int k1 = (k + 1) % HEM_SECTORS;
                    const u32 mark = vb.n;
                    if (!emit_slot(&B, &vb, hem_slot, hem_x[r][k], hem_nv[r][k], col, 0, 0) || !emit_slot(&B, &vb, hem_slot, hem_x[r + 1][k], hem_nv[r + 1][k], col, 0, 0) ||
                        !emit_slot(&B, &vb, hem_slot, hem_x[r + 1][k1], hem_nv[r + 1][k1], col, 0, 0) || !emit_slot(&B, &vb, hem_slot, hem_x[r][k], hem_nv[r][k], col, 0, 0) ||
                        !emit_slot(&B, &vb, hem_slot, hem_x[r + 1][k1], hem_nv[r + 1][k1], col, 0, 0) || !emit_slot(&B, &vb, hem_slot, hem_x[r][k1], hem_nv[r][k1], col, 0, 0))
                        vb.n = mark;
                    else info->tris_hem += 2;
                }
            const int r = HEM_RINGS - 1;
            for (int k = 0; k < HEM_SECTORS; k++) {
                const int k1 = (k + 1) % HEM_SECTORS;
                const V3 ia = vadd(vsub(hem_x[r][k], vmul(hem_nv[r][k], 0.6F * off)), sv3(0, 0.03F * H, 0));
                const V3 ib = vadd(vsub(hem_x[r][k1], vmul(hem_nv[r][k1], 0.6F * off)), sv3(0, 0.03F * H, 0));
                const u32 mark = vb.n;
                if (!emit_slot(&B, &vb, hem_slot, hem_x[r][k], hem_nv[r][k], col, 0, 0) || !emit_slot(&B, &vb, hem_slot, ia, hem_nv[r][k], col, 0, 0) ||
                    !emit_slot(&B, &vb, hem_slot, ib, hem_nv[r][k1], col, 0, 0) || !emit_slot(&B, &vb, hem_slot, hem_x[r][k], hem_nv[r][k], col, 0, 0) ||
                    !emit_slot(&B, &vb, hem_slot, ib, hem_nv[r][k1], col, 0, 0) || !emit_slot(&B, &vb, hem_slot, hem_x[r][k1], hem_nv[r][k1], col, 0, 0))
                    vb.n = mark;
                else info->tris_hem += 2;
            }
        }
        if (vb.n > first) {
            RmDraw *d = rm_push_draw(out);
            shell_material(d);
            d->first = first, d->count = vb.n - first;
        }
        // the cover: the shell's triangles again on the body's own surface (a hair out along each triangle's own face, drawn with the
        // decal offset), in the shell's colour. Hidden behind the shell wherever the shell covers the body; where the body pokes
        // through it (trim standing off the surface: a belt, a bow, a two-sided card whose shell can't go both ways) the body's own
        // triangles there are painted over in the suit's colour, with no change to the shell's shape (a raised shell made it lumpy).
        if (cover && vb.n > first) {
            const f32 cover_k = in->cover > 0.0F ? in->cover : kSuitTuningDefault.cover;
            const u32 cfirst = vb.n;
            V3 *keep = B.s;
            B.s = cover;
            for (u32 i = 0; i < B.nt; i++) {
                if (!B.tin[i] || B.t[i].part != part) continue;
                const Tri *t = &B.t[i];
                const V3 a = B.x[t->p[0]], b = B.x[t->p[1]], c = B.x[t->p[2]];
                const V3 fn = vmul(vnorm(vcross(vsub(b, a), vsub(c, a)), sv3(0, 0, 0)), (t->flip ? -1.0F : 1.0F) * cover_k * off);
                for (int k = 0; k < 3; k++) cover[t->p[k]] = vadd(B.x[t->p[k]], fn);
                const u8 *col = in->colorize ? kRegionCol[B.treg[i]] : basecol;
                const u32 mark = vb.n;
                if (!clip_emit(&B, &vb, t, col, off, false, info)) vb.n = mark;
            }
            B.s = keep;
            if (vb.n > cfirst) {
                RmDraw *d = rm_push_draw(out);
                shell_material(d);
                d->flags |= RM_DECAL;
                d->first = cfirst, d->count = vb.n - cfirst;
                info->tris_cover += d->count / 3;
            }
        }
        // the details
        for (int s = 0; s < SUIT_DECALS; s++) {
            if (dtex[s] < 0 || s == SUIT_D_SKIRT_HEM) continue;
            for (int arm = 0; arm < (s == SUIT_D_CUFF ? 2 : 1); arm++) {
                const SuitDecalFrame *fr = s == SUIT_D_CUFF ? &cuff[arm] : &info->frame[s];
                if (!fr->on) continue;
                const u32 dfirst = vb.n;
                for (u32 i = 0; i < B.nt; i++) {
                    if (!B.tin[i] || B.t[i].part != part) continue;
                    const Tri *t = &B.t[i];
                    // which triangles: the slot's region and body parts, facing the projection, on its side
                    bool want = true;
                    for (int k = 0; k < 3 && want; k++) {
                        const u8 c = B.cls[t->p[k]];
                        switch (s) {
                        case SUIT_D_SHIRT_FRONT:
                        case SUIT_D_SHIRT_BACK: want = c == SUIT_C_TORSO && B.treg[i] == SUIT_R_SHIRT; break;
                        case SUIT_D_PANTS_FRONT: want = (c == SUIT_C_HIP || c == SUIT_C_LEG) && B.treg[i] == SUIT_R_PANTS; break;
                        case SUIT_D_BELT: want = c == SUIT_C_TORSO || c == SUIT_C_HIP; break;
                        case SUIT_D_CUFF: want = c == SUIT_C_ARM && B.treg[i] == SUIT_R_SHIRT; break;
                        default: want = false;
                        }
                    }
                    for (int k = 0; k < 3 && want; k++) want = B.x[t->p[k]].y <= in->cut_above_y && B.x[t->p[k]].y >= in->cut_below_y;
                    if (!want) continue;
                    f32 u[3], v[3];
                    for (int k = 0; k < 3; k++) frame_uv(fr, B.s[t->p[k]], &u[k], &v[k]);
                    const f32 umin = fminf(u[0], fminf(u[1], u[2])), umax = fmaxf(u[0], fmaxf(u[1], u[2]));
                    const f32 vmin = fminf(v[0], fminf(v[1], v[2])), vmax = fmaxf(v[0], fmaxf(v[1], v[2]));
                    if (umax < 0 || umin > 1 || vmax < 0 || vmin > 1) continue;
                    if (!fr->cyl)   // (the frame's picture turn and crop: the emitted UV)
                        for (int k = 0; k < 3; k++) frame_img_uv(fr, &u[k], &v[k]);
                    if (fr->cyl) {
                        if (umax - umin > 0.5F) continue;   // (across the band's seam at the back)
                        if (s == SUIT_D_CUFF) {   // near the arm's axis only (not the torso beside a hanging arm)
                            bool near = true;
                            for (int k = 0; k < 3 && near; k++) {
                                V3 d = vsub(B.s[t->p[k]], vf(fr->o));
                                const V3 ax = vf(fr->y);
                                near = vlen(vsub(d, vmul(ax, vdot(d, ax)))) < 0.45F * fr->w;
                            }
                            if (!near) continue;
                        }
                    } else {
                        const V3 a = B.s[t->p[0]], b = B.s[t->p[1]], c = B.s[t->p[2]];
                        const V3 fn = vnorm(vcross(vsub(b, a), vsub(c, a)), sv3(0, 0, 0));
                        const V3 f = vf(fr->z);
                        V3 cen = s == SUIT_D_PANTS_FRONT ? pc : tc;
                        bool side = true;
                        for (int k = 0; k < 3; k++) side = side && vdot(vsub(B.s[t->p[k]], cen), f) > 0.0F;
                        const f32 facing = vdot(fn, f);
                        if (!side || fabsf(facing) < 0.25F) continue;
                        if (facing < 0 && vdot(B.n[t->p[0]], f) < 0.2F) continue;   // (a triangle turned away: the winding varies, the normals say)
                    }
                    const u32 mark = vb.n;
                    bool ok = true;
                    for (int k = 0; k < 3 && ok; k++) {
                        const V3 w = vadd(B.s[t->p[k]], vmul(B.n[t->p[k]], 0.10F * off));
                        ok = emit(&B, &vb, t, k, w, B.n[t->p[k]], white, u[k], v[k]);
                    }
                    if (!ok) vb.n = mark;
                }
                // the picture over the tee's hem (its front quads)
                if (s == SUIT_D_SHIRT_FRONT && hem_on && part == hem_part && !fr->cyl)
                    for (int r = 0; r + 1 < HEM_RINGS; r++)
                        for (int k = 0; k < HEM_SECTORS; k++) {
                            const int k1 = (k + 1) % HEM_SECTORS;
                            const int cr[6] = { r, r + 1, r + 1, r, r + 1, r }, ck[6] = { k, k, k1, k, k1, k1 };
                            f32 u[6], v[6];
                            f32 umin = 1e30F, umax = -1e30F, vmin = 1e30F, vmax = -1e30F, facing = 0.0F;
                            for (int c = 0; c < 6; c++) {
                                frame_uv(fr, hem_x[cr[c]][ck[c]], &u[c], &v[c]);
                                umin = fminf(umin, u[c]), umax = fmaxf(umax, u[c]), vmin = fminf(vmin, v[c]), vmax = fmaxf(vmax, v[c]);
                                facing += vdot(hem_nv[cr[c]][ck[c]], vf(fr->z)) / 6.0F;
                            }
                            if (umax < 0 || umin > 1 || vmax < 0 || vmin > 1 || facing < 0.25F) continue;
                            const u32 mark = vb.n;
                            bool ok = true;
                            for (int c = 0; c < 6 && ok; c++) {
                                frame_img_uv(fr, &u[c], &v[c]);
                                const V3 n = hem_nv[cr[c]][ck[c]];
                                ok = emit_slot(&B, &vb, hem_slot, vadd(hem_x[cr[c]][ck[c]], vmul(n, 0.10F * off)), n, white, u[c], v[c]);
                            }
                            if (!ok) vb.n = mark;
                        }
                if (vb.n > dfirst) {
                    RmDraw *d = rm_push_draw(out);
                    decal_material(d, dtex[s]);
                    d->first = dfirst, d->count = vb.n - dfirst;
                    info->tris_decal[s] += d->count / 3;
                }
            }
        }
        rm_part_end(out, part);
    }
    // the vertices into the model
    if (vb.n) {
        RmVertex *o = rm_push_verts(out, vb.n);
        memcpy(o, vb.v, sizeof(RmVertex) * vb.n);
    }
    out->bmin = (Vec3){ -1, -1, -1 }, out->bmax = (Vec3){ 1, 1, 1 };
    free(vb.v), free(cover);
    free(eh.key), free(eh.all), free(eh.cnt), free(eh.tri);
    free(tmpa), free(tmpb);
    free(B.t), free(B.x), free(B.s), free(B.n), free(B.reg), free(B.cls), free(B.ring), free(B.used), free(B.nb_first), free(B.nb), free(B.tin),
        free(B.treg), free(B.inv), free(B.inv_ok);
    return true;
}

// --- the skirt -----------------------------------------------------------------------------------------------------------

#define SN SUIT_SKIRT_CHAINS
#define SM SUIT_SKIRT_SEGS
struct SuitSkirt {
    SuitSkirtDesc d;
    V3 root_l[SN], dir_l[SN];     // in the hips' space
    f32 seg;
    V3 p[SN][SM + 1], q[SN][SM + 1];
    f32 ring_rest[SM + 1];        // the rest distance between neighbouring chains at each level
    f32 scale0;                   // the hips' matrix's scale at the reference pose (a match's skeleton can be scaled: the distances follow)
    bool live;
};

static f32 mtx_scale(const RmMtx34 *m) { return sqrtf(m->m[0][0] * m->m[0][0] + m->m[1][0] * m->m[1][0] + m->m[2][0] * m->m[2][0]); }

SuitSkirt *suit_skirt_new(const SuitSkirtDesc *d, const RmMtx34 *world, u32 nworld)
{
    if (d->hip < 0 || (u32)d->hip >= nworld || d->ring_r <= 0 || d->length <= 0) return NULL;
    RmMtx34 inv;
    if (!mtx_inverse(&world[d->hip], &inv)) return NULL;
    SuitSkirt *s = calloc(1, sizeof *s);
    s->d = *d;
    s->seg = d->length / (f32)SM;
    s->scale0 = mtx_scale(&world[d->hip]);
    if (s->scale0 < 1e-6F) s->scale0 = 1.0F;
    const V3 c = vf(d->ring_c);
    for (int i = 0; i < SN; i++) {
        const f32 a = 2.0F * PI_F * (f32)i / (f32)SN;
        const V3 radial = sv3(sinf(a), 0, cosf(a));
        const V3 root = vadd(c, vmul(radial, d->ring_r));
        const V3 dir = vnorm(vadd(vmul(radial, sinf(d->flare)), sv3(0, -cosf(d->flare), 0)), sv3(0, -1, 0));
        s->root_l[i] = mtx_apply(&inv, root);
        s->dir_l[i] = mtx_rot(&inv, dir);   // (normalized after the hips' turn each frame)
    }
    for (int k = 0; k <= SM; k++) s->ring_rest[k] = 2.0F * sinf(PI_F / (f32)SN) * (d->ring_r + sinf(d->flare) * s->seg * (f32)k);
    return s;
}

void suit_skirt_free(SuitSkirt *s) { free(s); }

static V3 closest_on_seg(V3 a, V3 b, V3 p)
{
    V3 ab = vsub(b, a);
    const f32 l2 = vdot(ab, ab);
    f32 t = l2 > 1e-12F ? vdot(vsub(p, a), ab) / l2 : 0.0F;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return vadd(a, vmul(ab, t));
}

void suit_skirt_step(SuitSkirt *s, const RmMtx34 *world, u32 nworld, f32 floor_y, bool reset)
{
    const SuitSkirtDesc *d = &s->d;
    if ((u32)d->hip >= nworld) return;
    const RmMtx34 *hm = &world[d->hip];
    const f32 ks = mtx_scale(hm) / s->scale0, sc = ks > 1e-4F && ks < 1e4F ? ks : 1.0F;   // (the skeleton's scale against the reference's)
    const f32 H = d->height * sc, seg = s->seg * sc;
    V3 root[SN], dir[SN];
    for (int i = 0; i < SN; i++) root[i] = mtx_apply(hm, s->root_l[i]), dir[i] = vnorm(mtx_rot(hm, s->dir_l[i]), sv3(0, -1, 0));
    if (reset || !s->live) {
        for (int i = 0; i < SN; i++)
            for (int k = 0; k <= SM; k++) s->p[i][k] = s->q[i][k] = vadd(root[i], vmul(dir[i], seg * (f32)k));
        s->live = true;
    }
    const V3 g = sv3(0, -(d->gravity > 0.0F ? d->gravity : kSuitTuningDefault.skirt_gravity) * H, 0);
    const f32 damp = d->damping > 0.0F ? d->damping : kSuitTuningDefault.skirt_damping, stiff = d->stiffness > 0.0F ? d->stiffness : kSuitTuningDefault.skirt_stiffness;
    for (int i = 0; i < SN; i++) {
        s->p[i][0] = s->q[i][0] = root[i];
        for (int k = 1; k <= SM; k++) {
            const V3 v = vmul(vsub(s->p[i][k], s->q[i][k]), damp);
            s->q[i][k] = s->p[i][k];
            V3 p = vadd(vadd(s->p[i][k], v), g);
            const V3 rest = vadd(root[i], vmul(dir[i], seg * (f32)k));
            p = vadd(p, vmul(vsub(rest, p), stiff));
            s->p[i][k] = p;
        }
    }
    V3 capa[SUIT_SKIRT_CAPS], capb[SUIT_SKIRT_CAPS];
    for (int c = 0; c < d->ncaps; c++) {
        capa[c] = (u32)d->cap[c][0] < nworld ? mtx_pos(&world[d->cap[c][0]]) : sv3(0, -1e9F, 0);
        capb[c] = (u32)d->cap[c][1] < nworld ? mtx_pos(&world[d->cap[c][1]]) : capa[c];
    }
    for (int it = 0; it < 5; it++) {
        for (int i = 0; i < SN; i++)
            for (int k = 1; k <= SM; k++) {
                V3 *p = &s->p[i][k];
                // the legs
                for (int c = 0; c < d->ncaps; c++) {
                    const V3 cp = closest_on_seg(capa[c], capb[c], *p);
                    V3 dd = vsub(*p, cp);
                    const f32 l = vlen(dd), r = d->cap_r[c] * sc;
                    if (l < r) *p = vadd(cp, vmul(l > 1e-6F ? vmul(dd, 1.0F / l) : vsub(*p, root[i]), r));
                }
                // the floor
                if (p->y < floor_y + 0.004F * H) p->y = floor_y + 0.004F * H;
                // the segment's length
                V3 dd = vsub(*p, s->p[i][k - 1]);
                const f32 l = vlen(dd);
                if (l > 1e-6F) *p = vadd(s->p[i][k - 1], vmul(dd, seg / l));
            }
        // the ring: neighbours no further apart than a little past their rest
        for (int k = 1; k <= SM; k++)
            for (int i = 0; i < SN; i++) {
                V3 *a = &s->p[i][k], *b = &s->p[(i + 1) % SN][k];
                V3 dd = vsub(*b, *a);
                const f32 l = vlen(dd), mx = s->ring_rest[k] * sc * 1.25F, mn = s->ring_rest[k] * sc * 0.45F;
                if (l > mx || (l < mn && l > 1e-6F)) {
                    const f32 want = l > mx ? mx : mn;
                    const V3 corr = vmul(dd, (l - want) / l * 0.5F);
                    *a = vadd(*a, corr), *b = vsub(*b, corr);
                }
            }
    }
}

static u32 skirt_slot(int c, int k) { return (u32)(c * (SM + 1) + k); }

void suit_skirt_build(const SuitSkirt *s, RmModel *out, const u8 color[3], const u8 *hem_rgba, s32 hem_w, s32 hem_h)
{
    rm_init(out);
    const u32 part = rm_part_begin(out);
    const u8 col[4] = { color[0], color[1], color[2], 255 };
    const f32 lift = 0.002F * s->d.height;
    for (int pass = 0; pass < 2; pass++) {
        s32 tex = -1;
        if (pass == 1) {
            if (!hem_rgba || hem_w <= 0 || hem_h <= 0) break;
            const size_t bytes = (size_t)hem_w * (size_t)hem_h * 4;
            u8 *cp = malloc(bytes);
            memcpy(cp, hem_rgba, bytes);
            tex = rm_add_texture(out, rm_hash(0x5A17u, cp, bytes), (u16)hem_w, (u16)hem_h, cp);
        }
        const int k0 = pass == 0 ? 0 : SM - 2;
        const u32 first = out->nv;
        for (int c = 0; c < SN; c++)
            for (int k = k0; k < SM; k++) {
                const int cc[6] = { c, c + 1, c + 1, c, c + 1, c }, kk[6] = { k, k, k + 1, k, k + 1, k + 1 };
                RmVertex *v = rm_push_verts(out, 6);
                for (int j = 0; j < 6; j++) {
                    memset(&v[j], 0, sizeof v[j]);
                    v[j].pos[2] = pass ? lift : 0.0F;
                    v[j].nrm[2] = 127;
                    memcpy(v[j].color, pass ? (const u8[4]){ 255, 255, 255, 255 } : col, 4);
                    v[j].bone = (u16)skirt_slot(cc[j], kk[j]);
                    v[j].uv0[0] = (f32)cc[j] / (f32)SN;
                    v[j].uv0[1] = pass ? (f32)(kk[j] - (SM - 2)) / 2.0F : 0.0F;
                }
            }
        RmDraw *d = rm_push_draw(out);
        if (pass == 0) shell_material(d);
        else decal_material(d, tex);
        d->first = first, d->count = out->nv - first;
    }
    rm_part_end(out, part);
    out->bmin = (Vec3){ -1, -1, -1 }, out->bmax = (Vec3){ 1, 1, 1 };
}

u32 suit_skirt_palette(const SuitSkirt *s, Mat43 *pal, u32 max)
{
    const u32 n = (u32)((SN + 1) * (SM + 1));
    if (max < n) return 0;
    for (int c = 0; c <= SN; c++) {
        const int i = c % SN;
        for (int k = 0; k <= SM; k++) {
            V3 cen = sv3(0, 0, 0);
            for (int j = 0; j < SN; j++) cen = vadd(cen, s->p[j][k]);
            cen = vmul(cen, 1.0F / (f32)SN);
            const V3 p = s->p[i][k];
            const V3 t = vnorm(vsub(s->p[(i + 1) % SN][k], s->p[(i + SN - 1) % SN][k]), sv3(1, 0, 0));
            const V3 b = vnorm(vsub(s->p[i][k < SM ? k + 1 : k], s->p[i][k > 0 ? k - 1 : k]), sv3(0, -1, 0));
            V3 nn = vnorm(vcross(b, t), sv3(0, 0, 1));
            if (vdot(nn, vsub(p, cen)) < 0) nn = vmul(nn, -1.0F);
            Mat43 *m = &pal[skirt_slot(c, k)];
            fv(m->m[0], t), fv(m->m[1], b), fv(m->m[2], nn), fv(m->m[3], p);
        }
    }
    return n;
}

// --- the skirt's description -------------------------------------------------------------------------------------------

bool suit_skirt_desc(const u8 *jcls, const s16 *jparent, s32 nj, const RmMtx34 *world, u32 nworld, const SuitShellInfo *info, f32 floor_y,
                     f32 height, f32 offset, SuitSkirtDesc *d)
{
    memset(d, 0, sizeof *d);
    d->hip = -1;
    f32 best = -1e30F;
    for (s32 j = 0; j < nj && (u32)j < nworld; j++)   // the hips: the highest hip joint (else the torso's lowest)
        if (jcls[j] == SUIT_C_HIP && world[j].m[1][3] > best) best = world[j].m[1][3], d->hip = j;
    if (d->hip < 0) {
        best = 1e30F;
        for (s32 j = 0; j < nj && (u32)j < nworld; j++)
            if (jcls[j] == SUIT_C_TORSO && world[j].m[1][3] < best) best = world[j].m[1][3], d->hip = j;
    }
    if (d->hip < 0) return false;
    d->ring_c[0] = info->hip_c[0], d->ring_c[1] = info->waist_y, d->ring_c[2] = info->hip_c[2];
    d->ring_r = (info->hip_r > 0 ? info->hip_r : 0.08F * height) + 1.5F * offset;
    d->length = kSuitTuningDefault.skirt_length * (info->waist_y - floor_y);
    d->flare = 0.38F;   // (kSuitTuningDefault.skirt_flare in radians)
    d->height = height;
    d->gravity = kSuitTuningDefault.skirt_gravity, d->damping = kSuitTuningDefault.skirt_damping, d->stiffness = kSuitTuningDefault.skirt_stiffness;
    // the legs as capsules: each leg joint from its parent, the longest first
    s32 ca[64], cb[64];
    f32 cl[64];
    s32 nc = 0;
    for (s32 j = 0; j < nj && (u32)j < nworld && nc < 64; j++) {
        const s32 p = jparent[j];
        if (p < 0 || p >= nj || (jcls[j] != SUIT_C_LEG && jcls[j] != SUIT_C_FOOT) || (jcls[p] != SUIT_C_LEG && jcls[p] != SUIT_C_HIP)) continue;
        const V3 a = mtx_pos(&world[p]), b = mtx_pos(&world[j]);
        const f32 l = vlen(vsub(b, a));
        if (l <= 0.03F * height) continue;
        s32 at = nc++;
        while (at > 0 && cl[at - 1] < l) ca[at] = ca[at - 1], cb[at] = cb[at - 1], cl[at] = cl[at - 1], at--;
        ca[at] = p, cb[at] = j, cl[at] = l;
    }
    for (s32 i = 0; i < nc && d->ncaps < SUIT_SKIRT_CAPS; i++) {
        d->cap[d->ncaps][0] = ca[i], d->cap[d->ncaps][1] = cb[i];
        d->cap_r[d->ncaps] = 0.055F * height + offset;
        d->ncaps++;
    }
    return d->length > 0;
}

void suit_skirt_tune(SuitSkirtDesc *d, const SuitTuning *t)
{
    if (!t) return;
    if (t->skirt_length > 0.0F) d->length *= t->skirt_length / kSuitTuningDefault.skirt_length;
    if (t->skirt_flare >= 0.0F && fabsf(t->skirt_flare - kSuitTuningDefault.skirt_flare) > 1e-3F) d->flare = fminf(t->skirt_flare, 80.0F) * PI_F / 180.0F;
    if (t->skirt_gravity > 0.0F) d->gravity = t->skirt_gravity;
    if (t->skirt_damping > 0.0F) d->damping = fminf(t->skirt_damping, 0.999F);
    if (t->skirt_stiffness > 0.0F) d->stiffness = fminf(t->skirt_stiffness, 1.0F);
}

// --- the regions bake ----------------------------------------------------------------------------------------------------

#define SUIT_BAKE_MAGIC 0x324B4253u   // "SBK2"

static u32 fnv(u32 h, const void *p, size_t n)
{
    const u8 *b = p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

u32 suit_entry_hash(const SuitEntry *e)
{
    u32 h = 2166136261u;
    h = fnv(h, e->body, strlen(e->body) + 1);
    for (int i = 0; i < e->nshirt; i++) h = fnv(h, "s", 1), h = fnv(h, e->shirt[i], strlen(e->shirt[i]) + 1);
    for (int i = 0; i < e->npants; i++) h = fnv(h, "p", 1), h = fnv(h, e->pants[i], strlen(e->pants[i]) + 1);
    for (int i = 0; i < e->nnone; i++) h = fnv(h, "n", 1), h = fnv(h, e->none[i], strlen(e->none[i]) + 1);
    for (int i = 0; i < e->nhide; i++) h = fnv(h, "h", 1), h = fnv(h, e->hide[i], strlen(e->hide[i]) + 1);
    for (int i = 0; i < e->nbare; i++) h = fnv(h, "b", 1), h = fnv(h, e->bare[i], strlen(e->bare[i]) + 1);
    h = fnv(h, &e->cut_above, sizeof e->cut_above), h = fnv(h, &e->cut_below, sizeof e->cut_below);
    if (e->keep_cloth) h = fnv(h, "k", 1);
    return h;
}

const Mat43 *suit_collapse_slots(const Mat43 *pal, u32 npal, const u8 *shide, const f32 (*cen)[3], const u32 *lead, Mat43 *out)
{
    memcpy(out, pal, sizeof *out * npal);
    for (u32 i = 0; shide && i < npal; i++) {
        if (!shide[i]) continue;
        if (cen) {   // (every vertex at the lead slot's centre)
            const u32 l = lead && lead[i] < npal ? lead[i] : i;
            const V3 c = m43_apply(&pal[l], sv3(cen[l][0], cen[l][1], cen[l][2]));
            out[i].m[3][0] = c.x, out[i].m[3][1] = c.y, out[i].m[3][2] = c.z;
        }
        memset(out[i].m, 0, sizeof out[i].m[0] * 3);   // (the basis rows)
    }
    return out;
}

void suit_slot_centres(const RmModel *rm, u32 npal, f32 (*cen)[3])
{
    u32 *n = calloc(npal ? npal : 1, sizeof *n);
    memset(cen, 0, sizeof *cen * npal);
    for (u32 i = 0; i < rm->nv; i++) {
        const u32 b = rm->v[i].bone;
        if (b >= npal) continue;
        for (int k = 0; k < 3; k++) cen[b][k] += rm->v[i].pos[k];
        n[b]++;
    }
    for (u32 b = 0; b < npal; b++)
        if (n[b])
            for (int k = 0; k < 3; k++) cen[b][k] /= (f32)n[b];
    free(n);
}

// (union-find over the slots)
static u32 uf_find(u32 *up, u32 a)
{
    while (up[a] != a) up[a] = up[up[a]], a = up[a];
    return a;
}

void suit_slot_leads(const RmModel *rm, u32 npal, const u8 *shide, u32 *lead)
{
    u32 *up = malloc(sizeof(u32) * (npal ? npal : 1)), *contact = calloc(npal ? npal : 1, sizeof(u32)), *nv = calloc(npal ? npal : 1, sizeof(u32));
    for (u32 i = 0; i < npal; i++) up[i] = i, lead[i] = i;
    for (u32 i = 0; i < rm->nv; i++)
        if (rm->v[i].bone < npal) nv[rm->v[i].bone]++;
    for (u32 dn = 0; dn < rm->nd; dn++) {
        const RmDraw *d = &rm->d[dn];
        for (u32 i = 0; i + 2 < d->count; i += 3) {
            u32 b[3];
            int nc = 0;
            bool ok = true;
            for (int k = 0; k < 3; k++) {
                b[k] = rm->v[d->first + i + (u32)k].bone;
                ok = ok && b[k] < npal;
            }
            if (!ok) continue;
            for (int k = 0; k < 3; k++) nc += shide[b[k]] != 0;
            if (!nc) continue;
            for (int k = 0; k < 3; k++)
                for (int m = k + 1; m < 3; m++)
                    if (shide[b[k]] && shide[b[m]]) {
                        const u32 x = uf_find(up, b[k]), y = uf_find(up, b[m]);
                        if (x != y) up[x] = y;
                    }
            if (nc < 3)   // (a triangle between the piece and the body: where the piece hangs from)
                for (int k = 0; k < 3; k++)
                    if (shide[b[k]]) contact[b[k]]++;
        }
    }
    // per piece the slot most in contact with the body (the most vertices without contact)
    u32 *best = malloc(sizeof(u32) * (npal ? npal : 1));
    for (u32 i = 0; i < npal; i++) best[i] = 0xFFFFFFFFu;
    for (u32 i = 0; i < npal; i++) {
        if (!shide[i] || !nv[i]) continue;
        const u32 r = uf_find(up, i), c = best[r];
        if (c == 0xFFFFFFFFu || contact[i] > contact[c] || (contact[i] == contact[c] && nv[i] > nv[c])) best[r] = i;
    }
    for (u32 i = 0; i < npal; i++)
        if (shide[i] && best[uf_find(up, i)] != 0xFFFFFFFFu) lead[i] = best[uf_find(up, i)];
    free(up), free(contact), free(nv), free(best);
}

bool suit_shoes_build(const RmModel *rm, const u8 *dhide, const u8 *vclass, RmModel *out)
{
    rm_init(out);
    s32 *tmap = malloc(sizeof(s32) * (rm->nt ? rm->nt : 1));
    for (u32 i = 0; i < rm->nt; i++) tmap[i] = -1;
    u32 ntri = 0;
    for (u32 pi = 0; pi < rm->np; pi++) {
        const RmPart *pt = &rm->p[pi];
        const u32 part = rm_part_begin(out);
        for (u32 di = 0; di < pt->ndraws; di++) {
            const u32 dn = pt->first_draw + di;
            if (dn >= rm->nd || (dhide[dn] & 5) != 5) continue;
            const RmDraw *sd = &rm->d[dn];
            u32 first = out->nv;
            for (u32 i = 0; i + 2 < sd->count; i += 3) {
                int nf = 0;
                for (int k = 0; k < 3; k++) nf += vclass[sd->first + i + (u32)k] == SUIT_C_FOOT;
                if (nf < 2) continue;
                RmVertex *v = rm_push_verts(out, 3);
                memcpy(v, &rm->v[sd->first + i], sizeof *v * 3);
                ntri++;
            }
            if (out->nv == first) continue;
            RmDraw *d = rm_push_draw(out);
            *d = *sd;
            d->first = first, d->count = out->nv - first;
            // the textures copied (the copy owns its own), the normal and PRM maps with them: an index left pointing into the
            // source's table reads another texture or none (Ultimate's skin shading then takes the whole shoe for skin)
            for (int k = 0; k < RM_MAPS + 2; k++) {
                s32 *dt = k < RM_MAPS ? &d->tex[k] : k == RM_MAPS ? &d->nrm_tex : &d->prm_tex;
                const s32 t = *dt;
                if (t < 0 || (u32)t >= rm->nt) {
                    *dt = -1;
                    continue;
                }
                if (tmap[t] < 0) {
                    const RmTexture *tx = &rm->t[t];
                    u8 *px = malloc((size_t)tx->w * tx->h * 4);
                    memcpy(px, tx->rgba, (size_t)tx->w * tx->h * 4);
                    tmap[t] = rm_add_texture(out, tx->key, tx->w, tx->h, px);
                }
                *dt = tmap[t];
            }
        }
        rm_part_end(out, part);
    }
    free(tmap);
    out->bmin = rm->bmin, out->bmax = rm->bmax;
    if (!ntri) rm_free(out);
    return ntri > 0;
}

bool suit_bake_save(const char *path, const SuitBake *b)
{
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return false;
    const u32 head[7] = { SUIT_BAKE_MAGIC, b->nv, b->nd, b->np, b->npal, (u32)b->nj, b->entry_hash };
    bool ok = fwrite(head, sizeof head, 1, fp) == 1;
    const f32 nums[7] = { b->floor_y, b->height, b->fwd[0], b->fwd[1], b->fwd[2], b->cut_above_y, b->cut_below_y };
    ok = ok && fwrite(nums, sizeof nums, 1, fp) == 1 && fwrite(&b->narms, sizeof b->narms, 1, fp) == 1 && fwrite(b->arm, sizeof b->arm, 1, fp) == 1;
    ok = ok && (!b->nv || (fwrite(b->vreg, b->nv, 1, fp) == 1 && fwrite(b->vcls, b->nv, 1, fp) == 1));
    ok = ok && (!b->nd || fwrite(b->dhide, b->nd, 1, fp) == 1) && (b->nj <= 0 || fwrite(b->jcls, (size_t)b->nj, 1, fp) == 1);
    ok = ok && (!b->npal || fwrite(b->shide, b->npal, 1, fp) == 1);
    ok = fclose(fp) == 0 && ok;
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok) remove(tmp);
    return ok;
}

bool suit_bake_load(const char *path, SuitBake *b)
{
    memset(b, 0, sizeof *b);
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    u32 head[7];
    f32 nums[7];
    bool ok = fread(head, sizeof head, 1, fp) == 1 && head[0] == SUIT_BAKE_MAGIC && head[1] < (1u << 26) && head[2] < (1u << 20) && head[5] < 65536;
    ok = ok && fread(nums, sizeof nums, 1, fp) == 1 && fread(&b->narms, sizeof b->narms, 1, fp) == 1 && fread(b->arm, sizeof b->arm, 1, fp) == 1;
    if (ok) {
        b->nv = head[1], b->nd = head[2], b->np = head[3], b->npal = head[4], b->nj = (s32)head[5], b->entry_hash = head[6];
        b->floor_y = nums[0], b->height = nums[1], b->fwd[0] = nums[2], b->fwd[1] = nums[3], b->fwd[2] = nums[4];
        b->cut_above_y = nums[5], b->cut_below_y = nums[6];
        if (b->narms < 0 || b->narms > 2) b->narms = 0;
        b->vreg = malloc(b->nv ? b->nv : 1), b->vcls = malloc(b->nv ? b->nv : 1), b->dhide = malloc(b->nd ? b->nd : 1);
        b->jcls = malloc(b->nj > 0 ? (size_t)b->nj : 1), b->shide = malloc(b->npal ? b->npal : 1);
        ok = b->npal < (1u << 20) && (!b->nv || (fread(b->vreg, b->nv, 1, fp) == 1 && fread(b->vcls, b->nv, 1, fp) == 1)) &&
             (!b->nd || fread(b->dhide, b->nd, 1, fp) == 1) && (b->nj <= 0 || fread(b->jcls, (size_t)b->nj, 1, fp) == 1) &&
             (!b->npal || fread(b->shide, b->npal, 1, fp) == 1);
    }
    fclose(fp);
    if (!ok) suit_bake_free(b);
    return ok;
}

void suit_bake_free(SuitBake *b)
{
    free(b->vreg), free(b->vcls), free(b->dhide), free(b->jcls), free(b->shide);
    memset(b, 0, sizeof *b);
}

// --- the decal tee's mask (suit.h suit_mask_build) ------------------------------------------------------------------------

// A corner's weight in the mask (0 out, 1 in; between, the picture fades: no hard edge where the box cuts the body's triangles): inside
// the chest's box (the tee's front frame at the reference pose, its width back to the torso's whole: the photograph's frame is 0.75 of
// it) whatever its joint's region (SSB64 Mario's chest is the arms' and the legs' joints: the torso's own triangles sit inside), on the
// front half (a print, not round the back: Bowser's shell seen from the side), short of a shield or a held thing well in front, and
// not on the head, the hands or the feet.
static f32 mask_ramp(f32 x, f32 in, f32 out) { const f32 t = (x - out) / (in - out); return t <= 0.0F ? 0.0F : t >= 1.0F ? 1.0F : t * t * (3.0F - 2.0F * t); }
static f32 mask_weight_box(const SuitShellIn *in, const SuitDecalFrame *box, V3 w);
static f32 mask_weight_in(const SuitShellIn *in, const SuitDecalFrame *box, u32 vi, V3 w);
static f32 mask_weight(const SuitShellIn *in, const SuitDecalFrame *box, u32 vi, V3 w)
{
    f32 ks = 1.0F;
    if (in->mask_side && in->rest_pal) {   // (a decal box on one side: that half of the body as it stands in the bind pose)
        const RmVertex *v = &in->rm->v[vi];
        if (v->bone >= in->npal) return 0.0F;
        const V3 b = m43_apply(&in->rest_pal[v->bone], vf(v->pos));
        ks = mask_ramp((f32)in->mask_side * (b.z - in->mask_mid_z), in->mask_side_ramp, -in->mask_side_ramp);
        if (ks <= 0.0F) return 0.0F;
    }
    return ks * mask_weight_in(in, box, vi, w);
}
static f32 mask_weight_in(const SuitShellIn *in, const SuitDecalFrame *box, u32 vi, V3 w)
{
    if (in->mask_all) return 1.0F;   // (Mr. Game & Watch: the whole body)
    if (in->mask_keep) {   // (the decal boxes: the torso's share of the corner's weights, suit_decal_joints)
        const f32 k = (f32)in->mask_keep[vi] / 255.0F;
        return k <= 0.0F || !box ? k : k * mask_weight_box(in, box, w);
    }
    const u8 c = in->vclass[vi];
    if (c == SUIT_C_HEAD || c == SUIT_C_HAND || c == SUIT_C_FOOT) return 0.0F;
    if (in->mask_upper) {   // (2026-12-20 "from the crotch upwards", "the upper sleeve area": no legs; an arm's corner faded out past its elbow)
        if (c == SUIT_C_LEG) return 0.0F;
        if (c == SUIT_C_ARM && in->narms > 0) {
            f32 best = 1e30F, t = -1.0F;   // (the nearer arm's elbow: how far past it toward the wrist, in the forearm's lengths)
            for (s32 i = 0; i < in->narms && i < 2; i++) {
                const V3 wr = vf(in->arm[i][0]), el = vf(in->arm[i][1]), fa = vsub(wr, el);
                const f32 L2 = vdot(fa, fa);
                if (L2 < 1e-12F) continue;
                const f32 ti = vdot(vsub(w, el), fa) / L2;
                const V3 cl = vadd(el, vmul(fa, ti < 0.0F ? 0.0F : ti > 1.0F ? 1.0F : ti));
                const f32 d2 = vdot(vsub(w, cl), vsub(w, cl));
                if (d2 < best) best = d2, t = ti;
            }
            const f32 k = mask_ramp(-t, 0.05F, -0.15F);
            if (k <= 0.0F || !box) return k;
            return k * mask_weight_box(in, box, w);
        }
    }
    if (!box) return 1.0F;   // (the whole body)
    return mask_weight_box(in, box, w);
}

static f32 mask_weight_box(const SuitShellIn *in, const SuitDecalFrame *box, V3 w)
{
    (void)in;
    const V3 X = vf(box->x), Y = vf(box->y);
    const V3 ctr = vadd(vf(box->o), vadd(vmul(X, 0.5F), vmul(Y, 0.5F)));
    const f32 xr = vdot(vsub(w, ctr), X) / (box->w * box->w), yr = vdot(vsub(w, ctr), Y) / (box->h * box->h);
    const f32 zr = vdot(vsub(w, ctr), vf(box->z)) * 0.75F / box->w;   // (in the torso's widths)
    if (zr > 0.65F) return 0.0F;
    return mask_ramp(fabsf(xr), 0.55F, 0.75F) * mask_ramp(-yr, 0.60F, 0.80F) * mask_ramp(yr, 0.45F, 0.65F) * mask_ramp(-zr, 0.0F, 0.15F);
}

// --- the decal boxes' fit and projection (suit.h suit_decal_fit, suit_decal_joints) -------------------------------------------------

const f32 kSuitNoFaceBox[4] = { 0.20F, 0.10F, 0.60F, 0.50F };   // (no face found: a portrait's head, upper middle)

void suit_decal_fit(const f32 face[4], f32 aspect, f32 box_w, f32 box_h, s32 mode, SuitDecalFit *out)
{
    memset(out, 0, sizeof *out);
    const f32 ia = aspect > 1e-3F ? aspect : 1.0F;
    if (box_w < 1e-9F || box_h < 1e-9F) return;
    if (mode == SUIT_FIT_COVER) {   // (the whole picture over the box's height, its aspect kept: a T-pose's arms would blow it up)
        out->pic_h = box_h;
        out->pic_w = out->pic_h * ia;
        out->uv[0] = out->uv[1] = 0.5F;
        return;
    }
    const f32 *fb = face && face[2] > 0.0F && face[3] > 0.0F ? face : kSuitNoFaceBox;
    out->uv[0] = fb[0] + 0.5F * fb[2], out->uv[1] = fb[1] + 0.5F * fb[3];
    if (box_h > box_w) {   // tall: the face's square at the box's top, as wide as the box (or as high, when that is less)
        const f32 side = box_w < box_h ? box_w : box_h;
        const f32 fs = fb[2] * ia > fb[3] ? fb[2] * ia : fb[3];   // (the square's side in the picture's heights)
        out->pic_h = side / fs, out->pic_w = out->pic_h * ia;
        out->dy = 0.5F * (box_h - side);
        out->tall = true;
        return;
    }
    out->pic_w = box_w / fb[2], out->pic_h = box_h / fb[3];   // long (or square): the face fills the box
}

const char *const kSuitDjName[SUIT_DJ_KINDS] = { "torso", "head", "arm", "leg", "foot", "tail", "cloth" };

typedef struct DjPat { const char *s; u8 cls; } DjPat;
// Lower-case substrings, earlier first (a skirt's "S_SkirtLeg" is cloth, a "TailN" not the hips'). Brawl's "LShoulderN", "LLegJ",
// "LFootJ", "HeadN", "S_Skirt1"; Melee's parts table's (FtPart) "LShoulderJA", "LKneeJ", "L1stNa", "NeckN"; Smash 4's and
// Ultimate's "ArmL", "ClavicleL", "Neck", "Hip".
static const DjPat kDjPats[] = {
    { "skirt", SUIT_DJ_CLOTH }, { "cape", SUIT_DJ_CLOTH }, { "mant", SUIT_DJ_CLOTH }, { "cloak", SUIT_DJ_CLOTH }, { "dress", SUIT_DJ_CLOTH },
    { "frill", SUIT_DJ_CLOTH }, { "robe", SUIT_DJ_CLOTH }, { "coat", SUIT_DJ_CLOTH }, { "scarf", SUIT_DJ_CLOTH }, { "suso", SUIT_DJ_CLOTH },
    { "tail", SUIT_DJ_TAIL }, { "shippo", SUIT_DJ_TAIL }, { "wing", SUIT_DJ_TAIL }, { "tsubasa", SUIT_DJ_TAIL },
    { "neck", SUIT_DJ_HEAD }, { "kubi", SUIT_DJ_HEAD }, { "head", SUIT_DJ_HEAD }, { "hair", SUIT_DJ_HEAD }, { "kami", SUIT_DJ_HEAD },
    { "face", SUIT_DJ_HEAD }, { "eye", SUIT_DJ_HEAD }, { "jaw", SUIT_DJ_HEAD }, { "mouth", SUIT_DJ_HEAD },
    { "toe", SUIT_DJ_FOOT }, { "foot", SUIT_DJ_FOOT }, { "heel", SUIT_DJ_FOOT }, { "ankle", SUIT_DJ_FOOT },
    { "shoulder", SUIT_DJ_ARM }, { "clavicle", SUIT_DJ_ARM }, { "arm", SUIT_DJ_ARM }, { "elbow", SUIT_DJ_ARM }, { "hand", SUIT_DJ_ARM },
    { "finger", SUIT_DJ_ARM }, { "thumb", SUIT_DJ_ARM }, { "kata", SUIT_DJ_ARM },
    { "leg", SUIT_DJ_LEG }, { "knee", SUIT_DJ_LEG }, { "thigh", SUIT_DJ_LEG }, { "hiza", SUIT_DJ_LEG },
    { "hip", SUIT_DJ_TORSO }, { "waist", SUIT_DJ_TORSO }, { "body", SUIT_DJ_TORSO }, { "bust", SUIT_DJ_TORSO }, { "spine", SUIT_DJ_TORSO },
    { "chest", SUIT_DJ_TORSO }, { "pelvis", SUIT_DJ_TORSO }, { "trans", SUIT_DJ_TORSO }, { "rotn", SUIT_DJ_TORSO }, { "topn", SUIT_DJ_TORSO },
};

static s32 dj_named(const char *n)
{
    if (!n || !n[0] || nameless(n)) return -1;
    char lo[32];
    size_t k = 0;
    for (; n[k] && k + 1 < sizeof lo; k++) lo[k] = (char)tolower((unsigned char)n[k]);
    lo[k] = 0;
    for (size_t i = 0; i < sizeof kDjPats / sizeof *kDjPats; i++)
        if (strstr(lo, kDjPats[i].s)) return kDjPats[i].cls;
    return -1;
}

// A branch off the spine by its shape (its joints' bind positions against the joint it hangs from, a): LEG (down to the bottom fifth), TAIL
// (out behind from the lower half, more than out sideways or down: a cape hangs from the shoulders), ARM (out sideways, or forward and a
// little sideways: not Donkey Kong's tie), else TORSO. named: a branch of a named skeleton (its legs and arms are
// named: only a tail is looked for).
static u8 dj_branch(const SuitDecalSkel *k, const u8 *in, s32 a, bool named)
{
    f32 lo = 1e30F, side = 0.0F, back = 0.0F, reach = 0.0F;
    for (s32 j = 0; j < k->nj; j++) {
        if (!in[j]) continue;
        lo = k->pos[j][1] < lo ? k->pos[j][1] : lo;
        const f32 dx = fabsf(k->pos[j][0] - k->pos[a][0]), dz = k->pos[j][2] - k->pos[a][2];
        side = dx > side ? dx : side, back = -dz > back ? -dz : back;
        const f32 r = sqrtf(dx * dx + (dz > 0.0F ? dz * dz : 0.0F));
        reach = r > reach ? r : reach;
    }
    const f32 H = k->height > 1e-6F ? k->height : 1.0F;
    if (!named && lo < k->floor_y + 0.2F * H) return SUIT_DJ_LEG;
    if (back > 0.12F * H && back > side && back > k->pos[a][1] - lo && k->pos[a][1] < k->floor_y + 0.55F * H)
        return SUIT_DJ_TAIL;   // (from the hips: a cape hangs down from the shoulders, not a tail)
    if (!named && reach > 0.08F * H && side > 0.05F * H) return SUIT_DJ_ARM;   // (sideways at least some: not a tie hung in front)
    return SUIT_DJ_TORSO;
}

// A round body's limbs: the branches under j, a branch holding more than a quarter of the vertices the body (its own branches looked at in
// turn), a lighter one by its shape against j.
static void dj_round_split(const SuitDecalSkel *k, const u8 *present, u8 *cls, s32 j, u32 total, s32 depth)
{
    u8 *mark = calloc((size_t)k->nj, 1);
    for (s32 c = 0; c < k->nj; c++) {
        if (k->parent[c] != j || !present[c] || cls[c] != SUIT_DJ_TORSO) continue;
        memset(mark, 0, (size_t)k->nj);
        sm_wide_head_mask((u32)k->nj, k->parent, present, c, mark);
        u32 w = 0;
        for (s32 i = 0; i < k->nj; i++) w += mark[i] && k->vcount ? k->vcount[i] : 0;
        if (k->vcount && w * 4 > total) {
            if (depth < 16) dj_round_split(k, present, cls, c, total, depth + 1);
            continue;
        }
        const u8 b = dj_branch(k, mark, j, false);
        const f32 H = k->height > 1e-6F ? k->height : 1.0F;
        for (s32 i = 0; i < k->nj; i++)
            if (mark[i] && cls[i] == SUIT_DJ_TORSO) cls[i] = b == SUIT_DJ_LEG && k->pos[i][1] < k->floor_y + 0.1F * H ? SUIT_DJ_FOOT : b;
    }
    free(mark);
}

s32 suit_decal_joints(const SuitDecalSkel *k, u8 *cls, bool *round)
{
    const s32 nj = k->nj;
    if (nj <= 0) return -1;
    // the joints in the tree (SSB64's absent ones are roots of their own, apart from the first root)
    s32 root = -1;
    for (s32 j = 0; j < nj && root < 0; j++)
        if (k->parent[j] < 0) root = j;
    u8 *present = calloc((size_t)nj, 1), *mark = calloc((size_t)nj, 1);
    f32 *y = malloc(sizeof *y * (size_t)nj);
    for (s32 j = 0; j < nj; j++) {
        s32 a = j;
        for (s32 s = 0; a >= 0 && a != root && s < nj; s++) a = k->parent[a];
        present[j] = a == root;
        y[j] = k->pos[j][1];
    }
    // the names
    s32 named = 0;
    for (s32 j = 0; j < nj; j++) {
        const s32 c = k->name ? dj_named(k->name[j]) : -1;
        cls[j] = (u8)(c < 0 ? 255 : c);
        named += c >= 0 && c != SUIT_DJ_TORSO;
    }
    s32 head = -1;
    if (named >= 3) {
        // the head's root: the top-most joint named the head's (the neck, else the head)
        for (s32 j = 0; j < nj; j++) {
            if (cls[j] != SUIT_DJ_HEAD || !present[j]) continue;
            const s32 p = k->parent[j];
            if (p < 0 || cls[p] != SUIT_DJ_HEAD) {
                if (head < 0 || (k->name && strstr(k->name[j], "eck") && !strstr(k->name[head], "eck"))) head = j;
            }
        }
        // the unknown: their parent's, but a branch off the torso by its shape (a nameless tail); parents can come after their children
        for (int pass = 0; pass < 8; pass++)
            for (s32 j = 0; j < nj; j++) {
                if (cls[j] != 255) continue;
                const s32 p = k->parent[j];
                if (p < 0) cls[j] = SUIT_DJ_TORSO;
                else if (cls[p] == SUIT_DJ_TORSO && present[j] && nameless(k->name[j])) {   // (a nameless branch: Melee's tails)
                    memset(mark, 0, (size_t)nj);
                    sm_wide_head_mask((u32)nj, k->parent, present, j, mark);
                    cls[j] = dj_branch(k, mark, p, true);
                    if (cls[j] == SUIT_DJ_TAIL)   // (the whole branch)
                        for (s32 i = 0; i < nj; i++)
                            if (mark[i] && cls[i] == 255) cls[i] = SUIT_DJ_TAIL;
                } else if (cls[p] != 255) cls[j] = cls[p];
            }
        for (s32 j = 0; j < nj; j++)
            if (cls[j] == 255) cls[j] = SUIT_DJ_TORSO;
        // no joint named the head's (Melee's Ganondorf): the shape's neck, from the torso's joints
        if (head < 0 && !k->round) {
            head = sm_wide_find_neck_limbs((u32)nj, k->parent, present, y, 3);
            if (head >= 0 && cls[head] == SUIT_DJ_TORSO) {
                memset(mark, 0, (size_t)nj);
                sm_wide_head_mask((u32)nj, k->parent, present, head, mark);
                for (s32 j = 0; j < nj; j++)
                    if (mark[j] && (cls[j] == SUIT_DJ_TORSO || cls[j] == SUIT_DJ_CLOTH)) cls[j] = SUIT_DJ_HEAD;
            } else head = -1;
        }
        // what hangs under a head, an arm, a leg or a tail is theirs (a hat's joint, a held sword, a hair chain named "Skirt"...),
        // and under a leg's foot the foot's
        for (int pass = 0; pass < 8; pass++)
            for (s32 j = 0; j < nj; j++) {
                const s32 p = k->parent[j];
                if (p < 0) continue;
                const u8 pc = cls[p];
                if ((pc == SUIT_DJ_HEAD || pc == SUIT_DJ_ARM || pc == SUIT_DJ_TAIL || pc == SUIT_DJ_FOOT) && cls[j] != pc) cls[j] = pc;
                else if (pc == SUIT_DJ_LEG && cls[j] != SUIT_DJ_FOOT && cls[j] != pc) cls[j] = pc;
            }
    } else {
        // the shape
        for (s32 j = 0; j < nj; j++) cls[j] = SUIT_DJ_TORSO;
        head = sm_wide_find_neck_limbs((u32)nj, k->parent, present, y, 3);
        if (head >= 0) {
            memset(mark, 0, (size_t)nj);
            sm_wide_head_mask((u32)nj, k->parent, present, head, mark);
            for (s32 j = 0; j < nj; j++)
                if (mark[j]) cls[j] = SUIT_DJ_HEAD;
            // the spine: the root to the chest (the head's parent)
            u8 *spine = calloc((size_t)nj, 1);
            for (s32 a = k->parent[head]; a >= 0; a = k->parent[a]) spine[a] = 1;
            for (s32 j = 0; j < nj; j++) {
                const s32 p = k->parent[j];
                if (!present[j] || spine[j] || j == head || p < 0 || !spine[p]) continue;
                memset(mark, 0, (size_t)nj);
                sm_wide_head_mask((u32)nj, k->parent, present, j, mark);
                const u8 c = dj_branch(k, mark, p, false);
                const f32 H = k->height > 1e-6F ? k->height : 1.0F;
                for (s32 i = 0; i < nj; i++)
                    if (mark[i]) cls[i] = c == SUIT_DJ_LEG && k->pos[i][1] < k->floor_y + 0.1F * H ? SUIT_DJ_FOOT : c;
            }
            free(spine);
        }
    }
    // a round body: the head's root carries most of the vertices and something on it hangs at or below it (Kirby's arms, Jigglypuff's
    // body; Pikachu's head carries only its ears, above it)
    if (round) *round = false;
    if (k->round && head >= 0 && k->vcount) {
        u8 *sub = calloc((size_t)nj, 1);
        sm_wide_head_mask((u32)nj, k->parent, present, head, sub);
        u32 tot = 0, hv = 0;
        bool low = false;
        const f32 H = k->height > 1e-6F ? k->height : 1.0F;
        for (s32 j = 0; j < nj; j++) {
            if (!present[j]) continue;
            tot += k->vcount[j], hv += sub[j] ? k->vcount[j] : 0;
            low |= sub[j] && j != head && k->vcount[j] && k->pos[j][1] < k->pos[head][1] + 0.1F * H;
        }
        if (hv * 2 > tot && low) {
            if (round) *round = true;
            for (s32 j = 0; j < nj; j++) {
                if (!sub[j]) continue;
                const s32 c = k->name ? dj_named(k->name[j]) : -1;
                cls[j] = (u8)(c >= 0 && c != SUIT_DJ_HEAD ? c : SUIT_DJ_TORSO);
            }
            dj_round_split(k, present, cls, head, tot, 0);
            // (what hangs under a named limb is the limb's)
            for (int pass = 0; pass < 8; pass++)
                for (s32 j = 0; j < nj; j++) {
                    const s32 p = k->parent[j];
                    if (p >= 0 && sub[j] && cls[j] == SUIT_DJ_TORSO && cls[p] != SUIT_DJ_TORSO && cls[p] != SUIT_DJ_CLOTH) cls[j] = cls[p];
                }
        }
        free(sub);
    }
    free(present), free(mark), free(y);
    return head;
}

// The finish's draw (suit.h SUIT_FIN_*): the stage program and the blend. Stage 0 the texel (its alpha x the corner's weight); the
// alpha finishes then mix the flat and the lit picture by the shading's share and add a faint sheen, over the body by alpha; the
// blending ones leave the colour S the body's lit colour D is multiplied by (blend ZERO, SRC_COLOR: D x S; DST_COLOR, SRC_COLOR: 2 D x S),
// S neutral (1, or a half for the 2x ones) where the picture is clear.
static u8 mask_u8(f32 x) { return (u8)lrintf((x < 0.0F ? 0.0F : x > 1.0F ? 1.0F : x) * 255.0F); }
static void mask_stage(RmStage *st, u8 a, u8 b, u8 c, u8 d, u8 aa, u8 ab, u8 ac, u8 ad)
{
    st->map = 0;
    st->cin[0] = a, st->cin[1] = b, st->cin[2] = c, st->cin[3] = d;
    st->ain[0] = aa, st->ain[1] = ab, st->ain[2] = ac, st->ain[3] = ad;
    st->cclamp = st->aclamp = 1;
}
static const struct { f32 shade, sheen, opacity; } kAlpha[SUIT_FINISHES] = {
    [SUIT_FIN_PRINT] = { -1.0F, 1.0F, 1.0F },   // (shade -1: the caller's, $SM_SHIRT_DECAL_SHADE or 0.45)
    [SUIT_FIN_LIT] = { 1.0F, 0.6F, 1.0F },
    [SUIT_FIN_GRADED] = { 0.75F, 0.6F, 0.95F },
    [SUIT_FIN_SPLIT] = { 0.75F, 0.5F, 0.95F },
    [SUIT_FIN_FADED] = { 0.85F, 0.2F, 0.9F },
    [SUIT_FIN_SCREEN] = { 0.8F, 0.4F, 0.95F },
    [SUIT_FIN_FABRIC] = { 0.85F, 0.2F, 0.92F },
};
static const f32 kStrength[SUIT_FINISHES] = { [SUIT_FIN_MULTIPLY] = 0.9F, [SUIT_FIN_SOFT] = 1.0F, [SUIT_FIN_OVERLAY] = 1.0F, [SUIT_FIN_CLOTH] = 0.9F };
// (the opacity / strength goes into the picture's alpha, suit_finish_picture: a stage constant's alpha there read far weaker than its value)
static void mask_finish_draw(RmDraw *d, s32 fin, f32 shade, const f32 cloth[3])
{
    RmStage *st = d->stage;
    // stage 0: the texel; its alpha x the weight (RAS0's alpha: the vertex colour's)
    mask_stage(&st[0], RM_IN_ZERO, RM_IN_TEXC, RM_IN_RAS0C, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXA, RM_IN_RAS0A, RM_IN_ZERO);
    if (fin < SUIT_FIN_MULTIPLY) {
        const f32 sh = kAlpha[fin].shade < 0.0F ? (shade < 0.0F ? 0.0F : shade > 1.0F ? 1.0F : shade) : kAlpha[fin].shade;
        d->nstages = 3;
        // 1: the flat picture and the lit one mixed by the shading's share
        mask_stage(&st[1], RM_IN_TEXC, RM_IN_STAGEC + 0, RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_STAGEA + 0);
        st[1].k[0] = st[1].k[1] = st[1].k[2] = mask_u8(sh), st[1].k[3] = 255;
        // 2: a faint sheen (the print's gloss: the body's shape in the highlight)
        mask_stage(&st[2], RM_IN_ZERO, RM_IN_RAS1C, RM_IN_KC, RM_IN_STAGEC + 1, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_STAGEA + 1);
        st[2].map = -1;
        st[2].k[0] = st[2].k[1] = st[2].k[2] = mask_u8(sh * 60.0F / 255.0F * kAlpha[fin].sheen), st[2].k[3] = 255;
        return;
    }
    // the blending finishes: no light of their own (the body's colour under them is lit already)
    d->chan = RM_CHAN_VTX;
    d->shininess = 0.0F;
    d->nstages = 3;
    // 1: the colour as the finish wants it before the neutral mix (the alpha: the strength's, in the picture)
    mask_stage(&st[1], RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_STAGEC + 0, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_STAGEA + 0);
    // 2: the neutral where the picture is clear, the finish's colour where it isn't
    mask_stage(&st[2], RM_IN_ONE, RM_IN_STAGEC + 1, RM_IN_STAGEA + 1, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_STAGEA + 1);
    d->blend_src = RM_BF_ZERO, d->blend_dst = RM_BF_SRC_COLOR;   // (D x S)
    switch (fin) {
    case SUIT_FIN_MULTIPLY:   // S = the picture
        break;
    case SUIT_FIN_OVERLAY:    // 2 D x S, S = the picture, a half neutral
        st[2].cin[0] = RM_IN_HALF;
        d->blend_src = RM_BF_DST_COLOR, d->blend_dst = RM_BF_SRC_COLOR;
        break;
    case SUIT_FIN_SOFT:       // soft light D + (2P - 1)(D - D^2), D^2 taken about the mean M: 2 D x S, S = M / 2 + P (1 - M)
        mask_stage(&st[1], RM_IN_ZERO, RM_IN_TEXC, RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_STAGEA + 0);
        for (int k = 0; k < 3; k++) st[1].k[k] = mask_u8(1.0F - cloth[k]);
        mask_stage(&st[2], RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_STAGEC + 1, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_STAGEA + 1);
        for (int k = 0; k < 3; k++) st[2].k[k] = mask_u8(0.5F * cloth[k]);
        mask_stage(&st[3], RM_IN_HALF, RM_IN_STAGEC + 2, RM_IN_STAGEA + 2, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_STAGEA + 2);
        d->nstages = 4;
        d->blend_src = RM_BF_DST_COLOR, d->blend_dst = RM_BF_SRC_COLOR;
        break;
    case SUIT_FIN_CLOTH: {    // D x P / M: the picture where the clothes are their mean colour, darker in their shade and texture: 2 D x S,
                              //   S = P / 2M (x4 scale; the program's result is clamped to 1, so up to twice the cloth's level; M at least a
                              //   quarter, so a dark cloth tints the picture instead of amplifying its noise)
        mask_stage(&st[1], RM_IN_ZERO, RM_IN_TEXC, RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_STAGEA + 0);
        for (int k = 0; k < 3; k++) st[1].k[k] = mask_u8(0.125F / (cloth[k] > 0.25F ? cloth[k] : 0.25F));
        st[1].cscale = RM_SCALE_4;
        st[2].cin[0] = RM_IN_HALF;
        d->blend_src = RM_BF_DST_COLOR, d->blend_dst = RM_BF_SRC_COLOR;
        break;
    }
    default: break;
    }
}

bool suit_mask_build(const SuitShellIn *in, const SuitDecalFrame *box, const u8 *rgba, s32 w, s32 h, f32 shade, RmModel *out, SuitMaskInfo *mi)
{
    memset(mi, 0, sizeof *mi);
    rm_init(out);
    const RmModel *rm = in->rm;
    const f32 H = in->height > 1e-6F ? in->height : 1.0F;
    if (box && (!box->on || box->cyl || box->w < 1e-6F || box->h < 1e-6F)) return false;
    mi->whole = !box;
    // the triangles: every part's (a body the motions swap in too), each of its corners in the mask
    u32 cap = 0;
    for (u32 d = 0; d < rm->nd; d++) cap += rm->d[d].count / 3;
    u32 *tri = malloc(sizeof(u32) * (cap ? cap : 1));   // the first vertex of each triangle kept
    u32 *tpart = malloc(sizeof(u32) * (cap ? cap : 1));
    u32 nt = 0;
    for (u32 pi = 0; pi < in->nparts; pi++) {
        if (in->parts[pi] >= rm->np) continue;
        const RmPart *pt = &rm->p[in->parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const u32 dn = pt->first_draw + di;
            if (in->draw_hidden && in->draw_hidden[dn]) continue;
            const RmDraw *d = &rm->d[dn];
            if (d->flags & (RM_BILLBOARD | RM_POINT)) continue;
            for (u32 i = 0; i + 2 < d->count; i += 3) {
                bool bad = false, any = false;
                for (u32 k = 0; k < 3; k++) {
                    const RmVertex *vx = &rm->v[d->first + i + k];
                    if (vx->bone >= in->npal) bad = true;
                    else any |= mask_weight(in, box, d->first + i + k, m43_apply(&in->pal[vx->bone], vf(vx->pos))) > 0.0F;
                }
                if (any && !bad) tri[nt] = d->first + i, tpart[nt] = in->parts[pi], nt++;
            }
        }
    }
    if (getenv("SUIT_DEBUG")) {   // (what the shown parts' corners are: region x class)
        u32 hist[SUIT_REGIONS][SUIT_CLASSES] = { { 0 } };
        for (u32 pi = 0; pi < in->nparts; pi++) {
            if (in->parts[pi] >= rm->np || (in->part_shown && !in->part_shown[in->parts[pi]])) continue;
            const RmPart *pt = &rm->p[in->parts[pi]];
            for (u32 di = 0; di < pt->ndraws; di++) {
                const RmDraw *d = &rm->d[pt->first_draw + di];
                for (u32 i = 0; i < d->count; i++) {
                    const u8 r = in->vregion[d->first + i], c = in->vclass[d->first + i];
                    if (r < SUIT_REGIONS && c < SUIT_CLASSES) hist[r][c]++;
                }
            }
        }
        for (int r = 0; r < SUIT_REGIONS; r++)
            for (int c = 0; c < SUIT_CLASSES; c++)
                if (hist[r][c]) fprintf(stderr, "suitdbg mask: region %d class %s: %u corners\n", r, kSuitClassName[c], hist[r][c]);
    }
    if (!nt) {
        free(tri), free(tpart);
        return false;
    }
    // smooth normals: the face normals at the reference pose summed over welded corners, then into each vertex's bone space
    PHash ph;
    ph.cap = 1;
    while (ph.cap < nt * 6) ph.cap <<= 1;
    ph.key = malloc(sizeof(s32) * 3 * ph.cap), ph.val = malloc(sizeof(u32) * ph.cap);
    memset(ph.val, 0xFF, sizeof(u32) * ph.cap);
    const f32 q = 1.0F / (H * 4e-4F);
    u32 *cp = malloc(sizeof(u32) * nt * 3);
    V3 *X = malloc(sizeof(V3) * nt * 3), *N = calloc((size_t)nt * 3, sizeof(V3));
    u32 np = 0;
    for (u32 t = 0; t < nt; t++) {
        V3 c[3];
        for (u32 k = 0; k < 3; k++) {
            const RmVertex *vx = &rm->v[tri[t] + k];
            c[k] = m43_apply(&in->pal[vx->bone], vf(vx->pos));
            s32 key[3] = { (s32)lrintf(c[k].x * q), (s32)lrintf(c[k].y * q), (s32)lrintf(c[k].z * q) };
            bool made;
            const u32 p = ph_get(&ph, key, np, &made);
            if (made) X[np++] = c[k];
            cp[t * 3 + k] = p;
        }
        const V3 fn = vcross(vsub(c[1], c[0]), vsub(c[2], c[0]));   // (area-weighted)
        for (u32 k = 0; k < 3; k++) N[cp[t * 3 + k]] = vadd(N[cp[t * 3 + k]], fn);
    }
    free(ph.key), free(ph.val);
    // the model: one part per part of the input (drawn with the body's parts and palette), one draw each, the picture projected
    u8 *img = malloc((size_t)w * (size_t)h * 4);
    memcpy(img, rgba, (size_t)w * (size_t)h * 4);
    const s32 tex = rm_add_texture(out, rm_hash(0x7EEDu, rgba, (size_t)w * (size_t)h * 4), (u16)w, (u16)h, img);
    for (u32 p = 0; p < rm->np; p++) {
        const u32 part = rm_part_begin(out);
        u32 n = 0;
        for (u32 t = 0; t < nt; t++) n += tpart[t] == p;
        if (n) {
            RmDraw *d = rm_push_draw(out);
            draw_defaults(d);
            // the picture over the body's own colour: blended (its edge soft), no depth written, pulled toward the viewer (no fighting the body)
            d->flags = RM_STAGED | RM_ZTEST | RM_BLEND | RM_DECAL;
            if (getenv("SUIT_DECAL_XRAY")) d->flags &= ~(u32)RM_ZTEST;   // (debugging: the whole mask, through the body)
            d->layer = 1;
            d->chan = RM_CHAN_LIT_VTX;   // (the vertex colour white, its alpha the corner's weight)
            d->shininess = 10.0F;
            d->tex[0] = tex;
            d->texgen[0] = RM_TG_PROJ;   // (MeshView.tex_proj: suitdraw sets the picture's billboard each frame)
            // (past its edges: nothing, the clamp sampling the picture's clear ring, so the body's own colour shows; the old look mirrored it)
            d->wrap[0][0] = d->wrap[0][1] = in->mask_mirror ? RM_WRAP_MIRROR : RM_WRAP_CLAMP;
            mask_finish_draw(d, in->finish, shade, in->cloth);
            d->first = out->nv, d->count = n * 3;
            RmVertex *o = rm_push_verts(out, n * 3);
            for (u32 t = 0; t < nt; t++) {
                if (tpart[t] != p) continue;
                for (u32 k = 0; k < 3; k++, o++) {
                    *o = rm->v[tri[t] + k];
                    const Mat43 *m = &in->pal[o->bone];
                    const V3 nw = vnorm(N[cp[t * 3 + k]], sv3(0, 0, 1));
                    V3 nb = sv3(vdot(vf(m->m[0]), nw), vdot(vf(m->m[1]), nw), vdot(vf(m->m[2]), nw));
                    nb = vnorm(nb, sv3(0, 0, 1));
                    o->nrm[0] = (s8)lrintf(nb.x * 127.0F), o->nrm[1] = (s8)lrintf(nb.y * 127.0F), o->nrm[2] = (s8)lrintf(nb.z * 127.0F), o->nrm[3] = 0;
                    o->color[0] = o->color[1] = o->color[2] = 255;
                    const f32 wt = mask_weight(in, box, tri[t] + k, m43_apply(m, vf(o->pos)));
                    o->color[3] = (u8)lrintf(wt * 255.0F);
                }
            }
        }
        rm_part_end(out, part);
    }
    mi->ntris = nt;
    free(cp), free(X), free(N), free(tri), free(tpart);
    return true;
}

// --- the decal tee's finishes (suit.h SUIT_FIN_*) ------------------------------------------------------------------------------------
const char *const kSuitFinishName[SUIT_FINISHES] = { "print", "lit", "graded", "splittone", "faded", "screenprint", "fabric", "multiply",
                                                      "softlight", "overlay", "cloth" };

s32 suit_finish_parse(const char *name)
{
    for (s32 i = 0; name && i < SUIT_FINISHES; i++)
        if (!strcmp(name, kSuitFinishName[i])) return i;
    return -1;
}

static f32 fin_luma(const f32 c[3]) { return 0.2126F * c[0] + 0.7152F * c[1] + 0.0722F * c[2]; }
static f32 fin_clamp(f32 x) { return x < 0.0F ? 0.0F : x > 1.0F ? 1.0F : x; }
static f32 fin_hash(s32 x, s32 y)   // (a lattice's value noise, 0..1)
{
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (f32)((h ^ (h >> 16)) & 0xFFFFu) / 65535.0F;
}
static f32 fin_noise(f32 x, f32 y)   // smooth value noise, 0..1
{
    const s32 ix = (s32)floorf(x), iy = (s32)floorf(y);
    f32 fx = x - (f32)ix, fy = y - (f32)iy;
    fx = fx * fx * (3.0F - 2.0F * fx), fy = fy * fy * (3.0F - 2.0F * fy);
    const f32 a = fin_hash(ix, iy), b = fin_hash(ix + 1, iy), c = fin_hash(ix, iy + 1), e = fin_hash(ix + 1, iy + 1);
    return (a + (b - a) * fx) * (1.0F - fy) + (c + (e - c) * fx) * fy;
}

// The alpha blurred (a box filter, twice each way, running sums: the feathered matte), radius r texels; outside the picture is clear.
static void fin_blur_alpha(u8 *rgba, s32 w, s32 h, s32 r)
{
    if (r < 1) return;
    const s32 n = w > h ? w : h;
    u8 *line = malloc((size_t)n), *out = malloc((size_t)n);
    for (int pass = 0; pass < 4; pass++) {
        const bool horiz = (pass & 1) == 0;
        const s32 len = horiz ? w : h, lines = horiz ? h : w;
        for (s32 l = 0; l < lines; l++) {
            for (s32 i = 0; i < len; i++) line[i] = rgba[((size_t)(horiz ? l : i) * w + (horiz ? i : l)) * 4 + 3];
            u32 acc = 0;
            for (s32 i = 0; i <= r && i < len; i++) acc += line[i];
            for (s32 i = 0; i < len; i++) {
                out[i] = (u8)(acc / (u32)(2 * r + 1));
                if (i + r + 1 < len) acc += line[i + r + 1];
                if (i - r >= 0) acc -= line[i - r];
            }
            for (s32 i = 0; i < len; i++) rgba[((size_t)(horiz ? l : i) * w + (horiz ? i : l)) * 4 + 3] = out[i];
        }
    }
    free(line), free(out);
}

void suit_finish_picture(u8 *rgba, s32 w, s32 h, s32 fin, const f32 cloth[3])
{
    if (!rgba || w < 1 || h < 1) return;
    const f32 cl = fin_luma(cloth), cy = cl > 0.02F ? cl : 0.02F;
    f32 tint[3];   // the clothes' hue at unit luma (bounded: a saturated cloth tints, it doesn't paint)
    for (int k = 0; k < 3; k++) {
        const f32 t = cloth[k] / cy;
        tint[k] = t < 0.25F ? 0.25F : t > 1.75F ? 1.75F : t;
    }
    const f32 sz = (f32)(w > h ? w : h);
    const f32 dot = sz / 120.0F > 3.0F ? sz / 120.0F : 3.0F;   // the halftone's and the weave's period, texels
    for (s32 y = 0; y < h; y++)
        for (s32 x = 0; x < w; x++) {
            u8 *px = rgba + ((size_t)y * w + x) * 4;
            f32 c[3] = { (f32)px[0] / 255.0F, (f32)px[1] / 255.0F, (f32)px[2] / 255.0F }, a = (f32)px[3] / 255.0F;
            const f32 Y = fin_luma(c);
            switch (fin) {
            case SUIT_FIN_GRADED: {   // the cloth's tint (30%), saturation 0.75, the black point lifted toward the cloth's dark, the white point eased
                const f32 bk = 0.05F + 0.20F * cl, wt = 0.90F + 0.08F * cl;
                for (int k = 0; k < 3; k++) {
                    f32 v = Y + (c[k] - Y) * 0.75F;
                    v *= 1.0F + (tint[k] - 1.0F) * 0.30F;
                    c[k] = bk * tint[k] * 0.8F + v * (wt - bk);
                }
                break;
            }
            case SUIT_FIN_SPLIT: {   // a duotone from the cloth's dark to a pale tint of it, 30% of the picture's own colour kept
                const f32 t = Y * Y * (3.0F - 2.0F * Y);
                for (int k = 0; k < 3; k++) {
                    const f32 lo = cloth[k] * 0.25F, hi = 0.45F + 0.55F * fin_clamp(cloth[k] / (cl > 0.3F ? cl : 0.3F) * 0.75F);
                    c[k] = (lo + (hi - lo) * t) * 0.60F + c[k] * 0.40F;
                }
                break;
            }
            case SUIT_FIN_FADED: {   // contrast 0.7, saturation 0.5, lifted black, 20% the cloth's tint; ink worn off in specks and patches
                for (int k = 0; k < 3; k++) {
                    f32 v = Y + (c[k] - Y) * 0.5F;
                    v = 0.5F + (v - 0.5F) * 0.7F + 0.06F;
                    c[k] = v * (1.0F + (tint[k] - 1.0F) * 0.2F);
                }
                const f32 n = fin_noise((f32)x / (dot * 4.0F), (f32)y / (dot * 4.0F)) * 0.6F + fin_noise((f32)x / dot, (f32)y / dot) * 0.4F;
                a *= n < 0.24F ? 0.45F : n < 0.32F ? 0.45F + (n - 0.24F) / 0.08F * 0.55F : 1.0F;
                a *= 0.92F + 0.08F * fin_hash(x, y);
                break;
            }
            case SUIT_FIN_SCREEN: {   // contrast 1.15, four inks a channel, the steps dithered by a clustered dot (a halftone)
                const f32 px2 = (f32)x / dot, py2 = (f32)y / dot;
                const f32 fx = px2 - floorf(px2) - 0.5F, fy = py2 - floorf(py2) - 0.5F;
                const f32 th = fin_clamp(sqrtf(fx * fx + fy * fy) * 1.414F);   // (0 at the dot's centre, 1 at its corners)
                for (int k = 0; k < 3; k++) {
                    const f32 v = fin_clamp(0.5F + (c[k] - 0.5F) * 1.15F) * 3.0F;
                    const f32 lo = floorf(v), fr = v - lo;
                    c[k] = (lo + (fr > th ? 1.0F : 0.0F)) / 3.0F;
                }
                a *= 0.94F + 0.06F * fin_hash(x / 2, y / 2);
                break;
            }
            case SUIT_FIN_FABRIC: {   // a plain weave: over-under threads shading the print +-9%, the threads' gaps a little thinner
                const f32 u = (f32)x / dot, v = (f32)y / dot;
                const s32 iu = (s32)floorf(u), iv = (s32)floorf(v);
                const bool warp = ((iu + iv) & 1) != 0;
                const f32 f = warp ? u - (f32)iu : v - (f32)iv;   // (across the thread on top)
                const f32 thread = sinf(f * 3.14159265F);
                for (int k = 0; k < 3; k++) c[k] *= 0.91F + 0.18F * thread;
                a *= 0.90F + 0.10F * thread;
                break;
            }
            case SUIT_FIN_MULTIPLY:   // lifted (gamma 0.75) so it darkens the cloth less
                for (int k = 0; k < 3; k++) c[k] = powf(c[k], 0.75F);
                break;
            case SUIT_FIN_SOFT:       // the contrast raised (x1.5 about the middle): a soft light is a gentle blend
            case SUIT_FIN_OVERLAY:    // (x1.3)
                for (int k = 0; k < 3; k++) c[k] = 0.5F + (c[k] - 0.5F) * (fin == SUIT_FIN_SOFT ? 1.5F : 1.3F);
                break;
            default: break;
            }
            a *= fin < SUIT_FIN_MULTIPLY ? kAlpha[fin].opacity : kStrength[fin];
            for (int k = 0; k < 3; k++) px[k] = (u8)lrintf(fin_clamp(c[k]) * 255.0F);
            px[3] = (u8)lrintf(fin_clamp(a) * 255.0F);
        }
    if (fin == SUIT_FIN_FABRIC) fin_blur_alpha(rgba, w, h, (s32)(sz * 0.012F));   // (the feathered matte)
}

bool suit_cloth_colour(const SuitShellIn *in, const SuitDecalFrame *box, f32 out[3])
{
    const RmModel *rm = in->rm;
    f64 acc[3] = { 0, 0, 0 }, wsum = 0;
    for (u32 pi = 0; pi < in->nparts; pi++) {
        if (in->parts[pi] >= rm->np || (in->part_shown && !in->part_shown[in->parts[pi]])) continue;
        const RmPart *pt = &rm->p[in->parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const u32 dn = pt->first_draw + di;
            if (in->draw_hidden && in->draw_hidden[dn]) continue;
            const RmDraw *d = &rm->d[dn];
            if (d->flags & (RM_BILLBOARD | RM_POINT)) continue;
            for (u32 i = 0; i + 2 < d->count; i += 3) {
                V3 c[3];
                f32 wt = 0.0F;
                bool bad = false;
                for (u32 k = 0; k < 3; k++) {
                    const RmVertex *vx = &rm->v[d->first + i + k];
                    if (vx->bone >= in->npal) {
                        bad = true;
                        break;
                    }
                    c[k] = m43_apply(&in->pal[vx->bone], vf(vx->pos));
                    wt += mask_weight(in, box, d->first + i + k, c[k]);
                }
                if (bad || wt <= 0.0F) continue;
                const V3 cr = vcross(vsub(c[1], c[0]), vsub(c[2], c[0]));
                const f32 area = 0.5F * sqrtf(vdot(cr, cr)) * wt / 3.0F;
                if (area <= 0.0F) continue;
                // the three corners and the middle (its UVs and colour the corners' mean)
                RmVertex mid = rm->v[d->first + i];
                for (int q = 0; q < 2; q++) mid.uv0[q] = 0, mid.uv1[q] = 0, mid.uv2[q] = 0, mid.uv3[q] = 0;
                f32 col[4] = { 0, 0, 0, 0 };
                for (u32 k = 0; k < 3; k++) {
                    const RmVertex *vx = &rm->v[d->first + i + k];
                    for (int q = 0; q < 2; q++)
                        mid.uv0[q] += vx->uv0[q] / 3.0F, mid.uv1[q] += vx->uv1[q] / 3.0F, mid.uv2[q] += vx->uv2[q] / 3.0F, mid.uv3[q] += vx->uv3[q] / 3.0F;
                    for (int q = 0; q < 4; q++) col[q] += (f32)vx->color[q] / 3.0F;
                }
                for (int q = 0; q < 4; q++) mid.color[q] = (u8)lrintf(col[q]);
                f32 s[4], sum[3] = { 0, 0, 0 };
                for (u32 k = 0; k < 4; k++) {
                    rm_soft_albedo(rm, dn, k < 3 ? &rm->v[d->first + i + k] : &mid, s);
                    for (int q = 0; q < 3; q++) sum[q] += (k < 3 ? 1.0F : 3.0F) * s[q] / 6.0F;
                }
                for (int q = 0; q < 3; q++) acc[q] += (f64)(fin_clamp(sum[q]) * area);
                wsum += (f64)area;
            }
        }
    }
    if (wsum <= 0.0) {
        out[0] = out[1] = out[2] = 0.5F;
        return false;
    }
    for (int q = 0; q < 3; q++) out[q] = (f32)(acc[q] / wsum);
    return true;
}
