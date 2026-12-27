// melee_dyn.h — bone dynamics: the joints Melee moves with a spring chain instead of the
// animation (Fox's and Falco's tails, hair, capes; ftData.x2C).
//
// They matter to the sim because hurtboxes ride on them (Fox's tail capsule is on one). Each
// chain is a run of consecutive joints; a joint with dynamics on (FighterBone.flags_b0) takes no
// animation, no reset of its rotation and no blend, and once a frame (Fighter_procDynamics,
// outside hitlag) each link's direction is pulled toward the animated pose with stiffness,
// gravity, an angular velocity with damping, angle limits, the fighter's collider spheres and
// the floor, then written back as the joint's Euler rotation.
//
// ref: melee src/melee/lb/lb_00F9.c (lb_8000FD48 setup, lb_80011710 params, lb_8001044C step),
//      src/melee/ft/ftdynamics.c (ftCo_8009CF84, ftCo_8009CB40, ftCo_8009E7B4, ftCo_8009DD94),
//      src/melee/lb/lbvector.c (the quintic sin/cos the chain's matrices use).
// The wind of lb_804D63B0 (stage and item forces) is not modelled: no traced scenario has one.
#pragma once
#include "melee_skel.h"
#include "sm_anim.h"
#include "sm_types.h"

#define MELEE_DYN_SETS 10          // Ft_Dynamics_NumMax
#define MELEE_DYN_LINKS 32         // links over every chain of a fighter
#define MELEE_DYN_COLLIDERS 12     // Fighter.x1670 (ftColl_8007B320 asserts <= 11)
#define MELEE_DYN_OFF 0x100        // DynamicsDesc part index: the chain is animation-driven

// Static data (in MeleeChar): ftData.x2C.
typedef struct MeleeDynLinkDesc {  // lb_00F9_UnkDesc1Inner
    f32 stiff;                     // unk_0 -> unk_4C
    f32 conv;                      // unk_4 -> unk_50: snap back to the animated direction
    Vec3 rot;                      // unk_8 -> unk_58: the rest rotation of the "natural" direction
    f32 max_dev;                   // unk_18 -> unk_68
    f32 damp;                      // unk_34 -> unk_84
    f32 max_angle;                 // unk_38 -> unk_88: per-frame swing limit
} MeleeDynLinkDesc;

typedef struct MeleeDynSetDesc {   // BoneDynamicsDesc
    s16 joint;                     // first joint (Fighter.parts index)
    u8 count;                      // joints in the chain
    u8 link0;                      // its first entry in MeleeDynDesc.link
    f32 stiff_mul, grav;           // DynamicsDesc.pos.x, pos.z
} MeleeDynSetDesc;

typedef struct MeleeDynCollDesc {  // ftData_x38: a sphere the chain avoids
    s16 joint;
    Vec3 off;
    f32 radius;
} MeleeDynCollDesc;

typedef struct MeleeDynDesc {
    u8 nsets, ncoll, has_trees, nlinks;   // has_trees: ftData.x2C->x10 (per-animation chain trees)
    MeleeDynSetDesc set[MELEE_DYN_SETS];
    MeleeDynLinkDesc link[MELEE_DYN_LINKS];
    MeleeDynCollDesc coll[MELEE_DYN_COLLIDERS];
} MeleeDynDesc;

// Runtime (in MeleeExt): DynamicsData per link.
typedef struct MeleeDynLink {
    Vec3 pos;                      // unk_2C: the joint's world position the chain last saw
    Vec3 axis;                     // unk_38: angular velocity axis
    f32 angvel;                    // unk_44
    f32 length;                    // unk_48: distance to the next joint at setup
    f32 grav;                      // unk_8C: pos.z / length
    s8 dom;                        // unk_54: the next joint's dominant translation axis (-1 z, 0 x, 1 y)
    u8 _pad[3];
} MeleeDynLink;

// A wind (ref: lb/types.h lb_80011A50_t, the list lb_804D63B0): a force on every chain, from a
// point (kind 2: lb_800119DC, e.g. the reflector's hit) or over a box (kind 1: lb_80011A50),
// fading by `decay` a frame over `count` frames with a cosine pulse. The game keeps one list of 8
// for the match; the engine keeps each wind with the fighter that made it (MeleeDyn.wind) and
// adds them up newest first, as the list is ordered (claim melee.dyn.wind).
#define MELEE_DYN_WINDS 2
typedef struct MeleeWind {
    u8 kind;                       // x0: 0 = unused, 1 box, 2 point
    u8 prio;                       // x1
    u8 _pad[2];
    Vec3 pos;                      // x4: the point, or the box's force
    f32 box[4];                    // x10 left, x14 top, x18 right, x1C bottom
    f32 scale, decay;              // unk_scale, x24
    s32 count;                     // unk_count0 (-1: until removed)
    f32 angle_f;                   // unk_angle_float
    s32 angle_i;                   // unk_angle_int: frames so far
    u32 seq;                       // the order it was made in (the list's newest-first order)
} MeleeWind;

typedef struct MeleeDyn {
    MeleeWind wind[MELEE_DYN_WINDS];   // winds this fighter made (the game's list is global)
    u16 first[MELEE_DYN_SETS];     // dynamic_bone_sets[i].bone_id: first simulated link (0x100 off)
    u16 hurt_links[15];            // per hurtbox: the links its bone hangs from (their matrices are
                                   // brought up to date when the capsule's ends are computed)
    MeleeDynLink link[MELEE_DYN_LINKS];
    Vec3 seen[MELEE_DYN_LINKS];    // the joint's world position as its HSD matrix last had it (the
                                   // render at the end of a frame, or a hurt capsule's computation)
} MeleeDyn;

typedef struct World World;
typedef struct Entity Entity;
typedef struct DataArena DataArena;

// Parse ftData.x2C into the caller's arrays (melee_dyn_load's, or the render-side hair's larger ones):
// `set` MELEE_DYN_SETS entries, `link` max_links, `coll` MELEE_DYN_COLLIDERS. A chain past the link budget
// ends the list (raw_links still counts every chain's joints). x10: the per-animation first-link table.
typedef struct MeleeDynParse {
    MeleeDynSetDesc *set;
    MeleeDynLinkDesc *link;
    MeleeDynCollDesc *coll;
    u32 max_links;
    bool warn;                     // say so on stderr when a chain is over the budget
    u8 nsets, nlinks, ncoll;
    bool has_trees;
    u32 raw_links, x10;
} MeleeDynParse;
bool melee_dyn_parse(const DataArena *a, u32 x2c, MeleeDynParse *o);
// Load ftData.x2C (`x2c` its address, 0 = none).
void melee_dyn_load(const DataArena *a, u32 x2c, MeleeDynDesc *d);
// MatchAssets serialization of the descriptor (char_save).
typedef struct SmWriter SmWriter;
void melee_dyn_save(const MeleeDynDesc *d, SmWriter *wr);
// Spawn (ref: ftCo_8009CF84): build the chains from the current pose, dynamics on.
void melee_dyn_init(World *w, Entity *e);
// Motion change (ref: ftCo_8009E7B4): dynamics on or off by the animation's flags.
void melee_dyn_motion(World *w, Entity *e);
// Every chain animation-driven (ref: ftCo_8009E140(fp, 0): the frozen fighter, melee_ice.c).
void melee_dyn_off(World *w, Entity *e);
// Fighter_procDynamics (ref: ftCo_8009E0A8).
void melee_dyn_step(World *w, Entity *e);
// The end of the frame: the render sets up every joint's matrix (MeleeDyn.seen).
void melee_dyn_frame_end(World *w, Entity *e);
// Hurtbox `i`'s ends were just computed: the matrices of the links above it are current.
void melee_dyn_hurt_seen(World *w, Entity *e, u32 i);
// A point wind from `e` (ref: lb_00F9.c:lb_800119DC -> lb_800100B0).
void melee_dyn_wind_point(World *w, Entity *e, Vec3 pos, s32 count, f32 scale, f32 decay, f32 angle);
// The winds' frame (ref: lb_00F9.c:lb_800115F4, the stage's update at proc priority 4).
void melee_dyn_wind_update(World *w);

// Leg IK (ref: ft_0899.c:ft_80089B08, Fighter_procIK, priority 7 after procMap): on the ground, outside
// hitlag, the legs the script's op 0x34 named (MeleeExt.ik_flags bits 1 and 2, ftData.x58's joints) bend so
// the ankle follows the floor's height under it (lbBgFlash_80021410) and the foot turns to the floor's slope
// (lbBgFlash_80020E38). The game puts the joints' rotations straight back and keeps the matrices it made
// until something marks them dirty again (the next animation step, the root's translation in procMap, a
// motion change); here the pose keeps the IK's rotations and melee_leg_ik_restore puts the saved ones back
// at those points. Bit 4 turns TopN about x by the floor's angle (ftPartSetRotX: it stays).
void melee_leg_ik(World *w, Entity *e);
void melee_leg_ik_restore(Entity *e);

// The chain step on a caller's pose, for the render-side hair (melee_hair.c): `e` NULL, `pose` the
// caller's copy of the fighter's local joint poses, `lk` the runtime links of the set (`ld` its
// descriptors), `first` the first simulated link (ref: lb_00F9.c:lb_8001044C).
typedef struct MeleeDynCollider { Vec3 pos; f32 radius; } MeleeDynCollider;
void melee_dyn_chain(const World *w, const Entity *e, const Skeleton *sk, BonePose *pose, const MeleeDynSetDesc *s,
                     const MeleeDynLinkDesc *ld, MeleeDynLink *lk, u32 first, const MeleeDynCollider *coll, u32 ncoll,
                     bool ground_check, u32 first_active, bool winds);
// One chain's links from the pose's world matrices (ref: lb_8000FD48, lb_80011710): positions, lengths,
// gravity per length, the next joint's dominant axis.
void melee_dyn_set_init(const BonePose *pose, const MeleeMtx *m, const MeleeDynSetDesc *s, MeleeDynLink *lk);
// Whether any wind (melee_dyn_wind_point) is blowing.
bool melee_dyn_any_wind(const World *w);
