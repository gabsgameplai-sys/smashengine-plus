// melee_anim.c — see melee_anim.h.
//
// Each FigaTrack's key stream is run once through the FObj state machine
// (ref: melee src/sysdolphin/baselib/fobj.c:HSD_FObjInterpretAnim and the FObjLoad*/FObjAnim*
// helpers), with time taken to infinity: every time the machine settles in state 4 ("interpolate
// the loaded segment") the segment's parameters are recorded as a core AnimSeg, like
// ssb64_anim.c records each track change of SSB64's command streams.
#include "melee_anim.h"

#include <stdlib.h>
#include <string.h>

#include "gen/melee_data.h"
#include "melee_dat.h"

// ref: fobj.h HSD_A_OP_*, HSD_A_FRAC_*
enum { OP_NONE, OP_CON, OP_LIN, OP_SPL0, OP_SPL, OP_SLP, OP_KEY };
enum { FRAC_FLOAT = 0 << 5, FRAC_S16 = 1 << 5, FRAC_U16 = 2 << 5, FRAC_S8 = 3 << 5, FRAC_U8 = 4 << 5 };
// FObj flags: 0x20 wait just loaded (LIN recomputes its slope), 0x40 KEY value pending,
// 0x80 KEY value ready to flush.
enum { FL_NEWWAIT = 0x20, FL_KEYPEND = 0x40, FL_KEYFLUSH = 0x80 };
#define AOBJ_LOOP (1u << 29)

// HSD_A_J_* -> AnimChannel (ref: jobj.h, jobj.c:JObjUpdateFunc)
static int track_channel(int obj_type)
{
    static const int map[11] = { -1, SM_CH_ROT_X, SM_CH_ROT_Y, SM_CH_ROT_Z, -1, SM_CH_TRA_X, SM_CH_TRA_Y,
                                 SM_CH_TRA_Z, SM_CH_SCA_X, SM_CH_SCA_Y, SM_CH_SCA_Z };
    return (obj_type >= 1 && obj_type <= 10) ? map[obj_type] : -1;
}

typedef struct FObjSim {
    const u8 *ad, *head, *limit;  // stream cursor, start, end of the archive's data
    u32 length;                   // stream length (FObj.length)
    u8 op, op_intrp, flags, frac_value, frac_slope;
    u32 nb_pack;
    u16 fterm;                    // current wait (u16 in HSD_FObj)
    f32 p0, p1, d0, d1;
    bool overrun;
} FObjSim;

static u8 rd8(FObjSim *f)
{
    if (f->ad >= f->limit) { f->overrun = true; return 0; }
    return *f->ad++;
}

// ref: fobj.c:parseFloat. Multi-byte values in key streams are little-endian.
static f32 parse_float(FObjSim *f, u8 frac)
{
    if (frac == FRAC_FLOAT) {
        u32 d = rd8(f);
        d |= (u32)rd8(f) << 8;
        d |= (u32)rd8(f) << 16;
        d |= (u32)rd8(f) << 24;
        f32 v;
        memcpy(&v, &d, 4);
        return v;
    }
    s32 denom = (s32)(1u << (frac & 0x1F));
    f32 numer;
    switch (frac & 0xE0) {
    case FRAC_S8: numer = (f32)(s8)rd8(f); break;
    case FRAC_U8: numer = (f32)rd8(f); break;
    case FRAC_S16: { u8 lo = rd8(f), hi = rd8(f); numer = (f32)(s16)(u16)(lo | (hi << 8)); break; }
    case FRAC_U16: { u8 lo = rd8(f), hi = rd8(f); numer = (f32)(u16)(lo | (hi << 8)); break; }
    default: return 0.0F;
    }
    return numer / (f32)denom;
}

// ref: fobj.c:parsePackInfo — low nibble op (read separately), bits 4-6 count-1, bit 7 more bytes.
static u32 parse_pack(FObjSim *f)
{
    u8 d = rd8(f);
    u32 n = ((d >> 4) & 7) + 1;
    int shift = 3;
    while (d & 0x80) {
        d = rd8(f);
        n += (u32)(d & 0x7F) << shift;
        shift += 7;
    }
    return n;
}

// ref: fobj.c:parseWait — 7 bits per byte, little-endian groups.
static u32 parse_wait(FObjSim *f)
{
    u32 w = 0;
    int shift = 0;
    u8 d;
    do {
        d = rd8(f);
        w |= (u32)(d & 0x7F) << shift;
        shift += 7;
    } while ((d & 0x80) && shift < 32);
    return w;
}

static bool at_end(const FObjSim *f) { return (u32)(f->ad - f->head) >= f->length || f->overrun; }

// ref: fobj.c:FObjLaunchKeyData
static void launch_key(FObjSim *f)
{
    if (f->flags & FL_KEYPEND) {
        f->op_intrp = f->op;
        f->flags &= (u8)~FL_KEYPEND;
        f->flags |= FL_KEYFLUSH;
        f->p0 = f->p1;
    }
}

// ref: fobj.c:FObjLoadData. Returns the next state (0 stop, 3/4 loaded, 1/2 SLP, 6 end).
static int load_data(FObjSim *f, int st, MeleeClipInfo *info)
{
    if (at_end(f)) return 6;
    f->op_intrp = f->op;
    if (f->nb_pack == 0) {
        f->op = (u8)(*f->ad & 0xF);   // parseOpCode peeks; parsePackInfo consumes the byte
        f->nb_pack = parse_pack(f);
        info->op_count[f->op & 7]++;
    }
    f->nb_pack--;
    int loaded = st == 1 ? 3 : 4;
    switch (f->op) {
    case OP_CON:
    case OP_LIN:
        f->p0 = f->p1;
        f->p1 = parse_float(f, f->frac_value);
        if (f->op_intrp != OP_SLP) { f->d0 = f->d1; f->d1 = 0.0F; }
        return loaded;
    case OP_SPL0:
        f->p0 = f->p1;
        f->d0 = f->d1;
        f->p1 = parse_float(f, f->frac_value);
        f->d1 = 0.0F;
        return loaded;
    case OP_SPL:
        f->p0 = f->p1;
        f->p1 = parse_float(f, f->frac_value);
        f->d0 = f->d1;
        f->d1 = parse_float(f, f->frac_slope);
        return loaded;
    case OP_SLP:
        f->d0 = f->d1;
        f->d1 = parse_float(f, f->frac_slope);
        return st;
    case OP_KEY:
        launch_key(f);
        f->p1 = parse_float(f, f->frac_value);
        f->flags |= FL_KEYPEND;
        return loaded;
    default:
        info->unknown_ops++;
        return 0;
    }
}

typedef struct SegBuf {
    AnimSeg *segs;
    int n, cap;
} SegBuf;

static void push(SegBuf *b, const AnimSeg *s)
{
    if (b->n) {
        AnimSeg *last = &b->segs[b->n - 1];
        // A later update at the same instant replaces the segment; one that only continues
        // the previous segment adds nothing.
        if (last->t_from == s->t_from) { *last = *s; return; }
        if (last->t0 == s->t0 && last->kind == s->kind && last->length_inv == s->length_inv &&
            last->value_base == s->value_base && last->value_target == s->value_target &&
            last->rate_base == s->rate_base && last->rate_target == s->rate_target)
            return;
    }
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 8;
        b->segs = realloc(b->segs, sizeof *b->segs * (size_t)b->cap);
    }
    b->segs[b->n++] = *s;
}

static void push_const(SegBuf *b, f32 t, f32 v)
{
    AnimSeg s = { .t_from = t, .t0 = t, .length_inv = 0.0F, .value_base = v, .value_target = v, .kind = SM_SEG_STEP };
    push(b, &s);
}

// The value FObjUpdateAnim would produce from now on, as a segment active from t_from whose
// clock started at t0. ref: fobj.c:FObjUpdateAnim
static void emit_update(FObjSim *f, SegBuf *b, f32 t_from, f32 t0, MeleeClipInfo *info)
{
    AnimSeg s = { .t_from = t_from, .t0 = t0 };
    switch (f->op_intrp) {
    case OP_KEY:
        if (f->flags & FL_KEYFLUSH) {
            f->flags &= (u8)~FL_KEYFLUSH;
            info->key_flushes++;
            push_const(b, t_from, f->p0);
        }
        return;
    case OP_CON:   // time >= fterm ? p1 : p0 — the core's STEP with the switch at fterm
        s.kind = SM_SEG_STEP;
        s.length_inv = (f32)f->fterm;
        s.value_base = f->p0;
        s.value_target = f->p1;
        break;
    case OP_LIN:   // d0 * time + p0, d0 recomputed on the first update after a wait loads
        if (f->flags & FL_NEWWAIT) {
            f->flags &= (u8)~FL_NEWWAIT;
            if (f->fterm != 0) f->d0 = (f->p1 - f->p0) / (f32)f->fterm;
            else { f->d0 = 0.0F; f->p0 = f->p1; }
        }
        s.kind = SM_SEG_LINEAR;
        s.value_base = f->p0;
        s.rate_base = f->d0;
        s.value_target = f->p1;
        break;
    case OP_SPL0: case OP_SPL: case OP_SLP:
        if (f->fterm == 0) { push_const(b, t_from, f->p1); return; }
        s.kind = SM_SEG_CUBIC;
        s.length_inv = (f32)(1.0 / (double)f->fterm);   // splGetHelmite(1.0 / fterm, ...)
        s.value_base = f->p0;
        s.value_target = f->p1;
        s.rate_base = f->d0;
        s.rate_target = f->d1;
        break;
    default:
        // op_intrp NONE: the game hands JObjUpdateFunc an uninitialised value. Only a stream
        // with a single key reaches this; hold that key.
        info->none_interp++;
        push_const(b, t_from, f->p1);
        return;
    }
    push(b, &s);
}

// Run one FigaTrack's stream. Times are clip frames: FObj time = clip frame + startframe.
// Returns the clip time at which the last key is reached.
static f32 run_track(FObjSim *f, s32 startframe, SegBuf *b, MeleeClipInfo *info)
{
    f32 T = (f32)-startframe;     // clip time at which the current segment starts
    f32 passed = 0.0F;            // HSD_FObjInterpretAnim's local `fterm`: the wait of the last
                                  // segment passed; state 6 adds it back to the clock
    int st = 1;
    for (int guard = 0; guard < 1 << 20; guard++) {
        switch (st) {
        case 1: case 2:
            st = load_data(f, st, info);
            break;
        case 3:
            if (f->flags & FL_KEYFLUSH) emit_update(f, b, T, T, info);
            if (at_end(f)) { st = 6; break; }
            f->fterm = (u16)parse_wait(f);         // ref: fobj.c:FObjLoadWait
            f->flags |= FL_NEWWAIT;
            st = 2;
            break;
        case 4:
            // The loaded segment is live for fobj time in [0, fterm); a zero wait is skipped.
            if (f->fterm > 0) {
                emit_update(f, b, T, T, info);
                T += (f32)f->fterm;
            }
            passed = (f32)f->fterm;
            st = 3;
            break;
        case 6:
            // End of stream: the segment in the registers keeps evaluating with its clock
            // restored (time += fterm), past its end. If the stream ended on a wait, that wait
            // replaced fterm while p0/p1/d0/d1 stayed.
            launch_key(f);
            emit_update(f, b, T, T - passed, info);
            if (f->overrun) info->overruns++;
            return T;
        default:   // 0: invalid op, the FObj stops and the joint keeps its last value
            if (f->overrun) info->overruns++;
            return T;
        }
    }
    return T;
}

u32 melee_anim_node_map(const DataArena *a, DataAddr opt_parts, u32 parts_num, u32 anim_flags, u16 *node_joint,
                        u32 max)
{
    u32 bits = (anim_flags >> 9) & 0x1FFF;   // Fighter.x594_bits
    const u8 *opt = opt_parts ? data_ptr(a, opt_parts) : NULL;
    s32 nopt = opt ? Fighter_804D6540_t_x4(opt) : 0;
    u32 n = 0;
    for (u32 j = 0; j < parts_num && n < max; j++) {
        u32 bit = 0;   // ref: ftparts.c:ftParts_8007506C
        for (s32 i = 0; i < nopt && i < 32; i++) {
            const u8 *e = data_ptr(a, Fighter_804D6540_t_x0_v(opt) + (u32)i * Fighter_804D6540_x0_t_SIZE);
            if (Fighter_804D6540_x0_t_x0(e) == j) { bit = 1u << i; break; }
        }
        if (bit && !(bit & bits)) continue;
        node_joint[n++] = (u16)j;
    }
    return n;
}

// ref: ftparts.c:ftParts_8007506C: the optional-part bit of part j of a kind (0: not optional)
static u32 opt_bit(const DataArena *a, DataAddr opt_parts, u32 j)
{
    const u8 *opt = opt_parts ? data_ptr(a, opt_parts) : NULL;
    s32 nopt = opt ? Fighter_804D6540_t_x4(opt) : 0;
    for (s32 i = 0; i < nopt && i < 32; i++) {
        const u8 *e = data_ptr(a, Fighter_804D6540_t_x0_v(opt) + (u32)i * Fighter_804D6540_x0_t_SIZE);
        if (Fighter_804D6540_x0_t_x0(e) == j) return 1u << i;
    }
    return 0;
}

u32 melee_anim_node_map_retarget(const DataArena *a, DataAddr src_parts, DataAddr src_opt, DataAddr tgt_parts,
                                 u32 anim_flags, u16 *node_joint, u32 max)
{
    u32 bits = (anim_flags >> 9) & 0x1FFF;
    const u8 *sp = data_ptr(a, src_parts), *tp = data_ptr(a, tgt_parts);
    if (!sp || !tp) return 0;
    const u8 *s_j2p = data_ptr(a, FighterPartsTable_joint_to_part_v(sp));
    const u8 *t_p2j = data_ptr(a, FighterPartsTable_part_to_joint_v(tp));
    u32 snum = FighterPartsTable_parts_num(sp);
    // FighterBone.flags_b3 (ftParts_8007482C): TopN, TransN, XRotN, YRotN, HipN and TransN2 take
    // every track; the other joints only rotations (lbAnim_8001E7E8)
    const u8 *kFull = kMeleeFullParts;
    u32 n = 0;
    for (u32 j = 0; j < snum && n < max; j++) {
        u32 bit = opt_bit(a, src_opt, j);
        if (bit && !(bit & bits)) continue;
        u16 out = MELEE_NODE_SKIP;
        u8 part = be_u8(s_j2p + j);   // ref: ftparts.c:ftPartsRemap
        if (part != 0xFF) {
            u8 tj = be_u8(t_p2j + part);
            if (tj != 0xFF) {
                bool full = false;
                for (u32 k = 0; k < sizeof kMeleeFullParts; k++) full |= be_u8(t_p2j + kFull[k]) == tj;
                out = (u16)(tj | (full ? 0 : MELEE_NODE_ROT_ONLY));
            }
        }
        node_joint[n++] = out;
    }
    return n;
}

const u8 kMeleeFullParts[6] = { 0, 1, 2, 3, 4, 52 };

u32 melee_anim_node_map_parts(const DataArena *a, DataAddr src_parts, DataAddr src_opt, u32 anim_flags, u16 *node_joint,
                              u32 max)
{
    u32 bits = (anim_flags >> 9) & 0x1FFF;
    const u8 *sp = data_ptr(a, src_parts);
    if (!sp) return 0;
    const u8 *s_j2p = data_ptr(a, FighterPartsTable_joint_to_part_v(sp));
    u32 snum = FighterPartsTable_parts_num(sp);
    u32 n = 0;
    for (u32 j = 0; j < snum && n < max; j++) {
        u32 bit = opt_bit(a, src_opt, j);
        if (bit && !(bit & bits)) continue;
        u8 part = be_u8(s_j2p + j);   // ref: ftparts.c:ftPartsRemap (its first half)
        node_joint[n++] = part != 0xFF ? (u16)(part | MELEE_NODE_PARTS) : MELEE_NODE_SKIP;
    }
    return n;
}

const Clip *melee_clip_load_mapped(DataArena *a, const u8 *aj, u32 offset, u32 size, const u16 *node_joint, u32 nmap,
                                   MeleeClipInfo *info)
{
    MeleeClipInfo scratch;
    if (!info) info = &scratch, scratch.want_vis = false;
    bool want_vis = info->want_vis;
    memset(info, 0, sizeof *info);

    MeleeDat d;
    if (!melee_dat_load(a, aj + offset, size, &d)) return NULL;
    DataAddr root = 0;
    for (u32 i = 0; i < d.nroots; i++) {
        size_t n = strlen(d.root_names[i]);
        if (n >= 9 && !strcmp(d.root_names[i] + n - 9, "_figatree")) { root = d.roots[i]; break; }
    }
    for (u32 i = 0; i < d.nroots; i++)
        if (root && d.roots[i] == root) { strncpy(info->root, d.root_names[i], sizeof info->root - 1); break; }
    for (u32 i = 0; i < d.nroots; i++) free(d.root_names[i]);
    free(d.root_names);
    free(d.roots);
    if (!root) return NULL;

    const u8 *tree = data_ptr(a, root);
    const u8 *data_end = data_ptr(a, d.data) + d.data_size;
    info->tree_type = FigaTree_type(tree);
    info->tree_flags = FigaTree_flags(tree);
    info->frames = FigaTree_frames(tree);
    const s8 *nodes = (const s8 *)data_ptr(a, FigaTree_nodes_v(tree));
    DataAddr tracks_v = FigaTree_tracks_v(tree);
    if (!nodes || !tracks_v) return NULL;

    u32 nfobj = 0, njoint = 0;
    while ((const u8 *)nodes + njoint < data_end && nodes[njoint] != -1) nfobj += (u32)(u8)nodes[njoint++];
    info->njoints = njoint;
    info->nfobj = nfobj;
    info->startframe_min = 0x7FFFFFFF;
    info->startframe_max = -0x7FFFFFFF;
    info->track_end_min = 1e30F;
    info->track_end_max = -1e30F;

    AnimTrack *out = calloc(nfobj ? nfobj : 1, sizeof *out);
    AnimTrack *vis = want_vis ? calloc(nfobj ? nfobj : 1, sizeof *vis) : NULL;
    u32 nout = 0, nvis = 0, fi = 0;
    for (u32 j = 0; j < njoint; j++) {
        u16 joint = (u16)j;
        bool skip = false, rot_only = false, rot_done = false, mark = false;
        if (node_joint && j < nmap) {
            joint = node_joint[j];
            skip = joint == MELEE_NODE_SKIP;
            rot_only = !skip && (joint & MELEE_NODE_ROT_ONLY);
            mark = !skip && (joint & MELEE_NODE_PARTS);
            joint &= (u16)~(MELEE_NODE_ROT_ONLY | MELEE_NODE_PARTS);
        } else if (node_joint) {
            info->unmapped_nodes++;
        }
        for (int k = 0; k < nodes[j]; k++, fi++) {
            const u8 *tr = data_ptr(a, tracks_v + fi * FigaTrack_SIZE);
            if (skip) continue;
            // ref: lbanim.c:fn_8001E60C: from the first translation track on, nothing more
            u8 ot = FigaTrack_obj_type(tr);
            bool droppable = false;
            if ((rot_only || mark) && (rot_done || ot == 5 || ot == 6 || ot == 7)) {
                rot_done = true;
                if (rot_only) continue;
                droppable = true;   // a parts clip: the player drops it on a rotation-only joint
            }
            int ch = track_channel(FigaTrack_obj_type(tr));
            bool is_vis = vis && (ot == 11 || ot == 12);
            if (is_vis) ch = ot == 11 ? MELEE_CH_VIS_NODE : MELEE_CH_VIS_BRANCH;
            if (ch < 0) {
                info->skipped_tracks++;
                if (FigaTrack_obj_type(tr) < 64) info->skipped_types |= 1ull << FigaTrack_obj_type(tr);
                continue;
            }
            FObjSim f = { 0 };
            f.head = f.ad = data_ptr(a, FigaTrack_ad_head_v(tr));
            f.limit = data_end;
            f.length = FigaTrack_length(tr);
            f.frac_value = FigaTrack_frac_value(tr);
            f.frac_slope = FigaTrack_frac_slope(tr);
            if (!f.head) continue;
            s32 sf = (s16)FigaTrack_startframe(tr);   // u16 in FigaTrack, s16 in HSD_FObj
            if (sf < info->startframe_min) info->startframe_min = sf;
            if (sf > info->startframe_max) info->startframe_max = sf;
            SegBuf b = { 0 };
            f32 end = run_track(&f, sf, &b, info);
            if (end < info->track_end_min) info->track_end_min = end;
            if (end > info->track_end_max) info->track_end_max = end;
            if (b.n == 0) { free(b.segs); continue; }
            if (is_vis) {
                vis[nvis].joint = joint;
                vis[nvis].channel = (u8)ch;
                vis[nvis].nseg = (u16)b.n;
                vis[nvis].seg = b.segs;
                nvis++;
                continue;
            }
            out[nout].joint = (u16)(joint | (droppable ? MELEE_TRACK_ROT_DROP : 0));
            out[nout].channel = (u8)ch;
            out[nout].nseg = (u16)b.n;
            out[nout].seg = b.segs;
            nout++;
        }
    }

    Clip *clip = calloc(1, sizeof *clip);
    clip->name = strdup(info->root);
    clip->length = info->frames;
    clip->loops = (info->tree_flags & AOBJ_LOOP) != 0;
    clip->loop_start = 0.0F;   // lbAnim_8001E6D8: HSD_AObjSetRewindFrame(aobj, 0)
    clip->game_flags = (u32)info->tree_type;
    clip->ntracks = (u16)nout;
    clip->tracks = out;
    info->vis = vis;
    info->nvis = nvis;
    return clip;
}

bool melee_fobj_compile(const DataArena *a, DataAddr fobjdesc, AnimTrack *out, f32 *t_first)
{
    memset(out, 0, sizeof *out);
    if (fobjdesc < a->base || fobjdesc - a->base + 0x14 > a->used) return false;
    const u8 *d = data_ptr(a, fobjdesc);
    DataAddr ad = be_u32(d + 0x10);
    if (ad < a->base || ad - a->base >= a->used) return false;
    FObjSim f = { 0 };
    f.head = f.ad = data_ptr(a, ad);
    f.limit = a->mem + a->used;
    f.length = be_u32(d + 0x4);
    f.frac_value = d[0xD];
    f.frac_slope = d[0xE];
    MeleeClipInfo info;
    memset(&info, 0, sizeof info);
    SegBuf b = { 0 };
    // HSD_FObjLoadDesc keeps startframe as an s16: FObj time = frame + startframe; before 0 no update
    run_track(&f, (s32)(s16)be_f32(d + 0x8), &b, &info);
    if (b.n == 0 || b.n > 0xFFFF) {
        free(b.segs);
        return false;
    }
    out->form = SM_TRACK_SEGS;
    out->nseg = (u16)b.n;
    out->seg = b.segs;
    if (t_first) *t_first = (f32)-(s16)be_f32(d + 0x8);
    return true;
}

bool melee_fobj_eval(const DataArena *a, DataAddr fobjdesc, f32 frame, f32 *out)
{
    if (fobjdesc < a->base || fobjdesc - a->base + 0x14 > a->used) return false;
    const u8 *d = data_ptr(a, fobjdesc);
    // HSD_FObjDesc: next, length, startframe (f32), type, frac_value, frac_slope, pad, ad
    DataAddr ad = be_u32(d + 0x10);
    if (ad < a->base || ad - a->base >= a->used) return false;
    FObjSim f = { 0 };
    f.head = f.ad = data_ptr(a, ad);
    f.limit = a->mem + a->used;
    f.length = be_u32(d + 0x4);
    f.frac_value = d[0xD];
    f.frac_slope = d[0xE];
    MeleeClipInfo info;
    memset(&info, 0, sizeof info);
    SegBuf b = { 0 };
    run_track(&f, (s32)be_f32(d + 0x8), &b, &info);
    if (b.n == 0) {
        free(b.segs);
        return false;
    }
    AnimTrack tr = { .joint = 0, .channel = 0, .form = SM_TRACK_SEGS, .nseg = (u16)b.n, .seg = b.segs };
    *out = anim_track_eval(&tr, frame);
    free(b.segs);
    return true;
}
