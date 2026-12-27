// ult_ft_koopajr_art.inc — Bowser Jr.'s Abandon Ship clown car (research/ultimate/status_interpreter.md section 47b). Included by ult_article.c after ult_ft_pikachu_art.inc.
//
// Read off sp_koopajr_uphit2 (claims ult.koopajr.remainclown, ult.koopajr.remainclown-model):
//  - SPECIAL_HI's main makes it (WEAPON_KIND_KOOPAJR_REMAINCLOWN, article 5) at the fighter's x, 5.6457 over his y, facing the way he does, motion frame 0, listed in the record of the generate;
//  - FALL: param_remainclown gravity (0.05) a record added to the fall speed (0 -> -0.05 -> -0.10 ..), the motion frame +1 a record; its map collision is a circle of radius 6 about (0, 6) (map_collision_remainclown:
//    the lowest point is the article's place), so the floor takes the place itself: the step that ends below the floor stands on it (y = line + 0.01) and bounces at bound_speed (0.8) of the speed it had
//    (-0.75 -> +0.6, shown +0.55 after the next record's gravity); its script (the boxes of 6, damage 5, wkb 80 from motion frame 4, 55 from 15) is the agent's game script of that motion;
//  - after burst_frame (35) records it turns to BURST in place (a box of 14, damage 13, angle 55, kbg 70, bkb 85 from its first record, the model hidden) and is gone two motion frames later (the frame
//    stands through the hit stop).
static u64 rcl_motion_fall(void) { return 0x7ef3ace15ULL; }
static u64 rcl_motion_burst(void) { return 0x57d3ea0b0ULL; }

static bool t3_floor(World *w, const Entity *e, f32 r, f32 *y);   // (ult_article_tier3.inc)
static s32 t3_victim_lag(World *w, const Entity *e);

// the agent's game script by its hash40 (the motions' script names are not known: 0x17bd5bc960 is the falling one, 0x13935c20a4 the burst's; claim ult.koopajr.remainclown-model)
static ScriptId rcl_script(const UltChar *c, u64 name)
{
    u64 a = ult_hash40("koopajr_remainclown");
    for (u32 i = 0; i < c->nascripts; i++)
        if (c->ascripts[i].agent == a && c->ascripts[i].name == name) return c->ascripts[i].script;
    return 0;
}

static void rcl_motion(World *w, Entity *e, u64 motion, u64 script)
{
    UltArticle *a = ult_art(e);
    a->motion = motion;
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    ScriptId s = rcl_script(ult_char(w, e), script);
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);
    }
}

static void rcl_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    e->posture.facing = owner->posture.facing;
    if (e->art.kind == ULT_WK_KOOPAJR_KART) {   // (model-only: at the fighter's place, motion frame 0, no script)
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->pending = 0;
        a->fresh = 0;
        a->born = w->tick;
        a->init_life = a->life = 0;
        a->frame = 0.0F;
        a->pkw[0] = (s32)ult_cext(owner)->status_serial;
        e->art.life = 0.0F;
        e->situation = SM_GROUND;   // (its first record shows the ground flag, the next ones the air)
        set_status(w, e, 0);
        return;
    }
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y + 5.6457F, owner->posture.pos.z);
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->init_life = a->life = 0;
    a->speed[0] = a->speed[1] = 0.0F;
    e->art.life = 0.0F;
    set_status(w, e, ULT_WS_RCL_FALL);
}

static void rcl_status(World *w, Entity *e, s32 status)
{
    if (e->art.kind == ULT_WK_KOOPAJR_KART) return;
    if (status == ULT_WS_RCL_FALL) {
        rcl_motion(w, e, rcl_motion_fall(), 0x17bd5bc960ULL);
    } else {
        hitbox_clear_all(&e->hit);
        ult_art(e)->speed[0] = ult_art(e)->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        rcl_motion(w, e, rcl_motion_burst(), 0x13935c20a4ULL);
    }
}

static void rcl_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    if (a->born == w->tick) return;   // (listed as made in the record of its generate)
    if (e->art.kind == ULT_WK_KOOPAJR_KART) {   // (its motion frame counts with the fighter's but for the fighter's hit stop, where it stands: the kart stays behind by the stop's creep)
        e->situation = SM_AIR;
        return;   // (its frame follows the fighter's in the collide phase)
    }
    a->frame += a->rate;
    if (a->status == ULT_WS_RCL_BURST && a->frame >= 2.0F) {
        remove_weapon(w, e);
        return;
    }
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static void rcl_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_KOOPAJR_KART) return;
    if (a->status != ULT_WS_RCL_FALL || a->born == w->tick) return;
    f32 y = 0.0F;
    a->speed[1] -= ult_vl(w, e, "param_remainclown", "gravity");
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
    if (a->speed[1] < 0.0F && t3_floor(w, e, 0.0F, &y)) {
        e->posture.pos.y = y;
        a->speed[1] = -a->speed[1] * ult_vl(w, e, "param_remainclown", "bound_speed");
    }
    // (the record whose frame count reaches burst_frame still moves, then turns to BURST in place)
    if (a->frame >= ult_vl(w, e, "param_remainclown", "burst_frame")) set_status(w, e, ULT_WS_RCL_BURST);
}

static void rcl_hit(World *w, Entity *e)
{
    ult_art(e)->hitlag = t3_victim_lag(w, e);   // (it stands in the victim's stop and goes on)
}

// the kart is at exactly the fighter's place of every record, also through the air and the KO (claim ult.koopajr.kart)
static void rcl_collide(World *w, Entity *e)
{
    if (e->art.kind != ULT_WK_KOOPAJR_KART) return;
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own) { remove_weapon(w, e); return; }
    e->posture.pos = own->posture.pos;
    e->posture.facing = own->posture.facing;
    UltArticle *a = ult_art(e);
    // its motion frame is the fighter's (the dash's motions loop with it: 0x59f79558f, 0x49b6edd00 ..) less what the fighter's hit stop made it lag: it stands through the stop where the fighter's creeps
    if ((s32)ult_cext(own)->status_serial != a->pkw[0]) { a->pkw[0] = (s32)ult_cext(own)->status_serial; a->pkf[0] = 0.0F; }
    if (ult_cext(own)->stopped) a->pkf[0] = ult_cext(own)->frame - a->frame;
    else a->frame = ult_cext(own)->frame - a->pkf[0];
}
