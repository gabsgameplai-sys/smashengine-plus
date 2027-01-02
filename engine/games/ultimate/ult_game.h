// ult_game.h — the Super Smash Bros. Ultimate game module: match preload, the movement statuses,
// kinetic energies, input, ground collision and trace export (ARCHITECTURE §1, §4).
//
// There is no Ultimate decomp. The game's behaviour is split between data and code:
//   - data (tier 3, from data.arc through the importer): fighter_param.prc / common.prc params,
//     motion_list.bin, the .nuanmb animations (root motion from the "Trans" bone), stage LVDs;
//   - code: the status scripts, compiled from Lua to C++ in lua2cpp_common.nro
//     (L2CFighterCommon::status_*, sub_*_uniq_process_*), and the modules in main (kinetic
//     energies, ControlModule, MotionModule, GroundModule). The rules here are read from that
//     code, cited as `// ref: common <symbol>` (lua2cpp_common.nro) or `// ref: main+0x...`
//     (13.0.2 main, build id CBD5A9B5...), and checked against the Switch probe's traces
//     (probes/switch, tests/ultimate).
//
// A tick, as the game orders a fighter's work (the probe's records; see ult_game.c):
//   act:     (before the first fighter: the jostle solve on every fighter's last state) controller
//            update; the status's exec (uniq process: walk/run rates, jump squat); the motion
//            advances and its game script runs; the jostle box is taken from the new pose
//   move:    kinetic energies update; the position moves by their sum (jostle included)
//   collide: ground correction; then the status's main runs its transition checks; a status
//            change sets the new status up (motion, kinetic type, energies) at once and the new
//            status's main runs in the same tick.
// Tick timing against the probe (claim ult.probe.stick-timing): record t shows the input of tick t
// and the state after the step that ran on tick t-1's input.
#pragma once
#include "sm_sim.h"

extern const GameModule kUltGame;
// The stage's own frame (ult_stage_dyn.c): moving collision from the stage sets' animation.
void ult_stage_step(World *w);

// --- match setup (ult_match.c) ---------------------------------------------------------------------
// Open the game's data: data.arc (may be NULL: the extraction cache only), the extraction cache
// and the label directory (cache/ultimate/labels).
int ult_open(const char *arc, const char *cache, const char *labels, char *err, size_t errlen);
// The opened data's identity for the import cache (sm_cache.h): data.arc's fingerprint, 0 without an
// archive (extraction cache only: nothing is keyed by it) or before ult_open.
u64 ult_source(void);
// The kept ultx (ult_fs_idle) stopped after idle_s seconds without a request. Any thread, cheap: the app calls it once a second.
void ult_idle(u32 idle_s);
// Where the extracted ACMD lives (`ultx acmd` output, which the game library runs on import, or
// tools/ultimate_acmd_extract.py's; default <cache root>/ultimate/acmd).
void ult_set_acmd_dir(const char *dir);
const char *ult_acmd_dir(void);
// Whether this copy has each named fighter's data (out[i]): its vl.prc and body motion list (in data.arc;
// fetched in one ultx run) and its extracted move scripts (<acmd dir>/<name>.acmd). Needs ult_open.
void ult_fighters_available(const char *const *names, u32 n, bool *out);
int ult_match_begin(MatchAssets *a, char *err, size_t errlen);
s32 ult_match_add_char(MatchAssets *a, const char *name);   // CharId, or -1
// A stage by the importer's id ("fd", "battlefield", ...) or folder ("end").
int ult_match_set_stage(MatchAssets *a, const char *name, char *err, size_t errlen);
void ult_match_end(MatchAssets *a);

// --- characters -------------------------------------------------------------------------------------
typedef struct UltParamKV { u64 hash; f32 value; } UltParamKV;   // sorted by hash

#define ULT_JOSTLE_TOP_HASH 0x31ed91fcaULL   // hash40 "top"
#define ULT_JOSTLE_ROOT (-2)         // jostle_node value: the model root, not a joint
#define ULT_MAX_JOSTLE 16   // jostle_map_coll_data nodes (Pac-Man lists 10: with the cap of 8 his box lost the last two, ult.jostle.box-nodes)

typedef struct UltMotionDef {
    u64 kind;                 // hash40 of the motion kind ("wait", "walk_slow", ...)
    ClipId clip;              // 0 = none
    f32 end;                  // MotionModule::end_frame: the animation's final frame index
    u16 flags;                // motion_list flags (ULT_MF_*: 2 loop, 4 move)
    u8 blend;
    u8 cancel_frame;          // motion_list extra: the frame the motion can be left (0 = none)
    u8 xlu_end;               // motion_list extra: the intangible frames' end (the cliff getups; 0 = none)
    u8 xlu_start;             // motion_list extra: the intangible frames' start (1-based; 0 = none)
    u8 no_stop_intp;          // motion_list extra: no creep in its fighter's own hit stop (Meta Knight's Drill Rush)
    u8 _pad_m;
    f32 trans_end[3];         // the Trans bone's translation at the end frame (x, y, z)
    u64 game_script;          // hash40 of its game script's name (motion_list)
    ScriptId game;            // that script (ACMD, from the game's lua2cpp module), 0 = none
    ScriptId expr;            // its expression script (the legs' IK switches, slope!), 0 = none
    ScriptId sound;           // its sound script (ult_sound.h: emits only), 0 = none
    ScriptId effect;          // its effect script (effect_*: EFFECT commands), 0 = none; run by the presentation only (ult_vfx.c), never by the sim
    u32 comp_scale[(SM_MAX_BONES + 31) / 32];   // the joints whose clip track compensates its parent's scale (a bit per skeleton index; ult.anim.compensate-scale)
} UltMotionDef;

// A hurtbox (vl.prc hit_data): a capsule between two offsets in a bone's space.
typedef struct UltHurtDef {
    s16 bone;                 // skeleton index, -1 = missing
    u8 part, height;          // collision_part_* (ULT_HPART_*), hit_height_* (0 low, 1 center, 2 high)
    u8 pbit;                  // the part's bit in an attack's part mask (ATTACK arg 31): 1 << COLLISION_PART_*: body 1, etc 2, legs 4, body_legs 8, head 16 (claim ult.hit.part-mask)
    u8 off;                   // status hit_status_off: the hurtbox is off until a script turns it on (claim ult.hit.hurtbox-default-off)
    Vec3 a, b;                // offset1, offset2
    f32 radius;
    u64 node;                 // hash40 of the bone's name
} UltHurtDef;
enum { ULT_HPART_BODY, ULT_HPART_LEGS, ULT_HPART_HEAD, ULT_HPART_OTHER };

// A leg's two-bone IK chain (ik.prc ikfootl / ikfootr; claims ult.anim.ik-prc, ult.anim.leg-ik).
#define ULT_IK_SUB 24
typedef struct UltLegIk {
    s16 joint[3];             // start (thigh), middle (knee), end (ankle) skeleton indices; [0] -1: none
    u8 limit;                 // enable_middle_limit
    u8 nsub[2];               // joints the start's / the middle's turn moves (the joint and its descendants)
    u8 _pad;
    f32 pole[3];              // pole_vector (world space, as the game uses it)
    f32 lim[2];               // max_cos_angle, min_cos_angle in radians (the operator's +0x50 / +0x54)
    f32 weight[2];            // start_weight, middle_weight
    s16 sub[2][ULT_IK_SUB];
} UltLegIk;

#define ULT_MAX_WAIT_ANIMS 8
typedef struct UltWaitAnim { u64 kind; s32 weight; } UltWaitAnim;   // param wait_anim_table entry

// (the roster's most: Mr. Game & Watch 10 sets, Pac-Man 22 options in one set, 134 nodes in all; was 4 / 6 / 128, which dropped the sets past them: claim ult.model.visibility-caps)
#define ULT_VIS_SETS 10
#define ULT_VIS_OPTS 24
#define ULT_VIS_NODES 256
#define ULT_MAX_ITEM_THROW 32   // (item.prc's item_throw_data has 28 rows)
typedef struct UltChar {
    CharData base;            // base.kind = fighter_param_table index (FIGHTER_KIND_*)
    u32 nfp, ncommon, npm;
    UltParamKV *fp;           // the fighter's fighter_param_table entry (numeric leaves)
    UltParamKV *common;       // common.prc's top level (numeric leaves)
    UltParamKV *pm;           // its fighter_param_motion_table entry ("param_motion": foot windows)
    u32 nbo;
    UltParamKV *bo;           // fighter/common/param/battle_object.prc (jostle solver constants)
    f32 bury_fx[2][3][4];     // effect.prc bury_effect_data / bury_effect2_data: per row frame_ratio, effect_interval, effect_scale, shake_scale (FighterUtil::get_bury_effect_data)
    // item.prc item_throw_data: per throw motion (item_light_throw_f .. _air_lw4, item_heavy_throw_*) the speed and the angle the held item leaves at (ItemModule::throw_item
    // through ITEM_FIGHTER_VAR_FLOAT_ITEM_THROW_SPEED / _ANGLE, the THROW_ITEM scripts' arguments); ult_article.c ult_item_throw_data. Claim ult.item.throw-data
    u8 nitem_throw;
    u64 item_throw_motion[ULT_MAX_ITEM_THROW];
    f32 item_throw_speed[ULT_MAX_ITEM_THROW], item_throw_angle[ULT_MAX_ITEM_THROW];
    u8 njostle;               // vl.prc jostle_map_coll_data: the jostle box's nodes
    u8 flat_z;                // Mr. Game & Watch: the model is flat, every joint's world z is 0.01 of the model's (claim ult.gamewatch.flat-z)
    s16 reflector_node;       // vl.prc param_reflector's node when it is a joint (skeleton index + 1; 0: "top" or none): Zelda's hip (claim ult.zelda.reflector-hip)
    s16 jostle_node[ULT_MAX_JOSTLE];   // skeleton index (-1 = missing)
    f32 jostle_off[ULT_MAX_JOSTLE][3];     // offset in the node's space
    u8 nmap;                  // vl.prc map_coll_data: the ground shape's (rhombus) nodes (wave 54f, claim ult.w54f.map-coll-nodes); the jostle list is a separate one
    u8 _pad3[3];
    s16 map_node[ULT_MAX_JOSTLE];
    f32 map_off[ULT_MAX_JOSTLE][3];
    u32 nwait, nsquat_wait;
    UltWaitAnim wait_anims[ULT_MAX_WAIT_ANIMS];        // fighter/<name>/param/#0x112a8760d5
    UltWaitAnim squat_wait_anims[ULT_MAX_WAIT_ANIMS];
    // the two virtual nodes (parent joint hash, offset in its frame) that widen the knock-back edge (param file #0x112a8760d5 virtual_node_data; claim ult.hit.knock-back)
    u32 nedge;
    u64 edge_par[2];
    Vec3 edge_off[2];
    // every virtual node of that list (node, parent joint, offset and turn in the parent's frame, degrees): the effects asked on a node the skeleton lacks (King Dedede's
    // virtualmouth) stand on it (ult_vfx.c; claim ult.vfx.virtual-node). Presentation reads it; the sim does not
#define ULT_MAX_VNODES 24
    u32 nvnode;
    u64 vnode_h[ULT_MAX_VNODES], vnode_par[ULT_MAX_VNODES];
    f32 vnode_off[ULT_MAX_VNODES][3], vnode_rot[ULT_MAX_VNODES][3];
    // the visibility sets (param file #0x112a8760d5 param_visibility_data_body: a set, "body", has options, "body_normal" / "body_sphere" / "body_hide_gun", each a list of
    // mesh visibility nodes; VisibilityModule::set_int64(set, option) picks one, the others' nodes hide; claim ult.model.visibility-sets). Render side reads the nodes.
    u8 nvis;
    u8 vis_nopt[ULT_VIS_SETS];
    u8 vis_reset[ULT_VIS_SETS];   // the option the set starts with ("reset")
    u64 vis_set[ULT_VIS_SETS];
    u64 vis_opt[ULT_VIS_SETS][ULT_VIS_OPTS];
    u16 vis_first[ULT_VIS_SETS][ULT_VIS_OPTS], vis_n[ULT_VIS_SETS][ULT_VIS_OPTS];
    u16 nvis_node;
    u64 vis_node[ULT_VIS_NODES];
    // param_visibility_data_body param_flip: the set drawn in a set's place when the fighter is drawn turned to face left (Ness's bat -> bat_flip: NormalBatM -> NormalBatFLIP);
    // 0xff none. Presentation only (models.c, claim ult.model.visibility-flip)
    u8 vis_flip[ULT_VIS_SETS];
    u32 nmotions;
    UltMotionDef *motions;    // motion_list.bin order
    s16 trans;                // skeleton index of "Trans" (root motion), -1 if none
    s16 neck;                 // the wide rule's neck joint (sm_wide.h; ult_skeleton_neck), -1 none
    u8 neck_named;            // 1: the joint named "Neck", 0: found from the skeleton's shape
    u8 _pad[1];
    u8 *wide_head;            // [njoints] 1 for the neck and the joints below it in the tree (the head: carried unstretched), NULL without a neck
    Skeleton skel;
    u64 *bone_hash;           // hash40 of each bone's lowercase name (hitbox and hurtbox nodes)
    u32 nhurt;
    UltHurtDef hurt[SM_HURTBOXES];
    // vl.prc virtual_node_data_hit: the "virtualhitN" nodes (a joint and an offset in its frame) that a weapon sticking to this fighter rides; hurtbox N's node is virtualhitN
    // (claim ult.rockman.crashbomb-offsets)
    u32 nvhit;
    s16 purin_hair[2], purin_body;   // Jigglypuff's hair1 / hair2 / Body joints (-1 elsewhere): the hair boxes' mirror, ult_hit.c, claim ult.purin.hair-mirror
    struct UltVHit { u64 node; s16 bone; Vec3 off; } vhit[SM_HURTBOXES];
    UltLegIk leg_ik[2];       // left (SLOPE_STATUS_L), right (SLOPE_STATUS_R)
    f32 cliff_hang[4];        // vl.prc cliff_hang_data[0]: p1_x, p1_y, p2_x, p2_y (the ledge catch box)
    f32 cliff_hang1[4];       // cliff_hang_data[1] (select_cliff_hangdata(1): Captain's Raptor Boost; [0] again where the list has one entry)
    f32 cliff_hang2n[6][4];   // cliff_hang_data[2] .. [7] (the air tethers' AIR_LASSO_HANG / _IMMIDIATE boxes, Simon's and Richter's whip aerials' AIR_LASSO_F .. _HI; [0] where the list is shorter)
    // the fighter's own params (vl.prc: param_special_n, param_blaster_bullet, param_reflector, ...),
    // numeric leaves of each top-level struct and of each top-level list's first entry, keyed
    // ult_vl_key(hash40(group), hash40(name)) (ult_vl)
    u32 nvl;
    UltParamKV *vl;
    f32 adjust_attack;        // vl.prc param_adjust attack_point as a multiplier of the fighter's attacks and weapons (1 for all but Dr. Mario; claim ult.adjust.points)
    f32 adjust_jump;          // param_adjust move_point's factor of the launch speed of a short hop and of an air jump (1 for all but Dr. Mario)
    // its articles' game scripts (the extracted ACMD's other agents, "fox_blaster_bullet"), by agent
    // and script name (ult_article_script)
    u32 nascripts;
    struct UltArticleScript *ascripts;
    // its weapons' effect scripts by motion (the weapon's motion list; ult_match.c load_art_effects, claim ult.vfx.weapon-scripts): presentation only
    u32 nafx;
    struct UltArtFx { u64 agent, kind; ScriptId script; } *afx;
    // its weapons' sound scripts: every sound script of a weapon agent by name (asnd), and the one each motion of the weapon's list names (asfx); the sim runs
    // them on the weapon's sound thread (ult_sound.c ult_sound_weapon, claim ult.audio.weapon-sound-scripts). Kept apart from ascripts, whose order some ports read
    u32 nasnd, nasfx;
    struct UltArtSnd { u64 agent, name; ScriptId script; } *asnd;
    struct UltArtFx *asfx;
    u64 own_agent;            // hash40 of the fighter's own agent: the scripts of ascripts under it are the ones no motion plays (call_script_single)
    // the common effect kinds EffectModule::req_common starts (fighter/common/param/effect.prc: id -> an effect script, the fighter's own of that name, else
    // the common agent's; claim ult.vfx.req-common): presentation only (ult_vfx.c)
    u32 ncfx;
    struct UltCommonFx { u64 id; ScriptId script; u8 status; } *cfx;
    // the screen kinds EffectModule::req_screen starts (effect.prc common_effect_screen_data: id -> a common effect script that fills the screen's models with a
    // colour, FILL_SCREEN_MODEL_COLOR, and may show a background effect; claim ult.vfx.screen-fill): presentation only (ult_vfx.c ult_vfx_screen)
    u32 nsfx;
    struct UltCommonFx *sfx;
    // fighter_param fire_hit_size (a hash: s or l): l picks the fire hits' _l common kinds (fire_hit_s_l ..; claim ult.vfx.elem-hit-common). Presentation only
    bool fire_hit_l;
    // fighter_param trail_special_lw_rebound_ground / _air (hash40s: rebound; capture_jump, damage_air_1 or _2): the second-layer motion of TRAIL_REBOUND, the slide back of a fighter
    // whose hit Sora's Counterattack took (get_param_int64; claim ult.trail.counter). param_table keeps numbers only
    u64 trail_rebound_motion[2];
    // effect.prc's colour lists by player colour (claim ult.vfx.effect-team-colour: flyroll_smoke_effect_color, flyroll_aura_effect_color, dead_effect_color ...,
    // nine { r, g, b } each): what FighterUtil::get_effect_team_color(kind, name) answers. Presentation only (the status code hands them to set_rgb)
    u32 nteamcol;
    struct UltTeamCol { u64 name; u32 n; f32 rgb[9][3]; } *teamcol;
    // its articles' animated nodes (a weapon's hitbox rides one: Pikachu's thunder jolt on its Sphere), sampled from the weapon's own model and
    // motion at load (claim ult.article.node-path)
    u32 nwpath;
    struct UltWPath *wpath;
    // the thrown motions another fighter's throw plays on this one: the animation is the THROWER's file (Mario's e01thrownf, 42 frames, where Fox's own has 44),
    // retargeted onto this skeleton (claim ult.grab.thrown-clip); ult_motion_def answers with these while the fighter is Thrown by that character
    u32 nalt;
    struct UltMotionAlt *alt;
    // the model constraint's offsets of each thrower's throws on this fighter (fighter_param_thrown.prc thrown_offset(thrower, this), claim ult.grab.thrown-table)
    u32 nthrow;
    struct UltThrownOff *throwoff;
    void *tev;                // lab mode's ATTACK event table (ult_tune.c): built on first use from the scripts above, freed with the char
} UltChar;

typedef struct UltThrownOff {
    CharId thrower;
    u16 _pad;
    f32 off[4][3];            // throw direction f, b, hi, lw: x, y, z in the thrower's throw joint's frame
    f32 demon_lw[3];          // Kazuya as the thrower: the Demon Slayer's hold offset (demon_special_lw_offset), claim ult.demon.dive-hold
    u8 has_demon_lw;
} UltThrownOff;

typedef struct UltMotionAlt {
    s32 idx;                  // the victim's motion index it replaces
    CharId thrower;           // the thrower's character
    u16 _pad;
    UltMotionDef def;
} UltMotionAlt;

typedef struct UltWPath {
    u64 part;                 // hash40 of the article's folder ("dengeki", "roller")
    u64 bone;                 // hash40 of the node's name
    u64 motion;               // hash40 of the motion kind it is sampled over (0: the part's first motion)
    u64 script;               // hash40 of that motion's game script (its list entry; the roller's motions are named by it)
    u32 flags;                // its list flags (0x2: the motion loops)
    u32 n;                    // samples: the node at motion frame k / ULT_WPATH_RES
    f32 (*p)[12];             // the node's place in the model's space (x, y, z: z runs along the weapon's heading), then its rotation's rows
    u64 anim;                 // hash40 of the motion's first animation file (two motions of one file play one clip: wave 32b, Arsene's wait)
} UltWPath;
#define ULT_WPATH_RES 10.0F
// The node's place at motion frame `frame` (linear between samples; held past the last), false if the char has no such path.
bool ult_wpath_at(const UltChar *c, const char *part, f32 frame, f32 out[3]);
bool ult_wpath_get(const UltChar *c, u64 part, u64 bone, u64 motion, f32 frame, f32 out[12]);
// The part's motion: its game script's name, its list flags, its length in frames (false if the char has no path over it).
bool ult_wpath_motion(const UltChar *c, u64 part, u64 motion, u64 *script, u32 *flags, f32 *length);
bool ult_wpath_anim(const UltChar *c, u64 part, u64 motion, u64 *anim);   // the part's motion's animation file (hash40)

typedef struct UltArticleScript {
    u64 agent;                // hash40 of the agent ("fox_blaster_bullet")
    u64 name;                 // hash40 of the script ("game_fly")
    ScriptId script;
    u32 category;             // ULT_CAT_* (ult_acmd.h): the articles' are game scripts; the fighter's own also effect and sound ones (call_script_single)
} UltArticleScript;

static inline u64 ult_vl_key(u64 group, u64 name) { return group * 0x100000001B3ull ^ name; }
// A vl.prc param (0 if absent): a struct's, or a list's first struct's.
f32 ult_vl(const World *w, const Entity *e, const char *group, const char *name);
// Kirby with a copy ability: the donor's character (its vl.prc answers what Kirby's lacks, the donor's articles are made), else NULL (w26e, ult.kirby.copy-params)
const UltChar *ult_kirby_donor(const World *w, const Entity *e);
bool ult_vl_has(const World *w, const Entity *e, const char *group, const char *name);   // the param exists in vl.prc
// A list's row `row` (row 0 is ult_vl's).
static inline u64 ult_vl_row(u64 group, u32 row) { return row ? group ^ ((u64)row * 0x9E3779B97F4A7C15ull) : group; }
f32 ult_vl_at(const World *w, const Entity *e, const char *group, u32 row, const char *name);
// An article agent's game script by name (0 if none).
ScriptId ult_article_script(const UltChar *c, const char *agent, const char *name);
ScriptId ult_article_script_h(const UltChar *c, const char *agent, u64 name);   // (by the name hash: a weapon motion's game script)
ScriptId ult_article_effect_script(const UltChar *c, u64 agent, u64 motion);   // a weapon's effect script for its motion kind (0 none; claim ult.vfx.weapon-scripts)
ScriptId ult_article_sound_script(const UltChar *c, u64 agent, u64 motion);    // its sound script (0 none; claim ult.audio.weapon-sound-scripts)
void ult_call_script_single(World *w, Entity *e, u64 hash);   // the fighter's own game script by hash40 (MotionAnimcmd::call_script_single)
bool ult_bury_smoke_due(f32 clatter, f32 *size, f32 *size2);   // a buried fighter's struggle smoke by its mash-out time left (ult_catch_special.c; claim ult.vfx.bury)
void ult_vis_set_whole(Entity *e, bool on);   // VisibilityModule::set_whole (UltExt.vis_off; claim ult.model.visibility-whole)
void ult_vis_set_int64(World *w, Entity *e, u64 set, u64 option);
// A census hook (ultimatesim --census, PB-U-MODELS; NULL otherwise): told every visibility pick a script makes, found = 0 no such set on the fighter, 1 the set
// but not that option, 2 both. It never changes anything.
extern void (*ult_vis_census_fn)(const World *w, const Entity *e, u64 set, u64 option, int found);
u64 ult_vis_option(const World *w, const Entity *e, u64 set);   // the option the set shows now, 0 no such set
void ult_vis_status_default(World *w, Entity *e, u64 set, u64 option, bool reset);   // set_status_default_int64 / reset_status_default_int64 (UltExt.vis_def; claim ult.model.visibility-status-default)
void ult_vis_keep(World *w, Entity *e, const u8 *sel, const u8 *def);   // a status change with FS_SUCCEEDS_KEEP_VISIBILITY: the picks before it back (claim ult.model.visibility-keep)
void ult_vis_apply_default(World *w, Entity *e, u64 set, bool all);   // set_default_int64 / set_default_all (and every status change): the sets go to their status default   // VisibilityModule::set_int64 (UltExt.vis_sel; claim ult.model.visibility-sets)
void ult_call_script_single_cat(World *w, Entity *e, s32 category, u64 hash);   // the same for ANIMCMD_EFFECT (1: kept for the presentation) and ANIMCMD_SOUND (2: emitted)
const struct Script *ult_own_effect_script(const World *w, const Entity *e, u64 hash);   // the fighter's own effect script by name (presentation), NULL none
const struct Script *ult_own_script_at(const World *w, const Entity *e, u32 index1);   // UltExt.fx_call's script (UltChar.ascripts index + 1), NULL none

static inline const UltChar *ult_char(const World *w, const Entity *e) { return (const UltChar *)entity_char(w, e); }
s32 ult_kind_from_name(const char *name);

// Params by name (hash40 of it): the fighter's fighter_param value, or common.prc's. 0 if absent.
f32 ult_fp(const World *w, const Entity *e, const char *name);
f32 ult_fp_raw(const World *w, const Entity *e, const char *name);   // the table's value (no Monado art / Speed Up scaling)
f32 ult_param_hash(const World *w, const Entity *e, u64 group, u64 name);   // a vl.prc / fighter_param value by group and name hash
f32 ult_cp(const World *w, const Entity *e, const char *name);
f32 ult_pm(const World *w, const Entity *e, const char *name);   // param_motion
f32 ult_bo(const World *w, const Entity *e, const char *name);   // battle_object.prc
f32 ult_bo_hash(const World *w, const Entity *e, u64 hash);      // battle_object.prc by hash (unlabelled keys)
f32 ult_cp_hash(const World *w, const Entity *e, u64 hash);      // common.prc by hash (unlabelled keys)
// Motion index for a motion kind (hash40), -1 if the fighter has none.
s32 ult_motion_index(const UltChar *c, u64 kind);
bool ult_luigi_grab_alias(const UltChar *c, u64 kind);   // a Luigi grab motion with the _l name (wave 53d)
u64 ult_h40(const char *s);   // hash40 (ult_hash.h), for sim code
// The shortest decimal that reads back as v (the probe's Rust float printing), into buf.
const char *ult_f32s(f32 v, char *buf, size_t n);
#define ULT_BONE_TOP (-2)     // a hitbox / catch node "top": the model's placement, not a bone
#define ULT_BONE_VGF (-3)     // Pit's / Dark Pit's Guardian Orbitars' nodes "virtualguardianf" / "virtualguardianb": not joints of the fighter's skeleton (ult_hit.c, claim ult.pitb.orbitar-nodes)
#define ULT_BONE_VGB (-4)
// A bone by name hash in the fighter's skeleton; -1 none.
s16 ult_bone_find(const UltChar *c, u64 hash);

// --- match-wide state (World.game_ext[SM_GAME_ULTIMATE]) ------------------------------------------------
// The 1v1 damage multiplier (claim ult.hit.1v1-damage), decided once as the match starts and kept
// for the rest of it: the fighters in play then, and the item setting. The engine has no items, so
// a match is items-off unless a caller says otherwise (ult_set_items_on, before the first step).
typedef struct UltWorld {
    u8 rules_set;             // the start-of-match decision has been made
    u8 items_on;              // the rules' item frequency is not "none"
    u8 players;               // fighters in play at the start
    u8 _pad;
    f32 damage_taken_mul;     // FighterManager one_on_one_ratio: x the damage a fighter's percent takes
    u32 items_spawned;        // weapons made so far (the next one's item id: the probe's spawn ordinal)
    u32 cosm_spawned;         // props made so far (PB-U-PROPS): the probe numbers its cosmetic items from 1000, apart from the weapons
    u32 needle_hits;          // Sheik's needle hits so far (the first one's needle hops, the rest vanish: claim ult.sheik.needle-hop)
    u32 rng_n[3];             // draws so far from the game's default / fighter / weapon random streams (ult_rng.c, claim ult.rng.streams)
} UltWorld;
_Static_assert(sizeof(UltWorld) <= sizeof(((World *)0)->game_ext[0]), "UltWorld too big");
static inline UltWorld *ult_world(World *w) { return (UltWorld *)w->game_ext[SM_GAME_ULTIMATE]; }
static inline const UltWorld *ult_cworld(const World *w) { return (const UltWorld *)w->game_ext[SM_GAME_ULTIMATE]; }
void ult_set_items_on(World *w, bool on);
// The next word of the game's random stream a sv_math hash names (ult_rng.c); false for a stream the sim does not model (stage, ai, enemy, item, sound, camera).
bool ult_game_rand(World *w, u64 key, u32 *out);
// The start-of-match rules (the first step's first fighter; later calls keep the decision).
void ult_match_rules_start(World *w);
// The damage multiplier the match started with (1 before the decision).
f32 ult_damage_taken_mul(const World *w);

// --- per-fighter runtime state (Entity.game_ext) -----------------------------------------------------
// Kinetic energy ids (FIGHTER_KINETIC_ENERGY_ID_*; claim ult.probe.work-ids).
enum {
    ULT_KE_MOTION, ULT_KE_GRAVITY, ULT_KE_CONTROL, ULT_KE_STOP, ULT_KE_DAMAGE, ULT_KE_ENV_WIND,
    ULT_KE_GROUND_MOVEMENT, ULT_KE_JOSTLE, ULT_KE_CONTROL_NO_STOP, ULT_KE_DAMAGE_NO_STOP, ULT_KE_STOP_NO_STOP,
    ULT_KE_COUNT
};

typedef struct UltEnergy {    // app::KineticEnergyNormal and its fighter subclasses
    f32 speed[2];
    f32 accel[2];
    f32 stable[2];            // speed_max: beyond it the speed brakes (< 0 = none)
    f32 brake[2];
    f32 limit[2];             // |speed| cap (< 0 = none)
    s32 reset;                // energy_reset_type
    f32 lr;                   // facing when reset
    f32 mul_x, add_x, mul_y, add_y;   // control: accel = add * sign(stick) + mul * stick
    f32 prev[2];              // motion: last frame's move speed
    u8 update_flag;           // motion: has run a frame since the reset
    u8 has_disp;              // this frame moved by disp (the damage speed-up's sub-steps), not speed
    u8 abs_first;             // motion: the first step after the reset is the Trans bone's whole offset, not its change (a fighter-own type: ult.kinetic.motion-first-step)
    u8 keep_accel;            // stop: bit 0 the status code set an acceleration, which the energy keeps (Buddy's Beakbomb slows by set_accel; the others leave it zero);
                              // gravity: bit 1 (ULT_EN_LIMIT_SET) the status code set the limit (set_limit_speed), which cuts a faster fall at once (ult_kinetic.c)
    f32 disp[2];              // what the frame moved (the speed the probe reads) when has_disp
} UltEnergy;
#define ULT_EN_LIMIT_SET 2   // UltEnergy.keep_accel bit 1

// The speed an energy shows this frame (and moved the fighter by).
static inline const f32 *ult_energy_shown(const UltEnergy *en) { return en->has_disp && en->has_disp != 3 ? en->disp : en->speed; }
// what the record shows: as shown, but an early victim's speed-up energies show their stored speed (has_disp 2)
static inline const f32 *ult_energy_rec(const UltEnergy *en) { return en->has_disp == 1 || en->has_disp == 3 ? en->disp : en->speed; }

// Command flags (FIGHTER_PAD_CMD_CAT1_FLAG_*) the movement statuses read (ControlModule::
// exec_command, main+0x6BAC10).
enum {
    ULT_CMD_TURN_DASH = 1 << 0,   // CAT1 0x80000
    ULT_CMD_DASH = 1 << 1,        // 0x20000
    ULT_CMD_TURN = 1 << 2,        // 0x40000
    ULT_CMD_JUMP_BUTTON = 1 << 3, // 0x200000
    ULT_CMD_JUMP = 1 << 4,        // 0x100000 (stick flick)
    ULT_CMD_ATTACK_N = 1 << 5,    // 0x1
    ULT_CMD_ATTACK_S4 = 1 << 6,   // 0x10
    ULT_CMD_CATCH = 1 << 7,       // 0x20000000
    ULT_CMD_ESCAPE = 1 << 8,      // 0x1000000
    // the rest of the attack commands (frontend play; ult_attack.c, claim ult.input.more-attacks)
    ULT_CMD_ATTACK_S3 = 1 << 9,
    ULT_CMD_ATTACK_HI3 = 1 << 10,
    ULT_CMD_ATTACK_LW3 = 1 << 11,
    ULT_CMD_ATTACK_HI4 = 1 << 12,
    ULT_CMD_ATTACK_LW4 = 1 << 13,
    ULT_CMD_ATTACK_AIR = 1 << 14,  // any attack press: in the air, the aerial the stick picks
    ULT_CMD_ESCAPE_F = 1 << 15,    // escape_fb_stick_x within escape_fb_flick_x, in a guard (the rolls)
    ULT_CMD_ESCAPE_B = 1 << 16,
    // the specials (FIGHTER_PAD_CMD_CAT1_FLAG_SPECIAL_N 0x1000, _S 0x2000, _HI 0x4000, _LW 0x8000)
    ULT_CMD_SPECIAL_N = 1 << 17,
    ULT_CMD_SPECIAL_S = 1 << 18,
    ULT_CMD_SPECIAL_HI = 1 << 19,
    ULT_CMD_SPECIAL_LW = 1 << 20,
    // CAT2's stick escapes (FIGHTER_PAD_CMD_CAT2_FLAG_STICK_ESCAPE 0x40000, _F 0x10000, _B 0x20000): the same stick tests as the rolls', made with the guard button NOT held
    // (exec_command main+0x6BC4xx; claim ult.input.stick-escape)
    ULT_CMD_SESC_F = 1 << 21,
    ULT_CMD_SESC_B = 1 << 22,
    // CAT1 AIR_ESCAPE (0x400000): the guard button's press, buffered like the attack presses (claim ult.input.air-escape-buffer)
    ULT_CMD_AIR_ESCAPE = 1 << 23,
    // CAT2 APPEAL_S_L 0x1, _S_R 0x2, _HI 0x4, _LW 0x8: the D-pad's press, buffered (claim ult.lua.appeal-cat2)
    ULT_CMD_APPEAL_S_L = 1 << 24,
    ULT_CMD_APPEAL_S_R = 1 << 25,
    ULT_CMD_APPEAL_HI = 1 << 26,
    ULT_CMD_APPEAL_LW = 1 << 27,
    ULT_NCMD = 28  // (the down flick's STICK_ESCAPE 0x40000 is not generated: Cloud's Limit Break charge, stick down, is not cancelled by it in sp_cloud_ground 626, so the lifted code has a precondition not read)
};

typedef struct UltPad {       // ControlModule, as the statuses read it
    f32 stick[2], prev[2];
    u32 button, button_prev;  // command bits (probe `buttons`)
    u32 trigger, release;
    u8 flick[2];              // frames since the stick crossed ±0.25 (x, y), 254 = not past it
    s8 flick_dir[2];
    u8 flick_nr[2];           // the same, not reset when the stick returns
    u8 flick_after[2];        // frames since the last crossing
    u32 cmd;                  // ULT_CMD_* set
    u32 hold;                 // bit i: command i's hold callback is live (extends while held)
    u8 smash_s_life;          // CAT3 FIGHTER_PAD_CMD_CAT3_FLAG_SPECIAL_S_SMASH_DASH (0x20000): frames left that the side special was pressed with a flick; not cleared by a status change
    u8 life[ULT_NCMD];        // frames each command stays visible
    u8 _pad0[2];
    f32 jump_flick;           // ctl+0x658: the stick jump's flick window
    u8 c_smash;               // this tick's stick and attack came from the C-stick (no stick jump on it)
    u8 trig_age[8];           // frames since each button's (id 0..7) last trigger, 0 on its trigger frame, 255 = long ago (ControlModule::get_trigger_count)
    u8 trig_gap[8];           // the frames between that trigger and the one before (get_trigger_count_prev)
    u8 trig_seen;             // bit b: button b has been triggered
    s8 stick_lr;              // the side the stick's x last crossed 0.25 on (PostureModule's lr_stick: a smash buffered from a flick turns that way after the stick is let go; claim ult.input.stick-lr)
    u8 _pad0b;
    u8 dir_hist[16];          // the command inputs (Ryu, Ken, Terry, Kazuya): the stick's direction code (ult_cmd.c dir_code) of the last 32 ticks, a nibble each, the low one of [0] the latest
    u8 cmd4[6];               // CAT4 command flags ULT_C4_* seen (bit set) and their frames left, ult_cmd.c: 0 SPECIAL_N, 1 N2, 2 S, 3 HI, 4 .. 5 spare
    u8 cmd4_life[6];
    u8 c_age;                 // ticks the C-stick has been out of its neutral zone (this one counted, 255 = long), 0 = in
    s8 c_tail;                // a vertical C-stick: its sign (y) times the ticks its 45 / 120 reading still shows after it went back (2, 1), or while out the sign alone
    u8 jump_mini;             // is_jump_mini_button's life: the two jump buttons pressed together (controller_update; claim ult.jump.mini-button)
    u8 item_s4;               // the last attack press was CAT3 ITEM_LIGHT_THROW_FB4's: the stick past 0.85 within the smash's window of the flick counter NOT reset by statuses (claim ult.item.throw-flick-no-reset)
} UltPad;

// The player's C-stick options (SmInputOpts; research/ui/controls_plan.md §4.5, ult_game.c controller_update). The smash hold's
// default is the game's (claim ult.input.cstick-hold): one constant to change.
#define ULT_CSTICK_HOLD_DEFAULT true
#define ULT_CSTICK_TILT_REACH 0.5F    // the stick a tilt-mode C-stick shows on its press: past every tilt's threshold, short of the
                                      // forward smash's 0.85 and the dash's (no fresh flick either way)
#define ULT_CSTICK_BUTTON_OUT 0x10    // UltExt.cstick_out: the C-stick was out in a button mode (bit 0 is the smash stick's)

#define ULT_GRABBOXES 4
typedef struct UltGrabBox {
    u8 active, capsule, situation, fresh;
    s16 bone;
    u8 _pad1[2];
    Vec3 offset, offset2, pos, pos_prev;
    f32 size;
} UltGrabBox;

// The damage log (DamageModule +0x80; the probe's damage events): what the last hit applied.
typedef struct UltDamageLog {
    f32 reaction;             // knockback
    f32 speed[2];             // speed_vec: the launch
    f32 angle;                // launch angle (rad)
    f32 lr;                   // the victim's facing toward the attacker
    f32 reaction_frame;       // knockback · damage_frame_mul (hitstun, as a float)
    f32 damage;               // dealt
    s32 level, height, hitstop;
    u8 fixed, pull, hold;     // fixed: a set / weight-based knockback hit (wkb != 0): no damage speed-up; pull: an angle 368 hit (the victim is carried to a target: no gravity); hold: its speed is kept (no brake)
    s8 lrp;                   // an ATTACK_LR_CHECK_POS hit: the facing the victim takes as its stop ends (0: none)
    s8 attacker, hitbox, hurtbox, air;
    u8 source;
    u8 xg_foreign;            // another game's hit (sm_xhit.h): its SDI multiplier is sdi_mul, not the attacker's hitbox's
    u8 autolink;              // an angle 366 / 367 pull launch (ult.hit.pull): the tumble's head start does not apply
    u8 pull_arm;              // ... and the damage energy's speed runs toward pull_tgt (the attacker's speed, clamped) over damage_pull_speed_intp_frame updates, from the second one on
    s8 pull_n;                // updates of the run left
    u8 vecdir;                // an angle 363 / 365 hit (the launch along the attacker's speed, ult.hit.vec-dir): no tumble speed-up (ult.hit.vecdir-no-speed-up)
    s8 vec_n;                 // an angle 368 hit (set_vec_target_pos): the frames of the carry (Byleth's Sword of the Creator catches the victim when they are spent, ult_ft_master.c)
    u8 kb_set;                // a set-weight hit with a set knockback (wkb != 0): no balloon speed-up (ult.hit.set-weight-fkb); fixed alone (set-weight, wkb 0) keeps it
    f32 sdi_mul;
    f32 pull_tgt[2];
} UltDamageLog;

// The interpreted status code's per-entity state (ult_lua.h, ult_lua.c): POD in the entity so rollback sees it.
#define ULT_LUA_KV 24       // table entries / agent members a status changed from the set-up's template (the changes the pod keeps)

typedef struct UltLuaVal {  // an L2CValue: type (L2C_*), raw
    u32 type, _pad;
    u64 raw;
} UltLuaVal;

typedef struct UltLuaKV {   // one change to the agent object since its construction (mem: a table member's index, 0xFE a scalar member)
    u64 key;                // the entry's key (an int or a hash), or the member's offset
    UltLuaVal v;
    u8 mem, ktype, _pad[6];
} UltLuaKV;

// The per-entity state the interpreter's natives keep for a fighter run through it (POD, in UltExt). The agent object the module's
// constructor builds (an object graph of some tens of KB: the global table, the status tables, constants from params) is the same
// for every fighter of a kind and is kept once as a template; what a status changes in it persists here.
typedef struct UltLuaPod {
    u8 on;                  // initialised
    u8 nkv;
    u8 cliff_kind;          // the last pre's init_settings GroundCliffCheckKind + 1 (0: none asked; ult_lua_pre_cliff_kind)
    u8 _pad[1];
    u32 keep_flags, keep_ints, keep_floats;   // the last init_settings' keep masks
    UltLuaKV kv[ULT_LUA_KV];
} UltLuaPod;

// WorkModule's banks (ult_work.c): dense, indexed by the work id's low bits, sized for the cast's largest fighter (the static scan of
// lua_const: FIGHTER_<KIND>_INSTANCE_WORK_ID_INT_TERM 0x10a, _FLOAT_TERM 0x6f, _FLAG_TERM 0x115; status ids 0x14 / 0x25 / 0x29).
// The first 16 status ints / floats and 32 status flags, and the first 256 instance flags, are the engine's own arrays (si, sf, sflag,
// iflag) so the hand ports and the interpreter share them.
#define ULT_WK_INT 272          // instance ints (0x10000000 | n)
#define ULT_WK_FLT 112          // instance floats (0x00000000 | n)
#define ULT_WK_SINT 32         // status ints (0x11000000 | n)
#define ULT_WK_SFLT 40          // status floats (0x01000000 | n)
// (the last two status floats are the engine's own: the second motion layer, MotionModule::add_motion_2nd / set_weight_rate; no status work id reaches them -- the stock ids end at 0x25)
#define ULT_SF_M2_FRAME 38
#define ULT_SF_M2_WEIGHT 39
#define ULT_WK_IFLAG 288        // instance flags (0x20000000 | n), bits
#define ULT_WK_SFLAG 64         // status flags (0x21000000 | n), bits
#define ULT_TERM_WORDS 6        // transition terms (0x1E000000 | n), 192 bits: the common ones go to 0xA6, the fighters' on from 0xA7

typedef struct UltExt {
    // status
    s32 status, prev_status;
    u32 status_frame;
    s32 next_status;          // requested during the frame, -1 none
    f32 mot_mul;                 // the motion energy's speed multiplier (sv_kinetic_energy::set_speed_mul on it; 0 = none; cleared with the status)
    f32 mot_muly;                // ... its y factor when set_speed_mul_2nd gave one (mot_muly_on): Mythra's finish moves up at 1.2 x the animation's, sideways at 1.0 (sp_eflame_art 803)
    u8 mot_muly_on;
    // armour: DamageModule's no-reaction mode of the status (a game script's damage!(MA_MSC_DAMAGE_DAMAGE_NO_REACTION, mode, value), the status code's
    // set_no_reaction_mode_status), cleared with the status; HitModule::set_defense_mul_status likewise (claim ult.armor.modes)
    u8 nr_mode;                  // DAMAGE_NO_REACTION_MODE_*: 0 none, 1 always (super armour), 2 reaction value, 3 / 4 damage power (heavy armour)
    f32 nr_value;                // its threshold: the knockback (2) or the hit's damage (3, 4) the armour still holds against
    f32 def_mul;                 // HitModule::set_defense_mul_status: the share of a hit's damage the fighter takes (0 = none)
    f32 react_mul2;              // DamageModule::set_reaction_mul_2nd: the knockback the fighter takes x this (0 = none; cleared with the status: the Ice status's 0.25)
    u8 fx_call_serial;          // counts the effect scripts MotionAnimcmd::call_script_single(ANIMCMD_EFFECT) asked for (the presentation runs the script when it changes)
    u16 fx_call;                 // the last one: its UltChar.ascripts index + 1; read by the presentation only (ult_vfx.c)
    u8 vis_sel[ULT_VIS_SETS];    // each visibility set's option picked by VisibilityModule::set_int64 (UltChar.vis_opt index + 1; 0: the set's reset option); read by the presentation
    u8 vis_def[ULT_VIS_SETS];    // each set's status default (VisibilityModule::set_status_default_int64: UltChar.vis_opt index + 1; 0: the reset option): the option the set returns to at the next status change (claim ult.model.visibility-status-default)
    u64 partner_motion;          // the motion kind (hash40) the other Ice Climber asked this one to play (ult_nana.c: the partner commands)
    f32 mot_extra[2];            // a speed a game script added to the motion energy (KineticModule::add_speed), on top of the Trans step; cleared with the status (claim ult.kinetic.motion-add-speed)
    u16 kin_pending_tick;        // the tick (low 15 bits) a game script asked for it; 0xFFFF = the next tick applies the second part
    u16 kin_pending;             // a fighter-own kinetic type a game script asked for, applied on the next step (ult_change_kinetic_script)
    u16 own_keep;                // the fighter-own kinetic type just set left the energies it turned off with their speed (ult_kinetic.c own_kinetic)
    u8 prev_kinetic;             // the kinetic type before the last change_kinetic
    u8 jostle_script_off;        // JostleModule::set_status(false) from a game script: no jostle until the status ends
    u8 reduct_pending;           // a hit_reduct (Falcon Kick) hit not yet applied to the motion energy: applied in the next step, a stopped one too (ult_hit_reduct)
    u8 own_f0;                   // a status flag as the last tick left it (own_update: scripts run after the energies step)
    u8 kin_hold;                 // skip the next kinetics step (a fighter-own type set by a game script: ult_kinetics_update)
    u8 next_interrupt;           // next_status came from StatusModule::set_status_kind_interrupt: the status it replaces is not a previous one
    // motion (MotionModule)
    s32 motion;               // index into UltChar.motions, -1 none
    f32 frame, rate, prev_frame;
    u8 motion_changed;        // set this tick: the first advance is skipped
    u8 motion_ended, motion_looped;
    s8 lr_prev;               // the facing at the start of the tick (the displayed pose's)
    s8 st_lr;                 // the facing at the start of the tick the status began (claim ult.anim.escape-f-lr)
    u8 atk_ref_ax[3];         // AttackModule::set_attack_reference_joint_id's three ATTACK_DIRECTION_* axes + 1 (0 = NONE; the status change clears them); joint: atk_ref_bone. Read by the hit effects' frame (ult_hitdir.c, claim ult.vfx.hit-dir)
    Vec3 trans;              // Trans at `frame`
    Vec3 trans_delta;         // this tick's Trans movement (root motion)
    // MotionModule's partial motion (MOTION_PART_SET_KIND_UPPER_BODY, add_motion_partial): a second motion over
    // the upper body (the bones it animates from the waist up), its own frame and rate (ult_partial_*)
    s32 part_motion;          // motion index, -1 none (motion_kind_partial "invalid")
    f32 part_frame, part_rate;
    u8 part_ended;            // is_end_partial
    u8 part_script;           // set_part_animcmd_fix: the game and sound scripts follow the partial's frame
    u8 part_changed;          // set this tick: its first advance is skipped
    u8 part_slot;             // Min Min (tantan): 1 + the part id (MPS_UPPER_BODY_L / _R) the partial was added on, 0 for the others (one slot: claim ult.tantan.arm-partial)
    u8 vis_off;               // VisibilityModule::set_whole(false): the whole model hidden until set_whole(true) (claim ult.model.visibility-whole); read by the presentation
    u8 mouth_held;            // caught by Yoshi's grab: in his mouth, not drawn while held and thrown (ult_body_unseen; claim ult.yoshi.grab-hidden); read by the presentation
    u16 vis_late;             // bit k: visibility set k was picked (VisibilityModule::set_int64) after every set that shares a node with it, so its state of the shared nodes stands (Corrin's dragon / weapon sets, claim ult.kamui.dragon-reset-over); read by the presentation
    u64 motion2;             // MotionModule::add_motion_2nd's motion kind (the walk's blend with the run: motion_kind_2nd), 0 none; cleared by a motion change
    f32 rot[3];               // PostureModule::rot (degrees about the model's x, y, z; Steve's glide), 0 none
    f32 m2_rate;              // the second layer's rate as a share of the main's (add_motion_2nd's rate / the main's at the call: TRAIL_REBOUND's rebound 0.56); < 0 the main's step (the fall's lean)
    // work variables (WorkModule): status-scoped floats/ints/flags, instance values
    f32 sf[ULT_WK_SFLT];      // status floats 0x01000000 | n (the hand ports use the first 16)
    s32 si[ULT_WK_SINT];      // status ints 0x11000000 | n
    u32 sflag;                // status flags 0x21000000 | n -> bit n (n < 32)
    u32 sflag_hi;             // ... n in 32..63
    u32 term_single[ULT_TERM_WORDS];   // terms enabled one by one (enable_transition_term): a group's unable leaves them on
    u32 term_forbid[ULT_TERM_WORDS];   // terms a status forbade (enable_transition_term_forbid): enabling them does nothing
    u32 term_off[ULT_TERM_WORDS];   // terms the status turned off itself (unable_transition_term): a cancel doesn't open them
    u32 term_masked[ULT_TERM_WORDS];   // forbidden terms that are on underneath (on when forbidden, or enabled since): lifting the forbid shows them again
    u32 term[ULT_TERM_WORDS]; // transition terms a script enabled this status (0x1E000000 | n -> bit n; ult_term_*)
    u32 iflag[ULT_WK_IFLAG / 32];   // instance flags 0x20000000 | n -> bit n
    s32 wi[ULT_WK_INT];       // instance ints not held in a field of the engine's (ult_work.c)
    f32 wf[ULT_WK_FLT];       // instance floats likewise
    u32 wk_set[(ULT_WK_INT + ULT_WK_FLT + ULT_WK_IFLAG + 31) / 32];   // which of the banked instance vars were ever written (ult_wk_written: the unset-read report)
    s32 jump_count, jump_count_max;
    s32 speed_y_stable_frame; // FIGHTER_INSTANCE_WORK_ID_INT_SPEED_Y_STABLE_FRAME
    s32 turn_frames;          // TurnModule: frames of a landing turn left
    s32 stick_jump_life;      // FIGHTER_INSTANCE_WORK_ID_INT_STICK_JUMP_COMMAND_LIFE
    f32 ink_on_me;            // the ink Inkling's bullets have left on this fighter: each hit raises the damage of the next by ink / 360 (claim ult.inkling.ink-damage)
    s32 ink_hold;             // frames the ink holds before it fades (claim ult.inkling.ink-fade, ult_meters.c)
    f32 standing;             // the fighter information's standing (+0x370, claim ult.info.standing): moves 0.04 / 60 a frame toward the stock rule's target (ult_meters.c)
    u16 ink_box[SM_HITBOXES]; // the ink each of this fighter's own hitboxes leaves on the fighter it hits, in tenths (AttackModule::set_ink_value: ult_hit.c ult_hit_ink_value)
    f32 jostle_rate;          // FIGHTER_INSTANCE_WORK_ID_FLOAT_JOSTLE_SPEED_ATTENUATION_RATE
    f32 landing_frame;        // FIGHTER_INSTANCE_WORK_ID_FLOAT_LANDING_FRAME: the next Landing's lag (an air dodge's), 0 none
    f32 landing_slide;        // the speed an air dodge's slide carries into its landing (0 none)
    // JostleModule (boma+0x118): the box after the motion's last advance (offsets from pos.x), and
    // what this tick's solve (JostleManager::process_effect) left
    f32 jbox[2];
    f32 jtop;                 // the same nodes' highest point above the position (the body's height: ult.jostle.height)
    f32 jylo;                 // the box's lowest point above the position (the Trans bone's height in the displayed pose, 0 on the ground; ult.jostle.box-model-space)
    f32 jfix[4];              // FighterAreaModuleImpl::enable_fix_jostle_area(front, back) / _xy(front, back, up, down): the box about the rhombus centre, in place of the params' margins, until the status changes (ult.jostle.fix-box)
    f32 j_push;               // J+0x20: the push away from the other (its sign; the speed never limits)
    f32 j_ovl;                // J+0x30 (x J+0x34 = 1)
    f32 j_brake;              // J+0x50: the pusher's brake-back
    f32 j_tw;                 // J+0x58: target weight (attenuation)
    f32 j_pushed;             // J+0x5c: pushed speed
    f32 j_e40, j_e60;         // the jostle energy's memories (+0x40 own part, +0x60 pushed part)
    f32 j_z;                  // the depth the pair separates to (J+0x2c): ±0.5 in contact, else 0
    f32 j_zm;                 // the jostle module's own depth, kept stepping while a catching fighter's energy is off (claim ult.jostle.cliff-box)
    u8 j_zv;                  // j_zm is live (the energy takes its z from it once)
    f32 j_lim;                // J+0x20 as a limit: the push speed the jostle energy may not exceed (a ground / air pair; 0 = unbounded)
    // controller
    UltPad pad;
    u8 input_enabled;         // match flow: control from GO (the harness feeds it)
    u8 kinetic_type;
    u8 cstick_out;            // the C-stick was out of its neutral zone last tick (frontend play); ULT_CSTICK_BUTTON_OUT: out in a button mode
    u8 air_kind;              // the aerial last started (0 n, 1 f, 2 b, 3 hi, 4 lw): its landing lag
    // kinetics
    UltEnergy en[ULT_KE_COUNT];
    u32 en_on;                // bit i: energy i enabled (KineticModule::is_enable_energy)
    // gravity energy (FighterKineticEnergyGravity): coefficient, the jump's initial phase
    f32 grav_coef;            // +0x48
    f32 grav_done;            // +0x54: height covered in the initial phase
    s32 grav_frames;          // +0x58: initial-phase frames left
    u8 grav_initial;          // +0x5c
    u8 no_jostle;             // status flag 0x21000004 (kinetic RESET: no wind, no jostle)
    u16 xg_catch_vst;         // a special catch holding another game's fighter: the victim status its box named (0: none; ult_special_catch_foreign);
                              // SWALLOWED_THROWN_STAR while the fighter it spat rides the star (xg_star*)
    // stick shown in the trace (the probe reads ControlModule at the start of the next tick)
    f32 trace_stick[2];
    u32 trace_buttons;
    // motion interpolation (MotionModule): frames of the blend from the captured pose (Entity.pose.bone)
    f32 blend_left, blend_total;
    // --- hits (ult_hit.h) ---
    u8 in_play;               // left the entrance: boxes exist
    u8 cpu;                   // a CPU port (the probe's players 2+): its pad reports no 0x8000 and plain bits
    u8 captured;              // held by a grab (no hurtbox contacts)
    s8 catch_target, captured_by;
    u8 turn_wait;             // ticks until the cape's hit turns this fighter round (0 = none)
    s16 capture_timer;        // frames until the held fighter breaks free (capture_cut_frame + percent * capture_cut_frame_damage), 0 = not counting
    s16 atk_ref_bone;         // the attack reference joint's bone index (atk_ref_ax), -2 "top" (the object's frame), -1 not in the skeleton
    u64 hb_attr[SM_HITBOXES]; // each hitbox's collision attr (hash40)
    UltGrabBox grab[ULT_GRABBOXES];
    u32 attack_instance;      // counts attacks started (staleness identity of a use)
    u32 status_serial;        // counts status changes (a use of a special: its hits don't stale each other)
    // StopModule: the damage stop (victim, +0x10), the hit stop (attacker, +0x48) and the frames the
    // last hit stop started with (the attacker's motion creeps on at 1/(4(n+1)) a frame meanwhile)
    s32 stop_damage, stop_hit, stop_hit_total;
    u8 stop_quiet, atk_sleep, en_susp, land_lag;   // the damage stop shows no hitlag (the cape's: sp_mario_side); AttackModule::sleep (the hitboxes stay but neither hit nor show: ult.yoshi.roll-sleep); en_susp: bit i = energy i suspended (KineticModule::suspend_energy: kept and summed, not stepped; ult.kinetic.suspend)
    f32 stop_frame0;          // the motion frame the hit stop began at
    f32 reaction_frame;       // FIGHTER_INSTANCE_WORK_ID_FLOAT_DAMAGE_REACTION_FRAME (the hitstun field)
    f32 speed_up_mag;         // DAMAGE_SPEED_UP_MAG (balloon knockback): this frame's, 0 when off
    f32 speed_up_max;         // DAMAGE_SPEED_UP_MAX_MAG
    f32 reaction_last;        // DAMAGE_REACTION_FRAME_LAST: the reaction frames the hit set
    f32 reaction_frames;      // the frames the reaction lasts with the speed-up (the damage motions' rates)
    u8 speed_up;              // FLAG_DAMAGE_SPEED_UP
    u8 di_pending;            // the first frame after the damage stop: DI (correctDamageVector) now
    u8 prev_inflicted;        // the status before this one had made contact when it changed (inflicted, before the change cleared it): the jab count goes up only after a hit
    u8 cancel_forced;         // CancelModule::enable_cancel was called in this status (cleared by the next status change)
    u8 a100_hits;             // the rapid jab's hits in this status (ATTACK_100): past attack_100_rebound_count each one pushes the attacker back (claim ult.attack.rapid-rebound)
    u8 in_hitstun;            // the hitstun (reaction_frame) was above 0 when this frame began (DamageAir's gravity, claim ult.hit.damage-air-gravity)
    u8 mini_jump;           // the jump in progress was a short hop (cleared on the ground and by an aerial jump): its aerials take mini_jump_attack_mul (claim ult.attack.power-mul)
#define ULT_CK_AIR 6           // correct_air for GROUND_CORRECT_KIND_AIR (5) + 1
#define ULT_POW_ADD_STATUS 7   // pow_add[7] is not an attack id's: AttackModule::set_power_add_status's value (every hit of the status)
    f32 pow_add[8];           // AttackModule::add_power(id, p): added to the damage of the boxes of that id the status makes (claim ult.attack.add-power)
    u32 pow_add_serial;       // the status_serial the adds belong to (a new status drops them)
    f32 kadd[2];              // KineticModule::add_speed from a game script: applied to the control (x) and gravity (y) energies after this tick's step (claim ult.acmd.add-speed)
    f32 power_mul, dmg_mul;   // the status's attack power (the smash charge: damage and knockback) and its damage-only multiplier (the short-hop aerial); 0 = none = 1
    u8 dmg_hand, dmg_hand_next;   // a damage status the hand port runs (an electric hit: the stop plays damage_elec, ult_elec_stop_*): set for the next status change, then for the status
    u8 damage_air_motion;     // the damage status still shows its ground motion (DamageAir/Fly in the stop)
    u8 sit_none;              // SITUATION_KIND_NONE (Dead, Standby): out of the stage
    s16 chg_from;             // the status an interrupt replaced (-1: none): from_special reads it
    u8 from_special;          // this status was entered from another fighter-own (special) status
    f32 rate_pend, rate_due;  // a script rate op waiting for the motion frame rate_due (rate_pend_on): applied as rate_mul = rate_pend (ult_game.c, claim ult.acmd.rate-late)
    u8 rate_pend_on;
    u8 adj_on, adj_wait_on;   // FT_START_ADJUST_MOTION_FRAME_REVISED (ult.acmd.adjust-frame): the realigning step is next (rate_pend is the rate after it), or the op waits for the motion frame rate_due
    s32 xlu_carry;            // 1 + the motion index of the Pocket (482) of Villager / Isabelle entered inside its clip xlu window: that window is not applied (claim ult.murabito.pocket-whole)
    u8 whole_lua;             // the status code called HitModule::set_whole (cleared by the status change): the motion list's xlu window stays out of it (claim ult.hit.whole-lua)
    u8 xg_egg;                // in another game's Yoshi's egg (YOSHI_EGG with no egg article of ours: ult_xg_egg, ult_yoshi_egg_param)
    u8 brave_hist[8], brave_nhist;   // Hero: the commands cast so far (the last 8), the key of the recorded menu lists (ult_brave.c kKnownMenus: the menu is the game's draw, which depends on the whole history)

    u32 air_set_tick;         // the World tick StatusModule::set_situation_kind(AIR) last ran for this fighter (a GroundModule::correct(AIR) in the same tick keeps the air: ult_lua.c n_g_correct)
    u32 init_air_tick;        // the World tick (+1) StatusModule::init_settings put the fighter in the air from the floor (ult_lua.c)
    u32 air_floor_tick;       // the World tick (+1) StatusModule::set_situation_kind(AIR) put a fighter standing on the floor in the air (ult_lua.c; StatusModule::set_keep_situation_air in the same tick makes it a flash: claim ult.brave.zoom-start)
    u32 flash_land;           // the World tick at which a fighter that a game script put in the air from the floor lands again if nothing lifted it (ult_game.c SA_SET, ult_env.c)
    u8 correct_air;           // the status's ground correction (GROUND_CORRECT_KIND_*) + 1, 0 = none asked (init_settings / GroundModule::correct of the interpreted code): AIR lets a fighter that rises off the floor go up (Pac-Man's down special; claim ult.ground.correct-air); GROUND_CLIFF_STOP (2, 9, 10) stops it at a floor's end (Sora's side special; claim ult.ground.correct-kind-lua)
    u8 creep_resumed;         // this frame's motion step ends a hit stop's creep
    u8 pose_frozen;           // Dead / Standby: the model keeps the pose it had (Entity.pose.bone)
    u8 blend_ease;            // the blend's weight eases in and out (a damage stop's interpolation)
    u8 prev_sit;              // PREV_SITUATION_KIND: the situation this frame started in (Situation)
    u8 air_start;             // the status began (its init_settings ran) with the fighter off the floor (padding before stop_age: ult.kinetic.air-hi-pass-mul)
    s32 stop_age;             // frames since the hit stop began (its hitboxes follow the pose for 10)
    s32 sdi_cool, sdi_count;  // SDI (hit stop delay): frames until the next may count, how many did
    f32 di_stick[2];          // VECOR_CORRECT_STICK_X/Y: the stick through the damage stop (DI)
    // the throw's hit (ATTACK_ABS FIGHTER_ATTACK_ABSOLUTE_KIND_THROW)
    f32 throw_damage, throw_kbg, throw_fkb, throw_bkb;
    s32 throw_angle;
    f32 throw_damage2;        // ATTACK_ABS THROW_MEWTWO's damage (Confusion's repeated hit; the rest of its record is the THROW kind's: claim ult.mewtwo.confusion-hits)
    u8 throw_set, throw_pending;
    // an Inhale's star carrying another game's fighter (ult_special_star_shot): start x, y and speed, the ticks flown, its life, which way, the brake and the sine / cosine of its angle
    f32 xg_star[6];
    s16 xg_star_n, xg_star_life;
    u8 stopped_by_hit;        // this tick's stop is its own attack's (stop_hit), not a hit it took
    u8 jfix_on;               // jfix below is in force (1 enable_fix_jostle_area, 2 _xy)
    u8 jfix_son;              // jfix_on as the tick began: the box built at the tick's end reads the margins a script set in the tick before (claim ult.jostle.fix-box)
    f32 jfix_s[4];            // jfix as the tick began
    Vec3 throw_joint;         // the throw joint at the end of the last frame (what a held fighter follows)
    f32 rebound_speed;        // a clank's rebound slide (ReboundStop's stop energy)
    u32 clank_clear;          // hitboxes a clank stopped: gone from the next frame
    s32 di_ev;                // this frame's di event (its launch is the damage energy after the energies ran), -1 none
    f32 fall_rate0;           // DamageFall: the motion rate it came with (PREV_MOT_RATE)
    s32 fall_counter;         // MOT_RATE_COUNTER
    UltDamageLog dlog;
    u8 launch_pending;        // the launch applies on the first frame after the damage stop (DI then)
    u8 inflicted;             // this status's attacks made a contact (AttackModule::is_infliction_status)
    u8 combo_connect;         // the next Attack continues the jab combo (CONNECT_COMBO, kept across it)
    u8 stop_resume;           // the frame after a hit stop: the motion steps from where the stop began
    u8 stopped;               // stopped this tick (hitstop)
    s32 combo_count;          // ComboModule::count
    u32 si_hi[ULT_WK_SINT];   // WorkModule int64: the high word of each status int (the bank holds the low word; a 32-bit store sign-extends; ult_work.c)
    u32 wi_hi[ULT_WK_INT];    // ... of each banked instance int
    s32 combo_kind, combo_n;  // the interpreted code's ComboModule: the kind set last (FIGHTER_COMBO_KIND_*, -1 none) and the times in a row (ult_lua_nat.c)
    s32 jostle_ignore;        // HIT_STOP_IGNORE_JOSTLE_FRAME: frames after a hit stop without jostle
    s32 shield_recover_delay; // DISABLE_SHIELD_RECOVERY_FRAME
    s32 shield_stun;          // the last shield hit's stun frames
    s32 ea_time;              // the air dodge's slide: frames (calc_escape_air_slide_param) and the brake a frame it slows by
    f32 ea_brake;
    s32 shield_just;          // a guard-off run from lua: frames of the just-shield window left (the C++ shield's; ult_guard_engine)
    f32 shield_prev;          // GuardDamage: the health before the hit (PREV_SHIELD) and for how long
    s32 shield_prev_frames;   // the shield still shows it (PREV_SHIELD_SCALE_FRAME)
    u8 reaction_early, reaction_skip;   // a trade's early reaction count (claim ult.hit.trade-reaction)
    u8 elec_stop;             // an electric hit's stop (ult_damage.c): the damage_elec motion plays, the fighter holds
    u8 appeal;                // the taunt the D-pad asked for (1 up, 2 side, 3 down; ult_status.c), 0 none
    u8 fly_se_played;         // the tumble's blowaway sound has played since the fighter entered the damage statuses (ult_sound_blowaway)
    f32 dmg_brake_mul;        // the damage energy's ground brake: ground_brake times this (shield pushes)
    u8 rec_new[SM_HITBOXES];  // victims (bit per entity < 8) each hitbox recorded this frame (the probe
                              // lists a contact from the next record)
    // SlopeModule (the legs' IK; ult_ik.c, claim ult.anim.slope): the status bits (SLOPE_STATUS_*), the
    // last slope! command's (taken at the frame's update), each leg's blend frames left and in all
    u8 slope, slope_next, slope_next_frames, turn_late;   // turn_late: a REVERSE_LR of this tick turns the fighter after its new hitbox is placed (ult_hit_place)
    s8 slope_left[2], slope_total[2];
    // --- ledges (ult_cliff.c) ---
    s16 cliff_line;           // the ledge's floor line (GroundModule's cliff), -1 none
    s8 cliff_lr;              // the facing that hangs from it (hang_cliff_dir)
    u8 cliff_count;           // FIGHTER_INSTANCE_WORK_ID_INT_CLIFF_COUNT: catches since the ground
    u8 cliff_held;            // GroundModule's cliff state (entry_cliff .. leave_cliff): the ledge is held (is_status_cliff)
    u8 cliff_adj;             // adjust_joint_pos_change_motion is waiting for the next change_motion (adj_hip)
    // (FLAG_CLIFF_XLU, FLAG_CATCH_CLIFF are instance flags: ULT_IF_CLIFF_XLU, ULT_IF_CATCH_CLIFF)
    f32 adj_hip[2];           // the joint adjust_joint_pos_change_motion kept in place: its world x, y
    // (a thrown fighter keeps its hip's world x, y less the constraint's offset in adj_hip: the release holds it in place, ult.grab.thrown-release)
    u8 cliff_flags;           // FIGHTER_STATUS_CLIFF_FLAG_* (ULT_CF_*)
    u8 cliff_move_frames;     // CLIFF_CATCH_MOVE_WORK_INT_FRAME
    s32 no_catch;             // INT_CLIFF_NO_CATCH_FRAME
    s32 air_frame;            // INT_FRAME_IN_AIR
    s32 rest_time;            // CLIFF_WORK_INT_CATCH_REST_TIME (the hang timer)
    f32 hit_normal;           // CLIFF_WORK_FLOAT_HIT_NORMAL_FRAME: a getup's intangibility ends there
    f32 rh_top;               // the rhombus's top (world y) as the catch saw it
    u8 robbed;                // another fighter caught the ledge held (FLAG_TO_ROB)
    u8 rb_move_end, _pad10[1];
    u8 part_rm_change;        // Min Min: set_remove_change_motion_partial asked while her arm's partial still plays; the next main motion change drops it (claim ult.tantan.arm-remove-change)
    // --- revival (ult_cliff.c) ---
    s32 rb_elapsed, rb_frame; // REBIRTH_WORK_INT_MOVE_ELAPSED_FRAME, _INT_FRAME
    f32 rb_start[2], rb_target[2];
    f32 rate_mul;             // FT_MOTION_RATE's frame-speed multiplier (0 = 1): MotionModule's rate stays
    // after the motion's script made a weapon, FT_MOTION_RATE and the status flags it sets take effect a tick after the script reaches them (claim ult.acmd.deferred)
    u8 dq_n, dq_old, in_mu, gen_seen;
    s32 gen_tick;             // the tick the motion's script made its weapon
    u8 dq_kind[8];            // 0 rate, 1 on_flag, 2 off_flag
    u32 dq_v[8];
    f32 dq_f[8];
    f32 elec_reaction;        // an electric hit's reaction frames, counted from the end of its stop
    // --- the cross-game boundary (sm_xhit.h; ult_hit.c): what other games' victims decided for this
    // frame's contacts, taken by resolve_attacker with its own ---
    s32 xg_hitlag;            // the largest attacker hitlag they gave (H), 0 none
    s32 xg_move;              // the move of the first such contact (the staleness queue)
    u8 xg_contact;            // the first such contact: 0 none, SM_XC_HIT or SM_XC_SHIELD
    u8 mash_age, ko_cut, ko_atk;   // ko_cut / ko_atk: the critical hit's cut-in (ult_damage.c, claim ult.hit.critical-cutin): ticks to its end and the attacker's entity index + 1; mash_age: ticks the held fighter's mashing still speeds its motion (Donkey Kong's cargo; ult_catch_special.c)
    f32 xg_push_x;            // its push off that shield, a signed x speed (0 none)
    s32 xg_clank_stop;        // this side's stop from a clank (the pair's event, logged by the second side)
    // --- a companion body (ult_tico.c: Rosalina's Luma) ---
    s32 co_mode;              // ULT_CO_* (ult_tico.c)
    s32 co_timer;             // frames in the mode; out of play: frames until it comes back
    s32 co_src;               // the leader's motion it mirrors (-1 none)
    s32 co_deaths;            // its KOs (the revival wait's index)
    f32 co_vel[2];            // its own velocity
    f32 co_shot[3];           // Luma Shot: speed, deceleration, frames
    // --- Steve (ult_ft_pickel.c, ult_pickel_obj.c) ---
    s16 pk_material[7];       // FIGHTER_PICKEL_INSTANCE_WORK_ID_INT_MATERIAL_NUM_* (0x100000BD + kind)
    u8 pk_inited;             // the match's starting materials and tools given
    u8 pk_ov;                 // the mining / building overlay on the movement statuses (PK_OV_*)
    u8 pk_n3_jump;            // the aerial jump is the block family's (N3_JUMP_AERIAL: taken from N3_FALL's own checks or while building), not the common JUMP_AERIAL
    u8 pk_table[5];           // the mining tables' progress (0x100000D9..DD): grade_1, wood, stone, iron, common
    u8 pk_dig_table, pk_dig_tool;   // the current dig's table (PT_*) and tool (CRAFT_WEAPON_KIND)
    s8 pk_held;               // INT_HAVE_CRAFT_WEAPON_KIND (0x100000CF): the tool in hand, -1 none
    s16 pk_forbid;            // INT_FORBID_GENERATE_PICKELOBJECT_COUNT (0x100000DE)
    s16 pk_no_jump;           // INT_FORBID_JUMP_AERIAL_COUNT (0x100000DF)
    s8 pk_tool_mat[4];        // each tool's material (the specializer's buffer +0x70 + 12k; FighterPickelMaterialKind)
    f32 pk_tool_dur[4];       // ... its durability (+0x74 + 12k)
    f32 pk_attack_dur;        // FLOAT_ATTACK_DURABILITY (0x50): the wear this attack's first contact takes
    s16 pk_dig_count, pk_dig_len;   // STATUS_SPECIAL_N1_INT_MINING_COUNT / _END_FRAME
    f32 pk_dig_x, pk_dig_y;   // FLOAT_MINING_POS_X / _Y
    s16 pk_air_count;         // INT_MINING_COUNT_TO_GENERATE_PICKELOBJECT: the special held in the air
    s16 pk_build_count;       // INT_CONTINUAL_SPECIAL_N3_COUNT
    s16 pk_disable_craft;     // INT_DISABLE_CRAFT_FRAME (0x100000D4)
    s16 pk_recreate;          // INT_TABLE_RECREATE_FRAME
    s16 pk_replace;           // INT_SPECIAL_N2_TABLE_REPLASE_FRAME (0x100000CB): the table's own re-make after it is gone
    s16 pk_high_frame;        // INT_LANDING_HIGH_PLACE_FRAME (0x100000D5): frames falling at air_speed_y_stable or faster
    u8 pk_jump_backup;        // INT_JUMP_COUNT_BACKUP (0x100000D8): the jumps used when the down air made its anvil, given back by a jump off it
    s8 pk_table_piece;        // the crafting table's piece slot (sm_piece.h), -1 none
    s8 pk_tnt_piece;          // the TNT's piece slot, -1 none
    u8 pk_s_jumps;            // INT_SPECIAL_S_JUMP_COUNT_ON_AIR
    u8 pk_hi_used;            // up special used: no other until a landing (FLAG_DISABLE_SPECIAL_HI_CONTINUOUS)
    u32 pk_table_serial, pk_tnt_serial;   // their Piece.serial (a slot reused by another piece isn't theirs)
    s32 pk_frames;            // frames in play (param_private table_entry_frame)
    EntityHandle pk_cart;     // the minecart (WEAPON_KIND_PICKEL_TROLLEY)
    EntityHandle pk_forge;    // the anvil (WEAPON_KIND_PICKEL_FORGE) this fighter rides
    s16 pk_dair_forbid;       // INT_ATTACK_AIR_LW_FORBID_FRAME
    s8 pk_craft_st[4];        // the craft session (STATUS_SPECIAL_N2_INT_CRAFT_STATUS_<TOOL>, PK_CRAFT_*)
    s8 pk_craft_mat[4];       // ... its material per tool
    u8 pk_hi_jumps;           // STATUS_SPECIAL_HI_INT_JUMP_COUNT: the jumps the glide gives back
    u8 pk_atk;                // the attack overlay's swing (PK_ATK_*: IW_FLAG_ATTACK_HI3 / _ATTACK_AIR_HI)
    u8 pk_back;               // the overlay's walk goes backwards (the N1 / ATTACK / LW WALK_BACK statuses)
    u8 pk_follow;             // the overlay's swing follows through (the special let go: follow_through_frame)
    s16 pk_head_angle;        // Steve's head bowed while he mines, in 1/256 degree (ult_pickel_head_update; in the padding before pk_glide_v)
    f32 pk_glide_v[2];        // the elytra's speed (along the facing, up) from HI_WAIT into GLIDING (the stop energy's)
    f32 pk_turn_time;         // STATUS_SPECIAL_HI_FLOAT_TURN_TIME: the glide's turn (0..1), < 0 none
    s16 pk_turn_frame;        // STATUS_SPECIAL_HI_INT_TURN_FRAME: frames a turn may still start in
    u8 pk_lock;               // the swing holds the movement statuses to its own walk / jump (before its cancel frame, or held)
    u8 cust_no;               // WorkModule::set_customize_no(category, no): 2 bits per special (0 n, 1 s, 2 hi, 3 lw), the vl.prc row param_special_<x> reads (claim ult.lua.customize-no)
    f32 pk_melt_lr;           // STATUS_ATTACK_FLOAT_ATTACK_LW4_MELT_LR: the down smash's next lava (1 forward, -1 back)
    f32 pk_line;              // STATUS_CATCH_PULL_WORK_FLOAT_LINE_LENGTH: the fishing line out to the held fighter, < 0 unset
    f32 pk_line_dir[2];       // ... and its direction from the throw joint
    // --- a held item (ItemModule slot 0; ult_article.c ult_item_*): Link's bomb. holds_item gates the handle (a zero handle is a valid slot).
    EntityHandle held_item;
    u8 holds_item, keep_atk, nana_ok, nana_z_shown;   // nana_ok: the follow gate's history (ult_nana.c ult_nana_cpu)
    // --- held in a minecart (any Ultimate fighter; FIGHTER_STATUS_KIND_CATCHED_PICKEL_TROLLEY) ---
    EntityHandle catched_by;  // the cart
    f32 catch_clatter;        // ControlModule clatter time left
    // --- Nana's follow (ult_nana.c nana_follow): Popo's x + nana_pos_x_offset x facing of the last nana_delay ticks (a ring), and its write index (claim ult.nana.follow-lerp)
    f32 nana_hist[6], nana_hist_y[6];   // (the ring's y: the follow eases her y toward the entry nana_delay - 1 ticks old, not Popo's current y: sp_popo_art 893, claim ult.nana.far-ai)
    u8 nana_hist_i, nana_hist_on;
    s8 nana_lead_lr, nana_chase;   // Popo's facing as the last call saw it; the Belay's depth chase is running
    u8 nana_ok_btn;                // the pad gate's history for the buttons (nana_ok is the stick's)
    u16 capture_last;              // the world tick of the last hold count (ult_damage.c capture_tick: once a tick, hit stop included)
    u8 nana_air_throw;             // the Belay's throw was made in the air (the depth chase begins a record earlier: ult_nana.c)
    u8 nana_ai;                    // the far AI wrote her pad this tick (ult_nana.c nana_far_ai; claim ult.nana.far-ai): its jumps are full hops
    u8 nana_jostle_n;                // ticks left of the partner follow's jostle modification (ult_nana.c; claim ult.nana.modify-jostle)
    u8 nana_slow_n;                  // the leader's hit stop slows her motion (ult_nana.c; claim ult.nana.hitlag-slow): ticks left at nana_slow_r, then one at nana_slow_last
    f32 nana_slow_r, nana_slow_last;
    UltLuaPod lua;           // the lua2cpp interpreter's state (ULT_LUA; ult_lua.c)
    // (last, so the earlier fields keep their places in a snapshot)
    // --- Joker's curse on this fighter (ult_curse.c; AttackModule::set_poison_param of the box that cursed him): the frames it has left, its interval and damage, and
    //     curse_fx: the tick's damage was the curse's (the victim's SYS_HIT_CURSE puff, ult_vfx.c), cleared the next tick
    s16 curse_left;
    u8 curse_int, curse_fx;
    f32 curse_dmg;
} UltExt;

_Static_assert(sizeof(UltExt) <= sizeof(((Entity *)0)->game_ext), "UltExt too big for Entity.game_ext");
static inline UltExt *ult_ext(Entity *e) { return (UltExt *)e->game_ext; }
static inline const UltExt *ult_cext(const Entity *e) { return (const UltExt *)e->game_ext; }

// sim_warn_once keys
#define ULT_WARN_STATUS (9u << 24)     // | status
#define ULT_WARN_KINETIC (10u << 24)   // | kinetic type

// Statuses (FIGHTER_STATUS_KIND_*, skyline-smash lua_const; the probe's state ids).
enum {
    UST_WAIT = 0x0, UST_WALK = 0x1, UST_WALK_BRAKE = 0x2, UST_DASH = 0x3, UST_RUN = 0x4, UST_RUN_BRAKE = 0x5,
    UST_TURN = 0x6, UST_TURN_DASH = 0x7, UST_TURN_RUN = 0x8, UST_TURN_RUN_BRAKE = 0x9, UST_JUMP_SQUAT = 0xA,
    UST_JUMP = 0xB, UST_JUMP_AERIAL = 0xC, UST_FLY = 0xD, UST_FALL = 0xE, UST_FALL_AERIAL = 0xF,
    UST_FALL_SPECIAL = 0x10, UST_SQUAT = 0x11, UST_SQUAT_WAIT = 0x12, UST_SQUAT_F = 0x13, UST_SQUAT_B = 0x14,
    UST_SQUAT_RV = 0x15, UST_LANDING = 0x16, UST_LANDING_LIGHT = 0x17, UST_PASS = 0x74, UST_OTTOTTO = 0x7E,
    UST_OTTOTTO_WAIT = 0x7F, UST_DEMO = 0x107, UST_ENTRY = 0x1D9,
    // the hit aspect's (ult_attack.c, ult_damage.c)
    UST_GUARD_ON = 0x1B, UST_GUARD = 0x1C, UST_GUARD_OFF = 0x1D, UST_GUARD_DAMAGE = 0x1E, UST_ESCAPE = 0x1F,
    UST_REBOUND_STOP = 0x24, UST_REBOUND = 0x25, UST_ATTACK = 0x27, UST_ATTACK_S4_START = 0x2D, UST_ATTACK_S4_HOLD = 0x2E,
    UST_ATTACK_S4 = 0x2F, UST_CATCH = 0x37, UST_CATCH_PULL = 0x38, UST_CATCH_DASH_PULL = 0x3A, UST_CATCH_WAIT = 0x3C, UST_THROW = 0x40,
    UST_CAPTURE_PULLED = 0x41, UST_CAPTURE_WAIT = 0x42, UST_CAPTURE_DAMAGE = 0x43, UST_CAPTURE_CUT = 0x44, UST_CATCH_CUT = 0x3E, UST_THROWN = 0x46, UST_DAMAGE = 0x47, UST_DAMAGE_AIR = 0x48,
    UST_DAMAGE_FLY = 0x49, UST_DAMAGE_FLY_ROLL = 0x4A, UST_DAMAGE_FLY_METEOR = 0x4B, UST_DAMAGE_FLY_REFLECT_D = 0x4E, UST_DAMAGE_FALL = 0x4F, UST_DAMAGE_SLEEP_START = 0x1A3, UST_DAMAGE_SLEEP = 0x1A4, UST_DAMAGE_SLEEP_END = 0x1A6, UST_SLEEP_START = 0x1A7, UST_SLEEP = 0x1A8, UST_SLEEP_END = 0x1AA, UST_DEAD = 0xB5, UST_STANDBY = 0x1D6,
    // ledges and the revival (ult_cliff.c)
    UST_CLIFF_CATCH_MOVE = 0x75, UST_CLIFF_CATCH = 0x76, UST_CLIFF_WAIT = 0x77, UST_CLIFF_ATTACK = 0x78,
    UST_CLIFF_CLIMB = 0x79, UST_CLIFF_ESCAPE = 0x7A, UST_CLIFF_JUMP1 = 0x7B, UST_CLIFF_JUMP2 = 0x7C,
    UST_CLIFF_JUMP3 = 0x7D, UST_CLIFF_ROBBED = 0x116, UST_REBIRTH = 0xB6,
    UST_WALL_JUMP = 0x6E, UST_ATTACH_WALL = 0x6F, UST_ATTACH_WALL_WAIT = 0x70, UST_DETACH_WALL = 0x71, UST_DETACH_WALL_FALL = 0x72, UST_DETACH_WALL_JUMP = 0x73,   // (the wall cling and wall jump: ult_wall.c)
    UST_AIR_LASSO = 0xF8, UST_AIR_LASSO_REACH = 0xF9, UST_AIR_LASSO_HANG = 0xFA, UST_AIR_LASSO_REWIND = 0xFB, UST_AIR_LASSO_LANDING = 0xFD,   // (the air tether: ult_cliff.c)
    // the rest of the common moveset (frontend play; ult_attack.c; not traced)
    UST_LANDING_ATTACK_AIR = 0x18, UST_ESCAPE_F = 0x20, UST_ESCAPE_B = 0x21, UST_ESCAPE_AIR = 0x22, UST_ATTACK_DASH = 0x29,
    UST_ATTACK_S3 = 0x2A, UST_ATTACK_HI3 = 0x2B, UST_ATTACK_LW3 = 0x2C, UST_ATTACK_LW4_START = 0x30, UST_ATTACK_LW4_HOLD = 0x31,
    UST_ATTACK_LW4 = 0x32, UST_ATTACK_HI4_START = 0x33, UST_ATTACK_HI4_HOLD = 0x34, UST_ATTACK_HI4 = 0x35, UST_ATTACK_AIR = 0x36,
    // the specials (FIGHTER_STATUS_KIND_SPECIAL_*) and Fox's own (FIGHTER_FOX_STATUS_KIND_*; ult_ft_fox.c)
    UST_SPECIAL_N = 0x1DC, UST_SPECIAL_S = 0x1DD, UST_SPECIAL_HI = 0x1DE, UST_SPECIAL_LW = 0x1DF,
    UST_FOX_SPECIAL_LW_LOOP = 0x1E4, UST_FOX_SPECIAL_LW_HIT = 0x1E5, UST_FOX_SPECIAL_LW_END = 0x1E6,
    UST_LANDING_FALL_SPECIAL = 0x19,   // (the template specials' helpless landing; ult_ft_tmpl.c)
    // Steve's own (FIGHTER_PICKEL_STATUS_KIND_*; ult_ft_pickel.c) and the minecart's victim (common)
    UST_PK_ATTACK_AIR_LW_START = 0x1EB, UST_PK_ATTACK_AIR_LW_LOOP = 0x1EC, UST_PK_ATTACK_AIR_LW_END = 0x1ED,
    UST_PK_N2 = 0x1F8, UST_PK_N2_CRAFT = 0x1F9, UST_PK_N2_SUCCESS = 0x1FA, UST_PK_N2_FAILURE = 0x1FB,
    UST_PK_S_FAILED = 0x206, UST_PK_S_RIDE = 0x207, UST_PK_S_DRIVE = 0x208, UST_PK_S_JUMP = 0x209,
    UST_PK_HI_JUMP = 0x20A, UST_PK_HI_WAIT = 0x20B, UST_PK_HI_GLIDING = 0x20C, UST_PK_HI_LANDING = 0x20D,
    UST_PK_HI_FALL = 0x20E, UST_PK_HI_FALL_SPECIAL = 0x20F,
    UST_PK_LW_BOMB = 0x210, UST_PK_LW_BOMB_FAILURE = 0x211, UST_PK_LW_PLATE = 0x212, UST_PK_LW_PLATE_FAILURE = 0x213,
    UST_PK_LW_WAIT = 0x214, UST_PK_LW_WALK = 0x215, UST_PK_RECREATE_TABLE = 0x217,
    UST_CATCHED_PICKEL_TROLLEY = 0x1BE,
    UST_CAPTURE_JUMP = 0x45,
    UST_APPEAL = 0x1D7,               // FIGHTER_STATUS_KIND_APPEAL: the taunts (frontend play; ult_status.c)
    UST_ITEM_THROW = 0x8F,            // FIGHTER_STATUS_KIND_ITEM_THROW: a held item let go (Link's bomb; ult_status.c)
    UST_ITEM_THROW_DASH = 0x90,       // FIGHTER_STATUS_KIND_ITEM_THROW_DASH: thrown out of a dash (interpreted: status_ItemThrowDash of lua2cpp_common)
};
// the tumble's launch statuses that share DamageFly's energies, motion pick and cancels (the meteor smash, 0x4B: wave 27e, claim ult.hit.meteor-reflect)
#define ULT_DFLY(s) ((s) == UST_DAMAGE_FLY || (s) == UST_DAMAGE_FLY_METEOR || (s) == UST_DAMAGE_FLY_ROLL)   // (the roll, 0x4A, is a tumble like the others: claim ult.hit.fly-roll-draw)
// a hit that makes the meteor smash of an airborne victim: launched down (the lua's meteor field, 240 .. 298 degrees) with at least 48 reaction frames (claim ult.hit.meteor-reflect)
#define ULT_DLOG_METEOR(l) ((l)->angle > 4.2F && (l)->angle < 5.2F && (l)->reaction_frame >= 48.0F)

// Status flags (FIGHTER_STATUS_*_FLAG_*: 0x21000000 | bit), instance flags (0x20000000 | bit),
// transition terms a game script turns on.
enum {
    ULT_SF_GRAVITY_STABLE_UNABLE = 0, ULT_SF_DIVE = 1, ULT_SF_JUMP_MINI = 3, ULT_SF_RUN_FALL = 6,
    ULT_SF_DLAY_MOTION = 0xA, ULT_SF_0C = 0xC,   // JUMP_FLAG_BUTTON / RUN_BRAKE_FLAG_STOP / LANDING_FLAG_STIFF_CANCEL
    ULT_SF_TURN_RUN = 0xE, ULT_SF_TURN_DASH = 0x13,
    ULT_SF_FALL_FROM_GROUND = 0x1C,   // (our bit: FIGHTER_STATUS_FALL_FLAG_FROM_GROUND)
    ULT_SF_SQUAT_ENABLE_PASS = 0x1D,  // (our bit: FIGHTER_STATUS_SQUAT_FLAG_ENABLE_PASS)
    ULT_SF_PASS_SET = 0x1F,           // (our bit: FIGHTER_STATUS_PASS_FLAG_IS_SET_PASS)
};
enum { ULT_IF_RUN_FALL = 0x61, ULT_IF_CATCH_CLIFF = 0x02, ULT_IF_CLIFF_XLU = 0x6B };
// Transition terms by index (FIGHTER_STATUS_TRANSITION_TERM_ID_* = 0x1E000000 | n).
enum {
    ULT_TERM_DASH_TO_RUN = 0x0A,
    ULT_TERM_FALL = 0x02,               // FIGHTER_STATUS_TRANSITION_TERM_ID_FALL (the specials' main enables it)
    ULT_TERM_CONT_JUMP = 0x2B,          // CONT_JUMP_SQUAT (0x2C: _BUTTON; the hand ports turn both on and test either)
    ULT_TERM_CONT_JUMP_BUTTON = 0x2C,
    ULT_TERM_SPECIAL_WAIT = 0xA7,       // FIGHTER_<KIND>_..._TRANSITION_TERM_ID_WAIT
    ULT_TERM_SPECIAL_FALL = 0xA8,       // FIGHTER_<KIND>_..._TRANSITION_TERM_ID_FALL
};
static inline bool ult_term_get(const UltExt *x, u32 n) { return n < ULT_TERM_WORDS * 32 && ((x->term[n / 32] >> (n % 32)) & 1); }
static inline void ult_term_set(UltExt *x, u32 n, bool on)
{
    if (n >= ULT_TERM_WORDS * 32) return;
    if (on) x->term[n / 32] |= 1u << (n % 32);
    else x->term[n / 32] &= ~(1u << (n % 32));
}
static inline bool ult_term_cont_jump(const UltExt *x) { return ult_term_get(x, ULT_TERM_CONT_JUMP) || ult_term_get(x, ULT_TERM_CONT_JUMP_BUTTON); }
static inline bool ult_sflag(const UltExt *x, int b) { return (x->sflag >> b) & 1; }
static inline void ult_sflag_set(UltExt *x, int b, bool v) { if (v) x->sflag |= 1u << b; else x->sflag &= ~(1u << b); }
static inline bool ult_iflag(const UltExt *x, int b) { return (x->iflag[b / 32] >> (b % 32)) & 1; }
static inline void ult_iflag_set(UltExt *x, int b, bool v)
{
    if (v) x->iflag[b / 32] |= 1u << (b % 32);
    else x->iflag[b / 32] &= ~(1u << (b % 32));
}

// The player's controls options as the controller reads them (ult_game.c; research/ui/controls_plan.md §4.5): tap jump, A + B smash, and
// the smash commands' flick windows the stick sensitivity picks (the forward smash's dash_s4_frame, the up and down smashes' attack_hi4 / lw4_flick_y).
typedef enum { ULT_FLICK_S4, ULT_FLICK_HI4, ULT_FLICK_LW4 } UltSmashFlick;
bool ult_tap_jump_on(const World *w, const Entity *e);
bool ult_ab_smash_on(const World *w, const Entity *e);
f32 ult_smash_flick(const World *w, const Entity *e, UltSmashFlick which);

// --- the runtime ---------------------------------------------------------------------------------------
// The controller: an axis byte (InputRaw.stick_x/y) as ControlModule's stick, and the button
// state as its command bits (the probe's `buttons`).
f32 ult_pad_stick_value(s16 raw);
f32 ult_pad_stick_value_cpu(s16 raw);   // a CPU port's (its control block holds the float)
u32 ult_pad_buttons(const InputRaw *raw, bool z_prev, bool enabled, bool cpu);
void ult_pad_clear_commands(Entity *e);
// The short-hop macro (a controls option, default on: research/ui/controls_plan.md §4.5): may the jump squat's status code reserve a short hop (RESERVE_JUMP_MINI) now?
// Always with the macro on; off, only when the jump itself asks for one (the button let go, a stick jump under jump_neutral_y), not for an attack press.
bool ult_jump_mini_allowed(World *w, Entity *e);
u8 ult_pad_cmd_life(const UltPad *p, int i);
Entity *ult_spawn_fighter(World *w, CharId chr, s32 port, Vec3 pos, s32 facing);
// A fighter entering as the match does: in DEMO until `entry_tick`, then ENTRY.
Entity *ult_spawn_demo(World *w, CharId chr, s32 port, Vec3 pos, s32 facing);
// A spawned fighter put in DEMO as ult_spawn_demo leaves one (a partner begins the match as its leader does).
void ult_make_demo(World *w, Entity *e);
void ult_change_status(World *w, Entity *e, s32 status);
// macros::SET_SPEED_EX from a game script: the fighter's main speed (x along the facing already, y)
void ult_set_main_speed(Entity *e, f32 vx, f32 vy);
void ult_change_motion(World *w, Entity *e, u64 kind, f32 frame, f32 rate);
// MotionModule::change_motion_inherit_frame: ult_change_motion at the current frame; on a landing the new game script replays the passed frames
// silently (claim ult.acmd.inherit-skip-landing). Set only for the length of the call: no state.
void ult_change_motion_inherit(World *w, Entity *e, u64 kind, f32 frame, f32 rate);
// MotionModule::add_motion_partial (UPPER_BODY): `kind` from `frame` at `rate` over the main motion; with `script`
// (set_part_animcmd_fix) its game and sound scripts replace the main motion's. remove_motion_partial; and
// set_frame_partial_sync_anim_cmd(frame): the partial (and its scripts) from that frame again.
void ult_partial_add(World *w, Entity *e, u64 kind, f32 frame, f32 rate, bool script);
#define ULT_ARM_THREAD 3   // Entity.scripts[3] / [4]: Min Min's arm motion's game and sound scripts (ult_partial_add_mode mode 2)
void ult_partial_add_mode(World *w, Entity *e, u64 kind, f32 frame, f32 rate, int mode);   // mode 0 none, 1 the partial's scripts replace the main's, 2 they run on their own threads
void ult_partial_remove(World *w, Entity *e);
void ult_partial_restart(World *w, Entity *e, f32 frame);
void ult_partial_hold(World *w, Entity *e, int ticks);   // Steve's arm: the swing's last pose stays for that many ticks (ult.pickel.arm-hold)
#define ULT_PARTIAL_HOLD 60
const char *ult_status_name(s32 status);   // the names the trace export prints
const char *ult_status_label(s32 status);  // every status the module has, for the frontend's HUD
// Trace export of the hit fields (a harness sets it when its expected trace has them; not sim state).
extern bool ult_trace_hit_fields;