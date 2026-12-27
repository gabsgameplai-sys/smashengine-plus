// ult_ft_kirby_art.inc — Kirby's Final Cutter shot (research/ultimate/status_interpreter.md section 40a). Included by ult_article.c after ult_ft_szerosuit_art.inc
// (it rides Kamui's Dragon Fang Shot's dispatch points as Zero Suit Samus's Paralyzer shot does: kryu_kind covers it; these functions are the differences).
//
// ref: lua2cpp_kirby kirby_finalcuttershot REGULAR (pre: init_settings GROUND / KINETIC NONE / GROUND_CORRECT; main +0x23b430: motion "regular", life from param_finalcuttershot; exec
// +0x23a700: the normal energy set to cos(angle) * speed * lr along the floor, then the speed falls by param brake down to 0.01 (4.8, 4.52, 4.24 .. a tick, 0.28 less each); the life counts down
// in the loop and the shot is gone at 0 or on a wall). The fighter's game_specialhi4 (the landing of the Final Cutter, status 510 at its frame 0) makes it 16.887 ahead of Kirby on the floor.
// The script game_regular makes the first box (5.0, angle 70, kbg 95, bkb 85, size 5.0) and from frame 2 the second (6.0, angle 361, size 3.8). Claims ult.kirby.cutter-shot-*.
static bool kstar_kind(s32 kind) { return kind == ULT_WK_KIRBY_STARMISSILE; }
static bool kfcs_kind(s32 kind) { return kind == ULT_WK_KIRBY_FINALCUTTERSHOT || kstar_kind(kind); }   // (Kirby's star rides the shot's dispatch points too: wave 27d)

// --- Kirby's star (wave 27d, section 43d; claims ult.kirby.star-*) --------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_kirby kirby_starmissile; LinkEventStarShot. The star leaves with the swallowed fighter (ult_special_star_shot keeps its start place and speed in the fighter's throw_joint): the spit's
// flat ahead of Kirby at thrown_star_spd_x, the swallow's up and back at thrown_copy_star_spd along thrown_copy_angle; the speed falls by the brake each record (the first record shows the full speed
// and the start place, the next the braked speed's step), life 50 all through (the probe's lifetime), a box of 2.5 (angle 45, kbg 78, bkb 70) from its script whose damage is the swallowed fighter's
// weight / 6.5 rounded, 10 at least (special_n_swallow_weapon_attack_power_min; 15 Mario, 12 Fox, 20 Donkey Kong, 10 Jigglypuff ... in sp_kirby_copy_*). It is gone in the record the fighter leaves it in.
static f32 kstar_damage(const World *w, const Entity *v)
{
    if (!v || v->kind != SM_KIND_FIGHTER) return 10.0F;
    f32 dmg = (f32)(s32)(ult_fp(w, v, "weight") / 6.5F + 0.5F), mn = ult_vl(w, v, "param_special_n", "special_n_swallow_weapon_attack_power_min");
    if (mn <= 0.0F) mn = 10.0F;
    return dmg < mn ? mn : dmg;
}

static void kstar_speed(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing, sn = 0.0F, cs = 1.0F;
    if (a->pkw[0] == 2) {   // the ability a fighter let go: up and ahead at start_spd_*_copy, the climb falling by accel_y_copy a record (sp_kirby_copy_mario_lose 501 .. 550)
        f32 vy = a->lerp - ult_vl(w, e, "param_starmissile", "accel_y_copy") * a->frame, mx = ult_vl(w, e, "param_starmissile", "spd_y_max_copy");
        a->speed[0] = lr * ult_vl(w, e, "param_starmissile", "start_spd_x_copy");
        a->speed[1] = vy < -mx ? -mx : vy;
        return;
    }
    bool copy = a->pkw[0] != 0;
    f32 br = ult_vl(w, e, "param_starmissile", copy ? "thrown_copy_star_brake_x" : "thrown_star_brake_x");
    if (copy) {
        ult_sincos(ult_vl(w, e, "param_starmissile", "thrown_copy_angle") * (ULT_PI / 180.0F), &sn, &cs);
        lr = -lr;
    }
    f32 sp = a->lerp - br * a->frame;
    a->speed[0] = lr * cs * sp;
    a->speed[1] = sn * sp;
}

static void kstar_generate(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    UltExt *xo = ult_ext(owner);
    const Entity *v = xo->catch_target >= 0 && xo->catch_target < w->nentities ? &w->entities[xo->catch_target] : NULL;
    bool drop = xo->status != 497 && xo->status != 498;   // (a star made by anything but the spit and the swallow is the ability a fighter let go: the down taunt, ult.kirby.copy-lose)
    if (drop) v = NULL;
    a->pkw[0] = drop ? 2 : xo->status == 497;   // (1: the swallow's copy star)
    a->pkw[1] = drop ? 0 : xo->catch_target + 1;
    a->use = xo->attack_instance * 4096u + (xo->status_serial & 4095u) + 1u;
    a->born = w->tick;
    a->air = 1;
    a->pending = 0;
    a->fresh = 0;
    a->frame = 0.0F;
    a->lerp = drop ? ult_vl(w, owner, "param_starmissile", "start_spd_y_copy") : v ? ult_cext(v)->throw_joint.z : 0.0F;   // (the start speed)
    e->posture.pos = e->posture.pos_prev = drop ? v3(owner->posture.pos.x, owner->posture.pos.y + 4.0F, 0.0F)
                                              : v3(v ? ult_cext(v)->throw_joint.x : owner->posture.pos.x, v ? ult_cext(v)->throw_joint.y : owner->posture.pos.y, 0.0F);
    a->init_life = a->life = (s32)ult_vl(w, owner, "param_starmissile", a->pkw[0] ? "life_copy" : "life_weapon");
    e->art.life = (f32)a->life;
    kstar_speed(w, e);
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    e->situation = SM_AIR;
    set_status(w, e, drop ? 1 : 0);
    if (drop) return;   // (no box: sp_kirby_copy_mario_lose)
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = kstar_damage(w, v);   // (the script's ATTACK leaves the damage to the code)
    ult_article_place(w, e);   // (made in the damage phase, after the articles' own: its box already stands in this record)
}

static void kstar_collide(World *w, Entity *e)
{
    const UltArticle *a = ult_cart(e);
    s32 vi = a->pkw[1] - 1;
    if (a->pkw[0] == 2) {   // a let-go ability flies 50 records
        if (a->frame >= (f32)a->init_life) remove_weapon(w, e);
        return;
    }
    if (vi < 0 || vi >= w->nentities || ult_cext(&w->entities[vi])->status != 0xEC) remove_weapon(w, e);   // (the fighter left the star: it goes in his record)
}

static void kfcs_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (kstar_kind(d->kind)) { kstar_generate(w, owner, e); return; }
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = 0;
    a->born = w->tick;
    // (the place the first record shows: sp_kirby_air 819 .. 53.237 from 36.35, sp_kirby_cutter_hit 445 .. -44.185 from -27.30; the same 16.887 whichever way he faces)
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 16.8866F, owner->posture.pos.y, 0.0F);
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life") - 2;   // (17 records: 819 .. 835 in sp_kirby_air)
    e->art.life = (f32)a->life;
    a->lerp = ult_vl(w, owner, d->params, "speed");   // (the exec's speed work float)
    a->speed[0] = a->speed[1] = 0.0F;
    e->situation = SM_GROUND;
    set_status(w, e, 0);
}

// (the script is the motion list's own: the game_regular name does not hash to it, as Kamui's shot; 0x17aab36d7c is the one agent script with the two boxes)
static void kfcs_status(World *w, Entity *e)
{
    if (kstar_kind(e->art.kind) && ult_art(e)->pkw[0] == 2) { ult_art(e)->motion = 0x8c5203049ULL; return; }
    if (kstar_kind(e->art.kind)) {   // (game_regular's hash does not name the star's one script, 0x0848d09076; the probe shows the motion 0x3538a83b3)
        ult_article_motion(w, e, "kirby_starmissile", 0x0848d09076ULL);
        ult_art(e)->motion = 0x3538a83b3ULL;
        return;
    }
    ult_article_motion(w, e, "kirby_finalcuttershot", 0x17aab36d7cULL);
    ult_art(e)->motion = H("regular");
}

static void kfcs_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    if (kstar_kind(e->art.kind)) {   // (the speed of this record: the start speed less the brake for each record since)
        kstar_speed(w, e);
        if (a->pkw[0] != 2) script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    a->life--;
    e->art.life = (f32)a->life;
    f32 lr = (f32)e->posture.facing;
    a->speed[0] = lr * a->lerp;
    a->speed[1] = 0.0F;
    f32 s = a->lerp - ult_vl(w, e, "param_finalcuttershot", "brake");
    a->lerp = s < 0.01F ? 0.01F : s;
    script_step(w, e, &e->scripts[0], a->rate, was);
}

// the shot has no gravity and no floor correction of its own (kinetic NONE): past the stage's edge it goes on at the floor's height and its ground flag turns off (sp_kirby_air 826, sp_kirby_cutter_hit 461)
static void kfcs_collide(World *w, Entity *e)
{
    if (kstar_kind(e->art.kind)) { kstar_collide(w, e); return; }
    f32 fd = 0.0F;
    e->situation = env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &fd) >= 0 ? SM_GROUND : SM_AIR;
}
