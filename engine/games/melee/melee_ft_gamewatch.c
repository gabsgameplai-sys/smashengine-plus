// melee_ft_gamewatch.c — Mr. Game & Watch (ref: melee src/melee/ft/kinds/ftGameWatch): his four specials.
//   - Chef (neutral B, ftgamewatchspecialn.c; itgamewatchchef.c): sausages flipped out of the pan, five arcs, never the
//     last two used (HSD_Randi), up to attrs x1C per use; B held repeats the flip.
//   - Judgement (side B, ftgamewatchspecials.c; itgamewatchjudge.c): the number comes from HSD_Randi over the weights of
//     attrs x34 (never the last two); each number is its own motion state (SpecialS1..9, AirS1..9) whose script has the hit;
//     a 7 also makes a food (only with items on), the item in his hand is the Judge (itgamewatchjudge.c).
//   - Fire Rescue (up B, ftgamewatchspecialhi.c; itgamewatchrescue.c): the firefighters' trampoline, root motion turned
//     by the stick (ft_80085154), then a landing lag.
//   - Oil Panic (down B, ftgamewatchspeciallw.c; itgamewatchpanic.c): the bucket's absorber (engine's melee_absorb_create),
//     three charges, the release (full bucket) with the absorbed damage.
// His other articles (the jab's greenhouse, the down tilt's manhole, the torch, the parachute, the turtle, the sparky) belong
// to his normal attacks and are not simulated: the renderer draws them from his state (melee_gw_article_view), as it does the
// Oil Panic bucket's model parts (melee_gw_bucket). The model is flat (ftGameWatchAttributes.x0 on the depth axis).
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_script.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define PAD_B (1u << 9)
#define GA(w, e, off) be_f32(melee_special_attr((w), (e)) + (off))
#define GAI(w, e, off) be_s32(melee_special_attr((w), (e)) + (off))

// ftGameWatchAttributes (ref: ftGameWatch/types.h)
enum {
    GA_WIDTH = 0x0, GA_CHEF_LOOPFRAME = 0x18, GA_CHEF_MAX = 0x1C, GA_JUDGE_PRESERVE = 0x20, GA_JUDGE_MUL = 0x24,
    GA_JUDGE_VEL_Y = 0x28, GA_JUDGE_GRAV = 0x2C, GA_JUDGE_TERM = 0x30, GA_JUDGE_ROLL = 0x34, GA_RESCUE_STICK = 0x58,
    GA_RESCUE_ANGLE = 0x5C, GA_RESCUE_LANDING = 0x60, GA_PANIC_PRESERVE = 0x64, GA_PANIC_MUL = 0x68, GA_PANIC_GRAV = 0x6C,
    GA_PANIC_TERM = 0x70, GA_PANIC_ADD = 0x74, GA_PANIC_DMG_MUL = 0x78, GA_PANIC_TURN = 0x7C, GA_PANIC_ABSORB = 0x80,
};

// ftGw_MS_* (ref: ftGameWatch/forward.h) and the first submotion of each (ftGw_SM_*)
enum {
    GW_MS_N = 353, GW_MS_AIRN, GW_MS_S1, GW_MS_S9 = GW_MS_S1 + 8, GW_MS_AIRS1, GW_MS_AIRS9 = GW_MS_AIRS1 + 8, GW_MS_HI,
    GW_MS_AIRHI, GW_MS_LW, GW_MS_LWCATCH, GW_MS_LWSHOOT, GW_MS_AIRLW, GW_MS_AIRLWCATCH, GW_MS_AIRLWSHOOT, GW_MS_END_,
};
#define GW_SM(ms) (295 + ((ms)-GW_MS_N))
enum { MOVE_N = 18, MOVE_S = 19, MOVE_HI = 20, MOVE_LW = 21 };   // FtMoveId
// ItemKind (ref: it/forward.h)
enum { IT_GW_JUDGE = 120, IT_GW_PANIC = 121, IT_GW_CHEF = 122, IT_GW_RESCUE = 124 };
// FtPart numbers (ref: ftGameWatch uses ftParts_GetBoneIndex for these)
enum { PART_TOPN = 0, PART_LTHUMBNB = 31, PART_RTHUMBNB = 49 };

// ftGw_MF_* transition flags (ref: ftgamewatchspecialn.c transition_flags; ftgamewatchspeciallw.c transition_flags0 / 1)
#define MF_N_COLL (MF_KEEP_HIT_STATUS | MF_SKIP_HIT | MF_SKIP_MODEL | MF_SKIP_MAT_ANIM | (1u << 12) | MF_UPDATE_CMD | (1u << 18) | \
                   (1u << 19) | (1u << 22) | (1u << 26) | (1u << 27))
#define MF_LW_COLL (MF_KEEP_GFX | (MF_N_COLL & ~MF_SKIP_MODEL))
#define MF_LW_ACT (MF_KEEP_GFX | MF_SKIP_HIT | MF_SKIP_MAT_ANIM | (1u << 12) | MF_UPDATE_CMD | (1u << 18) | (1u << 19) | (1u << 22) | \
                   (1u << 26) | (1u << 27))
#define MF_S_COLL MF_N_COLL

enum {
    MCB_GW_DAMAGE = MCB_SPECIAL + 24,   // take_dmg_cb / death2_cb: ftGw_Init_OnDamage
    MCB_GW_CHEF,                        // accessory4_cb: ftGw_SpecialN_CreateSausage
    MCB_GW_JUDGE,                       // accessory4_cb: ftGw_SpecialS_ItemJudgementSetup
    MCB_GW_JUDGE_PRE, MCB_GW_JUDGE_POST,   // pre_hitlag_cb / post_hitlag_cb
    MCB_GW_RESCUE,                      // accessory4_cb: ftGw_SpecialHi_ItemRescueSetup
    MCB_GW_RESCUE_PRE, MCB_GW_RESCUE_POST,
    MCB_GW_PANIC,                       // accessory4_cb: ftGw_SpecialLw_ItemPanicSetup
    MCB_GW_PANIC_PRE, MCB_GW_PANIC_POST,
    MCB_GW_KB_PAN,                      // Kirby's first accessory4_cb: fn_8010CFB0 (the pan comes out, then the sausages)
};

// Fighter.u.gw (ref: ftGameWatch/types.h ftGameWatch_FighterVars) in sm.inst: the item references are entity handles + 1
typedef struct GwVars {
    u32 _dead_state[4];
    s32 judge1, judge2;     // x222C / x2230: the last two numbers (0..8)
    s32 judge_jump;         // x2234: the air Judgement's hop used
    s32 charge;             // x2238: the bucket's level 0..3
    s32 panic_damage;       // x223C: what it holds
    s32 chef1, chef2;       // x2240 / x2244: the last two sausage arcs
    s32 judgement, panic, rescue;   // x2264 / x2268 / x226C
} GwVars;
_Static_assert(sizeof(GwVars) <= sizeof(((Entity *)0)->sm.inst), "GwVars");
static GwVars *FV(Entity *e) { return (GwVars *)e->sm.inst; }

// Kirby with Game & Watch's hat (ref: ftKirby/ftkirbyspecialgamewatch.c) cooks with the same Chef under his own motion ids
// (ftKb_MS_GwSpecialN 510, GwSpecialAirN 511), his attributes (specialn_gw_*: G&W's x18 / x1C at +0x3CC), his sausage kind
// (It_Kind_Kirby_GameWatchChef from the hat file) and the last two arcs in his copy variables (u.kb.xD4, xD8); his pan is an item
// of its own (It_Kind_Kirby_GameWatchChefPan, a held visual: its serial only)
static bool kb_gw(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
#define NGA(w, e, off) be_f32(melee_special_attr((w), (e)) + (kb_gw((w), (e)) ? 0x3CC : 0) + (off))
static s32 gw_nms(const World *w, const Entity *e, bool air) { return kb_gw(w, e) ? (air ? 511 : 510) : (air ? GW_MS_AIRN : GW_MS_N); }
typedef struct GwChef { s32 chef1, chef2; } GwChef;
_Static_assert(offsetof(GwVars, chef2) == offsetof(GwVars, chef1) + 4, "GwChef");
static GwChef *CHV(const World *w, Entity *e)
{
    return kb_gw(w, e) ? (GwChef *)(void *)&melee_kb_copy_vars(e)->gw : (GwChef *)(void *)&FV(e)->chef1;
}

// mv.gw.SpecialN: isChefLoopDisable, maxSausage; mv.gw.SpecialLw: isRelease, turnFrames; mv for Fire Rescue: lstick_angle
enum { MV_CHEF_DISABLE = 0x0, MV_CHEF_COUNT = 0x4, MV_LW_RELEASE = 0x0, MV_LW_TURN = 0x4, MV_HI_ANGLE = 0x20 };

static Entity *item_ref(World *w, s32 h)
{
    Entity *it = h ? world_entity(w, h - 1) : NULL;
    return it && it->kind == SM_KIND_ARTICLE ? it : NULL;
}
static s32 ref_of(const World *w, const Entity *e) { return e ? entity_handle(w, e) + 1 : 0; }

static void change(World *w, Entity *e, s32 msid, u32 flags, f32 start)
{
    melee_change_motion(w, e, msid, flags, start, 1.0F, 0.0F);
}
static void clear_cmd_vars(Entity *e)   // Fighter_ClearCmdVars
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
}
static bool ground_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }          // ft_800827A0
static bool ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }    // ft_80082708
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }                           // ft_80081D0C
static Vec3 part_point(const World *w, const Entity *e, s32 part, Vec3 off)
{
    return melee_joint_point(w, e, melee_part_joint(w, e, part), off);
}

// =====================================================================================================
// Chef (ref: ftgamewatchspecialn.c, itgamewatchchef.c)
// =====================================================================================================

// itGamewatchchefAttributes: x4 the wall bounce, x8 the life flying, xC the life burning out; then five arcs of
// { vx, vy, gravity, fall cap, spin }
enum { CA_BOUNCE = 0x4, CA_LIFE = 0x8, CA_BURN = 0xC, CA_ARCS = 0x10, CA_ARC_SIZE = 0x14 };
static f32 cf(const World *w, const Entity *it, u32 off) { return be_f32(melee_item_special(w, it) + off); }
typedef struct Sausage { s32 index; } Sausage;   // itGamewatchchef_ItemVars.x4
_Static_assert(sizeof(Sausage) <= sizeof(((MeleeItem *)0)->vars), "Sausage");
static Sausage *SG(Entity *it) { return (Sausage *)melee_item(it)->vars; }
static f32 arc(const World *w, const Entity *it, u32 field) { return cf(w, it, CA_ARCS + CA_ARC_SIZE * (u32)SG((Entity *)it)->index + field); }

// ref: it_802C875C: it stops and burns out for attrs xC frames
static void sausage_burn(World *w, Entity *it)
{
    SELF(it) = v3(0.0F, 0.0F, 0.0F);
    melee_item_set_lifetime(w, it, cf(w, it, CA_BURN));
    melee_item_set_state(w, it, 1);
}

// ref: itGamewatchchef_UnkMotion0_Anim: the food turns about its root's X axis by its arc's spin each frame, then the life
static bool sausage_anim0(World *w, Entity *it)
{
    melee_item(it)->rot.x += arc(w, it, 0x10);
    it->art.life -= 1.0F;
    if (it->art.life <= 0.0F) {
        it->art.life = 0.0F;
        sausage_burn(w, it);
    }
    return false;
}
// ref: itGamewatchchef_UnkMotion0_Phys
static void sausage_phys0(World *w, Entity *it) { melee_item_gravity(it, arc(w, it, 0x8), arc(w, it, 0xC)); }
// ref: itGamewatchchef_UnkMotion0_Coll: walls turn it back (half the speed), a floor or ceiling burns it
static bool sausage_coll(World *w, Entity *it)
{
    if (SELF(it).x != 0.0F) {
        u32 mask = melee_item_collide_air_ex(w, it, 0);   // it_8026DAA8
        if (mask & (SM_COLL_LWALL | SM_COLL_RWALL)) SELF(it).x *= -cf(w, it, CA_BOUNCE);
        if (mask & (SM_COLL_FLOOR | SM_COLL_CEIL)) sausage_burn(w, it);
    }
    return false;
}
// ref: itGamewatchchef_UnkMotion1_Anim: it blinks and goes
static bool sausage_anim1(World *w, Entity *it)
{
    (void)w;
    it->art.life -= 1.0F;
    if (it->art.life <= 0.0F) {
        it->art.life = 0.0F;
        return true;
    }
    if (((s32)it->art.life & 2)) melee_item(it)->flags &= ~(u32)MIT_HIDDEN;   // it_8026BB20
    else melee_item(it)->flags |= MIT_HIDDEN;                                  // it_8026BB44
    return false;
}
static void sausage_phys1(World *w, Entity *it) { (void)w, (void)it; }

static bool sausage_dmg_dealt(World *w, Entity *it) { sausage_burn(w, it); return false; }   // itGameWatchChef_Logic112_DmgDealt
static bool sausage_stopped(World *w, Entity *it) { sausage_burn(w, it); return false; }     // _Clanked, _HitShield
static bool sausage_absorbed(World *w, Entity *it)
{
    sausage_burn(w, it);
    it->art.life = 0.0F;
    return false;
}
static bool sausage_reflected(World *w, Entity *it)   // itReflectItemAndUpdateRotation: it_80273030, the turned facing
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &SELF(it);
    v->x = -v->x * it->art.speed_mul;
    v->y = -v->y * it->art.speed_mul;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    it->art.life = m->halflife;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    return false;
}
static bool sausage_shield_bounced(World *w, Entity *it)   // itColl_BounceOffShield
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &SELF(it);
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y);   // lbVector_Mirror: x and y only
    v->x -= d * n.x, v->y -= d * n.y;
    if (!(sm_absf(v->x) < 0.00001F) || m->facing == 0.0F) m->facing = v->x >= 0.0F ? 1.0F : -1.0F;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    return false;
}

static const MeleeItemState kSausageStates[2] = { { sausage_anim0, sausage_phys0, sausage_coll },
                                                  { sausage_anim1, sausage_phys1, sausage_coll } };
static const MeleeItemDef kSausage = {
    .kind = IT_GW_CHEF, .name = "gamewatch_chef", .states = kSausageStates, .nstates = 2, .load_states = 2,
    .dmg_dealt = sausage_dmg_dealt, .clanked = sausage_stopped, .hit_shield = sausage_stopped, .absorbed = sausage_absorbed,
    .shield_bounced = sausage_shield_bounced, .reflected = sausage_reflected, .anim_frames = 1, .draw_anim = true,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};

// --- Chef: his side (ref: ftgamewatchspecialn.c) ---------------------------------------------------------------

// ref: ftGw_SpecialN_CreateSausage (accessory4_cb): cmd var 0 flips one out of the pan, if fewer than attrs x1C are out
static void chef_create(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 0) return;
    GwChef *v = CHV(w, e);
    CMD_VAR(e, 0) = 0;
    if ((f32)MV_I(e, MV_CHEF_COUNT) < NGA(w, e, GA_CHEF_MAX)) {
        MV_I(e, MV_CHEF_COUNT)++;
        Vec3 pos = part_point(w, e, PART_LTHUMBNB, v3(2.5F, 6.5F, 0.0F));
        pos.z = 0.0F;   // Item_InitSpawnPositionFromParent (it_802C837C); Game & Watch's own depth is flat anyway
        s32 cand[5], n = 0;   // the arcs but the last two
        for (s32 i = 0; i < 5; i++)
            if (i != v->chef1 && i != v->chef2) cand[n++] = i;
        s32 pick = cand[rng_gameplay(w, entity_index(w, e), kb_gw(w, e) ? "gw_chef_kb" : "gw_chef", (u32)n)];   // HSD_Randi(n)
        v->chef2 = v->chef1;
        v->chef1 = pick;
        // ref: itgamewatchchef.c:it_802C837C + it_802C84A0
        MeleeItemSpawn sp = { kb_gw(w, e) ? IT_KIRBY_GAMEWATCHCHEF : IT_GW_CHEF, e, pos, FACING(e), -1, false };
        Entity *it = melee_item_spawn(w, &sp);
        if (it) {
            SG(it)->index = pick;
            melee_item_set_lifetime(w, it, cf(w, it, CA_LIFE));
            SELF(it).x = arc(w, it, 0x0) * melee_item(it)->facing;
            SELF(it).y = arc(w, it, 0x4);
            SELF(it).z = 0.0F;
            melee_item_set_state(w, it, 0);
            melee_item_owner_scale(it);   // it_8027CE64 -> it_80274594, after the state's hitbox
        }
    }
    H(e)->cb_accessory4 = MCB_NONE;
}

static void chef_vars(World *w, Entity *e)
{
    CMD_VAR(e, 0) = CMD_VAR(e, 1) = CMD_VAR(e, 2) = 0;
    MV_I(e, MV_CHEF_DISABLE) = 0;
    MV_I(e, MV_CHEF_COUNT) = 0;
    H(e)->cb_accessory4 = kb_gw(w, e) ? MCB_GW_KB_PAN : MCB_GW_CHEF;
}
// ref: ftkirbyspecialgamewatch.c:fn_8010CFB0 (Kirby's): the pan in his left thumb (it_802C74D8), then the sausages
static void kb_pan(World *w, Entity *e)
{
    MeleeItemSpawn sp = { IT_KIRBY_GAMEWATCHCHEFPAN, e, part_point(w, e, PART_LTHUMBNB, v3(0.0F, 0.0F, 0.0F)), FACING(e), -1, false };
    (void)melee_item_spawn(w, &sp);   // (cosmetic: the serial; with no pan, no take_dmg_cb either)
    H(e)->cb_accessory4 = MCB_GW_CHEF;
}
static void n_enter(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    change(w, e, gw_nms(w, e, false), MF_NONE, 0.0F);
    melee_anim_step(w, e);
    chef_vars(w, e);
}
static void air_n_enter(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    change(w, e, gw_nms(w, e, true), MF_NONE, 0.0F);
    melee_anim_step(w, e);
    chef_vars(w, e);
}
// ref: ftGw_SpecialN_Loop / ftGw_SpecialAirN_Loop: the flip again from attrs x18's frame
static void chef_loop(World *w, Entity *e, bool air)
{
    change(w, e, gw_nms(w, e, air), MF_N_COLL, NGA(w, e, GA_CHEF_LOOPFRAME) - 1.0F);
    melee_anim_step(w, e);
    CMD_VAR(e, 1) = CMD_VAR(e, 2) = 0;
    MV_I(e, MV_CHEF_DISABLE) = 0;
    H(e)->cb_accessory4 = MCB_GW_CHEF;
}
static void chef_anim_common(World *w, Entity *e, bool air)
{
    if (CMD_VAR(e, 2) != 0) {
        CMD_VAR(e, 2) = 0;
        if ((f32)MV_I(e, MV_CHEF_COUNT) < NGA(w, e, GA_CHEF_MAX) && MV_I(e, MV_CHEF_DISABLE) == 0) chef_loop(w, e, air);
    }
    if (melee_anim_remaining(e)) return;
    if (air) melee_fall_enter(w, e);
    else melee_wait_enter(w, e, 0.0F);
}
static void n_anim(World *w, Entity *e) { chef_anim_common(w, e, false); }
static void air_n_anim(World *w, Entity *e) { chef_anim_common(w, e, true); }
// ref: ftGw_SpecialN_IASA: B let go stops the repeat; B pressed again restarts the flip once the script allows it
static void chef_iasa_common(World *w, Entity *e, bool air)
{
    if (!(IN(e)->held[0] & PAD_B)) MV_I(e, MV_CHEF_DISABLE) = 1;
    if (CMD_VAR(e, 1) != 0 && (IN(e)->pressed & PAD_B) && (f32)MV_I(e, MV_CHEF_COUNT) < NGA(w, e, GA_CHEF_MAX)) chef_loop(w, e, air);
}
static void n_iasa(World *w, Entity *e) { chef_iasa_common(w, e, false); }
static void air_n_iasa(World *w, Entity *e) { chef_iasa_common(w, e, true); }
static void n_coll(World *w, Entity *e)
{
    if (ground_stop(w, e)) return;
    melee_ground_to_air(w, e, gw_nms(w, e, true), MF_N_COLL);
    H(e)->cb_accessory4 = MCB_GW_CHEF;
}
static void air_n_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, gw_nms(w, e, false), MF_N_COLL);
    H(e)->cb_accessory4 = MCB_GW_CHEF;
}

// --- Judgement (ref: ftgamewatchspecials.c, itgamewatchjudge.c) --------------------------------------------------

// ref: ftGw_SpecialS_GetRandomInt: HSD_Randi over the weights (attrs x34) of the nine numbers but the last two
static s32 judge_roll(World *w, Entity *e)
{
    GwVars *v = FV(e);
    s32 cand[9], cum[9], n = 0, total = 0;
    for (s32 j = 0; j < 9; j++) {
        if (j == v->judge1 || j == v->judge2) continue;
        cand[n] = j;
        total += GAI(w, e, GA_JUDGE_ROLL + 4 * j);
        cum[n] = total;
        n++;
    }
    s32 r = (s32)rng_gameplay(w, entity_index(w, e), "gw_judge", (u32)total);   // HSD_Randi(total)
    s32 result = 0;   // (undefined in the game if nothing matches: it cannot)
    for (s32 i = 0; i < n; i++)
        if (r < cum[i]) {
            result = cand[i];
            break;
        }
    v->judge2 = v->judge1;
    v->judge1 = result;
    return result;
}

static Entity *judgement_of(World *w, Entity *e) { return item_ref(w, FV(e)->judgement); }
static bool in_judge_state(const Entity *e) { return e->sm.id >= GW_MS_S1 && e->sm.id <= GW_MS_AIRS9; }

// ref: itgamewatchjudge.c:itGameWatchJudge_Logic77_Destroyed -> ftGw_SpecialS_ItemJudgementSetFlag
static void judge_destroyed(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    if (o && o->kind == SM_KIND_FIGHTER && FV(o)->judgement == ref_of(w, it)) {
        FV(o)->judgement = 0;
        H(o)->cb_take_dmg = MCB_NONE;
    }
}
// ref: itGamewatchjudge_UnkMotion0_Anim: it goes when he leaves the move's states
static bool judge_anim(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    return !o || !in_judge_state(o);
}
static void judge_picked_up(World *w, Entity *it)
{
    CMD_VAR(it, 0) = CMD_VAR(it, 1) = 0;
    if (melee_item_owner(w, it)) melee_item_set_state(w, it, 0);
}
// the number's face: it_80273670(item, 0, number) leaves the model on that frame of its animation 0 and removes the
// animation, so no state animation plays over it (presentation)
static s32 judge_face(const Entity *it) { return *(const s32 *)&melee_citem(it)->vars[0]; }
// ref: it_802C78B8 (spawn and every frame): the sign (the grandchild joint) turns half round when he faces right, so its
// numbered side faces the camera either way (presentation)
static f32 judge_turn(const Entity *it) { return it->posture.facing == 1 ? (f32)MELEE_PI : 0.0F; }
static const MeleeItemState kJudgeStates[1] = { { judge_anim, NULL, NULL } };
static const s8 kJudgeDescs[1] = { -1 };
static const MeleeItemDef kJudge = {
    .kind = IT_GW_JUDGE, .name = "gamewatch_judge", .states = kJudgeStates, .nstates = 1, .load_states = 1,
    .destroyed = judge_destroyed, .picked_up = judge_picked_up, .draw_face = judge_face, .draw_grand_ry = judge_turn,
    .draw_anim = true, .descs = kJudgeDescs,
};

// ref: ftGw_SpecialS_ItemJudgementSetup (accessory4_cb): cmd var 1 puts the Judge in his hand (RThumbNb)
static void judge_setup(World *w, Entity *e)
{
    GwVars *v = FV(e);
    if (CMD_VAR(e, 1) != 0) {
        CMD_VAR(e, 1) = 0;
        Vec3 p = part_point(w, e, PART_RTHUMBNB, v3(0.0F, 0.0F, 0.0F));
        MeleeItemSpawn sp = { IT_GW_JUDGE, e, p, FACING(e), -1, false };
        Entity *it = melee_item_spawn(w, &sp);
        if (it) {
            melee_item_attach(w, it, e, melee_part_joint(w, e, PART_RTHUMBNB));
            melee_item_owner_scale(it);   // it_8027CE64
            *(s32 *)&melee_item(it)->vars[0] = v->judge1 + 1;
        }
        v->judgement = ref_of(w, it);
        // a 7 makes a food (it_8028FAF4) when items are on; the scenarios play with items off
        if (it) H(e)->cb_take_dmg = MCB_GW_DAMAGE;
        H(e)->cb_pre_hitlag = MCB_GW_JUDGE_PRE;
        H(e)->cb_post_hitlag = MCB_GW_JUDGE_POST;
        H(e)->cb_accessory4 = MCB_NONE;
    }
}
static void judge_calls(Entity *e)   // ftGameWatch_SpecialS_SetCall
{
    if (FV(e)->judgement) H(e)->cb_take_dmg = MCB_GW_DAMAGE;
    H(e)->cb_pre_hitlag = MCB_GW_JUDGE_PRE;
    H(e)->cb_post_hitlag = MCB_GW_JUDGE_POST;
    H(e)->cb_accessory4 = MCB_GW_JUDGE;
}
static void judge_vars(Entity *e)
{
    CMD_VAR(e, 1) = 0;
    CMD_VAR(e, 0) = 0;
    H(e)->cb_accessory4 = MCB_GW_JUDGE;
}
static void s_enter(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    s32 n = judge_roll(w, e);
    change(w, e, GW_MS_S1 + n, MF_NONE, 0.0F);
    melee_anim_step(w, e);
    judge_vars(e);
}
static void air_s_enter(World *w, Entity *e)
{
    SELF(e).x /= GA(w, e, GA_JUDGE_PRESERVE);
    s32 n = judge_roll(w, e);
    change(w, e, GW_MS_AIRS1 + n, MF_NONE, 0.0F);
    melee_anim_step(w, e);
    judge_vars(e);
}
static void s_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void air_s_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}
static void s_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 1) CMD_VAR(e, 0) = 2;
    melee_phys_ground_friction(w, e);
}
// ref: ftGw_SpecialAirS_Phys: from the script's cmd var 0 the air hop (once a jump), then his gravity attrs x2C / x30
static void air_s_phys(World *w, Entity *e)
{
    u32 cv = CMD_VAR(e, 0);
    if (cv >= 1) {
        if (cv == 1) {
            CMD_VAR(e, 0) = 2;
            if (FV(e)->judge_jump == 0) {
                FV(e)->judge_jump = 1;
                SELF(e).y = GA(w, e, GA_JUDGE_VEL_Y);
            } else {
                SELF(e).y = 0.0F;
            }
        }
        melee_fall_step(e, GA(w, e, GA_JUDGE_GRAV), GA(w, e, GA_JUDGE_TERM));
    } else {
        melee_fall_basic(w, e);
    }
    melee_self_deaccel(e, GA(w, e, GA_JUDGE_MUL));
}
static void s_coll(World *w, Entity *e)
{
    if (ground_stop(w, e)) return;
    s32 n = FV(e)->judge1;
    melee_ground_to_air(w, e, GW_MS_AIRS1 + n, MF_S_COLL);
    if (CMD_VAR(e, 0) == 1) CMD_VAR(e, 0) = 2;
    judge_calls(e);
}
static void air_s_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    FV(e)->judge_jump = 0;
    melee_air_to_ground(w, e, GW_MS_S1 + FV(e)->judge1, MF_S_COLL);
    judge_calls(e);
}
static void judge_remove(World *w, Entity *e)
{
    Entity *it = judgement_of(w, e);
    if (!it) return;
    melee_item_destroy(w, it);   // it_802C7A84 (its Destroyed clears the fighter's side)
    FV(e)->judgement = 0;
    H(e)->cb_take_dmg = MCB_NONE;
    H(e)->cb_pre_hitlag = H(e)->cb_post_hitlag = MCB_NONE;
}

// --- Fire Rescue (ref: ftgamewatchspecialhi.c, itgamewatchrescue.c) ----------------------------------------------

static Entity *rescue_of(World *w, Entity *e) { return item_ref(w, FV(e)->rescue); }
static bool in_rescue_state(const Entity *e) { return e->sm.id == GW_MS_HI || e->sm.id == GW_MS_AIRHI; }

// ref: itGameWatchRescue: it_802C8158 — the trampoline forgets its fighter (ftGw_SpecialHi_ItemRescueSetNULL)
static void rescue_destroyed(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    if (o && o->kind == SM_KIND_FIGHTER && FV(o)->rescue == ref_of(w, it)) {
        FV(o)->rescue = 0;
        H(o)->cb_take_dmg = MCB_NONE;
    }
}
// ref: itGamewatchrescue_UnkMotion1_Anim: it goes when he leaves the move's states
static bool rescue_anim(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    return !o || !in_rescue_state(o);
}
static const MeleeItemState kRescueStates[2] = { { rescue_anim, NULL, NULL }, { rescue_anim, NULL, NULL } };
static const MeleeItemDef kRescue = {
    .kind = IT_GW_RESCUE, .name = "gamewatch_rescue", .states = kRescueStates, .nstates = 2, .load_states = 2,
    .destroyed = rescue_destroyed, .anim_frames = 2, .draw_anim = true,
};

static void rescue_remove(World *w, Entity *e)   // ftGw_SpecialHi_ItemRescueRemove
{
    Entity *it = rescue_of(w, e);
    if (!it) return;
    melee_item_destroy(w, it);
    FV(e)->rescue = 0;
    H(e)->cb_take_dmg = MCB_NONE;
}

// ref: ftGw_SpecialHi_ItemRescueSetup (accessory4_cb): the trampoline under his feet (2.5 below TopN), in the state for the
// ground or air version
static void rescue_setup(World *w, Entity *e)
{
    GwVars *v = FV(e);
    if (!v->rescue) {
        Vec3 p = part_point(w, e, PART_TOPN, v3(0.0F, 0.0F, 0.0F));
        p.y = -((2.5F * ATTR(w, e, model_scaling)) - p.y);   // ftCommon_GetModelScale
        p.z = 0.0F;   // Item_InitSpawnPosition(.., true)
        MeleeItemSpawn sp = { IT_GW_RESCUE, e, p, FACING(e), -1, false };
        Entity *it = melee_item_spawn(w, &sp);
        if (it) {
            melee_item_owner_scale(it);   // it_8027CE64
            CMD_VAR(it, 0) = CMD_VAR(it, 1) = CMD_VAR(it, 2) = 0;   // Item_ClearCmdVars
            melee_item_set_state(w, it, e->sm.id - GW_MS_HI);       // it_802C8208
            melee_item_step(w, it);                                  // Item_802694CC
        }
        v->rescue = ref_of(w, it);
        if (it) H(e)->cb_take_dmg = MCB_GW_DAMAGE;
    }
    H(e)->cb_pre_hitlag = MCB_GW_RESCUE_PRE;
    H(e)->cb_post_hitlag = MCB_GW_RESCUE_POST;
    H(e)->cb_accessory4 = MCB_NONE;
}
static void hi_vars(Entity *e)
{
    clear_cmd_vars(e);
    H(e)->cb_accessory4 = MCB_GW_RESCUE;
}
static void hi_enter(World *w, Entity *e)
{
    e->kin.ch[KIN_GAME1].y = 0.0F;   // x74_self_accel.y
    SELF(e).y = 0.0F;
    melee_to_air_all_jumps(w, e);    // ftCommon_8007D60C
    change(w, e, GW_MS_HI, MF_NONE, 0.0F);
    MV_F(e, MV_HI_ANGLE) = 0.0F;     // Fighter.lstick_angle, cleared by the motion change
    hi_vars(e);
    melee_anim_step(w, e);
}
static void air_hi_enter(World *w, Entity *e)
{
    melee_to_air_all_jumps(w, e);
    change(w, e, GW_MS_AIRHI, MF_NONE, 0.0F);
    MV_F(e, MV_HI_ANGLE) = 0.0F;
    hi_vars(e);
    melee_anim_step(w, e);
}
static void hi_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    f32 lag = GA(w, e, GA_RESCUE_LANDING);
    if (lag == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, lag);   // ftCo_80096900
}
// ref: ftGw_SpecialAirHi_IASA: past attrs x58 the stick tilts the climb (the model turns to face that way)
static void hi_iasa(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) != 0) return;
    f32 sx = sm_absf(LSX(e));
    if (sx > GA(w, e, GA_RESCUE_STICK)) {
        f32 thr = sx - GA(w, e, GA_RESCUE_STICK);
        f32 dir = LSX(e) > 0.0F ? 1.0F : -1.0F;
        f32 angle = (thr * dir) * GA(w, e, GA_RESCUE_ANGLE);
        melee_update_facing(e);
        e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)e->posture.facing);   // ftPartSetRotY(fp, 0, pi/2 * facing)
        MV_F(e, MV_HI_ANGLE) = -angle;
        CMD_VAR(e, 0) = 1;
    }
}
// ref: ft_80085154: TransN's motion turned by lstick_angle
static void hi_phys(World *w, Entity *e)
{
    (void)w;
    f32 c = melee_cosf(MV_F(e, MV_HI_ANGLE)), s = melee_sinf(MV_F(e, MV_HI_ANGLE));
    f32 y = X(e)->transn_off.y, x = X(e)->transn_off.z * FACING(e);
    SELF(e).x = (x * c) - (y * s);
    SELF(e).y = (x * s) + (y * c);
}
// ref: ftGw_SpecialAirHi_Coll: from anim frame 4 a landing (rising: out of the move; falling: as a ledge or floor)
static void hi_coll(World *w, Entity *e)
{
    f32 lag = GA(w, e, GA_RESCUE_LANDING);
    if (!(X(e)->anim_frame > 4.0F)) return;
    if (SELF(e).y >= 0.0F) {
        if (air_landed(w, e)) {
            rescue_remove(w, e);
            melee_land_from_air(w, e);   // ftCommon_8007D7FC
            melee_landingfallspecial_enter(w, e, false, lag);
            H(e)->cb_take_dmg = MCB_NONE;
        }
    } else {
        if (melee_env_air(w, e, X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true)) melee_landingfallspecial_enter(w, e, false, lag);
        else if (melee_cliff_catch(w, e)) melee_cliff_catch_enter(w, e);
    }
}

// --- Oil Panic (ref: ftgamewatchspeciallw.c, itgamewatchpanic.c) -------------------------------------------------

enum { PANIC_FULL = 3 };
static Entity *panic_of(World *w, Entity *e) { return item_ref(w, FV(e)->panic); }
static bool in_shoot_state(const Entity *e) { return e->sm.id >= GW_MS_LWSHOOT && e->sm.id <= GW_MS_AIRLWSHOOT; }   // ftGw_SpecialLw_ItemCheckPanicRemove

// ref: itGameWatchPanic_Logic78_Destroyed -> ftGw_SpecialLw_ItemPanicSetFlag
static void panic_destroyed(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    if (o && o->kind == SM_KIND_FIGHTER && FV(o)->panic == ref_of(w, it)) {
        FV(o)->panic = 0;
        H(o)->cb_take_dmg = MCB_NONE;
    }
}
// ref: itGamewatchpanic_UnkMotion1_Anim: it goes when he leaves the release's states
static bool panic_anim(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    return !o || !in_shoot_state(o);
}
static void panic_picked_up(World *w, Entity *it)
{
    CMD_VAR(it, 0) = CMD_VAR(it, 1) = 0;
    Entity *o = melee_item_owner(w, it);
    if (o) {
        it->situation = o->situation;   // ip->ground_or_air = ftLib_GetGroundAir(owner)
        melee_item_set_state(w, it, o->situation == SM_GROUND ? 0 : 1);
        melee_item_step(w, it);   // Item_802694CC
    }
}
static const MeleeItemState kPanicStates[2] = { { panic_anim, NULL, NULL }, { panic_anim, NULL, NULL } };
static const MeleeItemDef kPanic = {
    .kind = IT_GW_PANIC, .name = "gamewatch_panic", .states = kPanicStates, .nstates = 2, .load_states = 2,
    .destroyed = panic_destroyed, .picked_up = panic_picked_up, .anim_frames = 1, .draw_anim = true,
};

static void panic_remove(World *w, Entity *e)
{
    Entity *it = panic_of(w, e);
    if (!it) return;
    melee_item_destroy(w, it);
    FV(e)->panic = 0;
    H(e)->cb_take_dmg = MCB_NONE;
}
// ref: ftGw_SpecialLw_ItemPanicSetup (accessory4_cb): the bucket item at TopN, attached to it
static void panic_setup(World *w, Entity *e)
{
    GwVars *v = FV(e);
    if (!v->panic) {
        Vec3 p = part_point(w, e, PART_TOPN, v3(0.0F, 0.0F, 0.0F));
        MeleeItemSpawn sp = { IT_GW_PANIC, e, p, FACING(e), -1, false };
        Entity *it = melee_item_spawn(w, &sp);
        if (it) {
            melee_item_settle(w, it);   // it_80276100
            melee_item_attach(w, it, e, melee_part_joint(w, e, PART_TOPN));   // Item_AttachGameWatchArticle
            melee_item_owner_scale(it);
        }
        v->panic = ref_of(w, it);
    }
    if (v->panic) H(e)->cb_take_dmg = MCB_GW_DAMAGE;
    H(e)->cb_pre_hitlag = MCB_GW_PANIC_PRE;
    H(e)->cb_post_hitlag = MCB_GW_PANIC_POST;
    H(e)->cb_accessory4 = MCB_NONE;
}

static void absorber(World *w, Entity *e)
{
    MeleeAbsorbDesc d = melee_absorb_desc(melee_special_attr(w, e) + GA_PANIC_ABSORB);
    melee_absorb_create(w, e, &d);
}
// ftGw_SpecialLw_UpdateBucketModel is the bucket's model parts: presentation

static void lw_vars(Entity *e)
{
    CMD_VAR(e, 1) = 0;
    CMD_VAR(e, 0) = 0;
    MV_I(e, MV_LW_RELEASE) = 0;
    MV_I(e, MV_LW_TURN) = 0;
}

// ref: ftGw_SpecialLwShoot_ReleaseOil / ftGw_SpecialAirLwShoot_ReleaseOil: a full bucket pours out, its damage
// held-damage * attrs x78 + attrs x74 into cmd var 1 (the script's hits take it)
static void release_oil(World *w, Entity *e, bool air)
{
    change(w, e, air ? GW_MS_AIRLWSHOOT : GW_MS_LWSHOOT, MF_NONE, 0.0F);
    melee_anim_step(w, e);
    GwVars *v = FV(e);
    u32 d = (u32)((f32)v->panic_damage * GA(w, e, GA_PANIC_DMG_MUL));
    CMD_VAR(e, 1) = (u32)((f32)d + GA(w, e, GA_PANIC_ADD));
    v->charge = 0;
    v->panic_damage = 0;
    H(e)->cb_accessory4 = MCB_GW_PANIC;
}
static void lw_enter(World *w, Entity *e)
{
    if (FV(e)->charge >= PANIC_FULL) {
        release_oil(w, e, false);
        return;
    }
    SELF(e).y = 0.0F;
    change(w, e, GW_MS_LW, MF_NONE, 0.0F);
    melee_anim_step(w, e);
    lw_vars(e);
}
static void air_lw_enter(World *w, Entity *e)
{
    if (FV(e)->charge >= PANIC_FULL) {
        release_oil(w, e, true);
        return;
    }
    SELF(e).x /= GA(w, e, GA_PANIC_PRESERVE);
    SELF(e).y = 0.0F;
    change(w, e, GW_MS_AIRLW, MF_NONE, 0.0F);
    melee_anim_step(w, e);
    lw_vars(e);
}
// ftGameWatch_SpecialLw_UpdateVars: cmd var 0 = 1 opens the absorber (-> 2); 0 closes it
static void lw_update_vars(World *w, Entity *e)
{
    u32 cv = CMD_VAR(e, 0);
    if (cv == 1) {
        CMD_VAR(e, 0) = 2;
        absorber(w, e);
    } else if (cv == 0) {
        H(e)->absorb_on = 0;   // x2218_b6
    }
}
// ftGameWatch_SpecialLw_UpdateVarsAction: any set cmd var opens it
static void lw_update_vars_action(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) >= 1) {
        CMD_VAR(e, 0) = 2;
        absorber(w, e);
    }
}
// ftGameWatch_SpecialLw_UpdateVarsColl: a ground/air switch keeps it
static void lw_update_vars_coll(World *w, Entity *e)
{
    u32 cv = CMD_VAR(e, 0);
    if (cv == 2) absorber(w, e);
    else if (cv == 0) H(e)->absorb_on = 0;
}
// ref: ftGw_SpecialLw_UpdateAction: the loop again from frame 5 (index 4)
static void lw_update_action(World *w, Entity *e, bool air, f32 frame)
{
    change(w, e, air ? GW_MS_AIRLW : GW_MS_LW, MF_LW_ACT, frame - 1.0F);
    melee_anim_step(w, e);
    lw_update_vars_action(w, e);
}
static void lw_anim_common(World *w, Entity *e, bool air)
{
    if (X(e)->anim_frame == 38.0F && !MV_I(e, MV_LW_RELEASE)) lw_update_action(w, e, air, 5.0F);
    lw_update_vars(w, e);
    if (melee_anim_remaining(e)) return;
    if (air) melee_fall_enter(w, e);
    else melee_wait_enter(w, e, 0.0F);
}
static void lw_anim(World *w, Entity *e) { lw_anim_common(w, e, false); }
static void air_lw_anim(World *w, Entity *e) { lw_anim_common(w, e, true); }
// ref: ftGw_SpecialLw_IASA: a turn takes attrs x7C frames before the next; B let go ends the hold
static void lw_iasa(World *w, Entity *e)
{
    if (MV_I(e, MV_LW_TURN) > 0) {
        MV_I(e, MV_LW_TURN)--;
    } else if (sm_absf(LSX(e)) > CD(w, horizontal_stick_deadzone)) {
        f32 facing = FACING(e);
        melee_update_facing(e);
        if (facing != FACING(e)) MV_I(e, MV_LW_TURN) = (s32)GA(w, e, GA_PANIC_TURN);
    }
    if (!(IN(e)->held[0] & PAD_B)) MV_I(e, MV_LW_RELEASE) = 1;
}
static void lw_phys(World *w, Entity *e)
{
    melee_phys_ground_friction(w, e);
    H(e)->absorb_done = 0;   // ftColl_8007AF10: the absorber's centre is computed again
}
static void air_lw_phys(World *w, Entity *e)
{
    melee_fall_step(e, GA(w, e, GA_PANIC_GRAV), GA(w, e, GA_PANIC_TERM));
    melee_self_deaccel(e, GA(w, e, GA_PANIC_MUL));
    H(e)->absorb_done = 0;
}
static void lw_coll(World *w, Entity *e)
{
    if (ground_stop(w, e)) return;
    melee_ground_to_air(w, e, GW_MS_AIRLW, MF_LW_COLL);
    lw_update_vars_coll(w, e);
}
static void air_lw_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, GW_MS_LW, MF_LW_COLL);
    lw_update_vars_coll(w, e);
}
// ref: ftGw_SpecialLwCatch_Anim: after the catch, back into the loop from frame 5 unless the bucket is full
static void lwcatch_anim_common(World *w, Entity *e, bool air)
{
    if (melee_anim_remaining(e)) return;
    if (FV(e)->charge >= PANIC_FULL) {
        if (air) melee_fall_enter(w, e);
        else melee_wait_enter(w, e, 0.0F);
        return;
    }
    change(w, e, air ? GW_MS_AIRLW : GW_MS_LW, MF_LW_ACT, 4.0F);
    melee_anim_step(w, e);
    lw_update_vars_action(w, e);
}
static void lwcatch_anim(World *w, Entity *e) { lwcatch_anim_common(w, e, false); }
static void air_lwcatch_anim(World *w, Entity *e) { lwcatch_anim_common(w, e, true); }
static void lwcatch_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, GW_MS_AIRLWCATCH, MF_LW_COLL);
}
static void air_lwcatch_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, GW_MS_LWCATCH, MF_LW_COLL);
}
// ref: ftGw_SpecialLw_AbsorbThink_DecideAction (ftData_OnAbsorb): the absorbed hits fill the bucket, its damage is kept
static void on_absorb(World *w, Entity *e)
{
    GwVars *v = FV(e);
    MeleeHit *h = H(e);
    v->charge += h->absorb_hits;
    v->panic_damage += h->absorb_damage;
    change(w, e, e->situation == SM_GROUND ? GW_MS_LWCATCH : GW_MS_AIRLWCATCH, MF_NONE, 0.0F);
}
// ref: ftGw_SpecialLwShoot_Anim: the pour's hits carry the held damage (ftColl_8007ABD0 on the enabled hitboxes)
static void lwshoot_anim_common(World *w, Entity *e, bool air)
{
    for (u32 i = 0; i < 4; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) melee_hitbox_set_damage(w, e, i, CMD_VAR(e, 1));
    if (melee_anim_remaining(e)) return;
    if (air) melee_fall_enter(w, e);
    else melee_wait_enter(w, e, 0.0F);
}
static void lwshoot_anim(World *w, Entity *e) { lwshoot_anim_common(w, e, false); }
static void air_lwshoot_anim(World *w, Entity *e) { lwshoot_anim_common(w, e, true); }
static void lwshoot_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, GW_MS_AIRLWSHOOT, MF_LW_COLL);
    H(e)->cb_accessory4 = MCB_GW_PANIC;
}
static void air_lwshoot_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, GW_MS_LWSHOOT, MF_LW_COLL);
    H(e)->cb_accessory4 = MCB_GW_PANIC;
}

// --- the row -----------------------------------------------------------------------------------------------------

// ref: ftGw_Init_OnDamage: every one of his items goes (death2_cb / take_dmg_cb)
static void remove_all(World *w, Entity *e)
{
    judge_remove(w, e);
    panic_remove(w, e);
    rescue_remove(w, e);
}
static void gw_on_ko(World *w, Entity *e) { remove_all(w, e); }

// ftData_OnDeath / ftData_OnLoad: the vars a (re)spawn starts with
static void gw_defaults(World *w, Entity *e)
{
    (void)w;
    GwVars *v = FV(e);
    v->judge1 = 1;
    v->judge2 = 0;
    v->judge_jump = 0;
    v->panic_damage = 0;
    v->chef1 = 1;
    v->chef2 = 3;
    v->judgement = v->panic = v->rescue = 0;
}
// ftGameWatchAttributes.x0: Fighter.x34_scale.z, the model's depth (Fighter_UpdateModelScale puts it on the model's x)
f32 melee_gw_depth(const World *w, const Entity *e) { return GA(w, e, GA_WIDTH); }
static void gw_on_spawn(World *w, Entity *e)
{
    gw_defaults(w, e);
    FV(e)->charge = 0;   // ftGw_Init_OnLoad: ftGw_Panic_Empty
    // ftGw_Init_OnLoad: x34_scale.z = ftGameWatchAttributes.x0, the model's depth axis (the sim's hit and hurt boxes are flat)
    e->pose.bone[0].s.x = GA(w, e, GA_WIDTH);
}
static void gw_on_death(World *w, Entity *e)
{
    gw_defaults(w, e);   // (the bucket stays: ftGw_Init_OnDeath leaves x2238)
}

static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    switch (id) {
    case MCB_GW_DAMAGE: remove_all(w, e); break;
    case MCB_GW_CHEF: chef_create(w, e); break;
    case MCB_GW_KB_PAN: kb_pan(w, e); break;
    case MCB_GW_JUDGE: judge_setup(w, e); break;
    case MCB_GW_JUDGE_PRE: { Entity *it = judgement_of(w, e); if (it) melee_item(it)->flags |= MIT_HITLAG; break; }
    case MCB_GW_JUDGE_POST: { Entity *it = judgement_of(w, e); if (it) melee_item(it)->flags &= ~(u32)MIT_HITLAG; break; }
    case MCB_GW_RESCUE: rescue_setup(w, e); break;
    case MCB_GW_RESCUE_PRE: { Entity *it = rescue_of(w, e); if (it) melee_item(it)->flags |= MIT_HITLAG; break; }
    case MCB_GW_RESCUE_POST: { Entity *it = rescue_of(w, e); if (it) melee_item(it)->flags &= ~(u32)MIT_HITLAG; break; }
    case MCB_GW_PANIC: panic_setup(w, e); break;
    case MCB_GW_PANIC_PRE: { Entity *it = panic_of(w, e); if (it) melee_item(it)->flags |= MIT_HITLAG; break; }
    case MCB_GW_PANIC_POST: { Entity *it = panic_of(w, e); if (it) melee_item(it)->flags &= ~(u32)MIT_HITLAG; break; }
    default: break;
    }
}

#define ST(id, name, sm, move, a, i, p, c) [(id)-MS_COUNT] = { { name, id, -1, a, i, p, c }, sm, move }
#define JUDGE_STATES(n, nm)                                                                                                \
    ST(GW_MS_S1 + (n), "SpecialS" nm, GW_SM(GW_MS_S1 + (n)), MOVE_S, s_anim, NULL, s_phys, s_coll),                        \
    ST(GW_MS_AIRS1 + (n), "SpecialAirS" nm, GW_SM(GW_MS_AIRS1 + (n)), MOVE_S, air_s_anim, NULL, air_s_phys, air_s_coll)
static const MeleeStateDef kGwStates[GW_MS_END_ - MS_COUNT] = {
    ST(GW_MS_N, "SpecialN", GW_SM(GW_MS_N), MOVE_N, n_anim, n_iasa, melee_phys_ground_friction, n_coll),
    ST(GW_MS_AIRN, "SpecialAirN", GW_SM(GW_MS_AIRN), MOVE_N, air_n_anim, air_n_iasa, melee_phys_air_hitstun, air_n_coll),
    JUDGE_STATES(0, "1"), JUDGE_STATES(1, "2"), JUDGE_STATES(2, "3"), JUDGE_STATES(3, "4"), JUDGE_STATES(4, "5"),
    JUDGE_STATES(5, "6"), JUDGE_STATES(6, "7"), JUDGE_STATES(7, "8"), JUDGE_STATES(8, "9"),
    ST(GW_MS_HI, "SpecialHi", GW_SM(GW_MS_HI), MOVE_HI, hi_anim, hi_iasa, hi_phys, hi_coll),
    ST(GW_MS_AIRHI, "SpecialAirHi", GW_SM(GW_MS_AIRHI), MOVE_HI, hi_anim, hi_iasa, hi_phys, hi_coll),
    ST(GW_MS_LW, "SpecialLw", GW_SM(GW_MS_LW), MOVE_LW, lw_anim, lw_iasa, lw_phys, lw_coll),
    ST(GW_MS_LWCATCH, "SpecialLwCatch", GW_SM(GW_MS_LWCATCH), MOVE_LW, lwcatch_anim, NULL, melee_phys_ground_friction, lwcatch_coll),
    ST(GW_MS_LWSHOOT, "SpecialLwShoot", GW_SM(GW_MS_LWSHOOT), MOVE_LW, lwshoot_anim, NULL, melee_phys_ground_friction, lwshoot_coll),
    ST(GW_MS_AIRLW, "SpecialAirLw", GW_SM(GW_MS_AIRLW), MOVE_LW, air_lw_anim, lw_iasa, air_lw_phys, air_lw_coll),
    ST(GW_MS_AIRLWCATCH, "SpecialAirLwCatch", GW_SM(GW_MS_AIRLWCATCH), MOVE_LW, air_lwcatch_anim, NULL, melee_phys_air_hitstun,
       air_lwcatch_coll),
    ST(GW_MS_AIRLWSHOOT, "SpecialAirLwShoot", GW_SM(GW_MS_AIRLWSHOOT), MOVE_LW, air_lwshoot_anim, NULL, melee_phys_air_hitstun,
       air_lwshoot_coll),
};
#undef ST

// =====================================================================================================
// Presentation: the articles of his normal attacks and the Oil Panic bucket
// =====================================================================================================

// The game moves him from the common attack states to his own (ftGw_MS_Attack11 .. LandingAirHi, ftGameWatch/forward.h); the
// sim runs his normal attacks as the common states (MS_ATTACK11 ..), which is what is matched here.
// The joint each hangs from: his attack code passes the Fighter_Part names straight to fp->parts[], which is indexed by
// joint, not by part (no ftParts_GetBoneIndex: ftgamewatchattack11.c, ftgamewatchattackair.c ...; ftLib_GetPartJObj in
// it_80274F48 does the same), so the article goes on joint 1, 17, 21 or 32 of his skeleton, whatever part those are
// (his parts table maps LHandNb to joint 18 and LHandN to 12; LShoulderN has no joint). Joint indices, not parts.
enum { PART_TRANSN = 1, PART_LSHOULDERN = 17, PART_LHANDN = 21, PART_LHANDNB = 32 };

// Each article is made by the attack's accessory4_cb on its first frame (Item_AttachGameWatchArticle on the part named
// here), plays its item state's animation from there and goes when he leaves the attack's states (the items' *CheckRemove).
// The item's frame is his: both start with the attack and stop in hitlag (the pre/post hitlag callbacks pause the item).
//   - greenhouse (ftgamewatchattack11.c, itgamewatchgreenhouse.c): Attack11 .. Attack100End, state = the jab's (802C6430 ..);
//   - manhole (ftgamewatchattacklw3.c): AttackLw3; torch (ftgamewatchattacks4.c, itgamewatchfire.c): AttackS4, its frame
//     held while the smash charges (ftLib_IsChargingSmash: his frame holds too);
//   - parachute (ftgamewatchattackair.c): AttackAirN, then state 1 from LandingAirN's first frame (it_802C6E50) to its frame 30;
//   - turtle, sparky: AttackAirB / AttackAirHi and their landings; ftGw_AttackAirN_ItemTurtleOnLand / SparkyOnLand switch
//     the item only in LandingAirN, so in their own landings it keeps playing state 0, from the aerial's frame at the landing
//     (MeleeExt.air_land_frame) one frame a tick.
// The frame of an item state's script at which it sets command variable 0 (commands 11..13, it_802796FC), walking its waits
// in order; -1 if it never does. The manhole's anim callback unhides the item the frame it sees the variable
// (itGamewatchmanhole_UnkMotion0_Anim -> it_8026BB20); its joints are hidden until then.
static f32 cmd_var0_frame(const World *w, ScriptId id)
{
    const Script *s = id ? world_script(w, id) : NULL;
    f32 f = 0.0F;
    for (u32 pc = 0; s && pc < s->nwords;) {
        u32 hdr = s->words[pc], op = SM_SCRIPT_OP(hdr), n = SM_SCRIPT_NARGS(hdr);
        const u32 *a = &s->words[pc + 1];
        if (pc + 1 + n > s->nwords || op == SOP_END) break;
        f32 v;
        if (n >= 1) memcpy(&v, a, sizeof v);
        if (op == SOP_WAIT_REL && n >= 1) f += v;
        else if (op == SOP_WAIT_ABS && n >= 1) f = v;
        else if (op == SOP_GAME && n >= 3 && a[0] == MELEE_SOP_IT_CMD_VAR && a[1] == 0 && a[2] != 0) return f;
        pc += 1 + n;
    }
    return -1.0F;
}

bool melee_gw_article_view(const World *w, const Entity *e, s32 *article, s32 *state, f32 *frame, s32 *part, s32 *nstates)
{
    // Kirby's Chef pan (ref: ftkirbyspecialgamewatch.c:fn_8010CFB0, itkirbygamewatchchefpan.c): an item in his left thumb from the
    // script's accessory event until the move ends (its Anim returns true once his motion leaves GwSpecialN / GwSpecialAirN)
    if (e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_MELEE && melee_char(w, e)->base.kind == MELEE_FT_KIRBY &&
        (e->sm.id == 510 || e->sm.id == 511)) {
        const MeleeChar *c = melee_char(w, e);
        if (melee_cext(e)->h.cb_accessory4 == MCB_GW_KB_PAN) return false;   // (not yet out)
        for (u32 i = 0; i < c->narticles; i++) {
            if (c->articles[i].kind != IT_KIRBY_GAMEWATCHCHEFPAN) continue;
            *article = (s32)i, *state = 0, *frame = 0.0F, *part = melee_part_joint(w, e, PART_LTHUMBNB), *nstates = 1;   // (his skeleton's own joint)
            return true;
        }
        return false;
    }
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_MELEE || melee_char(w, e)->base.kind != MELEE_FT_GAMEWATCH) return false;
    s32 ms = e->sm.id;
    f32 f = melee_cext(e)->anim_frame;
    *frame = f;
    *state = 0;
    switch (ms) {
    case MS_ATTACK11: *article = 0, *part = PART_LHANDNB, *nstates = 4; return true;
    case MS_ATTACK100START: case MS_ATTACK100LOOP: case MS_ATTACK100END:
        *article = 0, *state = 1 + ms - MS_ATTACK100START, *part = PART_LHANDNB, *nstates = 4;
        return true;
    case MS_ATTACKLW3: {   // hidden until its script's variable 0 (then every joint shown: MeleeItemModel.unhide_all)
        *article = 1, *part = PART_LHANDNB, *nstates = 1;
        const MeleeChar *c = melee_char(w, e);
        f32 at = c->narticles > 1 ? cmd_var0_frame(w, c->articles[1].script[0]) : -1.0F;
        return at >= 0.0F && f >= at;
    }
    case MS_ATTACKS4HI: case MS_ATTACKS4HIS: case MS_ATTACKS4S: case MS_ATTACKS4LWS: case MS_ATTACKS4LW:
        *article = 2, *part = PART_LHANDNB, *nstates = 1;
        return true;
    case MS_ATTACKAIRN: *article = 3, *part = PART_TRANSN, *nstates = 2; return true;
    case MS_LANDINGAIRN:   // itGamewatchparachute_UnkMotion1_Anim: gone at its frame 30
        *article = 3, *state = 1, *part = PART_TRANSN, *nstates = 2;
        return f < 30.0F;
    case MS_ATTACKAIRB: *article = 4, *part = PART_LSHOULDERN, *nstates = 2; return true;
    case MS_LANDINGAIRB:   // the turtle plays on in its state 0 from the aerial's frame (TurtleOnLand switches it only in
                           // LandingAirN), its frame one a tick
        *article = 4, *part = PART_LSHOULDERN, *nstates = 2, *frame = (f32)melee_cext(e)->air_land_frame + (f32)e->sm.frame;
        return true;
    case MS_ATTACKAIRHI: *article = 5, *part = PART_LHANDN, *nstates = 2; return true;
    case MS_LANDINGAIRHI:   // the sparky likewise (SparkyOnLand)
        *article = 5, *part = PART_LHANDN, *nstates = 2, *frame = (f32)melee_cext(e)->air_land_frame + (f32)e->sm.frame;
        return true;
    default: return false;
    }
}

// ref: ftGw_SpecialLw_UpdateBucketModel (every Oil Panic state's entry, the catch, the release): model 5 shows its bucket
// (variant 2) and models 6 .. 8 one oil level each for the bucket's charge; leaving the move resets the models (a motion
// change without Ft_MF_SkipModel).
bool melee_gw_bucket(const Entity *e, s8 *model)
{
    if (e->sm.id < GW_MS_LW || e->sm.id > GW_MS_AIRLWSHOOT) return false;
    s32 c = ((const GwVars *)e->sm.inst)->charge;
    model[5] = 2;
    model[6] = c >= 1 ? 0 : -1;
    model[7] = c >= 2 ? 0 : -1;
    model[8] = c >= 3 ? 0 : -1;
    return true;
}

// ftData.x48_items order: Greenhouse, Manhole, Fire, Parachute, Turtle, Breath (his normal attacks'), Judge, Panic, Chef, Rescue
static const MeleeItemDef *const kGwItems[10] = { NULL, NULL, NULL, NULL, NULL, NULL, &kJudge, &kPanic, &kSausage, &kRescue };

// --- Kirby's Game & Watch copy (ref: ftKirby/ftkirbyspecialgamewatch.c) -----------------------------------------------------
// ftKb_MS_GwSpecialN 510 / GwSpecialAirN 511 (ftKb_SM_* 445, 446; FtMoveId_KbSpecialNGw 44)
const MeleeStateDef kMeleeKbGwStates[2] = {
    { { "GwSpecialN", 510, -1, n_anim, n_iasa, melee_phys_ground_friction, n_coll }, 445, 44 },
    { { "GwSpecialAirN", 511, -1, air_n_anim, air_n_iasa, melee_phys_air_hitstun, air_n_coll }, 446, 44 },
};
const MeleeItemDef kMeleeKbGwChef = {
    .kind = IT_KIRBY_GAMEWATCHCHEF, .name = "kirby_gamewatchchef", .states = kSausageStates, .nstates = 2, .load_states = 2,
    .dmg_dealt = sausage_dmg_dealt, .clanked = sausage_stopped, .hit_shield = sausage_stopped, .absorbed = sausage_absorbed,
    .shield_bounced = sausage_shield_bounced, .reflected = sausage_reflected, .anim_frames = 1, .draw_anim = true,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};
const MeleeItemDef kMeleeKbGwPan = { .kind = IT_KIRBY_GAMEWATCHCHEFPAN, .name = "kirby_gamewatchchefpan", .cosmetic = true };
// ref: ftKb_SpecialNGw_8010D188 / 8010D204
void melee_kb_gw_enter(World *w, Entity *e) { n_enter(w, e); }
void melee_kb_gw_enter_air(World *w, Entity *e) { air_n_enter(w, e); }
// ref: ftKb_SpecialN_800F190C: the last two arcs start as 1 and 3 (u.kb.xD4, xD8), as Game & Watch's
void melee_kb_gw_gain(World *w, Entity *e)
{
    (void)w;
    melee_kb_copy_vars(e)->gw.chef1 = 1;
    melee_kb_copy_vars(e)->gw.chef2 = 3;
}
void melee_kb_gw_callback(World *w, Entity *e, u32 id, Entity *other)
{
    if (id == MCB_GW_CHEF || id == MCB_GW_KB_PAN) callback(w, e, id, other);
}

const MeleeSpecials kMeleeSpecialsGamewatch = {
    .special_n = n_enter,
    .special_air_n = air_n_enter,
    .special_s = s_enter,
    .special_air_s = air_s_enter,
    .special_hi = hi_enter,
    .special_air_hi = air_hi_enter,
    .special_lw = lw_enter,
    .special_air_lw = air_lw_enter,
    .states = kGwStates,
    .nstates = SM_ARRAY_COUNT(kGwStates),
    .callback = callback,
    .on_spawn = gw_on_spawn,
    .on_death = gw_on_death,
    .on_ko = gw_on_ko,
    .on_absorb = on_absorb,
    .items = kGwItems,
    .nitems = SM_ARRAY_COUNT(kGwItems),
};
