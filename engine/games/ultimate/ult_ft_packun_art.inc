// ult_ft_packun_art.inc — Piranha Plant's spike ball (Ptooie) (research/ultimate/status_interpreter.md section 23a). Included at the end of ult_article.c after
// ult_article_tier2.inc; the w5_* functions forward the kind to the ps_* functions below.

// ref: lua2cpp_packun packun_spikeball START (pre +0x3ed30 AIR / NORMAL; main +0x3ef80: the ball's model is constrained to the plant's `top`, the motion start / start_air; the plant's SPECIAL_N loop
// makes it from the motion script's GENERATE_ARTICLE_SPIKEBALL flag), LOOP (main +0x3f910: the motion loop at param_spikeball loop_motion_rate 1.4, the ball rises by its animation lower_offset_y (25)
// over the plant: the item stands at (0, 25) of it), WAIT (init +0x41790, main +0x3fef0: the normal energy: accel -wait_accel_y (0.3), stable down to wait_speed_y_max (1.7); the plant's SPECIAL_N_WAIT
// main sends it there with the msc command 0x2e70a9644c). Made at the plant's feet at frame 9.6 of its start (sp_packun_art 348: (36, 0.01), life 120, the hitbox (14, size 5, angle 55, kbg 80, bkb 50)
// from the next record); START rides the model: the hitbox follows the ball's animation (kPsStart, the offsets from the plant, anim frames 1, 2.4 .. 17.8); LOOP: the hitbox follows kPsLoop from the item
// (the plant + (0, 25)), anim frame 1.4 a tick; WAIT: it falls from where the loop was (the track's place at the tick) accelerating 0.3 a tick to 1.7 and is caught by the plant at its head (the
// ball's y under ~16.4: the tap's last record is 17.41, the hold's 17.14, their next steps 15.71 / 15.44), which puts the plant into SPECIAL_N_END the same tick. Claims ult.packun.ball-*.
static const f32 kPsStart[13][2] = { { 0.40024f, 22.24580f }, { 0.40902f, 23.28760f }, { 0.39870f, 23.27420f }, { 0.35064f, 22.52512f }, { 0.27994f, 21.60442f }, { 0.21011f, 21.02730f }, { 0.16903f, 20.90898f }, { 0.19480f, 21.01706f }, { 0.33741f, 21.61728f }, { 0.53109f, 22.92638f }, { 0.69284f, 24.85650f }, { 0.67964f, 27.28263f }, { 0.32507f, 29.89471f } };
static const f32 kPsLoop[50][2] = { { -0.53944f, 8.79613f }, { -1.00521f, 10.08528f }, { -0.38526f, 11.41278f }, { 0.38877f, 12.76298f }, { 1.08685f, 14.11510f }, { 1.44632f, 15.45100f }, { 1.17514f, 16.74356f }, { 0.61924f, 17.98158f }, { 0.02265f, 19.13890f }, { -0.32987f, 20.19490f }, { -0.28138f, 21.09840f }, { 0.08055f, 21.88694f }, { 0.45196f, 22.60476f }, { 0.58920f, 23.25008f }, { 0.42767f, 23.82624f }, { 0.15250f, 24.34330f }, { -0.04913f, 24.79212f }, { -0.01317f, 25.18826f }, { 0.29991f, 25.52916f }, { 0.66797f, 25.81844f }, { 0.86193f, 26.06430f }, { 0.56636f, 26.26096f }, { 0.00547f, 26.42060f }, { -0.47164f, 26.54250f }, { -0.51586f, 26.63014f }, { -0.15939f, 26.69000f }, { 0.32704f, 26.71976f }, { 0.61260f, 26.72824f }, { 0.51753f, 26.71634f }, { 0.19975f, 26.68762f }, { -0.16632f, 26.66420f }, { -0.39963f, 26.69356f }, { -0.29732f, 26.76618f }, { 0.29634f, 26.88026f }, { 0.99425f, 27.02928f }, { 1.36202f, 27.20400f }, { 1.06073f, 27.40242f }, { 0.44311f, 27.61414f }, { -0.21971f, 27.83418f }, { -0.61137f, 28.05599f }, { -0.51026f, 28.27340f }, { 0.10293f, 28.47816f }, { 0.83713f, 28.66632f }, { 1.37769f, 28.82954f }, { 1.42455f, 28.96130f }, { 1.01628f, 29.05890f }, { 0.32236f, 29.10722f }, { -0.38020f, 29.10906f }, { -0.85770f, 29.05276f }, { -0.91409f, 28.93180f } };

#define PS_LIFE 120
#define PS_CATCH_Y 16.4F   // (above the plant's feet: the ball under this is caught)
#define PS_K(a) ((a)->pkw[0])   // ticks in the status (START: since the first record, LOOP: the track index)
#define PS_DIR(a) ((a)->pkw[1])     // SHOOT / HOP: the way it was blown (+1 / -1)
#define PS_BLOW(a) ((a)->pkw[2])    // SHOOT: the ticks the plant's breath has pushed it
#define PS_BOUNDS(a) ((a)->pkw[3])  // HOP: the floor touches (the HOP's own entry the first)
#define PS_SHOT(a) ((a)->pkw[4])    // WAIT: the plant's shoot_exist came this tick (SHOOT after the update's fall)
#define PS_BREATH(a) ((a)->pkw[5])  // SHOOT: the plant's FLAG_SHOOT_BLOW_SPIKEBALL as the last update saw it
#define PS_GRAV(a) ((a)->pkf[1])    // WAIT under SPECIAL_N_SHOOT: the fall's accel
#define PS_DIST(a) ((a)->pkf[2])    // the ball's distance from the plant as SPECIAL_N_SHOOT began
#define PS_RADIUS 4.5F              // its floor touch: 4.5103 over the line in every bound (sp_packun_shootfwd 479 .. 496)
#define PS_SHOOT_ST 0x1E3           // the plant's SPECIAL_N_SHOOT
static f32 ps_lerp01(f32 v, f32 near, f32 far) { f32 t = far > near ? (v - near) / (far - near) : 0.0F; return t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t; }

static bool pspike_kind(s32 kind) { return kind == ULT_WK_PACKUN_SPIKEBALL; }

static void ps_hitbox(Entity *e, Vec3 p)
{
    UltArticle *a = ult_art(e);
    if (!hitbox_activate(&e->hit, 0, 0)) return;
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = 14.0F, hb->angle = 55, hb->kbg = 80.0F, hb->bkb = 50.0F, hb->wkb = 0.0F, hb->radius = 5.0F;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    // (both situations: the box carried no situation mask, so hitbox_applies refused every fighter, on the floor or in the air, and the ball went through Fox
    // (the playtest of 2026-12-21, piranhaplant-fox 2: (35.9, 5.0) over Fox at (35.9, 0) with nothing recorded). The ball's ATTACK is the plain projectile's
    // COLLISION_SITUATION_MASK_GA, as every other weapon of the sim; claim ult.packun.ball-situation)
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->hitlag_mul = 1.2F, hb->sdi_mul = 0.0F;
    hb->pos = hb->pos_prev = p;
    a->hb_attr[0] = 0x15a2c502b3ULL;   // (the recordings' element: hash40 of the ball's collision attr)
}

// the ball's hitbox place for this tick (START and LOOP follow the model's animation, WAIT is the item)
static Vec3 ps_place_st(World *w, const Entity *e, s32 st)
{
    const UltArticle *a = ult_cart(e);
    const Entity *own = world_entity(w, e->art.spawner);
    f32 ox = own ? own->posture.pos.x : e->posture.pos.x, oy = own ? own->posture.pos.y : e->posture.pos.y;
    if (st == ULT_WS_PBALL_START) {
        s32 k = PS_K(a) - 1;
        if (k < 0) k = 0;
        if (k > 12) k = 12;
        return v3(ox + kPsStart[k][0], oy + kPsStart[k][1], own ? own->posture.pos.z : 0.0F);   // (the hitbox rides the plant's depth, the item does not: sp_packun_ptooie 381)
    }
    if (st == ULT_WS_PBALL_LOOP) {
        s32 k = PS_K(a);
        if (k > 49) k = 49;
        return v3(ox + kPsLoop[k][0], oy + 25.0F + kPsLoop[k][1], 0.0F);
    }
    return e->posture.pos;
}

static Vec3 ps_place(World *w, const Entity *e) { return ps_place_st(w, e, ult_cart(e)->status); }

static void ps_generate(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = PS_LIFE;
    e->art.life = (f32)PS_LIFE;
    a->air = owner->situation != SM_GROUND;
    PS_K(a) = 0;
    a->pkf[0] = 0.0F;
    e->situation = SM_AIR;
    set_status(w, e, ULT_WS_PBALL_START);
}

static void ps_shoot_hitbox(Entity *e, bool late);
static void ps_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    Vec3 from = ps_place_st(w, e, a->prev_status);   // (where the status before had the ball)
    PS_K(a) = 0;
    a->speed[0] = a->speed[1] = 0.0F;
    if (status == ULT_WS_PBALL_START) {
        a->motion = H("start");
        a->frame = 0.0F;
        a->rate = 1.0F;
    } else if (status == ULT_WS_PBALL_LOOP) {
        // the track is where the START ended: the LOOP's item stands 25 over the plant, its animation from frame 0 at loop_motion_rate
        Entity *own = world_entity(w, e->art.spawner);
        if (own) e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x, own->posture.pos.y + ult_vl(w, e, "param_spikeball", "lower_offset_y"), 0.0F);
        a->motion = H("loop");
        a->frame = 0.0F;
        a->rate = ult_vl(w, e, "param_spikeball", "loop_motion_rate");
    } else if (status == ULT_WS_PBALL_WAIT) {
        // released where the loop's track is (the tap's: (35.461, 33.806) at the first tick of the loop; the hold's, the 49th: (35.086, 53.942))
        e->posture.pos_prev = e->posture.pos = from;
        // ref: packun_spikeball WAIT init (+0x41790): the fall's limit is speed_y_max (4.0) while the plant is in SPECIAL_N_SHOOT (483), else wait_air_speed_y_max
        // (3.0: sp_packun_air 359) with the plant in the air, wait_speed_y_max on the ground (1.7); claim ult.packun.ball-wait-limit
        {
            const Entity *fo = world_entity(w, e->art.spawner);
            const char *key = "wait_speed_y_max";
            if (fo && fo->kind == SM_KIND_FIGHTER) key = ult_cext(fo)->status == PS_SHOOT_ST ? "speed_y_max" : fo->situation == SM_AIR ? "wait_air_speed_y_max" : "wait_speed_y_max";
            a->pkf[0] = ult_vl(w, e, "param_spikeball", key);
            // blown (claim ult.packun.ball-shoot): the fall's accel is wait_gravity_near (0.1) .. _far (0.41) by the ball's distance from the plant, wait_near_range (30) .. wait_far_range (60), so
            // that it reaches the mouth as the shoot motion's game script shoots it (sp_packun_holdmove 381 .. 390: 0.3152 at 50.82, 641: 0.2570 at 45.20; sp_packun_blow 846: 0.1943 at 39.12);
            // the way it is blown: the plant's facing, turned when SHOOT_FRONT (0x2100000C) is off (the stick against the facing)
            PS_GRAV(a) = 0.0F;
            if (fo && fo->kind == SM_KIND_FIGHTER && ult_cext(fo)->status == PS_SHOOT_ST) {
                f32 dx = e->posture.pos.x - fo->posture.pos.x, dy = e->posture.pos.y - fo->posture.pos.y;
                PS_DIST(a) = sm_sqrtf(dx * dx + dy * dy);
                f32 t = ps_lerp01(PS_DIST(a), ult_vl(w, e, "param_spikeball", "wait_near_range"), ult_vl(w, e, "param_spikeball", "wait_far_range"));
                f32 gn = ult_vl(w, e, "param_spikeball", "wait_gravity_near"), gf = ult_vl(w, e, "param_spikeball", "wait_gravity_far");
                PS_GRAV(a) = gn + (gf - gn) * t;
                bool front = false;
                (void)ult_wk_get_flag(ult_cext(fo), 0x2100000Cu, &front);
                PS_DIR(a) = front ? fo->posture.facing : -fo->posture.facing;
            }
        }
        a->motion = H("wait");
        a->frame = 0.0F;
        a->rate = 1.0F;
    }
    else if (status == ULT_WS_PBALL_SHOOT) {
        a->motion = H("shoot");
        a->frame = 0.0F;
        PS_BLOW(a) = 0, PS_BREATH(a) = 0;
    } else if (status == ULT_WS_PBALL_HOP) {   // (its motion stands: the shoot's frame stays, sp_packun_shootfwd 479 ..)
        a->rate = 0.0F;
    }
    if (status == ULT_WS_PBALL_SHOOT) {
        hitbox_clear_all(&e->hit);
        ps_shoot_hitbox(e, false);
    } else if (status == ULT_WS_PBALL_HOP) {
        // (the box goes on)
    } else if (status != ULT_WS_PBALL_START) {   // (a new status starts the hitbox over: its first record shows no sweep)
        hitbox_clear_all(&e->hit);
        ps_hitbox(e, ps_place_st(w, e, status));
    }
}

// SHOOT's boxes (the ball's game script for its motion "shoot"): 14 damage, base 50, radius 3.8 to frame 4, then 18, base 45, radius 5 (sp_packun_holdmove 391 .. 395)
static void ps_shoot_hitbox(Entity *e, bool late)
{
    ps_hitbox(e, e->posture.pos);
    Hitbox *hb = &e->hit.hb[0];
    hb->damage = late ? 18.0F : 14.0F, hb->bkb = late ? 45.0F : 50.0F, hb->radius = late ? 5.0F : 3.8F;
}

// ArticleModule::shoot_exist in the plant's shoot motion: the ball, at the mouth, takes SHOOT (claim ult.packun.ball-shoot). Its speed: shoot_speed_x / _y from _max (2.2, 1.8) at
// shoot_speed_max_near_range (30) to _min (0.5, 0.4) at shoot_speed_min_far_range (60) of the distance SPECIAL_N_SHOOT began at; its motion's rate 1 + (shoot_speed_max_motion_rate - 1) x the
// same blend (1.153 at 50.82). Exact for holds of 40 ticks or more (sp_packun_holdmove 391, sp_packun_blow 391 / 631 / 1111); a shorter hold blows it slower than the distance says
// (divergence ult.packun.spikeball-shoot-speed)
static bool ps_shoot(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->ended || a->status != ULT_WS_PBALL_WAIT || PS_DIR(a) == 0) return true;
    (void)owner;
    PS_SHOT(a) = 1;   // (the ball falls this update as WAIT, then takes SHOOT unmoved: sp_packun_holdmove 391, (36.668, 33.494) = 390's place less the fall)
    return true;
}

static void ps_shoot_now(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 t = ps_lerp01(PS_DIST(a), ult_vl(w, e, "param_spikeball", "shoot_speed_max_near_range"), ult_vl(w, e, "param_spikeball", "shoot_speed_min_far_range"));
    f32 sx0 = ult_vl(w, e, "param_spikeball", "shoot_speed_x_max"), sx1 = ult_vl(w, e, "param_spikeball", "shoot_speed_x_min");
    f32 sy0 = ult_vl(w, e, "param_spikeball", "shoot_speed_y_max"), sy1 = ult_vl(w, e, "param_spikeball", "shoot_speed_y_min");
    s32 dir = PS_DIR(a);
    set_status(w, e, ULT_WS_PBALL_SHOOT);
    PS_DIR(a) = dir;
    a->speed[0] = (f32)dir * (sx0 + (sx1 - sx0) * t);
    a->speed[1] = sy0 + (sy1 - sy0) * t;
    a->rate = 1.0F + (ult_vl(w, e, "param_spikeball", "shoot_speed_max_motion_rate") - 1.0F) * (1.0F - t);
    e->posture.facing = dir;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    a->init_life = a->life = PS_LIFE;   // (its life counts from the shot: 120 there, 119 the update after)
    e->art.life = (f32)a->life;
}

// SHOOT and HOP, an update: SHOOT falls shoot_accel_y (0.13) a tick to speed_y_max (4) and, while the plant's game script holds FLAG_SHOOT_BLOW_SPIKEBALL (0x2100000E, its frames 12 .. 19),
// speeds up along the way it flies by n x (shoot_accel_max_near_range 0.08 .. shoot_accel_min_far_range 0.05 by the distance), at most shoot_accel_max (0.12), its n-th update of the breath
// (+0.0592, +0.1184, then 0.12 at 50.82; +0.0648, then 0.12 at 45.20); a floor under its radius puts it in HOP with
// no_hop_reflection_speed_x_mul (0.3) of its x speed and hop_speed_y (1.2) up. HOP falls accel_y (0.14) a tick; each floor touch bounces it back up at reflection_speed_mul (0.4) of the
// speed it came with (a bounce under hop_clear_attack_speed, 0.5, clears its box) and the touch after hop_life (5) bounces removes it (sp_packun_shootfwd 479 .. 505)
static void ps_fly(World *w, Entity *e, Entity *own)
{
    UltArticle *a = ult_art(e);
    PS_K(a)++;
    if (--a->life <= 0) { a->ended = 1; remove_weapon(w, e); return; }
    e->art.life = (f32)a->life;
    if (a->status == ULT_WS_PBALL_SHOOT) {
        a->frame += a->rate;
        bool blow = PS_BREATH(a) != 0, now = false;   // (the flag of the update before: the first push is the record where the plant shows frame 12)
        if (own && own->kind == SM_KIND_FIGHTER && ult_cext(own)->status == PS_SHOOT_ST) (void)ult_wk_get_flag(ult_cext(own), 0x2100000Eu, &now);
        PS_BREATH(a) = now;
        if (blow) {
            PS_BLOW(a)++;
            f32 t = ps_lerp01(PS_DIST(a), ult_vl(w, e, "param_spikeball", "shoot_speed_max_near_range"), ult_vl(w, e, "param_spikeball", "shoot_speed_min_far_range"));
            f32 a0 = ult_vl(w, e, "param_spikeball", "shoot_accel_max_near_range"), a1 = ult_vl(w, e, "param_spikeball", "shoot_accel_min_far_range");
            f32 acc = (f32)PS_BLOW(a) * (a0 + (a1 - a0) * t), mx = ult_vl(w, e, "param_spikeball", "shoot_accel_max");
            a->speed[0] += (f32)PS_DIR(a) * (acc < mx ? acc : mx);
        }
        a->speed[1] -= ult_vl(w, e, "param_spikeball", "shoot_accel_y");
    } else {
        a->speed[1] -= ult_vl(w, e, "param_spikeball", "accel_y");
    }
    f32 mx = ult_vl(w, e, "param_spikeball", "speed_y_max");
    if (a->speed[1] < -mx) a->speed[1] = -mx;
    f32 vx = a->speed[0];
    e->posture.pos.x += vx;
    e->posture.pos.y += a->speed[1];
    const Stage *st = world_stage(w);   // (past the blast zone it is gone, no record of it there: sp_packun_holdmove 457 at y -140.36, sp_packun_blow 697 at -143.25)
    if (st && (e->posture.pos.y < st->blast.bottom || e->posture.pos.y > st->blast.top || e->posture.pos.x < st->blast.left || e->posture.pos.x > st->blast.right)) {
        a->ended = 1;
        remove_weapon(w, e);
        return;
    }
    f32 fy = 0.0F;
    e->situation = SM_AIR;
    if (a->speed[1] < 0.0F && t3_floor(w, e, PS_RADIUS, &fy)) {
        e->posture.pos.y = fy;
        if (a->status == ULT_WS_PBALL_SHOOT) {
            set_status(w, e, ULT_WS_PBALL_HOP);
            a->speed[0] = vx * ult_vl(w, e, "param_spikeball", "no_hop_reflection_speed_x_mul");
            a->speed[1] = ult_vl(w, e, "param_spikeball", "hop_speed_y");
            PS_BOUNDS(a) = 1;
            a->life = (s32)ult_vl(w, e, "param_spikeball", "0x151c5fdfba");   // (HOP's life, 90: 93 -> 90 and 92 -> 90 at the entry, sp_packun_shootfwd 479, sp_packun_holdmove 670)
            e->art.life = (f32)a->life;
        } else if (PS_BOUNDS(a) >= (s32)ult_vl(w, e, "param_spikeball", "hop_life")) {
            a->ended = 1;
            remove_weapon(w, e);
            return;
        } else {
            f32 m = ult_vl(w, e, "param_spikeball", "reflection_speed_mul");
            a->speed[0] = vx * m;
            a->speed[1] = -a->speed[1] * m;
            PS_BOUNDS(a)++;
            e->situation = SM_GROUND;   // (the record of a bounce shows it on the ground, sp_packun_shootfwd 496, 502)
            if (sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]) < ult_vl(w, e, "param_spikeball", "hop_clear_attack_speed")) hitbox_clear_all(&e->hit);
        }
    }
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    if (a->status == ULT_WS_PBALL_SHOOT && a->frame >= 4.0F && e->hit.hb[0].damage < 18.0F) ps_shoot_hitbox(e, true);
}

static void ps_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (a->status == ULT_WS_PBALL_START) {
        a->frame += PS_K(a) == 0 ? 1.0F : 1.4F;   // (the first update of the model: 1, then 1.4 a tick)
        PS_K(a)++;
    } else if (a->status == ULT_WS_PBALL_LOOP) {
        a->frame += a->rate;
        PS_K(a)++;
    } else if (a->status == ULT_WS_PBALL_SHOOT || a->status == ULT_WS_PBALL_HOP) {
        ps_fly(w, e, own);
        return;
    } else {
        a->frame += 1.0F;
        PS_K(a)++;
        a->speed[1] = a->speed[1] - (PS_GRAV(a) > 0.0F ? PS_GRAV(a) : ult_vl(w, e, "param_spikeball", "wait_accel_y"));
        f32 mx = a->pkf[0] > 0.0F ? a->pkf[0] : ult_vl(w, e, "param_spikeball", "wait_speed_y_max");
        if (a->speed[1] < -mx) a->speed[1] = -mx;
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        // the plant catches it (its head): the ball goes and the plant ends the move; a plant that blows it (SPECIAL_N_SHOOT) shoots it from the mouth instead (ps_shoot)
        if (PS_SHOT(a)) {
            PS_SHOT(a) = 0;
            ps_shoot_now(w, e);
            return;
        }
        bool blowing = own && own->kind == SM_KIND_FIGHTER && ult_cext(own)->status == PS_SHOOT_ST;
        if (own && own->kind == SM_KIND_FIGHTER && !blowing && e->posture.pos.y < own->posture.pos.y + PS_CATCH_Y) {
            a->ended = 1;
            if (ult_cext(own)->status == 0x1E2 || ult_cext(own)->status == 0x1E1 || ult_cext(own)->status == 0x1E3) ult_change_status(w, own, 0x1E4);   // SPECIAL_N_END (WAIT, LOOP, SHOOT)
        }
    }
    if (e->hit.hb[0].state == SM_HB_OFF) ps_hitbox(e, ps_place(w, e));   // (the hitbox the plant's start gives from the second record; the track places it each frame: t2_place_hb)
}

static void ps_move(World *w, Entity *e)
{
    // the item rides the plant's `top` constraint while it starts: its place is the plant's after that tick's move, in the air and after a dash (sp_packun_air 335 .. 347, sp_packun_ptooie 381)
    const Entity *own = world_entity(w, e->art.spawner);
    if (ult_cart(e)->status == ULT_WS_PBALL_START && own && own->kind == SM_KIND_FIGHTER) e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x, own->posture.pos.y, 0.0F);
}

// ref: Packun::is_special_n_spikeball_changed_status(fighter) (main+0xE0E720): the plant's SPECIAL_N loops keep going while it answers true, the ball being in its START, LOOP or WAIT
bool ult_article_packun_ball_alive(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (article_is(w, owner, x, ULT_PACKUN_ARTICLE_SPIKEBALL) && pspike_kind(x->art.kind) && !ult_cart(x)->ended && ult_cart(x)->status <= ULT_WS_PBALL_WAIT) return true;
    }
    return false;
}

// FighterSpecializer_Packun::update_special_n_spikeball_pos: the place of the ball the plant is holding up (START, LOOP, WAIT)
bool ult_article_packun_ball_pos(World *w, Entity *owner, Vec2 *out)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (article_is(w, owner, x, ULT_PACKUN_ARTICLE_SPIKEBALL) && pspike_kind(x->art.kind) && !ult_cart(x)->ended && ult_cart(x)->status <= ULT_WS_PBALL_WAIT) {
            *out = (Vec2){ x->posture.pos.x, x->posture.pos.y };
            return true;
        }
    }
    return false;
}

// LinkModule::is_linked(NO_CONSTRAINT): the ball's model rides the plant (START, and the LOOP that rises over it)
bool ult_article_packun_ball_linked(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (article_is(w, owner, x, ULT_PACKUN_ARTICLE_SPIKEBALL) && pspike_kind(x->art.kind) && ult_cart(x)->status != ULT_WS_PBALL_WAIT && !ult_cart(x)->ended) return true;
    }
    return false;
}

// the plant's msc command 0x2e70a9644c (SPECIAL_N_WAIT / SPECIAL_N_SHOOT main): the ball takes the status named (WAIT)
void ult_article_packun_ball_event(World *w, Entity *owner, s32 status)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (article_is(w, owner, x, ULT_PACKUN_ARTICLE_SPIKEBALL) && pspike_kind(x->art.kind) && ult_cart(x)->status != status && ult_cart(x)->status <= ULT_WS_PBALL_WAIT) set_status(w, x, status);
    }
}

// where the track puts the ball's hitbox 0 this frame (the framework places the others from the script's offsets)
static void ps_place_hb(World *w, Entity *e, u32 slot, Vec3 *p)
{
    if (slot == 0) *p = ps_place(w, e);
}
