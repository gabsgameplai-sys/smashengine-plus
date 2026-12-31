// melee_game.c — the Melee game module: disc data, characters, motion-state entry, animation
// timing, input, the per-frame phases and trace export. Behaviour follows the decomp
// (`// ref:` names the function); the per-frame order is the game's fighter procs
// (fighter.c:Fighter_procAnim, procInput, procUpdate, procMap, ARCHITECTURE §2.2).
#include "melee_game.h"
#include "melee_itco.h"
#include "sm_wide.h"
#include "melee_hybrid.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_anim.h"
#include "melee_dat.h"
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_fighters.h"
#include "melee_ground.h"
#include "melee_iso.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_script.h"
#include "melee_sound.h"
#include "melee_specials.h"
#include "melee_stage.h"
#include "sm_cache.h"

// --- disc data -------------------------------------------------------------------------------
// Loader state: the open disc and the arena match setup loads into. Never read by the sim.

static GcIso *s_iso;
static DataArena s_arena;
static u64 s_source;
// the match camera's data this setup loaded (MELEE_WORD_CAMERA): grGroundParam, ftData.x3C per kind
static DataAddr s_cam_grparam, s_cam_box[SM_ARRAY_COUNT(kMeleeFighters)];

u64 melee_source(void) { return s_iso ? s_source : 0; }

static void melee_each_file_cb(void *user, const char *path, u64 off, u32 size)
{
    (void)off;
    struct { void (*fn)(void *, const char *, u32); void *user; } *c = user;
    c->fn(c->user, path, size);
}

DataArena *melee_arena(void) { return &s_arena; }

u8 *melee_read_file(const char *name, u32 *size)
{
    return s_iso ? gciso_read(s_iso, name, size) : NULL;
}

u8 *melee_read_dol(u32 *size)
{
    return s_iso ? gciso_read_dol(s_iso, size) : NULL;
}

bool melee_is_open(void) { return s_iso != NULL; }

void melee_each_file(void (*fn)(void *user, const char *path, u32 size), void *user)
{
    if (!s_iso) return;
    struct { void (*fn)(void *, const char *, u32); void *user; } c = { fn, user };
    gciso_each(s_iso, melee_each_file_cb, &c);
}

static bool load_dat(const char *file, MeleeDat *d)
{
    u32 size;
    u8 *buf = melee_read_file(file, &size);
    if (!buf) return false;
    bool ok = melee_dat_load(&s_arena, buf, size, d);
    free(buf);
    return ok;
}

int melee_open(const char *iso_path, char *err, size_t errlen)
{
    if (s_iso) return 0;
    s_iso = gciso_open(iso_path, err, errlen);
    if (!s_iso) return 1;
    if (strcmp(gciso_game_id(s_iso), "GALE01") || gciso_revision(s_iso) != 2)
        fprintf(stderr, "melee: warning: %s rev %d is not NTSC 1.02 (GALE01 rev 2)\n", gciso_game_id(s_iso),
                gciso_revision(s_iso));
    s_source = sm_cache_fingerprint_file(iso_path);
    return 0;
}

int melee_match_begin(MatchAssets *a, char *err, size_t errlen)
{
    if (!s_iso) {
        snprintf(err, errlen, "no disc open");
        return 1;
    }
    match_assets_add_game(a, &kMeleeGame);
    s_cam_grparam = 0;
    memset(s_cam_box, 0, sizeof s_cam_box);
    data_arena_free(&s_arena);
    data_arena_init(&s_arena, 256u << 20);
    MeleeDat co;
    if (!load_dat("PlCo.dat", &co)) {
        snprintf(err, errlen, "PlCo.dat unreadable");
        return 1;
    }
    // ref: fighter.c:Fighter_LoadCommonData (pData[0] = ftCommonData)
    DataAddr pdata = melee_dat_root(&co, "ftLoadCommonData");
    a->game_words[SM_GAME_MELEE][MELEE_WORD_PDATA] = pdata;
    a->game_words[SM_GAME_MELEE][MELEE_WORD_COMMON] = be_u32(data_ptr(&s_arena, pdata));
    // ref: it/iteffect.c:it_8027870C — the item commons (ItCo.usd on a US disc, itPublicData->x0)
    MeleeDat it;
    if (!load_dat("ItCo.usd", &it) && !load_dat("ItCo.dat", &it)) {
        snprintf(err, errlen, "ItCo.usd unreadable");
        return 1;
    }
    DataAddr pub = melee_dat_root(&it, "itPublicData");
    a->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO] = pub ? be_u32(data_ptr(&s_arena, pub)) : 0;
    melee_itco_load(&s_arena, a, pub);   // the simulated common items' Articles (it_804D6D24)
    melee_itco_stage(&s_arena, 0, -1);
    return 0;
}

// The camera's block (MELEE_WORD_CAMERA), big-endian as the game's data: grGroundParam, the
// number of kinds, then each kind's ftData.x3C (0: not loaded). Appended last, so nothing else in
// the arena moves.
static void put_be32(u8 *p, u32 v) { p[0] = (u8)(v >> 24), p[1] = (u8)(v >> 16), p[2] = (u8)(v >> 8), p[3] = (u8)v; }
static void camera_block(MatchAssets *a)
{
    enum { NK = SM_ARRAY_COUNT(kMeleeFighters) };
    u8 b[8 + 4 * NK];
    put_be32(b, s_cam_grparam);
    put_be32(b + 4, NK);
    for (u32 i = 0; i < NK; i++) put_be32(b + 8 + 4 * i, s_cam_box[i]);
    a->game_words[SM_GAME_MELEE][MELEE_WORD_CAMERA] = data_arena_add(&s_arena, b, sizeof b);
}

void melee_match_end(MatchAssets *a)
{
    camera_block(a);
    a->game_words[SM_GAME_MELEE][MELEE_WORD_ITEMS] = melee_itco_block(&s_arena);
    DataArena d = s_arena;
    d.mem = realloc(d.mem, d.used ? d.used : 1);   // keep what was loaded, return the rest
    d.cap = d.used;
    memset(&s_arena, 0, sizeof s_arena);
    match_assets_set_data(a, SM_GAME_MELEE, d);
}

int melee_match_set_stage(MatchAssets *a, const char *name, char *err, size_t errlen)
{
    Stage st;
    MeleeStageSrc src;
    if (melee_stage_load_src(&st, name, &src, &s_cam_grparam, err, errlen)) return 1;
    match_assets_set_stage(a, SM_GAME_MELEE, &st);
    a->game_words[SM_GAME_MELEE][MELEE_WORD_STAGE] = melee_ground_import(a, &s_arena, &src);
    a->game_words[SM_GAME_MELEE][MELEE_WORD_QUAKE] = src.quake;
    melee_itco_stage(&s_arena, s_cam_grparam, melee_stage_stkind(melee_stage_index(name)));   // the item spawner's weights
    return 0;
}

int melee_match_add_stage(MatchAssets *a, const char *name, char *err, size_t errlen)
{
    const DataAddr keep = s_cam_grparam;
    const int r = melee_match_set_stage(a, name, err, errlen);
    if (!r) camera_block(a);
    s_cam_grparam = keep;
    return r;
}

s32 melee_kind_from_name(const char *name)
{
    // Community names for the characters whose internal names differ (as the probe maps them).
    if (!strcmp(name, "marth")) name = "mars";
    else if (!strcmp(name, "roy")) name = "emblem";
    else if (!strcmp(name, "sheik")) name = "seak";
    else if (!strcmp(name, "ics") || !strcmp(name, "iceclimbers") || !strcmp(name, "poponana")) name = "popo";
    for (s32 i = 0; i < SM_ARRAY_COUNT(kMeleeFighters); i++)
        if (!strcmp(kMeleeFighters[i].name, name)) return i;
    return -1;
}

// --- characters ------------------------------------------------------------------------------

#define JOBJ_INSTANCE 0x1000u

typedef struct JointWalk {
    s32 n;
    s16 parent[SM_MAX_BONES];
    Vec3 t[SM_MAX_BONES], r[SM_MAX_BONES], s[SM_MAX_BONES];
    u32 flags[SM_MAX_BONES];
} JointWalk;

// The optional-part bit of part j of a kind (ref: ftparts.c:ftParts_8007506C; 0: not optional).
static u32 optional_part(DataAddr opt_parts, u32 j)
{
    const u8 *opt = opt_parts ? data_ptr(&s_arena, opt_parts) : NULL;
    s32 nopt = opt ? Fighter_804D6540_t_x4(opt) : 0;
    for (s32 i = 0; i < nopt && i < 32; i++)
        if (be_u8(data_ptr(&s_arena, Fighter_804D6540_t_x0_v(opt) + (u32)i * Fighter_804D6540_x0_t_SIZE)) == j) return 1u << i;
    return 0;
}

// Depth-first over the model's HSD_Joint tree, the order of fp->parts
// (ref: ftparts.c:ftParts_SetupParts). An optional part (Kirby's hats, attached later) keeps its
// index with no joint of the model: it is left as an empty root joint, so joint index = part.
static DataAddr s_walk_opt;
static void walk_joints(DataAddr j, s16 parent, JointWalk *w)
{
    for (; j && w->n < SM_MAX_BONES; j = be_u32(data_ptr(&s_arena, j) + 0xC)) {
        while (s_walk_opt && w->n < SM_MAX_BONES && optional_part(s_walk_opt, (u32)w->n)) {
            s16 ph = (s16)w->n++;
            w->parent[ph] = -1;
            w->flags[ph] = 0;
            w->t[ph] = w->r[ph] = v3(0.0F, 0.0F, 0.0F);
            w->s[ph] = v3(1.0F, 1.0F, 1.0F);
        }
        if (w->n >= SM_MAX_BONES) break;
        const u8 *p = data_ptr(&s_arena, j);
        s16 me = (s16)w->n++;
        w->parent[me] = parent;
        w->flags[me] = be_u32(p + 0x4);
        w->r[me] = v3(be_f32(p + 0x14), be_f32(p + 0x18), be_f32(p + 0x1C));
        w->s[me] = v3(be_f32(p + 0x20), be_f32(p + 0x24), be_f32(p + 0x28));
        w->t[me] = v3(be_f32(p + 0x2C), be_f32(p + 0x30), be_f32(p + 0x34));
        DataAddr child = be_u32(p + 0x8);
        if (child && !(w->flags[me] & JOBJ_INSTANCE)) walk_joints(child, me, w);
    }
}

static bool load_skeleton(MeleeChar *c, const char *nr_file, DataAddr opt_parts, u32 parts_num)
{
    MeleeDat d;
    if (!load_dat(nr_file, &d)) return false;
    DataAddr root = 0;
    for (u32 i = 0; i < d.nroots && !root; i++) {
        const char *nm = d.root_names[i];
        size_t n = strlen(nm);
        if (n > 6 && !strcmp(nm + n - 6, "_joint") && !strstr(nm, "matanim")) { root = d.roots[i]; break; }
    }
    if (!root) return false;
    JointWalk *w = calloc(1, sizeof *w);
    s_walk_opt = opt_parts;
    walk_joints(root, -1, w);
    while (opt_parts && w->n < (s32)parts_num && w->n < SM_MAX_BONES && optional_part(opt_parts, (u32)w->n)) {
        s16 ph = (s16)w->n++;   // trailing optional parts
        w->parent[ph] = -1;
        w->flags[ph] = 0;
        w->t[ph] = w->r[ph] = v3(0.0F, 0.0F, 0.0F);
        w->s[ph] = v3(1.0F, 1.0F, 1.0F);
    }
    s_walk_opt = 0;
    Skeleton *sk = &c->skel;
    sk->njoints = (u16)w->n;
    s16 *parent = malloc(sizeof(s16) * (size_t)w->n);
    Vec3 *t = malloc(sizeof(Vec3) * (size_t)w->n), *r = malloc(sizeof(Vec3) * (size_t)w->n),
         *s = malloc(sizeof(Vec3) * (size_t)w->n);
    u32 *fl = malloc(sizeof(u32) * (size_t)w->n);
    memcpy(parent, w->parent, sizeof(s16) * (size_t)w->n);
    memcpy(t, w->t, sizeof(Vec3) * (size_t)w->n);
    memcpy(r, w->r, sizeof(Vec3) * (size_t)w->n);
    memcpy(s, w->s, sizeof(Vec3) * (size_t)w->n);
    memcpy(fl, w->flags, sizeof(u32) * (size_t)w->n);
    sk->parent = parent;
    sk->rest_translate = t;
    sk->rest_rotate = r;
    sk->rest_scale = s;
    sk->flags = fl;
    free(w);
    return true;
}

// FighterPartsTable part_to_joint: a generic part's joint (ref: ftparts.c:ftParts_GetBoneIndex).
static s16 part_joint(DataAddr parts_table, u32 part)
{
    const u8 *pt = data_ptr(&s_arena, parts_table);
    u8 j = be_u8(data_ptr(&s_arena, FighterPartsTable_part_to_joint_v(pt)) + part);
    return j == 0xFF ? -1 : (s16)j;
}

s32 melee_match_add_char(MatchAssets *a, s32 kind)
{
    if (kind < 0 || kind >= SM_ARRAY_COUNT(kMeleeFighters)) return -1;
    if (!s_arena.mem || !s_iso) {
        fprintf(stderr, "melee: no match begun\n");
        return -1;
    }
    const char *file = kMeleeFighters[kind].file, *ftdata_root = kMeleeFighters[kind].root;
    MeleeDat d;
    if (!load_dat(file, &d)) {
        fprintf(stderr, "melee: %s: missing or not an archive\n", file);
        return -1;
    }
    DataAddr root = melee_dat_root(&d, ftdata_root);
    if (!root) {
        fprintf(stderr, "melee: %s: no %s\n", file, ftdata_root);
        return -1;
    }
    const u8 *fd = data_ptr(&s_arena, root);
    // PlCo.dat per-kind tables: pData[4] ftPartsTable, pData[5] optional parts (the fighter's row is its kind).
    const u8 *pd = data_ptr(&s_arena, a->game_words[SM_GAME_MELEE][MELEE_WORD_PDATA]);
    const u32 row = melee_ft_row(kind);   // (the game's FighterKind: Master Hand is 27, not this list's 31)
    MeleeChar *c = calloc(1, sizeof *c);
    c->base.name = kMeleeFighters[kind].name;
    c->base.game = SM_GAME_MELEE;
    c->base.kind = kind;
    c->attr = ftData_x0_v(fd);
    c->dat_base = d.data;
    melee_tune_register();   // (lab-mode commits to the attribute block; idempotent)
    c->ext_attr = ftData_ext_attr_v(fd);
    c->sfx = ftData_x4C_sfx_v(fd);

    DataAddr parts_tab = be_u32(pd + 4 * 4);
    DataAddr parts_table = parts_tab ? be_u32(data_ptr(&s_arena, parts_tab + 4 * row)) : 0;
    DataAddr opt_tab = be_u32(pd + 5 * 4);
    DataAddr opt_parts = !opt_tab ? 0 : be_u32(data_ptr(&s_arena, opt_tab + 4 * row));
    u32 parts_num = FighterPartsTable_parts_num(data_ptr(&s_arena, parts_table));
    c->hand_pose = be_u32(fd + 0x1C);   // ftData.x1C: the hands' poses (a held item's grip, melee_helditem.c)
    c->opt_parts = opt_parts;
    c->items_tab = be_u32(fd + 0x48);
    c->leg_ik = be_u32(fd + 0x58);

    // Action table: entries until the names stop being "Ply..." strings.
    DataAddr tab = ftData_xC_v(fd), blend = be_u32(fd + 0x10);
    s32 n = 0;
    for (;; n++) {
        DataAddr e = tab + (u32)n * Fighter_WaitAnimData_SIZE;
        if (e + Fighter_WaitAnimData_SIZE - SM_DATA_BASE > s_arena.used) break;
        DataAddr nm = Fighter_WaitAnimData_x0_v(data_ptr(&s_arena, e));
        if (nm && (nm < SM_DATA_BASE || nm - SM_DATA_BASE >= s_arena.used ||
                   strncmp((const char *)data_ptr(&s_arena, nm), "Ply", 3)))
            break;
    }
    c->nactions = n;
    c->actions = calloc((size_t)n + 1, sizeof *c->actions);
    for (s32 i = 0; i < n; i++) {
        const u8 *e = data_ptr(&s_arena, tab + (u32)i * Fighter_WaitAnimData_SIZE);
        c->actions[i].flags = (u32)Fighter_WaitAnimData_x10_animCurrFlags(e);
        c->actions[i].blend = blend ? be_u8(data_ptr(&s_arena, blend + 2 * (u32)i)) : 0;
    }

    // ftData.x44: ECB bones and ledge box; x24/x28: idle animation tables.
    const u8 *x44 = data_ptr(&s_arena, be_u32(fd + 0x44));
    for (int i = 0; i < 6; i++) c->ecb_bones[i] = be_s16(x44 + 2 * i);
    c->ecb_side_y = be_f32(x44 + 0xC);
    c->ledge_snap_x = be_f32(x44 + 0x10);
    c->ledge_snap_y = be_f32(x44 + 0x14);
    c->ledge_snap_h = be_f32(x44 + 0x18);
    const u8 *x50 = data_ptr(&s_arena, be_u32(fd + 0x50));
    c->push_box = (Vec2){ be_f32(x50), be_f32(x50 + 4) };
    // ftData.x3C: the camera box (ftcamera.c)
    s_cam_box[kind] = be_u32(fd + 0x3C);
    c->wait_anims = ftData_x24_v(fd);
    c->squat_wait_anims = ftData_x28_v(fd);

    // Hit aspect. Hurtboxes: ftData.x30 (ref: ftcoll.c:ftColl_8007B320).
    const u8 *x30 = data_ptr(&s_arena, ftData_x30_v(fd));
    s32 nh = ftData_x30_count(x30);
    c->nhurt = (u8)(nh < 0 ? 0 : nh > MELEE_HURTBOXES ? MELEE_HURTBOXES : nh);
    for (u32 i = 0; i < c->nhurt; i++) {
        const u8 *h = data_ptr(&s_arena, ftData_x30_inits_v(x30) + i * ftHurtboxInit_SIZE);
        MeleeHurtDesc *d = &c->hurt[i];
        d->joint = (s16)be_u32(h + ftHurtboxInit_bone_idx_OFF);
        d->height = (u8)be_u32(h + ftHurtboxInit_height_OFF);
        d->grabbable = ftHurtboxInit_is_grabbable(h) != 0;
        d->a = v3(ftHurtboxInit_a_offset_x(h), ftHurtboxInit_a_offset_y(h), ftHurtboxInit_a_offset_z(h));
        d->b = v3(ftHurtboxInit_b_offset_x(h), ftHurtboxInit_b_offset_y(h), ftHurtboxInit_b_offset_z(h));
        d->radius = ftHurtboxInit_scale(h);
    }
    // Generic parts (ftParts_GetBoneIndex), the shield/grab joint (ftData.x8->x11) and the
    // hitbox of a thrown fighter (ftData.x34, ft_8007C17C).
    for (u32 i = 0; i < MELEE_PARTS; i++) c->part_joint[i] = part_joint(parts_table, i);
    c->shield_joint = (s16)be_u8(data_ptr(&s_arena, be_u32(fd + 0x8)) + 0x11);
    c->item_part = be_u8(data_ptr(&s_arena, be_u32(fd + 0x8)) + 0x10);   // ftData.x8->x10: a light item's part
    c->heavy_part = be_u8(data_ptr(&s_arena, be_u32(fd + 0x8)) + 0x11);  // ftData.x8->x11: a heavy item's part
    c->head_part = be_u8(data_ptr(&s_arena, be_u32(fd + 0x8)) + 0x12);   // ftData.x8->x12: the flower's part
    if (be_u32(fd + 0x40)) {   // ftData.x40: the item pick-up boxes (ftpickupitem.c reads Fighter.x294_itPickup, a copy)
        const u8 *pk = data_ptr(&s_arena, be_u32(fd + 0x40));
        for (int i = 0; i < 12; i++) c->pickup[i] = be_f32(pk + 4 * i);
    }
    const u8 *x34 = data_ptr(&s_arena, ftData_x34_v(fd));
    c->thrown_joint = (s16)be_u32(x34 + ftData_x34_x0_OFF);
    c->thrown_radius = ftData_x34_scale(x34);
    melee_dyn_load(&s_arena, be_u32(fd + 0x2C), &c->dyn);

    // Model (costume 0).
    char name[64];
    size_t fl = strlen(file);
    snprintf(name, sizeof name, "%.*sNr.dat", (int)(fl - 4), file);
    if (!load_skeleton(c, name, opt_parts, parts_num)) {
        fprintf(stderr, "melee: %s: no model skeleton\n", name);
        free(c->actions);
        free(c);
        return -1;
    }
    if (c->skel.njoints != parts_num)
        fprintf(stderr, "melee: %s has %u joints for %u parts (optional parts are not handled)\n", name,
                c->skel.njoints, parts_num);
    // The shield pose: ftData.x20->x0[2], a joint tree laid over the model from TransN on
    // (ref: ftCo_Guard.c:ftCo_80091E78 -> ftanim.c:ftAnim_8006FA58 / ftAnim_80070010).
    DataAddr x20 = ftData_x20_v(fd);
    // (Yoshi's ftData.x20 has no joint-tree table, x0 is NULL: his shield is a material animation, not a pose)
    DataAddr x20_x0 = x20 ? ftData_x20_x0_v(data_ptr(&s_arena, x20)) : 0;
    DataAddr pose = x20_x0 ? be_u32(data_ptr(&s_arena, x20_x0 + 2 * 4)) : 0;
    if (pose) {
        JointWalk *pw = calloc(1, sizeof *pw);
        walk_joints(pose, -1, pw);
        u16 first = 1, n = (u16)pw->n;
        if (first + n > c->skel.njoints) n = (u16)(c->skel.njoints - first);
        c->guard_pose_first = first;
        c->guard_pose_n = n;
        c->guard_t = malloc(sizeof(Vec3) * (n + 1u));
        c->guard_r = malloc(sizeof(Vec3) * (n + 1u));
        c->guard_s = malloc(sizeof(Vec3) * (n + 1u));
        memcpy(c->guard_t, pw->t, sizeof(Vec3) * n);
        memcpy(c->guard_r, pw->r, sizeof(Vec3) * n);
        memcpy(c->guard_s, pw->s, sizeof(Vec3) * n);
        free(pw);
    }
    if (kind == MELEE_FT_SEAK) {
        // Sheik's whip poses: ftData.x48_items[4][2] and [5][2] (ftSk_SpecialS_80110610's `item[2]`)
        DataAddr its = ftData_x48_items_v(fd);
        for (int k = 0; its && k < 2; k++) {
            DataAddr tbl = be_u32(data_ptr(&s_arena, its + 4u * (u32)(4 + k)));
            DataAddr tree = tbl ? be_u32(data_ptr(&s_arena, tbl + 2u * 4)) : 0;
            if (!tree) continue;
            JointWalk *pw = calloc(1, sizeof *pw);
            walk_joints(tree, -1, pw);
            u16 n = (u16)pw->n;
            if (1u + n > c->skel.njoints) n = (u16)(c->skel.njoints - 1);
            c->aux_pose[k].first = 1;
            c->aux_pose[k].n = n;
            c->aux_pose[k].t = malloc(sizeof(Vec3) * (n + 1u));
            c->aux_pose[k].r = malloc(sizeof(Vec3) * (n + 1u));
            c->aux_pose[k].s = malloc(sizeof(Vec3) * (n + 1u));
            memcpy(c->aux_pose[k].t, pw->t, sizeof(Vec3) * n);
            memcpy(c->aux_pose[k].r, pw->r, sizeof(Vec3) * n);
            memcpy(c->aux_pose[k].s, pw->s, sizeof(Vec3) * n);
            free(pw);
        }
    }
    // ref: ftLk_Init_OnLoad / ftCl_Init_OnLoad -> ftParts_800753D4(fp, Fighter_804D6540[kind]->x0, items[6]): the first optional part
    // (record {x0 part, x1 parent part, x2 mode, x3 index}) becomes a copy (no child, no next) of joint x3 of items[6]'s tree (depth
    // first, as ftAnim_GetNextJointInTree steps), hung on parts[x1] (ftParts_80075304: modes 0 / 1 make it a child)
    c->opt_att_part = c->opt_att_parent = -1;
    if ((kind == MELEE_FT_LINK || kind == MELEE_FT_CLINK) && c->opt_parts) {
        const u8 *opt = data_ptr(&s_arena, c->opt_parts);
        DataAddr its = ftData_x48_items_v(fd);
        DataAddr tree = its ? be_u32(data_ptr(&s_arena, its + 4u * 6u)) : 0;
        if (Fighter_804D6540_t_x4(opt) > 0 && tree) {
            const u8 *r = data_ptr(&s_arena, Fighter_804D6540_t_x0_v(opt));
            u32 idx = Fighter_804D6540_x0_t_x3(r) == 0xFF ? 0 : Fighter_804D6540_x0_t_x3(r);
            JointWalk *pw = calloc(1, sizeof *pw);
            walk_joints(tree, -1, pw);
            if (Fighter_804D6540_x0_t_x2(r) <= 1 && idx < (u32)pw->n && Fighter_804D6540_x0_t_x0(r) < c->skel.njoints) {
                c->opt_att_part = Fighter_804D6540_x0_t_x0(r);
                c->opt_att_parent = Fighter_804D6540_x0_t_x1(r);
                c->opt_att_t = pw->t[idx];
                c->opt_att_r = pw->r[idx];
                c->opt_att_s = pw->s[idx];
            }
            free(pw);
        }
    }
    const u8 *x8 = data_ptr(&s_arena, be_u32(fd + 0x8));
    c->si.skel = &c->skel;
    c->si.transn = part_joint(parts_table, 1);     // FtPart_TransN
    c->si.transn2 = part_joint(parts_table, 0x35); // part 0x35: FighterBone.flags_b4 with TransN (ftParts_8007482C)
    c->si.inv_scale_joint = be_u8(x8 + 0x10);
    c->si.model_scaling = ftCo_DatAttrs_model_scaling(data_ptr(&s_arena, c->attr));
    c->neck = (s16)mskel_find_neck(&c->si, c->part_joint[FTPART_NECKN]);   // the wide rule's neck (sm_wide.h): FtPart_NeckN, else the shape

    // Every action's animation (cut out of Pl<Xx>AJ.dat) and script.
    snprintf(name, sizeof name, "%.*sAJ.dat", (int)(fl - 4), file);
    u32 ajsize = 0, popo_ajsize = 0;
    u8 *aj = melee_read_file(name, &ajsize), *popo_aj = NULL;
    if (!aj) fprintf(stderr, "melee: %s missing\n", name);
    // Nana's actions have no animation of their own: she plays Popo's (ref: ftdata.c:ftData_80085FD4,
    // an entry whose x14 is 0 falls back to gFtDataList[Ft_Kind_Popo]->xC[msid]; her script stays hers).
    DataAddr popo_tab = 0, popo_items = 0;
    s32 popo_n = 0;
    if (kind == 11 /* Ft_Kind_Nana */) {
        MeleeDat pd_dat;
        DataAddr proot = load_dat(kMeleeFighters[10].file, &pd_dat) ? melee_dat_root(&pd_dat, kMeleeFighters[10].root) : 0;
        if (proot) {
            popo_tab = ftData_xC_v(data_ptr(&s_arena, proot));
            popo_items = ftData_x48_items_v(data_ptr(&s_arena, proot));
            popo_aj = melee_read_file("PlPpAJ.dat", &popo_ajsize);
            popo_n = n;
        }
    }
    for (s32 i = 0; i < n; i++) {
        MeleeAction *act = &c->actions[i];
        const u8 *e = data_ptr(&s_arena, tab + (u32)i * Fighter_WaitAnimData_SIZE);
        u32 off = (u32)Fighter_WaitAnimData_x4(e), size = (u32)Fighter_WaitAnimData_x8(e);
        const u8 *ajf = aj;
        u32 ajf_size = ajsize;
        if (!size && popo_aj && i < popo_n) {
            const u8 *pe = data_ptr(&s_arena, popo_tab + (u32)i * Fighter_WaitAnimData_SIZE);
            off = (u32)Fighter_WaitAnimData_x4(pe), size = (u32)Fighter_WaitAnimData_x8(pe);
            ajf = popo_aj, ajf_size = popo_ajsize;
        }
        if (ajf && size && off + size <= ajf_size && off + size > off) {
            u16 map[SM_MAX_BONES];
            u32 src = act->flags & 0x3F;   // Fighter.x597_bits: the kind the FigaTree was made for
            u32 nmap;
            // retargeted onto this character (a thrown animation of a same-kind pair)
            bool other = src != row && src < 0x22;
            DataAddr sparts = other && parts_tab ? be_u32(data_ptr(&s_arena, parts_tab + 4 * src)) : 0;
            if (other) {
                DataAddr sopt = !opt_tab ? 0 : be_u32(data_ptr(&s_arena, opt_tab + 4 * src));
                nmap = sparts ? melee_anim_node_map_retarget(&s_arena, sparts, sopt, parts_table, act->flags, map, SM_MAX_BONES) : 0;
                // and on generic parts, for a victim of another kind (ref: ftanim.c:ftAnim_8006FCE4)
                u16 pmap[SM_MAX_BONES];
                u32 npmap = sparts ? melee_anim_node_map_parts(&s_arena, sparts, sopt, act->flags, pmap, SM_MAX_BONES) : 0;
                if (npmap) act->clip_parts = match_assets_add_clip(a, melee_clip_load_mapped(&s_arena, ajf, off, size, pmap, npmap, NULL));
            } else {
                nmap = melee_anim_node_map(&s_arena, opt_parts, parts_num, act->flags, map, SM_MAX_BONES);
            }
            act->clip = match_assets_add_clip(a, melee_clip_load_mapped(&s_arena, ajf, off, size, map, nmap, NULL));
        }
        DataAddr sc = Fighter_WaitAnimData_xC_v(e);
        DataAddr nm = Fighter_WaitAnimData_x0_v(e);
        const char *nms = nm ? (const char *)data_ptr(&s_arena, nm) : "";
        act->name = nm;
        act->script = match_assets_add_script(a, melee_script_translate(&s_arena, sc, nms, NULL));
    }
    free(aj);
    free(popo_aj);
    // Articles: ftData.x48_items[i] as its specials row registers them (ftXx_Init_OnLoad).
    const MeleeSpecials *spc = melee_specials_for(kind);
    DataAddr items = ftData_x48_items_v(fd);
    // Nana's articles are Popo's: Item_80268B18 finds the kinds Popo's OnLoad registered (it_8026B3F8; her own OnLoad
    // registers none), so her Ice Shot and Blizzard are made from his data
    if (popo_items) items = popo_items;
    for (s32 i = 0; spc && items && i < spc->nitems && i < (s32)SM_ARRAY_COUNT(c->articles); i++) {
        DataAddr ar;
        if (kind == MELEE_FT_KIRBY && i >= MELEE_KB_OWN_ITEMS) {
            // Kirby's copy abilities' articles are in his hat files (PlKbCp<Xx>.dat's root), not in his own ftData
            const KbCopyItem *ci = melee_kb_copy_item(i - MELEE_KB_OWN_ITEMS);
            MeleeDat cd;
            DataAddr croot = ci && load_dat(ci->file, &cd) ? melee_dat_root(&cd, ci->root) : 0;
            ar = croot ? be_u32(data_ptr(&s_arena, croot + ci->offset)) : 0;
        } else {
            ar = be_u32(data_ptr(&s_arena, items + 4u * (u32)i));
        }
        const MeleeItemDef *def = spc->items[i];
        if (kind == MELEE_FT_KIRBY && (!ar || !def)) {   // a slot Kirby has no article for
            c->articles[i].kind = -1;
            continue;
        }
        melee_article_load(&s_arena, a, ar, def ? def->kind : -1, def ? def->name : "", &c->articles[i]);
        c->narticles = (u32)i + 1;
    }
    return match_assets_add_char(a, &c->base);
}

// --- MatchAssets serialization of a character (GameModule.char_save) -----------------

static void char_save(const MatchAssets *a, const CharData *cd, SmWriter *wr)
{
    (void)a;
    const MeleeChar *c = (const MeleeChar *)cd;
    sm_put_u32(wr, (u32)c->base.kind);
    sm_put_u32(wr, c->attr);
    sm_put_u32(wr, c->ext_attr);
    sm_put_u32(wr, (u32)c->nactions);
    for (s32 i = 0; i < c->nactions; i++) {
        sm_put_u32(wr, c->actions[i].clip);
        sm_put_u32(wr, c->actions[i].clip_parts);
        sm_put_u32(wr, c->actions[i].script);
        sm_put_u32(wr, c->actions[i].flags);
        sm_put_u8(wr, c->actions[i].blend);
    }
    const Skeleton *sk = &c->skel;
    sm_put_u16(wr, sk->njoints);
    for (u16 j = 0; j < sk->njoints; j++) {
        sm_put_u16(wr, (u16)sk->parent[j]);
        const Vec3 *v[3] = { &sk->rest_translate[j], &sk->rest_rotate[j], &sk->rest_scale[j] };
        for (int k = 0; k < 3; k++) {
            sm_put_f32(wr, v[k]->x);
            sm_put_f32(wr, v[k]->y);
            sm_put_f32(wr, v[k]->z);
        }
        sm_put_u32(wr, sk->flags[j]);
    }
    sm_put_u16(wr, (u16)c->si.transn);
    sm_put_u16(wr, (u16)c->si.transn2);
    sm_put_u16(wr, (u16)c->si.inv_scale_joint);
    sm_put_f32(wr, c->si.model_scaling);
    for (int i = 0; i < 6; i++) sm_put_u16(wr, (u16)c->ecb_bones[i]);
    sm_put_f32(wr, c->ecb_side_y);
    sm_put_f32(wr, c->ledge_snap_x);
    sm_put_f32(wr, c->ledge_snap_y);
    sm_put_f32(wr, c->ledge_snap_h);
    sm_put_f32(wr, c->push_box.x);
    sm_put_f32(wr, c->push_box.y);
    sm_put_u32(wr, c->wait_anims);
    sm_put_u32(wr, c->squat_wait_anims);
    sm_put_u8(wr, c->nhurt);
    for (u32 i = 0; i < c->nhurt; i++) {
        const MeleeHurtDesc *d = &c->hurt[i];
        sm_put_u16(wr, (u16)d->joint);
        sm_put_u8(wr, d->height);
        sm_put_u8(wr, d->grabbable);
        const Vec3 *v[2] = { &d->a, &d->b };
        for (int k = 0; k < 2; k++) {
            sm_put_f32(wr, v[k]->x);
            sm_put_f32(wr, v[k]->y);
            sm_put_f32(wr, v[k]->z);
        }
        sm_put_f32(wr, d->radius);
    }
    for (int i = 0; i < MELEE_PARTS; i++) sm_put_u16(wr, (u16)c->part_joint[i]);
    sm_put_u16(wr, (u16)c->shield_joint);
    sm_put_u16(wr, (u16)c->thrown_joint);
    sm_put_u8(wr, c->item_part);
    sm_put_u8(wr, c->head_part);
    for (int i = 0; i < 12; i++) sm_put_f32(wr, c->pickup[i]);
    sm_put_f32(wr, c->thrown_radius);
    sm_put_u16(wr, c->guard_pose_first);
    sm_put_u16(wr, c->guard_pose_n);
    for (u32 j = 0; j < c->guard_pose_n; j++) {
        const Vec3 *v[3] = { &c->guard_t[j], &c->guard_r[j], &c->guard_s[j] };
        for (int k = 0; k < 3; k++) {
            sm_put_f32(wr, v[k]->x);
            sm_put_f32(wr, v[k]->y);
            sm_put_f32(wr, v[k]->z);
        }
    }
    for (int k = 0; k < 2; k++) {
        sm_put_u16(wr, c->aux_pose[k].first);
        sm_put_u16(wr, c->aux_pose[k].n);
        for (u32 j = 0; j < c->aux_pose[k].n; j++) {
            const Vec3 *v[3] = { &c->aux_pose[k].t[j], &c->aux_pose[k].r[j], &c->aux_pose[k].s[j] };
            for (int q = 0; q < 3; q++) {
                sm_put_f32(wr, v[q]->x);
                sm_put_f32(wr, v[q]->y);
                sm_put_f32(wr, v[q]->z);
            }
        }
    }
    melee_dyn_save(&c->dyn, wr);
    sm_put_u32(wr, c->ext_attr);
    sm_put_u32(wr, c->narticles);
    for (u32 i = 0; i < c->narticles; i++) {
        const MeleeArticle *ar = &c->articles[i];
        sm_put_u32(wr, (u32)ar->kind);
        sm_put_u32(wr, ar->article);
        sm_put_u32(wr, ar->common);
        sm_put_u32(wr, ar->special);
        for (int k = 0; k < MELEE_ITEM_STATES; k++) {
            sm_put_u32(wr, ar->script[k]);
            sm_put_u8(wr, ar->has_anim[k]);
        }
        const Vec3 *v[5] = { &ar->root_r, &ar->root_s, &ar->j1_t, &ar->j1_r, &ar->j1_s };
        for (int k = 0; k < 5; k++) {
            sm_put_f32(wr, v[k]->x);
            sm_put_f32(wr, v[k]->y);
            sm_put_f32(wr, v[k]->z);
        }
        sm_put_f32(wr, ar->scl);
    }
    sm_put_u32(wr, c->sfx);
    sm_put_u32(wr, c->hand_pose);
    sm_put_u32(wr, c->opt_parts);
    sm_put_u32(wr, c->items_tab);
    sm_put_u32(wr, c->leg_ik);
    sm_put_u32(wr, (u32)(s32)c->opt_att_part);
    sm_put_u32(wr, (u32)(s32)c->opt_att_parent);
    sm_put_f32(wr, c->opt_att_t.x);
    sm_put_f32(wr, c->opt_att_t.y);
    sm_put_f32(wr, c->opt_att_t.z);
    const Vec3 *ov[2] = { &c->opt_att_r, &c->opt_att_s };
    for (int k = 0; k < 2; k++) {
        sm_put_f32(wr, ov[k]->x);
        sm_put_f32(wr, ov[k]->y);
        sm_put_f32(wr, ov[k]->z);
    }
}

static void char_free(CharData *cd)
{
    MeleeChar *c = (MeleeChar *)cd;
    free(c->actions);
    free((void *)c->skel.parent);
    free((void *)c->skel.rest_translate);
    free((void *)c->skel.rest_rotate);
    free((void *)c->skel.rest_scale);
    free((void *)c->skel.flags);
    free(c->guard_t);
    free(c->guard_r);
    free(c->guard_s);
    for (int k = 0; k < 2; k++) {
        free(c->aux_pose[k].t);
        free(c->aux_pose[k].r);
        free(c->aux_pose[k].s);
    }
    free(c);
}

static const MeleeAction *action(const MeleeChar *c, s32 anim_id)
{
    return (anim_id >= 0 && anim_id < c->nactions) ? &c->actions[anim_id] : NULL;
}

f32 melee_action_length(const World *w, const MeleeChar *c, s32 anim_id)
{
    const MeleeAction *a = action(c, anim_id);
    const Clip *clip = a ? world_clip(w, a->clip) : NULL;
    return clip ? clip->length : 0.0F;
}

// --- animation (ref: ftanim.c) ----------------------------------------------------------------

// x594 bits (Fighter.x594_b0..b7 are the top byte, b0 = bit 31)
#define AF_TRANSN (1u << 31)     // x594_b0: TransN is root motion
#define AF_LOOP (1u << 30)       // x594_b1_loop
#define AF_FRAME_ACC (1u << 29)  // x594_b2: frame_count keeps growing across loops
#define AF_TRANSN2 (1u << 26)    // x594_b5
#define AF_SCALE_ATTR (1u << 25) // x594_b6: TransN scaled by the attribute, not the model scale

static inline MeleeAnimPlayer *main_player(Entity *e) { return &melee_ext(e)->player[0]; }
static inline MeleeAnimPlayer *anim_player(Entity *e) { return &melee_ext(e)->player[1]; }

// ref: ftcommon.c:ftCommon_GetModelScale (Fighter.x34_scale.y is 1: no size changes yet)
static f32 model_scale(const World *w, const Entity *e) { return 1.0F * ATTR(w, e, model_scaling); }

// ref: ftanim.c:ftAnim_8006F3DC
static f32 anim_player_frame(const Entity *e)
{
    const MeleeExt *x = melee_cext(e);
    return x->blend_frames == 0.0F ? x->player[0].frame : x->player[1].frame;
}

bool melee_anim_remaining(const Entity *e)
{
    const MeleeExt *x = melee_cext(e);
    const MeleeAnimPlayer *p = x->blend_frames == 0.0F ? &x->player[0] : &x->player[1];
    return p->active && !p->no_anim;
}

// Split matches (melee_split.c, research/crossgame.md §18.3): the animation steps (mskel_step's: the first play
// holds, then the frame adds the rate) until the frame reaches `target` or the animation's end; 0 when it has none
// left.
s32 melee_split_anim_steps(const Entity *e, f32 target)
{
    const MeleeExt *x = melee_cext(e);
    const MeleeAnimPlayer *p = x->blend_frames == 0.0F ? &x->player[0] : &x->player[1];
    if (!p->active || p->no_anim) return 0;
    if (!p->loop && p->end < target) target = p->end;
    if (p->rate <= 0.0F) return 4096;
    f32 f = p->frame;
    bool first = p->first_play != 0;
    s32 k = 0;
    do {
        if (first) first = false;
        else f += p->rate;
        k++;
    } while (f < target && k < 4096);
    return k;
}

// ... and the playing animation set to reach `target` (or its end) in exactly n steps: half a step short of n
// steps at its rate, slowed when that is fewer than n frames away.
void melee_split_anim_left(Entity *e, f32 target, s32 n)
{
    MeleeExt *x = melee_ext(e);
    MeleeAnimPlayer *p = x->blend_frames == 0.0F ? &x->player[0] : &x->player[1];
    if (!p->active) return;
    if (!p->loop && p->end < target) target = p->end;
    f32 rate = p->rate > 0.0F ? p->rate : 1.0F, half = (f32)(n < 1 ? 1 : n) - 0.5F;
    if (half * rate > target) rate = target / half;
    f32 f = target - half * rate;
    p->frame = f < 0.0F ? 0.0F : f;
    p->first_play = 0;
    p->no_anim = 0;
    melee_set_anim_rate(e, rate);
    x->anim_frame = p->frame;
}

f32 melee_anim_end(const Entity *e)
{
    const MeleeExt *x = melee_cext(e);
    const MeleeAnimPlayer *p = x->blend_frames == 0.0F ? &x->player[0] : &x->player[1];
    return p->active ? p->end : 0.0F;
}

// ref: ftanim.c:ftAnim_8006E054 — the animation step with TransN read out as root motion and
// zeroed in the pose.
static void step_transn(const World *w, Entity *e, MeleeAnimPlayer *p, BonePose *b)
{
    MeleeExt *x = melee_ext(e);
    const MeleeChar *c = melee_char(w, e);
    mskel_step(p, world_clip(w, p->clip), b, c->part_joint);
    if (c->si.transn < 0) return;
    BonePose *tn = &b[c->si.transn];
    x->transn_prev = x->transn_pos;
    f32 sc = (x->anim_flags & AF_SCALE_ATTR) ? ATTR(w, e, model_scaling) : model_scale(w, e);
    x->transn_pos = v3(tn->t.x * sc, tn->t.y * sc, tn->t.z * sc);
    x->transn_off_prev = x->transn_off;
    x->transn_off = v3_sub(x->transn_pos, x->transn_prev);
    tn->t = v3(0.0F, 0.0F, 0.0F);
}

// The animation skeleton's joints a hand pose holds keep their values through a write to it (ftanim.c skips
// flags_b5 parts when it sets or runs an animation there): a copy first (melee_hand_keep_target after)
static bool target_save(const World *w, const Entity *e, BonePose *buf)
{
    if (!melee_hand_holds(e)) return false;
    const MeleeChar *c = melee_char(w, e);
    if (c->skel.njoints > SM_MAX_BONES) return false;
    memcpy(buf, e->pose.target, sizeof(BonePose) * c->skel.njoints);
    return true;
}

// ref: ftanim.c:ftAnim_8006E9B4
static void anim_update(const World *w, Entity *e)
{
    MeleeExt *x = melee_ext(e);
    const MeleeChar *c = melee_char(w, e);
    if (x->anim_id == -1) return;
    melee_leg_ik_restore(e);
    if (x->blend_frames == 0.0F) {
        for (u16 j = 0; j < c->skel.njoints; j++) e->pose.bone[j].flags &= ~(u32)SM_BONE_QUAT;
        if (x->anim_flags & AF_TRANSN) step_transn(w, e, main_player(e), e->pose.bone);
        else mskel_step(main_player(e), world_clip(w, main_player(e)->clip), e->pose.bone, c->part_joint);
    } else {
        f32 rate = anim_player(e)->active ? anim_player(e)->rate : 0.0F; // lbGetJObjFramerate
        f32 wt, winv;
        x->blend_frame += rate;
        if (x->blend_frames <= x->blend_frame) {
            x->blend_frame = x->blend_frames;
            wt = 1.0F;
            winv = 0.0F;
        } else {
            f32 remaining = x->blend_frames - x->blend_frame;
            wt = rate / (rate + remaining);
            winv = 1.0F - wt;
        }
        mskel_step(main_player(e), world_clip(w, main_player(e)->clip), e->pose.bone, c->part_joint);
        BonePose keep[SM_MAX_BONES];
        bool held = target_save(w, e, keep);
        if (x->anim_flags & AF_TRANSN) step_transn(w, e, anim_player(e), e->pose.target);
        else mskel_step(anim_player(e), world_clip(w, anim_player(e)->clip), e->pose.target, c->part_joint);
        if (held) melee_hand_keep_target(w, e, keep);
        if (winv != 0.0F) mskel_blend(&c->si, e->pose.bone, e->pose.target, wt, winv);
        else mskel_copy(&c->si, e->pose.bone, e->pose.target);
    }
    if (x->anim_flags & AF_FRAME_ACC) {
        if (anim_player_frame(e) < x->anim_frame) x->frame_acc += x->anim_frame + x->anim_rate;
    }
    x->anim_frame = anim_player_frame(e);
    melee_hand_pose_apply(w, e);   // a held item's grip (melee_helditem.c)
}

// ref: ftaction.c:ftAction_80073240 (normal), 80073354 (fast-forward: fast_forward set on the
// thread by the caller)
static void script_step_main(World *w, Entity *e)
{
    MeleeExt *x = melee_ext(e);
    script_step(w, e, &e->scripts[0], x->anim_rate, x->anim_frame + x->frame_acc);
}

void melee_anim_step(World *w, Entity *e)
{
    anim_update(w, e);
    script_step_main(w, e);
    // ftAnim_800707B0 (part animations): presentation
    melee_catch_anim_pinned(w, e);   // ftCo_800DB500
}

// ref: ftanim.c:ftAnim_8006EBE8
static void anim_setup(const World *w, Entity *e, ClipId clip, f32 start, f32 rate, f32 blend, bool parts)
{
    MeleeExt *x = melee_ext(e);
    const MeleeChar *c = melee_char(w, e);
    bool loop = (x->anim_flags & AF_LOOP) != 0;
    melee_leg_ik_restore(e);
    mskel_detach(main_player(e));
    mskel_detach(anim_player(e));
    if (blend == 0.0F) {
        mskel_reset(&c->si, e->pose.bone);
        mskel_attach(main_player(e), e->pose.bone, &c->skel, clip, world_clip(w, clip), start, rate, loop, parts, c->part_joint);
    } else {
        BonePose keep[SM_MAX_BONES];
        bool held = target_save(w, e, keep);
        mskel_reset(&c->si, e->pose.target);
        mskel_attach(anim_player(e), e->pose.target, &c->skel, clip, world_clip(w, clip), start, rate, loop, parts, c->part_joint);
        if (held) melee_hand_keep_target(w, e, keep);
    }
    x->blend_frames = blend;
    x->blend_frame = 0.0F;
}

void melee_set_anim_rate(Entity *e, f32 rate)
{
    // ref: ftanim.c:ftAnim_SetAnimRate / ftAnim_8006F0FC (the FreezeState branch is not used by
    // the movement states)
    MeleeExt *x = melee_ext(e);
    main_player(e)->rate = rate;
    anim_player(e)->rate = rate;
    x->anim_rate = rate;
}

void melee_anim_target(World *w, Entity *e, s32 anim_id, f32 frame, f32 rate)
{
    const MeleeChar *c = melee_char(w, e);
    const MeleeAction *a = action(c, anim_id);
    mskel_detach(anim_player(e));
    mskel_reset(&c->si, e->pose.target);
    if (!a || !a->clip) return;
    mskel_attach(anim_player(e), e->pose.target, &c->skel, a->clip, world_clip(w, a->clip), frame, rate,
                 (a->flags & AF_LOOP) != 0, false, c->part_joint);
}

void melee_target_apply(World *w, Entity *e)
{
    mskel_step(anim_player(e), world_clip(w, anim_player(e)->clip), e->pose.target, melee_char(w, e)->part_joint);
}

void melee_blend_target(World *w, Entity *e, f32 wt, bool step)
{
    const MeleeChar *c = melee_char(w, e);
    if (step) mskel_step(anim_player(e), world_clip(w, anim_player(e)->clip), e->pose.target, c->part_joint);
    if (wt != 1.0F) mskel_blend(&c->si, e->pose.bone, e->pose.target, wt, 1.0F - wt);
    else mskel_copy(&c->si, e->pose.bone, e->pose.target);
}

// --- motion-state entry -----------------------------------------------------------------------

static void start_script(Entity *e, ScriptId s, f32 timer_start, bool ff)
{
    for (int i = 0; i < SM_SCRIPT_THREADS; i++) memset(&e->scripts[i], 0, sizeof e->scripts[i]);
    // Melee's entry timer is -anim_start (0 when starting at frame 0).
    if (s) script_start(&e->scripts[0], s, 0.0F, timer_start, ff);
}

void melee_change_motion(World *w, Entity *e, s32 msid, u32 mflags, f32 anim_start, f32 anim_speed, f32 anim_blend)
{
    melee_change_motion_src(w, e, msid, mflags, anim_start, anim_speed, anim_blend, NULL);
}

void melee_change_motion_src(World *w, Entity *e, s32 msid, u32 mflags, f32 anim_start, f32 anim_speed,
                             f32 anim_blend, const Entity *owner)
{
    // a hybrid's active body entering a state another of its bodies owns: dropped, that body enters it itself
    // (melee_hybrid.h, research/crossgame.md §19)
    if (w->hybrid.on && melee_hybrid_motion(w, e, msid)) return;
    MeleeExt *x = melee_ext(e);
    const MeleeChar *c = melee_char(w, e);
    // arg3 (a thrower): the subaction, animation and script are the thrower's (ftData_80085CD8). A thrower
    // of another kind plays its FigaTree on the victim through both kinds' parts tables (ftAnim_8006FCE4):
    // the thrower's parts clip, remapped through the victim's part_joint (melee_skel.c).
    bool parts = false;
    if (owner) {
        const MeleeChar *oc = melee_char(w, owner);
        const MeleeStateDef *od = melee_state_def_for(w, e, msid);
        const MeleeAction *oa = od && od->anim_id >= 0 ? action(oc, od->anim_id) : NULL;
        if (oc->base.kind == c->base.kind) {
            c = oc;
        } else if (oa && oa->clip_parts) {
            c = oc;
            parts = true;
        } else if (sim_warn_once(w, MELEE_WARN_FEATURE | MELEE_FEATURE_THROWN_ANIM)) {
            fprintf(stderr, "melee: a thrower's animation has no parts clip; the victim's own stands in\n");
        }
    }
    const MeleeStateDef *def = melee_state_def_for(w, e, msid);
    x->h.pose_moved = 1;   // hurt capsules computed lazily from here take the new pose
    e->pose.bone[0].t = e->posture.pos;   // ref: Fighter_ChangeMotionState: HSD_JObjSetTranslate(jobj, &cur_pos)
    if (!def) {
        if (sim_warn_once(w, MELEE_WARN_STATE | (u32)msid))
            fprintf(stderr, "melee: motion state %d not implemented; holding the previous one\n", msid);
        return;
    }
    sm_enter(e, &def->base);
    if (sm_param_on) melee_lab_motion(w, e, def);      // lab mode's chart: the action entered (presentation only, sm_param.h)
    x->facing_prev = e->posture.facing;                // facing_dir1
    if (e->situation == SM_GROUND) {                   // Peach's float comes back on the ground
        x->air_item_used = 0;                          // x2224_b1: the air catch is back
        const MeleeSpecials *sp = melee_specials(w, e);
        if (sp && sp->on_ground_motion) sp->on_ground_motion(w, e);
    }
    {
        const MeleeSpecials *sp = melee_specials(w, e);
        if (sp && sp->on_motion) sp->on_motion(w, e, mflags);
    }
    melee_hit_change_motion(w, e, msid, mflags, def->move_id);
    melee_hand_motion_change(e);   // ftAnim_80070F28 / 80070E74: a held item's grip (melee_helditem.c)
    melee_sfx_motion_change(w, e, mflags);
    melee_gfx_motion(w, e, mflags, msid);   // its state-bound effects and sword trail (melee_effect.h)
    x->cliff_hold = 0;                                 // x221D_b7, x221D_b5
    x->invisible = 0;                                  // Fighter_ChangeMotionState: invisible = false
    x->h.turbo_conn = 0;                               // (Turbo Mode: the next move has not connected)
    if (!(mflags & MF_SKIP_ITEM_VIS)) x->item_hidden = 0;    // x221E_b3 = 1
    else if (x->item_hidden) melee_hand_item_vis(w, e, false);   // ftCommon_8007F578: the hand lets go again
    x->no_push = 0;
    e->coll.ignore_line = -1;                          // mpClearFloorSkip
    if (!(mflags & MF_KEEP_FASTFALL)) e->fighter.fastfall = false;
    if (!(mflags & MF_KEEP_IK)) x->ik_flags = 0;
    melee_leg_ik_restore(e);   // (TopN's rotation below marks every joint's matrix dirty)
    // ftPartSetRotX/Y/Z(fp, 0, ...): TopN faces the fighter's direction
    e->pose.bone[0].r[0] = 0.0F;
    e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)e->posture.facing);
    e->pose.bone[0].r[2] = 0.0F;

    // ref: Fighter_ChangeMotionState: without Ft_MF_SkipModel a changed model selection goes back to the defaults
    // (ftParts_80074A8C); with it the last motion's variants carry on (Kirby's open head through the inhale's motions)
    if (!(mflags & MF_SKIP_MODEL) && x->model_changed) x->model_set = 0, x->model_changed = 0;

    bool had_root_motion = (x->anim_flags & (AF_TRANSN | AF_TRANSN2)) != 0;
    // x596_bits.x7 is read from the previous animation's flags (bits 8..6): a joint that snaps to
    // the new animation instead of blending (Turn and TurnRun name YRotN).
    s32 snap_joint = (s32)((x->anim_flags >> 6) & 7);
    x->anim_id = def->anim_id;
    x->anim_rate = anim_speed;
    x->anim_frame = anim_start - x->anim_rate;
    x->frame_acc = 0.0F;

    if (x->anim_id >= 0 && (mflags & MF_SKIP_ANIM)) {
        // x594 takes the motion's animation flags and the dynamics switch on them before the
        // skipped animation clears both (ftCo_8009E7B4 comes before the Ft_MF_SkipAnim test)
        const MeleeAction *sa = action(c, x->anim_id);
        if (sa) {
            x->anim_flags = sa->flags;
            melee_dyn_motion(w, e);
        }
    }
    const MeleeAction *a = (x->anim_id >= 0 && !(mflags & MF_SKIP_ANIM)) ? action(c, x->anim_id) : NULL;
    if (a) {
        f32 blend = anim_blend == -1.0F ? 0.0F : anim_blend != 0.0F ? anim_blend : (f32)a->blend;
        x->anim_flags = a->flags;
        melee_dyn_motion(w, e);   // ftCo_8009E7B4, before the animation attaches
        if ((x->anim_flags & AF_TRANSN2) && sim_warn_once(w, MELEE_WARN_FEATURE | MELEE_FEATURE_TRANSN2))
            fprintf(stderr, "melee: TransN2 root motion (x594_b5) not implemented\n");
        f32 timer;
        if (anim_start != 0.0F) {
            if (a->clip) anim_setup(w, e, parts ? a->clip_parts : a->clip, anim_start - anim_speed, anim_speed, blend, parts);
            anim_update(w, e);
            if (x->anim_flags & AF_TRANSN) {
                x->transn_off_prev = x->transn_off = v3(0.0F, 0.0F, 0.0F);
                x->transn_prev = x->transn_pos;
            }
            timer = anim_start;
        } else {
            if (a->clip) anim_setup(w, e, parts ? a->clip_parts : a->clip, anim_start, anim_speed, blend, parts);
            timer = 0.0F;
        }
        start_script(e, a->script, timer, anim_start != 0.0F);
        anim_update(w, e);
        if (snap_joint != 0 && a->blend != 0) {
            // HSD_JObjGetRotation + ftParts_JObjSetRotation: the values are copied as they are and
            // read as Euler angles.
            BonePose *dst = &e->pose.bone[snap_joint];
            const BonePose *src = &e->pose.target[snap_joint];
            dst->t = src->t;
            for (int i = 0; i < 4; i++) dst->r[i] = src->r[i];
            dst->flags &= ~(u32)SM_BONE_QUAT;
        }
        if (x->anim_flags & AF_TRANSN) {
            if (anim_start == 0.0F) {
                x->transn_off_prev = x->transn_off = v3(0.0F, 0.0F, 0.0F);
                x->transn_prev = x->transn_pos;
            } else if (!(mflags & MF_SKIP_ANIM_VEL) && e->situation == SM_GROUND) {
                f32 v = x->transn_off.z * (f32)e->posture.facing;
                e->kin.ch[KIN_SELF].x = v;
                e->kin.ch[KIN_SELF_GROUND].x = v;
            }
        }
        // Ft_MF_UpdateCmd: ftAction_8007349C steps the script's flow and skips every fighter
        // command, from any start frame
        u32 kept_flags[4];
        memcpy(kept_flags, e->sm.script_flags, sizeof kept_flags);
        if (mflags & MF_UPDATE_CMD) {
            e->scripts[0].fast_forward = true;
            x->ff_flow_only = 1;
        }
        script_step_main(w, e);
        // ftAction_8007349C runs the flow commands only (Command_Execute, id < 10); the fighter commands, the
        // script's flag setting (command 0x13, cmd_vars) among them, are skipped
        if (x->ff_flow_only) memcpy(e->sm.script_flags, kept_flags, sizeof kept_flags);
        e->scripts[0].fast_forward = false;
        x->ff_flow_only = 0;
    } else {
        x->anim_id = -1;
        x->anim_flags = 0;
        mskel_detach(main_player(e));
        mskel_detach(anim_player(e));
        start_script(e, 0, 0.0F, false);
        x->blend_frames = 0.0F;
        x->blend_frame = 0.0F;
    }
    // ref: Fighter_ChangeMotionState: leaving root motion clamps ground speed to run speed.
    if (had_root_motion && !(x->anim_flags & AF_TRANSN)) {
        f32 max = ATTR(w, e, dash_max_velocity), *gv = &e->kin.ch[KIN_SELF_GROUND].x;
        if (*gv < -max) *gv = -max;
        else if (*gv > max) *gv = max;
    }
}

// ref: ftwaitanim.c:ftCo_8008A6D8
void melee_restart_anim(World *w, Entity *e, s32 anim_id)
{
    MeleeExt *x = melee_ext(e);
    const MeleeAction *a = action(melee_char(w, e), anim_id);
    if (!a) return;
    x->h.pose_moved = 1;
    x->anim_id = anim_id;
    start_script(e, a->script, 0.0F, false);
    if (a->clip) {
        x->anim_flags = a->flags;
        melee_dyn_motion(w, e);
        anim_setup(w, e, a->clip, 0.0F, 1.0F, (f32)a->blend, false);
    }
    melee_anim_step(w, e);
}

// --- script ops -------------------------------------------------------------------------------

// The script's model commands (ref: ftaction.c:ftAction_80071D40 / 80071D94 / 80071DCC): 1F picks model idx's variant
// (ftParts_80074B0C), 20 puts every model back to its default (ftParts_80074A8C), 21 hides every one (ftParts_80074ACC). The
// last two clear x221D_b2: a motion change after 21 leaves the models hidden.
static void melee_model_op(MeleeExt *x, u32 raw)
{
    u32 c = raw >> 26;
    if (c == 0x1F) {   // set_dobj_flags: idx s7 (bits 25..19), value s19
        s32 idx = (s32)(raw << 6) >> 25, val = (s32)(raw << 13) >> 13;
        if (idx < 0 || idx >= MELEE_FT_MODELS) return;
        if ((x->model_set >> idx & 1u) && x->model_idx[idx] == val) return;
        x->model_set = (u16)(x->model_set | 1u << idx);
        x->model_idx[idx] = (s8)val;
        x->model_changed = 1;
    } else if (c == 0x20) {
        x->model_set = 0, x->model_changed = 0;
    } else {
        x->model_set = (u16)((1u << MELEE_FT_MODELS) - 1u), x->model_changed = 0;
        memset(x->model_idx, -1, sizeof x->model_idx);
    }
}

static void script_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs)
{
    if (e->kind == SM_KIND_ARTICLE) {
        melee_item_script_op(w, e, op, args, nargs);
        return;
    }
    MeleeExt *x = melee_ext(e);
    if (e->scripts[0].fast_forward && (x->ff_flow_only || !melee_sop_runs_in_ff(op, args))) return;
    switch (op) {
    case MELEE_SOP_IASA: // ref: ftaction.c:ftAction_80071950
        x->allow_interrupt = 1;
        break;
    case MELEE_SOP_GROUND_AIR: // ref: ftaction.c:ftAction_80071998
        if (nargs < 1) break;
        melee_script_ground_air(w, e, (s32)args[0]);
        break;
    case MELEE_SOP_VISIBILITY: // ref: ftaction.c:ftAction_80071F34 -> ftCommon_8007F5CC: the held item drawn or not
        // (what 1, x221E_b4, and 2, x221E_b5, the accessories' and the fighter's own, are not kept: no reader yet)
        if (nargs >= 2 && args[0] == 0) {
            bool shown = args[1] != 0;
            if (shown == (x->item_hidden != 0)) melee_hand_item_vis(w, e, shown);   // (only with a held item)
            x->item_hidden = shown ? 0 : 1;
        }
        break;
    case MELEE_SOP_JOINT_FLAGS: // ref: ft_0899.c:ft_8008A1B8 (bits 1 and 2 the legs' IK, 4 TopN's tilt on slopes)
        if (nargs < 1) break;
        x->ik_flags = (u16)args[0];
        if (!(args[0] & 4)) e->pose.bone[0].r[0] = 0.0F;
        break;
    case MELEE_SOP_COSMETIC: // effects, sounds, rumble: out of the sim as events (sm_sim.h)
        if (nargs >= 1 && (args[0] >> 26) >= 0x1F && (args[0] >> 26) <= 0x21) melee_model_op(x, args[0]);
        // the sound commands resolve their picks first (melee_sound.c); the rest go out raw. The
        // footstep and landing commands' effect (the floor's material picks it) goes out as its own
        // event: its first word and the floor (melee_effect.h)
        if (nargs >= 1 && ((args[0] >> 26) == 0x36 || (args[0] >> 26) == 0x37) && melee_gfx_live(w)) {
            u32 st[2] = { args[0], (e->coll.floor_material & 0xFFu) | (e->situation == SM_GROUND ? 0x100u : 0u) };
            sim_emit(w, e, args[0] >> 26, st, 2);
        }
        if (nargs >= 1 && !melee_sfx_script_op(w, e, args[0] >> 26, args, nargs)) sim_emit(w, e, args[0] >> 26, args, nargs);
        break;
    default:
        // hitboxes, hurtbox states, throw flags (melee_hit.c); visibility and part animations are
        // presentation
        if (!melee_hit_script_op(w, e, op, args, nargs)) {
            const MeleeSpecials *sp = melee_specials(w, e);
            if (sp && sp->script_op) sp->script_op(w, e, op, args, nargs);
        }
        break;
    }
}

// --- input (ref: controller.c:HSD_PadRenewMasterStatus, fighter.c:Fighter_procInput) -----------

enum {
    PAD_DLEFT = 1 << 0, PAD_DRIGHT = 1 << 1, PAD_DDOWN = 1 << 2, PAD_DUP = 1 << 3, PAD_Z = 1 << 4, PAD_R = 1 << 5,
    PAD_L = 1 << 6, PAD_A = 1 << 8, PAD_B = 1 << 9, PAD_X = 1 << 10, PAD_Y = 1 << 11, PAD_START = 1 << 12,
    PAD_LR = (s32)(1u << 31),
};

typedef struct PadStatus { u32 button; f32 lx, ly, cx, cy, l, r; } PadStatus;

// ref: controller.c:HSD_PadClampCheck3 with Melee's settings (gmmain.c: shift 1, max 80, min 0)
static void clamp_stick(s8 *x, s8 *y)
{
    f32 fx = (f32)*x, fy = (f32)*y;
    f32 r = sm_sqrtf(fx * fx + fy * fy);
    if (r > 80.0F) {
        *x = (s8)((fx * 80.0F) / r);
        *y = (s8)((fy * 80.0F) / r);
    }
}

// ref: controller.c:HSD_PadADConvertCheck1 (threshold 30, angle 0): stick direction bits
static u32 stick_dirs(s8 x, s8 y, u32 up, u32 down, u32 left, u32 right)
{
    f32 fx = (f32)x, fy = (f32)y;
    f32 r = sm_sqrtf(fx * fx + fy * fy);
    if (r < 30.0F) return 0;
    f32 a = (sm_absf(fx) == 0.0F) ? (f32)(y >= 0 ? 1.5707963267948966 : -1.5707963267948966) : melee_atan2f(fy, fx);
    f64 ad = (f64)a;
    u32 b = 0;
    if (ad < -2.356194490192345) b |= left;
    if (ad >= -2.356194490192345 && ad <= -0.7853981633974483) b |= down;
    if (ad > -0.7853981633974483 && ad < 0.7853981633974483) b |= right;
    if (ad >= 0.7853981633974483 && ad <= 2.356194490192345) b |= up;
    if (ad > 2.356194490192345) b |= left;
    return b;
}

static PadStatus pad_read(const InputRaw *raw)
{
    PadStatus p;
    u32 b = 0, sb = raw->buttons;
    if (sb & SM_BTN_A) b |= PAD_A;
    if (sb & SM_BTN_B) b |= PAD_B;
    if (sb & SM_BTN_X) b |= PAD_X;
    if (sb & SM_BTN_Y) b |= PAD_Y;
    if (sb & SM_BTN_Z) b |= PAD_Z;
    if (sb & SM_BTN_R) b |= PAD_R;
    if (sb & SM_BTN_L) b |= PAD_L;
    if (sb & SM_BTN_START) b |= PAD_START;
    if (sb & SM_BTN_DU) b |= PAD_DUP;
    if (sb & SM_BTN_DD) b |= PAD_DDOWN;
    s8 sx = (s8)raw->stick_x, sy = (s8)raw->stick_y, cx = (s8)raw->cstick_x, cy = (s8)raw->cstick_y;
    clamp_stick(&sx, &sy);
    clamp_stick(&cx, &cy);
    u8 l = raw->l_analog > 140 ? 140 : raw->l_analog, r = raw->r_analog > 140 ? 140 : raw->r_analog;
    b |= stick_dirs(sx, sy, 0x10000, 0x20000, 0x40000, 0x80000);
    b |= stick_dirs(cx, cy, 0x100000, 0x200000, 0x400000, 0x800000);
    p.button = b;
    p.lx = (f32)sx / 80.0F;
    p.ly = (f32)sy / 80.0F;
    p.cx = (f32)cx / 80.0F;
    p.cy = (f32)cy / 80.0F;
    p.l = (f32)l / 140.0F;
    p.r = (f32)r / 140.0F;
    return p;
}

static void timer_inc(u8 *t) { if (*t < 254) (*t)++; }

// Frames since an axis crossed the smash threshold (ref: Fighter_procInput active_timer).
static void axis_timer(f32 now, f32 prev, f32 th, u8 *timer)
{
    if (now >= th) {
        if (prev >= th) timer_inc(timer);
        else *timer = 0;
    } else if (now <= -th) {
        if (prev <= -th) timer_inc(timer);
        else *timer = 0;
    } else {
        *timer = 254;
    }
}

static void input_reset(MeleeInput *in)
{
    // ref: fighter.c:Fighter_UnkInitLoad_80068914_Inner1
    for (int i = 0; i < 2; i++) in->lstick[i][0] = in->lstick[i][1] = in->cstick[i][0] = in->cstick[i][1] = 0.0F;
    in->trigger[0] = in->trigger[1] = 0.0F;
    in->held[0] = in->held[1] = in->pressed = in->released = 0;
    in->timer_lx = in->timer_ly = in->timer_trig = 254;
    memset(in->since, 255, sizeof in->since);
    in->prev_a = in->prev_lr = 255;
    memset(in->since_sp, 255, sizeof in->since_sp);   // x685..x689, x68A, x68B
    in->prev_jump = in->prev_hi = 255;
    in->dur_lx = 254;
    in->sticky_lx = in->sticky_ly = 254;
}

static void input_latch(const World *w, Entity *e)
{
    MeleeInput *in = &melee_ext(e)->in;
    if (!in->has_prev) {
        in->lstick[1][0] = in->lstick[2][0]; in->lstick[1][1] = in->lstick[2][1];
        in->cstick[1][0] = in->cstick[2][0]; in->cstick[1][1] = in->cstick[2][1];
        in->trigger[1] = in->trigger[2];
        in->held[1] = in->held[2];
        in->has_prev = 1;
    } else {
        in->lstick[1][0] = in->lstick[0][0]; in->lstick[1][1] = in->lstick[0][1];
        in->cstick[1][0] = in->cstick[0][0]; in->cstick[1][1] = in->cstick[0][1];
        in->trigger[1] = in->trigger[0];
        in->held[1] = in->held[0];
    }
    PadStatus pad;
    if (melee_follows(e)) {
        // a CPU fighter's pad (fighter.c:Fighter_procInput, ftCo_IsCpuControlled): a partner's
        melee_follow_pad(e, &pad.lx, &pad.ly, &pad.cx, &pad.cy, &pad.l, &pad.r, &pad.button);
    } else {
        pad = pad_read(&e->input.raw);
    }
    in->lstick[0][0] = pad.lx;
    in->lstick[0][1] = pad.ly;
    in->cstick[0][0] = pad.cx;
    in->cstick[0][1] = pad.cy;
    in->trigger[0] = pad.l > pad.r ? pad.l : pad.r;
    if (sm_absf(in->lstick[0][0]) <= CD(w, horizontal_stick_deadzone)) in->lstick[0][0] = 0.0F;
    if (sm_absf(in->lstick[0][1]) <= CD(w, vertical_stick_deadzone)) in->lstick[0][1] = 0.0F;
    if (sm_absf(in->cstick[0][0]) <= CD(w, horizontal_stick_deadzone)) in->cstick[0][0] = 0.0F;
    if (sm_absf(in->cstick[0][1]) <= CD(w, vertical_stick_deadzone)) in->cstick[0][1] = 0.0F;
    if (in->trigger[0] <= CD(w, analog_shoulder_deadzone)) in->trigger[0] = 0.0F;
    u32 held = pad.button;
    if (held & (PAD_L | PAD_R)) {
        held |= (u32)PAD_LR;
        in->trigger[0] = 1.0F;
    } else if (in->trigger[0] != 0.0F) {
        held |= (u32)PAD_LR;
    }
    if (held & PAD_Z) {
        held |= (u32)PAD_LR | PAD_A;
        in->trigger[0] = CD(w, z_press_analog_value);
    }
    in->held[0] = held;
    // ref: Fighter_procInput_Inner1 (presses OR-accumulate during hitlag)
    u32 pressed = in->held[0] & (in->held[1] ^ in->held[0]);
    u32 released = in->held[1] & (in->held[1] ^ in->held[0]);
    if (melee_ext(e)->h.in_hitlag) { in->pressed |= pressed; in->released |= released; }
    else { in->pressed = pressed; in->released = released; }

    // active_duration.lstick.x counts on; it restarts (and x2228_b7 takes the side) when the stick
    // newly crosses the smash threshold (ref: fighter.c:Fighter_procInput)
    if (in->dur_lx < 254) in->dur_lx++;
    if (in->lstick[0][0] >= CD(w, horizontal_stick_smash_deadzone) && in->lstick[1][0] < CD(w, horizontal_stick_smash_deadzone)) {
        in->dur_lx = 0;
        in->x2228_b7 = 1;
    } else if (in->lstick[0][0] <= -CD(w, horizontal_stick_smash_deadzone) &&
               in->lstick[1][0] > -CD(w, horizontal_stick_smash_deadzone)) {
        in->dur_lx = 0;
        in->x2228_b7 = 0;
    }
    axis_timer(in->lstick[0][0], in->lstick[1][0], CD(w, horizontal_stick_smash_deadzone), &in->timer_lx);
    axis_timer(in->lstick[0][0], in->lstick[1][0], CD(w, horizontal_stick_smash_deadzone), &in->sticky_lx);   // active_sticky.lstick.x
    axis_timer(in->lstick[0][1], in->lstick[1][1], CD(w, vertical_stick_smash_deadzone), &in->timer_ly);
    axis_timer(in->lstick[0][1], in->lstick[1][1], CD(w, vertical_stick_smash_deadzone), &in->sticky_ly);   // active_sticky.lstick.y
    melee_ucf_pad(w, e);   // UCF 0.84 (Fighter_procInput + 0x750): the pad buffer and the 1.0 cardinals, when the player has it on
    if (in->trigger[0] >= CD(w, shield_press_threshold)) {
        if (in->trigger[1] >= CD(w, shield_press_threshold)) timer_inc(&in->timer_trig);
        else in->timer_trig = 0;
    } else {
        in->timer_trig = 254;
    }
    // x67C A, x67D B, x67E XY, x67F LR, x680 digital L/R
    static const u32 kSince[5] = { PAD_A, PAD_B, PAD_X | PAD_Y, (u32)PAD_LR, PAD_L | PAD_R };
    if (in->pressed & PAD_A) in->prev_a = in->since[0];               // x683
    if (in->pressed & (PAD_L | PAD_R)) in->prev_lr = in->since[4];    // x684
    for (int i = 0; i < 5; i++) {
        if (in->pressed & kSince[i]) in->since[i] = 0;
        else if (in->since[i] < 255) in->since[i]++;
    }
    if (in->disabled) {
        in->lstick[2][0] = in->lstick[0][0]; in->lstick[2][1] = in->lstick[0][1];
        in->cstick[2][0] = in->cstick[0][0]; in->cstick[2][1] = in->cstick[0][1];
        in->trigger[2] = in->trigger[0];
        in->held[2] = in->held[0];
        in->has_prev = 0;
        input_reset(in);
    }
    // Core view (game units: stick ×80) for shared code such as the resolver's teeter test.
    e->input.stick_prev_x = e->input.stick_x;
    e->input.stick_prev_y = e->input.stick_y;
    e->input.stick_x = (s32)(in->lstick[0][0] * 80.0F);
    e->input.stick_y = (s32)(in->lstick[0][1] * 80.0F);
    e->input.hold = in->held[0];
    e->input.tap = in->pressed;
    e->input.release = in->released;
}

// The canonical pad is a GameCube pad (FRONTEND §3.2): sticks, triggers and buttons pass through
// in the pad's own units; Melee's input policy (input_latch) does the rest. The N64 C-buttons have
// no Melee meaning.
static void input_from_pad(const SmPad *p, const SmInputOpts *opts, InputRaw *out)
{
    (void)opts;   // no option reads the pad conversion yet
    memset(out, 0, sizeof *out);
    out->stick_x = p->sx;
    out->stick_y = p->sy;
    out->cstick_x = p->cx;
    out->cstick_y = p->cy;
    out->l_analog = p->l;
    out->r_analog = p->r;
    u32 b = 0, in = p->buttons;
    if (in & SM_PAD_A) b |= SM_BTN_A;
    if (in & SM_PAD_B) b |= SM_BTN_B;
    if (in & SM_PAD_X) b |= SM_BTN_X;
    if (in & SM_PAD_Y) b |= SM_BTN_Y;
    if (in & SM_PAD_Z) b |= SM_BTN_Z;
    if (in & SM_PAD_L) b |= SM_BTN_L;
    if (in & SM_PAD_R) b |= SM_BTN_R;
    if (in & SM_PAD_START) b |= SM_BTN_START;
    if (in & SM_PAD_DU) b |= SM_BTN_DU;
    if (in & SM_PAD_DD) b |= SM_BTN_DD;
    out->buttons = b;
}

// Bone world positions for drawing (GameModule.bones): the displayed skeleton, TopN at the
// fighter's position.
// The hitbox display's armour (GameModule.armoured): Yoshi's double jump's knockback armour (dmg.armor1) or Kirby's Stone's
// damage armour (x221C_b4) while it is up. Presentation only.
static bool armoured(const World *w, const Entity *e)
{
    (void)w;
    if (e->kind != SM_KIND_FIGHTER) return false;
    const MeleeHit *h = &melee_cext(e)->h;
    return h->armor1 > 0.0F || h->hp_armor;
}

static u32 bones(const World *w, const Entity *e, Vec3 *pos, s16 *parent, u32 max)
{
    if (e->kind != SM_KIND_FIGHTER) return 0;
    const MeleeChar *c = melee_char(w, e);
    u32 n = c->skel.njoints < max ? c->skel.njoints : max;
    for (u32 j = 0; j < n; j++) {
        pos[j] = mskel_world_pos(&c->skel, e->pose.bone, (u16)j);
        parent[j] = c->skel.parent[j];
    }
    return n;
}

// GameModule.bone_mats (tools/phasefind.py): the same joints with their axes. An HSD Mtx's columns are the joint's axes
// (rows give the output components, column 3 the position); Mat43 wants the axes as rows.
static u32 bone_mats(const World *w, const Entity *e, Mat43 *m, u32 max)
{
    if (e->kind != SM_KIND_FIGHTER) return 0;
    const MeleeChar *c = melee_char(w, e);
    u32 n = c->skel.njoints < max ? c->skel.njoints : max;
    MeleeMtx all[SM_MAX_BONES];
    if (c->skel.njoints > SM_MAX_BONES) return 0;
    mskel_world_all(&c->skel, e->pose.bone, all);
    for (u32 j = 0; j < n; j++)
        for (int a = 0; a < 4; a++)
            for (int k = 0; k < 3; k++) m[j].m[a][k] = all[j].m[k][a];
    return n;
}

// --- phases -----------------------------------------------------------------------------------

// A throw launched it earlier in this procAnim pass: its thrower came before it in the list. The
// launch (ftCo_Throw.c:ftCo_800DD724 -> ftCo_Thrown.c:ftCo_800DE7C0, in the thrower's procAnim) sets
// the hitstun, and the victim's own procAnim then counts it down once more on the same frame
// (ftCo_Damage_Anim -> ftCo_8008F744), so a lower port's throws give a frame less hitstun than a
// higher port's. Under the tiebreak rule every port gets the longer one: the victim skips that
// animation and state update, as it does when its thrower comes after it (research/port_priority.md).
static bool thrown_this_pass(const World *w, const Entity *e)
{
    if (!sm_tiebreak_random(w)) return false;
    s8 me = (s8)entity_index(w, e);
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind == SM_HEV_DAMAGE && ev->source == SM_HSRC_THROW && ev->victim == me) return true;
    }
    return false;
}

// The Act passes, each over every fighter before the next (the game's procs 0 to 3):
// pass 0 Fighter_procHitlag, pass 1 Fighter_procAnim, pass 2 Fighter_procCpu (a partner's follow
// queue, melee_players.c), pass 3 Fighter_procInput.
static void act_pass(World *w, Entity *e, u32 pass)
{
    if (e->kind == SM_KIND_ARTICLE) {
        melee_item_act_pass(w, e, pass);   // the item procs 0 and 1, after the fighters'
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    MeleeExt *x = melee_ext(e);
    melee_world(w)->phase = MELEE_PHASE_ACT;
    switch (pass) {
    case 0:
        e->sm.frame++;
        melee_hit_proc_hitlag(w, e);
        melee_stomp_begin(w, e);   // ft_800819A8 (the end of Fighter_procHitlag)
        break;
    case 1:
        if (w->hybrid.on && melee_hybrid_skip(w, e, MELEE_HY_UPDATE)) break;   // (woke in this pass: the other body ran it)
        x->pos_delta = v3_sub(e->posture.pos, x->prev_pos);   // (Fighter.prev_pos, not the sweep start a collision may have moved)
        x->prev_pos = e->posture.pos;
        e->posture.pos_prev = e->posture.pos;
        melee_hit_proc_anim_timers(w, e);
        {
            const MeleeSpecials *sp = melee_specials(w, e);
            if (sp && sp->per_frame) sp->per_frame(w, e);   // ftData_UnkMotionStates3
        }
        if (w->hybrid.on) melee_hybrid_begin(w, e, MELEE_HY_UPDATE);
        if (!x->h.in_hitlag && !thrown_this_pass(w, e)) {
            melee_anim_step(w, e);
            melee_smash_charge_anim(w, e);
            melee_item_catch_window(w, e);   // ftCo_800D71D8 (after ftAnim_8006EBA4)
            const StateDef *d = entity_state(w, e);
            if (d && d->update) d->update(w, e);
        }
        melee_nudge(w, e);
        if (w->hybrid.on) melee_hybrid_end(w, e, MELEE_HY_UPDATE);
        break;
    case 2:
        if (melee_follows(e)) melee_follow_cpu(w, e);
        break;
    case 3:
        if (w->hybrid.on && melee_hybrid_skip(w, e, MELEE_HY_INTERRUPT)) break;
        input_latch(w, e);
        if (!x->h.in_hitlag) {
            melee_flower_input(w, e);   // ftCommon_8007FFD8
            melee_smash_charge_input(w, e);
            melee_input_special_counters(w, e);
            if (w->hybrid.on) melee_hybrid_begin(w, e, MELEE_HY_INTERRUPT);
            const StateDef *d = entity_state(w, e);
            // Turbo Mode: a move that has connected is left for the action the input asks (Wait's gates on the ground, Fall's in the air) at the first
            // frame out of hitlag; the new motion's own interrupt then doesn't run this frame, as with any gate that fires
            if (w->rules.turbo && x->h.turbo_conn && melee_turbo_cancel(w, e)) { /* (a motion change cleared the flag) */ }
            else if ((w->rules.turbo & 4) && melee_turbo_cancel_always(w, e)) { /* (Turbo-always: a move left on a new input, hit or not) */ }
            else if (melee_act_cancel(w, e)) { /* (rule.act.*: a lag status left on a new input from the rule's frame) */ }
            else if (d && d->interrupt) d->interrupt(w, e);
            if (w->hybrid.on) melee_hybrid_end(w, e, MELEE_HY_INTERRUPT);
        }
        break;
    default:
        break;
    }
}

static void move_body(World *w, Entity *e);

// ref: fighter.c:Fighter_procUpdate
static void move(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) {
        melee_item_move(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    if (w->hybrid.on) {   // a hybrid's active body: its transitions in the move (melee_hybrid.h)
        if (melee_hybrid_skip(w, e, MELEE_HY_MOVE)) return;
        melee_hybrid_begin(w, e, MELEE_HY_MOVE);
        move_body(w, e);
        melee_hybrid_end(w, e, MELEE_HY_MOVE);
        return;
    }
    move_body(w, e);
}

static void move_body(World *w, Entity *e)
{
    // The stage's proc (priority 4, ahead of the fighters' physics) steps the dynamics winds
    // (ref: lb_00F9.c:lb_800115F4): once a frame, before the first fighter moves.
    bool first = true;
    for (s32 i = 0; i < (s32)(e - w->entities); i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].game == SM_GAME_MELEE) first = false;   // Melee's first fighter
    if (first) melee_dyn_wind_update(w);
    MeleeExt *x = melee_ext(e);
    Kinetics *k = &e->kin;
    Vec3 wind = v3(0.0F, 0.0F, 0.0F);
    melee_world(w)->phase = MELEE_PHASE_MOVE;
    if (!x->h.in_hitlag) {
        if (x->ledge_cooldown) x->ledge_cooldown--;
        if (x->h.capture_timer) x->h.capture_timer--;
        const StateDef *d = entity_state(w, e);
        if (d && d->physics) d->physics(w, e);
        melee_hit_proc_update(w, e);   // knockback and shield-push decay
        k->ch[KIN_SELF_GROUND].x += k->ch[KIN_GAME2].x + k->ch[KIN_GAME2].y;   // gr_vel += accel 1 + 2
        k->ch[KIN_GAME2].x = k->ch[KIN_GAME2].y = 0.0F;
        k->ch[KIN_SELF] = v3_add(k->ch[KIN_SELF], k->ch[KIN_GAME1]);         // self_vel += self_accel
        k->ch[KIN_GAME1] = v3(0.0F, 0.0F, 0.0F);
        Vec3 *p = &e->posture.pos;
        p->x += k->ch[KIN_JOSTLE].x;
        p->y += 0.0F;
        p->z += k->ch[KIN_JOSTLE].z;
        // a bounce off an item's top (ftCo_800C703C): the move takes self_vel eased from xA4 over x1948 frames (x194C left)
        Vec3 sv = k->ch[KIN_SELF];
        if (x->stomp_total != 0) {
            f32 c = 1.0F - (f32)x->stomp_left / (f32)x->stomp_total;
            sv.x = c * (k->ch[KIN_SELF].x - x->xA4.x) + x->xA4.x;
            sv.y = c * (k->ch[KIN_SELF].y - x->xA4.y) + x->xA4.y;
            if (--x->stomp_left == 0) x->stomp_total = 0;
        }
        *p = v3_add(*p, sv);
        p->x += k->ch[KIN_KNOCKBACK].x;
        p->y += k->ch[KIN_KNOCKBACK].y;
        p->z += 0.0F;
        *p = v3_add(*p, k->ch[KIN_PUSH]);
        // ftColl_GetWindOffsetVec: the stage's wind (Jungle Japes' river) at the position the integration left, added below
        bool splash = false;
        if (w->stage.nobjects && melee_ground_wind(w, *p, e->posture.pos_prev, &wind, &splash) && splash)
            melee_sfx_stage(w, 410000);   // grGarden_8020349C: Ground_801C53EC(410000) and the splash effect (presentation)
    }
    melee_hit_proc_update_hitlag(w, e);   // ftColl_80076528 and hitlag_cb
    // The moving platform's carry: how far the fighter's floor line moved this frame at its position
    // (mpGetSpeed; the stage moved its collision before the fighters' physics)
    if (e->situation == SM_GROUND) {
        Vec2 sp;
        if (melee_ground_speed(w, e->coll.floor_line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &sp)) {
            e->posture.pos.x += sp.x;
            e->posture.pos.y += sp.y;
            e->posture.pos.z += 0.0F;
        }
    }
    e->posture.pos = v3_add(e->posture.pos, wind);   // fp->cur_pos += windOffset (fighter.c:Fighter_procUpdate)
    melee_dead_check(w, e);               // ftCo_800D3158: the blast zones
}

// ref: fighter.c:Fighter_procMap
static void collide(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) {
        melee_item_collide(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    if (w->hybrid.on && melee_hybrid_skip(w, e, MELEE_HY_COLLIDE)) return;   // (woke in this phase: the other body ran it)
    MeleeExt *x = melee_ext(e);
    if (x->ecb_lock) {
        x->ecb_lock--;
        if (!x->ecb_lock) melee_env_unlock_ecb(e);
    }
    melee_leg_ik_restore(e);   // (the root's translation marks every joint's matrix dirty: the IK's pose is gone)
    e->pose.bone[0].t = e->posture.pos;   // HSD_JObjSetTranslate(root, cur_pos)
    if (w->hybrid.on) melee_hybrid_begin(w, e, MELEE_HY_COLLIDE);
    const StateDef *d = entity_state(w, e);
    if (d && d->map) d->map(w, e);
    e->pose.bone[0].t = e->posture.pos;
    if (w->hybrid.on) melee_hybrid_end(w, e, MELEE_HY_COLLIDE);
}

void melee_trace_fighter(const World *w, const Entity *e, FILE *o, bool hits);

// --- trace export (probes/TRACE.md, the fields of probes/dolphin/melee_probe.c) -----------------

static void put_v3(FILE *o, Vec3 v) { fprintf(o, "[%.9g,%.9g,%.9g]", v.x, v.y, v.z); }

static void trace_fighter(const World *w, const Entity *e, FILE *o) { melee_trace_fighter(w, e, o, false); }

// The probe's per-fighter record; with `hits`, also its hit fields (probes/TRACE.md §2.1).
void melee_trace_fighter(const World *w, const Entity *e, FILE *o, bool hits)
{
    const MeleeExt *x = melee_cext(e);
    const MeleeChar *c = melee_char(w, e);
    const StateDef *sd = entity_state(w, e);
    const Kinetics *k = &e->kin;
    const Diamond *d = &e->coll.diamond;
    fprintf(o, "{\"port\":%d,\"char\":\"%s\",\"state\":%d,\"state_name\":\"%s\",\"state_frame\":%u", e->fighter.port,
            c->base.name, e->sm.id, sd ? sd->name : "", e->sm.frame);
    fprintf(o, ",\"anim_frame\":%.9g,\"anim_rate\":%.9g,\"pos\":", x->anim_frame, x->anim_rate);
    put_v3(o, e->posture.pos);
    fprintf(o, ",\"facing\":%d,\"ground\":%s", e->posture.facing, e->situation == SM_GROUND ? "true" : "false");
    fputs(",\"vel\":{\"self\":", o); put_v3(o, k->ch[KIN_SELF]);
    fputs(",\"self_accel\":", o); put_v3(o, k->ch[KIN_GAME1]);
    fputs(",\"knockback\":", o); put_v3(o, k->ch[KIN_KNOCKBACK]);
    fputs(",\"attacker_shield_knockback\":", o); put_v3(o, k->ch[KIN_PUSH]);
    fputs(",\"xA4\":", o); put_v3(o, x->xA4);
    fputs(",\"xD4\":", o); put_v3(o, x->xD4);
    fprintf(o, ",\"ground\":%.9g,\"ground_accel_1\":%.9g,\"ground_accel_2\":%.9g,\"ground_knockback\":%.9g",
            k->ch[KIN_SELF_GROUND].x, k->ch[KIN_GAME2].x, k->ch[KIN_GAME2].y, k->ch[KIN_KNOCKBACK_GROUND].x);
    fprintf(o, ",\"ground_attacker_shield_knockback\":%.9g,\"nudge\":[%.9g,%.9g]}", k->ch[KIN_GAME3].x,
            k->ch[KIN_JOSTLE].x, k->ch[KIN_JOSTLE].z);
    fprintf(o, ",\"jumps_used\":%d,\"percent\":%.9g,\"hitlag\":%d,\"hitstun\":%d", e->fighter.jumps_used,
            e->fighter.percent, e->fighter.hitlag, x->h.hitstun ? (s32)MV_F((Entity *)e, 0) : 0);
    fprintf(o, ",\"stick\":[%.9g,%.9g],\"buttons\":%u", x->in.lstick[0][0], x->in.lstick[0][1], x->in.held[0]);
    fprintf(o, ",\"ecb\":{\"top\":[0,%.9g],\"bottom\":[0,%.9g],\"left\":[%.9g,%.9g],\"right\":[%.9g,%.9g]}", d->top,
            d->bottom, d->left, d->side_y, d->right, d->side_y);
    if (hits) melee_trace_hits(w, e, o);
    fprintf(o, ",\"x\":{\"melee\":{\"sub\":%d,\"anim_id\":%d,\"cstick\":[%.9g,%.9g],\"trigger\":%.9g", e->fighter.body, x->anim_id,
            x->in.cstick[0][0], x->in.cstick[0][1], x->in.trigger[0]);
    fprintf(o, ",\"walljump_used\":%u,\"fall_fast\":%d,\"allow_interrupt\":%d,\"in_hitlag\":%d,\"hitstun_flag\":%d",
            x->walljump_used, e->fighter.fastfall ? 1 : 0, x->allow_interrupt, x->h.in_hitlag ? 1 : 0,
            x->h.hitstun ? 1 : 0);
    fprintf(o, ",\"ecb_lock\":%d,\"floor_line\":%d", x->ecb_lock, e->coll.floor_line);
    if (hits) fprintf(o, ",\"attack_id\":%d,\"attack_instance\":%u", x->h.attack_id, x->h.attack_instance);
    {   // the held item's id (Item.x1C), -1 none (melee_helditem.c)
        const Entity *held = melee_held_item((World *)w, e);   // (world_entity only reads)
        fprintf(o, ",\"item\":%d", held ? (s32)held->art.id : -1);
    }
    fputs("}}}", o);
}

static const StateDef *state_def(s32 id)
{
    const MeleeStateDef *d = melee_state_def(id);
    return d ? &d->base : NULL;
}

// A fighter's own states (msid >= MS_COUNT) and its versions of common ones (melee_specials.h).
static const StateDef *entity_state_def(const World *w, const Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) return NULL;   // items have their own state tables (melee_item.h)
    const MeleeStateDef *d = e->kind == SM_KIND_FIGHTER ? melee_state_def_for(w, e, e->sm.id) : melee_state_def(e->sm.id);
    return d ? &d->base : NULL;
}

static void respawn(World *w, Entity *e, Vec3 pos, s32 facing);

// GameModule.match_hold: the stage's GO-started logic waits for GO (fn_8016B7F8: Stage_802252E4, the Pokemon
// Stadium's timer), on a Melee stage; the fighters' input is the core's countdown's (ftLib_EnableAllInput at GO).
// GameModule.entering: Entry, EntryStart or EntryEnd
static bool entering(const World *w, const Entity *e)
{
    (void)w;
    return e->sm.id >= MS_ENTRY && e->sm.id <= MS_ENTRYEND;
}

static void match_hold(World *w, bool hold)
{
    if (world_assets(w)->stage_game == SM_GAME_MELEE) melee_ground_hold(w, hold);
}

extern const SplitRules kMeleeSplitRules;   // (its split file)
// GameModule.results_cancel: a taunt (AppealSR / AppealSL) left for Wait through ft_8008A348's entry (melee_change_motion keys the 0x42, 0x4E and
// 0x2A tracks off; the voice and swing tracks and the owner's other sounds are cut here: a real taunt can't be interrupted).
static void results_cancel(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    const s32 s = e->sm.id;
    if (s != MS_APPEALSR && s != MS_APPEALSL) return;
    melee_sfx_stop(w, e, 0, MSTOP_ALL);
    melee_wait_enter(w, e, 0.0F);
}

// GameModule.results_silence: every sound the entity holds cut (the results handoff puts it away).
static void results_silence(World *w, Entity *e) { melee_sfx_stop(w, e, 0, MSTOP_ALL); }

// GameModule.start_lr: toward the centre, a start at x 0 faces left (ref: melee src/melee/gm/gm_16A2.c, the spawn_pos.x >= 0
// test; src/melee/gm/gmvs.c:direction).
static s32 start_lr(const World *w, Vec3 at, const Vec3 *rivals, s32 n)
{
    (void)w, (void)rivals, (void)n;
    return at.x >= 0.0F ? -1 : 1;
}

const GameModule kMeleeGame = {
    .name = "melee",
    .id = SM_GAME_MELEE,
    .state_def = state_def,
    .entity_state_def = entity_state_def,
    .unit_scale = 1.0F,
    .env = MELEE_ENV_RULES,
    .ko_predict = melee_ko_predict,
    .act_passes = 4,
    .act_pass = act_pass,
    .stage_step = melee_ground_step,
    .move = move,
    .collide = collide,
    .script_op = script_op,
    .trace_fighter = trace_fighter,
    .input_from_pad = input_from_pad,
    .spawn = melee_spawn_fighter,
    .respawn = respawn,
    .start_lr = start_lr,
    .reviving = melee_reviving,
    .ko = melee_ko,             // the top's KO is the game's (ftCo_800D3158: melee_dead_check)
    .ko_top_own = true,
    .bones = bones,
    .armoured = armoured,
    .bone_mats = bone_mats,
    .char_save = char_save,
    .char_free = char_free,
    .hit = &kMeleeHitRules,
    .article = &kMeleeArticleRules,
    .xg = &kMeleeXgRules,
    .split = &kMeleeSplitRules,   // split matches (sm_split.h)
    .hybrid = &kMeleeHybridRules, // hybrid fighters (sm_hybrid.h, melee_hybrid.c)
    .bodies = melee_bodies,
    .own_follow = true,
    .own_bodies = true,
    .entry = melee_entry_begin,
    .entering = entering,
    .match_hold = match_hold,
    .results_cancel = results_cancel,
    .results_silence = results_silence,
};

// --- spawning ---------------------------------------------------------------------------------

static void fighter_init(World *w, Entity *e, CharId chr, s32 port, Vec3 pos, s32 facing);

Entity *melee_spawn_fighter(World *w, CharId chr, s32 port, Vec3 pos, s32 facing)
{
    const CharData *cd = world_char(w, chr);
    if (!cd || cd->game != SM_GAME_MELEE) return NULL;
    Entity *e = world_spawn(w, SM_KIND_FIGHTER, &kMeleeGame);
    if (!e) return NULL;
    fighter_init(w, e, chr, port, pos, facing);
    // The stage's music (Stage_80225074 at the scene's start): once per match, with its first fighter
    if (entity_index(w, e) == 0) melee_sfx_bgm(w, e, 0);
    return e;
}

// GameModule.respawn: the stock rules counted a KO; the game's own Dead, Rebirth and RebirthWait
// states take it from there (melee_rebirth.c), so pos and facing are the game's, not these.
static void respawn(World *w, Entity *e, Vec3 pos, s32 facing)
{
    (void)pos;
    (void)facing;
    melee_rebirth_ko(w, e);
}

// A cleared fighter entity set up as `chr` for `port` at pos, airborne, in Fall.
static void fighter_init(World *w, Entity *e, CharId chr, s32 port, Vec3 pos, s32 facing)
{
    const MeleeChar *c = (const MeleeChar *)world_char(w, chr);
    MeleeExt *x = melee_ext(e);
    e->fighter.chr = chr;
    e->fighter.port = port;
    e->posture.pos = e->posture.pos_prev = pos;
    x->prev_pos = pos;
    e->posture.facing = facing;
    x->anim_id = -1;
    x->wj_timer = 254;   // ref: fighter.c:Fighter_UnkInitReset_80067C98
    input_reset(&x->in);
    // The model's joints at rest in both skeletons (HSD_JObjLoadJoint, ftParts_8007482C), TopN
    // scaled to the model (Fighter_UpdateModelScale).
    mskel_init(&c->si, e->pose.bone);
    mskel_init(&c->si, e->pose.target);
    melee_dyn_init(w, e);   // ftCo_8009CF84: Fighter_Create, the model at the origin and unscaled
    e->pose.bone[0].t = pos;
    e->situation = SM_AIR;
    melee_hit_init(w, e);
    // ref: fighter.c:Fighter_Spawn — the floor check (and the ECB it loads) sees the model at its
    // rest scale; Fighter_UpdateModelScale comes after.
    melee_env_spawn(w, e);
    f32 ms = model_scale(w, e);
    e->pose.bone[0].t = e->posture.pos;
    e->pose.bone[0].s = v3(ms, ms, ms);
    const MeleeSpecials *sp = melee_specials(w, e);   // ftData_OnLoad
    if (sp && sp->on_spawn) sp->on_spawn(w, e);
    melee_states_spawn(w, e);
    if (sp && sp->on_spawned) sp->on_spawned(w, e);
}

// A split match's twin waking at its position (melee_split.c, sm_split.h): its joints at rest, its collision afresh
// where it stands (melee_env_place: the ECB from the rest pose, on floor_line or airborne), the model scaled.
void melee_split_place(World *w, Entity *e, s32 floor_line)
{
    const MeleeChar *c = (const MeleeChar *)world_char(w, e->fighter.chr);
    mskel_init(&c->si, e->pose.bone);
    mskel_init(&c->si, e->pose.target);
    e->pose.bone[0].t = e->posture.pos;
    melee_env_place(w, e, floor_line);
    f32 ms = model_scale(w, e);
    e->pose.bone[0].t = e->posture.pos;
    e->pose.bone[0].s = v3(ms, ms, ms);
}

// --- the match camera's data (melee_game.h) ------------------------------------------------------

bool melee_camera_params(const World *w, MeleeCameraParams *out)
{
    const MatchAssets *as = world_assets(w);
    const Stage *st = world_stage(w);
    DataAddr blk = as ? as->game_words[SM_GAME_MELEE][MELEE_WORD_CAMERA] : 0;
    if (!blk || !st || as->stage_game != SM_GAME_MELEE || st->camera.right <= st->camera.left) return false;
    const DataArena *d = world_data(w, SM_GAME_MELEE);
    DataAddr gp = be_u32(data_ptr(d, blk));
    if (!gp) return false;
    const u8 *p = data_ptr(d, gp);
    memset(out, 0, sizeof *out);
    Vec2 mv = melee_ground_range_offset(w);   // (Corneria's drift)
    out->bounds = (StageRect){ st->camera.left + mv.x, st->camera.right + mv.x, st->camera.top + mv.y, st->camera.bottom + mv.y };
    out->blast = (StageRect){ st->blast.left + mv.x, st->blast.right + mv.x, st->blast.top + mv.y, st->blast.bottom + mv.y };
    for (s32 i = 0; i < st->npoints; i++)
        if (st->points[i].kind == SM_POINT_OTHER && st->points[i].game_kind == MELEE_POINT_CAMERA_CENTRE)
            out->centre = (Vec2){ st->points[i].pos.x + mv.x, st->points[i].pos.y + mv.y };
    // ref: gr/ground.c:Ground_801C0800
    out->fov = (f32)be_s16(p + 0x8);
    out->zoom_min = (f32)be_s32(p + 0xC);
    out->zoom_max = (f32)be_s32(p + 0x10);
    out->pan_deg = (f32)be_s32(p + 0x14);
    out->pitch_k = be_f32(p + 0x18);
    out->yaw_k = be_f32(p + 0x1C);
    out->track_ratio = be_f32(p + 0x20);
    out->fixed_zoom = be_f32(p + 0x24);
    out->track_smooth = be_f32(p + 0x28);
    out->fixed = be_u32(p + 0x4C) != 0;
    out->fixed_eye = v3(be_f32(p + 0x50), be_f32(p + 0x54), be_f32(p + 0x58));
    out->fixed_fov = be_f32(p + 0x5C);
    out->fixed_vert = be_f32(p + 0x60);
    out->fixed_horz = be_f32(p + 0x64);
    out->pause_min = (f32)be_s32(p + 0x30);
    out->pause_init = (f32)be_s32(p + 0x34);
    out->pause_max = (f32)be_s32(p + 0x38);
    out->pause_up = be_f32(p + 0x3C);
    out->pause_down = be_f32(p + 0x40);
    out->pause_left = be_f32(p + 0x44);
    out->pause_right = be_f32(p + 0x48);
    return true;
}

bool melee_camera_box(const World *w, const Entity *e, f32 out[6])
{
    const MatchAssets *as = world_assets(w);
    DataAddr blk = as ? as->game_words[SM_GAME_MELEE][MELEE_WORD_CAMERA] : 0;
    if (!blk || e->game != SM_GAME_MELEE) return false;
    const DataArena *d = world_data(w, SM_GAME_MELEE);
    const u8 *b = data_ptr(d, blk);
    s32 kind = melee_char(w, e)->base.kind;
    if (kind < 0 || (u32)kind >= be_u32(b + 4)) return false;
    DataAddr box = be_u32(b + 8 + 4 * (u32)kind);
    if (!box) return false;
    for (int i = 0; i < 6; i++) out[i] = be_f32(data_ptr(d, box + 4u * (u32)i));
    return true;
}
