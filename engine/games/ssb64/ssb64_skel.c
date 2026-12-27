// ssb64_skel.c — SSB64 fighter skeletons (ssb64_skel.h).
#include "ssb64_skel.h"
#include "sm_wide.h"

#include <string.h>

#include "gen/ssb64_data.h"
#include "ssb64_math.h"

#define DOBJ_ARRAY_MAX 18   // DObjDesc list terminator id (ref: src/sys/objtypes.h)

static DataPtr dptr(const DataArena *a, vaddr32 v) { return a ? data_ptr(a, v) : ssb64_data(v); }

static s32 ssb64_skel_find_neck(const SSB64Skel *sk);

void ssb64_skel_build(SSB64Skel *sk, const DataArena *arena, vaddr32 attr_v, const SSB64MotionDesc *motions,
                      s32 nmotions)
{
    memset(sk, 0, sizeof *sk);
    DataPtr attr = dptr(arena, attr_v);
    sk->size = FTAttributes_size(attr);
    sk->hit_detect_range = v3(FTAttributes_hit_detect_range_x(attr), FTAttributes_hit_detect_range_y(attr),
                              FTAttributes_hit_detect_range_z(attr));
    for (int j = 0; j < SSB64_JOINTS; j++) sk->rest_s[j] = v3(1.0F, 1.0F, 1.0F);

    // Model joints: the high-detail DObjDesc list (ref: lbCommonSetupFighterPartsDObjs).
    DataPtr cont = dptr(arena, FTAttributes_commonparts_container_v(attr));
    DataPtr desc = dptr(arena, FTCommonPart_dobjdesc_v(cont + FTCommonPartContainer_commonparts_OFF));
    u32 setup0 = be_u32(dptr(arena, FTAttributes_setup_parts_v(attr))), setup1 = be_u32(dptr(arena, FTAttributes_setup_parts_v(attr)) + 4);
    sk->njoints = SSB64_JOINT_COMMON;
    for (int i = 0; sk->njoints < SSB64_JOINTS; i++, desc += DObjDesc_SIZE) {
        s32 id = DObjDesc_id(desc);
        if (id == DOBJ_ARRAY_MAX) break;
        int j = SSB64_JOINT_COMMON + i;
        sk->depth[j] = (s8)(id & 0xFFF);
        sk->rest_t[j] = v3(DObjDesc_translate_x(desc), DObjDesc_translate_y(desc), DObjDesc_translate_z(desc));
        sk->rest_r[j] = v3(DObjDesc_rotate_x(desc), DObjDesc_rotate_y(desc), DObjDesc_rotate_z(desc));
        sk->rest_s[j] = v3(DObjDesc_scale_x(desc), DObjDesc_scale_y(desc), DObjDesc_scale_z(desc));
        u32 bit = (i < 32) ? (setup0 << i) : (setup1 << (i - 32));
        sk->setup[j] = (bit & 0x80000000u) != 0;
        sk->njoints = j + 1;
    }

    // translate_scales: FTAttributes.translate_scales, one Vec3f per joint (NULL for every fighter but Luigi)
    vaddr32 ts_v = FTAttributes_translate_scales_v(attr);
    for (int j = 0; j < SSB64_JOINTS; j++) sk->translate_scale[j] = v3(1.0F, 1.0F, 1.0F);
    if (ts_v) {
        DataPtr ts = dptr(arena, ts_v);
        sk->has_translate_scales = 1;
        for (int j = 0; j < SSB64_JOINTS && j < 29; j++)
            sk->translate_scale[j] = v3(be_f32(ts + 12 * j), be_f32(ts + 12 * j + 4), be_f32(ts + 12 * j + 8));
    }

    // Animation locks: bit 31 of the first word is joint 4 (ref: ftParamSetAnimLocks).
    DataPtr lock = dptr(arena, FTAttributes_animlock_v(attr));
    u32 f0 = be_u32(lock), f1 = be_u32(lock + 4);
    for (int j = SSB64_JOINT_COMMON; j < SSB64_JOINTS; j++) {
        int k = j - SSB64_JOINT_COMMON;
        // The game switches words at joint 36 (i < ARRAY_COUNT(fp->joints) - 1), so joint 36 reads
        // the second word's top bit.
        u32 bit = (j < SSB64_JOINTS - 1) ? (f0 << k) : f1;
        if (bit & 0x80000000u) sk->animlock |= 1ull << j;
    }

    // Hidden parts: as many as the motions' FTAnimDesc bits reach.
    s32 top = -1;
    for (s32 m = 0; m < nmotions; m++) {
        u32 w = motions[m].flags & ~SSB64_ANIM_LOW_MASK;
        for (s32 i = 0; i < SSB64_HIDDEN_MAX; i++)
            if (w & (0x80000000u >> i)) { if (i > top) top = i; }
    }
    DataPtr hp = dptr(arena, FTAttributes_hiddenparts_v(attr));
    sk->nhidden = top + 1;
    for (s32 i = 0; i < sk->nhidden; i++, hp += FTHiddenPart_SIZE) {
        sk->hidden[i].root = FTHiddenPart_root_joint_id(hp);
        sk->hidden[i].parent = FTHiddenPart_parent_joint_id(hp);
        sk->hidden[i].kind = FTHiddenPart_joint_kind(hp);
    }

    // Hurtboxes (ref: ftManagerMakeFighter: sizes are halved to half extents).
    DataPtr d = attr + FTAttributes_damage_coll_descs_OFF;
    for (int i = 0; i < SSB64_DAMAGE_COLLS; i++, d += FTDamageCollDesc_SIZE) {
        SSB64HurtDesc *h = &sk->hurt[i];
        h->joint = FTDamageCollDesc_joint_id(d);
        h->placement = FTDamageCollDesc_placement(d);
        h->grabbable = FTDamageCollDesc_is_grabbable(d);
        h->offset = v3(FTDamageCollDesc_offset_x(d), FTDamageCollDesc_offset_y(d), FTDamageCollDesc_offset_z(d));
        h->size = v3(FTDamageCollDesc_size_x(d) * 0.5F, FTDamageCollDesc_size_y(d) * 0.5F, FTDamageCollDesc_size_z(d) * 0.5F);
        if (h->joint != -1) sk->nhurt = i + 1;
    }
    sk->neck = ssb64_skel_find_neck(sk);
}

// --- the tree ---------------------------------------------------------------------------------

static void rest_pose(const SSB64Skel *sk, BonePose *b, int j)
{
    memset(&b[j], 0, sizeof b[j]);
    b[j].t = sk->rest_t[j];
    b[j].r[0] = sk->rest_r[j].x;
    b[j].r[1] = sk->rest_r[j].y;
    b[j].r[2] = sk->rest_r[j].z;
    b[j].s = sk->rest_s[j];
}

static void identity_pose(BonePose *b, int j)
{
    memset(&b[j], 0, sizeof b[j]);
    b[j].s = v3(1.0F, 1.0F, 1.0F);
}

static void append_child(SSB64Tree *t, int parent, int j)
{
    t->parent[j] = (s8)parent;
    t->child[j] = t->next[j] = -1;
    if (t->child[parent] < 0) {
        t->child[parent] = (s8)j;
        t->prev[j] = -1;
        return;
    }
    int c = t->child[parent];
    while (t->next[c] >= 0) c = t->next[c];
    t->next[c] = (s8)j;
    t->prev[j] = (s8)c;
}

void ssb64_skel_init(const SSB64Skel *sk, SSB64Tree *t, BonePose *pose)
{
    memset(t, 0, sizeof *t);
    for (int j = 0; j < SSB64_JOINTS; j++) t->parent[j] = t->child[j] = t->next[j] = t->prev[j] = t->stream[j] = -1;
    t->present[SSB64_JOINT_TOPN] = 1;
    for (int j = 0; j < SSB64_JOINTS; j++) identity_pose(pose, j);
    // ref: lbCommonSetupFighterPartsDObjs: a joint of level n is the last-made joint of level n-1's
    // child (level 0: TopN's).
    int last[SSB64_JOINTS];
    for (int i = 0; i < SSB64_JOINTS; i++) last[i] = -1;
    for (int j = SSB64_JOINT_COMMON; j < sk->njoints; j++) {
        if (!sk->setup[j]) continue;
        int lv = sk->depth[j];
        int parent = (lv == 0) ? SSB64_JOINT_TOPN : last[lv - 1];
        if (parent < 0) continue;
        append_child(t, parent, j);
        t->present[j] = 1;
        last[lv] = j;
        rest_pose(sk, pose, j);
    }
}

// ref: ftMainUpdateHiddenPartID: make the part's joint and link it in by its kind.
static void hidden_add(const SSB64Skel *sk, SSB64Tree *t, BonePose *pose, int id)
{
    int j = sk->hidden[id].root, p = sk->hidden[id].parent;
    if (j < 0 || j >= SSB64_JOINTS || p < 0 || p >= SSB64_JOINTS || !t->present[p] || t->present[j]) return;
    t->present[j] = 1;
    t->parent[j] = t->child[j] = t->next[j] = t->prev[j] = -1;
    identity_pose(pose, j);   // a new DObj: zero translate and rotate, unit scale (gcInitDObj)
    switch (sk->hidden[id].kind) {
    case 0:   // last child
        append_child(t, p, j);
        break;
    case 1:   // first child
        if (t->child[p] >= 0) {
            t->prev[t->child[p]] = (s8)j;
            t->next[j] = t->child[p];
        }
        t->child[p] = (s8)j;
        t->parent[j] = (s8)p;
        break;
    case 2: { // second child (the game assumes there are already two)
        int first = t->child[p];
        if (first < 0) { append_child(t, p, j); break; }
        int second = t->next[first];
        if (second >= 0) t->prev[second] = (s8)j;
        t->next[j] = (s8)second;
        t->next[first] = (s8)j;
        t->parent[j] = (s8)p;
        t->prev[j] = (s8)first;
        break;
    }
    case 3:   // between the parent and all its children
    default:
        if (t->child[p] >= 0) {
            t->child[j] = t->child[p];
            for (int c = t->child[p]; c >= 0; c = t->next[c]) t->parent[c] = (s8)j;
        }
        t->child[p] = (s8)j;
        t->parent[j] = (s8)p;
        break;
    }
}

// Take joint j out of the tree, its children taking its place among its siblings
// (ref: ftMainEjectHiddenPartID and the first half of ftMainAddHiddenPartID).
static void unlink_keep_children(SSB64Tree *t, int j)
{
    int p = t->parent[j], c = t->child[j];
    if (c >= 0) {
        if (t->prev[j] < 0) { if (p >= 0) t->child[p] = (s8)c; }
        else { t->next[t->prev[j]] = (s8)c; t->prev[c] = t->prev[j]; }
        int last = c;
        for (int k = c; k >= 0; k = t->next[k]) { t->parent[k] = (s8)p; last = k; }
        t->next[last] = t->next[j];
        if (t->next[j] >= 0) t->prev[t->next[j]] = (s8)last;
    } else {
        if (t->prev[j] < 0) { if (p >= 0) t->child[p] = t->next[j]; }
        else t->next[t->prev[j]] = t->next[j];
        if (t->next[j] >= 0) t->prev[t->next[j]] = t->prev[j];
    }
    t->parent[j] = t->child[j] = t->next[j] = t->prev[j] = -1;
}

static void hidden_eject(const SSB64Skel *sk, SSB64Tree *t, int id)
{
    int j = sk->hidden[id].root;
    if (j < 0 || j >= SSB64_JOINTS || !t->present[j]) return;
    unlink_keep_children(t, j);
    t->present[j] = 0;
    t->stream[j] = -1;
}

// ref: ftMainAddHiddenPartID: a part kept across a motion change. Only TransN moves: it goes back
// between its parent and the parent's children.
static void hidden_keep(const SSB64Skel *sk, SSB64Tree *t, int id)
{
    int j = sk->hidden[id].root, p = sk->hidden[id].parent;
    if (j != SSB64_JOINT_TRANSN || !t->present[j] || p < 0 || !t->present[p]) return;
    unlink_keep_children(t, j);
    if (t->child[p] >= 0) {
        t->child[j] = t->child[p];
        for (int c = t->child[p]; c >= 0; c = t->next[c]) t->parent[c] = (s8)j;
    }
    t->child[p] = (s8)j;
    t->parent[j] = (s8)p;
}

// ref: lbcommon.c lbCommonGetTreeDObjNextFromRoot
static int tree_next(const SSB64Tree *t, int a, int root)
{
    if (t->child[a] >= 0) return t->child[a];
    if (a == root) return -1;
    if (t->next[a] >= 0) return t->next[a];
    for (;;) {
        int p = t->parent[a];
        if (p == root || p < 0) return -1;
        if (t->next[p] >= 0) return t->next[p];
        a = p;
    }
}

void ssb64_skel_set_motion(const SSB64Skel *sk, SSB64Tree *t, BonePose *pose, u32 word)
{
    u32 bak = t->anim_word & ~SSB64_ANIM_LOW_MASK, upd = word & ~SSB64_ANIM_LOW_MASK;
    for (int i = 0; (bak || upd) && i < 32; i++, bak <<= 1, upd <<= 1) {
        if (i >= sk->nhidden) continue;
        if (!(bak & 0x80000000u)) { if (upd & 0x80000000u) hidden_add(sk, t, pose, i); }
        else if (upd & 0x80000000u) hidden_keep(sk, t, i);
        else hidden_eject(sk, t, i);
    }
    t->anim_word = word;

    // Every model joint back to its rest transform; the named ones the motion uses zeroed.
    for (int j = SSB64_JOINT_COMMON; j < sk->njoints; j++)
        if (t->present[j]) rest_pose(sk, pose, j);
    if ((word & SSB64_ANIM_TRANSN) && t->present[SSB64_JOINT_TRANSN]) {
        BonePose *b = &pose[SSB64_JOINT_TRANSN];
        b->t = v3(0.0F, 0.0F, 0.0F);
        b->r[2] = 0.0F;
    }
    if ((word & SSB64_ANIM_XROTN) && t->present[SSB64_JOINT_XROTN]) identity_pose(pose, SSB64_JOINT_XROTN);
    if ((word & SSB64_ANIM_YROTN) && t->present[SSB64_JOINT_YROTN]) identity_pose(pose, SSB64_JOINT_YROTN);

    // Streams in tree order from TopN's first child (ref: lbCommonAddFighterPartsFigatree).
    for (int j = 0; j < SSB64_JOINTS; j++) t->stream[j] = -1;
    int root = t->child[SSB64_JOINT_TOPN], k = 0;
    for (int j = root; j >= 0 && k < SSB64_JOINTS; j = tree_next(t, j, root)) t->stream[j] = (s8)k++;

    // Root motion: TransN leaves the chain, its child taking its place (ref: ftMainSetStatus).
    if ((word & SSB64_ANIM_TRANSN) && t->present[SSB64_JOINT_TRANSN]) {
        int j = SSB64_JOINT_TRANSN, p = t->parent[j], c = t->child[j];
        if (p >= 0 && c >= 0) {
            t->child[p] = (s8)c;
            t->parent[c] = (s8)p;
            t->next[c] = (s8)j;
            t->prev[j] = (s8)c;
            t->parent[j] = t->parent[c];
            t->child[j] = -1;
        }
    }
}

Vec3 ssb64_skel_translate_scale(const SSB64Skel *sk, const SSB64Tree *t, int joint)
{
    if (!sk->has_translate_scales || (t->anim_word & SSB64_ANIM_TRANSLATE_SCALE) || joint < 0 || joint >= SSB64_JOINTS)
        return v3(1.0F, 1.0F, 1.0F);
    return sk->translate_scale[joint];
}

void ssb64_skel_animate(const SSB64Skel *sk, const SSB64Tree *t, BonePose *pose, const Clip *c, f32 time)
{
    if (!c) return;
    s8 joint_of[SSB64_JOINTS + 1];
    for (int i = 0; i <= SSB64_JOINTS; i++) joint_of[i] = -1;
    for (int j = 0; j < SSB64_JOINTS; j++)
        if (t->present[j] && t->stream[j] >= 0 && t->stream[j] <= SSB64_JOINTS) joint_of[t->stream[j]] = (s8)j;
    for (u16 i = 0; i < c->ntracks; i++) {
        const AnimTrack *tr = &c->tracks[i];
        if (tr->joint > SSB64_JOINTS || joint_of[tr->joint] < 0) continue;
        BonePose *b = &pose[joint_of[tr->joint]];
        f32 v = anim_track_eval(tr, time);
        Vec3 sc = ssb64_skel_translate_scale(sk, t, joint_of[tr->joint]);
        switch (tr->channel) {
        case SM_CH_ROT_X: b->r[0] = v; break;
        case SM_CH_ROT_Y: b->r[1] = v; break;
        case SM_CH_ROT_Z: b->r[2] = v; break;
        case SM_CH_TRA_X: b->t.x = v * sc.x; break;   // (lbCommonPlayTranslateScaledDObjAnim)
        case SM_CH_TRA_Y: b->t.y = v * sc.y; break;
        case SM_CH_TRA_Z: b->t.z = v * sc.z; break;
        case SM_CH_SCA_X: b->s.x = v; break;
        case SM_CH_SCA_Y: b->s.y = v; break;
        case SM_CH_SCA_Z: b->s.z = v; break;
        default: break;
        }
    }
}

void ssb64_joint_matrix(Mat43 *mm, Vec3 t, Vec3 r, Vec3 s)
{
    f32(*m)[3] = mm->m;
    f32 sx = lbCommonSin(r.x), cx = lbCommonCos(r.x);
    f32 sy = lbCommonSin(r.y), cy = lbCommonCos(r.y);
    f32 sz = lbCommonSin(r.z), cz = lbCommonCos(r.z);
    m[0][0] = cy * cz;
    m[0][1] = cy * sz;
    m[0][2] = -sy;
    m[1][0] = (sx * sy * cz) - (cx * sz);
    m[1][1] = (sx * sy * sz) + (cx * cz);
    m[1][2] = sx * cy;
    m[2][0] = (cx * sy * cz) + (sx * sz);
    m[2][1] = (cx * sy * sz) - (sx * cz);
    m[2][2] = cx * cy;
    if (s.x != 1.0F) { m[0][0] *= s.x; m[0][1] *= s.x; m[0][2] *= s.x; }
    if (s.y != 1.0F) { m[1][0] *= s.y; m[1][1] *= s.y; m[1][2] *= s.y; }
    if (s.z != 1.0F) { m[2][0] *= s.z; m[2][1] *= s.z; m[2][2] *= s.z; }
    m[3][0] = t.x;
    m[3][1] = t.y;
    m[3][2] = t.z;
}

// One joint's local matrix as the collision code builds it (TopN from the fighter).
static void local_matrix_sz(const SSB64Skel *sk, const SSB64Tree *t, const BonePose *pose, Vec3 pos, Vec3 rot, f32 size, int j, Mat43 *m)
{
    if (j == SSB64_JOINT_TOPN) ssb64_joint_matrix(m, pos, rot, v3(size, size, size));
    else if (!(t->anim_word & SSB64_ANIM_ANIMLOCKS) && (sk->animlock & (1ull << j)))
        ssb64_joint_matrix(m, sk->rest_t[j], sk->rest_r[j], sk->rest_s[j]);
    else
        ssb64_joint_matrix(m, pose[j].t, v3(pose[j].r[0], pose[j].r[1], pose[j].r[2]), pose[j].s);
}

void ssb64_skel_world(const SSB64Skel *sk, const SSB64Tree *t, const BonePose *pose, Vec3 pos, Vec3 rot, Mat43 *out)
{
    ssb64_skel_world_sz(sk, t, pose, pos, rot, sk->size, out);
}

void ssb64_skel_world_sz(const SSB64Skel *sk, const SSB64Tree *t, const BonePose *pose, Vec3 pos, Vec3 rot, f32 size, Mat43 *out)
{
    local_matrix_sz(sk, t, pose, pos, rot, size, SSB64_JOINT_TOPN, &out[SSB64_JOINT_TOPN]);
    // Parents precede children in tree order: walk the whole tree from TopN.
    int root = SSB64_JOINT_TOPN;
    for (int j = t->child[root]; j >= 0; j = tree_next(t, j, root)) {
        Mat43 local;
        local_matrix_sz(sk, t, pose, pos, rot, size, j, &local);
        mat43_mul(&out[j], &out[t->parent[j]], &local);
    }
}

Vec3 ssb64_skel_point(const SSB64Skel *sk, const SSB64Tree *t, const BonePose *pose, Vec3 pos, Vec3 rot, int joint, Vec3 p)
{
    return ssb64_skel_point_sz(sk, t, pose, pos, rot, sk->size, joint, p);
}

Vec3 ssb64_skel_point_sz(const SSB64Skel *sk, const SSB64Tree *t, const BonePose *pose, Vec3 pos, Vec3 rot, f32 size, int joint, Vec3 p)
{
    for (int j = joint, guard = 0; j >= 0 && guard < SSB64_JOINTS; j = t->parent[j], guard++) {
        Mat43 m;
        local_matrix_sz(sk, t, pose, pos, rot, size, j, &m);
        p = mat43_apply(&m, p);
        if (j == SSB64_JOINT_TOPN) break;
    }
    return p;
}

s32 ssb64_skel_stream_count(const SSB64Skel *sk, u32 word)
{
    SSB64Tree t;
    BonePose pose[SSB64_JOINTS];
    ssb64_skel_init(sk, &t, pose);
    ssb64_skel_set_motion(sk, &t, pose, word);
    s32 n = 0;
    for (int j = 0; j < SSB64_JOINTS; j++) n += t.stream[j] >= 0;
    return n;
}

// The wide rule's neck (sm_wide.h): the rest tree's shape, its joints' heights at the rest pose.
static s32 ssb64_skel_find_neck(const SSB64Skel *sk)
{
    SSB64Tree t;
    BonePose pose[SSB64_JOINTS];
    Mat43 world[SSB64_JOINTS];
    s16 parent[SSB64_JOINTS];
    f32 y[SSB64_JOINTS];
    ssb64_skel_init(sk, &t, pose);
    ssb64_skel_world_sz(sk, &t, pose, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), sk->size, world);
    for (int j = 0; j < SSB64_JOINTS; j++) parent[j] = t.parent[j], y[j] = world[j].m[3][1];
    // (TopN and the three hidden roots above the model are never the neck: the search starts below them)
    t.present[SSB64_JOINT_TOPN] = 0;
    for (int j = 1; j < SSB64_JOINT_COMMON; j++) t.present[j] = 0;
    return sm_wide_find_neck(SSB64_JOINTS, parent, t.present, y);
}

void ssb64_skel_wide(const SSB64Skel *sk, const SSB64Tree *t, Mat43 *world, f32 k, f32 ox, f32 oz)
{
    if (k == 1.0F || sk->neck < 0 || !t->present[sk->neck]) return;
    s16 parent[SSB64_JOINTS];
    u8 head[SSB64_JOINTS];
    for (int j = 0; j < SSB64_JOINTS; j++) parent[j] = t->parent[j];
    sm_wide_head_mask(SSB64_JOINTS, parent, t->present, sk->neck, head);
    const f32 sx = sm_wide_shift(k, ox, world[sk->neck].m[3][0]), sz = sm_wide_shift(k, oz, world[sk->neck].m[3][2]);
    for (int j = 0; j < SSB64_JOINTS; j++) {
        if (!t->present[j]) continue;
        if (head[j]) sm_wide_mat43_head(&world[j], sx, sz);
        else sm_wide_mat43_body(&world[j], k, ox, oz);
    }
}
