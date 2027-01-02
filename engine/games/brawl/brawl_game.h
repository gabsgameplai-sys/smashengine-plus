// brawl_game.h — the Brawl game module: match preload, the action/subaction script runtime,
// movement statuses, kinetic energies, input and trace export (ARCHITECTURE §1, §4).
//
// There is no Brawl decomp. Brawl's behaviour is split between data and code:
//   - data (tier 3, from the disc): every action's entry script and the interrupt groups
//     (Fighter.pac statusAnimCmd_* / statusAnimCmdGroup_CHK_*), which create the transitions
//     ("Change Action" terms with requirements), pick subactions and set work variables; each
//     subaction's script; the parameters (Fighter.pac IC-Basic, the fighter's attributes);
//   - code: the per-status "uniq processes" (Walk speed, Dash, Run, ...), the kinetic energies,
//     the controller, the requirement and IC-variable evaluators. These are reimplemented from
//     the Dolphin probe traces and, where a trace can't pin a rule down, from reading the
//     function named in `// ref:` (the Brawl function map, BrawlFuncMap.map, RSBE01 rev 2).
//
// The runtime mirrors Brawl's module order (ref: StageObject::processUpdate, processFixPosition):
//   act:     controller update; the status's exec; motion (animation) update
//   move:    kinetic energies update and the position integrates their sum
//   collide: ground correction; then the subaction and action scripts run, and the transitions
//            (the interrupt terms) are checked, changing status at the end of the frame.
#pragma once
#include "brawl_sound.h"
#include "gen/brawl_data.h"
#include "sm_data.h"
#include "sm_pack.h"
#include "sm_sim.h"

extern const GameModule kBrawlGame;

// --- disc data and match setup ------------------------------------------------------------------
int brawl_open(const char *iso_path, char *err, size_t errlen);
// The open disc's identity for import-cache keys (sm_cache_fingerprint_file of the image), 0 if none.
u64 brawl_source(void);
// Begin a match's assets: registers the module, loads Fighter.pac (parameters, common actions,
// interrupt groups). add_char loads a fighter (attributes, subactions with their clips and
// scripts, actions, skeleton); set_stage loads a stage (disc name: "FINAL"); end hands the arena
// to the assets. Nothing loads after that.
int brawl_match_begin(MatchAssets *a, char *err, size_t errlen);
s32 brawl_match_add_char(MatchAssets *a, const char *name);   // CharId, or -1
int brawl_match_set_stage(MatchAssets *a, const char *name, char *err, size_t errlen);
// The Subspace Emissary enemies of a kind list (brawl_enemy.h: BEN_KINDS bytes, each a kind + 1; 23 the Primid) into the match's data (BRAWL_WORD_ENEMY; research/brawl/subspace.md): between brawl_match_begin and
// brawl_match_end. Non-zero when adventure_common.arc isn't in the user's files. A match without enemies never calls it (the word stays 0).
int brawl_match_add_enemies(MatchAssets *a, const u8 *kinds, char *err, size_t errlen);
void brawl_match_end(MatchAssets *a);
// The open disc's file system (match setup and tools only), NULL before brawl_open.
typedef struct BrawlFs BrawlFs;
const BrawlFs *brawl_fs(void);
void brawl_fs_borrow(const BrawlFs *fs);
// MatchAssets serialization of a Brawl character (GameModule.char_save / char_free).
void brawl_char_save(const MatchAssets *a, const CharData *c, SmWriter *wr);
void brawl_char_free(CharData *c);

// MatchAssets.game_words[SM_GAME_BRAWL]
enum {
    BRAWL_WORD_IC,       // DataAddr of the common IC-Basic block (brawl_match.c)
    BRAWL_WORD_STAGE,    // DataAddr of the stage's motions (brawl_env.h brawl_ground_step), 0 none
    BRAWL_WORD_CAMERA,   // DataAddr of the stage's match-camera block (brawl_cam.h BrawlCamBlock), 0 in assets built before it
    BRAWL_WORD_MATFX,    // DataAddr of the stage's by-material effect table (SCLA): u32 n, then n x {material id, keep bits 0..2, effect id x3, f32 floor friction}, 0 none
    BRAWL_WORD_ITEMS,    // DataAddr of the items' parameter block (brawl_itemparam.h; item/ItmParam.pac), 0 in assets built before it
    BRAWL_WORD_ENEMY,    // DataAddr of the Subspace enemy's BrawlEnemyData (brawl_enemy.h; adventure_common.arc), 0 when the match has no enemies (the default)
    BRAWL_WORD_GIMMICK,  // DataAddr of the stage's gimmick descriptor (brawl_gimmick.h: Green Hill's pieces, Hanenbow's leaves), 0 none
    BRAWL_WORD_GROUND,   // DataAddr of the stage's logic descriptor (brawl_ground.h: Delfino Plaza's tour, ...), 0 none
};

// --- characters -----------------------------------------------------------------------------------
#define BRAWL_NGROUPS 20            // interrupt groups 0 (the action's own terms) .. 19
#define BRAWL_MAX_GROUP_TERMS 96    // static terms of groups 1..19, per character

typedef struct BrawlSub {           // one subaction
    ClipId clip;                    // 0 = none
    ScriptId main;                  // the main (gameplay) thread; 0 = none
    ScriptId other;                 // the "other" thread (slope contour, rumble); 0 = none
    u8 flags;                       // subaction_flags anim_flags: 0x02 loop, 0x04 moves character
    u8 blend;                       // blend-in frames
    u8 _pad[2];
    ScriptId sfx;                   // the sfx thread (brawl_sound.c: cosmetic only); 0 = none
    ScriptId gfx;                   // the gfx thread (brawl_sound.c runs it for the graphic-effect events: cosmetic only); 0 = none
} BrawlSub;

typedef struct BrawlTerm {          // a static interrupt-group term (statusAnimCmdGroup_CHK_*)
    ScriptId script;                // the group script
    u32 pc;                         // word index of its Change Action op
    u16 status_id;                  // 10000-based term id (0 = none)
    u8 group;
    u8 _pad;
} BrawlTerm;

typedef struct BrawlHurtDef {      // a hurtbox from the misc section (brawl_fighter_hurtboxes)
    s16 bone;
    u8 part, height;                // region (0 body, 1 arm, 2 knee, 3 leg) and zone (0 low, 1 mid, 2 high)
    Vec3 a, b;                      // capsule ends, bone-local (offset, stretch)
    f32 radius;
} BrawlHurtDef;

// One of a fighter's articles (brawl_article.c): an entry of the moveset data header's extra words
// (BrawlCrate FighterDefinition.cs Article / MoveDefArticleNode: id, ARC group, bone, action flags,
// subaction flags, actions, subaction main / gfx / sfx scripts, ..., and a word at +0x34 pointing at
// its constants; claim brawl.fmt.article).
#define BRAWL_MAX_ARTICLES 16
// ... and Kirby's copy abilities' articles after them (brawl_kcopy.h): 3 slots (Generate Article 13, 14, 11) for each ported ability; room for all 38
// rows of the table (brawl_kcopy_art_slot refuses an ability past the cap)
#define BRAWL_KC_ART_BASE 16
#define BRAWL_KC_MAX_ABILITIES 38
// ... and five more for the Olimar ability's Pikmin (wnKirbyPikmin, one def per colour: Kirby's own data header word 92)
#define BRAWL_KC_ART_PIKMIN (BRAWL_KC_ART_BASE + 3 * BRAWL_KC_MAX_ABILITIES)
#define BRAWL_ART_CAP (BRAWL_KC_ART_PIKMIN + 5)
#define BRAWL_ART_ACTIONS 66   // (Samus's Charge Shot has 9, Wario's bike 19; King Dedede's Waddle Dee, Doo and Gordo have 26; Olimar's Pikmin 65)
#define BRAWL_ART_SUBS 64   // (Zero Suit Samus's whip has 15 subactions, Wario's bike 22; the Waddle minions have 28; the Pikmin 59)
typedef struct BrawlArticleDef {
    s32 wn_kind;                    // the game's weapon kind (Weapon +0xB8: Fox 30 blaster, 31 bullet); -1 unknown
    s16 bone;                       // the owner's bone it is held on, -1 none
    u8 nactions, nsubs;
    ScriptId action[BRAWL_ART_ACTIONS];      // entry scripts
    u32 status_data[BRAWL_ART_ACTIONS][4];   // the action flags (16 bytes each, as a fighter's status data)
    ScriptId sub_main[BRAWL_ART_SUBS];       // subaction main threads
    u8 sub_flags[BRAWL_ART_SUBS];            // subaction flags (0x02 loop)
    u8 npf, npi;                    // its constants 4000+k (floats) and 24000+k (ints): wnExtendParamAccesser
    u8 nblk, _pad0;
    u32 blk[40];                    // the constants block's first words, raw (Wario's bike reads its by byte offset)
    u8 _pad[2];
    f32 pf[16];
    s32 pi[8];
    ScriptId sub_sfx[BRAWL_ART_SUBS];        // subaction sfx threads (brawl_sound.c: cosmetic only), 0 = none
    ScriptId sub_gfx[BRAWL_ART_SUBS];        // subaction gfx threads (graphic-effect events; run on thread 6, cosmetic only), 0 = none
    // Its model (brawl_files.h BrawlArtFiles: the Etc ARC's group `id`): the skeleton as an arena block of nbones
    // records {s32 parent, f32 translate[3], rotate[3] (radians), scale[3]} (big-endian), and the clip of each
    // motion kind (the group's CHR0s in order; 0 = none). Its hitboxes on bones > 0 follow the posed nodes
    // (brawl_article.c art_pose; claim brawl.art.motion).
    s16 id;                         // the article struct's id word (its files' ARC group; -1 none)
    u16 nbones;
    DataAddr skel;
    ClipId clip[BRAWL_ART_SUBS];
    f32 hurt_r;                     // King Dedede's Waddle minions: the radius of their hit area, a sphere on node hurt_bone (the section hitData<Kind>; claim brawl.dedede.follower-hit)
    s16 hurt_bone;
    Vec3 hurt_off;                  // (the Ice Shot's hit area: its record's offset on hurt_bone; claim brawl.popo.iceshot-hurt)
    u32 rec[27];                    // King Dedede's Waddle minions: the kind's 108-byte parameter record (wnDededeFollowerParamAccesser), words
    DataAddr pskel[8];              // Zero Suit Samus's armor (wn kind 66): each piece's own skeleton (its model is the group's n-th), 0 = none
    u8 pnb[8];                      // (and each piece's bone count; claim brawl.zss.armor-bones)
    // Its model visibility (the struct's word 9: {references, switch count, defaults, default count}), the first switch of reference 0 for the Popgun (wn kind 54):
    // the bones each group shows (the model's nodes); render-side only (brawl_art_node_shown; claim brawl.diddy.gun-model)
    u8 vis_ngrp, vis_cnt[4];
    s8 vis_dflt;
    s16 vis_bone[4][4];
    u8 model;                       // Mr. Game & Watch's attack props (article 6, wn kind 123): the group's model this copy of its def draws (0 = the first; claim brawl.gnw.models)
    // Olimar's Pikmin (the five colour defs of article 0, brawl_art_pikmin.c; claim brawl.pikmin.params): the weapon's general constants block
    // (data header word 30 of the struct: IC-Basic 4000.. and 24000.. by the accessor's table) and this colour's 29-word record (4038.. and 24009 / 24010)
    u32 pk_blk[48];
    u32 pk_rec[29];
    // Its ground shape at scale 1 (the struct's word 10, the collision data: a list {entries, count} whose first entry of type 1 is {1, top, bottom,
    // half width}, the rhombus soGroundModuleBuilder gets from the weapon data's vf28; claim brawl.art.ground-shape). gshape_n = 0: none read.
    u8 gshape_n;
    f32 gshape[3];
    u32 pk_wait[14];   // the idle motions' odds (the struct's word at +116: (motion, weight) pairs ended by -1; getRandomMotionKind)
} BrawlArticleDef;

// A fighter's reflector (soCollisionReflectorGroupData: a shield part and its soCollisionReflectorData),
// read from its data header (brawl_article.c; claim brawl.fox.reflector).
typedef struct BrawlReflectorDef {
    u8 on;
    u8 _pad;
    s16 bone;                       // the node the sphere is on
    Vec3 offset;                    // bone-local, scaled by the model
    f32 radius;                     // times the model scale
    f32 max_damage;                 // the strongest hitbox it turns
    f32 attack_mul, speed_mul, life_mul;
    s16 status[2];                  // the statuses it is up in
    s16 hit_status;                 // the status a reflect puts the fighter in (-1 none)
    s16 _pad2;
    f32 extent;                     // a capsule's half length, bone-local (the sphere then covers it: Pit's Mirror Shield); 0 a sphere
    Vec3 trace_off;                 // the point of the shape the probe logs as the reflector's place (R.O.B.'s capsule's first end), if trace_on
    u8 trace_on;
    u8 _pad3[3];
} BrawlReflectorDef;

// The most ground-shape (ECB) bones a fighter's misc data lists: King Dedede has 9 (his hat's top, node 41, is the ninth: with a cap of 8 his
// shape stood 0.9 low; claim brawl.ecb.rhombus), every other fighter 5 .. 8
#define BRAWL_ECB_BONES 12

typedef struct BrawlChar {
    CharData base;                  // base.kind = ftKind
    DataAddr attr;                  // attribute block (BRAWL_ATTR_SIZE bytes, big-endian)
    f32 icf[128];                   // IC-Basic 3000+k (the attribute floats in order, 1-based)
    s32 ici[32];                    // IC-Basic 23000+k (the attribute ints in order, 1-based)
    s32 icc[16];                    // IC-Basic 23180+k: the per-fighter constants
    f32 model_scale;                // attribute 0xB4
    u32 nsubs;
    BrawlSub *subs;
    u32 nactions;                   // common (0..0x111) + specific
    ScriptId *actions;              // entry script per action
    u32 nterms;
    BrawlTerm terms[BRAWL_MAX_GROUP_TERMS];
    u16 group_first[BRAWL_NGROUPS + 1];   // terms[group_first[g] .. group_first[g+1]) belong to g
    Skeleton skel;                  // costume 00's model
    s16 transn, topn;               // bone indices (-1 = none)
    s16 neck;                       // the wide rule's neck bone (sm_wide.h; NeckN, else the skeleton's shape), -1 none
    s16 ecb_bone[BRAWL_ECB_BONES];  // ECB bones (-1 terminated)
    s32 wait_table[16];             // idle motions {subaction, weight} ... -1 (misc[0]; IC-Basic 43009)
    s32 squat_wait_table[16];       // (IC-Basic 43017)
    // Status data per action (data header words 5/6, 16 bytes each; ref:
    // soStatusModuleImpl::changeStatus, succeedStatusWork): [0] RA-Bits kept across the change,
    // [1] RA-Basics kept, [2] RA-Floats kept, [3] situation << 28 | ground correct << 24 |
    // kinetic type (s8) << 13 | ...
    u32 (*status_data)[4];          // nactions entries
    ScriptId *exit_actions;         // per action: its exit script (0 = none), run when it's left
    // ftStatusData (data header word 7, "unknown0" in the community layouts; 8 bytes per status; ref:
    // ftCommonDataAccesser::getFtStatusData 0x8084FF60 reads *(ftKind entry + 0x1C) + 8 * status,
    // which is this table: Fox's Guard_On entry 20000000 00802000 sits at data + 0x16E8 + 0xD0).
    // [0] bit 27: not catchable (Fighter::notifyEventChangeStatus); [1] bit 23: no shield regeneration
    // (Fighter::processUpdate). Claim brawl.fmt.ftdata.ft_status_data.
    u32 (*ft_status)[2];            // nactions entries
    u32 nhurt;                      // hurtboxes (misc section)
    BrawlHurtDef hurt[SM_HURTBOXES];
    u32 nbody;                      // effect body points (misc + 4: {offset, count} of {u32 bone, f32 offset[3], f32 scale}); node -2 of an effect request
    struct { s16 bone; Vec3 off; } body[16];   // cycles through them (soEffectModuleImpl::getNode); claim brawl.fx.body-points
    // The anchored item positions (data header word 0x40: 28-byte entries {bone, translate xyz, rotate xyz}; entry 1 is where the flower sits:
    // Fox bone 46 (0, 2.319, 0.575); claim brawl.flower.anchor)
    u32 nanchor;
    struct { s16 bone; Vec3 off, rot; } anchor[4];
    f32 weight;                     // attribute 0xB0
    s32 throw_flags;
    s16 xrotn, hipn;                // bones: attributes 0x1E0 (x_rot_n_bone), 0x158 (hip_n_bone)
    s16 leg[2][4];                  // leg IK chains: [LLegJ LKneeJ LFootJ LToeN], [RLegJ ...] (-1 none)
    f32 ik_cos_max, ik_cos_min;     // cos of the knee's inner-angle limits (attributes 0x2A0, 0x2A4, degrees)
    f32 ik_height;                  // attribute 0x2B0: the heel target's height over TransN, in model scales
    f32 ik_toe_height;              // attribute 0x2B4: the toe target's height over TransN (not scaled)
    f32 ik_toe_limit;               // attribute 0x2BC: the toe look-at's cone about the foot's square to the shin (radians)
    char (*joint_name)[48];         // the model's bone names (a shared animation binds by name)
    f32 capture_h;                  // soCaptureModuleImpl +0x20: HipN's height over the position when thrown
    f32 share_k;                    // soMotionModuleImpl +0x14C: a shared animation's HipN translation scale                // attribute 0x2DC: bit k, throw 114+k ignores the victim's weight
    s16 bone_ref[10];               // misc bone references: script node 300+k is bone_ref[k]
    // Cliff hang data (misc + 0x14: {offset, count} of {off x, off y, width, height}; IC-Basic indefinite
    // 43012, soGroundModuleImpl::setCliffHangData): the ledge catch box of each entry, in front of the
    // fighter by `width` (behind by width * IC 3196) from off y to off y + height over the ECB's bottom
    // point. Entry 0 is selected on every status change (claim brawl.cliff.catch-box).
    s32 lasso_time;   // the air tether's hang time (misc word 17's first word), RA-Basic 1
    u32 ncliff;
    f32 cliff_box[4][4];   // (Zero Suit Samus's has four: the whip's and the wire's large ones are selected by 08 02)
    // The footstool's two areas (brawl_tread.c): the fighter's area list (misc +0x1C, 32-byte records) entries 1 and 2 with the attribute
    // overrides ftAreaModuleImpl::setAreaData writes into them (0x248..0x250, 0x254..0x258). Area 1 (the treader's): a rectangle at the
    // position, {x, y} its center's offset and {w, h} its size; area 2 (the one trodden on): shape 3, the rhombus's upper half grown by {w, h}.
    f32 tread_act[4];
    u16 tread_act_flags;   // the record's +0x02 flags: 4 = x along the facing
    u8 tread_act_shape, tread_pas_shape;
    f32 tread_pas[2];
    // ECB data (misc + 0x40 {offset, count} of pointers to {type, bones offset, bones count, min height,
    // min width, side offset}; brawllib_rs misc_section.rs ecbs): the ground shape's bones are ecb_bone
    f32 ecb_min_h, ecb_min_w, ecb_side;
    // The fighter's own constants (IC-Basic 4000+k floats, 24000+k ints: its specials' parameters,
    // ftValueAccesser -> the fighter's module), where brawl_article.c's per-fighter table says they are
    // in the data header's extra words; 0 elsewhere (claim brawl.fox.params).
    f32 spf[296];   // (Kirby's accessor reaches 4290: his copy abilities' constants, brawl_kcopy.c)
    s32 spi[80];    // (... and 24077)
    // A block some uniq processes read directly (not through IC-Basic): its raw words (Pikachu's Quick Attack:
    // data header word 33, m98:9530 -> +8; brawl_char_word_f / _i)
    u32 ublk[32];
    // The glide's constants (misc word 14, IC-Basic indefinite 43019; Meta Knight, Pit, Charizard; zeros without
    // one): angle max / min, ..., start speed +0x14, speed loss +0x18, top speed +0x1C, stall speed +0x20, fall
    // +0x24 / +0x28, ... (brawl_status.c glide_exec)
    f32 glide[21];
    // The multi-jump block (misc word 13, IC-Basic indefinite 43018; the fighters with Jump_Aerial_Multi: Kirby,
    // Jigglypuff, Meta Knight, Pit, Charizard, Dedede; zeros without one): its first four floats (+0x08 the stick's x
    // multiplier: kinetic type 3's control speed and the control energy's mode 4 acceleration; +0x0C the top speed's
    // multiplier on the jump's first frame), +0x10 -> the jumps' y speeds by LA-Basic 1 - 2, +0x14 -> {angles,
    // count}: the turn Fly plays when the stick is back (ref: ftKineticTransactor::changeKineticSub 0x8086C09C,
    // ftKineticEnergyController::resetEnergy 0x80866840 mode 4, ftStatusUniqProcessFly::initStatus 0x80872774;
    // claim brawl.jump.multi)
    f32 crawl[2];                   // the crawl block (misc word 15, ParamEtc +0x3C): the forward and back crawl speeds (Snake 0.7, 0.4)
    s8 thrown_part;                 // the hurt part a throw's hit on this fighter names (misc + 0x48 -> record + 4; brawl_match.c)
    f32 mj_f[4];
    f32 mj_hop[8];
    f32 mj_turn[16];
    u32 mj_nturn;
    // Articles (brawl_article.h): the data header's extra words that hold an article, in order (the
    // article index a Generate Article event names)
    u32 narticles;
    BrawlArticleDef art[BRAWL_ART_CAP];
    BrawlReflectorDef reflector;    // mode 0 = none
    BrawlReflectorDef reflector2;   // a second reflector of its own statuses (Pit's Mirror Shield; reflector is the Angel Ring)
    BrawlReflectorDef absorber;     // Ness's and Lucas's PSI Magnet sphere (the same record: max damage, offset, radius; claim brawl.pk.magnet)
    s32 module_kind;                // the ftKind whose module code its files were made for
    // The game's CPU data (brawl_ai_act.c; claim brawl.nana.ai-data), Nana's only: her ai_nana script pack (FitPopoMotionEtc.pac's Etc ARC, index 11, group 2),
    // her AIPD (group 1: the situation tables) and the common AI tables of Fighter.pac child 3 (ai_common: 0 the per-character reference parameters,
    // 1 the system parameters, 3 the common script pack). 0 = not loaded (the act mode then stays empty).
    DataAddr ai_pack, ai_aipd, ai_cpack, ai_refer, ai_sys;
    u32 ai_pack_n, ai_aipd_n, ai_cpack_n, ai_refer_n, ai_sys_n;
} BrawlChar;


#define BRAWL_FIRST_OWN_STATUS 0x112        // a fighter's own statuses (its specials, their follow-ups) start here

typedef struct BrawlFighterFiles BrawlFighterFiles;

// A script's node id as a bone index: 300+k through the fighter's bone references, 400+k is k
// (Kirby/Wario remapping, unused here).
static inline s16 brawl_node(const BrawlChar *c, s32 node)
{
    if (node >= 400) return (s16)(node - 400);
    if (node >= 300 && node < 310) return c->bone_ref[node - 300];
    return (s16)node;
}

static inline const BrawlChar *brawl_char(const World *w, const Entity *e) { return (const BrawlChar *)entity_char(w, e); }
s32 brawl_kind_from_name(const char *name);   // ftKind, -1 if unknown

// Common IC-Basic constants (Fighter.pac): 2002+k / 22001+k (soCommonParam), 3117+k / 23030+k
// (ftCommonParam), as the game holds them after load (tools/brawl_ic_layout.txt).
f32 brawl_icf(const World *w, s32 ic);
s32 brawl_ici(const World *w, s32 ic);
// ... as the data holds them, whatever a commit says (the lab panel's "shipped" value).
f32 brawl_icf_shipped(const World *w, s32 ic);
s32 brawl_ici_shipped(const World *w, s32 ic);
// The jostle data (Fighter.pac dataCommon word 10, soJostle +0x04): k 0 the push speed on the ground, 1 off it, 2 the
// depth step, 3 the depth limit (0.35, 0.3, 0.1, 1.4 on the disc; claim brawl.jostle.data).
f32 brawl_jostle_data(const World *w, s32 k);
// The top KOs' parameters, raw big-endian words: 0..5 the star KO's (IC 43026: start count, frames, revival wait, z travel, the
// camera top's share, the frozen spin), 6..21 the screen KO's (IC 43027: start count, the three phases' frames, revival wait,
// start and end in the camera's space, the slide's speed y, gravity, limit, speed z, the frozen spin)
u32 brawl_deadup_word(const World *w, s32 k);
// The item throw table's row of a throw motion (254..288): speed, angle (degrees), power; false if there is none
bool brawl_item_throw_row(const World *w, s32 motion, f32 out[3]);
f32 brawl_item_swing_rate(const World *w, s32 iclass, s32 sclass);

// --- per-fighter runtime state (Entity.game_ext) -------------------------------------------------
// The controller as soControllerImpl keeps it (ref: soControllerImpl::update).
typedef struct BrawlPad {
    f32 stick[2], prev[2];          // +0x08 / +0x10
    f32 analog;                     // +0x38: the larger analog trigger
    u32 button, button_prev;        // +0x44 / +0x48 (soController button bits)
    u32 trigger, release;           // +0x50 / +0x54: pressed / released this frame
    u8 count[17][2];                // +0x58: per button slot [0] the count before the last press,
                                    // [1] frames since pressed (254 max)
    u8 flick[2];                    // +0x7A/+0x7C: frames since the stick crossed ±0.25 (x, y)
    s8 flick_dir[2];                // +0x7B/+0x7D
    u8 flick_nr[2];                 // +0x7E/+0x80: the same, not reset when the stick returns
    s8 flick_nr_dir[2];             // +0x7F/+0x81
    u8 flick_after[2];              // +0x82/+0x84: frames since the last crossing, counting on
    s8 flick_after_dir[2];          // +0x83/+0x85
    u8 hold[2];                     // +0x86/+0x87: frames the stick / c-stick stayed past 0.125 in magnitude
    u8 primed;                      // +0x88 set: the previous values are valid
    u8 _pad[3];
} BrawlPad;

#define BRAWL_PAD_LOG 10            // ftControllerModuleImpl's log: the 10-frame input buffer
// The log as kept: long enough for the longest buffer a player's options ask for (SmInputOpts.buffer N replays the newest N - 1 entries;
// brawl_buffer_entries). Brawl's own replays BRAWL_PAD_LOG of them, so the older entries are never read at the default.
#define BRAWL_PAD_LOG_MAX (SM_INOPT_BUFFER_MAX - 1)

// The CPU's act (ref: aiAct, sora_melee; brawl_ai_act.c): the script it runs from the AI data (an act id, its place in the script, its work floats) and the
// interpreter's state. The comments give the game's offsets in aiAct.
typedef struct BrawlAiAct {
    f32 v[24];                      // +0x00: the script's work floats (at most 24: act_change refuses a longer script)
    f32 goal[6];                    // +0xe0: the goal place (x, y) and the floor block's ends then (x, y, x, y)
    f32 f84, f88, f8c;              // +0x84: the stuck test's last edge distance and stick
    f32 fa0, fa4, range, r110;      // +0xa0, +0xa4, +0x98 (the range that ends the act; < 0 none), +0x110 (act_change's draw)
    s32 frame, lbl_ix, timeout;     // +0xac (frames since the label), +0xa8, +0x94 (frames to the act's end)
    u16 id, prev, req, next;        // +0x78 the act, +0x7c the one before, +0x7a the command, +0x7e the act asked next
    u16 pc, lbl;                    // +0x68 / +0x6c: offsets in the script (from its header) of the resume point and the last label
    u8 pack;                        // the script's pack: 0 none, 1 the fighter's own, 2 the common one
    u8 wait, wait_lr, b80, b81, b92, b93, native;   // +0x90, +0x91, +0x80, +0x81 (stuck count), +0x92 / +0x93, the native after the script (1: act_r_jump_aft_shot)
    s16 c9c;
} BrawlAiAct;

typedef struct BrawlEnergy {        // one kinetic energy (ref: soKineticEnergyNormal)
    f32 speed[2];                   // +0x08
    f32 accel[2];                   // +0x10
    f32 stable[2];                  // +0x18: beyond ±stable the speed brakes (< 0 = never)
    f32 brake[2];                   // +0x20: by this much per frame
    f32 limit[2];                   // +0x28: |speed| cap (< 0 = none)
    s32 mode;                       // the reset mode (controller +0x34, motion, stop)
} BrawlEnergy;

enum {   // energy ids (Fighter::Kinetic::Energy::Id)
    BRAWL_KE_MOTION, BRAWL_KE_GRAVITY, BRAWL_KE_CONTROL, BRAWL_KE_STOP, BRAWL_KE_DAMAGE, BRAWL_KE_WIND,
    BRAWL_KE_GROUND_MOVEMENT, BRAWL_KE_JOSTLE, BRAWL_KE_COUNT
};

// A resolved hit, as the damage module hands it to the transactor (soDamage / soDamageLog).
typedef struct BrawlDamage {
    s8 attacker;                   // entity, -1 = none
    s8 hurtbox;                    // the victim's part hit (its height picks the reaction motion)
    u8 level;                      // 0..3 from the hitstun (getDamageLevel)
    u8 throw_;                     // a throw's release (no hitlag)
    f32 damage;                    // percent added
    f32 knockback;
    f32 hitstun;                   // knockback * IC 2002 (the log's frame count, a float)
    f32 angle;                     // launch angle, radians
    f32 lr;                        // the damage's lr: the side the attacker is on
    Vec2 launch;                   // launch speed
    s32 hitlag;                    // victim's hitlag frames (0 = none)
    f32 sdi_mul;
    u32 flags;                     // BRAWL_DMG_*
    f32 trip;                      // the hitbox's trip rate (06 00's trip scalar; ftUtil::isSlipDamage's bonus)
} BrawlDamage;
enum { BRAWL_DMG_SDI = 1u << 0, BRAWL_DMG_GROUNDED = 1u << 1, BRAWL_DMG_ELEC = 1u << 2, BRAWL_DMG_365 = 1u << 3, BRAWL_DMG_NO_HITLAG = 1u << 4, BRAWL_DMG_SLEEP = 1u << 5, BRAWL_DMG_FLOWER = 1u << 6, BRAWL_DMG_SLIP = 1u << 7, BRAWL_DMG_ICE = 1u << 8, BRAWL_DMG_METEOR = 1u << 9 };   // the log flags byte: 0x10, 0x40; an electric hit; +0x45 bit 1 (angle 365)

// A catch box (PSA 06 0A: id, bone, size, offset, the victim's status, target kinds).
#define BRAWL_CATCH_BOXES 4
typedef struct BrawlCatchBox {
    u8 on;                          // 0 off; else the frames it has been out, plus 1 (a tether's tip goes by them)
    u8 target;
    s16 bone;                       // the bone it is on (brawl_node); 0 / TopN: placed on the fighter's position
    s16 art;                        // the article whose script made it (its entity index + 1, Olimar's Pikmin): the bone is the article's own
    s32 action;                     // the status the victim is put in (Capture_Pulled)
    f32 size;
    Vec3 off;
} BrawlCatchBox;

// A throw's hit data (PSA 06 0E: use 0 = the throw's, 1 = the grab break's).
typedef struct BrawlThrowSpec {
    u8 set;
    u8 hitlag;   // the specifier's 15th argument false: the victim takes the damage's hitlag (Lucas's down throw)
    u8 se_level, se_type;   // its 12th / 13th arguments: the hit sound's level and type (brawl_sound_hit; 0 / 0 in the ordinary throws: none)
    s32 angle;
    f32 damage, kbg, wkb, bkb;
    u32 element;
    f32 hitlag_mul;
} BrawlThrowSpec;

#define BRAWL_MAX_LOCAL_TERMS 40
typedef struct BrawlLocalTerm {     // a term the current action's scripts created
    ScriptId script;
    u16 pc;                         // word index of its Change Action op
    u16 status_id;                  // 0 = none
    u16 xpc;                        // a requirement 02 05 added to it (addGeneralTerm): its op's word index + 1, 0 none
    ScriptId xscript;               // ... in this script
} BrawlLocalTerm;                   // (its group is BrawlExt.lterm_group[k])

// e->scripts: [0] the subaction's main thread, [1] the action's, [2..6] concurrent loops, [7] the
// subaction's "other" thread, [8] its gfx thread and [9] its sfx thread (mod fighters run the
// latter two as gameplay scripts like the main thread: their scripts carry gameplay logic)
#define BRAWL_THREAD_OTHER 7
#define BRAWL_THREAD_GFX 8
#define BRAWL_THREAD_SFX 9

#define BRAWL_HNU_MAX 4             // unevenly scaled hurt parts kept per fighter (BrawlExt.hnu_part)
// Project+Ex's fighter work hook (Memory.asm, the "LA Variables Expansion" hook at 0x80585540) gives each
// fighter a flat 0x880-byte port block: LA-Basic at +0x000 (100 nominal ints), LA-Float at +0x190 (74),
// LA-Bit at +0x2B8 (192 bits in 32-bit words). Its work-module pointers are indexed unchecked, so a script
// indexing past a nominal size aliases whatever sits at that byte offset in the block (mods use the spare
// bytes, e.g. LA-Basic 150 is LA-Float 50's bytes); the nominal arrays and la_mem are the same storage.
#define BRAWL_LA_BLOCK 0x880
#define BRAWL_LA_FLOAT_OFF 0x190
#define BRAWL_LA_BIT_OFF 0x2B8
typedef struct BrawlExt {
    // status (action)
    s32 status, prev_status;
    u8 enter_by_transition;         // the status change being made is the transition check's (brawl_change_status)
    s32 pending_status;             // requested by a script op, applied after the step (-1 none)
    // motion (subaction and its animation; ref: soMotionModuleImpl, soAnimChr)
    s32 motion;                     // subaction id, -1 = none
    f32 frame, rate, end;           // animation frame, rate, end frame (CHR0 frames - 1)
    f32 frame_prev;
    u8 loop, moves, motion_ended, motion_looped;
    u8 blend_left;                  // frames of the blend into this motion still to run (soMotionModuleImpl::isBlend)
    u8 inflict;                     // our attack landed on the last resolve (soCollisionAttackModuleImpl::m_isInflict; requirement 0x0B)
    u8 inflict_status;              // ... since the status began (m_isInflictStatus; requirement 0x3D: a jab's next hit)
    u8 _pad3[2];
    // the motion blended out of (soMotionModuleImpl's 2nd soAnimChr): kept playing while the new
    // motion's weight rises by 1/N per frame (N its subaction's blend-in frames); -1 = none
    s32 motion2;
    f32 frame2, rate2, end2;
    // a partial animation (soMotionModuleImpl::addPartialAnimChr): the subtree of bone pbone plays motion pmotion over the main
    // one (Snake's grenade hold: the upper body); ppart 0 = none. Reset by every motion change.
    s32 pmotion;
    f32 pframe, prate, pend;
    s16 pbone;
    u8 ppart, ploop;
    f32 weight, weight_rate;        // the main motion's weight (+0x5C) and its step (+0x68)
    u8 loop2;
    u8 force2nd;                    // the next motion change keeps the old animation as the 2nd one at full weight (an aerial / air dodge out of an air jump: brawl_inherit_jump_aerial_init)
    u8 _pad6[2];
    Vec3 transn2, transn2_delta;    // the 2nd animation's TransN and its step (the motion energy's mode 8)
    Vec3 transn;                    // TransN translation at `frame` (model units)
    Vec3 transn_delta;              // this frame's TransN movement (root motion)
    f32 script_rate;                // 04 07 frame speed modifier
    // threads: e->scripts[0] subaction main, [1] action entry, [2..6] dynamic Brawl threads, [7] other
    // A dynamic slot is a concurrent infinite loop (0D 00, type bit 4, restarted every frame) or a
    // Project+Ex independent subroutine (0D 05, type bit 0x10, run by 0D 07): persistent across
    // status changes and ignoring frame speed modifiers.
    u8 loop_id[SM_SCRIPT_THREADS_MAX];   // the Brawl thread id (0D 00 / 0D 05 argument 0)
    u32 loop_body[SM_SCRIPT_THREADS_MAX];   // its body (word index)
    ScriptId loop_script[SM_SCRIPT_THREADS_MAX];
    u8 thr_kind[SM_SCRIPT_THREADS_MAX];   // 0 free, 1 concurrent loop, 2 independent subroutine
    u8 thr_fresh[SM_SCRIPT_THREADS_MAX];  // independent thread started and not stepped yet
    u8 thr_init;                          // thr_type initialised (default type 4: concurrent loop)
    u16 thr_type[16];                     // 0D 07 Set Thread Type: per Brawl thread id bitmask
    // switch state per thread (00 10 Switch value)
    s32 switch_value[SM_SCRIPT_THREADS_MAX];
    u8 switch_done[SM_SCRIPT_THREADS_MAX];   // a case of the current switch has run: the next case ends it
    // transitions
    u32 groups;                     // bit g: group g enabled
    u32 term_off[(BRAWL_MAX_GROUP_TERMS + 31) / 32];   // static terms disabled for this action
    u8 id_off[32];                  // status ids 10000..10255 disabled (02 08 / 02 06)
    BrawlLocalTerm lterm[BRAWL_MAX_LOCAL_TERMS];
    u8 lterm_group[BRAWL_MAX_LOCAL_TERMS];   // each local term's group: 0 = the action's own (02 0C selects another); bits 6-7: a Change Action
                                             // Status of id 0 / 1 is 1 only on the ground, 2 only in the air (claim brawl.psa.status-id-situation)
    u8 nlterms;
    u8 term_group;                  // the group new terms go to (02 0C)
    u8 _pad0[2];
    u32 waited;                     // bit i: thread i waited since its last Loop Rest
    u16 mterm_pc[SM_SCRIPT_THREADS_MAX][3];   // per thread: 1 + the pc of its pending 04 02/03 runs (0 = none; up to three: Snake's AppealWait asks for A, a count and the end; brawl_psa.c)
    // work variables (ref: soWorkManageModuleImpl): LA = long-term, RA = per action. Project+Ex's fighter hook gives a
    // fighter LA-Basic 100, LA-Float 74 and LA-Bit 192 (0x190 / 0x128 / 0x18 bytes) at the front of the flat
    // 0x880-byte block (la_mem); RA stays Brawl's sizes.
    union {
        struct {
            s32 la_int[100];
            f32 la_float[74];
            u32 la_bit[6];
            u8 _la_tail[BRAWL_LA_BLOCK - 0x2D0];
        };
        u8 la_mem[BRAWL_LA_BLOCK];
    };
    s32 ra_int[24];
    f32 ra_float[20];
    u32 ra_bit[4];
    // controller (ref: ftControllerModuleImpl): the current pad, its log (the game's 10 frames; kept to BRAWL_PAD_LOG_MAX for the
    // buffer option), and which one the requirements read (0 = current, k = the entry k frames back, -1 = neutral)
    BrawlPad pad;
    BrawlPad pad_log[BRAWL_PAD_LOG_MAX];
    s32 log_count, log_index, log_prev;
    s32 pad_view;
    u8 input_enabled;               // match flow: GO has happened (the harness feeds it)
    u8 frozen;                      // this frame is a hitlag frame: only the controller and execStop run
    u8 cstick_out;                  // the C-stick was out of neutral last frame (pad_input)
    s8 indirect;                    // entity the "Bump" hitbox acts for (soCollisionAttackModuleImpl::
                                    // setIndirectInfo): it can't hit that fighter; -1 none
    // kinetics (ref: soKineticModuleImpl): energies; speed also mirrored in Entity.kin
    BrawlEnergy en[BRAWL_KE_COUNT];
    u32 en_on;                      // bit i: energy i enabled
    s32 kinetic;                    // kinetic type (brawl_status.c)
    s32 kinetic_asked;              // the type last asked (49 too): PSA 0E 00 compares with it
    f32 ctrl_mul, ctrl_add, ctrl_mul_y;   // control energy: stick acceleration mul * stick + add * sign (+0x3C, +0x40, +0x44)
    f32 ctrl_lr;                    // +0x38: facing when reset
    f32 grav_mul;                   // gravity energy +0x20: the owner's gravity multiplier
    s32 grav_limit_mode;            // +0x24: which way limit[1] caps (-1 none, 0 falling, 1 rising, 2 both)
    // misc
    // the combo module (jab strings; ref: ftComboModuleImpl): kind, count, frames left, status
    s32 combo_kind, combo_count, combo_timer, combo_status;
    BrawlDamage dmg;                // the last hit taken (soDamageLog)
    u8 sit_special;                 // a situation other than ground/air (5 dead), 0 = none
    u8 skip_step;                   // created mid-frame: this frame's phases are the game's, not ours
    // Nana's CPU (brawl_ai_nana.c, aiInput): the mode (121 copy, 122 chase, ...; 0 none yet) and the one before, the countdown of aiInput+0x70 and the stray counter
    // of +0x58, her last stick (aiIpBuf::getStick(0)); the floats are in the climbers' unused LA-Floats 28..30 (brawl_ai_nana.c: the place at the last AI frame, aiStat's speed, for both
    // climbers; auto_safe's ramp aiInput+0x8c)
    u8 nai_mode, nai_prev;
    s8 nai_ox, nai_oy;              // (her last output's stick, in pad units)
    s16 nai_c58, nai_c70;
    s16 nai_c50, nai_c54;           // (md_down's step, aiInput+0x50, and the mode's frame count, +0x54)
    BrawlAiAct nact;                // her aiAct: the script the act mode runs (brawl_ai_act.c)
    // Nana's whole CPU (brawl_ai_act.c brawl_ai_cpu: aiInput::update with the child's control off, while Popo is held or KO'd): aiInput+0x3c bit 3, +0x111,
    // the reaction count +0x3f, the held mode +0x6c and its frames +0x6a, the target +0x110 (an entity index; -1 herself: none)
    u8 nai_cpu, nai_111, nai_3f, nai_6c;
    u8 pad_cpu;                     // this frame's pad is her CPU's own (act, md_down, the whole CPU): the game's button masks alone (brawl_game.c)
    s8 nai_tgt;
    s16 nai_6a;
    u16 sfx_tick;                   // the tick+1 (mod 65536) the sfx thread last stepped in: a motion change in that tick has already run the old thread's event of the frame
    u8 nana_armed;                  // Nana's close-in (brawl_ft_popo.c) has seen a frame with her control on: it starts the frame after
    u8 iasa;                        // 64 00 Allow Interrupt
    u8 status_depth;                // nested status changes this frame (a transition chain)
    u16 term_id;                    // the status id (10000-based) of the term taking the current
                                    // transition, 0 = none (requirement 0x1D)
    // Mario's Cape hit (hitbox element 7; brawl_hit.c cape_hit): the victim's hitlag isn't read as one (cape_hide: the stop
    // module reads 0) and it turns by the cape table
    u8 cape_hide;
    s8 tread_target;            // Zero Suit Samus's footstool: the fighter she steps on (entity index + 1; 0 none)
    u8 hl_hide;                 // a hitlag its article's hit gave (the Plasma Whip's): the fighter stops but the probe reads 0 (brawl_article.c)
    u8 throw_pend;              // the Throw Applier (06 0F) ran this frame's script; its hit is made in the grab phase (brawl_grab.c)
    u8 rule_cliff_catches;      // rule.ledge.regrab_limit: ledge catches since the fighter last touched the ground or was hit (0 unless the rule is set)
    u8 mc_ground;               // grounded as the last map correction left it (grCollStatus's floor touch, which Ground.isTouch(8) reads: brawl_wall.c)
    u8 rule_airdodge;           // rule.airdodge.mode 2: 1 + the frames of a Melee-style air dodge's slide so far, 255 once it ended (0 without the rule)
    // grabs (brawl_grab.c): catch boxes (06 0A), throw data (06 0E), the link, the nodes the
    // capture reads (their world positions at the last Place)
    BrawlCatchBox catch_box[BRAWL_CATCH_BOXES];
    BrawlThrowSpec throw_spec[2];
    s8 catch_victim, captured_by;   // entity indices, -1 none
    u8 capture_first;               // held, and the capture hasn't read the nodes yet
    u8 catch_age;                   // the frames catch box 0 had been out when it caught (a tether's pull goes by it)
    f32 slide_x;                    // a dash grab's motion speed as it ended (its pull slides on from it)
    // the controller's clatter (soControllerModuleImpl::startClatter): a held fighter's time to break the grab, counting down by
    // clat_dec a frame and clat_in for each stick quadrant change or A / B / X / Y press, 0 = off (claim brawl.grab.clatter)
    f32 clat, clat_dec, clat_in;
    s8 clat_x, clat_y;
    // the second clatter (index 1): the flower's time (Jigglypuff's Rest; Fighter::setFlower, claim brawl.purin.flower)
    f32 clat1, clat1_dec, clat1_in;
    s8 clat1_x, clat1_y;
    // the flower item on this fighter's head (the probe's item kind 1047, itKind 47; brawl_damage.c flower_item_*, claim brawl.flower.item):
    // flw_state 0 none, 2 attached (BaseItem state Have), 3 falling after the flower went (Fall), 6 landed (its last tick); the trace's id comes
    // from the match's item count; flw_pos is where the item stands (the anchor on the fighter's head while attached)
    u8 flw_state;
    s8 flw_lr;
    u32 flw_id;
    f32 flw_frame, flw_vy, flw_scale;   // (flw_scale: the size scaleAttach gave it, presentation)
    Vec3 flw_pos;
    // Jigglypuff's Rollout turns its first attack part off below IC 4034 of speed and back on above it (ftSetPowerPurinSpecialN): the part as the
    // script made it, kept while it is off
    Hitbox purin_hb;
    u8 purin_hb_saved;
    f32 purin_spin;                 // the ball's last node rotation x (degrees: kept into the landing that follows its bounce)
    f32 purin_vy;                   // the roll in the air: the gravity energy's speed as the frame began (its landing bounce)
    // Sheik's Chain (brawl_ft_sheik.c, divergence brawl.sheik.chain-rope): the stick's heading (degrees, RA-Float 4), the swing's hitbox timer (RA-Basic 4) and whether
    // her parts are down (RA-Bit 22: 1; 2: set up a tick late after the script made them), the sound's rest (RA-Basic 5). The rope itself is the article's (BrawlArtExt.ch_*)
    f32 sh_ang;
    s32 sh_rehit;
    u8 sh_off, sh_shot_hb, sh_snd;
    s8 held_by;                     // the thrower on the frame a throw released this fighter (-1 none)
    u32 held_tick;                  // that frame
    s32 held_motion;                // the thrown motion and frame then
    f32 held_frame;
    Vec3 node_throw, node_xrot;     // ThrowN, XRotN
    // slope contour (brawl_slope.c): the status mask (2 left leg IK, 4 right), the entry pushed by the
    // scripts, per-leg blend counters and the legs' IK weights
    u8 slope, slope_next, slope_next_frames;
    u8 other_fresh;                 // the "other" thread started this frame and hasn't run yet
    s32 slope_total[2], slope_left[2];
    f32 ik_w[2];
    Vec3 ik_target[2];              // each leg's heel target and TransN height, as last set (the
    f32 ik_tny[2];                  // physics items keep them while the leg's bit is off)
    // ECB (the ground shape "rhombus": ref soGroundShapeImpl)
    Vec2 ecb_center;                // center relative to the position
    f32 ecb_half_w, ecb_h;          // x18 and height as the probe logs them
    u8 main_fresh;                  // the subaction's main thread started during this frame's fix position
    u8 frame_set;                   // Set Animation Frame (04 06) ran and no Change Subaction has followed (Mr. Game & Watch's Chef: the same subaction starts over on it)
    u8 hb_ahead_n;                  // the earlier-hitbox shift (brawl.time.<sub>.h, brawl_psa.c hb_shift): hitbox events of the main thread run ahead of
    u16 hb_ahead_pc;                // it and not yet reached by it, and the IR word the scan has run them up to (0: none)
    f32 gw_stop[2];                 // Mr. Game & Watch: the speed his Judge / Oil Panic air start stored in the stop energy before the kinetic type that reads it (brawl_ft_gamewatch.c)
    u8 gw_stop_on;
    u8 held_skip;                   // Nana's Belay start: the model's place is being worked out (brawl_ft_popo.c popo_held_place), not held yet
    u8 gw_hold_pose;                // the Oil Panic caught a projectile in the Place phase: his hurt parts keep this tick's place (the game updates them before the status change)
    // ledges (brawl_cliff.c; the ground module's cliff state, grCollStatus): the check kind the status
    // data set, the hang data entry selected, whether this frame's map correction found a ledge
    // (setting 3), the ledge found or held (its line, vertex and outward direction), and the line this
    // fighter occupies (entryCliff .. leaveCliff; -1 none)
    u8 cliff_check, cliff_sel, st_cliff;
    s8 cliff_dir;
    s16 cliff_line, cliff_hold;
    Vec2 cliff_pos;
    // the revival (stOperatorFighterRebirth): frames left of the wait before the platform, and the
    // operator's state (1 counting, 2 revive next frame, 0 idle)
    s16 revive_wait;
    u8 revive_state;
    u8 shape_front;                 // the ground shape's Front_Fix flag (flag 9: the ledge statuses)
    u8 shape_fix;                   // its Fix flag (3: ftUtil::adjustWall / adjustCeil): the shape is held as it was made
    // the wall the fighter clings to (soGroundModuleImpl::attach: 1 its touch kind 2, a wall on the body's left; -1 kind 4,
    // on its right; 0 none) and that line (brawl_wall.c)
    s8 wall_attach;
    s16 wall_line;
    Vec2 wall_n;
    u8 coll_reset;                  // the collision status was on a ledge: its next sweep starts from a point
    u8 ko_counted;                  // the stock rules counted this KO (GameModule.respawn / reviving)
    u8 sit_changed;                 // Situation.isSituationChanged: the situation kind changed since the last fix position
    u8 landed;                      // this frame's map correction landed it: the transition check sees the
                                    // landing group as the frame began (claim
                                    // brawl.psa.landing-group)
    u8 miss_step;                   // the last ground correction left a floor over its end (Ground.isMissStepR / L, requirement
                                    // 0x3B: Slip_Down, Damage and the Guard statuses go to Miss_Foot; claim brawl.slip.miss-foot)
    u8 correct;                     // the ground correct kind (soGroundModuleImpl::setCorrect: the status data's
                                    // unless Keep, then 08 00); only 6, Correct_Air_Passable, is read
    // the turn module (soTurnModuleImpl, brawl_turn_*): updates done of a turn set by a uniq process (0
    // none), and the facing the model is still drawn with (Posture's rotYLr) until the turn ends
    u8 turn_step;
    s8 turn_lr;
    u8 turn_tab;                    // the table: 0 the reflector's, 1 the multi-jump block's (Fly; BrawlChar.mj_turn)
    // Posture's rotYLr (the facing the model is drawn with) when a script's 05 00-03 / 05 0C left it apart from lr
    // (rot_lr_on): soPostureModuleImpl::updateRotYLr runs at a status change and on 05 04, not when lr changes
    // (Marth's bair turns round on frame 5 and the model only follows at the next status; claim brawl.posture.rot-ylr)
    u8 rot_lr_on;
    s8 rot_lr;
    // the reflector part raised by an action script (06 17 Defensive Collision with the reflector's kind 3;
    // 06 18 or a status change drops it): soCollisionShieldModuleImpl::setStatus from notifyEventAnimCmd
    u8 rfl_on;
    // ftUtil::setXAngle: XRotN's rotation set by a uniq process (xangle, degrees about x), applied by the pose;
    // 2 once its status has ended: it goes at the next frame's start (brawl_uniq.h)
    u8 xangle_on;
    f32 xangle;
    // the current attack's staleness (soParamCustomizeModuleImpl::setAttackPowerMulPattern), read from the stale
    // queue when the attack starts: on entering a status and on 0C 1C (ftLogTransactor::resetLogActionInfo);
    // the articles made after take it (brawl_hit.c brawl_pow_mul_reset)
    f32 pow_mul;
    // the attack's log id (ftCommonDataAccesser::getFtStatusData's bits 10-17, log kind 2) for a ported fighter's
    // statuses (BrawlUniq.log): its hitboxes' move is 0x20000 | id, sharing staleness across the statuses that share
    // it (Marth's four Dancing Blade hits); 0 none
    s16 log_id;
    // the entry's log state (ftLogTransactor's attack kind / id of the last status that has one; the Ice Climbers share ONE entry,
    // so Popo's entity holds it for both: claim brawl.nana.shared-log). pow_own: this fighter's own hits use pow_mul as the
    // log set it (a shared-log fighter in a kind 2 status), not the queue at the hit
    u8 log_kind;
    u8 log_cur;
    u8 pow_own;
    // a plain status attack's staleness as its first connecting hit read it (0: it hasn't hit yet); that hit put the move in the queue
    // (brawl_hit.c brawl_fighter_move_mul; claim brawl.hit.stale-own)
    f32 pow_hit;
    // a counter's shield part (Marth's SpecialLw: Shield.setStatus(0, 1, 1) while RA-Bit 18): what touches it is
    // countered (BrawlUniq.countered) instead of hitting
    u8 counter;
    // an Inert Collision (06 10) the script raised: Snake's C4 start looks for a fighter in it (brawl_ft_snake.c). Cleared by every
    // motion change.
    u8 inert_on;
    f32 inert_size;
    Vec3 inert_off;
    f32 counter_dmg;                // the power it met (SpecialLwHit's init reads it)
    // Model.setNodeRotate / setNodeScale on one node from a uniq process (Pikachu's Quick Attack stretches node 3):
    // the node, its x rotation (degrees) and scale, applied by the pose; 2 once its status has ended (as xangle)
    // (two of them: Yoshi's roll turns node 3 and stretches node 2; slot 0 is brawl_node_override's)
    struct {
        u8 on, mask;                // on: 1 set, 2 its status has ended; mask: SM_NOV_* rotations replaced
        s16 node;
        f32 r[3];                   // x, y, z rotation (degrees)
        f32 sc[3];                  // scale
    } nov[2];
    f32 atk_mul_status;             // Attack.setPowerMulStatus: this status's attacks' power x (1 = none)
    f32 atk_add_status;             // Attack.setPowerAddStatus: this status's attacks' power + (0 = none; Ike's Quick Draw charge)
    // PSA 1E 00 Super/Heavy Armor (kind, tolerance): kind 1 super armor takes every hit's damage without flinching,
    // kind 2 heavy armor only hits of a knockback of at most `armor_tol` (claim brawl.diddy.hi-armor); 0 none. Cleared by a status change.
    u8 armor_kind;
    f32 armor_tol;
    f32 rfl_trace;                  // the reflector's size as the probe logs it (brawl_reflector_place; trace only)
    Vec3 rfl_tpos;                  // ... and its place
    f32 rot_x;                      // Posture rot x, degrees (Meta Knight's Drill Rush pitches the body; 0 = none)
    // what the frame's contacts with other games' fighters left this attacker (the boundary, sm_xhit.h:
    // their games decide its hitlag and shield push; a clank's rebound is Brawl's own, from the other's
    // power), consumed by brawl_resolve_attacker
    u8 xg_shield;                   // a hitbox of ours met another game's shield
    s32 xg_hitlag;                  // the largest hitlag they gave (0 none)
    f32 xg_reb_pow, xg_reb_dir;     // a lost clank's rebound (0 none)
    f32 xg_push_x;                  // the push off that shield, a signed x speed
    BrawlSfxThread sfx;             // the subaction's sfx thread (brawl_sound.c; cosmetic, read by nothing else)
    BrawlSfxThread gfx;             // its gfx thread (the graphic-effect events; cosmetic, read by nothing else)
    u8 mod_gfx_fresh, mod_sfx_fresh; // mod fighters: their gfx/sfx gameplay threads (e->scripts[8]/[9]) started this frame and not stepped yet
    // The approximate specials' template (brawl_special.c; divergence brawl.specials.approx): the
    // special the chain of fighter statuses began with (1 N, 2 S, 3 Hi, 4 Lw; 0 none), whether the
    // kinetic is the generic stand-in for a fighter's own type (1 ground, 2 air), the frames the
    // motion has been over, the per-fighter template's state, the chain's frames, and how far the
    // air stand-in's root motion has carried the fighter sideways (units).
    u8 sp_family, sp_kin, sp_ended, sp_state;
    u16 sp_frames;
    u16 sp_dist;
    // The sfx threads of the articles the fighter's scripts hold (brawl_sound.c: its main thread's Generate
    // Article / Set Article SubAction start them, Remove Article and a status change end them; cosmetic):
    // Zero Suit Samus's whip, Link's and Pit's bows ...
    BrawlSfxThread art_sfx[BRAWL_ART_SFX];
    u8 art_index[BRAWL_ART_SFX];    // the article (its index in BrawlChar.art), 0xFF none
    u8 art_sub[BRAWL_ART_SFX];      // its subaction
    s16 art_status[BRAWL_ART_SFX];  // the owner's status it started in
    f32 art_frame[BRAWL_ART_SFX];   // its subaction's frame
    // jostle (brawl_jostle.c; the fighter's soJostle): whether its status takes part (the status data's flag), the
    // layer it registered on this frame (its situation, -1 none) and the speed index that set, the push the last pass
    // left (soJostle +0x08, what the jostle energy reads) and the depth (+0x10, the position's z)
    u8 j_status;
    s8 j_layer;
    u8 j_idx;
    // the damage energy's 365 halving (ftKineticEnergyStop +0x38 / +0x39): 1 set by the damage kinetic, 2 the next
    // update, which halves on the one after (brawl_status.c update_damage)
    u8 dmg_half;
    u8 xg_special;   // holding another game's fighter in a special catch (the catch box's own status: Koopa Klaw, Flame Choke, Inhale ..; brawl_grab.c grab)
    s16 xg_star;     // Kirby's star (its entity index + 1) another game's fighter he spat or swallowed rides (brawl_ft_kirby.c, brawl_xg_hold_point)
    f32 j_disp, j_z;
    f32 xg_pull[2];  // Kirby's Inhale pulling another game's fighter in: its hold point's offset from the mouth still to go (brawl_ft_kirby.c)
    // where the map correction left the fighter this frame (its ground shape, which the jostle area follows, is placed
    // there; a held fighter's fixpos moves it on after: Capture_Thrown's area lags its position by that)
    Vec2 shape_pos;
    // the facing the motion energy was reset with (ftKineticEnergyMotion +0x38): modes other than 0, 1, 5 and 7 turn
    // TransN by it, not by the facing now (Meta Knight's SpecialAirLwB reverses him and keeps moving the old way)
    s8 mo_lr;
    u8 cling : 1;                   // the Dive's cling poses the model turned round (brawl_ft_captain.c) ...
    u8 pin_on : 1;                  // ... and carries it so its XRotN lies at pin_to (below)
    u8 lid_off;                     // an action's own status ids 1..7 disabled (02 08 / 02 06)
    u8 fix_tele : 1;                // a uniq fix position moved the position by hand (the cling): the next air correction sweeps
                                    // from the last correction's shape (tele_from), not from this frame's start
    u8 ke_susp;                     // kinetic energies a script suspended (0E 06; bit = energy id): their update is skipped, their speed still counts
    u8 form_wait;                   // Zelda / Sheik after Terminate Instance: the ticks left of the blank before the other form (brawl_players.c)
    // the Pokemon's stamina (brawl_ft_poke.c; the game keeps it in ftPokemonStaminaModule, LA-Float 19 is the current value): the second its
    // boundary was last applied at, and the fighter-wide power multiplier (Attack.setPowerMul, 0 = 1.0)
    s32 poke_sec;
    f32 poke_stam;                  // the module's current stamina (LA-Float 19 mirrors it; the KO's onStart clears the LA variables)
    u8 poke_on;
    u8 poke_hold;                   // a Pokemon at the match's start waits in its ball: the ticks left before its entrance (the ball opens on its 17th row; brawl_ft_poke.c)
    s32 poke_ready;                 // the tick from which Pokemon Change is allowed (the Trainer is ready: brawl_ft_poke.c)
    u8 poke_pend;                   // attack statuses started this tick, whose cost the stamina takes on the next tick (brawl_ft_poke.c)
    Vec3 poke_acc;                  // Charizard's Fly in the air: TransN's movement of the frames before the take-off, which the motion energy takes at once (brawl_ft_poke.c)
    f32 atk_mul_fighter;
    u8 hidden;                      // the model is off (PSA 0B 02 Visibility false; drawing only)
    u8 tag_off;                     // the player's tag over the head is off (PSA 0C 25 Tag Display false: LA-Bit 28 in the game; drawing only)
    // the motion energy's x multiplier (ftKineticEnergyMotion +0x40: TransN's x times it; 0 = 1.0, the reset's: Falcon Kick's
    // hit slows its root motion by IC 4020)
    f32 mo_xmul;
    // ... and its y multiplier where the game's one scalar (+0x40) scales TransN's whole speed (Kirby's air Final Cutter rises 0.8 as high; 0 = 1.0)
    f32 mo_ymul;
    // Kirby's Inhale, the victim's side (brawl_swallow.c): the star it flies in (an entity index, -1 none), whether the star is the swallow's (not the
    // spit's: RA-Bit 16 in the game), the star's speed at the end of its flight (RA-Float 5 / 6) and Kirby's lr when it was let go (RA-Float 9)
    s16 sw_star;
    u8 sw_drink;
    u8 sw_kb;   // the swallow is Kirby's (brawl_swallow.c: his set of statuses), not King Dedede's
    f32 sw_vel[2];
    f32 sw_lr;
    // the Dive's cling: with pin_on the whole model (all but TopN) is carried so its XRotN lies at pin_to
    Vec2 pin_to;
    Vec2 tele_from;                 // where a hand-set position (fix_tele) came from: the air correction sweeps from there
    Vec2 fix_from;                  // and where the fighter was before this frame's hand-set position (hitboxes made this frame are placed there)
    // Yoshi (brawl_ft_yoshi.c): Situation.setKeepAir (the air map correction pushes the body out of a floor but never lands it:
    // Yoshi Bomb's hop starts on the floor), the situation his last fix position left (Situation.isSituationChanged)
    u8 keep_air;
    u8 ys_sit;
    u8 ys_entry;                    // the status was entered and its first act hasn't run yet
    s8 egg_by;                      // Yoshi_Egg: the Yoshi who laid it (Link parent), -1 none
    u8 flut_kin;                    // Ness, Lucas, Yoshi: kinetic 79 is in force (out of the air jump) until the second animation ends
    u8 vis_sw1;                     // Yoshi: Visibility.set(1, g) as the roll's code made it (the egg shell), g + 1; 0 none (presentation reads it)
    u8 vis_ev[8];                   // soVisibilityModule.set(switch, group) as the scripts' Model Changer events (0B 00) made it, group + 1 by switch; 0 none (Link's bow draw hides the sword and shield until SpecialNEnd; presentation reads it; back to vis_def at a status change)
    u8 vis_def[8];                  // soVisibilityModule.setStatusDefault(switch, group, 1) (0B 01): the group a status change restores, group + 1; 0 the data's default (Meta Knight's cape / wings / neither, Pit's weapons)
    f32 post_scale;                 // Posture.setScale (the egg grows): the model's size times it, 0 = 1
    // the launch's crowd sound (brawl_damage_fly_se): the level armed by the last damage status (0 none) and the distance moved since
    f32 fly_se_dist;
    u8 fly_se_lv;
    // Kirby's copy ability (brawl_ft_kirby_copy.c): the donor's ftKind + 1, 0 none (the game's LA-Basic 72 = kind with LA-Bit 66 set); the swallowed
    // fighter's player slot (LA-Basic 73); the ability's IC remap is in force while the donor's code runs under Kirby's status (kb_ic = kind + 1)
    u8 kb_copy;
    u8 kb_copy_slot;
    u8 kb_ic;
    // Link's and Toon Link's passive shield (brawl_pshield.c): ftLink's raised flag (+0x1A348; the shield part is up while it is set) and
    // the part's sphere as the last Place left it
    u8 psh_on;
    f32 psh_r;
    Vec3 psh_pos, psh_pos2;         // (a sphere: the same point)
    // the up reflector's or absorber's sphere centre before this frame's placing: the moving sphere's start (brawl_reflector_place,
    // brawl_sphere_sweep); the tick + 1 it was placed, and which part (0 the reflector, 1 the second reflector, 2 the absorber)
    Vec3 rfl_prev;
    u32 rfl_tick;
    u8 rfl_part;
    // the hurt parts whose bone the last Place found scaled unevenly (Ivysaur's head while its Wait swells it): part + 1 (0 none)
    // and the inverse of the bone matrix's linear part (Mat43 rows 0..2), which brawl_hurt_depth measures the contact in
    u8 hnu_part[BRAWL_HNU_MAX];
    f32 hnu_inv[BRAWL_HNU_MAX][9];
    // Project+Ex: 06 16 Hitbox Damage Multiplier (soCollisionAttackModuleImpl +0x54: scales every attack's power;
    // 1 = none, not reset by a status change) and 12 20..24 Attribute Range (runtime edits of the attribute
    // floats, IC-Basic 3000..3116; the overrides persist until the fighter restarts)
    f32 power_mul;
    s16 attr_ov_idx[20];
    f32 attr_ov_val[20];
    u8 nattr_ov;
} BrawlExt;

_Static_assert(sizeof(BrawlExt) <= sizeof(((Entity *)0)->game_ext), "BrawlExt too big for Entity.game_ext");
_Static_assert(offsetof(BrawlExt, la_float) == offsetof(BrawlExt, la_int) + BRAWL_LA_FLOAT_OFF, "BrawlExt LA-Float offset");
_Static_assert(offsetof(BrawlExt, la_bit) == offsetof(BrawlExt, la_int) + BRAWL_LA_BIT_OFF, "BrawlExt LA-Bit offset");
_Static_assert(offsetof(BrawlExt, la_mem) == offsetof(BrawlExt, la_int), "BrawlExt LA block");
_Static_assert(offsetof(BrawlExt, ra_int) == offsetof(BrawlExt, la_int) + BRAWL_LA_BLOCK, "BrawlExt LA block end");
static inline BrawlExt *brawl_ext(Entity *e) { return (BrawlExt *)e->game_ext; }
static inline const BrawlExt *brawl_cext(const Entity *e) { return (const BrawlExt *)e->game_ext; }

// Work variables the hit code uses (Fighter::Instance::Work, BrawlHeaders ft/fighter.h; the probe
// reads them): LA-Basic 56 Int_Damage_Reaction_Frame (hitstun frames left), LA-Float 3
// Float_Guard_Shield (shield health).
enum { BRAWL_LA_DAMAGE_REACTION_FRAME = 56, BRAWL_LA_CLIFF_NO_CATCH_FRAME = 2, BRAWL_LA_METEOR_COUNTER_FRAME = 57 };
enum { BRAWL_LA_GUARD_SHIELD = 3 };

// sim_warn_once keys
#define BRAWL_WARN_STATUS (4u << 24)     // | status id
#define BRAWL_WARN_EVENT (5u << 24)      // | event word >> 8
#define BRAWL_WARN_REQ (6u << 24)        // | requirement id
#define BRAWL_WARN_IC (7u << 24)         // | IC number
#define BRAWL_WARN_VAR (8u << 24)        // | variable word >> 8

// Statuses (actions) the movement aspect implements (Fighter.pac action ids).
enum {
    BST_WAIT = 0x00, BST_WALK = 0x01, BST_WALK_BRAKE = 0x02, BST_DASH = 0x03, BST_RUN = 0x04,
    BST_RUN_BRAKE = 0x05, BST_TURN = 0x06, BST_TURN_DASH = 0x07, BST_TURN_RUN = 0x08,
    BST_TURN_RUN_BRAKE = 0x09, BST_JUMP_SQUAT = 0x0A, BST_JUMP = 0x0B, BST_JUMP_AERIAL = 0x0C,
    BST_FALL = 0x0E, BST_FALL_AERIAL = 0x0F, BST_SQUAT = 0x11, BST_SQUAT_WAIT = 0x12, BST_SQUAT_F = 0x13, BST_SQUAT_B = 0x14,
    BST_SQUAT_RV = 0x15, BST_LANDING = 0x16, BST_LANDING_LIGHT = 0x17, BST_LANDING_ATTACK_AIR = 0x18,
    BST_LANDING_FALL_SPECIAL = 0x19, BST_ATTACK_AIR = 0x33, BST_PASS = 0x72, BST_ENTRY = 0x10E,
};

// --- the runtime (brawl_game.c, brawl_psa.c, brawl_status.c) --------------------------------------
Entity *brawl_spawn_fighter(World *w, CharId chr, s32 port, Vec3 pos, s32 facing);
Entity *brawl_spawn_fighter_at(World *w, CharId chr, s32 port, Vec3 pos, s32 facing, s32 slot);
// The spawn's init on an entity in place (a form waking up; its chr, port, position and facing set).
void brawl_fighter_reinit(World *w, Entity *e);
// Players with several bodies (brawl_players.c): GameModule.bodies; the down special's form swap (true:
// e handed the player over and is dormant now); the in-animation's end; e can swap now.
u32 brawl_bodies(s32 kind, SmBodySpec *out, u32 max);
bool brawl_form_exec(World *w, Entity *e);
void brawl_poke_ball(World *w, Entity *e, s32 at, s32 blank, s32 len);   // the Pokemon Trainer's ball: its effects and sounds (brawl_players.c)
bool brawl_form_terminate(World *w, Entity *e);
bool brawl_form_in_exec(World *w, Entity *e);
bool brawl_can_swap(World *w, const Entity *e);
Entity *brawl_ko_handover(World *w, Entity *e);   // a KO'd Pokemon's player goes on with the next Pokemon: its body (woken, set up), NULL if there is none
// Change status (ref: soStatusModuleImpl::changeStatus): exit, set, kinetic and situation from
// the status table, clear the per-action work, the uniq process's init, start the action
// script and run its first step, then check transitions again.
void brawl_change_status(World *w, Entity *e, s32 status);
void brawl_psa_run_fresh(World *w, Entity *e);   // a new subaction's frame-0 events, outside the fix position
void brawl_psa_step_loops(World *w, Entity *e);   // one step of the action's concurrent loops (Kirby's copy handover, brawl_ft_kirby_copy.c)
// A word of the fighter's uniq block (BrawlChar.ublk) as a float / an int.
f32 brawl_char_word_f(const World *w, const Entity *e, u32 word, u32 idx);
s32 brawl_char_word_i(const World *w, const Entity *e, u32 word, u32 idx);
// Change subaction (ref: soMotionModuleImpl::changeMotion): the animation from frame `frame`
// at `rate`, the main thread restarted.
void brawl_change_motion(World *w, Entity *e, s32 sub, f32 frame, f32 rate);
// One transition check with the input buffer (ref: soStatusModuleImpl::checkTransition).
bool brawl_check_transition(World *w, Entity *e);
// SOP_GAME handler (GameModule.script_flow).
u32 brawl_script_flow(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs);
// Values the scripts read.
f32 brawl_ic_basic_f(World *w, Entity *e, s32 ic);
s32 brawl_ic_basic_i(World *w, Entity *e, s32 ic);
// The literal arguments of a move's events as parameters (sm_param.h "move-level parameters"); callers test sm_param_on first.
void brawl_move_params(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs);

// --- mechanic rules (research/rules/knobs.md; sm_param.h "mechanic rules"): Brawl's side of a rule.* knob. With no pack and no
// edit every rule reads its sentinel and the code keeps Brawl's own behaviour; a rule that is a value of Brawl's data (the tech
// window, the ledge's frames, the hitstun-cancel frames) is answered inside the IC read (brawl_tune_i: a direct IC entry wins).
// The rule's value for Brawl: the World's edit, else the match's pack (both by the World, so a read outside a tick sees them too), else
// sm_param_f (the developer override, the default). Without an edit or a pack it is sm_param_f's few compares.
f32 brawl_rule_value(const World *w, u32 sym);
static inline bool brawl_tune_active(const World *w);
static inline f32 brawl_rule_f(const World *w, u32 sym)
{
    return brawl_tune_active(w) ? brawl_rule_value(w, sym) : sm_rule_f(sym, SM_PARAM_GAME_BRAWL, (u32)w->tick);
}
static inline s32 brawl_rule_i(const World *w, u32 sym, s32 native)
{
    f32 v = brawl_rule_f(w, sym);
    return v < 0.0F ? native : (s32)(v + 0.5F);
}
// The act-out rules (rule.act.*, the rhythm fight's mode; brawl_psa.c): a lag status left on a new input from its rule's frame through the
// situation's standard interrupt groups; with World.rules.turbo & 4 (Turbo-always) a common normal at any frame too. brawl_act_window: would a
// new input leave e's status now; brawl_act_cancels: how many did since the process began (statistics only).
bool brawl_act_window(const World *w, const Entity *e);
u32 brawl_act_cancels(void);
// The Melee-style air dodge (rule.airdodge.mode 2; brawl_status.c): Escape_Air's start, its frames, and its landing lag.
void brawl_rule_airdodge_init(World *w, Entity *e);
void brawl_rule_airdodge_exec(World *w, Entity *e);
s32 brawl_rule_status_redirect(World *w, Entity *e, s32 from, s32 to);   // a status change a rule turns into another
enum { BST_ESCAPE_AIR = 0x21, BST_FALL_SPECIAL = 0x10 };

// --- lab mode: parameters tuned by a commit or a pack (brawl_tune.c; sm_param.h key spaces SM_PK_BRAWL_*) --------------------------------
// The game's data is never written: a read that can be tuned asks for the value the data holds and gets back the committed one
// (World.params, then the match's pack) when there is one. The commits are in the World, so a rollback restores what every read sees.
// Every IC-Basic read goes through brawl_ic_basic_f / _i (a fighter's own: its attributes 3001.. / 23001.., its specials' constants 4000..
// / 24000..) or brawl_icf / brawl_ici (the common parameters, 2002.. / 3117.. / 22001.. / 23030..); a hitbox command's arguments are
// patched as its event runs (brawl_script_flow, brawl_art_script_flow). With nothing committed the cost is one test.
void brawl_tune_register(void);   // the key spaces for sm_param_commit and the pack files; idempotent
static inline bool brawl_tune_active(const World *w)
{
    const SmPack *pk = sim_ofc(w)->pack;
    return w->params.n || (pk && pk->n);
}
// The value of IC-Basic float / int `ic` for `owner` (a fighter's kind, or SM_PARAM_COMMON): `shipped` unless a commit or the pack holds it.
f32 brawl_tune_f(const World *w, u32 owner, s32 ic, f32 shipped);
s32 brawl_tune_i(const World *w, u32 owner, s32 ic, s32 shipped);
// The fighter's own constant 4000 + i (its specials' parameters: articles that read it from the owner), tuned and noted for the recorder.
f32 brawl_spf(const World *w, const BrawlChar *c, s32 i);
// A hitbox command's arguments with the committed values put in: `args` itself when nothing applies, else a copy in `buf` (cap words).
enum { BRAWL_TUNE_ARGS = 96 };
const u32 *brawl_tune_args(const World *w, const Entity *e, u32 op, const u32 *args, u32 nargs, u32 *buf);
// The frames a fighter's animation advances this tick from `frame` (its subaction's timing keys, SM_PK_BRAWL_TIME; brawl_tune.c "motion
// timing"): x->rate unless a commit or the pack times the subaction. The motion and the scripts that count its frames (the main, the
// "other", the gfx and sfx threads) all step by it, so they stay together.
f32 brawl_tune_motion_step(const World *w, const Entity *e, f32 frame);
static inline f32 brawl_motion_step(const World *w, const Entity *e, f32 frame)
{
    return brawl_tune_active(w) || sm_param_on ? brawl_tune_motion_step(w, e, frame) : brawl_cext(e)->rate;
}
// The earlier-hitbox shift of the fighter's subaction ("brawl.time.<subaction>.h", SM_PK_BRAWL_TIME; brawl_tune.c): how many animation frames
// before their own the main thread's hitbox events run (0: none; noted for the lab panel). Read only with a pack or an edit active.
f32 brawl_tune_hit_shift(const World *w, const Entity *e);
// The recorder's id of a move argument -> the commit key's index (SM_PK_BRAWL_MOVE), or 0xFFFFFFFF when lab mode has no edit for it. Whether an
// event's arguments are tunable (brawl_move_params marks them), and which slot an argument is, for the recorder.
u32 brawl_tune_move_key(u32 recorder_index);
// What the lab panel's editor needs for a picked key: the data's value, whether it is a whole number and the floor's range. False when it
// cannot say (a move argument whose event has not run with a commit on it: the recorder's last value is the shipped one then).
bool brawl_tune_shipped(const World *w, u32 key, u32 owner, f32 *ship, bool *whole, f32 *lo, f32 *hi);
u32 brawl_tune_move_recorder_index(u32 key_index);   // the inverse of brawl_tune_move_key
bool brawl_tune_hitbox_slot(u32 fc, u32 arg, u32 lane, u32 *pslot, bool *scalar);
// The Brawl fighters tab: a fighter in the match, and its tunable constants.
typedef struct BrawlTuneRow {
    const char *name;    // the field's name (a pack file's: brawl.attr.<field> or brawl.ic.<f|i><number>)
    const char *label;   // its description, or ""
    u32 key;             // SM_PK(...) of the commit
    bool is_int;
    f32 shipped, now;    // the data's value and what the sim reads now
} BrawlTuneRow;
bool brawl_tune_fighter(const World *w, const Entity *e, u32 *kind, const char **name);
u32 brawl_tune_rows(const World *w, const Entity *e, BrawlTuneRow *out, u32 cap);
// Work variables: `var` is the PSA variable word (mem << 28 | type << 24 | index).
s32 brawl_var_get_i(World *w, Entity *e, u32 var);
f32 brawl_var_get_f(World *w, Entity *e, u32 var);
void brawl_var_set_i(World *w, Entity *e, u32 var, s32 v);
void brawl_var_set_f(World *w, Entity *e, u32 var, f32 v);
// Requirement `req` with the args following it in a SOP_GAME op (pairs of type, value).
bool brawl_requirement(World *w, Entity *e, u32 req, const u32 *pairs, u32 npairs);
// The controller the requirements see (pad_view).
const BrawlPad *brawl_pad(const Entity *e);
// How many of the controller log's newest entries the transition check replays: the player's buffer option (SmInputOpts.buffer N:
// a press counts within the last N frames, the current one included, so N - 1 logged ones; 1 = no buffer), else Brawl's whole
// 10-frame log (claims brawl.input.buffer, brawl.input.buffer-length).
s32 brawl_buffer_entries(const World *w, const Entity *e);
// Whether the interrupt term at word pc of s reads the special button (brawl_psa.c).
// Requirement 0x2716 (falling and the stick flicked down: fast fall), brawl_status.c.
bool brawl_can_fastfall(World *w, Entity *e);
// rule.physics.delay 0's instant fast fall at the end of the fix position (brawl_status.c); nothing with Brawl's delay.
void brawl_rule_instant_fastfall(World *w, Entity *e);
// Bowser drawn as his shell alone (Visibility switch 1, group 1: ShellBodyM / ShellM, as Fall_Special's Model Changer shows it) through Whirling Fortress
// (brawl_ft_koopa.c). Render side.
bool brawl_koopa_shell(const World *w, const Entity *e);
// ref: ftKoopaTransactor::processUpdateSpecialNTransact: the Fire Breath's two fuels (LA-Floats 19, 20) for one frame; `breath` in the breath's status
void brawl_koopa_fuel(World *w, Entity *e, bool breath);
// ref: ftPokeLizardonTransactor::processUpdateTransact: the Flamethrower's fuels (LA-Floats 22, 23) for one frame
void brawl_lizardon_fuel(World *w, Entity *e, bool breath);
// Kirby's MouthN (where his copies' flames leave), -1 if his model has none
s32 brawl_kirby_mouth_node(const World *w, const Entity *e);
// ... and his HeadItmN (where the Ivysaur copy's seeds leave)
s32 brawl_kirby_head_item_node(const World *w, const Entity *e);
// A joint of a fighter's model by name (Kirby's copies: the nodes the donors' code names by number), -1 if none
s32 brawl_kirby_joint(const World *w, const Entity *e, const char *name);
