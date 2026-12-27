// ult_article_tier3.inc — research/ultimate/status_interpreter.md section 22a: the weapons of the tier-2 roster that hit the dummy (K. Rool's cannonball, ...). Included
// at the end of ult_article.c before ult_article_tier2.inc; the w5_* dispatch points call the w6a_* functions below for the kinds t3_kind() names, so this file holds each kind's whole model.
// The kinds' UltWeaponDef rows are in ult_article_tier3_defs.inc, their enums in ult_article_tier3.h.

static bool kball_kind(s32 kind) { return kind == ULT_WK_KROOL_IRONBALL; }
static bool kjball_kind(s32 kind) { return kind == ULT_WK_KOOPAJR_CANNONBALL; }
static bool rbeam_kind(s32 kind) { return kind == ULT_WK_ROBOT_BEAM; }
static bool sx_axe_kind(s32 kind) { return kind == ULT_WK_RICHTER_AXE || kind == ULT_WK_SIMON_AXE; }
static bool sx_cross_kind(s32 kind) { return kind == ULT_WK_RICHTER_CROSS || kind == ULT_WK_SIMON_CROSS; }
static bool sx_kind(s32 kind) { return sx_axe_kind(kind) || sx_cross_kind(kind); }
static bool t3_kind(s32 kind) { return kball_kind(kind) || kjball_kind(kind) || rbeam_kind(kind) || sx_kind(kind); }
// the kinds whose hit leaves the weapon without a hit stop (a piercing beam: the damage event's hitlag_attacker is 0)
static bool t3_no_lag(s32 kind) { return rbeam_kind(kind); }

// The stop the victim's hit leaves the weapon in: the victim's hit stop less one (the log's attacker hit stop; as the rocket's and the boomerang's)
static s32 t3_victim_lag(World *w, const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) return l->hitstop - 1;
    }
    return 0;
}

// a speed worn down toward zero by `brake` a tick
static f32 t3_brake(f32 v, f32 brake)
{
    if (v > brake) return v - brake;
    if (v < -brake) return v + brake;
    return 0.0F;
}

// The floor under a weapon whose resting height is `r` over it (the fighters' resting skin 0.01 on the line); true when the step ended below it, with the snapped height in *y
static bool t3_floor(World *w, const Entity *e, f32 r, f32 *y)
{
    f32 fd = 0.0F;
    if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) < 0) return false;
    f32 floor_y = e->posture.pos_prev.y + fd + 0.01F;
    if (e->posture.pos.y - r < floor_y - 0.0005F) { *y = floor_y + r; return true; }   // (a skin: a record 2e-5 under the floor's height is not a contact yet, sp_buddy_art 753)
    return false;
}

// --- K. Rool's cannonball ------------------------------------------------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_krool krool_ironball SHOOT (pre +0x2f080: AIR / WEAPON_KT_KROOL_IRONBALL_SHOOT; main +0x2f2c0: motion "shoot", sub-status fn_31140 counting INT_LIFE down; main loop +0x31430: life out -> END,
// a touch of the ceiling, a wall or a floor -> HOP with FLAG_HOP), HOP (+0x2f750 / +0x2f9a0: reverse_lr, motion "hop", BOUND_NUM + 1 unless FLAG_HOP made the entry; loop +0x30b80: life out -> END, a floor
// touch with bound_count > BOUND_NUM -> the kinetic type again and BOUND_NUM + 1, else END) and END (+0x2fde0 / +0x30030: motion "end", whole hit status off, gone one record later); made 10.7959 forward and
// 10.7389 up of the fighter by SPECIAL_N's shot (sp_krool_art 365: (25.2041, 10.7491) from (36, 0.0103)), speed start_spd_x braking start_brake_x a tick for life 120 ticks. A hit puts it in HOP with the speed
// (reflect_mul_spd_x of the way it came, reflect_hop_spd_max up) and the stop of the hit; HOP falls hop_acl_y a tick (at most hop_max_spd_y), its x wearing off by the same brake; a floor under its radius 3.0 bounds it
// at bound_mul_spd_x / _y of the speed it came with, three times. Claims ult.krool.ironball-*.
#define IB_BOUNDS(a) ((a)->pkw[0])   // BOUND_NUM
#define IB_RADIUS 3.0F               // its floor contact: 3.0103 over the line in every bound of sp_krool_art (the model's radius; the lua has no map collision data for it)

// --- Koopa Jr.'s Clown Cannon ball ---------------------------------------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_koopajr koopajr_cannonball SHOOT (pre +0x17e80: AIR / WEAPON_KT_KOOPAJR_CANNONBALL_SHOOT; main +0x180c0: Model.set_scale(2), Attack.set_power_mul(attack_mul_min .. _max by the charge),
// motion "shoot", INT_GRAVITY_FRAME = gravity_start_frame_min .. _max by the charge; sub-status fn_196c0: INT_LIFE and INT_GRAVITY_FRAME count down every update, at 0 the gravity energy is enabled,
// Attack.set_power_mul_status(attack_mul_gravity) and the normal energy keeps its x with the brake brake_x; loop +0x19da0: life out -> removed, a floor touch -> HOP, a wall touch at more than 90 degrees to
// the heading -> HOP with FLAG_HOP), HOP (pre +0x18770 / main +0x189b0: BOUND_NUM + 1 unless FLAG_HOP made the entry, motion "hop"; loop +0x18df0: life out -> removed, a floor touch -> removed with
// BOUND_NUM >= 1, else the kinetic type again and BOUND_NUM + 1); made 9.393 forward and 7.594 up of the fighter by SPECIAL_N's SHOOT (sp_koopajr_art 377: (26.607, 7.604) from (36, 0.0103)), at speed
// speed_min .. speed_max by the charge (FLOAT_CHARGE / charge_frame), life 180. The kinetic type of HOP: after a hit, (hop_speed_x away from where it came, hop_speed_y); after a floor, (x at
// floor_bound_x_mul, hop_speed_y); gravity throughout. The ball rests 4.0 over a floor. Claims ult.koopajr.cannonball-*.
#define KJ_G_FRAME(a) ((a)->pkw[1])   // INT_GRAVITY_FRAME
#define KJ_G_ON(a) ((a)->pkw[2])      // the gravity energy is on (from the update after the counter ran out)
#define KJ_RADIUS 4.0F

static void kj_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    f32 ch = 0.0F;
    (void)ult_wk_get_float(ult_cext(owner), 0x1000007u, &ch);   // FIGHTER_KOOPAJR_STATUS_SPECIAL_N_FLOAT_CHARGE, the held charge over charge_frame
    if (ch > 1.0F) ch = 1.0F;
    if (ch < 0.0F) ch = 0.0F;
    const char *pm = d->params;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 9.392958F, owner->posture.pos.y + 7.594098F, 0.0F);
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = (s32)ult_vl(w, owner, pm, "life");
    e->art.life = (f32)a->life;
    a->speed[0] = lr * (ult_vl(w, owner, pm, "speed_min") + (ult_vl(w, owner, pm, "speed_max") - ult_vl(w, owner, pm, "speed_min")) * ch);
    a->speed[1] = 0.0F;
    a->power_mul = ult_vl(w, owner, pm, "attack_mul_min") + (ult_vl(w, owner, pm, "attack_mul_max") - ult_vl(w, owner, pm, "attack_mul_min")) * ch;   // Attack.set_power_mul
    a->pm_status = 2;   // (the knockback's damage term takes it whole, the staleness at 0.3: ult.ball.aurapower)
    KJ_G_FRAME(a) = (s32)(ult_vl(w, owner, pm, "gravity_start_frame_min") + (ult_vl(w, owner, pm, "gravity_start_frame_max") - ult_vl(w, owner, pm, "gravity_start_frame_min")) * ch);
    KJ_G_ON(a) = 0;
    IB_BOUNDS(a) = 0;
    e->situation = SM_AIR;
    set_status(w, e, ULT_WS_CB_SHOOT);
}

static void kj_status(World *w, Entity *e, s32 status)
{
    if (status == ULT_WS_CB_SHOOT) xart_motion(w, e, "shoot", "game_shoot");
    else xart_motion(w, e, "hop", "game_hop");
}

static void kj_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    a->life--;
    e->art.life = (f32)a->life;
    const char *pm = "param_cannonball";
    if (a->status == ULT_WS_CB_SHOOT) {
        if (KJ_G_ON(a)) {   // the gravity energy and the brake of the normal energy (the update after the counter ran out)
            a->speed[1] -= ult_vl(w, e, pm, "gravity");
            if (a->speed[1] < -ult_vl(w, e, pm, "limit_gravity")) a->speed[1] = -ult_vl(w, e, pm, "limit_gravity");
            a->speed[0] = t3_brake(a->speed[0], ult_vl(w, e, pm, "brake_x"));
        }
        if (KJ_G_FRAME(a) > 0 && --KJ_G_FRAME(a) == 0) {
            KJ_G_ON(a) = 1;
            a->power_mul *= ult_vl(w, e, pm, "attack_mul_gravity");   // Attack.set_power_mul_status (the damage once it falls)
        }
    } else {
        a->speed[1] -= ult_vl(w, e, pm, "gravity");
        if (a->speed[1] < -ult_vl(w, e, pm, "limit_gravity")) a->speed[1] = -ult_vl(w, e, pm, "limit_gravity");
    }
    if (a->status == ULT_WS_CB_SHOOT && a->frame >= 18.0F) a->frame -= 18.0F;   // (the flight's motion is 18 frames long and loops: sp_koopajr_art 395)
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static void kj_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const char *pm = "param_cannonball";
    if (a->life <= 0) { a->ended = 1; return; }   // (fn_192d0: the smoke and the removal)
    f32 y = 0.0F;
    if (a->speed[1] <= 0.0F && t3_floor(w, e, KJ_RADIUS, &y)) {
        e->posture.pos.y = y;
        e->situation = SM_GROUND;
        if (a->status == ULT_WS_CB_SHOOT) {   // a floor touch in flight: HOP (BOUND_NUM + 1 at its entry), x at floor_bound_x_mul
            a->speed[0] *= ult_vl(w, e, pm, "floor_bound_x_mul");
            a->speed[1] = ult_vl(w, e, pm, "hop_speed_y");
            IB_BOUNDS(a) = 1;
            set_status(w, e, ULT_WS_CB_HOP);
            e->situation = SM_AIR;   // (the record of the entry shows the air, sp_koopajr_away 448; a bound inside HOP shows the ground, sp_koopajr_art 479)
        } else if (IB_BOUNDS(a) >= 1) {
            a->ended = 1;
        } else {
            a->speed[0] *= ult_vl(w, e, pm, "floor_bound_x_mul");
            a->speed[1] = ult_vl(w, e, pm, "hop_speed_y");
            IB_BOUNDS(a)++;
        }
    }
}

static void kj_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.outcome & SM_AOUT_SHIELD) { a->ended = 1; return; }
    if (a->status != ULT_WS_CB_SHOOT) return;
    const char *pm = "param_cannonball";
    a->hitlag = t3_victim_lag(w, e);
    a->speed[0] = (a->speed[0] > 0.0F ? -1.0F : 1.0F) * ult_vl(w, e, pm, "hop_speed_x");   // (away from where it came)
    a->speed[1] = ult_vl(w, e, pm, "hop_speed_y");
    IB_BOUNDS(a) = 0;   // (the hit's entry has FLAG_HOP: no bound counted)
    set_status(w, e, ULT_WS_CB_HOP);
    if (a->hitlag > 0) a->notest = 1;
    for (u32 i = 0; i < SM_HITBOXES; i++)   // (the hop's hitbox is made in this update: its sweep starts where it stands)
        if (e->hit.hb[i].state != SM_HB_OFF) { e->hit.hb[i].pos_prev = e->hit.hb[i].pos; hitbox_clear_records(&e->hit.hb[i]); }   // (a new hitbox: its hit list starts empty, sp_koopajr_art 433)
}

// --- R.O.B.'s Robo Beam --------------------------------------------------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_robot robot_beam FLY (pre +0x16a0: AIR / WEAPON_KT_NORMAL; main +0x18e0: motion "fly" ("fly_max" with FLAG_STRONG), the sub-status +0x2990 counts INT_LIFE down and ends it at 0; exec: the
// heading follows the speed) and STAY (a touch of the ground; not modelled); made 8.642 forward, 11.849 up and 1.222 deep of the fighter by SPECIAL_N's shot (sp_robot_art 365: (27.3576, 11.8597, 1.2218)
// from (36, 0.0103)), at param_beam speed 10 for life 19 ticks, piercing (is_penetration 1): its hit does not stop it, the victim's stop is the only one (hitlag_attacker 0). Claims ult.robot.beam-*.
static void rb_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 8.642439F, owner->posture.pos.y + 11.849487F, -lr * 1.2217813F);
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
    e->art.life = (f32)a->life;
    a->speed[0] = lr * ult_vl(w, owner, d->params, "speed");
    a->speed[1] = 0.0F;
    e->situation = SM_AIR;
    set_status(w, e, ULT_WS_RB_FLY);
}


// --- Simon's and Richter's axe and cross --------------------------------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_simon simon_axe (also Richter's, the same code under his agent name) HAVED (motion "haved"), FLY (pre +0xe70: AIR / WEAPON_KT_NORMAL; main +0x10b0: INT_LIFE = param_axe life, the throw
// speed along throw_angle (the stick's back / front lerps them: STICK_X, 0 here), x braked by brake_x, y by gravity to limit_gravity, the model turning rot_speed degrees a tick; the sub-status
// counts the life down and removes it at 0) and HOP (the stage's touch, not traced); made by the fighter's SPECIAL_N (generate_article, then ArticleModule::shoot at its frame 29: sp_richter_art 370, the
// place of the hand at the release, 11.0003 forward and 14.6753 up of him). Its hitbox is the head node of the model, which turns about the pivot (pivot_x, pivot_y): the hitbox is at pivot + R(angle) r, r =
// (1.5, 1.1973) from the pivot (the fit of 41 records is exact to 1e-4); a hit stops it for the victim's stop and it flies on.
// simon_cross HAVED, FLY (+0x20da0: speed, rot_speed, life, turn_frame and, with FLAG_FLICK, their _flick numbers and Attack.set_power_mul_status(attack_mul_flick); the sub-status counts TURN_FRAME down:
// at speed_comp_frame - 1 it brakes by speed / speed_comp_frame to zero, at 0 it is TURN), TURN (+0x21000: speed 0, the model turning rot_speed x rot_speed_turn_mul the other way, STAY_FRAME turn_stay_frame; the
// sub-status counts the life down and, once stayed, accelerates the cross toward the owner by speed / turn_speed_comp_frame while the turn eases to rot_speed; the main loop takes it back, HAVED or gone, when it is
// within 9 of the owner's waist). Two hitboxes 3.7 from its centre, 90 degrees apart, turning with it. Claims ult.simon.axe-*, ult.simon.cross-*.
#define SX_ANG(a) ((a)->pkf[0])       // the model's angle in degrees (the hitbox's offset turns with it)
#define SX_ROT(a) ((a)->pkf[1])       // the angle step of this update
#define SX_SPEED(a) ((a)->pkf[2])     // IW_FLOAT_SPEED (the cross)
#define SX_TURN_FRAME(a) ((a)->pkw[0])
#define SX_STAY(a) ((a)->pkw[1])
#define SX_STAYED(a) ((a)->pkw[2])
enum { ULT_WS_SX_HAVED = 0, ULT_WS_SX_FLY = 1, ULT_WS_SX_TURN = 2, ULT_SIMON_STATUS_SPECIAL_S2 = 486 };

static void sx_place_hb(const Entity *e, u32 slot, Vec3 *p)
{
    const UltArticle *a = ult_cart(e);
    f32 lr = (f32)e->posture.facing, sn, cs;
    if (sx_axe_kind(e->art.kind)) {
        ult_sincos(SX_ANG(a) * (ULT_PI / 180.0F), &sn, &cs);
        f32 rx = -lr * 1.5F, ry = 1.1973F;
        *p = v3(e->posture.pos.x + lr * 1.5F + rx * cs - ry * sn, e->posture.pos.y + 7.0F + rx * sn + ry * cs, e->posture.pos.z);
    } else {   // the cross: slot 0 at 90 degrees, slot 1 a quarter turn behind it
        ult_sincos((SX_ANG(a) + 90.0F - 90.0F * (f32)slot) * (ULT_PI / 180.0F), &sn, &cs);
        *p = v3(e->posture.pos.x + 3.7F * cs, e->posture.pos.y + 3.7F * sn, e->posture.pos.z);
    }
}

bool ult_sx_roll(const Entity *e, f32 *deg, f32 pivot[3])
{
    if (e->kind != SM_KIND_ARTICLE || !sx_kind(e->art.kind)) return false;
    const UltArticle *a = ult_cart(e);
    if (a->status == ULT_WS_SX_HAVED) return false;
    const f32 lr = (f32)e->posture.facing;
    const bool axe = sx_axe_kind(e->art.kind);
    *deg = SX_ANG(a);
    pivot[0] = e->posture.pos.x + (axe ? lr * 1.5F : 0.0F), pivot[1] = e->posture.pos.y + (axe ? 7.0F : 0.0F), pivot[2] = e->posture.pos.z;   // (sx_place_hb's pivot)
    return true;
}

// FIGHTER_SIMON_STATUS_SPECIAL_N_FLAG_HAVE_AXE (Richter's status code reads Simon's): up while the axe is in the hand. SPECIAL_N's end removes a held axe by it
// (lua2cpp_simon / _richter SPECIAL_N end: Article.remove_exist(AXE, TARGET_LAST) when the flag is up); no lua sets it (the generate's C++ does). Without it an axe whose
// throw a hit cut short hung in the air where the hand had been for the match (the fuzzer's obj_stuck / obj_long_lived 430 / 447). Claim ult.simon.axe-have
static void sx_have_axe(Entity *owner, const Entity *e, bool on)
{
    if (!sx_axe_kind(e->art.kind) || ult_cext(owner)->status != UST_SPECIAL_N) return;
    bool ok = false;
    u32 id = ult_lua_cval("FIGHTER_SIMON_STATUS_SPECIAL_N_FLAG_HAVE_AXE", &ok);
    if (ok) (void)ult_wk_set_flag(ult_ext(owner), id, on);
}

static void sx_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->born = w->tick;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 8.0F, owner->posture.pos.y + 9.0F, 0.0F);   // (held in the hand: its place is the hand's animation, not compared)
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    e->situation = SM_GROUND;   // (the record of the generate shows the floor flag on, in the air too: sp_simon_air 327, 547)
    if (sx_cross_kind(e->art.kind)) e->posture.facing = -owner->posture.facing;   // (the held cross shows the other facing in the trace; the axe the owner's)
    set_status(w, e, ULT_WS_SX_HAVED);
    sx_have_axe(owner, e, true);
}

static void sx_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (status == ULT_WS_SX_HAVED) { xart_motion(w, e, "haved", "game_haved"); a->speed[0] = a->speed[1] = 0.0F; hitbox_clear_all(&e->hit); return; }
    if (sx_axe_kind(e->art.kind)) { xart_motion(w, e, "fly", "game_fly"); return; }
    if (status == ULT_WS_SX_FLY) { xart_motion(w, e, "fly", "game_fly"); return; }
    {   // TURN (+0x21000): the speed stops, the model turns the other way at rot_speed x rot_speed_turn_mul, STAY_FRAME = turn_stay_frame
        f32 lr = (f32)e->posture.facing;
        a->speed[0] = 0.0F;
        a->pkf[4] = 0.0F;
        SX_STAY(a) = (s32)ult_vl(w, e, "param_cross", "turn_stay_frame");
        SX_STAYED(a) = 0;
        a->power_mul = 1.0F;   // (the status multiplier of FLY's flick ends with the status: the way back hits for its plain damage, sp_simon_art 567)
        SX_ROT(a) = -lr * a->pkf[3] * ult_vl(w, e, "param_cross", "rot_speed_turn_mul");
        xart_motion(w, e, "turn", "game_turn");
        for (u32 i = 0; i < SM_HITBOXES; i++)   // (game_turn's ATTACKs are new hitboxes: they may hit the victim of the flight again, sp_simon_art 567)
            if (e->hit.hb[i].state != SM_HB_OFF) hitbox_clear_records(&e->hit.hb[i]);
    }
}

// The record of the throw shows the weapon at the owner's place after that tick's move (a throw in the air falls with its owner: the cross at sp_simon_air 565 sits 0.9 under the place the
// owner's pre-move place gives, the owner's fall of that tick; claim ult.simon.throw-place)
static void sx_place(const Entity *owner, Entity *e)
{
    f32 lr = (f32)owner->posture.facing;
    bool axe = sx_axe_kind(e->art.kind);
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * (axe ? 11.0003F : 11.985F), owner->posture.pos.y + (axe ? 14.6753F : 9.538F), 0.0F);
}
void ult_sx_fresh(World *w, Entity *e)
{
    const Entity *own = world_entity(w, e->art.spawner);
    if (own && sx_kind(e->art.kind) && ult_art(e)->status == ULT_WS_SX_FLY) sx_place(own, e);
}

// ArticleModule::shoot: the held axe / cross is let go
static void sx_shoot(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_SX_HAVED) return;
    f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    if (sx_axe_kind(e->art.kind)) {
        const char *pm = "param_axe";
        a->init_life = a->life = (s32)ult_vl(w, e, pm, "life");
        e->art.life = (f32)a->life;
        f32 sp = ult_vl(w, e, pm, "throw_speed"), ang = ult_vl(w, e, pm, "throw_angle") * (ULT_PI / 180.0F), sn, cs;
        ult_sincos(ang, &sn, &cs);
        a->speed[0] = lr * sp * cs;
        a->speed[1] = sp * sn;
        SX_ROT(a) = -lr * ult_vl(w, e, pm, "rot_speed");
        SX_ANG(a) = 0.0F;
        sx_place(owner, e);
    } else {
        const char *pm = "param_cross";
        bool flick = false;
        (void)ult_wk_get_flag(ult_cext(owner), 0x2100000Cu, &flick);   // FIGHTER_SIMON_STATUS_SPECIAL_S_FLAG_FLICK
        f32 sp = ult_vl(w, e, pm, flick ? "speed_flick" : "speed"), rs = ult_vl(w, e, pm, flick ? "rot_speed_flick" : "rot_speed");
        a->init_life = a->life = (s32)ult_vl(w, e, pm, flick ? "life_flick" : "life");
        e->art.life = (f32)a->life;
        SX_TURN_FRAME(a) = (s32)ult_vl(w, e, pm, flick ? "turn_frame_flick" : "turn_frame");
        SX_STAY(a) = 0;
        SX_STAYED(a) = 0;
        SX_SPEED(a) = sp;
        a->speed[0] = lr * sp;
        a->speed[1] = 0.0F;
        SX_ROT(a) = lr * rs;
        a->pkf[3] = rs;
        a->pkf[4] = 0.0F;   // the brake of the speed
        if (flick) a->power_mul = ult_vl(w, e, pm, "attack_mul_flick");   // Attack.set_power_mul_status (the knockback's damage term takes it whole, as the flicked boomerang's: sp_richter_art 528, 98.98)
        SX_ANG(a) = 0.0F;
        sx_place(owner, e);
    }
    a->hitlag = 0;
    a->fresh = 1;
    set_status(w, e, ULT_WS_SX_FLY);
    sx_have_axe(owner, e, false);
}

static void sx_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    if (a->status == ULT_WS_SX_HAVED) { e->situation = SM_AIR; script_step(w, e, &e->scripts[0], a->rate, was); return; }
    if (sx_axe_kind(e->art.kind)) {
        const char *pm = "param_axe";
        a->life--;
        e->art.life = (f32)a->life;
        if (a->life <= 0) { a->ended = 1; return; }   // (the sub-status: the life counted out removes it)
        a->speed[0] = t3_brake(a->speed[0], ult_vl(w, e, pm, "brake_x"));
        a->speed[1] -= ult_vl(w, e, pm, "gravity");
        if (a->speed[1] < -ult_vl(w, e, pm, "limit_gravity")) a->speed[1] = -ult_vl(w, e, pm, "limit_gravity");
        SX_ANG(a) += SX_ROT(a);
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    const char *pm = "param_cross";
    f32 lr = (f32)e->posture.facing;
    if (a->status == ULT_WS_SX_FLY) {
        s32 comp = (s32)ult_vl(w, e, pm, "speed_comp_frame");
        if (comp > 0 && SX_TURN_FRAME(a) - 1 == comp - 1) a->pkf[4] = SX_SPEED(a) / (f32)comp;   // the brake of the normal energy, to a stop (set in the update that counts the frame to comp - 1)
        if (a->pkf[4] > 0.0F) a->speed[0] = t3_brake(a->speed[0], a->pkf[4]);
        SX_ANG(a) += SX_ROT(a);
        if (--SX_TURN_FRAME(a) <= 0) {   // (the update that counts it out: the last turn of the flight is made, then TURN)
            set_status(w, e, ULT_WS_SX_TURN);
            return;
        }
    } else {   // TURN
        a->life--;
        e->art.life = (f32)a->life;
        if (a->life <= 0) { a->ended = 1; return; }
        s32 tc = (s32)ult_vl(w, e, pm, "turn_speed_comp_frame");
        if (!SX_STAYED(a) && --SX_STAY(a) <= 0) SX_STAYED(a) = 1;   // the stay is over: the pull begins in this update
        if (SX_STAYED(a) && tc > 0) {
            a->speed[0] += SX_SPEED(a) / (f32)tc * -lr;
            f32 lim = SX_SPEED(a);
            if (a->speed[0] * -lr > lim) a->speed[0] = lim * -lr;
            f32 rt = a->pkf[3] * ult_vl(w, e, pm, "rot_speed_turn_mul"), rs = a->pkf[3];
            f32 step = (rt - rs) / (f32)tc;   // the turn eases from rot_speed x mul to rot_speed
            f32 cur = SX_ROT(a) * lr < 0.0F ? -SX_ROT(a) * lr : SX_ROT(a) * lr;   // magnitude
            cur -= step;
            if (cur < rs) cur = rs;
            SX_ROT(a) = -lr * cur;
        }
        SX_ANG(a) += SX_ROT(a);
    }
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static void sx_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (!sx_cross_kind(e->art.kind) || a->status != ULT_WS_SX_TURN) return;
    // the main loop of TURN: within 9 of the owner's waist the cross is taken back (caught, then gone)
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || own->game != SM_GAME_ULTIMATE) return;
    const UltChar *oc = ult_char(w, own);
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, own, m);
    for (u32 b = 0; b < nb && b < oc->skel.njoints; b++) {
        if (oc->bone_hash[b] != H("waist")) continue;
        f32 dx = m[b].m[3][0] - e->posture.pos.x, dy = m[b].m[3][1] - e->posture.pos.y, dz = m[b].m[3][2] - e->posture.pos.z;
        if (sm_sqrtf(dx * dx + dy * dy + dz * dz) < 9.0F) {
            // ref: lua2cpp_simon simon_cross S_TURN main loop: the owner is told (LinkEvent 0x18aebe7bb7); one that takes it (a plain stand: claim ult.simon.cross-catch) goes to SPECIAL_S2
            // (486) and the cross is HAVED in its hand until that status's end removes it; any other owner does not answer and the cross is taken away (sp_simon_cross 501)
            if (ult_cext(own)->status == UST_WAIT) {
                f32 sp0 = a->speed[0];
                hitbox_clear_all(&e->hit);
                set_status(w, e, ULT_WS_SX_HAVED);
                a->speed[0] = sp0;   // (the HAVED cross keeps the speed it was caught with in the trace's vel: 1.8 at sp_simon_cross 501)
                ult_change_status(w, own, ULT_SIMON_STATUS_SPECIAL_S2);
            } else {
                a->ended = 1;
            }
        }
        return;
    }
}

static void sx_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.outcome & SM_AOUT_SHIELD) { a->ended = 1; return; }
    a->hitlag = t3_victim_lag(w, e);   // (it stops for the victim's stop and goes on)
}

static void t3_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (sx_kind(d->kind)) { sx_generate(w, owner, e, d); return; }
    if (rbeam_kind(d->kind)) { rb_generate(w, owner, e, d); return; }
    if (kjball_kind(d->kind)) { kj_generate(w, owner, e, d); return; }
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    if (kball_kind(d->kind)) {
        // the muzzle joint's place at the shot's motion frame: (10.7959, 10.7389) at frame 29 (the ground shots), (10.8683, 10.8042) at 29.25 (the air shot that lands on its 11th frame,
        // sp_krool_air 394), a slope of (0.2886, 0.2604) a frame (a two-point fit; claim ult.krool.air-ball-spawn)
        f32 mfr = ult_cext(owner)->frame - 29.0F;
        if (mfr < -0.5F || mfr > 0.5F) mfr = 0.0F;
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * (10.795868F + 0.288588F * mfr), owner->posture.pos.y + 10.738861F + 0.26043F * mfr, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        a->speed[0] = lr * ult_vl(w, owner, d->params, "start_spd_x");
        a->speed[1] = 0.0F;
        IB_BOUNDS(a) = 0;
        e->situation = SM_AIR;
        set_status(w, e, ULT_WS_IB_SHOOT);
    }
}

static void t3_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (kjball_kind(e->art.kind)) { kj_status(w, e, status); return; }
    if (sx_kind(e->art.kind)) { sx_status(w, e, status); return; }
    if (rbeam_kind(e->art.kind)) { xart_motion(w, e, "fly", "game_fly"); return; }
    if (kball_kind(e->art.kind)) {
        if (status == ULT_WS_IB_SHOOT) {
            xart_motion(w, e, "shoot", "game_shoot");
        } else if (status == ULT_WS_IB_HOP) {
            e->posture.facing = -e->posture.facing;   // (HOP main: Posture.reverse_lr)
            xart_motion(w, e, "hop", "game_hop");
        } else {   // END: the motion "end"; the attack stays up, the weapon is gone at the next update (loop +0x301d0: frame 1)
            a->motion = H("end");
            a->frame = 0.0F;
        }
    }
}

static void t3_act(World *w, Entity *e)
{
    if (kjball_kind(e->art.kind)) { kj_act(w, e); return; }
    if (sx_kind(e->art.kind)) { sx_act(w, e); return; }
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    if (rbeam_kind(e->art.kind)) {
        a->frame += a->rate;
        a->life--;
        e->art.life = (f32)a->life;
        if (a->life <= 0) { a->ended = 1; return; }   // (the sub-status: life out -> removed)
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (kball_kind(e->art.kind)) {
        if (a->status == ULT_WS_IB_END) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        a->life--;
        e->art.life = (f32)a->life;
        const char *pm = "param_ironball";
        a->speed[0] = t3_brake(a->speed[0], ult_vl(w, e, pm, "start_brake_x"));   // (SHOOT's energy and HOP's x wear off alike: 0.005 a tick)
        if (a->status == ULT_WS_IB_HOP) {
            a->speed[1] -= ult_vl(w, e, pm, "hop_acl_y");
            f32 mx = ult_vl(w, e, pm, "hop_max_spd_y");
            if (a->speed[1] < -mx) a->speed[1] = -mx;
        }
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
}

static void t3_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    (void)w;
    if (kball_kind(e->art.kind) || kjball_kind(e->art.kind) || rbeam_kind(e->art.kind) || (sx_kind(e->art.kind) && a->status != ULT_WS_SX_HAVED)) {
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->situation = SM_AIR;
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
}

static void t3_collide(World *w, Entity *e)
{
    if (kjball_kind(e->art.kind)) { kj_collide(w, e); return; }
    if (sx_kind(e->art.kind)) { sx_collide(w, e); return; }
    UltArticle *a = ult_art(e);
    if (kball_kind(e->art.kind)) {
        const char *pm = "param_ironball";
        if (a->status == ULT_WS_IB_END) return;
        if (a->life <= 0) { set_status(w, e, ULT_WS_IB_END); return; }   // (the loops' life test: END in the update the life runs out)
        f32 y = 0.0F;
        if (a->speed[1] <= 0.0F && t3_floor(w, e, IB_RADIUS, &y)) {
            e->posture.pos.y = y;
            e->situation = SM_GROUND;
            if (a->status == ULT_WS_IB_SHOOT) {   // a touch in flight: HOP by FLAG_HOP (no bound counted; untraced, the bound's numbers)
                a->speed[0] *= ult_vl(w, e, pm, "bound_mul_spd_x");
                a->speed[1] = -a->speed[1] * ult_vl(w, e, pm, "bound_mul_spd_y");
                set_status(w, e, ULT_WS_IB_HOP);
            } else if ((s32)ult_vl(w, e, pm, "bound_count") > IB_BOUNDS(a)) {   // the kinetic type again: x and y at bound_mul of the way it came
                a->speed[0] *= ult_vl(w, e, pm, "bound_mul_spd_x");
                a->speed[1] = -a->speed[1] * ult_vl(w, e, pm, "bound_mul_spd_y");
                IB_BOUNDS(a)++;
            } else {
                e->situation = SM_AIR;   // (END's record is not on the ground: sp_krool_art 481)
                a->speed[1] *= 2.0F;   // (END's record shows the speed twice: -0.1125 -> -0.225, sp_krool_art 481; a fit)
                set_status(w, e, ULT_WS_IB_END);
            }
        }
        return;
    }
}

// A hit (or shield contact) of a wave 6 weapon's hitbox
static void t3_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (kjball_kind(e->art.kind)) { kj_hit(w, e); return; }
    if (sx_kind(e->art.kind)) { sx_hit(w, e); return; }
    if (rbeam_kind(e->art.kind)) { if (e->art.outcome & SM_AOUT_SHIELD) a->ended = 1; return; }   // (it pierces)
    u32 out = e->art.outcome;
    if (kball_kind(e->art.kind)) {
        if (out & SM_AOUT_SHIELD) { a->ended = 1; return; }
        if (a->status != ULT_WS_IB_SHOOT) return;   // (the hop's attack goes on; the victim it hit once is not hit again)
        const char *pm = "param_ironball";
        a->hitlag = t3_victim_lag(w, e);
        a->speed[0] = -a->speed[0] * ult_vl(w, e, pm, "reflect_mul_spd_x");
        a->speed[1] = ult_vl(w, e, pm, "reflect_hop_spd_max");
        set_status(w, e, ULT_WS_IB_HOP);
        for (u32 i = 0; i < SM_HITBOXES; i++)   // (the hop's hitbox is made in this update: its sweep starts where it stands, sp_krool_art 411; it keeps the hit's record: the same attack)
            if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].pos_prev = e->hit.hb[i].pos;
        return;
    }
    a->ended = 1;
}

// The late phase of a wave 6 weapon (after the tick's hits)
static void t3_late(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    if (kjball_kind(e->art.kind) && a->hitlag > 0) a->notest = 1;   // (a weapon in its hit stop is frozen whole: its new hitbox is not tested, then cleared by the script, sp_koopajr_art 433 .. 443; claim ult.weapon.lag-untested)
}

// The place of a hitbox that rides the model (the axe's head, the cross's arms): *p is replaced
static void t3_place_hb(World *w, Entity *e, u32 slot, Vec3 *p)
{
    (void)w;
    if (sx_kind(e->art.kind)) sx_place_hb(e, slot, p);
}

// ArticleModule::shoot on a wave 6 weapon the owner holds
static bool t3_shoot(World *w, Entity *owner, Entity *e)
{
    if (sx_kind(e->art.kind)) sx_shoot(w, owner, e);
    return true;
}

// A thrown weapon has left the owner's ArticleModule (ArticleModule::remove_exist leaves it): the axe and the cross once let go
static bool t3_released(const Entity *x) { return sx_kind(x->art.kind) && ult_cart(x)->status != ULT_WS_SX_HAVED; }
static bool t3_cross(s32 kind) { return sx_cross_kind(kind); }
