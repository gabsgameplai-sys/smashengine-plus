// ssb64_wpmodel.c — SSB64 weapons -> render models (ssb64_wpmodel.h). Render-side import only.
#include "ssb64_wpmodel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sm_hit.h"
#include "ssb64_aobj.h"
#include "ssb64_gbi.h"
#include "ssb64_weapon.h"

#define DOBJ_ARRAY_MAX 18   // DObjDesc list terminator id (ref: src/sys/objtypes.h)
#define WP_DOBJDESC 1       // ref: src/wp/wpdef.h WEAPON_FLAG_DOBJDESC
#define WPM_FRAMES 48
#define WP_DOBJLINKS 2      // WEAPON_FLAG_DOBJLINKS: the lists are DObjDLLink arrays

static double now_ms(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

static u32 rd32(const GbiMem *m, u32 v)
{
    const u8 *p = gbi_ptr(m, v, 4);
    return p ? be_u32(p) : 0;
}

// Where a weapon kind's WPAttributes sit (ref: each wp<kind>/*.c WPDesc: p_weapon, o_attributes, flags and the
// transform kinds), and what the DObj does with it.
typedef struct WpSrc {
    s32 kind, owner;        // nWPKind, nFTKind of the fighter whose files hold it (-1 any)
    u32 file, off;          // the file (ll*FileID) and the WPAttributes' offset in it
    u8 flags;               // WPDesc.flags (WP_*)
    u8 mode;                // SSB64_WPM_*
    s8 palette;             // the MObj's palette_id the maker sets (wpMarioFireballMakeWeapon: anim_frame), -1 as the data has it
    u8 npal;                // palette variants to import (the bomb's blink: 2), 0 none
} WpSrc;

// Per kind, how its joint animation plays where it isn't the plain one.
typedef struct WpAnim {
    s32 kind;
    f32 speed;              // the DObjs' anim_speed (gcSetAllAnimSpeed)
    bool perframe;          // a part per animation frame: the MObj streams and SetFlags (hidden DObjs) play
    u8 maxf;                // frames tabulated
} WpAnim;
static const WpAnim kAnim[] = {
    // ref: wpPikachuThunderJoltGroundMakeWeapon (gcSetAllAnimSpeed 0.5); the animation restarts at frame 7.5
    { SSB64_WP_THUNDERJOLTGROUND, 0.5F, true, 16 },
};
static const WpAnim *find_anim(s32 kind)
{
    for (size_t i = 0; i < sizeof kAnim / sizeof *kAnim; i++)
        if (kAnim[i].kind == kind) return &kAnim[i];
    return NULL;
}

static const WpSrc kSrc[] = {
    // ref: wpmariofireball.c: Mario's (gFTMarioFileSpecial1, palette 0) and Luigi's (gFTDataLuigiSpecial1, palette 1)
    { SSB64_WP_FIREBALL, 0, llMarioSpecial1FileID, llMarioSpecial1FireballWeaponAttributes, 0, SSB64_WPM_BILLBOARD_XY, 0, 0 },
    { SSB64_WP_FIREBALL, 4, llLuigiSpecial1FileID, llLuigiSpecial1FireballWeaponAttributes, 0, SSB64_WPM_BILLBOARD_XY, 1, 0 },
    // ref: wpfoxblaster.c: TraRotRpyRSca
    { SSB64_WP_BLASTER, -1, llFoxSpecial1FileID, llFoxSpecial1BlasterWeaponAttributes, 0, SSB64_WPM_RPY_SCALE, -1, 0 },
    // ref: wpsamuschargeshot.c: Tra + 0x2E; wpsamusbomb.c: Tra + 0x46 (the blink swaps the MObj's palette)
    { SSB64_WP_CHARGESHOT, -1, llSamusSpecial1FileID, llSamusSpecial1ChargeShotWeaponAttributes, 0, SSB64_WPM_BILLBOARD, -1, 0 },
    { SSB64_WP_SAMUSBOMB, -1, llSamusMainFileID, llSamusMainBombWeaponAttributes, 0, SSB64_WPM_BILLBOARD_Z, -1, 2 },
    // ref: wppikachuthunderjolt.c (air: Tra + 0x2E; ground: a tree, 0x03), wppikachuthunder.c (head and trail: 0x02)
    { SSB64_WP_THUNDERJOLTAIR, -1, llPikachuSpecial1FileID, llPikachuSpecial1ThunderJoltAirWeaponAttributes, 0, SSB64_WPM_BILLBOARD, -1, 0 },
    // (the ground jolt: wpPikachuThunderJoltGroundMakeWeapon sets the anim speed 0.5; its stream hides and shows the six
    // bolt segments (SetFlags) and flips their textures (the MObj streams); the animation restarts at frame 7.5, see
    // the sim's JoltVars.anim_frame, which the renderer reads)
    { SSB64_WP_THUNDERJOLTGROUND, -1, llPikachuSpecial1FileID, llPikachuSpecial1ThunderJoltGroundWeaponAttributes,
      WP_DOBJDESC | WP_DOBJLINKS, SSB64_WPM_RPY_SCALE, -1, 0 },
    { SSB64_WP_THUNDERHEAD, -1, llPikachuMainFileID, llPikachuMainThunderHeadWeaponAttributes, WP_DOBJLINKS, SSB64_WPM_RPY_SCALE, -1, 0 },
    { SSB64_WP_THUNDERTRAIL, -1, llPikachuMainFileID, llPikachuMainThunderTrailWeaponAttributes, WP_DOBJLINKS, SSB64_WPM_RPY_SCALE, -1, 0 },
    // ref: wplinkboomerang.c (0x01), wplinkspinattack.c (0x03), wpkirbycutter.c (0x03): TraRotRpyRSca trees
    { SSB64_WP_BOOMERANG, -1, llLinkSpecial1FileID, llLinkSpecial1BoomerangWeaponAttributes, WP_DOBJDESC, SSB64_WPM_RPY_SCALE, -1, 0 },
    { SSB64_WP_SPINATTACK, -1, llLinkMainFileID, llLinkMainSpinAttackWeaponAttributes, WP_DOBJDESC | WP_DOBJLINKS, SSB64_WPM_RPY_SCALE, -1, 0 },
    { SSB64_WP_CUTTER, -1, llKirbyMainFileID, llKirbyMainCutterWeaponAttributes, WP_DOBJDESC | WP_DOBJLINKS, SSB64_WPM_RPY_SCALE, -1, 0 },
    // ref: wpnesspkfire.c (Tra + 0x2E), wpyoshieggthrow.c (TraRotRpyRSca + 0x2E: the sprite turns by rotate.z)
    { SSB64_WP_PKFIRE, -1, llNessSpecial1FileID, llNessSpecial1PKFireWeaponAttributes, 0, SSB64_WPM_BILLBOARD, -1, 0 },
    { SSB64_WP_EGGTHROW, -1, llYoshiMainFileID, llYoshiMainEggThrowWeaponAttributes, 0, SSB64_WPM_BILLBOARD, -1, 0 },
    // ref: wpyoshistar.c (TraRotRpyRSca, no list links)
    { SSB64_WP_YOSHISTAR, -1, llYoshiMainFileID, llYoshiMainStarWeaponAttributes, 0, SSB64_WPM_RPY_SCALE, -1, 0 },
    // ref: wpnesspkthunder.c: the head (flags 0x03: a DObjDesc tree with links; Tra + 0x2E) and its trail (0x02: links,
    // TraRotRpyRSca)
    { SSB64_WP_PKTHUNDERHEAD, -1, llNessMainFileID, llNessMainPKThunderWeaponAttributes, WP_DOBJDESC | WP_DOBJLINKS,
      SSB64_WPM_BILLBOARD, -1, 0 },
    { SSB64_WP_PKTHUNDERTRAIL, -1, llNessMainFileID, llNessMainPKThunderTrailWeaponAttributes, WP_DOBJLINKS, SSB64_WPM_RPY_SCALE, -1, 0 },
    // (Ness's PK Fire pillar, an item, has no list of its own: its flame is a particle of Ness's bank, not imported yet.)
    // ref: itlinkbomb.c (dItLinkBombItemDesc: ITAttributes at llLinkMainBombItemAttributes, the same data/mobjsubs/anim_joints
    // words as a WPAttributes; Tra + 0x2E on both DObjs): two sprite DObjs whose lists are DObjDLLink arrays
    { SSB64_WP_ITEM_LINKBOMB, -1, llLinkMainFileID, llLinkMainBombItemAttributes, WP_DOBJDESC | WP_DOBJLINKS, SSB64_WPM_BILLBOARD, -1, 0 },
    // ref: itstarrod.c dITStarRodWeaponStarWeaponDesc (TraRotRpyRSca + 0x2E: the sprite turns by rotate.z); the smash star's
    // attributes point at the same list
    { SSB64_WP_STARROD_STAR, -1, llITCommonDataFileID, llITCommonDataStarRodWeaponAttributes, 0, SSB64_WPM_BILLBOARD, -1, 0 },
    // ref: itlgun.c dITLGunAmmoWeaponDesc (TraRotRpyRSca: the beam stretches along x by its scale); the flower's flame
    // (dITFFlowerWeaponFlameWeaponDesc) has no model of its own, only the item bank's particles
    { SSB64_WP_LGUN_AMMO, -1, llITCommonDataFileID, llITCommonDataLGunAmmoWeaponAttributes, 0, SSB64_WPM_RPY_SCALE, -1, 0 },
    // The common items (ssb64_item.c; ref: each it*.c's ITDesc and itManagerMakeItem: the ITAttributes' data is a DObjDesc list
    // either way, gcSetupCustomDObjsWithMObj or itManagerSetupItemDObjs; the kinds' own transforms are TraRotRpyR(Sca), the
    // Bob-omb's and the bumper's Tra, the shells', the ball's and the Motion-Sensor Bomb's none of their own)
#define ITC(k, off) { 0x20 + (k), -1, llITCommonDataFileID, off, WP_DOBJDESC, SSB64_WPM_RPY_SCALE, -1, 0 }
    ITC(0, llITCommonDataBoxItemAttributes), ITC(1, llITCommonDataTaruItemAttributes), ITC(2, llITCommonDataCapsuleItemAttributes),
    ITC(3, llITCommonDataEggItemAttributes), ITC(4, llITCommonDataTomatoItemAttributes), ITC(5, llITCommonDataHeartItemAttributes),
    ITC(6, llITCommonDataStarItemAttributes), ITC(7, llITCommonDataSwordItemAttributes), ITC(8, llITCommonDataBatItemAttributes),
    ITC(9, llITCommonDataHarisenItemAttributes), ITC(10, llITCommonDataStarRodItemAttributes), ITC(11, llITCommonDataLGunItemAttributes),
    ITC(12, llITCommonDataFFlowerItemAttributes), ITC(13, llITCommonDataHammerItemAttributes), ITC(14, llITCommonDataMSBombItemAttributes),
    ITC(15, llITCommonDataBombHeiItemAttributes), ITC(16, llITCommonDataNBumperItemAttributes), ITC(19, llITCommonDataMBallItemAttributes),
    // the shells share one model; itGShellMakeItem / itRShellMakeItem set the MObj's palette_id (green 1, red 0)
    { 0x20 + 17, -1, llITCommonDataFileID, llITCommonDataGShellItemAttributes, WP_DOBJDESC, SSB64_WPM_RPY_SCALE, 1, 0 },
    { 0x20 + 18, -1, llITCommonDataFileID, llITCommonDataRShellItemAttributes, WP_DOBJDESC, SSB64_WPM_RPY_SCALE, 0, 0 },
#undef ITC
};

static const WpSrc *find_src(s32 kind, s32 owner)
{
    for (size_t i = 0; i < sizeof kSrc / sizeof *kSrc; i++)
        if (kSrc[i].kind == kind && (kSrc[i].owner < 0 || kSrc[i].owner == owner)) return &kSrc[i];
    return NULL;
}

bool ssb64_wpmodel_known(s32 wp_kind, s32 owner_kind) { return find_src(wp_kind, owner_kind) != NULL; }

// Run a node's list (a list, or with links the DObjDLLink array's lists: ref: gcDrawDObjDLLinks, whose entries
// end with list_id = the number of list heads) bound to bone slot `bone`.
static void run_lists(Gbi *g, const GbiMem *gm, u32 dl, bool links, u8 bone)
{
    if (!dl) return;
    if (!links) {
        gbi_run(g, dl, bone);
        return;
    }
    for (u32 k = 0; k < 8; k++) {
        u32 list_id = rd32(gm, dl + 8 * k), d = rd32(gm, dl + 8 * k + 4);
        if (list_id >= 4) break;
        if (d) gbi_run(g, d, bone);
    }
}

typedef struct Node { u32 dl, mobjsubs, mobjsub; } Node;   // (mobjsub: one MObjSub in place of the list, gcAddMObjForDObj)

// One import of the nodes' lists with their MObjs: `pal` replaces the palette ids (-1: as the data has them).
static void mobj_apply(const AMach *a, GbiMObj *mo)
{
    f32 v;
    if (ssb64_am_value(a, 0, &v)) mo->texture_id_curr = v;
    if (ssb64_am_value(a, 1, &v)) mo->trau = v;
    if (ssb64_am_value(a, 2, &v)) mo->trav = v;
    if (ssb64_am_value(a, 3, &v)) mo->scau = v;
    if (ssb64_am_value(a, 4, &v)) mo->scav = v;
    if (ssb64_am_value(a, 5, &v)) mo->texture_id_next = v;
    if (ssb64_am_value(a, 6, &v)) mo->scrollu = v;
    if (ssb64_am_value(a, 7, &v)) mo->scrollv = v;
    if (ssb64_am_value(a, 8, &v)) mo->lfrac = v;
    if (ssb64_am_value(a, 9, &v)) mo->palette_id = v;
}

// `dflags` (per node, NULL: none) hides the DObjs whose SetFlags says HIDDEN; `mm` (NULL: none) are the MObjs' streams
// at the frame, [node][mobj].
static s32 import_part(Gbi *g, const GbiMem *gm, const Node *nodes, u32 nn, bool links, u32 matanim, s32 pal, const u16 *dflags,
                       AMach (*mm)[GBI_MOBJ_MAX])
{
    u32 part = rm_part_begin(g->out);
    for (u32 i = 0; i < nn; i++) {
        if (!nodes[i].dl) continue;
        if (dflags && (dflags[i] & 2u)) continue;   // DOBJ_FLAG_HIDDEN
        GbiMObj mobjs[GBI_MOBJ_MAX];
        s32 n = 0;
        for (u32 k = 0; (nodes[i].mobjsubs || nodes[i].mobjsub) && n < GBI_MOBJ_MAX; k++) {
            u32 sub = nodes[i].mobjsub ? (k == 0 ? nodes[i].mobjsub : 0) : rd32(gm, nodes[i].mobjsubs + 4 * k);
            if (!sub) break;
            GbiMObj *mo = &mobjs[n];
            if (!gbi_mobj_init(gm, sub, mo)) break;
            if (matanim && i == 0) gbi_mobj_matanim(gm, rd32(gm, matanim + 4 * k), 0.0F, mo);
            if (mm) mobj_apply(&mm[i][n], mo);
            if (pal >= 0) mo->palette_id = (f32)pal;
            n++;
        }
        g->dirty = true;
        gbi_set_mobjs(g, mobjs, n);
        run_lists(g, gm, nodes[i].dl, links, (u8)i);
    }
    rm_part_end(g->out, part);
    return g->out->p[part].ndraws ? (s32)part : -1;
}

bool ssb64_wpmodel_load(SSB64WpModel *m, s32 wp_kind, s32 owner_kind, char *err, size_t errlen)
{
    double t0 = now_ms();
    memset(m, 0, sizeof *m);
    rm_init(&m->rm);
    for (int i = 0; i < SSB64_WPM_VARIANTS; i++) m->part[i] = -1;
    const WpSrc *s = find_src(wp_kind, owner_kind);
    if (!s) {
        snprintf(err, errlen, "weapon kind %d has no model here", (int)wp_kind);
        return false;
    }
    ssb64_rom_reset_arena();
    vaddr32 base = ssb64_file_load(s->file);
    if (!base) {
        ssb64_rom_reset_arena();
        snprintf(err, errlen, "weapon %d: could not load file %u", (int)wp_kind, (unsigned)s->file);
        return false;
    }
    u32 used = 0;
    u8 *mem = ssb64_rom_take_arena(&used);
    GbiMem gm = { mem, SSB64_VADDR_BASE, used };
    const u8 *attr = gbi_ptr(&gm, base + s->off, WPAttributes_SIZE);
    bool ok = false;
    snprintf(err, errlen, "weapon %d: attributes out of the file", (int)wp_kind);
    if (attr) {
        u32 data = WPAttributes_data_v(attr), p_mobjsubs = WPAttributes_p_mobjsubs_v(attr);
        u32 p_matanim = WPAttributes_p_matanim_joints_v(attr);
        u32 matanim = p_matanim ? rd32(&gm, p_matanim) : 0;
        bool links = (s->flags & WP_DOBJLINKS) != 0;
        Node nodes[SSB64_WPM_NODES];
        memset(nodes, 0, sizeof nodes);
        u32 nn = 0;
        if (!data) {
            snprintf(err, errlen, "weapon %d: no display list", (int)wp_kind);
        } else if (s->flags & WP_DOBJDESC) {
            // ref: gcSetupCustomDObjs: DObjDescs until id == DOBJ_ARRAY_MAX; id & 0xFFF is the depth (the parent is the
            // last node of the depth before)
            s8 last[DOBJ_ARRAY_MAX + 1];
            memset(last, -1, sizeof last);
            for (; nn < SSB64_WPM_NODES; nn++) {
                const u8 *d = gbi_ptr(&gm, data + nn * DObjDesc_SIZE, DObjDesc_SIZE);
                if (!d || DObjDesc_id(d) == DOBJ_ARRAY_MAX) break;
                s32 id = DObjDesc_id(d) & 0xFFF;
                if (id < 0 || id >= DOBJ_ARRAY_MAX) break;
                m->parent[nn] = id ? last[id - 1] : -1;
                last[id] = (s8)nn;
                nodes[nn].dl = DObjDesc_dl_v(d);
                nodes[nn].mobjsubs = p_mobjsubs ? rd32(&gm, p_mobjsubs + 4 * nn) : 0;
                m->t[nn] = (Vec3){ DObjDesc_translate_x(d), DObjDesc_translate_y(d), DObjDesc_translate_z(d) };
                m->r[nn] = (Vec3){ DObjDesc_rotate_x(d), DObjDesc_rotate_y(d), DObjDesc_rotate_z(d) };
                m->s[nn] = (Vec3){ DObjDesc_scale_x(d), DObjDesc_scale_y(d), DObjDesc_scale_z(d) };
            }
        } else {
            nodes[0].dl = data;   // wpDisplayDLHead1 / DObjDLLinks: one DObj
            nodes[0].mobjsubs = p_mobjsubs ? rd32(&gm, p_mobjsubs) : 0;
            m->parent[0] = -1;
            m->s[0] = (Vec3){ 1, 1, 1 };
            nn = 1;
        }
        u32 anim_joints = WPAttributes_anim_joints_v(attr);
        if (nn && anim_joints) {
            // gcAddAnimAll: node i plays anim_joints[i]; each frame gcPlayAnimAll steps every stream. Tabulated
            // for the first WPM_FRAMES frames (the streams that end hold their last value)
            AMach am[SSB64_WPM_NODES];
            bool any = false;
            const WpAnim *wa = find_anim(wp_kind);
            f32 spd = wa ? wa->speed : 1.0F;
            u32 nfmax = wa && wa->maxf ? wa->maxf : WPM_FRAMES;
            m->speed = spd;
            for (u32 i = 0; i < nn; i++) {
                u32 sc = rd32(&gm, anim_joints + 4 * i);
                ssb64_am_init(&am[i], sc, false);
                am[i].speed = spd;
                any |= sc != 0;
            }
            if (any) {
                m->anim = calloc((size_t)WPM_FRAMES * nn, sizeof *m->anim);
                u32 nf = 0;
                for (; nf < nfmax; nf++) {
                    bool live = false;
                    for (u32 i = 0; i < nn; i++) {
                        SSB64WpFrame *f = &m->anim[nf * nn + i];
                        f->t = m->t[i], f->r = m->r[i], f->s = m->s[i];
                        if (am[i].wait == ANIM_NULL) continue;
                        ssb64_am_step(&gm, &am[i]);
                        live |= am[i].wait != ANIM_END && am[i].wait != ANIM_NULL;
                        f32 v;
                        if (ssb64_am_value(&am[i], 0, &v)) f->r.x = v;
                        if (ssb64_am_value(&am[i], 1, &v)) f->r.y = v;
                        if (ssb64_am_value(&am[i], 2, &v)) f->r.z = v;
                        if (ssb64_am_value(&am[i], 4, &v)) f->t.x = v;
                        if (ssb64_am_value(&am[i], 5, &v)) f->t.y = v;
                        if (ssb64_am_value(&am[i], 6, &v)) f->t.z = v;
                        if (ssb64_am_value(&am[i], 7, &v)) f->s.x = v;
                        if (ssb64_am_value(&am[i], 8, &v)) f->s.y = v;
                        if (ssb64_am_value(&am[i], 9, &v)) f->s.z = v;
                    }
                    if (!live && nf > 0) { nf++; break; }
                }
                m->nframes = (u16)nf;
                m->loops = nf >= nfmax;
            }
        }
        if (nn) {
            Gbi g;
            gbi_init(&g, &gm, &m->rm);
            // wpDisplayDrawNormal: no depth buffer, G_RM_AA_XLU_SURF (the translucent layer); the lists set the rest
            gbi_reset_state(&g, 0x4u | 0x200000u, (2u << 12), 0x8u);
            g.layer = 1;
            // wpYoshiEggThrowProcDisplay sets the environment colour to 0 before the list; the others leave it
            memset(g.s.env, wp_kind == SSB64_WP_EGGTHROW ? 0x00 : 0xFF, 4);
            m->mode = s->mode;
            m->nnodes = (u8)nn;
            u32 nv = s->npal ? s->npal : 1;
            if (wp_kind == 0x20 + 14 && nn == 4) {
                // the Motion-Sensor Bomb: two models under its root (node 1 once lbCommonEjectTreeDObj drops the holder),
                // node 3 unarmed (shown by itMSBombMakeItem) and node 2 armed (shown by itMSBombAttachedInitVars), one hidden:
                // variant 0 unarmed, 1 armed
                for (u32 i = 0; i < 2; i++) {
                    Gbi gv = g;
                    u16 hide[SSB64_WPM_NODES] = { 0 };
                    hide[i == 0 ? 2 : 3] = 2u;   // DOBJ_FLAG_HIDDEN
                    m->part[i] = (s16)import_part(&gv, &gm, nodes, nn, links, matanim, s->palette, hide, NULL);
                    m->nvar = (u8)(i + 1);
                }
                nv = 0;
            }
            for (u32 i = 0; i < nv && i < SSB64_WPM_VARIANTS; i++) {
                Gbi gv = g;
                m->part[i] = (s16)import_part(&gv, &gm, nodes, nn, links, matanim, s->npal ? (s32)i : s->palette, NULL, NULL);
                m->nvar = (u8)(i + 1);
            }
            if (wp_kind == 0x20 + 16 && nn == 2 && m->nvar == 1) {
                // the bumper: lit (its hit flash, palette 1), and set on the floor (itNBumperAttachedInitVars: the Wait list
                // and MObjSub, llITCommonDataNBumper: DataStart 0x7648, WaitMObjSub 0x7A38, WaitDisplayList 0x7AF8), unlit
                // and lit: variants 1, 2 and 3
                Node alt[SSB64_WPM_NODES];
                memcpy(alt, nodes, sizeof alt);
                alt[1].dl = data - 0x7648u + 0x7AF8u;
                alt[1].mobjsubs = 0;
                alt[1].mobjsub = data - 0x7648u + 0x7A38u;
                for (u32 i = 1; i < 4; i++) {
                    Gbi gv = g;
                    m->part[i] = (s16)import_part(&gv, &gm, i >= 2 ? alt : nodes, nn, links, matanim, (i & 1) ? 1 : 0, NULL, NULL);
                    m->nvar = (u8)(i + 1);
                }
            }
            if (wp_kind == 0x20 + 15 && nn > 1 && m->nvar < SSB64_WPM_VARIANTS) {
                // the Bob-omb walking left: itBombHeiCommonSetWalkLR swaps its DObj's list (the tree's root once
                // lbCommonEjectTreeDObj drops the holder: node 1) for WalkLeft (llITCommonDataBombHei: DataStart 0x33F8,
                // WalkLeftDisplayList 0x34C0), variant 1
                Gbi gv = g;
                Node alt[SSB64_WPM_NODES];
                memcpy(alt, nodes, sizeof alt);
                alt[1].dl = data - 0x33F8u + 0x34C0u;
                m->part[m->nvar] = (s16)import_part(&gv, &gm, alt, nn, links, matanim, s->palette, NULL, NULL);
                m->nvar++;
            }
            ok = m->part[0] >= 0;
            if (ok && find_anim(wp_kind) && find_anim(wp_kind)->perframe && nn > 1 && m->nframes) {
                // a part per animation frame: the MObj streams (texture flips, tile scrolls) and the DObjs' SetFlags (hidden
                // bolt segments) as the game plays them (gcPlayAnimAll: every DObj and its MObjs each frame)
                u32 p_matlist = p_matanim;
                AMach jm[SSB64_WPM_NODES], mm[SSB64_WPM_NODES][GBI_MOBJ_MAX];
                f32 spd2 = find_anim(wp_kind)->speed;
                for (u32 i = 0; i < nn; i++) {
                    ssb64_am_init(&jm[i], anim_joints ? rd32(&gm, anim_joints + 4 * i) : 0, false);
                    jm[i].speed = spd2;
                    u32 ml = p_matlist ? rd32(&gm, p_matlist + 4 * i) : 0;
                    for (u32 k = 0; k < GBI_MOBJ_MAX; k++) {
                        ssb64_am_init(&mm[i][k], ml ? rd32(&gm, ml + 4 * k) : 0, true);
                        mm[i][k].speed = spd2;
                    }
                }
                for (u32 f = 0; f < m->nframes && f < SSB64_WPM_FPARTS; f++) {
                    u16 dfl[SSB64_WPM_NODES];
                    for (u32 i = 0; i < nn; i++) {
                        ssb64_am_step(&gm, &jm[i]);
                        dfl[i] = jm[i].dflags;
                        for (u32 k = 0; k < GBI_MOBJ_MAX; k++)
                            if (mm[i][k].wait != ANIM_NULL) ssb64_am_step(&gm, &mm[i][k]);
                    }
                    Gbi gf = g;
                    m->fpart[f] = (s16)import_part(&gf, &gm, nodes, nn, links, 0, -1, dfl, mm);
                    m->nfpart = (u8)(f + 1);
                }
            }
            if (!ok) snprintf(err, errlen, "weapon %d: its list draws nothing", (int)wp_kind);
        }
    }
    free(mem);
    ssb64_rom_reset_arena();
    m->load_ms = (f32)(now_ms() - t0);
    return ok;
}

void ssb64_wpmodel_free(SSB64WpModel *m)
{
    rm_free(&m->rm);
    free(m->anim);
    memset(m, 0, sizeof *m);
}

// A row of the matrix whose rows are the model's axes: local row r = (x, y, z) in camera space, turned to world.
static void cam_row(f32 *o, f32 x, f32 y, f32 z, Vec3 right, Vec3 up, Vec3 back)
{
    o[0] = x * right.x + y * up.x + z * back.x;
    o[1] = x * right.y + y * up.y + z * back.y;
    o[2] = x * right.z + y * up.z + z * back.z;
}

// ref: sys/matrix.c syMatrixTraRotRpyRSca: rows scaled by sx, sy, sz
static Mat43 rpy_scale(Vec3 pos, Vec3 rot, Vec3 scale)
{
    Mat43 o;
    f32 sr = sinf(rot.x), cr = cosf(rot.x), sp = sinf(rot.y), cp = cosf(rot.y), sy = sinf(rot.z), cy = cosf(rot.z);
    o.m[0][0] = cp * cy * scale.x, o.m[0][1] = cp * sy * scale.x, o.m[0][2] = -sp * scale.x;
    o.m[1][0] = (sr * sp * cy - cr * sy) * scale.y, o.m[1][1] = (sr * sp * sy + cr * cy) * scale.y;
    o.m[1][2] = sr * cp * scale.y;
    o.m[2][0] = (cr * sp * cy + sr * sy) * scale.z, o.m[2][1] = (cr * sp * sy - sr * cy) * scale.z;
    o.m[2][2] = cr * cp * scale.z;
    o.m[3][0] = pos.x, o.m[3][1] = pos.y, o.m[3][2] = pos.z;
    return o;
}

Mat43 ssb64_wpmodel_pose(u8 mode, Vec3 pos, Vec3 rot, Vec3 scale, Vec3 right, Vec3 up, Vec3 back)
{
    Mat43 o;
    memset(&o, 0, sizeof o);
    o.m[3][0] = pos.x, o.m[3][1] = pos.y, o.m[3][2] = pos.z;
    switch (mode) {
    case SSB64_WPM_BILLBOARD: {
        // ref: gcPrepDObjMatrix case 46: the view's own axes, a turn by rotate.z, then the scale (x, y)
        f32 c = cosf(rot.z), s = sinf(rot.z);
        cam_row(o.m[0], c * scale.x, s * scale.x, 0.0F, right, up, back);
        cam_row(o.m[1], -s * scale.y, c * scale.y, 0.0F, right, up, back);
        cam_row(o.m[2], 0.0F, 0.0F, scale.x, right, up, back);
        break;
    }
    case SSB64_WPM_BILLBOARD_Z: {
        // ref: lbcommon.c func_ovl0_800CA194 (matrix kind 0x46): rows (cz, sz, 0), (-sz, cz, 0), (0, 0, 1)
        f32 c = cosf(rot.z), s = sinf(rot.z);
        cam_row(o.m[0], c, s, 0.0F, right, up, back);
        cam_row(o.m[1], -s, c, 0.0F, right, up, back);
        cam_row(o.m[2], 0.0F, 0.0F, 1.0F, right, up, back);
        break;
    }
    case SSB64_WPM_BILLBOARD_XY: {
        // ref: lbcommon.c func_ovl0_800CA5C8 (matrix kind 0x47)
        f32 cx = cosf(rot.x), sx = sinf(rot.x), cy = cosf(rot.y), sy = sinf(rot.y);
        cam_row(o.m[0], cy, 0.0F, -sy, right, up, back);
        cam_row(o.m[1], sx * sy, cx, sx * cy, right, up, back);
        cam_row(o.m[2], cx * sy, -sx, cx * cy, right, up, back);
        break;
    }
    default:
        o = rpy_scale(pos, rot, scale);
        break;
    }
    return o;
}

// The table's index of an animation frame (the tables step by the weapon's anim speed)
static u32 frame_index(const SSB64WpModel *m, f32 frame)
{
    if (!m->nframes) return 0;
    s32 k = (s32)(frame / (m->speed > 0.0F ? m->speed : 1.0F) + 0.01F);
    return m->loops ? (u32)(k < 0 ? 0 : k) % m->nframes : (u32)(k < 0 ? 0 : k >= m->nframes ? m->nframes - 1 : k);
}

s32 ssb64_wpmodel_part(const SSB64WpModel *m, s32 var, f32 frame)
{
    if (m->nfpart) {
        u32 f = frame_index(m, frame);
        return m->fpart[f < m->nfpart ? f : m->nfpart - 1];
    }
    return m->part[var];
}

void ssb64_wpmodel_pose_tree(const SSB64WpModel *m, f32 frame, Vec3 pos, Vec3 rot, Vec3 scale, Vec3 right, Vec3 up, Vec3 back, Mat43 *pal)
{
    u32 f = frame_index(m, frame);
    for (u32 i = 0; i < m->nnodes; i++) {
        Vec3 t = m->t[i], r = m->r[i], s = m->s[i];
        if (m->nframes) t = m->anim[f * m->nnodes + i].t, r = m->anim[f * m->nnodes + i].r, s = m->anim[f * m->nnodes + i].s;
        if (i == 0) {
            Vec3 rr = { rot.x + r.x, rot.y + r.y, rot.z + r.z };
            Vec3 sc = { scale.x * s.x, scale.y * s.y, scale.z * s.z };
            pal[0] = ssb64_wpmodel_pose(m->mode, pos, rr, sc, right, up, back);
        } else {
            Mat43 local = rpy_scale(t, r, s);
            s32 p = m->parent[i];
            if (p >= 0) mat43_mul(&pal[i], &pal[p], &local);
            else pal[i] = local;
        }
    }
}

void ssb64_wpmodel_pose_held(const SSB64WpModel *m, const Mat43 *hand, Vec3 scale, Mat43 *pal)
{
    Mat43 h = *hand;
    for (int r = 0; r < 3; r++) {   // the joint's scale taken out of each axis
        f32 l = sqrtf(h.m[r][0] * h.m[r][0] + h.m[r][1] * h.m[r][1] + h.m[r][2] * h.m[r][2]);
        if (l != 0.0F) l = 1.0F / l;
        h.m[r][0] *= l, h.m[r][1] *= l, h.m[r][2] *= l;
    }
    for (u32 i = 0; i < m->nnodes; i++) {
        u32 d = (i + 1 < m->nnodes) ? i + 1 : i;
        Vec3 sc = m->s[d];
        if (i == 0) sc = (Vec3){ sc.x * scale.x, sc.y * scale.y, sc.z * scale.z };
        Mat43 local = rpy_scale(m->t[d], m->r[d], sc);
        s32 p = (i == 0) ? -2 : m->parent[i];
        if (p == -2) mat43_mul(&pal[i], &h, &local);
        else if (p >= 0) mat43_mul(&pal[i], &pal[p], &local);
        else pal[i] = local;
    }
}
