// ult_ft_diddy_art_peanut.inc — Diddy Kong's peanut (included by ult_article_tier4.inc).
// ref: sp_diddy_art / sp_diddy_away (ITEM_KIND_DIDDYPEANUTS 0x77: native code, its scripts are not in the extract; the numbers are the trace's). Made by game_specialnshoot's frame 3
// (ArticleModule::generate_article ITEM_PEANUTS) 14.698 forward and 7.1749 up of Diddy, at param_special_n charge_start_spd_x / _ang (charge 0: 1.5 at 35 degrees up; the charge ratio is a guess:
// untraced). FLY: x braked 0.0025 a tick toward zero, gravity 0.04, the capsule (0, 1.9) .. (0, -1.1) from the item's centre turning 18.5935 - 0.02 n degrees on the n-th update (counter-clockwise
// when it flies left), 2.4 wide, 3.0 damage, angle 70, kbg 70, bkb 40, hitlag 0.2, no staling and a power of 1.5621 (the hit dealt 5.6236 = 3 x 1.2 x 1.5621). A fighter's hit: HIT (65), x at -0.1 of the speed
// it had, y at 1.018, no hitbox; HIT ends when the motion reaches frame 60 (VANISH 7 for a record, END 6 the next, gone the one after). The stage (a floor 0.9 under its centre): STAGE (66), the record
// shows the clamped place and the old speed; the next update bounces it (x at 0.2, y at 0.5, only x moves that record), then it flies on; the next touch is VANISH, whose next record is END after one
// more bounce step. Claims ult.diddy.peanut-*.
#define PN_ANG(a) ((a)->pkf[0])      // the capsule's turn in degrees
#define PN_BOUNCE(a) ((a)->pkw[1])   // a floor touch last record: the bounce comes first this update
#define PN_BLOW(a) ((a)->pkf[1])     // the owner's recoil (stop speed x) to give on the first update
#define PN_LIFE(a) ((a)->pkf[2])     // the motion frame its HIT ends at: 18 frames after the hit (claim ult.diddy.peanut-hit-life)
#define PN_RADIUS 0.9F              // its floor contact: 0.9 over the line (0.9102595 over a floor at 0.0002595 + the 0.01 skin)

static void pn_end2(const Entity *e, Vec3 *out)
{
    const UltArticle *a = ult_cart(e);
    f32 sn, cs;
    ult_sincos(PN_ANG(a) * (ULT_PI / 180.0F), &sn, &cs);
    *out = v3(e->posture.pos.x + 1.1F * sn, e->posture.pos.y - 1.1F * cs, e->posture.pos.z);
}

static void pn_place_hb(Entity *e, u32 slot, Vec3 *p)
{
    const UltArticle *a = ult_cart(e);
    f32 sn, cs;
    ult_sincos(PN_ANG(a) * (ULT_PI / 180.0F), &sn, &cs);
    *p = e->hit.hb[slot].shape == SM_SHAPE_CAPSULE ? v3(e->posture.pos.x - 1.9F * sn, e->posture.pos.y + 1.9F * cs, e->posture.pos.z) : e->posture.pos;
}

// The hit's damage rises with the peanut's speed: raw damage 2.6 + 1.5 |v| for the box's 3 (x the 1.2 of the status), so the power multiplier is (2.6 + 1.5 |v|) / 3 (claim
// ult.diddy.peanut-damage: 5.82 at |v| 1.5 (sp_diddy_n_hit 390), 5.6236 at 1.3909 (sp_diddy_art 398), 11.2206 at 4.5 (sp_diddy_n_charge 715); fitted to those three, the item's own code is not read)
static f32 pn_power(const UltArticle *a) { return (2.6F + 1.5F * sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1])) / 3.0F; }

static void pn_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing, sn, cs, ch = 0.0F;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    (void)ult_wk_get_float(ult_cext(owner), 0x1000007u, &ch);   // FIGHTER_DIDDY_STATUS_SPECIAL_N_FLOAT_CHARGE (frames)
    // FITTED (claim ult.diddy.peanut-charge): a 60-tick hold (the counter at 30 when the shot is made, the status in its full-charge part) throws at 3 degrees and 4.5326, not at the
    // params' end speed 3: the speed runs 1.5 + 3.0326 ch; the counter's span is 30 (sp_diddy_n_charge 703); the middle of the range is untraced
    // the shot pushes its owner back along the stop energy by special_n_blow_back_mul x the charge counter, 0.03 x 30 = 0.9 for the full charge, worn off by the ground brake (sp_diddy_n_charge
    // 703 .. 712; claim ult.diddy.peanut-blow-back); the tap's counter is 0
    PN_BLOW(a) = ch > 0.0F ? -lr * ult_vl(w, owner, d->params, "special_n_blow_back_mul") * ch : 0.0F;   // (set on the shot's first update: the owner's energies have stepped by then)
    ch = ch / 30.0F;
    if (ch > 1.0F) ch = 1.0F;
    f32 a0 = ult_vl(w, owner, d->params, "special_n_charge_start_ang"), a1 = ult_vl(w, owner, d->params, "special_n_charge_end_ang");
    f32 s0 = ult_vl(w, owner, d->params, "special_n_charge_start_spd_x"), s1 = ult_vl(w, owner, d->params, "special_n_charge_end_spd_x");
    ult_sincos((a0 + (a1 - a0) * ch) * (ULT_PI / 180.0F), &sn, &cs);
    f32 sp = s0 + (s1 + 1.5326F - s0) * ch;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 14.69786F, owner->posture.pos.y + 7.1748768F, 0.0F);
    e->posture.facing = owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    a->speed[0] = lr * sp * cs;
    a->speed[1] = sp * sn;
    PN_ANG(a) = 0.0F;
    PN_BOUNCE(a) = 0;
    e->situation = SM_AIR;
    // the hitbox: a sphere on the record of the generate, the capsule from the next update
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = 3.0F, hb->angle = 70, hb->kbg = 70.0F, hb->bkb = 40.0F, hb->wkb = 0.0F, hb->radius = 2.4F;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = 0.2F, hb->sdi_mul = 1.0F;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->move = -1;
    hb->instance = 0;
    a->hb_attr[0] = H("collision_attr_normal");
    a->no_stale = 1;
    a->power_mul = pn_power(a);
    set_status(w, e, ULT_WS_PN_FLY);
}

static void pn_status(Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (status == ULT_WS_PN_FLY) return;
    if (status != ULT_WS_PN_HIT) a->frame = 0.0F;   // (the hit goes on counting the flight's motion)
    hitbox_clear_all(&e->hit);
}

// a speed worn toward zero by `b`
static f32 pn_brake(f32 v, f32 b) { return v > b ? v - b : v < -b ? v + b : 0.0F; }

static void pn_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing;
    if (PN_BLOW(a) != 0.0F) {
        Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER) ult_ext(own)->en[ULT_KE_STOP].speed[0] = PN_BLOW(a);
        PN_BLOW(a) = 0.0F;
    }
    if (a->status == ULT_WS_PN_END) { remove_weapon(w, e); return; }
    if (a->status == ULT_WS_PN_VANISH) set_status(w, e, ULT_WS_PN_END);
    else a->frame += 1.0F;
    if (PN_BOUNCE(a)) {   // the touch of the last record: the speed it comes back with (x at 0.2 of it, y at 0.5), no fall this update
        a->speed[0] = pn_brake(a->speed[0] * 0.2F, 0.0025F);
        a->speed[1] = 0.5F;
        PN_BOUNCE(a) = 2;
    } else {
        a->speed[0] = pn_brake(a->speed[0], 0.0025F);
        a->speed[1] -= 0.04F;
    }
    if (a->status == ULT_WS_PN_FLY) {
        a->power_mul = pn_power(a);
        Hitbox *hb = &e->hit.hb[0];
        if (hb->shape != SM_SHAPE_CAPSULE) {   // the capsule from the first update (the generate's record shows the sphere)
            hb->shape = SM_SHAPE_CAPSULE;
            hb->offset = v3(0.0F, 1.9F, 0.0F);
            hb->offset2 = v3(0.0F, -1.1F, 0.0F);
        }
        PN_ANG(a) += -lr * (18.5935F - 0.02F * a->frame);
    } else if (a->status == ULT_WS_PN_HIT && a->frame >= PN_LIFE(a)) {
        set_status(w, e, ULT_WS_PN_VANISH);
    }
}

static void pn_move(Entity *e)
{
    UltArticle *a = ult_art(e);
    e->posture.pos.x += a->speed[0];
    if (PN_BOUNCE(a) != 2) e->posture.pos.y += a->speed[1];
    e->situation = SM_AIR;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    if (a->status == ULT_WS_PN_END) a->speed[0] = a->speed[1] = 0.0F;   // (the last record shows it stopped)
    if (PN_BOUNCE(a) == 2) PN_BOUNCE(a) = 0;
}

static void pn_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 y = 0.0F;
    if (a->status == ULT_WS_PN_VANISH || a->status == ULT_WS_PN_END || a->speed[1] > 0.0F) return;
    if (!t3_floor(w, e, PN_RADIUS, &y)) return;
    e->posture.pos.y = y;
    PN_BOUNCE(a) = 1;
    set_status(w, e, a->status == ULT_WS_PN_FLY ? ULT_WS_PN_STAGE : ULT_WS_PN_VANISH);
}

static void pn_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.outcome & SM_AOUT_SHIELD) { a->ended = 1; return; }
    if (a->status != ULT_WS_PN_FLY) return;
    s32 lag = 0;   // (the attacker's stop: the victim's less the frame it was made on, as a needle's; the charged shot's 715 shows 1)
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
    }
    a->hitlag = lag;
    PN_LIFE(a) = a->frame + 18.0F;   // (HIT lasts 18 frames whatever the flight before: 42 + 18 = 60 in sp_diddy_art, 12 + 18 = 30 in sp_diddy_n_air and _n_charge)
    a->speed[0] = -0.1F * a->speed[0];
    a->speed[1] = 1.1F + 0.1F * a->speed[1];   // (claim ult.diddy.peanut-hit-y: 1.0180365 after (-1.1237, -0.8196), 1.186 after the first flight frame's (-1.2287, +0.86): sp_diddy_art 398, sp_diddy_n_hit 390)
    set_status(w, e, ULT_WS_PN_HIT);
}
