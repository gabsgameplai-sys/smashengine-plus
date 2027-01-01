// ult_ft_edge_art.inc — research/ultimate/status_interpreter.md section 51b: Sephiroth's Flare 2. Included by ult_article.c before ult_ft_rosetta_art.inc, whose sbit_* hooks hand
// these kinds to the f2_* functions below.
//
// Flare 2 (claims ult.edge.flaredummy, ult.edge.flare2, read off sp_edge_scin_hit and sp_edge_flare_air_hit; lua2cpp_edge edge_flaredummy / edge_flare2): the flame of the side special (WEAPON_KIND_EDGE_FLARE1, kind 584)
// that hurts a fighter makes a DUMMY (586) on him in the tick of the hit; the dummy follows the victim's waist joint (edge_flare_node + edge_flare_offset) and turns by 2 pi x speed degrees a tick
// (speed = lerp(orbit_speed_min, orbit_speed_max, POWER / 5), POWER 1 for the one hit); a tick later its main loop makes FLARE2 (585) at the dummy's place. FLARE2 PRE (orbit_frame 5 ticks) eases onto the orbit,
// FLY keeps it at the victim's edge_flare_radius (13.5 for Fox) from the dummy at the dummy's turn plus 360 / COUNT x index degrees. The dummy counts orbit_life (240) ticks down in its exec and then
// goes to TRY: Flare 2 backs off by lerp(conve_min_reverse, conve_max_reverse, RATIO), speeds up by lerp(conve_min_accel, conve_max_accel, RATIO) a tick (to lerp(.._speed_max)), and each tick moves twice: the orbit's
// length less the speed, then the speed again along the line to the dummy. Within conve_radius or the speed of the dummy it explodes (EXP, its box is the agent's game script) and is gone a tick later; the
// dummy a tick after that. RATIO is the Flare's (1 / 27); the orbit reads the dummy's place of the tick before (the model constraint moves it after the weapons' exec).
static bool f2_kind(s32 kind) { return kind == ULT_WK_EDGE_FLARE2 || kind == ULT_WK_EDGE_FLAREDUMMY; }
static f32 f2_lerp(f32 a, f32 b, f32 t) { return a + (b - a) * t; }

static Entity *f2_ent(World *w, s32 idx, s32 kind)
{
    if (idx < 0 || idx >= w->nentities) return NULL;
    Entity *x = &w->entities[idx];
    if (x->kind != SM_KIND_ARTICLE || x->game != SM_GAME_ULTIMATE || x->art.kind != kind || ult_cart(x)->ended) return NULL;
    return x;
}

static Entity *f2_victim(World *w, const Entity *dummy)
{
    s32 i = ult_cart(dummy)->pkw[2];
    if (i < 0 || i >= w->nentities || w->entities[i].kind != SM_KIND_FIGHTER) return NULL;
    return &w->entities[i];
}

// edge_flaredummy's RATIO is its balls, ceil(POWER), over the victim's most balls (fighter_param 0x19f190006a, 5): 1 / 5, 2 / 5, 3 / 5 for one, two and three (the TRY fits of
// sp_edge_scin_hit 584 .. 599, sp_edge_sflare_h16 598 .. 621 where POWER / 5 left the converge 0.3 off, _full; the native that sets it was not found; claim ult.edge.flaredummy-power)
static f32 fd_ratio(World *w, const Entity *dm)
{
    const Entity *v = f2_victim(w, dm);
    f32 top = v ? ult_param_hash(w, v, 0x19f190006aull, 0) : 0.0F;
    const f32 pw = ult_cart(dm)->pkf[0], c = (f32)(s32)pw + (pw > (f32)(s32)pw ? 1.0F : 0.0F);
    return top > 0.0F ? c / top : 0.0F;
}

static s32 f2_count(World *w, s32 dummy_idx)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *x = &w->entities[i];
        if (x->kind == SM_KIND_ARTICLE && x->game == SM_GAME_ULTIMATE && x->art.kind == ULT_WK_EDGE_FLARE2 && !ult_cart(x)->ended && ult_cart(x)->pkw[2] == dummy_idx) n++;
    }
    return n;
}

// ref: edge_flaredummy fn_2fb30 (the model constraint: the victim's edge_flare_node joint at edge_flare_offset, the weapon's z stays 0)
static void fd_follow(World *w, Entity *e)
{
    const Entity *v = f2_victim(w, e);
    if (!v) return;
    Vec3 p = v->posture.pos;
    if (v->game != SM_GAME_ULTIMATE) {   // another game's fighter (a mixed match): no Ultimate joints or params to read; its body
        p.y += 0.5F * (v->coll.diamond.top + v->coll.diamond.bottom);   // centre stands in (fuzzer PB-X-MELEE: Melee's Ganondorf hit by Flare)
        e->posture.pos = (Vec3){ p.x, p.y, 0.0F };
        return;
    }
    (void)ult_joint_world(w, v, H("waist"), &p);
    e->posture.pos.x = p.x + ult_param_hash(w, v, H("edge_flare_offset_x"), 0);
    e->posture.pos.y = p.y + ult_param_hash(w, v, H("edge_flare_offset_y"), 0);
    e->posture.pos.z = 0.0F;
}

// ref: edge_flare2 fn_290f0 (the orbit's place for a length): dummy + (length, 0) turned by the dummy's rot_x + angle, eased with the ball's own place by FRAME / orbit_frame
static void f2_orbit(World *w, Entity *e, f32 len)
{
    UltArticle *a = ult_art(e);
    const Entity *d = f2_ent(w, a->pkw[2], ULT_WK_EDGE_FLAREDUMMY);
    if (!d) return;
    const UltArticle *da = ult_cart(d);
    f32 ang = da->pkf[4];
    if (da->pkw[1] > 0) ang += 360.0F / (f32)da->pkw[1] * (f32)a->pkw[4];
    a->pkf[5] = ang;
    f32 t = ang - 360.0F * (f32)(s32)(ang / 360.0F), sn, cs;
    ult_sincos((da->pkf[3] + t) * (ULT_PI / 180.0F), &sn, &cs);
    f32 px = d->posture.pos.x + len * cs + a->pkf[2], py = d->posture.pos.y + len * sn + a->pkf[3];
    f32 of = ult_vl(w, d, "param_flaredummy", "orbit_frame");
    f32 f = of > 0.0F ? (f32)a->pkw[0] / of : 1.0F;
    e->posture.pos.x = f2_lerp(px, e->posture.pos.x, f);
    e->posture.pos.y = f2_lerp(py, e->posture.pos.y, f);
    e->posture.pos.z = 0.0F;
    a->pkf[1] = len;
}

// POWER of a Flare's dummy (PT1230b, sephiroth note 2): param_special_s loop_max (3) x the Flare's RATIO, at least 1; its balls are ceil(POWER). pt_edge_sflare_mid / _h16 / _full, charges of
// 7, 16 and 27 frames of hold_max 27, make 1, 2 and 3 balls, and their orbit's turn (lerp(orbit_speed_min, _max, POWER / 5)) and TRY fit POWER 1, 1.78 and 3; the tapped one 1. The
// native code was not read (claim ult.edge.flaredummy-power)
static f32 fd_power(World *w, const Entity *own, f32 ratio)
{
    const f32 p = ult_vl(w, own, "param_special_s", "loop_max") * ratio;
    return p > 1.0F ? p : 1.0F;
}

// the move the Flare's hit entered in the staleness queue (its first live box's)
static s32 f2_flare_move(const Entity *fl)
{
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (fl->hit.hb[i].state != SM_HB_OFF) return fl->hit.hb[i].move;
    return (s32)(u32)H("special_s");
}

// a Flare that hurt a fighter makes the dummy (WeaponSpecializer / the Flare's hit; the dummy's work is the Flare's RATIO and the victim)
static void f2_flare_hit(World *w, Entity *fl)
{
    UltArticle *fa = ult_art(fl);
    if (fa->pkw[7] || fa->hit_victim < 0 || !(fl->art.outcome & SM_AOUT_HIT) || fa->hit_victim >= w->nentities || w->entities[fa->hit_victim].kind != SM_KIND_FIGHTER) return;
    Entity *own = world_entity(w, fl->art.spawner);
    const UltWeaponDef *d = weapon_def(ULT_WK_EDGE_FLAREDUMMY);
    if (!own || !d) return;
    // ref: main 0x9dfc70 (Sephiroth's handler of the Flare's hit event) and 0x33f08c0 (the dummy's): a victim who has this Sephiroth's dummy already gets no second one; the
    // event goes to that dummy, which, while in FLY, takes POWER + the Flare's POWER (at most the victim's most balls, 5) and adds to its FRAME
    // int(the Flare's RATIO x (orbit_life_ext_max - _min) + _min), taken out of FRAME_EXT (orbit_life_max, 210, at the make; claim ult.edge.flare-second-hit)
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (x->kind != SM_KIND_ARTICLE || x->game != SM_GAME_ULTIMATE || x->art.kind != ULT_WK_EDGE_FLAREDUMMY || ult_cart(x)->ended) continue;
        if (x->art.spawner != fl->art.spawner || ult_cart(x)->pkw[2] != fa->hit_victim) continue;
        fa->pkw[7] = 1;
        UltArticle *xa = ult_art(x);
        if (xa->status != ULT_WS_FDUM_FLY) return;
        const Entity *v = f2_victim(w, x);
        const f32 top = v ? ult_param_hash(w, v, 0x19f190006aull, 0) : 5.0F, pw = xa->pkf[0] + fd_power(w, own, fa->pkf[0]);
        xa->pkf[0] = pw > top ? top : pw;
        const s32 lo = (s32)ult_vl(w, x, d->params, "orbit_life_ext_min"), hi = (s32)ult_vl(w, x, d->params, "orbit_life_ext_max");
        const s32 ext = (s32)(fa->pkf[0] * (f32)(hi - lo) + (f32)lo);
        const s32 add = xa->pkw[6] > ext ? ext : xa->pkw[6];
        xa->pkw[6] -= add;
        xa->pkw[0] += add;
        xa->use = fa->use;   // (the balls made after it take this Flare's staleness: sp_edge_sflare_twice 657)
        xa->pkw[7] = f2_flare_move(fl);
        return;
    }
    Entity *e = article_spawn(w, entity_game(w, own), own, d->kind, 0, d->flags);
    if (!e) return;
    fa->pkw[7] = 1;
    e->art.id = next_item_id(w);
    e->fighter.chr = own->fighter.chr;
    e->fighter.port = -1;
    UltArticle *a = ult_art(e);
    a->hit_victim = a->shield_victim = a->clank_other = -1;
    a->power_mul = a->speed_mul = 1.0F;
    a->visible = 1;
    a->rate = 1.0F;
    e->posture.facing = own->posture.facing;
    e->situation = SM_AIR;
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->air = 1;
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    a->use = fa->use;
    a->pkw[0] = (s32)ult_vl(w, e, d->params, "orbit_life");   // FRAME
    a->pkw[1] = 0;                                            // COUNT (the Flare 2s made)
    a->pkw[2] = fa->hit_victim;                               // the victim
    a->pkw[5] = 0;                                            // gone next tick
    a->pkw[6] = (s32)ult_vl(w, e, d->params, "orbit_life_max");   // FRAME_EXT (what a second Flare can still add to FRAME)
    a->pkw[7] = f2_flare_move(fl);                            // the Flare's move (its balls' staleness)
    a->pkf[0] = fd_power(w, own, fa->pkf[0]);                 // POWER (the Flare's charge)
    a->pkf[1] = ult_vl(w, e, d->params, "orbit_speed_min");   // SPEED
    a->pkf[2] = 0.0F;
    a->pkf[3] = 0.0F;                                         // rot_x
    a->pkf[4] = 0.0F;                                         // ANGLE
    e->posture.pos = e->posture.pos_prev = fl->posture.pos;
    fd_follow(w, e);
    e->posture.pos_prev = e->posture.pos;
    set_status(w, e, ULT_WS_FDUM_FLY);
}

static void f2_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)w; (void)owner; (void)e; (void)d;   // (made only by f2_flare_hit and fd_generate)
}

// the dummy's main loop makes a Flare 2 at its own place (Article.generate W@FLARE2)
static void fd_generate(World *w, Entity *dm, s32 dm_idx)
{
    UltArticle *da = ult_art(dm);
    Entity *own = world_entity(w, dm->art.spawner);
    const UltWeaponDef *d = weapon_def(ULT_WK_EDGE_FLARE2);
    if (!own || !d) return;
    // ref: edge_flaredummy FLY main loop: send_event_nodes(0x123316d5b8) before each generate; main 0x33ee0b0, a ball's handler: one in PRE or FLY eases again
    // (FRAME orbit_frame, XLU_FRAME orbit_frame + orbit_xlu_frame) onto its new place among the balls (claim ult.edge.flare-second-hit)
    {
        const s32 of = (s32)ult_vl(w, dm, "param_flaredummy", "orbit_frame"), xf = (s32)ult_vl(w, dm, "param_flaredummy", "orbit_xlu_frame");
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *x = &w->entities[i];
            if (x->kind != SM_KIND_ARTICLE || x->art.kind != ULT_WK_EDGE_FLARE2 || ult_cart(x)->ended || ult_cart(x)->pkw[2] != dm_idx) continue;
            if (ult_cart(x)->status != ULT_WS_FL2_PRE && ult_cart(x)->status != ULT_WS_FL2_FLY) continue;
            ult_art(x)->pkw[0] = of;
            if (ult_cart(x)->status == ULT_WS_FL2_FLY) ult_art(x)->pkw[3] = of + xf;
        }
    }
    Entity *e = article_spawn(w, entity_game(w, own), own, d->kind, 0, d->flags);
    if (!e) return;
    e->art.id = next_item_id(w);
    e->fighter.chr = own->fighter.chr;
    e->fighter.port = -1;
    UltArticle *a = ult_art(e);
    a->hit_victim = a->shield_victim = a->clank_other = -1;
    a->power_mul = a->speed_mul = 1.0F;
    a->visible = 1;
    a->rate = 1.0F;
    e->posture.facing = own->posture.facing;
    e->situation = SM_AIR;
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->air = 1;
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    a->use = da->use;
    const Entity *v = f2_victim(w, dm);
    a->pkw[2] = dm_idx;                                   // the dummy
    a->pkw[4] = f2_count(w, dm_idx) - 1;                  // the index among the dummy's balls (get_flare2_index): one less than the count with it, from 0 (sp_edge_sflare_full 371: the balls' turns)
    a->pkw[3] = (s32)ult_vl(w, dm, "param_flaredummy", "orbit_xlu_frame");   // XLU_FRAME
    a->pkw[1] = -1;                                       // DELAY
    // the ball's offset: none for the first, the victim's edge_flare_variable_x1 / _y1 for the second and _x2 / _y2 for the third (Fox: 0.1 / 0.1, -0.1 / -0.1;
    // sp_edge_sflare_h16 / _full 372 ..; claim ult.edge.flaredummy-power)
    a->pkf[2] = a->pkf[3] = 0.0F;
    // (main 0x33ee0b0 picks the pair by the ball's INDEX mod 3: a fourth ball has none, a fifth the first pair)
    const s32 vi = a->pkw[4] % 3;
    if (v && vi != 0) {
        a->pkf[2] = ult_param_hash(w, v, vi == 1 ? H("edge_flare_variable_x1") : H("edge_flare_variable_x2"), 0);
        a->pkf[3] = ult_param_hash(w, v, vi == 1 ? H("edge_flare_variable_y1") : H("edge_flare_variable_y2"), 0);
    }
    a->pkf[4] = v ? ult_param_hash(w, v, H("edge_flare_radius"), 0) : 13.0F;   // RADIUS
    e->posture.pos = e->posture.pos_prev = dm->posture.pos;
    set_status(w, e, ULT_WS_FL2_PRE);
    da->pkw[1] = f2_count(w, dm_idx);
    // a ball's staleness is its owner's queue when it is made, by the latest Flare that hit the victim: fresh (1.05) for the balls of the first Flare though its hit
    // is in the queue, and 1 - 0.08545 for the fourth one made after a second Flare hit (both Flares in the queue, its own the newest; sp_edge_sflare_twice 657 .. 681)
    a->stale_fix = 0.0F;
    a->stale_fix = ult_stale_mul(w, e, da->pkw[7], a->use) / a->power_mul;
}

static void f2_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_EDGE_FLAREDUMMY) { a->motion = 0; a->frame = 0.0F; return; }
    const Entity *d = f2_ent(w, a->pkw[2], ULT_WK_EDGE_FLAREDUMMY);
    f32 ratio = d ? fd_ratio(w, d) : 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    a->frame = 0.0F;
    switch (status) {
    case ULT_WS_FL2_PRE:   // ref: edge_flare2 PRE main: motion pre, FRAME orbit_frame, SPEED 0
        a->motion = H("pre");
        a->pkw[0] = d ? (s32)ult_vl(w, d, "param_flaredummy", "orbit_frame") : 0;
        a->pkf[0] = 0.0F;
        break;
    case ULT_WS_FL2_FLY:   // ref: edge_flare2 FLY main: motion fly; DELAY -1 (kept while the dummy is in TRY)
        hitbox_clear_all(&e->hit);
        if (!(d && ult_cart(d)->status == ULT_WS_FDUM_TRY)) a->pkw[1] = -1;
        xart_motion(w, e, "fly", "game_fly");
        break;
    case ULT_WS_FL2_TRY: { // ref: edge_flare2 TRY main: SPEED -lerp(conve_min_reverse, conve_max_reverse, RATIO), FRAME 0
        hitbox_clear_all(&e->hit);
        f32 r0 = d ? ult_vl(w, d, "param_flaredummy", "conve_min_reverse") : 0.0F, r1 = d ? ult_vl(w, d, "param_flaredummy", "conve_max_reverse") : 0.0F;
        a->pkf[0] = -f2_lerp(r0, r1, ratio);
        a->pkw[0] = 0;
        xart_motion(w, e, "try", "game_try");
        break;
    }
    case ULT_WS_FL2_EXP:   // ref: edge_flare2 EXP main: motion exp, FRAME 0
        hitbox_clear_all(&e->hit);
        a->pkw[0] = 0;
        xart_motion(w, e, "exp", "game_exp");
        for (u32 i = 0; i < SM_HITBOXES; i++) e->hit.hb[i].flags &= ~SM_HBF_NO_HITLAG;   // (game_exp's ATTACK says disable-hitlag, yet Fox stops 7 ticks in the game: sp_edge_scin_hit 600; claim ult.edge.flare2-exp-lag)
        break;
    default:
        hitbox_clear_all(&e->hit);
        xart_motion(w, e, "end", "game_end");
        break;
    }
}

static void f2_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_EDGE_FLAREDUMMY) {
        const Entity *v = f2_victim(w, e);
        // ref: edge_flaredummy fn_2f8d0: the victim dead or in standby ends every ball (END) and the dummy with them (the short END motion is not played here)
        bool gone = !v || ult_cext(v)->status == UST_DEAD || ult_cext(v)->status == UST_STANDBY;
        if (gone) {
            s32 me = (s32)(e - w->entities);
            for (s32 i = 0; i < w->nentities; i++) {
                Entity *x = &w->entities[i];
                if (x->kind == SM_KIND_ARTICLE && x->art.kind == ULT_WK_EDGE_FLARE2 && ult_cart(x)->pkw[2] == me) remove_weapon(w, x);
            }
        }
        if (a->pkw[5] || gone) remove_weapon(w, e);
        return;
    }
    f32 was = a->frame;
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (a->status == ULT_WS_FL2_EXP && a->frame >= 1.0F) remove_weapon(w, e);   // (game_exp's frame 1: notify_event_msc_cmd, the ball is gone)
}

// the exec of the dummy (FRAME, the turn) and of a ball (the orbit, TRY's two steps)
static void f2_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    if (e->art.kind == ULT_WK_EDGE_FLAREDUMMY) {
        const Entity *v = f2_victim(w, e);
        f32 ratio = fd_ratio(w, e);
        if (a->status == ULT_WS_FDUM_FLY) {
            a->pkw[0]--;
            f32 mn = ult_vl(w, e, "param_flaredummy", "orbit_speed_min"), mx = ult_vl(w, e, "param_flaredummy", "orbit_speed_max");
            f32 top = v ? ult_param_hash(w, v, 0x19f190006aull, 0) : 0.0F;
            a->pkf[1] = top > 0.0F ? f2_lerp(mn, mx, a->pkf[0] / top) : mn;
        } else {
            f32 br = f2_lerp(ult_vl(w, e, "param_flaredummy", "conve_min_brake"), ult_vl(w, e, "param_flaredummy", "conve_max_brake"), ratio);
            f32 lo = f2_lerp(ult_vl(w, e, "param_flaredummy", "conve_min_speed_min"), ult_vl(w, e, "param_flaredummy", "conve_max_speed_min"), ratio);
            f32 sp = a->pkf[1] - br;
            a->pkf[1] = sp > lo ? sp : lo;
        }
        a->pkf[3] += 2.0F * ULT_PI * a->pkf[1];   // (rot_x in degrees)
        return;
    }
    Entity *d = f2_ent(w, a->pkw[2], ULT_WK_EDGE_FLAREDUMMY);
    if (!d) return;
    f32 ratio = fd_ratio(w, d);
    if (a->status == ULT_WS_FL2_PRE) {
        a->pkw[0]--;
        f2_orbit(w, e, a->pkf[4]);
    } else if (a->status == ULT_WS_FL2_FLY) {
        if (a->pkw[3] > 0) a->pkw[3]--;
        if (a->pkw[0] > 0) a->pkw[0]--;
        if (a->pkw[1] > 0) a->pkw[1]--;
        f2_orbit(w, e, a->pkf[4]);
    } else if (a->status == ULT_WS_FL2_TRY) {
        f32 acc = f2_lerp(ult_vl(w, d, "param_flaredummy", "conve_min_accel"), ult_vl(w, d, "param_flaredummy", "conve_max_accel"), ratio);
        f32 cap = f2_lerp(ult_vl(w, d, "param_flaredummy", "conve_min_speed_max"), ult_vl(w, d, "param_flaredummy", "conve_max_speed_max"), ratio);
        f32 sp = a->pkf[0] + acc;
        sp = sp < cap ? sp : cap;
        a->pkf[0] = sp;
        f32 len = a->pkf[1] - sp;
        f2_orbit(w, e, len > 0.0F ? len : 0.0F);
        f32 dx = d->posture.pos.x - e->posture.pos.x, dy = d->posture.pos.y - e->posture.pos.y, l = sm_sqrtf(dx * dx + dy * dy);
        if (l > 0.0F) e->posture.pos.x += dx / l * sp, e->posture.pos.y += dy / l * sp;
    }
}

static void f2_hit(World *w, Entity *e)
{
    (void)w; (void)e;   // (the box goes on through what it hits; the ball's end is its own)
}

// the status mains (and the dummy's model constraint, which moves it after the weapons' exec)
static void f2_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    s32 me = (s32)(e - w->entities);
    if (e->art.kind == ULT_WK_EDGE_FLAREDUMMY) {
        if (a->status == ULT_WS_FDUM_FLY) {
            if (a->pkw[0] > 0) {
                if (a->status_frame != 0) {
                    s32 want = (s32)a->pkf[0] + (a->pkf[0] > (f32)(s32)a->pkf[0] ? 1 : 0);   // ceil(POWER)
                    while (a->pkw[1] < want) {   // (all of them in the one tick: sp_edge_sflare_full 370)
                        const s32 had = f2_count(w, me);
                        fd_generate(w, e, me);
                        if (f2_count(w, me) != had + 1) break;   // (no room for another)
                    }
                }
            } else {
                set_status(w, e, ULT_WS_FDUM_TRY);   // ref: edge_flaredummy TRY main: the balls are told (their DELAY)
                s32 k = 0;
                s32 conve = (s32)ult_vl(w, e, "param_flaredummy", "conve_frame");
                Entity *first = NULL;
                for (s32 i = w->nentities - 1; i >= 0; i--) {   // (the newest ball first: sp_edge_sflare_full 609, 617, 625 for the third, second and first)
                    Entity *x = &w->entities[i];
                    if (x->kind == SM_KIND_ARTICLE && x->art.kind == ULT_WK_EDGE_FLARE2 && !ult_cart(x)->ended && ult_cart(x)->pkw[2] == me) ult_art(x)->pkw[1] = k++ * conve, first = x;
                }
                // ref: main 0x33ee0b0 (the ball's handler of the dummy's TRY event): the ball of index 0, the oldest and the last to go, takes set_reaction_mul_3rd((1 - r) + conve_power_mul x r)
                // with r = (COUNT - 1) x 0.25 (claim ult.edge.flare2-last-power: Fox launched 1.0875 / 1.175 harder by the last of two / three, sp_edge_sflare_h16 621, _full 639)
                if (first && a->pkw[1] >= 1) {
                    const f32 r = (f32)(a->pkw[1] - 1) * 0.25F, pm = ult_vl(w, e, "param_flaredummy", "conve_power_mul");
                    ult_art(first)->react_mul = (1.0F - r) + pm * r;
                }
            }
        }
        if (f2_count(w, me) == 0) a->pkw[5] = 1;   // (no ball left: notify_event_msc_cmd, the dummy goes with the next tick)
        fd_follow(w, e);                           // (the model constraint goes on all the same: sp_edge_scin_hit 601)
        return;
    }
    Entity *d = f2_ent(w, a->pkw[2], ULT_WK_EDGE_FLAREDUMMY);
    if (!d) { remove_weapon(w, e); return; }
    if (a->status == ULT_WS_FL2_PRE) {
        if (a->pkw[0] <= 0) set_status(w, e, ULT_WS_FL2_FLY);
    } else if (a->status == ULT_WS_FL2_FLY) {
        if (a->pkw[1] == 0) set_status(w, e, ULT_WS_FL2_TRY);
    } else if (a->status == ULT_WS_FL2_TRY) {
        f32 dx = d->posture.pos.x - e->posture.pos.x, dy = d->posture.pos.y - e->posture.pos.y, l = sm_sqrtf(dx * dx + dy * dy);
        if (l <= ult_vl(w, d, "param_flaredummy", "conve_radius") || l <= a->pkf[0]) set_status(w, e, ULT_WS_FL2_EXP);
        else a->notest = 1;   // (the box is listed but hits nothing: the game's ball hurts Fox once, with the explosion's box, not with this one that passes his hand a tick before; claim ult.edge.flare2-try-box)
    }
    if (a->status == ULT_WS_FL2_EXP) {   // (run in the tick the status changes too: sp_edge_scin_hit 600)
        // ref: edge_flare2 EXP loop: the ball stands conve_radius from the dummy, on the side it came from
        f32 dx = d->posture.pos.x - e->posture.pos.x, dy = d->posture.pos.y - e->posture.pos.y, l = sm_sqrtf(dx * dx + dy * dy);
        f32 r = ult_vl(w, d, "param_flaredummy", "conve_radius");
        if (l > 0.0F) e->posture.pos.x = d->posture.pos.x - dx / l * r, e->posture.pos.y = d->posture.pos.y - dy / l * r;
    }
}
