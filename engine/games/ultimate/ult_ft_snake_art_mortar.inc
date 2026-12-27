// ult_ft_snake_art_mortar.inc — Snake's Trench Mortar and its shell (research/ultimate/status_interpreter.md section 66c). Included by ult_article.c after ult_ft_link_art.inc; the sbit_*
// functions of ult_ft_rosetta_art.inc hand the two kinds to the smt_* and smb_* functions below.
//
// The mortar (claim ult.snake.usmash-mortar; sp_snake_nrm_usmash_dsmash_ftilt 437 .., sp_snake_smash 484 ..): the up smash's script (game_attackhi4: frame 4 generate_article TRENCHMORTAR + change_motion
// "start", frame 30 change_motion "shoot", frame 57 remove_exist) makes it on the fighter's place, facing as he does; it only plays the motions the fighter names (a frame a record from 0). Its "shoot"
// motion's script (game_shoot, frame 5) makes the shell: 2.8846 ahead of the mortar and 9.0155 up (both traces to 1e-4), in the record of the frame (the mortar's anim_frame 5), listed at once.
// The shell (agent snake_trenchmortarbullet: FLY, IMPACT, EXIT; param_trenchmortarbullet): speed (speed_x along the facing, speed_min up: 0.12 / 3.5 uncharged: the charged smash's speed_max is not
// recorded), gravity_accel (0.11) a record down to gravity_speed_limit (3.0) down; life 300 counting down from the second record; its flight box (damage 0, size 3.5) ends it on a fighter (the hit is not
// logged), its life, or the stage (map_collision_trenchmortarbullet's rhombus); FLY moves it, then the status changes (the record of the change shows the last step and speed 0). IMPACT (motion "impact",
// gravity off, KT_RESET) has the 14 damage size 12 box at z 2.0 along the facing (game_impact), is gone with its hit, and goes to EXIT on the status frame 5 (the work flag ENABLE_ADVANCE_STATUS); EXIT removes it.
#define SM_SHOOT_FRAME 5.0F
#define SMB_STATE_IMPACT 1
#define SMB_STATE_EXIT 2

static bool smt_kind(s32 kind) { return kind == ULT_WK_SNAKE_TRENCHMORTAR; }
static bool smb_kind(s32 kind) { return kind == ULT_WK_SNAKE_TRENCHMORTAR_BULLET; }

static void smt_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->air = owner->situation != SM_GROUND;
    e->situation = owner->situation;
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    e->posture.facing = owner->posture.facing;
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    a->motion = 0x59f79558fULL;   // "start"
    a->frame = 0.0F;
    a->rate = 1.0F;
    a->pkw[0] = 0;   // the shell is made
    a->pkf[3] = ult_cext(owner)->frame;
    set_status(w, e, 0);
}

static void smt_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (!own) { remove_weapon(w, e); return; }
    // the mortar's clock is the fighter's step, not its creep: a smash held in charge creeps the fighter's motion by 1/32 a record and holds the mortar (anim_frame 7.0 through sp_snake_nrm_usmash_dsmash_ftilt
    // 445 .. 451); the record the hold ends it takes the fighter's whole step, with the resume bias (7.78135 = 7 + 0.78125 + 0.0001 at 452)
    f32 fstep = ult_cext(own)->frame - a->pkf[3];
    a->pkf[3] = ult_cext(own)->frame;
    if (fstep < 0.0F) fstep = ult_cext(own)->frame;   // (the fighter's motion restarted, the charged smash's release from the hold: the step is the new motion's first frame, sp_snake_w51b_usmash_c30 426; claim ult.w51b.shell-charge)
    if (fstep > 1.0F) fstep = 1.0F;   // (and a status's clip that starts further on, the up smash's second part at frame 24 after the shell: the mortar runs on at its own rate, sp_snake_w51b_usmash_c30 432)
    if (a->born == w->tick) return;
    if (a->pkw[1] == (s32)w->tick) return;   // (a motion the fighter's script changed this tick is at its frame 0 in the record)
    e->situation = SM_AIR;   // (the ground flag of the record of the generate only)
    if (fstep > 0.0F && fstep < 0.0625F) { a->pkw[2] = 1; }   // (the fighter creeps: the mortar holds)
    else if (fstep > 0.0F) {
        a->frame += fstep + (a->pkw[2] ? 0.0001F : 0.0F);
        a->pkw[2] = 0;
    }
    if (a->motion == 0x57044fcbeULL && !a->pkw[0] && a->frame >= SM_SHOOT_FRAME) {   // "shoot": game_shoot frame 5 makes the shell
        a->pkw[0] = 1;
        const UltWeaponDef *d = weapon_def(ULT_WK_SNAKE_TRENCHMORTAR_BULLET);
        Entity *b = d ? article_spawn(w, entity_game(w, own), own, d->kind, 0, d->flags) : NULL;
        if (!b) return;
        b->art.id = next_item_id(w);
        b->fighter.chr = own->fighter.chr;
        b->fighter.port = -1;
        UltArticle *s = ult_art(b);
        s->hit_victim = s->shield_victim = s->clank_other = -1;
        s->power_mul = s->speed_mul = 1.0F;
        s->stale_fix = 1.05F;   // (a fresh hit's: the impact does 14 x 1.26 although the smash that made it hit before, sp_snake_nrm_usmash_dsmash_ftilt 491)
        s->visible = 1;
        s->rate = 1.0F;
        f32 lr = (f32)e->posture.facing;
        b->posture.facing = e->posture.facing;
        b->posture.pos = b->posture.pos_prev = v3(e->posture.pos.x + lr * 2.8846F, e->posture.pos.y + 9.0155F, 0.0F);
        s->pending = 0;
        s->fresh = 0;
        s->born = w->tick;
        s->air = 1;
        b->situation = SM_AIR;
        s->init_life = s->life = (s32)ult_vl(w, own, d->params, "life");
        b->art.life = (f32)s->life;
        s->speed[0] = lr * ult_vl(w, own, d->params, "speed_x");
        {   // the charged up smash: lerp(speed_min, speed_max, the charge rate) (claim ult.w51b.shell-charge)
            const f32 r = smash_charge_rate(w, own), smin = ult_vl(w, own, d->params, "speed_min");
            s->speed[1] = smin * (1.0F - r) + ult_vl(w, own, d->params, "speed_max") * r;
        }
        b->kin.ch[KIN_SELF] = v3(s->speed[0], s->speed[1], 0.0F);
        set_status(w, b, 0);
    }
}

// ArticleModule::change_motion(TRENCHMORTAR, motion): the mortar plays it from its frame 0
static bool smt_change_motion(World *w, Entity *owner, s32 article_id, u64 motion)
{
    bool any = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (!article_is(w, owner, x, article_id) || !smt_kind(x->art.kind)) continue;
        ult_art(x)->motion = motion;
        ult_art(x)->frame = 0.0F;
        ult_art(x)->pkw[1] = (s32)w->tick;
        any = true;
    }
    return any;
}

static void smb_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (status == 0) { change_motion(w, e, "fly"); return; }
    if (status == SMB_STATE_IMPACT) {
        a->speed[0] = a->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        hitbox_clear_all(&e->hit);
        e->situation = SM_GROUND;   // (IMPACT's pre: SITUATION_KIND_GROUND)
        change_motion(w, e, "impact");
        return;
    }
    hitbox_clear_all(&e->hit);
    change_motion(w, e, "exit");
}

static void smb_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) { script_step(w, e, &e->scripts[0], 0.0F, 0.0F); return; }
    f32 was = a->frame;
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (a->status == 0) {
        a->life--;
        e->art.life = (f32)a->life;
    } else if (a->status == SMB_STATE_IMPACT) {
        e->situation = SM_AIR;   // (the ground flag is IMPACT's first record only, then the air one again: sp_snake_w51b_usmash_c30 510 .. 513, the stage's impact stands 5 records)
        if (a->frame >= 5.0F) remove_weapon(w, e);   // (and nothing is listed in the sixth: no EXIT record is ever seen, sp_snake_w51b_usmash_c30 514)
    } else {
        remove_weapon(w, e);
    }
}

static void smb_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick || a->status != 0) return;
    f32 sy = a->speed[1] - ult_vl(w, e, "param_trenchmortarbullet", "gravity_accel");
    f32 lim = -ult_vl(w, e, "param_trenchmortarbullet", "gravity_speed_limit");
    a->speed[1] = sy < lim ? lim : sy;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

// the end of the tick, after the hits: the FLY loop's ends (a fighter's touch of the record before, the life, a stage line in the rhombus) change the status, its new box first compared in the next tick (the record of the
// change lists it, the hit comes a record later: sp_snake_nrm_usmash_dsmash_ftilt 490 / 491)
static void smb_late(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->ended || a->born == w->tick) return;
    const Stage *st = world_stage(w);
    if (st && (e->posture.pos.y < st->blast.bottom || e->posture.pos.y > st->blast.top || e->posture.pos.x < st->blast.left || e->posture.pos.x > st->blast.right)) { remove_weapon(w, e); return; }   // (a shell past the blast lines is gone: sp_snake_smash 628, y -141.17 below the line)
    if (a->status != 0) return;
    if (a->touched_hit || a->life <= 0 || rhombus_touch(w, e, ult_vl(w, e, "map_collision_trenchmortarbullet", "up"), ult_vl(w, e, "map_collision_trenchmortarbullet", "down"), ult_vl(w, e, "map_collision_trenchmortarbullet", "half_width"), 0))
    {
        {   // the map collision pushes a shell that went through the floor back up: its rhombus's bottom rests 0.01 over the line (y 3.0102594 in sp_snake_w51b_usmash_c30 509; claim ult.w51b.shell-charge)
            const f32 down = ult_vl(w, e, "map_collision_trenchmortarbullet", "down");
            f32 fd = 0.0F;
            const f32 from = e->posture.pos.y - down;
            if (env_floor_below(w, (Vec2){ e->posture.pos.x, from }, &fd) >= 0 && e->posture.pos.y + down < from + fd) e->posture.pos.y = from + fd + 0.01F - down;
        }
        set_status(w, e, SMB_STATE_IMPACT);
        ult_article_place(w, e);   // (the box made after the place phase of this tick stands in the record)
    }
}

static void smb_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    bool hit = a->hit_victim >= 0 || (e->art.outcome & (SM_AOUT_HIT | SM_AOUT_SHIELD));
    if (!hit) return;
    if (a->status == 0) a->touched_hit = 1;
    else if (a->status == SMB_STATE_IMPACT) remove_weapon(w, e);
}
