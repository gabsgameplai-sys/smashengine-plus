// brawl_skel.c — see brawl_skel.h.

#include "brawl_skel.h"
#include "brawl_tread.h"
#include "brawl_article.h"
#include "brawl_swallow.h"
#include "sm_player.h"

#include <string.h>
#include <stdlib.h>

#include "brawl_damage.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_status.h"
#include "sm_wide.h"

void brawl_mtx_srt(Mat43 *m, Vec3 s, const f32 r[3], Vec3 t)
{
    // ref: ogws src/nw4r/math/math_types.cpp:MTX34RotXYZFIdx (NW4R's _ij = row i, column j; here
    // m[j][i]), then the scale on the columns and the translation
    f32 sx, cx, sy, cy, sz, cz;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(r[0]), &sx, &cx);
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(r[1]), &sy, &cy);
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(r[2]), &sz, &cz);
    f32 cx_sz = cx * sz, sx_cz = sx * cz, sx_sz = sx * sz, cx_cz = cx * cz;
    f32(*a)[3] = m->m;
    a[0][0] = cz * cy;
    a[0][1] = sz * cy;
    a[0][2] = -sy;
    a[1][0] = sx_cz * sy - cx_sz;
    a[1][1] = sx_sz * sy + cx_cz;
    a[1][2] = cy * sx;
    a[2][0] = cx_cz * sy + sx_sz;
    a[2][1] = cx_sz * sy - sx_cz;
    a[2][2] = cy * cx;
    for (int j = 0; j < 3; j++) {
        a[0][j] *= s.x;
        a[1][j] *= s.y;
        a[2][j] *= s.z;
    }
    a[3][0] = t.x;
    a[3][1] = t.y;
    a[3][2] = t.z;
}

// Segment scale compensate (ResNodeData flag 0x20) is part of how the model is drawn, not of the hurtboxes' matrices: the probe's hurtboxes of Sonic's
// tilts follow the plain product (claim brawl.skel.scale-compensate), so only a pose asked for drawing (brawl_skel_pose_draw) compensates.
static _Thread_local bool t_ssc;
static _Thread_local bool t_own;   // brawl_skel_pose_own: not the pose of a throw that let it go this frame
// The hand's item-holding animation (ItemHandGrip, ...: subactions 6..9, laid over the pose's hand and finger joints while an item is held; claim brawl.item.hand-pose)
static _Thread_local const Clip *t_hand;
static _Thread_local s16 t_hand_root = -1;   // the hand node (the parent of RHaveN): only its subtree takes the hand clip


u32 brawl_skel_pose_clip(const Skeleton *sk, const Clip *cl, f32 frame, s16 transn, bool keep_transn_rest,
                         const Mat43 *root, Mat43 *out)
{
    return brawl_skel_pose_clip2(sk, cl, frame, transn, keep_transn_rest, -1, root, out);
}

// ... and `hold`'s translation too (the Dive's cling holds HipN as well as TransN at rest)
static u32 pose_core(const Skeleton *sk, const Clip *cl, f32 frame, s16 transn, bool keep_transn_rest, s16 hold, const BrawlNodeSet *set, u32 nset,
                     const Mat43 *root, Mat43 *out);

u32 brawl_skel_pose_clip2(const Skeleton *sk, const Clip *cl, f32 frame, s16 transn, bool keep_transn_rest, s16 hold,
                          const Mat43 *root, Mat43 *out)
{
    return pose_core(sk, cl, frame, transn, keep_transn_rest, hold, NULL, 0, root, out);
}

u32 brawl_skel_pose_clip_set(const Skeleton *sk, const Clip *cl, f32 frame, s16 transn, bool keep_transn_rest, const BrawlNodeSet *set, u32 nset,
                             const Mat43 *root, Mat43 *out)
{
    return pose_core(sk, cl, frame, transn, keep_transn_rest, -1, set, nset, root, out);
}

static u32 pose_core(const Skeleton *sk, const Clip *cl, f32 frame, s16 transn, bool keep_transn_rest, s16 hold, const BrawlNodeSet *set, u32 nset,
                     const Mat43 *root, Mat43 *out)
{
    BonePose b[SM_MAX_BONES];
    u8 done[SM_MAX_BONES];
    u16 n = sk->njoints < SM_MAX_BONES ? sk->njoints : SM_MAX_BONES;
    anim_pose_rest(sk, b);
    if (cl) anim_pose_apply(cl, frame, b, n);
    // the code's own node values over the motion's (Model.setNodeRotate and the like: a node the program turns or stretches)
    for (u32 k = 0; k < nset; k++) {
        if (set[k].node < 0 || set[k].node >= n) continue;
        BonePose *q = &b[set[k].node];
        if (set[k].what == BRAWL_NODESET_ROT && !(q->flags & SM_BONE_QUAT)) q->r[0] = set[k].v[0], q->r[1] = set[k].v[1], q->r[2] = set[k].v[2];
        else if (set[k].what == BRAWL_NODESET_TMUL) q->t.x *= set[k].v[0], q->t.y *= set[k].v[0], q->t.z *= set[k].v[0];
    }
    if (t_hand) {
        // (the hand's ItemHandHave clip is a partial animation of the hand: the bones under the hand node, the parent of RHaveN, take its pose and the arm keeps
        // the motion's. Peach's swing needs it, her pose with the whole clip laid over is the same; Fox's blade axis matches the motion's own hand without it, so it is
        // laid over for Peach only: divergence brawl.item.swing-hold. Claim brawl.item.hand-pose)
        BonePose keep = transn >= 0 && transn < n ? b[transn] : b[0], hb[SM_MAX_BONES];
        anim_pose_rest(sk, hb);
        anim_pose_apply(t_hand, 0.0F, hb, n);
        for (u16 i = 0; i < n; i++) {
            s16 a2 = (s16)i;
            while (a2 >= 0 && a2 != t_hand_root) a2 = sk->parent[a2];
            if (a2 == t_hand_root || t_hand_root < 0) b[i] = hb[i];
        }
        if (t_hand_root < 0 && transn >= 0 && transn < n) b[transn] = keep;   // (no hand node found: the whole clip but TransN)
    }
    if (keep_transn_rest && transn >= 0 && transn < n) b[transn].t = sk->rest_translate[transn];
    if (hold >= 0 && hold < n) b[hold].t = sk->rest_translate[hold];
    memset(done, 0, n);
    // parents first (MDL0 node ids usually list them first; a pass per level otherwise)
    for (u32 left = n, pass = 0; left && pass < n; pass++) {
        for (u16 i = 0; i < n; i++) {
            if (done[i]) continue;
            s16 p = sk->parent[i];
            if (p >= 0 && p < n && !done[p]) continue;
            Mat43 local;
            brawl_mtx_srt(&local, b[i].s, b[i].r, b[i].t);
            // (a parent scaled unevenly is not compensated: Mr. Game & Watch's crouch squashes YRotN to (1, 0.5, 1.35) and the game draws his whole body
            // flattened and widened under it; claim brawl.gnw.crouch-squash). An article's node placed as nw4r does (BRAWL_NODE_SSC_TSCALE) is compensated either
            // way: Lucas's Rope Snake stretches its joints along x alone (claim brawl.art.ssc-flag)
            bool uneven = !(sk->flags && (sk->flags[i] & BRAWL_NODE_SSC_TSCALE)) && p >= 0 && p < n && (sm_absf(b[p].s.x - b[p].s.y) > 1e-4F || sm_absf(b[p].s.y - b[p].s.z) > 1e-4F);
            // (nor a parent the animation shrinks to hide it: Squirtle's Withdraw scales HeadN, the shoulders, legs and tail to 0.01 and the game shows the shell alone, so the
            // knees, feet and the rest below them go with their parent; claim brawl.skel.hide-by-scale)
            if (p >= 0 && p < n && b[p].s.x < 0.05F && b[p].s.y < 0.05F && b[p].s.z < 0.05F) uneven = true;
            // (a fighter's skeleton carries the MDL0 node's own flags, where segment scale compensation is 0x20 (FLAG_SSC_APPLY; 0x10 is "scale uniform", which
            // nearly every node has): Sonic's limbs have it, Wario's HeadN has not, so his Chomp's NeckN scale of 1.4 grows his head, as the game's frames show
            // (claim brawl.skel.ssc-flag). An article's skeleton is built with the flag already moved to 0x10 (brawl_article.c)
            const u32 sscbit = sk->flags && (sk->flags[i] & BRAWL_NODE_DRAWONLY) ? 0x20u : 0x10u;
            // (with the real flag (0x20) an uneven parent is compensated too, axis by axis: Mr. Game & Watch's HipN under the squashed YRotN has no 0x20,
            // which is why his body flattens, while Sonic's side smash scales RShoulderJ / RArmJ unevenly (1.25, 1.74, 1.78 at frame 5) and the game's
            // fist is RHandN's own 2.4 only; compounded through the arm it was drawn about ten times his hand's size. claim brawl.skel.ssc-uneven)
            if (sscbit == 0x20u && p >= 0 && p < n && b[p].s.x >= 0.05F) uneven = false;
            if (p >= 0 && p < n && !uneven && sk->flags && (sk->flags[i] & sscbit) && (t_ssc || !(sk->flags[i] & BRAWL_NODE_DRAWONLY))) {
                // ref: nw4r::g3d::ScnMdlSimple / ResMdl segment scale compensation (bone flag 0x10, SegmentScaleCompApply): the child is placed on its parent's matrix with
                // the parent's own local scale taken out, so a chain whose bones the animation shrinks keeps its length. claims brawl.zss.whip-ssc, brawl.skel.scale-compensate
                // (a fighter's own skeleton carries BRAWL_NODE_DRAWONLY: only a pose asked for drawing compensates, the hurtboxes follow the plain product)
                Mat43 pc = out[p];
                const f32 ps[3] = { b[p].s.x, b[p].s.y, b[p].s.z };
                for (int k = 0; k < 3; k++)
                    if (ps[k] > 1e-6F || ps[k] < -1e-6F)
                        for (int c = 0; c < 3; c++) pc.m[k][c] /= ps[k];
                if (sk->flags[i] & BRAWL_NODE_SSC_TSCALE)   // ref: nw4r g3d_maya.cpp CalcWorldMtx_Maya_SSC_Apply (pW->_03 *= pS1->x ...): claim brawl.art.ssc-flag
                    for (int k = 0; k < 3; k++) local.m[3][k] *= ps[k];
                mat43_mul(&out[i], &pc, &local);
            } else if (p >= 0 && p < n) mat43_mul(&out[i], &out[p], &local);
            else if (root) mat43_mul(&out[i], root, &local);
            else out[i] = local;
            done[i] = 1;
            left--;
        }
    }
    return n;
}

// ref: the model's root placement, checked against the probe's hurtbox capsule ends (the game's
// clCapsule holds the bone matrix: Fox's HipN at x -60.7334 = -60 + 1.08 * its model-space z, i.e. a
// rotation of +90 degrees about y facing right, -90 facing left, then the model scale)
void brawl_skel_root(const World *w, const Entity *e, Mat43 *out)
{
    const BrawlChar *c = brawl_char(w, e);
    f32 s = c->model_scale, lr = (f32)e->posture.facing;
    if (brawl_cext(e)->post_scale != 0.0F) s *= brawl_cext(e)->post_scale;   // (Yoshi_Egg: Posture.setScale)
    // Turn and Turn_Dash play their animations (which turn the body round) on the model placed the old
    // way (the probe's hurtboxes on those frames: misc_tech_perfect_pivot's whole Turn_Dash out of a Dash;
    // the next status's first frame, and a ledge catch's, are the new facing's)
    const BrawlExt *x = brawl_cext(e);
    // (Dedede's turn with a swallowed fighter in his mouth, SpecialNEatTurn (293, 294), plays as Turn does: the facing changed at once, the animation turns the body)
    if (x->status == BST_TURN || x->status == BST_TURN_DASH || (c->base.kind == 0x20 && (x->status == 293 || x->status == 294))) lr = -lr;
    else if (x->rot_lr_on) lr = (f32)x->rot_lr;   // a script's lr change the model hasn't followed (brawl_psa.c 05 xx)
    // The Ice Climbers' Nana thrown by Belay (SpecialHiPartner 0x11A): her model is held by the link (setModelConstraintPosOrt, position AND orientation of Popo's
    // node), so it faces the way his does, not her own lr (the probe's sp_popo_hi_cliff, ticks 272-279: Popo faces left, Nana's lr is right, her hurtboxes are those of her
    // model turned left). claim brawl.popo.belay.constraint-ort
    if (x->status == 0x11A && c->base.kind == 0x10)   /* Nana */ {
        const Entity *lead = player_active_c(w, e->fighter.port);
        if (lead && lead != e && lead->kind == SM_KIND_FIGHTER) lr = (f32)lead->posture.facing;
    }
    // Swallowed_Thrown_Star: the model is held on the star's node (Link.setModelConstraintPosOrt), with no turn about y, at its place now
    // (claims brawl.kirby.star-pose, brawl.dedede.swallow-star); Kirby's victim names the star in sw_star, King Dedede's in RA-Basic 2
    const Entity *star = NULL;
    if (x->status == 0xD3) {
        s32 si = x->sw_kb ? (s32)x->sw_star - 1 : x->ra_int[2];
        if (si >= 0 && si < w->nentities && w->entities[si].kind == SM_KIND_ARTICLE) star = &w->entities[si];
    }
    f32(*a)[3] = out->m;
    f32 ang = brawl_turn_angle(w, e);
    if (star) {   // (the star's node has no turn about y: the model faces +z in the probe's hurtboxes)
        a[0][0] = s, a[0][1] = 0.0F, a[0][2] = 0.0F;
        a[1][0] = 0.0F, a[1][1] = s, a[1][2] = 0.0F;
        a[2][0] = 0.0F, a[2][1] = 0.0F, a[2][2] = s;
    } else if (ang != 0.0F) {
        // a turn module turn (brawl_turn_update): the old facing's +-90 degrees about y plus the table's
        // angle (the same way round both ways: the probe's hurtboxes, tests/brawl/proj_shine_turn)
        f32 sy, cy;
        brawl_sincos_fidx(BRAWL_DEG_TO_FIDX((f32)x->turn_lr * 90.0F + ang), &sy, &cy);
        a[0][0] = cy * s, a[0][1] = 0.0F, a[0][2] = -sy * s;
        a[1][0] = 0.0F, a[1][1] = s, a[1][2] = 0.0F;
        a[2][0] = sy * s, a[2][1] = 0.0F, a[2][2] = cy * s;
    } else {
        a[0][0] = 0.0F, a[0][1] = 0.0F, a[0][2] = -lr * s;
        a[1][0] = 0.0F, a[1][1] = s, a[1][2] = 0.0F;
        a[2][0] = lr * s, a[2][1] = 0.0F, a[2][2] = 0.0F;
    }
    // Posture.setRot's x (soPostureModuleImpl: the model turned about its own x axis before the facing; Meta Knight's
    // Drill Rush, brawl_ft_metaknight.c)
    if (x->rot_x != 0.0F) {
        f32 sx, cx;
        brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(x->rot_x), &sx, &cx);
        f32 y0 = a[1][0], y1 = a[1][1], y2 = a[1][2], z0 = a[2][0], z1 = a[2][1], z2 = a[2][2];
        a[1][0] = cx * y0 + sx * z0, a[1][1] = cx * y1 + sx * z1, a[1][2] = cx * y2 + sx * z2;
        a[2][0] = cx * z0 - sx * y0, a[2][1] = cx * z1 - sx * y1, a[2][2] = cx * z2 - sx * y2;
    }
    a[3][0] = e->posture.pos.x, a[3][1] = e->posture.pos.y, a[3][2] = e->posture.pos.z;
    // The Ice Climbers' Nana in Belay's start: the link holds her model to Popo's hand (brawl_ft_popo.c; claim brawl.popo.belay.constraint)
    Vec3 held;
    if (x->status == 0x11A && !x->held_skip && brawl_popo_held_place(w, e, &held)) a[3][0] = held.x, a[3][1] = held.y, a[3][2] = held.z;
    // Tread_Jump: the model constraint holds the model on the trodden fighter's node 300 (brawl_tread.c; the probe's hurtboxes, claim brawl.tread.constraint)
    if (x->status == 0x6D && brawl_tread_model_place(w, e, &held)) a[3][0] = held.x, a[3][1] = held.y;
    // Swallowed_Thrown_Star: the model constraint takes the star's orientation (the star's own model has no turn: the probe's hurtboxes extend along the
    // model's x in the world's x, the body facing the camera) and its place after the star has moved (the fighter's own position is the star's of the frame before)
    if (star) {
        a[0][0] = s, a[0][1] = 0.0F, a[0][2] = 0.0F;
        a[2][0] = 0.0F, a[2][1] = 0.0F, a[2][2] = s;
        a[3][0] = star->posture.pos.x, a[3][1] = star->posture.pos.y;
    }
}

u32 brawl_skel_pose_at(const World *w, const Entity *e, s32 sub, f32 frame, const Mat43 *root, Mat43 *out)
{
    const BrawlChar *c = brawl_char(w, e);
    const BrawlSub *s = (sub >= 0 && (u32)sub < c->nsubs) ? &c->subs[sub] : NULL;
    const Clip *cl = s && s->clip ? world_clip(w, s->clip) : NULL;
    // a motion that moves the character: TransN's translation is the movement, not the pose
    // (brawllib_rs high_level_fighter.rs transform_bones; claim brawl.anim.transn-root-motion)
    bool moves = s && (s->flags & 0x04);
    const BrawlExt *x = brawl_cext(e);
    // (a swallowed fighter's motion energy is off: DamageFall's TransN stays in the pose, the probe's hurtboxes 1.2 higher; claim brawl.dedede.swallow-pose)
    if (moves && brawl_swallow_status(x->status) && !((x->en_on >> BRAWL_KE_MOTION) & 1)) moves = false;
    if (x->cling && c->transn >= 0) {
        // The Dive's cling (claim brawl.captain.cling-pose): the model under TransN plays turned round (a half turn about y: the
        // root's x and z rows negated); what hangs from TopN (the teeth) stays as the facing has it. Then the model constraint holds
        // XRotN at pin_to: it and the bones under it are carried by the offset.
        Mat43 turned = *root, alt[SM_MAX_BONES];
        for (int k = 0; k < 3; k++) turned.m[0][k] = -turned.m[0][k], turned.m[2][k] = -turned.m[2][k];
        u32 n = brawl_skel_pose_clip(&c->skel, cl, frame, c->transn, moves, &turned, out);
        brawl_skel_pose_clip(&c->skel, cl, frame, c->transn, moves, root, alt);
        for (u32 i = 0; i < n; i++) {
            s16 a2 = (s16)i;
            while (a2 >= 0 && a2 != c->transn) a2 = c->skel.parent[a2];
            if (a2 != c->transn) out[i] = alt[i];
        }
        if (x->pin_on && c->xrotn >= 0 && (u32)c->xrotn < n) {
            f32 dx = x->pin_to.x - out[c->xrotn].m[3][0], dy = x->pin_to.y - out[c->xrotn].m[3][1];
            for (u32 i = 0; i < n; i++) {
                s16 a2 = (s16)i;
                while (a2 >= 0 && a2 != c->xrotn) a2 = c->skel.parent[a2];
                if (a2 == c->xrotn) out[i].m[3][0] += dx, out[i].m[3][1] += dy;
            }
        }
        return n;
    }
    s32 hand = e->kind == SM_KIND_FIGHTER && c->base.kind == 0x0C ? brawl_item_hand_sub(w, e) : 0;
    t_hand = hand > 0 && (u32)hand < c->nsubs && c->subs[hand].clip ? world_clip(w, c->subs[hand].clip) : NULL;
    t_hand_root = -1;
    if (t_hand) {
        s32 hn = brawl_have_node(w, e, c->skel.njoints < SM_MAX_BONES ? c->skel.njoints : SM_MAX_BONES);
        if (hn >= 0) t_hand_root = c->skel.parent[hn];
    }
    u32 n = brawl_skel_pose_clip(&c->skel, cl, frame, c->transn, moves, root, out);
    t_hand = NULL;
    return n;
}

// --- blending two motions (ref: nw4r::g3d::AnmObjChrBlend::GetResult 0x8019A874, the matrix path) ---

static void cross(const f32 a[3], const f32 b[3], f32 o[3])
{
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

static bool normalize(f32 v[3])
{
    f32 l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (!(l2 > 0.0F)) return false;
    f32 k = 1.0F / sm_sqrtf(l2);
    v[0] *= k, v[1] *= k, v[2] *= k;
    return true;
}

// A bone's local rotation as NW4R keeps it: its "rows" (NW4R row i = our column i).
static void rot_rows(const f32 r[3], f32 rows[3][3])
{
    Mat43 m;
    brawl_mtx_srt(&m, v3(1.0F, 1.0F, 1.0F), r, v3(0.0F, 0.0F, 0.0F));
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) rows[i][j] = m.m[j][i];
}

// The local matrix of a bone animated by two motions with weights w0 (main) and w1 (2nd): the
// scales and translations and the raw rotation rows 0-1 averaged by weight (raw: the table sines
// make them slightly non-orthonormal, and they're not re-scaled first), then row 2 = row0 x row1,
// rows 0 and 2 normalized and row 1 = row2 x row0. Either rotation degenerate: the main's.
static void blend_local(Mat43 *m, const BonePose *b0, f32 w0, const BonePose *b1, f32 w1)
{
    f32 inv = 1.0F / (w0 + w1);
    f32 k0 = w0 * inv, k1 = w1 * inv;
    Vec3 sc = v3(b0->s.x * k0 + b1->s.x * k1, b0->s.y * k0 + b1->s.y * k1, b0->s.z * k0 + b1->s.z * k1);
    Vec3 t = v3(b0->t.x * k0 + b1->t.x * k1, b0->t.y * k0 + b1->t.y * k1, b0->t.z * k0 + b1->t.z * k1);
    f32 r0[3][3], r1[3][3], row[3][3];
    rot_rows(b0->r, r0);
    rot_rows(b1->r, r1);
    for (int j = 0; j < 3; j++) {
        row[0][j] = r0[0][j] * k0 + r1[0][j] * k1;
        row[1][j] = r0[1][j] * k0 + r1[1][j] * k1;
    }
    cross(row[0], row[1], row[2]);
    if (!normalize(row[0]) || !normalize(row[2])) {
        memcpy(row, r0, sizeof row);
    } else {
        cross(row[2], row[0], row[1]);
    }
    f32(*a)[3] = m->m;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) a[j][i] = row[i][j];
    for (int j = 0; j < 3; j++) {
        a[0][j] *= sc.x;
        a[1][j] *= sc.y;
        a[2][j] *= sc.z;
    }
    a[3][0] = t.x, a[3][1] = t.y, a[3][2] = t.z;
}

// Which joints a clip animates (the others aren't bound: the other motion alone poses them).
static void clip_bound(const Clip *cl, u8 *bound, u16 n)
{
    memset(bound, 0, n);
    for (u16 k = 0; cl && k < cl->ntracks; k++)
        if (cl->tracks[k].joint < n) bound[cl->tracks[k].joint] = 1;
}

static const Clip *sub_clip(const World *w, const BrawlChar *c, s32 sub, bool *moves)
{
    const BrawlSub *s = (sub >= 0 && (u32)sub < c->nsubs) ? &c->subs[sub] : NULL;
    *moves = s && (s->flags & 0x04);
    return s && s->clip ? world_clip(w, s->clip) : NULL;
}

// --- a thrown fighter ------------------------------------------------------------------------------

static s16 joint_by_name(const BrawlChar *c, const char *name)
{
    for (u16 i = 0; c->joint_name && i < c->skel.njoints; i++)
        if (!strcmp(c->joint_name[i], name)) return (s16)i;
    return -1;
}

static Vec3 vnorm3(Vec3 a)
{
    f32 l2 = a.x * a.x + a.y * a.y + a.z * a.z;
    if (!(l2 > 0.0F)) return a;
    f32 k = 1.0F / sm_sqrtf(l2);
    return v3(a.x * k, a.y * k, a.z * k);
}
static Vec3 vcross3(Vec3 a, Vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }

// Capture_Thrown: the thrown fighter plays the thrower's animation of its motion
// (soMotionModuleImpl::setShareAnimObjKind 0x8072111C; bound by bone name), HipN's animated
// translation scaled by BrawlChar.share_k (soMotionModuleImpl::updateNode 0x8071EF88), and its XRotN
// held on the thrower's ThrowN (soLinkModuleImpl::setModelConstraintPosOrt 0x80778024, flags 3:
// the target's translation and its orientation re-orthonormalised keeping y; calcModelConstraintNodeMtx
// 0x80778BD0), the thrown fighter's model scale on top.
static u32 thrown_pose(const World *w, const Entity *e, const Entity *g, s32 motion, f32 frame, Mat43 *out, int mode)
{
    const BrawlChar *c = brawl_char(w, e), *cg = brawl_char(w, g);
    const Skeleton *sk = &c->skel;
    u16 n = sk->njoints < SM_MAX_BONES ? sk->njoints : SM_MAX_BONES;
    Mat43 mg[SM_MAX_BONES];
    u32 ng = brawl_skel_pose(w, g, mg);
    // (a clung fighter, Falcon's and Ganondorf's Dive victim, is turned as the grabber's XRotN is (Catch.setNodes(302, 301)'s first node,
    // soCatchModuleImpl::setCatch's model constraint) but stays where its own XRotN rests; a thrown one is held on the thrower's
    // ThrowN. Claim brawl.captain.cling-pose)
    bool cling = mode == 1;
    s16 th = mode == 2 ? -1 : cling ? cg->xrotn : cg->bone_ref[0];   // (2: Yoshi_Egg, the grabber's animation on a free body)
    BonePose b[SM_MAX_BONES];
    anim_pose_rest(sk, b);
    const BrawlChar *cs = mode == 3 ? c : cg;   // (the clip's owner: the victim's own for mode 3)
    const BrawlSub *s = (motion >= 0 && (u32)motion < cs->nsubs) ? &cs->subs[motion] : NULL;
    const Clip *cl = s && s->clip ? world_clip(w, s->clip) : NULL;
    s16 map[SM_MAX_BONES];
    for (u16 j = 0; j < SM_MAX_BONES; j++) map[j] = -2;
    for (u16 k = 0; cl && k < cl->ntracks; k++) {
        const AnimTrack *tr = &cl->tracks[k];
        if (tr->joint >= SM_MAX_BONES || !cs->joint_name) continue;
        if (map[tr->joint] == -2) map[tr->joint] = joint_by_name(c, cs->joint_name[tr->joint]);
        s16 j = map[tr->joint];
        if (j < 0 || j >= n || tr->channel >= SM_CH_ROT_Q) continue;
        f32 v = anim_track_eval(tr, frame);
        BonePose *p = &b[j];
        // a shared animation moves the bones but keeps the thrown fighter's own bone lengths: its
        // translations are ignored except HipN's (scaled below); the probe's hurtboxes match exactly
        if (mode != 3 && tr->channel >= SM_CH_TRA_X && tr->channel <= SM_CH_TRA_Z && j != c->hipn) continue;
        switch (tr->channel) {
        case SM_CH_ROT_X: case SM_CH_ROT_Y: case SM_CH_ROT_Z: p->r[tr->channel - SM_CH_ROT_X] = v; break;
        case SM_CH_TRA_X: p->t.x = v; break;
        case SM_CH_TRA_Y: p->t.y = v; break;
        case SM_CH_TRA_Z: p->t.z = v; break;
        case SM_CH_SCA_X: p->s.x = v; break;
        case SM_CH_SCA_Y: p->s.y = v; break;
        case SM_CH_SCA_Z: p->s.z = v; break;
        default: break;
        }
    }
    if (mode != 3 && c->hipn >= 0 && c->hipn < n) {   // (a shared animation's HipN is scaled; the victim's own, mode 3, is not)
        b[c->hipn].t.x *= c->share_k;
        b[c->hipn].t.y *= c->share_k;
        b[c->hipn].t.z *= c->share_k;
    }
    Mat43 root, hold;
    brawl_skel_root(w, e, &root);
    bool held = th >= 0 && (u32)th < ng && c->xrotn >= 0 && c->xrotn < n;
    if (held) {
        const Mat43 *t = &mg[th];
        Mat43 pkn;
        if (cg->base.kind == 0x19 && !cling && brawl_pikmin_hold_node(w, g, &pkn)) t = &pkn;   // (Olimar's Pikmin throws: the victim's XRotN stands on the Pikmin's node, not on his hand; claim brawl.pikmin.hold)
        Vec3 y = vnorm3(v3(t->m[1][0], t->m[1][1], t->m[1][2]));
        Vec3 xa = vnorm3(vcross3(y, v3(t->m[2][0], t->m[2][1], t->m[2][2])));
        Vec3 z = vnorm3(vcross3(xa, y));
        f32 sc = c->model_scale;
        hold = (Mat43){ { { xa.x * sc, xa.y * sc, xa.z * sc }, { y.x * sc, y.y * sc, y.z * sc },
                          { z.x * sc, z.y * sc, z.z * sc }, { t->m[3][0], t->m[3][1], t->m[3][2] } } };
        if (cling) {
            Mat43 rest[SM_MAX_BONES];
            brawl_skel_pose_clip(sk, NULL, 0.0F, c->transn, false, &root, rest);
            for (int k = 0; k < 3; k++) hold.m[3][k] = rest[c->xrotn].m[3][k];
        }
    }
    u8 done[SM_MAX_BONES];
    memset(done, 0, n);
    for (u32 left = n, pass = 0; left && pass < n; pass++) {
        for (u16 i = 0; i < n; i++) {
            if (done[i]) continue;
            s16 p = sk->parent[i];
            if (p >= 0 && p < n && !done[p]) continue;
            if (held && i == c->xrotn) {
                out[i] = hold;
            } else {
                Mat43 local;
                brawl_mtx_srt(&local, b[i].s, b[i].r, b[i].t);
                mat43_mul(&out[i], (p >= 0 && p < n) ? &out[p] : &root, &local);
            }
            done[i] = 1;
            left--;
        }
    }
    return n;
}

u32 brawl_skel_pose_draw(const World *w, const Entity *e, Mat43 *out)
{
    t_ssc = true;
    u32 n = brawl_skel_pose(w, e, out);
    t_ssc = false;
    return n;
}

u32 brawl_skel_pose_unwide(const World *w, const Entity *e, Mat43 *out)
{
    u32 n = brawl_skel_pose_raw(w, e, out);
    brawl_slope_ik(w, e, out, n);
    return n;
}

// The pose of the fighter's own motion even on the frame a throw let it go (brawl_skel_pose would give the thrown pose then)
u32 brawl_skel_pose_own(const World *w, const Entity *e, Mat43 *out)
{
    t_own = true;
    u32 n = brawl_skel_pose(w, e, out);
    t_own = false;
    return n;
}

u32 brawl_skel_pose(const World *w, const Entity *e, Mat43 *out)
{
    u32 n = brawl_skel_pose_unwide(w, e, out);
    // The wide rule: every reader of a fighter's posed bones (hurtboxes, hitboxes, the shield, the grab nodes, the articles' bone lookups and the drawn
    // model) sees the stretched skeleton; the ECB reads brawl_skel_pose_raw, so the environment collision stays as it was.
    const f32 k = sm_wide_k_of(w->rules.wide);
    if (k != 1.0F && e->kind == SM_KIND_FIGHTER) {
        const BrawlChar *c = brawl_char(w, e);
        brawl_skel_wide(&c->skel, c->neck, out, n, k, e->posture.pos.x, e->posture.pos.z);
    }
    return n;
}

bool brawl_skel_in_head(const Skeleton *sk, s16 neck, u32 j)
{
    s16 a = (s16)j;
    for (u32 g = 0; a >= 0 && g < sk->njoints; g++, a = sk->parent[a])
        if (a == neck) return true;
    return false;
}

void brawl_skel_wide(const Skeleton *sk, s16 neck, Mat43 *m, u32 n, f32 k, f32 ox, f32 oz)
{
    if (neck < 0 || (u32)neck >= n || n > sk->njoints) return;
    const f32 sx = sm_wide_shift(k, ox, m[neck].m[3][0]), sz = sm_wide_shift(k, oz, m[neck].m[3][2]);
    for (u32 j = 0; j < n; j++) {
        if (brawl_skel_in_head(sk, neck, j)) sm_wide_mat43_head(&m[j], sx, sz);
        else sm_wide_mat43_body(&m[j], k, ox, oz);
    }
}

s16 brawl_skel_find_neck(const Skeleton *sk, s16 transn, const char (*names)[48])
{
    const u32 n = sk->njoints;
    if (!n || n > SM_MAX_BONES) return -1;
    // the named joints, in order: NeckN (nearly every fighter), HeadN (Squirtle: its NeckJ is a leaf), BodyBN (Kirby, Jigglypuff, Metaknight, the
    // Subspace ball: the head and body are one piece, BodyBN carries the face and the ears)
    static const char *const kNeck[3] = { "NeckN", "HeadN", "BodyBN" };
    for (u32 q = 0; names && q < 3; q++)
        for (u32 j = 0; j < n; j++)
            if (!strcmp(names[j], kNeck[q])) return (s16)j;
    Mat43 rest[SM_MAX_BONES];
    f32 y[SM_MAX_BONES];
    s16 parent[SM_MAX_BONES];
    brawl_skel_pose_clip(sk, NULL, 0.0F, transn, false, NULL, rest);
    for (u32 j = 0; j < n; j++) y[j] = rest[j].m[3][1], parent[j] = sk->parent[j];
    return (s16)sm_wide_find_neck(n, parent, NULL, y);
}

static u32 pose_raw(const World *w, const Entity *e, Mat43 *out);
static void apply_partial(const World *w, const Entity *e, Mat43 *out, u32 n);

// ftUtil::setXAngle (brawl_uniq.h): XRotN's rotation replaced by (deg, 0, 0) (soModelModuleImpl::setNodeRotate's
// node override), its scale and translation as the animation left them; the bones under it follow. Done on
// the posed matrices: the node's change C = new * old^-1 applied to it and its subtree.
static void apply_xangle(const World *w, const Entity *e, Mat43 *out, u32 n)
{
    const BrawlExt *x = brawl_cext(e);
    const BrawlChar *c = brawl_char(w, e);
    s16 node = c->xrotn;
    if (!x->xangle_on || node < 0 || (u32)node >= n) return;
    const Skeleton *sk = &c->skel;
    Mat43 root, pinv, local, nw, oinv, cm;
    s16 par = sk->parent[node];
    const Mat43 *pm = par >= 0 && (u32)par < n ? &out[par] : NULL;
    if (!pm) {
        brawl_skel_root(w, e, &root);
        pm = &root;
    }
    if (!mat43_invert(&pinv, pm) || !mat43_invert(&oinv, &out[node])) return;
    mat43_mul(&local, &pinv, &out[node]);
    Vec3 sc = v3(sm_sqrtf(local.m[0][0] * local.m[0][0] + local.m[0][1] * local.m[0][1] + local.m[0][2] * local.m[0][2]),
                 sm_sqrtf(local.m[1][0] * local.m[1][0] + local.m[1][1] * local.m[1][1] + local.m[1][2] * local.m[1][2]),
                 sm_sqrtf(local.m[2][0] * local.m[2][0] + local.m[2][1] * local.m[2][1] + local.m[2][2] * local.m[2][2]));
    f32 r[3] = { x->xangle * (BRAWL_PI / 180.0F), 0.0F, 0.0F };
    brawl_mtx_srt(&local, sc, r, v3(local.m[3][0], local.m[3][1], local.m[3][2]));
    mat43_mul(&nw, pm, &local);
    mat43_mul(&cm, &nw, &oinv);
    for (u32 i = 0; i < n; i++) {
        s16 a = (s16)i;
        while (a >= 0 && a != node) a = sk->parent[a];
        if (a != node) continue;
        Mat43 t = out[i];
        mat43_mul(&out[i], &cm, &t);
    }
}

// Model.setNodeRotate / setNodeScale (brawl_node_override): the node's local rotation and scale replaced (the rotations the mask
// names; the others as posed, translation as posed); done on the posed matrices as apply_xangle. The lower node first.
static void apply_node_override_one(const World *w, const Entity *e, Mat43 *out, u32 n, int slot)
{
    const BrawlExt *x = brawl_cext(e);
    const BrawlChar *c = brawl_char(w, e);
    s16 node = x->nov[slot].node;
    if (!x->nov[slot].on || node < 0 || (u32)node >= n) return;
    const Skeleton *sk = &c->skel;
    Mat43 root, pinv, local, nw, oinv, cm;
    s16 par = sk->parent[node];
    const Mat43 *pm = par >= 0 && (u32)par < n ? &out[par] : NULL;
    if (!pm) {
        brawl_skel_root(w, e, &root);
        pm = &root;
    }
    if (!mat43_invert(&pinv, pm) || !mat43_invert(&oinv, &out[node])) return;
    mat43_mul(&local, &pinv, &out[node]);
    // the posed local rotation's y and z (XYZ order: m[0][2] = -sin y; m[0][0..1] carry z)
    f32 sy = -local.m[0][2];
    f32 ry = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(sy, sm_sqrtf(local.m[0][0] * local.m[0][0] + local.m[0][1] * local.m[0][1])));
    f32 rz = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(local.m[0][1], local.m[0][0]));
    f32 rx = 0.0F;
    if (!(x->nov[slot].mask & 1)) {   // (the posed x rotation, from the matrix's y/z rows)
        rx = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(local.m[1][2], local.m[2][2]));
    }
    // BRAWL_NOV_CHAN: the rotations not replaced are the animation's own Euler channels (the branch the clip has them in: Model.setNodeRotateX
    // replaces the x channel alone), not the principal ones the posed matrix gives
    if ((x->nov[slot].mask & 8) && x->motion >= 0 && (u32)x->motion < c->nsubs && c->subs[x->motion].clip && x->motion2 < 0) {
        BonePose bp[SM_MAX_BONES];
        u16 nn = sk->njoints < SM_MAX_BONES ? sk->njoints : SM_MAX_BONES;
        anim_pose_rest(sk, bp);
        anim_pose_apply(world_clip(w, c->subs[x->motion].clip), x->frame, bp, nn);
        if ((u32)node < nn) {
            if (!(x->nov[slot].mask & 1)) rx = bp[node].r[0];
            ry = bp[node].r[1];
            rz = bp[node].r[2];
        }
    }
    f32 r[3] = { (x->nov[slot].mask & 1) ? x->nov[slot].r[0] * (BRAWL_PI / 180.0F) : rx,
                 (x->nov[slot].mask & 2) ? x->nov[slot].r[1] * (BRAWL_PI / 180.0F) : ry,
                 (x->nov[slot].mask & 4) ? x->nov[slot].r[2] * (BRAWL_PI / 180.0F) : rz };
    brawl_mtx_srt(&local, v3(x->nov[slot].sc[0], x->nov[slot].sc[1], x->nov[slot].sc[2]), r,
                  v3(local.m[3][0], local.m[3][1], local.m[3][2]));
    mat43_mul(&nw, pm, &local);
    mat43_mul(&cm, &nw, &oinv);
    for (u32 i = 0; i < n; i++) {
        s16 a = (s16)i;
        while (a >= 0 && a != node) a = sk->parent[a];
        if (a != node) continue;
        Mat43 t = out[i];
        mat43_mul(&out[i], &cm, &t);
    }
}

// Motion.getNodeRotate(node).x (soMotionModuleImpl 0x80723684): the animation's local rotation about x, degrees, at the current frame
f32 brawl_skel_node_rx(const World *w, const Entity *e, s16 node)
{
    Mat43 out[SM_MAX_BONES], root, pinv, local;
    u32 n = pose_raw(w, e, out);
    const Skeleton *sk = &brawl_char(w, e)->skel;
    if (node < 0 || (u32)node >= n) return 0.0F;
    s16 par = sk->parent[node];
    const Mat43 *pm = par >= 0 && (u32)par < n ? &out[par] : NULL;
    if (!pm) {
        brawl_skel_root(w, e, &root);
        pm = &root;
    }
    if (!mat43_invert(&pinv, pm)) return 0.0F;
    mat43_mul(&local, &pinv, &out[node]);
    return BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(local.m[1][2], local.m[2][2])) * (180.0F / BRAWL_PI);
}

// Motion.getNodeRotate(node) from the clip's own Euler channels (degrees) at `frame` of the current motion; the posed matrix's if the motion has no clip
void brawl_skel_node_rot_chan(const World *w, const Entity *e, s16 node, f32 frame, f32 deg[3])
{
    const BrawlExt *x = brawl_cext(e);
    const BrawlChar *c = brawl_char(w, e);
    deg[0] = brawl_skel_node_rx(w, e, node), deg[1] = deg[2] = 0.0F;
    if (x->motion < 0 || (u32)x->motion >= c->nsubs || !c->subs[x->motion].clip) return;
    BonePose bp[SM_MAX_BONES];
    u16 nn = c->skel.njoints < SM_MAX_BONES ? c->skel.njoints : SM_MAX_BONES;
    anim_pose_rest(&c->skel, bp);
    anim_pose_apply(world_clip(w, c->subs[x->motion].clip), frame, bp, nn);
    if (node < 0 || (u32)node >= nn) return;
    for (int i = 0; i < 3; i++) deg[i] = bp[node].r[i] * (180.0F / BRAWL_PI);
}

static void apply_node_override(const World *w, const Entity *e, Mat43 *out, u32 n)
{
    const BrawlExt *x = brawl_cext(e);
    bool swap = x->nov[0].on && x->nov[1].on && x->nov[1].node < x->nov[0].node;
    apply_node_override_one(w, e, out, n, swap ? 1 : 0);
    apply_node_override_one(w, e, out, n, swap ? 0 : 1);
}

u32 brawl_skel_pose_raw(const World *w, const Entity *e, Mat43 *out)
{
    u32 n = pose_raw(w, e, out);
    apply_xangle(w, e, out, n);
    apply_node_override(w, e, out, n);
    return n;
}

// A partial animation (Motion.addPartialAnimChr: Snake's grenade hold): the bones under pbone take their local transforms from the
// partial motion at its own frame, on the parents' main-animation matrices (claim brawl.anim.partial; approximate: no blend)
static void apply_partial(const World *w, const Entity *e, Mat43 *out, u32 n)
{
    const BrawlExt *x = brawl_cext(e);
    const BrawlChar *c = brawl_char(w, e);
    if (!x->ppart || x->pbone < 0 || (u32)x->pbone >= n) return;
    bool mv;
    const Clip *cl = sub_clip(w, c, x->pmotion, &mv);
    if (!cl) return;
    const Skeleton *sk = &c->skel;
    BonePose b[SM_MAX_BONES];
    u8 in[SM_MAX_BONES], done[SM_MAX_BONES];
    anim_pose_rest(sk, b);
    anim_pose_apply(cl, x->pframe, b, (u16)n);
    memset(in, 0, n);
    memset(done, 0, n);
    in[x->pbone] = 1;
    for (u32 pass = 0; pass < n; pass++)
        for (u32 i = 0; i < n; i++)
            if (!in[i] && sk->parent[i] >= 0 && (u32)sk->parent[i] < n && in[sk->parent[i]]) in[i] = 1;
    for (u32 left = n, pass = 0; left && pass < n; pass++) {
        for (u32 i = 0; i < n; i++) {
            if (done[i]) continue;
            s16 p = sk->parent[i];
            if (p >= 0 && (u32)p < n && in[p] && !done[p]) continue;
            if (in[i] && p >= 0 && (u32)p < n) {
                Mat43 local;
                brawl_mtx_srt(&local, b[i].s, b[i].r, b[i].t);
                mat43_mul(&out[i], &out[p], &local);
            }
            done[i] = 1;
            left--;
        }
    }
}

// The fighter is drawn with another fighter's animation (pose_raw's thrown_pose paths: held, thrown, swallowed, egged or
// carried by a holder, or let go by a throw this frame): its own motion's clip isn't what is drawn.
bool brawl_skel_pose_borrowed(const World *w, const Entity *e)
{
    const BrawlExt *x = brawl_cext(e);
    s32 me = entity_index(w, e);
    bool by = x->captured_by >= 0 && x->captured_by < w->nentities && w->entities[x->captured_by].kind == SM_KIND_FIGHTER && x->captured_by != me;
    if (by && (x->status == 0xD1 || x->status == 0xD2 || x->status == BST_CAPTURE_THROWN || x->status == 0xEE || (x->status >= 0xCC && x->status <= 0xCF) ||
               (x->status >= 0xE6 && x->status <= 0xEA) || (x->status >= 0xD6 && x->status <= 0xD8) || BRAWL_IS_SHOULDERED(x->status)))
        return true;
    if (x->status == 0xEC && x->egg_by >= 0 && x->egg_by < w->nentities && w->entities[x->egg_by].kind == SM_KIND_FIGHTER && x->egg_by != me) return true;
    return x->held_by >= 0 && x->held_tick == w->tick && x->held_by < w->nentities && w->entities[x->held_by].kind == SM_KIND_FIGHTER && x->held_by != me;
}

static u32 pose_raw(const World *w, const Entity *e, Mat43 *out)
{
    const BrawlExt *x = brawl_cext(e);
    const BrawlChar *c = brawl_char(w, e);
    if ((x->status == 0xD1 || x->status == 0xD2) && x->captured_by >= 0 && x->captured_by < w->nentities && w->entities[x->captured_by].kind == SM_KIND_FIGHTER &&
        x->captured_by != entity_index(w, e))
        return thrown_pose(w, e, &w->entities[x->captured_by], x->motion, x->frame, out, 3);
    if ((x->status == BST_CAPTURE_THROWN || x->status == 0xEE || (x->status >= 0xCC && x->status <= 0xCE) || (x->status >= 0xE7 && x->status <= 0xEA) || BRAWL_IS_SHOULDERED(x->status)) && x->captured_by >= 0 && x->captured_by < w->nentities &&
        w->entities[x->captured_by].kind == SM_KIND_FIGHTER && x->captured_by != entity_index(w, e))
        return thrown_pose(w, e, &w->entities[x->captured_by], x->motion, x->frame, out, 0);
    // Swallowed_Drink: the victim's own Swallowed animation (every fighter's file has one), its XRotN held on the inhaler's ThrowN
    if ((x->status == 0xD1 || x->status == 0xD2) && x->captured_by >= 0 && x->captured_by < w->nentities && w->entities[x->captured_by].kind == SM_KIND_FIGHTER &&
        x->captured_by != entity_index(w, e))
        return thrown_pose(w, e, &w->entities[x->captured_by], x->motion, x->frame, out, 3);
    if ((x->status == 0xCF || x->status == 0xE6 || (x->status >= 0xD6 && x->status <= 0xD8)) && x->captured_by >= 0 && x->captured_by < w->nentities &&
        w->entities[x->captured_by].kind == SM_KIND_FIGHTER && x->captured_by != entity_index(w, e))
        return thrown_pose(w, e, &w->entities[x->captured_by], x->motion, x->frame, out, 1);
    // Yoshi_Egg: the egg motion (SpecialNEgg) is Yoshi's own animation, played on the victim's skeleton (no CHR0 of its own for it)
    if (x->status == 0xEC && x->egg_by >= 0 && x->egg_by < w->nentities && w->entities[x->egg_by].kind == SM_KIND_FIGHTER &&
        x->egg_by != entity_index(w, e))
        return thrown_pose(w, e, &w->entities[x->egg_by], x->motion, x->frame, out, 2);
    // released by a throw this frame: this frame's matrices were made before the throw's hit, still
    // the thrown pose (the probe's hurtboxes on the throw's frame)
    if (!t_own && x->held_by >= 0 && x->held_tick == w->tick && x->held_by < w->nentities &&
        w->entities[x->held_by].kind == SM_KIND_FIGHTER && x->held_by != entity_index(w, e))
        return thrown_pose(w, e, &w->entities[x->held_by], x->held_motion, x->held_frame, out, 0);
    Mat43 root;
    brawl_skel_root(w, e, &root);
    if (x->motion2 < 0 || !(x->weight < 1.0F)) {
        u32 nb = brawl_skel_pose_at(w, e, x->motion, x->frame, &root, out);
        apply_partial(w, e, out, nb);
        return nb;
    }
    const Skeleton *sk = &c->skel;
    u16 n = sk->njoints < SM_MAX_BONES ? sk->njoints : SM_MAX_BONES;
    bool mv0, mv1;
    const Clip *c0 = sub_clip(w, c, x->motion, &mv0), *c1 = sub_clip(w, c, x->motion2, &mv1);
    BonePose b0[SM_MAX_BONES], b1[SM_MAX_BONES];
    u8 bd0[SM_MAX_BONES], bd1[SM_MAX_BONES], done[SM_MAX_BONES];
    anim_pose_rest(sk, b0);
    anim_pose_rest(sk, b1);
    if (c0) anim_pose_apply(c0, x->frame, b0, n);
    if (c1) anim_pose_apply(c1, x->frame2, b1, n);
    s16 tn = c->transn;
    if (tn >= 0 && tn < n) {
        if (mv0) b0[tn].t = sk->rest_translate[tn];
        if (mv1) b1[tn].t = sk->rest_translate[tn];
    }
    clip_bound(c0, bd0, n);
    clip_bound(c1, bd1, n);
    f32 w0 = x->weight, w1 = 1.0F - x->weight;
    memset(done, 0, n);
    for (u32 left = n, pass = 0; left && pass < n; pass++) {
        for (u16 i = 0; i < n; i++) {
            if (done[i]) continue;
            s16 p = sk->parent[i];
            if (p >= 0 && p < n && !done[p]) continue;
            Mat43 local;
            bool u0 = bd0[i] && w0 != 0.0F, u1 = bd1[i] && w1 != 0.0F;
            if (u0 && u1) blend_local(&local, &b0[i], w0, &b1[i], w1);
            else if (u1) brawl_mtx_srt(&local, b1[i].s, b1[i].r, b1[i].t);
            else brawl_mtx_srt(&local, b0[i].s, b0[i].r, b0[i].t);   // the main's, or the rest pose
            if (p >= 0 && p < n) mat43_mul(&out[i], &out[p], &local);
            else mat43_mul(&out[i], &root, &local);
            done[i] = 1;
            left--;
        }
    }
    apply_partial(w, e, out, n);
    return n;
}

// Jigglypuff's dash attack (a MovesChar motion whose TransN starts 1.06 forward of its rest place) keeps that offset on the model, hitboxes and
// hurtboxes included, through the whole motion; no other fighter's moves-the-character motion does (Marth's 0.015 sideways, the rolls' 2.0 and
// the ledge catch's placement all stay at rest in the probe), and the rule behind the difference is not found: scoped to her kind and the
// root-motion energies (modes 0..2). Applied to the posed matrices the hit parts are placed from (brawl_hit.c place). Claim brawl.anim.transn-first-frame
void brawl_skel_transn_first(const World *w, const Entity *e, Mat43 *m, u32 n)
{
    const BrawlChar *c = brawl_char(w, e);
    s32 sub = brawl_cext(e)->motion;
    if (c->base.kind != 0x25 || c->transn < 0 || (u32)c->transn >= n || sub < 0 || (u32)sub >= c->nsubs || !(c->subs[sub].flags & 0x04) || !c->subs[sub].clip) return;
    const Clip *cl = world_clip(w, c->subs[sub].clip);
    if (!cl) return;
    BonePose b0[SM_MAX_BONES];
    anim_pose_rest(&c->skel, b0);
    anim_pose_apply(cl, 0.0F, b0, (u16)n);
    Vec3 d = v3(b0[c->transn].t.x - c->skel.rest_translate[c->transn].x, b0[c->transn].t.y - c->skel.rest_translate[c->transn].y,
                b0[c->transn].t.z - c->skel.rest_translate[c->transn].z);
    // (only the forward axis, only while the motion energy carries the animation's own root motion, modes 0..2: the ledge catch's placement and the
    // fighters' own energies consume TransN whole, and Marth's 0.015 sideways stays out)
    const BrawlExt *xe = brawl_cext(e);
    if (!((xe->en_on >> BRAWL_KE_MOTION) & 1) || xe->en[BRAWL_KE_MOTION].mode > 2) return;
    d.x = d.y = 0.0F;
    if (d.z == 0.0F) return;
    Mat43 root;
    s16 par = c->skel.parent[c->transn];
    const Mat43 *pm = par >= 0 && (u32)par < n ? &m[par] : NULL;
    if (!pm) {
        brawl_skel_root(w, e, &root);
        pm = &root;
    }
    Vec3 dw = v3(pm->m[0][0] * d.x + pm->m[1][0] * d.y + pm->m[2][0] * d.z, pm->m[0][1] * d.x + pm->m[1][1] * d.y + pm->m[2][1] * d.z,
                 pm->m[0][2] * d.x + pm->m[1][2] * d.y + pm->m[2][2] * d.z);
    for (u32 i = 0; i < n; i++) {
        s16 a = (s16)i;
        while (a >= 0 && a != c->transn) a = c->skel.parent[a];
        if (a != c->transn) continue;
        m[i].m[3][0] += dw.x, m[i].m[3][1] += dw.y, m[i].m[3][2] += dw.z;
    }
}
