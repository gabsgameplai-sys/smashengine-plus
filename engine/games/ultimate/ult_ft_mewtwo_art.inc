// ult_ft_mewtwo_art.inc — Mewtwo's Disable ball (research/ultimate/status_interpreter.md section 50g). Included by ult_article.c before ult_ft_rosetta_art.inc, whose sbit_* hooks
// hand this kind to the bnd_* functions below.
//
// Disable (claim ult.mewtwo.disable-ball, read off sp_mewtwo_disable_hit and sp_mewtwo_ground): the fighter's game_speciallw makes the article at its frame 16. lua2cpp_mewtwo mewtwo_bindball SHOOT: life
// param_bindball life (7), motion "shoot"; from the motion's frame 1 the life counts down a record and the article is gone at 0 (or when it touches a wall); its box (size 2.3, damage 1.0, angle 361,
// kbg 140 / 180 in the air, attr collision_attr_bind_extra) is the agent's game script, and it flies param_bindball speed (2.9) along the facing. The probe lists no item for it (it is gone before the
// first record that would, or is not listed at all): the sim leaves it out of the items too.
static const char kBndAgent[] = "mewtwo_bindball";

static void bnd_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->air = 1;
    e->situation = SM_AIR;
    a->pkw[0] = owner->situation == SM_GROUND;   // (made on the floor it is there for its own record only and never listed: sp_mewtwo_ground 637; made in the air it flies its life out, listed: sp_mewtwo_air 782)
    f32 lr = (f32)owner->posture.facing;
    // ref: the ball is made at the waist joint plus param_special_lw bind_offset (4.5 ahead, 4.1 up), in the pose after that tick's move (sp_mewtwo_air 782: waist z 1.083, x 36.164 - 4.5)
    Vec3 wj = owner->posture.pos;
    (void)ult_joint_world(w, owner, H("waist"), &wj);
    e->posture.pos = e->posture.pos_prev = v3(wj.x + lr * ult_vl(w, owner, "param_special_lw", "bind_offset_x"), wj.y + ult_vl(w, owner, "param_special_lw", "bind_offset_y"), wj.z);
    a->pkf[0] = owner->posture.pos.x;   // (the fighter's place now: the collide phase moves the ball by the fighter's step of this tick)
    a->pkf[1] = owner->posture.pos.y;
    e->posture.facing = owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
    e->art.life = (f32)a->life;
    a->speed[0] = lr * ult_vl(w, owner, d->params, "speed");
    a->speed[1] = 0.0F;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
    set_status(w, e, 0);
}

static void bnd_status(World *w, Entity *e) { ult_article_motion(w, e, kBndAgent, 0x0a42778531ULL); }

static void bnd_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) { script_step(w, e, &e->scripts[0], 0.0F, 0.0F); return; }   // (its box stands in the record of its generate: the hit is that record's, sp_mewtwo_disable_hit 342)
    if (a->pkw[0]) { remove_weapon(w, e); return; }
    f32 was = a->frame;
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (was >= 1.0F) a->life--;
    e->art.life = (f32)a->life;
    if (a->life <= 0) remove_weapon(w, e);
}

static void bnd_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    e->posture.pos.x += a->speed[0];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
}

static void bnd_hit(World *w, Entity *e)
{
    if (ult_art(e)->hit_victim >= 0 || (e->art.outcome & (SM_AOUT_HIT | SM_AOUT_SHIELD))) remove_weapon(w, e);
}

// the tick it is made: the game's joint is the pose after the fighter's move
static void bnd_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born != w->tick) return;
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own) return;
    e->posture.pos.x += own->posture.pos.x - a->pkf[0];
    e->posture.pos.y += own->posture.pos.y - a->pkf[1];
    e->posture.pos_prev = e->posture.pos;
}
