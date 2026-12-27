// ult_ft_szerosuit_art.inc — Zero Suit Samus's Paralyzer shot (research/ultimate/status_interpreter.md section 35e). Included by ult_article.c after ult_article_tier1.inc
// (it rides Kamui's Dragon Fang Shot's dispatch points: kryu_kind covers it; these functions are the differences).
//
// ref: lua2cpp_szerosuit szerosuit_paralyzer_bullet SHOOT (pre +0x17f20: init_settings AIR / KINETIC NORMAL, keep all; main +0x176d0: motion "shoot", or "shoot_tame" with the work flag TAME; every
// update the life counts down, the shot is gone at 0, and past its status frame 1 a touch of the floor or a wall makes END (life 8, then gone)). The fighter's SPECIAL_N_SHOOT (generate_article at its
// motion frame 1) makes it: the charged shot (SPECIAL_N_SHOOT_H came before) is the tame one: param_paralyzer_bullet speed_tame 1.5 / life_tame 48, the tap speed 2.1 / life 24. The game scripts
// game_shoot / game_shoottame make four boxes and lerp the first pair toward the second (AttackModule::set_lerp): the tap shows the first pair (4.0, angle 361, 1.3), the charged shot the second
// (6.0, angle 60 air / 315 ground, 2.0): claim ult.szerosuit.paralyzer-shot.
#define ZPAR_TAME(a) ((a)->lerp >= 0.5F)

static bool zpar_kind(s32 kind) { return kind == ULT_WK_SZEROSUIT_PARALYZER_BULLET; }

static void zpar_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    bool ok;
    u32 shoot_h = ult_lua_cval("FIGHTER_SZEROSUIT_STATUS_KIND_SPECIAL_N_SHOOT_H", &ok);
    bool tame = ok && (u32)ult_cext(owner)->prev_status == shoot_h;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    // (the muzzle: 10.4468 forward and 9.0741 up of the fighter on the floor, sp_szerosuit_para_hit 373 and 581; the hand's joint is not followed: a fit)
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 10.4468F, owner->posture.pos.y + 9.0741F, 0.0F);
    a->pending = 0;
    a->fresh = 1;
    a->lerp = tame ? 1.0F : 0.0F;
    a->init_life = a->life = (s32)ult_vl(w, owner, d->params, tame ? "life_tame" : "life") - 2;   // (the first record shows two ticks less than the param: 46 for 48)
    e->art.life = (f32)a->life;
    a->speed[0] = lr * ult_vl(w, owner, d->params, tame ? "speed_tame" : "speed");
    a->speed[1] = 0.0F;
    set_status(w, e, 0);
}

// the lerp of the script (set_lerp(0, 2) and (1, 3)): a tap keeps boxes 0 / 1, a charged shot takes the data of boxes 2 / 3 into them; boxes 2 / 3 are never seen
static void zpar_lerp(Entity *e)
{
    UltArticle *a = ult_art(e);
    Hits *h = &e->hit;
    if (ZPAR_TAME(a) && h->hb[2].state != SM_HB_OFF) {
        for (int i = 0; i < 2; i++) {
            Hitbox keep = h->hb[i];
            h->hb[i] = h->hb[i + 2];
            h->hb[i].state = keep.state != SM_HB_OFF ? keep.state : h->hb[i].state;
            h->hb[i].flags = keep.flags;   // (the situation mask of the slot: air for 0, ground for 1)
            memcpy(h->hb[i].rec, keep.rec, sizeof keep.rec);
        }
    }
    h->hb[2].state = h->hb[3].state = SM_HB_OFF;
}

static void zpar_status(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (ZPAR_TAME(a)) xart_motion(w, e, "shoot_tame", "game_shoottame");
    else xart_motion(w, e, "shoot", "game_shoot");
    zpar_lerp(e);
}

static void zpar_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    a->life--;
    e->art.life = (f32)a->life;
    script_step(w, e, &e->scripts[0], a->rate, was);
    zpar_lerp(e);
}
