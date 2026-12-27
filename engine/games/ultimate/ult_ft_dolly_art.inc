// ult_ft_dolly_art.inc — research/ultimate/status_interpreter.md section 64a: Terry's super specials' articles, the Power Geyser's pillar (dolly_burst) and Buster Wolf's
// flame (dolly_fire). Included by ult_article.c after ult_ft_demon_art.inc; the dly_* functions are called from the dbl sites of xart_status / xart_act / xart_move / xart_collide.
//
// The pillar (claim ult.dolly.burst, read off sp_dolly_w47f_geyser 381 .. 400): made by the game script of SUPER_SPECIAL (generate_article at frame 20) param_super_special burst_offset_z (23)
// in front of Terry; its motion `super_special` and the boxes of its game script run for param_burst life (10) ticks.
enum { ULT_WS_DLY_REGULAR = 0, ULT_WS_DLY_HIT = 1 };

static void dly_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    if (d->kind == ULT_WK_DOLLY_BURST) {
        // (23 x Terry's scale 1.02 = 23.46 from his place: sp_dolly_w47f_geyser 381, -59.77432 from -36.31432)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_super_special", "burst_offset_z") * ult_fp(w, owner, "scale"), owner->posture.pos.y, 0.0F);
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
    } else {
        // ref: lua2cpp_dolly dolly_fire REGULAR main (fn_33b90): life param_fire life, the kinetic speed param_fire speed x (1 / scale) x lr on the floor; the flame is made at Terry's place and runs the
        // ground (HIT main: life param_fire life_after_hit, the same speed). claim ult.dolly.fire
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y, owner->posture.pos.z);
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        a->speed[0] = lr * ult_vl(w, owner, d->params, "speed");
        e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
    }
    a->pending = 0;
    a->fresh = 1;
    a->pkw[0] = 1;
    a->air = owner->situation != SM_GROUND;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    set_status(w, e, ULT_WS_DLY_REGULAR);
}

static void dly_motion(World *w, Entity *e, s32 status)
{
    if (e->art.kind == ULT_WK_DOLLY_BURST) { xart_motion(w, e, "super_special", "game_superspecial"); return; }
    if (status == ULT_WS_DLY_HIT) return;   // (HIT keeps the flame's motion)
    xart_motion(w, e, "regular", "game_regular");
}

// ref: lua2cpp_dolly dolly_burst REGULAR main loop: the life counts down on the ticks the status updates (WorkModule::dec_int WEAPON_INSTANCE_WORK_ID_INT_LIFE); a hit slows the pillar for
// param_burst hit_slow_frame (10) ticks to 1 / hit_slow_mag (5): its motion at 0.2 a tick and the update once in five (life 9 .. 8 .. 7 at 382 / 387 / 392 of sp_dolly_w47f_geyser, claim ult.dolly.burst)
static void dly_act(World *w, Entity *e, f32 was)
{
    UltArticle *a = ult_art(e);
    bool update = true;
    if (e->art.kind == ULT_WK_DOLLY_FIRE) {   // ref: dolly_fire exec: the life counts down from the status frame 2 (STATUS_FRAME > 1)
        a->frame += a->rate;
        if (a->status_frame > (a->status == ULT_WS_DLY_REGULAR ? 1 : 2)) a->life--;
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (!a->air) e->situation = SM_GROUND;   // (REGULAR main: the floor under it 16 down finds it, ground from the second record)
    if (a->pkw[1] > 0) {
        a->rate = 1.0F / ult_vl(w, e, "param_burst", "hit_slow_mag");
        update = (a->pkw[2]++ % (s32)ult_vl(w, e, "param_burst", "hit_slow_mag")) == 0;
        if (--a->pkw[1] == 0) a->pkw[2] = 0;
    } else {
        a->rate = 1.0F;
    }
    a->frame += a->rate;
    if (update) a->life--;
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static void dly_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_DOLLY_BURST && a->pkw[1] == 0 && !a->pkw[3]) {
        a->pkw[1] = (s32)ult_vl(w, e, "param_burst", "hit_slow_frame");
        a->pkw[3] = 1;   // (one slow: the pillar's later hits do not begin another)
    }
}

// (the game places the pillar from Terry's place after his step of the tick the script made it in: 0.0556 on from the place the script saw, sp_dolly_w47f_geyser 381; its depth is his)
static void dly_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (a->pkw[0] == 1 && own && e->art.kind == ULT_WK_DOLLY_BURST) {
        e->posture.pos.x = own->posture.pos.x + (f32)own->posture.facing * ult_vl(w, own, "param_super_special", "burst_offset_z") * ult_fp(w, own, "scale");
        e->posture.pos.z = own->posture.pos.z;
        e->posture.pos_prev = e->posture.pos;
    } else if (a->pkw[0] == 1 && own && e->art.kind == ULT_WK_DOLLY_FIRE) {
        e->posture.pos = own->posture.pos;
        e->posture.pos_prev = e->posture.pos;
        e->situation = own->situation == SM_GROUND ? SM_GROUND : SM_AIR;
    }
    a->pkw[0] = 2;
}

static void dly_move(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_DOLLY_FIRE) {
        e->posture.pos.x += a->speed[0];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
        return;
    }
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
}

// ref: SUPER_SPECIAL2_BLOW main: ArticleModule::change_status_exist(FIGHTER_DOLLY_GENERATE_ARTICLE_FIRE, WEAPON_DOLLY_FIRE_STATUS_KIND_HIT): the flame Terry just made turns to HIT, whose main sets its life to
// param_fire life_after_hit (10); it flies on at the same speed (sp_dolly_w47f_buster 375 .. 383: item state 1, life 10 .. 7 .. gone). Called by the catch (ult_ft_dolly.c)
void ult_dolly_fire_hit(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind != SM_KIND_ARTICLE || o->game != SM_GAME_ULTIMATE || o->art.kind != ULT_WK_DOLLY_FIRE || world_entity(w, o->art.spawner) != owner || ult_cart(o)->ended) continue;
        UltArticle *a = ult_art(o);
        set_status(w, o, ULT_WS_DLY_HIT);
        a->init_life = a->life = (s32)ult_vl(w, o, "param_fire", "life_after_hit");
    }
}

static void dly_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->life <= 0) a->ended = 1;
    // ref: dolly_fire HIT main loop: a flame that leaves the floor (SITUATION_KIND AIR) detaches its effects and asks for its removal (sv_battle_object::notify_event_msc_cmd): gone at x -82.76 of
    // Final Destination in sp_dolly_w47f_buster 383 (the floor's edge, the flame's point 0.8 past it); claim ult.dolly.fire
    if (e->art.kind == ULT_WK_DOLLY_FIRE && a->status == ULT_WS_DLY_HIT && !rhombus_touch(w, e, 1.0F, -1.0F, 0.1F, 0)) a->ended = 1;
}
