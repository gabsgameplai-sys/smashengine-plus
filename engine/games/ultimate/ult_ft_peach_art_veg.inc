// ult_ft_peach_art_veg.inc — Peach's / Daisy's Vegetable (ITEM_KIND_PEACHDAIKON 0x79 / DAISYDAIKON 0x99), wave 31a (claims ult.peach.veg-*; sp_peach_veg, sp_peach_veg2). Included by
// ult_ft_peach_art.inc.
//
// ref: lua2cpp_peach SPECIAL_LW init (Peach.special_lw_check_num_of_item) and the item's params (param_peachdaikon): the pull puts an item in the hand at the status's first record (state 2); its face
// is drawn from daikon_N_prob (35 6 5 3 3 4 1 1) and its power is daikon_N_power (5 5 5 5 5 10 16 24). Read off the traces:
//  - thrown (state 5) from (12 forward, 10 up) of the fighter (game_itemlightthrow* THROW_ITEM_OFFSET), the velocity the first record shows; each update after: gravity daikon_gravity_accel (0.085, floor
//    -daikon_gravity_accel_max), the sideways speed 0.0025 toward 0, then the move; its hitbox (a sphere of 2.1, damage = the face's power, angle 30, kbg 45, bkb 25) rides a node 1.0 from its centre that
//    turns 13 (tilt throw) or 16 (smash) degrees a record from straight down;
//  - a hit on a fighter sends it up and back (vx = -daikon_bound_refspeed_throw_mul x vx, vy = daikon_bound_refspeed_throw_add_y + daikon_bound_refspeed_throw_mul x vy) and ends its hitbox;
//  - the floor (a rhombus 2.0 up from its centre): the record that reaches it shows the place snapped, state 65 (the bound) and the old speed; the next update takes vx x 0.2 and vy x -0.55 before the
//    gravity step; the bound ends in state 6 19 records after the contact and the item is gone the record after.
enum { P31_BOUND = 65, P31_BREAK = 6 };
// the item's param group: Daisy's is her own
static const char *p31_vgroup(const World *w, const Entity *e) { return !strcmp(ult_char(w, e)->base.name, "daisy") ? "param_daisydaikon" : "param_peachdaikon"; }
#define P31_FACE(a) ((a)->pkw[4])
#define P31_BOUND_AT(a) ((a)->pkw[5])

static void p31_veg_hand(World *w, Entity *owner, Entity *e)
{
    Vec3 hj = owner->posture.pos;
    (void)ult_joint_world(w, owner, H("havel"), &hj);
    e->posture.pos = e->posture.pos_prev = v3(hj.x, hj.y, 0.0F);
}

static void p31_veg_make(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    // the face: the game's draw over daikon_N_prob
    f32 tot = 0.0F, pr[8];
    char nm[32];
    for (s32 i = 0; i < 8; i++) {
        snprintf(nm, sizeof nm, "daikon_%d_prob", i + 1);
        pr[i] = ult_vl(w, owner, p31_vgroup(w, owner), nm);
        tot += pr[i];
    }
    f32 r = tot * (f32)rng_gameplay(w, entity_index(w, owner), "ult.peach.veg-face", 1000) / 1000.0F;
    s32 face = 0;
    while (face < 7 && r >= pr[face]) r -= pr[face++];
    snprintf(nm, sizeof nm, "daikon_%d_power", face + 1);
    P31_FACE(a) = face + 1;
    a->pkf[0] = ult_vl(w, owner, p31_vgroup(w, owner), nm);
    a->init_life = a->life = 0;
    a->no_stale = 1;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    e->posture.facing = (s8)-owner->posture.facing;   // (the held item shows the other facing)
    p31_veg_hand(w, owner, e);
    set_status(w, e, ULT_WS_BOMB_HOLD);
    UltExt *ox = ult_ext(owner);   // (the item in the hand: ItemModule slot 0)
    ox->held_item = entity_handle(w, e);
    ox->holds_item = 1;
}

static void p31_veg_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (status == ULT_WS_BOMB_THROWN) {
        a->frame = 0.0F;
        hitbox_clear_all(&e->hit);
        hitbox_activate(&e->hit, 0, 0);
        Hitbox *hb = &e->hit.hb[0];
        hb->bone = ULT_BONE_TOP;
        hb->damage = a->pkf[0], hb->angle = 30, hb->kbg = 45.0F, hb->bkb = 25.0F, hb->wkb = 0.0F, hb->radius = 2.1F;
        hb->offset = hb->offset2 = v3(0.0F, -1.0F, 0.0F);
        hb->shape = SM_SHAPE_SPHERE;
        hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;
        hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
        hb->move = -1;
        hb->instance = 0;
        a->hb_attr[0] = 92925133491ULL;
        if (a->pkw[6]) {   // the throw down puts it on the floor at once: the bound begins in this record
            f32 fd = 0.0F;
            if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 2.0F }, &fd) >= 0) {
                e->posture.pos.y = e->posture.pos.y + 2.0F + fd + 0.0102595F + 2.0F;
                hitbox_clear_all(&e->hit);
                set_status(w, e, P31_BOUND);
            }
        }
    } else if (status == P31_BREAK) {
        hitbox_clear_all(&e->hit);
        a->speed[0] = a->speed[1] = 0.0F;
        a->frame = 0.0F;
    } else if (status == P31_BOUND) {
        P31_BOUND_AT(a) = (s32)w->tick;
        a->frame = 0.0F;
    }
}

// the launch (ult_item_throw): item.prc's item_throw_data row of the throw motion (ult_item_throw_data), x scaled by 0.5635 and y by 0.7 of throw_item_speed_mul x
// daikon_throw_speed_mul (Peach 0.963333 x 1.15). Read off the traces: the tilt (1.55216, 0.58950: sp_peach_veg 2.6 at 17 degrees), the forward smash (2.23057, 0.53861:
// 3.64 at 11), the air forward (1.57487, 0.48778: fx sweep peach db_air, 2.6 at 14), the up and down smash throws (3.17948, -3.583: 4.1 and 4.62, sp_peach_veg2) and every
// air throw of pt_peach_item_air_r / _l / air2 (the up ones 3.1 / 4.1 straight up, the down ones 3.3 / 4.62 straight down, the back ones along the turned facing). Before
// (the playtest 2026-12-30 daisy-fox notes 1, 3) the air up, down and back throws fell to the tilt's (1.55, 0.59) and went forward. Claim ult.item.throw-data
void ult_veg_launch(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    const UltMotionDef *md = ult_motion_def(w, owner, ult_cext(owner)->motion);
    u64 k = md ? md->kind : 0;
    f32 lr = (f32)owner->posture.facing;
    f32 tsp = 2.6F, tang = 17.0F, sn, cs;
    (void)ult_item_throw_data(w, owner, &tsp, &tang);
    ult_sincos(tang * (ULT_PI / 180.0F), &sn, &cs);
    const f32 m = ult_fp(w, owner, "throw_item_speed_mul") * ult_vl(w, owner, p31_vgroup(w, owner), "daikon_throw_speed_mul");
    f32 vx = tsp * cs * 0.5635F * m, vy = tsp * sn * 0.7F * m;
    if (sm_absf(vx) < 1.0e-5F) vx = 0.0F;
    // the forward and back smash throws (on the floor and in the air: pt_peach_item_cs 438) hit and spin as the forward smash throw
    bool smash = k == H("item_light_throw_f4") || k == H("item_light_throw_air_f4") || k == H("item_light_throw_b4") || k == H("item_light_throw_air_b4");
    a->pkw[6] = k == H("item_light_throw_lw") || k == H("item_light_throw_lw4");   // (the floor's down throws: from 0.1 over the feet, on the floor in the record of the throw, sp_peach_veg2 1097)
    a->speed[0] = lr * vx;
    a->speed[1] = vy;
    // the thrown item's damage (a fit of the two traced throws; claim ult.peach.veg-damage)
    a->power_mul = smash ? 1.3148576F : 1.6674175F;
    a->pkf[1] = smash ? 16.0F : 13.0F;   // (the node's turn a record: 13 degrees after the tilt and the up throws, 16 after the forward smash throw: sp_peach_veg 659 .. 665)
}

static void p31_veg_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (a->status == ULT_WS_BOMB_HOLD) {
        if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return; }
        p31_veg_hand(w, own, e);
        a->frame += a->rate;
        return;
    }
    a->frame += a->rate;
    if (a->status == P31_BREAK) { remove_weapon(w, e); return; }
    if (a->status == ULT_WS_BOMB_THROWN) {   // the hitbox turns 13 degrees a record
        Hitbox *hb = &e->hit.hb[0];
        if (hb->state != SM_HB_OFF) {
            f32 sn, cs;
            ult_sincos(a->pkf[1] * a->frame * (ULT_PI / 180.0F), &sn, &cs);
            hb->offset = hb->offset2 = v3(0.0F, -cs, -(f32)e->posture.facing * sn);   // (the node's z runs along the way it faces)
        }
    }
}

static void p31_veg_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_BOMB_THROWN && a->status != P31_BOUND) return;
    if (a->status == P31_BOUND && P31_BOUND_AT(a) == (s32)w->tick - 1) {   // the bound's first update: the contact's speed turns
        a->speed[0] *= 0.2F;
        a->speed[1] *= -0.55F;
    }
    a->speed[1] -= ult_vl(w, e, p31_vgroup(w, e), "daikon_gravity_accel");
    f32 lim = ult_vl(w, e, p31_vgroup(w, e), "daikon_gravity_accel_max");
    if (a->speed[1] < -lim) a->speed[1] = -lim;
    if (a->speed[0] > 0.0F) a->speed[0] = a->speed[0] > 0.0025F ? a->speed[0] - 0.0025F : 0.0F;
    else if (a->speed[0] < 0.0F) a->speed[0] = a->speed[0] < -0.0025F ? a->speed[0] + 0.0025F : 0.0F;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void p31_veg_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == P31_BOUND && (s32)w->tick - P31_BOUND_AT(a) >= 19) { set_status(w, e, P31_BREAK); return; }   // (state 6 shows in the record 19 after the contact, the place moved as the bound's)
    if (a->status != ULT_WS_BOMB_THROWN || a->speed[1] >= 0.0F) return;
    f32 fd = 0.0F;
    if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y + 2.0F }, &fd) < 0) return;
    f32 floor_y = e->posture.pos_prev.y + 2.0F + fd + 0.0102595F;   // (the floor's height with the ground margin; the item rests 2.0 over it)
    if (e->posture.pos.y - 2.0F <= floor_y) {
        e->posture.pos.y = floor_y + 2.0F;
        set_status(w, e, P31_BOUND);
    }
}

// a hit on a fighter: up and back, no more hitbox
static void p31_veg_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_BOMB_THROWN) return;
    f32 m = ult_vl(w, e, p31_vgroup(w, e), "daikon_bound_refspeed_throw_mul");
    a->speed[0] = -a->speed[0] * m;
    a->speed[1] = ult_vl(w, e, p31_vgroup(w, e), "daikon_bound_refspeed_throw_add_y") + m * a->speed[1];   // (1.0900 after the first hit, 1.0844 after the second: add_y + mul x the fall speed of the record)
    hitbox_clear_all(&e->hit);
    s32 lag = 0;   // (it stands in the stop with the victim, less one: the bomb's rule)
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
    }
    a->hitlag = lag;
}

// the hit stop of a thrown Vegetable is the formula's on the face's power alone (sp_peach_veg 446: Fox stops 8 for 10.0045, the stop of a 5 x 1.05 hit; the throw multiplier comes after)
f32 ult_veg_stop_damage(const Entity *atk, f32 dealt)
{
    if (atk->kind != SM_KIND_ARTICLE || atk->game != SM_GAME_ULTIMATE || !p31_veg(atk->art.kind) || ult_cart(atk)->power_mul <= 0.0F) return dealt;
    return dealt / ult_cart(atk)->power_mul * 0.94F;   // (a fit: 5 -> 9 frames and 16 -> 15 are both met by 0.92 .. 0.96 of the face's power; claim ult.peach.veg-stop)
}
