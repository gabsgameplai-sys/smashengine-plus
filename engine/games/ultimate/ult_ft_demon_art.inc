// ult_ft_demon_art.inc — Kazuya's Devil Blaster (research/ultimate/status_interpreter.md section 53g). Included by ult_article.c after ult_ft_pikmin_art_chain.inc; the dbl_* functions are
// called from the flare1 sites of xart_status / xart_act / xart_move / xart_collide (the blaster is a straight flier like Sephiroth's flame, but it goes on through what it hits).
//
// The Devil Blaster (claim ult.demon.blaster, read off sp_demon_nhit 367 .. 383 and lua2cpp_demon demon_blaster FLY): made by the neutral special's game script (generate_article at frame 11 of
// SPECIAL_N_GROUND_SHOOT, frame 14 of the air one) at Kazuya's head, flying at param_blaster speed (10) along the shot's degree (param_special_n degree_n 0 / degree_hi 22 / degree_lw -12.5 on the
// floor, degree_n_air -15 / degree_hi_air 0 / degree_lw_air -30 in the air) for param_blaster life (17) ticks; its boxes are the agent's game_fly* scripts. It ends on its life or on a stage line
// (FLY -> STAY, motion hit_ground, gone a tick later).
static const char *const kDblMotion[6] = { "fly_n", "fly_hi", "fly_lw", "fly_air_n", "fly_air_hi", "fly_air_lw" };
static const char *const kDblScript[6] = { "game_flyn", "game_flyhi", "game_flylw", "game_flyairn", "game_flyairhi", "game_flyairlw" };

// ref: lua2cpp_demon demon_blaster FLY main (the motion by BLASTER_IW_INT_TYPE) and init (the speed from BLASTER_IW_FLOAT_SPEED_X / _Y)
static void dbl_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    bool air = owner->situation != SM_GROUND;
    const UltMotionDef *md = ult_motion_def(w, owner, ult_cext(owner)->motion);
    u64 k = md ? md->kind : 0;
    s32 type = (k == H("special_n_hi") || k == H("special_air_n_hi")) ? 1 : (k == H("special_n_lw") || k == H("special_air_n_lw")) ? 2 : 0;
    static const char *const kDegG[3] = { "degree_n", "degree_hi", "degree_lw" }, *const kDegA[3] = { "degree_n_air", "degree_hi_air", "degree_lw_air" };
    f32 deg = ult_vl(w, owner, "param_special_n", air ? kDegA[type] : kDegG[type]), sn, cs;
    ult_sincos(deg * (ULT_PI / 180.0F), &sn, &cs);
    f32 sp = ult_vl(w, owner, d->params, "speed");
    a->speed[0] = lr * sp * cs;
    a->speed[1] = sp * sn;
    a->pkw[1] = (air ? 3 : 0) + type;
    Vec3 p = owner->posture.pos;
    (void)ult_joint_world(w, owner, H("head"), &p);
    // ref: param_special_n blaster_offset_x / _y (_air): the place over the head joint (sp_demon_nhit 367: the head at y 16.1056, the shot at 17.2056)
    f32 ox = ult_vl(w, owner, "param_special_n", air ? "blaster_offset_x_air" : "blaster_offset_x"), oy = ult_vl(w, owner, "param_special_n", air ? "blaster_offset_y_air" : "blaster_offset_y");
    e->posture.pos = e->posture.pos_prev = v3(p.x + lr * ox, p.y + oy, 0.0F);   // (in the air the game's is 0.67 higher at the cast: the fighter's next step, divergence ult.demon.blaster-posture)
    a->pkf[0] = p.x;   // (the head joint the shot follows while the special's FOLLOW_NODE flag is on: dbl_follow)
    a->pkf[1] = p.y;
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
    a->air = air;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    set_status(w, e, ULT_WS_DBL_FLY);
}

static void dbl_motion(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (status == ULT_WS_DBL_FLY) {
        xart_motion(w, e, kDblMotion[a->pkw[1]], kDblScript[a->pkw[1]]);
    } else {
        hitbox_clear_all(&e->hit);
        xart_motion(w, e, "hit_ground", "game_hitground");
    }
}

static void dbl_act(World *w, Entity *e, f32 was)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_WS_DBL_STAY) { a->ended = 1; return; }
    a->frame += a->rate;
    a->life--;
    script_step(w, e, &e->scripts[0], a->rate, was);
}

// ref: the special's game script raises FIGHTER_DEMON_STATUS_SPECIAL_N_FLAG_FOLLOW_NODE (frame 11 .. 30 on the floor, 14 .. 30 in the air): the shot moves with the head joint while it is on (sp_demon_air 354 ..
// 369: the item's steps differ from its speed by the head's own steps, which the pose of the cast carries)
static void dbl_follow(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    bool ok, on = false;
    u32 id = ult_lua_cval("FIGHTER_DEMON_STATUS_SPECIAL_N_FLAG_FOLLOW_NODE", &ok);
    if (!own || !ok || !ult_wk_get_flag(ult_cext(own), id, &on) || !on) return;
    Vec3 p = own->posture.pos;
    if (!ult_joint_world(w, own, H("head"), &p)) return;
    e->posture.pos.x += p.x - a->pkf[0];
    e->posture.pos.y += p.y - a->pkf[1];
    a->pkf[0] = p.x;
    a->pkf[1] = p.y;
}

static void dbl_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_DBL_FLY) return;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    dbl_follow(w, e);
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

// ref: lua2cpp_demon demon_blaster FLY.main.loop: the life out ends it; a stage line in the rhombus (map_collision_blaster; the first 6 frames only the way it flies) makes STAY
static void dbl_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_DBL_FLY) return;
    if (a->life <= 0) { a->ended = 1; return; }
    f32 up = ult_vl(w, e, "map_collision_blaster", "up"), down = ult_vl(w, e, "map_collision_blaster", "down"), half = ult_vl(w, e, "map_collision_blaster", "half_width");
    s32 side = a->status_frame <= 6 ? e->posture.facing : 0;
    if (rhombus_touch(w, e, up, down, half, side)) {
        a->speed[0] = a->speed[1] = 0.0F;
        e->art.outcome |= SM_AOUT_STAGE;
        set_status(w, e, ULT_WS_DBL_STAY);
    }
}
