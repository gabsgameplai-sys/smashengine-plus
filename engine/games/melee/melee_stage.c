// melee_stage.c — see melee_stage.h.
#include "melee_stage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_dat.h"
#include "melee_game.h"
#include "melee_ground.h"

// stkind: the stage's StKind (gr/stage.c stage_id_map's index), the row of its grGroundParam.stage_params (Ground_801C28CC)
static const struct { const char *name, *file; s32 stkind; } kStages[] = {
    { "last", "GrNLa.dat", 32 }, { "battle", "GrNBa.dat", 31 }, { "story", "GrSt.dat", 8 },
    { "izumi", "GrIz.dat", 2 }, { "pstadium", "GrPs.dat", 3 }, { "oldpupupu", "GrOp.dat", 28 },
    { "kongo", "GrKg.dat", 5 }, { "pura", "GrPu.dat", 23 },
    { "corneria", "GrCn.dat", 7 }, { "garden", "GrGd.dat", 12 },
};

s32 melee_stage_count(void) { return SM_ARRAY_COUNT(kStages); }
const char *melee_stage_name(s32 i) { return i >= 0 && i < SM_ARRAY_COUNT(kStages) ? kStages[i].name : NULL; }
s32 melee_stage_stkind(s32 i) { return i >= 0 && i < SM_ARRAY_COUNT(kStages) ? kStages[i].stkind : -1; }
const char *melee_stage_file(s32 i) { return i >= 0 && i < SM_ARRAY_COUNT(kStages) ? kStages[i].file : NULL; }
s32 melee_stage_index(const char *name)
{
    for (s32 i = 0; i < SM_ARRAY_COUNT(kStages); i++)
        if (!strcmp(kStages[i].name, name)) return i;
    return -1;
}

enum { GROUP_FLOOR, GROUP_CEIL, GROUP_RWALL, GROUP_LWALL, GROUP_DYNAMIC, GROUP_COUNT };

void melee_stage_free(Stage *st)
{
    free(st->verts);
    free(st->lines);
    free(st->objects);
    free(st->points);
    memset(st, 0, sizeof *st);
}

// --- general points (ref: gr/ground.c Ground_801C34AC, Ground_801C2D24) -----------------------

#define JOBJ_INSTANCE 0x1000u
#define MAX_POINT_JOINTS 512

typedef struct PointTree {
    s32 n;
    s16 parent[MAX_POINT_JOINTS];
    BonePose pose[MAX_POINT_JOINTS];
} PointTree;

// Depth-first over an HSD_Joint tree (the order Ground_801C34AC counts joints in).
static void point_walk(const DataArena *a, DataAddr j, s16 parent, PointTree *t)
{
    for (; j && t->n < MAX_POINT_JOINTS; j = be_u32(data_ptr(a, j) + 0xC)) {
        const u8 *p = data_ptr(a, j);
        s16 me = (s16)t->n++;
        u32 flags = be_u32(p + 0x4);
        BonePose *b = &t->pose[me];
        memset(b, 0, sizeof *b);
        t->parent[me] = parent;
        b->r[0] = be_f32(p + 0x14);
        b->r[1] = be_f32(p + 0x18);
        b->r[2] = be_f32(p + 0x1C);
        b->s = v3(be_f32(p + 0x20), be_f32(p + 0x24), be_f32(p + 0x28));
        b->t = v3(be_f32(p + 0x2C), be_f32(p + 0x30), be_f32(p + 0x34));
        b->flags = (flags & MELEE_JOBJ_CLASSICAL_SCALE) ? MELEE_BONE_CLASSICAL : 0;
        DataAddr child = be_u32(p + 0x8);
        if (child && !(flags & JOBJ_INSTANCE)) point_walk(a, child, me, t);
    }
}

// The world positions of general points 0x94..0x98 (ids from map_head's entries: pairs of joint
// index and point id over each entry's joint tree, at rest), and the players' spawn (ids 0..3) and
// rebirth points (4..7; ref: gr/ground.c Ground_801C2D24; gm/gmvs.c reads the spawn points through
// Stage_80224E64, ft/ft_0D4D.c the rebirth platform's through Stage_80224E38, id player + 4).
// Every map GObj's joint tree hangs under a joint scaled by grGroundParam.y (gr/ground.c:
// Ground_GetStageGObj's get_jobj_inline), so the points are scaled as the collision is (Battlefield
// 0.8, Yoshi's Story 0.7, Fountain of Dreams 0.75; claim melee.stage.point_scale).
static Vec3 v3_scale(Vec3 v, f32 s) { return v3(v.x * s, v.y * s, v.z * s); }
static void load_ranges(const DataArena *a, const MeleeDat *d, f32 scale, Stage *st)
{
    DataAddr mh = melee_dat_root(d, "map_head");
    if (!mh) return;
    const u8 *h = data_ptr(a, mh);
    DataAddr entries = be_u32(h + 0x0);
    s32 n = be_s32(h + 0x4);
    Vec3 pt[5], player[8], item[0x15];
    bool have[5] = { false }, have_player[8] = { false }, have_item[0x15] = { false };
    PointTree *t = calloc(1, sizeof *t);
    for (s32 i = 0; i < n && entries; i++) {
        const u8 *e = data_ptr(a, entries + 12u * (u32)i);
        DataAddr joint = be_u32(e + 0x0), pairs = be_u32(e + 0x4);
        s32 np = be_s32(e + 0x8);
        if (!joint || !pairs) continue;
        t->n = 0;
        point_walk(a, joint, -1, t);
        Skeleton sk = { 0 };
        s16 *par = t->parent;
        sk.njoints = (u16)t->n;
        sk.parent = par;
        for (s32 k = 0; k < np; k++) {
            s16 idx = be_s16(data_ptr(a, pairs + 4u * (u32)k)), id = be_s16(data_ptr(a, pairs + 4u * (u32)k + 2));
            if (idx < 0 || idx >= t->n) continue;
            if (id >= 0 && id < 8 && !have_player[id]) {
                player[id] = v3_scale(mskel_world_pos(&sk, t->pose, (u16)idx), scale);
                have_player[id] = true;
                continue;
            }
            // the item spots (general points 0x7F .. 0x93: Stage_80224FDC), at rest (divergence melee.item.spots-at-rest)
            if (id >= 0x7F && id < 0x7F + 0x15) {
                if (!have_item[id - 0x7F]) item[id - 0x7F] = v3_scale(mskel_world_pos(&sk, t->pose, (u16)idx), scale);
                have_item[id - 0x7F] = true;
                continue;
            }
            if (id < 0x94 || id > 0x98) continue;
            pt[id - 0x94] = v3_scale(mskel_world_pos(&sk, t->pose, (u16)idx), scale);
            have[id - 0x94] = true;
        }
    }
    free(t);
    s32 np = 0;
    for (int i = 0; i < 8; i++) np += have_player[i];
    for (int i = 0; i < 0x15; i++) np += have_item[i];
    if (np) {
        st->points = calloc((size_t)np, sizeof *st->points);
        for (int i = 0; i < 8; i++) {
            if (!have_player[i]) continue;
            StagePoint *p = &st->points[st->npoints++];
            p->pos = player[i];
            p->kind = i < 4 ? SM_POINT_SPAWN : SM_POINT_RESPAWN;
            p->index = i & 3;
            p->game_kind = i;
        }
        for (int i = 0; i < 0x15; i++) {   // (after the players': found by kind and id, melee_itco.c item_spot)
            if (!have_item[i]) continue;
            st->points[st->npoints++] = (StagePoint){ .pos = item[i], .kind = SM_POINT_ITEM, .index = i, .game_kind = 0x7F + i };
        }
    }
    // Ground_801C39C0: bounds relative to the centre, which is the camera's offset; without the
    // three points the game uses a dummy range ("use dummy CamRange", the default case: Pokemon
    // Stadium has no 0x94) centred on the origin
    Vec3 c = { 0.0F, 0.0F, 0.0F };
    if (have[0] && have[1] && have[2]) {
        // (cam_x_offset, cam_y_offset: kept as a point for the camera, MELEE_POINT_CAMERA_CENTRE)
        c = pt[0];
        Vec3 p = pt[1], q = pt[2];
        StagePoint *pts = realloc(st->points, (size_t)(st->npoints + 1) * sizeof *pts);
        if (pts) {
            st->points = pts;
            pts[st->npoints++] = (StagePoint){ .pos = c, .kind = SM_POINT_OTHER, .index = -1, .game_kind = MELEE_POINT_CAMERA_CENTRE };
        }
        f32 l = p.x < q.x ? p.x - c.x : q.x - c.x, r = p.x < q.x ? q.x - c.x : p.x - c.x;
        f32 b = p.y < q.y ? p.y - c.y : q.y - c.y, tp = p.y < q.y ? q.y - c.y : p.y - c.y;
        // Stage_GetCamBounds*Offset add the offset back
        st->camera = (StageRect){ l + c.x, r + c.x, tp + c.y, b + c.y };
    } else {
        st->camera = (StageRect){ -170.0F, 170.0F, 120.0F, -60.0F };
    }
    {
        if (have[3] && have[4]) {
            // Ground_801C3BB4, then Stage_GetBlastZone*Offset
            Vec3 u = pt[3], v = pt[4];
            f32 bl = u.x < v.x ? u.x - c.x : v.x - c.x, br = u.x < v.x ? v.x - c.x : u.x - c.x;
            f32 bb = u.y < v.y ? u.y - c.y : v.y - c.y, bt = u.y < v.y ? v.y - c.y : u.y - c.y;
            st->blast = (StageRect){ bl + c.x, br + c.x, bt + c.y, bb + c.y };
        }
    }
}

// The collision joint (MapCollData.joints: MapJoint ranges[5] {start, count}, 0x28 bytes) holding a line.
static s32 line_joint(const DataArena *a, DataAddr joints, s32 njoints, s32 line)
{
    for (s32 j = 0; j < njoints; j++) {
        const u8 *mj = data_ptr(a, joints + 0x28u * (u32)j);
        for (int g = 0; g < GROUP_COUNT; g++) {
            s16 st = be_s16(mj + 4 * g), n = be_s16(mj + 4 * g + 2);
            if (line >= st && line < st + n) return j;
        }
    }
    return -1;
}

// Which stages move their collision (melee_ground.h), and Pokemon Stadium's form files
// (grpstadium.c datfiles[]: fire, grass, water, rock).
static s32 stage_kind(const char *name)
{
    if (!strcmp(name, "izumi")) return MELEE_GR_IZUMI;
    if (!strcmp(name, "story")) return MELEE_GR_STORY;
    if (!strcmp(name, "pstadium")) return MELEE_GR_PSTADIUM;
    if (!strcmp(name, "last")) return MELEE_GR_LAST;
    if (!strcmp(name, "kongo")) return MELEE_GR_KONGO;
    if (!strcmp(name, "pura")) return MELEE_GR_PURA;
    if (!strcmp(name, "corneria")) return MELEE_GR_CORNERIA;
    if (!strcmp(name, "garden")) return MELEE_GR_GARDEN;
    return MELEE_GR_STATIC;
}
static const char *const kPsDats[MELEE_GR_EXTRA_DATS] = { "GrPs1.dat", "GrPs2.dat", "GrPs3.dat", "GrPs4.dat" };

int melee_stage_load(Stage *st, const char *name, char *err, size_t errlen)
{
    return melee_stage_load_src(st, name, NULL, NULL, err, errlen);
}

int melee_stage_load_src(Stage *st, const char *name, struct MeleeStageSrc *src, DataAddr *grparam, char *err,
                         size_t errlen)
{
    const char *file = NULL;
    for (int i = 0; i < SM_ARRAY_COUNT(kStages); i++)
        if (!strcmp(kStages[i].name, name)) file = kStages[i].file;
    if (!file) {
        snprintf(err, errlen, "stage %s not supported", name);
        return 1;
    }
    u32 size;
    u8 *buf = melee_read_file(file, &size);
    if (!buf) {
        snprintf(err, errlen, "%s not on the disc", file);
        return 1;
    }
    DataArena *a = melee_arena();
    MeleeDat d;
    bool ok = melee_dat_load(a, buf, size, &d);
    free(buf);
    DataAddr cd = ok ? melee_dat_root(&d, "coll_data") : 0;
    if (!cd) {
        snprintf(err, errlen, "%s has no coll_data", file);
        return 1;
    }
    DataAddr gp = melee_dat_root(&d, "grGroundParam");
    f32 scale = gp ? be_f32(data_ptr(a, gp)) : 1.0F;   // ref: ground.c:Ground_801C0498
    s32 kind = stage_kind(name);
    if (grparam) *grparam = gp;

    // MapCollData: verts, vert_count, lines, line_count, ranges[5] {s16 start, count}, joints, joint_count
    const u8 *p = data_ptr(a, cd);
    DataAddr verts = be_u32(p + 0x0), lines = be_u32(p + 0x8);
    s32 nlines = be_s32(p + 0xC);
    s16 rstart[GROUP_COUNT], rcount[GROUP_COUNT];
    for (int g = 0; g < GROUP_COUNT; g++) {
        rstart[g] = be_s16(p + 0x10 + 4 * g);
        rcount[g] = be_s16(p + 0x12 + 4 * g);
    }
    DataAddr joints = be_u32(p + 0x24);
    s32 njoints = joints ? be_s32(p + 0x28) : 0;
    if (njoints < 1) njoints = 1;

    // Objects: one per collision joint (object j = joint j), then, on a stage that moves them, one per
    // dynamic line (their kind follows their slope, so each is switched on and off alone:
    // mpJointUpdateDynamics), then, on Pokemon Stadium, one for the two walls it switches one by one
    // (grStadium_801D13E0: lines 0x55 and 0x6F, mpLib_80057528 / mpLib_800575B0). Every object's
    // binding is its collision joint. Then, on Poke Floats, one per line using a vertex the stage places
    // one by one (melee_gr_vertex_placed).
    s32 dyn_start = rstart[GROUP_DYNAMIC], dyn_count = !melee_gr_moves(kind) ? 0 : rcount[GROUP_DYNAMIC];
    s32 dyn_obj = njoints, line_obj = kind == MELEE_GR_PSTADIUM ? njoints + dyn_count : -1;
    s32 own_obj = njoints + dyn_count + (line_obj >= 0 ? 1 : 0), own_count = 0;
    u8 *own_be = NULL;
    for (s32 l = 0; kind == MELEE_GR_PURA && l < nlines; l++) {
        if (l >= dyn_start && l < dyn_start + dyn_count) continue;
        const u8 *ml = data_ptr(a, lines + 0x10 * (u32)l);
        if (!melee_gr_vertex_placed(kind, be_u16(ml)) && !melee_gr_vertex_placed(kind, be_u16(ml + 2))) continue;
        own_be = realloc(own_be, 2 * (size_t)(own_count + 1));
        own_be[2 * own_count] = (u8)(l >> 8);
        own_be[2 * own_count + 1] = (u8)l;
        own_count++;
    }
    memset(st, 0, sizeof *st);
    st->game = "melee";
    st->nlines = nlines;
    st->nverts = 2 * nlines;
    st->nobjects = !melee_gr_moves(kind) ? 1 : own_obj + own_count;
    st->lines = calloc((size_t)nlines, sizeof *st->lines);
    st->verts = calloc((size_t)st->nverts, sizeof *st->verts);
    st->objects = calloc((size_t)st->nobjects, sizeof *st->objects);
    for (s32 o = 0; o < st->nobjects; o++) st->objects[o].binding = o < njoints && melee_gr_moves(kind) ? o : -1;
    for (s32 l = 0; l < nlines; l++) {
        const u8 *ml = data_ptr(a, lines + 0x10 * (u32)l);   // MapLine
        u16 v0 = be_u16(ml + 0x0), v1 = be_u16(ml + 0x2);
        s16 prev0 = be_s16(ml + 0x4), next0 = be_s16(ml + 0x6);
        u16 hi = be_u16(ml + 0xC), lo = be_u16(ml + 0xE);
        s32 group = GROUP_DYNAMIC;
        for (int g = 0; g < GROUP_COUNT; g++)
            if (l >= rstart[g] && l < rstart[g] + rcount[g]) group = g;
        bool dynamic = group == GROUP_DYNAMIC && dyn_count > 0;
        if (group == GROUP_DYNAMIC) group = (hi & 1) ? GROUP_FLOOR : (hi & 2) ? GROUP_CEIL : (hi & 4) ? GROUP_RWALL : GROUP_LWALL;
        // a dynamic line switched by its slope (lo_flags 0x400) exists only as a floor
        if (dynamic && (lo & MELEE_LINE_DYN_FLOOR)) group = GROUP_FLOOR;
        u8 lkind = group == GROUP_FLOOR ? SM_LINE_FLOOR : group == GROUP_CEIL ? SM_LINE_CEIL
                   : group == GROUP_RWALL ? SM_LINE_RWALL : SM_LINE_LWALL;
        StageLine *ln = &st->lines[l];
        ln->v0 = 2 * l;
        ln->nverts = 2;
        ln->kind = lkind;
        s32 j = !melee_gr_moves(kind) ? 0 : line_joint(a, joints, njoints, l);
        ln->object = j < 0 ? 0 : j;
        if (dynamic) {
            ln->object = dyn_obj + (l - dyn_start);
            st->objects[ln->object].binding = j;
        } else if (line_obj >= 0 && (l == 0x55 || l == 0x6F)) {
            ln->object = line_obj;
            st->objects[line_obj].binding = j;
        }
        for (s32 k = 0; k < own_count; k++)
            if (((s32)own_be[2 * k] << 8 | own_be[2 * k + 1]) == l) {
                ln->object = own_obj + k;
                st->objects[own_obj + k].binding = j;
            }
        const u8 *pv0 = data_ptr(a, verts + 8 * v0), *pv1 = data_ptr(a, verts + 8 * v1);
        Vec2 a0 = { scale * be_f32(pv0), scale * be_f32(pv0 + 4) };
        Vec2 a1 = { scale * be_f32(pv1), scale * be_f32(pv1 + 4) };
        st->verts[2 * l].pos = a0;
        st->verts[2 * l + 1].pos = a1;
        // hi_flags hold the kind bits; the surface (platform, ledge, material) is lo_flags
        // (ref: mplib.c:mpLineGetFlags, mpLib_80051BA8_Floor). A slope-switched dynamic line is a
        // platform while it's a floor (mpJointUpdateDynamics sets LINE_FLAG_PLATFORM).
        u32 surf = 0;
        if (lo & MELEE_LINE_PLATFORM) surf |= SM_SURF_PASS;
        if (dynamic && (lo & MELEE_LINE_DYN_FLOOR)) surf |= SM_SURF_PASS;
        if (lo & MELEE_LINE_LEDGE) surf |= SM_SURF_LEDGE_L | SM_SURF_LEDGE_R;  // narrowed below
        for (int k = 0; k < 2; k++) {
            st->verts[2 * l + k].flags = surf;
            st->verts[2 * l + k].material = lo & 0xFF;
            st->verts[2 * l + k].game_flags = (u32)hi | ((u32)lo << 16);
        }
        // Core links are by end (low = left for floors and ceilings, bottom for walls); Melee's
        // prev is the line at v0 and next the line at v1. A dynamic floor has v0 on the left
        // whenever it's on.
        bool fc = lkind == SM_LINE_FLOOR || lkind == SM_LINE_CEIL;
        bool v0_low = dynamic ? true : fc ? a0.x <= a1.x : a0.y <= a1.y;
        ln->prev = v0_low ? prev0 : next0;
        ln->next = v0_low ? next0 : prev0;
    }
    // A ledge line is grabbable at an end that doesn't continue into another floor (the game's
    // ledge search takes the line's end on the side the fighter faces, mpLib_80051BA8_Floor).
    for (s32 l = 0; l < nlines; l++) {
        StageLine *ln = &st->lines[l];
        if (ln->kind != SM_LINE_FLOOR) continue;
        for (int k = 0; k < 2; k++) {
            StageVertex *v = &st->verts[ln->v0 + k];
            if (ln->prev >= 0 && st->lines[ln->prev].kind == SM_LINE_FLOOR) v->flags &= ~(u32)SM_SURF_LEDGE_L;
            if (ln->next >= 0 && st->lines[ln->next].kind == SM_LINE_FLOOR) v->flags &= ~(u32)SM_SURF_LEDGE_R;
        }
    }
    stage_finalize(st);
    // The collision geometry's extent (Stage.bounds; the game keeps none: our camera and the
    // match flow's fallback spawn read it).
    for (s32 v = 0; v < st->nverts; v++) {
        Vec2 q = st->verts[v].pos;
        if (!v || q.x < st->bounds.left) st->bounds.left = q.x;
        if (!v || q.x > st->bounds.right) st->bounds.right = q.x;
        if (!v || q.y < st->bounds.bottom) st->bounds.bottom = q.y;
        if (!v || q.y > st->bounds.top) st->bounds.top = q.y;
    }
    load_ranges(a, &d, scale, st);
    // grPura_80211D00: the camera's range is 0.8 of the stage's around its centre (Ground_801C3880..38AC)
    if (kind == MELEE_GR_PURA) {
        Vec2 c = { 0.0F, 0.0F };
        for (s32 i = 0; i < st->npoints; i++)
            if (st->points[i].kind == SM_POINT_OTHER && st->points[i].game_kind == MELEE_POINT_CAMERA_CENTRE)
                c = (Vec2){ st->points[i].pos.x, st->points[i].pos.y };
        st->camera.left = 0.8F * (st->camera.left - c.x) + c.x;
        st->camera.right = 0.8F * (st->camera.right - c.x) + c.x;
        st->camera.top = 0.8F * (st->camera.top - c.y) + c.y;
        st->camera.bottom = 0.8F * (st->camera.bottom - c.y) + c.y;
    }
    // Corneria's map GObjs sit under a root the stage translates by (0, 250) (grCorneria_801DD674's base_y; the collision
    // joints' objects get it from the sim), and the general points follow GObj 0, which the stage moves with it
    // (grCorneria_801E1878): the points, the blast zones, the camera's range and the extent are 250 higher than the dat's.
    // The drift on top (at most +-20) moves the game's blast zones and camera range with the ship; ours stay (melee.corneria.range).
    if (kind == MELEE_GR_CORNERIA) {
        const f32 up = 250.0F;
        for (s32 i = 0; i < st->npoints; i++) st->points[i].pos.y += up;
        st->blast.top += up, st->blast.bottom += up;
        st->camera.top += up, st->camera.bottom += up;
        st->bounds.top += up, st->bounds.bottom += up;
    }
    // ref: grlast.c / grbattle.c (stage_info.unk8C.b4 = 1): each player revives at their own point
    if (!strcmp(name, "last") || !strcmp(name, "battle")) {
        StagePoint *pts = realloc(st->points, (size_t)(st->npoints + 1) * sizeof *pts);
        if (pts) {
            st->points = pts;
            pts[st->npoints++] = (StagePoint){ .kind = SM_POINT_OTHER, .game_kind = MELEE_POINT_REBIRTH_PER_PLAYER };
        }
    }
    // The joints a stage has off at the start: Pokemon Stadium keeps only the main stage (6) and the
    // neutral form (4), and the two pit walls off (grStadium_OnInit, grStadium_801D13E0).
    if (kind == MELEE_GR_PSTADIUM) {
        for (s32 o = 0; o < njoints; o++)
            if (o != 4 && o != 6) st->objects[o].flags |= SM_OBJ_OFF;
        for (s32 o = dyn_obj; o < dyn_obj + dyn_count; o++) st->objects[o].flags |= SM_OBJ_OFF;
        if (line_obj >= 0) st->objects[line_obj].flags |= SM_OBJ_OFF;
    }
    // Kongo Jungle's logs (collision joints 0 and 1) are off until a log floats (grKongo_801D523C)
    if (kind == MELEE_GR_KONGO)
        for (s32 o = 0; o < 2 && o < st->nobjects; o++) st->objects[o].flags |= SM_OBJ_OFF;
    if (src) {
        memset(src, 0, sizeof *src);
        src->kind = kind;
        src->scale = scale;
        src->coll = cd;
        src->map_head = melee_dat_root(&d, "map_head");
        src->yaku = melee_dat_root(&d, "yakumono_param");
        src->quake = melee_dat_root(&d, "quake_model_set");
        src->yaku_all = melee_dat_root(&d, "ALDYakuAll");
        src->itemdata = melee_dat_root(&d, "itemdata");
        src->njoints = njoints;
        src->dyn_start = dyn_start;
        src->dyn_count = dyn_count;
        src->dyn_obj = dyn_obj;
        src->line_obj = line_obj;
        src->own_obj = own_obj;
        src->own_count = own_count;
        src->own_lines = own_count ? data_arena_add(a, own_be, 2 * (u32)own_count) : 0;
        // Pokemon Stadium's forms come from their own files (loaded when a transformation starts,
        // grStadium_801D4548 startLoad; here at match setup, since nothing loads during a match)
        for (int i = 0; kind == MELEE_GR_PSTADIUM && i < MELEE_GR_EXTRA_DATS; i++) {
            u8 *xb = melee_read_file(kPsDats[i], &size);
            MeleeDat xd;
            if (xb && melee_dat_load(a, xb, size, &xd)) src->extra[i] = melee_dat_root(&xd, "map_head");
            free(xb);
            if (!src->extra[i]) {
                snprintf(err, errlen, "%s unreadable", kPsDats[i]);
                return 1;
            }
        }
    }
    free(own_be);
    return 0;
}
