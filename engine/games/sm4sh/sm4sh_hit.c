// sm4sh_hit.c — Smash 4's hit phases on the core hit layer (sm_hit.h): the ACMD hit ops, hurtboxes,
// hitboxes, grab boxes and the shield in world space, detection, and the trace export. The rules that
// resolve a contact are in sm4sh_damage.c.
//
// Collision objects as the probe reads them (probes/cemu ADDRESSES.md "Hits"): a hurtbox is a capsule
// between two offsets in its joint's space (fighter_param_vl group 4); a hitbox is a sphere on a joint,
// swept from its last centre, or for an extended hitbox a capsule between two offsets (unswept).
#include <stdio.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_pikmin.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

enum { CP_SHIELD_HP = 194 };

// --- ACMD parameters ------------------------------------------------------------------------------------
// SOP_GAME args: [0] opcode, [1] branch target, [2..] the command's words (ints raw, floats as bits).
static u32 pw(const u32 *a, u32 n, u32 k) { return 2 + k < n ? a[2 + k] : 0; }
static s32 pi(const u32 *a, u32 n, u32 k) { return (s32)pw(a, n, k); }
static f32 pf(const u32 *a, u32 n, u32 k)
{
    u32 v = pw(a, n, k);
    f32 f;
    memcpy(&f, &v, sizeof f);
    return f;
}

// The stub Pikmin (claims sm4sh.pikmin.stub, sm4sh.pikmin.path): its grab box is the article's, which the recordings
// (S4-11, tests/sm4sh/pikmin_reach_*.txt) follow. The standing grab's article is thrown at the Catch's first tick from its
// follower's place behind the fighter (S4_PIKMIN_FOLLOW), moves 5.83 a tick for two ticks, waits four, then its CatchDash
// motion (the article's clock 0 at tick 7) slides it out slowing by 0.15 a tick from 1.95. The box is a sphere of the
// script's size 3 a fixed reach ahead of it (the box's own bone offset plus the hurtbox's size: fitted).
#define S4_ART_GRAB_Z 0.0F
#define S4_ART_GRAB_Y 1.0F
#define S4_ART_GRAB_SCALE 2.0F

// The Pikmin's x relative to its start, by the article script's clock (0 at the throw's tick 7).
static f32 sm4sh_pikmin_x(f32 clock)
{
    f32 d = 2.0F * 5.83277F;
    s32 n = (s32)clock;
    f32 v = 1.95F;
    for (s32 i = 1; i <= n; i++, v -= 0.15F) d += v;
    return d;
}

enum {
    OP_HITBOX = 0xB738EABDu, OP_SPECIAL_HITBOX = 0x14FCC7E4u, OP_SPECIAL_HITBOX2 = 0xC93DA32Au,
    OP_EXTENDED_HITBOX = 0x2988D50Fu, OP_EXTENDED_SPECIAL_HITBOX = 0x7075DC5Au, OP_COLLATERAL_HITBOX = 0xCC7CC705u, OP_EXTENDED_COLLATERAL_HITBOX = 0xED67D5DAu, OP_REMOVE_ALL_HITBOXES = 0x9245E1A8u,
    OP_REMOVE_HITBOX = 0xFF379EB6u, OP_CHANGE_HITBOX_SIZE = 0x684264C9u, OP_MOVE_HITBOX = 0x1AFDA8E6u,
    OP_GRAB_COLLISION = 0x548F2D4Cu, OP_GRAB_COLLISION2 = 0x1EAF840Cu, OP_EXTENDED_GRAB = 0x7B48FE1Cu, OP_EXTENDED_GRAB2 = 0xEF787D43u, OP_GRAB_COLLISION3 = 0x323FB9D4u,
    OP_REMOVE_GRAB = 0x2F08F54Fu, OP_REMOVE_ALL_GRABS = 0xF3A464ACu, OP_ATTACK_LEVEL = 0xAEAE97FFu,
    OP_SET_WEIGHT_ALL = 0x853CD75Eu, OP_SET_WEIGHT = 0x83197B9Au,
};

// A hitbox command's argument as the sim reads it (lab mode's committed or packed value over the script's: sm4sh_tune.c); `slot` is
// the argument's place in the tunable list (SM4SH_MOVE_SLOTS: damage, angle, kb growth / weight / base, size, x y z, trip, hitlag, sdi,
// shield damage, x2 y2 z2). Integer arguments go through the float and back whole.
static f32 hf(const World *w, const Entity *e, u32 marker, u32 slot, f32 v) { return sm4sh_move_arg(w, e, marker, slot, v); }
static s32 hi(const World *w, const Entity *e, u32 marker, u32 slot, s32 v)
{
    return (s32)sm4sh_move_arg(w, e, marker, slot, (f32)v);
}

// Hitbox(ID, Part, Bone, Damage, Angle, KBG, WBKB, BKB, Size, X, Y, Z, Effect, Trip, Hitlag, SDI,
// Clang, Rebound, ShieldDamage, SFXLevel, SFX, Ground/Air, Direct/Indirect, Type); the special forms
// carry more flags after them; the extended ones end with X2, Y2, Z2 (claim sm4sh.hit.acmd-hitbox).
static void op_hitbox(World *w, Entity *e, u32 opcode, const u32 *a, u32 n)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shChar *c = sm4sh_char(w, e);
    u32 id = pw(a, n, 0), part = pw(a, n, 1);
    if (id >= SM_HITBOXES) return;
    Hits *h = &e->hit;
    hitbox_activate(h, id, (u8)part);
    Hitbox *hb = &h->hb[id];
    s32 joint = pi(a, n, 2);
    x->hb_joint[id] = (s16)joint;
    x->hb_tick[id] = w->tick;
    {   // (Duck Hunt's smash box waits: 0x80 marks it unplaced, the low bits count the ticks)
        u8 dl = opcode == OP_REMOVE_HITBOX ? 0 : sm4sh_duck_box_life(w, e, x->motion);
        x->hb_delay[id] = dl ? (u8)(0x80 | dl) : 0;   // (the box's life in ticks)
    }
    hb->bone = joint == 0 ? S4_BONE_TOP : sm4sh_joint_bone(c, joint);
    if (x->in_art_thread && opcode != OP_REMOVE_HITBOX) hb->bone = S4_BONE_ART;
    hb->game = 0;   // (the attack level: ATTACK_SET_ATTACK_LEVEL below)   // (a bone of Olimar's Pikmin: sm4sh_pikmin.c places it)
    const u32 mk = n > 1 ? a[1] : SM4SH_NO_TARGET;   // (the command's source position: lab mode's name for its arguments)
    hb->damage = hf(w, e, mk, 0, pf(a, n, 3));
    {
        f32 cd = sm4sh_counter_damage(w, e);   // (a counter's hit-back: its own damage)
        if (cd > 0.0F) hb->damage = cd;
        if (sm4sh_msc_s4m_roll_full(w, e)) hb->damage *= 2.0F;   // (Rollout's full-charge roll: sm4sh_msc_sys_s4m.c)
    }
    hb->angle = (s16)hi(w, e, mk, 1, pi(a, n, 4));
    hb->kbg = (f32)hi(w, e, mk, 2, pi(a, n, 5));
    hb->wkb = (f32)hi(w, e, mk, 3, pi(a, n, 6));
    hb->bkb = (f32)hi(w, e, mk, 4, pi(a, n, 7));
    hb->radius = hf(w, e, mk, 5, pf(a, n, 8));
    hb->offset = v3(hf(w, e, mk, 6, pf(a, n, 9)), hf(w, e, mk, 7, pf(a, n, 10)), hf(w, e, mk, 8, pf(a, n, 11)));
    hb->element = (u8)pi(a, n, 12);
    hb->trip = hf(w, e, mk, 9, pf(a, n, 13));
    hb->hitlag_mul = hf(w, e, mk, 10, pf(a, n, 14));
    hb->sdi_mul = hf(w, e, mk, 11, pf(a, n, 15));
    s32 clang = pi(a, n, 16);
    hb->shield_damage = (f32)hi(w, e, mk, 12, pi(a, n, 18));
    sm4sh_sound_hitbox(hb, pi(a, n, 19), pi(a, n, 20));   // its hit sound (sm4sh_sound.h)
    s32 sit = pi(a, n, 21);
    hb->flags = 0;
    if (sit & 1) hb->flags |= SM_HBF_GROUND;
    if (sit & 2) hb->flags |= SM_HBF_AIR;
    if (clang) hb->flags |= SM_HBF_CLANK | SM_HBF_REBOUND;
    u32 np = n > 2 ? n - 2 : 0;
    hb->shape = SM_SHAPE_SPHERE;
    hb->offset2 = hb->offset;
    if ((opcode == OP_EXTENDED_HITBOX || opcode == OP_EXTENDED_COLLATERAL_HITBOX) && np >= 27) {
        hb->shape = SM_SHAPE_CAPSULE;
        hb->offset2 = v3(hf(w, e, mk, 13, pf(a, n, 24)), hf(w, e, mk, 14, pf(a, n, 25)), hf(w, e, mk, 15, pf(a, n, 26)));
    } else if (opcode == OP_EXTENDED_SPECIAL_HITBOX && np >= 43) {
        hb->shape = SM_SHAPE_CAPSULE;
        hb->offset2 = v3(hf(w, e, mk, 13, pf(a, n, 40)), hf(w, e, mk, 14, pf(a, n, 41)), hf(w, e, mk, 15, pf(a, n, 42)));
    }
    // a collateral box (Hitbox's arguments; Bowser's Flying Slam fall, the back throws of Mario and Wario): not on the fighter its owner
    // holds (koopa sp_s 456 .. 464: the box out, Fox's percent 0 until the landing's throw; claim sm4sh.hit.collateral)
    if (opcode == OP_COLLATERAL_HITBOX || opcode == OP_EXTENDED_COLLATERAL_HITBOX) hb->flags |= S4_HBF_COLLATERAL;
    if ((opcode == OP_SPECIAL_HITBOX || opcode == OP_SPECIAL_HITBOX2 || opcode == OP_EXTENDED_SPECIAL_HITBOX) && np >= 40) {
        if (pi(a, n, 29)) hb->flags |= SM_HBF_REFLECTABLE;
        if (pi(a, n, 30)) hb->flags |= SM_HBF_ABSORBABLE;
        hb->rehit = (u8)pi(a, n, 31);
        if (pi(a, n, 37)) hb->flags |= SM_HBF_NO_HITLAG;
        if (pi(a, n, 39)) hb->flags |= SM_HBF_FLINCHLESS;
        // argument 35: 1 on Fox's forward smash, 0 on his rapid jab's start and loop boxes, which drain Pit's orbitars without stopping
        // him, pushing him or a shield event (sp_pit_lw_hit 414, 420, 428; plain Hitboxes, his jabs, stop him). Tier 4: claim sm4sh.pit.orbitar-rapid-jab
        if (!pi(a, n, 35)) hb->flags |= S4_HBF_NO_ORBITAR_STOP;
    }
    // its FacingRestrict (the launch's side; Ultimate's ATTACK_LR_CHECK_*): a Special_Hitbox's argument 34, 0 for a plain Hitbox (claim
    // sm4sh.hit.lr-check), kept in Hitbox.game bits 8..11 as the value + 1 (bits 0..2 the attack level)
    {
        u32 face = (opcode == OP_SPECIAL_HITBOX || opcode == OP_SPECIAL_HITBOX2 || opcode == OP_EXTENDED_SPECIAL_HITBOX) && np >= 40 ? (u32)pi(a, n, 34) : 0u;
        hb->game |= ((face & 7u) + 1u) << S4_HB_LR_SHIFT;
    }
    sm4sh_hb_check_inherit(h, id);
    hb->move = sm4sh_stale_move(w, e);   // (the attack's staleness identity, and this use of it)
    hb->instance = x->attack_instance;
}

// The attack's staleness identity: its motion; a special's statuses are one move whatever their motion (Dancing Blade's slashes stale each other:
// the second hit of sp_*_s_chain_* has the staling 0.92; Corrin's kick off her stuck lance, 0.92 after the lance's hit of another motion,
// sp_kamui_s_pin_kick 429; claim sm4sh.stale.special-move)
s32 sm4sh_stale_move(const World *w, const Entity *e)
{
    (void)w;
    const Sm4shExt *x = sm4sh_cext(e);
    return x->mw.special < 4 ? 0x10000 + (s32)x->mw.special : x->motion;
}

// Grab_Collision(ID, Bone, Size, X, Y, Z, Action, Ground/Air); Extended_Grab_Collision adds X2, Y2, Z2 (Extended_Grab_Collision2 the same
// plus one unread value: Mega Man's grabs, claim sm4sh.rockman.grab-ext2).
static void op_grab(World *w, Entity *e, u32 opcode, const u32 *a, u32 n)
{
    Sm4shExt *x = sm4sh_ext(e);
    u32 id = pw(a, n, 0);
    if (id >= S4_GRABBOXES) return;
    Sm4shGrabBox *g = &x->grab[id];
    memset(g, 0, sizeof *g);
    g->active = 1;
    s32 joint = pi(a, n, 1);
    g->bone = joint == 0 ? S4_BONE_TOP : sm4sh_joint_bone(sm4sh_char(w, e), joint);
    // Grab_Collision3 (Part, Bone, Size, X, Y, Z, ...: the layout of Grab_Collision) on a bone of an article (>= 2000: Olimar's
    // Pikmin is not simulated; claim sm4sh.pikmin.stub): a box that flies out from the fighter, placed in sm4sh_hit_place
    if (opcode == OP_GRAB_COLLISION3 && joint >= 2000) {
        g->bone = S4_BONE_TOP;
        g->art = 1;
    }
    g->size = pf(a, n, 2) * (g->art ? S4_ART_GRAB_SCALE : 1.0F);
    g->offset = v3(pf(a, n, 3), pf(a, n, 4), pf(a, n, 5));
    g->situation = (u8)pi(a, n, 7);
    g->action = (u16)pi(a, n, 6);
    g->capsule = opcode == OP_EXTENDED_GRAB || opcode == OP_EXTENDED_GRAB2;
    g->offset2 = g->capsule ? v3(pf(a, n, 8), pf(a, n, 9), pf(a, n, 10)) : g->offset;
    g->fresh = 1;
}

void sm4sh_hit_clear_attacks(Entity *e)
{
    hitbox_clear_all(&e->hit);
}

void sm4sh_hit_clear_grabs(Entity *e)
{
    memset(sm4sh_ext(e)->grab, 0, sizeof sm4sh_ext(e)->grab);
}

// ref: ACMD Body_Collision (0xF0D25BDA), Set_Bone_Intangibility (0xF13BFE8D), Undo_Bone_Collision (0xCEDC237E); claim
// sm4sh.acmd.body-collision. The state is the hit module's whole-body status (0 normal, 1 invincible, 2 intangible): Cloud's Limit
// Blade Beam's Body_Collision(2) on its script frame 0 shows as status 2 until Body_Collision(0). A part's status is its
// hurtboxes' (the joint is the game's joint number, Sm4shHurtDef.joint); the status change returns them to normal.
static u8 body_state(u32 s) { return (u8)(SM_HURT_NORMAL + (s < 2 ? s : 2)); }

void sm4sh_hurt_reset(Entity *e)
{
    for (u32 i = 0; i < e->hit.body.nhurt && i < SM_HURTBOXES; i++)
        if (e->hit.hurt[i].state != SM_HURT_NONE) e->hit.hurt[i].state = SM_HURT_NORMAL;
}

void sm4sh_body_script(World *w, Entity *e, u32 opcode, const u32 *a, u32 n)
{
    switch (opcode) {
    case 0xF0D25BDAu:   // Body_Collision(state)
        e->hit.body.state = body_state(pw(a, n, 0));
        break;
    case 0xF13BFE8Du: {   // Set_Bone_Intangibility(joint, state)
        const Sm4shChar *c = sm4sh_char(w, e);
        s32 joint = (s32)pw(a, n, 0);
        u8 st = body_state(pw(a, n, 1));
        for (u32 i = 0; i < c->nhurt && i < SM_HURTBOXES; i++)
            if (c->hurt[i].joint == joint) e->hit.hurt[i].state = st;
        break;
    }
    case 0xCEDC237Eu:   // Undo_Bone_Collision(state): every part back (the one use, Lucas's up smash, passes 0)
        sm4sh_hurt_reset(e);
        break;
    default:
        break;
    }
}

// ATTACK_SET_CHECK_FRONT / _BACK / _FRONT_LR(part): a part's boxes hit only the victim's front or back (Shulk's Back Slash: part 0 the front's 10 %,
// part 1 the back's 16 %; Mewtwo's Disable, the bindball's part 0, only a fighter facing it). Hashes of gen/sm4sh_acmd.h; claim sm4sh.hit.check-front.
s32 sm4sh_hb_check_op(u32 opcode)
{
    return opcode == 0x7F55AAA2u ? S4_HB_CHECK_FRONT : opcode == 0x7D1058C3u ? S4_HB_CHECK_BACK : opcode == 0xD41DF827u ? S4_HB_CHECK_FRONT_LR : -1;
}

void sm4sh_hb_check_set(Hits *h, u32 part, s32 check)
{
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (h->hb[i].state != SM_HB_OFF && h->hb[i].group == part)
            h->hb[i].game = (h->hb[i].game & ~S4_HB_CHECK_MASK) | ((u32)check << S4_HB_CHECK_SHIFT);
}

void sm4sh_hb_check_inherit(Hits *h, u32 id)
{
    Hitbox *hb = &h->hb[id];
    hb->game &= ~S4_HB_CHECK_MASK;
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (i != id && h->hb[i].state != SM_HB_OFF && h->hb[i].group == hb->group && (h->hb[i].game & S4_HB_CHECK_MASK)) {
            hb->game |= h->hb[i].game & S4_HB_CHECK_MASK;
            return;
        }
}

// The side check of a box (S4_HB_CHECK_*) against the victim: its front is the side it faces.
static bool hb_check_side(const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    u32 c = (hb->game & S4_HB_CHECK_MASK) >> S4_HB_CHECK_SHIFT;
    if (!c) return true;
    if (c == S4_HB_CHECK_FRONT_LR) return vic->posture.facing != atk->posture.facing;
    bool front = (atk->posture.pos.x - vic->posture.pos.x) * (f32)vic->posture.facing >= 0.0F;
    return c == S4_HB_CHECK_FRONT ? front : !front;
}

bool sm4sh_hit_script(World *w, Entity *e, u32 opcode, const u32 *a, u32 n)
{
    s32 chk = sm4sh_hb_check_op(opcode);
    if (chk > 0) {
        sm4sh_hb_check_set(&e->hit, pw(a, n, 0), chk);
        return true;
    }
    switch (opcode) {
    case OP_HITBOX: case OP_SPECIAL_HITBOX: case OP_SPECIAL_HITBOX2: case OP_EXTENDED_HITBOX: case OP_EXTENDED_SPECIAL_HITBOX:
    case OP_COLLATERAL_HITBOX: case OP_EXTENDED_COLLATERAL_HITBOX:
        op_hitbox(w, e, opcode, a, n);
        return true;
    case OP_REMOVE_ALL_HITBOXES:
        sm4sh_hit_clear_attacks(e);
        return true;
    case OP_SET_WEIGHT_ALL: case OP_SET_WEIGHT: {   // the boxes made so far (all, or the one) weight-set or not (S4_HB_WSET)
        const bool all = opcode == OP_SET_WEIGHT_ALL;
        const bool on = pw(a, n, all ? 0 : 1) != 0;
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            if ((!all && i != pw(a, n, 0)) || e->hit.hb[i].state == SM_HB_OFF) continue;
            e->hit.hb[i].game = on ? e->hit.hb[i].game | S4_HB_WSET : e->hit.hb[i].game & ~S4_HB_WSET;
        }
        return true;
    }
    case OP_ATTACK_LEVEL: {   // ATTACK_SET_ATTACK_LEVEL(id, level): the box's attack level (Ryu's Focus Attack: 0, 1, 2 by the charge), kept in Hitbox.game
        // as level + 1; a level of 1 or more crumples a standing fighter (sm4sh_damage.c, claim sm4sh.damage.crumple)
        u32 id = pw(a, n, 0);
        if (id < SM_HITBOXES && e->hit.hb[id].state != SM_HB_OFF) e->hit.hb[id].game = (e->hit.hb[id].game & ~7u) | ((pw(a, n, 1) & 3u) + 1u);
        return true;
    }
    case OP_CHANGE_HITBOX_SIZE: {   // Change_Hitbox_Size(id, size): Ryu's Tatsumaki and Shoryuken shrink a box to 0.1 after its hit window (sp_ryu_s_tap 329)
        u32 id = pw(a, n, 0);
        if (id < SM_HITBOXES && e->hit.hb[id].state != SM_HB_OFF) e->hit.hb[id].radius = pf(a, n, 1);
        return true;
    }
    case OP_MOVE_HITBOX: {   // Move_Hitbox(id, bone, x, y, z): the box to a new place (Little Mac's forward smash windbox, frames 7 .. 11: hits_armor_littlemac_s4_7, x +9.5 at 375)
        u32 id = pw(a, n, 0);
        if (id >= SM_HITBOXES || e->hit.hb[id].state == SM_HB_OFF || sm4sh_ext(e)->in_art_thread) return true;
        Hitbox *hb = &e->hit.hb[id];
        s32 joint = pi(a, n, 1);
        bool point = hb->offset2.x == hb->offset.x && hb->offset2.y == hb->offset.y && hb->offset2.z == hb->offset.z;
        hb->bone = joint == 0 ? S4_BONE_TOP : sm4sh_joint_bone(sm4sh_char(w, e), joint);
        sm4sh_ext(e)->hb_joint[id] = (s16)joint;
        hb->offset = v3(pf(a, n, 2), pf(a, n, 3), pf(a, n, 4));
        if (point) hb->offset2 = hb->offset;
        return true;
    }
    case OP_REMOVE_HITBOX: {   // Remove_Hitbox(id): Marth's SpecialHi drops its first two boxes on frame 6 (claim sm4sh.hit.remove-hitbox)
        u32 id = pw(a, n, 0);
        if (id < SM_HITBOXES) e->hit.hb[id].state = SM_HB_OFF;
        return true;
    }
    case OP_GRAB_COLLISION: case OP_GRAB_COLLISION2: case OP_EXTENDED_GRAB: case OP_EXTENDED_GRAB2: case OP_GRAB_COLLISION3:
        op_grab(w, e, opcode, a, n);
        return true;
    case OP_REMOVE_ALL_GRABS:
        sm4sh_hit_clear_grabs(e);
        return true;
    case OP_REMOVE_GRAB: {
        u32 id = pw(a, n, 0);
        if (id < S4_GRABBOXES) sm4sh_ext(e)->grab[id].active = 0;
        return true;
    }
    default:
        return false;
    }
}

// --- place ---------------------------------------------------------------------------------------------

// A hitbox's centre: the joint's position plus the offset along the joint's axes at unit length (claim sm4sh.hit.offset). A grab box's
// offset is times the fighter's size, as Ultimate's ult.hit.offset; a hitbox's is not: Captain Falcon's (size 1.05) Raptor Boost strike
// boxes on joint 16, offsets -1 and 8, stand 9.0 apart in the game, not 9.45 (sp_captain_s_air_hit 371).
static Vec3 hitbox_point(const Mat43 *m, Vec3 off, f32 scale)
{
    Vec3 p = v3(m->m[3][0], m->m[3][1], m->m[3][2]);
    const f32 *o = &off.x;
    for (int i = 0; i < 3; i++) {
        f32 l2 = m->m[i][0] * m->m[i][0] + m->m[i][1] * m->m[i][1] + m->m[i][2] * m->m[i][2];
        if (!(l2 > 0.0F) || o[i] == 0.0F) continue;
        f32 k = o[i] * scale / sm_sqrtf(l2);
        p.x += m->m[i][0] * k, p.y += m->m[i][1] * k, p.z += m->m[i][2] * k;
    }
    return p;
}

// Duck Hunt's smash box made on this tick, still unplaced (claim sm4sh.duckhunt.smash-delay): the place it will take 5 ticks on, read now (the
// fighter stands still through his smashes); presentation only, nothing changes. False without one.
bool sm4sh_duck_box_new(const World *w, const Entity *e, Vec3 *out)
{
    if (e->kind != SM_KIND_FIGHTER) return false;
    const Sm4shExt *x = sm4sh_cext(e);
    const u8 life = sm4sh_duck_box_life(w, e, x->motion);
    if (!life) return false;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &e->hit.hb[i];
        if (hb->state != SM_HB_NEW || x->hb_delay[i] != (u8)(0x80 | (life - 1))) continue;
        Mat43 mr[SM_MAX_BONES], root;
        const u32 nb = sm4sh_pose_world_raw(w, e, mr);
        sm4sh_pose_root(w, e, x->model_lr, &root);
        const Mat43 *bm = hb->bone == S4_BONE_TOP ? &root : hb->bone >= 0 && (u32)hb->bone < nb ? &mr[hb->bone] : NULL;
        Vec3 p = bm ? hitbox_point(bm, hb->offset, x->atk_scale > 0.0F ? x->atk_scale : 1.0F) : hb->offset;
        p.y += sm4sh_duck_box_dy(x->motion, i);
        *out = p;
        return true;
    }
    return false;
}

void sm4sh_hit_place(World *w, Entity *e)
{
    if (sm4sh_is_weapon(e)) {
        sm4sh_weapon_place(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    if (e->hit.reflect.mode && e->hit.reflect.bone < 0) e->hit.reflect.pos = v3_add(e->posture.pos, e->hit.reflect.offset);
    const Sm4shChar *c = sm4sh_char(w, e);
    Sm4shExt *x = sm4sh_ext(e);
    Hits *h = &e->hit;
    // the model's yaw follows the facing a tick late (claim sm4sh.jostle.box); a turn motion is placed at
    // the facing it turns from (claim sm4sh.anim.turn-motion)
    if (x->sit_none) return;
    x->model_lr = (s8)sm4sh_model_lr(w, e);
    // on the revival platform the collision parts aren't updated (the probe: they stay where the KO left
    // them until the fighter leaves it; claim sm4sh.rebirth.hurtboxes)
    if (x->status == S4ST_REBIRTH) return;
    // The wide rule (sm_wide.h): hurtboxes, the shield and the hold read the stretched joint matrices `m`; a hit or grab box's centre is placed
    // from the unstretched matrices `mr` (hitbox_point reads the joints' axes at unit length) and the point goes through the same map.
    Mat43 mr[SM_MAX_BONES], ms[SM_MAX_BONES], root;
    u32 nb = sm4sh_pose_world_raw(w, e, mr);
    sm4sh_pose_root(w, e, x->model_lr, &root);
    // (a reflector on a joint: Falco's Reflector on its own joint 1002, sm4sh_msc_sys.c)
    if (e->hit.reflect.mode && e->hit.reflect.bone >= 0)
        e->hit.reflect.pos = (u32)e->hit.reflect.bone < nb ? mat43_apply(&mr[e->hit.reflect.bone], e->hit.reflect.offset) : v3_add(e->posture.pos, e->hit.reflect.offset);
    S4Wide wd;
    sm4sh_wide_begin(w, e, mr, nb, &root, &wd);
    Mat43 *m = mr;
    if (wd.on) {
        memcpy(ms, mr, sizeof(Mat43) * nb);
        sm4sh_wide_mats(&wd, ms, nb);
        m = ms;
    }
    for (int k = 0; k < 2; k++) {
        s16 a = c->leg_ik[k].joint[2];
        if (a >= 0 && (u32)a < nb) x->ankle_shown[k] = v3(mr[a].m[3][0], mr[a].m[3][1], mr[a].m[3][2]);   // (the unstretched ankle: the slope IK's, not the body's)
    }
    bool tether_head = false;
    // a tether's ThrowN rides the hook head while the rope is out (sm4sh_tether.c): joint 26's grab and hit boxes and the hold, their
    // offsets' z along the rope, forward for Link's clawshot, backward for Toon Link's hookshot (claim sm4sh.tether.head-boxes)
    Vec3 th;
    if (c->throw_node >= 0 && (u32)c->throw_node < nb && sm4sh_tether_head(w, e, &th)) {
        for (int pass = 0; pass < (wd.on ? 2 : 1); pass++) {   // (both the unstretched and the stretched set: the hook head is a place in the world, not a joint of the body)
            Mat43 *tm = pass ? ms : mr;
            tm[c->throw_node] = root;
            if (sm4sh_tether_z_back(w, e))
                for (int r = 0; r < 3; r += 2) tm[c->throw_node].m[r][0] = -root.m[r][0], tm[c->throw_node].m[r][1] = -root.m[r][1], tm[c->throw_node].m[r][2] = -root.m[r][2];
            tm[c->throw_node].m[3][0] = th.x;
            tm[c->throw_node].m[3][1] = th.y;
            tm[c->throw_node].m[3][2] = th.z;
        }
        tether_head = true;
    }
    for (u32 i = 0; i < c->nhurt && i < SM_HURTBOXES; i++) {
        const Sm4shHurtDef *d = &c->hurt[i];
        Hurtbox *hu = &h->hurt[i];
        if (d->bone < 0 || (u32)d->bone >= nb) continue;
        hu->wa = mat43_apply(&m[d->bone], d->a);
        hu->wb = mat43_apply(&m[d->bone], d->b);
        hu->pos = v3(m[d->bone].m[3][0], m[d->bone].m[3][1], m[d->bone].m[3][2]);
    }
    if (x->motion == S4M_CATCH + 1) sm4sh_pikmin_dash_x(x, e->posture.pos.x, (f32)e->posture.facing);   // (the dash grab's Pikmin: one step a tick)
    f32 sc = sm4sh_fp(w, e, SM4SH_FP_SIZE);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &h->hb[i];
        if (hb->state == SM_HB_OFF) continue;
        if (x->hb_delay[i] & 0x80) {
            // Duck Hunt's smash box is the duck's (claim sm4sh.duckhunt.smash-delay): it lives 7 ticks; for the first 5 it is unplaced (the slot
            // keeps the place of its last box, 0 in a new match) and hits nothing, then it is placed for 2 ticks and gone
            u8 rem = x->hb_delay[i] & 0x7F;
            if (!rem) {
                hb->state = SM_HB_OFF;
                x->hb_delay[i] = 0;
                continue;
            }
            x->hb_delay[i] = (u8)(0x80 | (rem - 1));
            if (rem > S4_DUCK_BOX_ACTIVE) continue;
        }
        const Mat43 *bm = hb->bone == S4_BONE_TOP ? &root : hb->bone >= 0 && (u32)hb->bone < nb ? &mr[hb->bone] : NULL;
        const f32 k = x->atk_scale > 0.0F ? x->atk_scale : 1.0F;   // (AttackModule 0x271F: Pac-Jump's loop after a bounce)
        const bool wmap = wd.on && bm && !(tether_head && hb->bone == c->throw_node);   // (the wide rule: the centres go through the stretched joints)
        Vec3 p = bm ? hitbox_point(bm, hb->offset, k) : hb->offset;
        if (wmap) sm4sh_wide_point(&wd, hb->bone, &p);
        if (x->hb_delay[i] & 0x80) p.y += sm4sh_duck_box_dy(x->motion, i);   // (the duck's animation moves a forward smash's boxes off the script's height)
        if (hb->state == SM_HB_NEW && x->hb_joint[i] == 0 && sm4sh_duck_box_life(w, e, x->motion)) sm4sh_duck_place(w, e, p);   // (the duck stands where its box is)
        Vec3 art_sweep = v3(0.0F, 0.0F, 0.0F);
        bool art_ok = hb->bone == S4_BONE_ART && sm4sh_pikmin_art_box(x, x->motion, i, (f32)e->posture.facing, e->posture.pos, hb->offset, &p, &art_sweep);
        if (hb->bone == S4_BONE_ART && !art_ok) p = v3_add(e->posture.pos, hb->offset);
        if (hb->shape == SM_SHAPE_CAPSULE) {
            // the segment between the two centres: pos the first, pos_prev the second (unswept)
            hb->pos = p;
            Vec3 p2 = bm ? hitbox_point(bm, hb->offset2, k) : hb->offset2;
            if (wmap && !art_ok) sm4sh_wide_point(&wd, hb->bone, &p2);
            hb->pos_prev = art_ok ? v3_add(p, art_sweep) : p2;
            hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
            continue;
        }
        if (hb->state == SM_HB_NEW) {
            hb->pos = hb->pos_prev = p;
            hb->state = SM_HB_FIRST;
        } else {
            hb->pos_prev = hb->pos;
            hb->pos = p;
            hb->state = SM_HB_SWEPT;
        }
    }
    for (u32 i = 0; i < S4_GRABBOXES; i++) {
        Sm4shGrabBox *g = &x->grab[i];
        if (!g->active) continue;
        const Mat43 *bm = g->bone == S4_BONE_TOP ? &root : g->bone >= 0 && (u32)g->bone < nb ? &mr[g->bone] : NULL;
        const bool wmap = wd.on && bm && !g->art && !(tether_head && g->bone == c->throw_node);
        f32 k = g->bone == S4_BONE_TOP ? 1.0F : sc;
        if (g->art) {
            // the stub Pikmin's grab box (claim sm4sh.pikmin.path): on the article's own path, which the recording gives
            // as a table by the ticks since the throw (the article's script clock starts at tick 7, its grab box is
            // there from clock 1), ahead of the Pikmin by a fixed reach, at a fixed height
            f32 ax = x->motion == S4M_CATCH + 1 ? sm4sh_pikmin_dash_x(x, e->posture.pos.x, (f32)e->posture.facing) : sm4sh_pikmin_x(x->art_frame) + x->art_x0;
            g->offset = g->offset2 = v3(0.0F, S4_ART_GRAB_Y, (ax - e->posture.pos.x) * (f32)e->posture.facing + S4_ART_GRAB_Z);
        }
        Vec3 p = bm ? hitbox_point(bm, g->offset, k) : g->offset;
        Vec3 p2 = bm ? hitbox_point(bm, g->offset2, k) : g->offset2;
        if (wmap) sm4sh_wide_point(&wd, g->bone, &p), sm4sh_wide_point(&wd, g->bone, &p2);
        g->pos_prev = g->capsule ? p2 : g->fresh ? p : g->pos;
        g->pos = p;
        g->fresh = 0;
    }
    if (x->search_on) {   // (the search sphere: Witch Time's, Peach Bomber's; sm4sh_slow.c)
        s32 sb = x->search_joint ? sm4sh_joint_bone(c, x->search_joint) : -1;
        x->search_pos = hitbox_point(sb >= 0 && (u32)sb < nb ? &mr[sb] : &root, x->search_off, 1.0F);
    }
    // the shield: a sphere on the ThrowN joint; the grabber's hold point is the same joint
    if (c->throw_node >= 0 && (u32)c->throw_node < nb) {
        Vec3 t = v3(m[c->throw_node].m[3][0], m[c->throw_node].m[3][1], m[c->throw_node].m[3][2]);
        if (h->shield.active) h->shield.pos = t;
        x->throw_joint = t;
    }
    // Olimar's Pikmin holds the fighter a fixed distance in front of him (recorded; claim sm4sh.pikmin.catch-timeline)
    if (!strcmp(c->base.name, "pikmin")) x->throw_joint.x = e->posture.pos.x + S4_PIKMIN_HOLD * (f32)(sm4sh_throwing(x->status) ? x->yaw_lr : e->posture.facing);
}

void sm4sh_hit_spawn(World *w, Entity *e)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    Hits *h = &e->hit;
    h->body.nhurt = c->nhurt;
    for (u32 i = 0; i < c->nhurt; i++) {
        Hurtbox *hu = &h->hurt[i];
        hu->state = SM_HURT_NORMAL;
        hu->shape = SM_SHAPE_CAPSULE;
        hu->bone = c->hurt[i].bone;
        hu->a = c->hurt[i].a;
        hu->b = c->hurt[i].b;
        hu->radius = c->hurt[i].radius;
        hu->placement = c->hurt[i].height;
        hu->flags = SM_HURTF_GRABBABLE;
    }
    h->body.state = h->body.timed = SM_HURT_NORMAL;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&h->hb[i]);
    h->shield.health = sm4sh_cp(w, e, CP_SHIELD_HP);
    Sm4shExt *x = sm4sh_ext(e);
    x->model_lr = (s8)e->posture.facing;
    x->catch_target = x->captured_by = x->thrown_chr = -1;
}

// --- detection -------------------------------------------------------------------------------------------

// The segment a hitbox covers this tick (a sphere swept from its last centre, a capsule's two ends).
static void hb_segment(const Hitbox *hb, Vec3 *a, Vec3 *b)
{
    *a = hb->state == SM_HB_FIRST && hb->shape != SM_SHAPE_CAPSULE ? hb->pos : hb->pos_prev;
    *b = hb->pos;
}

// Hitbox and hurtbox radii scale with the fighter's size (the probe's collision objects: Fox's capsules
// x 1.08).
static f32 hb_radius(const World *w, const Entity *e, const Hitbox *hb)
{
    if (sm4sh_is_weapon(e) && sm4sh_cwext(e)->size_mul > 0.0F) return hb->radius * sm4sh_cwext(e)->size_mul;   // (PK Flash's burst: its charge's)
    return e->kind == SM_KIND_FIGHTER ? hb->radius * sm4sh_fp(w, e, SM4SH_FP_SIZE) * sm4sh_wide_hit_mul(w) : hb->radius;   // (a weapon's: unscaled; the wide rule's tested radius, never stored)
}

static bool test_hurt(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic, const Hurtbox *hu)
{
    if (hu->state >= SM_HURT_INTANGIBLE) return false;   // (a part a script made intangible: sm4sh_body_script)
    Vec3 a0, a1;
    hb_segment(hb, &a0, &a1);
    f32 r = hu->radius * sm4sh_fp(w, vic, SM4SH_FP_SIZE) * sm4sh_wide_hurt_mul(w, vic, hu);
    // Mario's Fireball (a ball that falls and bounces) touches the victim's hurtbox at its unscaled radius: sp_mario_n_hit, the sim's hit a tick before the
    // game's with Fox's head at 4.445 from the ball (2.5 + 1.8 = 4.3 apart, 2.7 + 1.8 = 4.5 scaled); claim sm4sh.mario.fireball-reach
    if (sm4sh_is_weapon(atk)) {
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, atk);
        if (d && (d->ballistic || d->art == S4ART_HADOKEN)) r = hu->radius;   // (the Hadoken too: sp_ryu_n_hit, the hit at 441 with Fox's head 5.61 away at 440; claim sm4sh.ryu.hadoken-reach)
        if (d && d->art == S4ART_GRENADE) r = hu->radius;   // (the Gunner's grenade's blast: no hit on Fox's leg 10.1 off unscaled, 9.98 scaled: mii_g_n3_art 482)
    }
    return hit_test_capsules(a0, a1, hb_radius(w, atk, hb), hu->wa, hu->wb, r);
}

// A live hitbox against a sphere (Witch Time's search: sm4sh_slow.c)
#define S4_VNODE_GROUP 9   // fighter_param_vl group 9: the virtual hit nodes (claim sm4sh.hit.virtual-node)

static const f32 *hit_node_def(const Sm4shChar *c, s32 row)
{
    if (!c || c->nvl <= S4_VNODE_GROUP) return NULL;
    const Sm4shVlGroup *g = &c->vl[S4_VNODE_GROUP];
    if (!g->v || g->per < 7 || row < 0 || row >= g->count) return NULL;
    return &g->v[(u32)row * g->per];
}

s32 sm4sh_hit_node_row(const World *w, const Entity *v, s32 hurt)
{
    if (!v || v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_SM4SH) return -1;
    const Sm4shChar *c = sm4sh_char(w, v);
    if (hurt < 0 || (u32)hurt >= c->nhurt) return -1;
    const s32 joint = c->hurt[hurt].joint;
    const f32 *q = hit_node_def(c, hurt);
    if (q && (s32)q[0] == joint) return hurt;   // (Fox's eight rows name his eight hurtboxes' joints in order)
    for (s32 r = 0; (q = hit_node_def(c, r)) != NULL; r++)   // (Jigglypuff's nine rows, two of them before her seven hurtboxes': by the joint)
        if ((s32)q[0] == joint) return r;
    return -1;
}

bool sm4sh_hit_node(const World *w, const Entity *v, s32 row, Vec3 *p, Mat43 *frame)
{
    const Sm4shChar *c = v && v->kind == SM_KIND_FIGHTER && v->game == SM_GAME_SM4SH ? sm4sh_char(w, v) : NULL;
    const f32 *q = hit_node_def(c, row);
    if (!q) return false;
    const s16 b = sm4sh_joint_bone(c, (s32)q[0]);
    Mat43 m[SM_MAX_BONES];
    const u32 nb = b >= 0 ? sm4sh_pose_world(w, v, m) : 0;
    if (b < 0 || (u32)b >= nb) return false;
    *p = mat43_apply(&m[b], v3(q[1], q[2], q[3]));
    if (frame) {
        // the node's axes in the joint's frame: the rows of Rz Ry Rx (x innermost), then through the joint's unit axes
        const f32 d = SM4SH_PI / 180.0F;
        f32 cx, sx, cy, sy, cz, sz;
        sm4sh_sincos(q[4] * d, &sx, &cx);
        sm4sh_sincos(q[5] * d, &sy, &cy);
        sm4sh_sincos(q[6] * d, &sz, &cz);
        const f32 R[3][3] = { { cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx },
                              { sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx },
                              { -sy, cy * sx, cy * cx } };
        f32 J[3][3];
        for (int a = 0; a < 3; a++) {
            const f32 l = sm_sqrtf(m[b].m[a][0] * m[b].m[a][0] + m[b].m[a][1] * m[b].m[a][1] + m[b].m[a][2] * m[b].m[a][2]);
            for (int k = 0; k < 3; k++) J[a][k] = l > 1e-6F ? m[b].m[a][k] / l : (a == k ? 1.0F : 0.0F);
        }
        for (int a = 0; a < 3; a++)   // (node axis a = column a of R, in the joint's axes)
            for (int k = 0; k < 3; k++) frame->m[a][k] = R[0][a] * J[0][k] + R[1][a] * J[1][k] + R[2][a] * J[2][k];
        frame->m[3][0] = p->x, frame->m[3][1] = p->y, frame->m[3][2] = p->z;
    }
    return true;
}

bool sm4sh_box_meets_sphere(World *w, const Entity *atk, const Hitbox *hb, Vec3 c, f32 r)
{
    Vec3 a0, a1;
    hb_segment(hb, &a0, &a1);
    return hit_test_capsules(a0, a1, hb_radius(w, atk, hb), c, c, r);
}

static bool test_clank(World *w, const Entity *a, const Hitbox *ha, const Entity *b, const Hitbox *hb)
{
    // Pit's Guardian Orbitars' own boxes (no damage; the hold's SHIELD_ON, ids 0 .. 3 at 8 either side) clank with nothing: a forward smash that
    // meets them is a hit on the orbitars (sp_pit_lw_break 452; claim sm4sh.pit.orbitar-hp)
    if ((ha->damage == 0.0F && sm4sh_orbitars_up(w, a)) || (hb->damage == 0.0F && sm4sh_orbitars_up(w, b))) return false;
    Vec3 a0, a1, b0, b1;
    hb_segment(ha, &a0, &a1);
    hb_segment(hb, &b0, &b1);
    return hit_test_capsules(a0, a1, hb_radius(w, a, ha), b0, b1, hb_radius(w, b, hb));
}

static bool test_shield(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    // a counter has no shield: it takes the attack where its body is (also in its own intangible frames: Roy's window
    // opens on frame 7 inside his 7-10)
    if (sm4sh_counter_status(w, vic) >= 0) {
        for (u32 k = 0; k < vic->hit.body.nhurt; k++)
            if (test_hurt(w, atk, hb, vic, &vic->hit.hurt[k])) return true;
        return false;
    }
    Vec3 a0, a1;
    hb_segment(hb, &a0, &a1);
    Vec3 orb[2];
    f32 orb_r;
    if (sm4sh_orbitars_up(w, vic) && sm4sh_orbitars_spheres(w, vic, orb, &orb_r))   // (Pit's Guardian Orbitars: a sphere each, sm4sh_meters.c)
        return hit_test_capsules(a0, a1, hb_radius(w, atk, hb), orb[0], orb[0], orb_r) || hit_test_capsules(a0, a1, hb_radius(w, atk, hb), orb[1], orb[1], orb_r);
    return hit_test_capsules(a0, a1, hb_radius(w, atk, hb), vic->hit.shield.pos, vic->hit.shield.pos, vic->hit.shield.radius);
}

// A fighter's search box: an ACMD hitbox with no damage and no knockback (Captain Falcon's and Pit's side special starts, the Mii
// Brawler's Onslaught, the dash Final Smashes: every such box in the VS moves). Its touch is no hit (no event, no hitlag: Captain
// Falcon's Raptor Boost meets Fox in sp_captain_s_air_hit 365 and nothing is logged); the fighter's code reads it (search_detect).
static bool search_box(const Entity *atk, const Hitbox *hb)
{
    return atk->kind == SM_KIND_FIGHTER && !sm4sh_is_weapon(atk) && hb->damage == 0.0F && hb->kbg == 0.0F && hb->bkb == 0.0F && hb->wkb == 0.0F;
}

// The hitbox's situation mask against the victim's situation.
static bool hitbox_applies(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    if (vic->kind != SM_KIND_FIGHTER || sm4sh_cext(vic)->sit_none) return false;
    if (search_box(atk, hb)) return false;   // (searched for by search_detect)
    if (sm4sh_artm_box_inert(w, atk, hb)) return false;   // (the standing Fire Hydrant's empty box: no hit on Fox against it, sp_pacman_lw_smash 425 .. 448)
    if ((hb->flags & S4_HBF_COLLATERAL) && atk->kind == SM_KIND_FIGHTER && sm4sh_cext(atk)->catch_target == entity_index(w, vic)) return false;
    if (!hb_check_side(atk, hb, vic)) return false;
    // (a sleep box finds no fighter already asleep: Sing's later boxes on the sleeping Fox log nothing, sp_purin_hi_hit 503 / 552; claim sm4sh.damage.sleep)
    if (hb->element == 9 && sm4sh_cext(vic)->status >= S4ST_FURA_SLEEP_START && sm4sh_cext(vic)->status <= S4ST_FURA_SLEEP_END) return false;
    return (vic->situation == SM_GROUND) ? (hb->flags & SM_HBF_GROUND) != 0 : (hb->flags & SM_HBF_AIR) != 0;
}

// The whole-body status: 0 normal and 1 invincible connect; 2 intangible and 3 off don't.
static bool hurt_open(World *w, const Entity *vic)
{
    (void)w;
    const Sm4shExt *xv = sm4sh_cext(vic);
    // (a held fighter is open to its holder's pummel: can_target)
    // (and a fighter in a special's capture to every hit: Dark Dive's on the fighter it clings to, sm4sh_inhale.c)
    return sm4sh_body_status(vic) < 2 && (!xv->captured || xv->status == S4ST_CATCHED_REFLET || sm4sh_capture_victim(vic) ||
                                          (xv->captured_by >= 0 && w->entities[xv->captured_by].game == SM_GAME_SM4SH &&
                                           (sm4sh_cext(&w->entities[xv->captured_by])->status == S4ST_CATCH_ATTACK ||
                                            sm4sh_throwing(sm4sh_cext(&w->entities[xv->captured_by])->status))));
}

// A held fighter and its grabber don't hit each other (the throw's hit is the throw's).
static bool can_target(World *w, const Entity *atk, const Entity *vic)
{
    // only fighters are targets (a weapon has no hurtboxes; its hitboxes don't meet fighters' either:
    // Fox's bullet has no clank); a weapon doesn't hit the fighter it is credited to
    if (vic->kind != SM_KIND_FIGHTER || vic->game != SM_GAME_SM4SH) return false;
    // (a weapon in a Pocket hits nothing: Fox's laser pulled into Villager's, sp_murabito_n_laser_385 402 ..)
    // (Pac-Man's hydrant water pushes him too: sp_pacman_lw 484, its push on him standing on the hydrant; claim sm4sh.pacman.hydrant-water)
    if (sm4sh_is_weapon(atk)) {
        const Sm4shWeaponDef *wd = sm4sh_weapon_def(w, atk);
        return !sm4sh_cwext(atk)->removed && !sm4sh_cwext(atk)->caught && !sm4sh_cwext(atk)->atk_off &&
               (article_credit(w, entity_index(w, atk)) != entity_index(w, vic) || (wd && wd->art == S4ART_HWATER));
    }
    if (atk->kind != SM_KIND_FIGHTER) return false;
    const Sm4shExt *xa = sm4sh_cext(atk), *xv = sm4sh_cext(vic);
    s8 vi = (s8)entity_index(w, vic), ai = (s8)entity_index(w, atk);
    // (the holder's pummel hits the fighter it holds: CatchAttack, msc script_1067; claim sm4sh.catch.pummel)
    // (and Nosferatu's drain the fighter it caught: sm4sh_catched_drain)
    // (and the throw's own boxes the fighter it throws: Cloud's up throw, sm4sh.grab.throw-hit)
    return (xa->catch_target != vi || xa->status == S4ST_CATCH_ATTACK || sm4sh_throwing(xa->status) || sm4sh_catched_drain(w, atk, vic) || sm4sh_capture_held_by(w, vic, atk)) && xv->catch_target != ai;
}

static bool shield_up(World *w, const Entity *vic) { (void)w; return vic->hit.shield.active != 0; }

static void on_hurt(World *w, Entity *atk, u32 hb, Entity *vic, u32 hurt)
{
    s8 v = (s8)entity_index(w, vic);
    Hitbox *h = &atk->hit.hb[hb];
    hitbox_record_group(&atk->hit, h->group, v, SM_REC_HURT, 0, SM_HIT_RECORDS);
    HitEvent *ev = hitlog_add(w, SM_HEV_HIT, (s8)entity_index(w, atk), v);
    if (!ev) return;
    ev->hitbox = (s8)hb;
    ev->other = (s8)hurt;
    // an invincible body (Body_Collision(1), the throw's holder, the revival) or part: the attacker stops for the hit's hitlag with its motion held,
    // nothing else follows (body_lucas_usmash 601: Fox's jab on Lucas's up smash frame 0, Fox stopped 5 ticks at frame 1, no event; claim
    // sm4sh.hit.invincible-connect)
    ev->mute = sm4sh_body_status(vic) == 1 || (hurt < SM_HURTBOXES && vic->hit.hurt[hurt].state == SM_HURT_INVINCIBLE);
    ev->damage = atk->kind == SM_KIND_FIGHTER && ((sm4sh_cext(atk)->status == S4ST_CATCH_ATTACK && h->bone != S4_BONE_ART) || sm4sh_catched_drain(w, atk, vic))
                     ? 0.0F : sm4sh_stale_damage(w, atk, h);   // (the probe logs a pummel's hit and Nosferatu's drain with damage 0)   // (the probe logs a pummel's hit with damage 0)
    ev->angle = h->angle;
    if (atk->kind == SM_KIND_ARTICLE) {
        ev->game[S4_EV_ITEM] = (s32)atk->art.id + 1;
        // the hitbox as it hit, for the effects when the hit despawns the weapon (a fireball, a shot): the house's ghost hook reads it
        // back (sm4sh_vfx_hit_ghost); presentation only, never printed nor read by the rules
        memcpy(&ev->game[S4_EV_GHOST_X], &h->pos.x, 4), memcpy(&ev->game[S4_EV_GHOST_Y], &h->pos.y, 4);
        memcpy(&ev->game[S4_EV_GHOST_Z], &h->pos.z, 4), memcpy(&ev->game[S4_EV_GHOST_R], &h->radius, 4);
        ev->game[S4_EV_GHOST_EL] = h->element;
    }
}

static void on_shield(World *w, Entity *atk, u32 hb, Entity *vic)
{
    s8 v = (s8)entity_index(w, vic);
    Hitbox *h = &atk->hit.hb[hb];
    hitbox_record_group(&atk->hit, h->group, v, SM_REC_SHIELD, 0, SM_HIT_RECORDS);
    HitEvent *ev = hitlog_add(w, SM_HEV_SHIELD, (s8)entity_index(w, atk), v);
    if (!ev) return;
    ev->hitbox = (s8)hb;
    ev->damage = sm4sh_stale_damage(w, atk, h);
}

static const HitDetect kDetect = {
    .records = SM_HIT_RECORDS,
    .clank = 1,
    .can_target = can_target,
    .hitbox_applies = hitbox_applies,
    .test_clank = test_clank,
    .test_shield = test_shield,
    .test_hurt = test_hurt,
    .on_clank = sm4sh_on_clank,
    .on_shield = on_shield,
    .on_hurt = on_hurt,
    .hurt_open = hurt_open,
    .shield_up = shield_up,
};

// Oracle feeding (ARCHITECTURE §5.1): "hit.contacts" serves the tick's traced contacts on this victim
// instead of detecting them (sm4shsim --feed hits). The probe names a hit's hitbox but not the hurtbox,
// a shield hit's or a clank's hitboxes not at all: those are the first live ones that touch (else the
// first live one), as detection would pick.
static bool hb_live(const Hitbox *h) { return h->state != SM_HB_OFF && h->state != SM_HB_NEW; }

static s32 feed_hitbox(World *w, const Entity *atk, s32 id, const Entity *vic, int kind, s32 *other)
{
    s32 first = -1;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *h = &atk->hit.hb[i];
        if ((id >= 0 && (s32)i != id) || !hb_live(h)) continue;
        if (first < 0) first = (s32)i;
        if (kind == SM_HEV_HIT) {
            for (u32 k = 0; k < vic->hit.body.nhurt; k++)
                if (test_hurt(w, atk, h, vic, &vic->hit.hurt[k])) { *other = (s32)k; return (s32)i; }
        } else if (kind == SM_HEV_SHIELD) {
            if (test_shield(w, atk, h, vic)) return (s32)i;
        } else {
            for (u32 k = 0; k < SM_HITBOXES; k++)
                if (hb_live(&vic->hit.hb[k]) && test_clank(w, atk, h, vic, &vic->hit.hb[k])) { *other = (s32)k; return (s32)i; }
        }
    }
    if (kind == SM_HEV_CLANK)
        for (u32 k = 0; k < SM_HITBOXES && *other < 0; k++)
            if (hb_live(&vic->hit.hb[k])) *other = (s32)k;
    return id >= 0 ? id : first;
}

// A counter takes a weapon that touches its body in the window as a reflector would: the weapon is gone, no
// event, the fighter goes to its counter-hit status in the resolve (mw.reflected; sm4sh_weapon_reflector_resolve).
static void counter_detect_weapons(World *w, Entity *vic)
{
    if (sm4sh_counter_status(w, vic) < 0 || !vic->hit.shield.active) return;
    s8 vi = (s8)entity_index(w, vic);
    for (s32 ai = 0; ai < w->nentities; ai++) {
        Entity *atk = &w->entities[ai];
        if (!sm4sh_is_weapon(atk) || sm4sh_wext(atk)->removed || !can_target(w, atk, vic)) continue;
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            const Hitbox *hb = &atk->hit.hb[i];
            if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || !hitbox_may_hit(hb, vi) || !hitbox_applies(w, atk, hb, vic)) continue;
            for (u32 k = 0; k < vic->hit.body.nhurt; k++) {
                if (!test_hurt(w, atk, hb, vic, &vic->hit.hurt[k])) continue;
                sm4sh_ext(vic)->mw.counter_in = sm4sh_stale_damage(w, atk, hb);
                sm4sh_wext(atk)->removed = 1;
                sm4sh_ext(vic)->mw.reflected = 1;
                return;
            }
        }
    }
}

// The search boxes' touch (search_box) on this fighter's body: Captain Falcon's Raptor Boost and Pit's and Dark Pit's Upperdash Arm
// (status msc_first + 1, ground or air) raise flag 0x2100000D, which their MSC main reads next tick for the strike (ref: captain.mscsb
// script_2274, pit.mscsb script_2284; the game's native, no MSC write: sp_captain_s_air_hit 365 -> 366, the FX sweep's pit/sp_s_air
// 414 -> 415; claim sm4sh.captain.raptor-search). The Mii Brawler's Onslaught the same (status 0x153's flag 0x0D, its main changes to the
// flurry 0x15D: mii_b_s 419; claim sm4sh.mii.onslaught-search), and the Swordfighter's Airborne Assault (its flight's flag 0x11: mii_sw_as 440;
// claim sm4sh.mii.airborne-assault). The Swordfighter's Gale Stab searches with a sphere its MSC makes, no box (sm4sh_msc_mii_search; claim
// sm4sh.mii.gale-stab). The Final Smashes' searches are not read.
static void search_detect(World *w, Entity *vic)
{
    if (!hurt_open(w, vic) || sm4sh_cext(vic)->sit_none) return;
    for (s32 ai = 0; ai < w->nentities; ai++) {
        Entity *atk = &w->entities[ai];
        if (atk == vic || atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_SM4SH || sm4sh_is_weapon(atk) || !can_target(w, atk, vic)) continue;
        if (sm4sh_msc_mii_search(w, atk, vic)) continue;   // (the Miis' MSC-made searches: sm4sh_msc_sys_mii.c)
        const Sm4shChar *c = sm4sh_char(w, atk);
        const char *kn = sm4sh_kind_name(c->base.kind);
        // (the Mii Swordfighter's Airborne Assault: its flight 0x15C, flag 0x11, its main changes to SpecialS1Hit 0x15D, mii_sw_as 440)
        static const struct { const char *name; s32 status; u32 flag; } kSearch[] = {
            { "captain", 1, 0x2100000Du }, { "pit", 1, 0x2100000Du }, { "pitb", 1, 0x2100000Du }, { "miifighter", 1, 0x2100000Du },
            { "miiswordsman", 0xA, 0x21000011u },
        };
        // Peach Bomber's flight (msc_first + 5, 0x157, SpecialSJump): its game script's Search_Collision (joint 3, size 3.5, ground and air)
        // touching a body changes her to the hit, msc_first + 6 (0x158, SpecialSHit: the bounce and the strike's box), in the tick it touches,
        // after her move (the game's record of that tick shows the hit's status at frame 0 and the dash's step). No MSC script asks for that
        // change: the game's native does (sp_peach_s_hit 425; claim sm4sh.peach.bomber-search)
        if (kn && !strcmp(kn, "peach") && sm4sh_cext(atk)->status == c->msc_first + 5) {
            Sm4shExt *ax = sm4sh_ext(atk);
            if (!ax->search_on) continue;
            for (u32 k = 0; k < vic->hit.body.nhurt; k++) {
                const Hurtbox *hu = &vic->hit.hurt[k];
                if (!hit_test_capsules(ax->search_pos, ax->search_pos, ax->search_r, hu->wa, hu->wb, hu->radius)) continue;
                sm4sh_change_status(w, atk, c->msc_first + 6);
                sm4sh_status_main(w, atk);   // (its main sets the motion at once: SpecialSHitEnd at frame 0 on that tick)
                break;
            }
            continue;
        }
        u32 flag = 0;
        for (u32 k = 0; kn && k < SM_ARRAY_COUNT(kSearch); k++)
            if (!strcmp(kn, kSearch[k].name) && sm4sh_cext(atk)->status == c->msc_first + kSearch[k].status) flag = kSearch[k].flag;
        if (!flag) continue;
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            const Hitbox *hb = &atk->hit.hb[i];
            if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || !search_box(atk, hb)) continue;
            if (!((vic->situation == SM_GROUND) ? (hb->flags & SM_HBF_GROUND) : (hb->flags & SM_HBF_AIR))) continue;
            for (u32 k = 0; k < vic->hit.body.nhurt; k++)
                if (test_hurt(w, atk, hb, vic, &vic->hit.hurt[k])) {
                    sm4sh_work_flag_set(w, atk, flag, true);
                    goto next;
                }
        }
    next:;
    }
}

// Articles a fighter's boxes hit (the game's damage shapes on weapons: Villager's tree; claim sm4sh.hit.article-target). An article with a shape
// (sm4sh_art_target_shape: a capsule and its radius while it takes hits) is a target of every live box of a fighter that may hit it: the first one
// that reaches it is recorded on its group, the article's own hit callback takes it (sm4sh_art_target_hit: its flags, counts), and the attacker
// stops for the hit's hitlag (the unstaled damage: Timber's 14 gives the traced 10, sp_murabito_lw_hit 765) through the cross-game intake
// resolve_attacker already reads (xg_*). One hit a tick.
static void article_target_detect(World *w, Entity *art)
{
    Vec3 a, b;
    f32 r;
    if (sm4sh_wext(art)->removed || !sm4sh_art_target_shape(w, art, &a, &b, &r)) return;
    const s8 ti = (s8)entity_index(w, art);
    for (s32 ai = 0; ai < w->nentities; ai++) {
        Entity *atk = &w->entities[ai];
        if (!entity_live(atk) || atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_SM4SH) continue;
        Sm4shExt *ax = sm4sh_ext(atk);
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            const Hitbox *hb = &atk->hit.hb[i];
            if (!hb_live(hb) || !hitbox_may_hit(hb, ti) || hb->damage <= 0.0F) continue;
            if (!hit_test_capsules(hb->pos_prev, hb->pos, hb->radius, a, b, r)) continue;
            hitbox_record_group(&atk->hit, hb->group, ti, SM_REC_HURT, 0, SM_HIT_RECORDS);
            if (!sm4sh_art_target_hit(w, art, atk, i)) continue;
            const s32 hl = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : sm4sh_hitlag_frames(w, hb->damage, hb->hitlag_mul * sm4sh_elec_mul(w, hb));
            if (!ax->xg_any) {
                ax->xg_any = 1;
                ax->xg_move = hb->move;
                ax->xg_instance = hb->instance;
            }
            if (hl > ax->xg_hitlag) ax->xg_hitlag = hl;
            return;
        }
    }
}

static void detect(World *w, Entity *e)
{
    if (sm4sh_is_weapon(e)) {
        article_target_detect(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    sm4sh_witch_detect(w, e);   // (Witch Time's search: sm4sh_slow.c)
    search_detect(w, e);
    sm4sh_weapon_detect_reflect(w, e);   // the reflector first (sm4sh_weapon.c)
    counter_detect_weapons(w, e);
    Sm4shContactFeed feed;
    if (oracle(w, e, "hit.contacts", &feed, sizeof feed)) {
        for (u32 i = 0; i < feed.n && i < S4_FEED_CONTACTS; i++) {
            if (feed.c[i].attacker < 0 || feed.c[i].attacker >= w->nentities) continue;
            Entity *atk = &w->entities[feed.c[i].attacker];
            s32 other = feed.c[i].other;
            s32 hb = feed_hitbox(w, atk, feed.c[i].hitbox < SM_HITBOXES ? feed.c[i].hitbox : -1, e, feed.c[i].kind, &other);
            if (hb < 0) continue;
            if (feed.c[i].kind == SM_HEV_HIT) on_hurt(w, atk, (u32)hb, e, other >= 0 ? (u32)other : 0);
            else if (feed.c[i].kind == SM_HEV_SHIELD) on_shield(w, atk, (u32)hb, e);
            else if (feed.c[i].kind == SM_HEV_CLANK && other >= 0) sm4sh_on_clank(w, atk, (u32)hb, e, (u32)other);
        }
        return;
    }
    hit_detect_victim(w, e, &kDetect);
}

u32 sm4sh_body_status(const Entity *e)
{
    const HitBody *b = &e->hit.body;
    u32 s = b->state >= SM_HURT_NORMAL ? b->state - SM_HURT_NORMAL : 0;
    u32 t = b->timed >= SM_HURT_NORMAL ? b->timed - SM_HURT_NORMAL : 0;
    return s > t ? (s < 4 ? s : 3) : (t < 4 ? t : 3);
}

// --- trace ---------------------------------------------------------------------------------------------

static void put_v3(FILE *o, const char *key, Vec3 v) { fprintf(o, ",\"%s\":[%.9g,%.9g,%.9g]", key, v.x, v.y, v.z); }

void sm4sh_trace_hits(const World *w, const Entity *e, FILE *o)
{
    const Hits *h = &e->hit;
    const Sm4shChar *c = sm4sh_char(w, e);
    const Sm4shExt *x = sm4sh_cext(e);
    fputs(",\"hitboxes\":[", o);
    int n = 0;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &h->hb[i];
        if (hb->state == SM_HB_OFF || (hb->state == SM_HB_NEW && !(x->hb_delay[i] & 0x80)) || hb->bone == S4_BONE_ART) continue;   // (the Pikmin's boxes are the articles', not the fighter's; Duck Hunt's unplaced smash box reads 0)
        fprintf(o, "%s{\"id\":%u,\"bone\":%d", n++ ? "," : "", i, x->hb_joint[i]);
        put_v3(o, "pos", hb->pos);
        fprintf(o, ",\"size\":%.9g,\"damage\":%.9g,\"angle\":%d,\"kbg\":%d,\"bkb\":%d,\"wkb\":%d", hb->radius, hb->damage,
                hb->angle, (s32)hb->kbg, (s32)hb->bkb, (s32)hb->wkb);
        // the collision object's vector: the sweep since last tick, or an extended hitbox's segment
        Vec3 d = hb->shape == SM_SHAPE_CAPSULE ? v3_sub(hb->pos_prev, hb->pos)
                 : hb->state == SM_HB_FIRST   ? v3(0.0F, 0.0F, 0.0F)
                                              : v3_sub(hb->pos, hb->pos_prev);
        fprintf(o, ",\"x\":{\"sm4sh.radius\":%.9g", hb_radius(w, e, hb));
        put_v3(o, "sm4sh.sweep", d);
        // the slot's other words as the probe reads them (probes/cemu ADDRESSES.md "Hitbox slot words")
        fprintf(o, ",\"sm4sh.trip\":%.9g,\"sm4sh.hitlag_mul\":%.9g,\"sm4sh.sdi_mul\":%.9g", hb->trip, hb->hitlag_mul, hb->sdi_mul);
        fprintf(o, ",\"sm4sh.ground_air\":%u,\"sm4sh.element\":%u,\"sm4sh.sfx_level\":%u,\"sm4sh.sfx\":%u",
                ((hb->flags & SM_HBF_GROUND) ? 1u : 0u) | ((hb->flags & SM_HBF_AIR) ? 2u : 0u), hb->element, hb->sound & 0xFF,
                (hb->sound >> 8) & 0xFF);
        fprintf(o, ",\"sm4sh.clang\":%u", (hb->flags & SM_HBF_CLANK) ? 1u : 0u);   // (the ACMD's Rebound and Direct arguments are not kept)
        fputs("}}", o);
    }
    fputs("],\"hurtboxes\":[", o);
    for (u32 i = 0; i < h->body.nhurt; i++) {
        const Hurtbox *hu = &h->hurt[i];
        fprintf(o, "%s{\"id\":%u,\"bone\":%d,\"shape\":\"capsule\"", i ? "," : "", i, c->hurt[i].joint);
        put_v3(o, "a", hu->wa);
        put_v3(o, "b", hu->wb);
        fprintf(o, ",\"size\":%.9g}", hu->radius);
    }
    u32 hs = sm4sh_body_status(e);
    fprintf(o, "],\"body\":{\"state\":\"%s\",\"intangible\":%d,\"invincible\":%d,\"x\":{\"sm4sh.status\":%u}}",
            hs == 0 ? "normal" : hs == 2 ? "intangible" : "other", h->body.intangible, h->body.invincible, hs);
    fprintf(o, ",\"shield\":{\"active\":%s,\"health\":%.9g,\"size\":%.9g}", h->shield.active ? "true" : "false", h->shield.health,
            h->shield.size);
    if (h->reflect.mode) fputs(",\"reflect\":{\"active\":true}", o);
}

static s32 port_of(const World *w, s32 ent) { return ent >= 0 && ent < w->nentities ? w->entities[ent].fighter.port : -1; }
// An event's attacker as the probe names it: the port of the fighter its hit is credited to (an item's
// owner at the time), and the item's spawn number (HitEvent.game[S4_EV_ITEM] - 1) when an item hit.
static void put_attacker(const World *w, const HitEvent *ev, FILE *o)
{
    if (ev->game[S4_EV_ITEM] == S4_UNLISTED_ITEM_ID + 1) return;   // (a weapon the probe does not see: no attacker)
    s32 f = ev->owner >= 0 ? ev->owner : ev->attacker;
    if (ev->attacker >= 0) fprintf(o, ",\"attacker\":%d", port_of(w, f));
    if (ev->game[S4_EV_ITEM] > 0) fprintf(o, ",\"attacker_item\":%d", ev->game[S4_EV_ITEM] - 1);
}

static f32 bits_f(s32 b)
{
    f32 f;
    memcpy(&f, &b, sizeof f);
    return f;
}

// The probe's event order: clanks, grabs, then per fighter in slot order its hit and damage pair (or its
// launch, or its shield hit).
void sm4sh_trace_events(const World *w, FILE *o)
{
    const HitLog *l = &w->hitlog;
    int n = 0;
    for (int pass = 0; pass < 3; pass++) {
        s32 f0 = pass < 2 ? -1 : 0, f1 = pass < 2 ? 0 : w->nentities;
        for (s32 f = f0; f < f1; f++) {
            for (u32 i = 0; i < l->n; i++) {
                const HitEvent *ev = &l->ev[i];
                bool want = pass == 0 ? ev->kind == SM_HEV_CLANK || (ev->kind == SM_HEV_REFLECT && !ev->mute)
                          : pass == 1 ? ev->kind == SM_HEV_GRAB
                                      : ev->victim == f && (ev->kind == SM_HEV_DAMAGE || ev->kind == S4_HEV_LAUNCH ||
                                                            (ev->kind == SM_HEV_SHIELD_RESOLVE && !ev->mute));
                // (a launch on the tick a new hit lands on the same fighter: the probe reads the damage log at the tick's end, where the new hit
                // stands in its place; none of the recordings has both: Flare Blitz's blast on Fox as the rush's stop ends, sp_lizardon_s_hit 411)
                if (want && ev->kind == S4_HEV_LAUNCH)
                    for (u32 j = 0; j < l->n && want; j++) want = !(l->ev[j].kind == SM_HEV_DAMAGE && l->ev[j].victim == ev->victim);
                if (!want) continue;
                fputs(n++ ? "," : ",\"events\":[", o);
                switch (ev->kind) {
                case SM_HEV_CLANK:
                    fprintf(o, "{\"type\":\"clank\",\"attacker\":%d,\"victim\":%d}", port_of(w, ev->attacker), port_of(w, ev->victim));
                    break;
                case SM_HEV_REFLECT:
                    fputs("{\"type\":\"reflect\"", o);
                    put_attacker(w, ev, o);
                    fprintf(o, ",\"victim\":%d}", port_of(w, ev->victim));
                    break;
                case SM_HEV_GRAB:
                    fprintf(o, "{\"type\":\"grab\",\"attacker\":%d,\"victim\":%d}", port_of(w, ev->attacker), port_of(w, ev->victim));
                    break;
                case SM_HEV_DAMAGE: {
                    const char *src = ev->source == SM_HSRC_THROW ? ",\"source\":\"throw\"" : "";
                    // (a hit armour took: the probe reads the damage module's log, which such a hit leaves alone: damage, knockback and
                    // hitlag 0; claim sm4sh.armor.super)
                    bool arm = ev->game[S4_EV_ARMOR] != 0 || ev->game[S4_EV_ITEM] == S4_UNLISTED_ITEM_ID + 1;   // (an unlisted weapon's hit reads the same)
                    f32 dmg = arm ? 0.0F : ev->damage;
                    fputs("{\"type\":\"hit\"", o);
                    put_attacker(w, ev, o);
                    fprintf(o, ",\"victim\":%d", port_of(w, ev->victim));
                    if (ev->hitbox >= 0) fprintf(o, ",\"hitbox\":%d", ev->hitbox);
                    fprintf(o, ",\"damage\":%.9g%s},", dmg, src);
                    fprintf(o, "{\"type\":\"damage\"%s", src);
                    put_attacker(w, ev, o);
                    fprintf(o, ",\"victim\":%d,\"damage\":%.9g,\"knockback\":%.9g,\"hitlag\":%d", port_of(w, ev->victim), dmg,
                            arm ? 0.0F : ev->knockback, arm ? 0 : ev->hitlag);
                    if (ev->attacker >= 0 && ev->game[S4_EV_ITEM] != S4_UNLISTED_ITEM_ID + 1) fprintf(o, ",\"hitlag_attacker\":%d", ev->hitlag_attacker);
                    fprintf(o, ",\"hitstun\":%d,\"launch\":[%.9g,%.9g]", ev->hitstun, ev->launch.x, ev->launch.y);
                    fprintf(o, ",\"x\":{\"sm4sh.hitstun_f\":%.9g,\"sm4sh.stale_mul\":%.9g}}", bits_f(ev->game[S4_EV_HITSTUN]),
                            bits_f(ev->game[S4_EV_STALE]));
                    break;
                }
                case S4_HEV_LAUNCH:
                    fprintf(o, "{\"type\":\"launch\",\"victim\":%d,\"hitstun\":%d,\"launch\":[%.9g,%.9g]", port_of(w, ev->victim),
                            ev->hitstun, ev->launch.x, ev->launch.y);
                    fprintf(o, ",\"di\":[%.9g,%.9g],\"sdi\":[%.9g,%.9g]}", bits_f(ev->game[S4_EV_DI_X]), bits_f(ev->game[S4_EV_DI_Y]),
                            bits_f(ev->game[S4_EV_SDI_X]), bits_f(ev->game[S4_EV_SDI_Y]));
                    break;
                case SM_HEV_SHIELD_RESOLVE:
                    fputs("{\"type\":\"shield\"", o);
                    if (ev->attacker >= 0) fprintf(o, ",\"attacker\":%d", port_of(w, ev->attacker));
                    fprintf(o, ",\"victim\":%d,\"hitlag\":%d", port_of(w, ev->victim), ev->hitlag);
                    if (ev->attacker >= 0) fprintf(o, ",\"hitlag_attacker\":%d", ev->hitlag_attacker);
                    fprintf(o, ",\"x\":{\"sm4sh.stale_mul\":%.9g}}", bits_f(ev->game[S4_EV_STALE]));
                    break;
                default:
                    break;
                }
            }
        }
    }
    if (n) fputc(']', o);
}

// --- the cross-game boundary (sm_xhit.h; research/crossgame.md §2) ---------------------------------------
// Smash 4's side: its hitboxes described as XHits (the damage as dealt after staling and the freshness bonus;
// d' with 0.3 of the staleness; rage as the attacker-side multiplier; the launch along the attacker's facing),
// what another game's (or, in the loopback, a Smash 4) hitbox does to a Smash 4 fighter (logged as on_hurt /
// on_shield log it, resolved by sm4sh_damage.c from the XHit), and what comes back to a Smash 4 attacker.
// Every Smash 4 hitbox clanks (sm4sh_on_clank tests no flag), so each is described clank-capable. Effect ids
// beyond 0 and electric (3) are unread: they cross as opaque ids.

// One hitbox of atk (a fighter's, a weapon's, or a throw's) as an XHit; a weapon's staleness and rage are
// the fighter it is credited to's, its damage takes its reflect multiplier.
void sm4sh_xg_describe(World *w, const Entity *atk, const Hitbox *hb, XHit *x)
{
    memset(x, 0, sizeof *x);
    const Entity *so = sm4sh_stale_owner(w, atk);
    f32 s = sm4sh_stale_mul(so, hb->move, hb->instance);
    f32 dealt = sm4sh_stale_damage(w, atk, hb);
    x->credit = (s8)article_credit(w, entity_index(w, atk));
    x->group = hb->group;
    x->element = hb->element == 0 ? SM_EL_NORMAL : hb->element == 3 ? SM_EL_ELECTRIC : SM_EL_OPAQUE | hb->element;
    x->angle = hb->angle;
    x->flags = ((hb->flags & SM_HBF_GROUND) ? XHF_GROUND : 0) | ((hb->flags & SM_HBF_AIR) ? XHF_AIR : 0) | XHF_CLANK |
               ((hb->flags & SM_HBF_REBOUND) ? XHF_REBOUND : 0) | ((hb->flags & SM_HBF_NO_HITLAG) ? XHF_NO_HITLAG : 0) |
               ((hb->flags & SM_HBF_DIRECT) ? XHF_DIRECT : 0) | ((hb->flags & SM_HBF_FLINCHLESS) ? XHF_FLINCHLESS : 0) |
               ((hb->flags & SM_HBF_REFLECTABLE) ? XHF_REFLECTABLE : 0) | ((hb->flags & SM_HBF_ABSORBABLE) ? XHF_ABSORBABLE : 0);
    x->damage = dealt;
    x->kb_damage = sm4sh_kb_damage(w, hb, s);
    x->kbg = hb->kbg;
    x->bkb = hb->bkb;
    x->wkb = hb->wkb;
    x->kb_mul = sm4sh_rage_mul(w, (Entity *)so);
    x->hitlag_mul = hb->hitlag_mul;
    x->sdi_mul = hb->sdi_mul;
    x->shield_damage = hb->shield_damage;
    x->trip = hb->trip;
    x->dir = -(f32)atk->posture.facing;   // the launch runs along the attacker's facing
    x->priority = dealt;
    hb_segment(hb, &x->pos_prev, &x->pos);
    x->radius = hb_radius(w, atk, hb);
    x->hitlag = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : sm4sh_hitlag_frames(w, dealt, hb->hitlag_mul * sm4sh_elec_mul(w, hb));
    if (atk->kind == SM_KIND_ARTICLE) {
        // (every weapon a shield stops; none clanks: the laser passes through hitboxes)
        u32 af = article_flags(atk);
        x->flags = (x->flags & ~(u32)(XHF_CLANK | XHF_REBOUND)) | XHF_ARTICLE | XHF_SHIELDABLE |
                   ((af & SM_ARTF_REFLECTABLE) ? XHF_REFLECTABLE : 0) | ((af & SM_ARTF_ABSORBABLE) ? XHF_ABSORBABLE : 0);
    }
    memcpy(&x->native[0], &s, 4);
    x->native[1] = hb->flags;
    x->native[2] = (u32)hb->element | (hb->sound & 0xFFFFu) << 8 | (hb->game & 7u) << 24;   // (the element, the sound, the attack level)
    x->native[3] = (u32)hb->move;
}

static u32 xg_out(World *w, const Entity *atk, const Entity *t, XHit *out)
{
    if (t->kind != SM_KIND_FIGHTER) return 0;
    s8 ai = (s8)entity_index(w, atk), ti = (s8)entity_index(w, t);
    bool same = t->game == SM_GAME_SM4SH;
    if (sm4sh_is_weapon(atk)) {
        // can_target's weapon rules (our own fighters: the loopback's), else in play and not on the fighter it
        // scores for
        if (same ? !can_target(w, atk, t) : (sm4sh_cwext(atk)->removed || sm4sh_cwext(atk)->atk_off || article_credit(w, ai) == ti)) return 0;
    } else {
        if (atk->kind != SM_KIND_FIGHTER) return 0;
        // can_target (a held fighter and its grabber), hitbox_applies (the situation; out of play) on our own
        // fighters; another game's target: its situation, and whether it is ours to hold
        if (same ? !can_target(w, atk, t) : sm4sh_cext(atk)->catch_target == ti) return 0;
    }
    u32 m = 0;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &atk->hit.hb[i];
        if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || (hb->flags & SM_HBF_GRAB)) continue;
        bool applies = same ? hitbox_applies(w, atk, hb, t)
                            : (t->situation == SM_GROUND) ? (hb->flags & SM_HBF_GROUND) != 0 : (hb->flags & SM_HBF_AIR) != 0;
        if (!applies || !hitbox_may_hit(hb, ti)) continue;
        sm4sh_xg_describe(w, atk, hb, &out[i]);
        // a fighter's box launches by its FacingRestrict as at home (sm4sh_damage.c, claim sm4sh.hit.lr-check): 0 away from the attacker's
        // place, 4 against its facing (a back air launched another game's fighter toward Smash 4's attacker), the rest along it
        if (!same && atk->kind == SM_KIND_FIGHTER) {
            s32 lr = S4_HB_LR(hb);
            f32 tx = t->posture.pos.x * xg_unit_ratio(w, t, atk);
            if (lr == 0 && tx != atk->posture.pos.x) out[i].dir = tx < atk->posture.pos.x ? 1.0F : -1.0F;
            else if (lr == 4) out[i].dir = -out[i].dir;
        }
        m |= 1u << i;
    }
    return m;
}

// What another game's victim (or a Smash 4 one, through the loopback) decided for our hitbox.
static void xg_back_hook(World *w, Entity *atk, const XHit *x, const XHitResult *r)
{
    (void)w;
    if (x->hitbox < 0 || x->target < 0) return;
    const Hitbox *hb = &atk->hit.hb[x->hitbox];
    bool shield = r->contact == SM_XC_SHIELD;
    if (r->contact == SM_XC_HIT) hitbox_record_group(&atk->hit, hb->group, x->target, SM_REC_HURT, 0, SM_HIT_RECORDS);
    else if (shield) hitbox_record_group(&atk->hit, hb->group, x->target, SM_REC_SHIELD, 0, SM_HIT_RECORDS);
    else return;
    if (atk->kind == SM_KIND_ARTICLE) {
        // a weapon on another game's fighter: a hit ends it in its resolve (as its hit events would), a shield
        // too (another game's shield stops what it stops)
        if (r->contact == SM_XC_HIT) atk->art.outcome |= SM_AOUT_HIT;
        else if (r->cross) sm4sh_wext(atk)->removed = 1;
        return;
    }
    if (!r->cross) return;   // a Smash 4 victim: resolve_attacker reads the contact from the log
    Sm4shExt *e = sm4sh_ext(atk);
    if (!e->xg_any) {
        e->xg_any = 1;
        e->xg_shield = shield;
        e->xg_move = hb->move;
        e->xg_instance = hb->instance;
        if (shield) e->xg_push_x = r->push_x;
    }
    if (r->hitlag > e->xg_hitlag) e->xg_hitlag = r->hitlag;
}

static bool xg_test_hurt(World *w, Entity *vic, const XHit *x, u32 hurt);

static bool xg_test_shield(World *w, Entity *vic, const XHit *x)
{
    // a counter has no shield: it takes the attack where its body is, as test_shield does for its own game's
    if (sm4sh_counter_status(w, vic) >= 0) {
        for (u32 k = 0; k < vic->hit.body.nhurt; k++)
            if (xg_test_hurt(w, vic, x, k)) return true;
        return false;
    }
    return hit_test_capsules(x->pos_prev, x->pos, x->radius, vic->hit.shield.pos, vic->hit.shield.pos, vic->hit.shield.radius);
}

static bool xg_test_hurt(World *w, Entity *vic, const XHit *x, u32 hurt)
{
    const Hurtbox *hu = &vic->hit.hurt[hurt];
    f32 r = hu->radius * sm4sh_fp(w, vic, SM4SH_FP_SIZE) * sm4sh_wide_hurt_mul(w, vic, hu);
    return hit_test_capsules(x->pos_prev, x->pos, x->radius, hu->wa, hu->wb, r);
}

// (the attacker's hitbox first, as test_clank takes the pair)
static bool xg_test_clank(World *w, const XHit *mine, const XHit *theirs)
{
    (void)w;
    return hit_test_capsules(theirs->pos_prev, theirs->pos, theirs->radius, mine->pos_prev, mine->pos, mine->radius);
}

// A hit (on_hurt) or a shield contact (on_shield) of hitbox x; another game's attacker is told the hitlag
// and push Smash 4 gives its own (resolve_attacker's).
static void xg_in(World *w, Entity *vic, const XHit *x, u8 kind, u32 hurt)
{
    Hitbox hb;
    sm4sh_xg_decode(x, &hb);
    Entity *atk = &w->entities[x->attacker];
    bool shield = kind == SM_XC_SHIELD;
    HitEvent *ev = hitlog_add(w, shield ? SM_HEV_SHIELD : SM_HEV_HIT, x->attacker, (s8)entity_index(w, vic));
    if (ev) {
        ev->hitbox = x->hitbox;
        if (!shield) {
            ev->other = (s8)hurt;
            ev->angle = x->angle;
            if (atk->kind == SM_KIND_ARTICLE && atk->game == SM_GAME_SM4SH) ev->game[S4_EV_ITEM] = (s32)atk->art.id + 1;   // (on_hurt's)
        }
        ev->damage = x->damage;
        ev->xg = x->self;
    }
    XHitResult r;
    memset(&r, 0, sizeof r);
    r.contact = shield ? SM_XC_SHIELD : SM_XC_HIT;
    r.record = shield ? SM_REC_SHIELD : SM_REC_HURT;
    r.counted = 1;
    r.dealt = (s32)x->damage;
    if (xg_cross(atk, vic)) {
        f32 dealt = x->damage;
        r.hitlag = (hb.flags & SM_HBF_NO_HITLAG) ? 0 : sm4sh_hitlag_frames(w, dealt, shield ? sm4sh_shield_hitlag_mul(hb.hitlag_mul) : hb.hitlag_mul * sm4sh_elec_mul(w, &hb));
        // (a counter's contact: no shield stop or push; the counter's stop goes back from the resolve, sm4sh_damage.c resolve_shield)
        if (shield && sm4sh_counter_ready(w, vic)) r.hitlag = 0;
        else if (shield) {
            f32 v = sm4sh_attacker_push(w, vic, dealt);
            bool left = atk->posture.pos.x * xg_unit_ratio(w, atk, vic) < vic->hit.shield.pos.x;
            r.push_x = left ? -v : v;   // away from the shield
        }
    }
    xg_back(w, x, &r);
}

// One side of a clank (sm4sh_on_clank's): its attacks end and it rebounds for the hitlag of the stronger of
// the two hitboxes; the pair's one event, the lower index first.
static void xg_clank(World *w, Entity *self, const XHit *mine, Entity *other, const XHit *theirs, bool tester)
{
    (void)tester;
    f32 d = theirs->priority > mine->priority ? theirs->priority : mine->priority;
    sm4sh_clank_side(w, self, d);
    s8 io = (s8)entity_index(w, other), is = (s8)entity_index(w, self);
    s8 lo = io < is ? io : is, hi = io < is ? is : io;
    for (u32 i = 0; i < w->hitlog.n; i++)
        if (w->hitlog.ev[i].kind == SM_HEV_CLANK && w->hitlog.ev[i].attacker == lo && w->hitlog.ev[i].victim == hi) return;
    HitEvent *ev = hitlog_add(w, SM_HEV_CLANK, lo, hi);
    if (ev) ev->hitbox = -1;
}

// StopModule's counters count down at the start of a tick and the tick one reaches 0 runs: H as they are.
static s32 xg_hitlag_left(const World *w, const Entity *e)
{
    (void)w;
    const Sm4shExt *x = sm4sh_cext(e);
    return x->stop_victim > x->stop_attack ? x->stop_victim : x->stop_attack;
}

// Another game's article turned by a Smash 4 reflector: its reflect status in resolve
// (sm4sh_weapon_reflector_resolve), as its own weapons' reflects.
static void xg_reflected(World *w, Entity *e, const XHit *h, bool absorbed)
{
    (void)w, (void)h;
    if (!absorbed) sm4sh_ext(e)->mw.reflected = 1;
}

// Held by another game's fighter (sm_xhit.h): only the captured motion runs (not Luma's: never captured).
static void xg_held(World *w, Entity *e) { sm4sh_motion_advance(w, e); }

// A runtime piece struck (sm_piece.h): the damage as sm4sh_xg_describe deals it (staling, freshness).
static f32 xg_piece_damage(World *w, const Entity *atk, u32 hb)
{
    XHit x;
    sm4sh_xg_describe(w, atk, &atk->hit.hb[hb], &x);
    return x.damage;
}

// --- hit sounds across games (crossgame.md §2.13; cosmetic) ---------------------------------------------------------
// Smash 4's and Ultimate's hit sound attributes (COLLISION_SOUND_ATTR_*: ult_audio.c kHitSe's rows, claim ult.audio.hit-se-table;
// Smash 4's numbering is taken to be the same, claim sm4sh.audio.hit-se) as the shared kinds: the common rows by name, a
// fighter's own rows by what they strike with (a sword, a hammer, a bat, a coin, a kick); the rest count as punches.
static u32 snd_out(u32 attr)
{
    switch (attr) {
    case 0x00: case 0x0A: case 0x0C: case 0x32: return SM_SK_NONE;
    case 0x02: case 0x3C: case 0x5C: case 0x66: case 0x71: case 0x80: case 0x8B: return SM_SK_KICK;
    case 0x03: case 0x0E: case 0x1D: case 0x1E: case 0x34: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
    case 0x4C: case 0x4D: case 0x61: case 0x63: case 0x6C: case 0x87: case 0x88: case 0x89: case 0x8A: return SM_SK_SLASH;
    case 0x04: case 0x1F: case 0x21: case 0x25: case 0x2F: case 0x53: case 0x54: return SM_SK_COIN;
    case 0x05: case 0x14: case 0x15: case 0x19: case 0x1A: case 0x22: case 0x3D: return SM_SK_BAT;
    case 0x06: return SM_SK_FAN;
    case 0x07: case 0x36: return SM_SK_ELECTRIC;
    case 0x08: case 0x20: case 0x24: case 0x2D: case 0x35: return SM_SK_FIRE;
    case 0x09: case 0x2A: return SM_SK_WATER;
    case 0x0B: return SM_SK_BOMB;
    case 0x0F: case 0x13: case 0x18: case 0x4F: case 0x51: case 0x60: case 0x74: return SM_SK_HEAVY;
    case 0x10: case 0x1C: return SM_SK_MAGIC;
    case 0x23: return SM_SK_ICE;
    default: return SM_SK_PUNCH;
    }
}
static u32 snd_in(u32 shared)
{
    switch (shared) {
    case SM_SK_KICK: return 0x02;
    case SM_SK_SLASH: return 0x03;
    case SM_SK_COIN: return 0x04;
    case SM_SK_BAT: return 0x05;
    case SM_SK_FAN: return 0x06;
    case SM_SK_ELECTRIC: return 0x07;
    case SM_SK_FIRE: return 0x08;
    case SM_SK_WATER: return 0x09;
    case SM_SK_BOMB: return 0x0B;
    case SM_SK_MAGIC: return 0x10;
    case SM_SK_HEAVY: return 0x01;
    case SM_SK_ICE: return 0x01;
    default: return 0x01;   // punch
    }
}

// Its own hitbox's sound (Hitbox.sound: level | type << 8; a fighter's or a weapon's, read off its entity this tick); a throw's
// hit (hitbox -1) has none here
static u32 snd_word(const Entity *atk, const XHit *h)
{
    return h->hitbox >= 0 && h->hitbox < SM_HITBOXES ? atk->hit.hb[h->hitbox].sound : 0;
}

static u32 xg_sound_kind(const World *w, const Entity *atk, const XHit *h)
{
    (void)w;
    u32 sw = snd_word(atk, h);
    return xsnd(snd_out((sw >> 8) & 0xFF), sw & 3);
}

static bool xg_play_hit(World *w, Entity *emitter, const Entity *atk, const XHit *h, bool native, u32 ks)
{
    Hitbox hb;
    memset(&hb, 0, sizeof hb);
    if (native) {
        hb.sound = snd_word(atk, h);
        if (!((hb.sound >> 8) & 0xFF)) return false;   // (no type: the game plays no hit sound)
    } else {
        sm4sh_sound_hitbox(&hb, (s32)xsnd_level(ks), (s32)snd_in(xsnd_kind(ks)));
    }
    sm4sh_sound_hit(w, emitter, atk, &hb);
    return true;
}

// the common bank's snd_se_common_Sousatu, as its ReboundStop plays it (claim sm4sh.audio.clank-se)
static void xg_play_clank(World *w, Entity *e, const XHit *mine, const XHit *theirs)
{
    (void)mine, (void)theirs;
    u32 ev[1] = { S4_COMMON_CLANK };
    sim_emit(w, e, S4_EV_COMMON_SE, ev, 1);
}

const XgRules kSm4shXgRules = {
    .sound_kind = xg_sound_kind,
    .play_hit = xg_play_hit,
    .play_clank = xg_play_clank,
    .piece_damage = xg_piece_damage,
    .clank_later_only = 0,
    .ledge_trump = 1,
    .grab_priority = SM_XG_GRAB_WINS,   // (the grab phase runs first; untraced)
    .articles = 1,
    .articles_loopback = 1,   // (its weapons meet its fighters through the core's detection: on_hurt / on_shield)
    .capturable = sm4sh_xg_capturable,
    .test_grab = sm4sh_xg_test_grab,
    .capture = sm4sh_xg_capture,
    .held = xg_held,
    .thrown = sm4sh_xg_thrown,
    .hold_anchor = sm4sh_xg_hold_anchor,
    .held_hit = sm4sh_xg_held_hit,
    .release = sm4sh_xg_release,
    .egg = sm4sh_xg_egg,
    .hold_point = sm4sh_xg_hold_point,
    .holding = sm4sh_xg_holding,
    .let_go = sm4sh_xg_let_go,
    .reflected = xg_reflected,
    .out = xg_out,
    .back = xg_back_hook,
    .test_shield = xg_test_shield,
    .test_hurt = xg_test_hurt,
    .test_clank = xg_test_clank,
    .in = xg_in,
    .clank = xg_clank,
    .ledge_held = sm4sh_ledge_held,
    .ledge_release = sm4sh_ledge_release,
    .jostle_box = sm4sh_xg_jostle_box,
    .hitlag_left = xg_hitlag_left,
};

const HitRules kSm4shHitRules = {
    .place = sm4sh_hit_place,
    .grab = sm4sh_grab_phase,
    .detect = detect,
    .resolve = { kSm4shResolve, S4_RESOLVE_STAGES },
    .late = sm4sh_hit_late,
};
