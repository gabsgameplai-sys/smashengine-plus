// ult_ft_mii_art.inc — the Mii fighters' weapons (wave PT1219 round 6, R6-U-MIIARTS). Included by ult_article.c after ult_ft_link_art.inc; the xart_* dispatch hands the kinds
// to the miu_* functions below. Charge Blast is the charge shot's family (ult_article.c cshot_kind).
//
// Read from the agents' lua (tools/ultimate_lift.py status lua2cpp_miigunner / _miiswordsman / _miifighter.nro), their game scripts and the Miis' vl.prc. What each status asks of
// the game's C++ (the speeds a shot starts with, the floor's bounce) is the params' plain reading; no Mii recording exists to fit it to (claim ult.mii.loadout), so each rule is a
// Tier 4 claim (ult.mii.weapon-flight, -charge-blast, -throw-shots, -fx), and what is left out is divergence ult.mii.weapons.
//
//  - Laser Blaze (rapidshot_bullet) and the forward air's shot (attackairf_bullet): FLY from the gun's muzzle (the HaveR joint's place plus the param's shoot_x / shoot_y along the
//    joint, as Fox's blaster), along the facing at the param's shoot speed, the forward air's slowed by its brake each frame; life counted down, a hit, a shield or the stage
//    (map_collision_*, the facing's side only in FLY's first 6 frames, as the lua's fn_42ca0) ends it (STAY: hidden, gone the next frame). The throws' shots (fly_throw_b /
//    fly_throw_hi / fly_throw_hi_2, ArticleModule::change_motion right after the generate) fly along the muzzle (the hand to the muzzle point), at Laser Blaze's speed.
//  - Gale Strike (tornadoshot): made by game_specialn1's generate 7 ahead and 7 (ground) / 4 (air) above the Swordfighter (param_special_n n1_offset_*). Its x speed starts at
//    speed_x and gains accel_x a frame to limit_speed_x; in the air it falls from speed_y gaining accel_y a frame to limit_speed_y; it rides a floor with its rhombus's bottom
//    (map_collision down -3.5) on the line. is_penetration 1: through its hits. Life frames; a wall ends it.
//  - Shuriken of Light (lightshuriken): HAVED in the left hand from the script's generate, FLY from the script's shoot at n2_offset_x / _y of him, speed (x speed_mul) along the
//    facing gaining accel a frame to speed_max (FLY init's energy), spinning rot_speed degrees a frame (FLY exec's ANGLE); life, a hit, a shield or the stage ends it.
//  - Grenade Launch (grenadelauncher): FLY from the muzzle at speed along angle degrees up, brake_x off the x speed a frame, falling gravity_accel a frame to gravity_acl_max;
//    a floor bounces it (the speeds times the bounce param, 0x1c309814d2 = 0.65) bound_max times, the next touch, the end of its life or a hit / a shield explodes it
//    (EXPLODE: game_explode's boxes, gone at its frame 19); it turns ROT_NORMAL 32 degrees a frame (FLY init).
//  - Bomb Drop (groundbomb): FLY from his hand at speed_x along the facing, falling accele_gravity a frame to max_falling_speed, a floor bounce times the bounce param
//    (0x1c309814d2 = 0.6) while it falls faster than min_bound_enable_speed, then it rolls on; fly_flash once its life is down to life_flash; BURST_ATTACK (the motion burst_attack's game script,
//    0x10bfa5974b: the 9.0 blast, gone at frame 4) when the life is out or hit_explosion_frame frames after its own box hit.
//  - Lunar Launch's shot (bottomshoot): SHOOT straight down from the gun at first_initial_velocity for first_life frames; the stage or a hit ends it.
//  - Shot Put (ironball): HAVED on the right hand from the script's generate, FLY from the shoot_exist at n1_start_speed_x along the facing and as much times tan(n1_throw_angle)
//    up, falling accel_y a frame to max_speed_y; a floor bounces it (bound_speed_x_mul / bound_speed_y_mul, its power times bound_attack_mul), it rests once slower than
//    speed_clip; life frames. Its box is out until it lands for the first time slower than bound_attack_end_speed.
//  - Stealth Burst (stealthbomb, R7-U-MIIARTS2): made by the special's FLAG_1 (frame 13) at s2_x_pos / s2_y_pos of the gun (param_special_s, read along the gun as Flame Pillar's
//    offset). MOVE (its exec): its speed starts at speed and gains accel a frame to speed_max along the facing at angle (0; stick_min / angle_add / angle_max are 0: the stick does
//    not steer it in Ultimate), its scale size_min + count x (size_max - size_min) / count by the frames flown; its life (FLOAT_LIFE) counts down. The life out or any stage
//    touch sends it to TAME, as does the fighter's S2_END (B let go: game_specials2end's FLAG_2, ArticleModule::change_status). TAME: stopped for bang_time frames, then it makes
//    the blast (stealthbomb_s, LINK_PARENTS: where the bomb is) and goes. It has no box of its own. The blast (S_BANG): game_move's 8.2 box for 3 frames, its power times
//    1 + (attack_mul_max - 1) x FLOAT_RATE (the bomb's count over param count; the C++ that sets the rate and the multiplier is not read: Tier 4), gone at frame 15.
//  - Gunner Missile's super missile (supermissile): made by the S3_2 statuses' FLAG_WEAPON (frame 23) at the gun, s3_ofs_x along it. STRAIGHT along the facing at s_spd_x0
//    for s_acc_f frames, then s_acc_x more a frame to s_spd_x_max (Samus's has a READY status that brakes to 0 first; the Gunner's has none, so its start speed holds:
//    Tier 4); s_life frames, any stage touch or its hit ends it (S_BURST: no box, gone the next frame). The homing missile is Samus's homing Missile (ult_article.c).

enum { MIU_HAVED = 0, MIU_FLY = 1, MIU_STAY = 2, MIU_BURST = 3 };
#define MIU_TOUCHED pkw[0]     // the floor touches so far (the grenade's BOUND_COUNT)
#define MIU_HIT_AFTER pkw[1]   // the bomb: frames left to the blast after its box hit (0: none)
#define MIU_FLASH pkw[2]       // the bomb: fly_flash started
#define MIU_THROW pkw[3]       // the rapid shot of a throw (its own motion; its direction set by the change_motion)
#define MIU_ONFLOOR pkw[4]     // resting on / riding a floor
#define MIU_ACCEL pkf[0]       // the speed's gain a frame (shuriken: along the facing; tornado: x)
#define MIU_LIMIT pkf[1]       // its limit
#define MIU_SPIN pkf[2]        // the turn a frame (radians, counterclockwise as the camera sees it)
#define MIU_COUNT pkf[3]       // Stealth Burst's bomb: its COUNT (the frames flown, to param count)
#define MIU_SPEED pkf[4]       // ... its SPEED along the angle
#define MIU_TAME 4             // the bomb's TAME status (its blast's own is MIU_FLY: S_BANG)

static bool miu_kind(s32 kind)
{
    return kind == ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET || kind == ULT_WK_MIIGUNNER_ATTACKAIRF_BULLET || kind == ULT_WK_MIIGUNNER_GRENADELAUNCHER || kind == ULT_WK_MIIGUNNER_GROUNDBOMB ||
           kind == ULT_WK_MIIGUNNER_FLAMEPILLAR || kind == ULT_WK_MIIGUNNER_STEALTHBOMB || kind == ULT_WK_MIIGUNNER_STEALTHBOMB_S || kind == ULT_WK_MIIGUNNER_SUPERMISSILE ||
           kind == ULT_WK_MIIGUNNER_BOTTOMSHOOT || kind == ULT_WK_MIISWORDSMAN_TORNADOSHOT || kind == ULT_WK_MIISWORDSMAN_LIGHTSHURIKEN || kind == ULT_WK_MIIFIGHTER_IRONBALL;
}
static bool miu_held_kind(s32 kind) { return kind == ULT_WK_MIISWORDSMAN_LIGHTSHURIKEN || kind == ULT_WK_MIIFIGHTER_IRONBALL; }

// The move whose staleness the weapon's hits count (claim ult.weapon.stale-move)
static const char *miu_stale_move(const Entity *e)
{
    const Entity *own = NULL;
    switch (e->art.kind) {
    case ULT_WK_MIIGUNNER_ATTACKAIRF_BULLET: return "attack_air_f";
    case ULT_WK_MIIGUNNER_GROUNDBOMB: return "special_lw";
    case ULT_WK_MIIGUNNER_BOTTOMSHOOT: return "special_hi";
    case ULT_WK_MIIGUNNER_FLAMEPILLAR:
    case ULT_WK_MIIGUNNER_STEALTHBOMB_S:
    case ULT_WK_MIIGUNNER_SUPERMISSILE: return "special_s";
    case ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET:
        (void)own;
        if (ult_cart(e)->MIU_THROW == 1) return "throw_b";
        if (ult_cart(e)->MIU_THROW >= 2) return "throw_hi";
        return "special_n";
    default: return "special_n";
    }
}

static const char *miu_mapcoll(s32 kind)
{
    switch (kind) {
    case ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET: return "map_collision_rapidshot_bullet";
    case ULT_WK_MIIGUNNER_ATTACKAIRF_BULLET: return "map_collision_attack_airf_bullet";
    case ULT_WK_MIIGUNNER_GRENADELAUNCHER: return "map_collision_grenadelauncher";
    case ULT_WK_MIIGUNNER_GROUNDBOMB: return "map_collision_groundbomb";
    case ULT_WK_MIIGUNNER_BOTTOMSHOOT: return "map_collision_bottomshoot";
    case ULT_WK_MIIGUNNER_FLAMEPILLAR: return "map_collision_flamepillar";
    case ULT_WK_MIIGUNNER_STEALTHBOMB:
    case ULT_WK_MIIGUNNER_STEALTHBOMB_S: return "map_collision_stealthbomb";
    case ULT_WK_MIIGUNNER_SUPERMISSILE: return "map_collision_supermissile";
    case ULT_WK_MIISWORDSMAN_TORNADOSHOT: return "map_collision_tornadoshot";
    case ULT_WK_MIISWORDSMAN_LIGHTSHURIKEN: return "map_collision_lightshuriken";
    default: return "map_collision_ironball";
    }
}

// The rhombus (up, down, half width): the param's, else a small one (the groundbomb and bottomshoot list none)
static void miu_rhombus(World *w, const Entity *e, f32 *up, f32 *down, f32 *half)
{
    const char *mc = miu_mapcoll(e->art.kind);
    if (ult_vl_has(w, e, mc, "up")) {
        *up = ult_vl(w, e, mc, "up"), *down = ult_vl(w, e, mc, "down"), *half = ult_vl(w, e, mc, "half_width");
        return;
    }
    *up = 2.0F, *down = -2.0F, *half = 2.0F;
}

// The muzzle: the joint's place plus sx along its z and sy along its y (Fox's blaster's reading: bullet_place); the joint's own place in *hand
static Vec3 miu_muzzle(World *w, Entity *owner, const char *joint, f32 sx, f32 sy, Vec3 *hand)
{
    const UltChar *oc = ult_char(w, owner);
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, owner, m);
    Vec3 p = v3(owner->posture.pos.x + (f32)owner->posture.facing * sx, owner->posture.pos.y + sy, 0.0F);
    if (hand) *hand = owner->posture.pos;
    for (u32 b = 0; b < nb && b < oc->skel.njoints; b++) {
        if (oc->bone_hash[b] != H(joint)) continue;
        p = v3(m[b].m[3][0] + m[b].m[1][0] * sy + m[b].m[2][0] * sx, m[b].m[3][1] + m[b].m[1][1] * sy + m[b].m[2][1] * sx, 0.0F);
        if (hand) *hand = v3(m[b].m[3][0], m[b].m[3][1], 0.0F);
        break;
    }
    return p;
}

// The floor under the weapon's middle (searched from its rhombus's top): its height in *fy
static bool miu_floor(World *w, const Entity *e, f32 up, f32 *fy)
{
    f32 d = 0.0F;
    if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + up }, &d) < 0) return false;
    *fy = e->posture.pos.y + up + d;
    return true;
}

// Its place on the tick it is made, after the owner's move (the bullets, the tornado, the bombs, the blast)
static void miu_place_made(World *w, Entity *e, Entity *owner)
{
    UltArticle *a = ult_art(e);
    const f32 lr = (f32)owner->posture.facing;
    const bool air = owner->situation != SM_GROUND;
    switch (e->art.kind) {
    case ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET: {
        // Laser Blaze's row of param_special_n (row 1): the throws read it too, whatever the loadout
        f32 sx = ult_vl_at(w, owner, "param_special_n", 1, air ? "n2_rapidshot_air_shoot_x" : "n2_rapidshot_shoot_x");
        f32 sy = ult_vl_at(w, owner, "param_special_n", 1, air ? "n2_rapidshot_air_shoot_y" : "n2_rapidshot_shoot_y");
        e->posture.pos = miu_muzzle(w, owner, "haver", sx, sy, NULL);
        break;
    }
    case ULT_WK_MIIGUNNER_ATTACKAIRF_BULLET:
        e->posture.pos = miu_muzzle(w, owner, "haver", ult_vl(w, owner, "param_attack_airf", "shoot_x"), ult_vl(w, owner, "param_attack_airf", "shoot_y"), NULL);
        break;
    case ULT_WK_MIIGUNNER_GRENADELAUNCHER:
    case ULT_WK_MIIGUNNER_BOTTOMSHOOT:
        e->posture.pos = miu_muzzle(w, owner, "haver", 0.0F, 0.0F, NULL);
        break;
    case ULT_WK_MIIGUNNER_GROUNDBOMB:
        e->posture.pos = miu_muzzle(w, owner, "havel", 0.0F, 0.0F, NULL);
        break;
    case ULT_WK_MIIGUNNER_FLAMEPILLAR:   // (param_special_s s1_offset_x / _y, read along the gun as Laser Blaze's shoot_x / _y)
        e->posture.pos = miu_muzzle(w, owner, "haver", ult_vl(w, owner, "param_special_s", "s1_offset_x"), ult_vl(w, owner, "param_special_s", "s1_offset_y"), NULL);
        break;
    case ULT_WK_MIIGUNNER_STEALTHBOMB:   // (param_special_s s2_x_pos / s2_y_pos, Stealth Burst's row, read along the gun as Flame Pillar's offset)
        e->posture.pos = miu_muzzle(w, owner, "haver", ult_vl(w, owner, "param_special_s", "s2_x_pos"), ult_vl(w, owner, "param_special_s", "s2_y_pos"), NULL);
        break;
    case ULT_WK_MIIGUNNER_SUPERMISSILE:   // (s3_ofs_x, Gunner Missile's row)
        e->posture.pos = miu_muzzle(w, owner, "haver", ult_vl(w, owner, "param_special_s", "s3_ofs_x"), 0.0F, NULL);
        break;
    case ULT_WK_MIIGUNNER_STEALTHBOMB_S:   // (where its bomb is: miu_act places it)
        return;
    case ULT_WK_MIISWORDSMAN_TORNADOSHOT:
        e->posture.pos = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_n", air ? "n1_offset_air_x" : "n1_offset_ground_x"),
                            owner->posture.pos.y + ult_vl(w, owner, "param_special_n", air ? "n1_offset_air_y" : "n1_offset_ground_y"), 0.0F);
        break;
    default:
        break;
    }
    e->posture.pos.z = 0.0F;
    e->posture.pos_prev = e->posture.pos;
    (void)a;
}

// The held ones ride their hand (the shuriken the left, the ball the right)
static void miu_hold_place(World *w, Entity *e)
{
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    Vec3 hj = own->posture.pos;
    (void)ult_joint_world(w, own, H(e->art.kind == ULT_WK_MIISWORDSMAN_LIGHTSHURIKEN ? "havel" : "haver"), &hj);
    e->posture.pos = v3(hj.x, hj.y, 0.0F);
    e->posture.facing = own->posture.facing;
}

static void miu_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    const f32 lr = (f32)owner->posture.facing;
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->air = owner->situation != SM_GROUND;
    e->situation = SM_AIR;
    e->posture.facing = owner->posture.facing;
    for (u32 i = 0; i < 8; i++) a->pkw[i] = 0, a->pkf[i] = 0.0F;
    a->speed[0] = a->speed[1] = 0.0F;
    miu_place_made(w, e, owner);
    switch (d->kind) {
    case ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET:
        a->speed[0] = lr * ult_vl_at(w, owner, "param_special_n", 1, "n2_rapidshot_shoot_speed");
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        set_status(w, e, MIU_FLY);
        break;
    case ULT_WK_MIIGUNNER_ATTACKAIRF_BULLET:
        a->speed[0] = lr * ult_vl(w, owner, "param_attack_airf", "shoot_speed");
        a->MIU_ACCEL = ult_vl(w, owner, d->params, "brake");
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        set_status(w, e, MIU_FLY);
        break;
    case ULT_WK_MIIGUNNER_GRENADELAUNCHER: {
        // (no hold: Ultimate's start (the variant's SPECIAL_N main, lua2cpp_miigunner +0x5050) goes to N3_END at its motion's end whatever the button, so N3_LOOP, its
        // HOLD_COUNT and n3_hold_speed_mul / n3_hold_max_frame are never reached: Smash 4's hold, left in the data; claim ult.mii.grenade-no-hold)
        f32 sn, cs, sp = ult_vl(w, owner, d->params, "speed");
        ult_sincos(ult_vl(w, owner, d->params, "angle") * (ULT_PI / 180.0F), &sn, &cs);
        a->speed[0] = lr * sp * cs;
        a->speed[1] = sp * sn;
        a->MIU_SPIN = -lr * 32.0F * (ULT_PI / 180.0F);   // (FLY init: ROT_NORMAL 32 degrees a frame, rolling forward)
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        set_status(w, e, MIU_FLY);
        break;
    }
    case ULT_WK_MIIGUNNER_FLAMEPILLAR: {
        // the fighter's param_special_s row: s1_angle_ground -15 / s1_speed_ground 2.5, s1_angle_air -43 / s1_speed_air 2.8 (degrees from the facing, down); SHOOT: no gravity
        const bool fair = owner->situation != SM_GROUND;
        f32 sn, cs, sp = ult_vl(w, owner, "param_special_s", fair ? "s1_speed_air" : "s1_speed_ground");
        ult_sincos(ult_vl(w, owner, "param_special_s", fair ? "s1_angle_air" : "s1_angle_ground") * (ULT_PI / 180.0F), &sn, &cs);
        a->speed[0] = lr * sp * cs;
        a->speed[1] = sp * sn;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        set_status(w, e, MIU_FLY);
        break;
    }
    case ULT_WK_MIIGUNNER_GROUNDBOMB:
        a->speed[0] = lr * ult_vl(w, owner, d->params, "speed_x");
        a->MIU_SPIN = -lr * ult_vl(w, owner, d->params, "rot_speed") * (ULT_PI / 180.0F);
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        set_status(w, e, MIU_FLY);
        break;
    case ULT_WK_MIIGUNNER_BOTTOMSHOOT:
        a->speed[1] = -ult_vl(w, owner, d->params, "first_initial_velocity");
        a->MIU_ACCEL = ult_vl(w, owner, d->params, "first_acceleration");
        a->MIU_LIMIT = ult_vl(w, owner, d->params, "first_full_speed");
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "first_life");
        set_status(w, e, MIU_FLY);
        break;
    case ULT_WK_MIISWORDSMAN_TORNADOSHOT:
        a->speed[0] = lr * ult_vl(w, owner, d->params, "speed_x");
        a->speed[1] = a->air ? ult_vl(w, owner, d->params, "speed_y") : 0.0F;
        a->MIU_ACCEL = ult_vl(w, owner, d->params, "accel_x");
        a->MIU_LIMIT = ult_vl(w, owner, d->params, "limit_speed_x");
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        set_status(w, e, MIU_FLY);
        break;
    case ULT_WK_MIIGUNNER_STEALTHBOMB:   // (MOVE main: FLOAT_LIFE life, COUNT 0; the start speed and angle the C++ gives: speed, angle)
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        a->MIU_SPEED = ult_vl(w, owner, d->params, "speed");
        a->MIU_COUNT = 0.0F;
        e->posture.scale = ult_vl(w, owner, d->params, "size_min");
        set_status(w, e, MIU_FLY);
        break;
    case ULT_WK_MIIGUNNER_STEALTHBOMB_S:   // (S_BANG: miu_act sets its place, rate and power from the bomb)
        a->init_life = a->life = 15;   // (WEAPON_IW_INT_LIFE, set by the C++: game_move's last frame, the wind's erase)
        set_status(w, e, MIU_FLY);
        break;
    case ULT_WK_MIIGUNNER_SUPERMISSILE:
        a->speed[0] = lr * ult_vl(w, owner, d->params, "s_spd_x0");
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "s_life");
        set_status(w, e, MIU_FLY);
        break;
    case ULT_WK_MIISWORDSMAN_LIGHTSHURIKEN:
    case ULT_WK_MIIFIGHTER_IRONBALL:
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        miu_hold_place(w, e);
        e->posture.pos_prev = e->posture.pos;
        set_status(w, e, MIU_HAVED);
        break;
    default:
        break;
    }
    e->art.life = (f32)a->life;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

// ArticleModule::shoot / shoot_exist of a held one
static bool miu_shoot(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (!miu_held_kind(e->art.kind) || a->status != MIU_HAVED) return false;
    const f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    if (e->art.kind == ULT_WK_MIISWORDSMAN_LIGHTSHURIKEN) {
        e->posture.pos = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_n", "n2_offset_x"), owner->posture.pos.y + ult_vl(w, owner, "param_special_n", "n2_offset_y"), 0.0F);
        a->speed[0] = lr * ult_vl(w, e, "param_lightshuriken", "speed") * ult_vl(w, e, "param_lightshuriken", "speed_mul");
        a->speed[1] = 0.0F;
        a->MIU_ACCEL = ult_vl(w, e, "param_lightshuriken", "accel");
        a->MIU_LIMIT = ult_vl(w, e, "param_lightshuriken", "speed_max");
        a->MIU_SPIN = ult_vl(w, e, "param_lightshuriken", "rot_speed") * (ULT_PI / 180.0F);
    } else {
        Vec3 hj = owner->posture.pos;
        (void)ult_joint_world(w, owner, H("haver"), &hj);
        e->posture.pos = v3(hj.x, hj.y, 0.0F);
        f32 sn, cs, sx = ult_vl(w, owner, "param_special_n", "n1_start_speed_x");
        ult_sincos(ult_vl(w, owner, "param_special_n", "n1_throw_angle") * (ULT_PI / 180.0F), &sn, &cs);
        a->speed[0] = lr * sx;
        a->speed[1] = cs > 0.0F ? sx * sn / cs : 0.0F;
        a->MIU_SPIN = -lr * 12.0F * (ULT_PI / 180.0F);   // (a roll for the look only: the ball's own turn is not read)
    }
    e->posture.pos_prev = e->posture.pos;
    a->born = w->tick;
    set_status(w, e, MIU_FLY);
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    return true;
}

// ArticleModule::change_motion of a throw's shot (fly_throw_b / fly_throw_hi / fly_throw_hi_2): its own script, the muzzle's direction (claim ult.mii.weapon-throw-shots)
static bool miu_change_motion(World *w, Entity *owner, s32 article_id, u64 motion)
{
    if (article_id != ULT_MIIG_ARTICLE_RAPIDSHOT_BULLET || strcmp(ult_char(w, owner)->base.name, "miigunner")) return false;
    static const struct { u64 motion, script; s32 throw_kind; } kT[] = {
        { 0x0b1bcd8f42ULL, 0x0e9dec759aULL, 1 },    // fly_throw_b
        { 0x0c844a33c8ULL, 0x0f0cc448d4ULL, 2 },    // fly_throw_hi
        { 0x0e08debafeULL, 0x109b676c88ULL, 3 },    // fly_throw_hi_2
    };
    s32 k = -1;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kT); i++)
        if (kT[i].motion == motion) k = (s32)i;
    if (k < 0) return false;
    Entity *e = NULL;   // (the newest of his shots: the one the generate just made)
    for (s32 i = 0; i < w->nentities; i++)
        if (article_is(w, owner, &w->entities[i], article_id) && w->entities[i].art.kind == ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET && ult_cart(&w->entities[i])->born == w->tick) e = &w->entities[i];
    if (!e) return true;
    UltArticle *a = ult_art(e);
    a->MIU_THROW = kT[k].throw_kind;
    // the throw's aim: n2_rapidshot_angle_throw_b (34) up, behind him, and _hi (90) straight up (Laser Blaze's row)
    f32 ang = ult_vl_at(w, owner, "param_special_n", 1, kT[k].throw_kind == 1 ? "n2_rapidshot_angle_throw_b" : "n2_rapidshot_angle_throw_hi") * (ULT_PI / 180.0F), sn, cs;
    ult_sincos(ang, &sn, &cs);
    const f32 sp = ult_vl_at(w, owner, "param_special_n", 1, "n2_rapidshot_shoot_speed"), lr = (f32)owner->posture.facing;
    a->speed[0] = (kT[k].throw_kind == 1 ? -lr : lr) * sp * cs;
    a->speed[1] = sp * sn;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    ult_article_motion(w, e, "miigunner_rapidshot_bullet", kT[k].script);
    a->motion = motion;
    return true;
}

static void miu_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    switch (status) {
    case MIU_HAVED:
        change_motion(w, e, "haved");
        break;
    case MIU_FLY:
        change_motion(w, e, e->art.kind == ULT_WK_MIIGUNNER_BOTTOMSHOOT || e->art.kind == ULT_WK_MIIGUNNER_FLAMEPILLAR ? "shoot" :
                            e->art.kind == ULT_WK_MIIGUNNER_STEALTHBOMB || e->art.kind == ULT_WK_MIIGUNNER_STEALTHBOMB_S ? "move" :
                            e->art.kind == ULT_WK_MIIGUNNER_SUPERMISSILE ? "straight" : "fly");
        break;
    case MIU_TAME:   // (the bomb: TAME init's life bang_time, its exec's speed 0)
        change_motion(w, e, "tame");
        a->speed[0] = a->speed[1] = 0.0F;
        a->life = (s32)ult_vl(w, e, "param_stealthbomb", "bang_time");
        break;
    case MIU_STAY:
        a->visible = 0;
        a->speed[0] = a->speed[1] = 0.0F;
        hitbox_clear_all(&e->hit);
        break;
    case MIU_BURST:
        a->speed[0] = a->speed[1] = 0.0F;
        a->MIU_SPIN = 0.0F;
        hitbox_clear_all(&e->hit);
        if (e->art.kind == ULT_WK_MIIGUNNER_GROUNDBOMB) {
            // (the motion burst_attack's game script is not game_burst_attack: the motion list names it by hash, 0x10bfa5974b; its 9.0 blast. The motion stays the
            // motion's hash, which the effect and sound lists name)
            ult_article_motion(w, e, "miigunner_groundbomb", 0x10bfa5974bULL);
            a->motion = H("burst_attack");
        } else if (e->art.kind == ULT_WK_MIIGUNNER_SUPERMISSILE) {
            change_motion(w, e, "s_burst");   // (game_sburst: removed at its frame 1)
        } else if (e->art.kind == ULT_WK_MIIGUNNER_FLAMEPILLAR) {
            // PILLAR (main): pillar_life frames, the motion pillar (game_pillar: three boxes of 2.2 a hit every 8 frames, then 2.8 at frame 30); it stands where it touched
            // (pillar_offset_y 0; its scale min + life x (1 - min) / pillar_life is 1 throughout with pillar_scale_min 1)
            change_motion(w, e, "pillar");
            a->init_life = a->life = (s32)ult_vl(w, e, "param_flamepillar", "pillar_life");
        } else {
            change_motion(w, e, "explode");
        }
        break;
    default:
        break;
    }
}

static void miu_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;   // (listed as made in the record of its generate or its shoot)
    if (a->status == MIU_HAVED) {
        const Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        return;
    }
    f32 was = a->frame;
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (a->status == MIU_STAY) { remove_weapon(w, e); return; }
    if (e->art.kind == ULT_WK_MIIGUNNER_STEALTHBOMB) {
        if (a->status == MIU_FLY) {   // (MOVE's substatus: FLOAT_LIFE down, COUNT up to param count; the loop: the life out sends it to TAME)
            const f32 cmax = ult_vl(w, e, "param_stealthbomb", "count");
            a->MIU_COUNT += 1.0F;
            if (a->MIU_COUNT > cmax) a->MIU_COUNT = cmax;
            if (--a->life <= 0) set_status(w, e, MIU_TAME);
        } else if (a->status == MIU_TAME && --a->life <= 0) {
            // (TAME's substatus: the bang_time out makes the blast where the bomb is, LINK_PARENTS, and the bomb goes)
            Entity *own = world_entity(w, e->art.spawner);
            Entity *b = own && own->kind == SM_KIND_FIGHTER ? ult_article_generate(w, own, ULT_MIIG_ARTICLE_STEALTHBOMB_S) : NULL;
            if (b) {
                UltArticle *ba = ult_art(b);
                const f32 cmax = ult_vl(w, e, "param_stealthbomb", "count");
                ba->lerp = cmax > 0.0F ? a->MIU_COUNT / cmax : 0.0F;   // FLOAT_RATE
                ba->power_mul = 1.0F + (ult_vl(w, b, "param_stealthbomb_s", "attack_mul_max") - 1.0F) * ba->lerp;
                b->posture.pos = b->posture.pos_prev = e->posture.pos;
                b->posture.facing = e->posture.facing;
                b->posture.scale = e->posture.scale;   // (FLOAT_SCALE: the bomb's)
            }
            remove_weapon(w, e);
            return;
        }
        e->art.life = (f32)a->life;
        return;
    }
    if (e->art.kind == ULT_WK_MIIGUNNER_STEALTHBOMB_S) {   // (S_BANG's substatus: the life counts down, below 0 it goes)
        if (--a->life < 0) remove_weapon(w, e);
        e->art.life = (f32)a->life;
        return;
    }
    if (a->status == MIU_BURST && e->art.kind == ULT_WK_MIIGUNNER_FLAMEPILLAR) {
        if (--a->life <= 0) remove_weapon(w, e);
        e->art.life = (f32)a->life;
        return;
    }
    if (a->status == MIU_BURST) {
        // (game_explode's notify at its frame 19; game_burst_attack's at frame 4; game_sburst's at frame 1)
        if (a->frame >= (e->art.kind == ULT_WK_MIIGUNNER_GROUNDBOMB ? 4.0F : e->art.kind == ULT_WK_MIIGUNNER_SUPERMISSILE ? 1.0F : 19.0F)) remove_weapon(w, e);
        return;
    }
    a->life--;
    e->art.life = (f32)a->life;
    const bool burst = e->art.kind == ULT_WK_MIIGUNNER_GRENADELAUNCHER || e->art.kind == ULT_WK_MIIGUNNER_GROUNDBOMB || e->art.kind == ULT_WK_MIIGUNNER_SUPERMISSILE;
    if (e->art.kind == ULT_WK_MIIGUNNER_GROUNDBOMB) {
        if (!a->MIU_FLASH && a->life <= (s32)ult_vl(w, e, "param_groundbomb", "life_flash")) {   // (fly_flash: the same box from its frame 4 as fly's; the motion's look only)
            a->MIU_FLASH = 1;
            a->motion = H("fly_flash");
        }
        if (a->MIU_HIT_AFTER > 0 && --a->MIU_HIT_AFTER == 0) { set_status(w, e, MIU_BURST); return; }
    }
    if (a->life <= 0) {
        if (burst) set_status(w, e, MIU_BURST);
        else remove_weapon(w, e);
    }
}

// Lands a falling one on the floor under it: true when it touched this frame (its bottom reached the line); *fy the line's height
static bool miu_land(World *w, Entity *e, f32 *fy)
{
    f32 up, down, half;
    miu_rhombus(w, e, &up, &down, &half);
    if (!miu_floor(w, e, up, fy)) return false;
    return e->posture.pos.y + down <= *fy + 0.01F;
}

static void miu_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == MIU_HAVED) { miu_hold_place(w, e); e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); return; }
    if (e->art.kind == ULT_WK_MIIGUNNER_FLAMEPILLAR && a->status == MIU_BURST && !a->MIU_ONFLOOR) {
        // a pillar standing in the air (a direct hit) falls: PILLAR's loop turns its gravity on in the air, pillar_accel_y a frame to pillar_speed_max_y, off on the floor
        a->speed[0] = 0.0F;
        a->speed[1] -= ult_vl(w, e, "param_flamepillar", "pillar_accel_y");
        if (a->speed[1] < -ult_vl(w, e, "param_flamepillar", "pillar_speed_max_y")) a->speed[1] = -ult_vl(w, e, "param_flamepillar", "pillar_speed_max_y");
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        return;
    }
    if (a->born == w->tick || a->status != MIU_FLY) { e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); return; }
    const f32 lr = (f32)e->posture.facing;
    switch (e->art.kind) {
    case ULT_WK_MIIGUNNER_ATTACKAIRF_BULLET: {   // (brake: the speed toward 0)
        f32 v = a->speed[0] < 0.0F ? -a->speed[0] : a->speed[0];
        v = v > a->MIU_ACCEL ? v - a->MIU_ACCEL : 0.0F;
        a->speed[0] = a->speed[0] < 0.0F ? -v : v;
        break;
    }
    case ULT_WK_MIIGUNNER_STEALTHBOMB: {   // (MOVE exec: the speed up by accel to speed_max along the angle; the scale by COUNT)
        const char *pg = "param_stealthbomb";
        f32 sp = a->MIU_SPEED + ult_vl(w, e, pg, "accel"), sn, cs;
        if (sp > ult_vl(w, e, pg, "speed_max")) sp = ult_vl(w, e, pg, "speed_max");
        a->MIU_SPEED = sp;
        ult_sincos(ult_vl(w, e, pg, "angle") * (ULT_PI / 180.0F), &sn, &cs);
        a->speed[0] = lr * sp * cs;
        a->speed[1] = sp * sn;
        const f32 cmax = ult_vl(w, e, pg, "count");
        if (cmax > 0.0F) e->posture.scale = a->MIU_COUNT * ((ult_vl(w, e, pg, "size_max") - ult_vl(w, e, pg, "size_min")) / cmax) + ult_vl(w, e, pg, "size_min");
        break;
    }
    case ULT_WK_MIIGUNNER_SUPERMISSILE: {   // (STRAIGHT: s_spd_x0 for s_acc_f frames, then s_acc_x more a frame to s_spd_x_max)
        const char *pg = "param_supermissile";
        f32 v = a->speed[0] < 0.0F ? -a->speed[0] : a->speed[0];
        if ((f32)a->status_frame >= ult_vl(w, e, pg, "s_acc_f")) v += ult_vl(w, e, pg, "s_acc_x");
        if (v > ult_vl(w, e, pg, "s_spd_x_max")) v = ult_vl(w, e, pg, "s_spd_x_max");
        a->speed[0] = lr * v;
        break;
    }
    case ULT_WK_MIIGUNNER_BOTTOMSHOOT:
        a->speed[1] -= a->MIU_ACCEL;
        if (a->speed[1] < -a->MIU_LIMIT) a->speed[1] = -a->MIU_LIMIT;
        break;
    case ULT_WK_MIISWORDSMAN_LIGHTSHURIKEN: {
        f32 v = (a->speed[0] < 0.0F ? -a->speed[0] : a->speed[0]) + a->MIU_ACCEL;
        if (v > a->MIU_LIMIT) v = a->MIU_LIMIT;
        a->speed[0] = lr * v;
        break;
    }
    case ULT_WK_MIISWORDSMAN_TORNADOSHOT: {
        f32 v = (a->speed[0] < 0.0F ? -a->speed[0] : a->speed[0]) + a->MIU_ACCEL;
        if (v > a->MIU_LIMIT) v = a->MIU_LIMIT;
        a->speed[0] = lr * v;
        if (!a->MIU_ONFLOOR) {
            a->speed[1] += ult_vl(w, e, "param_tornadoshot", "accel_y");
            const f32 lim = ult_vl(w, e, "param_tornadoshot", "limit_speed_y");
            if (a->speed[1] < -lim) a->speed[1] = -lim;
        }
        break;
    }
    case ULT_WK_MIIGUNNER_GRENADELAUNCHER: {
        f32 v = a->speed[0] < 0.0F ? -a->speed[0] : a->speed[0];
        const f32 bx = ult_vl(w, e, "param_grenadelauncher", "brake_x");
        v = v > bx ? v - bx : 0.0F;
        a->speed[0] = a->speed[0] < 0.0F ? -v : v;
        a->speed[1] -= ult_vl(w, e, "param_grenadelauncher", "gravity_accel");
        const f32 lim = ult_vl(w, e, "param_grenadelauncher", "gravity_acl_max");
        if (a->speed[1] < -lim) a->speed[1] = -lim;
        break;
    }
    case ULT_WK_MIIGUNNER_GROUNDBOMB:
        if (!a->MIU_ONFLOOR) {
            a->speed[1] -= ult_vl(w, e, "param_groundbomb", "accele_gravity");
            const f32 lim = ult_vl(w, e, "param_groundbomb", "max_falling_speed");
            if (a->speed[1] < -lim) a->speed[1] = -lim;
        }
        break;
    case ULT_WK_MIIFIGHTER_IRONBALL:
        if (!a->MIU_ONFLOOR) {
            a->speed[1] -= ult_vl(w, e, "param_ironball", "accel_y");
            const f32 lim = ult_vl(w, e, "param_ironball", "max_speed_y");
            if (a->speed[1] < -lim) a->speed[1] = -lim;
        }
        break;
    default:
        break;
    }
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    if (a->MIU_SPIN != 0.0F) {   // (its turn: ult_art_turn leaves these kinds' rot.z to their model)
        f32 r = e->posture.rot.z + a->MIU_SPIN;
        while (r > ULT_PI) r -= 2.0F * ULT_PI;
        while (r <= -ULT_PI) r += 2.0F * ULT_PI;
        e->posture.rot.z = r;
    }
}

// The stage, after the move: the touches each status's loop asks after
static void miu_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (a->born == w->tick && own && own->kind == SM_KIND_FIGHTER && a->status == MIU_FLY && !miu_held_kind(e->art.kind) && !a->MIU_THROW) miu_place_made(w, e, own);   // (made at the owner's place of this tick, after his move)
    if (a->born == w->tick && own && a->MIU_THROW) {   // (a throw's shot: from the muzzle, along the hand-to-muzzle line when it has one)
        f32 sx = ult_vl_at(w, own, "param_special_n", 1, "n2_rapidshot_shoot_x"), sy = ult_vl_at(w, own, "param_special_n", 1, "n2_rapidshot_shoot_y");
        Vec3 hand;
        e->posture.pos = e->posture.pos_prev = miu_muzzle(w, own, "haver", sx, sy, &hand);
    }
    if (e->art.kind == ULT_WK_MIIGUNNER_FLAMEPILLAR && a->status == MIU_BURST && !a->MIU_ONFLOOR && a->speed[1] < 0.0F) {   // (the falling pillar lands: GC_GROUND_CLIFF_STOP)
        f32 fy = 0.0F, u0, d0, h0;
        miu_rhombus(w, e, &u0, &d0, &h0);
        if (miu_land(w, e, &fy)) e->posture.pos.y = fy - d0, a->speed[1] = 0.0F, a->MIU_ONFLOOR = 1;
        return;
    }
    if (a->status != MIU_FLY) return;
    f32 up, down, half, fy = 0.0F;
    miu_rhombus(w, e, &up, &down, &half);
    switch (e->art.kind) {
    case ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET:
    case ULT_WK_MIIGUNNER_ATTACKAIRF_BULLET: {
        s32 side = e->art.kind == ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET && a->status_frame <= 6 ? e->posture.facing : 0;
        if (rhombus_touch(w, e, up, down, half, side)) { a->touched = 1; e->art.outcome |= SM_AOUT_STAGE; set_status(w, e, MIU_STAY); }
        break;
    }
    case ULT_WK_MIIGUNNER_FLAMEPILLAR:
        // SHOOT's loop (fn_368d0): Ground.is_touch(GT_ALL) stands it as PILLAR; on a floor, its rhombus's bottom on the line
        if (rhombus_touch(w, e, up, down, half, 0)) {
            a->touched = 1;
            if (miu_floor(w, e, up, &fy) && e->posture.pos.y + down <= fy + 0.5F) e->posture.pos.y = fy - down, a->MIU_ONFLOOR = 1;
            set_status(w, e, MIU_BURST);
        }
        break;
    case ULT_WK_MIIGUNNER_STEALTHBOMB:   // (MOVE's loop: Ground.is_touch(GT_ALL) sends it to TAME)
        if (a->born != w->tick && rhombus_touch(w, e, up, down, half, 0)) { a->touched = 1; set_status(w, e, MIU_TAME); }
        break;
    case ULT_WK_MIIGUNNER_SUPERMISSILE:   // (STRAIGHT's loop: any touch bursts it)
        if (a->born != w->tick && rhombus_touch(w, e, up, down, half, 0)) { a->touched = 1; e->art.outcome |= SM_AOUT_STAGE; set_status(w, e, MIU_BURST); }
        break;
    case ULT_WK_MIIGUNNER_BOTTOMSHOOT:
    case ULT_WK_MIISWORDSMAN_LIGHTSHURIKEN:
        if (a->born != w->tick && rhombus_touch(w, e, up, down, half, 0)) { a->touched = 1; e->art.outcome |= SM_AOUT_STAGE; remove_weapon(w, e); }
        break;
    case ULT_WK_MIISWORDSMAN_TORNADOSHOT: {
        // a wall ahead ends it (the C++ check 0x337fe50fd5 behind is_touch, wall_check_angle 50 deg: the floor it rides doesn't count)
        const f32 lr = (f32)e->posture.facing;
        bool floor_hit = miu_floor(w, e, up, &fy) && e->posture.pos.y + down <= fy + 0.01F && a->speed[1] <= 0.0F;
        if (floor_hit) {
            e->posture.pos.y = fy - down;
            a->speed[1] = 0.0F;
            a->MIU_ONFLOOR = 1;
        } else if (a->MIU_ONFLOOR && !(miu_floor(w, e, up, &fy) && e->posture.pos.y + down <= fy + 1.0F)) {
            a->MIU_ONFLOOR = 0;   // (off the floor's end: its gravity on again from rest)
        } else if (a->MIU_ONFLOOR) {
            e->posture.pos.y = fy - down;
        }
        const Vec2 c0 = { e->posture.pos.x, e->posture.pos.y + 0.5F * (up + down) }, c1 = { c0.x + lr * half, c0.y };
        Vec2 at;
        s32 ln = -1;
        if (env_line_sweep(w, SM_LINE_LWALL, c0, c1, &at, &ln) || env_line_sweep(w, SM_LINE_RWALL, c0, c1, &at, &ln)) remove_weapon(w, e);   // (the stage's walls: steeper than its 50 degrees)
        break;
    }
    case ULT_WK_MIIGUNNER_GRENADELAUNCHER:
        if (a->speed[1] <= 0.0F && miu_land(w, e, &fy)) {
            e->posture.pos.y = fy - down;
            a->MIU_TOUCHED++;
            if (a->MIU_TOUCHED > (s32)ult_vl(w, e, "param_grenadelauncher", "bound_max")) { set_status(w, e, MIU_BURST); break; }
            const f32 k = ult_vl(w, e, "param_grenadelauncher", "0x1c309814d2");
            a->speed[0] *= k;
            a->speed[1] = -a->speed[1] * k;
        }
        break;
    case ULT_WK_MIIGUNNER_GROUNDBOMB:
        if (a->speed[1] <= 0.0F && miu_land(w, e, &fy)) {
            e->posture.pos.y = fy - down;
            if (-a->speed[1] > ult_vl(w, e, "param_groundbomb", "min_bound_enable_speed")) a->speed[1] = -a->speed[1] * ult_vl(w, e, "param_groundbomb", "0x1c309814d2"), a->MIU_ONFLOOR = 0;
            else a->speed[1] = 0.0F, a->MIU_ONFLOOR = 1;
        } else if (a->MIU_ONFLOOR && !miu_land(w, e, &fy)) {
            a->MIU_ONFLOOR = 0;   // (rolled off the floor's end)
        }
        break;
    case ULT_WK_MIIFIGHTER_IRONBALL:
        if (a->speed[1] <= 0.0F && miu_land(w, e, &fy)) {
            e->posture.pos.y = fy - down;
            const f32 vx = a->speed[0], vy = a->speed[1];
            if (sm_sqrtf(vx * vx + vy * vy) <= ult_vl(w, e, "param_ironball", "speed_clip")) {
                a->speed[0] = a->speed[1] = 0.0F;
                a->MIU_ONFLOOR = 1;
                a->MIU_SPIN = 0.0F;
            } else {
                a->speed[0] = vx * ult_vl(w, e, "param_ironball", "bound_speed_x_mul");
                a->speed[1] = -vy * ult_vl(w, e, "param_ironball", "bound_speed_y_mul");
                a->power_mul *= ult_vl(w, e, "param_ironball", "bound_attack_mul");
                if (sm_sqrtf(vx * vx + vy * vy) < ult_vl(w, e, "param_ironball", "bound_attack_end_speed")) hitbox_clear_all(&e->hit), a->MIU_SPIN = 0.0F;
                if (a->speed[1] < 0.5F) a->speed[1] = 0.0F, a->MIU_ONFLOOR = 1;
            }
        } else if (a->MIU_ONFLOOR && !miu_land(w, e, &fy)) {
            a->MIU_ONFLOOR = 0;
        }
        if (a->MIU_ONFLOOR) {   // (rolling: the x speed brakes to the clip)
            f32 v = a->speed[0] < 0.0F ? -a->speed[0] : a->speed[0];
            v = v > 0.02F ? v - 0.02F : 0.0F;
            a->speed[0] = a->speed[0] < 0.0F ? -v : v;
        }
        break;
    default:
        break;
    }
}

// A hit or a shield (the late phase's outcome): the ones that end, end; the grenade explodes; the bomb counts down to its blast
static void miu_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != MIU_FLY) return;
    switch (e->art.kind) {
    case ULT_WK_MIIGUNNER_GRENADELAUNCHER:
    case ULT_WK_MIIGUNNER_SUPERMISSILE:
        set_status(w, e, MIU_BURST);
        break;
    case ULT_WK_MIIGUNNER_FLAMEPILLAR:
        // a direct hit stands the pillar where the shot is (PK Fire's rule: Smash 4's Gunner, whose Flame Pillar is PK Fire's article, does so in mii_g_as 431, the shot's
        // 4.2 then the pillar's; Ultimate's Ness's PK Fire too, lfire_hit; claim ult.mii.weapon-pillar-hit). A shield ends it
        if (e->art.outcome & SM_AOUT_HIT) set_status(w, e, MIU_BURST);
        else a->ended = 1;
        break;
    case ULT_WK_MIIGUNNER_STEALTHBOMB_S:
        break;   // (the blast goes on through its hits)
    case ULT_WK_MIIGUNNER_GROUNDBOMB:
        if (!a->MIU_HIT_AFTER) a->MIU_HIT_AFTER = (s32)ult_vl(w, e, "param_groundbomb", "hit_explosion_frame");
        break;
    case ULT_WK_MIISWORDSMAN_TORNADOSHOT:
    case ULT_WK_MIIFIGHTER_IRONBALL:
        break;   // (on through: the tornado's is_penetration 1; the ball falls on)
    default:
        a->ended = 1;   // (is_penetration 0)
        break;
    }
}

// ArticleModule::change_status from the Gunner's status code: Stealth Burst's S2_END sends the bomb to TAME (WEAPON_MIIGUNNER_STEALTHBOMB_STATUS_KIND_TAME 1)
static bool miu_change_status(World *w, Entity *owner, s32 article_id, s32 status)
{
    if (article_id != ULT_MIIG_ARTICLE_STEALTHBOMB || strcmp(ult_char(w, owner)->base.name, "miigunner")) return false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *b = &w->entities[i];
        if (!article_is(w, owner, b, article_id) || b->art.kind != ULT_WK_MIIGUNNER_STEALTHBOMB) continue;
        if (status == 1 && ult_art(b)->status == MIU_FLY) set_status(w, b, MIU_TAME);
    }
    return true;
}
