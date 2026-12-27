// ult_ft_duckhunt_art.inc — Duck Hunt's can and clay pigeon (included by ult_article_tier4.inc).
// ref: lua2cpp_duckhunt duckhunt_can (READY: held, the ready motion; FLY: pre AIR / WEAPON_KT_RESET, init speed (initial_speed_x x lr, initial_speed_y), accel fall_accel_y to fall_max_speed_y, life
// param_can life; the loop rests it on the stage and hops it when something hits it) and duckhunt_clay (READY held; FLY init: speed (initial_smash_speed_x x lr, initial_smash_speed_y) when thrown by
// a smash input, else the initial_speed_*; accel -fall_accel_y, brake dec_speed_x; its game script turns FLAG_IS_ADD_ACCEL_Y on at frame 10, from when fn_215e0 lowers the accel by fall_add_accel_y each
// update; Attack.sleep while its speed is under attack_invalid_speed; a hit on a fighter: the speed x hit_speed_mul, y hit_speed_y). The fighter's SPECIAL_N / SPECIAL_S set the owner's flags
// RELEASE_CAN / RELEASE_CLAY (iflag 0xE2 / 0xE3) at the release frame; the article leaves its READY on them. Places read off sp_duckhunt_art: the can leaves 8.5 forward and 3.4997 up of the
// fighter, the clay 13.0 forward and 7.0 up; held (READY) they ride the hand (the model's animation, not compared). The can lands 3.5 over the floor and stays (v 0, a sphere of 1 with no damage); in
// flight its hitbox (2.8 wide, angle 80, kbg 40, bkb 50) has the damage 1 + its speed. Claims ult.duckhunt.can-*, ult.duckhunt.clay-*.
#define DH_AGE(a) ((a)->pkw[1])      // updates since FLY began
#define DH_SMASH(a) ((a)->pkw[2])    // the clay is thrown by a smash input
#define DH_ACC(a) ((a)->pkf[0])      // the clay's accel y
#define DH_RADIUS 3.5F               // the can's floor contact
#define DH_SHOT(a) ((a)->pkw[4])     // the can: the tick of the owner's second Trick Shot press (the shot hits the can in that tick's hit phase), 0 = none
#define DH_HOPS(a) ((a)->pkw[5])     // the can: the hops so far
#define DH_CANACC(a) ((a)->pkf[1])   // the can's fall accel once it has hopped (0 = the param's)
#define DH_EXPL(a) ((a)->pkw[0])     // the can: it met a shield (it explodes after this tick's move; claim ult.w54b.can-explode)

static bool dhc_kind(s32 kind) { return kind == ULT_WK_DUCKHUNT_CLAY; }
static bool dhn_kind(s32 kind) { return kind == ULT_WK_DUCKHUNT_CAN; }
static bool dh_kind(s32 kind) { return dhc_kind(kind) || dhn_kind(kind); }

static void dh_box(Entity *e, f32 size, f32 damage, s32 angle, f32 kbg, f32 bkb, f32 hitlag_mul, f32 sdi_mul)
{
    UltArticle *a = ult_art(e);
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = damage, hb->angle = angle, hb->kbg = kbg, hb->bkb = bkb, hb->wkb = 0.0F, hb->radius = size;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = hitlag_mul, hb->sdi_mul = sdi_mul;
    hb->shield_damage = -1.0F;   // (the ATTACKs' shield damage argument of the can's and the clay's boxes, the burst's is -5: lifted game scripts of the two weapons)
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->move = -1;
    hb->instance = 0;
    a->hb_attr[0] = H("collision_attr_normal");
}

// The shot clay's boxes (lua2cpp_duckhunt duckhunt_clay's game script of the hit motion, the first of its three: frame 0 a sphere of 6, frame 6 one of 10 at 100 degrees, frame 12 three
// capsules of 3 across the shards; the other two scripts differ in the frame 6 angle, 60, and are not seen): ATTACK's damage, angle, kbg, the set knockback, bkb, hitlag and SDI
// multipliers, the shield damage and the rehit rate (7 on the first two). claim ult.duckhunt.clay-shot
static void dh_clay_shot_boxes(Entity *e, s32 frame)
{
    UltArticle *a = ult_art(e);
    static const struct { f32 y, z, y2, z2; } kCaps[3] = { { 9.0F, 6.0F, -9.0F, -6.0F }, { 0.5F, 11.0F, -1.1F, -11.0F }, { -8.0F, 8.0F, 8.0F, -8.0F } };   // (z turned: the shot clay's top faces back, (0, 9, -6) is 6 behind it; the game's are also turned about 2 degrees about z, not modelled)
    hitbox_clear_all(&e->hit);
    s32 n = frame >= 12 ? 3 : 1;
    for (s32 i = 0; i < n; i++) {
        hitbox_activate(&e->hit, (u32)i, 0);
        Hitbox *hb = &e->hit.hb[i];
        hb->bone = ULT_BONE_TOP;
        hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
        hb->move = -1;
        hb->instance = 0;
        hb->sdi_mul = 0.5F;
        a->hb_attr[i] = H("collision_attr_normal");
        if (frame < 12) {
            hb->shape = SM_SHAPE_SPHERE;
            hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
            hb->damage = 2.5F, hb->angle = frame < 6 ? 60 : 100, hb->kbg = 100.0F, hb->wkb = 20.0F, hb->bkb = 0.0F, hb->radius = frame < 6 ? 6.0F : 10.0F;
            hb->hitlag_mul = 0.5F, hb->shield_damage = -1.3F, hb->rehit = 7;
        } else {
            hb->shape = SM_SHAPE_CAPSULE;
            hb->offset = v3(0.0F, kCaps[i].y, kCaps[i].z), hb->offset2 = v3(0.0F, kCaps[i].y2, kCaps[i].z2);
            hb->damage = 3.0F, hb->angle = 60, hb->kbg = 100.0F, hb->wkb = 0.0F, hb->bkb = 30.0F, hb->radius = 3.0F;
            hb->hitlag_mul = 0.2F, hb->shield_damage = -1.5F, hb->rehit = 0;
        }
    }
}

static void dh_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    // held in the hand (the model's animation: not compared); listed from the record of the generate
    if (dhc_kind(d->kind)) e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 7.56F, owner->posture.pos.y + 9.4067405F, 0.0F);
    else e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 5.0F, owner->posture.pos.y + 2.5F, 0.0F);
    e->posture.facing = owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    DH_SMASH(a) = dhc_kind(d->kind) && (ult_cext(owner)->pad.stick[0] > 0.5F || ult_cext(owner)->pad.stick[0] < -0.5F);   // (a guess: the smash version is the stick held to a side; untraced otherwise)
    e->situation = SM_AIR;
    set_status(w, e, 0);
}

static void dh_status(World *w, Entity *e, s32 status)
{
    (void)w;
    UltArticle *a = ult_art(e);
    a->frame = 0.0F;
    if (status == 0) { hitbox_clear_all(&e->hit); return; }   // READY
}

// READY ends with the owner's release flag: the article is told FLAG_FLY by the fighter's native code (the link to the hand is dropped); it flies from that record
static void dh_release(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return; }
    f32 lr = (f32)own->posture.facing;
    const char *pm = dhc_kind(e->art.kind) ? "param_clay" : "param_can";
    a->fresh = 1;   // (this record shows the new status's first frame: the weapon's own update of the tick is over)
    DH_AGE(a) = 0;
    a->pkf[5] = (f32)w->tick;   // (the tick of the release: dh_late_thrown re-places the item in it)
    a->init_life = a->life = (s32)ult_vl(w, e, pm, "life");
    e->art.life = (f32)a->life;
    set_status(w, e, ULT_WS_DH_FLY);
    if (dhc_kind(e->art.kind)) {
        f32 ov[2] = { 0.0F, 0.0F };
        if (own->situation != SM_GROUND) ult_sum_speed(own, ov), ov[1] -= ult_fp(w, own, "air_accel_y");   // (an airborne owner: the weapon is placed from the owner's place of this record, a step on from the one the article sees; claim ult.duckhunt.air-release)
        e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + ov[0] + lr * 13.0F, own->posture.pos.y + ov[1] + 7.0F, 0.0F);
        f32 sx = DH_SMASH(a) ? ult_vl(w, e, pm, "initial_smash_speed_x") : ult_vl(w, e, pm, "initial_speed_x");
        f32 sy = DH_SMASH(a) ? ult_vl(w, e, pm, "initial_smash_speed_y") : ult_vl(w, e, pm, "initial_speed_y");
        a->speed[0] = lr * sx;
        a->speed[1] = sy;
        DH_ACC(a) = -ult_vl(w, e, pm, "fall_accel_y");
        dh_box(e, 1.0F, 2.0F, 75, 50.0F, 20.0F, 2.0F, 0.0F);
        a->no_stale = 1;
        a->power_mul = 1.05F;
    } else {
        f32 ov[2] = { 0.0F, 0.0F };
        if (own->situation != SM_GROUND) ult_sum_speed(own, ov), ov[1] -= ult_fp(w, own, "air_accel_y");
        e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + ov[0] + lr * 8.5F, own->posture.pos.y + ov[1] + (own->situation != SM_GROUND ? 2.5F : 3.4997F), 0.0F);
        a->speed[0] = lr * ult_vl(w, e, pm, "initial_speed_x");
        a->speed[1] = ult_vl(w, e, pm, "initial_speed_y");
        dh_box(e, 2.8F, 1.0F + sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]), 80, 40.0F, 50.0F, 1.0F, 0.5F);
        a->no_stale = 1;
        a->power_mul = 1.05F;
    }
    e->situation = SM_AIR;
}

// ref: claim ult.w54b.duckhunt-held: held (READY) the clay stands on the owner's `throw` joint as the owner's pose of the tick stands, the can 1.8821 in front of the owner and 2.5 up whatever the
// motion does (sp_duckhunt_w51e_canshield 339 .. 352, sp_duckhunt_art 341 .. 354; _clayshield 339 .. 354, _clayhit 323 .. 338; the y of the clay equals the joint's to 1e-4, its x the joint's plus the
// owner's step of the tick); the release (dh_release) places the thrown one from the owner as before
static void dh_late_thrown(World *w, Entity *e);
static void dh_late(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != 0 || a->pending) { dh_late_thrown(w, e); return; }
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    Vec3 j;
    if (dhc_kind(e->art.kind)) {
        if (!ult_joint_world(w, own, H("throw"), &j)) return;
        e->posture.pos = e->posture.pos_prev = v3(j.x, j.y, 0.2F);   // (the held ones stand 0.2 in z)
    } else {
        // (the last held record, motion frame 14, shows the can at the throw point 7.1 in front: sp_duckhunt_w51e_canshield 353, sp_duckhunt_art 355)
        const f32 fwd = a->frame >= 14.0F ? 7.1F : 1.8821F;
        e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + (f32)own->posture.facing * fwd, own->posture.pos.y + 2.5F, 0.2F);
    }
}

// a thrown one's first record: from a grounded owner the place is taken from the owner's place of the same record (the owner's step of the tick comes from its motion: a dash into the throw,
// sp_duckhunt_w51e_canshield 354: -40.197 = -31.697 - 8.5)
static void dh_late_thrown(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_DH_FLY || (s32)a->pkf[5] != (s32)w->tick) return;
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || own->situation != SM_GROUND) return;
    const f32 lr = (f32)own->posture.facing;
    if (dhc_kind(e->art.kind)) e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + lr * 13.0F, own->posture.pos.y + 7.0F, e->posture.pos.z);
    else e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + lr * 8.5F, own->posture.pos.y + 3.4997F, e->posture.pos.z);
}

static void dh_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == 0) {   // READY: the hand's motion plays; the owner's flag lets it go
        a->frame += 1.0F;
        const Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return; }
        if (ult_iflag(ult_cext(own), dhc_kind(e->art.kind) ? 0xE3 : 0xE2)) dh_release(w, e);
        return;
    }
    if (a->status == ULT_WS_DH_EXPLODE && dhc_kind(e->art.kind)) {   // the shot clay: hidden where it was hit, its script's boxes, gone after shoot_interval_frames
        a->frame += 1.0F;
        a->life--;
        e->art.life = (f32)a->life;
        if (a->frame == 6.0F || a->frame == 12.0F) dh_clay_shot_boxes(e, (s32)a->frame);
        hitbox_tick_records(&e->hit);   // (the rehit rate 7 of the first two boxes)
        if (a->life <= 0) a->ended = 1;
        return;
    }
    if (a->status == ULT_WS_DH_EXPLODE) {   // the explosion: the box of the first two records, the item stays where it burst for 35 records
        a->frame += 1.0F;
        a->life--;
        e->art.life = (f32)a->life;
        if (a->frame >= 2.0F) hitbox_clear_all(&e->hit);
        if (a->life <= 0) a->ended = 1;
        return;
    }
    a->frame += 1.0F;
    a->life--;
    e->art.life = (f32)a->life;
    DH_AGE(a)++;
    if (dhc_kind(e->art.kind)) {
        const char *pm = "param_clay";
        if (DH_AGE(a) > 10) DH_ACC(a) -= ult_vl(w, e, pm, "fall_add_accel_y");   // (FLAG_IS_ADD_ACCEL_Y from the script's frame 10)
        a->speed[1] += DH_ACC(a);
        a->speed[0] = t3_brake(a->speed[0], ult_vl(w, e, pm, "dec_speed_x"));
        // Attack.sleep: the hitbox is off while the clay is slower than attack_invalid_speed
        f32 sp = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]);
        if (sp >= ult_vl(w, e, pm, "attack_invalid_speed")) {
            if (e->hit.hb[0].state == SM_HB_OFF && !a->pkw[3]) dh_box(e, 1.0F, 2.0F, 75, 50.0F, 20.0F, 2.0F, 0.0F);
        } else {
            hitbox_clear_all(&e->hit);
            a->pkw[3] = 1;   // (asleep for good: a slow clay does not speed up again)
        }
        // Clay Shooting's second press: a neutral or side special press of the owner (in any free status: he stays in his WAIT or WALK; a down special press shoots nothing) once the clay has flown param_special_s
        // input_invalid_frames shoots it where it is in the record shoot_before_frames - 1 after the press (the press at 420, the shot at 425 of sp_duckhunt_clay_shoot / _n;
        // the article sees the press in its update of the tick after; one at the flight's 9th frame does nothing, sp_duckhunt_clay_shoot of the first take). claim ult.duckhunt.clay-shot
        const Entity *own = world_entity(w, e->art.spawner);
        if (!DH_SHOT(a) && own && own->kind == SM_KIND_FIGHTER && (ult_cext(own)->pad.trigger & 0x2u) && sm_absf(ult_cext(own)->pad.stick[1]) < ult_cp(w, own, "special_stick_y") && (f32)DH_AGE(a) > ult_vl(w, own, "param_special_s", "input_invalid_frames")) DH_SHOT(a) = (s32)w->tick;
        if (DH_SHOT(a) && (s32)w->tick - DH_SHOT(a) >= (s32)ult_vl(w, own ? own : e, "param_special_s", "shoot_before_frames") - 2) {
            set_status(w, e, ULT_WS_DH_EXPLODE);
            a->speed[0] = a->speed[1] = 0.0F;
            a->life = a->init_life = (s32)ult_vl(w, own ? own : e, "param_special_s", "shoot_interval_frames");
            e->art.life = (f32)a->life;
            a->frame = 0.0F;
            a->visible = 0;
            e->situation = SM_AIR;
            dh_clay_shot_boxes(e, 0);
            return;
        }
        if (a->life <= 0) a->ended = 1;
    } else {
        const char *pm = "param_can";
        const Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER && (ult_cext(own)->pad.trigger & 0x2u) && (ult_cext(own)->status == UST_SPECIAL_N || ult_cext(own)->status == UST_WAIT) && sm_absf(ult_cext(own)->pad.stick[0]) < ult_cp(w, own, "special_stick_x") && sm_absf(ult_cext(own)->pad.stick[1]) < ult_cp(w, own, "special_stick_y")) DH_SHOT(a) = (s32)w->tick;   // (the second press: the reticle's shot hits the can in this tick's hit phase; claim ult.duckhunt.can-shot)
        if (e->situation != SM_GROUND || a->pkw[7] == 2) {   // (pkw[7] 2: the Gunman's hop flies one record before its floor flag goes)
            a->speed[1] -= DH_CANACC(a) > 0.0F ? DH_CANACC(a) : ult_vl(w, e, pm, "fall_accel_y");
            e->hit.hb[0].damage = 1.0F + sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]);   // (the power of its hit: FLOAT_GIVEN_ATTACK_POWER = 1 + its speed)
        }
    }
}

static void dh_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == 0 || a->status == ULT_WS_DH_EXPLODE) return;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    if (dhc_kind(e->art.kind)) e->situation = SM_AIR;   // (a clay is on the floor in the record of its touch only; the can stays where it lands)
    // the fall speed is capped after the step that reached it: the record shows the cap, the step was the whole speed (sp_duckhunt_art 409: -1.25 moved, -1.2 shown)
    f32 mx = ult_vl(w, e, dhc_kind(e->art.kind) ? "param_clay" : "param_can", "fall_max_speed_y");
    if (dhn_kind(e->art.kind)) mx += (ult_vl(w, e, "param_can", "hop_add_max_fall_speed") + 0.027F) * (f32)DH_HOPS(a);
    if (dhn_kind(e->art.kind) && a->pkf[4] != 0.0F) mx = 1.8575F;   // (the Gunman's hop falls to 1.8575, not the 1.727 of the owner's: Tier 4, sp_duckhunt_gunkick 730; claim ult.duckhunt.gunman-can)   // (1.727 after the first hop in sp_duckhunt_shoot 396 where the params add 0.5: the 0.027 more is fitted)
    if (a->speed[1] < -mx) a->speed[1] = -mx;
}

static void dh_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == 0 || a->status == ULT_WS_DH_EXPLODE) return;
    f32 y = 0.0F;
    if (dhn_kind(e->art.kind) && DH_EXPL(a)) {   // ref: duckhunt_can EXPLODE (lifted lua): the item bursts where its step of this tick left it, 35 records of life, a sphere of 13 (10 damage, angle 60, kbg 100, bkb 40) on its first two
        DH_EXPL(a) = 0;
        set_status(w, e, ULT_WS_DH_EXPLODE);
        a->speed[0] = a->speed[1] = 0.0F;
        a->life = a->init_life = 35;
        e->art.life = 35.0F;
        a->frame = 0.0F;
        hitbox_clear_all(&e->hit);   // (the burst is a fresh attack: the shield contact of the flight does not count against it)
        dh_box(e, 13.0F, 10.0F, 60, 100.0F, 40.0F, 1.0F, 0.5F);
        a->hb_attr[0] = H("collision_attr_fire");
        e->hit.hb[0].shield_damage = -5.0F;
        e->hit.hb[0].flags |= ULT_HBF_LR_POS;   // (the launch runs away from the burst: the owner, behind it, is thrown the other way, sp_duckhunt_w51e_canshield 355)
        return;
    }
    if (dhc_kind(e->art.kind)) {   // fn_215e0: a floor touch of a clay that is not reflected: the speed turned about the floor's normal and worn to 0.3, the clay on the floor's line this record
        if (a->speed[1] <= 0.0F && t3_floor(w, e, 0.85F, &y)) {
            e->posture.pos.y = y;
            e->situation = SM_GROUND;
            a->speed[0] *= 0.3F;
            a->speed[1] = -a->speed[1] * 0.3F;
        }
        return;
    }
    if (a->pkw[7] == 2) {   // (the floor flag goes false one record after the flight's first)
        a->pkw[7] = 0;
        e->situation = SM_AIR;
    }
    if (a->pkw[7] == 1 && a->hitlag == 0 && !a->frozen) {   // the Wild Gunman's shot has stopped it and the stop is over: the flight begins (the record shows the speed, the step comes with the next one)
        a->pkw[7] = 2;
        a->speed[0] = a->pkf[2];
        a->speed[1] = a->pkf[3];
        DH_CANACC(a) = 0.0815F;
        a->pkf[4] = 1.0F;   // (and the fall cap 1.8019 where the owner's hop has 1.727)
        a->frame = 0.0F;
        dh_box(e, 2.8F, 1.0F + sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]), 80, 40.0F, 50.0F, 1.0F, 0.5F);
        return;
    }
    if (DH_SHOT(a) == (s32)w->tick && a->hitlag == 0 && a->pkw[6]) {   // the Wild Gunman's shot: the stop first (claim ult.duckhunt.gunman-can)
        DH_SHOT(a) = 0;
        a->pkw[6] = 0;
        a->pkw[7] = 1;
        DH_HOPS(a) = 1;
        a->hitlag = (s32)ult_vl(w, e, "param_can", "hit_stop_frames") - 1;
        return;
    }
    if (DH_SHOT(a) == (s32)w->tick && a->hitlag == 0) {   // hit by the owner's shot (the update's movement is over: the record shows the old step, then the hop and the stop): the next hop's speed and fall
        DH_SHOT(a) = 0;
        s32 k = DH_HOPS(a) + 1;
        f32 face = e->posture.facing < 0 ? -1.0F : 1.0F;
        f32 sg = e->situation == SM_GROUND ? face : (a->speed[0] < 0.0F ? -1.0F : 1.0F);
        a->speed[0] = sg * (ult_vl(w, e, "param_can", "initial_speed_x") + ult_vl(w, e, "param_can", "hop_add_speed_x"));   // (one add whatever the count: the second hop, from the floor, has the first one's speeds, sp_duckhunt_shoot 561; the accel and the cap grow with the count)
        a->speed[1] = ult_vl(w, e, "param_can", "initial_speed_y") + ult_vl(w, e, "param_can", "hop_add_speed_y");
        DH_CANACC(a) = ult_vl(w, e, "param_can", "fall_accel_y") + ult_vl(w, e, "param_can", "hop_add_fall_accel") * (f32)k + 0.0018F * (f32)k;   // (0.0728 after the first hop where the params add to 0.071: the 0.0018 more is fitted, not found; ult.duckhunt.can-shot)
        DH_HOPS(a) = k;
        a->hitlag = (s32)ult_vl(w, e, "param_can", "hit_stop_frames") - 1;
        if (e->situation == SM_GROUND) {   // (the can at rest is shot up: the flight's hitbox and the air again)
            e->situation = SM_AIR;
            a->frame = 0.0F;   // (the flight's motion starts again: anim_frame 0 at 561)
            dh_box(e, 2.8F, 1.0F + sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]), 80, 40.0F, 50.0F, 1.0F, 0.5F);
        }
        return;
    }
    if (e->situation == SM_GROUND) return;
    if (a->speed[1] <= 0.0F && t3_floor(w, e, DH_RADIUS, &y)) {   // the can lands and stays: no speed, a sphere with no damage
        e->posture.pos.y = y;
        e->situation = SM_GROUND;
        a->speed[0] = a->speed[1] = 0.0F;
        a->frame = 0.0F;
        dh_box(e, 1.0F, 0.0F, 0, 0.0F, 0.0F, 1.0F, 0.5F);
    }
}

static void dh_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if ((e->art.outcome & SM_AOUT_SHIELD) && dhn_kind(e->art.kind) && a->status == ULT_WS_DH_FLY) { DH_EXPL(a) = 1; return; }
    if ((e->art.outcome & SM_AOUT_HIT) && !(e->art.outcome & SM_AOUT_SHIELD) && dhn_kind(e->art.kind) && a->status == ULT_WS_DH_FLY && e->hit.hb[0].damage > 0.0F) { DH_EXPL(a) = 1; return; }   // (the flying can on a fighter bursts the same way: its 2.79 hit at 388, the burst's 12.6 at 389 of sp_duckhunt_can_hit; claim ult.duckhunt.can-burst)   // (the can on a shield bursts, claim ult.w54b.can-explode: sp_duckhunt_w51e_canshield 354 .. 390)
    if ((e->art.outcome & SM_AOUT_SHIELD) && dhn_kind(e->art.kind) && a->status == ULT_WS_DH_EXPLODE) return;   // (the burst on a shield goes on)
    if ((e->art.outcome & SM_AOUT_SHIELD) && !dhc_kind(e->art.kind)) { a->ended = 1; return; }
    if ((e->art.outcome & SM_AOUT_SHIELD) && dhc_kind(e->art.kind) && a->status == ULT_WS_DH_FLY) {   // the clay on a shield bounces back: the two unnamed floats of param_clay (0x0e505778ed 0.5 and 0x0e2750487b 0.9) are its speed x and y, the stop rebound_stop_frames (5; the record shows 4): sp_duckhunt_w51e_clayshield 355; claim ult.w54b.clay-shield
        a->hitlag = (s32)ult_vl(w, e, "param_clay", "rebound_stop_frames") - 1;
        a->speed[0] = a->speed[0] < 0.0F ? 0.5F : -0.5F;
        a->speed[1] = 0.9F;
        e->posture.pos.z = 0.4F;   // (and stands 0.4 in z from the bounce)
        return;
    }
    if (dhc_kind(e->art.kind) && a->status == ULT_WS_DH_FLY) {   // the clay goes on after a hit, slowed and thrown up
        a->hitlag = t3_victim_lag(w, e);
        a->speed[0] *= ult_vl(w, e, "param_clay", "hit_speed_mul");
        a->speed[1] = ult_vl(w, e, "param_clay", "hit_speed_y");
    }
}
