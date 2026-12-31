// sm_hit.h — the hit layer: hitboxes, hurtboxes, body and shield state, the hit log, detection
// and the resolution pipeline (ARCHITECTURE §2.2 Place/Grab/Detect/Resolve/Late, §2.8, §4.4).
//
// Everything here is data plus small shared algorithms. What differs per game is supplied by the
// game module's HitRules (sm_world.h):
//   - Place:   the game puts its hitboxes, hurtboxes and shield in world space (its own bones).
//   - Grab:    the game's grab search (grab boxes against grabbable hurtboxes) and its immediate
//              resolution, where the game does that (64, Melee).
//   - Detect:  hit_detect_victim runs the common algorithm for one victim: every other entity's
//              active hitboxes, filtered by the per-victim records, tested for clanks against the
//              victim's own hitboxes, then against its shield, then its hurtboxes. The order,
//              filters and geometry are HitDetect policy and hooks. Contacts are *logged*
//              (World.hitlog), never applied, so trades stay symmetric (ARCHITECTURE §0).
//   - Resolve: each entity runs its game's HitPipeline, an ordered list of stages (staling,
//              knockback, hitlag, hitstun, launch, shield, rebound, ...) over the log.
//   - Late:    anything the game does after resolution.
//
// All of it is sim state inside World: the boxes and records in Entity.hit, the log in
// World.hitlog, which also carries the resolution outcomes (damage, shield, rebound events) so
// traces can print what the game printed, in the game's order (probes/TRACE.md §2.1).
#pragma once
#include "sm_types.h"

#define SM_HITBOXES 8            // per entity (SSB64 and Melee use 4, Brawl 4..7, Smash 4 / Ultimate 8)
#define SM_HURTBOXES 20          // per entity (SSB64 up to 11, Melee up to 15, Ultimate up to 20: Ridley, Min Min)
#define SM_HIT_RECORDS 8         // victims remembered per hitbox (SSB64 4, Melee 12 at most in practice)
#define SM_STALE_MAX 10          // staleness queue (SSB64 5, Melee 10, Brawl/Ultimate 9)
#define SM_HIT_EVENTS 48         // hit-log entries per frame (contacts and outcomes)

// --- small 4x3 matrices (row-vector convention: rows 0-2 are the basis, row 3 the translation;
// p' = p.x*r0 + p.y*r1 + p.z*r2 + r3). SSB64's collision matrices use this form (gmcollision.c).
typedef struct Mat43 { f32 m[4][3]; } Mat43;
Vec3 mat43_apply(const Mat43 *m, Vec3 p);
// out = child expressed in parent's space: rows are child's rows mapped by parent (ref: ssb64
// gmcollision.c:func_ovl2_800ED490, with lhs = parent, rhs = child).
void mat43_mul(Mat43 *out, const Mat43 *parent, const Mat43 *child);
// Inverse by cofactors (ref: ssb64 gmcollision.c:gmCollisionSetInvertMatrix). False if singular.
bool mat43_invert(Mat43 *out, const Mat43 *m);
// Length of each basis row (the joint's world scale; ref: gmcollision.c:func_ovl2_800EDE5C).
Vec3 mat43_row_scale(const Mat43 *m);

// --- hitboxes -------------------------------------------------------------------------------
// Lifecycle. A script creates a hitbox NEW; Place gives it a position and makes it FIRST (tested
// at that point only, as nothing has swept yet); every later Place moves pos to pos_prev and it is
// SWEPT (tested as the volume swept from pos_prev to pos). ARCHITECTURE §2.8 "swept positions".
enum { SM_HB_OFF, SM_HB_NEW, SM_HB_FIRST, SM_HB_SWEPT };

enum { SM_SHAPE_SPHERE, SM_SHAPE_CAPSULE, SM_SHAPE_BOX };

enum {
    SM_HBF_GROUND = 1u << 0,         // may hit grounded targets
    SM_HBF_AIR = 1u << 1,            // may hit airborne targets
    SM_HBF_REBOUND = 1u << 2,        // a clank can send the owner into its rebound
    SM_HBF_CLANK = 1u << 3,          // takes part in hitbox-vs-hitbox clanks
    SM_HBF_REFLECTABLE = 1u << 4,
    SM_HBF_ABSORBABLE = 1u << 5,
    SM_HBF_SCALE_OFFSET = 1u << 6,   // the offset is in unscaled model units (SSB64 MakeAttackCollScaled)
    SM_HBF_NO_HITLAG = 1u << 7,
    SM_HBF_FLINCHLESS = 1u << 8,
    SM_HBF_DIRECT = 1u << 9,
    SM_HBF_GRAB = 1u << 10,          // a grab box: tested in Grab against grabbable hurtboxes only
    SM_HBF_NODE_SWEEP = 1u << 11,    // Brawl: its sweep starts at its node, not at the offset (R.O.B.'s Arm Rotor arms: special flags bit 4)
};

// Target kinds a hitbox may hit (Hitbox.target; 0 = the game's default set).
enum { SM_HBT_FIGHTER = 1, SM_HBT_ITEM = 2, SM_HBT_ARTICLE = 4, SM_HBT_STAGE = 8 };

// What a hitbox (and its group) has already done to one target. A target with a record that has
// any of these set is skipped by that hitbox until the record is cleared.
enum { SM_REC_HURT = 1, SM_REC_SHIELD = 2, SM_REC_REFLECT = 4, SM_REC_ABSORB = 8, SM_REC_CLANK = 16 };
typedef struct HitRecord {
    s8 victim;                       // entity index, -1 = empty
    u8 flags;                        // SM_REC_*
    u8 clank_group;                  // SM_REC_CLANK: the other hitbox's group
    u8 rehit;                        // frames until the record lapses (games with rehit rates); 0 = never
} HitRecord;

typedef struct Hitbox {
    u8 state, shape, group, element; // SM_HB_*, SM_SHAPE_*, hit group, the game's element id
    s16 bone, angle;                 // bone (-1 = world offset); angle in the game's degrees (361 = Sakurai)
    u32 flags;                       // SM_HBF_*
    Vec3 offset;                     // centre, bone-local
    Vec3 offset2;                    // SM_SHAPE_CAPSULE: second centre, bone-local
    f32 radius;
    f32 damage;                      // as it will be applied (games that stale at creation store it staled)
    f32 kbg, bkb, wkb;               // knockback growth, base, weight-set (0 = none)
    f32 shield_damage;               // added to damage on shields
    f32 hitlag_mul, sdi_mul;
    f32 trip;                        // trip chance (Brawl, Smash 4); 0 elsewhere
    u8 rehit;                        // frames between hits on the same target (0 = once per record)
    s8 facing;                       // facing restriction: 0 none, +1 forward, -1 backward (Brawl on)
    u8 target;                       // SM_HBT_* kinds of target it may hit (0 = the game's default)
    u8 part;                         // the game's hitbox part / priority slot (Ultimate), the lr kind (Brawl), else 0
    s32 move;                        // staleness identity: which move ...
    u32 instance;                    // ... and which use of it
    u32 game;                        // game-specific bits (SSB64: sound kind and level)
    u32 sound;                       // the hit's sound as its game encodes it (cosmetic: never read by the
                                     // rules; Smash 4: level | type << 8, Ultimate: attr | level << 8).
                                     // Kept apart from `element`, which is the game's element id
    Vec3 pos, pos_prev;              // world centres tested this frame (Place)
    HitRecord rec[SM_HIT_RECORDS];
} Hitbox;

// --- hurtboxes and body state --------------------------------------------------------------
// Hurtbox and body states. The order is SSB64's GMHitStatus (and Melee's body states + 1):
// a larger value protects more. NONE marks an unused slot.
enum { SM_HURT_NONE, SM_HURT_NORMAL, SM_HURT_INVINCIBLE, SM_HURT_INTANGIBLE };
enum { SM_HURTF_GRABBABLE = 1 };

typedef struct Hurtbox {
    u8 state, shape, placement, flags;  // SM_HURT_*, SM_SHAPE_*, low/mid/high (reaction choice), SM_HURTF_*
    s16 bone;
    u8 _pad[2];                      // explicit padding: always zero (sm_entity.h)
    Vec3 a;                          // SM_SHAPE_BOX: centre offset in bone space; capsule: first end
    Vec3 b;                          // SM_SHAPE_BOX: half extents in bone space; capsule: second end
    f32 radius;                      // capsule radius
    Vec3 pos;                        // world position of the bone (Place; traces and capsule tests)
    Vec3 wa, wb;                     // SM_SHAPE_CAPSULE: the ends in world space, when the game's Place
                                     // computes them (Brawl); zero otherwise
    Vec3 pwa, pwb;                   // ... as the Place before left them (Brawl: the Ice Climbers' blows meet a victim so, claim brawl.popo.hit-pose)
} Hurtbox;

typedef struct HitBody {
    u8 state;                        // fighter-wide SM_HURT_* set by scripts and states
    u8 timed;                        // from the timers: SM_HURT_INTANGIBLE, _INVINCIBLE or _NORMAL
    u8 nhurt;                        // hurtbox slots in use
    u8 _pad;
    s32 intangible, invincible;      // frames left of timed intangibility / invincibility
} HitBody;

typedef struct ShieldState {
    u8 active;
    u8 counter;                      // Ultimate: a counter's own shield (Marth's Counter: ShieldModule type 0) is up; pos / radius are its sphere (not `active`: the trace's shield stays off)
    u8 _pad[2];
    f32 health;                      // the game's units
    f32 size;                        // what the game stores (a radius or a scale)
    Vec3 pos;                        // world centre (Place)
    f32 radius;                      // world radius (Place)
} ShieldState;

// A reflect or absorb volume (the projectile interface, sm_article.h): a sphere on a bone, in the
// shared terms every game's reflector maps to (SSB64 FTSpecialColl, Melee ReflectDesc / AbsorbDesc,
// Brawl/Smash 4/Ultimate reflector and absorber shields). Games place it in their Place phase.
enum { SM_RFL_REFLECT = 1, SM_RFL_ABSORB = 2 };
typedef struct Reflector {
    u8 mode;                         // SM_RFL_* (0 = off)
    u8 keep_owner;                   // a reflect leaves the article with its owner (Melee ReflectDesc.x20)
    s16 bone;                        // the bone it follows (the game's index)
    Vec3 offset;                     // centre, bone-local
    f32 radius;
    Vec3 pos;                        // world centre as last placed
    f32 dmg_mul, speed_mul;          // applied to what it reflects
    s32 max_damage;                  // the strongest hitbox it turns (game units); 0 = no limit
} Reflector;

typedef struct StaleEntry { s32 move; u32 instance; } StaleEntry;
typedef struct StaleQueue {
    StaleEntry e[SM_STALE_MAX];
    u8 next;                         // slot written next
    u8 _pad[3];
} StaleQueue;

// An entity's hit component (ARCHITECTURE §2.1 Attacks + Hurt + Shield + Damage staleness).
typedef struct Hits {
    Hitbox hb[SM_HITBOXES];
    Hurtbox hurt[SM_HURTBOXES];
    HitBody body;
    ShieldState shield;
    Reflector reflect;
    StaleQueue stale;
} Hits;

// --- the hit log ------------------------------------------------------------------------------
// One frame's contacts (logged by Detect and Grab) and outcomes (logged by Resolve and by states
// that launch, e.g. throws), in the order the game produces them. Cleared at the start of a step.
enum {
    SM_HEV_HIT, SM_HEV_SHIELD, SM_HEV_CLANK, SM_HEV_GRAB, SM_HEV_REFLECT, SM_HEV_ABSORB,   // contacts
    SM_HEV_DAMAGE, SM_HEV_SHIELD_RESOLVE, SM_HEV_SHIELD_PUSH, SM_HEV_REBOUND,              // outcomes
};
enum { SM_HSRC_HIT, SM_HSRC_THROW };
#define SM_HEV_IS_CONTACT(k) ((k) <= SM_HEV_ABSORB)

typedef struct HitEvent {
    u8 kind;                         // SM_HEV_*
    s8 attacker, victim;             // entity indices, -1 = none
    s8 hitbox;                       // the attacker's hitbox slot
    s8 other;                        // HIT: hurtbox slot; CLANK: the victim's hitbox slot
    u8 source;                       // DAMAGE: SM_HSRC_*
    s16 angle;                       // DAMAGE: the hitbox angle as the game stores it
    s8 owner;                        // the fighter entity the attacker is credited to (itself, or an
                                     // article's owner: article_credit), set by hitlog_add; -1 none
    s8 xg;                           // a contact across the boundary (sm_xhit.h): its XHit in World.xhits
                                     // (the attacker's side of it), -1 a native contact
    u8 mute;                         // HIT: a contact the victim ignores (Ultimate: an invincible body) -- the attacker still stops, nothing else follows and no trace event
    u8 _pad;
    f32 damage;                      // contact: the hitbox's damage; DAMAGE: percent added
    f32 knockback, launch_angle;     // DAMAGE
    s32 hitlag, hitlag_attacker, hitstun;   // -1 = not applicable
    Vec2 launch;                     // DAMAGE: launch velocity
    s32 game[8];                     // game-specific fields for traces (the game's `x`)
} HitEvent;

typedef struct HitLog {
    u32 n;
    u8 overflow;
    u8 _pad[3];
    HitEvent ev[SM_HIT_EVENTS];
} HitLog;

typedef struct World World;
typedef struct Entity Entity;

// Append an event (returns it zeroed with the fields -1 where -1 means "none"), or NULL when the
// log is full (the overflow flag is set).
HitEvent *hitlog_add(World *w, u8 kind, s8 attacker, s8 victim);

// --- hitbox helpers ---------------------------------------------------------------------------
// Clear a hitbox's records.
void hitbox_clear_records(Hitbox *hb);
// Activate slot `id` in `group` (a script's "create hitbox"). An inactive slot, or one in another
// group, starts NEW; its records are copied from an active hitbox of the same group, else
// cleared (SSB64 ftMainParseMotionEvent MakeAttackColl, Melee ftAction_8007121C). Returns true if
// the slot (re)started. The caller then fills in the shape and properties.
bool hitbox_activate(Hits *h, u32 id, u8 group);
// Refresh: restart NEW with cleared records (SSB64 RefreshAttackCollID).
void hitbox_refresh(Hitbox *hb);
void hitbox_clear_all(Hits *h);
// The record a hitbox holds for `victim`, or NULL.
const HitRecord *hitbox_record(const Hitbox *hb, s8 victim);
// Whether a hitbox's records let it touch `victim` (no hurt/shield/reflect/absorb/clank record).
bool hitbox_may_hit(const Hitbox *hb, s8 victim);
// Record an interaction for every active hitbox of `group`: find or add the victim's record (a
// full list overwrites slot 0, as SSB64 does) and set `flag` (for SM_REC_CLANK, also the other
// group). `nrec` is how many records the game keeps (<= SM_HIT_RECORDS).
void hitbox_record_group(Hits *h, u8 group, s8 victim, u8 flag, u8 clank_group, u32 nrec);
// Rehit timers: a record whose timer runs out is cleared, so the hitbox may hit that target again
// (Hitbox.rehit; games with multi-hit rates call this once per frame).
void hitbox_tick_records(Hits *h);

// --- geometry (shared shape tests) --------------------------------------------------------------
// A (swept) sphere against a box in a joint's space: the segment from pos_prev to pos (or the
// point pos when !swept), in world space, is taken into the joint's space by `inv` (the joint's
// inverse world matrix), less `offset`; the box's half extents grow by radius / the joint's world
// scale per axis; the segment is clipped against it. The capsule is thus approximated by the
// segment against an inflated box with square corners. ref: ssb64 gmcollision.c:gmCollisionTestRectangle.
bool hit_test_box(const Mat43 *inv, Vec3 joint_scale, Vec3 pos, Vec3 pos_prev, bool swept, f32 radius, Vec3 offset,
                  Vec3 half);
// A (swept) sphere against an ellipsoid in a joint's space (semi-axes `size` grown by radius /
// joint scale), same conventions. ref: ssb64 gmcollision.c:gmCollisionTestSphere (angle output unused).
bool hit_test_ellipsoid(const Mat43 *inv, Vec3 joint_scale, Vec3 pos, Vec3 pos_prev, bool swept, f32 radius,
                        Vec3 offset, Vec3 size);
// Two swept spheres (capsules), in world space: true if the segments come within ra + rb.
// The shape pair Melee and later games use (hitbox capsules against hurtbox capsules).
bool hit_test_capsules(Vec3 a0, Vec3 a1, f32 ra, Vec3 b0, Vec3 b1, f32 rb);
// The squared distance between the two segments (what hit_test_capsules compares with (ra + rb)^2).
f32 hit_capsule_dist2(Vec3 a0, Vec3 a1, Vec3 b0, Vec3 b1);

// --- detection ----------------------------------------------------------------------------------
typedef struct HitDetect {
    u8 records;                      // records the game keeps per hitbox (<= SM_HIT_RECORDS)
    u8 clank;                        // hitboxes of two fighters can clank
    u8 clank_grounded_only;          // ... only when both are grounded (SSB64, Melee)
    u8 clank_later_only;             // each pair is tested once, from the victim later in list order (SSB64)
    // Hooks. NULL = the default noted.
    // May `atk` hit `vic` at all this frame (teams, grab partners, throws)? Default: yes.
    bool (*can_target)(World *w, const Entity *atk, const Entity *vic);
    // Does this hitbox apply to this target's situation? Default: SM_HBF_GROUND / SM_HBF_AIR.
    bool (*hitbox_applies)(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic);
    // Coarse cull after clanks (SSB64 hit_detect_range). Default: yes.
    bool (*in_range)(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic);
    // Shape tests. test_clank NULL disables clanks.
    bool (*test_clank)(World *w, const Entity *a, const Hitbox *ha, const Entity *b, const Hitbox *hb);
    bool (*test_shield)(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic);
    bool (*test_hurt)(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic, const Hurtbox *hu);
    // A pair that passes test_hurt but is "weak" (Ultimate: overlap under 0.1) connects only when no strong pair of the attacker's hitboxes does. NULL = no such rule.
    bool (*weak)(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic, const Hurtbox *hu);
    // A clank between `other`'s hitbox ho (the attacker) and `self`'s hitbox hs (the victim's):
    // decide who stops, record it (hitbox_record_group, SM_REC_CLANK) and log it. A hitbox whose
    // group got a record for the other entity no longer tests it this frame.
    void (*on_clank)(World *w, Entity *other, u32 ho, Entity *self, u32 hs);
    // Contacts: record and log. The defaults record SM_REC_SHIELD / SM_REC_HURT for the hitbox's
    // group and log SM_HEV_SHIELD / SM_HEV_HIT.
    void (*on_shield)(World *w, Entity *atk, u32 hb, Entity *vic);
    void (*on_hurt)(World *w, Entity *atk, u32 hb, Entity *vic, u32 hurt);
    // Whether the victim's body lets hurtboxes be tested (default: body state and timed state
    // are not SM_HURT_INTANGIBLE) and whether its shield is up (default: shield.active).
    bool (*hurt_open)(World *w, const Entity *vic);
    bool (*shield_up)(World *w, const Entity *vic);
} HitDetect;

// Test every other entity's hitboxes against `vic` (ARCHITECTURE §2.8), in entity order:
// per attacker, the candidate hitboxes (active, not grab boxes, applicable, no record for vic);
// clanks with vic's own candidates (policy); the range cull; the shield; then each candidate
// against vic's hurtboxes in slot order, stopping at the first that connects. Every contact goes
// through the hooks, which record and log it.
void hit_detect_victim(World *w, Entity *vic, const HitDetect *d);
// An article or item of another body of fighter vic's player (its owner chain's body, asleep or on the other side of a split: a
// split's twin, a to-the-beat match's last fighter; research/crossgame.md §18.16): it never hits vic. A partner in play beside it
// (the Ice Climbers) is its game's own rule. hit_detect_victim passes it by; a game's
// own article detection asks it beside its owner rule.
bool hit_other_body_object(World *w, const Entity *obj, const Entity *vic);
// Default contact handlers (usable from game hooks).
void hit_default_on_shield(World *w, Entity *atk, u32 hb, Entity *vic, u32 nrec);
void hit_default_on_hurt(World *w, Entity *atk, u32 hb, Entity *vic, u32 hurt, u32 nrec);

// --- resolution ---------------------------------------------------------------------------------
// One entity's resolution this frame: scratch that the stages share, rebuilt every Resolve (not
// sim state). hit_gather fills the common part from the log; stages refine it and act.
typedef struct HitCtx {
    // as victim
    u32 nhits;                       // SM_HEV_HIT contacts on this entity
    f32 damage_total, damage_max;    // summed / largest contact damage
    s32 first_hit;                   // log index of the first hit, -1
    // as a shielding target
    u32 nshield;
    f32 shield_total, shield_max;    // damage + shield_damage summed; largest damage
    s32 first_shield;
    // as attacker
    u32 nconnect;                    // this entity's hitboxes hit someone
    f32 attack_max;                  // largest damage dealt
    f32 push_max;                    // largest damage of a hitbox stopped by a shield or a clank
    u32 nclank;
    // outcome
    f32 knockback, hitlag_mul;
    s32 hitlag;                      // frames to set (-1 = none)
    u8 game[128];                    // the game's own scratch
} HitCtx;

typedef void (*HitStage)(World *w, Entity *e, HitCtx *c);
typedef struct HitPipeline {
    const HitStage *stage;           // run in order
    u32 n;
} HitPipeline;

// The common gather: counts, sums and maxima of this entity's contacts in the log.
void hit_gather(World *w, Entity *e, HitCtx *c);
// For a game that applies "the first contact in the log" of several on one victim (the lower port's,
// as the log is in attacker order): the log index of the contact of `kind` on `victim` from `from`
// on (with a hitbox slot, if `with_hitbox`) that it takes. The first, or under the tiebreak rule
// (sm_world.h, SM_TIE_TRAJECTORY) the first contact of whichever attacker wins the draw. -1: none.
s32 hit_first_contact(const World *w, s32 victim, u8 kind, u32 from, bool with_hitbox);
// Run a pipeline for one entity: zero the context, then each stage in order.
void hit_resolve(World *w, Entity *e, const HitPipeline *p);

// --- shared formulas (each game states its own rounding; these are the family's common shape) ---
// Knockback, the formula family every game shares (ARCHITECTURE §0), evaluated in SSB64's order:
//   wkb == 0: (((p*c_p + p*d*c_pd) * wf * c_w + c_add) * kbg*0.01 + bkb)
//   wkb != 0: (((1 + wkb*c_wkb) * wf * c_w + c_add) * kbg*0.01 + bkb)
// then * mul. p = the victim's percent after the hit (the game says which), d = damage, wf = the
// weight factor the game derives (SSB64: the attribute as a multiplier; Melee on: 200/(w+100)).
typedef struct KnockbackParams { f32 c_p, c_pd, c_w, c_add, c_wkb, cap; } KnockbackParams;
// Staleness: the multiplier for (move, instance) from a queue, SSB64's lookup (the newest entries
// first; the current instance is skipped once; the first earlier use of the move decides). `table`
// has `n` factors by recency; no use gives 1.
f32 hit_stale_factor(const StaleQueue *q, u32 qlen, s32 move, u32 instance, const f32 *table, u32 n, s32 none);
// Push (move, instance) unless it is already queued (SSB64 ftParamUpdateStaleQueue).
void hit_stale_push(StaleQueue *q, u32 qlen, s32 move, u32 instance);

// --- the game's hit rules (GameModule.hit) ----------------------------------------------------------
// The phases world_step runs after Collide, each over every entity (by entity order) before the
// next starts. Any hook may be NULL. Entities of games without HitRules skip them all.
typedef struct HitRules {
    void (*place)(World *w, Entity *e);      // Place: bones, then hitbox/hurtbox/shield positions
    void (*grab)(World *w, Entity *e);       // Grab: grab search and its immediate resolution
    void (*detect)(World *w, Entity *e);     // Detect: this entity as the victim (hit_detect_victim)
    HitPipeline resolve;                     // Resolve: this entity's pipeline over the log
    void (*late)(World *w, Entity *e);       // Late: after resolution
} HitRules;
