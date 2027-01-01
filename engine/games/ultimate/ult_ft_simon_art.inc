// ult_ft_simon_art.inc — research/ultimate/status_interpreter.md section 50c: Simon's and Richter's Holy Water (ITEM_KIND_SIMONHOLYWATER 0x9A,
// ITEM_KIND_RICHTERHOLYWATER 0x9B; article 9 of both fighters). Included by ult_ft_rockman_art.inc after ult_ft_sheik_art.inc; its hooks are the rc_* dispatch lines.
//
// ref: lua2cpp_simon SPECIAL_LW main loop (+0x18ce0): the game script's flag GENERATE_HOLYWATER makes the item with generate_article_have_item(HOLYWATER, slot 1) and
// the flag SHOOT_HOLYWATER throws it with Item.throw(throw_angle_ground / _air, throw_speed, 1, slot, 1, 1) (param_special_lw -16 / -48 degrees at 2.5). The item is native code
// (lua2cpp_item holds only its status registrations); its game script is compiled Lua in the item's own animcmd file (item/simonholywater/script/animcmd/body/game.lc, read
// off the archive at run time, not committed): game_Throw is one sphere (size 1.6, damage 2, angle 60, kbg 100, fkb 44 set-weight, hitlag 1, sdi 0), game_Born the fire
// (damage 1.4 each: a capsule of 6 (angle 130, fkb 30, rehit 3) for 3 frames, a sphere of 10 (angle 366, fkb 30, rehit 3) from frame 3, a capsule of 7 (angle 93, kbg 20, bkb 10, sdi
// 1.3, rehit 8) and a sphere of 8 (angle 80, kbg 33, bkb 10) from frame 5). Read off sp_simon_water / _art / _air and the Richter runs (claims ult.simon.holywater-*):
//  - HAVED (2): rides the haver joint; THROWN (5): a straight flight at (x 0.6561, y 0.81) of the script's speed (no gravity), turning 28 degrees a tick about the node;
//    a hit on a fighter hops it (x speed x hit_speed_x_mul, y hit_hop_speed_y, then hit_hop_after_fall_accel a tick down to hit_hop_after_speed_y_max) and turns it 36 a tick;
//    the floor under it (the item's shape ~2.3 over the line) lights BURN (65): a pillar of fire for fire_pillar_life_frame records, its node scaled 1 -> fire_pillar_scale_min,
//    sinking after the floor; END (6) is one record, the item is gone after.
//  - the hitboxes sit on the item's "top" node: a fixed offset (-0.84, -0.56) of the item's place (turned with the item in flight, scaled by the pillar's scale in the fire).

enum { HW_HAVED = 2, HW_THROWN = 5, HW_END = 6, HW_BURN = 65 };
#define HW_ROT(a) ((a)->pkf[0])      // degrees the item has turned (counter-clockwise for a left-facing throw)
#define HW_SPIN(a) ((a)->pkf[1])     // degrees a tick
#define HW_VY(a) ((a)->pkf[2])       // the pillar's sink speed (a falling pillar)
#define HW_HP(a) ((a)->pkf[3])       // hit points (param hp, hit_dec_hp a hit)
#define HW_HOP(a) ((a)->pkw[0])      // THROWN: a fighter was hit (the hop gravity runs)
#define HW_AGE(a) ((a)->pkw[1])      // BURN: records since the landing
#define HW_AIR(a) ((a)->pkw[2])      // BURN: the record is not on the floor (it moves down next)
#define HW_LIFE(a) ((a)->pkw[3])     // THROWN: records since the throw

static bool hw_kind(s32 kind) { return kind == ULT_WK_SIMON_HOLYWATER || kind == ULT_WK_RICHTER_HOLYWATER; }
bool ult_article_lr_hbpos(const Entity *art) { return (hw_kind(art->art.kind) && ult_cart(art)->status == HW_BURN) || (art->art.kind == ULT_WK_MURABITO_TREE && ult_cart(art)->status == ULT_WS_TREE_FALLEN) || (art->art.kind == ULT_WK_PIKMIN && ult_cart(art)->status == ULT_PK_ATTACK_AIR) || (art->art.kind == ULT_WK_DUCKHUNT_CAN && ult_cart(art)->status == ULT_WS_DH_EXPLODE) || art->art.kind == ULT_WK_GAMEWATCH_BREATH || (art->art.kind == ULT_WK_BRAVE_TORNADO && ult_cart(art)->status != 0); }   // (the breath and the bigger tornadoes: ATTACK_LR_CHECK_POS)   // (the can's burst, ult.w54b.can-explode; and the falling tree: away from its place, sp_murabito_chopfox 660)
static bool hw_released(const Entity *x) { return hw_kind(x->art.kind) && ult_cart(x)->status != HW_HAVED; }   // (a thrown item has left the ArticleModule: the special's end removes the one still in the hand)

// the node the hitboxes sit on, in the item's frame (claim ult.simon.holywater-node: |t0| 1.0096 at the angle the flight turns about, every sample of the trace to 1e-3)
#define HW_NODE_X 0.8411F
#define HW_NODE_Y 0.5605F
#define HW_FIRE_Y_MUL 1.962F   // the pillar's floor line: floor + 1.962 x scale + 0.017 (claim ult.simon.holywater-sink)

// the held place in the haver joint's frame (claim ult.simon.holywater-hand)
static const f32 kHwHand[3] = { 0.0F, 0.0F, 0.0F };

static bool hw_hand(World *w, Entity *owner, Vec3 *out)
{
    Mat43 m[SM_MAX_BONES];
    u32 n = ult_pose_world(w, owner, m);
    s16 b = ult_bone_find(ult_char(w, owner), H("haver"));
    if (b < 0 || (u32)b >= n) return false;
    *out = mat43_apply(&m[b], v3(kHwHand[0], kHwHand[1], kHwHand[2]));
    return true;
}

#define HW_ATTR_NORMAL 92925133491ULL
#define HW_ATTR_FIRE 84803683138ULL     // collision_attr_fire (Simon's); Richter's fire is its own attribute
#define HW_ATTR_FIRE_RICHTER 82430076406ULL
static u64 hw_fire_attr(const Entity *e) { return e->art.kind == ULT_WK_RICHTER_HOLYWATER ? HW_ATTR_FIRE_RICHTER : HW_ATTR_FIRE; }

static void hw_box(Entity *e, u32 slot, f32 radius, f32 damage, s32 angle, f32 kbg, f32 bkb, f32 wkb, f32 hitlag, f32 sdi, u8 rehit, u64 attr, bool capsule, Vec3 off, Vec3 off2)
{
    UltArticle *a = ult_art(e);
    bool fire = attr != HW_ATTR_NORMAL;
    hitbox_activate(&e->hit, slot, 0);
    Hitbox *hb = &e->hit.hb[slot];
    hb->bone = ULT_BONE_TOP;
    hb->damage = damage, hb->angle = angle, hb->kbg = kbg, hb->bkb = bkb, hb->wkb = wkb, hb->radius = radius;
    hb->offset = off, hb->offset2 = off2;
    hb->shape = capsule ? SM_SHAPE_CAPSULE : SM_SHAPE_SPHERE;
    hb->hitlag_mul = hitlag, hb->sdi_mul = sdi;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR | (fire && angle >= 130 ? ULT_HBF_LR_POS : 0u);   // (the fire's first two boxes (angles 130, 366) are ATTACK_LR_CHECK_POS, the last two LR_CHECK_F)
    hb->rehit = rehit;
    hb->move = -1;
    hb->instance = 0;
    hb->state = SM_HB_NEW;   // (a box written over another starts its sweep at its own place: the record's pos_prev is its pos)
    // the boxes' sound (ATTACK arguments 34 / 35 of the item's game.lc, tools/ult/ultlc.py): the throw's COLLISION_SOUND_ATTR_KICK, the fire's _FIRE, all
    // ATTACK_SOUND_LEVEL_S (the game's log: se_common_kick_hit_s, then se_common_fire_s per fire hit, sp_simon_water 412 ..; PB-E3-SI)
    hb->sound = fire ? 8u : 2u;
    a->hb_attr[slot] = attr;
}

static void hw_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    // the record of the generate shows the item 11.387 behind and 8.682 over the fighter, z 0 (sp_simon_water 374: the haver joint is read from the pose before the swing); the next records ride the joint
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x - lr * 11.387F, owner->posture.pos.y + 8.682F, 0.0F);
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    a->born = w->tick;
    e->posture.facing = -owner->posture.facing;   // (the held item shows the other facing)
    e->situation = SM_AIR;
    a->visible = 1;
    a->power_mul = 1.0F;
    HW_HP(a) = ult_vl(w, e, "param_holywater", "hp");
    set_status(w, e, HW_HAVED);
}

static void hw_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    a->frame = 0.0F;
    a->rate = 1.0F;
    hitbox_clear_all(&e->hit);
    if (status == HW_HAVED) {
        a->motion = 0x66c767e32ULL;
    } else if (status == HW_THROWN) {
        a->motion = 0x54f934137ULL;
        // game_Throw: one sphere on the node (claim ult.simon.holywater-box)
        hw_box(e, 0, 1.6F, 2.0F, 60, 100.0F, 0.0F, 44.0F, 1.0F, 0.0F, 0, HW_ATTR_NORMAL, false, v3(0, 0, 0), v3(0, 0, 0));
        e->hit.hb[0].flags |= ULT_HBF_SET_WEIGHT;   // (ATTACK's set_weight: the weight-100 knockback with fkb 44)
        a->no_stale = 1;
        HW_ROT(a) = 0.0F;
        HW_HOP(a) = 0;
        HW_LIFE(a) = 0;
    } else if (status == HW_BURN) {
        a->motion = 0x444e33ba2ULL;
        a->visible = 0;
        a->speed[0] = a->speed[1] = 0.0F;
        a->power_mul = 1.0F;
        a->no_stale = 1;
        HW_AGE(a) = 0;
        HW_AIR(a) = 1;
        HW_VY(a) = 0.0F;
        HW_ROT(a) = 0.0F;
        e->situation = SM_AIR;
        // game_Born frame 0: a capsule of 6 along the node's z (it lies across the floor), rehit 3
        hw_box(e, 0, 6.0F, 1.4F, 130, 100.0F, 0.0F, 30.0F, 1.0F, 1.0F, 3, hw_fire_attr(e), true, v3(0, 3.5F, -5.0F), v3(0, 3.5F, 5.0F));
    } else if (status == HW_END) {
        a->motion = 0x4404584aaULL;
        a->visible = 0;
        e->situation = SM_AIR;   // (the last record reads the pillar off the floor)
    }
}

// the pillar's node scale at a record: 1 -> fire_pillar_scale_min over fire_pillar_life_frame ((age + 1) / life of the way)
static f32 hw_fire_scale(World *w, Entity *e, s32 age)
{
    f32 mn = ult_vl(w, e, "param_holywater", "fire_pillar_scale_min"), life = ult_vl(w, e, "param_holywater", "fire_pillar_life_frame");
    f32 t = life > 0.0F ? (f32)(age + 1) / life : 1.0F;
    return 1.0F + (mn - 1.0F) * t;
}

static void hw_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == HW_HAVED) {
        a->frame += a->rate;
        Entity *own = world_entity(w, e->art.spawner);
        Vec3 p;
        if (own && hw_hand(w, own, &p)) e->posture.pos = p;
        return;
    }
    if (a->status == HW_THROWN) {
        a->frame += a->rate;
        HW_LIFE(a)++;
        if (HW_HOP(a)) {   // after a hit: the fall (hit_hop_after_fall_accel a tick down to hit_hop_after_speed_y_max)
            a->speed[1] -= ult_vl(w, e, "param_holywater", "hit_hop_after_fall_accel");
            f32 mx = ult_vl(w, e, "param_holywater", "hit_hop_after_speed_y_max");
            if (a->speed[1] < -mx) a->speed[1] = -mx;
        }
        return;
    }
    if (a->status == HW_BURN) {
        a->frame += a->rate;
        HW_AGE(a)++;
        s32 age = HW_AGE(a);
        // game_Born: the boxes change at the frames 3 and 5
        if (age == 3) hw_box(e, 0, 10.0F, 1.4F, 366, 100.0F, 0.0F, 30.0F, 1.0F, 1.0F, 3, hw_fire_attr(e), false, v3(0, 7.0F, 0), v3(0, 0, 0));
        if (age == 5) {
            hw_box(e, 0, 7.0F, 1.4F, 93, 20.0F, 10.0F, 0.0F, 1.0F, 1.3F, 8, hw_fire_attr(e), true, v3(0, 9.0F, 0), v3(0, 14.0F, 0));
            hw_box(e, 1, 8.0F, 1.4F, 80, 33.0F, 10.0F, 0.0F, 1.0F, 1.3F, 8, hw_fire_attr(e), false, v3(0, 5.0F, 0), v3(0, 0, 0));
        }
        hitbox_tick_records(&e->hit);   // (ATTACK's rehit rate)
        if (age >= (s32)ult_vl(w, e, "param_holywater", "fire_pillar_life_frame")) set_status(w, e, HW_END);
        return;
    }
    // END: one record, then gone
    if (a->status == HW_END) {
        if (a->status_frame >= 1) { remove_weapon(w, e); return; }
        a->frame += a->rate;
    }
}

static void hw_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == HW_HAVED) return;
    if (a->status == HW_THROWN) {
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        if (HW_HOP(a)) {   // the hit's spin wears off 0.02 a tick (35.98, 35.96, ... after the 36 of the hit)
            f32 dec = HW_SPIN(a) > 0.0F ? 0.02F : -0.02F;
            HW_SPIN(a) -= dec;
        }
        HW_ROT(a) += HW_SPIN(a);
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        f32 fd = 0.0F;
        // the floor: the item's shape sits ~2.3 over the line (bracketed (2.033, 2.591) by four landings); the life's end breaks it where it is
        if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0 && e->posture.pos.y <= e->posture.pos_prev.y + fd + 0.0102595F + 2.3F) set_status(w, e, HW_BURN);
        else if (HW_LIFE(a) >= (s32)ult_vl(w, e, "param_holywater", "life_frame")) set_status(w, e, HW_BURN);
        return;
    }
    // BURN / END: the pillar sinks after the floor line, which falls as the scale shrinks (claim ult.simon.holywater-sink)
    f32 vy = HW_VY(a);
    e->posture.pos.y += vy;
    e->kin.ch[KIN_SELF] = v3(0.0F, vy, 0.0F);
    if (a->status != HW_BURN) return;
    f32 fd = 0.0F;
    bool air = true;
    if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y - vy }, &fd) >= 0) {
        f32 floor_y = e->posture.pos.y - vy + fd + 0.0102595F;
        air = e->posture.pos.y >= floor_y + HW_FIRE_Y_MUL * hw_fire_scale(w, e, HW_AGE(a) + 1) + 0.017F;
    }
    HW_AIR(a) = air;
    e->situation = air ? SM_AIR : SM_GROUND;
    a->speed[1] = air ? vy : 0.0F;   // (the record shows the speed the step used, none once the step ended on the line)
    f32 acc = ult_vl(w, e, "param_holywater", "fire_pillar_gravity_accel"), mx = ult_vl(w, e, "param_holywater", "fire_pillar_gravity_accel_max");
    if (air && HW_AGE(a) >= 1) {
        HW_VY(a) -= acc;
        if (HW_VY(a) < -mx) HW_VY(a) = -mx;
    } else {
        HW_VY(a) = 0.0F;
    }
}

// a hit on a fighter: the hop
static void hw_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.outcome & SM_AOUT_SHIELD) return;
    if (a->status != HW_THROWN) return;
    bool dmg = false;
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if ((a->rec_new[i] != 0) && e->hit.hb[i].damage > 0.0F) dmg = true;
    if (!dmg) return;
    a->speed[0] *= ult_vl(w, e, "param_holywater", "hit_speed_x_mul");
    a->speed[1] = ult_vl(w, e, "param_holywater", "hit_hop_speed_y");
    HW_HOP(a) = 1;
    HW_SPIN(a) = ult_vl(w, e, "param_holywater", "reflect_shield_rot_speed") * (f32)e->posture.facing;   // (36 a tick, the item's spin sign)
    HW_HP(a) -= ult_vl(w, e, "param_holywater", "hit_dec_hp");
}

// the hitboxes on the node: in flight the offset (-0.84, -0.56) turns with the item; in the fire the script's offsets are scaled by the pillar's scale (z of the script runs along the world's x)
static void hw_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->ended || a->pending) return;
    f32 f = (f32)e->posture.facing;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        Vec3 p, p2;
        if (a->status == HW_BURN) {
            f32 s = hw_fire_scale(w, e, HW_AGE(a));
            p = v3(e->posture.pos.x + f * s * (hb->offset.z + HW_NODE_X), e->posture.pos.y + s * (hb->offset.y - HW_NODE_Y), e->posture.pos.z);
            p2 = v3(e->posture.pos.x + f * s * (hb->offset2.z + HW_NODE_X), e->posture.pos.y + s * (hb->offset2.y - HW_NODE_Y), e->posture.pos.z);
        } else {
            f32 th = HW_ROT(a) * (ULT_PI / 180.0F), sn, cs;
            ult_sincos(th, &sn, &cs);
            f32 tx = f * HW_NODE_X, ty = -HW_NODE_Y;
            p = v3(e->posture.pos.x + tx * cs - ty * sn, e->posture.pos.y + tx * sn + ty * cs, e->posture.pos.z);
            p2 = p;
        }
        if (hb->shape == SM_SHAPE_CAPSULE) {
            hb->pos = p;
            hb->pos_prev = p2;
            hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
        } else if (hb->state == SM_HB_NEW) {
            hb->pos = hb->pos_prev = p;
            hb->state = SM_HB_FIRST;
        } else {
            hb->pos_prev = hb->pos;
            hb->pos = p;
            hb->state = SM_HB_SWEPT;
        }
    }
}

// ref: ItemModule::throw_item(boma, angle, speed, power, slot, ...): the held Holy Water is let go (the status code's Item.throw)
void ult_item_throw_lua(World *w, Entity *owner, f32 angle, f32 speed)
{
    Entity *e = ult_item_held(w, owner);
    if (!e || !hw_kind(e->art.kind)) return;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing, sn, cs;
    ult_sincos(angle * (ULT_PI / 180.0F), &sn, &cs);
    Vec3 p;
    if (hw_hand(w, owner, &p)) {
        e->posture.pos_prev = e->posture.pos;
        e->posture.pos = v3(p.x, p.y, 0.0F);
    }
    e->posture.facing = owner->posture.facing;
    set_status(w, e, HW_THROWN);
    a->speed[0] = lr * speed * cs * 0.6561F;
    a->speed[1] = speed * sn * 0.81F;
    HW_SPIN(a) = ult_vl(w, e, "param_holywater", "rot_speed") * lr;   // (-28 x -1: counter-clockwise for a left-facing throw)
    a->power_mul = 1.0F + sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]) / 4.0F;   // (claim ult.simon.holywater-power: 3.4036 = 2 x 1.2 x 1.4182; the knockback does not take it)
    a->pm_status = 1;
    a->fresh = 1;
    a->notest = 1;
    a->born = w->tick;
    ult_ext(owner)->holds_item = 0;
}

// FIGHTER_SIMON_INSTANCE_WORK_ID_FLAG_CROSS (0x200000E1): on while one of his crosses is out, flying or coming back. The side special's main reads it as the status starts and plays
// special_s1_blank / special_air_s1_blank (0x10ce850531 / 0x144f308a71) instead of the throw: the move again, no second cross (sp_simon_pt1231_cross 401, 461, 581: the blank motion
// with a cross out; 521 the throw once it was caught at 488). The game sets it outside the lua (not found); here it follows the cross each frame. Claim ult.simon.article-caps
void ult_simon_cross_flag(World *w, Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    if (strcmp(n, "simon") && strcmp(n, "richter")) return;
    (void)ult_wk_set_flag(ult_ext(e), 0x200000E1u, ult_article_exists(w, e, ULT_SX_ARTICLE_CROSS));
}

#include "ult_ft_simon_art_whip.inc"   // (the held jab's whip, wh_*)
