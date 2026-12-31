// melee_game.h — the Melee game module: rules, common states and character data (ARCHITECTURE §1, §4).
//
// Behaviour is reimplemented from the Melee decomp (doldecomp/melee, NTSC 1.02) as a
// specification; functions cite what they follow with `// ref:`. Names follow the game where
// that helps comparing traces (motion state ids, the Fighter field a value mirrors), but the
// structure is the core's: kinetic channels, the script flag channel, the core resolver.
#pragma once
#include "gen/melee_data.h"
#include "melee_dyn.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_skel.h"
#include "sm_data.h"
#include "sm_pack.h"
#include "sm_player.h"
#include "sm_sim.h"

extern const GameModule kMeleeGame;

// --- disc data -------------------------------------------------------------------------------
// Open the disc image the module's match setup reads (melee_match_*).
int melee_open(const char *iso_path, char *err, size_t errlen);
bool melee_is_open(void);
// The open disc's identity for import-cache keys (sm_cache_fingerprint_file of the image), 0 if none.
u64 melee_source(void);
// A whole file from the disc (caller frees), NULL if absent.
u8 *melee_read_file(const char *name, u32 *size);
// Every file on the open disc, in its file table's order (presentation tools: the asset catalogue).
void melee_each_file(void (*fn)(void *user, const char *path, u32 size), void *user);
// The open disc's main.dol (caller frees), NULL if none. Presentation-side tables (melee_audio.c).
u8 *melee_read_dol(u32 *size);
// The loader's arena: what match setup loads lands here, then moves to the match's MatchAssets
// (melee_match_end). Importers use it; the sim never does (it reads world_data).
DataArena *melee_arena(void);

// ftCommonData (PlCo.dat ftLoadCommonData[0]) of the match: tuning constants.
enum { MELEE_WORD_COMMON, MELEE_WORD_PDATA, MELEE_WORD_ITCO, MELEE_WORD_CAMERA, MELEE_WORD_STAGE, MELEE_WORD_QUAKE, MELEE_WORD_ITEMS };   // MatchAssets.game_words[SM_GAME_MELEE]
// MELEE_WORD_ITEMS: the common items' block (melee_itco.c: their Articles, the stage's weights), 0 in assets built before it
// MELEE_WORD_STAGE: the stage's moving parts (melee_ground.h descriptor), 0 for a static stage
// MELEE_WORD_QUAKE: the stage file's quake_model_set (melee_quake.h), 0 in assets built before it
// MELEE_WORD_ITCO: ItemCommonData (ItCo.usd itPublicData x0, it_804D6D28)
// MELEE_WORD_CAMERA: the match camera's data (melee_camera_params), 0 in assets built before it
static inline const u8 *melee_common(const World *w)
{
    return data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_COMMON]);
}
#define CD(w, field) ftCommonData_##field(melee_common(w))

// --- characters ------------------------------------------------------------------------------
typedef struct MeleeAction {           // one subaction (Fighter_WaitAnimData) of a fighter
    ClipId clip;                       // 0 = none
    ClipId clip_parts;                 // another kind's FigaTree (a thrown animation) on generic parts, for
                                       // the victims of other kinds this fighter throws (0 = none)
    ScriptId script;
    u32 flags;                         // x10_animCurrFlags (Fighter.x594 while it plays)
    u8 blend;                          // ftData.x10[i][0]: default blend frames
    DataAddr name;                     // Fighter_WaitAnimData.x0: the subaction's name (a string in the arena; the lab browser lists it)
} MeleeAction;

// Articles a fighter keeps (Kirby's copy abilities' projectiles come from other files, melee_kirby.h)
#define MELEE_ARTICLES 32

// One fighter's read-only data in a match (MatchAssets.chars), all loaded at match setup.
typedef struct MeleeChar {
    CharData base;                     // base.kind = FighterKind (index into kMeleeFighters)
    DataAddr attr;                     // ftCo_DatAttrs in the match's Melee arena
    DataAddr ext_attr;                 // ftData.x4: the fighter's special attributes (melee_specials.h)
    DataAddr dat_base;                 // the start of its Pl<Xx>.dat's data block in the arena: a script command's address less this is its
                                       // offset in the file, the same on every machine (the lab mode's move parameters are keyed by it)
    s32 nactions;
    MeleeAction *actions;
    Skeleton skel;                     // the model's JObj tree (Pl<Xx>Nr.dat)
    MeleeSkelInfo si;                  // si.skel = &skel
    s16 ecb_bones[6];                  // ftData.x44: joints whose AABB is the ECB
    f32 ecb_side_y;                    // ftData.x44.unkC: side points' height offset
    f32 ledge_snap_x, ledge_snap_y, ledge_snap_h;
    Vec2 push_box;                     // ftData.x50 (Fighter.x2C4): the body's centre offset along
                                       // its facing and half width, for fighter-vs-fighter pushes
    DataAddr wait_anims;               // ftData.x24: idle animation table (WaitStruct)
    DataAddr squat_wait_anims;         // ftData.x28
    // hit aspect
    u8 nhurt;                          // ftData.x30->count
    MeleeHurtDesc hurt[MELEE_HURTBOXES];   // ftData.x30->inits (ftColl_8007B320)
    s16 part_joint[MELEE_PARTS];       // FighterPartsTable.part_to_joint (ftParts_GetBoneIndex), -1
    s16 neck;                          // the wide rule's neck joint (sm_wide.h), -1 none
    s16 shield_joint;                  // ftData.x8->x11: the shield's (and the grab's) joint
    s16 thrown_joint;                  // ftData.x34: a thrown fighter's hitbox (ft_8007C17C)
    f32 thrown_radius;
    // ftData.x20->x0[2]: the shield pose, joints from TransN on (ftCo_Guard.c ftCo_80091E78)
    u16 guard_pose_first, guard_pose_n;
    Vec3 *guard_t, *guard_r, *guard_s;
    // Sheik's whip poses (ftData.x48_items[4][2] for SpecialS, [5][2] for SpecialAirS): joint trees laid over the model
    // from TransN on (ftSk_SpecialS_80110610 -> ftanim.c:ftAnim_8006FA58 / ftAnim_80070010)
    struct { u16 first, n; Vec3 *t, *r, *s; } aux_pose[2];
    MeleeDynDesc dyn;                  // ftData.x2C: bone dynamics chains and colliders
    // articles (ftData.x48_items, melee_item.h): the fighter's projectiles and other items
    u32 narticles;
    MeleeArticle articles[MELEE_ARTICLES];
    DataAddr sfx;                      // ftData.x4C (FtSFX): the fighter's voice ids (melee_sound.c)
    u8 item_part;                      // ftData.x8->x10: the joint a light item hangs from (ftpickupitem_800948A8)
    u8 heavy_part;                     // ftData.x8->x11: the joint a heavy item (a crate, a barrel) hangs from
    u8 head_part;                      // ftData.x8->x12: the joint the Lip's Stick's flower grows on (ftCommon_8007FC7C)
    u8 _padm[2];
    f32 pickup[12];                    // ftData.x40 (itPickup): gr_light, gr_heavy, air_light boxes {x offset, y offset, half x, half y}
    DataAddr hand_pose;                // ftData.x1C: per hand {first part, count, parts, AnimJoint *poses[]} (ftAnim_80070904)
    DataAddr opt_parts;                // Fighter_804D6540[kind]: the optional parts (ftParts_8007506C)
    DataAddr items_tab;                // ftData.x48_items: the articles' table (Yoshi's egg model is entry 3: a bare joint)
    DataAddr leg_ik;                   // ftData.x58: the legs' IK joints and lengths (ftData_x58_t, melee_leg_ik)
    // The optional part ftXx_Init_OnLoad fills from ftData.x48_items[6] (Link's and Young Link's, ftParts_800753D4): its part (an
    // empty root in skel, -1 none), the part it hangs on and its translation there (the copied joint's). melee_hit.c's shield bubble
    // (their Wait bubble's joint) is placed through it.
    s16 opt_att_part, opt_att_parent;
    Vec3 opt_att_t, opt_att_r, opt_att_s;   // (the copied joint's translation, rotation and scale)
} MeleeChar;

static inline const MeleeChar *melee_char(const World *w, const Entity *e) { return (const MeleeChar *)entity_char(w, e); }
// FighterKind from a name as the input scripts spell it ("fox", "marth", ...), -1 if unknown.
s32 melee_kind_from_name(const char *name);

// --- match setup (sm_assets.h) ------------------------------------------------------------------
// The disc must be open. begin registers the module, starts a fresh loader arena and loads
// PlCo.dat; add_char loads a fighter with every action's clip and script; set_stage loads the
// stage; end hands the arena to the assets. Nothing loads after that.
int melee_match_begin(MatchAssets *a, char *err, size_t errlen);
s32 melee_match_add_char(MatchAssets *a, s32 kind);     // CharId, or -1
int melee_match_set_stage(MatchAssets *a, const char *name, char *err, size_t errlen);
// Another stage of the match (a stage cycle's: frontend/assetcache.c): loaded as melee_match_set_stage does, its camera block
// (MELEE_WORD_CAMERA) written at once from its own ground parameters, and the match's own stage's left as the one
// melee_match_end writes. Between melee_match_begin and melee_match_end, after the match's characters.
int melee_match_add_stage(MatchAssets *a, const char *name, char *err, size_t errlen);
void melee_match_end(MatchAssets *a);

// A subaction's animation length (FigaTree.frames), 0 without one.
f32 melee_action_length(const World *w, const MeleeChar *c, s32 anim_id);

// ftCo_DatAttrs field of an entity's fighter.
// With lab-mode commits in the World or a param pack in the match (melee_tune.c) the reader gets a patched copy of the block.
const u8 *melee_attr_patched(const World *w, const Entity *e, const u8 *base);
// The block a fighter of `kind` reads: `base` with the match's pack and then the World's edits applied (either may be NULL or
// empty: `base` itself comes back). The pack's part is built once per (pack, kind); the edits' part is a copy in a small ring.
const u8 *melee_attr_resolve(const SmPack *pk, const ParamState *ps, u32 kind, const u8 *base);
bool melee_attr_patch(const ParamState *ps, u32 kind, const u8 *base, u8 *out);   // out is ftCo_DatAttrs_SIZE bytes; false: untouched
void melee_tune_register(void);   // the key space for sm_param_commit; idempotent

// --- move parameters: the numeric arguments of a script's hitbox commands (lab mode; melee_tune.c) ---
// A fighter's action scripts are translated into IR when it loads, with each argument decoded and fixed. The hitbox commands
// (0B create, 0C set damage, 0D set size) therefore carry the command's own address as their last argument, and the op
// handlers (melee_hit.c) ask melee_move_arg for each tunable argument as they run: an edit in the World, else the match's
// pack, else the decoded value. The parameter is keyed by the fighter's kind (the owner), the command's byte offset in its
// file (>> 2) and the argument's slot: key = SM_PK(SM_PK_MELEE_MOVE, off >> 2 << 5 | slot).
enum { MOVE_DAMAGE, MOVE_SIZE, MOVE_Z_OFFSET, MOVE_Y_OFFSET, MOVE_X_OFFSET, MOVE_ANGLE, MOVE_KB_GROWTH, MOVE_KB_WEIGHT, MOVE_KB_BASE, MOVE_SHIELD_DAMAGE, MOVE_SLOTS };
// The value of one argument as the command runs: `base` (the decoded one) unless an edit or the pack names it. `cmd` is the
// command's arena address (its last IR argument).
u32 melee_move_arg(const World *w, const Entity *e, u32 cmd, u32 slot, u32 base, bool is_signed);
// The pure lookup (edits, then the pack): false when neither names (kind, off, slot).
bool melee_move_lookup(const SmPack *pk, const ParamState *ps, u32 kind, u32 off, u32 slot, f32 *out);
const char *melee_move_slot_name(u32 slot);

// The move browser's view: a fighter's actions (subactions), and the hitbox commands in an action's script.
typedef struct MeleeMoveBox {
    u32 off;               // the command's byte offset in its file (the key's)
    u32 op;                // MELEE_SOP_HITBOX (create), MELEE_SOP_HITBOX_DAMAGE or MELEE_SOP_HITBOX_SIZE
    u32 id;                // the hitbox slot it works on
    u32 base[MOVE_SLOTS];  // the arguments as the script decodes them (signed ones as two's complement)
    bool has[MOVE_SLOTS];  // which of the slots this command has
} MeleeMoveBox;
u32 melee_move_count(const World *w, const Entity *e);
const char *melee_move_name(const World *w, const Entity *e, u32 action);   // the subaction's name ("" for none)
u32 melee_move_boxes(const World *w, const Entity *e, u32 action, MeleeMoveBox *out, u32 cap);
// One argument of a listed command as it runs now: the decoded one, or an edit's or the pack's.
u32 melee_move_effective(const World *w, const Entity *e, const MeleeMoveBox *b, u32 slot);

// --- the attribute browser's view (lab mode; melee_tune.c) ---
// The tunable fields of the attribute block, in the generator's order: the floats and the two counts the sim accepts commits for.
u32 melee_attr_tunable_count(void);
bool melee_attr_tunable(u32 i, const char **name, u32 *offset, bool *is_count);
f32 melee_attr_read(const u8 *block, u32 offset, bool is_count);   // a field of a block, as a number
// A Melee fighter's kind and name; false for any other entity.
bool melee_fighter_info(const World *w, const Entity *e, u32 *kind, const char **name);
// The fighter's attribute block as shipped (no pack, no edits) and as it reads now (with them).
const u8 *melee_attr_shipped(const World *w, const Entity *e);
const u8 *melee_attr_now(const World *w, const Entity *e);
static inline const u8 *melee_attr(const World *w, const Entity *e)
{
    const u8 *p = data_ptr(world_data(w, SM_GAME_MELEE), melee_char(w, e)->attr);
    return w->params.n || sim_ofc(w)->pack ? melee_attr_patched(w, e, p) : p;
}
// The same block, with the read noted for lab mode's "recently read" list (sm_param.h): `field` is the accessor's field name,
// the id SM_PARAM_GAME_MELEE / the fighter's kind / SM_PK_MELEE_ATTR / the field's byte offset. Only while the recorder is
// on (ATTR checks sm_param_on first); it never changes what the sim reads.
const u8 *melee_attr_noted(const World *w, const Entity *e, const char *field);
#define ATTR(w, e, field) ftCo_DatAttrs_##field(sm_param_on ? melee_attr_noted((w), (e), #field) : melee_attr((w), (e)))
// The special attributes' (ftData.ext_attr) noting read, for a fighter file's own accessor macro: `block` is the block it reads,
// `tab`/`n` its generator field table (kftFox_DatAttrsFields), `field` the field name. The id is SM_PARAM_GAME_MELEE / kind /
// SM_PK_MELEE_EXT / the byte offset: listed, not editable (no commit key space for them yet). Returns `block`.
const u8 *melee_ext_noted(const World *w, const Entity *e, const u8 *block, const SmFieldDesc *tab, int n, const char *field);
bool melee_ext_field_name(u32 kind, u32 off, char *out, size_t cap);   // "melee.ext.<field>"; false: not a known fighter / field
bool melee_ext_field_offset(u32 kind, const char *name, u32 *off);     // the inverse, by the bare field name
f32 melee_ext_read(const World *w, const Entity *e, u32 off);          // a field's value as shipped
// Lab mode's grouped chart (sm_param.h): a fighter entered a motion state (melee_change_motion_src, only while the recorder is on).
typedef struct MeleeStateDef MeleeStateDef;
void melee_lab_motion(const World *w, const Entity *e, const MeleeStateDef *def);
// A motion state of this fighter by id: its name and subaction (anim_id, -1 none). False when the fighter has no such state.
bool melee_lab_state(const World *w, const Entity *e, s32 msid, const char **name, s32 *anim_id);

// sim_warn_once keys (sm_sim.h).
#define MELEE_WARN_STATE (2u << 24)      // | motion state id
#define MELEE_WARN_FEATURE (3u << 24)    // | one of the MELEE_FEATURE_* below
enum { MELEE_FEATURE_TRANSN2 = 1, MELEE_FEATURE_UPDATE_CMD, MELEE_FEATURE_DOUBLE_JUMP, MELEE_FEATURE_DYN_TREES, MELEE_FEATURE_THROWN_ANIM,
       MELEE_FEATURE_CATCH_KIND };

// --- per-fighter runtime state (in Entity.game_ext) ------------------------------------------
typedef struct MeleeInput {            // ref: Fighter.input and its timers
    f32 lstick[3][2], cstick[3][2], trigger[3];   // [0] now, [1] last frame, [2] while disabled
    u32 held[3], pressed, released;
    u8 timer_lx, timer_ly, timer_trig;  // active_timer: frames since the axis crossed the smash
                                        // threshold (254 inside it)
    u8 since[5];                        // frames since pressing A, B, X/Y, L/R (analog), L/R
                                        // (digital): Fighter.x67C..x680
    u8 has_prev, disabled;
    u8 prev_a, prev_lr;                 // x683 / x684: since[0] / since[4] when the press came
    u8 since_sp[5];                     // x685..x689: frames since a jump, up-B, down-B, side-B and
                                        // neutral-B input (Fighter_UnkIncrementCounters_8006ABEC)
    u8 prev_jump, prev_hi;              // x68A / x68B: since_sp[0] / [1] when that input came
    u8 dur_lx;                          // active_duration.lstick.x: frames since the stick crossed
                                        // the x smash threshold (not reset inside it)
    u8 x2228_b7;                        // the side it crossed to last: 1 right, 0 left
    u8 sticky_lx;                       // active_sticky.lstick.x: timer_lx that no consumer stamps (Yoshi's Egg Roll)
    u8 sticky_ly;                       // active_sticky.lstick.y (UCF's SDI reads it)
    // UCF 0.84's pad buffer (melee_ucf.c; only while the player's UCF option is on, never for a partner): the raw stick
    // of this frame and the two before, and the frames the stick has held UCF's extended shield-drop band
    s8 ucf_raw[3][2];
    u8 ucf_sdrop;
    u8 _pad_sp[2];
} MeleeInput;
enum { MELEE_SINCE_JUMP, MELEE_SINCE_HI, MELEE_SINCE_LW, MELEE_SINCE_S, MELEE_SINCE_N };

// A partner's CPU AI (ref: ft/types.h CpuFighter; melee_cpu.c): the fields its follow AI reads and writes, by the
// game's offsets. Fighter pointers are entity indices (-1: none); the command script is its buffer and two offsets.
enum { MELEE_CPU_SCRIPT = 0x100 };
typedef struct MeleeCpu {
    s32 level;                         // +10 (Nana's: Popo's percent / 20, at most 9)
    s32 x18, x1C, x20;                 // the behaviour now, the one to return to, the one at its destination
    s32 x30;                           // frames left on the chosen target
    s32 x34;
    s32 x60;                           // frames left on a stage detour (x64: the destination to return to)
    s32 x7C, x80;                      // frame counters (x7C every CPU step, x80 every new command)
    s32 x84, x88, x8C;
    s32 xA4;                           // the attack picked (a command script index), 0 none
    s32 xA8[8], xCC[8];                // the defend and attack queues (xC8, xEC: their counts)
    s16 x44, x48;                      // the target, the one kept while xF9_b0
    u8 xC8, xEC;
    Vec2 x54, x64, x6C, x74;           // the destination, the saved one, the attack's box (x6C, x74)
    f32 x38, x3C, x5C;                 // the destination's radius, the walk-to distance, the distance to it
    f32 x558, x56C, x570;              // a jump's height; Nana's spacing; the recovery scale
    u8 f8_b0, f8_b12, f8_b34, f8_b5, f8_b6, f8_b7;
    u8 f9_b0, f9_b1, f9_b2, f9_b3, f9_b4, f9_b5, f9_b6, f9_b7;
    u8 fa_b1, fa_b2, fa_b34, fa_b5, fa_b6;
    u8 _pad0[3];
    u32 duration;                      // command_duration
    s16 csp, wpos;                     // csP (-1: none) and write_pos, as offsets into buf
    s8 buf[MELEE_CPU_SCRIPT];          // the command script buffer
} MeleeCpu;

// A following partner's CPU pad and sync state (ref: Fighter.cpu, CpuFighter; melee_players.c).
typedef struct MeleeFollow {
    s8 lx, ly, cx, cy;                 // cpu.lstick, cpu.cstick
    u8 lt, rt;                         // cpu.ltrigger, cpu.rtrigger
    u8 synced;                         // cpu.xFA_b7: playing the leader's queued input back
    u8 upb;                            // cpu.xFB_b0: its up special broke the sync (until it lands)
    u32 buttons;                       // cpu.buttons
    u8 started;                        // the queue was filled (ftCo_800A101C, at its first CPU step)
    u8 _pad[3];
    MeleeCpu cpu;                      // the AI that drives it out of sync (melee_cpu.c)
} MeleeFollow;

#define MELEE_FT_MODELS 12             // FtPartsDesc.model_num limit (ftParts_8007487C; MELEE_MODELS_MAX of melee_model.h)

typedef struct MeleeExt {
    // animation (ref: Fighter.cur_anim_frame, frame_speed_mul, x898, x8A4, x8A8, x594)
    f32 anim_frame, anim_rate, frame_acc;
    f32 blend_frames, blend_frame;
    s32 anim_id;
    u32 anim_flags;
    MeleeAnimPlayer player[2];         // [0] displayed skeleton, [1] animation skeleton
    Vec3 transn_pos, transn_prev, transn_off, transn_off_prev; // x68C, x698, x6A4, x6B0
    // input
    MeleeInput in;
    // flags and counters mirrored from Fighter
    u8 allow_interrupt;                // set by the script's IASA command
    u8 walljump_used;
    u8 x2227_b0;                       // jumped from the ground this airtime
    u8 rebirth_ko;                     // the stock rules counted this KO: the revival flow owns it (melee_rebirth.c)
    s32 ledge_cooldown;                // x2064
    s32 ecb_lock;                      // frames the ECB bottom stays locked
    Vec3 xA4, xD4;                     // xA4_unk_vel, xD4_unk_vel (hit aspect)
    // landing on an item's top (ft_0819.c, ftCo_800C703C): the ECB bottom's span (left x, right x, y) at the frame's start
    // (dmg.x1930.x0) and after the collision (xC), and the bounce: self_vel eased from xA4 over x1948 frames (x194C left)
    f32 stomp_prev[3], stomp_cur[3];
    s32 stomp_total, stomp_left;
    // collision (ref: CollData)
    Diamond ecb_desired;               // desired_ecb
    Vec3 coll_last;                    // CollData.last_pos (start of this frame's move)
    Vec3 coll_cur;                     // CollData.cur_pos
    u32 env_flags;                     // Collide_* flags of the last move
    u8 ecb_locked;                     // CollData_X130_Locked
    u8 ff_flow_only;                   // Ft_MF_UpdateCmd: the fast-forward runs the script's flow only
    u8 item_hidden;                    // !x221E_b3: the held item is not drawn (script op 0x23; ftLib_IsItemVisible)
    u8 air_land_frame;                 // the aerial's animation frame when it landed into its LandingAir* (255 at most): the
                                       // articles that play on through the landing start from it (G&W's turtle, sparky)
    Vec3 pos_delta;                    // Fighter.pos_delta (last frame's displacement)
    Vec3 prev_pos;                     // Fighter.prev_pos: cur_pos at the last procAnim (pos_delta's base; posture.pos_prev is the collision sweep's start)
    s32 facing_prev;                   // Fighter.facing_dir1 (facing when the state began)
    // ledges (ref: CollData.ledge_id_left / ledge_id_right, CollData.facing_dir, x221D_b7, x221D_b5)
    s32 ledge_left, ledge_right;       // the ledges the last air move's probe found (Collide_*LedgeGrab)
    s8 coll_facing;                    // which ledges a move looks for: 1 left ends, -1 right ends, 0 both
    u8 cliff_hold;                     // x221D_b7: on a ledge (catch, wait, a climb): others can't catch it
    u8 no_push;                        // x221D_b5: grounded fighters don't push this one
    u8 sfx_damage;                     // ftCo_8008DCE0's dmg.x1908/x190C: the launch's sound tier (melee_sound.c)
    MeleeHit h;                        // the hit aspect's fields (melee_hit.h)
    MeleeDyn dyn;                      // bone dynamics (Fighter.dynamic_bone_sets)
    u8 kind_vars[32];                  // Fighter.u: the fighter kind's own variables (specials)
    MeleeFollow follow;                // a partner's CPU pad (melee_players.c)
    s32 held_item;                     // Fighter.item_gobj: the held item's EntityHandle + 1, 0 none (melee_helditem.c)
    s8 hand_req[2];                    // Fighter.x8B0[i].x10 + 1: the hand pose a held item asks for (0 none)
    s8 hand_on[2];                     // x8B0[i].x11 + 1: the pose holding the hand's joints (flags_b5), 0 none
    s16 catch_window;                  // Fighter.x209C: frames left to catch an item that comes in reach (ftCo_800D71D8)
    u8 air_item_used;                  // x2224_b1: the air catch is spent until a ground motion (ftCo_800D705C / 800D7100)
    u8 invisible;                      // Fighter.invisible: not drawn (Farore's Wind, Vanish); a motion change clears it
    // leg IK (melee_dyn.h melee_leg_ik)
    u16 ik_flags;                      // Fighter.x221C_u16_y (script op 0x34; a motion change without Ft_MF_Unk24 clears it)
    u8 ik_saved;                       // per leg: ik_rot holds the rotations the IK replaced in the pose
    u8 ik_joint[2][3];                 // hip, knee and ankle joints of each leg
    f32 ik_rot[2][3][4];               // (Euler XYZ, or a quaternion while the joint blends: BonePose.r)
    // model variants (ref: Fighter.x5F4_arr[i].idx, x221D_b2; ftparts.c): the script's commands 1F / 20 / 21 set them, a motion
    // change without Ft_MF_SkipModel puts back the defaults; with it the selection carries into the new motion. Bit i of
    // model_set: model i shows model_idx[i] (-1 none); clear, its default (.prev: the model file's, or a held item's)
    u16 model_set;
    u8 model_changed;                  // x221D_b2: a variant was chosen since the last reset
    s8 model_idx[MELEE_FT_MODELS];
    // the wall jump (melee_wall.c; ref: Fighter.wall_jump_input_timer, x2110_walljumpWallSide)
    u8 wj_timer;                       // frames since a fast enough approach to the wall (254: none)
    s8 wj_side;                        // that wall's side: -1 left of the fighter, 1 right, 0 none yet
} MeleeExt;

_Static_assert(sizeof(MeleeExt) <= sizeof(((Entity *)0)->game_ext), "MeleeExt too big for Entity.game_ext");
static inline MeleeExt *melee_ext(Entity *e) { return (MeleeExt *)e->game_ext; }
static inline const MeleeExt *melee_cext(const Entity *e) { return (const MeleeExt *)e->game_ext; }

// Motion vars (Fighter.mv, a union the states share): addressed by the decomp's byte offsets so
// the aliasing the game relies on is kept (TurnRun reads mv.co.walk.middle_anim_frame, which is
// mv.co.turnrun.accel_mul).
#define MV_F(e, off) (*(f32 *)&(e)->sm.vars[(off)])
#define MV_I(e, off) (*(s32 *)&(e)->sm.vars[(off)])
// cmd_vars[4] (script-set) are the core script flags.
#define CMD_VAR(e, i) ((e)->sm.script_flags[(i)])

// Common motion state ids (ftCommon_MotionState), as the game numbers them.
enum {
    MS_FALL = 29, MS_WAIT = 14, MS_WALKSLOW = 15, MS_WALKMIDDLE = 16, MS_WALKFAST = 17, MS_TURN = 18,
    MS_TURNRUN = 19, MS_DASH = 20, MS_RUN = 21, MS_RUNDIRECT = 22, MS_RUNBRAKE = 23, MS_KNEEBEND = 24,
    MS_JUMPF = 25, MS_JUMPB = 26, MS_JUMPAERIALF = 27, MS_JUMPAERIALB = 28, MS_FALLF = 30, MS_FALLB = 31,
    MS_FALLAERIAL = 32, MS_FALLAERIALF = 33, MS_FALLAERIALB = 34, MS_SQUAT = 39, MS_SQUATWAIT = 40,
    MS_SQUATRV = 41, MS_LANDING = 42, MS_LANDINGFALLSPECIAL = 43, MS_PASS = 244, MS_OTTOTTO = 245, MS_OTTOTTOWAIT = 246,
    MS_COUNT = 341,
    // the hit aspect's
    MS_DEADDOWN = 0, MS_DEADLEFT = 1, MS_DEADRIGHT = 2, MS_DEADUP = 3, MS_DEADUPSTAR = 4, MS_DEADUPSTARICE = 5,
    MS_DEADUPFALL = 6, MS_DEADUPFALLHITCAMERA = 7, MS_DEADUPFALLHITCAMERAFLAT = 8, MS_DEADUPFALLICE = 9,
    MS_DEADUPFALLHITCAMERAICE = 10,
    MS_SLEEP = 11, MS_REBIRTH = 12, MS_REBIRTHWAIT = 13, MS_FALLSPECIAL = 35, MS_DAMAGEFALL = 38,
    MS_ATTACK11 = 44, MS_ATTACK12 = 45, MS_ATTACK13 = 46, MS_ATTACK100START = 47, MS_ATTACK100LOOP = 48,
    MS_ATTACK100END = 49, MS_ATTACKDASH = 50, MS_ATTACKS3HI = 51, MS_ATTACKS3HIS = 52,
    MS_ATTACKS3S = 53, MS_ATTACKS3LWS = 54, MS_ATTACKS3LW = 55, MS_ATTACKHI3 = 56, MS_ATTACKLW3 = 57,
    MS_ATTACKS4HI = 58, MS_ATTACKS4HIS = 59, MS_ATTACKS4S = 60, MS_ATTACKS4LWS = 61, MS_ATTACKS4LW = 62,
    MS_ATTACKHI4 = 63, MS_ATTACKLW4 = 64, MS_ATTACKAIRN = 65, MS_ATTACKAIRF = 66, MS_ATTACKAIRB = 67,
    MS_ATTACKAIRHI = 68, MS_ATTACKAIRLW = 69, MS_LANDINGAIRN = 70, MS_LANDINGAIRF = 71, MS_LANDINGAIRB = 72,
    MS_LANDINGAIRHI = 73, MS_LANDINGAIRLW = 74,
    MS_DAMAGEHI1 = 75, MS_DAMAGEN1 = 78, MS_DAMAGELW1 = 81, MS_DAMAGEAIR1 = 84, MS_DAMAGEAIR3 = 86,
    MS_DAMAGEFLYHI = 87, MS_DAMAGEFLYN = 88, MS_DAMAGEFLYLW = 89, MS_DAMAGEFLYTOP = 90, MS_DAMAGEFLYROLL = 91,
    MS_DAMAGEICE = 0x145,
    // the match start's entrance (melee_entry.c)
    MS_ENTRY = 322, MS_ENTRYSTART = 323, MS_ENTRYEND = 324,
    MS_GUARDON = 178, MS_GUARD = 179, MS_GUARDOFF = 180, MS_GUARDSETOFF = 181, MS_GUARDREFLECT = 182,
    MS_DOWNBOUNDU = 183, MS_DOWNWAITU = 184, MS_DOWNDAMAGEU = 185, MS_DOWNSTANDU = 186, MS_DOWNATTACKU = 187,
    MS_DOWNFOWARDU = 188, MS_DOWNBACKU = 189, MS_DOWNSPOTU = 190, MS_DOWNBOUNDD = 191, MS_DOWNWAITD = 192,
    MS_DOWNDAMAGED = 193, MS_DOWNSTANDD = 194, MS_DOWNATTACKD = 195, MS_DOWNFOWARDD = 196, MS_DOWNBACKD = 197,
    MS_DOWNSPOTD = 198, MS_PASSIVE = 199, MS_PASSIVESTANDF = 200, MS_PASSIVESTANDB = 201,
    MS_SHIELDBREAKFLY = 205, MS_SHIELDBREAKFALL = 206, MS_SHIELDBREAKDOWNU = 207, MS_SHIELDBREAKDOWND = 208,
    MS_SHIELDBREAKSTANDU = 209, MS_SHIELDBREAKSTANDD = 210, MS_FURAFURA = 211,
    MS_CATCH = 212, MS_CATCHPULL = 213, MS_CATCHDASH = 214, MS_CATCHDASHPULL = 215, MS_CATCHWAIT = 216,
    MS_CATCHATTACK = 217, MS_CATCHCUT = 218, MS_THROWF = 219, MS_THROWB = 220, MS_THROWHI = 221, MS_THROWLW = 222,
    MS_CAPTUREPULLEDHI = 223, MS_CAPTUREWAITHI = 224, MS_CAPTUREDAMAGEHI = 225, MS_CAPTUREPULLEDLW = 226,
    MS_CAPTUREWAITLW = 227, MS_CAPTUREDAMAGELW = 228, MS_CAPTURECUT = 229, MS_CAPTUREJUMP = 230,
    MS_ESCAPEF = 233, MS_ESCAPEB = 234, MS_ESCAPEN = 235, MS_ESCAPEAIR = 236, MS_REBOUNDSTOP = 237, MS_REBOUND = 238,
    MS_THROWNF = 239, MS_THROWNB = 240, MS_THROWNHI = 241, MS_THROWNLW = 242,
    // the cargo hold's carried fighter and its throws (melee_catch.c)
    MS_SHOULDEREDWAIT = 266, MS_SHOULDEREDWALKSLOW = 267, MS_SHOULDEREDWALKMIDDLE = 268, MS_SHOULDEREDWALKFAST = 269,
    MS_SHOULDEREDTURN = 270, MS_THROWNFF = 271, MS_THROWNFB = 272, MS_THROWNFHI = 273, MS_THROWNFLW = 274,
    // the ledge's (melee_cliff.c)
    MS_CLIFFCATCH = 252, MS_CLIFFWAIT = 253, MS_CLIFFCLIMBSLOW = 254, MS_CLIFFCLIMBQUICK = 255,
    MS_CLIFFATTACKSLOW = 256, MS_CLIFFATTACKQUICK = 257, MS_CLIFFESCAPESLOW = 258, MS_CLIFFESCAPEQUICK = 259,
    MS_CLIFFJUMPSLOW1 = 260, MS_CLIFFJUMPSLOW2 = 261, MS_CLIFFJUMPQUICK1 = 262, MS_CLIFFJUMPQUICK2 = 263,
    // the taunt (melee_attack.c)
    MS_APPEALSR = 264, MS_APPEALSL = 265,
};

// Motion flags (Ft_MF_*) the movement states pass.
enum {
    MF_NONE = 0,
    MF_KEEP_FASTFALL = 1 << 0,
    MF_KEEP_GFX = 1 << 1,
    MF_KEEP_HIT_STATUS = 1 << 2,       // Ft_MF_KeepColAnimHitStatus: keep the body and hurtbox states
    MF_SKIP_HIT = 1 << 3,              // Ft_MF_SkipHit: keep the hitboxes
    MF_SKIP_MODEL = 1 << 4,
    MF_SKIP_ANIM_VEL = 1 << 5,         // Ft_MF_SkipAnimVel: keep ground speed on a mid-anim entry
    MF_SKIP_MAT_ANIM = 1 << 7,
    MF_SKIP_THROW_EXCEPTION = 1 << 8,  // Ft_MF_SkipThrowException: stay thrown (x1064 owner)
    MF_UPDATE_CMD = 1 << 14,           // Ft_MF_UpdateCmd: fast-forward the script's flow only
    MF_SKIP_NAMETAG = 1 << 15,
    MF_KEEP_PART_HIT_STATUS = 1 << 16, // Ft_MF_KeepColAnimPartHitStatus
    MF_SKIP_ITEM_VIS = 1 << 18,        // Ft_MF_SkipItemVis: the held item's visibility (x221E_b3) carries over
    MF_FREEZE_STATE = 1 << 21,         // Ft_MF_FreezeState
    MF_KEEP_IK = 1 << 24,              // Ft_MF_Unk24: the legs' IK flags (x221C_u16_y) carry over
    MF_SKIP_HITSTUN = 1 << 28,         // Ft_MF_SkipHitStun: stay in hitstun
    MF_SKIP_ANIM = 1 << 29,            // Ft_MF_SkipAnim: no animation or script
};

// Common-state definition: its submotion (animation/subaction id) and callbacks.
typedef struct MeleeStateDef {
    StateDef base;                     // update = anim_cb, interrupt = input_cb, physics, map = coll_cb
    s32 anim_id;                       // ftCo_SM_* (-1 none)
    s32 move_id;                       // FtMoveId (MotionState.move_id): the staleness identity
} MeleeStateDef;

// FtMoveId (ref: melee src/melee/ft/forward.h)
enum {
    MOVE_NONE, MOVE_DEFAULT, MOVE_ATTACK11, MOVE_ATTACK12, MOVE_ATTACK13, MOVE_ATTACK100, MOVE_ATTACKDASH,
    MOVE_ATTACKS3, MOVE_ATTACKHI3, MOVE_ATTACKLW3, MOVE_ATTACKS4, MOVE_ATTACKHI4, MOVE_ATTACKLW4, MOVE_ATTACKAIRN,
    MOVE_ATTACKAIRF, MOVE_ATTACKAIRB, MOVE_ATTACKAIRHI, MOVE_ATTACKAIRLW, MOVE_DOWNATTACKU = 50, MOVE_DOWNATTACKD,
    MOVE_CATCHATTACK, MOVE_THROWF, MOVE_THROWB, MOVE_THROWHI, MOVE_THROWLW,
};

// The Melee module's match-wide state (World.game_ext[SM_GAME_MELEE]).
typedef struct MeleeWorld {
    u16 attack_instance;               // plstale.c staleAttackInstance: the next move instance
    u8 phase;                          // MELEE_PHASE_*: where in the frame the fighters are
    u8 _pad;
    u32 item_serial;                   // it_804D6D10: the next item's Item.x1C
    u32 wind_seq;                      // the next wind's MeleeWind.seq (melee_dyn.h)
    u8 rebirth_busy[6];                // VsSceneState.fighters[i].x8: frames rebirth offset i stays taken
    u8 _pad_rb[2];
    u32 rebirth_tick;                  // the tick rebirth_busy was last counted down to (melee_rebirth.c)
    // the random item spawner (melee_itco.c; itspawn.c it_804A0E30)
    u16 item_timer;                    // x0: frames to the next spawn (the game's s32; its waits are a few thousand frames at most)
    u8 item_freq;                      // bits 0-2: the match's item frequency + 1 (StartMeleeRules.item_freq 0 .. 4; 0: no spawner),
                                       // bit 3: set up (it_8026D018)
    u8 item_mask_hi;                   // the item switch (StartMeleeRules.x20, bit k = ItemKind k): bits 32 .. 39
    u32 item_mask_lo;                  // ... bits 0 .. 31
} MeleeWorld;
_Static_assert(sizeof(MeleeWorld) <= sizeof(((World *)0)->game_ext[0]), "MeleeWorld too big");
static inline MeleeWorld *melee_world(World *w) { return (MeleeWorld *)w->game_ext[SM_GAME_MELEE]; }
const MeleeStateDef *melee_state_def(s32 msid);

// ref: fighter.c:Fighter_ChangeMotionState (the parts that affect the sim)
void melee_change_motion(World *w, Entity *e, s32 msid, u32 mflags, f32 anim_start, f32 anim_speed,
                         f32 anim_blend);
// The same with Fighter_ChangeMotionState's arg3: `src` supplies the subaction (a thrown fighter
// plays its thrower's Thrown animation and script).
void melee_change_motion_src(World *w, Entity *e, s32 msid, u32 mflags, f32 anim_start, f32 anim_speed,
                             f32 anim_blend, const Entity *src);
// ref: ftanim.c:ftAnim_8006EBA4 — one animation step and the script step.
void melee_anim_step(World *w, Entity *e);
// ref: ftanim.c:ftAnim_IsFramesRemaining
bool melee_anim_remaining(const Entity *e);
// ref: ftanim.c:ftAnim_SetAnimRate
void melee_set_anim_rate(Entity *e, f32 rate);
// ref: ftanim.c:ftAnim_8006F484 — the animation's end frame
f32 melee_anim_end(const Entity *e);
// Split matches (melee_split.c): the animation steps until its frame reaches target (or its end), and the
// animation set to reach it in exactly n steps.
s32 melee_split_anim_steps(const Entity *e, f32 target);
void melee_split_anim_left(Entity *e, f32 target, s32 n);
// ... the hitstun a twin takes over (melee_damage.c) and its squat (melee_states.c)
void melee_damage_split(World *w, Entity *e, bool tumble, s32 frames, Vec2 kb, Vec2 self);
f32 melee_damage_split_hitstun(const Entity *e);
void melee_kneebend_split(World *w, Entity *e, s32 n);
bool melee_landing_allowed(const Entity *e);
void melee_landing_split(World *w, Entity *e, s32 msid, bool allow);
// ref: ftwaitanim.c:ftCo_8008A6D8 — restart an animation (same state) with its default blend.
void melee_restart_anim(World *w, Entity *e, s32 anim_id);
// ref: ftanim.c:ftAnim_8006EDD0 — play `anim_id` on the animation skeleton from `frame`.
void melee_anim_target(World *w, Entity *e, s32 anim_id, f32 frame, f32 rate);
// Step the animation skeleton alone (HSD_JObjAnimAll on it) and blend the displayed skeleton
// toward it by wt (ref: ftCo_Fall.c:ftCo_800CC988 and ftCo_Fall_Anim_Inner).
void melee_blend_target(World *w, Entity *e, f32 wt, bool step);
// HSD_JObjAnimAll on the animation skeleton alone (its animation's channels at its frame).
void melee_target_apply(World *w, Entity *e);

// The state table's own entry points (melee_states.c).
void melee_states_spawn(World *w, Entity *e);
// ref: ftcommon.c:ftCommon_8007E0E4 — the push between grounded fighters that overlap.
void melee_nudge(World *w, Entity *e);
// Ground/air switches (ref: ftcommon.c): leave the ground (ftCommon_8007D5D4, ECB bottom locked
// for 10 frames), leave it with every jump used (8007D60C, 5 frames), land (8007D6A4).
void melee_to_air(Entity *e);
void melee_to_air_all_jumps(World *w, Entity *e);
void melee_land(World *w, Entity *e);
void melee_land_from_air(World *w, Entity *e);   // ref: ftCommon_8007D7FC
// Script op 19 (ref: ftaction.c:ftAction_80071998).
void melee_script_ground_air(World *w, Entity *e, s32 state);

// Spawn a fighter (a character of this match) at pos, airborne, in Fall (the no-entrance start).
Entity *melee_spawn_fighter(World *w, CharId chr, s32 port, Vec3 pos, s32 facing);

// --- players with two fighters (melee_players.c; ARCHITECTURE §2.9) ---------------------------------
u32 melee_bodies(s32 kind, SmBodySpec *out, u32 max);            // GameModule.bodies (ftMapping_list)
bool melee_follows(const Entity *e);                             // a partner: its input is its CPU pad
void melee_follow_spawn(World *w, Entity *p);                    // ftCo_800A101C (CpuKind_Nana)
void melee_follow_cpu(World *w, Entity *p);                      // Fighter_procCpu: the follow queue
void melee_follow_pad(const Entity *p, f32 *lx, f32 *ly, f32 *cx, f32 *cy, f32 *l, f32 *r, u32 *buttons);
// A partner's CPU AI (melee_cpu.c; ref: ftCo_0A01.c, ftcmdscript.c), in the order ftCo_800B3900 runs it
void melee_cpu_init(World *w, Entity *p, bool after_leader);      // ftCo_800A101C (CpuKind_Nana)
void melee_cpu_pre(World *w, Entity *e);                         // ftCo_800B33B0
void melee_cpu_level(Entity *e, f32 leader_percent);             // ftCo_800B101C: the level from Popo's percent
void melee_cpu_synced(World *w, Entity *e, const Entity *lead);  // ftCo_800B101C synced: ftCo_800A7AAC
void melee_cpu_desynced(World *w, Entity *e, const Entity *lead);   // ftCo_800B0760
bool melee_cpu_acting(const Entity *e);                          // ftCo_CpuShouldAct's test
void melee_cpu_on_desync(Entity *e);
void melee_cpu_on_resync(Entity *e);
void melee_cpu_run(World *w, Entity *e);                         // ftCo_800B2790, ftCo_800B3E04
void melee_cpu_tick_end(Entity *e);                              // x7C
bool melee_ms_follow_flag(const World *w, const Entity *e);      // MotionState.x9_b0 (Fighter.x2225_b3)
u32 melee_ms_x2070(const World *w, const Entity *e);            // MotionState.x4_flags (Fighter.x2070)
StaleQueue *melee_stale_queue(World *w, Entity *e);              // the player's stale-move table
f32 melee_spawn_x40(const World *w, const Entity *e);           // Fighter.x40 (melee_rebirth.c)
// Zelda <-> Sheik (ref: ftcommon.c:ftCommon_8007EFC8): src hands the player over to its dormant form,
// which takes what the game carries over and comes into play; src goes to sleep. Returns the new body
// (its caller puts it in its first state), NULL if the player has no other form.
Entity *melee_transform(World *w, Entity *src);
void melee_reset_body(World *w, Entity *e);                      // Fighter_UnkInitReset (melee_rebirth.c)

// Trace export: one fighter's record (GameModule.trace_fighter prints it without `hits`).
void melee_trace_fighter(const World *w, const Entity *e, FILE *o, bool hits);

// --- pieces the state files share (melee_states.c) ---------------------------------------------
void melee_wait_enter(World *w, Entity *e, f32 blend);     // ref: ft_08A1.c:ft_8008A348
// Turbo Mode (World.rules.turbo, melee_states.c): a move that has connected is left for the action the pad asks at the first frame out of hitlag; true when
// one started. melee_turbo_cancels: how many started since the process began (statistics only: the sim never reads it).
bool melee_turbo_cancel(World *w, Entity *e);
// Turbo-always (World.rules.turbo & 4, the timing-test mode): a move in progress is left at any frame for the action a NEW input asks, hit or no hit.
bool melee_turbo_cancel_always(World *w, Entity *e);
u32 melee_turbo_cancels(void);
// Acting out of lag (rule.act.*, the rhythm fight's mode): a lag status (hitstun, shield stun / release, landing lag, a dodge, a getup or tech, a
// clank's rebound) left on a NEW input from the frame its rule names, for any action Wait (ground) or Fall (air) allows. melee_act_window: would
// a new input this frame be taken (the rule is on for the status, its frame reached, out of hitlag)? Counts in melee_turbo_cancels.
bool melee_act_cancel(World *w, Entity *e);
bool melee_act_window(const World *w, const Entity *e);
void melee_fall_enter(World *w, Entity *e);                // ref: ftCo_Fall.c:ftCo_Fall_Enter
void melee_landing_enter(World *w, Entity *e);             // ref: ftCo_Landing.c:ftCo_Landing_Enter_Basic
void melee_squatwait_from_attack(World *w, Entity *e);     // ref: ftCo_SquatWait.c:ftCo_800D638C
void melee_wait_interrupt(World *w, Entity *e);            // ref: ftCo_Wait.c:ftCo_Wait_IASA
void melee_wait_interrupt_moves(World *w, Entity *e);      // jump, dash, squat, turn, walk (Attack11_IASA's end)
void melee_fall_interrupt(World *w, Entity *e);            // ref: ftCo_Fall.c:ftCo_Fall_IASA_Inner
void melee_phys_air(World *w, Entity *e);                  // ref: ft_081B.c:ft_80084DB0
void melee_phys_air_hitstun(World *w, Entity *e);          // ref: ft_084E.c:ft_80084EEC
void melee_phys_ground_friction(World *w, Entity *e);      // ref: ft_084E.c:ft_80084F3C
void melee_self_from_ground(World *w, Entity *e);          // ref: ftCommon_SetSelfMovementFromGroundedMovement
void melee_gr_deaccel(Entity *e, f32 friction);            // ref: ftCommon_CalcGroundAccel_Deaccel
bool melee_jump_input(World *w, Entity *e);                // ref: ftCo_Jump.c:ftCo_Jump_GetInput
bool melee_tap_jump(const World *w, const Entity *e);      // the player's tap jump option (SM_INF_TAP_JUMP, on by default)
bool melee_gate_jumpaerial(World *w, Entity *e);           // ref: ftCo_JumpAerial.c:ftCo_800CB870
bool melee_gate_jump(World *w, Entity *e);                 // ref: ftCo_Jump.c:ftCo_Jump_CheckInput
bool melee_gate_jump_oos(World *w, Entity *e);             // ref: ftCo_Jump.c:ftCo_800CB024 (the shield states'; with the C-stick)
bool melee_gate_dash(World *w, Entity *e);                 // ref: ftCo_Dash.c:ftCo_Dash_CheckInput
bool melee_gate_pass(World *w, Entity *e);                 // ref: ftCo_Pass.c:ftCo_8009A080
void melee_appeal_change(World *w, Entity *e, s32 msid_r, s32 msid_l);   // ref: ftCo_AppealS.c:ftCo_800DEAE8
void melee_appeal_interrupt(World *w, Entity *e);        // ref: ftCo_AppealS.c:ftCo_AppealS_IASA
bool melee_gate_appeal(World *w, Entity *e);               // ref: ftCo_AppealS.c:ftCo_800DE9D8 (the taunt, melee_attack.c)
bool melee_gate_roll(World *w, Entity *e);                 // ref: ftCo_Escape.c:ftCo_8009917C (melee_guard.c)
bool melee_gate_roll_held(World *w, Entity *e);            // ref: ftCo_Escape.c:ftCo_80099264 (the dash's held-shield roll)
bool melee_on_platform(const World *w, const Entity *e);   // ref: mpcoll.c:mpColl_IsOnPlatform

// --- UCF 0.84, the per-player controller fix (melee_ucf.c; research/ui/controls_plan.md 4.2.1) ---------------------------
bool melee_ucf_on(const World *w, const Entity *e);                // the player's option (SM_INF_UCF, on by default)
void melee_ucf_pad(const World *w, Entity *e);                     // Fighter_procInput: the pad buffer, 1.0 cardinals
bool melee_ucf_dashback(World *w, Entity *e, s32 *has_turned, s32 *just_turned);   // ftCo_Turn_IASA (UCF on: checked inside)
bool melee_ucf_wiggle(const World *w, const Entity *e);            // ftCo_DamageFall_IASA's timer test (the caller checks the option)
bool melee_ucf_sdi(const World *w, const Entity *e, bool shield);  // SDI / shield SDI's first frame (the caller checks the option)
bool melee_ucf_no_spotdodge(const World *w, const Entity *e);      // ftCo_80099894: the Axe / Sung shield drop
bool melee_ucf_sdrop_extended(const World *w, const Entity *e);    // ftCo_8009A080: the extended band
f32 melee_ucf_squatrv_threshold(const World *w, const Entity *e);  // ftCo_SquatRv_CheckInput's -y (x94 without UCF)
void melee_pass_floor(World *w, Entity *e);                // ref: mplib.c:mpUpdateFloorSkip
bool melee_platform_pass(World *w, Entity *e);             // ref: ftCo_Pass.c:ftCo_8009A134
void melee_coll_teeter(World *w, Entity *e);               // ref: ft_081B.c:ft_80084280
void melee_stop_velocities(Entity *e);                     // ref: ftcommon.c:ftCommon_8007E2FC
void melee_wait_anim(World *w, Entity *e);                 // ref: ftwaitanim.c:ftCo_8008A7A8 (Wait's idle animations)
// more helpers the special moves share (melee_states.c; the rest are in melee_specials.h)
bool melee_self_deaccel_quick_air(World *w, Entity *e);    // ref: ftCommon_CalcSelfAccel_DeaccelQuickAir
void melee_clamp_air_drift(World *w, Entity *e);           // ref: ftCommon_ClampAirDrift
void melee_idle_enter(World *w, Entity *e);                // ref: ftcommon.c:ftCommon_8007D92C
// The per-file state tables (NULL: not that file's).
const MeleeStateDef *melee_damage_state_def(s32 msid);
const MeleeStateDef *melee_attack_state_def(s32 msid);
// Link's and Young Link's AttackS42 (ref: ftattacks4combo.c)
void melee_attacks42_anim(World *w, Entity *e);
void melee_attacks42_interrupt(World *w, Entity *e);
void melee_attacks42_phys(World *w, Entity *e);
void melee_attacks42_coll(World *w, Entity *e);
void melee_attacks42_enter(World *w, Entity *e, s32 msid);
const MeleeStateDef *melee_guard_state_def(s32 msid);
const MeleeStateDef *melee_catch_state_def(s32 msid);
// melee_damage.c
void melee_downbound_enter(World *w, Entity *e);           // ref: ftCo_DownBound.c:ftCo_80097D40
bool melee_tech(World *w, Entity *e);                      // ref: ftCo_DownAttack.c:ftCo_8009872C (Passive)
bool melee_tech_roll(World *w, Entity *e);                 // ref: ftCo_PassiveStand.c:ftCo_80098928
void melee_grounded_kb_if_landed(World *w, Entity *e);     // ref: ftCommon_SetGroundedKnockbackIfLanded
bool melee_tech_input(World *w, Entity *e);                // ref: ftCo_DownAttack.c:ftCo_800986B0 (the tech's input)
// melee_wall.c (the walls and the ceiling in the air)
const MeleeStateDef *melee_wall_state_def(s32 msid);       // PassiveWall, PassiveWallJump, PassiveCeil
bool melee_walljump(World *w, Entity *e);                  // ref: ftwalljump.c:ftWallJump_8008169C (true: it jumped)
bool melee_passive_wall(World *w, Entity *e);              // ref: ftCo_PassiveWall.c:ftCo_800C1D38 (the wall tech)
bool melee_passive_ceil(World *w, Entity *e);              // ref: ftCo_PassiveCeil.c:ftCo_800C23A0 (the ceiling tech)
// melee_cliff.c (the ledge)
const MeleeStateDef *melee_cliff_state_def(s32 msid);
// ref: ftcliffcommon.c:ftCliffCommon_80081298 — after an air move that looked for ledges: catch
// the one it found unless the stick is held down or another fighter holds it. True if caught.
bool melee_cliff_catch(World *w, Entity *e);
bool melee_cliff_ledge_taken(World *w, Entity *e);        // ref: ft_80082E3C
void melee_cliff_catch_enter(World *w, Entity *e);        // ref: ftCliffCommon_80081370 (CliffCatch)
// melee_rebirth.c: the KO-to-revival flow (Sleep, Rebirth, RebirthWait)
const MeleeStateDef *melee_rebirth_state_def(s32 msid);
// The match start's entrance (melee_entry.c): Entry, EntryStart, EntryEnd, then Wait or Fall. begin: a fighter
// just spawned enters it (GameModule.entry). For presentation: the fighter isn't drawn yet (Entry), and its model's
// Y scale (EntryStart's growth; 1 otherwise).
void melee_entry_begin(World *w, Entity *e);
const MeleeStateDef *melee_entry_state_def(s32 msid);
bool melee_entry_hidden(const Entity *e);
f32 melee_entry_scale_y(const World *w, const Entity *e);
bool melee_entry_stand(const World *w, const Entity *e, Vec3 *pos, Vec3 *scale, f32 *rot_y);   // the trophy stand (melee_entry.c)
void melee_rebirth(World *w, Entity *e);                   // ref: ftcolanim.c:ftCo_800BFD9C (a Dead state's end)
void melee_rebirth_ko(World *w, Entity *e);                // GameModule.respawn: the stock rules counted a KO
bool melee_reviving(const World *w, const Entity *e);      // GameModule.reviving
bool melee_ko(const World *w, const Entity *e);            // GameModule.ko: the game's own KO off the top
// melee_catch.c
void melee_catch_hit_pair(World *w, Entity *e);            // ftCo_8008EC90's grab-pair branch
bool melee_gate_catch_dash_from_attack(World *w, Entity *e);   // ref: ftCo_Catch.c:ftCo_800D8AE0
// melee_attack.c
void melee_smash_charge_anim(World *w, Entity *e);         // ref: ft_0DF0.c:ftCo_800DEF38

// --- the match camera's data (presentation only: the sim never reads it; the pause camera's controls do, frontend pausecam.h) --
// Match setup keeps, in the match's arena (MELEE_WORD_CAMERA), the stage's grGroundParam and each
// loaded fighter kind's ftData.x3C, the camera box (ref: gr/ground.c:Ground_801C0800,
// ft/ftcamera.c:ftCamera_80076064). The render side's camera (engine/render/melee_camera.h)
// reads them through these.
typedef struct MeleeCameraParams {
    StageRect bounds, blast;           // Stage.camera, Stage.blast (absolute)
    Vec2 centre;                       // general point 0x94 (cam_x_offset, cam_y_offset)
    // Ground_801C38D0 / 801C38EC / 801C3960 / 801C3950 / 801C3970 from grGroundParam (its
    // x8 (s16), xC, x10, x14 (s32) are integers the setters take as floats)
    f32 fov;                           // x8: cam_vertical_tilt, the match fov (gmvs.c Camera_80030730)
    f32 zoom_min, zoom_max;            // xC cam_zoom_rate, x10 cam_max_depth
    f32 pan_deg;                       // x14 cam_pan_degrees
    f32 pitch_k, yaw_k;                // x18 -> cam_info.x24, x1C -> cam_info.x20
    f32 track_ratio, fixed_zoom, track_smooth;   // x20, x24, x28
    // x4C: the stage's camera is fixed (Ground_EnableMatchCamera -> Camera_SetModeToFixed: Poke Floats),
    // at x50..x58 with fov x5C, looking down x60 degrees and across x64 (Ground_801C392C)
    bool fixed;
    Vec3 fixed_eye;
    f32 fixed_fov, fixed_vert, fixed_horz;
    // the pause camera (Ground_801C3900: x30..x38 (s32) pausecam_zpos_min / init / max, x3C..x48 cam_angle_up / down / left /
    // right in degrees; Camera_SetUpPauseCamera). Read by the pause menu's synced camera controls too (frontend pausecam.h).
    f32 pause_min, pause_init, pause_max;
    f32 pause_up, pause_down, pause_left, pause_right;
} MeleeCameraParams;
// False if the match has no Melee stage or its assets predate the camera data.
bool melee_camera_params(const World *w, MeleeCameraParams *out);
// A fighter's camera box (ftData.x3C: y offset, front, back, up, down, forward); false if unknown.
bool melee_camera_box(const World *w, const Entity *e, f32 out[6]);
// ftCo_Rebirth_Cam's point: where the revival platform stops (mv.co.common.x4), while in Rebirth.
bool melee_rebirth_target(const Entity *e, Vec2 *out);

// Stage info the rules read (Stage_GetBlastZone*Offset, Stage_GetCamBounds*Offset).
typedef struct MeleeStageInfo { f32 blast_left, blast_right, blast_top, blast_bottom, cam_left, cam_right, cam_top, cam_bottom; } MeleeStageInfo;
static inline bool melee_stage_has_blast(const World *w)
{
    const Stage *s = world_stage(w);
    return s && s->blast.right > s->blast.left;
}
// How far the stage has moved its map points since the dat's (Corneria: the Great Fox's drift, which carries the blast zones, the camera's
// range and its centre: Ground_801C39C0 / 801C3BB4 read the points off the moving GObj 0 each frame); zero on every other stage.
Vec2 melee_ground_range_offset(const World *w);
static inline MeleeStageInfo melee_stage_info(const World *w)
{
    const Stage *s = world_stage(w);
    Vec2 o = melee_ground_range_offset(w);
    MeleeStageInfo i = { s->blast.left + o.x, s->blast.right + o.x, s->blast.top + o.y, s->blast.bottom + o.y,
                         s->camera.left + o.x, s->camera.right + o.x, s->camera.top + o.y, s->camera.bottom + o.y };
    return i;
}
