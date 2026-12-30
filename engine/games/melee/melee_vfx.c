// melee_vfx.c — Melee's visual effects, presentation side (see melee_vfx.h).
#include "melee_vfx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "melee_anim.h"
#include "melee_colanim.h"
#include "melee_dat.h"
#include "melee_effect.h"
#include "melee_fighters.h"
#include "melee_game.h"
#include "melee_hit.h"
#include "melee_hsd.h"
#include "melee_iso.h"
#include "melee_item.h"
#include "melee_quake.h"
#include "melee_skel.h"
#include "melee_specials.h"
#include "sm_be.h"

// --- the dispatch table (gen/melee_efx_table.h) ------------------------------------------------

enum { MVK_MODEL, MVK_GEN };
enum { MVA_POS, MVA_JOINT, MVA_JOINTPOS, MVA_NONE };
enum { MVJ_NONE, MVJ_VA, MVJ_VA2, MVJ_PART1, MVJ_SELF, MVJ_LAST };
enum {
    MVF_CHILD = 1u << 0, MVF_OWNER_SCALE = 1u << 1, MVF_FACE_OWNER = 1u << 2, MVF_NOTURN = 1u << 3,
    MVF_SRT_FOLLOW = 1u << 4, MVF_SCALE_ARG = 1u << 5, MVF_FACING_ARG = 1u << 6, MVF_SRT = 1u << 7,
    MVF_ONCE = 1u << 8, MVF_SETPOS = 1u << 9, MVF_ROTZ_ARG = 1u << 10, MVF_RANDROTZ = 1u << 11,
    MVF_ROTY90 = 1u << 12, MVF_ICE_ROTY = 1u << 13, MVF_DMG_SCALE = 1u << 14, MVF_KONST_ARG = 1u << 15,
    MVF_NEGDIR = 1u << 16, MVF_SCALE_CONST = 1u << 17, MVF_RAND8 = 1u << 18, MVF_ELSE = 1u << 19,
    MVF_SPECIAL = 1u << 20,
};
enum {
    MVU_NONE, MVU_SETOFFSETY_FROMPARAMY, MVU_SETSCALE_FROMPARAMX, MVU_SETROTYANDTRANSITION, MVU_SETJOBJOFFSETZ,
    MVU_SETROTY_FROMFIGHTERDIR, MVU_SETROTYZ_FROMFIGHTER, MVU_FALL_FROMPARAMY, MVU_SETOFFSET_FROMPARAMS,
    MVU_LIFETIMEENDSPAWN, MVU_SETSCALEROTY_FROMFIGHTER, MVU_SETROTYZ_FROMPARAMZ_FIGHTERDIR, MVU_FTMR_SPECIALLW,
    MVU_FTLG_SPECIALLW, MVU_FTKP_SPECIALHI, MVU_FTCO_BURY, MVU_APPLYSTOREDALPHA, MVU_ACCUMOFFSET_FROMPARAMS,
};
typedef struct MvfxRow {
    u16 gfx;
    u8 kind, arg, joint;
    u32 flags;
    u32 target;
    u8 update;
    u16 life;
    f32 k;
} MvfxRow;
#include "gen/melee_efx_table.h"

static void seak_flash(MeleeVfx *m, const World *w, s32 i);

static const f32 kPi = 3.14159265358979F;

// Diagnostics by environment (MVFX_DEBUG: spawns and imports; MVFX_TIME: import times; MVFX_NOBB,
// MVFX_NOVAR: billboards and colour variants off), read once. Render-side.
static bool mv_env(int k)
{
    static const char *const names[4] = { "MVFX_DEBUG", "MVFX_TIME", "MVFX_NOBB", "MVFX_NOVAR" };
    static int v[4] = { -1, -1, -1, -1 };
    if (v[k] < 0) v[k] = getenv(names[k]) != NULL;
    return v[k] != 0;
}

// ftData_UnkBytePerCharacter: each FighterKind's effect bank (-1 none)
static const s8 kFighterBank[] = { 1, 3, 4, 8, 5, 12, 6, 17, 10, 15, 14, 14, 7, 2, 9, 11, 13,
                                   18, 16, 17, 6, 1, 3, 7, -1, 19, 49, -1, -1, -1, -1, 12, -1 };
// efAsync_DatEntries: the bank files (index = bank)
static const char *const kBankFile[50] = {
    [0] = "EfCoData.dat", [1] = "EfMrData.dat", [2] = "EfSsData.dat", [3] = "EfFxData.dat", [4] = "EfCaData.dat",
    [5] = "EfKbData.dat", [6] = "EfLkData.dat", [7] = "EfPkData.dat", [8] = "EfDkData.dat", [9] = "EfYsData.dat",
    [10] = "EfNsData.dat", [11] = "EfPrData.dat", [12] = "EfKpData.dat", [13] = "EfMtData.dat", [14] = "EfIcData.dat",
    [15] = "EfPeData.dat", [16] = "EfMsData.dat", [17] = "EfZdData.dat", [18] = "EfLgData.dat", [19] = "EfGnData.dat",
    // Kirby's copy abilities' own effects (ftKb_SpecialN_800EEC34 loads ftKb_Init_803CB46C[kind] with the hat): Falcon
    // Punch's punch 1195 (0x4AB), Warlock Punch's 1203, the Shield Breaker swings 0x4B4 / 0x4B8, Nayru's Love 0x4B6, ...
    [20] = "EfKbMs.dat", [21] = "EfKbZd.dat", [32] = "EfKbMr.dat", [33] = "EfKbFx.dat", [34] = "EfKbSs.dat",
    [36] = "EfKbPk.dat", [37] = "EfKbLg.dat", [38] = "EfKbCa.dat", [39] = "EfKbDk.dat", [41] = "EfKbKp.dat",
    [46] = "EfKbIc.dat", [47] = "EfKbGn.dat", [48] = "EfKbFe.dat", [49] = "EfFeData.dat",
};
// ftKb_Init_803CB46C: each FighterKind's copy-ability effect bank for Kirby (-1 none; 35, 40, 42 .. 45 have no file)
static const s8 kKirbyCopyBank[] = { 32, 33, 38, 39, -1, 41, 35, 21, 42, 45, 46, 46, 36, 34, 40, 43, 44,
                                     37, 20, 21, 35, 32, 33, 36, -1, 47, 48 };
// ftcoll.c hit_effect_ids by HitElement (the same table as itcoll.c's): normal, fire, electric, slash, coin, ice,
// nap, sleep, catch, ground, cape, inert, disable, dark (0x416: Ganondorf's), scball, lipstick, leadead
static const s32 kHitEffect[] = { 0x3E8, 0x3EA, 0x3E9, 0x3EC, 0x479, 0x3ED, -1, -1, -1, 0x3E8, 0x3E8,
                                  -1, -1, 0x416, -1, -1, 0 };

#define MV_MAX_INST 384
#define MV_MAX_TRAIL 8
#define MV_MAX_QUAKE 8
#define MV_ANCHOR_FIGHTER 1
#define MV_ANCHOR_EFFECT 2
#define MV_FRAMES_MAX 300

// --- banks and model effects -------------------------------------------------------------------

typedef struct MvSp { u16 joint, bank; u32 id; } MvSp;
typedef struct MvDp { f32 frame; u16 joint, bank; u32 id; } MvDp;   // a joint track's particle key (0x28)

typedef struct MvVariant {
    u32 key;                  // konst rgb ^ tev0 rgb << 1 (a KO blast's colours)
    RmModel rm;
    s32 *part;
    void *gpu;
    bool uploaded;
} MvVariant;

typedef struct MvDesc {
    u8 tried, ok;
    f32 lifetime;
    DataAddr joint, animjoint, matanim;
    HsdModel h;
    Skeleton sk;
    u32 nj, nd, nframes;
    bool loop;
    BonePose *pose;           // [nframes * nj] local pose per frame
    RmModel rm;
    s32 *part;                // [nframes * nd]
    void *gpu;
    bool uploaded;
    MvSp *sp;                 // particle joints (SPtcl)
    u32 nsp;
    MvDp *dp;                 // the joint animation's particle keys (DPtcl), by frame
    u32 ndp;
    u8 *hidden;               // [nframes * nj] JOBJ_HIDDEN per frame (the NODE / BRANCH tracks)
    MvVariant var[5];
    u32 nvar;
} MvDesc;

typedef struct MvBank {
    bool loaded;
    DataArena arena;
    MeleeDat dat;
    DataAddr table;
    u32 ndesc;
    MvDesc *desc;
} MvBank;

// --- live effects ------------------------------------------------------------------------------

typedef struct MvInst {
    u8 alive, fading, paused, destroy_on_change;
    u8 attach;                // 0 none, 1 position follows the joint, 2 also its rotation
    u8 update, owner_scale, face_owner;
    u8 item_owned;            // its parent is an item (not attached): it ends with the item (owner_gen tells a reused slot)
    u16 owner_gen;
    u32 group;                // the event's id (FxInst.user): particles' owner
    s16 entity;               // parent fighter (-1 none)
    u32 serial;
    s16 joint;                // the parent's joint (attach)
    MvDesc *desc;
    s8 variant;
    s32 frame;
    s32 life;                 // frames left, 0 = until destroyed
    Vec3 t, r, s;             // the root joint's SRT as the spawner set it
    Vec3 params;
    f32 alpha;                // 1, falling when cancelled
    f32 kalpha;               // efLib_Cb_ApplyStoredAlpha's konst alpha / 255 (the shield), 1 otherwise
    s16 hide_root;            // a joint whose whole subtree a per-frame callback shows or hides (0: none)
    u8 hide_state;            // 1 hidden, 2 shown (efLib_Cb_ftMr_SpecialLw's JOBJ_HIDDEN on the effect's second child)
    u32 sp_done;              // particle joints spawned (bit per MvSp, first 32)
    u32 dp_next;              // the next particle key (MvDesc.dp, by frame) to fire
    RmMtx34 world[64];        // this frame's joint matrices (anchors, drawing)
    u32 nworld;
    bool world_ok;
} MvInst;

typedef struct MvTrail {
    s16 entity;
    s8 count;                 // x2100: -1 off, samples 0..3
    u8 ring;                  // x2101_bits_0to6
    Vec3 pos[3], axis[3];
    f32 inner, outer;
    u8 params[0x20];          // SwordAttrs
    s32 joint;
    bool in_lag;              // the fighter was in hitlag at the last sample
} MvTrail;

// A camera quake (melee_quake.h): the game's one-shot animation object, here a frame counter over the stage's track.
typedef struct MvQuake {
    u8 alive;
    u8 kind;                  // MELEE_QUAKE_SMALL..LARGE
    u8 script;                // asked for by a fighter script's effect command (queued by efAsync: it runs after the code's own)
    u8 skip;                  // 1: a fighter's request: the tick it was made on shows nothing and the next shows frame 0; 0: an item's: frame 0 at once
    u16 steps;                // display frames since it started (the first is 1)
    u32 group;                // the spawn's group: a later one runs later and wins (Camera_SetQuakeOffset assigns)
} MvQuake;

typedef struct MvFighter {
    s32 kind;
    DataArena arena;
    DataAddr ftdata;          // ftData root (x8 bones, x54 cycle)
    bool loaded;
} MvFighter;

struct MeleeVfx {
    VfxGpu gpu;
    MptSystem ps;
    MvBank bank[MPT_BANKS];
    MvInst inst[MV_MAX_INST];
    u32 next_group;
    MvTrail trail[MV_MAX_TRAIL];
    MvQuake quake[MV_MAX_QUAKE];
    MeleeQuakeTrack qtrack[3];   // Small, Medium, Large of the stage on display
    u8 qloaded;                  // qtrack read (1) or the stage has none (2)
    MvFighter fighter[33];
    const World *w;           // the World in use (spawn, step, draw)
    u32 rng;
    s32 mat_step_gfx[20], mat_land_gfx[20];
    bool have_mat;
    u8 x54_cycle[8];          // per entity: ftCo_8009F834's bone 0x8D cycle (x2220_b0)
    // The colour animations (melee_colanim.h): PlCo.dat's table, each fighter's two slots, and what the World on
    // display showed of each fighter at the last tick read (MvSeen: the hit statuses, timers and motion that start
    // and end the game's own)
    DataArena co_arena;
    MeleeDat co_dat;
    DataAddr co_pdata;        // ftLoadCommonData (0: PlCo.dat unread)
    MeleeCaTable ca;
    MeleeCaFighter caf[SM_MAX_ENTITIES];
    struct MvSeen {
        u8 valid, body, x2221, port;
        s16 chr;
        s32 ti, tv, msid;
        u64 tick;
        u32 plat_frame;       // the revival platform's animation frame (frames since the fighter came back)
    } seen[SM_MAX_ENTITIES];
    // The revival platform (ft_0D4D.c:ftCo_800D4FF4: ftCommon_SetAccessory of PlCo pData[8]'s joint, its animation
    // pData[8][1]): drawn under a fighter on its way back (Rebirth, RebirthWait)
    MvDesc plat;
    // The match start's trophy stand (ft_0C31.c:ftCo_800C6408: ftCommon_SetAccessory of PlCo pData[16], no animation):
    // drawn under a fighter rising and sinking with it (EntryStart, EntryEnd; melee_entry_stand)
    MvDesc stand;
    // The items' own particle keys (the item's animation joint's 0x28 track: HSD_JObjAnimAll -> efLib_Cb_DPtcl): per
    // item entity, which keys fired for its state
    struct MvItemKeys {
        u8 valid;
        u32 id;               // the item's art.id
        s32 state;
        u32 next;
        f32 last;
    } ikeys[SM_MAX_ENTITIES];
    MeleeVfxStats st;
    // A posed fighter with no World (melee_vfx_puppet: the select screen's live model, a baked portrait): the owner
    // MELEE_VFX_PUPPET + i while m->w is NULL. Its joints by the sim's joint index (fp->parts[], as melee_joint_mtx's), the
    // common bones' table (PlCo pData[4]: FighterPartsTable.part_to_joint, as melee_game.c reads it for the sim)
    struct MvPuppet {
        bool on;
        s32 kind;
        f32 facing, scale;
        u32 njoints;
        RmMtx34 joint[MELEE_VFX_PUPPET_JOINTS];
        s16 common[MELEE_PARTS];
        s32 common_kind;          // the kind `common` was read for (-1 none)
    } pup;
};

static f32 rndf(MeleeVfx *m)
{
    u32 x = m->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    m->rng = x;
    return (f32)(x >> 8) * (1.0F / 16777216.0F);
}

static bool in_arena(const DataArena *a, DataAddr v, u32 n) { return v >= a->base && v - a->base <= a->used && a->used - (v - a->base) >= n; }
static u32 R32(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_u32(data_ptr(a, v)) : 0; }
static f32 RF(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_f32(data_ptr(a, v)) : 0.0F; }

// `ndesc` (optional): the archive's effect table length (melee_dat_eftable_count), read from the file's relocations.
static bool load_file(DataArena *a, MeleeDat *d, const char *name, u32 *ndesc)
{
    u32 size;
    u8 *buf = melee_read_file(name, &size);
    if (!buf) return false;
    data_arena_init(a, size + (64u << 10));
    bool ok = melee_dat_load(a, buf, size, d);
    if (ndesc) *ndesc = ok ? melee_dat_eftable_count(buf, size) : 0;
    free(buf);
    return ok;
}

static bool bank_load(MeleeVfx *m, u32 b)
{
    if (b >= 50 || !kBankFile[b] || m->bank[b].loaded) return m->bank[b].loaded;
    MvBank *bk = &m->bank[b];
    u32 ndesc = 0;
    if (!load_file(&bk->arena, &bk->dat, kBankFile[b], &ndesc)) return false;
    bk->table = bk->dat.nroots ? bk->dat.roots[0] : 0;
    const DataArena *a = &bk->arena;
    DataAddr ptcl = R32(a, bk->table), texg = R32(a, bk->table + 4);
    // The cmd and texture banks' own offsets are relative to their starts (psInitDataBankLocate
    // relocates them at run time); hand the particle system the data block with the two offsets.
    if (ptcl && texg) mpt_bank_load(&m->ps, b, a->mem, a->used, ptcl - a->base, texg - a->base);
    // EF_EffectDesc entries from table + 8. Bounded by the relocations, not by the first bank block after the table alone: a bank
    // with no particles (Link's, Peach's, Ness's, Donkey Kong's, ...) has none, and the rest of its file read as descs gave joints
    // of junk (a rotation of -1.9e18 in Peach's "desc 168").
    bk->ndesc = ndesc;
    bk->desc = calloc(bk->ndesc ? bk->ndesc : 1, sizeof *bk->desc);
    bk->loaded = true;
    if (b == 0) {
        // efLib_Cb_PtclAppSRTHook's command lists (bank 0's 0x96, 0x97, 0x98, 0x21B)
        static const u32 ids[4] = { 0x96, 0x97, 0x98, 0x21B };
        for (u32 k = 0; k < 4; k++) {
            const MptBank *pb = &m->ps.bank[0];
            if (pb->loaded && ids[k] >= pb->cmd_base && ids[k] - pb->cmd_base < pb->cmd_count && pb->cmd[ids[k] - pb->cmd_base])
                m->ps.srt_hook_cmd[k] = pb->cmd[ids[k] - pb->cmd_base] + 0x3C;
        }
    }
    return true;
}

// The end frame of an AObj (HSD_AObjDesc: flags, end_frame, fobj, obj_id) and whether it loops.
#define AOBJ_ANIM_LOOP (1u << 29)
static void aobj_end(const DataArena *a, DataAddr aobj, f32 *end, bool *loop)
{
    if (!aobj || !in_arena(a, aobj, 16)) return;
    f32 e = RF(a, aobj + 4);
    if (e > *end) *end = e;
    if (R32(a, aobj) & AOBJ_ANIM_LOOP) *loop = true;
}

static void animjoint_end(const DataArena *a, DataAddr aj, f32 *end, bool *loop, int depth)
{
    for (int g = 0; aj && g < 1024 && depth < 64; g++) {
        aobj_end(a, R32(a, aj + 8), end, loop);
        DataAddr child = R32(a, aj);
        if (child) animjoint_end(a, child, end, loop, depth + 1);
        aj = R32(a, aj + 4);
    }
}

static void matanimjoint_end(const DataArena *a, DataAddr maj, f32 *end, bool *loop, int depth)
{
    for (int g = 0; maj && g < 1024 && depth < 64; g++) {
        for (DataAddr ma = R32(a, maj + 8); ma && in_arena(a, ma, 16); ma = R32(a, ma)) {
            aobj_end(a, R32(a, ma + 4), end, loop);                 // HSD_MatAnim.aobjdesc
            for (DataAddr ta = R32(a, ma + 8); ta && in_arena(a, ta, 16); ta = R32(a, ta))
                aobj_end(a, R32(a, ta + 8), end, loop);             // HSD_TexAnim.aobjdesc
        }
        DataAddr child = R32(a, maj);
        if (child) matanimjoint_end(a, child, end, loop, depth + 1);
        maj = R32(a, maj + 4);
    }
}

// HSD FObj key data (fobj.c): a stream of op nibble + pack count, then per key its value(s) and a wait.
// The KEY op's values are events (a track of type 0x28 carries bank | id << 6, the float's bits):
// each fires at its start frame plus the waits before it (FObjLaunchKeyData on the next key's load).
static u32 fobj_varint(const u8 **p, const u8 *end)
{
    u32 v = 0, sh = 0;
    while (*p < end) {
        u8 d = *(*p)++;
        v |= (u32)(d & 0x7F) << sh;
        sh += 7;
        if (!(d & 0x80) || sh > 28) break;
    }
    return v;
}

static u32 fobj_value_bits(const u8 **p, const u8 *end, u8 frac)
{
    u32 bytes = frac == 0 ? 4 : ((frac & 0xE0) == 0x20 || (frac & 0xE0) == 0x40) ? 2 : 1;
    if (*p + bytes > end) {
        *p = end;
        return 0;
    }
    u32 v = 0;
    for (u32 k = 0; k < bytes; k++) v |= (u32)(*p)[k] << (8 * k);   // little-endian (parseFloat)
    *p += bytes;
    return v;
}

static void fobj_keys(MvDesc *d, const DataArena *a, DataAddr fo, u16 joint)
{
    if (!in_arena(a, fo, 0x14)) return;
    const u8 *h = data_ptr(a, fo);
    u32 len = be_u32(h + 4);
    // ref: fobj.c:HSD_FObjReqAnim: the track's clock starts at startframe and nothing is read while it is below 0, so a
    // negative startframe DELAYS the track (-startframe frames); the keys' times are the waits summed from there
    f32 frame = -be_f32(h + 8);
    u8 frac_value = h[0xD], frac_slope = h[0xE];
    DataAddr ad = be_u32(h + 0x10);
    if (!in_arena(a, ad, len ? len : 1)) return;
    const u8 *p = data_ptr(a, ad), *end = p + len;
    while (p < end) {
        u8 op = *p & 0xF;
        u8 d0 = *p++;
        u32 nb = ((d0 >> 4) & 7) + 1;
        if (d0 & 0x80) {
            u32 sh = 3;
            while (p < end) {
                u8 x = *p++;
                nb += (u32)(x & 0x7F) << sh;
                sh += 7;
                if (!(x & 0x80)) break;
            }
        }
        for (u32 k = 0; k < nb && p < end; k++) {
            u32 v = 0;
            switch (op) {
            case 1: case 2: case 3: v = fobj_value_bits(&p, end, frac_value); break;   // CON, LIN, SPL0
            case 4: v = fobj_value_bits(&p, end, frac_value), fobj_value_bits(&p, end, frac_slope); break;   // SPL
            case 5: fobj_value_bits(&p, end, frac_slope); break;   // SLP
            case 6: v = fobj_value_bits(&p, end, frac_value); break;   // KEY
            default: return;
            }
            if (op == 6) {
                d->dp = realloc(d->dp, sizeof *d->dp * (d->ndp + 1));
                d->dp[d->ndp++] = (MvDp){ frame, joint, (u16)(v & 0x3F), (v >> 6) & 0xFFFFFF };
            }
            if (op != 5 || p < end) frame += (f32)fobj_varint(&p, end);
        }
    }
}

static void animjoint_ptcl(MvDesc *d, const DataArena *a, DataAddr aj, u32 *idx, int depth)
{
    for (int g = 0; aj && g < 1024 && depth < 64 && *idx < d->nj; g++) {
        u32 me = (*idx)++;
        DataAddr aobj = R32(a, aj + 8);
        for (DataAddr fo = aobj ? R32(a, aobj + 8) : 0, k = 0; fo && k < 64; fo = R32(a, fo), k++)
            if (in_arena(a, fo, 0x14) && data_ptr(a, fo)[0xC] == 0x28) fobj_keys(d, a, fo, (u16)me);
        DataAddr child = R32(a, aj);
        if (child && !(d->h.tree.flags[me] & (1u << 12))) animjoint_ptcl(d, a, child, idx, depth + 1);
        aj = R32(a, aj + 4);
    }
}

#define JOBJ_HIDDEN (1u << 4)

// The joint animation's visibility tracks at a frame (jobj.c JObjUpdateFunc: HSD_A_J_NODE 11 sets the
// joint's JOBJ_HIDDEN, HSD_A_J_BRANCH 12 the joint's and every descendant's; > 0.5 shows), applied
// parent first as HSD_JObjAnimAll walks.
static void vis_walk(const MvDesc *d, const DataArena *a, DataAddr aj, u32 *idx, f32 frame, u8 *hid, int depth)
{
    for (int g = 0; aj && g < 1024 && depth < 64 && *idx < d->nj; g++) {
        u32 me = (*idx)++;
        DataAddr aobj = R32(a, aj + 8);
        for (DataAddr fo = aobj ? R32(a, aobj + 8) : 0, k = 0; fo && k < 64; fo = R32(a, fo), k++) {
            if (!in_arena(a, fo, 0x14)) break;
            u8 type = data_ptr(a, fo)[0xC];
            if (type != 11 && type != 12) continue;
            f32 v;
            if (!melee_fobj_eval(a, fo, frame, &v)) continue;
            u8 h = v > 0.5F ? 0 : 1;
            hid[me] = h;
            if (type == 12)   // the subtree: the joints after `me` until one at its depth or above
                for (u32 j = me + 1; j < d->nj; j++) {
                    s16 p = d->h.tree.parent[j];
                    bool under = false;
                    for (s16 q = p; q >= 0; q = d->h.tree.parent[q])
                        if ((u32)q == me) under = true;
                    if (!under) break;
                    hid[j] = h;
                }
        }
        DataAddr child = R32(a, aj);
        if (child && !(d->h.tree.flags[me] & (1u << 12))) vis_walk(d, a, child, idx, frame, hid, depth + 1);
        aj = R32(a, aj + 4);
    }
}
#define JOBJ_PTCL_FLAG (1u << 5)

// Import every DObj of a desc at each frame into rm (parts per frame); `a` may be a patched copy.
static bool desc_build_parts(MvDesc *d, RmModel *rm, s32 **part_out)
{
    rm_init(rm);
    s32 *part = malloc(sizeof *part * d->nframes * (d->nd ? d->nd : 1));
    for (u32 k = 0; k < d->nd; k++) {
        bool hidden = false;   // visibility is per frame (MvDesc.hidden), checked at draw
        bool anim = d->h.dmatanim[k] != 0;
        s32 p0 = -1;
        for (u32 f = 0; f < d->nframes; f++) {
            s32 p = -1;
            if (!hidden) {
                if (f == 0 || anim) p = hsd_model_dobj(&d->h, k, rm, (f32)f, NULL);
                else p = p0;
            }
            if (f == 0) p0 = p;
            part[f * d->nd + k] = p;
        }
    }
    *part_out = part;
    return true;
}

static bool desc_build(MeleeVfx *m, MvDesc *d, const DataArena *a, DataAddr joint, DataAddr animjoint, DataAddr matanim);

static MvDesc *desc_get(MeleeVfx *m, u32 gfx)
{
    u32 b = gfx / 1000, i = gfx % 1000;
    if (!bank_load(m, b)) return NULL;
    MvBank *bk = &m->bank[b];
    if (i >= bk->ndesc) return NULL;
    MvDesc *d = &bk->desc[i];
    if (d->tried) return d->ok ? d : NULL;
    d->tried = 1;
    const DataArena *a = &bk->arena;
    DataAddr e = bk->table + 8 + 20 * i;
    d->lifetime = RF(a, e);
    if (!desc_build(m, d, a, R32(a, e + 4), R32(a, e + 8), R32(a, e + 12))) return NULL;
    if (mv_env(0)) fprintf(stderr, "mvfx: desc %#x\n", gfx);
    return d;
}

// An effect model (a joint tree, its joint and material animations) imported frame by frame into `d` from arena `a`.
static bool desc_build(MeleeVfx *m, MvDesc *d, const DataArena *a, DataAddr joint, DataAddr animjoint, DataAddr matanim)
{
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    d->tried = 1;
    d->joint = joint;
    d->animjoint = animjoint;
    d->matanim = matanim;
    if (!d->joint || !hsd_model_open(&d->h, a, d->joint, d->matanim)) return false;
    d->nj = d->h.tree.n;
    d->nd = d->h.ndobj;
    if (d->nj > 64) {   // effect trees are small; the instance keeps 64 matrices
        hsd_model_close(&d->h);
        return false;
    }
    f32 end = 0.0F;
    bool loop = false;
    animjoint_end(a, d->animjoint, &end, &loop, 0);
    matanimjoint_end(a, d->matanim, &end, &loop, 0);
    d->nframes = (u32)ceilf(end) + 1;
    if (d->nframes > MV_FRAMES_MAX) d->nframes = MV_FRAMES_MAX;
    d->loop = loop;
    // per-frame local poses (hsd_tree_animate sets the channels with tracks; the rest keep rest values)
    d->pose = calloc((size_t)d->nframes * d->nj, sizeof *d->pose);
    for (u32 f = 0; f < d->nframes; f++) {
        if (d->animjoint) hsd_tree_animate(a, &d->h.tree, d->animjoint, (f32)f);
        for (u32 j = 0; j < d->nj; j++) {
            BonePose *bp = &d->pose[f * d->nj + j];
            bp->t = d->h.tree.t[j];
            bp->s = d->h.tree.s[j];
            bp->r[0] = d->h.tree.r[j].x, bp->r[1] = d->h.tree.r[j].y, bp->r[2] = d->h.tree.r[j].z;
            bp->flags = (d->h.tree.flags[j] & (1u << 3)) ? MELEE_BONE_CLASSICAL : 0;
        }
    }
    d->hidden = malloc((size_t)d->nframes * d->nj);
    for (u32 f = 0; f < d->nframes; f++) {
        u8 *hid = &d->hidden[f * d->nj];
        // a frame's visibility carries on from the one before (the tracks only write at their keys)
        for (u32 j = 0; j < d->nj; j++) hid[j] = f ? d->hidden[(f - 1) * d->nj + j] : (d->h.tree.flags[j] & JOBJ_HIDDEN) ? 1 : 0;
        u32 idx = 0;
        if (d->animjoint) vis_walk(d, a, d->animjoint, &idx, (f32)f, hid, 0);
    }
    d->sk.njoints = (u16)d->nj;
    d->sk.parent = d->h.tree.parent;
    desc_build_parts(d, &d->rm, &d->part);
    // particle joints: JOBJ_PTCL, u.ptcl an HSD_SList of (bank | id << 6)
    for (u32 j = 0; j < d->nj; j++) {
        if (!(d->h.tree.flags[j] & JOBJ_PTCL_FLAG)) continue;
        for (DataAddr sl = R32(a, d->h.tree.desc[j] + 0x10), g = 0; sl && g < 16; sl = R32(a, sl), g++) {
            u32 v = R32(a, sl + 4);
            d->sp = realloc(d->sp, sizeof *d->sp * (d->nsp + 1));
            d->sp[d->nsp++] = (MvSp){ (u16)j, (u16)(v & 0x3F), (v >> 6) & 0xFFFFFF };
        }
    }
    if (d->animjoint) {
        u32 idx = 0;
        animjoint_ptcl(d, a, d->animjoint, &idx, 0);
        for (u32 x = 1; x < d->ndp; x++)   // by frame, stable (insertion)
            for (u32 y = x; y > 0 && d->dp[y - 1].frame > d->dp[y].frame; y--) {
                MvDp t = d->dp[y];
                d->dp[y] = d->dp[y - 1];
                d->dp[y - 1] = t;
            }
    }
    d->ok = 1;
    if (mv_env(0)) {
        for (u32 k = 0; k < d->ndp; k++) fprintf(stderr, "   dp frame %.1f joint %u bank %u id %#x\n", d->dp[k].frame, d->dp[k].joint, d->dp[k].bank, d->dp[k].id);
        fprintf(stderr, "mvfx: desc %#x: %u joints %u dobjs %u frames loop %d life %.1f sp %u\n", joint, d->nj, d->nd, d->nframes, d->loop, d->lifetime, d->nsp);
        for (u32 j = 0; j < d->nj; j++) fprintf(stderr, "   joint %u parent %d flags %08x\n", j, d->h.tree.parent[j], d->h.tree.flags[j]);
        for (u32 k = 0; k < d->nsp; k++) fprintf(stderr, "   sp joint %u bank %u id %u\n", d->sp[k].joint, d->sp[k].bank, d->sp[k].id);
        fprintf(stderr, "   rm: %u verts %u draws %u parts; stats bad prims %u attrs %u images %u\n", d->rm.nv, d->rm.nd, d->rm.np, d->h.st.bad_prims, d->h.st.bad_attrs, d->h.st.bad_images);
        for (u32 k = 0; k < d->rm.nd && k < 8; k++) {
            const RmDraw *r = &d->rm.d[k];
            fprintf(stderr, "   draw %u: count %u flags %#x chan %u stages %u blend %u/%u tex %d layer %u k0 %02x%02x%02x%02x\n", k, r->count, r->flags, r->chan, r->nstages, r->blend_src, r->blend_dst, r->tex[0], r->layer, r->stage[0].k[0], r->stage[0].k[1], r->stage[0].k[2], r->stage[0].k[3]);
            for (u32 q = 0; q < RM_MAPS; q++)
                if (r->tex[q] >= 0)
                    fprintf(stderr, "      map %u: tex %d texgen %u wrap %u/%u mtx %.3f %.3f %.3f / %.3f %.3f %.3f\n", q, r->tex[q], r->texgen[q],
                            r->wrap[q][0], r->wrap[q][1], (double)r->texmtx[q][0], (double)r->texmtx[q][1], (double)r->texmtx[q][2],
                            (double)r->texmtx[q][3], (double)r->texmtx[q][4], (double)r->texmtx[q][5]);
            for (u32 q = 0; q < r->nstages; q++)
                fprintf(stderr, "      st %u: c %u %u %u %u a %u %u %u %u map %d k %02x%02x%02x%02x\n", q, r->stage[q].cin[0], r->stage[q].cin[1], r->stage[q].cin[2], r->stage[q].cin[3], r->stage[q].ain[0], r->stage[q].ain[1], r->stage[q].ain[2], r->stage[q].ain[3], r->stage[q].map, r->stage[q].k[0], r->stage[q].k[1], r->stage[q].k[2], r->stage[q].k[3]);
        }
    }
    struct timespec t1;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    m->st.load_ms += (f32)((t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) * 1e-6);
    if (mv_env(1)) fprintf(stderr, "mvfx: import %#x: %u frames %u dobjs %u parts %u verts %.2f ms\n", joint, d->nframes, d->nd, d->rm.np, d->rm.nv, (double)((t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) * 1e-6));
    m->st.models++;
    return true;
}

static void desc_free(MvDesc *d, const VfxGpu *gpu)
{
    if (d->gpu && gpu->model_destroy) gpu->model_destroy(gpu->user, d->gpu);
    for (u32 v = 0; v < d->nvar; v++) {
        if (d->var[v].gpu && gpu->model_destroy) gpu->model_destroy(gpu->user, d->var[v].gpu);
        rm_free(&d->var[v].rm);
        free(d->var[v].part);
    }
    if (d->ok) hsd_model_close(&d->h);
    rm_free(&d->rm);
    free(d->part);
    free(d->pose);
    free(d->sp);
    free(d->dp);
    free(d->hidden);
    memset(d, 0, sizeof *d);
}

// A colour variant: efLib_SetTevKonstColor(child joint's DObj's TObj `tobj`, konst, tev0) patched into
// a copy of the bank's bytes for the import, then restored; on `njoint` joints from the child on (its
// siblings), and konst alpha 255 when `opaque_konst` (the alpha then comes as the instance's tint).
static s8 desc_variant(MeleeVfx *m, u32 gfx, MvDesc *d, u32 tobj, u32 konst, u32 tev0, u32 njoint, bool opaque_konst)
{
    u32 key = konst ^ (tev0 << 1) ^ (tobj << 30);
    for (u32 v = 0; v < d->nvar; v++)
        if (d->var[v].key == key) return (s8)v;
    if (d->nvar >= SM_ARRAY_COUNT(d->var) || d->nj < 2) return -1;
    DataArena *a = &m->bank[gfx / 1000].arena;
    // the root's child joint (and its next siblings): the first DObj, its MObj's TObj list
    u8 *pp[8], save[8][8];
    u32 np = 0;
    for (DataAddr child = R32(a, d->joint + 0x8); child && np < njoint && np < 8; child = R32(a, child + 0xC)) {
        DataAddr dobj = R32(a, child + 0x10);
        DataAddr mobj = dobj ? R32(a, dobj + 0x8) : 0;
        DataAddr t = mobj ? R32(a, mobj + 0x8) : 0;
        for (u32 k = 0; k < tobj && t; k++) t = R32(a, t + 0x4);
        DataAddr tev = t ? R32(a, t + 0x58) : 0;
        if (!tev || !in_arena(a, tev, 0x20)) break;
        pp[np++] = data_ptr_mut(a, tev);
    }
    if (!np) return -1;
    for (u32 i = 0; i < np; i++) {
        u8 *p = pp[i];
        memcpy(save[i], p + 0x10, 8);
        p[0x10] = (u8)(konst >> 16), p[0x11] = (u8)(konst >> 8), p[0x12] = (u8)konst;
        if (opaque_konst) p[0x13] = 0xFF;
        p[0x14] = (u8)(tev0 >> 16), p[0x15] = (u8)(tev0 >> 8), p[0x16] = (u8)tev0;
    }
    MvVariant *vr = &d->var[d->nvar];
    desc_build_parts(d, &vr->rm, &vr->part);
    for (u32 i = 0; i < np; i++) memcpy(pp[i] + 0x10, save[i], 8);
    vr->key = key;
    return (s8)d->nvar++;
}

// --- fighters' data (ftData x8 bones, x54) --------------------------------------------------------

static MvFighter *fighter_data(MeleeVfx *m, s32 kind)
{
    if (kind < 0 || kind >= (s32)SM_ARRAY_COUNT(m->fighter)) return NULL;
    MvFighter *f = &m->fighter[kind];
    if (f->loaded) return f->ftdata ? f : NULL;
    f->loaded = true;
    MeleeDat d;
    if (!load_file(&f->arena, &d, kMeleeFighters[kind].file, NULL)) return NULL;
    f->ftdata = melee_dat_root(&d, kMeleeFighters[kind].root);
    for (u32 i = 0; i < d.nroots; i++) free(d.root_names[i]);
    free(d.root_names);
    free(d.roots);
    f->kind = kind;
    return f->ftdata ? f : NULL;
}

// ftData.x8 byte (x10: bone 0x8E, x12: the useUnkBone bone, x13/x14: the footsteps' bones)
static s32 ft_x8_byte(MeleeVfx *m, s32 kind, u32 off)
{
    MvFighter *f = fighter_data(m, kind);
    if (!f) return 0;
    DataAddr x8 = R32(&f->arena, f->ftdata + 0x8);
    return x8 && in_arena(&f->arena, x8 + off, 1) ? *data_ptr(&f->arena, x8 + off) : 0;
}

// --- the puppet (no World) ----------------------------------------------------------------------------

static bool is_puppet(const MeleeVfx *m, s32 ent) { return !m->w && m->pup.on && ent == MELEE_VFX_PUPPET; }

// The puppet's common bone `part` (FtPart) -> its joint (ftParts_GetBoneIndex), -1 none.
static s32 puppet_common(MeleeVfx *m, u32 part)
{
    if (part >= MELEE_PARTS) return -1;
    if (m->pup.common_kind != m->pup.kind) {
        m->pup.common_kind = m->pup.kind;
        for (u32 i = 0; i < MELEE_PARTS; i++) m->pup.common[i] = -1;
        DataAddr tab = m->co_pdata ? R32(&m->co_arena, m->co_pdata + 4 * 4) : 0;   // ref: melee_game.c melee_match_add_char
        DataAddr pt = tab ? R32(&m->co_arena, tab + 4 * melee_ft_row(m->pup.kind)) : 0;
        DataAddr p2j = pt ? R32(&m->co_arena, pt + 4) : 0;   // FighterPartsTable.part_to_joint
        for (u32 i = 0; p2j && i < MELEE_PARTS; i++)
            if (in_arena(&m->co_arena, p2j + i, 1)) {
                u8 j = *data_ptr(&m->co_arena, p2j + i);
                m->pup.common[i] = j == 0xFF ? -1 : (s16)j;
            }
    }
    return m->pup.common[part];
}

static bool puppet_joint(const MeleeVfx *m, s32 joint, f32 out[3][4])
{
    if (joint < 0 || (u32)joint >= m->pup.njoints) joint = 0;
    if (!m->pup.njoints) return false;
    memcpy(out, m->pup.joint[joint].m, sizeof m->pup.joint[0].m);
    return true;
}

// --- the World's side ---------------------------------------------------------------------------------

static const Entity *fighter_at(const World *w, s32 i)
{
    if (!w || i < 0 || i >= w->nentities) return NULL;
    const Entity *e = &w->entities[i];
    if ((e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_ARTICLE) || e->game != SM_GAME_MELEE) return NULL;
    return e;
}

// An animated item's joint (MeleeItemDef.draw_anim, drawn by melee_item_model_pose): joint `joint` in the model's depth-first order
// (the dynamic-bone table's, Item.xBBC: the Fire Flower's flame 0x473 on bones[4]) under its state's animation at the item's frame,
// the root at the item's matrix `root` or, held, the attach bone at the hand's `att` (lb_8000C2F8, as models.c draws it).
static bool item_anim_joint(const World *w, const Entity *e, s32 joint, const f32 root[3][4], const f32 (*att)[4], f32 out[3][4])
{
    const MeleeItem *it = melee_citem(e);
    const MeleeArticle *ar = melee_item_article(w, e);
    const MeleeItemDef *def = melee_item_def(w, e);
    const DataArena *a = ar && ar->article ? world_data(w, SM_GAME_MELEE) : NULL;
    DataAddr md = a ? Article_x10_modelDesc_v(data_ptr(a, ar->article)) : 0;
    DataAddr jroot = md ? ItemModelDesc_x0_joint_v(data_ptr(a, md)) : 0;
    if (!jroot || jroot == 0xFFFFFFFFu || !def) return false;
    HsdTree t;
    if (!hsd_tree_load(a, jroot, &t)) return false;
    bool ok = joint >= 0 && (u32)joint < t.n;
    if (ok) {
        t.t[0] = (Vec3){ 0, 0, 0 }, t.r[0] = (Vec3){ 0, 0, 0 }, t.s[0] = (Vec3){ 1, 1, 1 };   // the root is the item's
        s32 desc = def->descs && it->msid >= 0 && it->msid < def->nstates ? def->descs[it->msid] : it->msid;
        DataAddr states = Article_xC_itemStates_v(data_ptr(a, ar->article));
        DataAddr aj = states && desc >= 0 && desc < MELEE_ITEM_STATES
                          ? ItemStateDesc_x0_anim_joint_v(data_ptr(a, states + (u32)desc * ItemStateDesc_SIZE)) : 0;
        if (aj == 0xFFFFFFFFu) aj = 0;
        u32 id = R32(a, md + 8);   // ItemModelDesc.x8_bone_attach_id
        s32 bone = att && id > 0 && id < t.n ? (s32)id : -1;
        if (aj) hsd_tree_animate(a, &t, aj, it->anim_frame);
        if (bone >= 0) t.t[bone] = (Vec3){ 0, 0, 0 }, t.r[bone] = (Vec3){ 0, 0, 0 }, t.s[bone] = (Vec3){ 1, 1, 1 };
        hsd_tree_world(&t);
        const f32 (*pre)[4] = bone >= 0 ? att : root;
        const RmMtx34 *o = &t.world[joint];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++)
                out[r][c] = pre[r][0] * o->m[0][c] + pre[r][1] * o->m[1][c] + pre[r][2] * o->m[2][c] + (c == 3 ? pre[r][3] : 0.0F);
    }
    hsd_tree_free(&t);
    return ok;
}

static bool entity_joint(const World *w, s32 ent, s32 joint, f32 out[3][4])
{
    const Entity *e = fighter_at(w, ent);
    if (!e) return false;
    if (e->kind == SM_KIND_ARTICLE) {   // an item: its root (melee_item_point's frame)
        const MeleeItem *it = melee_citem(e);
        MeleeMtx mt;
        mskel_srt_mtx(&mt, it->scale, it->rot, e->posture.pos);
        bool held = (it->flags & MIT_HELD) && it->holder >= 0 && it->holder < w->nentities;
        f32 att[3][4];
        if (held) {
            // a held item hangs from its holder's hand (as models.c draws it): its Item.pos is where it was picked up
            MeleeMtx hm;
            melee_joint_mtx(w, &w->entities[it->holder], it->hold_part, &hm);
            Vec3 b = melee_item_attach_back(w, e), sc = it->scale;
            for (int r = 0; r < 3; r++) {
                att[r][0] = mt.m[r][0] = hm.m[r][0] * sc.x;
                att[r][1] = mt.m[r][1] = hm.m[r][1] * sc.y;
                att[r][2] = mt.m[r][2] = hm.m[r][2] * sc.z;
                att[r][3] = hm.m[r][3];
                mt.m[r][3] = hm.m[r][3] + hm.m[r][0] * b.x * sc.x + hm.m[r][1] * b.y * sc.y + hm.m[r][2] * b.z * sc.z;
            }
        }
        // (the scaled-joint ones, Samus's Charge Shot and Mewtwo's Shadow Ball, keep the chain walk below with their scale)
        const MeleeItemDef *idef = joint > 0 ? melee_item_def(w, e) : NULL;
        if (idef && idef->draw_anim && !idef->grand_scale && !idef->child_scale && item_anim_joint(w, e, joint, (const f32(*)[4])mt.m, held ? (const f32(*)[4])att : NULL, out))
            return true;
        // joint n > 0: the model's joint n down the root's first-child chain (itGetJObjGrandchild is 2: Samus's Charge
        // Shot glow follows her charge ball), whose scale is the item's own when it sets one
        const MeleeArticle *ar = joint > 0 ? melee_item_article(w, e) : NULL;
        const DataArena *a = ar && ar->article ? world_data(w, SM_GAME_MELEE) : NULL;
        DataAddr md = a ? Article_x10_modelDesc_v(data_ptr(a, ar->article)) : 0;
        DataAddr j = md ? ItemModelDesc_x0_joint_v(data_ptr(a, md)) : 0;
        if (j == 0xFFFFFFFFu) j = 0;
        for (s32 d = 1; d <= joint && j; d++) {
            const u8 *p = data_ptr(a, j);
            DataAddr child = be_u32(p + 0x8);   // HSD_JObjDesc: child, rotation 0x14, scale 0x20, translation 0x2C
            if (!child) break;
            p = data_ptr(a, child);
            Vec3 r = { be_f32(p + 0x14), be_f32(p + 0x18), be_f32(p + 0x1C) };
            Vec3 sc = { be_f32(p + 0x20), be_f32(p + 0x24), be_f32(p + 0x28) };
            Vec3 t = { be_f32(p + 0x2C), be_f32(p + 0x30), be_f32(p + 0x34) };
            if (d == 2 && it->model_scale > 0.0F && melee_item_def(w, e) && melee_item_def(w, e)->grand_scale) sc = v3(it->model_scale, it->model_scale, it->model_scale);
            MeleeMtx lm, nm;
            mskel_srt_mtx(&lm, sc, r, t);
            for (int rr = 0; rr < 3; rr++)
                for (int c = 0; c < 4; c++)
                    nm.m[rr][c] = mt.m[rr][0] * lm.m[0][c] + mt.m[rr][1] * lm.m[1][c] + mt.m[rr][2] * lm.m[2][c] +
                                  (c == 3 ? mt.m[rr][3] : 0.0F);
            mt = nm;
            j = child;
        }
        memcpy(out, mt.m, sizeof mt.m);
        return true;
    }
    MeleeMtx mt;
    melee_joint_mtx(w, e, joint, &mt);
    memcpy(out, mt.m, sizeof mt.m);
    return true;
}

// An owner's joint: the World's entity, or the puppet's.
static bool ent_joint(MeleeVfx *m, s32 ent, s32 joint, f32 out[3][4])
{
    if (is_puppet(m, ent)) return puppet_joint(m, joint, out);
    return entity_joint(m->w, ent, joint, out);
}

// Whether an owner is still there (its effects on it live on).
static bool owner_live(const MeleeVfx *m, s32 ent) { return is_puppet(m, ent) || fighter_at(m->w, ent) != NULL; }

static bool resolve(void *user, const MptAnchor *a, f32 out[3][4])
{
    MeleeVfx *m = user;
    if (a->kind == MV_ANCHOR_FIGHTER) return ent_joint(m, (s32)a->id, a->joint, out);
    if (a->kind == MV_ANCHOR_EFFECT) {
        if (a->id >= MV_MAX_INST) return false;
        MvInst *in = &m->inst[a->id];
        if (!in->alive || !in->world_ok || a->joint >= in->nworld) return false;
        memcpy(out, in->world[a->joint].m, sizeof in->world[0].m);
        return true;
    }
    return false;
}

static f32 owner_scale(MeleeVfx *m, s32 ent)
{
    if (is_puppet(m, ent)) return m->pup.scale;
    const Entity *e = fighter_at(m->w, ent);
    if (e && e->kind == SM_KIND_ARTICLE) return melee_citem(e)->model_scale > 0.0F ? melee_citem(e)->model_scale : 1.0F;   // the item's JObj scale
    if (!e || e->kind != SM_KIND_FIGHTER) return 1.0F;
    return e->pose.bone[0].s.y;   // the root joint's scale (HSD_JObjGetScale(GET_JOBJ(gobj)).y)
}

static f32 owner_facing(MeleeVfx *m, s32 ent)
{
    if (is_puppet(m, ent)) return m->pup.facing < 0.0F ? -1.0F : 1.0F;
    const Entity *e = fighter_at(m->w, ent);
    return e && e->posture.facing < 0 ? -1.0F : 1.0F;
}

// --- instances ------------------------------------------------------------------------------------------

static MvInst *inst_new(MeleeVfx *m)
{
    for (u32 i = 0; i < MV_MAX_INST; i++)
        if (!m->inst[i].alive) {
            memset(&m->inst[i], 0, sizeof m->inst[i]);
            m->inst[i].alive = 1;
            m->inst[i].alpha = 1.0F;
            m->inst[i].kalpha = 1.0F;
            m->inst[i].entity = -1;
            m->inst[i].joint = -1;
            m->inst[i].variant = -1;
            m->inst[i].s = (Vec3){ 1, 1, 1 };
            return &m->inst[i];
        }
    return NULL;
}

static u32 inst_index(const MeleeVfx *m, const MvInst *in) { return (u32)(in - m->inst); }

static void inst_kill(MeleeVfx *m, MvInst *in)
{
    // the generators on its joints go with it (efLib_Destroy -> hsd_8039D688)
    u32 idx = inst_index(m, in);
    for (u16 gi = m->ps.ghead; gi != MPT_NONE;) {
        MptGen *g = &m->ps.g[gi];
        u16 nx = g->next;
        if (g->anchor.kind == MV_ANCHOR_EFFECT && g->anchor.id == idx) mpt_gen_kill(&m->ps, g);
        gi = nx;
    }
    in->alive = 0;
}

// The joint matrices of an instance's current frame, the root put where the spawner and the
// attachment say, billboards turned to the camera later (drawing).
static void inst_world(MeleeVfx *m, MvInst *in)
{
    MvDesc *d = in->desc;
    in->world_ok = false;
    // (a descriptor read past its bank's table: no frames, or more joints than an instance holds)
    if (!d || !d->nframes || !d->nj || d->nj > 64) return;
    u32 f = (u32)(in->frame < 0 ? 0 : in->frame);
    if (f >= d->nframes) f = d->loop && d->nframes ? f % d->nframes : d->nframes - 1;
    BonePose bp[64];
    memcpy(bp, &d->pose[f * d->nj], sizeof *bp * d->nj);
    // the root: the spawner's SRT where the root has no track of its own (a track would overwrite it
    // at the next HSD_JObjAnimAll); a root's own translation track is relative to the spawn point
    BonePose rest0 = d->pose[0];
    Vec3 at = in->t;
    f32 jm[3][4];
    if (in->attach && in->entity >= 0 && ent_joint(m, in->entity, in->joint, jm)) {
        at = (Vec3){ jm[0][3], jm[1][3], jm[2][3] };
        if (in->update == MVU_SETOFFSETY_FROMPARAMY) at.y += in->params.y;
    }
    bp[0].t = (Vec3){ at.x + (bp[0].t.x - rest0.t.x), at.y + (bp[0].t.y - rest0.t.y), at.z + (bp[0].t.z - rest0.t.z) };
    bp[0].r[0] = in->r.x + (bp[0].r[0] - rest0.r[0]);
    bp[0].r[1] = in->r.y + (bp[0].r[1] - rest0.r[1]);
    bp[0].r[2] = in->r.z + (bp[0].r[2] - rest0.r[2]);
    bp[0].s = (Vec3){ in->s.x * bp[0].s.x, in->s.y * bp[0].s.y, in->s.z * bp[0].s.z };
    MeleeMtx w[64];
    mskel_world_all(&d->sk, bp, w);
    if (in->attach == 2 && in->entity >= 0 && ent_joint(m, in->entity, in->joint, jm)) {
        // a rotation constraint (lb_8000C290): the root turns with the joint (its scale taken out)
        f32 rot[3][3];
        for (int c = 0; c < 3; c++) {
            f32 l = sqrtf(jm[0][c] * jm[0][c] + jm[1][c] * jm[1][c] + jm[2][c] * jm[2][c]);
            for (int r = 0; r < 3; r++) rot[r][c] = l > 0.0F ? jm[r][c] / l : 0.0F;
        }
        Vec3 o = { w[0].m[0][3], w[0].m[1][3], w[0].m[2][3] };
        for (u32 j = 0; j < d->nj; j++) {
            MeleeMtx r;
            for (int row = 0; row < 3; row++) {
                for (int c = 0; c < 4; c++) {
                    f32 v = c < 3 ? 0.0F : 0.0F;
                    for (int k = 0; k < 3; k++) {
                        f32 src = c < 3 ? w[j].m[k][c] : (w[j].m[k][3] - (k == 0 ? o.x : k == 1 ? o.y : o.z));
                        v += rot[row][k] * src;
                    }
                    r.m[row][c] = v;
                }
                r.m[row][3] += row == 0 ? o.x : row == 1 ? o.y : o.z;
            }
            w[j] = r;
        }
    }
    for (u32 j = 0; j < d->nj; j++) memcpy(in->world[j].m, w[j].m, sizeof w[j].m);
    in->nworld = d->nj;
    in->world_ok = true;
}

// efLib_SpawnParticleEffect: a particle key or particle joint of an effect model. `dynamic` is the
// animation track's (efLib_Cb_DPtcl: attached for good), else the joint's own (efLib_Cb_SPtcl: the
// joint's frame taken once). The "root" is the effect's root joint (its rotation, scale, translation).
static void ptcl_effect(MeleeVfx *m, MvInst *in, u16 joint, u32 bank, u32 id, bool dynamic)
{
    MptAnchor an = { MV_ANCHOR_EFFECT, 0, joint, inst_index(m, in) };
    MptGen *g = NULL;
    MptSrt *t = NULL;
    u32 own_bank = id / 1000;
    switch (id) {
    case 0x4A38: case 0x4A39: case 0x4A3A: case 0xB798: case 0xB799: case 0xB79A:   // attach, the root's rot.y
    case 0x2D: case 0x2E: case 0x31:                                                  // attach, scale follows
    case 0x127:                                                                       // attach, rot.y and scale
    case 0x2: case 0x6: case 0xA3: case 0xA7: case 0xAA: case 0xF2: case 0x12A: case 0x132: case 0x133:   // scale
        if (!bank_load(m, own_bank)) return;
        g = mpt_gen_attach(&m->ps, 0, own_bank, id, an);
        if (!g) return;
        t = mpt_gen_add_srt(&m->ps, g, 0);
        if (!t) {
            mpt_gen_kill(&m->ps, g);
            return;
        }
        t->gen = (u16)(g - m->ps.g);
        g->type = (u16)((g->type & ~0x600u) | 0x800u);
        if (id == 0x2D || id == 0x2E || id == 0x31) g->type |= 0x1000;
        else if (id == 0x127) t->rot.y = in->r.y, t->scale = in->s;
        else if (id >= 0x4A38 || id == 0xB798) t->rot.y = in->r.y;
        else t->scale = in->s;
        break;
    case 0x16D: case 0x16E: case 0x16F: case 0x170: case 0x7E2:   // standalone at the root, its rot.y
    case 0xE3:                                                    // standalone at the joint, the root's scale
        if (!bank_load(m, own_bank)) return;
        g = mpt_gen_new(&m->ps, 0, own_bank, id);
        if (!g) return;
        t = mpt_gen_add_srt(&m->ps, g, 1);
        if (!t) {
            mpt_gen_kill(&m->ps, g);
            return;
        }
        if (id == 0xE3) {
            t->scale = in->s;
            if (joint < in->nworld) t->translate = (Vec3){ in->world[joint].m[0][3], in->world[joint].m[1][3], in->world[joint].m[2][3] };
        } else {
            t->rot.y = in->r.y, t->translate = in->t;
        }
        break;
    case 0xD4: case 0x243:   // link 2, standalone: the root's rot.z and translation (and scale)
        if (!bank_load(m, bank)) return;
        g = mpt_gen_new(&m->ps, 2, bank, id);
        if (!g) return;
        t = mpt_gen_add_srt(&m->ps, g, 1);
        if (!t) {
            mpt_gen_kill(&m->ps, g);
            return;
        }
        t->rot.z = in->r.z, t->translate = in->t;
        if (id == 0xD4) t->scale = in->s;
        break;
    default: {
        if (!bank_load(m, bank)) return;
        u32 link = (id == 0xFC || id == 0xFF || id == 0xF7 || id == 0x7918) ? 1 : 0;
        g = dynamic ? mpt_gen_attach(&m->ps, link, bank, id, an) : mpt_gen_attach_once(&m->ps, link, bank, id, an);
        break;
    }
    }
    if (g) g->owner = in->group, m->st.generators++;
}

static void fire_keys(MeleeVfx *m, MvInst *in)
{
    MvDesc *d = in->desc;
    while (d && in->dp_next < d->ndp && d->dp[in->dp_next].frame <= (f32)in->frame) {
        const MvDp *k = &d->dp[in->dp_next++];
        ptcl_effect(m, in, k->joint, k->bank, k->id, true);
    }
}

// Per-frame callbacks (efLib_Cb_*) that change what shows.
static void inst_update(MeleeVfx *m, MvInst *in)
{
    switch (in->update) {
    case MVU_SETROTY_FROMFIGHTERDIR: in->r.y = owner_facing(m, in->entity) < 0 ? -kPi / 2 : kPi / 2; break;
    case MVU_SETSCALEROTY_FROMFIGHTER: {
        f32 s = owner_scale(m, in->entity);
        in->s = (Vec3){ s, s, s };
        in->r.y = owner_facing(m, in->entity) < 0 ? -kPi / 2 : kPi / 2;
        break;
    }
    case MVU_SETROTYZ_FROMFIGHTER:
    case MVU_SETROTYZ_FROMPARAMZ_FIGHTERDIR: {
        f32 f = owner_facing(m, in->entity);
        in->r.y = f < 0 ? -kPi / 2 : kPi / 2;
        if (in->update == MVU_SETROTYZ_FROMFIGHTER) in->r.z = f < 0 ? kPi / 2 - in->params.x : -(kPi / 2 - in->params.x);
        if (in->update == MVU_SETROTYZ_FROMPARAMZ_FIGHTERDIR) in->r.z = f < 0 ? in->params.z : -in->params.z;
        break;
    }
    case MVU_SETSCALE_FROMPARAMX: in->s.x *= in->params.x, in->s.y *= in->params.x, in->s.z *= in->params.x; break;
    case MVU_FALL_FROMPARAMY:
        in->params.y -= 0.2F;
        in->t.x += sinf(in->r.y);
        in->t.y += in->params.y;
        in->t.z += cosf(in->r.y);
        in->r.x += 0.5F;
        break;
    case MVU_APPLYSTOREDALPHA: {
        // ftCo_Guard.c inlineD0 -> efLib_SetParamAlpha: x2F4 + (int)(light shield * (255 - x2F4)); and
        // EF_SCALE_INHERIT: the shield joint's scale (ftCo_80091D58)
        const Entity *e = fighter_at(m->w, in->entity);
        if (!e || e->kind != SM_KIND_FIGHTER) break;
        f32 base = CD(m->w, x2F4);
        f32 al = base + (f32)(s32)(melee_cext(e)->h.lightshield * (255.0F - base));
        in->kalpha = (f32)(u8)(s32)al / 255.0F;
        f32 jm[3][4];
        if (in->joint >= 0 && ent_joint(m, in->entity, in->joint, jm)) {
            // ref: eflib.c:efLib_Update (HSD_MtxGetScale, then x = z = y): the matrix's y scale, column 1 with its
            // part along column 0 taken out (HSD_MtxGetScale, mtx.c); Mr. Game & Watch's flat root squashes x
            // alone (x0.01), so column 0's length would shrink his bubble to nothing
            f32 c0 = sqrtf(jm[0][0] * jm[0][0] + jm[1][0] * jm[1][0] + jm[2][0] * jm[2][0]);
            f32 d = c0 > 0.0F ? (jm[0][0] * jm[0][1] + jm[1][0] * jm[1][1] + jm[2][0] * jm[2][1]) / c0 : 0.0F;
            f32 vx = jm[0][1], vy = jm[1][1], vz = jm[2][1];
            if (c0 > 0.0F) vx -= d * jm[0][0] / c0, vy -= d * jm[1][0] / c0, vz -= d * jm[2][0] / c0;
            f32 l = sqrtf(vx * vx + vy * vy + vz * vz);
            in->s = (Vec3){ l, l, l };
        }
        break;
    }
    case MVU_LIFETIMEENDSPAWN:
        // efLib_Cb_LifetimeEndSpawn: on its last frame a generator (bank 0, 0x1AB) takes over on the fighter's part 85, and
        // the effect lives on 0x27 frames
        if (in->life == 1) {
            const Entity *e = fighter_at(m->w, in->entity);
            if (e && e->kind == SM_KIND_FIGHTER && bank_load(m, 0)) {
                s32 j = 85;   // fp->parts[85] (the parts array runs in joint order)
                MptAnchor an = { MV_ANCHOR_FIGHTER, 0, (u16)(j < 0 ? 0 : j), (u32)in->entity };
                MptGen *g = mpt_gen_attach(&m->ps, 0, 0, 0x1AB, an);
                if (g) g->owner = in->group, g->ent1 = (s16)(in->entity + 1), m->st.generators++;
            }
            in->update = MVU_NONE;
            in->life = 0x27;
        }
        break;
    case MVU_FTMR_SPECIALLW:
    case MVU_FTLG_SPECIALLW:
    case MVU_FTKP_SPECIALHI: {
        // the effect's second child (the ground ring) shows only in the ground state: Mario 349, Luigi 357 (Cb_ftMr /
        // ftLg_SpecialLw); Bowser's second effect on 359 (Cb_ftKp_SpecialHi). The floor tilt is not applied.
        const Entity *e = fighter_at(m->w, in->entity);
        if (!e || e->kind != SM_KIND_FIGHTER || !in->desc) break;
        const MvDesc *d = in->desc;
        s32 root = 0;
        if (in->update != MVU_FTKP_SPECIALHI) {   // the child after the first child of the root
            s32 c1 = -1, c2 = -1;
            for (u32 j = 1; j < d->nj; j++)
                if (d->h.tree.parent[j] == 0) {
                    if (c1 < 0) c1 = (s32)j;
                    else if (c2 < 0) c2 = (s32)j;
                }
            root = c2;
        }
        s32 ground_ms = in->update == MVU_FTMR_SPECIALLW ? 349 : in->update == MVU_FTLG_SPECIALLW ? 357 : 359;
        if (root > 0) in->hide_root = (s16)root, in->hide_state = e->sm.id == ground_ms ? 2 : 1;
        else if (in->update == MVU_FTKP_SPECIALHI) in->hide_state = e->sm.id == ground_ms ? 0 : 3;   // the whole effect
        break;
    }
    case MVU_SETOFFSET_FROMPARAMS:
        in->params.y -= 0.1F;
        in->t.x += in->params.x, in->t.y += in->params.y, in->t.z += in->params.z;
        break;
    default: break;
    }
    if (in->face_owner) in->r.y = owner_facing(m, in->entity) < 0 ? -kPi / 2 : kPi / 2;
}

// efLib_Update: the lifetime, then the animation's next frame, then the callback.
static void inst_step(MeleeVfx *m, MvInst *in)
{
    if (in->fading) {
        in->alpha -= 0.25F;
        if (in->alpha <= 0.0F) {
            inst_kill(m, in);
            return;
        }
    }
    if (in->entity >= 0 && !in->attach && in->destroy_on_change == 0 && 0) return;
    if (in->entity >= 0 && in->attach && !owner_live(m, in->entity)) {   // its fighter or item is gone
        inst_kill(m, in);
        return;
    }
    // ref: item.c:Item_8026A8EC -> efLib_DestroyAll(item): every effect whose parent_gobj is the item ends with it, placed ones too
    // (the thrown egg's shards, 0x4CF, end with the broken egg's x4 frames)
    if (in->item_owned) {
        const Entity *e = fighter_at(m->w, in->entity);
        if (!e || e->kind != SM_KIND_ARTICLE || e->link.gen != in->owner_gen) {
            inst_kill(m, in);
            return;
        }
    }
    if (in->paused) return;
    if (in->life && --in->life == 0) {
        inst_kill(m, in);
        return;
    }
    in->frame++;
    inst_update(m, in);
    inst_world(m, in);
    fire_keys(m, in);
    // the particle joints, on the frame they first show (HSD_JObjDisp -> efLib_Cb_SPtcl)
    MvDesc *d = in->desc;
    for (u32 k = 0; d && k < d->nsp && k < 32; k++) {
        if (in->sp_done & (1u << k)) continue;
        in->sp_done |= 1u << k;
        ptcl_effect(m, in, d->sp[k].joint, d->sp[k].bank, d->sp[k].id, false);
    }
}

// --- spawning --------------------------------------------------------------------------------------------

typedef struct SpawnArgs {
    s32 entity;               // parent (-1 none)
    s32 joint, joint2;
    Vec3 pos;                 // resolved world position (POS kinds)
    bool have_pos;
    f32 f[4];                 // float arguments, consumed in order
    u32 nf;
    u32 colour;               // a KO blast's colour index
    bool destroy_on_change;
    u32 group;
} SpawnArgs;

static f32 take(SpawnArgs *a, u32 *i) { return *i < a->nf ? a->f[(*i)++] : 0.0F; }

static void gen_owner(MeleeVfx *m, MptGen *g, const SpawnArgs *a)
{
    (void)m;
    if (g) g->owner = a->group;
}

// The KO blast's colours (PlCo pData[18] / [19] by the colour index): konst, tev0.
static void ko_colours(MeleeVfx *m, u32 idx, u32 *c1, u32 *c2)
{
    *c1 = 0xFFFFFF, *c2 = 0xFFFFFF;
    const World *w = m->w;
    if (!w) return;
    const MatchAssets *as = world_assets(w);
    const DataArena *a = &as->data[SM_GAME_MELEE];
    DataAddr pd = as->game_words[SM_GAME_MELEE][MELEE_WORD_PDATA];
    if (!pd || !a->mem) return;
    DataAddr t1 = R32(a, pd + 18 * 4), t2 = R32(a, pd + 19 * 4);
    if (t1 && in_arena(a, t1 + 4 * idx, 3)) {
        const u8 *p = data_ptr(a, t1 + 4 * idx);
        *c1 = (u32)p[0] << 16 | (u32)p[1] << 8 | p[2];
    }
    if (t2 && in_arena(a, t2 + 4 * idx, 3)) {
        const u8 *p = data_ptr(a, t2 + 4 * idx);
        *c2 = (u32)p[0] << 16 | (u32)p[1] << 8 | p[2];
    }
}

static bool play_row(MeleeVfx *m, const MvfxRow *r, SpawnArgs *a, u32 *argi)
{
    u32 fl = r->flags;
    s32 jarg = r->joint == MVJ_VA2 ? a->joint2 : r->joint == MVJ_PART1 ? 1 : a->joint;
    // the first argument: a position, or a joint (on it, or its position)
    Vec3 pos = a->pos;
    if (!a->have_pos && a->entity >= 0 && jarg >= 0 && (r->arg == MVA_POS || r->arg == MVA_JOINTPOS)) {
        f32 jm[3][4];
        if (ent_joint(m, a->entity, jarg, jm)) pos = (Vec3){ jm[0][3], jm[1][3], jm[2][3] };
    }
    if (r->kind == MVK_GEN) {
        u32 bank = r->target / 1000;
        if (!bank_load(m, bank)) return false;
        u32 link = (r->target == 0x121) ? 2 : (r->target == 0xFF || r->target == 0x7918 || r->target == 0xFC || r->target == 0xF7) ? 1 : 0;
        MptGen *g = NULL;
        MptAnchor an = { MV_ANCHOR_FIGHTER, 0, (u16)(jarg < 0 ? 0 : jarg), (u32)(a->entity < 0 ? 0 : a->entity) };
        bool on_joint = r->arg == MVA_JOINT && a->entity >= 0 && jarg >= 0;
        if (on_joint && (fl & MVF_SETPOS)) {
            // efLib_CreateGenerator_AppSRT_SetPos: an SRT generator that follows the joint + offset
            g = mpt_gen_new(&m->ps, 0, bank, r->target);
            if (g) {
                g->anchor = an;
                g->type = (u16)((g->type & ~0x600u) | 0x100u | 0x800u);
                MptSrt *t = mpt_gen_add_srt(&m->ps, g, 0);
                if (t) {
                    // ref: efLib_Cb_AccumOffset_FromParams: the joint's world position plus the script's raw offset
                    // (ftCo_8009F834 passes arg5, not the jittered point), in world axes
                    f32 jm[3][4];
                    g->srt_off = a->pos;
                    t->gen = (u16)(g - m->ps.g);
                    t->translate = a->pos;
                    if (ent_joint(m, a->entity, jarg, jm)) t->translate = (Vec3){ jm[0][3] + a->pos.x, jm[1][3] + a->pos.y, jm[2][3] + a->pos.z };
                }
                // The effect's own lifetime (efasync 0x446: 0x16, 0x448: 0xB4) ends the effect object, not the generator:
                // the generator keeps its command list's genlife (0x1B and 0x92: 1, one burst). Only an unlimited one
                // (genlife 0) is held to the effect's life.
                if (r->life && !g->genlife) g->genlife = r->life;
            }
        } else if (on_joint && (fl & MVF_SRT_FOLLOW)) {
            // eflib_create_generator_add_appsrt: attached, in an SRT whose translation follows the joint
            g = mpt_gen_attach(&m->ps, 0, bank, r->target, an);
            if (g) {
                MptSrt *t = mpt_gen_add_srt(&m->ps, g, 0);
                if (t) {
                    t->gen = (u16)(g - m->ps.g);
                    g->type = (u16)((g->type & ~0x600u) | 0x800u);
                    if (fl & MVF_FACING_ARG) t->rot.y = take(a, argi) < 0.0F ? -kPi / 2 : kPi / 2;
                    if (fl & MVF_SCALE_ARG) {
                        f32 s = take(a, argi);
                        t->scale = (Vec3){ s, s, s };
                    }
                    if (fl & MVF_OWNER_SCALE) {
                        f32 s = owner_scale(m, a->entity);
                        t->scale = (Vec3){ s, s, s };
                    }
                    f32 jm[3][4];
                    if (ent_joint(m, a->entity, jarg, jm)) t->translate = (Vec3){ jm[0][3], jm[1][3], jm[2][3] };
                } else {
                    mpt_gen_kill(&m->ps, g);
                    g = NULL;
                }
            }
        } else if (on_joint) {
            g = (fl & MVF_ONCE) ? mpt_gen_attach_once(&m->ps, 0, bank, r->target, an)
                                : mpt_gen_attach(&m->ps, 0, bank, r->target, an);
            if (g && (fl & MVF_NOTURN)) g->type &= (u16)~0x400u;
        } else if (fl & (MVF_SRT)) {
            // efLib_CreateGenerator_AddAppSRT / _Translate_FacingDir: a still SRT at the position
            g = mpt_gen_new(&m->ps, link, bank, r->target);
            if (g) {
                MptSrt *t = mpt_gen_add_srt(&m->ps, g, 1);
                if (t) {
                    t->translate = pos;
                    if (fl & MVF_FACING_ARG) {
                        f32 dir = take(a, argi);
                        if (fl & MVF_NEGDIR) dir = -dir;
                        if (dir < 0.0F) g->kind |= 0x40000;
                        t->rot.y = dir < 0.0F ? -kPi / 2 : kPi / 2;
                    }
                    if (fl & MVF_ICE_ROTY) t->rot.y = take(a, argi) < 0.0F ? 0.0F : -kPi;
                    if (fl & MVF_ROTY90) t->rot.y = kPi / 2;
                    if (fl & MVF_ROTZ_ARG) t->rot.z = take(a, argi);
                    if (fl & MVF_SCALE_ARG) {
                        f32 s = take(a, argi);
                        t->scale = (Vec3){ s, s, s };
                    }
                    if (fl & MVF_SCALE_CONST) t->scale = (Vec3){ r->k, r->k, r->k };
                    if (fl & MVF_OWNER_SCALE) {
                        f32 s = owner_scale(m, a->entity);
                        t->scale = (Vec3){ s, s, s };
                    }
                } else {
                    mpt_gen_kill(&m->ps, g);
                    g = NULL;
                }
            }
        } else {
            g = mpt_gen_new(&m->ps, link, bank, r->target);   // efLib_CreateGenerator
            if (g) g->pos = pos;
        }
        gen_owner(m, g, a);
        if (g && on_joint) g->ent1 = (s16)(a->entity + 1), g->on_change = a->destroy_on_change;
        if (g) m->st.generators++;
        return g != NULL;
    }
    // a model effect
    MvDesc *d = desc_get(m, r->target);
    if (!d) return false;
    MvInst *in = inst_new(m);
    if (!in) return false;
    in->desc = d;
    in->group = a->group;
    in->entity = (s16)a->entity;
    {
        const Entity *oe = fighter_at(m->w, a->entity);
        in->item_owned = oe && oe->kind == SM_KIND_ARTICLE;
        in->owner_gen = oe ? oe->link.gen : 0;
    }
    in->serial = 0;
    in->destroy_on_change = a->destroy_on_change;
    in->life = d->lifetime >= 1.0F ? (s32)d->lifetime + 1 : 0;
    if (r->life) in->life = r->life;
    in->frame = 0;
    in->update = r->update;
    in->t = pos;
    if (r->arg == MVA_JOINT && a->entity >= 0 && jarg >= 0) {
        in->attach = (fl & MVF_CHILD) ? 2 : 1;
        in->joint = (s16)jarg;
        f32 jm[3][4];
        if (ent_joint(m, a->entity, jarg, jm)) in->t = (Vec3){ jm[0][3], jm[1][3], jm[2][3] };
    }
    if (fl & (MVF_OWNER_SCALE)) {
        f32 s = owner_scale(m, a->entity);
        in->s = (Vec3){ s, s, s };
    }
    if (fl & MVF_FACE_OWNER) in->face_owner = 1;
    if (fl & MVF_FACING_ARG) in->r.y = take(a, argi) < 0.0F ? -kPi / 2 : kPi / 2;
    if (fl & MVF_ROTY90) in->r.y = kPi / 2;
    if (fl & MVF_ROTZ_ARG) in->r.z = take(a, argi);
    if (fl & MVF_RANDROTZ) in->r.z = 2.0F * kPi * rndf(m);
    if (fl & MVF_DMG_SCALE) {   // 0x3E8: 0.04 * damage + 0.3, clamped to [0.3, 1.5]
        f32 s = 0.04F * take(a, argi) + 0.3F;
        if (s < 0.3F) s = 0.3F;
        if (s > 1.5F) s = 1.5F;
        in->s = (Vec3){ s, s, s };
    } else if (fl & MVF_SCALE_ARG) {
        f32 s = take(a, argi);
        in->s = (Vec3){ s, s, s };
    }
    if (fl & MVF_KONST_ARG) {
        if (r->gfx == 0x42B && !mv_env(3)) {
            u32 c1, c2;
            ko_colours(m, a->colour, &c1, &c2);
            in->variant = desc_variant(m, r->target, d, 0, c1, c2, 1, false);
        } else if (r->gfx >= 0x417 && r->gfx <= 0x419 && !mv_env(3)) {
            // the shield bubble (efAsync_Dispatch 0x417-0x419): tev0 the player's colour (PlCo
            // pData[18] by Player_GetUnk45), konst white (grey for 0x606060); 0x417's second TObj,
            // 0x419's seven joints
            u32 c1, c2;
            ko_colours(m, a->colour, &c1, &c2);
            u32 konst = c1 == 0x606060 ? 0x808080 : 0xFFFFFF;
            in->variant = desc_variant(m, r->target, d, r->gfx == 0x417 ? 1 : 0, konst, c1, r->gfx == 0x419 ? 7 : 1, true);
        }
    }
    if (in->update == MVU_SETSCALE_FROMPARAMX) in->params.x = take(a, argi);
    if (in->update == MVU_SETROTYZ_FROMFIGHTER) in->params.x = take(a, argi);   // the fighter's angle (mv x4)
    // efAsync_Dispatch 0x490 / 0x50C: params.z = the call's float (Falcon Kick's / Wizard's Foot's flame tilt in the air,
    // speciallw_flame_particle_angle), which efLib_Cb_SetRotYZ_FromParamZ_FighterDir turns the model by
    if (in->update == MVU_SETROTYZ_FROMPARAMZ_FIGHTERDIR) in->params.z = take(a, argi);
    if (in->update == MVU_FALL_FROMPARAMY) in->params.y = 0.4F * rndf(m) + 2.8F, in->r.y = 2.0F * kPi * rndf(m);
    if (in->update == MVU_SETOFFSET_FROMPARAMS) {   // efSync_Spawn 0x4CF / 0x4D0: a shard thrown along two random angles
        // The code also turns the shard's joint by them (HSD_JObjSetRotationY / X), but Dolphin's frames show every shard at
        // the model's rest orientation (a white face, green at the bottom), never edge-on: the turn is left out (claim
        // melee.gfx.egg-shards-orientation)
        f32 ry = 2.0F * kPi * rndf(m), rx = 2.0F * kPi * rndf(m);
        in->params = (Vec3){ 2.0F * cosf(rx) * sinf(ry), 2.0F * sinf(rx), 2.0F * cosf(rx) * cosf(ry) };
    }
    inst_update(m, in);
    inst_world(m, in);
    fire_keys(m, in);   // the spawn's HSD_JObjAnimAll: the keys at frame 0
    m->st.effects++;
    return true;
}

// ref: ef/efsync.c:efSync_Spawn 0x4CF / 0x4D0 (Yoshi's egg shell breaking; 0x4CF takes a scale argument, 0x4D0 is 1): twelve
// shards, each model 0x1E or 0x1F (0x4D0: 0x1C / 0x1D) by HSD_Randf() < 0.5, at the position, scaled, flying 2 units a frame
// along two random angles and falling 0.1 a frame more each frame (efLib_Cb_SetOffset_FromParams; play_row), for 0x32 frames.
// The generated table lists the loop's four model calls (MVF_SPECIAL rows, which play_gfx skips), not the loop.
static bool egg_shards(MeleeVfx *m, u32 gfx, SpawnArgs *a)
{
    const MvfxRow *rows[2] = { NULL, NULL };   // [0] the < 0.5 pick, [1] the other
    u32 want[2] = { gfx == 0x4D0 ? 0x1Cu : 0x1Eu, gfx == 0x4D0 ? 0x1Du : 0x1Fu };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMvfxRows); i++)
        for (u32 k = 0; k < 2; k++)
            if (kMvfxRows[i].gfx == gfx && kMvfxRows[i].target == want[k]) rows[k] = &kMvfxRows[i];
    if (!rows[0] || !rows[1]) return false;
    bool any = false;
    for (u32 n = 0; n < 12; n++) {
        MvfxRow r = *rows[rndf(m) < 0.5F ? 0 : 1];
        r.flags = gfx == 0x4CF ? MVF_SCALE_ARG : 0;
        r.update = MVU_SETOFFSET_FROMPARAMS;
        r.life = 0x32;
        u32 argi = 0;
        any |= play_row(m, &r, a, &argi);
    }
    if (!any) m->st.unknown_ids++;
    return any;
}

// efSync_Spawn(gfx, ...): every row of the id, in order.
static bool play_gfx(MeleeVfx *m, u32 gfx, SpawnArgs *a)
{
    if (mv_env(0)) fprintf(stderr, "mvfx: gfx %#x entity %d joint %d pos %.2f %.2f %.2f have %d nf %u\n", gfx, a->entity, a->joint, a->pos.x, a->pos.y, a->pos.z, a->have_pos, a->nf);
    if (gfx < 0x250 || gfx / 1000 == 30) {   // a raw generator (efLib_CreateGenerator)
        if (!bank_load(m, gfx / 1000)) return false;
        MptGen *g = mpt_gen_new(&m->ps, 0, gfx / 1000, gfx);
        if (!g) return false;
        Vec3 pos = a->pos;
        if (!a->have_pos && a->entity >= 0 && a->joint >= 0) {
            f32 jm[3][4];
            if (ent_joint(m, a->entity, a->joint, jm)) pos = (Vec3){ jm[0][3], jm[1][3], jm[2][3] };
        }
        g->pos = pos;
        gen_owner(m, g, a);
        m->st.generators++;
        return true;
    }
    if (gfx == 0x479 && !m->bank[1].loaded) gfx = 0x506;   // efSync_Spawn: the coin without Mario's bank
    if (gfx == 0x4CF || gfx == 0x4D0) return egg_shards(m, gfx, a);
    u32 argi = 0;
    bool any = false, rand8 = false;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMvfxRows); i++) {
        const MvfxRow *r = &kMvfxRows[i];
        if (r->gfx != gfx) continue;
        // Kirby's Final Cutter blade (efAlt_Spawn 0x494): three model effects, the first two on the call's first joint
        // (parts[R3rdNa]), the third (0x138A) on its second (parts[TransN]); the generator marks them part-bound
        MvfxRow blade;
        if (gfx == 0x494) {
            blade = *r;
            blade.flags &= ~MVF_SPECIAL;
            if (r->target == 0x138A) blade.joint = MVJ_VA2;
            r = &blade;
        }
        if (r->flags & MVF_SPECIAL) continue;   // loops and part-bound multi-effects: not played
        if (r->flags & MVF_RAND8) {             // the hit spark's HSD_Randi(8) == 0
            rand8 = rndf(m) < 0.125F;
            if (!rand8) continue;
        }
        if ((r->flags & MVF_ELSE) && rand8) continue;
        u32 ai = argi;
        any |= play_row(m, r, a, &ai);
        if (!(r->flags & MVF_RAND8)) argi = ai;
    }
    if (!any) m->st.unknown_ids++;
    return any;
}

// ftCo_8009F834: a script GFX command's bone, offset with random range, and spawn kind by id.
static void quake_new(MeleeVfx *m, const World *w, s32 kind, u32 group, bool script, bool item);

static void script_gfx(MeleeVfx *m, const World *w, const Entity *e, const u32 *wd, u32 n, SpawnArgs *a)
{
    if (n < 5) return;
    // e NULL: the puppet (melee_vfx_puppet_gfx), its kind and bones its own
    const bool pup = !e && is_puppet(m, a->entity);
    if (!e && !pup) return;
    s32 kind = pup ? m->pup.kind : e->kind == SM_KIND_FIGHTER ? melee_char(w, e)->base.kind : -1;
    u32 bone = (wd[0] >> 18) & 0xFF;
    bool common = (wd[0] >> 17) & 1, destroy = (wd[0] >> 16) & 1, unk_bone = (wd[0] >> 15) & 1;
    u32 gfx = wd[1] >> 16;
    if (gfx >= 0x513 && gfx <= 0x515) {   // ref: ftCo_8009F834: efAsync_Spawn kind 8 = Camera_RequestQuake(gfx - 0x513 + Small)
        quake_new(m, w, MELEE_QUAKE_SMALL + (s32)(gfx - 0x513), a->group, true, false);
        return;
    }
    Vec3 off = { 0.003906F * (f32)(s16)(wd[2] >> 16), 0.003906F * (f32)(s16)(wd[2] & 0xFFFF), 0.003906F * (f32)(s16)(wd[3] >> 16) };
    Vec3 range = { 0.003906F * (f32)(wd[3] & 0xFFFF), 0.003906F * (f32)(wd[4] >> 16), 0.003906F * (f32)(wd[4] & 0xFFFF) };
    if (unk_bone && kind >= 0) bone = (u32)ft_x8_byte(m, kind, 0x12);
    s32 joint = (s32)bone;
    if (bone == 0x8D && kind >= 0) {   // ft_data->x54[] cycled
        MvFighter *f = fighter_data(m, kind);
        u32 ei = (u32)a->entity & 7;
        DataAddr x54 = f ? R32(&f->arena, f->ftdata + 0x54) : 0;
        joint = x54 && in_arena(&f->arena, x54 + m->x54_cycle[ei], 1) ? *data_ptr(&f->arena, x54 + m->x54_cycle[ei]) : 0;
        if (++m->x54_cycle[ei] >= 5) m->x54_cycle[ei] = 0;
    } else if (bone == 0x8E && kind >= 0) {
        joint = ft_x8_byte(m, kind, 0x10);
    } else if (common && pup && bone < MELEE_PARTS) {
        joint = puppet_common(m, bone);
        if (joint < 0) joint = 0;
    } else if (common && !pup && e->kind == SM_KIND_FIGHTER && bone < MELEE_PARTS) {
        joint = melee_char(w, e)->part_joint[bone];
        if (joint < 0) joint = 0;
    }
    a->joint = joint;
    a->destroy_on_change = destroy;
    // the jittered offset in the joint's space, then (for the position kinds) the world point
    Vec3 jit = { off.x + 2.0F * range.x * (rndf(m) - 0.5F), off.y + 2.0F * range.y * (rndf(m) - 0.5F),
                 off.z + 2.0F * range.z * (rndf(m) - 0.5F) };
    f32 jm[3][4];
    bool have = pup ? puppet_joint(m, joint, jm) : entity_joint(w, a->entity, joint, jm);
    Vec3 wp = have ? (Vec3){ jm[0][0] * jit.x + jm[0][1] * jit.y + jm[0][2] * jit.z + jm[0][3],
                             jm[1][0] * jit.x + jm[1][1] * jit.y + jm[1][2] * jit.z + jm[1][3],
                             jm[2][0] * jit.x + jm[2][1] * jit.y + jm[2][2] * jit.z + jm[2][3] }
                   : pup ? (Vec3){ 0, 0, 0 } : e->posture.pos;
    f32 facing = pup ? owner_facing(m, a->entity) : (f32)e->posture.facing;
    f32 floor_angle = 0.0F;   // atan2f(-floor.nx, floor.ny) on the ground: flat floors give 0
    switch (gfx) {
    case 0x402: case 0x403: case 0x409: case 0x412: case 0x413: case 0x414: case 0x422: case 0x487:
    case 0x4D1: case 0x4E5: case 0x4E6: case 0x4FE: case 0x500: case 0x501: case 0x502:
        a->have_pos = false;   // on the joint
        break;
    case 0x415: case 0x41E: case 0x428: case 0x429: case 0x42A: {
        a->have_pos = false;
        MvFighter *f = kind >= 0 ? fighter_data(m, kind) : NULL;
        DataAddr x0 = f ? R32(&f->arena, f->ftdata) : 0;
        a->f[a->nf++] = x0 ? RF(&f->arena, x0 + 0x168) : 1.0F;
        break;
    }
    case 0x495: a->have_pos = false, a->f[a->nf++] = facing; break;
    case 0x438: case 0x439: gfx = 0x438, a->have_pos = false, a->f[a->nf++] = 1.0F; break;
    case 0x423: case 0x424: case 0x4C1: case 0x4C2: case 0x4C4: case 0x4C5:
        a->have_pos = false, a->f[a->nf++] = floor_angle;
        break;
    case 0x3ED: case 0x3EF: case 0x3F0: case 0x3F1: case 0x3F2: case 0x3F5: case 0x3FE: case 0x400: case 0x401:
    case 0x4D9:
        a->pos = wp, a->have_pos = true, a->f[a->nf++] = facing;
        break;
    case 0x3F7: case 0x3F8: case 0x3F9: case 0x3FD: case 0x3FF:
        a->pos = wp, a->have_pos = true, a->f[a->nf++] = facing, a->f[a->nf++] = floor_angle;
        break;
    case 0x404: case 0x406: a->pos = wp, a->have_pos = true, a->f[a->nf++] = floor_angle; break;
    case 0x446: case 0x448: case 0x4E1:   // ref: ftCo_8009F834: the joint and the unjittered offset (world axes)
        a->pos = off, a->have_pos = true;
        break;
    case 0x3E8: {
        a->pos = wp, a->have_pos = true;
        a->f[a->nf++] = 1.0F;   // &data->fall_common.x564: the common data's spark scale (a damage slot)
        const u8 *cd = w ? melee_common(w) : NULL;
        if (cd) a->f[a->nf - 1] = be_f32(cd + 0x564);
        break;
    }
    default:
        a->pos = wp, a->have_pos = true;
        break;
    }
    play_gfx(m, gfx, a);
}

// --- camera quakes (melee_quake.h) -----------------------------------------------------------------------

// ref: cm/camera.c:Camera_RequestQuake (grLib_801C9CEC makes the animation object). `kind` is a CmQuakeKind.
static void quake_new(MeleeVfx *m, const World *w, s32 kind, u32 group, bool script, bool item)
{
    if (kind < MELEE_QUAKE_SMALL || kind > MELEE_QUAKE_LARGE || !w || !world_assets(w)) return;
    if (!m->qloaded) {
        // the stage file's quake_model_set (every stage's is the same data)
        DataAddr set = world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_QUAKE];
        m->qloaded = 2;
        for (s32 k = 0; set && k < 3; k++)
            if (melee_quake_track(world_data(w, SM_GAME_MELEE), set, MELEE_QUAKE_SMALL + k, &m->qtrack[k])) m->qloaded = 1;
    }
    if (m->qloaded != 1 || !m->qtrack[kind - MELEE_QUAKE_SMALL].n) return;
    MvQuake *q = NULL;
    for (u32 i = 0; i < MV_MAX_QUAKE; i++)
        if (!m->quake[i].alive) {
            q = &m->quake[i];
            break;
        }
    if (!q) {   // none free: the oldest goes
        q = &m->quake[0];
        for (u32 i = 1; i < MV_MAX_QUAKE; i++)
            if (m->quake[i].group < q->group) q = &m->quake[i];
    }
    *q = (MvQuake){ 1, (u8)kind, script, item ? 0 : 1, 0, group };
}

static void quake_step(MeleeVfx *m)
{
    for (u32 i = 0; i < MV_MAX_QUAKE; i++) {
        MvQuake *q = &m->quake[i];
        if (!q->alive) continue;
        if (++q->steps > m->qtrack[q->kind - MELEE_QUAKE_SMALL].n + q->skip) q->alive = 0;
    }
}

// The offset Camera_SetQuakeOffset was last given: the newest quake's frame (a later gobj's proc runs later).
static bool v_camera_quake(void *self, const World *w, f32 out[2])
{
    (void)w;
    MeleeVfx *m = self;
    const MvQuake *best = NULL;
    for (u32 i = 0; i < MV_MAX_QUAKE; i++) {
        const MvQuake *q = &m->quake[i];
        if (!q->alive || q->steps < 1u + q->skip) continue;
        // The quake's gobj is made with its kind as its proc priority (grLib_801C9CEC: GObj_Create(class, 18, kind)), so the
        // largest kind's proc runs last and its Camera_SetQuakeOffset is the one the camera applies; of one kind, the newest
        // (a gobj made later runs later), and within one tick a script's (queued by efAsync) after the code's own
        u32 rank = q->script ? 1u : 0u, brank = best ? (best->script ? 1u : 0u) : 0;
        if (!best || q->kind > best->kind ||
            (q->kind == best->kind && (q->steps < best->steps || (q->steps == best->steps && (rank > brank || (rank == brank && q->group > best->group))))))
            best = q;
    }
    out[0] = out[1] = 0.0F;
    if (!best) return false;
    const MeleeQuakeTrack *t = &m->qtrack[best->kind - MELEE_QUAKE_SMALL];
    // A fighter's request shows the animation's first frame (zero) on the tick after it, an item's on its own tick (traced:
    // specials_yoshi_lw, specials_ness_n_full; claim melee.camera.quake-timing)
    u32 f = (u32)best->steps - 1 - best->skip;
    if (f >= t->n) return false;
    out[0] = t->x[f], out[1] = t->y[f];
    return true;
}

// --- the adapter ---------------------------------------------------------------------------------------

static bool v_want(void *self, const SimEvent *ev)
{
    (void)self;
    switch (ev->kind) {
    case MELEE_CMD_GFX: case MELEE_CMD_AFTERIMAGE: case MELEE_CMD_FOOTSTEP: case MELEE_CMD_LANDING:
    case MELEE_EV_GFX: case MELEE_EV_HIT_SPARK: case MELEE_EV_MOTION: case MELEE_EV_GFX_KILL: case MELEE_EV_GFX_PAUSE:
    case MELEE_CMD_COLANIM: case MELEE_CMD_COLANIM_RESET: case MELEE_EV_COLANIM: case MELEE_EV_QUAKE:
        return true;
    default: return false;
    }
}

// The same effect again: the kind and its identity (the id, the element) match; positions may move.
static bool v_same(void *self, const SimEvent *a, const SimEvent *b)
{
    (void)self;
    if (a->kind != b->kind || a->game != b->game) return false;
    switch (a->kind) {
    case MELEE_EV_GFX: return (a->args[0] & 0xFFFFFF) == (b->args[0] & 0xFFFFFF);
    case MELEE_EV_HIT_SPARK: return a->args[0] == b->args[0];
    case MELEE_CMD_GFX: return a->nargs >= 2 && b->nargs >= 2 && a->args[1] >> 16 == b->args[1] >> 16;
    default: return a->nargs == b->nargs && !memcmp(a->args, b->args, sizeof(u32) * a->nargs);
    }
}

static f32 fa(u32 u)
{
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

static MvTrail *trail_of(MeleeVfx *m, s32 ent, bool make)
{
    for (u32 i = 0; i < MV_MAX_TRAIL; i++)
        if (m->trail[i].count >= 0 && m->trail[i].entity == ent) return &m->trail[i];
    if (!make) return NULL;
    for (u32 i = 0; i < MV_MAX_TRAIL; i++)
        if (m->trail[i].count < 0) {
            memset(&m->trail[i], 0, sizeof m->trail[i]);
            m->trail[i].entity = (s16)ent;
            m->trail[i].count = -1;
            return &m->trail[i];
        }
    return NULL;
}

// Command 0x31: x2100 = its signed 25-bit value (-1 off, 0 on), the sword's attributes (SwordAttrs:
// MarsAttributes.x78, ftLk_DatAttrs.x64).
static void afterimage(MeleeVfx *m, const World *w, const Entity *e, s32 ent, u32 w0)
{
    s32 v = ((s32)(w0 << 7)) >> 7;
    MvTrail *t = trail_of(m, ent, v >= 0);
    if (!t) return;
    const bool pup = !e && is_puppet(m, ent);
    if (v < 0 || (!pup && e->kind != SM_KIND_FIGHTER)) {
        t->count = -1;
        return;
    }
    const MeleeChar *c = pup ? NULL : melee_char(w, e);
    const s32 kind = pup ? m->pup.kind : c->base.kind;
    u32 off;
    switch (kind) {
    case 18: case 26: off = 0x78; break;   // Marth, Roy: MarsAttributes.x78
    case 6: case 20: off = 0x64; break;    // Link, Young Link: ftLk_DatAttrs.x64
    default: t->count = -1; return;
    }
    // the fighter's ext attributes (ftData.x4): the match's loaded copy, or the puppet's own read of its file
    MvFighter *pf = pup ? fighter_data(m, kind) : NULL;
    const DataArena *a = pup ? (pf ? &pf->arena : NULL) : world_data(w, SM_GAME_MELEE);
    DataAddr ext = pup ? (pf ? R32(&pf->arena, pf->ftdata + 0x4) : 0) : c->ext_attr;
    if (!a || !ext || !in_arena(a, ext + off, 0x20)) {
        t->count = -1;
        return;
    }
    memcpy(t->params, data_ptr(a, ext + off), 0x20);
    t->joint = be_s32(t->params + 0x14);
    t->inner = be_f32(t->params + 0x18);
    t->outer = be_f32(t->params + 0x1C);
    t->count = (s8)(v > 3 ? 3 : v);
    t->entity = (s16)ent;
}

// ftCo_800C2FD8: one sample a frame, while the fighter isn't in hitlag.
static void trail_sample(MeleeVfx *m, MvTrail *t)
{
    const Entity *e = fighter_at(m->w, t->entity);
    const bool pup = is_puppet(m, t->entity);
    if (!pup && (!e || e->kind != SM_KIND_FIGHTER)) {
        t->count = -1;
        return;
    }
    // Fighter_procCollResolve samples unless the hitlag was already latched (x2219_b6) a frame ago:
    // the frame that enters hitlag still takes its sample
    bool lag = !pup && e->fighter.hitlag > 0, was = t->in_lag;
    t->in_lag = lag;
    if (lag && was) return;
    f32 jm[3][4];
    if (!ent_joint(m, t->entity, t->joint, jm)) return;
    t->pos[t->ring] = (Vec3){ jm[0][3], jm[1][3], jm[2][3] };
    t->axis[t->ring] = (Vec3){ jm[0][0], jm[1][0], jm[2][0] };
    t->ring = t->ring == 2 ? 0 : t->ring + 1;
    if (t->count < 3) t->count++;
}

static void v_spawn(void *self, FxInst *fi, const World *w, u32 age)
{
    MeleeVfx *m = self;
    m->w = w;
    const SimEvent *ev = &fi->ev;
    const Entity *e = w && ev->entity >= 0 && ev->entity < w->nentities ? &w->entities[ev->entity] : NULL;
    SpawnArgs a;
    memset(&a, 0, sizeof a);
    a.entity = e ? ev->entity : -1;
    a.joint = a.joint2 = -1;
    a.group = ++m->next_group ? m->next_group : ++m->next_group;
    fi->user = a.group;
    m->st.spawned++;
    switch (ev->kind) {
    case MELEE_CMD_GFX:
        if (e && ev->nargs >= 5) script_gfx(m, w, e, ev->args, ev->nargs, &a);
        break;
    case MELEE_CMD_AFTERIMAGE:
        if (e && ev->nargs >= 1) afterimage(m, w, e, ev->entity, ev->args[0]);
        break;
    case MELEE_CMD_FOOTSTEP:
    case MELEE_CMD_LANDING: {
        // args: the command's first word, then material | grounded << 8 (melee_game.c)
        if (!e || ev->nargs < 2 || e->kind != SM_KIND_FIGHTER) break;
        u32 mat = ev->args[1] & 0xFF;
        bool ground = (ev->args[1] >> 8) & 1;
        s32 gfx = -1, joint;
        if (ev->kind == MELEE_CMD_FOOTSTEP) {
            if (!ground || mat >= 20 || !m->have_mat) break;
            gfx = m->mat_step_gfx[mat];
            bool alt = (ev->args[0] >> 25) & 1;   // footstep_fx_0.use_alt_bone
            joint = ft_x8_byte(m, melee_char(w, e)->base.kind, alt ? 0x14 : 0x13);
        } else {
            if (ground && mat < 20 && m->have_mat) gfx = m->mat_land_gfx[mat];
            if (gfx == -1) gfx = (s32)(ev->args[0] & 0xFFFF);
            joint = 0;   // FtPart_TopN
        }
        if (gfx <= 0) break;
        u32 w5[5] = { (u32)joint << 18, (u32)gfx << 16, 0, 0, 0 };
        script_gfx(m, w, e, w5, 5, &a);
        break;
    }
    case MELEE_EV_GFX: {
        u32 gfx = ev->args[0] & 0xFFFF, kind = (ev->args[0] >> 16) & 0xFF, flags = ev->args[0] >> 24;
        if (flags & MEF_FREE) a.entity = -1;
        // An effect on an owner that is gone by the frame on display (an item made and ended in one tick: Pikachu's Thunder
        // Jolt hitting a fighter it spawned against) went with it in the game (efLib_DestroyAll on the item's end); spawned
        // here it was free, at its offset from the stage's origin, and nothing ever killed it
        if (!(flags & MEF_FREE) && kind != MEK_WORLD && ev->entity >= 0 && (!e || e->kind == SM_KIND_NONE)) break;
        a.joint = (s32)(ev->args[1] & 0xFFFF) == 0xFFFF ? -1 : (s32)(ev->args[1] & 0xFFFF);
        a.joint2 = (s32)(ev->args[1] >> 16) == 0xFFFF ? -1 : (s32)(ev->args[1] >> 16);
        Vec3 v = { fa(ev->args[2]), fa(ev->args[3]), fa(ev->args[4]) };
        a.destroy_on_change = (flags & MEF_DESTROY_ON_CHANGE) != 0;
        a.colour = ev->args[7];
        switch (kind) {
        case MEK_WORLD: a.pos = v, a.have_pos = true; break;
        case MEK_POS: case MEK_POS_PARAM: case MEK_POS_OFFSET: case MEK_POS_OFFSET_PARAM: case MEK_POS_OFFSET_PARAM2: {
            f32 jm[3][4];
            if (e && entity_joint(w, ev->entity, a.joint, jm))
                a.pos = (Vec3){ jm[0][0] * v.x + jm[0][1] * v.y + jm[0][2] * v.z + jm[0][3],
                                jm[1][0] * v.x + jm[1][1] * v.y + jm[1][2] * v.z + jm[1][3],
                                jm[2][0] * v.x + jm[2][1] * v.y + jm[2][2] * v.z + jm[2][3] };
            a.have_pos = true;
            break;
        }
        default: a.have_pos = false; break;
        }
        if (flags & MEF_ANGLE_OF) {
            a.f[a.nf++] = atan2f(-fa(ev->args[5]), fa(ev->args[6]));
        } else {
            a.f[a.nf++] = fa(ev->args[5]);
            a.f[a.nf++] = fa(ev->args[6]);
        }
        play_gfx(m, gfx, &a);
        break;
    }
    case MELEE_EV_HIT_SPARK: {
        // ftColl_8007A06C's spawnHitEffect, ftColl_80078538
        m->st.sparks++;
        u32 el = ev->args[0], sev = ev->args[1] & 0xFF, variant = (ev->args[1] >> 8) & 0xFF;
        bool strong = (ev->args[1] >> 16) & 1;
        a.entity = -1;   // gobj NULL: free
        a.pos = (Vec3){ fa(ev->args[2]), fa(ev->args[3]), fa(ev->args[4]) };
        a.have_pos = true;
        f32 dmg = fa(ev->args[5]), facing = fa(ev->args[6]);
        s32 id = el < SM_ARRAY_COUNT(kHitEffect) ? kHitEffect[el] : -1;
        if (id <= 0) break;
        if (id == 0x3E8) {
            a.f[a.nf++] = dmg;
            play_gfx(m, strong ? 0x3F3 : 0x3E8, &a);
            if (sev >= 1 && variant == 0 && ev->args[7] > 0 && (u32)(rndf(m) * (f32)ev->args[7]) == 0) {
                SpawnArgs b = a;
                b.nf = 0;
                b.f[b.nf++] = facing;
                play_gfx(m, 0x3EF, &b);
            }
        } else {
            if (id == 0x3ED) a.f[a.nf++] = facing;
            play_gfx(m, (u32)id, &a);
        }
        break;
    }
    case MELEE_CMD_COLANIM:   // ref: ftaction.c:ftAction_80072A5C (unk13: id 8 bits, frames 18 bits)
        if (mv_env(0)) fprintf(stderr, "mvfx: script colanim ent %d args %08x\n", (int)ev->entity, ev->nargs ? ev->args[0] : 0);
        if (e && e->kind == SM_KIND_FIGHTER && ev->nargs >= 1 && ev->entity < SM_MAX_ENTITIES)
            melee_ca_apply(&m->caf[ev->entity], &m->ca, (s32)((ev->args[0] >> 18) & 0xFF), (s32)(ev->args[0] & 0x3FFFF), a.group);
        break;
    case MELEE_CMD_COLANIM_RESET:   // ref: ftaction.c:ftAction_80072ABC
        if (e && e->kind == SM_KIND_FIGHTER && ev->nargs >= 1 && ev->entity < SM_MAX_ENTITIES)
            melee_ca_reset(&m->caf[ev->entity], &m->ca, (s32)((ev->args[0] >> 18) & 0xFF));
        break;
    case MELEE_EV_COLANIM:
        if (mv_env(0)) fprintf(stderr, "mvfx: colanim ent %d id %u frames %u reset %u\n", (int)ev->entity, ev->args[0], ev->args[1], ev->args[2]);
        if (!e || e->kind != SM_KIND_FIGHTER || ev->nargs < 3 || ev->entity >= SM_MAX_ENTITIES) break;
        if (ev->args[2]) melee_ca_reset(&m->caf[ev->entity], &m->ca, (s32)ev->args[0]);
        else if (melee_ca_apply(&m->caf[ev->entity], &m->ca, (s32)ev->args[0], (s32)ev->args[1], a.group) && ev->nargs >= 4 && ev->args[3])
            melee_ca_hold(&m->caf[ev->entity], &m->ca, (s32)ev->args[0], ev->args[3]);   // (args[3]: ticks it waits)
        break;
    case MELEE_EV_MOTION: {
        u32 mflags = ev->args[0];
        // Fighter_ChangeMotionState: without Ft_MF_SkipColAnim the state-bound colour animation ends (ftCo_800C0134)
        if (!(mflags & (1u << 12)) && ev->entity >= 0 && ev->entity < SM_MAX_ENTITIES) {
            melee_ca_motion(&m->caf[ev->entity]);
            if (m->ca.table) seak_flash(m, w, ev->entity);
        }
        if (!(mflags & (1u << 1)) && ev->entity >= 0)   // Ft_MF_KeepGfx: else ftCommon_8007DB24's efLib_DestroyAll of the flagged
            mpt_ent_destroy(&m->ps, ev->entity, true);
        if (!(mflags & (1u << 1)))
            for (u32 i = 0; i < MV_MAX_INST; i++) {
                MvInst *in = &m->inst[i];
                if (in->alive && in->entity == ev->entity && in->destroy_on_change) {
                    mpt_owner_stop(&m->ps, in->group);
                    inst_kill(m, in);
                }
            }
        if (!(mflags & MELEE_MF_KEEP_SWORD_TRAIL)) {
            MvTrail *t = trail_of(m, ev->entity, false);
            if (t) t->count = -1;
        }
        break;
    }
    case MELEE_EV_GFX_KILL:
        if (ev->entity >= 0) mpt_ent_destroy(&m->ps, ev->entity, false);   // efLib_DestroyAll: the jobjs' generators too
        for (u32 i = 0; i < MV_MAX_INST; i++) {
            MvInst *in = &m->inst[i];
            if (in->alive && in->entity == ev->entity) {
                mpt_owner_stop(&m->ps, in->group);
                inst_kill(m, in);
            }
        }
        break;
    case MELEE_EV_GFX_PAUSE:
        for (u32 i = 0; i < MV_MAX_INST; i++)
            if (m->inst[i].alive && m->inst[i].entity == ev->entity) m->inst[i].paused = ev->args[0] ? 1 : 0;
        break;
    case MELEE_EV_QUAKE:   // the code's own Camera_RequestQuake calls (melee_effect.h)
        if (ev->nargs >= 1) quake_new(m, w, (s32)ev->args[0], a.group, false, e && e->kind == SM_KIND_ARTICLE);
        break;
    default: break;
    }
    // The hit pipeline's sparks (the hit, the tink, clanks and shield hits: ftcoll.c spawns them in
    // the collision procs) show one update further on in the emulator's frames than a spawn at the
    // event's tick gives (hits_jab, specials_falcon_s: the spark of the frame of the hit is our next
    // frame's); they are stepped once more at spawn. (Why the game is a frame ahead is not traced yet.)
    if (ev->kind == MELEE_EV_HIT_SPARK || (ev->kind == MELEE_EV_GFX && ((ev->args[0] >> 24) & MEF_FREE))) age++;
    // a late effect (a resimulated past tick): the frames it missed
    for (u32 k = 0; k < age; k++) {
        mpt_step_owner(&m->ps, a.group);
        for (u32 i = 0; i < MV_MAX_INST; i++)
            if (m->inst[i].alive && m->inst[i].group == a.group) inst_step(m, &m->inst[i]);
        for (u32 i = 0; i < MV_MAX_QUAKE; i++)
            if (m->quake[i].alive && m->quake[i].group == a.group && ++m->quake[i].steps > m->qtrack[m->quake[i].kind - MELEE_QUAKE_SMALL].n + m->quake[i].skip)
                m->quake[i].alive = 0;
    }
}

static void v_cancel(void *self, FxInst *fi)
{
    MeleeVfx *m = self;
    if (!fi->user) return;
    m->st.cancelled++;
    if (fi->ev.kind == MELEE_EV_HIT_SPARK) m->st.sparks_cancelled++;
    mpt_owner_fade(&m->ps, fi->user, 4);
    for (u32 i = 0; i < MV_MAX_INST; i++)
        if (m->inst[i].alive && m->inst[i].group == fi->user) m->inst[i].fading = 1;
    // a mispredicted colour animation: its slot ends (if it still runs it)
    if ((fi->ev.kind == MELEE_CMD_COLANIM || fi->ev.kind == MELEE_EV_COLANIM) && fi->ev.entity >= 0 && fi->ev.entity < SM_MAX_ENTITIES) {
        MeleeCaFighter *f = &m->caf[fi->ev.entity];
        for (u32 s = 0; s < 2; s++)
            if (f->s[s].id && f->s[s].group == fi->user) melee_ca_end_slot(f, &m->ca, s);
    }
    // a mispredicted quake stops
    for (u32 i = 0; i < MV_MAX_QUAKE; i++)
        if (m->quake[i].alive && m->quake[i].group == fi->user) m->quake[i].alive = 0;
    // a mispredicted afterimage command: its trail stops
    if (fi->ev.kind == MELEE_CMD_AFTERIMAGE) {
        MvTrail *t = trail_of(m, fi->ev.entity, false);
        if (t && (((s32)(fi->ev.args[0] << 7)) >> 7) >= 0) t->count = -1;
    }
}

// --- colour animations (melee_colanim.h) -----------------------------------------------------------------

// A fighter command a colour script runs (ft_800BFF34): its GFX command plays as the script command would
// (ftAction_80071028); its sound and vibration aren't played.
typedef struct CaCtx { MeleeVfx *m; const World *w; s32 ent; } CaCtx;
static void ca_cmd(void *user, u32 op, const u32 *wd, u32 n)
{
    CaCtx *c = user;
    if (mv_env(0)) fprintf(stderr, "mvfx: ca cmd op %u n %u w0 %08x w1 %08x\n", op, n, n > 0 ? wd[0] : 0, n > 1 ? wd[1] : 0);
    if (op != 21 || n < 5) return;
    const Entity *e = fighter_at(c->w, c->ent);
    if (!e || e->kind != SM_KIND_FIGHTER) return;
    SpawnArgs a;
    memset(&a, 0, sizeof a);
    a.entity = c->ent;
    a.joint = a.joint2 = -1;
    a.group = ++c->m->next_group ? c->m->next_group : ++c->m->next_group;
    script_gfx(c->m, c->w, e, wd, 5, &a);
}

// What the World on display shows of each Melee fighter starts and ends the game's own colour animations, once a
// tick (read, never written):
//   - its hit status (ftColl_8007B62C: x1988 0 normal -> 1, 1 invincible -> 3, 2 intangible -> 2), from a script's
//     command or a motion change's reset;
//   - its timed intangibility and invincibility (ftColl_8007B760 / 8007B7A4 / 8007B6A0: 9 when set; at their end
//     fighter.c:Fighter_procAnim resets 9, which the persistent slot then re-applies while any still runs);
//   - the revival (ft_0D4D.c:ftCo_800D4FF4: 10 on the platform; Fighter_Spawn's reset of both slots before it).
static void ca_derive(MeleeVfx *m, const World *w, s32 i)
{
    const Entity *e = &w->entities[i];
    struct MvSeen *sn = &m->seen[i];
    MeleeCaFighter *f = &m->caf[i];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_MELEE) {
        if (sn->valid) memset(sn, 0, sizeof *sn), memset(f, 0, sizeof *f);
        return;
    }
    if (sn->valid && (sn->chr != (s16)e->fighter.chr || sn->port != (u8)e->fighter.port)) memset(sn, 0, sizeof *sn), memset(f, 0, sizeof *f);
    if (sn->valid && sn->tick == (u64)w->tick) return;   // (a display catch-up's repeated step: read once)
    if (!sn->valid) sn->body = SM_HURT_NORMAL, sn->msid = -1;
    const HitBody *b = &e->hit.body;
    u8 x2221 = melee_cext(e)->h.x2221_b0;
    f->timed = b->intangible > 0 || b->invincible > 0 || x2221;
    if (e->sm.id == MS_REBIRTH && sn->msid != MS_REBIRTH) {
        memset(f->s, 0, sizeof f->s);   // Fighter_UnkInitReset: ftCo_800BFFAC, ftCo_800C0074
        melee_ca_apply(f, &m->ca, 10, 0, 0);
        sn->plat_frame = 0;             // ftCommon_8007E690: the platform's animation from its start
    } else if (sn->valid && (e->sm.id == MS_REBIRTH || e->sm.id == MS_REBIRTHWAIT)) {
        sn->plat_frame += (u32)((u64)w->tick - sn->tick);
    }
    if (b->state != sn->body && b->state >= SM_HURT_NORMAL && b->state <= SM_HURT_INTANGIBLE) {
        static const s32 kStatus[3] = { 1, 3, 2 };
        melee_ca_apply(f, &m->ca, kStatus[b->state - SM_HURT_NORMAL], 0, 0);
    }
    if (b->intangible > sn->ti || b->invincible > sn->tv || (x2221 && !sn->x2221)) melee_ca_apply(f, &m->ca, 9, 0, 0);
    bool ended = (sn->ti > 0 && b->intangible == 0 && !x2221) || (sn->tv > 0 && b->invincible == 0) || (sn->x2221 && !x2221 && b->intangible == 0);
    if (ended && f->s[0].id == 9) melee_ca_reset(f, &m->ca, 9);
    sn->valid = 1;
    sn->body = b->state;
    sn->x2221 = x2221;
    sn->ti = b->intangible, sn->tv = b->invincible;
    sn->msid = e->sm.id;
    sn->chr = (s16)e->fighter.chr, sn->port = (u8)e->fighter.port;
    sn->tick = (u64)w->tick;
}

// ftSk_Init_UnkMotionStates4, which ftCo_800C0134 (the state-bound slot's reset) calls: Sheik holding six needles
// flashes (colour animation 86)
static void seak_flash(MeleeVfx *m, const World *w, s32 i)
{
    const Entity *e = &w->entities[i];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_MELEE) return;
    s32 k = melee_char(w, e)->base.kind;
    if (k == MELEE_FT_SEAK && melee_seak_needles(e) == 6) melee_ca_apply(&m->caf[i], &m->ca, 86, 0, 0);
    if (k == MELEE_FT_SAMUS && melee_ss_full(w, e)) melee_ca_apply(&m->caf[i], &m->ca, 53, 0, 0);   // ftSs_Init_UnkMotionStates4
    if (k == MELEE_FT_DONKEY && melee_dk_full(w, e)) melee_ca_apply(&m->caf[i], &m->ca, 57, 0, 0);   // ftDk_Init_UnkMotionStates4
}

static void ca_step(MeleeVfx *m, const World *w)
{
    if (!m->ca.table || !w) return;
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        ca_derive(m, w, i);
        if (!m->seen[i].valid) continue;
        CaCtx c = { m, w, i };
        bool running = m->caf[i].s[1].id != 0;
        melee_ca_step(&m->caf[i], &m->ca, ca_cmd, &c);
        if (running && m->caf[i].s[1].id == 0) seak_flash(m, w, i);   // its script ended: the slot was reset
    }
}

static bool v_overlay(void *self, const World *w, s32 ent, VfxOverlay *out)
{
    MeleeVfx *m = self;
    if (!w || ent < 0 || ent >= w->nentities || ent >= SM_MAX_ENTITIES || !m->seen[ent].valid) return false;
    const Entity *e = &w->entities[ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_MELEE) return false;
    MeleeCaLook l;
    bool on = melee_ca_look(&m->caf[ent], &l);
    if (mv_env(0))
        fprintf(stderr, "mvfx: overlay ent %d tick %u slots %d/%d look %d col %.2f %.2f %.2f %.2f light %d body %u/%u %d %d\n", ent,
                (unsigned)w->tick, m->caf[ent].s[0].id, m->caf[ent].s[1].id, l.id, (double)l.col[0], (double)l.col[1], (double)l.col[2],
                (double)l.col[3], l.light_on, e->hit.body.state, e->hit.body.timed, e->hit.body.intangible, e->hit.body.invincible);
    if (!on) return false;
    memcpy(out->col, l.col, sizeof out->col);
    if (l.light_on) {
        for (int k = 0; k < 3; k++) {
            if (l.light_alpha) out->add[k] = l.light[k];
            else out->mul[k] = l.light[k];
        }
        out->dir = melee_ca_light_dir(&l, (f32)e->posture.facing);
    }
    return true;
}

// The item's animation joint's particle keys (fobj type 0x28), by frame (the fireball's trail), read from the state's
// animation: the keys are few and the walk is cheap.
static void item_keys_read(const DataArena *a, DataAddr aj, MvDesc *d)
{
    u32 idx = 0;
    for (int g = 0; aj && g < 64; g++, idx++) {   // the joints along the first-child chain and siblings (items are small)
        DataAddr aobj = R32(a, aj + 8);
        for (DataAddr fo = aobj ? R32(a, aobj + 8) : 0, k = 0; fo && k < 64; fo = R32(a, fo), k++)
            if (in_arena(a, fo, 0x14) && data_ptr(a, fo)[0xC] == 0x28) fobj_keys(d, a, fo, (u16)idx);
        DataAddr child = R32(a, aj);
        aj = child ? child : R32(a, aj + 4);
    }
}

static void item_particles(MeleeVfx *m, const World *w)
{
    if (!w) return;
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    m->ps.nhide_owner = 0;
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        struct MvItemKeys *k = &m->ikeys[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_MELEE) {
            if (k->valid) mpt_ent_destroy(&m->ps, i, false);   // the item is gone: Item_Destroy's efLib_DestroyAll(gobj)
            k->valid = 0;
            continue;
        }
        const MeleeItem *it = melee_citem(e);
        // a held item its holder hides (ftLib_IsItemVisible) takes its particles with it: the bomb's fuse in the bow
        if ((it->flags & MIT_HELD) && it->holder >= 0 && it->holder < w->nentities &&
            !melee_item_shown_by_holder(w, &w->entities[it->holder], e) && m->ps.nhide_owner < SM_ARRAY_COUNT(m->ps.hide_owner))
            m->ps.hide_owner[m->ps.nhide_owner++] = 0x40000000u | (u32)i;
        const MeleeArticle *ar = melee_item_article(w, e);
        if (!ar || it->msid < 0 || it->msid >= MELEE_ITEM_STATES || !ar->has_anim[it->msid]) continue;
        if (!k->valid || k->id != e->art.id || k->state != it->msid) {
            if (mv_env(0)) {
                DataAddr md = R32(a, ar->article + 0x10), jt = md ? R32(a, md) : 0;
                for (int n = 0; jt && n < 32; n++) {
                    fprintf(stderr, "mvfx: item %d model joint %d flags %#x\n", i, n, R32(a, jt + 4));
                    DataAddr c = R32(a, jt + 8);
                    jt = c ? c : R32(a, jt + 0xC);
                }
            }
            *k = (struct MvItemKeys){ 1, e->art.id, it->msid, 0, 0.0F };
        } else if (it->anim_frame < k->last) {
            k->next = 0;   // the animation looped: its keys play again
        }
        k->last = it->anim_frame;
        DataAddr states = R32(a, ar->article + 0xC);
        MvDesc d = { 0 };
        item_keys_read(a, states ? R32(a, states + (u32)it->msid * 16u) : 0, &d);
        if (mv_env(0) && it->anim_frame < 1.5F) fprintf(stderr, "mvfx: item %d id %d state %d frame %.1f ndp %u\n", i, (int)e->art.id, it->msid, (double)it->anim_frame, d.ndp);
        for (u32 x = 1; x < d.ndp; x++)
            for (u32 y = x; y > 0 && d.dp[y - 1].frame > d.dp[y].frame; y--) {
                MvDp t = d.dp[y];
                d.dp[y] = d.dp[y - 1];
                d.dp[y - 1] = t;
            }
        while (k->next < d.ndp && d.dp[k->next].frame <= it->anim_frame) {
            const MvDp *key = &d.dp[k->next++];
            if (!bank_load(m, key->bank)) continue;
            MptAnchor an = { MV_ANCHOR_FIGHTER, 0, 0, (u32)i };
            MptGen *g = mpt_gen_attach(&m->ps, 0, key->bank, key->id, an);   // efLib_Cb_DPtcl: attached for good
            if (g) g->owner = 0x40000000u | (u32)i, g->ent1 = (s16)(i + 1), m->st.generators++;
            if (mv_env(0)) fprintf(stderr, "mvfx: item %d key frame %.1f bank %u id %#x\n", i, key->frame, key->bank, key->id);
        }
        free(d.dp);
    }
}

static void v_step(void *self, const World *w)
{
    MeleeVfx *m = self;
    m->w = w;
    // a generator on a joint of an entity that is gone ends with it (the owner's efLib_DestroyAll at its removal)
    {
        bool gone[SM_MAX_ENTITIES] = { false };
        bool any = false;
        for (u16 gi = m->ps.ghead; gi != MPT_NONE; gi = m->ps.g[gi].next) {
            s32 ent = m->ps.g[gi].ent1 - 1;
            if (ent >= 0 && ent < SM_MAX_ENTITIES && !owner_live(m, ent)) gone[ent] = any = true;
        }
        for (s32 i = 0; any && i < SM_MAX_ENTITIES; i++)
            if (gone[i]) mpt_ent_destroy(&m->ps, i, false);
    }
    item_particles(m, w);
    ca_step(m, w);
    mpt_step(&m->ps);
    quake_step(m);
    for (u32 i = 0; i < MV_MAX_INST; i++)
        if (m->inst[i].alive) inst_step(m, &m->inst[i]);
    for (u32 i = 0; i < MV_MAX_TRAIL; i++)
        if (m->trail[i].count >= 0) trail_sample(m, &m->trail[i]);
}

// HSD's billboards on a joint's world matrix (hsd_billboard).
static void billboard(const VfxView *v, u32 mode, RmMtx34 *m) { hsd_billboard(v->view, v->inv_view, mode, m); }

static void draw_inst(MeleeVfx *m, const VfxView *view, VfxDrawList *dl, MvInst *in)
{
    MvDesc *d = in->desc;
    if (mv_env(0)) fprintf(stderr, "mvfx: draw inst desc %p ok %d world %d frame %d nf %u nd %u np %u\n", (void *)d, d ? d->ok : -1, in->world_ok, in->frame, d ? d->nframes : 0, d ? d->nd : 0, d ? d->rm.np : 0);
    if (!d || !in->world_ok) return;
    RmModel *rm = &d->rm;
    s32 *part = d->part;
    void **gpu = &d->gpu;
    bool *up = &d->uploaded;
    if (in->variant >= 0 && (u32)in->variant < d->nvar) {
        MvVariant *vr = &d->var[in->variant];
        rm = &vr->rm, part = vr->part, gpu = &vr->gpu, up = &vr->uploaded;
    }
    if (!*up) {
        *up = true;
        if (m->gpu.model_create && rm->np) *gpu = m->gpu.model_create(m->gpu.user, rm);
    }
    if (!*gpu) return;
    u32 f = (u32)(in->frame < 0 ? 0 : in->frame);
    if (f >= d->nframes) f = d->loop && d->nframes ? f % d->nframes : d->nframes - 1;
    RmMtx34 world[64];
    memcpy(world, in->world, sizeof *world * d->nj);
    for (u32 j = 0; j < d->nj; j++) {
        u32 bb = d->h.tree.flags[j] & 0xE00u;
        if (bb && !mv_env(2)) billboard(view, bb, &world[j]);
    }
    static Mat43 pal[RM_MAX_BONES];
    u32 ns = d->h.skin.nslots;
    if (ns > RM_MAX_BONES) return;
    hsd_model_palette(&d->h, world, pal);
    u32 parts[256], np = 0;
    for (u32 k = 0; k < d->nd && np < 256; k++) {
        s32 p = part[f * d->nd + k];
        bool hid = d->hidden[f * d->nj + (u32)d->h.djoint[k]];
        if (in->hide_state == 3) hid = true;
        else if (in->hide_state) {
            for (s32 j = d->h.djoint[k]; j > 0; j = d->h.tree.parent[j])
                if (j == in->hide_root) {
                    hid = in->hide_state == 1;
                    break;
                }
        }
        if (p >= 0 && !hid) parts[np++] = (u32)p;
    }
    if (mv_env(0)) fprintf(stderr, "mvfx: inst parts %u of %u, scale %.2f %.2f %.2f rot %.2f %.2f %.2f pos %.1f %.1f %.1f var %d gpu %p\n", np, d->nd, in->s.x, in->s.y, in->s.z, in->r.x, in->r.y, in->r.z, world[0].m[0][3], world[0].m[1][3], world[0].m[2][3], in->variant, *gpu);
    if (mv_env(0))
        for (u32 j = 0; j < d->nj; j++)
            fprintf(stderr, "   world %u: [%.2f %.2f %.2f %.1f][%.2f %.2f %.2f %.1f][%.2f %.2f %.2f %.1f] hid %u\n", j, world[j].m[0][0], world[j].m[0][1], world[j].m[0][2], world[j].m[0][3], world[j].m[1][0], world[j].m[1][1], world[j].m[1][2], world[j].m[1][3], world[j].m[2][0], world[j].m[2][1], world[j].m[2][2], world[j].m[2][3], d->hidden[f * d->nj + j]);
    f32 tint[4] = { 1, 1, 1, in->alpha * in->kalpha };
    vfx_dl_model(dl, *gpu, parts, np, pal, ns, tint);
}

// ftCo_800C2600: the trail as a strip between the samples, 5 degree steps between their axes.
static void draw_trail(MeleeVfx *m, VfxDrawList *dl, MvTrail *t)
{
    (void)m;
    if (t->count <= 1) return;
    const u8 *p = t->params;
    f32 x0 = be_f32(p), x4 = be_f32(p + 4);
    u8 a_hi = p[8], a_lo = p[9];
    f32 inner = t->inner, outer = t->outer, diff = outer - inner;
    f32 bin = x0 * diff + inner, bout = x4 * diff + inner;
    f32 idiff = inner - bin, odiff = outer - bout;
    // newest first
    s32 idx[3];
    s32 cur = t->ring ? t->ring - 1 : 2;
    for (s32 k = 0; k < t->count; k++) {
        idx[k] = cur;
        cur = cur ? cur - 1 : 2;
    }
    f32 cum[3] = { 0, 0, 0 }, total = 0.0F;
    Vec3 prev = { 0, 0, 0 };
    for (s32 k = 0; k < t->count; k++) {
        Vec3 o = { t->axis[idx[k]].x * outer + t->pos[idx[k]].x, t->axis[idx[k]].y * outer + t->pos[idx[k]].y,
                   t->axis[idx[k]].z * outer + t->pos[idx[k]].z };
        if (k) {
            total += sqrtf((o.x - prev.x) * (o.x - prev.x) + (o.y - prev.y) * (o.y - prev.y) + (o.z - prev.z) * (o.z - prev.z));
            cum[k] = total;
        }
        prev = o;
    }
    if (total < 0.00001F) total = 1.0F;
    typedef struct { Vec3 in, out; u8 a; } Rung;
    Rung rung[128];
    u32 nr = 0;
    f32 fac = 1.0F;
    for (s32 k = 0; k < t->count && nr < 120; k++) {
        const Vec3 P = t->pos[idx[k]], A = t->axis[idx[k]];
        f32 os = fac * odiff + bout, is = fac * idiff + bin;
        s32 alpha = (s32)(fac * (f32)(a_hi - a_lo) + (f32)a_lo);
        rung[nr++] = (Rung){ { A.x * is + P.x, A.y * is + P.y, A.z * is + P.z }, { A.x * os + P.x, A.y * os + P.y, A.z * os + P.z },
                             (u8)(alpha < 0 ? 0 : alpha > 255 ? 255 : alpha) };
        if (k + 1 >= t->count) break;
        const Vec3 P2 = t->pos[idx[k + 1]], A2 = t->axis[idx[k + 1]];
        Vec3 cr = { A.y * A2.z - A.z * A2.y, A.z * A2.x - A.x * A2.z, A.x * A2.y - A.y * A2.x };
        f32 cl = sqrtf(cr.x * cr.x + cr.y * cr.y + cr.z * cr.z);
        fac = 1.0F - cum[k + 1] / total;
        if (cl < 1e-6F) continue;
        cr.x /= cl, cr.y /= cl, cr.z /= cl;
        f32 la = sqrtf(A.x * A.x + A.y * A.y + A.z * A.z), lb = sqrtf(A2.x * A2.x + A2.y * A2.y + A2.z * A2.z);
        f32 dot = (A.x * A2.x + A.y * A2.y + A.z * A2.z) / (la * lb > 0 ? la * lb : 1);
        f32 ang = acosf(dot < -1 ? -1 : dot > 1 ? 1 : dot);
        s32 nsub = (s32)(ang / 0.0872664600610733F);
        if (!nsub) continue;
        f32 frac = 1.0F / (f32)(nsub + 1), step = ang * frac;
        f32 is2 = frac * ((fac * idiff + bin) - is), os2 = frac * ((fac * odiff + bout) - os);
        s32 as = (s32)(frac * ((fac * (f32)(a_hi - a_lo) + (f32)a_lo) - (f32)alpha));
        Vec3 bp = P, sp = { frac * (P2.x - P.x), frac * (P2.y - P.y), frac * (P2.z - P.z) };
        f32 cang = 0.0F;
        for (s32 j = 0; j < nsub && nr < 126; j++) {
            cang += step;
            bp.x += sp.x, bp.y += sp.y, bp.z += sp.z;
            is += is2, os += os2, alpha += as;
            // A rotated about the unit axis cr by cang (lbVector_RotateAboutUnitAxis)
            f32 c = cosf(cang), s = sinf(cang), dd = cr.x * A.x + cr.y * A.y + cr.z * A.z;
            Vec3 x = { cr.y * A.z - cr.z * A.y, cr.z * A.x - cr.x * A.z, cr.x * A.y - cr.y * A.x };
            Vec3 R = { A.x * c + x.x * s + cr.x * dd * (1 - c), A.y * c + x.y * s + cr.y * dd * (1 - c), A.z * c + x.z * s + cr.z * dd * (1 - c) };
            rung[nr++] = (Rung){ { R.x * is + bp.x, R.y * is + bp.y, R.z * is + bp.z }, { R.x * os + bp.x, R.y * os + bp.y, R.z * os + bp.z },
                                 (u8)(alpha < 0 ? 0 : alpha > 255 ? 255 : alpha) };
        }
    }
    if (nr < 2) return;
    // GX: blend src alpha, alpha compare > 0, z test without writes, the vertex colour, no culling
    VfxState st = vfx_state_default();
    st.cmp0 = VFX_CMP_GREATER, st.ref0 = 0, st.cmp1 = VFX_CMP_GREATER, st.ref1 = 0;
    for (u32 k = 0; k + 1 < nr; k++) {
        f32 q[4][3] = { { rung[k].in.x, rung[k].in.y, rung[k].in.z }, { rung[k].out.x, rung[k].out.y, rung[k].out.z },
                        { rung[k + 1].out.x, rung[k + 1].out.y, rung[k + 1].out.z }, { rung[k + 1].in.x, rung[k + 1].in.y, rung[k + 1].in.z } };
        f32 uv[4][2] = { { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 } };
        u8 pc[4][4] = { { p[0xA], p[0xB], p[0xC], rung[k].a }, { p[0xE], p[0xF], p[0x10], rung[k].a },
                        { p[0xE], p[0xF], p[0x10], rung[k + 1].a }, { p[0xA], p[0xB], p[0xC], rung[k + 1].a } };
        u8 ec[4][4];
        memset(ec, 0, sizeof ec);
        vfx_dl_quad(dl, &st, q, uv, pc, ec);
    }
}

// The revival platform under each fighter coming back (ft_0D4D.c:ftCo_800D4FF4, fn_800D54A4): the accessory model
// at the fighter's position less its Fighter.x40 offset along its facing, scaled by the fighter's scale times
// ftCo_DatAttrs.respawn_platform_scale, its animation from the revival on; gone when the fighter leaves RebirthWait (a
// motion change without Ft_MF_KeepAccessory). The player's second fighter rides the first's (no platform of its own).
// Read off the World on display: the platform is a model, not a floor (melee_rebirth.c).
// The stand and the revival platform are the fighter's accessory (ftCommon_SetAccessory: x20A0_accessory), drawn in
// its pass with the players' lights, not an effect's: their model op takes Melee's fighter lights, where it stands.
static void accessory_op(VfxDrawList *dl, u32 nop)
{
    if (dl->nop <= nop) return;
    VfxOp *o = &dl->op[dl->nop - 1];
    o->mflags |= VFX_MODEL_NO_ZBIAS | VFX_MODEL_FIGHTER_LIGHT;
    o->game = SM_GAME_MELEE;
}

static void draw_platforms(MeleeVfx *m, const World *w, const VfxView *view, VfxDrawList *dl)
{
    if (!w) return;
    for (s32 i = 0; m->stand.ok && i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        Vec3 t, s;
        f32 ry;
        if (!melee_entry_stand(w, &w->entities[i], &t, &s, &ry)) continue;
        MvInst in;
        memset(&in, 0, sizeof in);
        in.alive = 1;
        in.desc = &m->stand;
        in.entity = -1;
        in.joint = -1;
        in.variant = -1;
        in.alpha = in.kalpha = 1.0F;
        in.s = s;
        in.r = (Vec3){ 0.0F, ry, 0.0F };
        in.t = t;
        inst_world(m, &in);
        u32 nop = dl->nop;
        draw_inst(m, view, dl, &in);
        accessory_op(dl, nop);
    }
    if (!m->plat.ok) return;
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_MELEE || (e->sm.id != MS_REBIRTH && e->sm.id != MS_REBIRTHWAIT) ||
            !player_is_active(w, e))
            continue;
        MvInst in;
        memset(&in, 0, sizeof in);
        in.alive = 1;
        in.desc = &m->plat;
        in.entity = -1;
        in.joint = -1;
        in.variant = -1;
        in.alpha = in.kalpha = 1.0F;
        in.frame = (s32)m->seen[i].plat_frame;
        f32 s = e->pose.bone[0].s.y * ATTR(w, e, respawn_platform_scale);
        in.s = (Vec3){ s, s, s };
        in.t = (Vec3){ e->posture.pos.x - (f32)e->posture.facing * melee_spawn_x40(w, e), e->posture.pos.y, e->posture.pos.z };
        inst_world(m, &in);
        u32 nop = dl->nop;
        draw_inst(m, view, dl, &in);
        accessory_op(dl, nop);
    }
}

static void v_draw(void *self, const World *w, const VfxView *view, VfxDrawList *dl)
{
    MeleeVfx *m = self;
    m->w = w;
    mpt_set_camera(&m->ps, view);
    for (u32 i = 0; i < MV_MAX_INST; i++)
        if (m->inst[i].alive) draw_inst(m, view, dl, &m->inst[i]);
    for (u32 i = 0; i < MV_MAX_TRAIL; i++)
        if (m->trail[i].count > 1) draw_trail(m, dl, &m->trail[i]);
    draw_platforms(m, w, view, dl);
    mpt_draw(&m->ps, &m->gpu, dl, (f32)view->fb_h / 480.0F);
}

static u32 v_live(void *self)
{
    MeleeVfx *m = self;
    u32 n = m->ps.nptcl + m->ps.ngen;
    for (u32 i = 0; i < MV_MAX_INST; i++) n += m->inst[i].alive;
    return n;
}

static void v_destroy(void *self)
{
    MeleeVfx *m = self;
    for (u32 b = 0; b < MPT_BANKS; b++) {
        MvBank *bk = &m->bank[b];
        for (u32 i = 0; i < bk->ndesc; i++) desc_free(&bk->desc[i], &m->gpu);
        free(bk->desc);
        if (bk->loaded) {
            for (u32 i = 0; i < bk->dat.nroots; i++) free(bk->dat.root_names[i]);
            free(bk->dat.root_names);
            free(bk->dat.roots);
            data_arena_free(&bk->arena);
        }
    }
    for (u32 k = 0; k < SM_ARRAY_COUNT(m->fighter); k++)
        if (m->fighter[k].arena.mem) data_arena_free(&m->fighter[k].arena);
    desc_free(&m->plat, &m->gpu);
    desc_free(&m->stand, &m->gpu);
    if (m->co_arena.mem) {
        for (u32 i = 0; i < m->co_dat.nroots; i++) free(m->co_dat.root_names[i]);
        free(m->co_dat.root_names);
        free(m->co_dat.roots);
        data_arena_free(&m->co_arena);
    }
    mpt_free(&m->ps, &m->gpu);
    free(m);
}

// The engine's stages' GrKind (gr/forward.h), as melee_audio.c's table.
static s32 stage_grkind(const char *name)
{
    static const struct { const char *name; s32 grkind; } k[] = {
        { "last", 0x25 }, { "battle", 0x24 }, { "story", 0x0A }, { "izumi", 0x0C }, { "pstadium", 0x10 }, { "oldpupupu", 0x1C },
    };
    for (u32 i = 0; name && i < SM_ARRAY_COUNT(k); i++)
        if (!strcmp(k[i].name, name)) return k[i].grkind;
    return -1;
}

// ref: mp/mplib.c mpLib_803BF248 (the footstep and landing effects by floor material: x14[1], x30[1])
static void load_materials(MeleeVfx *m, const char *stage)
{
    s32 grkind = stage_grkind(stage);
    if (grkind < 0) return;
    u32 size;
    u8 *dol = melee_read_dol(&size);
    if (!dol) return;
    const u8 *row = gcdol_at(dol, size, 0x803BF248u + 8u * (u32)grkind, 8);
    const u8 *arr = row ? gcdol_at(dol, size, be_u32(row + 4), 4 * 20) : NULL;
    if (row && arr && be_s32(row) == grkind) {
        for (u32 k = 0; k < 20; k++) {
            const u8 *r = gcdol_at(dol, size, be_u32(arr + 4 * k), 0x58);
            m->mat_step_gfx[k] = r ? be_s32(r + 0x18) : -1;
            m->mat_land_gfx[k] = r ? be_s32(r + 0x34) : -1;
        }
        m->have_mat = true;
    }
    free(dol);
}

MeleeVfx *melee_vfx_create(const MeleeVfxSetup *st, const VfxGpu *gpu)
{
    MeleeVfx *m = calloc(1, sizeof *m);
    if (gpu) m->gpu = *gpu;
    mpt_init(&m->ps, resolve, m);
    m->rng = 0x6D2B79F5u;
    for (u32 i = 0; i < MV_MAX_TRAIL; i++) m->trail[i].count = -1;
    if (!bank_load(m, 0)) {
        free(m);
        return NULL;
    }
    for (s32 i = 0; i < st->nfighters && i < 8; i++) {
        s32 k = st->fighter_kinds[i];
        if (k >= 0 && k < (s32)SM_ARRAY_COUNT(kFighterBank) && kFighterBank[k] >= 0) bank_load(m, (u32)kFighterBank[k]);
        if (k >= 0) fighter_data(m, k);
    }
    // Kirby can copy only the fighters in the match: their copy banks load up front, as the hat's load does in the game
    for (s32 i = 0; i < st->nfighters && i < 8; i++) {
        if (st->fighter_kinds[i] != 4) continue;   // Ft_Kind_Kirby
        for (s32 j = 0; j < st->nfighters && j < 8; j++) {
            s32 k = st->fighter_kinds[j];
            if (k >= 0 && k < (s32)SM_ARRAY_COUNT(kKirbyCopyBank) && kKirbyCopyBank[k] >= 0) bank_load(m, (u32)kKirbyCopyBank[k]);
        }
    }
    load_materials(m, st->stage);
    // PlCo.dat's common data (Fighter_LoadCommonData: ftLoadCommonData's pData): the colour animations (pData[6])
    if (load_file(&m->co_arena, &m->co_dat, "PlCo.dat", NULL)) {
        m->co_pdata = melee_dat_root(&m->co_dat, "ftLoadCommonData");
        m->ca.a = &m->co_arena;
        m->ca.table = m->co_pdata ? R32(&m->co_arena, m->co_pdata + 6 * 4) : 0;
        // the revival platform (pData[8]: Fighter_804D6534, [0] the joint, [1] its animation)
        DataAddr acc = m->co_pdata ? R32(&m->co_arena, m->co_pdata + 8 * 4) : 0;
        if (acc && desc_build(m, &m->plat, &m->co_arena, R32(&m->co_arena, acc), R32(&m->co_arena, acc + 4), 0) && m->gpu.model_warm &&
            m->plat.rm.np)
            m->gpu.model_warm(m->gpu.user, &m->plat.rm);
        // the match start's trophy stand (pData[16]: Fighter_804D6514, a joint)
        DataAddr stand = m->co_pdata ? R32(&m->co_arena, m->co_pdata + 16 * 4) : 0;
        if (stand && desc_build(m, &m->stand, &m->co_arena, stand, 0, 0) && m->gpu.model_warm && m->stand.rm.np)
            m->gpu.model_warm(m->gpu.user, &m->stand.rm);
    }
    // The banks' models imported now (the match's LOADING), their materials handed to the renderer to ready
    // (VfxGpu.model_warm): an effect's first appearance mid-match then draws at once (presentation only)
    if (m->gpu.model_warm) {
        for (u32 b = 0; b < MPT_BANKS; b++) {
            if (!m->bank[b].loaded) continue;
            for (u32 i = 0; i < m->bank[b].ndesc; i++) {
                MvDesc *d = desc_get(m, b * 1000 + i);
                if (d && d->rm.np) m->gpu.model_warm(m->gpu.user, &d->rm);
            }
        }
    }
    return m;
}

const char *melee_vfx_bank_file(u32 bank) { return bank < SM_ARRAY_COUNT(kBankFile) ? kBankFile[bank] : NULL; }

VfxGame melee_vfx_game(MeleeVfx *m)
{
    VfxGame g;
    memset(&g, 0, sizeof g);
    g.self = m;
    g.want = v_want;
    g.same = v_same;
    g.spawn = v_spawn;
    g.cancel = v_cancel;
    g.step = v_step;
    g.draw = v_draw;
    g.destroy = v_destroy;
    g.live = v_live;
    g.overlay = v_overlay;
    g.camera_quake = v_camera_quake;
    return g;
}

MeleeVfxStats melee_vfx_stats(const MeleeVfx *m)
{
    MeleeVfxStats s = m->st;
    s.particles = m->ps.nptcl;
    s.generators = m->ps.ngen;
    s.models = 0;
    for (u32 i = 0; i < MV_MAX_INST; i++) s.models += m->inst[i].alive;
    s.trails = 0;
    for (u32 i = 0; i < MV_MAX_TRAIL; i++) s.trails += m->trail[i].count > 1;
    return s;
}

MptSystem *melee_vfx_particles(MeleeVfx *m) { return &m->ps; }

// --- the asset browser's replay (research/assets.md; presentation only, its own clock, nothing of a match) ----------------

void melee_vfx_reset(MeleeVfx *m)
{
    for (u32 i = 0; i < MV_MAX_INST; i++) m->inst[i].alive = 0;
    mpt_reset(&m->ps);
    for (u32 i = 0; i < MV_MAX_TRAIL; i++) memset(&m->trail[i], 0, sizeof m->trail[i]), m->trail[i].count = -1;
    memset(m->quake, 0, sizeof m->quake);
    memset(m->ikeys, 0, sizeof m->ikeys);
    m->next_group = 0;
    m->rng = 0x6D2B79F5u;
    memset(m->x54_cycle, 0, sizeof m->x54_cycle);   // (the bone 0x8D cycle: a replay starts it over too)
    m->w = NULL;
}

bool melee_vfx_load_stage_bank(MeleeVfx *m, const char *file)
{
    MvBank *bk = &m->bank[MELEE_VFX_STAGE_BANK];
    if (bk->loaded) {   // another stage's: freed first (a stage bank has no model descriptors)
        for (u32 i = 0; i < bk->dat.nroots; i++) free(bk->dat.root_names[i]);
        free(bk->dat.root_names);
        free(bk->dat.roots);
        if (bk->arena.mem) data_arena_free(&bk->arena);
        free(bk->desc);
        memset(bk, 0, sizeof *bk);
        mpt_bank_free(&m->ps, MELEE_VFX_STAGE_BANK, &m->gpu);
    }
    if (!file || !load_file(&bk->arena, &bk->dat, file, NULL)) return false;
    // ref: gr/grdatfiles.c:grDatFiles_801C6038 (the stage's map_ptcl / map_texg roots), gr/ground.c (psInitDataBankLoad(0x1E, ...))
    DataAddr ptcl = melee_dat_root(&bk->dat, "map_ptcl"), texg = melee_dat_root(&bk->dat, "map_texg");
    const DataArena *a = &bk->arena;
    bool ok = ptcl && texg && mpt_bank_load(&m->ps, MELEE_VFX_STAGE_BANK, a->mem, a->used, ptcl - a->base, texg - a->base);
    bk->loaded = true;   // (bank_load then reports it loaded; no descriptors)
    bk->desc = calloc(1, sizeof *bk->desc);
    return ok;
}

// The float arguments a dispatch's rows take, in the order play_gfx hands them out (play_row's take()s), each the neutral
// value: facing right, scale 1, no tilt, a 10% hit's damage scale (0x3E8: 0.04 * 10 + 0.3).
static u32 default_args(u32 gfx, f32 *f, u32 max)
{
    u32 n = 0;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMvfxRows) && n < max; i++) {
        const MvfxRow *r = &kMvfxRows[i];
        if (r->gfx != gfx || (r->flags & (MVF_SPECIAL | MVF_ELSE))) continue;
        u32 fl = r->flags;
        if ((fl & MVF_FACING_ARG) && n < max) f[n++] = 1.0F;
        if (r->kind == MVK_GEN && (fl & MVF_ICE_ROTY) && n < max) f[n++] = 1.0F;
        if ((fl & MVF_ROTZ_ARG) && n < max) f[n++] = 0.0F;
        if ((fl & (MVF_SCALE_ARG | MVF_DMG_SCALE)) && n < max) f[n++] = (fl & MVF_DMG_SCALE) ? 10.0F : 1.0F;
        if (r->kind == MVK_MODEL && r->update == MVU_SETSCALE_FROMPARAMX && n < max) f[n++] = 1.0F;
        if (r->kind == MVK_MODEL && (r->update == MVU_SETROTYZ_FROMFIGHTER || r->update == MVU_SETROTYZ_FROMPARAMZ_FIGHTERDIR) && n < max)
            f[n++] = 0.0F;
    }
    return n;
}

bool melee_vfx_play(MeleeVfx *m, u32 what, u32 id, Vec3 pos)
{
    m->w = NULL;
    SpawnArgs a;
    memset(&a, 0, sizeof a);
    a.entity = -1;
    a.joint = a.joint2 = -1;
    a.pos = pos;
    a.have_pos = true;
    a.group = ++m->next_group ? m->next_group : ++m->next_group;
    switch (what) {
    case MELEE_VFX_PLAY_GFX:
        a.nf = default_args(id, a.f, SM_ARRAY_COUNT(a.f));
        return play_gfx(m, id, &a);
    case MELEE_VFX_PLAY_MODEL: {
        MvfxRow r;
        memset(&r, 0, sizeof r);
        r.kind = MVK_MODEL, r.arg = MVA_POS, r.joint = MVJ_NONE, r.target = id;
        u32 argi = 0;
        return play_row(m, &r, &a, &argi);
    }
    case MELEE_VFX_PLAY_GEN: {
        u32 bank = id / 1000;
        if (bank != MELEE_VFX_STAGE_BANK && !bank_load(m, bank)) return false;
        MptGen *g = mpt_gen_new(&m->ps, 0, bank, id);   // efLib_CreateGenerator: hsd_8039F05C(0, id / 1000, id) at the point
        if (!g) return false;
        g->pos = pos;
        gen_owner(m, g, &a);
        m->st.generators++;
        return true;
    }
    default: return false;
    }
}

// --- the puppet: a posed fighter with no World (the select screen's live model, the baked portraits) -------------------

void melee_vfx_puppet(MeleeVfx *m, const MeleeVfxPuppet *p)
{
    m->w = NULL;
    if (!p) {
        m->pup.on = false;
        return;
    }
    if (!m->pup.on) m->pup.common_kind = -1;
    m->pup.on = true;
    m->pup.kind = p->kind;
    m->pup.facing = p->facing < 0.0F ? -1.0F : 1.0F;
    m->pup.scale = p->scale > 0.0F ? p->scale : 1.0F;
    u32 n = p->joint ? p->njoints : 0;
    if (n > MELEE_VFX_PUPPET_JOINTS) n = MELEE_VFX_PUPPET_JOINTS;
    if (n) memcpy(m->pup.joint, p->joint, sizeof *p->joint * n);
    m->pup.njoints = n;
}

bool melee_vfx_puppet_cmd(MeleeVfx *m, const u32 *wd, u32 n)
{
    m->w = NULL;
    if (!m->pup.on || !wd || !n) return false;
    SpawnArgs a;
    memset(&a, 0, sizeof a);
    a.entity = MELEE_VFX_PUPPET;
    a.joint = a.joint2 = -1;
    a.group = ++m->next_group ? m->next_group : ++m->next_group;
    switch (wd[0] >> 26) {
    case 0x0A:   // ref: ftaction.c:ftAction_80071028 -> ftCo_8009F834 (as a match's MELEE_CMD_GFX)
        if (n < 5) return false;
        m->st.spawned++;
        script_gfx(m, NULL, NULL, wd, n, &a);
        return true;
    case 0x31:   // ref: ftaction.c:ftAction_80072B3C (as a match's MELEE_CMD_AFTERIMAGE)
        afterimage(m, NULL, NULL, MELEE_VFX_PUPPET, wd[0]);
        return true;
    default: return false;
    }
}

void melee_vfx_puppet_change(MeleeVfx *m)
{
    m->w = NULL;
    // ref: ftCommon_8007DB24 (Fighter_ChangeMotionState without Ft_MF_KeepGfx): the flagged effects end; the sword trail too
    mpt_ent_destroy(&m->ps, MELEE_VFX_PUPPET, true);
    for (u32 i = 0; i < MV_MAX_INST; i++) {
        MvInst *in = &m->inst[i];
        if (in->alive && in->entity == MELEE_VFX_PUPPET && in->destroy_on_change) {
            mpt_owner_stop(&m->ps, in->group);
            inst_kill(m, in);
        }
    }
    MvTrail *t = trail_of(m, MELEE_VFX_PUPPET, false);
    if (t) t->count = -1;
}
