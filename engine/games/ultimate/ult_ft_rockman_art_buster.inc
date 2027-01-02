// ult_ft_rockman_art_buster.inc — Mega Man's Rock Buster and the changing model of his buster arm (research/ultimate/status_interpreter.md section 64b). Included by ult_article.c
// after ult_ft_mewtwo_art.inc; the sbit_* functions of ult_ft_rosetta_art.inc hand the two kinds to the rb_* and rba_* functions below.
//
// Rock Buster (claims ult.rockman.buster-flight and -muzzle, read off sp_rockman_nrm_jab / _ftilt / _nair): the normals' game scripts (jab, forward tilt, neutral air; a frame 2 `generate_article_enable(ROCKBUSTER)` then the
// ROCKBUSTER_SHOOT flag) make it; it stands at the muzzle joint (the child of the buster hand's joint, 0x5eb263e0d) in the pose of the record of the generate, flies param_rockbuster speed (2.5) along the
// facing for life (24) records and is gone at a hit; its box is the agent's game script (0x0cdfb37cfb: damage 2.0, size 3.3, 2.2 from its frame 4, 1.8 from 8). It has a hit on its own record (the jab's first
// hit is 3.78 = the fighter's 1.0 and the buster's 2.0 at 1.26 each).
//
// The arm (claim ult.rockman.arm-article): Mega Man's C++ shows the buster arm's change of form (ARMFORM_HAND -> ROCKBUSTER over 5 frames) as an article, 6 records of the motion 0x11c8c7c2d0 (30 frames, 6 a
// record), placed at the buster hand's joint (0x461fccbdd); the form's return through WASTEHEAT (up and down smash, ARMFORM_WASTEHEAT at the end of the motion) is the motion 0xaff85fe2c, 36 records at one a
// record. The expression scripts' notify_event_msc_cmd(0x1f5b14bb65, ARM, FORM, frames) is the cue for the left arm (the buster's, ARM 0); the shoot statuses (483 .. 489) put the buster on as well (the forward tilt
// begins in 484 six records before its script asks). The form lives in the instance flag 0x200000EB and the heat's end in the instance int 0x100000C4 (Mega Man's own lua ends at 0x200000EA / 0x100000C3).
#define RB_MUZZLE 0x5eb263e0dULL   // the joint a Rock Buster leaves from (a child of the buster hand)
#define RB_HAND 0x461fccbddULL     // the buster hand's joint, where the arm article stands
#define RB_FORM_FLAG 0x200000EBu
#define RB_HEAT_INT 0x100000C4u
#define RB_COUNT_INT 0x100000C5u

static const char kRbAgent[] = "rockman_rockbuster";

static bool rb_kind(s32 kind) { return kind == ULT_WK_ROCKMAN_ROCKBUSTER || kind == ULT_WK_ROCKMAN_CHARGESHOT; }
#define CS_AHEAD 8.0F   // the Charge Shot leaves this far ahead of the muzzle joint (fitted, claim ult.rockman.chargeshot: the probe does not list the shot, only its hits)
#define CS_SCALE(a) ((a)->pkf[2])   // the Charge Shot's scale (param_chargeshot scale_min .. scale_max by the charge)
static bool rba_kind(s32 kind) { return kind == ULT_WK_ROCKMAN_ARM; }

static void rb_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->air = 1;
    e->situation = SM_AIR;
    f32 lr = (f32)owner->posture.facing;
    Vec3 mj = owner->posture.pos;
    (void)ult_joint_world(w, owner, RB_MUZZLE, &mj);
    e->posture.pos = e->posture.pos_prev = v3(mj.x, mj.y, 0.0F);
    a->pkf[0] = owner->posture.pos.x;   // (the fighter's place now: the collide phase brings the shot to the pose after that tick's move)
    a->pkf[1] = owner->posture.pos.y;
    e->posture.facing = owner->posture.facing;
    // the id is the count of the shots that lived to a second record (sp_rockman_nrm_jab: the shot that hit on its own record, 438, took none; the next two are 0 and 1): taken back here, counted in rb_act
    ult_world(w)->items_spawned--;
    e->art.id = ult_world(w)->items_spawned;
    a->pkw[1] = 0;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
    f32 spd = ult_vl(w, owner, d->params, "speed");
    if (d->kind == ULT_WK_ROCKMAN_CHARGESHOT) {
        // The Charge Shot (claim ult.rockman.chargeshot): the charge is the forward smash's, read back off the status's power multiplier (1 + (attack_s4_smash_hold_attack_up - 1)
        // x held / attack_s4_hold_frame, ult_game.c), which its hit takes as well: 11.5 x 1.26 = 14.49 tapped, x 1.065 held 13 frames, x 1.3 at the full 60 (the Eden recordings
        // of 2026-12-19, sp_rockman_fsmash_*). Its life, speed and size run from the params' min to max by the same ratio.
        const f32 up = ult_fp(w, owner, "attack_s4_smash_hold_attack_up") - 1.0F, pm = ult_cext(owner)->power_mul;
        f32 t = up > 0.0F && pm > 1.0F ? (pm - 1.0F) / up : 0.0F;
        t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
        const f32 l0 = ult_vl(w, owner, d->params, "life_min"), l1 = ult_vl(w, owner, d->params, "life_max");
        a->init_life = a->life = (s32)(l0 + (l1 - l0) * t + 0.5F);
        spd = ult_vl(w, owner, d->params, "speed_min") + (ult_vl(w, owner, d->params, "speed_max") - ult_vl(w, owner, d->params, "speed_min")) * t;
        CS_SCALE(a) = ult_vl(w, owner, d->params, "scale_min") + (ult_vl(w, owner, d->params, "scale_max") - ult_vl(w, owner, d->params, "scale_min")) * t;
        e->posture.scale = CS_SCALE(a);
        if (pm > 0.0F) a->power_mul = pm;
    }
    e->art.life = (f32)a->life;
    a->speed[0] = lr * spd;
    a->speed[1] = 0.0F;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
    set_status(w, e, 0);
}

static void rb_sizes(Entity *e)   // (the Charge Shot's box grows with its scale: game_regular's one ATTACK, made with the motion)
{
    const f32 k = ult_art(e)->pkf[2];
    if (e->art.kind != ULT_WK_ROCKMAN_CHARGESHOT || !(k > 0.0F)) return;
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].radius *= k;
}
static void rb_status(World *w, Entity *e)
{
    ult_article_motion(w, e, e->art.kind == ULT_WK_ROCKMAN_CHARGESHOT ? "rockman_chargeshot" : kRbAgent, 0x0cdfb37cfbULL);
    rb_sizes(e);
    // its motion, for its effect script effect_regular (the shot's ball on its top node) and its sound script sound_regular (the Rock Buster's shot sound: PT1231b,
    // claim ult.rockman.buster-sound; the game's trace has the motion "regular" for both weapons); the box is the game script's, already running
    ult_art(e)->motion = ult_hash40("regular");
}

static void rb_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) { script_step(w, e, &e->scripts[0], 0.0F, 0.0F); return; }   // (its box stands in the record of its generate)
    if (!a->pkw[1]) { a->pkw[1] = 1; e->art.id = ult_world(w)->items_spawned++; }
    f32 was = a->frame;
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, was);
    a->life--;
    e->art.life = (f32)a->life;
    if (a->life <= 0) remove_weapon(w, e);
}

static void rb_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    e->posture.pos.x += a->speed[0];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
}

static void rb_hit(World *w, Entity *e)
{
    if (ult_art(e)->hit_victim >= 0 || (e->art.outcome & (SM_AOUT_HIT | SM_AOUT_SHIELD))) remove_weapon(w, e);
}

// the tick it is made: the muzzle's pose is the one after the fighter's move
static void rb_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born != w->tick) return;
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own) return;
    Vec3 mj = own->posture.pos;
    if (ult_joint_world(w, own, RB_MUZZLE, &mj)) e->posture.pos = v3(mj.x, mj.y, 0.0F);
    else e->posture.pos = v3(e->posture.pos.x + own->posture.pos.x - a->pkf[0], e->posture.pos.y + own->posture.pos.y - a->pkf[1], 0.0F);
    if (e->art.kind == ULT_WK_ROCKMAN_CHARGESHOT) e->posture.pos.x += (f32)e->posture.facing * CS_AHEAD;   // (fitted: the game's hits land at 387 / 399 / 447 of sp_rockman_fsmash_tap / _hold20 / _full with it, 4 / 4 / 2 ticks later without; Tier 4)
    e->posture.pos_prev = e->posture.pos;
}

// --- the arm ---------------------------------------------------------------------------------------------------------------

static void rba_place(World *w, Entity *e)
{
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own) return;
    Vec3 hj = own->posture.pos;
    (void)ult_joint_world(w, own, RB_HAND, &hj);
    e->posture.pos = e->posture.pos_prev = v3(hj.x, hj.y, 0.0F);
}

// kind 0: the change to the buster (motion 0x11c8c7c2d0, 6 a record, 6 records); kind 1: the heat's venting (motion 0xaff85fe2c, 1 a record, 36 records)
static void rba_make(World *w, Entity *owner, s32 kind)
{
    const UltWeaponDef *d = weapon_def(ULT_WK_ROCKMAN_ARM);
    if (!d) return;
    Entity *e = article_spawn(w, entity_game(w, owner), owner, d->kind, 0, d->flags);
    if (!e) return;
    UltExt *ox = ult_ext(owner);
    s32 n = 0;
    (void)ult_wk_get_int(ox, RB_COUNT_INT, &n);
    (void)ult_wk_set_int(ox, RB_COUNT_INT, n + 1);
    e->art.id = (u32)(1001 + n);
    e->fighter.chr = owner->fighter.chr;
    e->fighter.port = -1;
    UltArticle *a = ult_art(e);
    a->hit_victim = a->shield_victim = a->clank_other = -1;
    a->power_mul = a->speed_mul = 1.0F;
    a->visible = 1;
    a->rate = kind ? 1.0F : 6.0F;
    a->pkw[0] = kind;
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->frame = 0.0F;
    a->motion = kind ? 0xaff85fe2cULL : 0x11c8c7c2d0ULL;
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    e->posture.facing = 0;
    e->situation = SM_GROUND;
    rba_place(w, e);
    a->status = 0;
}

static void rba_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    a->frame += a->rate;
    if (a->frame > (a->pkw[0] ? 35.0F : 30.0F)) remove_weapon(w, e);
}

static void rba_collide(World *w, Entity *e)
{
    if (ult_art(e)->ended) return;
    if (!world_entity(w, e->art.spawner)) { remove_weapon(w, e); return; }
    rba_place(w, e);
}

// The left arm's form change from an expression script (ARMFORM_HAND 0, ROCKBUSTER 1, WASTEHEAT 3).
void ult_rb_arm_notify(World *w, Entity *owner, u32 arm, u32 form, u32 frames)
{
    (void)frames;
    if (owner->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, owner)->base.name, "rockman")) return;
    if (form == 3 && arm <= 1) {
        // the heat vents: each arm's notify asks ROCKMAN_RADIATION (the steam) following that arm's joint, the left one turned 180 degrees about x (the fxsweep log:
        // req_follow on arml (180, 0, 0) and armr (0, 0, 0) on the up and down smashes' WASTEHEAT frame, 1281 / 1423; PT1231b, claim ult.rockman.wasteheat-steam)
        static const f32 z3[3] = { 0.0F, 0.0F, 0.0F }, r180[3] = { 180.0F, 0.0F, 0.0F };
        ult_fxreq_emit(w, owner, UFX_REQ, UFX_F_FOLLOW, ult_hash40("rockman_radiation"), ult_hash40(arm == 0 ? "arml" : "armr"), z3, arm == 0 ? r180 : z3, 1.0F);
    }
    if (arm != 0) return;
    UltExt *ox = ult_ext(owner);
    bool buster = false;
    (void)ult_wk_get_flag(ox, RB_FORM_FLAG, &buster);
    s32 heat = 0;
    (void)ult_wk_get_int(ox, RB_HEAT_INT, &heat);
    if (form == 1) {
        if (buster) return;
        (void)ult_wk_set_flag(ox, RB_FORM_FLAG, true);
        if ((s32)w->tick < heat) return;   // (the arm still vents: it takes the buster's form without the change)
        rba_make(w, owner, 0);
    } else if (form == 3) {
        if (!buster) return;
        (void)ult_wk_set_flag(ox, RB_FORM_FLAG, false);
        (void)ult_wk_set_int(ox, RB_HEAT_INT, (s32)w->tick + 120);
        rba_make(w, owner, 1);
    } else if (form == 0) {
        (void)ult_wk_set_flag(ox, RB_FORM_FLAG, false);
    }
}

// the shoot statuses (ROCKBUSTER_SHOOT_WAIT .. _LANDING) have the buster on from their first record
void ult_rb_fighter_status(World *w, Entity *owner, s32 status)
{
    if (status < 483 || status > 489) return;
    ult_rb_arm_notify(w, owner, 0, 1, 5);
}
