// melee_hit.h — Melee's hit aspect (DESIGN §5 step 3) on the core hit layer (sm_hit.h):
// hitboxes from subaction scripts, capsule hurtboxes from the fighter data, the shield, grabs,
// detection in the game's order, the resolution pass (Fighter_procCollResolve), and the states
// the hits need: attacks, damage and knockback, down and tech, guard, catch and throw.
//
// Behaviour follows the Melee decomp (NTSC 1.02) as a specification; functions cite what they
// follow with `// ref:`. The fighter's hit fields mirror the Fighter struct's (named after it
// in the comments) so traces compare like with like, but live where the core keeps them:
//   - hitboxes, hurtboxes, the fighter-wide body state, shield and staleness in Entity.hit;
//   - the Fighter.dmg accumulators, hitlag and the rest in MeleeExt.h (MeleeHit below).
// Callbacks the game keeps as function pointers per state (hitlag_cb, post_hitlag_cb, ...) are
// ids here, dispatched by switch: World holds no pointers (sm_entity.h).
//
// Files: melee_hit.c (rules, formulas, trace export), melee_attack.c (attack states),
// melee_damage.c (damage, down, tech, dead states), melee_guard.c (guard, shield break, dodges),
// melee_catch.c (grabs and throws).
#pragma once
#include "melee_skel.h"
#include "sm_sim.h"

#define MELEE_HURTBOXES 15            // Fighter.hurt_capsules
#define MELEE_HIT_RECORDS 8           // HitCapsule.victims_1 keeps 12; 8 covers every fighter of a match
#define MELEE_STALE 10                // StaleMoveTable.StaleMoves
#define MELEE_PARTS 0x36              // Fighter_Part (FtPart_TopN .. FtPart_TransN2)

// Fighter_Part ids the rules name (ref: melee src/melee/ft/forward.h)
enum { FTPART_TOPN = 0, FTPART_TRANSN = 1, FTPART_XROTN = 2, FTPART_YROTN = 3, FTPART_HIPN = 4, FTPART_NECKN = 34, FTPART_TRANSN2 = 0x34 };

// HitElement (ref: melee src/melee/lb/forward.h)
enum {
    MELEE_EL_NORMAL, MELEE_EL_FIRE, MELEE_EL_ELECTRIC, MELEE_EL_SLASH, MELEE_EL_COIN, MELEE_EL_ICE, MELEE_EL_NAP,
    MELEE_EL_SLEEP, MELEE_EL_CATCH, MELEE_EL_GROUND, MELEE_EL_CAPE, MELEE_EL_INERT, MELEE_EL_DISABLE, MELEE_EL_DARK,
    MELEE_EL_SCBALL, MELEE_EL_LIPSTICK, MELEE_EL_LEADEAD,
};

// Hitbox.game: the HitCapsule fields the core record has no slot for.
enum {
    MELEE_HBG_UNSTALED = 0xFFF,       // unk_count: the damage before staling (knockback's d)
    MELEE_HBG_FIGHTERS = 1u << 24,    // x42_b5: may hit fighters (script op 0E type 0)
    MELEE_HBG_X42B7 = 1u << 25,       // x42_b7 (item collision)
    MELEE_HBG_GRABBED_ONLY = 1u << 26,// hit_grabbed_victim_only
    MELEE_HBG_ITEMS_ONLY = 1u << 27,  // x43_b2
    MELEE_HBG_IGNORE_SCALE = 1u << 28,// x43_b1
    MELEE_HBG_X42B4 = 1u << 29,       // x42_b4 (reflect-through for shields with x221B_b4)
    // the items' hitbox bits (it_802790C0; melee_item.c)
    MELEE_HBG_SHIELDABLE = 1u << 12,  // x42_b1: can hit a shield
    MELEE_HBG_FACING = 1u << 13,      // x42_b2: misses a victim facing the item's way
    MELEE_HBG_BOUNCE = 1u << 14,      // x42_b3: bounces off shields
    MELEE_HBG_GRABBABLE = 1u << 15,   // x42_b6: only grabbable hurtboxes
    MELEE_HBG_X41B5 = 1u << 16,
    MELEE_HBG_X41B6 = 1u << 17,
    MELEE_HBG_X41B4 = 1u << 18,       // x41_b4: its records of the items it hits lapse after its rehit rate (it_802706D0_sub3 mode 8)
};

// A reflector's shape (ref: lb/types.h ReflectDesc), as the fighter's special attributes store it.
typedef struct MeleeReflectDesc {
    s32 joint;               // x0_bone_id (a Fighter.parts index)
    s32 max_damage;          // x4
    Vec3 offset;             // x8
    f32 size;                // x14
    f32 damage_mul, speed_mul;   // x18 / x1C
    u8 behavior;             // x20
} MeleeReflectDesc;
// ReflectDesc at `p` (big-endian game data).
MeleeReflectDesc melee_reflect_desc(const u8 *p);

// Per-state callbacks the hit aspect dispatches (Fighter.hitlag_cb and friends).
enum {
    MCB_NONE,
    MCB_DAMAGE_HITLAG,        // ftCo_Damage_OnEveryHitlag (SDI)
    MCB_DAMAGE_EXIT_HITLAG,   // ftCo_Damage_OnExitHitlag (ASDI, DI)
    MCB_GUARD_HITLAG,         // ftCo_Guard.c:ftCo_80093240 (shield SDI)
    MCB_GUARD_EXIT_HITLAG,    // ftCo_Guard.c:ftCo_800932DC (shield ASDI)
    MCB_GUARD_SHIELD_HIT,     // ftCo_Guard.c:ftCo_80092E50 (GuardSetOff)
    MCB_POWERSHIELD_HIT,      // ftCo_Guard.c:ftCo_80093790 (the powershield's reflector connected)
    MCB_CATCH_WAIT_DAMAGED,   // ftCo_CatchWait.c:fn_800DA490
    MCB_CATCH_GRAB,           // grab_cb: ftCo_CatchPull.c:fn_800D9CE8 (CatchPull)
    MCB_CAPTURE_GRABBED,      // grabbed_cb: ftCo_CapturePulled.c:fn_800DAADC (CapturePulled)
    MCB_CATCH_PULL_ACC,       // accessory1_cb: fn_800DA190 / fn_800DA4A0 (keep the victim in reach)
    MCB_THROWN_ACC,           // accessory1_cb: ftCo_Thrown.c:ftCo_800DE508 (follow XRotN)
    MCB_ATTACKLW3_CALL,       // x21EC: ftCo_AttackLw3.c:callUnk (ft_800892A0: the move takes a second instance)
    MCB_ITEM_THROW_ACC,       // accessory4_cb: ftCo_ItemThrow.c:ftCo_80095EFC (the held item's release, melee_helditem.c)
    MCB_KIRBY_INHALED_ACC,    // accessory1_cb: ftCo_CaptureKirby.c:ftCo_800BD39C (the inhaled fighter drawn toward the mouth)
    MCB_KIRBY_STAR_ACC,       // accessory4_cb: ftCo_ThrownKirby.c:ftCo_800BE6AC (the star's pop out of its scale)
    MCB_KIRBY_STAR_HIT,       // take_dmg_cb: ftCo_ThrownKirby.c:ftCo_800BE7C0 (Fighter_UpdateModelScale)
    MCB_YOSHI_EGG_ACC,        // accessory4_cb of a fighter in Yoshi's egg: ftCo_YoshiEgg.c:ftCo_800BBCC0 (the egg grows)
    MCB_YOSHI_EGG_HIT,        // take_dmg_2_cb of a fighter in Yoshi's egg: ftCo_YoshiEgg.c:ftCo_800BC3D0 (melee_ft_yoshi_lay.c)
    MCB_ICE_HIT,              // take_dmg_2_cb of a frozen fighter: ftCo_DamageIce.c:ftCo_DamageIce_OnHit2 (melee_ice.c)
    MCB_HEAVY_DROP,           // take_dmg_cb: ftCo_Lift.c:ftCo_800974C4 (a heavy item carried or being thrown is let go)
    MCB_SWING_HIT,            // take_dmg_cb: ft_0CD1.c:ft_800CD31C (a swing cut short gives the hand its hold back, melee_helditem.c)
    MCB_FAN_HIT,              // take_dmg_cb: ft_0CD3.c:ft_800CD604 (the fan's: its scale and its close too)
    MCB_FAN_DEAL,             // deal_dmg_cb: ft_0CD3.c:ft_800CD65C (the fan grows for ftCommonData.x5A0 frames)
    MCB_SHOT_ACC,             // accessory4_cb: ft_800CD914 / ft_800CDB9C (the Star Rod's star, the Lip's Stick's spore: melee_itco.c)
    MCB_LGUN_ACC,             // accessory4_cb: ft_0CDF.c:ftCo_800CE1D4 (the Ray Gun's shot: melee_itco.c)
    MCB_FFLOWER_ACC,          // accessory4_cb: ft_0CE3.c:ftCo_800CE650 (the Fire Flower's stream: melee_helditem.c)
    MCB_FFLOWER_HIT,          // take_dmg_cb: ft_0CE3.c:ftCo_800CE620 (the Fire Flower closes)
    MCB_SCOPE_START_HIT,      // take_dmg_cb: ftCo_ItemScopeStart.c:fn_800D7938 (the Super Scope's charge spent: melee_helditem.c)
    MCB_SCOPE_HIT,            // take_dmg_cb: ftCo_ItemScopeFire.c:fn_800D8378 (the hand's hold back)
    MCB_SCOPE_RAPID_ACC,      // accessory4_cb: ftCo_ItemScopeRapid.c:fn_800D80F4 (Rapid's shot)
    MCB_SCOPE_FIRE_ACC,       // accessory4_cb: ftCo_ItemScopeFire.c:fn_800D86B8 (Fire's shot)
    // Ids from here on are a fighter's own callbacks (its specials), run by its row's
    // MeleeSpecials.callback (melee_specials.h) from the same places as the common ones.
    MCB_SPECIAL = 32,
};

// shield_flags: Fighter.x221B_b1..b4, cleared by ftColl_8007B1B8
enum {
    MELEE_SHIELD_COUNTER = 1 << 0,   // x221B_b1: a counter's (items hit it at a fixed angle)
    MELEE_SHIELD_B2 = 1 << 1,        // x221B_b2
    MELEE_SHIELD_FRONT = 1 << 2,     // x221B_b3: only hits from in front reach it
    MELEE_SHIELD_B4 = 1 << 3,        // x221B_b4: only hitboxes with x42_b4 reach it
};

// A throw's hitbox (Fighter.xDF4[i], script op 22): released on the thrown fighter.
typedef struct MeleeThrowHit {
    f32 damage;              // staled at creation
    u32 unstaled;            // unk_count
    s32 angle;
    u32 kbg, wkb, bkb, element;
} MeleeThrowHit;

// One entry of a victim's damage log (ftcoll.c dmg_log0 / the phantom tip log dmg_log1).
#define MELEE_DMG_LOG 8
typedef struct MeleeDmgEntry {
    s8 attacker;             // the fighter credited (a thrown fighter's thrower), entity index
    s8 hitbox_owner;         // whose hitbox
    s8 hitbox, hurt;         // slots
    u32 unstaled;            // size_of_xC: the damage knockback's d is taken from
    f32 damage;              // x20
    s8 xg;                   // a contact across the game boundary: its XHit (World.xhits), -1 native
    u8 _pad[3];
} MeleeDmgEntry;

// Game-local HitEvent kinds (sm_hit.h leaves kinds past its own to games).
enum { MELEE_HEV_DI = 32, MELEE_HEV_SDI = 33, MELEE_HEV_DETECT = 34 };   // DETECT: an inert hitbox's touch (unk_gobj)

// Which phase the frame is in (MeleeWorld.phase): a hitbox made after Place is placed at once.
enum { MELEE_PHASE_ACT, MELEE_PHASE_MOVE, MELEE_PHASE_PLACE, MELEE_PHASE_GRAB, MELEE_PHASE_DETECT, MELEE_PHASE_RESOLVE,
       MELEE_PHASE_LATE };

// Fighter's hit fields (Fighter.dmg and the flags around it) that are sim state.
typedef struct MeleeHit {
    // move identity (Fighter.x2068_attackID, x206C_attack_instance)
    s32 attack_id;
    u32 attack_instance;
    // this frame's accumulators, filled by Detect and read and cleared by Resolve
    f32 percent_temp;        // dmg.x1838_percentTemp: damage taken, summed
    s32 applied;             // dmg.x183C_applied: the largest damage taken (the hitlag's)
    s32 phantom_applied;     // dmg.x1840: the largest phantom hit
    f32 kb;                  // dmg.kb_applied: the knockback of the strongest hit
    f32 phantom_kb;          // dmg.x18a0
    f32 kb_dir;              // dmg.facing_dir_1: -1 when the attacker is to the right
    s32 kb_angle;            // dmg.x1848_kb_angle
    s32 hurt_height;         // dmg.x184c_damaged_hurtbox (0 low, 1 mid, 2 high)
    u32 element;             // dmg.x1860_element
    s32 source;              // dmg.x1868_source: the attacker (entity index, -1)
    f32 hit_damage;          // dmg.x1864: that hit's damage
    s32 dealt;               // dmg.x1914: the largest damage this fighter dealt
    s32 clank;               // dmg.int_value: the largest damage of a hitbox of ours that lost a clank
    f32 rebound;             // dmg.x191C: its rebound strength (0: no rebound)
    f32 clank_dir;           // dmg.facing_dir
    s32 shield_dealt;        // dmg.x1924: the largest damage our hitbox dealt a shield
    f32 shield_push;         // dmg.x1928: the attacker's shield push
    f32 shield_push_dir;     // dmg.x192c
    s32 shield_taken;        // x19A0_shieldDamageTaken
    s32 shield_hit;          // x19A4: the largest hit on our shield
    u32 shield_element;      // x19B0
    f32 shield_hit_dir;      // specialn_facing_dir: +1 when hit from the left
    s32 shield_attacker;     // x19A8
    // what the frame's contacts with other games' fighters left the attacker (the boundary, sm_xhit.h:
    // their games decide its hitlag and shield push), cleared by Resolve
    s32 xg_dealt;            // the largest damage dealt to another game's fighter
    s32 xg_hitlag;           // the largest attacker hitlag those games gave (0 none)
    f32 xg_push_x;           // the push off another game's shield, a signed x speed (0 none)
    s32 xg_shield;           // the largest damage a hitbox of ours dealt another game's shield
    s8 x1828;                // Fighter.x1828: how a grab pair resolves a hit (0 normal)
    u8 x221C_b0;             // the hit came from the fighter we hold
    u8 x221C_b5;             // an inert hitbox touched our shield
    u8 hp_armor;             // x221C_b4: hits wear dmg.x1834 (hp_armor_hp) down before they hurt (Kirby's Stone); a motion change clears it
    f32 hp_armor_hp;         // dmg.x1834
    u8 cb_x21ec;             // x21EC: a fighter's callback run inside the next motion change (MCB_SPECIAL..)
    // hitlag (Fighter.dmg.x195c_hitlag_frames, x1960_vibrateMult, x1964, x2219_b5/b7, x221A_b3)
    f32 hitlag;
    f32 vibrate;             // hitlag multiplier (1.5 electric)
    f32 hitlag_min;          // x1964: at least this much hitlag, set by a shield hit from shield_unk0
    f32 shield_unk0;         // a shield's (a counter's) minimum hitlag for both sides of its hit
    f32 phantom_frames;      // dmg.x189C_unk_num_frames
    f32 freeze;              // dmg.x1954: frozen as in hitlag, without hitlag frames (a cape's turn)
    s32 turn;                // dmg.x18F4: a cape's turn, frames left (TransN turning, the facing flips at 0)
    u8 in_hitlag;            // x2219_b5
    u8 allow_sdi;
    u8 partner_hitlag;       // x2219_b7: frozen as the partner of a fighter in hitlag
    u8 partner_cut;          // x221A_b1: the pair parted while frozen as a partner: leave that hitlag at the next proc
    u8 kb_hitlag;            // x221A_b3: the hitlag is a launch's
    u8 pose_moved;           // a motion change since Place: lazily computed hurt ends take the new pose
    u8 unk_gobj;             // unk_gobj: 1 + the fighter an inert hitbox of ours touched this frame (0 none)
    u16 hurt_done;           // per hurt capsule: skip_update_pos (its ends computed this frame)
    // damage state
    u8 hitstun;              // x221C_b6
    u8 no_kb;                // no_kb (Master/Crazy Hand)
    u8 cape_turning;         // x2220_b4: a cape's turn is under way (no further reactions)
    u8 no_react;             // x2220_b3: hits take damage but no reaction (buried: melee_bury.c); a motion change clears it
    u8 no_cape_turn;         // x2222_b2: a cape hit launches instead of turning (Falcon Dive, Fox's and
                             // Falco's side B, Kirby's inhale set it; a motion change clears it unless MF bit 19)
    f32 kb_launch;           // dmg.x18A8: the launch knockback, for hit-while-launched checks
    s32 time_since_hit;      // dmg.x18ac_time_since_hit (-1 never)
    s32 combo_timer;         // x2098
    s32 combo_victim;        // x2094 (entity, -1)
    s32 combo_move;          // x208C
    u16 combo_count;         // x2090
    u16 combo_push;          // x2092
    // shield (Fighter.shield_*, lightshield_amount, x221A_b7, x221B_b0, x221C_b1..b3)
    f32 lightshield;
    u8 shield_drain;         // x221A_b7: health drains (Hits.shield.active mirrors it)
    u8 shield_on;            // x221B_b0: the shield takes hits
    u8 ps_reflect;           // x221C_b1 / reflecting: the powershield's reflector
    u8 ps_window;            // x221C_b2: powershield window (a hit triggers the powershield)
    u8 ps_start;             // x221C_b3
    u8 shield_done;          // shield_hit.skip_update_pos: its position was computed this frame
    u8 hb_world;             // bit i: hitbox i is placed at hb_off[i] in world space (HitCapsule.jobj cleared, ftColl_8007B8A8)
    Vec3 hb_off[4];          // those centres (HitCapsule.b_offset)
    u8 hurt_custom;          // x221A_b6: a capsule was set up anew (ftColl_HurtboxInit): the next motion
                             // change sets them all from the fighter's data again (ftColl_8007B4E0)
    u8 hurt_bare;            // per capsule (bit i): set up anew with no offsets (both ends on its bone)
    f32 shield_size;         // shield_hit.size
    s32 shield_bone;         // shield_hit.bone (a joint; -1: the fighter's shield joint, ftData.x8->x11)
    Vec3 shield_off;         // shield_hit.offset
    // callbacks (MCB_*)
    u8 cb_hitlag, cb_post_hitlag, cb_shield_hit, cb_take_dmg;
    u8 cb_grab, cb_grabbed, cb_accessory1, cb_hurt_detect;   // cb_hurt_detect: hurtbox_detect_cb
    u8 cb_pre_hitlag, cb_deal_dmg, cb_accessory4, shield_flags;   // pre_hitlag_cb, deal_dmg_cb, accessory4_cb
    // grabs (victim_gobj, x1A5C, x221B_b5/b7, x1A68/x1A6A, grab_timer, capture_timer, x1064)
    s32 victim;              // the fighter we hold / the one holding us (entity, -1)
    s32 hitlag_partner;      // x1A5C: frozen with us during hitlag
    u8 holding;              // x221B_b5 set while *searching*: false once the grab resolved
    u8 x221B_b7;
    u8 grab_enabled;         // x221E_b6: catch boxes search this frame
    u8 x2226_b2;
    u8 x2225_b1;             // no grab voice when the grab lands (Kirby's inhale)
    f32 grab_dist;           // unk_grab_val
    u16 catch_mask, capture_mask;   // x1A68 / x1A6A
    s32 capture_timer;
    f32 grab_timer;
    s32 thrown_owner;        // x1064_thrownHitbox.owner: we are thrown by (entity, -1)
    s32 thrown_team_owner;   // grabber_unk1 (the thrower's port)
    f32 x2170;               // grab offset in y
    s32 throw_flags;         // throw_flags bits 0..4 (script ops 14/15/16/18)
    f32 cmd_timer;
    s32 grab_bone;           // mv.co.capturedamage.x18: the holder's grabbing joint (-1)
    u8 xrotn_cns;            // x2226_b2: our XRotN is constrained to the thrower's TransN2
    s8 pending_owner;        // x21EC (fn_800DE798): the next motion change makes us thrown by it (-1)
    u8 _pad_cns[2];
    Vec3 xrotn_saved;        // x2174: XRotN's translation before the constraint
    Vec3 xrotn_off;          // x1A70: TransN - XRotN in the model's rest pose
    f32 hip_scale;           // x1A6C: XRotN's rest height / 8.55 (the thrown hip's follow rate)
    Vec3 hip_smooth;         // x1A7C: the thrown fighter's smoothed HipN translation
    // jab
    u8 jab_combo;            // x2218_b1
    u8 jab_rapid;            // x2218_b2
    s8 mash_x, mash_y;       // x1A50 / x1A51: the stick's last side, for the grab mash
    f32 jab_window;          // hitlag_mul (reused as the jab input window)
    s32 unk_msid;            // unk_msid: the jab to continue
    s32 rapid_count;         // x1A54: A presses and releases since jab 1 (the rapid jab's input)
    // smash charge (SmashAttr)
    s32 smash_state;
    f32 smash_frames, smash_hold, smash_damage_mul, smash_rate;
    f32 smash_since_hitbox;  // x2138_smashSinceHitbox
    s32 smash_colanim;       // x2128: the colour animation the charge shows (0x7B: none)
    u8 smash_sfx;            // x2130: the charge-ready sound played
    u8 _pad_smash[3];
    // timed body state (x1990 intangible, x1994 invincible, x198C, x2221_b0)
    u8 x2221_b0;
    u8 dead;                 // x2219_b1: out of play (Dead states): no collisions
    s16 launch_event;        // the HitLog index of the damage event being resolved (-1)
    // the frame's damage logs (scratch between Detect and the knockback pick; kept empty after)
    u8 damage_log_n, phantom_log_n;
    u8 turbo_conn;           // rules.turbo: the move in progress has connected (1 a hit, 2 a shield): set in Resolve, put away by a motion change
    u8 no_blast;             // x2219_b2: the blast zones don't KO (Kirby's up throw, both fighters, until its pause); a motion change clears it
    MeleeDmgEntry damage_log[MELEE_DMG_LOG];
    MeleeDmgEntry phantom_log[MELEE_DMG_LOG];
    f32 last_overlap;        // the last capsule test's overlap (HitCapsule.coll_distance)
    u32 phantom[4];          // HitCapsule.victims_2 per hitbox: entities a phantom hit reached
    MeleeThrowHit throw_hit[2];
    // the reflector (ref: ftcoll.c:ftColl_CreateReflectHit, Fighter.reflect_hit / ReflectAttr)
    // The shape, multipliers and on/off (x2218_b3) are the core's Hits.reflect (sm_hit.h Reflector:
    // mode, keep_owner = x2218_b5 / ReflectDesc.x20, bone = reflect_hit.bone, offset, radius = size,
    // pos, max_damage = ReflectAttr.x1A30, dmg_mul = x1A34, speed_mul = x1A38).
    u8 reflect_done;         // reflect_hit.skip_update_pos: its centre was computed this frame
    u8 cb_reflect;           // reflect_hit_cb (MCB_*)
    u8 reflect_keep;         // x2218_b4: a reflect leaves the item with its owner (Confusion)
    u8 top_ko;               // x2222_b3: past the top blast zone is a KO in the air too (DamageIce, Jigglypuff's ShieldBreakFly); a motion change clears it
    f32 reflect_dir;         // x1A2C_reflectHitDirection: a reflect happened this frame (0 none)
    s32 reflect_over;        // x1A3C_damageOver: a hit too strong to reflect
    // the absorber (ref: ftcoll.c:ftColl_CreateAbsorbHit, Fighter.absorb_hit / AbsorbAttr): on (x2218_b6),
    // also taking reflectable items (x2218_b7), a sphere of absorb_size at absorb_off on joint absorb_bone
    u8 absorb_on, absorb_reflectables, absorb_done, _pad_absorb;
    s32 absorb_bone;
    f32 absorb_size;
    Vec3 absorb_off, absorb_pos;
    f32 absorb_dir;          // x1A40_absorbHitDirection: an absorb happened this frame (0 none)
    s32 absorb_damage;       // x1A44_damageTaken: the absorbed items' damage this frame
    s32 absorb_hits;         // x1A48_hitsTaken
    // dmg.armor1 (a move's armor: Yoshi's double jump) and dmg.x182c_behavior (the damage a hit does, scaled: Yoshi's egg),
    // both put back by a motion change (Fighter_ChangeMotionState)
    f32 armor1;
    f32 dmg_scale;
    u8 cb_take_dmg2;         // take_dmg_2_cb (MCB_*): run in Resolve after the damage and before the reaction (Yoshi's egg)
    u8 hurt_off;             // per capsule (bit i): set up anew with the offsets hurt_a / hurt_b (melee_hurt_init)
    u16 heal;                // dmg.x18F0: the healing left, a percent a frame (Fighter_8006CF5C: a Heart Container or a food eaten)
    Vec3 hurt_a, hurt_b;     // those offsets (ftHurtboxInit.a_offset / b_offset), for the one capsule that has them
    // the Lip's Stick's flower on the head (ftcommon.c:ftCommon_8007FC7C .. 8007FFD8; melee_itco.c)
    s16 flower;              // x1980: the flower item (entity index, -1 none)
    s8 flower_dir[2];        // x2020 / x2021: the stick's last side each way (a change counts as a shake)
    s32 flower_left;         // x2018: the frames it stays (shaken off faster)
    s32 flower_tick;         // x201C: the frames to its next damage (ftCommonData.x6F8)
    f32 flower_dmg;          // x2024: the Lip's Stick damage that grew it (its size)
} MeleeHit;

// An AbsorbDesc (ref: ft/types.h: x0_bone_id, x4_offset, x10_size) from the fighter's attributes.
typedef struct MeleeAbsorbDesc { s32 joint; Vec3 offset; f32 size; } MeleeAbsorbDesc;
MeleeAbsorbDesc melee_absorb_desc(const u8 *p);
// ref: ftcoll.c:ftColl_CreateAbsorbHit — the fighter's absorber on (until its next motion change). Items it
// takes run their absorbed logic; the fighter's kind reacts in Resolve (MeleeSpecials.on_absorb, ftData_OnAbsorb)
// reading absorb_dir / absorb_damage / absorb_hits.
void melee_absorb_create(World *w, Entity *e, const MeleeAbsorbDesc *d);

// Per-character hit data (in MeleeChar).
typedef struct MeleeHurtDesc {
    s16 joint;               // Fighter.parts index (ftHurtboxInit.bone_idx)
    u8 height;               // HurtHeight
    u8 grabbable;
    Vec3 a, b;               // capsule ends in the joint's space
    f32 radius;
} MeleeHurtDesc;

typedef struct World World;
typedef struct Entity Entity;

// --- melee_hit.c ------------------------------------------------------------------------------
extern const HitRules kMeleeHitRules;
extern const XgRules kMeleeXgRules;   // the cross-game boundary (sm_xhit.h)
s32 melee_ledge_held(const World *w, const Entity *e, s32 *facing);   // XgRules.ledge_held (melee_cliff.c)
void melee_ledge_release(World *w, Entity *e);                        // XgRules.ledge_release (melee_cliff.c)
bool melee_jostle_box(const World *w, const Entity *e, f32 *lo, f32 *hi);   // XgRules.jostle_box (melee_states.c)
void melee_yoshiegg_hit(World *w, Entity *e);
void melee_yoshiegg_acc(World *w, Entity *e);   // MCB_YOSHI_EGG_HIT (melee_ft_yoshi_lay.c)
void melee_hit_init(World *w, Entity *e);                       // spawn (ref: Fighter_UnkInitReset, ftColl_8007B320)
bool melee_hit_script_op(World *w, Entity *e, u32 op, const u32 *a, u32 n);  // script ops of the hit aspect
// ref: fighter.c:Fighter_ChangeMotionState — the hit fields it resets (flags: Ft_MF_*)
void melee_hit_change_motion(World *w, Entity *e, s32 msid, u32 mflags, s32 move_id);
// ref: ftcoll.c:ftColl_8007AFF8 (every hitbox off), ftColl_8007AFC8 (one)
void melee_hitbox_clear_all(Entity *e);
// Body state (ref: ftcoll.c:ftColl_8007B62C script state, 8007B760/8007B7A4 timers, 8007B0C0 hurtboxes)
void melee_body_set(Entity *e, s32 state);
// ref: ftcoll.c:ftColl_8007B1B8 — a shield bubble at a joint (a counter's, Guard's) whose hit runs cb
// in Resolve (shield_hit_cb)
void melee_shield_set(Entity *e, s32 joint, Vec3 offset, f32 radius, u8 cb);
// ref: ftcoll.c:ftColl_8007ABD0 — hitbox `id`'s damage (smash charge and staling applied)
void melee_hitbox_set_damage(World *w, Entity *e, u32 id, u32 raw);
// ref: ft_0881.c:ft_800892A0 — a new attack instance of the current move
void melee_new_attack_instance(World *w, Entity *e);
// ref: ftcommon.c:ftCommon_8007DB58 — the take_dmg_cb of a fighter taking a hit
void melee_take_dmg_cb(World *w, Entity *e);
void melee_body_timed_intangible(Entity *e, s32 frames);
void melee_body_timed_invincible(Entity *e, s32 frames);
void melee_hurt_set_all(Entity *e, s32 state);
// ref: ftcoll.c:ftColl_HurtboxInit with zero offsets — capsule i set up anew on joint `joint` (a ball on it),
// until the next motion change (x221A_b6)
void melee_hurt_init_bare(Entity *e, u32 i, s32 joint, u8 height, bool grabbable, f32 radius);
// The same with offsets a and b on the joint (ftColl_HurtboxInit; Yoshi's egg): one capsule per fighter has them
void melee_hurt_init(Entity *e, u32 i, s32 joint, u8 height, bool grabbable, Vec3 a, Vec3 b, f32 radius);
// ref: fighter.c:Fighter_TakeDamage_8006CC7C (percent, capped at 999)
void melee_take_damage(Entity *e, f32 dmg);
// ref: ftcommon.c:ftCommon_CalcHitlag
f32 melee_calc_hitlag(const World *w, s32 dmg, s32 msid, f32 mul);
// Hitlag start for e (ref: fighter.c:Fighter_UnkRecursiveFunc_8006D044) and exit (Fighter_8006D10C).
void melee_hitlag_enter(World *w, Entity *e);
void melee_hitlag_exit(World *w, Entity *e);
// The phases' hit parts: procHitlag (pass 0), procAnim's timers (pass 1), procUpdate's decays
// and hitlag callback (Move).
void melee_hit_proc_hitlag(World *w, Entity *e);
void melee_hit_proc_anim_timers(World *w, Entity *e);
void melee_hit_proc_update(World *w, Entity *e);   // while not in hitlag: knockback and push decay
void melee_hit_proc_update_hitlag(World *w, Entity *e); // always: combo push and hitlag_cb
// A joint's world matrix / a point on it (Fighter.parts[joint]).
void melee_joint_mtx(const World *w, const Entity *e, s32 joint, MeleeMtx *out);
// Every joint's world matrix (out[SM_MAX_BONES]), with the thrown fighter's constraint.
void melee_world_all(const World *w, const Entity *e, MeleeMtx *out);
f32 melee_knockback_weight(const World *w, const Entity *vic, f32 kbg, f32 wkb, f32 bkb, u32 unstaled, f32 weight);
// ftColl_80079AB0 from outside Resolve: a hit of `damage` on a victim at `percent_before`, with the
// knockback formula's d (tests: the cross-game victim rule, crossgame.md §7)
f32 melee_knockback_at(const World *w, const Entity *vic, f32 kbg, f32 wkb, f32 bkb, f32 d, f32 percent_before, f32 damage);
Vec3 melee_joint_point(const World *w, const Entity *e, s32 joint, Vec3 off);
s32 melee_part_joint(const World *w, const Entity *e, s32 part);   // ref: ftParts_GetBoneIndex
// Trace export: the hit fields of one fighter (after its movement fields) and the tick's events.
void melee_trace_hits(const World *w, const Entity *e, FILE *o);
// One hitbox record (the probe's put_hitbox), for fighters and items.
void melee_trace_hitbox(const World *w, FILE *o, const Hitbox *hb, int id, bool first);
// ref: ft_0881.c:ft_80089118 — the staleness multiplier of `move_id` in a fighter's queue
f32 melee_stale_mul(const World *w, const Entity *fighter, s32 move_id);
// ref: ftcoll.c:ftColl_CreateReflectHit — the fighter's reflector on, with its callback (MCB_*)
void melee_reflect_create(World *w, Entity *e, const MeleeReflectDesc *d, u8 cb);
void melee_trace_events(const World *w, FILE *o);
// Launch event for a knockback applied outside Resolve (throws), logged like the probe's.
void melee_log_launch(World *w, Entity *e, s32 attacker, f32 kb, s32 angle, f32 launch_angle);
// The collision tests the item damage layer shares (melee_itemhit.c): lbColl_80006E58 (a swept
// hitbox against a capsule in joint space m; `broad` scales the capsule's radius for the box test) and
// lbColl_80006094 (two swept hitboxes).
bool melee_test_capsule(Vec3 h0, Vec3 h1, f32 hr, Vec3 c0, Vec3 c1, f32 cr, const MeleeMtx *m, f32 broad,
                        f32 *overlap);
bool melee_test_swept_pair(Vec3 a0, Vec3 a1, f32 ra, Vec3 b0, Vec3 b1, f32 rb);
// lbColl_80006E58's hurt_coll_pos for a hit melee_test_capsule found: presentation only (the hit sparks' place)
Vec3 melee_capsule_contact(Vec3 h0, Vec3 h1, Vec3 c0, Vec3 c1, f32 cr, const MeleeMtx *m);
// ref: lbcollision.c:lbColl_800083C4 — fighter e's hurt capsule i with its ends computed this frame
void melee_hurt_touch(World *w, Entity *e, u32 i);
// ref: itcoll.c:it_8026FAC4 -> lbColl_80008688: the item's hitboxes of src's group record `victim`
void melee_item_record(Entity *it, const Hitbox *src, s8 victim, u8 flag, u8 clank_group, bool timed);
// ref: ftcoll.c:ftColl_80076808 — the fighter's hitboxes of hb's group record `victim` (mode: SM_REC_*)
void melee_fighter_record(Entity *e, const Hitbox *hb, s8 victim, u8 flag);

// Oracle feeding: the tick's traced contacts on one victim ("hit.contacts", ARCHITECTURE §5.1).
#define MELEE_FEED_CONTACTS 16
typedef struct MeleeContactFeed {
    u32 n;
    struct { u8 kind; s8 attacker, hitbox, other; } c[MELEE_FEED_CONTACTS];
    u32 ov[MELEE_FEED_CONTACTS];     // a hit's overlap (coll_distance), f32 bits
    s32 item[MELEE_FEED_CONTACTS];   // an item attacker's id (Item.x1C, Article.id), -1 a fighter: the
                                     // stepping World resolves it (melee_feed_resolve_items), so a
                                     // snapshot's copy finds its own items
} MeleeContactFeed;
// ref: ftcoll.c:ftColl_80079AB0 with the default ratios (1): a hit's knockback on vic
f32 melee_knockback(const World *w, const Entity *vic, f32 kbg, f32 wkb, f32 bkb, u32 unstaled);

// HitEvent.game[] slots for Melee's outcome events (the probe's x.melee fields)
enum { MELEE_EV_KB_RAW, MELEE_EV_PERCENT_TEMP, MELEE_EV_ELEMENT, MELEE_EV_APPLIED, MELEE_EV_LAUNCHED, MELEE_EV_STATE,
       MELEE_EV_HAS_ANGLE, MELEE_EV_ITEM /* any event: an item attacker (melee_hit.c item_tag) */ };

// --- melee_damage.c ---------------------------------------------------------------------------
// ref: ftCo_Damage.c:ftCo_8008EC90 (the knockback reaction; grab pairs; the launch)
void melee_damage_react(World *w, Entity *e);
// ref: ftCo_Damage.c:ftCo_8008DCE0 (enter a damage state: hitstun, launch velocity)
void melee_damage_launch(World *w, Entity *e, s32 msid_override, f32 facing);
// ref: ftCo_Damage.c:ftCo_8008E9D0 (a hit without a reaction)
void melee_damage_no_react(World *w, Entity *e);
// ref: ftCo_Damage.c:ftCo_8008E984 (a hit during a launch's hitlag too weak to relaunch)
bool melee_damage_hit_while_launched(const World *w, const Entity *e);
s32 melee_ko_predict(const World *w, const Entity *e);   // GameModule.ko_predict (melee_damage.c)
void melee_damage_on_every_hitlag(World *w, Entity *e);   // ftCo_Damage_OnEveryHitlag
void melee_damage_on_exit_hitlag(World *w, Entity *e);    // ftCo_Damage_OnExitHitlag
// ref: ftCo_DamageFall.c:ftCo_80090780 (DamageFall)
void melee_damagefall_enter(World *w, Entity *e);
// ref: ftCo_Rebound.c:ftCo_80099D9C
void melee_rebound_enter(World *w, Entity *e);
// ref: ftCo_0C35 / pl: the blast zones (Dead*)
void melee_dead_check(World *w, Entity *e);
// The same without the game's conditions: the stock rules counted a KO the game's test missed.
void melee_dead_force(World *w, Entity *e);
// A fighter in the screen KO (DeadUpFall and its hit-camera and ice motions), for drawing: its place in the camera's
// space (Fighter.mv x50: ftDrawCommon_80080E18 draws it at the inverse view times that). false: not in one.
bool melee_dead_up_fall_view(const Entity *e, Vec3 *cam_pos);

// --- melee_attack.c ---------------------------------------------------------------------------
bool melee_gate_attack1(World *w, Entity *e);     // ftCo_Attack1_CheckInput
bool melee_gate_attack_s3(World *w, Entity *e);   // ftCo_AttackS3_CheckInput
bool melee_gate_attack_hi3(World *w, Entity *e);  // ftCo_AttackHi3_CheckInput
bool melee_gate_attack_lw3(World *w, Entity *e);  // ftCo_AttackLw3_CheckInput
bool melee_gate_attack_s4(World *w, Entity *e);   // ftCo_AttackS4_CheckInput
bool melee_gate_attack_hi4(World *w, Entity *e);  // ftCo_AttackHi4_CheckInput
bool melee_gate_attack_lw4(World *w, Entity *e);  // ftCo_AttackLw4_CheckInput
bool melee_gate_attack_dash(World *w, Entity *e); // ftCo_AttackDash_CheckInput
bool melee_gate_attack_air(World *w, Entity *e);  // ftCo_AttackAir_CheckInput
s32 melee_attack_air_msid(const World *w, const Entity *e);   // ftCo_AttackAir_GetMsidFromCStick
bool melee_attack_air_input(const World *w, const Entity *e);  // A pressed or ftCo_800DF478
// The smash-charge script op and its per-frame input check (ref: ft_0DF0.c).
void melee_smash_charge_op(World *w, Entity *e, s32 frames, f32 damage_mul, s32 colanim);
void melee_smash_charge_input(World *w, Entity *e);
// Landing with an aerial's lag (LandingAir*, L-cancel), from the air states' landing callback.
bool melee_attack_air_land(World *w, Entity *e);

// --- melee_guard.c ----------------------------------------------------------------------------
bool melee_gate_guard(World *w, Entity *e);        // ftCo_Guard.c:ftCo_80091A4C
bool melee_gate_escape(World *w, Entity *e);       // ftCo_Escape.c:ftCo_80099794 (roll/spot dodge)
bool melee_gate_escape_air(World *w, Entity *e);   // ftCo_EscapeAir.c:ftCo_80099A58
void melee_guard_on_shield_hit(World *w, Entity *e);      // MCB_GUARD_SHIELD_HIT
void melee_guard_on_every_hitlag(World *w, Entity *e);    // MCB_GUARD_HITLAG
void melee_guard_on_exit_hitlag(World *w, Entity *e);     // MCB_GUARD_EXIT_HITLAG
void melee_shieldbreak_enter(World *w, Entity *e);        // ftCo_ShieldBreakFly.c:ftCo_80098B20
f32 melee_shield_scale(const World *w, const Entity *e);  // ftCo_Guard.c inlineB0
void melee_grab_init(Entity *e, f32 timer);                // ref: ftcommon.c:ftCommon_InitGrab
bool melee_grab_mash(World *w, Entity *e, f32 amount);     // ref: ftcommon.c:ftCommon_GrabMash
bool melee_gate_catch_guard(World *w, Entity *e);          // ref: ftCo_Catch.c:ftCo_800D8B9C (grab out of shield)

// --- melee_catch.c ----------------------------------------------------------------------------
bool melee_gate_catch(World *w, Entity *e);        // ftCo_Catch_CheckInput
bool melee_gate_catch_dash(World *w, Entity *e);   // ftCo_800D8A38
// A grab resolved (ref: fighter.c:Fighter_procGrabColl: grab_cb then grabbed_cb).
void melee_catch_on_grab(World *w, Entity *e, Entity *victim);
// Release a grab pair (ref: ftCo_800DC920) and the throw release (ftCo_800DE2A8 / 800DE7C0).
void melee_catch_release(World *w, Entity *holder, Entity *held);
void melee_catch_accessory(World *w, Entity *e);   // accessory callbacks after Collide
// x1828 == 1: a grab pair hit, the held fighter launched out of the grab (ftCo_8008E908 path)
void melee_catch_release_launch(World *w, Entity *e);
void melee_catchcut_enter(World *w, Entity *e, bool both);   // ref: ftCo_CatchCut.c:ftCo_800DA698
void melee_capturecut_enter(World *w, Entity *e);            // ref: ftCo_CaptureCut.c:ftCo_CaptureCut_Enter
void melee_capturedamage_try(World *w, Entity *e);          // ref: ftCo_0DC2.c:ftCo_800DC284 / ftCo_800DC3A4 (a held fighter hit)
// For the fighters' own grabs: ftCo_800DDDE4 (the throw's hitbox on the thrown), ftCo_800DB368
// (XRotN pinned to the holder's TransN2, the holder being MeleeHit.victim), ftCo_800DB464 (follow
// XRotN: MCB_THROWN_ACC), ftCo_800DE7C0 with no victim (the launch, upward: angle 90 instead of the hit's).
void melee_throw_release(World *w, Entity *thrower, Entity *thrown, bool arg);
void melee_pin_xrotn(World *w, Entity *e);
void melee_thrown_launch_plain(World *w, Entity *e, Entity *thrower, bool upward);
void melee_catch_anim_pinned(World *w, Entity *e);   // ftCo_800DB500 (in the animation step)
void melee_stale_push(World *w, Entity *atk, Entity *vic);  // ref: ftcoll.c:ftColl_8007891C
void melee_stale_push_xg(World *w, Entity *atk, const Entity *vic);   // the queue only (another game's victim)
// Grabs across games (sm_xhit.h; melee_catch.c).
void melee_catch_on_grab_xg(World *w, Entity *e);
bool melee_catch_xg_drop(World *w, Entity *e);
void melee_xg_lay(World *w, Entity *e, Entity *v);
// Egg Lay across games (melee_ft_yoshi_lay.c): its tongue's grab callbacks; Yoshi (or Kirby's copy) holding the fighter it
// caught, from the catch to the lay; the tongue's catch of another game's fighter (Yoshi's side, the boundary's carry)
bool melee_ys_lay_grab(u8 cb_grab);
bool melee_ys_lay_holding(const World *w, const Entity *e);
void melee_ys_lay_grab_xg(World *w, Entity *e, Entity *v);
void melee_ys_egg_enter_xg(World *w, Entity *v, s8 facing);   // YoshiEgg for another game's Yoshi (Melee Yoshi's egg numbers)
void melee_xg_egg(World *w, Entity *v, const XEggLay *lay);
bool melee_xg_hold_point(const World *w, const Entity *g, Vec3 *out);
s32 melee_xg_holding(const World *w, const Entity *g);
void melee_xg_let_go(World *w, Entity *g, u8 how);
bool melee_xg_hold_timer(const World *w, const Entity *g, const Entity *v, f32 *frames, f32 *dec, f32 *mash);
bool melee_xg_capturable(const World *w, const Entity *v, const Entity *g);
void melee_xg_capture(World *w, Entity *v, const Entity *g);
void melee_xg_held(World *w, Entity *v);
void melee_xg_thrown(World *w, Entity *v, const Entity *g, u8 dir);
void melee_xg_pinned(World *w, Entity *v);
Vec3 melee_xg_hold_anchor(const World *w, const Entity *v);
void melee_xg_held_hit(World *w, Entity *v, const XHit *h);
void melee_xg_release(World *w, Entity *v, u8 how, const XHit *x);
void melee_add_damage(Entity *vic, f32 dmg);                // ref: ftcoll.c:ftColl_80076640
s32 melee_hit_status(const Entity *e);                      // ref: ftcoll.c:ftColl_8007B868
void melee_calc_knockback(const World *w, Entity *e);       // ref: ftCo_Damage_CalcKnockback
void melee_damage_di(World *w, Entity *e);                  // ref: ftCo_Damage.c:ftCo_8008E5A4
