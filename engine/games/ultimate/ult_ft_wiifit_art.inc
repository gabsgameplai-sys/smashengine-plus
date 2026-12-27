// ult_ft_wiifit_art.inc — wave 9 (task b, mechanisms) of the weapons (research/ultimate/status_interpreter.md section 25b); included by ult_article.c after the wave 7 ones.

// --- Wii Fit Trainer's Header ball (ITEM_KIND_WIIFITBALL 0x8F; claims ult.wiifit.ball-*) -----------------------------------------------------------------------------------------
// ref: sp_wiifit_art (SPECIAL_S at 481), param_wiifitball. Native code: the lua statuses call nothing, the item appears on the record of the status's first frame (state 3, motion frame 0, owner none)
// 7.39339 forward and 6.731 up of the fighter on the ground (the trace's numbers; param start_offset_ground_x / _y are 8 / 0.2 and do not give them) with the speed start_ground_speed_y, which falls
// start_ground_gravity a tick (the update takes the fall, then the step); from the motion frame stay_ground_start_frame the speed is stay_ground_speed_y, a hover. A fighter's hitbox that reaches its
// hurt sphere (hit_size 3.7) hits it (ult_article_struck): the fighter stops (the strike's stop, claim ult.wiifit.ball-stop), the ball takes owner and credit, state 5 (HIT) with motion frame 0, the speed
// heading_shot_speed along heading_shot_degree_max below the fighter's facing (the ball sat under the hitbox's centre; the lerp to _min is a guess, untraced), the stop of the strike and a hitbox of its
// own (3.5, 5 damage, angle 55, kbg 80, bkb 40). In flight the fall is gravity_accel a tick; a floor under its rhombus (map_collision_wiifitball: 2) bounds it: x at 0.9, y at -bound_refspeed_mul_y of the
// speed it came with (next update), life_minous_bound_ground off its life (170); a fighter's hit on it (it hit one): it leaves the victim at reflect_angle (the direction away from the victim, 180 - 110
// degrees from the facing) with bound_refspeed_throw_mul of the speed it came with, the victim's stop, life_minous_bound_character off its life. Its life out on a touch: gone.
#define WS_AGE(a) ((a)->pkw[0])
#define WS_SHOT_N(a) ((a)->pkw[2])   // records since the shot began
#define WS_SHOT_AGE(a) ((a)->pkw[1])  // the hold's age when it was fired (-1: a stored full charge)
#define WS_SHOT_HELD(a) ((a)->pkw[3]) // 1: a held ball that was fired and still shows the hold's state
static void ws_vanish(World *w, Entity *owner);
static void ws_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void ws_act(World *w, Entity *e);
static bool ws_kind(s32 kind);
#define WB_LAST(a) ((a)->pkw[0])      // the World tick of the last strike on it
#define WB_BOUNCE(a) ((a)->pkw[1])    // a floor touch last record: the turn comes first this update
#define WB_FLOOR_R 2.0F               // map_collision_wiifitball: the rhombus's down
#define WB_STRIKE_LAG 5               // the stop of a strike on the ball: 5 shown on both sides (the trace: hitlag 5 at 511 on the fighter and the ball)
#define WB_DMG_MUL 1.944661F           // the ball's hit on Fox dealt 11.668 under the 1v1 multiplier: 5 x 1.9447 x 1.2 (one sample, claim ult.wiifit.ball-power)

static void wb_box(Entity *e)
{
    UltArticle *a = ult_art(e);
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = 5.0F, hb->angle = 55, hb->kbg = 80.0F, hb->bkb = 40.0F, hb->wkb = 0.0F, hb->radius = 3.5F;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;   // (the hit on Fox stopped 11 ticks: floor(11.668 x 1.0))
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->move = -1;
    hb->instance = 0;
    a->hb_attr[0] = H("collision_attr_normal");
}

static void wb_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (ws_kind(d->kind)) { ws_generate(w, owner, e, d); return; }
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    bool air = owner->situation != SM_GROUND;
    // the air's place is the ground's moved by the params' difference (start_offset_air_y - start_offset_ground_y); untraced
    f32 dy = air ? ult_vl(w, owner, d->params, "start_offset_air_y") - ult_vl(w, owner, d->params, "start_offset_ground_y") : 0.0F;
    e->posture.pos = e->posture.pos_prev = air ? v3(owner->posture.pos.x + lr * 6.985745F, owner->posture.pos.y + 11.072691F, 0.0F)   // (the air Header: sp_wiifit_air 547, one sample; claim ult.wiifit.ball-spawn-air)
                                                : v3(owner->posture.pos.x + lr * 7.39339F, owner->posture.pos.y + 6.731083F + dy, 0.0F);
    e->posture.facing = owner->posture.facing;
    e->art.credit = -1;   // (the trace shows no owner until a fighter hits it)
    a->air = air;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->init_life = 0;
    a->life = (s32)ult_vl(w, owner, d->params, "life");
    a->speed[0] = 0.0F;
    a->speed[1] = ult_vl(w, owner, d->params, air ? "start_air_speed_y" : "start_ground_speed_y");
    a->motion = 0x6218568e4ULL;
    a->frame = 0.0F;
    WB_LAST(a) = -1000;
    WB_BOUNCE(a) = 0;
    e->situation = SM_AIR;
    a->status = ULT_WS_WB_STAY;
}

static void wb_status(World *w, Entity *e, s32 status) { (void)w; (void)e; (void)status; }

static void wb_act(World *w, Entity *e)
{
    if (ws_kind(e->art.kind)) { ws_act(w, e); return; }
    UltArticle *a = ult_art(e);
    if (a->status == 6) { a->ended = 1; return; }   // (DEAD for a record, then gone)
    a->frame += 1.0F;
    a->life--;
    if (a->status == ULT_WS_WB_STAY) {
        bool hover = a->frame > ult_vl(w, e, "param_wiifitball", a->air ? "stay_air_start_frame" : "stay_ground_start_frame");   // (the hover's speed was set after the step of the start frame)
        a->speed[1] -= ult_vl(w, e, "param_wiifitball", hover ? (a->air ? "stay_air_gravity" : "stay_ground_gravity") : (a->air ? "start_air_gravity" : "start_ground_gravity"));
        return;
    }
    if (WB_BOUNCE(a)) {   // the touch of the last record: x worn to 0.9, y turned and worn to bound_refspeed_mul_y; the fall comes after
        a->speed[0] *= 0.9F;
        a->speed[1] = -a->speed[1] * ult_vl(w, e, "param_wiifitball", "bound_refspeed_mul_y");
        WB_BOUNCE(a) = 0;
    }
    a->speed[1] -= ult_vl(w, e, "param_wiifitball", "gravity_accel");
    f32 mx = ult_vl(w, e, "param_wiifitball", "gravity_accel_max");
    if (a->speed[1] < -mx) a->speed[1] = -mx;
    // the ball's hit damage is 5 + attack_mul x |v|, |v| the speed after this update's gravity, to attack_power_max (11.668 at |v| 3.3738 and 11.736 at 3.4147 under the 1v1 multiplier;
    // sp_wiifit_art 535 and sp_wiifit_header_up 654; claim ult.wiifit.ball-power)
    if (a->status == ULT_WS_WB_HIT) {
        f32 d = 5.0F + ult_vl(w, e, "param_wiifitball", "attack_mul") * sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]), mx = ult_vl(w, e, "param_wiifitball", "attack_power_max");
        a->power_mul = (d > mx ? mx : d) / 5.0F;   // (the hitbox keeps its listed damage 5)
    }
}

static void wb_move(World *w, Entity *e)
{
    if (ws_kind(e->art.kind)) return;
    UltArticle *a = ult_art(e);
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->situation = SM_AIR;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    // past the blast zone the ball is DEAD (state 6, no hitbox, no speed) for a record and gone (sp_wiifit_header_hit 438: x -241.43 of a zone at -240; claim ult.wiifit.ball-dead)
    const Stage *st = world_stage(w);
    if (st && (e->posture.pos.x < st->blast.left || e->posture.pos.x > st->blast.right || e->posture.pos.y < st->blast.bottom || e->posture.pos.y > st->blast.top)) {
        a->status = 6, a->frame = 0.0F, a->speed[0] = a->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        hitbox_clear_all(&e->hit);
        return;
    }
    // the hover begins after the step of the frame stay_ground_start_frame
    if (a->status == ULT_WS_WB_STAY && a->frame >= ult_vl(w, e, "param_wiifitball", a->air ? "stay_air_start_frame" : "stay_ground_start_frame"))
        a->speed[1] = ult_vl(w, e, "param_wiifitball", a->air ? "stay_air_speed_y" : "stay_ground_speed_y");
}

static void wb_collide(World *w, Entity *e)
{
    if (ws_kind(e->art.kind)) return;
    UltArticle *a = ult_art(e);
    f32 y = 0.0F;
    if (a->status != ULT_WS_WB_HIT || a->speed[1] > 0.0F || !t3_floor(w, e, WB_FLOOR_R, &y)) return;
    e->posture.pos.y = y;
    a->life -= (s32)ult_vl(w, e, "param_wiifitball", "life_minous_bound_ground");
    if (a->life <= 0) { remove_weapon(w, e); return; }
    WB_BOUNCE(a) = 1;
}

// its hit on a fighter
static void wb_hit(World *w, Entity *e)
{
    if (ws_kind(e->art.kind)) {   // the shot is gone with its hit
        if (ult_art(e)->status == 2) ult_art(e)->ended = 1;
        return;
    }
    UltArticle *a = ult_art(e);
    if (e->art.outcome & SM_AOUT_SHIELD) { a->ended = 1; return; }
    if (a->status != ULT_WS_WB_HIT || a->hit_victim < 0 || a->hit_victim >= w->nentities) return;
    const Entity *vic = &w->entities[a->hit_victim];
    a->hitlag = t3_victim_lag(w, e);
    f32 sp = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]) * ult_vl(w, e, "param_wiifitball", "bound_refspeed_throw_mul"), sn, cs;
    ult_sincos((180.0F - ult_vl(w, e, "param_wiifitball", "reflect_angle")) * (ULT_PI / 180.0F), &sn, &cs);
    f32 side = e->posture.pos.x >= vic->posture.pos.x ? 1.0F : -1.0F;
    a->speed[0] = side * sp * cs;
    a->speed[1] = sp * sn;
    a->life -= (s32)ult_vl(w, e, "param_wiifitball", "life_minous_bound_character");
}

// A fighter's hitbox reaches the ball: it is hit unless it was within hit_invalid_frame of its last hit
bool ult_article_strikable(const World *w, const Entity *art, f32 *r)
{
    if (art->kind == SM_KIND_ARTICLE && wt_tree(art->art.kind)) return wt_tree_strikable(w, art, r);   // (Timber's tree: wave 35e)
    if (art->kind == SM_KIND_ARTICLE && art->art.kind == ULT_WK_DH_GUNMAN) return dhg_strikable(w, art, r);
    if (art->kind == SM_KIND_ARTICLE && art->game == SM_GAME_ULTIMATE && mk_kind(art->art.kind)) return mk_strikable(w, art, r);   // (Bowser Jr.'s Mechakoopa: R7-U-MECHAKOOPA)   // (the Wild Gunman as a target: wave 35e)
    if (art->kind == SM_KIND_ARTICLE && art->game == SM_GAME_ULTIMATE && art->art.kind == ULT_WK_PIKMIN) return olm_strikable(w, art, r);   // (a clinging Pikmin: PT1219 round 4)
    if (art->kind != SM_KIND_ARTICLE || art->game != SM_GAME_ULTIMATE || art->art.kind != ULT_WK_WIIFIT_BALL) return false;
    const UltArticle *a = ult_cart(art);
    if (a->ended || a->pending || a->fresh) return false;
    if ((s32)w->tick - WB_LAST(a) < (s32)ult_vl(w, art, "param_wiifitball", "hit_invalid_frame")) return false;
    *r = ult_vl(w, art, "param_wiifitball", "hit_size");
    return true;
}

bool ult_article_struck_by_weapon(World *w, Entity *art, Entity *wp, u32 hb)
{
    return art->art.kind == ULT_WK_PIKMIN && olm_struck_weapon(w, art, wp, hb);
}

bool ult_article_struck(World *w, Entity *art, Entity *atk, u32 hb)
{
    if (wt_tree(art->art.kind)) return wt_tree_struck(w, art, atk, hb);   // (Timber's tree: wave 35e)
    if (art->art.kind == ULT_WK_DH_GUNMAN) return dhg_struck(w, art, atk, hb);   // (and the Wild Gunman)
    if (mk_kind(art->art.kind)) return mk_struck(w, art, atk, hb);   // (and Bowser Jr.'s Mechakoopa)
    if (art->art.kind == ULT_WK_PIKMIN) return olm_struck(w, art, atk, hb);   // (and a clinging Pikmin)
    UltArticle *a = ult_art(art);
    (void)hb;
    WB_LAST(a) = (s32)w->tick;
    // the heading: the ball is under the hitbox's centre here, so the steepest angle (-22); a ball above it is a guess between that and heading_shot_degree_min (13), untraced
    f32 lr = (f32)atk->posture.facing, dmin = ult_vl(w, art, "param_wiifitball", "heading_shot_degree_min"), dmax = ult_vl(w, art, "param_wiifitball", "heading_shot_degree_max");
    f32 dy = art->posture.pos.y - atk->hit.hb[hb].pos.y, dx = art->posture.pos.x - atk->hit.hb[hb].pos.x, dz = art->posture.pos.z - atk->hit.hb[hb].pos.z;
    // a ball level with or under the centre leaves at the steepest angle (-22: sp_wiifit_header_hit 361); one above it by the horizontal distance to the centre over the hitbox's radius (the air Header,
    // 0.5 above and 1.82 ahead: -10.835 = 13 - 35 x (1 - 1.8165 / 5.7), four air samples at one geometry; claim ult.wiifit.ball-heading)
    f32 t = dy <= 0.0F ? 1.0F : 1.0F - sm_sqrtf(dx * dx + dz * dz) / atk->hit.hb[hb].radius;
    if (t < 0.0F) t = 0.0F;
    f32 deg = dmin + (dmax - dmin) * t, sn, cs;
    ult_sincos(deg * (ULT_PI / 180.0F), &sn, &cs);
    f32 sp = ult_vl(w, art, "param_wiifitball", "heading_shot_speed");
    a->speed[0] = lr * sp * cs;
    a->speed[1] = sp * sn;
    a->status = ULT_WS_WB_HIT;
    a->motion = 0x647c02d3bULL;
    a->frame = 0.0F;
    a->hitlag = WB_STRIKE_LAG;
    a->power_mul = WB_DMG_MUL;
    a->no_stale = 1;
    art->art.credit = (s8)entity_index(w, atk);
    wb_box(art);
    Hitbox *h = &art->hit.hb[0];
    h->state = SM_HB_FIRST;
    h->pos = h->pos_prev = art->posture.pos;
    // the fighter's stop (its hit on an item: the motion creeps through it as through a hit's)
    UltExt *x = ult_ext(atk);
    s32 n = WB_STRIKE_LAG + 1;
    if (n - 1 > x->stop_hit) {
        x->stop_hit = n - 1;
        x->stop_hit_total = n - 1;
        x->stop_frame0 = x->frame;
        x->stop_age = 0;
    }
    x->jostle_ignore = (s32)ult_cp(w, atk, "hit_stop_invalid_jostle_frame");
    return true;
}

// SPECIAL_S: the ball is made on the status's first frame, one at a time (heading_ball_max)
void ult_article_status_entered(World *w, Entity *owner, s32 status)
{
    ult_robgyro_fighter_status(w, owner, status);   // (wave 35d: R.O.B.'s Gyro and its holder follow his Down Special)
    ult_bike_fighter_status(w, owner, status);   // (wave 10: Wario's SPECIAL_S goes on to START, his bike follows his statuses)
    ult_rb_fighter_status(w, owner, status);   // (wave 48b: Mega Man's shoot statuses put the buster arm on)
    if (owner->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, owner)->base.name, "wiifit")) return;
    if (status == ULT_WIIFIT_SPECIAL_N_SHOOT) {   // the stored charge fired (claim ult.wiifit.sun-shot): the ball is made on the status's first frame; a ball still held turns into the shot (ws_act)
        bool held = false;
        for (s32 i = 0; i < w->nentities && !held; i++) {
            const Entity *b = &w->entities[i];
            held = b->kind == SM_KIND_ARTICLE && b->game == SM_GAME_ULTIMATE && ws_kind(b->art.kind) && world_entity(w, b->art.spawner) == owner && ult_cart(b)->status == 1;
        }
        if (!held && !ult_article_exists(w, owner, ULT_WIIFIT_ARTICLE_SUN)) (void)ult_article_generate(w, owner, ULT_WIIFIT_ARTICLE_SUN);
    } else if (status != ULT_WIIFIT_SPECIAL_N_HOLD) ws_vanish(w, owner);
    else if (!ult_article_exists(w, owner, ULT_WIIFIT_ARTICLE_SUN)) (void)ult_article_generate(w, owner, ULT_WIIFIT_ARTICLE_SUN);   // (the game script makes it before the hold; the probe lists it from the hold's first record)
    if (status != ULT_WIIFIT_SPECIAL_S) return;
    if (ult_article_exists(w, owner, ULT_WIIFIT_ARTICLE_BALL)) return;
    (void)ult_article_generate(w, owner, ULT_WIIFIT_ARTICLE_BALL);
}

// --- Wii Fit Trainer's Sun Salutation ball (WEAPON_KIND_WIIFIT_SUNBULLET 0xED; FIGHTER_WIIFIT_GENERATE_ARTICLE_SUNBULLET 1 (HULAHOOP is 0); claims ult.wiifit.sun-*) ---------------------------------------------------
// ref: sp_wiifit_art (SPECIAL_N's hold, status 481 from 358): the game script makes it on the hold's first frame at the hand's place; it holds (state 1) while the charge builds, drifting forward 0.0573 a
// tick, its hitbox (damage 0) a sphere of radius x scale with the scale growing 0.2 + n x 0.6 / 85 over the charge (param_sunbullet radius 7.5); the release (status 485) turns it into state 3 (VANISH) for a
// record with no hitbox, and it is gone the one after.

static bool ws_kind(s32 kind) { return kind == ULT_WK_WIIFIT_SUN; }

static void ws_box(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    f32 sc = 0.2F + (f32)WS_AGE(a) * (0.6F / 85.0F);
    hb->damage = 0.0F, hb->angle = 50, hb->kbg = 130.0F, hb->bkb = 10.0F, hb->wkb = 0.0F, hb->radius = ult_vl(w, e, "param_sunbullet", "radius") * sc;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = 0.0F, hb->sdi_mul = 0.8F;   // (the game lists hitlag_mul 0 and sdi_mul 0.8; the charging ball hits nobody in the recordings: sp_wiifit_sun_near)
    // (the held ball pushes Fox without a reaction: sp_wiifit_sun_near 370, a damage-energy push of 0.644 and no state change; claim ult.wiifit.sun-push)
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR | SM_HBF_FLINCHLESS;
    hb->rehit = 7;   // (the game pushes Fox every 10 ticks, its hit list holding him for the first 6: sp_wiifit_sun_near 370 .. 436)
    hb->move = -1;
    hb->instance = 0;
    a->hb_attr[0] = H("collision_attr_normal");
}

static void ws_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 6.25F, owner->posture.pos.y + 11.445626F, -0.5846231F);
    e->posture.facing = owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
    e->art.life = (f32)a->life;
    WS_AGE(a) = 0;
    WS_SHOT_HELD(a) = 0;
    a->motion = 0x41fca0d07ULL;
    a->frame = 0.0F;
    e->situation = SM_AIR;
    if (ult_cext(owner)->status == ULT_WIIFIT_SPECIAL_N_SHOOT) {   // the shot: SPAWN (state 0) for three records at the hand, then FLY
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 11.12F, owner->posture.pos.y + 11.6825F, -0.9994112F);
        a->status = 0;
        WS_SHOT_N(a) = 0, WS_SHOT_AGE(a) = -1, WS_SHOT_HELD(a) = 0;
        return;
    }
    ws_box(w, e);
    a->status = 1;
}

// The shot (claim ult.wiifit.sun-shot): FLY from the fourth record at speed lerp(speed_min, speed_max, charge), its hitbox the script's two boxes lerped by the charge ratio
// (0: damage 5, kbg 63, bkb 30, size 1.5; 1: damage 21, kbg 64, bkb 38, size 6.0; angle 50), life 70 counting down from the first FLY record, gone on its hit
static void ws_shot_box(World *w, Entity *e, f32 c)
{
    UltArticle *a = ult_art(e);
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = 5.0F + (21.0F - 5.0F) * c, hb->angle = 50, hb->kbg = (f32)(s32)(63.0F + c), hb->bkb = (f32)(s32)(30.0F + 8.0F * c),   // (the lerp of the two ints truncates: 63 and 34 at 43 / 85 of the charge)
     hb->wkb = 0.0F, hb->radius = 1.5F + (6.0F - 1.5F) * c;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->group = 1;
    hb->move = -1;
    hb->instance = 0;
    a->hb_attr[0] = 0x18c8a6895dULL;
}


static void ws_shot_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    a->frame += 1.0F;
    if (a->status == 0 || WS_SHOT_HELD(a)) {
        if (++WS_SHOT_N(a) < 3) return;
        WS_SHOT_HELD(a) = 0;
        f32 c = WS_SHOT_AGE(a) < 0 ? 1.0F : (f32)WS_SHOT_AGE(a) / 85.0F;
        if (c > 1.0F) c = 1.0F;
        const Entity *owner = world_entity(w, e->art.spawner);
        f32 sp = ult_vl(w, owner, "param_sunbullet", "speed_min") + (ult_vl(w, owner, "param_sunbullet", "speed_max") - ult_vl(w, owner, "param_sunbullet", "speed_min")) * c;
        a->speed[0] = (f32)e->posture.facing * sp;
        a->status = 2, a->frame = 0.0F;
        a->motion = 0x57044fcbeULL;
        ws_shot_box(w, e, c);
        return;
    }
    a->life--;
    e->posture.pos.x += a->speed[0];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
    if (a->life <= 0) a->ended = 1;
}

static void ws_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == 3) { a->ended = 1; return; }
    if (a->status == 0 || a->status == 2 || WS_SHOT_HELD(a)) { ws_shot_act(w, e); return; }
    const Entity *own = world_entity(w, e->art.spawner);
    if (own && ult_cext(own)->status == ULT_WIIFIT_SPECIAL_N_SHOOT) {   // the fighter fired while the ball was held: the game's ball stopped drifting and growing a record before this one (the last drift is taken
        // back), and it flies three records after the status began with the charge it had (sp_wiifit_sun_half 401 .. 404; claim ult.wiifit.sun-shot)
        e->posture.pos.x -= (f32)e->posture.facing * 0.0573529F;
        a->frame += 1.0F;
        ws_box(w, e);
        WS_SHOT_HELD(a) = 1, WS_SHOT_N(a) = 1, WS_SHOT_AGE(a) = WS_AGE(a);
        return;
    }
    hitbox_tick_records(&e->hit);
    a->frame += 1.0F;
    WS_AGE(a)++;
    e->posture.pos.x += (f32)e->posture.facing * 0.0573529F;
    ws_box(w, e);
}

// the fighter left the hold (the release: status 485): VANISH for a record, no hitbox
static void ws_vanish(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || !ws_kind(e->art.kind) || world_entity(w, e->art.spawner) != owner) continue;
        UltArticle *a = ult_art(e);
        if (a->status != 1) continue;
        a->status = 3;
        a->motion = 0x6136fa242ULL;
        a->frame = 0.0F;
        hitbox_clear_all(&e->hit);
    }
}
