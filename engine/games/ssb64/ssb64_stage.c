// ssb64_stage.c — SSB64 ground file -> core Stage (ssb64_stage.h).
//
// ref: ssb64 src/mp/mpcollision.c:mpCollisionInitGroundData and the init passes it calls
// (mpCollisionAllocLinesGetCountTotal, mpCollisionInitLineIDsAll, func_ovl2_800FB04C,
// mpCollisionInitLineTypesAll, func_ovl2_800FB31C, mpCollisionInitYakumonoAll).
//
// SSB64 lines are polylines that share vertices by id. We copy each line's vertices into its own
// contiguous run (StageLine.v0/nverts) and resolve the sharing into StageLine.prev/next here,
// exactly as the game links lines at load time.
#include "ssb64_stage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ssb64_aobj.h"
#include "ssb64_common.h"
#include "ssb64_item.h"
#include "sm_sim.h"

// ref: ssb64 src/mp/mpcollision.c:dMPCollisionGroundFileInfos (file id, header offset per GRKind)
static const struct { u32 file_id, offset; } s_ground_files[SSB64_GR_COUNT_VS] = {
    { llGRCastleMapFileID, llGRCastleMapMapHeader },
    { llGRSectorMapFileID, llGRSectorMapMapHeader },
    { llGRJungleMapFileID, llGRJungleMapMapHeader },
    { llGRZebesMapFileID, llGRZebesMapMapHeader },
    { llGRHyruleMapFileID, llGRHyruleMapMapHeader },
    { llGRYosterMapFileID, llGRYosterMapMapHeader },
    { llGRPupupuMapFileID, llGRPupupuMapMapHeader },
    { llGRYamabukiMapFileID, llGRYamabukiMapMapHeader },
    { llGRInishieMapFileID, llGRInishieMapMapHeader },
    { llGRPupupuSmallMapFileID, llGRPupupuSmallMapMapHeader },
    { llGRPupupuTestMapFileID, llGRPupupuTestMapMapHeader },
    { llGRExplainMapFileID, llGRExplainMapMapHeader },
    { llGRYosterSmallMapFileID, llGRYosterSmallMapMapHeader },
    { llGRMetalMapFileID, llGRMetalMapMapHeader },
    { llGRZakoMapFileID, llGRZakoMapMapHeader },
    { llGRBonus3MapFileID, llGRBonus3MapMapHeader },
    { llGRLastMapFileID, llGRLastMapMapHeader },
};

// SSB64 line types are in the same order as ours: floor, ceiling, right wall, left wall
// (decomp MPLineType; a right wall's normal points +x, mpCollisionGetLRAngle).
_Static_assert(SM_LINE_FLOOR == 0 && SM_LINE_CEIL == 1 && SM_LINE_RWALL == 2 && SM_LINE_LWALL == 3,
               "SSB64 MPLineType order");

// Core surface flags from an SSB64 vertex flag word.
static u32 surf_flags(u16 vf)
{
    u32 f = 0;
    if (vf & SSB64_VERTEX_PASS) f |= SM_SURF_PASS;
    if (vf & SSB64_VERTEX_CLIFF) {
        f |= SM_SURF_LEDGE_R;
        // The left-ledge test alone rejects material 4 (nMPMaterial4) even when CLIFF is set;
        // the right-ledge test does not. ref: ssb64 src/mp/mpprocess.c:mpProcessCheckTestLCliffCollision
        if ((vf & SSB64_VERTEX_MAT_MASK) != 4) f |= SM_SURF_LEDGE_L;
    }
    return f;
}

vaddr32 ssb64_stage_ground_data(int gkind)
{
    if (gkind < 0 || gkind >= SSB64_GR_COUNT_VS) return 0;
    vaddr32 file = ssb64_file_load(s_ground_files[gkind].file_id);
    return file ? file + s_ground_files[gkind].offset : 0;
}

void ssb64_stage_free(Stage *st)
{
    free(st->verts);
    free(st->lines);
    free(st->objects);
    free(st->points);
    memset(st, 0, sizeof *st);
}

// --- the moving collision (ssb64_stage.h) -------------------------------------------------------------------------------

#define GR_LAYER1_DESC (1u * 0x10u)   // MPGroundData.gr_desc[1] (MPGroundDesc: dobjdesc, anim_joints, p_mobjsubs, p_matanim_joints)
#define DOBJDESC_SIZE 0x2Cu
#define DOBJDESC_END 18               // DObjDesc.id ending the array (DOBJ_ARRAY_MAX)

static u32 mem32(const GbiMem *m, u32 v)
{
    const u8 *p = gbi_ptr(m, v, 4);
    return p ? be_u32(p) : 0;
}

// Layer-1 DObj `o`'s translation now (the stream's translation tracks over its DObjDesc's).
static Vec2 yakumono_pos(const GbiMem *m, u32 desc, s32 o, const AMach *am)
{
    const u8 *dd = gbi_ptr(m, mem32(m, desc) + (u32)o * DOBJDESC_SIZE, DOBJDESC_SIZE);
    Vec2 t = { dd ? be_f32(dd + 0x8) : 0.0F, dd ? be_f32(dd + 0xC) : 0.0F };
    ssb64_am_value(am, 4, &t.x);
    ssb64_am_value(am, 5, &t.y);
    return t;
}

// Yakumono `o` of the layer whose MPGroundDesc is at `desc`: false unless its DObj has a joint stream; else its machine
// after the ground's setup play (grDisplayMakeGeometryLayer: gcAddAnimAll, then gcPlayAnimAll once) and where that puts it.
static bool yakumono_start(const GbiMem *m, u32 desc, s32 o, AMach *am, Vec2 *at)
{
    u32 dobjs = mem32(m, desc), joints = mem32(m, desc + 4);
    if (!dobjs || !joints || o < 0) return false;
    for (s32 i = 0; i <= o; i++) {   // (o within the array)
        const u8 *dd = gbi_ptr(m, dobjs + (u32)i * DOBJDESC_SIZE, 4);
        if (!dd || be_s32(dd) == DOBJDESC_END) return false;
    }
    u32 stream = mem32(m, joints + 4u * (u32)o);
    if (!stream) return false;
    ssb64_am_init(am, stream, false);
    ssb64_am_step(m, am);
    *at = yakumono_pos(m, desc, o, am);
    return true;
}

#define SSB64_YAKU_MAX 8
typedef struct SSB64GrState {
    u8 init, n;
    u8 obj[SSB64_YAKU_MAX];   // the stage object (yakumono id) of each machine
    AMach am[SSB64_YAKU_MAX];
} SSB64GrState;
_Static_assert(sizeof(SSB64GrState) <= SM_STAGE_GAME_BYTES, "StageState.game holds SSB64's ground state");

// ref: src/mp/mpcollision.c:mpCollisionPlayYakumonoAnim (each moving yakumono's frame: the stream played, the move
// kept as its speed, the flags' change as Hidden / Show)
void ssb64_stage_step(World *w)
{
    const MatchAssets *a = world_assets(w);
    u32 desc = a->game_words[SM_GAME_SSB64][SSB64_WORD_GR_LAYER1];
    const DataArena *ar = world_data(w, SM_GAME_SSB64);
    if (desc && ar->mem) {
        GbiMem gm = { ar->mem, ar->base, ar->used };
        SSB64GrState *g = (SSB64GrState *)w->stage.game;
        if (!g->init) {
            g->init = 1;
            for (s32 o = 0; o < w->stage.nobjects && g->n < SSB64_YAKU_MAX; o++) {
                Vec2 t;
                if (!yakumono_start(&gm, desc, o, &g->am[g->n], &t)) continue;
                g->obj[g->n++] = (u8)o;
            }
        }
        for (s32 k = 0; k < g->n; k++) {
            AMach *am = &g->am[k];
            StageObject *ob = &w->stage.obj[g->obj[k]];
            u16 was = am->dflags;
            ssb64_am_step(&gm, am);
            Vec2 t = yakumono_pos(&gm, desc, g->obj[k], am);
            ob->vel = (Vec2){ t.x - ob->offset.x, t.y - ob->offset.y };
            ob->offset = t;
            if (!was && am->dflags) ob->flags |= SM_OBJ_OFF;
            else if (was && !am->dflags) ob->flags &= ~(u32)SM_OBJ_OFF;
        }
    }
    ssb64_item_step(w);   // the item appear actor
}

#define FAIL(...) do { snprintf(err, errlen, __VA_ARGS__); ssb64_stage_free(st); free(first_vid); free(last_vid); return 1; } while (0)

int ssb64_stage_load(Stage *st, int gkind, char *err, size_t errlen)
{
    s32 *first_vid = NULL, *last_vid = NULL;
    memset(st, 0, sizeof *st);
    if (gkind < 0 || gkind >= SSB64_GR_COUNT_VS) FAIL("ground kind %d not supported", gkind);

    vaddr32 file = ssb64_file_load(s_ground_files[gkind].file_id);
    if (!file) FAIL("could not load ground file 0x%X", (unsigned)s_ground_files[gkind].file_id);
    DataPtr gd = ssb64_data(file + s_ground_files[gkind].offset);
    DataPtr geo = ssb64_data(MPGroundData_map_geometry_v(gd));
    if (!geo) FAIL("ground %d has no collision data", gkind);

    DataPtr vdata = ssb64_data(MPGeometryData_vertex_data_v(geo));
    DataPtr vids = ssb64_data(MPGeometryData_vertex_id_v(geo));
    DataPtr vlinks = ssb64_data(MPGeometryData_vertex_links_v(geo));
    DataPtr linfo = ssb64_data(MPGeometryData_line_info_v(geo));
    s32 ngroups = MPGeometryData_yakumono_count(geo);

    // Pass 1: count lines and objects. Line ids are group_id + k (mpCollisionInitLineIDsAll).
    s32 nlines = 0, nobjects = 0, nverts = 0;
    for (s32 g = 0; g < ngroups; g++) {
        DataPtr li = linfo + g * MPLineInfo_SIZE;
        s32 yid = MPLineInfo_yakumono_id(li);
        if (yid + 1 > nobjects) nobjects = yid + 1;
        for (s32 k = 0; k < SM_LINE_KIND_COUNT; k++) {
            DataPtr ld = li + MPLineInfo_line_data_OFF + k * MPLineData_SIZE;
            s32 end = MPLineData_group_id(ld) + MPLineData_line_count(ld);
            if (end > nlines) nlines = end;
        }
    }
    st->game = "ssb64";
    st->nlines = nlines;
    st->nobjects = nobjects;
    st->lines = calloc((size_t)(nlines ? nlines : 1), sizeof *st->lines);
    st->objects = calloc((size_t)(nobjects ? nobjects : 1), sizeof *st->objects);
    first_vid = malloc(sizeof(s32) * (size_t)(nlines ? nlines : 1));
    last_vid = malloc(sizeof(s32) * (size_t)(nlines ? nlines : 1));
    if (!st->lines || !st->objects || !first_vid || !last_vid) FAIL("out of memory");
    for (s32 l = 0; l < nlines; l++) st->lines[l].kind = 0xFF;
    for (s32 o = 0; o < nobjects; o++) st->objects[o].binding = o; // yakumono DObj index

    for (s32 g = 0; g < ngroups; g++) {
        DataPtr li = linfo + g * MPLineInfo_SIZE;
        s32 yid = MPLineInfo_yakumono_id(li);
        for (s32 k = 0; k < SM_LINE_KIND_COUNT; k++) {
            DataPtr ld = li + MPLineInfo_line_data_OFF + k * MPLineData_SIZE;
            for (s32 id = MPLineData_group_id(ld), n = 0; n < MPLineData_line_count(ld); n++, id++) {
                if (st->lines[id].kind != 0xFF) FAIL("line %d listed twice", id);
                DataPtr vl = vlinks + id * MPVertexLinks_SIZE;
                s32 nv = MPVertexLinks_vertex2(vl);
                if (nv < 2) FAIL("line %d has %d vertices", id, nv);
                st->lines[id].kind = (u8)k;
                st->lines[id].object = yid;
                st->lines[id].nverts = nv;
                nverts += nv;
            }
        }
    }
    for (s32 l = 0; l < nlines; l++)
        if (st->lines[l].kind == 0xFF) FAIL("line id %d unused (ids not contiguous)", l);

    // Pass 2: vertices, copied per line.
    st->nverts = nverts;
    st->verts = calloc((size_t)nverts, sizeof *st->verts);
    if (!st->verts) FAIL("out of memory");
    for (s32 l = 0, v = 0; l < nlines; l++) {
        StageLine *ln = &st->lines[l];
        DataPtr vl = vlinks + l * MPVertexLinks_SIZE;
        s32 v1 = MPVertexLinks_vertex1(vl);
        ln->v0 = v;
        for (s32 i = 0; i < ln->nverts; i++, v++) {
            s32 vid = be_u16(vids + 2 * (v1 + i));
            DataPtr vd = vdata + vid * MPVertexData_SIZE;
            u16 vf = MPVertexData_vertex_flags(vd);
            st->verts[v].pos.x = (f32)MPVertexData_pos_x(vd);
            st->verts[v].pos.y = (f32)MPVertexData_pos_y(vd);
            st->verts[v].flags = surf_flags(vf);
            st->verts[v].material = vf & SSB64_VERTEX_MAT_MASK;
            st->verts[v].game_flags = vf;
            if (i == 0) first_vid[l] = vid;
            if (i == ln->nverts - 1) last_vid[l] = vid;
        }
    }

    // Links: lines sharing an end vertex id; the last match in id order wins. Floors/ceilings
    // stored right-to-left and walls stored top-to-bottom swap ends so prev is always the
    // low end. ref: ssb64 src/mp/mpcollision.c:func_ovl2_800FB31C
    for (s32 i = 0; i < nlines; i++) {
        s32 at_first = -1, at_last = -1;
        for (s32 j = 0; j < nlines; j++) {
            if (i == j) continue;
            if (first_vid[i] == first_vid[j] || first_vid[i] == last_vid[j]) at_first = j;
            if (last_vid[i] == first_vid[j] || last_vid[i] == last_vid[j]) at_last = j;
        }
        StageLine *ln = &st->lines[i];
        Vec2 a = st->verts[ln->v0].pos, b = st->verts[ln->v0 + ln->nverts - 1].pos;
        bool reversed = (ln->kind == SM_LINE_FLOOR || ln->kind == SM_LINE_CEIL) ? (b.x < a.x) : (b.y < a.y);
        ln->prev = reversed ? at_last : at_first;
        ln->next = reversed ? at_first : at_last;
    }

    // Map objects: spawn points and the like. ref: mpCollisionGetPlayerMapObjPosition
    s32 nobj = MPGeometryData_mapobj_count(geo);
    DataPtr mobjs = nobj ? ssb64_data(MPGeometryData_mapobjs_v(geo)) : NULL;
    st->npoints = nobj;
    st->points = calloc((size_t)(nobj ? nobj : 1), sizeof *st->points);
    if (!st->points) FAIL("out of memory");
    for (s32 i = 0; i < nobj; i++) {
        DataPtr mo = mobjs + i * MPMapObjData_SIZE;
        StagePoint *p = &st->points[i];
        s32 kind = MPMapObjData_mapobj_kind(mo);
        p->pos = v3((f32)MPMapObjData_pos_x(mo), (f32)MPMapObjData_pos_y(mo), 0.0F);
        p->game_kind = kind;
        if (kind >= SSB64_MAPOBJ_PLAYER1 && kind <= SSB64_MAPOBJ_PLAYER4) {
            p->kind = SM_POINT_SPAWN;
            p->index = kind - SSB64_MAPOBJ_PLAYER1;
        } else if (kind == SSB64_MAPOBJ_REBIRTH) {
            p->kind = SM_POINT_RESPAWN;
        } else if (kind == SSB64_MAPOBJ_ITEM) {
            p->kind = SM_POINT_ITEM;
        } else {
            p->kind = SM_POINT_OTHER;
        }
    }

    // Blast zones are map_bound_* (ref: ftCommonDeadCheckInterruptCommon); camera bounds as stored.
    st->blast.left = MPGroundData_map_bound_left(gd);
    st->blast.right = MPGroundData_map_bound_right(gd);
    st->blast.top = MPGroundData_map_bound_top(gd);
    st->blast.bottom = MPGroundData_map_bound_bottom(gd);
    st->camera.left = MPGroundData_camera_bound_left(gd);
    st->camera.right = MPGroundData_camera_bound_right(gd);
    st->camera.top = MPGroundData_camera_bound_top(gd);
    st->camera.bottom = MPGroundData_camera_bound_bottom(gd);

    // Geometry extent (mpCollisionInitYakumonoAll's static bounds; objects start at rest).
    st->bounds.left = st->bounds.bottom = 65536.0F;
    st->bounds.right = st->bounds.top = -65536.0F;
    for (s32 v = 0; v < nverts; v++) {
        Vec2 p = st->verts[v].pos;
        if (p.x < st->bounds.left) st->bounds.left = p.x;
        if (p.x > st->bounds.right) st->bounds.right = p.x;
        if (p.y < st->bounds.bottom) st->bounds.bottom = p.y;
        if (p.y > st->bounds.top) st->bounds.top = p.y;
    }

    // The moving collision's first frame: the objects start where the ground's setup play left their DObjs.
    {
        vaddr32 gdv = file + s_ground_files[gkind].offset;
        GbiMem gm = { ssb64_ptr(file), file, ssb64_file_size(s_ground_files[gkind].file_id) };
        for (s32 o = 0; o < nobjects; o++) {
            Vec2 t;
            AMach am;
            if (yakumono_start(&gm, gdv + GR_LAYER1_DESC, o, &am, &t)) st->objects[o].offset = t;
        }
    }

    stage_finalize(st);
    free(first_vid);
    free(last_vid);
    return 0;
}

// ref: ssb64 src/mp/mpprocess.c (mpProcessUpdateMain: 250-unit sub-steps; mpProcessCheckTest*Cliff*:
// 800-unit ledge reach) and src/mp/mpcommon.c (mpCommonCheckSetFighterCliffEdge: teeter snap 40 in
// from the edge unless the stick pushes 60 over it; mpCommonRunFighterSpecialCollisions: a
// ceiling hit at vel_air.y >= 30 is a heavy (bonk) hit).
const EnvRules ssb64_env_rules = SSB64_ENV_RULES;

// ref: src/mp/mpcollision.c dMPCollisionMaterialFrictions: 4 normal, 3 and 2 slippery (1, 2, 4, 5), 1 ice (3)
u32 ssb64_material_out(u32 native)
{
    switch (native & 15u) {
    case 3: return SM_MAT_ICE;
    case 1: case 2: case 4: case 5: return SM_MAT_SLIPPERY;
    default: return SM_MAT_NORMAL;
    }
}

u32 ssb64_material_in(u32 shared) { return shared == SM_MAT_ICE ? 3u : shared == SM_MAT_SLIPPERY ? 4u : 0u; }
