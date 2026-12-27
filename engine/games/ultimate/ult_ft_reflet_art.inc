// ult_ft_reflet_art.inc — Robin's Arcfire and Elwind (research/ultimate/status_interpreter.md section 48g). Included by ult_article.c after ult_ft_koopajr_art.inc.
//
// Read off sp_reflet_fire_hit / sp_reflet_wind_hit (claims ult.reflet.gigafire-*, ult.reflet.elwind-*; fitted, no lifted lua):
//  - Arcfire (WEAPON_KIND_REFLET_GIGAFIRE 0x11C, article FIGHTER_REFLET_GENERATE_ARTICLE_GIGAFIRE): SHOOT0 is made 2.0 forward and 20.0 over the fighter, life param_gigafire life (60), and flies at
//    speed (2.0) along shoot_angle (25 degrees) down from the facing, a straight line (no first step in the record of its generate). A hit on a fighter (or a shield) turns it into RISE in the same update
//    (the flight's box 2.0 hits first, the pillar's box 1.3 the record after): RISE lasts 20 records (its motion's length), then BURN for pillar_frame_life (30) records; both fall pillar_speed_y (0.08) a
//    record until the rhombus of map_collision_gigafire (2 under it) stands on the floor (y = floor + 2.0, the ground flag for that record).
//  - Elwind (WEAPON_KIND_REFLET_ELWIND 0x11B, FIGHTER_REFLET_GENERATE_ARTICLE_ELWIND): the fighter's SPECIAL_HI status makes the first (SHOOT0, 2.0 behind and 3.0 over him), the statuses after it the next one
//    (SHOOT1, 2.0 behind, at his height). It flies down from first_initial_velocity / next_initial_velocity (0.7) gaining first_acceleration / next_acceleration (0.25) a record up to *_full_speed (4.0), the
//    x share of the speed 0.1526 (first) / 0.0787 (next) of it away from the facing; it rests 3.0 over the floor; a floor under it turns it to LANDING one record later (the made-on-the-floor first one: the
//    record after its generate), which moves x once more at the speed it had, stands 5 records and is gone. The life counts down in the flights only.
#define GF_VANISH_RECORDS 20   // VANISH's length when it hits nobody (sp_reflet_ground2 570 .. 589)
#define GF_FALL_RECORDS 20   // RISE's length, the motion's frames (sp_reflet_fire_hit 357 .. 376)
#define EW_LAND_RECORDS 5    // LANDING's length (sp_reflet_wind_hit 353 .. 357, 386 .. 390)
#define EW_REST 3.0F         // the whirlwind's rhombus: it rests this far over the floor
#define EW_SPEED(a) ((a)->pkf[0])   // the current speed
// the heading off the vertical, away from the facing: first 8.746 degrees, next 4.5 (the vel of the made records, sp_reflet_wind_hit 352 / 372: 0.10644 / 0.7, 0.054955 / 0.7)
#define EW_SIN_FIRST 0.152057F
#define EW_COS_FIRST 0.988371F
#define EW_SIN_NEXT 0.078507F
#define EW_COS_NEXT 0.996912F

static bool rg_kind(s32 kind) { return kind == ULT_WK_REFLET_GIGAFIRE || kind == ULT_WK_REFLET_ELWIND; }
static bool rgf_kind(s32 kind) { return kind == ULT_WK_REFLET_GIGAFIRE; }

static bool t3_floor(World *w, const Entity *e, f32 r, f32 *y);   // (ult_article_tier3.inc)

static void rg_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    f32 pf[2] = { 0.0F, 0.0F };
    if (a->air) ult_sum_speed(owner, pf);   // (the script runs before his step: the place is the one he moves to, as Ness's PK Fire in the air; sp_reflet_wind_hit 372)
    if (d->kind == ULT_WK_REFLET_GIGAFIRE) {
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + pf[0] + lr * 2.0F, owner->posture.pos.y + pf[1] + 20.0F, owner->posture.pos.z);
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        f32 sn, cs, sp = ult_vl(w, owner, d->params, "speed");
        ult_sincos(ult_vl(w, owner, d->params, "shoot_angle") * (ULT_PI / 180.0F), &sn, &cs);
        a->speed[0] = lr * sp * cs;
        a->speed[1] = -sp * sn;
        e->art.life = (f32)a->life;
        e->situation = SM_AIR;
        set_status(w, e, ULT_WS_GF_SHOOT0);
        return;
    }
    bool first = ult_cext(owner)->status == UST_SPECIAL_HI;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + pf[0] - lr * 2.0F, owner->posture.pos.y + pf[1], owner->posture.pos.z);
    const char *pre = first ? "first_" : "next_";
    char nm[40];
    snprintf(nm, sizeof nm, "%slife", pre);
    a->init_life = a->life = (s32)ult_vl(w, owner, d->params, nm);
    snprintf(nm, sizeof nm, "%sinitial_velocity", pre);
    EW_SPEED(a) = ult_vl(w, owner, d->params, nm);
    a->speed[0] = -lr * EW_SPEED(a) * (first ? EW_SIN_FIRST : EW_SIN_NEXT);
    a->speed[1] = -EW_SPEED(a) * (first ? EW_COS_FIRST : EW_COS_NEXT);
    e->art.life = (f32)a->life;
    e->situation = SM_AIR;
    a->pkw[0] = 0;
    a->pkw[1] = first;
    {   // (made at his height; a floor within the rhombus' 3.0 rests it on it (3.01 over a standing fighter's floor) and LANDING comes with the next record; sp_reflet_ground2 768, sp_reflet_air2 994)
        f32 fy = 0.0F;
        if (first && t3_floor(w, e, EW_REST, &fy)) { e->posture.pos.y = e->posture.pos_prev.y = fy; a->pkw[0] = 1; }
    }
    set_status(w, e, first ? ULT_WS_EW_SHOOT0 : ULT_WS_EW_SHOOT1);
}

static void rg_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (rgf_kind(e->art.kind)) {
        if (status == ULT_WS_GF_SHOOT0) {
            xart_motion(w, e, "shoot0", "game_shoot0");
            return;
        }
        hitbox_clear_all(&e->hit);   // (the flight's box goes with its status: the pillar's script makes the next)
        a->speed[0] = 0.0F;
        a->speed[1] = -ult_vl(w, e, "param_gigafire", "pillar_speed_y");   // (the trace's vel: the fall of a record, 0 once it stands on the floor)
        if (status == ULT_WS_GF_VANISH) {
            a->speed[1] = 0.0F;
            a->life = a->init_life = GF_VANISH_RECORDS;
            e->art.life = (f32)a->life;
            xart_motion(w, e, "vanish", "game_vanish");
            return;
        }
        if (status == ULT_WS_GF_RISE) {
            a->life = a->init_life = GF_FALL_RECORDS;
            xart_motion(w, e, "rise", "game_rise");
        } else {
            a->life = a->init_life = (s32)ult_vl(w, e, "param_gigafire", "pillar_frame_life");
            xart_motion(w, e, "burn", "game_burn");
        }
        e->art.life = (f32)a->life;
        e->kin.ch[KIN_SELF] = v3(0.0F, -ult_vl(w, e, "param_gigafire", "pillar_speed_y"), 0.0F);
        return;
    }
    if (status == ULT_WS_EW_LANDING) {
        hitbox_clear_all(&e->hit);
        e->situation = SM_GROUND;
        xart_motion(w, e, "landing", "game_landing");
    } else {
        xart_motion(w, e, status == ULT_WS_EW_SHOOT0 ? "shoot0" : "shoot1", status == ULT_WS_EW_SHOOT0 ? "game_shoot0" : "game_shoot1");
    }
}

static void rg_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    if (a->born == w->tick) return;   // (listed as made in the record of its generate)
    if (!rgf_kind(e->art.kind) && a->status != ULT_WS_EW_LANDING && a->pkw[0]) { a->pkw[0] = 0; set_status(w, e, ULT_WS_EW_LANDING); return; }
    a->frame += a->rate;
    if (rgf_kind(e->art.kind)) {
        if (a->status == ULT_WS_GF_VANISH) {   // (the burst lasts 20 records, its box 3 of them (the script clears it); a hit on a fighter ends it in its own record)
            a->life--;
            e->art.life = (f32)a->life;
            if (a->frame >= (f32)GF_VANISH_RECORDS) { remove_weapon(w, e); return; }
            script_step(w, e, &e->scripts[0], a->rate, was);
            return;
        }
        a->life--;
        e->art.life = (f32)a->life;
        if (a->status == ULT_WS_GF_RISE && a->frame >= (f32)GF_FALL_RECORDS) { set_status(w, e, ULT_WS_GF_BURN); return; }
        if (a->status != ULT_WS_GF_SHOOT0) hitbox_tick_records(&e->hit);   // (the pillar's ATTACK rehit rate: it hits the same fighter every 8 records, sp_reflet_fire_hit 358 .. 374)
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (a->status == ULT_WS_EW_LANDING) {
        if (a->frame >= (f32)EW_LAND_RECORDS) { remove_weapon(w, e); return; }
    } else {
        a->life--;
        e->art.life = (f32)a->life;
    }
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static void rg_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    f32 y = 0.0F;
    if (rgf_kind(e->art.kind)) {
        if (a->status == ULT_WS_GF_SHOOT0) {
            if (a->pkw[1] == 1) a->pkw[1] = 2;   // (the floor was touched in the record before: RISE comes in this one, after its step)
            e->posture.pos.x += a->speed[0];
            e->posture.pos.y += a->speed[1];
            e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
            e->situation = SM_AIR;
            if (t3_floor(w, e, 2.0F, &y)) {   // the rhombus on the floor: it stands on it (y = floor + 2.0) and the ground flag shows once (sp_reflet_ground2 519)
                e->posture.pos.y = y;
                if (a->pkw[1] == 0) { a->pkw[1] = 1; e->situation = SM_GROUND; }
            }
            return;
        }
        // the pillar falls to the rhombus' floor and stays (the ground flag for the record of the touch)
        if (e->situation == SM_GROUND) e->situation = SM_AIR;
        if (a->pkw[0]) { e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); a->speed[1] = 0.0F; return; }
        e->posture.pos.y -= ult_vl(w, e, "param_gigafire", "pillar_speed_y");
        e->kin.ch[KIN_SELF] = v3(0.0F, -ult_vl(w, e, "param_gigafire", "pillar_speed_y"), 0.0F);
        if (t3_floor(w, e, 2.0F, &y)) { e->posture.pos.y = y; e->situation = SM_GROUND; a->pkw[0] = 1; a->speed[1] = 0.0F; e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); }
        return;
    }
    // Elwind: the speed gains the acceleration up to the full speed, the heading is down and away from the facing
    const char *pre = a->pkw[1] ? "first_" : "next_";
    char nm[40];
    snprintf(nm, sizeof nm, "%sacceleration", pre);
    f32 acc = ult_vl(w, e, "param_elwind", nm);
    snprintf(nm, sizeof nm, "%sfull_speed", pre);
    f32 full = ult_vl(w, e, "param_elwind", nm);
    f32 lr = (f32)e->posture.facing;
    if (a->status == ULT_WS_EW_LANDING && a->frame > 0.0F) return;   // (it stands after the one step LANDING takes in its first record)
    EW_SPEED(a) += acc;
    if (EW_SPEED(a) > full) EW_SPEED(a) = full;
    f32 sx = a->pkw[1] ? EW_SIN_FIRST : EW_SIN_NEXT, cy = a->pkw[1] ? EW_COS_FIRST : EW_COS_NEXT;
    f32 dx = -lr * EW_SPEED(a) * sx;
    f32 dy = a->status == ULT_WS_EW_LANDING ? 0.0F : -EW_SPEED(a) * cy;
    e->posture.pos.x += dx;
    e->posture.pos.y += dy;
    e->kin.ch[KIN_SELF] = v3(dx, dy, 0.0F);
    a->speed[0] = a->status == ULT_WS_EW_LANDING ? 0.0F : dx;   // (the trace's vel: LANDING takes its one step and stands, showing 0)
    a->speed[1] = a->status == ULT_WS_EW_LANDING ? 0.0F : dy;
    if (e->situation == SM_GROUND && a->status != ULT_WS_EW_LANDING) e->situation = SM_AIR;
    if (a->status != ULT_WS_EW_LANDING && t3_floor(w, e, EW_REST, &y)) {
        e->posture.pos.y = y;
        e->situation = SM_GROUND;
        a->pkw[0] = 1;   // (LANDING comes with the next record)
    }
}

static void rg_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    if (rgf_kind(e->art.kind)) {
        if (a->status == ULT_WS_GF_SHOOT0 && a->pkw[1] == 2) { a->pkw[1] = 0; set_status(w, e, ULT_WS_GF_RISE); return; }
        if (a->status == ULT_WS_GF_SHOOT0 && a->life <= 0) a->ended = 1;
        if (a->status == ULT_WS_GF_BURN && a->life <= 0) set_status(w, e, ULT_WS_GF_VANISH);   // (the burst: its box hits in the record the item is gone, claim ult.reflet.gigafire-vanish)
        return;
    }
    if (a->status != ULT_WS_EW_LANDING && a->life <= 0) a->ended = 1;
}

static void rg_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (rgf_kind(e->art.kind) && a->status == ULT_WS_GF_VANISH) { a->ended = 1; return; }
    if (rgf_kind(e->art.kind) && a->status == ULT_WS_GF_SHOOT0) {   // the fire becomes the pillar where it is, in the update of the contact
        set_status(w, e, ULT_WS_GF_RISE);
        ult_article_place(w, e);
    }
}
