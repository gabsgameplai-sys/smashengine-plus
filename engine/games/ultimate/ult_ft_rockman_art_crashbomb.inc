// ult_ft_rockman_art_crashbomb.inc — wave 16c of the weapons (research/ultimate/status_interpreter.md section 32c); included by ult_ft_rockman_art.inc (its rc_* functions call the cb_* ones below for the kinds
// cb_kind() names).

// --- Mega Man's Crash Bomber (claims ult.rockman.crashbomb-*; sp_rockman_art 499 .. 664) ---------------------------------------------------------------------------------------------------------
// ref: lua2cpp_rockman rockman_crashbomb FLY (init: INT life = param life; speed param speed x lr on the NORMAL energy, accel 0; main: motion "fly"; loop: life counts down, out = removed),
// STICK (init: life = explode_frame; main: motion "stick"; loop: life counts down a record, 0 -> EXPLODE), EXPLODE (main: remove_model_constraint, life = explode_life, motion "explode"; loop: life
// counts down, 0 -> removed). The scripts (rockman.acmd, agent rockman_crashbomb): game_fly (a capsule then a sphere of 1.2, damage 0, angle 361, bkb 5), game_stick (a search), game_explode (19
// records of a pull box of 7.0, then the 4.0 box of 10.0) and one that hides the model.
// The STICK is the game's own model constraint: the hit fighter's joint carries the bomb (its place is the joint's matrix applied to a fixed offset, read off sp_rockman_art 523 .. 643 to 4e-4 over 36
// records of the same wait motion and its z by the explosion's 0.9708 against 0.9745: the joint is the hurtbox 11's, Fox's waist; claim ult.rockman.crashbomb-joint). The game keeps no stick point
// we could read: the offset is the hurtbox's axis at 0.572 of its length plus (-0.7029, 0.3008) across it in the joint's frame (the fit of the one hit; ult.rockman.crashbomb-point, Tier 4).
enum { CB_FLY = 0, CB_STICK = 1, CB_EXPLODE = 2 };
#define CB_VIC(a) ((a)->pkw[0])    // the victim fighter's entity index (-1: none)
#define CB_BONE(a) ((a)->pkw[1])   // its joint
#define CB_OFF(a, k) ((a)->pkf[k])  // the offset in the joint's frame (matrix units)
#define CB_T0 0.5720F
#define CB_FWD 13.8843F   // made this far in front of Mega Man's place and 7.3526 up (sp_rockman_art 499: the first record, speed 2.4 and not yet moved)
#define CB_UP 7.3526F

static bool cb_kind(s32 kind) { return kind == ULT_WK_ROCKMAN_CRASHBOMB; }

static void cb_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    hitbox_clear_all(&e->hit);
    if (status == CB_FLY) {
        xart_motion(w, e, "fly", "game_fly");
    } else if (status == CB_STICK) {
        a->init_life = a->life = (s32)ult_vl(w, e, "param_crashbomb", "explode_frame");
        a->speed[0] = a->speed[1] = 0.0F;
        xart_motion(w, e, "stick", "game_stick");
    } else {
        a->init_life = a->life = (s32)ult_vl(w, e, "param_crashbomb", "explode_life");
        xart_motion(w, e, "explode", "game_explode");
        a->visible = 0;
    }
    e->art.life = (f32)a->life;
}

static void cb_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    f32 sp[5];
    if (oracle(w, owner, "item.spawn", sp, sizeof sp)) e->posture.pos = e->posture.pos_prev = v3(sp[0], sp[1], sp[4]);
    else e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * CB_FWD, owner->posture.pos.y + CB_UP, 0.0F);
    e->posture.facing = owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;   // (made in the fighter's update and listed in its record)
    a->init_life = a->life = (s32)ult_vl(w, e, "param_crashbomb", "life");
    e->art.life = (f32)a->life;
    a->speed[0] = lr * ult_vl(w, e, "param_crashbomb", "speed");
    a->speed[1] = 0.0F;
    CB_VIC(a) = -1;
    e->situation = SM_AIR;
    set_status(w, e, CB_FLY);
}

// The bomb's place on the victim's joint now
static bool cb_follow(World *w, Entity *e, Vec3 *out)
{
    UltArticle *a = ult_art(e);
    Entity *v = CB_VIC(a) >= 0 && CB_VIC(a) < w->nentities ? &w->entities[CB_VIC(a)] : NULL;
    if (!v || v->kind != SM_KIND_FIGHTER) return false;
    Mat43 m[SM_MAX_BONES];
    u32 n = ult_pose_world(w, v, m);
    if (CB_BONE(a) < 0 || (u32)CB_BONE(a) >= n) return false;
    *out = mat43_apply(&m[CB_BONE(a)], v3(CB_OFF(a, 0), CB_OFF(a, 1), CB_OFF(a, 2)));
    return true;
}

static void cb_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    a->life--;
    e->art.life = (f32)a->life;
    if (a->status == CB_FLY && was < 1.0F && a->frame >= 1.0F) hitbox_clear_all(&e->hit);   // (the script's second ATTACK makes a new box: the sphere shows its place as its previous one, sp_rockman_art 500)
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (a->status == CB_EXPLODE) {   // (the pull box's rehit 5: it hits again every five records; the last box (rehit 0) takes over the record's count, which lapses on the fifth: the hit at 663)
        Hitbox *h0 = &e->hit.hb[0];
        u8 keep = h0->rehit;
        if (!h0->rehit) h0->rehit = 1;
        hitbox_tick_records(&e->hit);
        h0->rehit = keep;
    }
    if (a->status == CB_STICK) {
        if (a->life <= 0) set_status(w, e, CB_EXPLODE);
    } else if (a->life <= 0) {
        remove_weapon(w, e);
    }
}

static void cb_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == CB_FLY) {
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    Vec3 p;
    if (a->status == CB_STICK && cb_follow(w, e, &p)) { e->posture.pos = v3(p.x, p.y, 0.0F); a->pkw[2] = 0; }   // (the record shows the stuck bomb at z 0)
    else if (a->status == CB_EXPLODE && a->pkw[2] == 0 && cb_follow(w, e, &p)) { e->posture.pos = p; a->pkw[2] = 1; }   // (the constraint's last step: the explosion stands at the joint's place, z included)
}

// The hurtbox the bomb sticks to. The game's set_nearest on the box is a choice among fighters, so the joint is the hit's own hurtbox, and the game's pick for Fox in sp_rockman_art 523 is his 11 (the
// body: 3.0 off at the axis, bone 18) where the lowest overlapping index is the hip's 0 (marginal: 3.17 of 3.2) and the nearest is the arm's 9 (1.43): the highest-indexed hurtbox the sphere
// overlaps names it in that one sample (claim ult.rockman.crashbomb-joint, Tier 4: the sim's hit loop names another, ult.hit.hurtbox-pick)
// The penetration of the bomb's sphere into hurtbox i's capsule (radius with the joint's whole scale, claim ult.hit.hurtbox-bone-scale): positive when they overlap
static f32 cb_pen(const Entity *v, Vec3 p, f32 radius, u32 i)
{
    const Hurtbox *h = &v->hit.hurt[i];
    f32 abx = h->wb.x - h->wa.x, aby = h->wb.y - h->wa.y, abz = h->wb.z - h->wa.z;
    f32 apx = p.x - h->wa.x, apy = p.y - h->wa.y, apz = p.z - h->wa.z;
    f32 den = abx * abx + aby * aby + abz * abz, t = den > 0.0F ? (apx * abx + apy * aby + apz * abz) / den : 0.0F;
    t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
    f32 dx = apx - t * abx, dy = apy - t * aby, dz = apz - t * abz;
    return h->radius * (h->pwa.x > 0.0F ? h->pwa.x : 1.0F) + radius - sm_sqrtf(dx * dx + dy * dy + dz * dz);
}

// The hurtbox the bomb sticks to: the highest-indexed one the sphere overlaps, the radius with the joint's whole scale (sp_rockman_art 523: Fox's 11, which overlaps by 0.07 beside the arm's 9 at
// 1.0; _dash 3 of {2, 3}, _walkb 12). The recorded crouch (2 of {2, 3}, where the deepest penetration, 1.6 against 0.44, would be right and the idle's would not) is the one pick this does not name
// (claim ult.rockman.crashbomb-offsets). The sweep's pair stands in when the plain overlap finds none
static s32 cb_pick(const Entity *v, Vec3 p, f32 radius)
{
    s32 best = -1;
    for (u32 i = 0; i < v->hit.body.nhurt && i < SM_HURTBOXES; i++)
        if (cb_pen(v, p, radius, i) > 0.0F) best = (s32)i;
    return best;
}

// A fighter the box touched: the bomb sticks to the nearest hurtbox's joint
static void cb_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != CB_FLY || !(e->art.outcome & SM_AOUT_HIT)) return;
    if (a->hit_victim < 0 || a->hit_victim >= w->nentities) return;
    Entity *v = &w->entities[a->hit_victim];
    if (v->kind != SM_KIND_FIGHTER) return;
    const UltChar *c = ult_char(w, v);
    s32 hi = cb_pick(v, e->posture.pos, e->hit.hb[0].radius);
    if (hi < 0) hi = a->hit_hurt;   // (the sweep's pair when the plain overlap finds none: sp_rockman_cb_air2 524, 0.046 short)
    if (hi < 0 || (u32)hi >= c->nhurt) return;
    const UltHurtDef *h = &c->hurt[hi];
    CB_VIC(a) = a->hit_victim;
    CB_BONE(a) = h->bone;
    // the stick point is the fighter's virtual hit node of the hurtbox's number (vl.prc virtual_node_data_hit: "virtualhit<N>", a joint and an offset in its matrix frame; the four
    // exact samples of 34c were rows 11, 1, 2 and 12 of Fox's table; claim ult.rockman.crashbomb-offsets)
    char vn[24];
    snprintf(vn, sizeof vn, "virtualhit%d", (int)hi);
    const struct UltVHit *vh = NULL;
    for (u32 k = 0; k < c->nvhit; k++)
        if (c->vhit[k].node == ult_hash40(vn) && c->vhit[k].bone >= 0) vh = &c->vhit[k];
    if (vh) {
        CB_BONE(a) = vh->bone;
        CB_OFF(a, 0) = vh->off.x, CB_OFF(a, 1) = vh->off.y, CB_OFF(a, 2) = vh->off.z;
    } else {   // (no node table: the fit of the one hit of sp_rockman_art, the hurtbox's axis at 0.572 plus an offset across it)
        CB_OFF(a, 0) = h->a.x + CB_T0 * (h->b.x - h->a.x);
        CB_OFF(a, 1) = h->a.y + CB_T0 * (h->b.y - h->a.y) - 0.7029F;
        CB_OFF(a, 2) = h->a.z + CB_T0 * (h->b.z - h->a.z) + 0.3008F;
    }
    set_status(w, e, CB_STICK);
    Vec3 p;
    if (cb_follow(w, e, &p)) e->posture.pos = v3(p.x, p.y, 0.0F);
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
}

#include "ult_ft_rockman_art_leafshield.inc"   // (the Leaf Shield, lf_*)
