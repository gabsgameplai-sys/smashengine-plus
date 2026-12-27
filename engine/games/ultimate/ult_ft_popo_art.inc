// ult_ft_popo_art.inc — the Ice Climbers' Ice Shot (research/ultimate/status_interpreter.md section 27b). Included by ult_article.c before ult_article_tier2.inc, whose
// dispatch (w5_*) calls the ic_* functions for the kinds ic_kind() names.
//
// ref: lua2cpp_popo popo_iceshot START_FALL (pre: SIT_NONE / WEAPON_KT_POPO_ICESHOT_START_FALL; main: motion "start_fall", whole hit status XLU), MOVE (pre: SIT_AIR / ..._MOVE_AIR / GC_AIR; main:
// whole hit NORMAL, motion "shoot"; the loop: a landing from the air with the vertical speed above -param_iceshot to_hop_speed_y (2.6) puts it on the ground (..._MOVE_GROUND), a faster one
// hops it at hop_speed_y) and REMOVE (pre: SIT_NONE / KT_GENERIC_RESET; main: whole hit XLU, invisible, INT_LIFE = 5); the fighter's SPECIAL_N generates it at frame 6 of the motion
// (param_special_n shot_offset_x / _y from the fighter) and its game script shoots it (shoot_exist) at frame 18. The kinetic types are main's (not lifted): the numbers below are the trace's
// (sp_popo_art 346 .. 406; claims ult.popo.iceshot-*): START_FALL rises at start_speed_y (2.2) falling start_accel_y (0.27) a tick; MOVE leaves at shot_speed_x (1.6) along the facing with
// no vertical speed and falls accel_y (-0.15) a tick in the air, on the ground it brakes by `brake` (0.004) a tick. A hit (or a shield) makes it REMOVE for the 5 ticks of its life.
#define IC_SHOOT(a) ((a)->pkw[2])

static bool ic_kind(s32 kind) { return kind == ULT_WK_POPO_ICESHOT || kind == ULT_WK_POPO_CONDOR || kind == ULT_WK_POPO_BLIZZARD; }
static bool ic_condor(const Entity *e) { return e->art.kind == ULT_WK_POPO_CONDOR; }
static bool ic_blizzard(const Entity *e) { return e->art.kind == ULT_WK_POPO_BLIZZARD; }
#define IC_BLIZZARD_FRAMES 9.0F   // the blizzard's game script: three boxes of 2, 4 and 3 frames, then notify_event_msc_cmd 0x199c462b5d (the article ends) at frame 9
#define IC_CONDOR_FRAMES 120.0F   // the entrance motion's length: the condor is listed 4 .. 123 (frames 0 .. 119) in sp_popo_art

// The shot's script by motion and script name; the agent is its owner's (popo_iceshot / nana_iceshot).
static void ic_motion(World *w, Entity *e, const char *motion, const char *script)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    a->motion = H(motion);
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    bool nana = !strcmp(c->base.name, "nana");
    ScriptId s = ult_article_script(c, ic_blizzard(e) ? (nana ? "nana_blizzard" : "popo_blizzard") : nana ? "nana_iceshot" : "popo_iceshot", script);
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);
    }
}

// The Blizzard's place: the owner's HaveR joint plus 2 along the facing and 1 up, z 0 (all 18 spawns of sp_popo_art equal it to the print's 1e-4: the spread of spawn minus joint
// over them is 0 for Popo and Nana; claim ult.popo.blizzard-place). Without the joint (a model without the clip) the fighter's place.
static Vec3 ic_blizzard_place(World *w, const Entity *owner)
{
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, owner, m);
    s16 b = ult_bone_find(ult_char(w, owner), H("haver"));
    f32 lr = (f32)owner->posture.facing;
    if (b < 0 || (u32)b >= nb) return v3(owner->posture.pos.x + lr * 2.0F, owner->posture.pos.y + 1.0F, 0.0F);
    return v3(m[b].m[3][0] + lr * 2.0F, m[b].m[3][1] + 1.0F, 0.0F);
}

static void ic_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    if (d->kind == ULT_WK_POPO_CONDOR) {   // ref: lua2cpp_popo popo_condor ENTRY; the entrance's game script makes it at the fighter's place, lifetime 300 shown throughout
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        e->posture.facing = owner->posture.facing;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 300;
        e->art.life = 300.0F;
        e->situation = SM_AIR;
        set_status(w, e, 0);
        return;
    }
    if (d->kind == ULT_WK_POPO_BLIZZARD) {
        // ref: the down special's game script makes one every 5 ticks from motion frame 16, nine times (Nana's six ticks behind); the C++ gives it its place (the hand's joint) and a random
        // direction about the facing at param_blizzard speed (2.8; |v| = 2.8 on every record of sp_popo_art 636 .. 682; claim ult.popo.blizzard-spawn). A harness replays the traced place and
        // velocity (oracle item.spawn: the weapon stream's draws are not derived); live play takes the place from the HaveR joint (claim ult.popo.blizzard-place: it equals the traced one) and a direction drawn within 30 degrees of the facing
        f32 sp[5];
        e->posture.facing = owner->posture.facing;
        if (oracle(w, owner, "item.spawn", sp, sizeof sp)) {
            e->posture.pos = e->posture.pos_prev = v3(sp[0], sp[1], sp[4]);
            a->speed[0] = sp[2];
            a->speed[1] = sp[3];
        } else {
            f32 ang = ((f32)rng_gameplay(w, entity_index(w, owner), "ult.popo.blizzard-angle", 1024) / 512.0F - 1.0F) * (30.0F * (ULT_PI / 180.0F)), sn, cs, spd = ult_vl(w, e, "param_blizzard", "speed");
            ult_sincos(ang, &sn, &cs);
            e->posture.pos = e->posture.pos_prev = ic_blizzard_place(w, owner);
            a->speed[0] = lr * spd * cs;
            a->speed[1] = spd * sn;
        }
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        e->art.life = 0.0F;
        e->situation = SM_GROUND;   // (the first record: ground true, the next ones in the air)
        set_status(w, e, 0);
        return;
    }
    // ref: param_special_n shot_offset_x / _y: made 10 forward and 2 up of the fighter (sp_popo_art 346: (26, 2.0103) from (36, 0.0103)), listed from the record of the generate
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, e, "param_special_n", "shot_offset_x"), owner->posture.pos.y + ult_vl(w, e, "param_special_n", "shot_offset_y"), 0.0F);
    e->posture.facing = owner->posture.facing;
    a->speed[0] = 0.0F;
    a->speed[1] = ult_vl(w, e, "param_iceshot", "start_speed_y");
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    e->situation = SM_GROUND;   // (the first record shows the floor: ground true; the next one is in the air)
    set_status(w, e, ULT_WS_ICE_FALL);
}

static void ic_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing;
    if (ic_condor(e)) return;
    if (ic_blizzard(e)) {   // DUMMY: the motion "fly" and its script
        ic_motion(w, e, "fly", "game_fly");
        return;
    }
    if (status == ULT_WS_ICE_FALL) {
        ic_motion(w, e, "start_fall", "game_startfall");
    } else if (status == ULT_WS_ICE_MOVE) {
        ic_motion(w, e, "shoot", "game_shoot");
        a->speed[0] = lr * ult_vl(w, e, "param_iceshot", "shot_speed_x");
        a->speed[1] = 0.0F;
        e->situation = SM_AIR;   // (MOVE's pre: SIT_AIR, WEAPON_KT_POPO_ICESHOT_MOVE_AIR)
        a->pkw[0] = 0;
    } else {   // REMOVE: no hitbox, the speed gone, five ticks to live (the first record shows 4); the situation reads none from the next record
        hitbox_clear_all(&e->hit);
        a->speed[0] = a->speed[1] = 0.0F;
        a->life = 4;
        e->art.life = 4.0F;
        a->pkw[1] = 1;
    }
}

// The shot leans forward in the air (claim ult.popo.iceshot-tilt): param_iceshot tilt_forward_speed (3 degrees) a tick of MOVE in the air up to tilt_forward_max (12), back to 0 at the
// landing; the hitbox's ends turn with it about the article's node.
#define IC_TILT(a) ((a)->pkf[0])
static void ic_tilt(const Entity *e, Vec3 *p)
{
    if (e->art.kind != ULT_WK_POPO_ICESHOT) return;
    f32 t = ult_cart(e)->pkf[0];
    if (t == 0.0F) return;
    f32 sn, cs, lr = (f32)e->posture.facing, dx = p->x - e->posture.pos.x, dy = p->y - e->posture.pos.y;
    ult_sincos(t * (ULT_PI / 180.0F), &sn, &cs);
    p->x = e->posture.pos.x + dx * cs + lr * dy * sn;
    p->y = e->posture.pos.y + dy * cs - lr * dx * sn;
}

static void ic_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    if (ic_condor(e)) {
        if (a->frame >= IC_CONDOR_FRAMES) remove_weapon(w, e);
        return;
    }
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (ic_blizzard(e)) {
        if (a->frame >= IC_BLIZZARD_FRAMES) remove_weapon(w, e);
        return;
    }
    if (a->status == ULT_WS_ICE_REMOVE) {
        if (a->pkw[1]++ >= 1) e->situation = SM_AIR;
        a->life--;
        e->art.life = (f32)a->life;
        if (a->life <= 0) remove_weapon(w, e);
    }
}

// 47g: Nana's follow lerp moves her after her shot's update; the rising shot stays shot_offset_x ahead of the climber's final x of the tick (claim ult.popo.iceshot-ride)
void ult_ic_ride(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind != SM_KIND_ARTICLE || o->game != SM_GAME_ULTIMATE || o->art.kind != ULT_WK_POPO_ICESHOT || world_entity(w, o->art.spawner) != owner) continue;
        if (ult_art(o)->status == ULT_WS_ICE_FALL && !ult_art(o)->fresh) o->posture.pos.x = owner->posture.pos.x + (f32)o->posture.facing * ult_vl(w, o, "param_special_n", "shot_offset_x"), o->posture.pos.y += owner->posture.pos.y - owner->posture.pos_prev.y;
    }
}

static void ic_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (ic_condor(e) || a->status == ULT_WS_ICE_REMOVE) return;
    if (ic_blizzard(e)) {   // the vertical speed gains accel_y a tick (sp_popo_art 636: 0.6353, 0.7603, 0.8853 ..), the horizontal one stays
        e->situation = SM_AIR;
        a->speed[1] += ult_vl(w, e, "param_blizzard", "accel_y");
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (a->status == ULT_WS_ICE_FALL) {
        e->situation = SM_AIR;
        a->speed[1] -= ult_vl(w, e, "param_iceshot", "start_accel_y");
        // 47g: while it rises (START_FALL) the shot stays shot_offset_x ahead of the climber's x (a dash's brake and Nana's follow lerp move it: sp_popo_ice_hit 347 .. 357; claim ult.popo.iceshot-ride)
        const Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind != SM_KIND_ARTICLE) a->speed[0] = 0.0F, e->posture.pos.x = own->posture.pos.x + (f32)e->posture.facing * ult_vl(w, e, "param_special_n", "shot_offset_x");
        if (own && own->kind != SM_KIND_ARTICLE && own->fighter.role != SM_BODY_PARTNER) e->posture.pos.y += own->posture.pos.y - own->posture.pos_prev.y;   // (and its y, a hop's rise: sp_popo_air_neutral 372 ..)
    } else if (e->situation == SM_GROUND) {   // the brake along the facing, to a stop
        f32 lr = (f32)e->posture.facing, br = ult_vl(w, e, "param_iceshot", "brake"), v = a->speed[0] * lr;
        v = v > br ? v - br : 0.0F;
        a->speed[0] = v * lr;
    } else {
        a->speed[1] += ult_vl(w, e, "param_iceshot", "accel_y");
        if (a->status == ULT_WS_ICE_MOVE) {
            f32 mx = ult_vl(w, e, "param_iceshot", "tilt_forward_max");
            f32 t = IC_TILT(a) + ult_vl(w, e, "param_iceshot", "tilt_forward_speed");
            IC_TILT(a) = t < mx ? t : mx;
        }
    }
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void ic_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (ic_condor(e)) return;
    if (IC_SHOOT(a) && a->status == ULT_WS_ICE_FALL) {   // the fighter's shoot_exist of this tick: the status changes after the update's move (sp_popo_art 358)
        IC_SHOOT(a) = 0;
        set_status(w, e, ULT_WS_ICE_MOVE);
        return;
    }
    IC_SHOOT(a) = 0;
    f32 y;
    if (a->status != ULT_WS_ICE_MOVE || e->situation != SM_AIR || a->speed[1] >= 0.0F || !t3_floor(w, e, 0.0F, &y)) return;
    // the landing (the loop of MOVE): a fall slower than to_hop_speed_y lands, a faster one hops
    if (a->speed[1] > -ult_vl(w, e, "param_iceshot", "to_hop_speed_y")) {
        e->posture.pos.y = y;
        a->speed[1] = 0.0F;
        e->situation = SM_GROUND;
        IC_TILT(a) = 0.0F;
    } else {
        e->posture.pos.y = y;   // (47g: the fast landing hops from the floor: sp_popo_air_neutral 405, y 0.0103 and vy 0.65)
        a->speed[1] = ult_vl(w, e, "param_iceshot", "hop_speed_y");
    }
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void ic_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (ic_condor(e) || ic_blizzard(e)) return;   // (the blizzard goes through what it hits)
    if (a->status == ULT_WS_ICE_MOVE && (e->art.outcome & (SM_AOUT_HIT | SM_AOUT_SHIELD))) set_status(w, e, ULT_WS_ICE_REMOVE);
}

static bool ic_shoot(World *w, Entity *owner, Entity *e)
{
    (void)w;
    (void)owner;
    UltArticle *a = ult_art(e);
    if (a->status == ULT_WS_ICE_FALL) IC_SHOOT(a) = 1;
    return true;
}
