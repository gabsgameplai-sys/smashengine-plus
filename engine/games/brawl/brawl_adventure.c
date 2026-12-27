// brawl_adventure.c — the Subspace Emissary's level placement data (brawl_adventure.h; research/brawl/subspace.md §11).
// ref: sora_adv_stage.rel (module 40, lifted with tools/brawl_relimg.py + tools/brawl_lift.py; offsets are its .text): m40:2b6c reads the
// three BLOCs, m40:38c0 calls one create function per gimmick tag, m40:2b6c makes the GET1 / GET2 / GEG1 triggers, m40:12278 /
// m40:12f14 are the enemy generator. Claims brawl.adv.*.
#include "brawl_adventure.h"
#include "sm_be.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define T BADV_EV_TRACED
#define I BADV_EV_INFERRED
// tag, class, role, category, size, model, coll, pos, rot, path, evidence (model, pos, path), ref.
// model / coll: the bytes the create function passes (m40:38c0's callees); pos / rot: the class startup's setPos / setRot (vtable
// +0x9c); path: a motion path model index. An entry with no model places no model (a trigger, an area, a sound).
static const BrawlAdvType kTypes[] = {
    // the gimmicks (BLOC 5), in the game's tag table order
    { "GMWA", "grAdventureSwitch", "switch", "object", 152, 0x11, 0x12, 0x00, 0x08, 0x22, T, T, T,
      "m40:b6b8 -> m40:23d40; grYakumonoSwitch::startup (pos +0, rot +8, motion path data +0x1C)", 0, NULL },
    { "GMWO", "grAdventureAttackSwitchOnce", "one-time switch", "object", 152, 0x11, 0x12, 0x00, 0x08, 0x22, T, I, I,
      "m40:a008 -> m40:32308 (the switch's layout)", 0, NULL },
    { "GET1", "stTrigger::setAreaTrigger", "area trigger", "logic", 24, -1, -1, -1, -1, -1, T, T, T, "m40:2b6c (createTrigger(5, +0x14))", 0, NULL },
    { "GET2", "stTrigger::setCameraTrigger", "camera area", "logic", 24, -1, -1, -1, -1, -1, T, T, T, "m40:2b6c (createTrigger(7, +0x14))", 0, NULL },
    { "GFRT", "stCommonGimmick::createGimmickFrameTrigger", "frame trigger", "logic", 20, -1, -1, -1, -1, -1, T, T, T, "m40:cb94", 0, NULL },
    { "GFT2", "stActTriggerFrameCB", "frame trigger", "logic", 12, -1, -1, -1, -1, -1, T, T, T, "m40:cabc", 0, NULL },
    { "GITR", "stTrigger::setKeyAreaTrigger", "key area trigger", "logic", 56, -1, -1, -1, -1, -1, T, T, T, "m40:c9c0", 0, NULL },
    { "GTRR", "stTrigger::setTruckAreaTrigger", "cart area trigger", "logic", 24, -1, -1, -1, -1, -1, T, T, T, "m40:c910", 0, NULL },
    { "GEPT", "stTrigger::setPluralTrigger", "plural trigger", "logic", 28, -1, -1, -1, -1, -1, T, T, T, "m40:c860", 0, NULL },
    { "GEG1", "stActTriggerEnemyPop", "enemy generator", "enemy", 132, -1, -1, 0x28, -1, 0x06, T, T, T,
      "m40:2b6c -> m40:12278 (copies it), m40:12f14 (emCreate's parameters: kind +0x1C, position +0x28..0x30), m40:12850", 0, NULL },
    { "GFG1", "fighter generator", "fighter spawn", "enemy", 84, -1, -1, -1, -1, -1, I, I, I, "m40:d24 reads the tag (not followed)", 0, NULL },
    { "GFSR", "m40:c7c0", "", "logic", 80, -1, -1, -1, -1, 0x06, T, T, I, "m40:c7c0 (not followed)", 0, NULL },
    { "GCAM", "grGimmickCameraDemoPath", "camera demo path", "logic", 36, 0x06, -1, -1, -1, -1, T, T, T, "m40:c428 (grGimmickMotionPath::create(+6))", 0, NULL },
    { "GITM", "stActTriggerCreateItem", "item trigger", "logic", 24, -1, -1, -1, -1, -1, T, T, T, "m40:9100", 0, NULL },
    { "GRIM", "", "", "logic", 0, -1, -1, -1, -1, -1, T, T, T, "in the tag table, no create (not on the disc)", 0, NULL },
    { "GFIM", "stActTriggerCreateFixedItem", "fixed item trigger", "logic", 24, -1, -1, -1, -1, -1, T, T, T, "m40:9010", 0, NULL },
    { "GNDV", "", "", "logic", 48, -1, -1, -1, -1, -1, T, T, T, "in the tag table, not in m40:38c0 (not followed)", 0, NULL },
    { "GQUK", "stActTriggerQuake", "quake trigger", "logic", 28, -1, -1, -1, -1, -1, T, T, T, "m40:93dc", 0, NULL },
    { "GEFF", "stActTriggerEffect", "effect trigger", "logic", 40, -1, -1, -1, -1, -1, T, T, T, "m40:92d0", 0, NULL },
    { "GSTG", "grAdventureStaticModel", "static model", "prop", 28, 0x18, 0x19, 0x00, 0x14, -1, T, T, T,
      "m40:a9f4 -> m40:2de24; startup m40:2df10 (setPos(+0, xyz), setRot(+0xC, xyz))", 0, NULL },
    { "GMOV", "grAdventureMoveGround", "moving platform", "moving", 492, 0x44, 0x45, -1, -1, 0x06, T, T, I, "m40:b378", 0, NULL },
    { "GMV4", "grAdventureMove4Ground", "moving platform (four paths)", "moving", 556, 0x44, 0x45, -1, -1, -1, T, T, T, "m40:b21c -> m40:26104", 0, NULL },
    { "GSHT", "grAdventureShutter", "shutter", "object", 496, 0x44, 0x45, -1, -1, -1, T, T, T, "m40:b0c0 -> m40:3116c", 0, NULL },
    { "GMOT", "grAdventureMotionGround", "animated ground", "moving", 484, 0x3C, 0x3D, -1, -1, -1, T, T, T, "m40:af64", 0, NULL },
    { "GMOA", "grAdventureMotionGroundAttach", "animated ground (attached)", "moving", 508, 0x3C, 0x3D, 0x1E4, -1, -1, T, T, T,
      "m40:ae08 -> m40:334a8; startup m40:33554 (setPos(+0x1E4, xyz), setRot(+0x1F0, xyz))", 0, NULL },
    { "GMVA", "grAdventureMoveAttackGround", "moving hazard", "hazard", 584, 0x44, -1, -1, -1, 0x06, T, T, I, "m40:c184 -> m40:27748", 0, NULL },
    { "GMCA", "grAdventureMoveCircleAttackGround", "circling hazard", "hazard", 612, 0x44, -1, -1, -1, -1, T, T, T, "m40:c088 -> m40:2992c", 0, NULL },
    { "GMEA", "grAdventureMoveAttackGround", "moving hazard", "hazard", 588, 0x44, -1, -1, -1, 0x06, T, T, I, "m40:becc -> m40:27748", 0, NULL },
    { "GMTA", "grAdventureMotionAttackGround", "animated hazard", "hazard", 576, 0x3C, -1, -1, -1, -1, T, T, T, "m40:bd1c -> m40:2a4e8", 0, NULL },
    { "GBRF", "grAdventureBreakFloor", "breakable floor", "platform", 484, 0x00, 0x01, -1, -1, -1, T, T, T, "m40:acac -> m40:26fb0", 0, NULL },
    { "GFRK", "grAdventureFallingRock", "falling rock", "hazard", 648, 0x44, 0x45, -1, -1, -1, T, T, T, "m40:a688 -> m40:2a13c", 0, NULL },
    { "GFPR", "grAdventureFirePillar", "fire pillar", "hazard", 672, 0x3C, -1, 0x240, 0x248, -1, T, T, T,
      "m40:a4d8 -> m40:2af48; startup m40:2b048 (setPos(+0x240), setRot(+0x248))", 0, NULL },
    { "GMAO", "grAdventureMoveAttackTriggerOnce", "one-shot moving hazard", "hazard", 0, 0x44, -1, -1, -1, -1, T, T, T, "m40:a180 -> m40:31d40", 0, NULL },
    { "GMRL", "grAdventureRingLift", "ring lift", "platform", 500, 0x44, 0x45, -1, -1, -1, T, T, T, "m40:9eac -> m40:32798", 0, NULL },
    { "GELA", "grAdventureElasticity", "elastic platform", "platform", 44, 0x1C, 0x1D, 0x00, 0x08, -1, T, T, T,
      "m40:9bf4 -> m40:371bc; startup m40:372c4 (setPos(+0), setRot(+8))", 0, NULL },
    { "GTIK", "grAdventureTikuwa", "sinking platform", "platform", 48, 0x20, 0x21, 0x00, 0x08, -1, T, T, T,
      "m40:9a98 -> m40:3776c; startup m40:3786c (setPos(+0), setRot(+8))", 0, NULL },
    { "GBC2", "grAdventureBarrelCannon", "barrel cannon", "object", 336, 0xCC, -1, 0x30, 0x38, 0x06, T, T, T,
      "m40:d32c -> m40:1a610(.., 0); startup m40:1a868 (motion path data +0, setPos(+0x30), setRot(+0x38))", 0, NULL },
    { "GBC1", "grAdventureBarrelCannon", "barrel cannon", "object", 328, 0xCC, -1, 0x30, 0x38, 0x06, T, T, T,
      "m40:d42c -> m40:1a610(.., 1); startup m40:1a868", 0, NULL },
    { "GSPR", "grGimmickAdvSpring", "spring", "object", 80, 0x48, 0x49, 0x30, 0x38, -1, T, T, T,
      "m40:ab50; grGimmickAdvSpring::startup (setPos(+0x30), setRot(+0x38))", 0, NULL },
    { "GCAT", "stCommonGimmick::createGimmickCatapult", "catapult", "object", 84, 0x50, -1, -1, -1, 0x06, I, T, I,
      "m40:d288 (the model +0x50 and its path +0x06 from the data: AdvGdtCatapult01, catapult_01)", 0, NULL },
    { "GLAD", "stCommonGimmick::createGimmickLadder", "ladder", "object", 152, 0x30, -1, -1, -1, 0x06, I, T, I,
      "m40:c334 (the model byte +0x30 and its node name +0x34 from the data: \"hashigo01\")", 0, NULL },
    { "GTRC", "grAdventureMoveGround", "moving ground (cart track)", "moving", 636, 0x44, -1, -1, -1, -1, T, T, T, "m40:bc20 -> m40:2c63c", 0, NULL },
    { "GWND", "stCommonGimmick::createGimmickWind2", "wind area", "logic", 124, -1, -1, -1, -1, -1, T, T, T, "m40:bb2c", 0, NULL },
    { "GWD2", "stTrigger::setWindTrigger", "wind trigger", "logic", 76, -1, -1, -1, -1, -1, T, T, T, "m40:ba1c", 0, NULL },
    { "GBLT", "stCommonGimmick::createGimmickBeltConveyor2", "conveyor belt", "logic", 64, -1, -1, -1, -1, -1, T, T, T, "m40:b978", 0, NULL },
    { "GWAT", "stCommonGimmick::createGimmickWaterArea", "water area", "logic", 56, -1, -1, -1, -1, -1, T, T, T, "m40:b8d4", 0, NULL },
    { "GHPE", "stCommonGimmick::createGimmickHitPointEffectArea", "damage area", "logic", 48, -1, -1, -1, -1, -1, T, T, T, "m40:b830", 0, NULL },
    { "GELE", "grAdventureElevator", "elevator", "platform", 68, 0x30, 0x31, -1, -1, -1, T, T, T, "m40:9d50 -> m40:33b84 (the stops model +0x32 from the data: elv_posNN)", 0x32, "elevator stops" },
    { "GMSJ", "stActTriggerStepJump", "step jump trigger", "logic", 12, -1, -1, -1, -1, -1, T, T, T, "m40:d174 (the class by name, inferred)", 0, NULL },
    { "GDOR", "grAdventureDoor", "door", "object", 144, 0x36, -1, 0x38, -1, 0x06, T, T, I,
      "m40:d074 -> m40:24c94(+0x36, jump +0x30); startup m40:24e58 (area +0x20, setPos(+0x38), difficulty floats +0x54)", 0, NULL },
    { "GDBF", "grAdventureDoorBombFactory", "door (bomb factory)", "object", 144, 0x36, -1, 0x38, -1, 0x06, T, I, I, "m40:cf74 -> m40:3a164", 0, NULL },
    { "GDTP", "grAdventureDoorThreePin", "door (three pins)", "object", 160, 0x36, -1, 0x38, -1, -1, T, I, T, "m40:ce74 -> m40:3a34c", 0, NULL },
    { "GDBS", "grAdventureDoorBoss", "door (boss)", "object", 304, 0x36, -1, 0x38, -1, -1, T, I, T, "m40:cd74 -> m40:3b538", 0, NULL },
    { "GWAP", "grAdventureWarpZone", "warp zone", "object", 128, 0x50, -1, -1, -1, -1, T, T, T, "m40:cc38 -> m40:37dbc", 0, NULL },
    { "GSAV", "grAdventureSavePoint", "save point", "object", 52, 0x30, -1, 0x28, -1, -1, T, T, T,
      "m40:964c -> m40:3bf90; startup m40:3c094 (setPos(+0x28))", 0, NULL },
    { "GLOK", "stTrigger (lock)", "lock", "logic", 24, -1, -1, -1, -1, -1, T, T, T, "m40:c6dc", 0, NULL },
    { "GLK2", "stTrigger (lock)", "lock", "logic", 24, -1, -1, -1, -1, -1, T, T, T, "m40:c5f8", 0, NULL },
    { "GBLK", "grAdventureBlockPos", "block", "platform", 64, 0x2C, -1, -1, -1, -1, T, T, T, "m40:b5c4 -> m40:1c014 (the layout model +0x2C; the block model +0x29 from the data)", 0x29, "block" },
    { "GSBK", "grAdventureBlockSympatheticManager", "linked blocks", "platform", 88, 0x2C, -1, -1, -1, -1, T, T, T, "m40:b4d4 -> m40:220f8 (the layout model +0x2C; the block model +0x29 from the data)", 0x29, "block" },
    { "GMIN", "grAdventureMineManager", "mines", "hazard", 144, 0x85, -1, -1, -1, -1, T, T, T, "m40:a330 -> m40:2ed9c (the positions model +0x85: mine_posNN; the mine model +0x84 from the data)", 0x84, "mine" },
    { "GENC", "grAdventureEnemyCreator", "enemy generator object", "object", 172, 0x7C, -1, 0x68, -1, -1, T, T, T,
      "m40:8e60 -> m40:35acc; startup m40:35be8 (setPos(+0x68))", 0, NULL },
    { "GDMD", "", "", "logic", 100, -1, -1, -1, -1, -1, T, T, T, "in the tag table, not in m40:38c0 (not followed)", 0, NULL },
    { "GBKI", "", "", "logic", 0, -1, -1, -1, -1, -1, T, T, T, "in the tag table (not on the disc)", 0, NULL },
    { "GIBS", "", "", "logic", 0, -1, -1, -1, -1, -1, T, T, T, "in the tag table (not on the disc)", 0, NULL },
    { "GIB2", "grAdventureNewItemBox", "item box", "object", 84, 0x2C, 0x2D, 0x30, -1, 0x06, T, T, T,
      "m40:94c4 -> m40:3c590; startup m40:3c6c8 (motion path data +0, setPos(+0x30))", 0, NULL },
    { "GMPS", "grAdventurePunchSlider", "punch slider", "hazard", 288, 0xF8, -1, -1, -1, 0x0E, T, T, I,
      "m40:d628 -> m40:1a240 (the rail model +0x0E from the data: PunchSlider_NN)", 0, NULL },
    { "GPS2", "grAdventurePunchSlider", "punch slider", "hazard", 288, 0xF8, -1, -1, -1, 0x0E, T, T, I, "m40:d52c -> m40:25acc", 0, NULL },
    { "GSCN", "stActTriggerChangeScene", "scene change trigger", "logic", 28, -1, -1, -1, -1, -1, T, T, T, "m40:a898", 0, NULL },
    { "GCMP", "grFixedPathCollection", "camera path", "logic", 8, -1, -1, -1, -1, -1, T, T, T, "m40:978c", 0, NULL },
    { "GKNG", "grAdventureKingStatue", "king statue", "object", 600, 0x44, -1, -1, -1, -1, T, T, T, "m40:98e8 -> m40:38488", 0, NULL },
    { "GFIN", "grAdventureFinal", "final", "object", 4, 0x00, -1, -1, -1, -1, T, T, T, "m40:91e8 -> m40:3d6e4", 0, NULL },
    { "EPBM", "stActTriggerEnemyPop", "enemy generator data", "enemy", 240, -1, -1, -1, -1, -1, T, T, T, "GEG1 +0x08 (m40:2b6c)", 0, NULL },
    { "EPSP", "stActTriggerEnemyPop", "enemy generator data", "enemy", 0, -1, -1, -1, -1, -1, T, T, T, "GEG1 +0x0A (m40:2b6c)", 0, NULL },
    // the sounds (BLOC 8: m40:2b6c's own tags)
    { "GSND", "stActTriggerSound", "sound trigger", "logic", 80, -1, -1, -1, -1, -1, T, T, T, "m40:2b6c -> m40:13fb0 (createTrigger(11, +0x3C))", 0, NULL },
    { "GASD", "stActTriggerAreaSound", "area sound", "logic", 52, -1, -1, -1, -1, -1, T, T, T, "m40:2b6c -> m40:14988 (createTrigger(11, +0x1C))", 0, NULL },
};
#undef T
#undef I

u32 brawl_adv_type_count(void) { return sizeof kTypes / sizeof kTypes[0]; }
const BrawlAdvType *brawl_adv_type_at(u32 i) { return i < brawl_adv_type_count() ? &kTypes[i] : NULL; }

const BrawlAdvType *brawl_adv_type(const char *tag)
{
    for (u32 i = 0; i < brawl_adv_type_count(); i++)
        if (!memcmp(kTypes[i].tag, tag, 4)) return &kTypes[i];
    return NULL;
}

static s16 byte_at(const u8 *d, u32 size, s16 off)
{
    if (off < 0 || (u32)off >= size || d[off] == 0xFF) return -1;
    return d[off];
}

static bool push_rec(BrawlAdvLevel *l, const char *tag, u8 bloc, const u8 *d, u32 size)
{
    if (l->nrec >= BADV_MAX_REC) return false;
    BrawlAdvRec *r = &l->rec[l->nrec];
    memset(r, 0, sizeof *r);
    memcpy(r->tag, tag, 4);
    r->bloc = bloc, r->data = d, r->size = size;
    r->type = brawl_adv_type(tag);
    for (u32 i = 0; i < l->nrec; i++)
        if (!memcmp(l->rec[i].tag, tag, 4)) r->index++;
    r->model = r->coll = r->path = r->part = -1;
    if (!r->type) {
        l->unknown_tags++;
    } else {
        const BrawlAdvType *t = r->type;
        r->model = byte_at(d, size, t->model);
        r->coll = byte_at(d, size, t->coll);
        r->path = byte_at(d, size, t->path);
        r->part = t->part > 0 ? byte_at(d, size, t->part) : -1;
        if (t->pos >= 0 && (u32)t->pos + 8 <= size) {
            r->has_pos = true;
            r->x = be_f32(d + t->pos), r->y = be_f32(d + t->pos + 4);
            if (t->rot >= 0 && (u32)t->rot + 4 <= size) r->rot = be_f32(d + t->rot);
        }
    }
    l->nrec++;
    return true;
}

static void read_bloc(BrawlAdvLevel *l, const u8 *d, u32 size, u8 bloc)
{
    if (size < 16 || memcmp(d, "BLOC", 4)) return;
    u32 n = be_u32(d + 4);
    if (16 + (u64)n * 4 > size) return;
    for (u32 k = 0; k < n; k++) {
        u32 o = be_u32(d + 16 + k * 4);
        u32 end = k + 1 < n ? be_u32(d + 16 + (k + 1) * 4) : size;
        if (o + 8 > size || end > size || end < o) continue;
        char tag[5] = { 0 };
        memcpy(tag, d + o, 4);
        u32 c = be_u32(d + o + 4);
        if (8 + (u64)c * 4 > end - o) continue;
        for (u32 i = 0; i < c; i++) {
            u32 e = be_u32(d + o + 8 + i * 4);
            u32 ee = i + 1 < c ? be_u32(d + o + 8 + (i + 1) * 4) : end - o;
            if (e >= ee || o + ee > end) continue;
            push_rec(l, tag, bloc, d + o + e, ee - e);
        }
    }
}

bool brawl_adv_level_open(const BrawlArc *pac, BrawlAdvLevel *l, char *err, size_t errlen)
{
    memset(l, 0, sizeof *l);
    l->rec = calloc(BADV_MAX_REC, sizeof *l->rec);
    // the level's archive (the child holding the BLOCs) and the enemies' archive (Enm<Name> pairs by kind)
    for (u32 i = 0; i < pac->nchildren; i++) {
        if (pac->child[i].redirect >= 0) continue;
        u8 *own = NULL;
        u32 sz;
        const u8 *d = brawl_arc_child_bytes(pac, i, &sz, &own);
        BrawlArc in;
        if (d && sz > 4 && !memcmp(d, "ARC", 3) && brawl_arc_parse(d, sz, &in)) {
            for (u32 k = 0; k < in.nchildren; k++) {
                const BrawlArcChild *c = &in.child[k];
                if (c->redirect >= 0 || c->type != 1) continue;
                u8 *o2 = NULL;
                u32 s2;
                const u8 *b = brawl_arc_child_bytes(&in, k, &s2, &o2);
                if (b && s2 > 16 && !memcmp(b, "BLOC", 4) && l->nbloc < BADV_MAX_BLOC &&
                    (c->index == BADV_BLOC_GIMMICK || c->index == BADV_BLOC_ENEMY || c->index == BADV_BLOC_SOUND)) {
                    u8 *copy = malloc(s2);
                    memcpy(copy, b, s2);
                    l->bloc[l->nbloc++] = copy;
                    read_bloc(l, copy, s2, (u8)c->index);
                } else if (b && s2 > 0x40 && !memcmp(b, "ARC", 3) && (c->index & 1) == 0 && c->index / 2 < 64) {
                    BrawlArc e;   // an enemy's script archive "Enm<Name>" at child 2k
                    if (brawl_arc_parse(b, s2, &e)) {
                        if (!strncmp(e.name, "Enm", 3) && !strstr(e.name, "Brres"))
                            snprintf(l->enemy[c->index / 2], sizeof l->enemy[0], "%s", e.name);
                        brawl_arc_free(&e);
                    }
                }
                free(o2);
            }
            brawl_arc_free(&in);
        }
        free(own);
    }
    if (!l->nbloc) {
        snprintf(err, errlen, "no BLOC placement data");
        brawl_adv_level_free(l);
        return false;
    }
    // the generators and the doors
    l->spawn = calloc(l->nrec ? l->nrec : 1, sizeof *l->spawn);
    l->door = calloc(l->nrec ? l->nrec : 1, sizeof *l->door);
    for (u32 i = 0; i < l->nrec; i++) {
        const BrawlAdvRec *r = &l->rec[i];
        const u8 *d = r->data;
        if (!memcmp(r->tag, "GEG1", 4) && r->size >= 0x84) {
            BrawlAdvSpawn *s = &l->spawn[l->nspawn++];
            s->rec = (u16)i;
            s->kind = be_u16(d + 0x1C);
            s->x = be_f32(d + 0x28), s->y = be_f32(d + 0x2C), s->z = be_f32(d + 0x30);
            s->count = d[0x66], s->min_level = d[0x65], s->facing = d[0x67];
            s->path = r->path;
            s->chance = be_f32(d + 0x48);
            s->delay = be_f32(d + 0x4C), s->delay_rand = be_f32(d + 0x50);
            s->respawn = be_f32(d + 0x58), s->respawn_chance = be_f32(d + 0x5C);
            s->trigger = be_u32(d + 0x7C), s->done = be_u32(d + 0x80);
            s->epbm = be_u16(d + 0x08), s->epsp = be_u16(d + 0x0A);
        } else if (r->type && !strncmp(r->type->cls, "grAdventureDoor", 15) && r->size >= 0x40) {
            BrawlAdvDoor *o = &l->door[l->ndoor++];
            o->rec = (u16)i;
            o->jump = be_u32(d + 0x30);
            o->x = be_f32(d + 0x38), o->y = be_f32(d + 0x3C);
        }
    }
    return true;
}

void brawl_adv_level_free(BrawlAdvLevel *l)
{
    for (u32 i = 0; i < l->nbloc; i++) free(l->bloc[i]);
    free(l->rec), free(l->spawn), free(l->door);
    memset(l, 0, sizeof *l);
}

u32 brawl_adv_level_model_refs(const BrawlAdvLevel *l, s32 m, int how, u16 *out, u32 max)
{
    u32 n = 0;
    for (u32 i = 0; i < l->nrec; i++) {
        const BrawlAdvRec *r = &l->rec[i];
        if ((how == BADV_REF_PATH ? r->path : how == BADV_REF_PART ? r->part : r->model) != m || m < 0) continue;
        if (n < max) out[n] = (u16)i;
        n++;
    }
    return n;
}

u32 brawl_adv_jumps(const u8 *d, u32 size, BrawlAdvJump *out, u32 max)
{
    if (size < 16 || memcmp(d, "ADSJ", 4)) return 0;
    u32 n = be_u32(d + 4), w = 0;
    for (u32 i = 0; i < n && w < max; i++) {
        if (16 + (u64)(i + 1) * 4 > size) break;
        u32 o = be_u32(d + 16 + i * 4);
        if (o + 0x2C > size) continue;
        BrawlAdvJump *j = &out[w++];
        j->from = be_u32(d + o);
        memcpy(j->flags, d + o + 4, 4);
        j->to = be_u32(d + o + 8);
        memcpy(j->name, d + o + 12, 32);
        j->name[32] = 0;
    }
    return w;
}
