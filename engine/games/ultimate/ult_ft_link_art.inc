// ult_ft_link_art.inc — Link's sword beam (research/ultimate/status_interpreter.md section 66c). Included by ult_article.c after ult_ft_rockman_art_buster.inc; the sbit_* functions of
// ult_ft_rosetta_art.inc hand the kind to the lsb_* functions below.
//
// Sword beam (claim ult.w48f.link-swordbeam, read off sp_link_nrm_fsmash and the agent's statuses lua2cpp_link link_swordbeam FLY / HIT / VANISH): the forward smash's script makes it at 0 percent (damage <= 0,
// claim ult.w48f.acmd-damage-cond). It stands 11 ahead of the fighter and 6 up in the record of the generate (the fighter's place after that tick's move), with the motion "fly"; FLY's init takes the
// charge rate r (the work float SWORDBEAM_IW_FLOAT_CHARGE_RATE; 0 for an uncharged smash) and lerps param_swordbeam min_life .. max_life (the life), min_speed_x .. max_speed_x (the speed along the facing),
// min_power .. max_power (Attack.set_power) and min_scale .. max_scale (the scale) by it; the accel is -deccel_x on the x axis whichever way it faces (it speeds a leftward beam up). Its life counts down from
// the second record; at 0 it goes to VANISH, and a hit (the work flag HIT, set by the hit of the record before) goes to HIT. HIT and VANISH are one motion of two frames: the weapon notifies its removal once
// the status frame is above 1 (two records in the new status, gone the record after). The hit's own record lists it with its box and the hit (the percent rises in it). The stage touch of the FLY loop
// (GroundModule::is_touch) is not modelled: its collision rhombus is unread.
#define LSB_VANISH_FRAME pkw[0]  // the frames spent in HIT / VANISH
#define LSB_HIT_PENDING pkw[2]   // 1: the HIT status was entered this record and the flight's accel is still due once
#define LSB_HIT_CODE pkw[1]      // the status number of HIT (the lua constant)
#define LSB_OFFSET_X 11.0F       // the place it stands at, from the fighter (read off the trace: -32.336 -> -43.336 facing left, 0.01 -> 6.01)
#define LSB_OFFSET_Y 6.0F
#define LSB_Z 0.4F               // its z in the record (read off the trace: items.0.pos 0.4)
#define LSB_Z_CHARGED 0.3F       // and at any charge (sp_link_w51b_fsmash_c30 / _c60: 0.3 at the rates 0.35 and 1; claim ult.w51b.beam-charge)

static bool lsb_kind(s32 kind) { return kind == ULT_WK_LINK_SWORDBEAM; }

static f32 lsb_lerp(f32 a, f32 b, f32 t) { return a * (1.0F - t) + b * t; }   // (this form: the game's 7.7999997 at the rate 0.35, sp_link_w51b_fsmash_c30)

// the smash's charge rate (the work float a weapon's FLY init reads, SWORDBEAM_IW_FLOAT_CHARGE_RATE): the fraction of the hold the fighter spent, which also sets its own box's power
// (1 + up x rate): read back from the status's power multiplier (claim ult.w51b.beam-charge; each smash names its own "attack_*4_smash_hold_attack_up")
static f32 smash_charge_rate(World *w, Entity *owner)
{
    const s32 st = ult_cext(owner)->status;
    const char *up = st == UST_ATTACK_S4 ? "attack_s4_smash_hold_attack_up" : st == UST_ATTACK_HI4 ? "attack_hi4_smash_hold_attack_up" : st == UST_ATTACK_LW4 ? "attack_lw4_smash_hold_attack_up" : NULL;
    if (!up) return 0.0F;
    const f32 pm = ult_cext(owner)->power_mul, d = ult_fp(w, owner, up) - 1.0F;
    if (pm <= 1.0F || d <= 0.0F) return 0.0F;
    const f32 r = (pm - 1.0F) / d;
    return r > 1.0F ? 1.0F : r;
}

static s32 lsb_status_code(const char *name, s32 fallback)
{
    bool ok = false;
    u32 v = ult_lua_cval(name, &ok);
    return ok ? (s32)v : fallback;
}

static void lsb_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->air = 1;
    e->situation = SM_AIR;
    f32 lr = (f32)owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * LSB_OFFSET_X, owner->posture.pos.y + LSB_OFFSET_Y, LSB_Z);
    e->posture.facing = owner->posture.facing;
    const f32 r = smash_charge_rate(w, owner);   // the charge rate (claim ult.w51b.beam-charge)
    a->init_life = a->life = (s32)lsb_lerp(ult_vl(w, owner, d->params, "min_life"), ult_vl(w, owner, d->params, "max_life"), r);
    e->art.life = (f32)a->life;
    a->speed[0] = lr * lsb_lerp(ult_vl(w, owner, d->params, "min_speed_x"), ult_vl(w, owner, d->params, "max_speed_x"), r);
    a->speed[1] = 0.0F;
    a->lerp = ult_vl(w, owner, d->params, "deccel_x");
    a->pkf[2] = lsb_lerp(ult_vl(w, owner, d->params, "min_scale"), ult_vl(w, owner, d->params, "max_scale"), r);
    a->pkf[3] = r > 0.0F ? LSB_Z_CHARGED : LSB_Z;
    a->pkf[4] = lsb_lerp(ult_vl(w, owner, d->params, "min_power"), ult_vl(w, owner, d->params, "max_power"), r);   // Attack.set_power: the box's damage (ult_article_place sets it on the new box)
    a->LSB_VANISH_FRAME = 0;
    a->LSB_HIT_PENDING = 0;
    a->LSB_HIT_CODE = lsb_status_code("WEAPON_LINK_SWORDBEAM_STATUS_KIND_HIT", 2);
    e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
    set_status(w, e, 0);
}

static void lsb_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (status == 0) { change_motion(w, e, "fly"); return; }
    hitbox_clear_all(&e->hit);   // (HIT and VANISH carry no box)
    change_motion(w, e, status == a->LSB_HIT_CODE ? "hit" : "vanish");
}

static void lsb_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) { script_step(w, e, &e->scripts[0], 0.0F, 0.0F); return; }   // (its box stands in the record of its generate)
    f32 was = a->frame;
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (a->status == 0) {
        a->life--;
        e->art.life = (f32)a->life;
        if (a->life <= 0) { a->LSB_HIT_PENDING = 0; a->LSB_VANISH_FRAME = 0, set_status(w, e, lsb_status_code("WEAPON_LINK_SWORDBEAM_STATUS_KIND_VANISH", 1)); }
        else if (a->touched_hit) { a->LSB_HIT_PENDING = 1; a->LSB_VANISH_FRAME = 0; set_status(w, e, a->LSB_HIT_CODE); }
    } else {
        a->LSB_VANISH_FRAME++;
        if (a->LSB_VANISH_FRAME > 1) remove_weapon(w, e);
    }
}

static void lsb_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    if (a->status == 0 || a->LSB_HIT_PENDING) {
        a->speed[0] -= a->lerp;
        a->LSB_HIT_PENDING = 0;
    }
    e->posture.pos.x += a->speed[0];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
}

static void lsb_hit(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    if (a->status == 0 && (a->hit_victim >= 0 || (e->art.outcome & (SM_AOUT_HIT | SM_AOUT_SHIELD)))) a->touched_hit = 1;
}

// the tick it is made: the beam's place is the one after the fighter's move
static void lsb_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born != w->tick) return;
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own) return;
    e->posture.pos = v3(own->posture.pos.x + (f32)own->posture.facing * LSB_OFFSET_X, own->posture.pos.y + LSB_OFFSET_Y, a->pkf[3]);
    e->posture.pos_prev = e->posture.pos;
}
