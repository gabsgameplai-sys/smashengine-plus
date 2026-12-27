// sm_article.h — projectiles and articles on the core entity layer: the shared projectile interface
// (ARCHITECTURE §2.1 "Projectile interface").
//
// Every game's projectiles and articles (SSB64 weapons, Melee items, Brawl/Smash 4/Ultimate
// articles) are entities of kind SM_KIND_ARTICLE spawned with article_spawn. What the games share
// is here, so the frontend and a future cross-game layer can handle any game's projectile without
// knowing its game:
//   - Entity.art (Article): the game's kind and trace id, the shared behaviour flags (SM_ARTF_*),
//     who spawned it and which fighter its hits are credited to, its life timer and hitlag, and
//     this frame's interaction outcomes (SM_AOUT_*).
//   - Entity.link.owner: who it belongs to now. A reflect hands it over (article_hand_over): the
//     owner and the credit become the reflector's, the spawner stays.
//   - Hits.reflect (sm_hit.h, Reflector): a fighter's reflect / absorb volume in shared terms.
//   - HitEvent.owner (sm_hit.h): every logged contact carries the fighter its attacker is credited
//     to at the time, so KO and damage credit survive the article (a laser ends on its hit).
//   - GameModule.article (ArticleRules): the owning game's entry points for interactions another
//     game (or the core) detects: reflect, absorb, clank, and its own destroy path.
// Physics, stage collision, hitbox placement and each game's own interaction order stay in the
// owning game's module, which runs its articles through the same phases as its fighters (world_step
// dispatches by Entity.game). Detection logs and records; the article's game applies the outcome in
// its Resolve (ARCHITECTURE §2.2), so trades stay symmetric.
//
// Rollback: all of it is POD inside the entity (handles are slot | generation << 8, World.link), so
// a snapshot carries it and a stale handle to a despawned article no longer resolves.
#pragma once
#include "sm_types.h"

typedef struct World World;
typedef struct Entity Entity;
typedef struct GameModule GameModule;
typedef s32 EntityHandle;

// Shared behaviour flags (Article.flags). Each game maps its own onto these when it spawns an
// article or changes its state (ARCHITECTURE §2.1 has the per-game table). Hitbox-level
// properties (reflectable, absorbable, clank) are also on the hitboxes (SM_HBF_*), where the games
// that decide them per hitbox keep them; article_hitbox_flags() ORs them in.
enum {
    SM_ARTF_PROJECTILE = 1u << 0,     // a projectile: flies, hits and ends (not a held or placed article)
    SM_ARTF_REFLECTABLE = 1u << 1,    // a reflector turns it round and takes it over
    SM_ARTF_ABSORBABLE = 1u << 2,     // energy: an absorber eats it (heals, stores)
    SM_ARTF_SHIELDABLE = 1u << 3,     // a shield stops it (else it passes through shields)
    SM_ARTF_SHIELD_BOUNCE = 1u << 4,  // a shield deflects it instead of ending it (SSB64 hop, Melee bounce)
    SM_ARTF_CLANK_FIGHTER = 1u << 5,  // its hitboxes meet fighters' hitboxes (clank / cancel)
    SM_ARTF_CLANK_ARTICLE = 1u << 6,  // its hitboxes meet other articles' hitboxes (projectile vs projectile)
    SM_ARTF_PIERCE = 1u << 7,         // hitting a fighter doesn't end it
    SM_ARTF_STAGE_END = 1u << 8,      // touching the stage ends it
    SM_ARTF_FIGHTER_HITLAG = 1u << 9, // it takes hitlag from its hits (else it flies on)
};

// This frame's interactions (Article.outcome): set when Detect records them, read and cleared by
// the owning game's Resolve.
enum {
    SM_AOUT_HIT = 1u << 0,            // hurt a fighter (or an article with hurtboxes)
    SM_AOUT_SHIELD = 1u << 1,         // stopped by a shield
    SM_AOUT_BOUNCE = 1u << 2,         // deflected by a shield
    SM_AOUT_CLANK = 1u << 3,          // met another hitbox
    SM_AOUT_REFLECT = 1u << 4,        // reflected (Article.by: the reflector)
    SM_AOUT_ABSORB = 1u << 5,         // absorbed (Article.by: the absorber)
    SM_AOUT_STAGE = 1u << 6,          // touched the stage
    SM_AOUT_KEEP_OWNER = 1u << 7,     // with SM_AOUT_REFLECT: the reflector doesn't take it over
};

typedef struct Article {
    s32 kind;                         // the game's own kind (SSB64 nWPKind, Melee ItemKind, ...)
    u32 id;                           // the game's own id in traces (Melee Item.x1C); Link.serial is the core's
    u32 flags;                        // SM_ARTF_*
    u32 outcome;                      // SM_AOUT_* this frame
    EntityHandle spawner;             // the entity that spawned it, kept through reflects
    EntityHandle by;                  // SM_AOUT_REFLECT / ABSORB: the reflector or absorber
    s8 credit;                        // fighter entity credited for its hits (the owner's, as of the last handover); -1
    u8 reflects;                      // times it changed hands (saturates)
    u8 _pad[2];
    f32 life;                         // life timer in the game's units (frames); 0 when the game doesn't keep one
    f32 hitlag;                       // hitlag frames left
    f32 dmg_mul, speed_mul;           // SM_AOUT_REFLECT: the reflector's multipliers (Reflector)
} Article;

// A reflector's parameters as the article's game receives them (from any game's Reflector).
typedef struct ReflectParams {
    f32 dmg_mul, speed_mul;           // the reflector's multipliers
    f32 dir;                          // the side it now flies to: +1 right, -1 left (from the reflector's position)
    u8 keep_owner;                    // the reflect doesn't take it over
    u8 _pad[3];
} ReflectParams;

// The owning game's entry points (GameModule.article). Any may be NULL (the interaction then does
// nothing). Called during Detect: they record (Article.outcome and the game's own state) and the
// game applies the outcome in its Resolve, in its own order.
typedef struct ArticleRules {
    // End it now through the game's destroy path (its kind's destroyed callback, then world_despawn).
    void (*destroy)(World *w, Entity *a);
    // Its hitbox `hb` met a reflector (`by`, any game's): record the reflect in the game's own terms.
    // article_reflect has checked the flags and recorded the shared part (Article.outcome / by).
    void (*reflect)(World *w, Entity *a, u32 hb, Entity *by, const ReflectParams *p);
    // Its hitbox `hb` met an absorber (`by`): record the absorb.
    void (*absorb)(World *w, Entity *a, u32 hb, Entity *by);
    // Its hitbox `hb` met `other`'s hitbox `ohb` (a fighter's or another article's, any game's):
    // record the clank for this side (the other side records its own).
    void (*clank)(World *w, Entity *a, u32 hb, Entity *other, u32 ohb);
} ArticleRules;

// --- spawning and ownership ---------------------------------------------------------------------
// A new article of game `g` in the first free slot (world_spawn), owned by `owner` (NULL: none):
// Link.owner and the spawner are its handle, the credit is the fighter at the end of its owner
// chain. NULL when the match's entity cap is reached.
Entity *article_spawn(World *w, const GameModule *g, const Entity *owner, s32 kind, u32 id, u32 flags);
// The article now belongs to `to` (a reflect): Link.owner and the credit become `to`'s; the spawner
// stays; reflects counts it.
void article_hand_over(World *w, Entity *a, const Entity *to);
// Resolve: a recorded reflect (SM_AOUT_REFLECT) hands the article to Article.by unless
// SM_AOUT_KEEP_OWNER; true when it changed hands. The owning game calls it where its resolution
// takes the reflect (Melee Item_80269F14, SSB64 wpProcessProcWeaponMain).
bool article_take_reflect(World *w, Entity *a);
// The entity that owns it now (Link.owner resolved), NULL when none or despawned.
Entity *article_owner(World *w, const Entity *a);
// The fighter entity credited for e's hits: a fighter is its own; an article its Article.credit
// (still valid after its owner is gone); -1 none.
s32 article_credit(const World *w, s32 entity);
// The port credited (the credited fighter's port), -1 none.
s32 article_credit_port(const World *w, s32 entity);

// --- properties -----------------------------------------------------------------------------------
// The shared flags with its active hitboxes' reflectable / absorbable / clank bits folded in.
u32 article_flags(const Entity *a);
// Count down the life timer by one frame; true when it ran out.
bool article_tick_life(Entity *a);

// --- interactions (for code that detects across games: the cross-game layer, the core) ----------
// `a`'s hitbox `hb` met `by`'s reflector (Hits.reflect): if the hitbox is reflectable and within the
// reflector's max damage, record the reflect (SM_AOUT_REFLECT, Article.by and the multipliers) and
// call its game's ArticleRules.reflect; the game's Resolve takes it (article_take_reflect). Returns
// false when it isn't reflected (the caller goes on to test the rest).
bool article_reflect(World *w, Entity *a, u32 hb, Entity *by);
// The same for an absorber.
bool article_absorb(World *w, Entity *a, u32 hb, Entity *by);
// The same, for an absorber its own game found (XgRules.test_reflect: one that isn't the shared Reflector, Melee's).
bool article_absorb_met(World *w, Entity *a, u32 hb, Entity *by);
// Projectile against projectile: every pair of articles with active hitboxes, in spawn order
// (Link.serial), whose owners' credits differ; `meet` tests and records each pair's hitboxes (NULL
// test: capsules, hit_test_capsules on pos_prev..pos). A game uses it with its own policy; the
// cross-game layer with the pair's games' ArticleRules.clank.
typedef struct ArticleMeetPolicy {
    bool (*may_meet)(World *w, const Entity *a, u32 ha, const Entity *b, u32 hb);   // NULL: both clank-capable
    bool (*test)(World *w, const Entity *a, u32 ha, const Entity *b, u32 hb);       // NULL: capsules
    void (*meet)(World *w, Entity *a, u32 ha, Entity *b, u32 hb);                  // NULL: both games' clank
} ArticleMeetPolicy;
void article_detect_articles(World *w, const ArticleMeetPolicy *p);
