// ult_ft_mario_art_pump.inc — Mario's F.L.U.D.D.: the pump and its water (research/ultimate/status_interpreter.md section 43b). Included by ult_ft_ness_art_pkfire.inc.
//
// ref: lua2cpp_mario mario_pump SHOOT (main +0xe420: the nozzle angle = param_pump angle (12), WEAPON_MARIO_PUMP_STATUS_WORK_FLOAT_ANGLE; exec +0xda90, every update: the owner's stick y picks the target, up
// 12 + (angle_up - 12) y, down 12 + (angle_down + 12) y (50 / -18 at the stick's ends), and the angle steps toward it by at most angle_speed (1.9)); the shots come every span_frame (5) updates, shoot_num (7))
// and mario_pumpwater REGULAR (main +0xf9f0) / CLASH (+0xfc70: five records, then gone). Read off sp_mario_fludd_hitw / _cancelw / _ko / _shield (claims ult.mario.fludd-*):
//  - the pump (kind 0x17) is a prop of the trace (ids from 1000, not compared); the fighter's lua makes it (article 2) and starts SHOOT (change_status 1) at the first update of SPECIAL_LW_SHOOT;
//  - a drop is made on the pump's update one record after that (the record shows it with one update done: life 11, motion frame 1) and every 5 records after: speed 8.6 (speed_min + speed_add) along the nozzle,
//    which points (angle + c[k]) degrees above the facing (c: the pump's pose, tabulated), from a place off the owner that is tabulated too; each update the fall adds accel_y (0.17) before it moves;
//  - a hit on a fighter or a shield turns it into CLASH on the update after; the floor under its rhombus (2 down) turns it into CLASH at once, held at floor + 2.0103.
static const f32 kPumpAim[7] = { -7.45F, -7.42F, -5.88F, -5.71F, -6.385F, -6.085F, -7.305F };
static const f32 kPumpFwd[7] = { 10.914F, 10.795F, 10.344F, 11.477F, 9.715F, 10.761F, 10.903F };   // (the place of a drop off the owner at the nozzle angle kPumpRef: the pump's pose, tabulated;
static const f32 kPumpUp[7] = { 9.529F, 9.286F, 7.663F, 6.533F, 7.289F, 7.097F, 8.114F };           //  it moves 0.1 up and 0.02 forward for each degree the angle is above it, sp_mario_fludd_hitw / _cancelw)
static const f32 kPumpRef[7] = { 2.654F, -6.825F, -14.78F, -23.71F, -24.37F, -22.09F, -13.83F };
// the nozzle the drop leaves (the box's first record sweeps from there to the drop's first place: the shield is met on the way, sp_mario_fludd_shield 521): off the owner at the nozzle angle kPumpRef,
// 0.048 up for each degree above it
static const f32 kPumpNzF[7] = { 3.883F, 3.897F, 3.98F, 3.997F, 4.0F, 4.0F, 3.967F };
static const f32 kPumpNzU[7] = { 5.893F, 4.524F, 3.836F, 3.458F, 3.499F, 3.516F, 3.921F };
static s32 g_mpw_k;   // the drop being made (the pump's count)

// the nozzle angle's exec: the stick picks the target, the angle steps toward it
static void mpw_exec(World *w, Entity *e, const Entity *own)
{
    UltArticle *a = ult_art(e);
    f32 y = ult_ext(own)->trace_stick[1], a0   /* (the stick of this very tick: the weapon asks the ControlModule in the same update; the fighters' pad is the last tick's) */ = ult_vl(w, e, "param_pump", "angle"), t;
    if (y >= 0.0F) t = a0 + (ult_vl(w, e, "param_pump", "angle_up") - a0) * y;
    else t = a0 + (ult_vl(w, e, "param_pump", "angle_down") + a0) * y;
    f32 sp = ult_vl(w, e, "param_pump", "angle_speed"), dd = t - a->lerp;
    a->lerp += dd > sp ? sp : dd < -sp ? -sp : dd;
}

static bool mpw_change_status(World *w, Entity *owner, s32 article_id, s32 status)
{
    if (article_id != ULT_MARIO_ARTICLE_PUMP || strcmp(ult_char(w, owner)->base.name, "mario")) return false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || !mpump_kind(e->art.kind) || ult_cart(e)->ended || world_entity(w, e->art.spawner) != owner) continue;
        UltArticle *a = ult_art(e);
        a->prev_status = a->status;
        a->status = status;
        a->status_frame = 0;
        if (status == 1) {
            a->pkw[0] = 0;                 // drops made
            a->pkw[1] = (s32)w->tick;      // the tick SHOOT began
            a->lerp = ult_vl(w, owner, "param_pump", "angle");   // the nozzle angle (main)
            mpw_exec(w, e, owner);                               // (and the exec of the update the status begins in)
        }
    }
    return true;
}

static void mpw_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->born = w->tick;
    a->pending = 0;
    a->fresh = 0;
    e->posture.facing = owner->posture.facing;
    if (mpump_kind(d->kind)) {
        for (s32 i = 0; i < w->nentities; i++) {   // one pump
            Entity *o = &w->entities[i];
            if (o != e && o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && mpump_kind(o->art.kind) && !ult_cart(o)->ended && world_entity(w, o->art.spawner) == owner) remove_weapon(w, o);
        }
        ult_world(w)->items_spawned--;
        e->art.id = 1000 + (u32)(e - w->entities);   // (the probe's cosmetic ordinals)
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        e->situation = SM_AIR;
        set_status(w, e, 0);
        return;
    }
    s32 k = g_mpw_k < 0 ? 0 : g_mpw_k > 6 ? 6 : g_mpw_k;
    f32 th = 0.0F, sn, cs, sp = ult_vl(w, owner, d->params, "speed_min") + ult_vl(w, owner, d->params, "speed_add");
    for (s32 i = 0; i < w->nentities; i++) {   // the nozzle angle of the pump that makes it
        const Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && mpump_kind(o->art.kind) && world_entity(w, o->art.spawner) == owner) th = ult_cart(o)->lerp;
    }
    th += kPumpAim[k];
    f32 dth = th - kPumpRef[k];
    th *= ULT_PI / 180.0F;
    ult_sincos(th, &sn, &cs);
    a->speed[0] = lr * sp * cs;
    a->speed[1] = sp * sn;
    a->wpn_f[0] = owner->posture.pos_prev.x + lr * kPumpNzF[k];
    a->wpn_f[1] = owner->posture.pos_prev.y + kPumpNzU[k] + 0.048F * dth;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos_prev.x + lr * (kPumpFwd[k] + 0.02F * dth), owner->posture.pos_prev.y + kPumpUp[k] + 0.100F * dth, 0.0F);
    a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
    e->art.life = (f32)a->life;
    a->wpn_b[2] = 0;
    e->situation = SM_AIR;
    set_status(w, e, 0);
}

static void mpw_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (mpump_kind(e->art.kind)) return;
    if (status == 1) {   // CLASH: the boxes go, the drop stands (a record of the motion each update)
        hitbox_clear_all(&e->hit);
        a->speed[0] = a->speed[1] = 0.0F;
        a->frame = 0.0F;
        a->wpn_b[2] = 0;
        return;
    }
    xart_motion(w, e, "regular", "game_regular");
}

static void mpw_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (mpump_kind(e->art.kind)) {
        if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status < UST_SPECIAL_LW || ult_cext(own)->status > UST_SPECIAL_LW + 3) { remove_weapon(w, e); return; }
        e->posture.pos = own->posture.pos;
        if (a->status != 1) return;
        s32 n = (s32)w->tick - a->pkw[1];
        s32 num = (s32)ult_vl(w, e, "param_pump", "shoot_num"), span = (s32)ult_vl(w, e, "param_pump", "span_frame");
        if (n >= 1 && (n - 1) % span == 0 && (n - 1) / span < num && a->pkw[0] == (n - 1) / span) {
            g_mpw_k = a->pkw[0]++;
            (void)ult_article_generate(w, own, ULT_MARIO_ARTICLE_PUMP_WATER);
        }
        mpw_exec(w, e, own);
        return;
    }
    f32 was = a->frame;
    a->frame += a->rate;
    if (a->status == 1) {
        if (++a->wpn_b[2] >= 5) { remove_weapon(w, e); return; }
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (--a->life <= 0) { remove_weapon(w, e); return; }
    e->art.life = (f32)a->life;
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (!a->wpn_b[3] && e->hit.hb[0].state != SM_HB_OFF) {   // the pump's power (reaction_add) is on the box's base knockback
        e->hit.hb[0].bkb += ult_vl(w, e, "param_pumpwater", "reaction_add");   // (the push's 1.0239 is in ult_damage.c, claim ult.mario.fludd-push)
        a->wpn_b[3] = 1;
    }
}

static void mpw_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (mpump_kind(e->art.kind) || a->status != 0) return;
    a->speed[1] -= ult_vl(w, e, "param_pumpwater", "accel_y");
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    e->situation = SM_AIR;
    f32 fd = 0.0F;
    if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &fd) >= 0) {
        f32 rest = e->posture.pos.y + 1.0F + fd + 0.01F + ult_vl(w, e, "map_collision_pumpwater", "up");
        if (e->posture.pos.y < rest) {
            e->posture.pos.y = rest;
            e->situation = SM_GROUND;
            set_status(w, e, 1);
            a->wpn_b[1] = 1;   // (the floor flag shows in the record of the touch only: mpw_collide)
        }
    }
}

static void mpw_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (mwat_kind(e->art.kind) && a->status == 1) { if (a->wpn_b[1]) a->wpn_b[1] = 0; else e->situation = SM_AIR; }
    if (mwat_kind(e->art.kind) && a->status == 0 && a->touched_hit) set_status(w, e, 1);   // (a hit on a fighter or a shield: CLASH on the update after, sp_mario_fludd_hitw 501 / 502)
}

static void mpw_hit(World *w, Entity *e)
{
    (void)w;
    if (mwat_kind(e->art.kind)) ult_art(e)->touched_hit = 1;
}

// the first record's box sweeps from the nozzle (ult_article_place, after the boxes are put)
static void mwat_sweep(Entity *e)
{
    UltArticle *a = ult_art(e);
    Hitbox *hb = &e->hit.hb[0];
    if (a->status != 0 || hb->state != SM_HB_FIRST) return;
    hb->pos_prev = v3(a->wpn_f[0], a->wpn_f[1], hb->pos.z);
    hb->state = SM_HB_SWEPT;
}
