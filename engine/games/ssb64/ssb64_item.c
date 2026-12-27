// ssb64_item.c — SSB64's common items (ssb64_item.h). The decomp is the specification (`// ref:`).
#include "ssb64_item.h"

#include <stdio.h>
#include <string.h>

#include "sm_be.h"
#include "sm_start.h"
#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_sound.h"
#include "ssb64_stage.h"
#include "ssb64_states.h"

static const DataArena *arena(const World *w) { return world_data(w, SM_GAME_SSB64); }

// ref: itdef.h
#define ITEM_PICKUP_WAIT_DEFAULT 1400
#define ITEM_DESPAWN_FLASH_BEGIN 180   // ITEM_DESPAWN_FLASH_BEGIN_DEFAULT
#define ITEM_LANDING_DESPAWN_CHECK 1
#define ITEM_LANDING_NUM_MAX 2
#define ITEM_THROW_NUM_MAX 4
#define ITEM_THROW_DESPAWN_RANDOM 4
#define ITEM_ALLOC_MAX 16
#define ITEM_PORT_DEFAULT 4
#define ITEM_SPIN_SPEED_COMMON F_CST_DTOR32(18.0F)
#define ITEM_SPIN_SPEED_APPEAR_SLOW F_CLC_DTOR32(10.0F)
#define ITEM_SPIN_SPEED_APPEAR_FAST F_CST_DTOR32(16.0F)
#define ITEM_SPIN_SPEED_SMASH_THROW F_CST_DTOR32(-21.0F)
#define ITEM_SPIN_SPEED_NORMAL_THROW F_CLC_DTOR32(-10.0F)
#define ITEM_MAIN_MASK (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL)   // MAP_FLAG_MAIN_MASK
#define PERCENT_DAMAGE_MAX 999                                                         // GMCOMMON_PERCENT_DAMAGE_MAX
enum { ATK_OFF, ATK_NEW };
enum { WEIGHT_HEAVY, WEIGHT_LIGHT };   // ITStruct.weight
// (ref: src/it/itdef.h nITType: Damage, Swing, Shoot, Throw, Touch, Consume, Fighter; ssb64_item.h SSB64_ITTYPE_*)
enum { TYPE_CONSUME = SSB64_ITTYPE_CONSUME, TYPE_TOUCH = SSB64_ITTYPE_TOUCH };
// ref: itvars.h
#define ITBOX_HEALTH_MAX 15
#define ITBOX_EXPLODE_FRAME_END 8
#define ITTARU_HEALTH_MAX 10
#define ITTARU_EXPLODE_LIFETIME 8
#define ITTARU_LIFETIME 360
#define ITTARU_DESPAWN_FLASH_START 60
#define ITTARU_MUL_VEL_X 1.4F
#define ITTARU_VEL_MIN 0.1F
#define ITTARU_ROLL_ROTATE_MUL 0.0045F
#define ITCAPSULE_EXPLODE_FRAME_END 6
#define ITEGG_EXPLODE_EFFECT_WAIT 8
#define ITTOMATO_DAMAGE_HEAL 100
#define ITHEART_DAMAGE_HEAL 999
#define ITSTARROD_AMMO_MAX 20
#define ITLGUN_AMMO_MAX 16
#define ITGSHELL_LIFETIME 240
#define ITGSHELL_HEALTH_MAX 4
#define ITGSHELL_EFFECT_SPAWN_INT 8
#define ITGSHELL_DAMAGE_ALL_WAIT 32
#define ITGSHELL_CLAMP_VEL_X 90.0F
#define ITGSHELL_REBOUND_MUL_X 0.125F
#define ITGSHELL_REBOUND_VEL_Y 38.0F
#define ITGSHELL_STOP_VEL_X 12.0F
#define ITGSHELL_DAMAGE_MUL_NORMAL 8.0F
#define ITGSHELL_DAMAGE_MUL_ADD 3.0F
#define ITRSHELL_INTERACT_MAX 24
#define ITRSHELL_LIFETIME 480
#define ITRSHELL_HEALTH_MAX 4
#define ITRSHELL_EFFECT_SPAWN_INT 8
#define ITRSHELL_DAMAGE_ALL_WAIT 16
#define ITRSHELL_CLAMP_VEL_X 70.0F
#define ITRSHELL_CLAMP_AIR_X 90.0F
#define ITRSHELL_HIT_INITVEL_X 8.0F
#define ITRSHELL_MUL_VEL_X 1.2F
#define ITRSHELL_STOP_VEL_X 8.0F
#define ITRSHELL_ADD_VEL_X 60.0F
#define ITRSHELL_RECOIL_VEL_X (-8.0F)
#define ITRSHELL_RECOIL_MUL_X 0.7F
#define ITRSHELL_DAMAGE_MUL_NORMAL 10.0F
#define ITFFLOWER_AMMO_MAX 60
#define ITBOMBHEI_EXPLODE_LIFETIME 6
#define ITBOMBHEI_WALK_WAIT 180
#define ITBOMBHEI_FLASH_WAIT 480
#define ITBOMBHEI_SMOKE_WAIT 4
#define ITBOMBHEI_EXPLODE_WAIT 90
#define ITBOMBHEI_WALK_VEL_X 24.0F
#define ITBOMBHEI_EXPLODE_SCALE 1.4F
#define ITMSBOMB_EXPLODE_LIFETIME 16
#define ITHAMMER_TIME 720
#define ITSTAR_BGM_DURATION 10
#define ITSTAR_INVINCIBLE_TIME 600
#define ITSTAR_WARN_BEGIN_FRAME (ITSTAR_INVINCIBLE_TIME - 480)
#define ITSTAR_INTERACT_DELAY 16
#define ITSTAR_VEL_X 8.0F
#define ITSTAR_BOUNCE_Y 50.0F
#define FGM_STAR_MAP_COLLIDE 53
#define FGM_STAR_GET 54
#define COLANIM_STAR 0x4A   // nGMColAnimFighterStar (US)
#define ITHAMMER_BGM_DURATION 20
#define BGM_HAMMER 45   // nSYAudioBGMHammer (ssb64_audio.h SSB64_BGM_HAMMER)
#define BGM_STAR 46     // nSYAudioBGMStar
#define ITBUMPER_LIFETIME 360
#define ITBUMPER_DESPAWN_TIMER 60
#define ITBUMPER_STOPVEL_WAIT 4
#define ITBUMPER_DAMAGE_ALL_WAIT 16
#define ITBUMPER_HIT_SCALE 10
#define ITBUMPER_HIT_ANIM_LENGTH 3
#define ITBUMPER_COLL_SIZE 120.0F
#define ITBUMPER_REBOUND_VEL_X (-100.0F)
#define ITBUMPER_REBOUND_AIR_X (-400.0F)
#define ITBUMPER_REBOUND_AIR_Y 200.0F
#define ITBUMPER_GRAVITY_HIT 4.0F
#define ITMSBOMB_DETECT_FIGHTER_DELAY 100
#define ITMSBOMB_DETECT_FIGHTER_RADIUS (400.0F * 400.0F)   // (squared: the test compares the squared distance)
#define ITMSBOMB_COLL_SIZE 30.0F
#define ITMSBOMB_EXPLODE_SCALE 1.2F
// the containers' explosions (ITAttackEvent x4 in the item common file; ref: the matching build's ll*AttackEvents)
#define BOX_ATTACK_EVENTS 0x614u
#define TARU_ATTACK_EVENTS 0x67Cu
#define CAPSULE_ATTACK_EVENTS 0x98u
#define BOMBHEI_ATTACK_EVENTS 0x46Cu   // llITCommonDataBombHeiAttackEvents
#define MSBOMB_ATTACK_EVENTS 0x404u    // llITCommonDataMSBombAttackEvents
// ref: nSYAudioFGM* (src/gm/gmsound.h)
#define FGM_EXPLODE_L 1
#define FGM_BOMBHEI_FUSE 45
#define FGM_MSBOMB_ATTACH 44
#define FGM_ITEM_MAP_COLLIDE 46
#define FGM_ITEM_GET 49
#define FGM_ITEM_SPAWN1 58
#define FGM_CONTAINER_SMASH 59
#define FGM_FIREFLOWER_SHOOT 60
#define FGM_BOMBHEI_WALK_START 55   // nSYAudioFGMBombHeiWalkStart (a shell starting to spin)
#define FGM_PLAYER_HEAL 274
#define FGM_VOICE_END 0x2B7   // nSYAudioFGMVoiceEnd (US): no sound
#define COLANIM_HEAL 9   // nGMColAnimFighterHeal

// ITStatus ids every common kind shares (ref: each itcommon file's enum: Wait, Fall, Hold, Thrown, Dropped, then its own)
enum { ST_WAIT, ST_FALL, ST_HOLD, ST_THROWN, ST_DROPPED, ST_EXPLODE, ST_ROLL };   // (ST_ROLL: the barrel's)
enum { ST_SPIN = 5, ST_SPINAIR = 6 };   // the shells' own 5 and 6
enum { ST_BH_WALK = 5, ST_BH_EXPLODE_MAP, ST_BH_EXPLODE, ST_BH_EXPLODE_WAIT };   // the Bob-omb's own (nITBombHeiStatus*)
enum { ST_MS_ATTACHED = 5, ST_MS_DETACHED, ST_MS_EXPLODE };   // the Motion-Sensor Bomb's (nITMSBombStatus*)
enum { ST_NB_ATTACHED = 5, ST_NB_HITAIR, ST_NB_DISAPPEAR };   // the bumper's (nITNBumperStatus*)
#define ST_COUNT 9

// The ITStruct fields a common item keeps besides the weapon's (SSB64Weapon.vars)
typedef struct ItemVars {
    s32 percent;            // percent_damage
    u16 multi;              // multi (the explosion's frame)
    u16 pickup_wait;        // pickup_wait
    u8 event_id;            // event_id
    u8 allow_pickup;        // is_allow_pickup
    u8 times_landed, times_thrown;
    u8 is_thrown;           // is_thrown (the throw's speed adds to the damage)
    u8 weight, type, ikind; // ITAttributes weight and type; nITKind
    u8 hidden;              // the DObj hidden (an exploding container's model)
    u8 dl_left;             // the Bob-omb's DObj drawing its WalkLeft list (itBombHeiCommonSetWalkLR; presentation)
    u16 hit_fgm;            // attack_coll.fgm_id (ITAttributes.hit_sfx; an explosion's ExplodeL)
    f32 throw_mul;          // attack_coll.throw_mul
    f32 spin_step;          // spin_step
    f32 vel_scale;          // vel_scale (F_PCT_TO_DEC)
    f32 roll_step;          // item_vars.taru.roll_rotate_step
    u16 lifetime;           // lifetime (the barrel's roll, a shell's spin)
    u8 shell_health;        // item_vars.shell.health
    u8 shell_is_damage;     // item_vars.shell.is_damage
    s32 shell_dust;         // item_vars.shell.dust_effect_int
    s32 shell_all_delay;    // item_vars.shell.damage_all_delay (-1: done)
    f32 shell_vel_x;        // item_vars.shell.vel_x (the Red Shell's pull toward its target)
    s32 shell_interact;     // item_vars.shell.interact (the Red Shell's hits left)
    u8 shell_setup;         // item_vars.shell.is_setup_vars
    u8 armed;               // the Motion-Sensor Bomb's armed model shown (its DObj children's flags; presentation)
    s32 attach_line;        // attach_line_id (the Motion-Sensor Bomb's surface, the bumper's floor)
    s32 hit_anim;           // item_vars.bumper.hit_anim_length
    u8 lit;                 // the bumper's MObj on palette 1 (its hit flash; presentation)
} ItemVars;
_Static_assert(sizeof(ItemVars) <= sizeof(((SSB64Weapon *)0)->vars), "item vars");
static ItemVars *IV(Entity *it) { return (ItemVars *)ssb64_weapon(it)->vars; }
static const ItemVars *IVC(const Entity *it) { return (const ItemVars *)ssb64_cweapon(it)->vars; }

// Each kind's constants (ref: itvars.h IT*_GRAVITY, _TVEL, _MAP_REBOUND_*) and its ITAttributes in the common file
typedef struct KindInfo {
    u32 attr_off;
    f32 gravity, tvel, rebound_common, rebound_ground;
} KindInfo;
static const KindInfo kKinds[SSB64_IT_COMMON_COUNT] = {
    [SSB64_IT_BOX] = { llITCommonDataBoxItemAttributes, 4.0F, 120.0F, 0.2F, 0.5F },
    [SSB64_IT_TARU] = { llITCommonDataTaruItemAttributes, 4.0F, 90.0F, 0.5F, 0.2F },
    [SSB64_IT_CAPSULE] = { llITCommonDataCapsuleItemAttributes, 1.2F, 100.0F, 0.2F, 0.4F },
    [SSB64_IT_EGG] = { llITCommonDataEggItemAttributes, 1.2F, 100.0F, 0.2F, 0.5F },
    [SSB64_IT_TOMATO] = { llITCommonDataTomatoItemAttributes, 1.2F, 100.0F, 0.3F, 0.5F },
    [SSB64_IT_HEART] = { llITCommonDataHeartItemAttributes, 0.25F, 30.0F, 0.1F, 0.0F },
    [SSB64_IT_STAR] = { llITCommonDataStarItemAttributes, 1.2F, 100.0F, 1.0F, 1.0F },
    [SSB64_IT_SWORD] = { llITCommonDataSwordItemAttributes, 1.2F, 100.0F, 0.2F, 0.5F },
    [SSB64_IT_BAT] = { llITCommonDataBatItemAttributes, 1.5F, 120.0F, 0.2F, 0.5F },
    [SSB64_IT_HARISEN] = { llITCommonDataHarisenItemAttributes, 1.0F, 80.0F, 0.0F, 0.3F },
    [SSB64_IT_STARROD] = { llITCommonDataStarRodItemAttributes, 1.2F, 100.0F, 0.2F, 0.5F },
    [SSB64_IT_LGUN] = { llITCommonDataLGunItemAttributes, 1.5F, 130.0F, 0.2F, 0.1F },
    [SSB64_IT_FFLOWER] = { llITCommonDataFFlowerItemAttributes, 1.2F, 100.0F, 0.0F, 0.5F },
    [SSB64_IT_HAMMER] = { llITCommonDataHammerItemAttributes, 1.5F, 120.0F, 0.5F, 0.2F },
    [SSB64_IT_MSBOMB] = { llITCommonDataMSBombItemAttributes, 1.5F, 80.0F, 0.4F, 0.3F },
    [SSB64_IT_BOMBHEI] = { llITCommonDataBombHeiItemAttributes, 1.2F, 100.0F, 0.4F, 0.3F },
    [SSB64_IT_NBUMPER] = { llITCommonDataNBumperItemAttributes, 1.4F, 80.0F, 0.8F, 0.8F },
    [SSB64_IT_GSHELL] = { llITCommonDataGShellItemAttributes, 1.2F, 100.0F, 0.2F, 0.5F },
    [SSB64_IT_RSHELL] = { llITCommonDataRShellItemAttributes, 1.2F, 100.0F, 0.25F, 0.5F },
    [SSB64_IT_MBALL] = { llITCommonDataMBallItemAttributes, 1.5F, 120.0F, 0.2F, 0.2F },
};
static const char *const kNames[SSB64_IT_COMMON_COUNT] = { "box", "taru", "capsule", "egg", "tomato", "heart", "star", "sword", "bat",
                                                           "harisen", "starrod", "lgun", "fflower", "hammer", "msbomb", "bombhei",
                                                           "nbumper", "gshell", "rshell", "mball" };
// The kinds whose own code is here; the rest fall, rest and vanish with their constants (divergence ssb64.item.scope)
#define KINDS_SIMULATED ((1u << SSB64_IT_BOX) | (1u << SSB64_IT_TARU) | (1u << SSB64_IT_CAPSULE) | (1u << SSB64_IT_EGG) | \
                         (1u << SSB64_IT_TOMATO) | (1u << SSB64_IT_HEART) | (1u << SSB64_IT_SWORD) | (1u << SSB64_IT_BAT) | \
                         (1u << SSB64_IT_HARISEN) | (1u << SSB64_IT_STARROD) | (1u << SSB64_IT_LGUN) | (1u << SSB64_IT_FFLOWER) | \
                         (1u << SSB64_IT_GSHELL) | (1u << SSB64_IT_RSHELL) | (1u << SSB64_IT_BOMBHEI) | (1u << SSB64_IT_MSBOMB) | (1u << SSB64_IT_NBUMPER) | (1u << SSB64_IT_HAMMER) | (1u << SSB64_IT_STAR))
u32 ssb64_item_toggles_default(void) { return KINDS_SIMULATED; }

static s32 ikind_of(const Entity *it) { return it->art.kind - 0x20; }
static bool is_container_kind(s32 k) { return k == SSB64_IT_BOX || k == SSB64_IT_TARU || k == SSB64_IT_CAPSULE || k == SSB64_IT_EGG; }
// The kinds with a Hold, Thrown and Dropped status of their own (ref: dITMainProcHoldList / ThrownList / DroppedList: all but
// the Tomato, the Heart and the Star; the Tomato's and the Heart's Dropped is their Fall's procs)
static bool has_hold_status(s32 k) { return k != SSB64_IT_TOMATO && k != SSB64_IT_HEART && k != SSB64_IT_STAR; }
static const KindInfo *kind_info(const Entity *it) { return &kKinds[ikind_of(it)]; }

// --- match setup ------------------------------------------------------------------------------------------------------

void ssb64_item_match_setup(MatchAssets *a, vaddr32 ground)
{
    a->game_words[SM_GAME_SSB64][SSB64_WORD_ITCOMMON] = ssb64_file_load(llITCommonDataFileID);
    a->game_words[SM_GAME_SSB64][SSB64_WORD_ITEM_WEIGHTS] = ground ? MPGroundData_item_weights_v(ssb64_data(ground)) : 0;
}

static vaddr32 itcommon(const World *w) { return world_assets(w)->game_words[SM_GAME_SSB64][SSB64_WORD_ITCOMMON]; }
static DataPtr item_weights(const World *w)
{
    vaddr32 v = world_assets(w)->game_words[SM_GAME_SSB64][SSB64_WORD_ITEM_WEIGHTS];
    return v ? data_ptr(arena(w), v) : NULL;
}

// --- the RNG (syUtilsRandIntRange: the raw draw scaled, (u16 * range) >> 16) -------------------------------------------------

static s32 rand_int(World *w, const char *purpose, s32 range)
{
    u32 v = rng_gameplay(w, -1, purpose, 0) & 0xFFFFu;
    return (s32)((v * (u32)range) >> 16);
}

// --- weights (ref: ITRandomWeights; itMainSearchRandomWeight, itMainGetWeightedItemKind) ---------------------------------

typedef struct Weights { s32 n; u8 kinds[SSB64_IT_COMMON_COUNT + 1]; u16 blocks[SSB64_IT_COMMON_COUNT + 1]; s32 sum; } Weights;

// ref: itManagerMakeAppearActor (`first` nITKindCommonStart) and itManagerSetupContainerDrops (nITKindUtilityStart, plus the
// Pokemon's block: a tenth of the sum, at least 1, that spawns nothing)
static bool build_weights(const World *w, s32 first, Weights *o)
{
    const SSB64World *sw = (const SSB64World *)w->game_ext[SM_GAME_SSB64];
    DataPtr wt = item_weights(w);
    memset(o, 0, sizeof *o);
    if (!wt || sw->item_rate == 0 || sw->item_toggles == 0) return false;
    for (s32 i = first; i < SSB64_IT_COMMON_COUNT; i++) {
        if (!((sw->item_toggles >> i) & 1u) || wt[i] == 0) continue;
        o->kinds[o->n] = (u8)i;
        o->blocks[o->n] = (u16)o->sum;
        o->sum += wt[i];
        o->n++;
    }
    if (first == SSB64_IT_TOMATO && o->sum != 0) {
        o->kinds[o->n] = 0xFF;   // nITKindMBallMonsterStart
        o->blocks[o->n] = (u16)o->sum;
        o->n++;
        s32 tenth = (s32)((f32)o->sum * 0.1F);
        o->sum += (tenth != 0) ? tenth : 1;
    }
    return o->sum != 0;
}

static s32 search_weight(s32 r, const Weights *wt, s32 min, s32 max)
{
    while (max != min + 1) {
        s32 avg = (min + max) / 2;
        if (r < wt->blocks[avg]) max = avg;
        else if (r < wt->blocks[avg + 1]) return avg;
        else min = avg;
    }
    return min;
}
static s32 weighted_kind(World *w, const Weights *wt, s32 n, s32 sum)
{
    s32 r = rand_int(w, "item_kind", sum);   // itMainGetWeightedItemKind
    return wt->kinds[search_weight(r, wt, 0, n)];
}

// --- spin and status (ref: itmain.c) ------------------------------------------------------------------------------------

static f32 spin_speed(const World *w, const Entity *it) { return (f32)ITAttributes_spin_speed(data_ptr(arena(w), ssb64_cweapon(it)->attr)); }
// ref: itMainSetCommonSpin, itMainSetSpinVelLR
static void set_spin_vel_lr(const World *w, Entity *it)
{
    it->posture.facing = (it->kin.ch[KIN_SELF].x >= 0.0F) ? +1 : -1;
    f32 s = spin_speed(w, it);
    IV(it)->spin_step = (s != 0.0F) ? (s * 0.01F) * ITEM_SPIN_SPEED_COMMON : 0.0F;
    if (it->posture.facing == -1) IV(it)->spin_step = -IV(it)->spin_step;
}
// ref: itVisualsUpdateSpin
static void update_spin(Entity *it) { ssb64_weapon(it)->rotate.z += IV(it)->spin_step; }

// ref: itMainSetStatus
static void set_status(Entity *it, u8 st)
{
    ssb64_weapon(it)->phase = st;
    IV(it)->is_thrown = 0;
    ssb64_weapon_sync(it);
}

// ref: itMainApplyGravityClampTVel
static void gravity(Entity *it)
{
    const KindInfo *k = kind_info(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    vel->y -= k->gravity;
    f32 mag = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));
    if (mag > k->tvel) {
        vel->x = (vel->x / mag) * k->tvel;
        vel->y = (vel->y / mag) * k->tvel;
    }
}

// No owner (owner_gobj = NULL; the credit goes with it)
static void clear_owner(Entity *it)
{
    it->link.owner = SM_NO_ENTITY;
    it->art.credit = -1;
}

// ref: itMainClearOwnerStats: no owner (it hits its thrower too), but its port (ITStruct.player) stays: the hits it makes
// are still credited to that fighter (ftMainUpdateDamageStatItem's damage_player)
static void clear_owner_stats(Entity *it)
{
    ssb64_weapon(it)->is_damage_all = 1;
    it->link.owner = SM_NO_ENTITY;
    ssb64_weapon(it)->owner_none = 1;
}

// ref: itMainResetPlayerVars
static void reset_player_vars(Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    clear_owner(it);
    x->owner_none = 1;
    x->player = ITEM_PORT_DEFAULT;
    IV(it)->throw_mul = 1.0F;
}

// ref: itMainSetGroundAllowPickup
static void set_ground_allow_pickup(Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    x->attack_state = ATK_OFF;
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    IV(it)->allow_pickup = 1;
    IV(it)->times_landed = 0;
    reset_player_vars(it);
    it->situation = SM_GROUND;   // itMapSetGround
    x->vel_ground = 0.0F;
}

// --- map (ref: itmap.c) ---------------------------------------------------------------------------------------------------

// ref: lbCommonSim2D / lbCommonReflect2D / lbCommonScale2D
static f32 sim2d(Vec3 a, Vec3 b)
{
    f32 ma = ssb64_sqrtf((a.x * a.x) + (a.y * a.y)), mb = ssb64_sqrtf((b.x * b.x) + (b.y * b.y));
    return ((a.x * b.x) + (a.y * b.y)) / (mb + ma);
}
static void reflect2d(Vec3 *a, Vec3 b)
{
    f32 d = ((b.x * a->x) + (b.y * a->y)) * -2.0F;
    a->x = a->x + (b.x * d);
    a->y = a->y + (b.y * d);
}
static void scale2d(Vec3 *v, f32 s)
{
    f32 mag = ssb64_sqrtf((v->x * v->x) + (v->y * v->y));
    if (mag != 0.0F) {
        v->x = (v->x / mag) * (mag * s);
        v->y = (v->y / mag) * (mag * s);
    }
}

// ref: itMapCheckCollideAllRebound (ceiling and walls)
static bool collide_all_rebound(World *w, Entity *it, f32 mod_vel)
{
    const CollState *c = &it->coll;
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    u32 hit = (c->mask_prev ^ c->mask_curr) & c->mask_curr & ITEM_MAIN_MASK;
    bool rebound = false;
    if ((hit & SM_COLL_LWALL) && sim2d(*vel, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F)) < 0.0F) {
        reflect2d(vel, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F));
        rebound = true;
        ssb64_sfx_play(w, it, FGM_ITEM_MAP_COLLIDE);
    }
    if ((hit & SM_COLL_RWALL) && sim2d(*vel, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F)) < 0.0F) {
        reflect2d(vel, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F));
        rebound = true;
        ssb64_sfx_play(w, it, FGM_ITEM_MAP_COLLIDE);
    }
    if ((hit & SM_COLL_CEIL) && sim2d(*vel, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F)) < 0.0F) {
        reflect2d(vel, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F));
        rebound = true;
    }
    if (rebound) scale2d(vel, mod_vel);
    return rebound;
}

// ref: itMapSetGroundRebound
static void ground_rebound(Entity *it, f32 ground)
{
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    Vec3 n = v3(it->coll.floor_normal.x, it->coll.floor_normal.y, 0.0F);
    f32 scale = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));
    if (scale != 0.0F) {
        f32 inverse = 1.0F / scale;
        f32 rebound = scale * ground * 0.5F;
        reflect2d(vel, n);
        vel->x *= inverse;
        vel->y *= inverse;
        vel->x += n.x;
        vel->y += n.y;
        vel->x *= rebound;
        vel->y *= rebound;
    }
}

typedef void (*StatusSet)(World *w, Entity *it);

// ref: itMapTestAllCollisionFlag (itMapProcAllCheckCollisionFlag): a landing sounds and stops the spin
static bool map_test_floor(World *w, Entity *it)
{
    bool landed = (env_air(w, it, 0) & SM_ENV_LANDED) != 0;
    if (landed) {
        ssb64_sfx_play(w, it, FGM_ITEM_MAP_COLLIDE);
        IV(it)->spin_step = 0.0F;
        ssb64_weapon(it)->rotate.z = 0.0F;
    }
    return landed;
}

// ref: itMapCheckDestroyDropped: off the walls and the ceiling, bouncing on the floor; a thrown item may vanish at its first
// landing (always after four throws); the second landing rests it (`rest`)
static bool map_destroy_dropped(World *w, Entity *it, StatusSet rest)
{
    const KindInfo *k = kind_info(it);
    ItemVars *v = IV(it);
    bool floor = map_test_floor(w, it);
    if (collide_all_rebound(w, it, k->rebound_common)) set_spin_vel_lr(w, it);
    if (floor) {
        ground_rebound(it, k->rebound_ground);
        set_spin_vel_lr(w, it);
        v->times_landed++;
        if (v->times_landed == ITEM_LANDING_DESPAWN_CHECK && v->times_thrown != 0 &&
            (v->times_thrown == ITEM_THROW_NUM_MAX || rand_int(w, "item_throw_despawn", ITEM_THROW_DESPAWN_RANDOM) == 0))
            return true;
        if (v->times_landed == ITEM_LANDING_NUM_MAX && rest) rest(w, it);
    }
    return false;
}

// ref: itMapCheckLRWallProcNoFloor: off the floor's end it falls (`fall`)
static void map_wait(World *w, Entity *it, StatusSet fall)
{
    if (!env_ground(w, it, SM_EDGE_RUN_OFF)) fall(w, it);
}

// --- the common statuses ---------------------------------------------------------------------------------------------------

// ref: it*WaitSetStatus (itMainSetGroundAllowPickup)
static void wait_set(World *w, Entity *it)
{
    (void)w;
    set_ground_allow_pickup(it);
    if (ikind_of(it) == SSB64_IT_BOX) ssb64_weapon(it)->rotate.z = 0.0F;   // (the floor's angle: presentation, a flat floor's 0)
    set_status(it, ST_WAIT);
}
// ref: it*FallSetStatus
static void fall_set(World *w, Entity *it)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(it);
    IV(it)->allow_pickup = 0;
    it->situation = SM_AIR;   // itMapSetAir
    s32 k = ikind_of(it);
    if (k == SSB64_IT_CAPSULE || k == SSB64_IT_EGG) {   // itCapsuleFallSetStatus / itEggFallSetStatus
        x->is_damage_all = 1;
        x->damage_status = SSB64_HITSTATUS_NORMAL;
        if (k == SSB64_IT_EGG) x->attack_state = ATK_OFF;
    }
    set_status(it, ST_FALL);
}

// ref: it*FallProcUpdate
static bool fall_update(World *w, Entity *it)
{
    (void)w;
    gravity(it);
    update_spin(it);
    return false;
}
// ref: it*WaitProcMap
static bool wait_map(World *w, Entity *it) { map_wait(w, it, fall_set); return false; }
// ref: it*FallProcMap, it*DroppedProcMap
static bool fall_map(World *w, Entity *it) { return map_destroy_dropped(w, it, wait_set); }

// --- the containers (ref: itbox.c, ittaru.c, itcapsule.c, itegg.c) ----------------------------------------------------------

// ref: itMainUpdateAttackEvent
static void attack_event(World *w, Entity *it, u32 events)
{
    ItemVars *v = IV(it);
    SSB64Weapon *x = ssb64_weapon(it);
    DataPtr ev = data_ptr(arena(w), itcommon(w) + events + 8u * v->event_id);
    u32 word = be_u32(ev);
    if (v->multi != (word >> 24)) return;
    x->angle = (s32)(word << 8) >> 22;
    x->damage = (s32)((word >> 6) & 0xFFu);
    x->size = (f32)be_u16(ev + 4);   // (the event's size is the radius as given)
    v->event_id++;
    if (v->event_id == 4) v->event_id = 3;
    ssb64_weapon_sync(it);
}

static u32 explode_events(const Entity *it)
{
    switch (ikind_of(it)) {
    case SSB64_IT_TARU: return TARU_ATTACK_EVENTS;
    case SSB64_IT_BOX: return BOX_ATTACK_EVENTS;
    case SSB64_IT_BOMBHEI: return BOMBHEI_ATTACK_EVENTS;
    default: return CAPSULE_ATTACK_EVENTS;   // the capsule's, and the egg's (itEggExplodeInitVars reads the capsule's)
    }
}

// ref: it*ExplodeInitVars / *ExplodeSetStatus, after *ExplodeMakeEffectGotoSetStatus: the model hidden, a sparkle and a quake,
// and a fire hitbox from the item's own events that hits everyone
static void explode_set(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    x->attack_state = ATK_OFF;
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    if (ssb64_fx_live(w)) {
        ssb64_fx_at(w, it, SSB64_EFX_SPARKLE_WHITE_MULTI_EXPLODE, it->posture.pos, 0, 1.4F, 0);   // (scaled 1.4)
        ssb64_fx_at(w, it, SSB64_EFX_QUAKE, it->posture.pos, 0, 0.0F, 1);
    }
    v->hidden = 1;
    v->hit_fgm = FGM_EXPLODE_L;
    v->event_id = 0;
    v->multi = 0;
    v->throw_mul = 1.0F;
    s32 k = ikind_of(it);
    if (k == SSB64_IT_CAPSULE || k == SSB64_IT_EGG) ssb64_sfx_play(w, it, FGM_EXPLODE_L);
    x->can_hop = 0;
    x->can_reflect = 0;
    x->element = 1;   // nGMHitElementFire
    x->can_setoff = 0;
    x->damage_status = SSB64_HITSTATUS_NONE;
    clear_owner_stats(it);
    ssb64_weapon_refresh_attack(it);   // itMainRefreshAttackColl
    attack_event(w, it, explode_events(it));
    set_status(it, ST_EXPLODE);
}

// ref: itBoxExplodeProcUpdate, itTaruExplodeProcUpdate, itCapsuleExplodeProcUpdate, itEggExplodeProcUpdate
static bool explode_update(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    s32 k = ikind_of(it);
    v->multi++;
    s32 end = (k == SSB64_IT_BOX) ? ITBOX_EXPLODE_FRAME_END : (k == SSB64_IT_TARU) ? ITTARU_EXPLODE_LIFETIME
            : (k == SSB64_IT_CAPSULE) ? ITCAPSULE_EXPLODE_FRAME_END : ITEGG_EXPLODE_EFFECT_WAIT;
    if (v->multi == end) {
        if (k == SSB64_IT_EGG && ssb64_fx_live(w)) ssb64_fx_at(w, it, SSB64_EFX_EGG_BREAK, it->posture.pos, 0, 0.0F, 0);
        return true;
    }
    attack_event(w, it, explode_events(it));
    return false;
}

static Entity *make_common(World *w, s32 ikind, Vec3 pos, Vec3 vel, const Entity *parent);

// ref: itMainMakeContainerItem (the capsule, the egg and the barrel's drop): one item from the drop table at the container,
// thrown up by the kind's container velocity; false when the draw lands on the Pokemon's block (nothing: it explodes)
static bool make_container_item(World *w, Entity *it)
{
    Weights wt;
    if (!build_weights(w, SSB64_IT_TOMATO, &wt)) return false;
    s32 kind = weighted_kind(w, &wt, wt.n, wt.sum);
    if (kind == 0xFF) return false;
    f32 vy = be_f32(data_ptr(arena(w), itcommon(w) + 4u * (u32)kind));   // llITCommonDataContainerVelocitiesY[kind]
    make_common(w, kind, it->posture.pos, v3(0.0F, vy, 0.0F), it);
    return true;
}

// ref: dITBoxItemSpawnVelocities
static const f32 kBoxSpawnVel[6][2] = { { 0.0F, 48.0F }, { -2.0F, 48.0F }, { 2.0F, 48.0F }, { -5.0F, 48.2F }, { 0.0F, 48.2F }, { 5.2F, 48.2F } };

// ref: itBoxCommonCheckSpawnItems: the crate breaks into one, two or three items (one draw in 32 makes them all the
// drawn kind; else each after the first is drawn without the Pokemon's block)
static bool box_spawn_items(World *w, Entity *it)
{
    ssb64_sfx_play(w, it, FGM_CONTAINER_SMASH);
    if (ssb64_fx_live(w)) ssb64_fx_at(w, it, SSB64_EFX_BOX_SMASH, it->posture.pos, 0, 0.0F, 0);   // itBoxContainerSmashMakeEffect
    Weights wt;
    if (!build_weights(w, SSB64_IT_TOMATO, &wt)) return false;
    s32 kind = weighted_kind(w, &wt, wt.n, wt.sum);
    if (kind == 0xFF) return false;
    s32 r = rand_int(w, "item_box_count", 5), num, first;
    if (r < 2) num = 1, first = 0;
    else if (r < 3) num = 2, first = 1;
    else num = 3, first = 3;
    if (rand_int(w, "item_box_same", 32) == 0) {
        for (s32 i = 0; i < num; i++)
            make_common(w, kind, it->posture.pos, v3(kBoxSpawnVel[first + i][0], kBoxSpawnVel[first + i][1], 0.0F), it);
    } else {
        for (s32 j = 0; j < num; j++) {
            if (j != 0) kind = weighted_kind(w, &wt, wt.n - 1, wt.blocks[wt.n - 1]);
            make_common(w, kind, it->posture.pos, v3(kBoxSpawnVel[first + j][0], kBoxSpawnVel[first + j][1], 0.0F), it);
        }
    }
    ssb64_sfx_play(w, it, FGM_FIREFLOWER_SHOOT);
    return true;
}

// ref: itBoxCommonProcHit, itTaruCommonProcHit, itCapsuleCommonProcHit, itEggCommonProcHit: broken open, its items
// (it vanishes) or its explosion
static bool container_hit(World *w, Entity *it)
{
    s32 k = ikind_of(it);
    bool made;
    if (k == SSB64_IT_BOX) made = box_spawn_items(w, it);
    else {
        if (k == SSB64_IT_TARU) {   // itTaruCommonProcHit
            ssb64_sfx_play(w, it, FGM_CONTAINER_SMASH);
            if (ssb64_fx_live(w)) ssb64_fx_at(w, it, SSB64_EFX_BOX_SMASH, it->posture.pos, 0, 0.0F, 0);
        }
        made = make_container_item(w, it);
        if (made && k == SSB64_IT_EGG && ssb64_fx_live(w)) ssb64_fx_at(w, it, SSB64_EFX_EGG_BREAK, it->posture.pos, 0, 0.0F, 0);
    }
    if (made) return true;
    explode_set(w, it);
    return false;
}
// ref: itBoxCommonProcDamage / itTaruCommonProcDamage: past its health it breaks
static bool container_damage(World *w, Entity *it)
{
    s32 health = (ikind_of(it) == SSB64_IT_BOX) ? ITBOX_HEALTH_MAX : ITTARU_HEALTH_MAX;
    return (IV(it)->percent >= health) ? container_hit(w, it) : false;
}
// ref: itBoxThrownProcMap, itCapsuleThrownProcMap, itEggThrownProcMap: any touch breaks it
static bool container_thrown_map(World *w, Entity *it)
{
    map_test_floor(w, it);   // itMapTestAllCollisionFlag(MAP_FLAG_MAIN_MASK)
    if (it->coll.mask_curr & ITEM_MAIN_MASK) return container_hit(w, it);
    return false;
}
// --- the barrel thrown and rolling (ref: ittaru.c) ---

// ref: itTaruFallProcUpdate (its Fall, Thrown and Dropped): the roll's turn carries on in the air
static bool taru_fall_update(World *w, Entity *it)
{
    (void)w;
    gravity(it);
    ssb64_weapon(it)->rotate.z += IV(it)->roll_step;
    update_spin(it);
    return false;
}
// ref: itTaruRollSetStatus
static void taru_roll_set(Entity *it)
{
    IV(it)->lifetime = ITTARU_LIFETIME;
    it->kin.ch[KIN_SELF].y = 0.0F;
    set_status(it, ST_ROLL);
}
// ref: itTaruThrownProcMap (itTaruThrownCheckMapCollision): off the walls and the ceiling; at the floor it rolls when
// falling slower than 30 (every landing), else bounces at a fifth (rising at 90 or more, never true of a landing, it breaks)
static bool taru_thrown_map(World *w, Entity *it)
{
    bool floor = map_test_floor(w, it);   // itMapTestAllCollisionFlag(MAP_FLAG_FLOOR)
    if (collide_all_rebound(w, it, 0.5F)) set_spin_vel_lr(w, it);
    if (!floor) return false;
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    if (vel->y >= 90.0F) {
        container_hit(w, it);
        return true;
    }
    if (vel->y < 30.0F) taru_roll_set(it);
    else {
        reflect2d(vel, v3(it->coll.floor_normal.x, it->coll.floor_normal.y, 0.0F));
        vel->y *= 0.2F;
        set_spin_vel_lr(w, it);
    }
    clear_owner_stats(it);
    return false;
}
// ref: itTaruRollProcUpdate: the floor's slope speeds it; slower than 0.1 its lifetime runs down (blinking under 60)
static bool taru_roll_update(World *w, Entity *it)
{
    (void)w;
    ItemVars *v = IV(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    vel->x += (-(syUtilsArcTan2(it->coll.floor_normal.y, it->coll.floor_normal.x) - F_CLC_DTOR32(90.0F)) * ITTARU_MUL_VEL_X);
    it->posture.facing = (vel->x >= 0.0F) ? +1 : -1;
    f32 speed = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));
    if (speed < ITTARU_VEL_MIN) {
        v->lifetime--;
        if (v->lifetime < ITTARU_DESPAWN_FLASH_START) {
            if (v->lifetime == 0) return true;
            if ((v->lifetime % 2) != 0) v->hidden ^= 1;   // DOBJ_FLAG_HIDDEN
        }
    }
    v->roll_step = ((it->posture.facing == -1) ? ITTARU_ROLL_ROTATE_MUL : -ITTARU_ROLL_ROTATE_MUL) * speed;
    ssb64_weapon(it)->rotate.z += v->roll_step;
    return false;
}
// ref: itTaruRollProcMap: off the floor's end it drops (Dropped); a wall breaks it
static bool taru_roll_map(World *w, Entity *it)
{
    if (!env_ground(w, it, SM_EDGE_RUN_OFF)) set_status(it, ST_DROPPED);   // itMapTestLRWallCheckFloor
    else if (it->coll.mask_curr & (SM_COLL_LWALL | SM_COLL_RWALL)) return container_hit(w, it);
    return false;
}

// ref: itMainCommonProcHop
static bool common_hop(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    it->kin.ch[KIN_SELF] = ssb64_rotate_about(it->kin.ch[KIN_SELF], x->shield_collide_dir, x->shield_collide_angle * 2);
    set_spin_vel_lr(w, it);
    return false;
}

// --- the swing items (ref: itsword.c, itbat.c, itharisen.c, itstarrod.c) -------------------------------------------------

// ref: itMainVelSetRebound
static void vel_set_rebound(Entity *it)
{
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    vel->x *= -0.06F;
    vel->y = (vel->y * -0.3F) + 25.0F;
}
// ref: itSwordThrownProcHit, itBatThrownProcHit, itHarisenCommonProcHit, itStarRodThrownProcHit: the hitbox goes, it bounces
static bool swing_thrown_hit(World *w, Entity *it)
{
    (void)w;
    ssb64_weapon(it)->attack_state = ATK_OFF;
    ssb64_weapon_sync(it);
    vel_set_rebound(it);
    return false;
}
// ref: itMainCommonProcReflector
static bool common_reflector(World *w, Entity *it)
{
    Entity *fp = article_owner(w, it);
    if (fp && (it->kin.ch[KIN_SELF].x * (f32)fp->posture.facing) < 0.0F) it->kin.ch[KIN_SELF].x = -it->kin.ch[KIN_SELF].x;
    return false;
}
// ref: itBatFallProcMap, itHarisenFallProcMap, itStarRodFallProcMap: their Fall ignores itMapCheckDestroyDropped's answer
static bool fall_map_keep(World *w, Entity *it)
{
    map_destroy_dropped(w, it, wait_set);
    return false;
}
// ref: itMapCheckDestroyLanding: off the walls and the ceiling, gone at the floor
static bool map_destroy_landing(World *w, Entity *it)
{
    bool floor = map_test_floor(w, it);
    if (collide_all_rebound(w, it, kind_info(it)->rebound_common)) set_spin_vel_lr(w, it);
    return floor;
}
// ref: itStarRodDroppedProcMap: an empty rod is gone where it lands
static bool starrod_dropped_map(World *w, Entity *it)
{
    if (IV(it)->multi == 0) return map_destroy_landing(w, it);
    return map_destroy_dropped(w, it, wait_set);
}

// --- the Green Shell (ref: itgshell.c) ---------------------------------------------------------------------------------------

// ref: itMainCopyDamageStats: the fighter whose hit sent it (damage_gobj, a weapon's owner) owns it now
static void copy_damage_stats(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    Entity *by = (x->damage_by >= 0 && x->damage_by < w->nentities) ? &w->entities[x->damage_by] : NULL;
    if (by && by->kind == SM_KIND_FIGHTER) {
        it->link.owner = entity_handle(w, by);
        it->art.credit = (s8)x->damage_by;
        x->player = by->fighter.port;
        x->owner_none = 0;
    } else {
        clear_owner(it);
        x->owner_none = 1;
        x->player = ITEM_PORT_DEFAULT;
    }
}
// ref: itGShellFallProcUpdate / itGShellThrownProcUpdate
static bool gshell_fall_update(World *w, Entity *it)
{
    (void)w;
    gravity(it);
    return false;
}
// ref: itGShellFallSetStatus: no hits taken or made while it falls
static void gshell_fall_set(World *w, Entity *it)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(it);
    x->damage_status = SSB64_HITSTATUS_NONE;
    x->attack_state = ATK_OFF;
    IV(it)->allow_pickup = 0;
    it->situation = SM_AIR;
    set_status(it, ST_FALL);
}
static void gshell_spin_set(World *w, Entity *it);
// ref: itGShellWaitInitVars (itGShellWaitSetStatus): on the floor; slow (or never hit) it rests, else (sent by a hit) it spins
static void gshell_wait_set(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    it->situation = SM_GROUND;   // itMapSetGround
    f32 ax = (vel->x < 0.0F) ? -vel->x : vel->x;
    if (ax >= ITGSHELL_STOP_VEL_X && v->shell_is_damage) {
        x->attack_state = ATK_NEW;
        ssb64_weapon_update_hit_positions(it);   // itProcessUpdateAttackPositions
        gshell_spin_set(w, it);
        return;
    }
    set_ground_allow_pickup(it);
    if (ax < ITGSHELL_STOP_VEL_X) v->shell_is_damage = 0;
    x->is_damage_all = 1;
    x->damage_status = SSB64_HITSTATUS_NORMAL;
    x->attack_state = ATK_OFF;
    vel->x = 0.0F;
    set_status(it, ST_WAIT);   // (itGShellCommonClearAnim: presentation)
}
// ref: itGShellWaitProcMap
static bool gshell_wait_map(World *w, Entity *it) { map_wait(w, it, gshell_fall_set); return false; }
// ref: itGShellFallProcMap: knocked back off a target (health 0) it is gone where it lands
static bool gshell_fall_map(World *w, Entity *it)
{
    if (IV(it)->shell_health == 0) return map_destroy_landing(w, it);
    map_destroy_dropped(w, it, gshell_wait_set);
    return false;
}
// ref: itMapCheckLanding (itGShellThrownProcMap): off the walls and the ceiling; at the floor it bounces and lands (Wait)
static bool gshell_thrown_map(World *w, Entity *it)
{
    const KindInfo *k = kind_info(it);
    bool floor = map_test_floor(w, it);
    if (collide_all_rebound(w, it, k->rebound_common)) set_spin_vel_lr(w, it);
    if (floor) {
        Vec3 *vel = &it->kin.ch[KIN_SELF];
        reflect2d(vel, v3(it->coll.floor_normal.x, it->coll.floor_normal.y, 0.0F));
        scale2d(vel, k->rebound_ground);
        set_spin_vel_lr(w, it);
        gshell_wait_set(w, it);
    }
    return false;
}
// ref: itGShellSpinInitVars / itGShellSpinAirInitVars: at most 90 along x, facing its way; it can't hit its sender for 32
// frames (on the ground)
static void gshell_spin_vars(World *w, Entity *it, bool ground)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    if (ground) {
        v->allow_pickup = 0;
        v->pickup_wait = ITEM_PICKUP_WAIT_DEFAULT;
    }
    if (vel->x > ITGSHELL_CLAMP_VEL_X) vel->x = ITGSHELL_CLAMP_VEL_X;
    if (vel->x < -ITGSHELL_CLAMP_VEL_X) vel->x = -ITGSHELL_CLAMP_VEL_X;
    if (ground) vel->y = 0.0F;
    it->posture.facing = (vel->x < 0.0F) ? -1 : +1;
    if (ground) {
        v->shell_dust = ITGSHELL_EFFECT_SPAWN_INT;
        v->shell_all_delay = ITGSHELL_DAMAGE_ALL_WAIT;   // (itGShellSpinAddAnim: presentation)
    }
    x->is_damage_all = 0;
    ssb64_weapon_refresh_attack(it);   // itMainRefreshAttackColl
    if (ground) ssb64_sfx_play(w, it, FGM_BOMBHEI_WALK_START);
}
static void gshell_spin_set(World *w, Entity *it) { gshell_spin_vars(w, it, true); set_status(it, ST_SPIN); }
static void gshell_spinair_set(World *w, Entity *it) { gshell_spin_vars(w, it, false); set_status(it, ST_SPINAIR); }
// ref: itGShellCommonProcDamage: a hit hard enough sends it spinning (its sender owns it), else it stops
static bool gshell_damage(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    vel->x = ((f32)x->damage_queue * ITGSHELL_DAMAGE_MUL_NORMAL * (f32)-x->damage_lr);
    if (((vel->x < 0.0F) ? -vel->x : vel->x) > ITGSHELL_STOP_VEL_X) {
        IV(it)->shell_is_damage = 1;
        x->attack_state = ATK_NEW;
        ssb64_weapon_update_hit_positions(it);
        x->damage_status = SSB64_HITSTATUS_NONE;
        copy_damage_stats(w, it);
        if (it->situation != SM_GROUND) gshell_spinair_set(w, it);
        else gshell_spin_set(w, it);
    } else {
        vel->x = 0.0F;
        if (it->situation != SM_GROUND) gshell_fall_set(w, it);
        else gshell_wait_set(w, it);
    }
    return false;
}
// ref: itGShellSpinProcDamage: a hit adds to its speed
static bool gshell_spin_damage(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    vel->x += ((f32)x->damage_queue * ITGSHELL_DAMAGE_MUL_ADD * (f32)-x->damage_lr);
    if (((vel->x < 0.0F) ? -vel->x : vel->x) > ITGSHELL_STOP_VEL_X) {
        x->attack_state = ATK_NEW;
        ssb64_weapon_update_hit_positions(it);
        copy_damage_stats(w, it);
        if (it->situation != SM_GROUND) gshell_spinair_set(w, it);
        else gshell_spin_set(w, it);
    } else {
        vel->x = 0.0F;
        if (it->situation != SM_GROUND) gshell_fall_set(w, it);
        else gshell_wait_set(w, it);
    }
    return false;
}
// ref: itGShellCommonProcHit: off what it hit, up and back at a random fraction of its speed, with 0..3 health left
static bool gshell_hit(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    ssb64_weapon(it)->damage_status = SSB64_HITSTATUS_NORMAL;
    v->shell_health = (u8)rand_int(w, "item_shell_health", ITGSHELL_HEALTH_MAX);
    vel->y = ITGSHELL_REBOUND_VEL_Y;
    u32 r = rng_gameplay(w, -1, "item_shell_rebound", 0) & 0xFFFFu;   // syUtilsRandFloat
    vel->x = ((f32)r / 65536.0F) * (-vel->x * ITGSHELL_REBOUND_MUL_X);
    clear_owner_stats(it);
    gshell_fall_set(w, it);
    return false;
}
// ref: itGShellCommonProcShield: off a shield it bounces back (itMainVelSetRebound)
static bool gshell_shield(World *w, Entity *it)
{
    (void)w;
    vel_set_rebound(it);
    return false;
}
// ref: itGShellSpinProcUpdate: the dust every 8 frames; after 32 it can hit its sender; 240 frames and it is gone
static bool gshell_spin_update(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    if (v->shell_dust == 0) {   // itGShellSpinUpdateEffect
        if (ssb64_fx_live(w)) {
            Vec3 pos = it->posture.pos;
            pos.y += (f32)ITAttributes_map_coll_bottom(data_ptr(arena(w), ssb64_cweapon(it)->attr));
            ssb64_fx_at(w, it, SSB64_EFX_DUST_LIGHT, pos, it->posture.facing, 1.0F, 0);
        }
        v->shell_dust = ITGSHELL_EFFECT_SPAWN_INT;
    }
    v->shell_dust--;
    if (v->shell_all_delay == 0) {
        ssb64_weapon(it)->is_damage_all = 1;
        v->shell_all_delay = -1;
    }
    if (v->shell_all_delay != -1) v->shell_all_delay--;
    if (v->lifetime == 0) return true;
    v->lifetime--;
    return false;
}
// ref: itGShellSpinProcMap: off the floor's end it falls (Fall: its hitbox off, the game's own); off a wall it turns back
// and has no owner
static bool gshell_spin_map(World *w, Entity *it)
{
    map_wait(w, it, gshell_fall_set);
    if (collide_all_rebound(w, it, 0.2F)) {
        set_spin_vel_lr(w, it);
        clear_owner_stats(it);
    }
    return false;
}

// --- the Red Shell (ref: itrshell.c) -----------------------------------------------------------------------------------------

static void rshell_spin_set(World *w, Entity *it);
static void rshell_spinair_set(World *w, Entity *it);
// ref: itRShellFallProcUpdate (its Fall, Thrown, Dropped and SpinAir): 16 frames after a throw it has no owner
static bool rshell_fall_update(World *w, Entity *it)
{
    (void)w;
    ItemVars *v = IV(it);
    gravity(it);
    if (v->shell_all_delay == 0) {
        clear_owner_stats(it);
        v->shell_all_delay = -1;
    }
    if (v->shell_all_delay != -1) v->shell_all_delay--;
    return false;
}
// ref: itRShellFallSetStatus
static void rshell_fall_set(World *w, Entity *it)
{
    (void)w;
    IV(it)->allow_pickup = 0;
    ssb64_weapon(it)->damage_status = SSB64_HITSTATUS_NORMAL;
    it->situation = SM_AIR;
    set_status(it, ST_FALL);
}
// ref: itRShellCommonSetStatusWaitOrSpin: on the floor; slow (or never sent) it rests with no owner, else it spins
static void rshell_wait_or_spin(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    it->situation = SM_GROUND;
    f32 ax = (vel->x < 0.0F) ? -vel->x : vel->x;
    if (ax >= ITRSHELL_STOP_VEL_X && v->shell_is_damage) {
        x->attack_state = ATK_NEW;
        ssb64_weapon_update_hit_positions(it);
        rshell_spin_set(w, it);
        return;
    }
    set_ground_allow_pickup(it);
    if (ax < ITRSHELL_STOP_VEL_X) v->shell_is_damage = 0;
    vel->x = 0.0F;
    clear_owner_stats(it);
    x->damage_status = SSB64_HITSTATUS_NORMAL;
    x->attack_state = ATK_OFF;
    set_status(it, ST_WAIT);
}
static bool rshell_wait_map(World *w, Entity *it) { map_wait(w, it, rshell_fall_set); return false; }
// ref: itRShellFallProcMap
static bool rshell_fall_map(World *w, Entity *it)
{
    if (IV(it)->shell_health == 0) return map_destroy_landing(w, it);
    map_destroy_dropped(w, it, rshell_wait_or_spin);
    return false;
}
// ref: itRShellThrownProcMap (itMapCheckLanding with itRShellSpinSetStatus): it lands spinning, sent back a little
// against its flight
static bool rshell_thrown_map(World *w, Entity *it)
{
    bool floor = map_test_floor(w, it);
    if (collide_all_rebound(w, it, 0.25F)) set_spin_vel_lr(w, it);
    if (floor) {
        Vec3 *vel = &it->kin.ch[KIN_SELF];
        reflect2d(vel, v3(it->coll.floor_normal.x, it->coll.floor_normal.y, 0.0F));
        scale2d(vel, 0.5F);
        set_spin_vel_lr(w, it);
        rshell_spin_set(w, it);
        it->posture.facing = (vel->x < 0.0F) ? -1 : +1;
        vel->x = (((f32)it->posture.facing * -8.0F) + -10.0F) * 0.7F;
    }
    return false;
}
// ref: itRShellCommonProcDamage: a hit hard enough (10 x the damage) sends it spinning, the hitter's
static bool rshell_damage(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    vel->x = (f32)x->damage_queue * ITRSHELL_DAMAGE_MUL_NORMAL * (f32)-x->damage_lr;
    if (((vel->x < 0.0F) ? -vel->x : vel->x) > ITRSHELL_STOP_VEL_X) {
        IV(it)->shell_is_damage = 1;
        x->attack_state = ATK_NEW;
        ssb64_weapon_update_hit_positions(it);
        copy_damage_stats(w, it);
        if (it->situation != SM_GROUND) rshell_spinair_set(w, it);
        else rshell_spin_set(w, it);
    } else {
        vel->x = 0.0F;
        x->attack_state = ATK_OFF;
    }
    return false;
}
// ref: itRShellSpinProcDamage: each hit spends one of its 24; a hit adds 2 x its damage
static bool rshell_spin_damage(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    if (--v->shell_interact == 0) return true;
    vel->x += ((f32)x->damage_queue * 2.0F) * (f32)-x->damage_lr;
    if (((vel->x < 0.0F) ? -vel->x : vel->x) > ITRSHELL_STOP_VEL_X) {
        x->attack_state = ATK_NEW;
        ssb64_weapon_update_hit_positions(it);
        copy_damage_stats(w, it);
        rshell_spin_set(w, it);
    } else x->attack_state = ATK_OFF;
    return false;
}
// ref: itRShellCommonProcHit: each hit spends one of its 24; it recoils (and keeps spinning)
static bool rshell_hit(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    if (--v->shell_interact == 0) return true;
    x->damage_status = SSB64_HITSTATUS_NORMAL;
    v->shell_health = (u8)rand_int(w, "item_rshell_health", ITRSHELL_HEALTH_MAX);
    vel->x = ((vel->x * -1.0F) + (ITRSHELL_RECOIL_VEL_X * (f32)x->hit_lr)) * ITRSHELL_RECOIL_MUL_X;
    if (it->situation != SM_GROUND) rshell_spinair_set(w, it);
    else rshell_spin_set(w, it);
    return false;
}
// ref: itRShellCommonProcShield
static bool rshell_shield(World *w, Entity *it)
{
    (void)w;
    vel_set_rebound(it);
    return false;
}
// ref: itRShellCommonProcReflector: turned away from the reflector and sped 60 that way, with no owner
static bool rshell_reflector(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    if (--v->shell_interact == 0) return true;
    Entity *fp = article_owner(w, it);
    f32 fx = fp ? fp->posture.pos.x : it->posture.pos.x;
    if (it->posture.pos.x < fx) {
        it->posture.facing = -1;
        if (vel->x >= 0.0F) { vel->x = -vel->x; v->shell_vel_x = -v->shell_vel_x; }
    } else {
        it->posture.facing = +1;
        if (vel->x < 0.0F) { vel->x = -vel->x; v->shell_vel_x = -v->shell_vel_x; }
    }
    vel->x += ITRSHELL_ADD_VEL_X * (f32)it->posture.facing;
    clear_owner_stats(it);
    return false;
}
// ref: itRShellSpinUpdateFollowPlayer / itRShellSpinSearchFollowPlayer: on the ground it pulls toward the nearest fighter
// (1.2 a frame, at most 70 its own way); slow enough, its hitbox comes back
static void rshell_follow(World *w, Entity *it)
{
    Entity *near = NULL;
    f32 nd = 0.0F;
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER) continue;
        f32 dx = f->posture.pos.x - it->posture.pos.x, dy = f->posture.pos.y - it->posture.pos.y;
        f32 d = (dx * dx) + (dy * dy);
        if (n == 0) nd = d;
        if (nd >= d) { nd = d; near = f; }
        n++;
    }
    if (!near || it->situation != SM_GROUND) return;
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    f32 dist = near->posture.pos.x - it->posture.pos.x;
    v->shell_vel_x = (f32)((dist < 0.0F) ? -1 : +1) * ITRSHELL_MUL_VEL_X;
    vel->x += v->shell_vel_x;
    s32 lr_vel = (vel->x < 0.0F) ? -1 : +1, lr_pull = (v->shell_vel_x < 0.0F) ? -1 : +1;
    if (lr_pull == lr_vel && ((vel->x < 0.0F) ? -vel->x : vel->x) > ITRSHELL_CLAMP_VEL_X)
        vel->x = (f32)it->posture.facing * ITRSHELL_CLAMP_VEL_X;
    if (x->attack_state == ATK_OFF && ((vel->x < 0.0F) ? -vel->x : vel->x) <= ITRSHELL_HIT_INITVEL_X) {
        x->attack_state = ATK_NEW;
        ssb64_weapon_update_hit_positions(it);
    }
    it->posture.facing = (vel->x < 0.0F) ? -1 : +1;
}
// ref: itRShellSpinCheckCollisionEdge: at its floor's end it turns back
static void rshell_edge(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    Vec2 e;
    f32 width = (f32)ITAttributes_map_coll_width(data_ptr(arena(w), ssb64_cweapon(it)->attr));
    s32 line = it->coll.floor_line;
    if (line < 0) return;   // mpCollisionCheckExistLineID
    bool turn;
    if (it->posture.facing == -1) turn = env_floor_edge_l(w, line, &e) && (e.x >= (it->posture.pos.x - width));
    else turn = env_floor_edge_r(w, line, &e) && (e.x <= (it->posture.pos.x + width));
    if (!turn) return;
    it->kin.ch[KIN_SELF].x = -it->kin.ch[KIN_SELF].x;   // itRShellSpinEdgeInvertVelLR
    v->shell_vel_x = -v->shell_vel_x;
    it->posture.facing = (it->posture.facing == -1) ? +1 : -1;
}
// ref: itRShellSpinProcUpdate: its dust, the pull, the floor's ends; 480 frames and it is gone
static bool rshell_spin_update(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    if (v->shell_dust == 0) {
        if (ssb64_fx_live(w)) {
            Vec3 pos = it->posture.pos;
            pos.y += (f32)ITAttributes_map_coll_bottom(data_ptr(arena(w), ssb64_cweapon(it)->attr));
            ssb64_fx_at(w, it, SSB64_EFX_DUST_LIGHT, pos, it->posture.facing, 1.0F, 0);
        }
        v->shell_dust = ITRSHELL_EFFECT_SPAWN_INT;
    }
    v->shell_dust--;
    rshell_follow(w, it);
    rshell_edge(w, it);
    if (v->lifetime == 0) return true;
    v->lifetime--;
    return false;
}
// ref: itRShellSpinProcMap: off the floor it flies on (SpinAir); off a wall it turns back with no owner
static bool rshell_spin_map(World *w, Entity *it)
{
    if (!env_ground(w, it, SM_EDGE_RUN_OFF)) {
        rshell_spinair_set(w, it);
        return false;
    }
    if (it->coll.mask_curr & (SM_COLL_LWALL | SM_COLL_RWALL)) {
        it->kin.ch[KIN_SELF].x = -it->kin.ch[KIN_SELF].x;
        set_spin_vel_lr(w, it);
        clear_owner_stats(it);
        IV(it)->shell_vel_x = -IV(it)->shell_vel_x;
    }
    return false;
}
// ref: itRShellSpinInitVars: at most 70 along x, its lifetime and 24 hits set the first time, no owner
static void rshell_spin_set(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    v->allow_pickup = 0;
    v->pickup_wait = ITEM_PICKUP_WAIT_DEFAULT;
    if (vel->x > ITRSHELL_CLAMP_VEL_X) vel->x = ITRSHELL_CLAMP_VEL_X;
    if (vel->x < -ITRSHELL_CLAMP_VEL_X) vel->x = -ITRSHELL_CLAMP_VEL_X;
    vel->y = 0.0F;
    it->posture.facing = (vel->x < 0.0F) ? -1 : +1;
    if (!v->shell_setup) {
        v->lifetime = ITRSHELL_LIFETIME;
        v->shell_setup = 1;
        v->shell_interact = ITRSHELL_INTERACT_MAX;
    }
    v->shell_dust = ITRSHELL_EFFECT_SPAWN_INT;   // (itRShellSpinAddAnim: presentation)
    ssb64_sfx_play(w, it, FGM_BOMBHEI_WALK_START);
    clear_owner_stats(it);
    it->situation = SM_GROUND;
    set_status(it, ST_SPIN);
}
// ref: itRShellSpinAirInitVars
static void rshell_spinair_set(World *w, Entity *it)
{
    (void)w;
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    IV(it)->allow_pickup = 0;
    if (vel->x > ITRSHELL_CLAMP_AIR_X) vel->x = ITRSHELL_CLAMP_AIR_X;
    if (vel->x < -ITRSHELL_CLAMP_AIR_X) vel->x = -ITRSHELL_CLAMP_AIR_X;
    it->posture.facing = (vel->x < 0.0F) ? -1 : +1;
    clear_owner_stats(it);
    it->situation = SM_AIR;
    set_status(it, ST_SPINAIR);
}

// --- the Bob-omb (ref: itbombhei.c) ----------------------------------------------------------------------------------------

static void bombhei_walk_set(World *w, Entity *it);
static void bombhei_explode_wait_set(World *w, Entity *it);
static void bombhei_hitstatus(Entity *it, u8 st)   // itBombHeiCommonSetHitStatusNormal / None
{
    ssb64_weapon(it)->damage_status = st;
    ssb64_weapon_sync(it);
}
// ref: itBombHeiWaitSetStatus, itBombHeiFallSetStatus
static void bombhei_wait_set(World *w, Entity *it)
{
    (void)w;
    set_ground_allow_pickup(it);
    bombhei_hitstatus(it, SSB64_HITSTATUS_NORMAL);
    set_status(it, ST_WAIT);
}
static void bombhei_fall_set(World *w, Entity *it)
{
    (void)w;
    IV(it)->allow_pickup = 0;
    it->situation = SM_AIR;
    bombhei_hitstatus(it, SSB64_HITSTATUS_NORMAL);
    set_status(it, ST_FALL);
}
static void bombhei_dropped_set(World *w, Entity *it)
{
    (void)w;
    bombhei_hitstatus(it, SSB64_HITSTATUS_NORMAL);
    set_status(it, ST_DROPPED);
}
// ref: itBombHeiCommonCheckMakeDustEffect: on the floor (or always) the double dust at its feet
static void bombhei_dust(World *w, Entity *it, bool always)
{
    if (!ssb64_fx_live(w) || (!(it->coll.mask_curr & SM_COLL_FLOOR) && !always)) return;
    Vec3 pos = it->posture.pos;
    pos.y += (f32)ITAttributes_map_coll_bottom(data_ptr(arena(w), ssb64_cweapon(it)->attr));
    ssb64_fx_at(w, it, SSB64_EFX_DUST_HEAVY_DOUBLE, pos, it->posture.facing, 1.0F, 0);
}
// ref: itBombHeiCommonClearVelSetExplode (itBombHeiCommonSetExplode, itBombHeiExplodeSetStatus): the model hidden, a sparkle at
// 1.4 and a quake, ExplodeL as its hit sound, no owner, and the fire hitbox of its attack events
static void bombhei_explode(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    x->damage_status = SSB64_HITSTATUS_NONE;
    if (ssb64_fx_live(w)) {
        ssb64_fx_at(w, it, SSB64_EFX_SPARKLE_WHITE_MULTI_EXPLODE, it->posture.pos, 0, ITBOMBHEI_EXPLODE_SCALE, 0);
        ssb64_fx_at(w, it, SSB64_EFX_QUAKE, it->posture.pos, 0, 0.0F, 1);
    }
    v->hidden = 1;
    v->hit_fgm = FGM_EXPLODE_L;
    ssb64_weapon_refresh_attack(it);   // itMainRefreshAttackColl
    clear_owner_stats(it);
    v->multi = 0;   // itBombHeiExplodeInitVars
    v->throw_mul = 1.0F;
    v->event_id = 0;
    x->can_hop = 0;   // (itBombHeiCommonUpdateAttackEvent sets these with each event; can_rehit_item: items' hits on items)
    x->can_reflect = 0;
    x->can_setoff = 0;
    x->element = 1;   // nGMHitElementFire
    attack_event(w, it, BOMBHEI_ATTACK_EVENTS);
    set_status(it, ST_BH_EXPLODE);
    ssb64_sfx_play(w, it, FGM_EXPLODE_L);
}
// ref: itBombHeiCommonProcHit (the Wait's, the Fall's damage, the Thrown's and the Dropped's hits)
static bool bombhei_hit(World *w, Entity *it) { bombhei_explode(w, it); return false; }
// ref: itBombHeiExplodeCommonProcHit (the walk's hits): the dust, then the explosion
static bool bombhei_walk_hit(World *w, Entity *it)
{
    bombhei_dust(w, it, true);
    bombhei_explode(w, it);
    return false;
}
// ref: itBombHeiExplodeMapProcUpdate (status 6, entered by a thrown or dropped one touching the map)
static bool bombhei_explode_map_update(World *w, Entity *it)
{
    bombhei_dust(w, it, false);
    bombhei_explode(w, it);
    return false;
}
// ref: itBombHeiExplodeProcUpdate
static bool bombhei_explode_update(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    attack_event(w, it, BOMBHEI_ATTACK_EVENTS);
    v->multi++;
    return v->multi == ITBOMBHEI_EXPLODE_LIFETIME;
}
// ref: itBombHeiCommonSetWalkLR (the walk's display list, left or right: the presentation's, from the facing)
static void bombhei_walk_lr(Entity *it, bool right)
{
    it->posture.facing = right ? +1 : -1;
    IV(it)->dl_left = !right;
    it->kin.ch[KIN_SELF].x = right ? ITBOMBHEI_WALK_VEL_X : -ITBOMBHEI_WALK_VEL_X;
}
// ref: itBombHeiWalkUpdateEffect: the fuse's smoke every 4 frames
static void bombhei_smoke(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    if (v->shell_dust == 0) {
        if (ssb64_fx_live(w)) {
            Vec3 pos = it->posture.pos;
            pos.y += 120.0F;
            ssb64_fx_at(w, it, SSB64_EFX_DUST_LIGHT, pos, it->posture.facing, 1.0F, 0);
        }
        v->shell_dust = ITBOMBHEI_SMOKE_WAIT;
    }
    v->shell_dust--;
}
// ref: the floor's-end test of itBombHeiWalkProcUpdate / itBombHeiWalkInitVars: at its floor's end it turns back
static void bombhei_edge(World *w, Entity *it)
{
    f32 width = (f32)ITAttributes_map_coll_width(data_ptr(arena(w), ssb64_cweapon(it)->attr));
    s32 line = it->coll.floor_line;
    Vec2 e;
    if (line < 0) return;   // mpCollisionCheckExistLineID
    if (it->posture.facing == -1) {
        if (env_floor_edge_l(w, line, &e) && e.x >= (it->posture.pos.x - width)) bombhei_walk_lr(it, true);
    } else if (env_floor_edge_r(w, line, &e) && e.x <= (it->posture.pos.x + width)) bombhei_walk_lr(it, false);
}
// ref: itBombHeiWaitProcUpdate: 180 frames resting, then it walks toward the side with more fighters (a tie: RandIntRange(2))
static bool bombhei_wait_update(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    if (v->multi == ITBOMBHEI_WALK_WAIT) {
        s32 lr = 0;   // itBombHeiWalkGetLR: +1 for each fighter to its left, -1 for each to its right
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *f = &w->entities[i];
            if (f->kind == SM_KIND_FIGHTER) lr += ((it->posture.pos.x - f->posture.pos.x) < 0.0F) ? -1 : +1;
        }
        if (lr == 0) lr = rand_int(w, "bombhei_walk_lr", 2) - 1;
        bombhei_walk_lr(it, lr < 0);
        bombhei_walk_set(w, it);
    }
    v->multi++;
    return false;
}
static bool bombhei_wait_map(World *w, Entity *it) { map_wait(w, it, bombhei_fall_set); return false; }
static bool bombhei_fall_map(World *w, Entity *it) { return map_destroy_dropped(w, it, bombhei_wait_set); }
// ref: itBombHeiThrownProcMap / itBombHeiDroppedProcMap (itMapCheckMapProcAll): any touch of the map, and it explodes next
static bool bombhei_thrown_map(World *w, Entity *it)
{
    map_test_floor(w, it);
    if (it->coll.mask_curr & ITEM_MAIN_MASK) {
        bombhei_hitstatus(it, SSB64_HITSTATUS_NORMAL);
        set_status(it, ST_BH_EXPLODE_MAP);
    }
    return false;
}
// ref: itBombHeiWalkInitVars / itBombHeiWalkSetStatus: no pick-up, its walk's hitbox, no owner, the fuse
static void bombhei_walk_set(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    bombhei_hitstatus(it, SSB64_HITSTATUS_NORMAL);
    v->allow_pickup = 0;
    v->multi = 0;
    v->shell_dust = ITBOMBHEI_SMOKE_WAIT;
    ssb64_weapon_refresh_attack(it);
    bombhei_edge(w, it);   // (the walk's texture animation: the presentation's)
    clear_owner_stats(it);
    ssb64_sfx_play(w, it, FGM_BOMBHEI_FUSE);
    set_status(it, ST_BH_WALK);
}
// ref: itBombHeiWalkProcUpdate: its smoke, the floor's ends; after 480 frames it stops and flashes
static bool bombhei_walk_update(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    bombhei_smoke(w, it);
    bombhei_edge(w, it);
    if (v->multi == ITBOMBHEI_FLASH_WAIT) {
        it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        bombhei_explode_wait_set(w, it);
    }
    v->multi++;
    return false;
}
// ref: itBombHeiWalkProcMap: off its floor's end it drops; a wall turns it
static bool bombhei_walk_map(World *w, Entity *it)
{
    map_wait(w, it, bombhei_dropped_set);
    if (it->coll.mask_curr & SM_COLL_LWALL) bombhei_walk_lr(it, false);
    if (it->coll.mask_curr & SM_COLL_RWALL) bombhei_walk_lr(it, true);
    return false;
}
// ref: itBombHeiExplodeWaitInitVars (its critical colour animation, ColAnimItemBombHeiCritical for 90: presentation)
static void bombhei_explode_wait_set(World *w, Entity *it)
{
    (void)w;
    bombhei_hitstatus(it, SSB64_HITSTATUS_NORMAL);
    IV(it)->multi = 0;
    set_status(it, ST_BH_EXPLODE_WAIT);
}
// ref: itBombHeiExplodeWaitProcUpdate: 90 frames, then the dust and the explosion (ExplodeL a second time)
static bool bombhei_explode_wait_update(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    bombhei_smoke(w, it);
    if (v->multi == ITBOMBHEI_EXPLODE_WAIT) {
        bombhei_dust(w, it, true);
        bombhei_explode(w, it);
        ssb64_sfx_play(w, it, FGM_EXPLODE_L);
    }
    v->multi++;
    return false;
}
static bool bombhei_explode_wait_map(World *w, Entity *it) { map_wait(w, it, bombhei_dropped_set); return false; }

// --- the Motion-Sensor Bomb (ref: itmsbomb.c) ------------------------------------------------------------------------------

static void msbomb_coll_box(Entity *it)   // ITMSBOMB_COLL_SIZE all round (its Thrown, Dropped and Attached)
{
    Diamond d = { ITMSBOMB_COLL_SIZE, -ITMSBOMB_COLL_SIZE, 0.0F, -ITMSBOMB_COLL_SIZE, ITMSBOMB_COLL_SIZE };
    it->coll.diamond = it->coll.diamond_prev = d;
}
static void msbomb_wait_set(World *w, Entity *it) { (void)w; set_ground_allow_pickup(it); set_status(it, ST_WAIT); }
static void msbomb_fall_set(World *w, Entity *it)
{
    (void)w;
    IV(it)->allow_pickup = 0;
    it->situation = SM_AIR;
    set_status(it, ST_FALL);
}
static bool msbomb_wait_map(World *w, Entity *it) { map_wait(w, it, msbomb_fall_set); return false; }
static bool msbomb_fall_map(World *w, Entity *it) { return map_destroy_dropped(w, it, msbomb_wait_set); }
// ref: itMSBombCommonProcHit (its Thrown's and Dropped's hits): it bounces off
static bool msbomb_hit(World *w, Entity *it) { (void)w; vel_set_rebound(it); return false; }
// ref: itMSBombAttachedUpdateSurface: the line it touches (a floor or ceiling before a wall), its DObj turned to it
static void msbomb_surface(Entity *it)
{
    const CollState *c = &it->coll;
    ItemVars *v = IV(it);
    Vec2 n = { 0.0F, 1.0F };
    if (c->mask_curr & (SM_COLL_CEIL | SM_COLL_FLOOR)) {
        if (c->mask_curr & SM_COLL_CEIL) { n = c->ceil_normal; v->attach_line = c->ceil_line; }
        if (c->mask_curr & SM_COLL_FLOOR) { n = c->floor_normal; v->attach_line = c->floor_line; }
    } else {
        if (c->mask_curr & SM_COLL_LWALL) { n = c->lwall_normal; v->attach_line = c->lwall_line; }
        if (c->mask_curr & SM_COLL_RWALL) { n = c->rwall_normal; v->attach_line = c->rwall_line; }
    }
    ssb64_weapon(it)->rotate.z = syUtilsArcTan2(n.y, n.x) - F_CST_DTOR32(90.0F);
}
// ref: itMSBombAttachedInitVars / itMSBombAttachedSetStatus: stuck where it touched, armed, no hitbox, no owner, MSBombAttach
// (its thrower's rumble: the pad's)
static void msbomb_attach_set(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    msbomb_coll_box(it);
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    IV(it)->armed = 1;
    msbomb_surface(it);
    x->damage_status = SSB64_HITSTATUS_NORMAL;
    x->attack_state = ATK_OFF;
    ssb64_sfx_play(w, it, FGM_MSBOMB_ATTACH);
    clear_owner_stats(it);
    set_status(it, ST_MS_ATTACHED);
}
// ref: itMSBombThrownProcMap / itMSBombDroppedProcMap (itMapCheckMapProcAll): any touch of the map arms it there
static bool msbomb_thrown_map(World *w, Entity *it)
{
    map_test_floor(w, it);
    if (it->coll.mask_curr & ITEM_MAIN_MASK) msbomb_attach_set(w, it);
    return false;
}
// ref: itMSBombExplodeInitStatusVars, itMSBombExplodeInitVars: the dust (on a floor, when asked), a sparkle at 1.2 and a quake,
// the model hidden, its hit sound ExplodeL and the fire hitbox of its events
static void msbomb_explode(World *w, Entity *it, bool dust)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    if (ssb64_fx_live(w)) {
        if (dust && (it->coll.mask_curr & SM_COLL_FLOOR)) {   // itMSBombExplodeMakeEffect
            Vec3 pos = it->posture.pos;
            pos.y += (f32)ITAttributes_map_coll_bottom(data_ptr(arena(w), x->attr));
            ssb64_fx_at(w, it, SSB64_EFX_DUST_HEAVY_DOUBLE, pos, it->posture.facing, 1.0F, 0);
        }
        ssb64_fx_at(w, it, SSB64_EFX_SPARKLE_WHITE_MULTI_EXPLODE, it->posture.pos, 0, ITMSBOMB_EXPLODE_SCALE, 0);
        ssb64_fx_at(w, it, SSB64_EFX_QUAKE, it->posture.pos, 0, 0.0F, 1);
    }
    ssb64_weapon_refresh_attack(it);   // itMainRefreshAttackColl
    v->multi = 0;
    v->event_id = 0;
    v->throw_mul = 1.0F;
    v->hit_fgm = FGM_EXPLODE_L;
    x->damage_status = SSB64_HITSTATUS_NONE;
    x->can_hop = 0;
    x->can_reflect = 0;
    x->can_setoff = 0;
    x->element = 1;   // nGMHitElementFire
    attack_event(w, it, MSBOMB_ATTACK_EVENTS);
    set_status(it, ST_MS_EXPLODE);
    v->hidden = 1;
}
// ref: itMSBombCommonProcDamage (armed, any hit sets it off)
static bool msbomb_damage(World *w, Entity *it)
{
    ssb64_sfx_play(w, it, FGM_EXPLODE_L);
    msbomb_explode(w, it, false);
    return false;
}
// ref: itMSBombAttachedProcUpdate / itMSBombDetachedProcUpdate: 100 frames to arm, then a fighter's middle (its map box's top
// halved above its position) within 400 sets it off (each fighter in range, in the fighters' order)
static void msbomb_detect(World *w, Entity *it, bool dust)
{
    ItemVars *v = IV(it);
    if (v->multi < ITMSBOMB_DETECT_FIGHTER_DELAY) {
        v->multi++;
        return;
    }
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER) continue;
        Vec3 fp = f->posture.pos;
        fp.y += (f32)FTAttributes_map_coll_top(ssb64_attr(w, f)) * 0.5F;
        f32 dx = fp.x - it->posture.pos.x, dy = fp.y - it->posture.pos.y, dz = fp.z - it->posture.pos.z;
        if (((dx * dx) + (dy * dy) + (dz * dz)) < ITMSBOMB_DETECT_FIGHTER_RADIUS) msbomb_explode(w, it, dust);
    }
}
static bool msbomb_attached_update(World *w, Entity *it) { msbomb_detect(w, it, true); return false; }
// ref: itMSBombDetachedInitVars / SetStatus: its line gone, it falls armed
static void msbomb_detach_set(World *w, Entity *it)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(it);
    x->damage_status = SSB64_HITSTATUS_NORMAL;
    x->attack_state = ATK_OFF;
    clear_owner_stats(it);
    set_status(it, ST_MS_DETACHED);
}
// ref: itMSBombAttachedProcMap: its line gone (mpCollisionCheckExistLineID), it comes off
static bool msbomb_attached_map(World *w, Entity *it)
{
    if (env_line_kind(w, IV(it)->attach_line) < 0) msbomb_detach_set(w, it);
    return false;
}
static bool msbomb_detached_update(World *w, Entity *it)
{
    gravity(it);
    msbomb_detect(w, it, false);
    return false;
}
// ref: itMSBombExplodeProcUpdate
static bool msbomb_explode_update(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    attack_event(w, it, MSBOMB_ATTACK_EVENTS);
    v->multi++;
    return v->multi == ITMSBOMB_EXPLODE_LIFETIME;
}

// --- the bumper (ref: itnbumper.c) --------------------------------------------------------------------------------------------

// The bumper's swell after a hit: 2 down to 1 over ITBUMPER_HIT_SCALE frames (x, y and z in the air, x and z set)
static void nbumper_swell(Entity *it, bool y)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    if (v->multi != 0) {
        f32 sc = 2.0F - ((f32)(10 - (s32)v->multi) * 0.1F);
        x->scale.x = x->scale.z = sc;
        if (y) x->scale.y = sc;
        v->multi--;
    } else x->scale = v3(1.0F, 1.0F, 1.0F);
}
// ref: the damage_all_delay countdown of itNBumperFallProcUpdate / ThrownProcUpdate / HitAirProcUpdate
static void nbumper_damage_all(Entity *it)
{
    ItemVars *v = IV(it);
    if (v->shell_all_delay == 0) {
        clear_owner_stats(it);
        v->shell_all_delay = -1;
    }
    if (v->shell_all_delay != -1) v->shell_all_delay--;
}
// ref: the hit flash's end (itNBumperAttachedProcUpdate, itNBumperHitAirProcUpdate)
static void nbumper_flash(Entity *it)
{
    ItemVars *v = IV(it);
    if (v->hit_anim == 0 && v->lit) v->lit = 0;
    else v->hit_anim--;
}
// ref: itNBumperFallProcUpdate
static bool nbumper_fall_update(World *w, Entity *it)
{
    (void)w;
    gravity(it);
    nbumper_swell(it, true);
    nbumper_damage_all(it);
    update_spin(it);
    return false;
}
// ref: itNBumperThrownProcUpdate
static bool nbumper_thrown_update(World *w, Entity *it)
{
    (void)w;
    gravity(it);
    nbumper_damage_all(it);
    update_spin(it);
    return false;
}
static void nbumper_wait_set(World *w, Entity *it) { (void)w; set_ground_allow_pickup(it); set_status(it, ST_WAIT); }
static void nbumper_fall_set(World *w, Entity *it)
{
    (void)w;
    IV(it)->allow_pickup = 0;
    it->situation = SM_AIR;
    set_status(it, ST_FALL);
}
static bool nbumper_wait_map(World *w, Entity *it) { map_wait(w, it, nbumper_fall_set); return false; }
static bool nbumper_fall_map(World *w, Entity *it) { return map_destroy_dropped(w, it, nbumper_wait_set); }
static void nbumper_tall(Entity *it)   // map_coll top and bottom ITBUMPER_COLL_SIZE
{
    it->coll.diamond.top = it->coll.diamond_prev.top = ITBUMPER_COLL_SIZE;
    it->coll.diamond.bottom = it->coll.diamond_prev.bottom = -ITBUMPER_COLL_SIZE;
}
// ref: itNBumperDroppedSetStatus (and the Thrown's, from the release)
static void nbumper_dropped_set(World *w, Entity *it)
{
    (void)w;
    IV(it)->shell_all_delay = ITBUMPER_DAMAGE_ALL_WAIT;
    nbumper_tall(it);
    set_status(it, ST_DROPPED);
}
// ref: itNBumperAttachedSetModelPitch: its floor's line, the model along it
static void nbumper_pitch(Entity *it)
{
    IV(it)->attach_line = it->coll.floor_line;
    ssb64_weapon(it)->rotate.z = syUtilsArcTan2(it->coll.floor_normal.y, it->coll.floor_normal.x) - F_CLC_DTOR32(90.0F);
}
// ref: itNBumperAttachedInitVars / SetStatus: set where it landed (the Wait list and MObj: the model's), for 360 frames, no owner
static void nbumper_attach_set(World *w, Entity *it)
{
    (void)w;
    ItemVars *v = IV(it);
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    v->armed = 1;
    v->lit = 0;   // (gcRemoveMObjAll / gcAddMObjForDObj: a fresh MObj, palette 0)
    ssb64_weapon(it)->scale = v3(1.0F, 1.0F, 1.0F);
    nbumper_tall(it);
    nbumper_pitch(it);
    v->lifetime = ITBUMPER_LIFETIME;
    clear_owner_stats(it);
    set_status(it, ST_NB_ATTACHED);
}
// ref: itNBumperThrownProcMap (itMapCheckMapReboundProcNoFloor): the floor sets it; walls and the ceiling bounce it at 0.8
static bool nbumper_thrown_map(World *w, Entity *it)
{
    if (map_test_floor(w, it)) nbumper_attach_set(w, it);
    if (collide_all_rebound(w, it, 0.8F)) set_spin_vel_lr(w, it);
    return false;
}
// ref: itNBumperHitAirSetStatus
static void nbumper_hitair_set(Entity *it)
{
    IV(it)->shell_all_delay = ITBUMPER_DAMAGE_ALL_WAIT;
    set_status(it, ST_NB_HITAIR);
}
// ref: itNBumperThrownProcHit: off what it hit, back and up, swollen and lit
static bool nbumper_thrown_hit(World *w, Entity *it)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    x->scale = v3(2.0F, 2.0F, 2.0F);
    v->hit_anim = ITBUMPER_HIT_ANIM_LENGTH;
    v->lit = 1;
    it->kin.ch[KIN_SELF].x = ITBUMPER_REBOUND_AIR_X * (f32)x->hit_lr;
    it->kin.ch[KIN_SELF].y = ITBUMPER_REBOUND_AIR_Y;
    v->multi = ITBUMPER_HIT_SCALE;
    nbumper_hitair_set(it);
    return false;
}
// ref: itNBumperThrownProcShield
static bool nbumper_thrown_shield(World *w, Entity *it)
{
    (void)w;
    vel_set_rebound(it);
    clear_owner_stats(it);
    return false;
}
// ref: itNBumperThrownProcReflector
static bool nbumper_thrown_reflector(World *w, Entity *it)
{
    common_reflector(w, it);
    clear_owner_stats(it);
    return false;
}
// ref: itNBumperAttachedProcHit: it swells, lights and slides back from what it hit
static bool nbumper_attached_hit(World *w, Entity *it)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    x->scale.x = x->scale.z = 2.0F;
    v->hit_anim = ITBUMPER_HIT_ANIM_LENGTH;
    v->lit = 1;
    it->posture.facing = -x->hit_lr;
    it->kin.ch[KIN_SELF].x = (f32)x->hit_lr * ITBUMPER_REBOUND_VEL_X;
    v->multi = ITBUMPER_HIT_SCALE;
    return false;
}
// ref: itNBumperAttachedProcReflector: a reflector sends it the reflector's way
static bool nbumper_attached_reflector(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    Entity *fp = article_owner(w, it);
    s32 lr = fp ? fp->posture.facing : 1;
    x->scale.x = x->scale.z = 2.0F;
    v->hit_anim = ITBUMPER_HIT_ANIM_LENGTH;
    v->lit = 1;
    it->kin.ch[KIN_SELF].x = (f32)-lr * ITBUMPER_REBOUND_VEL_X;
    it->posture.facing = lr;
    v->multi = ITBUMPER_HIT_SCALE;
    clear_owner_stats(it);
    return false;
}
static void nbumper_disappear_set(Entity *it);
// ref: itNBumperAttachedProcUpdate: the flash, the floor's ends and the swell stop its slide; 360 frames and it goes
static bool nbumper_attached_update(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    f32 width = (f32)ITAttributes_map_coll_width(data_ptr(arena(w), ssb64_cweapon(it)->attr));
    s32 line = it->coll.floor_line;
    Vec2 e;
    nbumper_flash(it);
    if (env_line_kind(w, line) >= 0) {
        if (it->posture.facing == -1) {
            if (env_floor_edge_l(w, line, &e) && e.x >= (it->posture.pos.x - width)) it->kin.ch[KIN_SELF].x = 0.0F;
        } else if (env_floor_edge_r(w, line, &e) && e.x <= (it->posture.pos.x + width)) it->kin.ch[KIN_SELF].x = 0.0F;
    }
    if (v->multi < ITBUMPER_STOPVEL_WAIT) it->kin.ch[KIN_SELF].x = 0.0F;
    nbumper_swell(it, false);
    if (v->lifetime == 0) nbumper_disappear_set(it);
    v->lifetime--;
    return false;
}
// ref: itNBumperAttachedProcMap: off its floor it drops; its line gone, it drops unlit; else, settled, it follows the floor
static bool nbumper_attached_map(World *w, Entity *it)
{
    if (!env_ground(w, it, SM_EDGE_RUN_OFF)) {
        nbumper_dropped_set(w, it);
        return false;
    }
    if (env_line_kind(w, IV(it)->attach_line) < 0) {
        nbumper_dropped_set(w, it);
        ssb64_weapon(it)->scale = v3(1.0F, 1.0F, 1.0F);
        IV(it)->lit = 0;
    } else if (IV(it)->multi == 0) nbumper_pitch(it);
    return false;
}
// ref: itNBumperHitAirProcUpdate
static bool nbumper_hitair_update(World *w, Entity *it)
{
    (void)w;
    nbumper_flash(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];   // itMainApplyGravityClampTVel(ITBUMPER_GRAVITY_HIT, ITBUMPER_TVEL)
    vel->y -= ITBUMPER_GRAVITY_HIT;
    f32 mag = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y)), tvel = kind_info(it)->tvel;
    if (mag > tvel) {
        vel->x = (vel->x / mag) * tvel;
        vel->y = (vel->y / mag) * tvel;
    }
    nbumper_swell(it, true);
    nbumper_damage_all(it);
    return false;
}
// ref: itNBumperGDisappearSetStatus / ProcUpdate: no hitbox, blinking for 60 frames
static void nbumper_disappear_set(Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    v->lit = 0;
    x->scale = v3(1.0F, 1.0F, 1.0F);
    v->lifetime = ITBUMPER_DESPAWN_TIMER;
    v->hidden = 0;
    x->attack_state = ATK_OFF;
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    set_status(it, ST_NB_DISAPPEAR);
}
static bool nbumper_disappear_update(World *w, Entity *it)
{
    (void)w;
    ItemVars *v = IV(it);
    if (v->lifetime == 0) return true;
    if ((v->lifetime % 2) != 0) v->hidden ^= 1;
    v->lifetime--;
    return false;
}

// --- the items' music (ref: ftparam.c ftParamGetItemMusicLength, ftParamTryPlayItemMusic, ftParamTryUpdateItemMusic) --------

// ref: ftParamGetItemMusicLength (the Star's BGM gets the hammer's length and the hammer's the Star's, as the game has them)
static s32 music_length(u32 bgm) { return (bgm == BGM_STAR) ? ITHAMMER_BGM_DURATION : (bgm == BGM_HAMMER) ? ITSTAR_BGM_DURATION : 0; }
static void music_set(World *w, u8 bgm)
{
    SSB64World *sw = ssb64_world(w);
    sw->item_bgm = bgm;
    u32 a[1] = { bgm };
    sim_emit_game(w, SM_GAME_SSB64, SSB64_EV_BGM, a, 1);   // syAudioPlayBGM (the presentation's music)
}
void ssb64_item_music_play(World *w, u32 bgm)
{
    if (music_length(bgm) >= music_length(ssb64_world(w)->item_bgm)) music_set(w, (u8)bgm);
}
void ssb64_item_music_update(World *w)
{
    u32 play = 0;
    s32 length = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_SSB64) continue;
        u32 bgm = 0;
        if (ssb64_hammer_held(w, f)) bgm = BGM_HAMMER;
        if (ssb64_ext(f)->star_tics > ITSTAR_WARN_BEGIN_FRAME) bgm = BGM_STAR;
        if (length < music_length(bgm)) { length = music_length(bgm); play = bgm; }
    }
    if (play != ssb64_world(w)->item_bgm) music_set(w, (u8)play);
}

// --- the hammer (ref: ithammer.c, fthammer.c ftHammerUpdateStats) -----------------------------------------------------------

bool ssb64_hammer_held(World *w, Entity *fp)
{
    Entity *it = ssb64_held_item(w, fp);
    return it && ssb64_item_is_common(it->art.kind) && ikind_of(it) == SSB64_IT_HAMMER;
}
// ref: itHammerCommonProcHit (thrown or dropped): its hitbox off, it bounces
static bool hammer_hit(World *w, Entity *it)
{
    (void)w;
    ssb64_weapon(it)->attack_state = ATK_OFF;
    ssb64_weapon_sync(it);
    vel_set_rebound(it);
    return false;
}
// ref: ftHammerUpdateStats (ftMainProcUpdateInterrupt, after the heal; not in LightGet): the time runs out, the hammer goes,
// the music comes back and a hammer status ends in Wait or Fall (its warning colour animation: presentation)
void ssb64_hammer_tick(World *w, Entity *fp)
{
    SSB64Ext *x = ssb64_ext(fp);
    if (fp->sm.id == 100 || !ssb64_hammer_held(w, fp)) return;   // (not in nFTCommonStatusLightGet)
    if (x->hammer_tics != 0) x->hammer_tics--;
    // (hammer_tics == ITHAMMER_WARN_BEGIN_FRAME: itHammerCommonSetColAnim, the item's flashing: item colour animations aren't drawn)
    if (x->hammer_tics == 0) {
        Entity *it = ssb64_held_item(w, fp);
        x->item = SM_NO_ENTITY;   // itMainDestroyItem (held): the hand is empty
        ssb64_weapon_destroy(w, it);
        ssb64_item_music_update(w);
        if (fp->sm.id >= 146 && fp->sm.id <= 151) ssb64s_wait_or_fall(w, fp);   // ftHammerCheckStatusHammerAll
        ssb64_fx_colanim(w, fp, SSB64_COLANIM_RESET, 0);   // (the hammer's colour animation, when it is on)
    }
}

// --- the Starman (ref: itstar.c; ftmain.c ftMainUpdateDamageStatItem's Touch branch, ftMainProcUpdateInterrupt) ----------------

// ref: itStarCommonProcUpdate: its hitbox comes on after ITSTAR_INTERACT_DELAY frames
static bool starman_update(World *w, Entity *it)
{
    (void)w;
    gravity(it);
    ItemVars *v = IV(it);
    v->multi--;
    if (v->multi == 0) ssb64_weapon_refresh_attack(it);   // itMainRefreshAttackColl
    update_spin(it);
    return false;
}
// ref: itStarCommonProcMap: off the walls and the ceiling, and a hop from every floor
static bool starman_map(World *w, Entity *it)
{
    bool floor = map_test_floor(w, it);   // itMapTestAllCollisionFlag(MAP_FLAG_FLOOR)
    if (collide_all_rebound(w, it, 1.0F)) set_spin_vel_lr(w, it);   // ITSTAR_MAP_REBOUND_COMMON
    if (floor) {
        it->kin.ch[KIN_SELF].y = ITSTAR_BOUNCE_Y;
        ssb64_sfx_play_global(w, FGM_STAR_MAP_COLLIDE);
    }
    return false;
}
// ref: itStarCommonProcHit: taken, it goes
static bool starman_hit(World *w, Entity *it) { (void)w; (void)it; return true; }

// ref: ftMainUpdateDamageStatItem (nITTypeTouch, nITKindStar): no damage; the fighter is invincible for 600 frames
bool ssb64_item_touch(World *w, Entity *it, Entity *fp)
{
    if (!ssb64_item_is_common(it->art.kind) || IV(it)->type != TYPE_TOUCH) return false;
    if (ikind_of(it) == SSB64_IT_STAR) {
        SSB64Weapon *x = ssb64_weapon(it);
        x->attack_state = ATK_OFF;
        ssb64_weapon_sync(it);
        x->hit_normal_damage = 1;
        SSB64Ext *fx = ssb64_ext(fp);   // ftParamSetStarHitStatusInvincible
        fx->star_invincible = 1;
        fx->star_tics = ITSTAR_INVINCIBLE_TIME;
        ssb64_fx_colanim(w, fp, COLANIM_STAR, 0);
        ssb64_item_music_play(w, BGM_STAR);
        ssb64_sfx_play_global(w, FGM_STAR_GET);
    }
    return true;
}
// ref: ftMainProcUpdateInterrupt's star_invincible_tics (before the heal)
void ssb64_star_tick(World *w, Entity *fp)
{
    SSB64Ext *x = ssb64_ext(fp);
    if (x->star_tics == 0) return;
    x->star_tics--;
    if (x->star_tics == 0) {
        x->star_invincible = 0;
        ssb64_fx_colanim(w, fp, SSB64_COLANIM_RESET, 0);   // (when the Star's colour animation is the one on)
    } else if (x->star_tics == ITSTAR_WARN_BEGIN_FRAME) ssb64_item_music_update(w);
}

// --- the status tables (ref: each kind's dIT*StatusDescs; the kind's ITDesc is its Fall) -----------------------------------

#define D(k) .kind = SSB64_WP_ITEM(k), .name = NULL
static const SSB64WeaponDesc kGeneric[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = wait_map },
    [ST_FALL] = { .proc_update = fall_update, .proc_map = fall_map },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = fall_update, .proc_map = fall_map },
    [ST_DROPPED] = { .proc_update = fall_update, .proc_map = fall_map },
    [ST_EXPLODE] = { 0 },
};
static const SSB64WeaponDesc kBox[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = wait_map, .proc_damage = container_damage },
    [ST_FALL] = { .proc_update = fall_update, .proc_map = fall_map },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = fall_update, .proc_map = container_thrown_map, .proc_hit = container_hit, .proc_shield = container_hit,
                    .proc_setoff = container_hit, .proc_reflector = container_hit, .proc_damage = container_damage },
    [ST_DROPPED] = { .proc_update = fall_update, .proc_map = fall_map, .proc_hit = container_hit, .proc_shield = container_hit,
                     .proc_setoff = container_hit, .proc_reflector = container_hit, .proc_damage = container_damage },
    [ST_EXPLODE] = { .proc_update = explode_update },
};
// ref: dITTaruStatusDescs (its Thrown and Dropped bounce and roll; the roll breaks on a wall)
static const SSB64WeaponDesc kTaru[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = wait_map, .proc_damage = container_damage },
    [ST_FALL] = { .proc_update = taru_fall_update, .proc_map = fall_map },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = taru_fall_update, .proc_map = taru_thrown_map, .proc_hit = container_hit, .proc_shield = container_hit,
                    .proc_setoff = container_hit, .proc_reflector = container_hit, .proc_damage = container_damage },
    [ST_DROPPED] = { .proc_update = taru_fall_update, .proc_map = taru_thrown_map, .proc_hit = container_hit, .proc_shield = container_hit,
                     .proc_setoff = container_hit, .proc_reflector = container_hit, .proc_damage = container_damage },
    [ST_EXPLODE] = { .proc_update = explode_update },
    [ST_ROLL] = { .proc_update = taru_roll_update, .proc_map = taru_roll_map, .proc_hit = container_hit, .proc_shield = container_hit,
                  .proc_setoff = container_hit, .proc_reflector = container_hit, .proc_damage = container_damage },
};
// ref: dITGShellStatusDescs
static const SSB64WeaponDesc kGShell[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = gshell_wait_map, .proc_damage = gshell_damage },
    [ST_FALL] = { .proc_update = gshell_fall_update, .proc_map = gshell_fall_map },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = gshell_fall_update, .proc_map = gshell_thrown_map, .proc_hit = gshell_hit, .proc_shield = gshell_shield,
                    .proc_hop = common_hop, .proc_setoff = gshell_shield, .proc_reflector = common_reflector, .proc_damage = gshell_damage },
    [ST_DROPPED] = { .proc_update = gshell_fall_update, .proc_map = gshell_thrown_map, .proc_hit = gshell_hit, .proc_shield = gshell_shield,
                     .proc_hop = common_hop, .proc_setoff = gshell_shield, .proc_reflector = common_reflector, .proc_damage = gshell_damage },
    [ST_SPIN] = { .proc_update = gshell_spin_update, .proc_map = gshell_spin_map, .proc_hit = gshell_hit, .proc_shield = gshell_hit,
                  .proc_reflector = common_reflector, .proc_damage = gshell_spin_damage },
    [ST_SPINAIR] = { .proc_update = gshell_fall_update, .proc_map = gshell_thrown_map, .proc_hit = gshell_hit, .proc_shield = gshell_hit,
                     .proc_reflector = common_reflector, .proc_damage = gshell_spin_damage },
};
// ref: dITRShellStatusDescs
static const SSB64WeaponDesc kRShell[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = rshell_wait_map, .proc_damage = rshell_damage },
    [ST_FALL] = { .proc_update = rshell_fall_update, .proc_map = rshell_fall_map },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = rshell_fall_update, .proc_map = rshell_thrown_map, .proc_hit = rshell_hit, .proc_shield = rshell_shield,
                    .proc_hop = common_hop, .proc_setoff = rshell_shield, .proc_reflector = rshell_reflector, .proc_damage = rshell_damage },
    [ST_DROPPED] = { .proc_update = rshell_fall_update, .proc_map = rshell_thrown_map, .proc_hit = rshell_hit, .proc_shield = rshell_shield,
                     .proc_hop = common_hop, .proc_setoff = rshell_shield, .proc_reflector = rshell_reflector, .proc_damage = rshell_damage },
    [ST_SPIN] = { .proc_update = rshell_spin_update, .proc_map = rshell_spin_map, .proc_hit = rshell_hit, .proc_shield = rshell_hit,
                  .proc_reflector = rshell_reflector, .proc_damage = rshell_spin_damage },
    [ST_SPINAIR] = { .proc_update = rshell_fall_update, .proc_map = rshell_thrown_map, .proc_hit = rshell_hit, .proc_shield = rshell_hit,
                     .proc_reflector = rshell_reflector, .proc_damage = rshell_damage },
};
static const SSB64WeaponDesc kCapsule[ST_COUNT] = {   // also the egg's
    [ST_WAIT] = { .proc_map = wait_map, .proc_damage = container_hit },
    [ST_FALL] = { .proc_update = fall_update, .proc_map = fall_map, .proc_damage = container_hit },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = fall_update, .proc_map = container_thrown_map, .proc_hit = container_hit, .proc_shield = container_hit,
                    .proc_hop = common_hop, .proc_setoff = container_hit, .proc_reflector = container_hit, .proc_damage = container_hit },
    [ST_DROPPED] = { .proc_update = fall_update, .proc_map = fall_map, .proc_hit = container_hit, .proc_shield = container_hit,
                     .proc_hop = common_hop, .proc_setoff = container_hit, .proc_reflector = container_hit, .proc_damage = container_hit },
    [ST_EXPLODE] = { .proc_update = explode_update },
};
// ref: dITSwordStatusDescs (the Thrown and the Dropped share the hit procs; the sword's Fall keeps the destroy)
static const SSB64WeaponDesc kSword[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = wait_map },
    [ST_FALL] = { .proc_update = fall_update, .proc_map = fall_map },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = fall_update, .proc_map = fall_map, .proc_hit = swing_thrown_hit, .proc_shield = swing_thrown_hit,
                    .proc_hop = common_hop, .proc_setoff = swing_thrown_hit, .proc_reflector = common_reflector },
    [ST_DROPPED] = { .proc_update = fall_update, .proc_map = fall_map, .proc_hit = swing_thrown_hit, .proc_shield = swing_thrown_hit,
                     .proc_hop = common_hop, .proc_setoff = swing_thrown_hit, .proc_reflector = common_reflector },
};
// ref: dITBatStatusDescs, dITHarisenStatusDescs (their Fall ignores the destroy)
static const SSB64WeaponDesc kBat[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = wait_map },
    [ST_FALL] = { .proc_update = fall_update, .proc_map = fall_map_keep },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = fall_update, .proc_map = fall_map, .proc_hit = swing_thrown_hit, .proc_shield = swing_thrown_hit,
                    .proc_hop = common_hop, .proc_setoff = swing_thrown_hit, .proc_reflector = common_reflector },
    [ST_DROPPED] = { .proc_update = fall_update, .proc_map = fall_map, .proc_hit = swing_thrown_hit, .proc_shield = swing_thrown_hit,
                     .proc_hop = common_hop, .proc_setoff = swing_thrown_hit, .proc_reflector = common_reflector },
};
// ref: dITStarRodStatusDescs (an empty rod dropped is gone where it lands)
static const SSB64WeaponDesc kStarRod[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = wait_map },
    [ST_FALL] = { .proc_update = fall_update, .proc_map = fall_map_keep },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = fall_update, .proc_map = fall_map, .proc_hit = swing_thrown_hit, .proc_shield = swing_thrown_hit,
                    .proc_hop = common_hop, .proc_setoff = swing_thrown_hit, .proc_reflector = common_reflector },
    [ST_DROPPED] = { .proc_update = fall_update, .proc_map = starrod_dropped_map, .proc_hit = swing_thrown_hit,
                     .proc_shield = swing_thrown_hit, .proc_hop = common_hop, .proc_setoff = swing_thrown_hit, .proc_reflector = common_reflector },
};
// ref: dITBombHeiStatusDescs
static const SSB64WeaponDesc kBombHei[ST_COUNT] = {
    [ST_WAIT] = { .proc_update = bombhei_wait_update, .proc_map = bombhei_wait_map, .proc_hit = bombhei_hit, .proc_damage = bombhei_hit },
    [ST_FALL] = { .proc_update = fall_update, .proc_map = bombhei_fall_map, .proc_damage = bombhei_hit },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = fall_update, .proc_map = bombhei_thrown_map, .proc_hit = bombhei_hit, .proc_shield = bombhei_hit,
                    .proc_hop = common_hop, .proc_setoff = bombhei_hit, .proc_reflector = common_reflector, .proc_damage = bombhei_hit },
    [ST_DROPPED] = { .proc_update = fall_update, .proc_map = bombhei_thrown_map, .proc_hit = bombhei_hit, .proc_shield = bombhei_hit,
                     .proc_hop = common_hop, .proc_setoff = bombhei_hit, .proc_reflector = common_reflector, .proc_damage = bombhei_hit },
    [ST_BH_WALK] = { .proc_update = bombhei_walk_update, .proc_map = bombhei_walk_map, .proc_hit = bombhei_walk_hit,
                     .proc_shield = bombhei_walk_hit, .proc_setoff = bombhei_walk_hit, .proc_reflector = bombhei_walk_hit,
                     .proc_damage = bombhei_walk_hit },
    [ST_BH_EXPLODE_MAP] = { .proc_update = bombhei_explode_map_update, .proc_hit = bombhei_explode_map_update,
                            .proc_shield = bombhei_explode_map_update, .proc_reflector = bombhei_explode_map_update,
                            .proc_damage = bombhei_explode_map_update },
    [ST_BH_EXPLODE] = { .proc_update = bombhei_explode_update },
    [ST_BH_EXPLODE_WAIT] = { .proc_update = bombhei_explode_wait_update, .proc_map = bombhei_explode_wait_map,
                             .proc_hit = bombhei_walk_hit, .proc_shield = bombhei_walk_hit, .proc_setoff = bombhei_walk_hit,
                             .proc_reflector = bombhei_walk_hit, .proc_damage = bombhei_walk_hit },
};
// ref: dITMSBombStatusDescs
static const SSB64WeaponDesc kMSBomb[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = msbomb_wait_map },
    [ST_FALL] = { .proc_update = fall_update, .proc_map = msbomb_fall_map },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = fall_update, .proc_map = msbomb_thrown_map, .proc_hit = msbomb_hit, .proc_shield = msbomb_hit,
                    .proc_hop = common_hop, .proc_setoff = msbomb_hit, .proc_reflector = common_reflector },
    [ST_DROPPED] = { .proc_update = fall_update, .proc_map = msbomb_thrown_map, .proc_hit = msbomb_hit, .proc_shield = msbomb_hit,
                     .proc_hop = common_hop, .proc_setoff = msbomb_hit, .proc_reflector = common_reflector },
    [ST_MS_ATTACHED] = { .proc_update = msbomb_attached_update, .proc_map = msbomb_attached_map, .proc_damage = msbomb_damage },
    [ST_MS_DETACHED] = { .proc_update = msbomb_detached_update, .proc_map = msbomb_thrown_map, .proc_damage = msbomb_damage },
    [ST_MS_EXPLODE] = { .proc_update = msbomb_explode_update },
};
// ref: dITNBumperStatusDescs
static const SSB64WeaponDesc kNBumper[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = nbumper_wait_map },
    [ST_FALL] = { .proc_update = nbumper_fall_update, .proc_map = nbumper_fall_map },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = nbumper_thrown_update, .proc_map = nbumper_thrown_map, .proc_hit = nbumper_thrown_hit,
                    .proc_shield = nbumper_thrown_shield, .proc_hop = common_hop, .proc_reflector = nbumper_thrown_reflector },
    [ST_DROPPED] = { .proc_update = nbumper_thrown_update, .proc_map = nbumper_thrown_map, .proc_hit = nbumper_thrown_hit,
                     .proc_shield = nbumper_thrown_shield, .proc_hop = common_hop, .proc_reflector = nbumper_thrown_reflector },
    [ST_NB_ATTACHED] = { .proc_update = nbumper_attached_update, .proc_map = nbumper_attached_map, .proc_hit = nbumper_attached_hit,
                         .proc_reflector = nbumper_attached_reflector },
    [ST_NB_HITAIR] = { .proc_update = nbumper_hitair_update, .proc_map = nbumper_thrown_map, .proc_hit = nbumper_thrown_hit,
                       .proc_shield = nbumper_thrown_shield, .proc_reflector = nbumper_thrown_reflector },
    [ST_NB_DISAPPEAR] = { .proc_update = nbumper_disappear_update },
};
// ref: dITHammerStatusDescs
static const SSB64WeaponDesc kHammer[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = wait_map },
    [ST_FALL] = { .proc_update = fall_update, .proc_map = fall_map },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = fall_update, .proc_map = fall_map, .proc_hit = hammer_hit, .proc_shield = hammer_hit,
                    .proc_setoff = hammer_hit },
    [ST_DROPPED] = { .proc_update = fall_update, .proc_map = fall_map, .proc_hit = hammer_hit, .proc_shield = hammer_hit,
                     .proc_setoff = hammer_hit },
};
// ref: dITStarItemDesc (one status)
static const SSB64WeaponDesc kStar[ST_COUNT] = {
    [ST_FALL] = { .proc_update = starman_update, .proc_map = starman_map, .proc_hit = starman_hit },
};
// ref: itLGunThrownProcMap / itLGunDroppedProcMap, itFFlowerThrownProcMap / ...DroppedProcMap: an empty one is gone
// where it lands
static bool shooter_thrown_map(World *w, Entity *it)
{
    if (IV(it)->multi == 0) return map_destroy_landing(w, it);
    return map_destroy_dropped(w, it, wait_set);
}
// ref: dITLGunStatusDescs, dITFFlowerStatusDescs
static const SSB64WeaponDesc kShooter[ST_COUNT] = {
    [ST_WAIT] = { .proc_map = wait_map },
    [ST_FALL] = { .proc_update = fall_update, .proc_map = fall_map },
    [ST_HOLD] = { 0 },
    [ST_THROWN] = { .proc_update = fall_update, .proc_map = shooter_thrown_map, .proc_hit = swing_thrown_hit,
                    .proc_shield = swing_thrown_hit, .proc_hop = common_hop, .proc_setoff = swing_thrown_hit,
                    .proc_reflector = common_reflector },
    [ST_DROPPED] = { .proc_update = fall_update, .proc_map = shooter_thrown_map, .proc_hit = swing_thrown_hit,
                     .proc_shield = swing_thrown_hit, .proc_hop = common_hop, .proc_setoff = swing_thrown_hit,
                     .proc_reflector = common_reflector },
};
#undef D

// The trace names (the probe's kItemNames) on a copy of each table's Fall (the kind's own desc: ssb64_weapon_desc)
static SSB64WeaponDesc s_kind_desc[SSB64_IT_COMMON_COUNT];
static const SSB64WeaponDesc *table_of(s32 k)
{
    switch (k) {
    case SSB64_IT_BOX: return kBox;
    case SSB64_IT_TARU: return kTaru;
    case SSB64_IT_GSHELL: return kGShell;
    case SSB64_IT_RSHELL: return kRShell;
    case SSB64_IT_BOMBHEI: return kBombHei;
    case SSB64_IT_MSBOMB: return kMSBomb;
    case SSB64_IT_NBUMPER: return kNBumper;
    case SSB64_IT_HAMMER: return kHammer;
    case SSB64_IT_STAR: return kStar;
    case SSB64_IT_CAPSULE: case SSB64_IT_EGG: return kCapsule;
    case SSB64_IT_SWORD: return kSword;
    case SSB64_IT_BAT: case SSB64_IT_HARISEN: return kBat;
    case SSB64_IT_STARROD: return kStarRod;
    case SSB64_IT_LGUN: case SSB64_IT_FFLOWER: return kShooter;
    default: return kGeneric;
    }
}

const SSB64WeaponDesc *ssb64_item_kind_desc(s32 wkind)
{
    s32 k = wkind - 0x20;
    if (k < 0 || k >= SSB64_IT_COMMON_COUNT) return NULL;
    SSB64WeaponDesc *d = &s_kind_desc[k];
    if (!d->name) {   // (constant data, filled once)
        *d = table_of(k)[ST_FALL];
        d->kind = wkind;
        d->name = kNames[k];
    }
    return d;
}

static SSB64WeaponDesc s_status_desc[SSB64_IT_COMMON_COUNT][ST_COUNT];
const SSB64WeaponDesc *ssb64_item_desc(const Entity *it)
{
    s32 k = ikind_of(it);
    u8 st = ssb64_cweapon(it)->phase < ST_COUNT ? ssb64_cweapon(it)->phase : ST_FALL;
    SSB64WeaponDesc *d = &s_status_desc[k][st];
    if (!d->name) {
        *d = table_of(k)[st];
        d->kind = it->art.kind;
        d->name = kNames[k];
    }
    return d;
}

// --- making one (ref: itManagerMakeItem, it*MakeItem, itManagerMakeItemSetupCommon) ------------------------------------------

static s32 items_alive(const World *w)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_SSB64 && e->art.kind >= 0x20) n++;
    }
    return n;
}

// The camera's look-at x for the Starman's direction (itStarMakeItem: CObjGetStruct(gGMCameraGObj)->vec.at.x). The battle
// camera isn't simulated: the middle of the fighters in play stands in for it (divergence ssb64.item.star-camera).
static f32 star_camera_at_x(World *w)
{
    f32 lo = 0.0F, hi = 0.0F;
    bool any = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || (f->game == SM_GAME_SSB64 && ssb64_ext(f)->is_ghost)) continue;
        f32 x = f->posture.pos.x;
        if (!any || x < lo) lo = x;
        if (!any || x > hi) hi = x;
        any = true;
    }
    return any ? (lo + hi) * 0.5F : 0.0F;
}

static Entity *make_common(World *w, s32 ikind, Vec3 pos, Vec3 vel, const Entity *parent)
{
    if (ikind == SSB64_IT_STAR) vel = v3((pos.x < star_camera_at_x(w)) ? ITSTAR_VEL_X : -ITSTAR_VEL_X, ITSTAR_BOUNCE_Y, 0.0F);
    vaddr32 ic = itcommon(w);
    if (!ic || ikind < 0 || ikind >= SSB64_IT_COMMON_COUNT || items_alive(w) >= ITEM_ALLOC_MAX) return NULL;
    vaddr32 attr = ic + kKinds[ikind].attr_off;
    Entity *it = ssb64_weapon_make_item(w, SSB64_WP_ITEM(ikind), attr, pos, parent);
    if (!it) return NULL;
    SSB64Weapon *x = ssb64_weapon(it);
    DataPtr a = data_ptr(arena(w), attr);
    ItemVars *v = IV(it);
    memset(v, 0, sizeof *v);
    v->ikind = (u8)ikind;
    v->weight = (u8)ITAttributes_weight(a);
    v->type = (u8)ITAttributes_type(a);
    v->pickup_wait = ITEM_PICKUP_WAIT_DEFAULT;
    v->vel_scale = (f32)ITAttributes_vel_scale(a) * 0.01F;
    v->throw_mul = 1.0F;
    v->hit_fgm = (u16)ITAttributes_hit_sfx(a);
    x->is_hitlag_victim = (u8)ITAttributes_is_give_hitlag(a);
    it->kin.ch[KIN_SELF] = vel;
    set_spin_vel_lr(w, it);   // itMainSetSpinVelLR (in itManagerMakeItem)
    x->phase = ST_FALL;       // the ITDesc's procs: the kind's Fall
    switch (ikind) {
    case SSB64_IT_BOX:   // itBoxMakeItem
        x->rotate.y = F_CST_DTOR32(90.0F);
        x->is_damage_all = 1;
        break;
    case SSB64_IT_TARU: x->is_damage_all = 1; break;   // itTaruMakeItem
    case SSB64_IT_SWORD: case SSB64_IT_BAT: x->rotate.y = F_CST_DTOR32(90.0F); break;   // itSwordMakeItem, itBatMakeItem
    case SSB64_IT_HARISEN: x->rotate.y = F_CST_DTOR32(-90.0F); break;                    // itHarisenMakeItem
    case SSB64_IT_STARROD: v->multi = ITSTARROD_AMMO_MAX; break;                         // itStarRodMakeItem
    case SSB64_IT_LGUN:   // itLGunMakeItem (its facing: syUtilsRandUShort, a draw that only turns the model: ours is the presentation's)
        v->multi = ITLGUN_AMMO_MAX;
        x->rotate.y = (rng_cosmetic(w, 2) != 0) ? F_CST_DTOR32(90.0F) : F_CST_DTOR32(-90.0F);
        break;
    case SSB64_IT_FFLOWER: v->multi = ITFFLOWER_AMMO_MAX; break;                         // itFFlowerMakeItem
    case SSB64_IT_GSHELL:   // itGShellMakeItem (attack_coll.can_rehit_shield)
        x->rotate.y = F_CST_DTOR32(90.0F);
        x->can_rehit_shield = 1;
        v->shell_health = 1;
        v->shell_is_damage = 0;
        v->lifetime = ITGSHELL_LIFETIME;
        break;
    case SSB64_IT_MSBOMB: v->attach_line = -1; break;
    case SSB64_IT_HAMMER: x->rotate.y = F_CST_DTOR32(90.0F); break;   // itHammerMakeItem
    case SSB64_IT_STAR:   // itStarMakeItem: only fighters, its hitbox after 16 frames
        x->interact_mask = 1;
        v->multi = ITSTAR_INTERACT_DELAY;
        break;
    case SSB64_IT_NBUMPER:   // itNBumperMakeItem: it hits only fighters, and shields again
        v->attach_line = -1;
        x->interact_mask = 1;   // GMHITCOLLISION_FLAG_FIGHTER
        x->can_rehit_shield = 1;
        break;   // itMSBombMakeItem (its unarmed model shown)
    case SSB64_IT_BOMBHEI:   // itBombHeiMakeItem (rotate.z 0; its arrow interface: the HUD's)
        clear_owner_stats(it);
        break;
    case SSB64_IT_RSHELL:   // itRShellMakeItem
        x->rotate.y = F_CST_DTOR32(90.0F);
        x->can_rehit_shield = 1;
        v->shell_health = 1;
        v->shell_setup = 0;
        v->shell_is_damage = 0;
        v->shell_all_delay = -1;
        v->shell_vel_x = 0.0F;
        break;
    default: break;
    }
    // itManagerMakeItemSetupCommon: the swirl, the slow appearing spin
    if (ssb64_fx_live(w)) ssb64_fx_at(w, it, SSB64_EFX_ITEM_SPAWN_SWIRL, pos, 0, 0.0F, 0);
    f32 s = spin_speed(w, it);
    v->spin_step = (s != 0.0F) ? (s * 0.01F) * ITEM_SPIN_SPEED_APPEAR_SLOW : 0.0F;
    ssb64_weapon_sync(it);
    return it;
}

// --- the appear actor (ref: itManagerMakeAppearActor, itManagerSetItemSpawnWait, itManagerAppearActorProcUpdate) -------------

// ref: dITManagerAppearanceRatesMin / Max (I_SEC_TO_TICS)
static const u16 kRateMin[6] = { 0, 1800, 1500, 1200, 900, 600 };
static const u16 kRateMax[6] = { 0, 1890, 1575, 1260, 945, 630 };

static void set_spawn_wait(World *w, SSB64World *sw)
{
    s32 r = sw->item_rate;
    sw->item_wait = (u32)kRateMin[r] + (u32)rand_int(w, "item_wait", kRateMax[r] - kRateMin[r]);
}

// The stage's item map objects, in the order mpCollisionGetMapObjIDsKind lists them
static s32 item_spots(const World *w, Vec3 *out, s32 cap)
{
    const Stage *st = world_stage(w);
    s32 n = 0;
    for (s32 i = 0; st && i < st->npoints; i++)
        if (st->points[i].kind == SM_POINT_ITEM && st->points[i].game_kind == SSB64_MAPOBJ_ITEM && n < cap) out[n++] = st->points[i].pos;
    return n;
}

static void init(World *w, SSB64World *sw)
{
    SSB64ItemRulesFeed f;
    sw->item_init = 1;
    sw->item_rate = 0;
    if (oracle(w, NULL, "item.rules", &f, sizeof f)) {
        sw->item_rate = (u8)(f.rate >= 1 && f.rate <= 5 ? f.rate : 0);
        sw->item_toggles = f.toggles;
        sw->item_wait = f.wait;
        sw->item_go = f.go;
        if (sw->item_rate && !build_weights(w, 0, &(Weights){ 0 })) sw->item_rate = 0;
        return;
    }
    if (w->rules.items < 1 || w->rules.items > 5) return;
    sw->item_rate = w->rules.items;
    sw->item_toggles = ssb64_item_toggles_default();
    Vec3 spots[30];
    Weights wt;
    if (!build_weights(w, 0, &wt) || item_spots(w, spots, 30) == 0) { sw->item_rate = 0; return; }
    sw->item_go = 0;
    set_spawn_wait(w, sw);
}

void ssb64_item_step(World *w)
{
    SSB64World *sw = ssb64_world(w);
    if (!sw->item_init) init(w, sw);
    if (sw->item_rate == 0) return;
    if (sm_counting_down(w) || w->tick < sw->item_go) return;   // gSCManagerBattleState->game_status == Wait
    if (sw->item_wait > 0) {
        sw->item_wait--;
        return;
    }
    if (items_alive(w) < ITEM_ALLOC_MAX) {
        Weights wt;
        Vec3 spots[30];
        s32 nspots = item_spots(w, spots, 30);
        if (build_weights(w, 0, &wt) && nspots > 0) {
            s32 kind = weighted_kind(w, &wt, wt.n, wt.sum);
            Vec3 pos = spots[rand_int(w, "item_spot", nspots)];
            ssb64_sfx_play_global(w, FGM_ITEM_SPAWN1);
            make_common(w, kind, pos, v3(0.0F, 0.0F, 0.0F), NULL);
        }
    }
    set_spawn_wait(w, sw);
}

// --- the frame -----------------------------------------------------------------------------------------------------------------

bool ssb64_item_pickup_wait(World *w, Entity *it)
{
    ItemVars *v = IV(it);
    if (!v->allow_pickup) return false;
    v->pickup_wait--;
    if (v->pickup_wait == 0) {
        if (ssb64_fx_live(w)) ssb64_fx_at(w, it, SSB64_EFX_SPARKLE_WHITE_SCALE, it->posture.pos, 0, 1.0F, 0);
        return true;
    }
    return false;
}

void ssb64_item_take_damage(Entity *it)
{
    ItemVars *v = IV(it);
    v->percent += ssb64_cweapon(it)->damage_queue;
    if (v->percent > PERCENT_DAMAGE_MAX) v->percent = PERCENT_DAMAGE_MAX;
}

s32 ssb64_item_damage(const Entity *it)
{
    const SSB64Weapon *x = ssb64_cweapon(it);
    const ItemVars *v = IVC(it);
    s32 damage;
    if (v->is_thrown) {
        const Vec3 *vel = &it->kin.ch[KIN_SELF];
        f32 mag = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y) + (vel->z * vel->z)) * 0.1F;
        damage = (s32)((x->damage + mag) * v->throw_mul);
    } else damage = x->damage;
    return (s32)((damage * x->stale) + 0.999F);
}

u32 ssb64_item_hit_fgm(const Entity *it) { return IVC(it)->hit_fgm; }

// ref: itProcessProcItemMain: from ITEM_DESPAWN_FLASH_BEGIN_DEFAULT (180) the GObj's hidden flag flips on each odd pickup
// wait (so hidden at 179 and 178, shown at 177 and 176, ...); an exploding container's DObj is hidden
bool ssb64_item_bombhei_left(const Entity *it) { return ikind_of(it) == SSB64_IT_BOMBHEI && IVC(it)->dl_left; }

s32 ssb64_item_nbumper_look(const Entity *it)
{
    if (ikind_of(it) != SSB64_IT_NBUMPER) return 0;
    return (IVC(it)->armed ? 2 : 0) + (IVC(it)->lit ? 1 : 0);
}
bool ssb64_item_msbomb_armed(const Entity *it) { return ikind_of(it) == SSB64_IT_MSBOMB && IVC(it)->armed; }

bool ssb64_item_hidden(const Entity *it)
{
    const ItemVars *v = IVC(it);
    if (v->hidden) return true;
    if (!v->allow_pickup || v->pickup_wait > ITEM_DESPAWN_FLASH_BEGIN) return false;
    return (((ITEM_DESPAWN_FLASH_BEGIN - v->pickup_wait) + 1) / 2) % 2 != 0;
}

void ssb64_item_trace_x(const Entity *it, FILE *o)
{
    const ItemVars *v = IVC(it);
    const SSB64Weapon *x = ssb64_cweapon(it);
    fprintf(o, "\"percent\":%d,\"multi\":%u,\"pickup\":%d,\"hold\":%d,\"landed\":%d,\"thrown\":%d,\"hitstatus\":%d,", v->percent, v->multi,
            v->allow_pickup, x->is_hold, v->times_landed & 3, v->times_thrown & 7, x->damage_status);
}

// --- the fighter's side ------------------------------------------------------------------------------------------------------

s32 ssb64_item_pickup_weight(const Entity *it)
{
    if (!ssb64_item_is_common(it->art.kind) || !((KINDS_SIMULATED >> ikind_of(it)) & 1u) || !IVC(it)->allow_pickup ||
        ssb64_cweapon(it)->is_hold)
        return -1;
    return (IVC(it)->weight == WEIGHT_HEAVY) ? SSB64_ITWEIGHT_HEAVY : SSB64_ITWEIGHT_LIGHT;
}
bool ssb64_item_heavy(const Entity *it) { return ssb64_item_is_common(it->art.kind) && IVC(it)->weight == WEIGHT_HEAVY; }

void ssb64_item_set_hold(World *w, Entity *it, Entity *fp)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    article_hand_over(w, it, fp);
    it->art.reflects = 0;
    ssb64_ext(fp)->item = entity_handle(w, it);
    x->owner_none = 0;
    x->is_damage_all = 0;
    v->allow_pickup = 0;
    x->is_hold = 1;
    x->player = fp->fighter.port;
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    it->situation = SM_AIR;   // itMapSetAir
    x->rotate = v3(0.0F, 0.0F, 0.0F);   // gcSetDObjTransformsForGObj(attr->data)
    x->scale = v3(1.0F, 1.0F, 1.0F);
    // dITMainProcHoldList (the consumables have no hold status: their Fall's procs stay, never run while held)
    if (ikind_of(it) == SSB64_IT_BOMBHEI) x->damage_status = SSB64_HITSTATUS_NONE;   // itBombHeiHoldSetStatus
    if (has_hold_status(ikind_of(it))) set_status(it, ST_HOLD);
    ssb64_item_hold_pos(w, it);   // (the hand's joint)
    if (ssb64_fx_live(w)) ssb64_fx_at(w, it, SSB64_EFX_ITEM_GET_SWIRL, it->posture.pos, 0, 0.0F, 0);   // efManagerItemGetSwirlProcUpdate
    if (v->weight == WEIGHT_LIGHT) ssb64_sfx_play(w, fp, FGM_ITEM_GET);
    else {
        u32 sfx = FTAttributes_heavyget_sfx(ssb64_attr(w, fp));
        if (sfx != FGM_VOICE_END) ssb64_sfx_play(w, fp, sfx);
    }
    v->pickup_wait = ITEM_PICKUP_WAIT_DEFAULT;
}

void ssb64_item_release(World *w, Entity *it, Entity *fp, Vec3 vel, f32 throw_mul, bool drop, bool smash)
{
    SSB64Weapon *x = ssb64_weapon(it);
    ItemVars *v = IV(it);
    s32 k = ikind_of(it);
    // dITMainProcDroppedList / dITMainProcThrownList
    if (is_container_kind(k)) {
        if (k == SSB64_IT_CAPSULE || k == SSB64_IT_EGG) {
            if (!drop) { x->is_damage_all = 1; x->damage_status = SSB64_HITSTATUS_NORMAL; }
        } else if (k == SSB64_IT_TARU) {   // itTaruThrownInitVars: on its side, its map box as wide as tall
            x->rotate.x = F_CST_DTOR32(90.0F);
            it->coll.diamond.top = it->coll.diamond_prev.top = it->coll.diamond.right;
            it->coll.diamond.bottom = it->coll.diamond_prev.bottom = -it->coll.diamond.right;
        } else x->rotate.y = F_CST_DTOR32(90.0F);
        set_status(it, drop ? ST_DROPPED : ST_THROWN);
    } else if (has_hold_status(k)) {
        if (k == SSB64_IT_GSHELL || k == SSB64_IT_RSHELL) {   // itGShellThrownSetStatus / itRShellThrownSetStatus (Dropped)
            v->shell_health = 1;
            v->shell_is_damage = 1;
            if (k == SSB64_IT_RSHELL) {
                v->shell_all_delay = ITRSHELL_DAMAGE_ALL_WAIT;
                v->times_thrown = 0;   // (itMainSetFighterRelease counts this throw: 1)
                it->situation = SM_AIR;
            }
        }
        if (k == SSB64_IT_BOMBHEI) x->damage_status = SSB64_HITSTATUS_NORMAL;   // itBombHeiThrownSetStatus / DroppedSetStatus
        if (k == SSB64_IT_MSBOMB) msbomb_coll_box(it);                          // itMSBombThrownSetStatus / DroppedSetStatus
        // itHammerThrownSetStatus / DroppedSetStatus: ftParamTryUpdateItemMusic runs before itMainSetFighterRelease lets go, so
        // the hammer still counts as held and its music plays on (until ftHammerUpdateStats or a Star changes it)
        if (k == SSB64_IT_HAMMER) ssb64_item_music_update(w);
        if (k == SSB64_IT_NBUMPER) {                                            // itNBumperThrownSetStatus / DroppedSetStatus
            v->shell_all_delay = ITBUMPER_DAMAGE_ALL_WAIT;
            nbumper_tall(it);
        }
        set_status(it, drop ? ST_DROPPED : ST_THROWN);   // (the child DObj's turn: presentation)
    }
    else if (drop) set_status(it, ST_DROPPED);
    // itMainSetFighterRelease
    ssb64_item_hold_pos(w, it);
    it->posture.pos.z = 0.0F;
    ssb64_weapon_coll_project(w, it, fp);
    ssb64_ext(fp)->item = SM_NO_ENTITY;
    x->is_hold = 0;
    it->kin.ch[KIN_SELF] = v3(vel.x * v->vel_scale, vel.y * v->vel_scale, vel.z * v->vel_scale);
    if (v->times_thrown < 7) v->times_thrown++;
    v->is_thrown = 1;
    v->throw_mul = throw_mul;
    ssb64_weapon_refresh_attack(it);
    if (drop) ssb64_sfx_play(w, it, ITAttributes_drop_sfx(data_ptr(arena(w), x->attr)));
    else {
        if (ssb64_fx_live(w)) ssb64_fx_at(w, it, SSB64_EFX_SPARKLE_WHITE_SCALE, it->posture.pos, 0, 1.0F, 0);
        DataPtr a = data_ptr(arena(w), x->attr);
        ssb64_sfx_play(w, it, smash ? ITAttributes_smash_sfx(a) : ITAttributes_throw_sfx(a));
        // itMainSetThrownSpin
        f32 s = spin_speed(w, it), step = smash ? ITEM_SPIN_SPEED_SMASH_THROW : ITEM_SPIN_SPEED_NORMAL_THROW;
        if (vel.x < 0.0F) step = -step;
        v->spin_step = (s != 0.0F) ? (s * 0.01F) * step : 0.0F;
    }
}

bool ssb64_item_consume(World *w, Entity *fp, Entity *it)
{
    if (!ssb64_item_is_common(it->art.kind) || IV(it)->type != TYPE_CONSUME) return false;
    s32 heal;
    switch (ikind_of(it)) {
    case SSB64_IT_TOMATO: heal = ITTOMATO_DAMAGE_HEAL; break;
    case SSB64_IT_HEART: heal = ITHEART_DAMAGE_HEAL; break;
    case SSB64_IT_HAMMER:   // held: its time and its music (the LightGet's end goes on to HammerWait)
        ssb64_ext(fp)->hammer_tics = ITHAMMER_TIME;
        ssb64_item_music_play(w, BGM_HAMMER);
        return false;
    default: return false;
    }
    SSB64Ext *x = ssb64_ext(fp);
    u32 h = (u32)x->damage_heal + (u32)heal;   // ftParamSetHealDamage (its colour animation is presentation)
    x->damage_heal = (u16)(h > 0xFFFFu ? 0xFFFFu : h);
    ssb64_fx_colanim(w, fp, COLANIM_HEAL, 0);
    ssb64_ext(fp)->item = SM_NO_ENTITY;   // itMainDestroyItem (held): the hand is empty
    ssb64_weapon_destroy(w, it);
    return true;
}

void ssb64_item_heal_tick(World *w, Entity *fp)
{
    SSB64Ext *x = ssb64_ext(fp);
    if (x->damage_heal == 0) return;
    x->damage_heal--;
    if (fp->fighter.percent != 0.0F) {
        fp->fighter.percent -= 1.0F;
        if (fp->fighter.percent < 0.0F) fp->fighter.percent = 0.0F;
        ssb64_sfx_play(w, fp, FGM_PLAYER_HEAL);
    }
    if (fp->fighter.percent == 0.0F) x->damage_heal = 0;
    if (x->damage_heal == 0) ssb64_fx_colanim(w, fp, SSB64_COLANIM_RESET, 0);   // ftParamResetStatUpdateColAnim (when it's the heal's)
}

// (a heavy item on the heavy-item joint: itMainSetFighterHold's joint_itemheavy_id)
void ssb64_item_hold_pos(World *w, Entity *it)
{
    Entity *fp = article_owner(w, it);
    if (fp && fp->kind == SM_KIND_FIGHTER) it->posture.pos = ssb64_item_hand_pos(w, fp, ssb64_item_heavy(it));
}

// The held item's own DObj under the holder's (itMainSetFighterHold: gcSetDObjTransformsForGObj(attr->data) walks the
// holder first, then the item's DObj): the trace reads the item's, the model's second DObjDesc
Vec3 ssb64_item_trace_pos(const World *w, const Entity *it)
{
    if (!ssb64_cweapon(it)->is_hold) return it->posture.pos;
    DataPtr a = data_ptr(arena(w), ssb64_cweapon(it)->attr);
    DataPtr d = data_ptr(arena(w), ITAttributes_data_v(a));
    if (be_u32(d) == 0x12u) return v3(0.0F, 0.0F, 0.0F);   // DOBJ_ARRAY_MAX
    d += DObjDesc_SIZE;
    if (be_u32(d) == 0x12u) return v3(0.0F, 0.0F, 0.0F);
    return v3(DObjDesc_translate_x(d), DObjDesc_translate_y(d), DObjDesc_translate_z(d));
}

// The trace's "owner": the item's port (ITStruct.player), which outlives its owner (itMainClearOwnerStats)
s32 ssb64_item_trace_owner(const Entity *it)
{
    s32 p = ssb64_cweapon(it)->player;
    return (p >= 0 && p < 4) ? p : -1;
}

// --- the item swings (ref: ftcommonitemswing.c) ---------------------------------------------------------------------------------

s32 ssb64_item_type(const Entity *it)
{
    if (ssb64_item_is_common(it->art.kind)) return IVC(it)->type;
    return SSB64_ITTYPE_THROW;   // Link's bomb (its ITAttributes' type)
}

// ref: itMainCheckShootNoAmmo
bool ssb64_item_shoot_no_ammo(const Entity *it)
{
    if (!ssb64_item_is_common(it->art.kind)) return false;
    s32 k = ikind_of(it);
    return (k == SSB64_IT_STARROD || k == SSB64_IT_LGUN || k == SSB64_IT_FFLOWER) && IVC(it)->multi == 0;
}

enum { ST_ITEMSWING_START = 126, ST_ITEMSWING_END = 141 };   // nFTCommonStatusSwordSwing1 .. StarRodSwingDash
#define FTCOMMON_HARISENSWING_SCALE_RESET_WAIT 2
#define FTCOMMON_HARISENSWING_SCALE_HIT 1.5F
// ref: dFTCommonDataItemSwingAnimSpeeds (percent), by status - ST_ITEMSWING_START
static const u8 kSwingAnimSpeed[16] = { 100, 100, 100, 100, 100, 100, 75, 100, 200, 200, 200, 100, 100, 100, 100, 100 };
// ref: ftcommon.h status_vars.common.itemswing
typedef struct ItemSwingVars { s32 harisen_scale_reset_wait; } ItemSwingVars;

// ref: itHarisenCommonSetScale (the held fan's DObj)
static void harisen_set_scale(Entity *it, f32 scale) { ssb64_weapon(it)->scale = v3(scale, scale, scale); }

void ssb64_item_swing_set(World *w, Entity *fp, s32 swing)
{
    Entity *it = ssb64_held_item(w, fp);
    if (!it || !ssb64_item_is_common(it->art.kind)) return;
    s32 item;
    switch (ikind_of(it)) {
    case SSB64_IT_SWORD: item = 0; break;
    case SSB64_IT_BAT: item = 1; break;
    case SSB64_IT_HARISEN: item = 2; break;
    case SSB64_IT_STARROD: item = 3; break;
    default: return;
    }
    s32 status = ST_ITEMSWING_START + (item * 4) + swing;   // dFTCommonItemSwingStatusIDs
    f32 anim_speed = (f32)kSwingAnimSpeed[status - ST_ITEMSWING_START] * 0.01F;   // F_PCT_TO_DEC
    S64_FLAG(fp, 0) = 0;
    ssb64_set_status(w, fp, status, 0.0F, anim_speed, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, fp);
    ssb64_ext(fp)->proc_hit = SSB64_PROC_HIT_HARISEN;
    S64_VARS(fp, ItemSwingVars)->harisen_scale_reset_wait = 0;
    S64_FLAG(fp, 1) = 0;
}

void ssb64_item_harisen_proc_hit(World *w, Entity *fp)
{
    Entity *it = ssb64_held_item(w, fp);
    if (!it || !ssb64_item_is_common(it->art.kind) || ikind_of(it) != SSB64_IT_HARISEN) return;
    harisen_set_scale(it, FTCOMMON_HARISENSWING_SCALE_HIT);
    S64_VARS(fp, ItemSwingVars)->harisen_scale_reset_wait = FTCOMMON_HARISENSWING_SCALE_RESET_WAIT;
}

// ref: ftCommonHarisenSwingProcUpdate
static void harisen_swing_update(World *w, Entity *fp)
{
    Entity *it = ssb64_held_item(w, fp);
    ItemSwingVars *v = S64_VARS(fp, ItemSwingVars);
    if (it && v->harisen_scale_reset_wait != 0) {
        v->harisen_scale_reset_wait--;
        if (v->harisen_scale_reset_wait == 0 && ssb64_item_is_common(it->art.kind)) harisen_set_scale(it, 1.0F);
    }
    ssb64s_anim_end_wait(w, fp);
}

#define FGM_STARROD_EMPTY 66   // nSYAudioFGMStarRodEmpty (ref: src/gm/gmsound.h)
#define EFK_DUST_LIGHT 11      // nEFKindDustLight

// --- the Star Rod's star (ref: itstarrod.c itStarRodWeaponStar*) ------------------------------------------------------------

#define ITSTARROD_AMMO_SMASH_VEL_X 120.0F
#define ITSTARROD_AMMO_TILTVEL_X 80.0F
#define ITSTARROD_AMMO_LIFETIME 30   // ITSTARROD_AMMO_SMASH_LIFETIME / _TILT_LIFETIME (both 30.0F, stored in an s32)
typedef struct StarVars { s32 lifetime; } StarVars;   // weapon_vars.star
static StarVars *SV(Entity *wp) { return (StarVars *)ssb64_weapon(wp)->vars; }

// ref: itStarRodWeaponStarProcUpdate: it turns, leaves a spark every other frame at a random height and fades out at the end
static bool star_update(World *w, Entity *wp)
{
    StarVars *v = SV(wp);
    if (v->lifetime == 0) {
        if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_SPARKLE_WHITE_SCALE, wp->posture.pos, 0, 1.0F, 0);
        return true;
    }
    v->lifetime--;
    ssb64_weapon(wp)->rotate.z += -0.2F * (f32)wp->posture.facing;
    if (v->lifetime % 2) {
        // (syUtilsRandIntRange(250): a game draw that only places the spark; ours is the presentation's. Drawn whether effects are
        // shown or not: the cosmetic stream is in the snapshot, so a resimulation or a replay without an effect sink would end
        // on another state hash (FUZZ-NEW: the determinism check of the item family)
        Vec3 pos = v3(wp->posture.pos.x, (f32)rng_cosmetic(w, 250) + (wp->posture.pos.y - 125.0F), 0.0F);
        if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_STARROD_SPARK, pos, -wp->posture.facing, 0.0F, 0);
    }
    return false;
}
// ref: itStarRodWeaponStarProcMap (wpMapTestAllCheckCollEnd): any surface ends it with a splash
static bool star_map(World *w, Entity *wp)
{
    u32 ev = env_air(w, wp, SM_AIR_PROJECT);
    bool end = (ev & (SM_ENV_LANDED | SM_ENV_HIT_WALL | SM_ENV_HIT_CEIL)) ||
               (wp->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL));
    if (end) {
        if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_KIRBY_STAR_SPLASH, wp->posture.pos, wp->posture.facing, 0.0F, 0);
        ssb64_sfx_play(w, wp, FGM_STAR_MAP_COLLIDE);
    }
    return end;
}
// ref: itStarRodWeaponStarProcHit (its shield, set-off and absorb too)
static bool star_hit(World *w, Entity *wp)
{
    if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_KIRBY_STAR_SPLASH, wp->posture.pos, wp->posture.facing, 0.0F, 0);
    return true;
}
// ref: itStarRodWeaponStarProcHop
static bool star_hop(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    Vec3 *vel = &wp->kin.ch[KIN_SELF];
    *vel = ssb64_rotate_about(*vel, x->shield_collide_dir, x->shield_collide_angle * 2);
    x->rotate.z = syUtilsArcTan2(vel->y, vel->x);
    x->scale.x = 1.0F;
    wp->posture.facing = (vel->x > 0.0F) ? +1 : -1;
    return false;
}
// ref: itStarRodWeaponStarProcReflector
static bool star_reflector(World *w, Entity *wp)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    ssb64_weapon_reflector_set_lr(w, wp);
    x->rotate.z = syUtilsArcTan2(wp->kin.ch[KIN_SELF].y, wp->kin.ch[KIN_SELF].x);
    x->scale.x = 1.0F;
    wp->posture.facing = -wp->posture.facing;
    return false;
}
// ref: dITStarRodWeaponStarWeaponDesc
static const SSB64WeaponDesc kStarRodStar = {
    .kind = SSB64_WP_STARROD_STAR, .name = "star_rod_star",
    .proc_update = star_update, .proc_map = star_map, .proc_hit = star_hit, .proc_shield = star_hit, .proc_hop = star_hop,
    .proc_setoff = star_hit, .proc_reflector = star_reflector, .proc_absorb = star_hit, .pierce = false, .stage_end = true,
};

// ref: itStarRodMakeStar / itStarRodWeaponStarMakeWeapon (WEAPON_FLAG_COLLPROJECT | WEAPON_FLAG_PARENT_FIGHTER). The game
// points its WPDesc at the smash attributes on the first smash star and never back (divergence ssb64.item.starrod-smash-attr);
// here each star takes its own.
static void starrod_make_star(World *w, Entity *fp, Vec3 pos, bool smash)
{
    vaddr32 attr = itcommon(w) + (smash ? llITCommonDataStarRodSmashWeaponAttributes : llITCommonDataStarRodWeaponAttributes);
    Entity *wp = ssb64_weapon_make_attr(w, fp, SSB64_WP_STARROD_STAR, pos, true, attr);
    if (!wp) return;
    wp->kin.ch[KIN_SELF].x = (smash ? ITSTARROD_AMMO_SMASH_VEL_X : ITSTARROD_AMMO_TILTVEL_X) * (f32)wp->posture.facing;
    SV(wp)->lifetime = ITSTARROD_AMMO_LIFETIME;
    wp->posture.pos.z = 0.0F;
}

// ref: ftCommonStarRodSwingProcUpdate: the script's flag 1 is a sound (the empty rod's instead with no stars left), its flag 0
// the star (1: the tilt's, 2: the smash's) made 200 above the hand, else a puff of dust there
static void starrod_swing_update(World *w, Entity *fp)
{
    Entity *it = ssb64_held_item(w, fp);
    if (it && S64_FLAG(fp, 1) != 0) {
        ssb64_sfx_play(w, fp, (IV(it)->multi != 0) ? (u32)S64_FLAG(fp, 1) : FGM_STARROD_EMPTY);
        S64_FLAG(fp, 1) = 0;
    }
    if (it && S64_FLAG(fp, 0) != 0) {
        DataPtr a = ssb64_attr(w, fp);
        s32 joint = (s32)FTAttributes_joint_itemlight_id(a);
        f32 scale_mul = 1.0F / FTAttributes_size(a);
        Vec3 off = v3(0.0F * scale_mul, 200.0F * scale_mul, 0.0F * scale_mul);
        if (IV(it)->multi != 0) {
            // gmCollisionGetFighterPartsWorldPosition
            Vec3 pos = ssb64_skel_point(&ssb64_char(w, fp)->skel, &ssb64_ext(fp)->tree, fp->pose.bone, fp->posture.pos, fp->posture.rot, joint, off);
            starrod_make_star(w, fp, pos, S64_FLAG(fp, 0) != 1);
            IV(it)->multi--;
        } else {
            ssb64_fx_param(w, fp, EFK_DUST_LIGHT, joint, v3(0.0F, 200.0F, 0.0F));   // ftParamMakeEffect (its lr: -fp->lr)
        }
        S64_FLAG(fp, 0) = 0;
    }
    ssb64s_anim_end_wait(w, fp);
}

static void swing_physics_friction(World *w, Entity *e) { ssb64s_phys_ground_friction(w, e); }
static void swing_physics_4(World *w, Entity *e) { ssb64s_phys_ground_friction_or_transn(w, e); }
static void swing_physics_dash(World *w, Entity *e) { ssb64s_phys_ground_transn(w, e); }
static void swing_map(World *w, Entity *e) { ssb64s_map_fall_on_edge_break(w, e); }

// ref: ftcommonstatus.h Status 126..141 (ftAnimEndSetWait, the fan's and the rod's own updates; the smashes' FrictionOrTransN,
// the dashes' TransN)
static const StateDef kSwingStates[16] = {
#define SW(id, name, upd, phys) [id - ST_ITEMSWING_START] = { name, id, -1, upd, NULL, phys, swing_map }
    SW(126, "SwordSwing1", ssb64s_anim_end_wait, swing_physics_friction),
    SW(127, "SwordSwing3", ssb64s_anim_end_wait, swing_physics_friction),
    SW(128, "SwordSwing4", ssb64s_anim_end_wait, swing_physics_4),
    SW(129, "SwordSwingDash", ssb64s_anim_end_wait, swing_physics_dash),
    SW(130, "BatSwing1", ssb64s_anim_end_wait, swing_physics_friction),
    SW(131, "BatSwing3", ssb64s_anim_end_wait, swing_physics_friction),
    SW(132, "BatSwing4", ssb64s_anim_end_wait, swing_physics_4),
    SW(133, "BatSwingDash", ssb64s_anim_end_wait, swing_physics_dash),
    SW(134, "HarisenSwing1", harisen_swing_update, swing_physics_friction),
    SW(135, "HarisenSwing3", harisen_swing_update, swing_physics_friction),
    SW(136, "HarisenSwing4", harisen_swing_update, swing_physics_4),
    SW(137, "HarisenSwingDash", harisen_swing_update, swing_physics_dash),
    SW(138, "StarRodSwing1", starrod_swing_update, swing_physics_friction),
    SW(139, "StarRodSwing3", starrod_swing_update, swing_physics_friction),
    SW(140, "StarRodSwing4", starrod_swing_update, swing_physics_4),
    SW(141, "StarRodSwingDash", starrod_swing_update, swing_physics_dash),
#undef SW
};

// --- the Ray Gun's shot and the Fire Flower's flame (ref: itlgun.c itLGunWeaponAmmo*, itfflower.c itFFlowerWeaponFlame*) -----

#define ITLGUN_AMMO_VEL_X 300.0F
#define ITLGUN_AMMO_STEP_SCALE_X 10.0F
#define ITLGUN_AMMO_CLAMP_SCALE_X (160.0F / 3.0F)
#define ITFFLOWER_AMMO_LIFETIME 30
#define ITFFLOWER_AMMO_VEL 30.0F
#define FGM_EXPLODE_S 0   // nSYAudioFGMExplodeS
typedef struct FlameVars { s32 lifetime; } FlameVars;
static FlameVars *FV(Entity *wp) { return (FlameVars *)ssb64_weapon(wp)->vars; }

static void shot_fx(World *w, Entity *wp, u32 efx, f32 f1, s32 i1)
{
    if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, efx, wp->posture.pos, 0, f1, i1);
}
// wpMapTestAllCheckCollEnd: any surface
static bool shot_map_end(World *w, Entity *wp)
{
    u32 ev = env_air(w, wp, SM_AIR_PROJECT);
    return (ev & (SM_ENV_LANDED | SM_ENV_HIT_WALL | SM_ENV_HIT_CEIL)) ||
           (wp->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL));
}
// ref: itLGunWeaponAmmoProcUpdate: the beam stretches to its length
static bool ammo_update(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    if (x->scale.x < ITLGUN_AMMO_CLAMP_SCALE_X) {
        x->scale.x += ITLGUN_AMMO_STEP_SCALE_X;
        if (x->scale.x > ITLGUN_AMMO_CLAMP_SCALE_X) x->scale.x = ITLGUN_AMMO_CLAMP_SCALE_X;
    }
    return false;
}
// ref: itLGunWeaponAmmoProcMap / itFFlowerWeaponFlameProcMap
static bool ammo_map(World *w, Entity *wp)
{
    if (!shot_map_end(w, wp)) return false;
    shot_fx(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, 1.0F, 0);
    return true;
}
// ref: itLGunWeaponAmmoProcHit (its shield, set-off and absorb too)
static bool ammo_hit(World *w, Entity *wp)
{
    shot_fx(w, wp, SSB64_EFX_IMPACT_SHOCK, 0.0F, ssb64_weapon(wp)->damage);
    return true;
}
// ref: itLGunWeaponAmmoProcHop: turned back off the shield at its full length
static bool ammo_hop(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    Vec3 *vel = &wp->kin.ch[KIN_SELF];
    *vel = ssb64_rotate_about(*vel, x->shield_collide_dir, x->shield_collide_angle * 2);
    x->rotate.z = syUtilsArcTan2(vel->y, vel->x);
    x->scale.x = 1.0F;
    wp->posture.facing = (vel->x > 0.0F) ? +1 : -1;
    return false;
}
// ref: itLGunWeaponAmmoProcReflector
static bool ammo_reflector(World *w, Entity *wp)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    ssb64_weapon_reflector_set_lr(w, wp);
    x->rotate.z = syUtilsArcTan2(wp->kin.ch[KIN_SELF].y, wp->kin.ch[KIN_SELF].x);
    x->scale.x = 1.0F;
    wp->posture.facing = -wp->posture.facing;
    return false;
}
static const SSB64WeaponDesc kLGunAmmo = {   // ref: dITLGunAmmoWeaponDesc
    .kind = SSB64_WP_LGUN_AMMO, .name = "lgun_ammo",
    .proc_update = ammo_update, .proc_map = ammo_map, .proc_hit = ammo_hit, .proc_shield = ammo_hit, .proc_hop = ammo_hop,
    .proc_setoff = ammo_hit, .proc_reflector = ammo_reflector, .proc_absorb = ammo_hit, .pierce = false, .stage_end = true,
};

// ref: itFFlowerWeaponFlameProcUpdate (wpMainDecLifeCheckExpire)
static bool flame_update(World *w, Entity *wp)
{
    (void)w;
    return --FV(wp)->lifetime == 0;
}
// ref: itFFlowerWeaponFlameProcHit (its shield and set-off too): a pop, and the flame goes on
static bool flame_hit(World *w, Entity *wp)
{
    ssb64_sfx_play(w, wp, FGM_EXPLODE_S);
    shot_fx(w, wp, SSB64_EFX_SPARKLE_WHITE, 0.0F, 0);
    return false;
}
static void flame_particles(World *w, Entity *wp)
{
    if (ssb64_fx_live(w))
        ssb64_fx_at2(w, wp, SSB64_EFX_FFLOWER_FLAME, 0, wp->posture.pos, 0, wp->kin.ch[KIN_SELF].x, 0, wp->kin.ch[KIN_SELF].y);
}
// ref: itFFlowerWeaponFlameProcReflector: a fresh life, the other way, and its particles again
static bool flame_reflector(World *w, Entity *wp)
{
    FV(wp)->lifetime = ITFFLOWER_AMMO_LIFETIME;
    ssb64_weapon_reflector_set_lr(w, wp);
    wp->posture.facing = -wp->posture.facing;
    flame_particles(w, wp);
    return false;
}
static const SSB64WeaponDesc kFFlowerFlame = {   // ref: dITFFlowerWeaponFlameWeaponDesc
    .kind = SSB64_WP_FFLOWER_FLAME, .name = "fflower_flame",
    .proc_update = flame_update, .proc_map = ammo_map, .proc_hit = flame_hit, .proc_shield = flame_hit,
    .proc_setoff = flame_hit, .proc_reflector = flame_reflector, .pierce = false, .stage_end = true,
};

// ref: itLGunMakeAmmo / itLGunWeaponAmmoMakeWeapon (WEAPON_FLAG_COLLPROJECT | WEAPON_FLAG_PARENT_FIGHTER)
static void lgun_make_ammo(World *w, Entity *fp, Entity *it, Vec3 pos)
{
    Entity *wp = ssb64_weapon_make_attr(w, fp, SSB64_WP_LGUN_AMMO, pos, true, itcommon(w) + llITCommonDataLGunAmmoWeaponAttributes);
    if (wp) {
        wp->kin.ch[KIN_SELF].x = (f32)wp->posture.facing * ITLGUN_AMMO_VEL_X;
        ssb64_weapon(wp)->rotate.z = syUtilsArcTan2(wp->kin.ch[KIN_SELF].y, wp->kin.ch[KIN_SELF].x);
    }
    IV(it)->multi--;
}
// ref: itFFlowerShootFlame / itFFlowerWeaponFlameMakeWeapon: the flame's angle from llITCommonDataFFlowerFlameAngles
#define llITCommonDataFFlowerFlameAngles 0x360u   // (not an ll*Attributes symbol: the generator's list leaves it out)
static void fflower_shoot_flame(World *w, Entity *fp, Entity *it, Vec3 pos, s32 index, s32 ammo_sub)
{
    f32 angle = be_f32(data_ptr(arena(w), itcommon(w) + llITCommonDataFFlowerFlameAngles + 4u * (u32)index));
    Vec3 vel = v3(__cosf(angle) * ITFFLOWER_AMMO_VEL, __sinf(angle) * ITFFLOWER_AMMO_VEL, 0.0F);
    Entity *wp = ssb64_weapon_make_attr(w, fp, SSB64_WP_FFLOWER_FLAME, pos, true, itcommon(w) + llITCommonDataFFlowerFlameWeaponAttributes);
    if (wp) {
        wp->kin.ch[KIN_SELF] = v3(vel.x * (f32)wp->posture.facing, vel.y, vel.z);
        FV(wp)->lifetime = ITFFLOWER_AMMO_LIFETIME;
        flame_particles(w, wp);
    }
    IV(it)->multi -= ammo_sub;
}

const SSB64WeaponDesc *ssb64_item_weapon_desc(s32 kind)
{
    switch (kind) {
    case SSB64_WP_STARROD_STAR: return &kStarRodStar;
    case SSB64_WP_LGUN_AMMO: return &kLGunAmmo;
    case SSB64_WP_FFLOWER_FLAME: return &kFFlowerFlame;
    default: return NULL;
    }
}

// --- the shooting (ref: ftcommonitemshoot.c) ------------------------------------------------------------------------------

enum { ST_LGUNSHOOT = 142, ST_LGUNSHOOTAIR = 143, ST_FFLOWERSHOOT = 144, ST_FFLOWERSHOOTAIR = 145 };
#define FGM_LGUN_SHOOT 61      // nSYAudioFGMLGunShoot
#define FGM_LGUN_EMPTY 62      // nSYAudioFGMLGunEmpty
#define FGM_BURN_E 26          // nSYAudioFGMBurnE (the flower with fuel)
#define FGM_FFLOWER_BURN 48    // nSYAudioFGMFireFlowerBurn (the flower without)
#define FTCOMMON_FIREFLOWERSHOOT_EFFECT_SPAWN_INT 12
#define FTCOMMON_FIREFLOWERSHOOT_RELEASE_LAG 20
#define FTCOMMON_FIREFLOWERSHOOT_AMMO_INDEX_MAX 8
#define FTCOMMON_FIREFLOWERSHOOT_AMMO_INDEX_LOOP 5
#define MOTION_ATTACK_ID_FFLOWERSHOOT 54   // nFTMotionAttackIDFireFlowerShoot
// ref: ftcommon.h status_vars.common.fireflower
typedef struct FireFlowerVars { s32 flame_vel_index, ammo_sub, effect_make_int, ammo_fire_count, is_release, release_lag; } FireFlowerVars;

static Vec3 hand_point(World *w, Entity *fp, Vec3 off)   // gmCollisionGetFighterPartsWorldPosition on the item hand
{
    DataPtr a = ssb64_attr(w, fp);
    s32 joint = (s32)FTAttributes_joint_itemlight_id(a);
    f32 m = 1.0F / FTAttributes_size(a);
    off = v3(off.x * m, off.y * m, off.z * m);
    return ssb64_skel_point(&ssb64_char(w, fp)->skel, &ssb64_ext(fp)->tree, fp->pose.bone, fp->posture.pos, fp->posture.rot, joint, off);
}
static s32 hand_joint(World *w, Entity *fp) { return (s32)FTAttributes_joint_itemlight_id(ssb64_attr(w, fp)); }

// ref: ftCommonLGunShootProcAccessory: the script's flag 0 fires, from 180 in front of the hand (a click with no shots left)
void ssb64_item_lgun_accessory(World *w, Entity *fp)
{
    Entity *it = ssb64_held_item(w, fp);
    if (!it || S64_FLAG(fp, 0) == 0 || !ssb64_item_is_common(it->art.kind)) return;
    s32 joint = hand_joint(w, fp);
    if (IV(it)->multi != 0) {
        lgun_make_ammo(w, fp, it, hand_point(w, fp, v3(0.0F, 60.0F, 180.0F)));
        ssb64_fx_param(w, fp, SSB64_EFK_SPARKLE_WHITE_SCALE, joint, v3(0.0F, 60.0F, 180.0F));
        ssb64_fx_param(w, fp, SSB64_EFK_DUST_DASH_SMALL, 0, v3(0.0F, 0.0F, -180.0F));   // nFTPartsJointTopN
        ssb64_sfx_play(w, fp, FGM_LGUN_SHOOT);
    } else {
        ssb64_fx_param(w, fp, SSB64_EFK_DUST_LIGHT, joint, v3(0.0F, 60.0F, 180.0F));   // (its lr: -fp->lr)
        ssb64_sfx_play(w, fp, FGM_LGUN_EMPTY);
    }
    S64_FLAG(fp, 0) = 0;
}

// ref: ftCommonFireFlowerShootUpdateAmmoStats: a flame every 8 frames, its angle sweeping 0..4 and back
static void fflower_ammo_stats(World *w, Entity *fp, Entity *it, s32 ammo_sub)
{
    FireFlowerVars *v = S64_VARS(fp, FireFlowerVars);
    if (IV(it)->multi >= ammo_sub) {
        s32 index = (v->flame_vel_index >= FTCOMMON_FIREFLOWERSHOOT_AMMO_INDEX_LOOP)
                        ? FTCOMMON_FIREFLOWERSHOOT_AMMO_INDEX_MAX - v->flame_vel_index : v->flame_vel_index;
        fflower_shoot_flame(w, fp, it, hand_point(w, fp, v3(60.0F, 100.0F, 0.0F)), index, ammo_sub);
    }
    v->ammo_fire_count++;
    if (v->ammo_fire_count > 0x10000) v->ammo_fire_count = 0x10000;
    v->flame_vel_index++;
    if (v->flame_vel_index >= FTCOMMON_FIREFLOWERSHOOT_AMMO_INDEX_MAX) {
        v->flame_vel_index = 0;
        ssb64_set_motion_id(w, fp, MOTION_ATTACK_ID_FFLOWERSHOOT);   // ftParamSetMotionID (the 1P stats: not here)
    }
}

// ref: ftCommonFireFlowerShootProcAccessory: the script's flag 0 starts the stream and holds the pose (anim speed 0) while A
// is held, for at least 5 flames and 20 frames after the last A
void ssb64_item_fflower_accessory(World *w, Entity *fp)
{
    FireFlowerVars *v = S64_VARS(fp, FireFlowerVars);
    if (!(fp->input.hold & SM_BTN_A)) v->is_release = 1;
    if (v->release_lag < FTCOMMON_FIREFLOWERSHOOT_RELEASE_LAG) v->release_lag++;
    if (v->release_lag < FTCOMMON_FIREFLOWERSHOOT_RELEASE_LAG && (fp->input.tap & SM_BTN_A)) v->release_lag = 0;
    Entity *it = ssb64_held_item(w, fp);
    if (!it || !ssb64_item_is_common(it->art.kind)) return;
    if (S64_FLAG(fp, 0) != 0) {
        s32 ammo_sub = (v->ammo_fire_count == 0) ? 2 : 1;
        if (--v->effect_make_int == 0) {
            v->effect_make_int = FTCOMMON_FIREFLOWERSHOOT_EFFECT_SPAWN_INT;
            if (IV(it)->multi < ammo_sub) {
                ssb64_fx_param(w, fp, SSB64_EFK_DUST_LIGHT, hand_joint(w, fp), v3(60.0F, 100.0F, 0.0F));   // (its lr: -fp->lr)
                ssb64_sfx_play(w, fp, FGM_FFLOWER_BURN);
            } else {
                ssb64_fx_param(w, fp, SSB64_EFK_DUST_LIGHT, 0, v3(0.0F, 0.0F, -180.0F));
                ssb64_sfx_play(w, fp, FGM_BURN_E);
            }
        }
        if (--v->ammo_sub == 0) {
            v->ammo_sub = FTCOMMON_FIREFLOWERSHOOT_AMMO_INDEX_MAX;
            fflower_ammo_stats(w, fp, it, ammo_sub);
        }
        if (S64_FLAG(fp, 0) == 1) {
            if (IV(it)->multi >= ammo_sub) {
                ssb64_fx_param_scatter(w, fp, SSB64_EFK_SPARKLE_WHITE_SCALE, hand_joint(w, fp), v3(0.0F, 80.0F, 0.0F),
                                       v3(90.0F, 90.0F, 90.0F));
                ssb64_fx_param(w, fp, SSB64_EFK_DUST_DASH_SMALL, 0, v3(0.0F, 0.0F, -180.0F));
            }
            S64_FLAG(fp, 0) = 2;
            S64_ANIM_SPEED(fp) = 0.0F;   // gcSetAnimSpeed
        }
    }
    if (v->ammo_fire_count >= 5 && v->is_release && v->release_lag >= 20) {
        S64_FLAG(fp, 0) = 0;
        S64_ANIM_SPEED(fp) = 1.0F;
    }
}

static void fflower_init_vars(Entity *fp)   // ftCommonFireFlowerShootInitStatusVars
{
    FireFlowerVars *v = S64_VARS(fp, FireFlowerVars);
    *v = (FireFlowerVars){ .flame_vel_index = 0, .ammo_sub = 1, .effect_make_int = 1 };
}

static bool shoot_set(World *w, Entity *fp, bool air)
{
    Entity *it = ssb64_held_item(w, fp);
    if (!it || !ssb64_item_is_common(it->art.kind)) return false;
    s32 status;
    u8 acc;
    switch (ikind_of(it)) {
    case SSB64_IT_LGUN: status = air ? ST_LGUNSHOOTAIR : ST_LGUNSHOOT, acc = SSB64_PROC_ACCESSORY_LGUN; break;
    case SSB64_IT_FFLOWER: status = air ? ST_FFLOWERSHOOTAIR : ST_FFLOWERSHOOT, acc = SSB64_PROC_ACCESSORY_FFLOWER; break;
    default: return false;
    }
    S64_FLAG(fp, 0) = 0;
    ssb64_set_status(w, fp, status, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, fp);
    ssb64_ext(fp)->proc_accessory = acc;
    if (air) ssb64s_clamp_air_x_max(w, fp);
    fflower_init_vars(fp);
    return true;
}
bool ssb64_item_shoot_set(World *w, Entity *fp) { return shoot_set(w, fp, false); }       // ftCommonItemShootSetStatus
bool ssb64_item_shoot_air_set(World *w, Entity *fp) { return shoot_set(w, fp, true); }    // ftCommonItemShootAirSetStatus

// ref: ftCommonLGunShootProcMap / ...SwitchStatusAir, ftCommonLGunShootAirProcMap / ...SwitchStatusGround (the flower's
// keep its anim speed, held at 0 through the stream)
static void shoot_switch(World *w, Entity *fp, s32 status, bool air)
{
    bool flower = status >= ST_FFLOWERSHOOT;
    f32 speed = flower ? S64_ANIM_SPEED(fp) : 1.0F;
    if (air) ssb64s_set_air(fp);
    else ssb64s_set_ground(fp);
    ssb64_set_status(w, fp, status, S64_ANIM_FRAME(fp), speed, SSB64_PRESERVE_NONE);
    if (air) ssb64s_clamp_air_x_max(w, fp);
    ssb64_ext(fp)->proc_accessory = flower ? SSB64_PROC_ACCESSORY_FFLOWER : SSB64_PROC_ACCESSORY_LGUN;
}
static void shoot_map(World *w, Entity *fp)
{
    if (ssb64s_map_on_edge(w, fp)) return;
    shoot_switch(w, fp, (fp->sm.id == ST_FFLOWERSHOOT) ? ST_FFLOWERSHOOTAIR : ST_LGUNSHOOTAIR, true);
}
static void shoot_air_map(World *w, Entity *fp)
{
    if (!(ssb64_env_air(w, fp, 0) & SM_ENV_LANDED)) return;
    shoot_switch(w, fp, (fp->sm.id == ST_FFLOWERSHOOTAIR) ? ST_FFLOWERSHOOT : ST_LGUNSHOOT, false);
}
static void shoot_update(World *w, Entity *fp) { if (S64_ANIM_FRAME(fp) <= 0.0F) ssb64s_wait_or_fall(w, fp); }   // ftAnimEndCheckSetStatus
static void shoot_physics(World *w, Entity *e) { ssb64s_phys_ground_friction(w, e); }
static void shoot_air_physics(World *w, Entity *e) { ssb64s_phys_air_drift(w, e); }
static const StateDef kShootStates[4] = {
    { "LGunShoot", ST_LGUNSHOOT, -1, shoot_update, NULL, shoot_physics, shoot_map },
    { "LGunShootAir", ST_LGUNSHOOTAIR, -1, shoot_update, NULL, shoot_air_physics, shoot_air_map },
    { "FireFlowerShoot", ST_FFLOWERSHOOT, -1, shoot_update, NULL, shoot_physics, shoot_map },
    { "FireFlowerShootAir", ST_FFLOWERSHOOTAIR, -1, shoot_update, NULL, shoot_air_physics, shoot_air_map },
};

const StateDef *ssb64_item_swing_state(s32 status)
{
    s32 k = status - ST_ITEMSWING_START;
    if (k >= 0 && k < 16) return &kSwingStates[k];
    if (status >= ST_LGUNSHOOT && status <= ST_FFLOWERSHOOTAIR) return &kShootStates[status - ST_LGUNSHOOT];
    return NULL;
}

// ref: ftParamUpdateDamage: a hit that launches (unless its knockback is still paused in hitlag under the stack's 30) may
// knock the held item out: damage over a random 0..59, or an empty shooter half the time (a heavy item stays with a Donkey
// Kong). The draws are the game's, in its order (the second only when the first fails and the shooter is empty).
void ssb64_item_damage_drop(World *w, Entity *fp, s32 damage)
{
    Entity *it = ssb64_held_item(w, fp);
    SSB64Ext *x = ssb64_ext(fp);
    if (!it) return;   // (Link's bomb too)
    if (x->damage_knockback == 0.0F) return;
    if (fp->fighter.hitlag != 0 && x->is_knockback_paused && x->damage_knockback < (x->damage_knockback_stack + 30.0F)) return;
    if (ssb64_item_is_common(it->art.kind) && IVC(it)->weight == WEIGHT_HEAVY && ssb64_char(w, fp)->base.kind == 2) return;   // nFTKindDonkey (and its 1P kinds)
    if (damage > rand_int(w, "item_damage_drop", 60) ||
        (ssb64_item_shoot_no_ammo(it) && rand_int(w, "item_damage_drop_empty", 2) == 0))
        ssb64_item_drop(w, fp);   // ftSetupDropItem
}
