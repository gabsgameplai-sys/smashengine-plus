// sm4sh_layout.h: RAM layout of Super Smash Bros. for Wii U (USA, 00050000-10144F00) for two
// builds of cross_f.rpx: v16 (base game, Rev 9 disc) and v304 (the 1.1.7 update). Text at
// 0x02000000, data at 0x10000000 under Cemu in both. Every value was found with the Cemu probe's
// research server or by matching v16's code in v304's; ADDRESSES.md says how.
#pragma once
#include <stdint.h>

// Per-build values. Every address and offset the probe reads lives in SM4SH_LAYOUT: a name, its
// v16 value (base game, Rev 9 disc) and its v304 value (the 1.1.7 update). The probe picks the
// build by cross_f's checksum when the module loads (sm4sh_layout_select) and each name below
// reads the selected build's value. ADDRESSES.md says how each was found.
#define SM4SH_LAYOUT(X) \
    /* code (hooks) */ \
    X(SM4SH_SCENE_UPDATE,              0x0286A4BCu, 0x02ABAED0u ) /* scene base-class update (vfunc +0x54), r3 = scene; */ \
    X(SM4SH_PADCOPY_AFTER_REFRESH_A,   0x020035C0u, 0x02003694u ) /* in pad copy 0x02003528, after src->refresh() */ \
    X(SM4SH_PADCOPY_AFTER_REFRESH_B,   0x02003624u, 0x020036F8u ) /* same, other branch (src flag +0x82 set) */ \
    /* direct match setup through the title's demo battle (v304 only; 0 = not found for v16) */ \
    X(SM4SH_VT_TITLE_SEQ,              0,           0x10036110u ) /* title sequence scene (runs the title and its demo) */ \
    X(SM4SH_DEMO_ENTRY,                0,           0x0224B094u ) /* its "start the demo battle" member, r3 = the sequence */ \
    X(SM4SH_DEMO_SETUP_CALL,           0,           0x0297C8BCu ) /* demo picker: bl setup(ids, per-player, count, stage, entrances) */ \
    X(SM4SH_DEMO_RULES_CALL,           0,           0x0297C8C4u ) /* demo picker: bl demo_rules(0x19) */ \
    X(SM4SH_DEMO_SETUP_DONE,           0,           0x0297C8CCu ) /* demo picker, after the per-player fill (bl 0x030177E4) */ \
    X(SM4SH_CUSTOM_SET_LOAD,           0,           0x02E14E88u ) /* a fighter's custom specials: after bl 0x02E11B08 (r3 = the set, u32 +0xCC..+0xD8) */ \
    X(SM4SH_VS_RULES,                  0,           0x02176C04u ) /* VS rules builder (as the VS menus call it; mode 0) */ \
    X(SM4SH_RULES_APPLY,               0,           0x03013858u ) /* apply(mode, rules block) */ \
    X(SM4SH_PLAYERS,                   0,           0x10472888u ) /* player setup records, 0x3A0 each: +0 fighter id, +1 kind, +2 type */ \
    X(SM4SH_SCENE_FACTORY,             0x02EC4EF0u, 0x03163B3Cu ) /* creates a scene object by id, seeds RNG 2 */ \
    /* the MSC interpreter (v304 only): its `sys` opcode handler's native call (ADDRESSES.md "MSC") */ \
    X(SM4SH_MSC_SYS_CALL,              0,           0x0337C6B8u ) /* bctrl fn(ctx r3, {argv, argc} r4); r6 sys id, r10 argc, r30 pc */ \
    X(SM4SH_MSC_SYS_RET,               0,           0x0337C6BCu ) /* after it: r3 the result */ \
    /* scenes (r3 of SM4SH_SCENE_UPDATE) */ \
    X(SCENE_VTABLE,                    0x54,        0x54        )  \
    X(SM4SH_VT_CSS,                    0x100078D0u, 0x100088B8u ) /* character select */ \
    X(SM4SH_VT_SSS,                    0x100336C8u, 0x10035510u ) /* stage select */ \
    X(SM4SH_VT_BATTLE,                 0x1011979Cu, 0x1014BAC4u ) /* VS battle */ \
    X(CSS_HANDS,                       0x148,       0x15C       ) /* -> cursor ("hand") objects */ \
    X(CSS_HAND_P1,                     0xF8,        0xF8        ) /* f32 x, y of P1's hand, 1920x1080 space */ \
    X(SSS_CURSOR,                      0x14C,       0x160       ) /* -> stage cursor object */ \
    X(SSS_CURSOR_POS,                  0x10,        0x10        ) /* f32 x, y */ \
    /* static data */ \
    X(SM4SH_OBJPOOL_PTR,               0x102C06B0u, 0x102F6C30u ) /* -> battle object pool manager */ \
    X(POOL_FIGHTER_BASE,               0x28,        0x2C        ) /* -> fighter array (8 slots) */ \
    X(SM4SH_FIGHTER_STRIDE,            0x75A0u,     0x76B0u     )  \
    X(POOL_ENTRY_STRIDE,               0x18,        0x40        ) /* one entry per object kind: base, ids, capacity, counts */ \
    X(SM4SH_FIGHTER_NAMES,             0x102C83B0u, 0x102FF484u ) /* char*[] indexed by fighter kind */ \
    X(SM4SH_RNG_BASE,                  0x104FF470u, 0x105759C0u ) /* three 16-byte xorshift128 states (sead::Random) */ \
    X(SM4SH_BATTLE_FRAME,              0x104180D4u, 0x10470D14u ) /* u32 battle scene frames (= tick - 3) */ \
    X(SM4SH_CLOCK,                     0x1041F184u, 0x10477DD0u ) /* u32 match clock: frames since GO, 0 before */ \
    X(SM4SH_GAMEINFO,                  0x104180F0u, 0x10470D54u ) /* global battle/game info singleton */ \
    /* the match camera (v304 only; ADDRESSES.md "Match camera"): -> the render camera {fovy rad, aspect, near, far, eye, at, up}; the */ \
    /* camera controller's current pose and a second one sit before it in the same object */ \
    X(SM4SH_CAMERA_PTR,                0,           0x10573CD4u ) /* -> render camera (fovy at +0, eye +0x10, at +0x1C) */ \
    X(CAM_CUR_EYE,                     0,           0x230       ) /* render camera - this: the controller's current eye, at +0x10 */ \
    X(CAM_CUR_FOVY,                    0,           0x1BC       ) /* render camera - this: its fovy (radians) */ \
    X(CAM_TGT_EYE,                     0,           0xE0        ) /* render camera - this: a second pose's eye (its at, +0x10, is the current one's) */ \
    X(CAM_TGT_FOVY,                    0,           0x6C        ) /* render camera - this: the second pose's fovy (radians) */ \
    X(CAM_STAGE,                       0,           0x400       ) /* render camera - this: the stage block (min, max distance, swing x, y, ...) */ \
    X(GI_RNG_SEED,                     0x84,        0x84        ) /* seed copied into RNG state 2 at scene creation */ \
    X(GI_TIME_FRAMES,                  0x3C,        0x3C        ) /* u32 time limit in frames (0x1C20 = 2:00) */ \
    X(GI_ITEM_SWITCH,                  0x4C,        0x4C        ) /* 2 x 24-byte item on/off bitmasks (rules menu) */ \
    /* fighter object (slot in the fighter array) */ \
    X(FT_ENTRY_ID,                     0x00,        0x00        ) /* (slot << 16) | slot */ \
    X(FT_KIND,                         0x04,        0x04        ) /* fighter kind, index into SM4SH_FIGHTER_NAMES */ \
    X(FT_SLOT,                         0x08,        0x08        )  \
    X(FT_ACCESSOR_PTR,                 0x0C,        0x0C        ) /* == slot + FT_ACCESSOR */ \
    X(FT_ACCESSOR,                     0x230,       0x230       ) /* module accessor, embedded */ \
    X(FT_JUMPS_USED,                   0x688,       0x68C       ) /* u32, 0 on the ground, 1 after the first jump */ \
    X(FT_HITSTUN,                      0x77C,       0x780       ) /* u32 damage reaction frames left (counts after hitlag) */ \
    X(FT_PERCENT,                      0x1B14,      0x1B70      ) /* f32 damage */ \
    X(FT_SHIELD_HP,                    0x500,       0x504       ) /* f32 shield health (50 full; decays held, regrows released) */ \
    /* work variables and the hit module's timers (v304 only; 0 = not found for v16) */ \
    X(FT_WORK_INT_STATUS,              0,           0x46C       ) /* s32[]: status work int n (0x11000000 | n) at +4n */ \
    X(FT_WORK_INT_INSTANCE,            0,           0x688       ) /* s32[]: instance work int n (0x10000000 | n); 1 = FT_JUMPS_USED */ \
    X(FT_WORK_FLAG_INSTANCE,           0,           0x948       ) /* u32[]: instance flag n (0x20000000 | n) = bit n%32 of word n/32 */ \
    X(FT_WORK_FLOAT_INSTANCE,          0,           0x4F8       ) /* f32[]: instance float n (0x00000000 | n); 0x2F the fighter's meter (Little Mac, Cloud) */ \
    X(FT_XLU_FRAMES,                   0,           0x1B5C      ) /* u32 whole-body intangibility frames left */ \
    X(FT_INVINCIBLE_FRAMES,            0,           0x1B60      ) /* u32 whole-body invincibility frames left */ \
    X(FT_SHIELD_SCALE,                 0x6D00,      0x6DD8      ) /* f32[3] shield bubble scale, updated while the shield is up */ \
    X(FT_HURT_DESC,                    0x1470,      0x14CC      ) /* descriptor i at +0x40*i */ \
    X(HURT_DESC_STRIDE,                0x40,        0x40        )  \
    X(FT_HURT_LIST,                    0x1980,      0x19DC      ) /* collision object pointers, same order, 0-terminated */ \
    X(HD_OFFSET_A,                     0x00,        0x00        ) /* f32[3] capsule end, bone space */ \
    X(HD_OFFSET_B,                     0x0C,        0x0C        ) /* f32[3] other end */ \
    X(HD_RADIUS,                       0x18,        0x18        ) /* f32 */ \
    X(HD_BONE,                         0x1C,        0x1C        ) /* u32 bone index */ \
    X(HD_W24,                          0x24,        0x24        ) /* u32, 0..3 (a body-part class; not identified) */ \
    X(HD_COLL,                         0x30,        0x30        ) /* -> collision object */ \
    X(FT_HITBOX,                       0x1BFC,      0x1C5C      )  \
    X(HITBOX_STRIDE,                   0x80,        0x84        )  \
    X(HB_DAMAGE,                       0x18,        0x18        ) /* f32 base damage (before staleness) */ \
    X(HB_SIZE,                         0x1C,        0x1C        ) /* f32 radius; -1 in an unused slot */ \
    X(HB_ANGLE,                        0x20,        0x20        ) /* u32 angle in degrees, 361 = Sakurai angle */ \
    X(HB_KBG,                          0x24,        0x24        ) /* u32 knockback growth */ \
    X(HB_WKB,                          0x28,        0x28        ) /* u32 weight-based (set) knockback, 0 = none */ \
    X(HB_BKB,                          0x2C,        0x2C        ) /* u32 base knockback */ \
    X(HB_BONE,                         0x3C,        0x3C        ) /* u16 bone index (hi half of the word) */ \
    X(HB_COLL,                         0x64,        0x68        ) /* -> collision object while the hitbox is active, else 0 */ \
    X(CO_AABB,                         0x18,        0x18        ) /* f32 min x, min y, max x, max y (swept, padded) */ \
    X(CO_POS,                          0x44,        0x44        ) /* f32[3] centre (hitbox) / one capsule end (hurtbox) */ \
    X(CO_RADIUS,                       0x50,        0x50        ) /* f32 */ \
    X(CO_VEC,                          0x54,        0x54        ) /* f32[3] hitbox: sweep since last tick; hurtbox: other end - CO_POS */ \
    /* module accessor: module pointers */ \
    X(ACC_POSTURE,                     0x14,        0x18        )  \
    X(ACC_STATUS,                      0x1C,        0x20        )  \
    X(ACC_CONTROL,                     0x20,        0x24        )  \
    X(ACC_GROUND,                      0x28,        0x2C        )  \
    X(ACC_KINETIC,                     0x30,        0x34        )  \
    X(ACC_MOTION,                      0x40,        0x44        )  \
    X(ACC_STOP,                        0x44,        0x48        ) /* hitlag ("stop") module */ \
    X(ACC_ATTACK,                      0x4C,        0x50        ) /* attack module (vtable 0x100D22EC) */ \
    X(ACC_DAMAGE,                      0x50,        0x54        ) /* damage module (vtable 0x100FB1F8) */ \
    X(ACC_HIT,                         0x54,        0x58        ) /* hit (hurtbox status) module (vtable 0x1007D168) */ \
    X(ACC_SHIELD,                      0x7C,        0x80        ) /* shield module (vtable 0x100F9428) */ \
    /* attack module */ \
    X(AT_ACTIVE,                       0x18,        0x18        ) /* u32 1 while any hitbox is active */ \
    X(AT_COUNT,                        0x4C,        0x4C        ) /* u32 hitboxes of the current attack */ \
    X(AT_SHIELD_PUSH,                  0x5C,        0x5C        ) /* f32 attacker's shield pushback speed */ \
    X(AT_HIT_TICK,                     0xC4,        0xC4        ) /* u32 this tick's contacts: 2 fighter hit, 4 shield hit */ \
    X(AT_HIT_ALL,                      0xC8,        0xC8        ) /* u32 same, accumulated over the attack */ \
    X(AT_STALE,                        0xF0,        0xF0        ) /* f32 damage multiplier of the current attack (1.05 fresh) */ \
    /* damage module: the last hit taken (kept until the next one) */ \
    X(DM_KNOCKBACK,                    0x6C,        0x6C        ) /* f32 knockback */ \
    X(DM_W70,                          0x70,        0x70        ) /* u32 */ \
    X(DM_W74,                          0x74,        0x74        ) /* u32 */ \
    X(DM_POS,                          0x80,        0x80        ) /* f32[3] contact point */ \
    X(DM_LR,                           0x98,        0x98        ) /* f32 -1/+1 */ \
    X(DM_HITSTUN,                      0x9C,        0x9C        ) /* f32 knockback * 0.4; FT_HITSTUN is its floor */ \
    X(DM_HITLAG,                       0xA0,        0xA0        ) /* u32 victim hitlag frames */ \
    X(DM_DAMAGE,                       0xA8,        0xA8        ) /* f32 damage dealt (after staleness) */ \
    /* hit module */ \
    X(HT_STATUS,                       0x64,        0x68        ) /* u32 whole-body hurtbox status: 0 normal, 2 in a spot dodge */ \
    /* shield module */ \
    X(SH_ACTIVE,                       0x28,        0x28        ) /* u32 1 while the shield is up (GuardOn..Guard/GuardDamage) */ \
    /* posture module */ \
    X(POS_POS,                         0x10,        0x10        ) /* f32[3] */ \
    X(POS_PREV_POS,                    0x1C,        0x1C        ) /* f32[3] */ \
    X(POS_LR,                          0x60,        0x60        ) /* f32 facing, +1 right / -1 left */ \
    X(POS_ROT_Y,                       0x64,        0x64        ) /* f32 model yaw in degrees (+90 facing right) */ \
    /* status module */ \
    X(ST_KIND,                         0x48,        0x48        ) /* status kind (same ids as Ultimate's common statuses) */ \
    X(SM4SH_STATUS_ENTRY,              0x13B,       0x14F       ) /* entrance status (v304 adds 0x14 statuses below it) */ \
    X(ST_SITUATION,                    0x84,        0x84        ) /* 0 ground, 2 air (Ultimate's SITUATION_KIND_*) */ \
    X(ST_REQUEST,                      0,           0x54        ) /* s32 the status asked for (-1 none): MSC sys 0x18 selector 3 writes it, 0xd reads it (the playtest's place) */ \
    X(EN_MOTION_CARRY,                 0,           0x60        ) /* motion energy (0) +: f32 x, y the speed it carries into the next status's setup */ \
    X(GR_AIR,                          0,           0x24        ) /* ground module +: u32 0 on the ground, 4 in the air; +0x28 3 / 5 with it */ \
    X(ST_AIR,                          0,           0x7C        ) /* status module +: u32 0 on the ground, 4 in the air (ST_SITUATION + 4 its copy) */ \
    X(GR_SHAPE,                        0,           0x18        ) /* ground module +: -> its collision shape (the playtest's place) */ \
    X(GR_CENTRE,                       0,           0x80        ) /* ground module +: f32 x, y the body centre (position + half the shape's height) */ \
    X(GS_BOX,                          0,           0x1C0       ) /* shape +: f32 min x, min y, max x, max y */ \
    X(GS_POS,                          0,           0x1D0       ) /* shape +: f32 x, y the position; +0x1D8 the sweep's start (last frame's), +0x1E0 the last good one */ \
    X(ST_REQUEST_CLEAR,                0,           0x96        ) /* u8 that request's clear-buffer flag (status vfunc +0x12C) */ \
    /* stop module */ \
    X(SP_HITLAG,                       0x04,        0x04        ) /* u32 hitlag frames left (victim, and both sides of a shield hit) */ \
    X(SP_HITLAG_ATTACK,                0x1C,        0x1C        ) /* u32 attacker's hitlag frames left after hitting a fighter */ \
    /* motion module */ \
    X(MO_KIND,                         0x38,        0x38        )  \
    X(MO_FRAME,                        0x3C,        0x3C        ) /* f32 current animation frame */ \
    X(MO_PREV_FRAME,                   0x40,        0x40        )  \
    X(MO_RATE,                         0x48,        0x48        )  \
    X(MO_END_FRAME,                    0x58,        0x58        )  \
    /* kinetic module: energy objects */ \
    X(KI_ENERGY_PTRS,                  0x20,        0x18        ) /* 8 pointers, stride 0x10 */ \
    X(EN_SPEED,                        0x00,        0x00        ) /* f32 x, y */ \
    /* control module */ \
    X(CT_PAD,                          0x10,        0x10        ) /* the fighter's own copy of this tick's input */ \
    X(CT_SOURCE,                       0xA0,        0xA4        ) /* -> input source (human pad or CPU) */ \
    /* input source (vtable 0x1007D0DC) */ \
    X(SRC_PORT,                        0x04,        0x04        )  \
    X(SRC_BUTTONS,                     0x08,        0x08        ) /* game button bits (below) */ \
    X(SRC_STICK,                       0x0C,        0x0C        ) /* f32 x, y  (-1..1) */ \
    X(SRC_CSTICK,                      0x14,        0x14        ) /* f32 x, y */ \
    X(SRC_TRIGGER,                     0x1C,        0x1C        ) /* f32 l, r */ \
    /* weapons (articles; v304 only, 0 = not found for v16): pool entry 1 (ADDRESSES.md "Weapons") */ \
    X(POOL_WEAPON_BASE,                0,           0x6C        ) /* -> weapon array (pool entry 1: base, ids, capacity, counts) */ \
    X(SM4SH_WEAPON_STRIDE,             0,           0x1E20      )  \
    X(WP_ID,                           0,           0x00        ) /* u32 battle object id: 0x10000000 | slot << 16 */ \
    X(WP_KIND,                         0,           0x04        ) /* u32 weapon kind (Fox: 0x1A blaster, 0x1B blaster_bullet) */ \
    X(WP_ACCESSOR_PTR,                 0,           0x0C        ) /* == weapon + WP_ACCESSOR */ \
    X(WP_LIVE,                         0,           0x1C        ) /* u32 0x10000402 while in use, 0x10000300 free */ \
    X(WP_ACCESSOR,                     0,           0xD0        ) /* module accessor, embedded (fighter's module offsets) */ \
    X(WP_WORK_INT_INSTANCE,            0,           0x2E4       ) /* s32[]: instance work int n (0x10000000 | n); 4 = the life (frames left), 3 its start */ \
    X(WP_POS_OWNER_ID,                 0,           0x134       ) /* posture module +: the owner's battle object id (slot << 16); a reflect makes it the reflector's */ \
    X(WP_SPAWNER,                      0,           0x8C        ) /* accessor +0x1C module +: the port that generated it (a reflect keeps it) */ \
    X(WP_REFLECTED_BY,                 0,           0x48        ) /* accessor +0x1C module +: the reflector's battle object id (0x50000000 none) */ \
    X(WP_REFLECT_MUL,                  0,           0x50        ) /* accessor +0x1C module +: f32 damage and speed multipliers of the last reflect */ \
    X(AT_SLOTS,                        0,           0x40        ) /* attack module: -> hitbox slot array (fighter: FT_HITBOX) */ \
    X(AT_NSLOTS,                       0,           0x44        ) /* attack module: slots in it (the bullet: 2) */ \
    X(ACC_REFLECTOR,                   0,           0x84        ) /* reflector module (vtable 0x101299DC) */ \
    X(RF_STATUS,                       0,           0x28        ) /* reflector module: u32 4 while a reflector is up */ \
    X(RF_FLAGS,                        0,           0x48        ) /* reflector module: bit 24 on while up, bit 16 the tick it reflected */ \
    X(KI_WEAPON_SPEED,                 0,           0x130       ) /* weapon kinetic module: f32 x, y of its flight energy */ \
    /* S4-9 (v304 only, 0 = not found for v16): the status units, the kinetic type and enable flags, the hitbox slot's other words, */ \
    /* the attack module's per-victim record (ADDRESSES.md "Status units", "Hitbox slot words") */ \
    X(SM4SH_STATUS_UNITS_VT,           0,           0x104187A0u ) /* vtable word of the status units record (checked before it is read) */ \
    X(ST_UNITS,                        0,           0x6100      ) /* status module +: the units record (the module is a larger object than its first 0x400 bytes) */ \
    X(SU_ARRAY,                        0,           0x20        ) /* units record +: (unit pointer, u32 1) pairs, 8 bytes each */ \
    X(SU_PREV_UNIT,                    0,           1           ) /* unit index: +SU_PREV the status before this one */ \
    X(SU_FRAME_UNIT,                   0,           4           ) /* unit index: +SU_FRAME ticks since the status began (hitlag counts) */ \
    X(SU_PREV,                         0,           0x34        )  \
    X(SU_FRAME,                        0,           0x24        )  \
    X(KI_TYPE,                         0,           0x11C       ) /* kinetic module +: the current kinetic type (Ultimate's FIGHTER_KINETIC_TYPE_*) */ \
    X(EN_ENABLED,                      0,           0x18        ) /* energy object +: byte 0 of the word is 1 while the energy is enabled */ \
    X(HB_TRIP,                         0,           0x30        ) /* hitbox slot +: f32 trip chance */ \
    X(HB_HITLAG_MUL,                   0,           0x34        ) /* f32 hitlag multiplier */ \
    X(HB_SDI_MUL,                      0,           0x38        ) /* f32 smash DI multiplier */ \
    X(HB_W40,                          0,           0x40        ) /* u32: byte 0 ground / air (1 ground, 2 air, 3 both), byte 3 the element */ \
    X(HB_W44,                          0,           0x44        ) /* u32: bytes: sound level, sound kind, two flags */ \
    X(HB_W48,                          0,           0x48        ) /* raw */ \
    X(HB_W4C,                          0,           0x4C        ) /* raw */ \
    X(HB_W54,                          0,           0x54        ) /* u32: the attack's type in the high half */ \
    X(HB_W6C,                          0,           0x6C        ) /* raw */ \
    X(HB_W70,                          0,           0x70        ) /* raw */ \
    X(AT_HIT_KINDS,                   0,           0x120       ) /* attack module +: one byte per contact kind (0 clank, 1 fighter, 2 shield: the bits of AT_HIT_ALL), 1 once this attack made it; cleared when the attack ends */ \
    /* effects (v304 only; ADDRESSES.md "Effects"): the effect module's request entries and the effect manager's slots (probe arg fxlog=) */ \
    X(ACC_SOUND,                       0,           0xA4        ) /* sound module (the ACMD sound handlers' lwz r3, 0xA4(r3)); its play / stop by vtable offset: sm4sh_probe.c k_sndmod */ \
    X(ACC_EFFECT,                      0,           0xA0        ) /* effect module (vtable 0x10105FE8); +0x04 its accessor, +0x10 the owner word the manager keeps */ \
    X(SM4SH_FX_REQ,                    0,           0x02C29F50u ) /* vtable +0x4C req(id r4, joint r5, pos* r6, rot* r7, rnd pos* r8, rnd rot* r9, flag r10, size f1) */ \
    X(SM4SH_FX_FOLLOW,                 0,           0x02C2AF98u ) /* vtable +0x64 req_follow(id r4, joint r5, pos* r6, rot* r7, flags r9, size f1) */ \
    X(SM4SH_FX_GLOBAL,                 0,           0x02C29D10u ) /* vtable +0x44 (EFFECT_GLOBAL's entry): logged raw */ \
    X(SM4SH_FX_CONTINUAL,              0,           0x02C2B58Cu ) /* vtable +0x6C (EFFECT_CONTINUAL's entry): logged raw */ \
    X(SM4SH_FX_KILL_KIND,              0,           0x02C2BD44u ) /* vtable +0xD4 (id r4): the manager's slots of this owner and kind end */ \
    X(SM4SH_FX_DETACH_KIND,            0,           0x02C2BDA4u ) /* vtable +0xDC (id r4; EFFECT_DETACH_KIND's entry) */ \
    X(SM4SH_FX_OFF,                    0,           0x02005B1Cu ) /* vtable +0xCC (EFFECT_OFF's entry, also every status change): logged raw */ \
    X(SM4SH_FX_MGR_PTR,                0,           0x10353CA4u ) /* -> the effect manager: SM4SH_FX_SLOTS slots of 0x1C0 bytes from +0x1540 */ \
    X(SM4SH_ACMD_CMD_TABLE,            0,           0x100FAAB8u ) /* the ACMD command table: SM4SH_ACMD_NCMDS sorted (hash, index) pairs */ \
    X(SM4SH_ACMD_NCMDS,                0,           585         )  \
    X(SM4SH_ACMD_HANDLERS,             0,           0x10350ED8u ) /* the ACMD handlers by command index */ \
    X(FXM_SLOT0,                       0,           0x1540      ) /* slot +0 nonzero while live, +4 the effect id, +8 the owner word (module +0x10 | 0x10000) */ \

#define SM4SH_V304_CRC 0x63FAA900u          // cross_f v304 checksum as Cemu reports it

typedef struct sm4sh_layout {
    const char *build;       // "v16", "v304 (1.1.7)"
    uint32_t rpx_crc;        // Cemuhook-style module checksum Cemu reports for cross_f
    int nkinds;              // entries in the fighter name table
#define SM4SH_LAYOUT_FIELD(name, v16, v304) uint32_t L_##name;
    SM4SH_LAYOUT(SM4SH_LAYOUT_FIELD)
#undef SM4SH_LAYOUT_FIELD
} sm4sh_layout;

extern const sm4sh_layout *g_layout;
// Select the build by cross_f's checksum; NULL if unknown.
const sm4sh_layout *sm4sh_layout_select(uint32_t crc);

#define SM4SH_SCENE_UPDATE (g_layout->L_SM4SH_SCENE_UPDATE)
#define SM4SH_PADCOPY_AFTER_REFRESH_A (g_layout->L_SM4SH_PADCOPY_AFTER_REFRESH_A)
#define SM4SH_PADCOPY_AFTER_REFRESH_B (g_layout->L_SM4SH_PADCOPY_AFTER_REFRESH_B)
#define SM4SH_SCENE_FACTORY (g_layout->L_SM4SH_SCENE_FACTORY)
#define SM4SH_MSC_SYS_CALL (g_layout->L_SM4SH_MSC_SYS_CALL)
#define SM4SH_MSC_SYS_RET (g_layout->L_SM4SH_MSC_SYS_RET)
#define SM4SH_VT_TITLE_SEQ (g_layout->L_SM4SH_VT_TITLE_SEQ)
#define SM4SH_DEMO_ENTRY (g_layout->L_SM4SH_DEMO_ENTRY)
#define SM4SH_DEMO_SETUP_CALL (g_layout->L_SM4SH_DEMO_SETUP_CALL)
#define SM4SH_DEMO_RULES_CALL (g_layout->L_SM4SH_DEMO_RULES_CALL)
#define SM4SH_DEMO_SETUP_DONE (g_layout->L_SM4SH_DEMO_SETUP_DONE)
#define SM4SH_CUSTOM_SET_LOAD (g_layout->L_SM4SH_CUSTOM_SET_LOAD)
#define SM4SH_VS_RULES (g_layout->L_SM4SH_VS_RULES)
#define SM4SH_RULES_APPLY (g_layout->L_SM4SH_RULES_APPLY)
#define SM4SH_PLAYERS (g_layout->L_SM4SH_PLAYERS)
#define SCENE_VTABLE (g_layout->L_SCENE_VTABLE)
#define SM4SH_VT_CSS (g_layout->L_SM4SH_VT_CSS)
#define SM4SH_VT_SSS (g_layout->L_SM4SH_VT_SSS)
#define SM4SH_VT_BATTLE (g_layout->L_SM4SH_VT_BATTLE)
#define CSS_HANDS (g_layout->L_CSS_HANDS)
#define CSS_HAND_P1 (g_layout->L_CSS_HAND_P1)
#define SSS_CURSOR (g_layout->L_SSS_CURSOR)
#define SSS_CURSOR_POS (g_layout->L_SSS_CURSOR_POS)
#define SM4SH_OBJPOOL_PTR (g_layout->L_SM4SH_OBJPOOL_PTR)
#define POOL_FIGHTER_BASE (g_layout->L_POOL_FIGHTER_BASE)
#define SM4SH_FIGHTER_STRIDE (g_layout->L_SM4SH_FIGHTER_STRIDE)
#define POOL_ENTRY_STRIDE (g_layout->L_POOL_ENTRY_STRIDE)
#define SM4SH_FIGHTER_NAMES (g_layout->L_SM4SH_FIGHTER_NAMES)
#define SM4SH_RNG_BASE (g_layout->L_SM4SH_RNG_BASE)
#define SM4SH_BATTLE_FRAME (g_layout->L_SM4SH_BATTLE_FRAME)
#define SM4SH_CLOCK (g_layout->L_SM4SH_CLOCK)
#define SM4SH_GAMEINFO (g_layout->L_SM4SH_GAMEINFO)
#define SM4SH_CAMERA_PTR (g_layout->L_SM4SH_CAMERA_PTR)
#define CAM_CUR_EYE (g_layout->L_CAM_CUR_EYE)
#define CAM_CUR_FOVY (g_layout->L_CAM_CUR_FOVY)
#define CAM_TGT_EYE (g_layout->L_CAM_TGT_EYE)
#define CAM_TGT_FOVY (g_layout->L_CAM_TGT_FOVY)
#define CAM_STAGE (g_layout->L_CAM_STAGE)
#define GI_RNG_SEED (g_layout->L_GI_RNG_SEED)
#define GI_TIME_FRAMES (g_layout->L_GI_TIME_FRAMES)
#define GI_ITEM_SWITCH (g_layout->L_GI_ITEM_SWITCH)
#define FT_ENTRY_ID (g_layout->L_FT_ENTRY_ID)
#define FT_KIND (g_layout->L_FT_KIND)
#define FT_SLOT (g_layout->L_FT_SLOT)
#define FT_ACCESSOR_PTR (g_layout->L_FT_ACCESSOR_PTR)
#define FT_ACCESSOR (g_layout->L_FT_ACCESSOR)
#define FT_JUMPS_USED (g_layout->L_FT_JUMPS_USED)
#define FT_HITSTUN (g_layout->L_FT_HITSTUN)
#define FT_PERCENT (g_layout->L_FT_PERCENT)
#define FT_WORK_INT_STATUS (g_layout->L_FT_WORK_INT_STATUS)
#define FT_WORK_INT_INSTANCE (g_layout->L_FT_WORK_INT_INSTANCE)
#define FT_WORK_FLAG_INSTANCE (g_layout->L_FT_WORK_FLAG_INSTANCE)
#define FT_WORK_FLOAT_INSTANCE (g_layout->L_FT_WORK_FLOAT_INSTANCE)
#define FT_XLU_FRAMES (g_layout->L_FT_XLU_FRAMES)
#define FT_INVINCIBLE_FRAMES (g_layout->L_FT_INVINCIBLE_FRAMES)
#define FT_SHIELD_HP (g_layout->L_FT_SHIELD_HP)
#define FT_SHIELD_SCALE (g_layout->L_FT_SHIELD_SCALE)
#define FT_HURT_DESC (g_layout->L_FT_HURT_DESC)
#define HURT_DESC_STRIDE (g_layout->L_HURT_DESC_STRIDE)
#define FT_HURT_LIST (g_layout->L_FT_HURT_LIST)
#define HD_OFFSET_A (g_layout->L_HD_OFFSET_A)
#define HD_OFFSET_B (g_layout->L_HD_OFFSET_B)
#define HD_RADIUS (g_layout->L_HD_RADIUS)
#define HD_BONE (g_layout->L_HD_BONE)
#define HD_W24 (g_layout->L_HD_W24)
#define HD_COLL (g_layout->L_HD_COLL)
#define FT_HITBOX (g_layout->L_FT_HITBOX)
#define HITBOX_STRIDE (g_layout->L_HITBOX_STRIDE)
#define HB_DAMAGE (g_layout->L_HB_DAMAGE)
#define HB_SIZE (g_layout->L_HB_SIZE)
#define HB_ANGLE (g_layout->L_HB_ANGLE)
#define HB_KBG (g_layout->L_HB_KBG)
#define HB_WKB (g_layout->L_HB_WKB)
#define HB_BKB (g_layout->L_HB_BKB)
#define HB_BONE (g_layout->L_HB_BONE)
#define HB_COLL (g_layout->L_HB_COLL)
#define CO_AABB (g_layout->L_CO_AABB)
#define CO_POS (g_layout->L_CO_POS)
#define CO_RADIUS (g_layout->L_CO_RADIUS)
#define CO_VEC (g_layout->L_CO_VEC)
#define ACC_POSTURE (g_layout->L_ACC_POSTURE)
#define ACC_STATUS (g_layout->L_ACC_STATUS)
#define ACC_CONTROL (g_layout->L_ACC_CONTROL)
#define ACC_GROUND (g_layout->L_ACC_GROUND)
#define ACC_KINETIC (g_layout->L_ACC_KINETIC)
#define ACC_MOTION (g_layout->L_ACC_MOTION)
#define ACC_STOP (g_layout->L_ACC_STOP)
#define ACC_ATTACK (g_layout->L_ACC_ATTACK)
#define ACC_DAMAGE (g_layout->L_ACC_DAMAGE)
#define ACC_HIT (g_layout->L_ACC_HIT)
#define ACC_SHIELD (g_layout->L_ACC_SHIELD)
#define AT_ACTIVE (g_layout->L_AT_ACTIVE)
#define AT_COUNT (g_layout->L_AT_COUNT)
#define AT_SHIELD_PUSH (g_layout->L_AT_SHIELD_PUSH)
#define AT_HIT_TICK (g_layout->L_AT_HIT_TICK)
#define AT_HIT_ALL (g_layout->L_AT_HIT_ALL)
#define AT_STALE (g_layout->L_AT_STALE)
#define DM_KNOCKBACK (g_layout->L_DM_KNOCKBACK)
#define DM_W70 (g_layout->L_DM_W70)
#define DM_W74 (g_layout->L_DM_W74)
#define DM_POS (g_layout->L_DM_POS)
#define DM_LR (g_layout->L_DM_LR)
#define DM_HITSTUN (g_layout->L_DM_HITSTUN)
#define DM_HITLAG (g_layout->L_DM_HITLAG)
#define DM_DAMAGE (g_layout->L_DM_DAMAGE)
#define HT_STATUS (g_layout->L_HT_STATUS)
#define SH_ACTIVE (g_layout->L_SH_ACTIVE)
#define POS_POS (g_layout->L_POS_POS)
#define POS_PREV_POS (g_layout->L_POS_PREV_POS)
#define POS_LR (g_layout->L_POS_LR)
#define POS_ROT_Y (g_layout->L_POS_ROT_Y)
#define ST_KIND (g_layout->L_ST_KIND)
#define ST_SITUATION (g_layout->L_ST_SITUATION)
#define ST_REQUEST (g_layout->L_ST_REQUEST)
#define GR_SHAPE (g_layout->L_GR_SHAPE)
#define GR_AIR (g_layout->L_GR_AIR)
#define ST_AIR (g_layout->L_ST_AIR)
#define EN_MOTION_CARRY (g_layout->L_EN_MOTION_CARRY)
#define GR_CENTRE (g_layout->L_GR_CENTRE)
#define GS_BOX (g_layout->L_GS_BOX)
#define GS_POS (g_layout->L_GS_POS)
#define ST_REQUEST_CLEAR (g_layout->L_ST_REQUEST_CLEAR)
#define SM4SH_STATUS_ENTRY (g_layout->L_SM4SH_STATUS_ENTRY)
#define SP_HITLAG (g_layout->L_SP_HITLAG)
#define SP_HITLAG_ATTACK (g_layout->L_SP_HITLAG_ATTACK)
#define MO_KIND (g_layout->L_MO_KIND)
#define MO_FRAME (g_layout->L_MO_FRAME)
#define MO_PREV_FRAME (g_layout->L_MO_PREV_FRAME)
#define MO_RATE (g_layout->L_MO_RATE)
#define MO_END_FRAME (g_layout->L_MO_END_FRAME)
#define KI_ENERGY_PTRS (g_layout->L_KI_ENERGY_PTRS)
#define EN_SPEED (g_layout->L_EN_SPEED)
#define CT_PAD (g_layout->L_CT_PAD)
#define CT_SOURCE (g_layout->L_CT_SOURCE)
#define SRC_PORT (g_layout->L_SRC_PORT)
#define SRC_BUTTONS (g_layout->L_SRC_BUTTONS)
#define SRC_STICK (g_layout->L_SRC_STICK)
#define SRC_CSTICK (g_layout->L_SRC_CSTICK)
#define SRC_TRIGGER (g_layout->L_SRC_TRIGGER)
#define POOL_WEAPON_BASE (g_layout->L_POOL_WEAPON_BASE)
#define SM4SH_WEAPON_STRIDE (g_layout->L_SM4SH_WEAPON_STRIDE)
#define WP_ID (g_layout->L_WP_ID)
#define WP_KIND (g_layout->L_WP_KIND)
#define WP_ACCESSOR_PTR (g_layout->L_WP_ACCESSOR_PTR)
#define WP_LIVE (g_layout->L_WP_LIVE)
#define WP_ACCESSOR (g_layout->L_WP_ACCESSOR)
#define WP_WORK_INT_INSTANCE (g_layout->L_WP_WORK_INT_INSTANCE)
#define WP_POS_OWNER_ID (g_layout->L_WP_POS_OWNER_ID)
#define WP_SPAWNER (g_layout->L_WP_SPAWNER)
#define WP_REFLECTED_BY (g_layout->L_WP_REFLECTED_BY)
#define WP_REFLECT_MUL (g_layout->L_WP_REFLECT_MUL)
#define AT_SLOTS (g_layout->L_AT_SLOTS)
#define AT_NSLOTS (g_layout->L_AT_NSLOTS)
#define ACC_REFLECTOR (g_layout->L_ACC_REFLECTOR)
#define RF_STATUS (g_layout->L_RF_STATUS)
#define RF_FLAGS (g_layout->L_RF_FLAGS)
#define KI_WEAPON_SPEED (g_layout->L_KI_WEAPON_SPEED)
#define SM4SH_STATUS_UNITS_VT (g_layout->L_SM4SH_STATUS_UNITS_VT)
#define ST_UNITS (g_layout->L_ST_UNITS)
#define SU_ARRAY (g_layout->L_SU_ARRAY)
#define SU_PREV_UNIT (g_layout->L_SU_PREV_UNIT)
#define SU_FRAME_UNIT (g_layout->L_SU_FRAME_UNIT)
#define SU_PREV (g_layout->L_SU_PREV)
#define SU_FRAME (g_layout->L_SU_FRAME)
#define KI_TYPE (g_layout->L_KI_TYPE)
#define EN_ENABLED (g_layout->L_EN_ENABLED)
#define HB_TRIP (g_layout->L_HB_TRIP)
#define HB_HITLAG_MUL (g_layout->L_HB_HITLAG_MUL)
#define HB_SDI_MUL (g_layout->L_HB_SDI_MUL)
#define HB_W40 (g_layout->L_HB_W40)
#define HB_W44 (g_layout->L_HB_W44)
#define HB_W48 (g_layout->L_HB_W48)
#define HB_W4C (g_layout->L_HB_W4C)
#define HB_W54 (g_layout->L_HB_W54)
#define HB_W6C (g_layout->L_HB_W6C)
#define HB_W70 (g_layout->L_HB_W70)
#define AT_HIT_KINDS (g_layout->L_AT_HIT_KINDS)
#define ACC_SOUND (g_layout->L_ACC_SOUND)
#define ACC_EFFECT (g_layout->L_ACC_EFFECT)
#define SM4SH_FX_REQ (g_layout->L_SM4SH_FX_REQ)
#define SM4SH_FX_FOLLOW (g_layout->L_SM4SH_FX_FOLLOW)
#define SM4SH_FX_GLOBAL (g_layout->L_SM4SH_FX_GLOBAL)
#define SM4SH_FX_CONTINUAL (g_layout->L_SM4SH_FX_CONTINUAL)
#define SM4SH_FX_KILL_KIND (g_layout->L_SM4SH_FX_KILL_KIND)
#define SM4SH_FX_DETACH_KIND (g_layout->L_SM4SH_FX_DETACH_KIND)
#define SM4SH_FX_OFF (g_layout->L_SM4SH_FX_OFF)
#define SM4SH_FX_MGR_PTR (g_layout->L_SM4SH_FX_MGR_PTR)
#define SM4SH_ACMD_CMD_TABLE (g_layout->L_SM4SH_ACMD_CMD_TABLE)
#define SM4SH_ACMD_NCMDS (g_layout->L_SM4SH_ACMD_NCMDS)
#define SM4SH_ACMD_HANDLERS (g_layout->L_SM4SH_ACMD_HANDLERS)
#define FXM_SLOT0 (g_layout->L_FXM_SLOT0)
#define SM4SH_FX_SLOTS 100            // the manager's slots (its loops count 0x64)
#define FXM_STRIDE 0x1C0

// --- counts and ids, the same in both builds ---
#define SM4SH_FIGHTER_SLOTS 8
#define POOL_ITEM_COUNTS (POOL_FIGHTER_BASE + 4 * POOL_ENTRY_STRIDE + 0xC) // items entry: (live << 16) | high-water
#define SM4SH_RNG_COUNT 3
#define GI_ITEM_SWITCH_SIZE 0x30
#define HURT_MAX 16                         // hurtbox list length
#define HITBOX_SLOTS 10                     // hitbox slots (ids)
#define DM_RECORD_SIZE 0x40                 // DM_KNOCKBACK..DM_DAMAGE+4
#define SM4SH_MAX_KINDS 65                  // largest fighter name table (v304)
#define SM4SH_STATUS_CREATED 0xFF           // status of a fighter just created, before the entrance
// Hit-related statuses seen in the hit tests, named after Ultimate's FIGHTER_STATUS_KIND_* with
// the same id, whose behaviour they match: 0x1B GuardOn, 0x1C Guard, 0x1D GuardOff,
// 0x1E GuardDamage, 0x1F EscapeN (spot dodge), 0x23 Rebound (after a clank), 0x25 Attack (jab),
// 0x28 AttackS3, 0x2D AttackS4, 0x35 Catch, 0x36 CatchPull, 0x3A CatchWait, 0x3E Throw,
// 0x3F CapturePulled, 0x44 Thrown. Damage reactions seen: 0x45 (jab, 2.6%), 0x46 (forward smash
// at 0%, and after a throw), 0x47 (forward smash at 50% and more, launched); not named yet.
#define SM4SH_STATUS_CATCH_PULL 0x36
#define SM4SH_STATUS_THROW 0x3E
#define SM4SH_STATUS_CAPTURE_PULLED 0x3F
#define SM4SH_STATUS_THROWN 0x44
#define KI_ENERGY_STRIDE 0x10
#define KI_ENERGY_COUNT 8
// game button bits in SRC_BUTTONS (same order as Ultimate's CONTROL_PAD_BUTTON_*)
#define GB_ATTACK 0x0001
#define GB_SPECIAL 0x0002
#define GB_JUMP 0x0004
#define GB_GUARD 0x0008
#define GB_CATCH 0x0010
#define GB_APPEAL_HI 0x0400
#define GB_APPEAL_S 0x0800
#define GB_APPEAL_LW 0x1000
#define GB_APPEAL_SL 0x2000
#define GB_APPEAL_SR 0x4000
#define GB_FLICK_JUMP 0x8000                // tap-jump enabled (a setting, kept from the refresh)
