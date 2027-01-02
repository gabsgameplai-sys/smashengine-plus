// ult_article_simple.inc — wave PT1219 round 6 (R6-U-ARTS): the weapons the per-move audit (research/ultimate/audit/moves-2026-12-20.md, "article not made") found asked for and never
// made. Included by ult_article.c before ult_ft_rosetta_art.inc; the sbit_* functions there hand these kinds to the r6_* functions below (r6_place and r6_shoot are called from
// ult_article_place and ult_article_shoot). Read off the Eden recordings tests/ultimate/sp_*_r6_* (2026-12-20) and the agents' lifted statuses (lua2cpp_<owner>); claims ult.r6.*.
//
// Air Shooter (rockman_airshooter REGULAR, claim ult.r6.airshooter): the up air's frame 11 makes it 2.157 ahead of Mega Man and 12.202 up of his place in that record (the place
//   after his move), in REGULAR with the motion "regular" and its game script (boxes on `top`, rehit 3 then 5); its speed starts at param_airshooter speed (0.1) up and gains accel
//   (0.07) a frame to limit_speed (1.5), the gain first, then the step; its life (51) counts down a frame and it is gone at 0.
// Hard Knuckle (rockman_hardknuckle REGULAR / STICK, claim ult.r6.hardknuckle): the down air's frame 23 makes it 0.395 ahead and 1.389 up; it falls param_hardknuckle speed (4.2) a
//   frame for life (13); the step that ends under the floor puts it on the floor (its map rhombus' down is -1: 1.0 over the line) in STICK, motion "stick", no box, life
//   stick_frame (5), gone at 0.
// Breath (gamewatch_breath WAIT / FLY, claim ult.r6.breath): the up air's frame 8 makes it in WAIT at param_breath pos_offset_x (0.5) ahead and pos_offset_y (21.5) up of Mr. Game &
//   Watch, frame 9's shoot puts it in FLY there again (his place then), motion attack_air_hi and its game script; FLY's loop counts the life (34) and the move frame (move_interval 7)
//   down from its first frame, and every 7th frame it rises speed_y (8.5). Its boxes' offsets are the script's scaled by scale_mul (1.9): 37.79 - 33.229 = 2.4 x 1.9, 0.57 = 0.3 x 1.9 ahead; the radius stays 3.8.
// Isabelle's pellet (shizue_bullet, claim ult.r6.shizue-bullet): Villager's (ult_ft_rosetta_art.inc, the same lua: the slingshot's game_attackairf / _b make it and shoot it at frames 9
//   / 12) with her own places: forward 9.176 ahead and 6.194 up (z -0.021), back 9.330 behind and 6.103 up (z -0.378) of her place in the shot's record.
// Banjo & Kazooie's pad (buddy_pad START / WAIT / FALL / BOUND, claim ult.r6.buddy-pad): the up special makes it at the fighter's place in START (motion wait, no box), where it rides
//   him; the jump's ArticleModule::change_status puts it in WAIT on the ground (motion bounce, then wait; life 240 counted from the next record) or FALL in the air (motion bounce_air,
//   then fall: param_pad speed_y -0.4 as a speed 0.4 up, gravity 0.08 to fall_limit_speed_y 2, the speed first; game_fall's 3-damage capsule). A hit (FALL_HIT) puts it in BOUND at
//   hit_speed_y 0.6 up with no box, after its own stop (the victim's less one: 7 records, sp_buddy_r6_pad 614 .. 621); a floor under FALL also bounds it (bound_speed_y, the weapon
//   stream's randf for its turn), and BOUND ends on the floor. The ground pad goes when the fighter, falling, comes back onto it (WAIT's SEARCH box finds him: sp_buddy_r6_pad 475;
//   the search is not modelled, a fit of 2.0 over the pad stands for it, divergence ult.r6.pad-search).
// Isabelle's pot (shizue_pot): Villager's flowerpot (ult_ft_murabito_art_weeds.inc, vfp_*; the same lua and param_pot = param_flowerpot), claim ult.r6.shizue-pot.
// Woosh's tornado (brave_tornado FLY_S / FLY_M / FLY_L, claim ult.r6.tornado): made by the up special's game_specialhi1 / 2 / 3 (and the air ones) at frame 3, 4.0 over Hero's place
//   in that record, in the status of the motion's number (1: FLY_S, motion special_hi1, life_s 24; 2: FLY_M, special_hi2, life_m 33, falling speed_y_m 1.2 braked to 0 over the
//   last start_deccel_life_m 10 frames; 3: FLY_L, special_hi3, life_l 52); gone at 0. Its boxes ride a joint that turns about the tornado's axis: read off the trace as
//   about (4, 4, 0) from its place, 4 forward and 3 across (a table by the motion's frame, which loops at 16: sp_brave_r6_woosh 397 .. 413); both script boxes stand there.
// Piranha Plant's Poison Breath cloud (packun_poisonbreath START / SHOOT, claim ult.packun.poison-breath; PT1231b): game_specialsshoot / game_specialairsshoot make it at frame 10. Its
//   charge ratio is the plant's INSTANCE_WORK_ID_INT_SPECIAL_S_COUNT over param_special_s charge_max_frame (75); it stands at the plant's `head` joint plus (lerp(no_charge_breath_offset_x
//   18.5, max_charge_offset_x 23) forward, breath_offset_y -1 up) and lives lerp(no_charge_life 85, max_charge_life 125) frames (the weapon's C++: the place and life of sp_packun_s_breath
//   400 and 778 to the thousandth). lua2cpp_packun packun_poisonbreath START (main +0x3c260: motion start, or start_max at a full charge, Attack.set_lerp_ratio(charge); the loop grows
//   the scale from start_scale_mul (0.3) to 1 + (charge_max_scale_mul - 1) x charge over to_normal_scale_frame (25) and then changes to SHOOT: the record 24 after its birth); SHOOT (main
//   +0x3c990: motion shoot / shoot_max; the NORMAL energy at speed_x (0.2) forward, the life counts down and the cloud goes at 0; over the last to_small_scale_start_frame (25) frames the
//   scale shrinks to last_scale (0.35); at life 5 (param 0x20b120d4df) it ends its gas effect). game_start (frame 3) / game_shoot: boxes 0 / 2 (size 5 / 10, 1.2 / 0.6 lerped to 2.8 / 1.6,
//   angle 361, no knockback, rehit 4); the _max scripts' boxes 0 / 1 are the far ends at rehit 7. The cloud's look is the effect packun_poison_gas on its top, sized as the cloud
//   (ult_vfx.c kWeaponBirth); its model has no mesh.

#define R6_STICK 1
#define R6_BREATH_MOVE(a) ((a)->pkw[3])  // BREATH_STATUS_WORK_INT_MOVE_FRAME
#define R6_SCALE(a) ((a)->pkf[2])        // the breath's box scale (param_breath scale_mul)
#define R6_ACCEL(a) ((a)->pkf[0])        // the Air Shooter's accel
#define R6_LIMIT(a) ((a)->pkf[1])        // the Air Shooter's limit speed
#define R6_BRAKE(a) ((a)->pkf[4])        // the tornado M's brake
#define R6_MEND(a) ((a)->pkf[5])         // the pad's motion's length (bounce, bounce_air: then wait / fall)
#define PB_OFFX(a) ((a)->pkf[3])         // the poison breath's place forward of the plant's head
#define PB_SCALE(a) ((a)->pkf[6])        // the poison breath's model scale (its gas effect's size)
#define PB_FULL(a) ((a)->pkf[7])         // the poison breath's scale at the end of START (WORK_FLOAT_SCALE)
enum { R6_PAD_START = 0, R6_PAD_WAIT = 1, R6_PAD_FALL = 2, R6_PAD_BOUND = 3 };

static bool r6_kind(s32 kind)
{
    return kind == ULT_WK_ROCKMAN_AIRSHOOTER || kind == ULT_WK_ROCKMAN_HARDKNUCKLE || kind == ULT_WK_GAMEWATCH_BREATH || kind == ULT_WK_BRAVE_TORNADO || kind == ULT_WK_BUDDY_PAD || kind == ULT_WK_INKLING_SPLASH ||
           kind == ULT_WK_PACKUN_POISONBREATH;
}
// the probe lists these from 1000 (presentation ids, which tracediff drops): they take the props' counter and leave the weapons' ordinal alone (Woosh's tornado is an ordinal weapon)
// (Inkling's splash is an ordinal weapon too: 20 after the squid's 19 at 772 and 21 at the landing, 853, of sp_inkling_ground; R7, now that the squid is made)
// (Piranha Plant's poison breath too: ids 0 and 1, the spike ball after it 2, sp_packun_s_breath 813)
static bool r6_cosmetic(s32 kind) { return r6_kind(kind) && kind != ULT_WK_BRAVE_TORNADO && kind != ULT_WK_INKLING_SPLASH && kind != ULT_WK_PACKUN_POISONBREATH; }

static bool t3_floor(World *w, const Entity *e, f32 r, f32 *y);   // (ult_article_tier3.inc)
static bool r6_change_motion(World *w, Entity *owner, s32 article_id, u64 motion);

// the move a hit of the weapon stales as: the fighter's move that made it (claim ult.weapon.stale-move)
static const char *r6_stale_move(s32 kind)
{
    switch (kind) {
    case ULT_WK_ROCKMAN_AIRSHOOTER: return "attack_air_hi";
    case ULT_WK_ROCKMAN_HARDKNUCKLE: return "attack_air_lw";
    case ULT_WK_GAMEWATCH_BREATH: return "attack_air_hi";
    case ULT_WK_PACKUN_POISONBREATH: return "special_s";
    default: return "special_hi";   // (Woosh)
    }
}

static void r6_owner_place(World *w, Entity *e, const Entity *own)
{
    const f32 lr = (f32)own->posture.facing;
    Vec3 p = own->posture.pos;
    switch (e->art.kind) {
    case ULT_WK_ROCKMAN_AIRSHOOTER: p = v3(p.x + lr * 2.157F, p.y + 12.202F, 0.0F); break;
    case ULT_WK_ROCKMAN_HARDKNUCKLE: p = v3(p.x + lr * 0.395F, p.y + 1.389F, 0.0F); break;
    case ULT_WK_INKLING_SPLASH: p = v3(p.x, p.y + 3.0F, 0.0F); break;   // (3 over her place, where she stood: sp_inkling_ground 772, sp_inkling_air 1038 and 1128)
    case ULT_WK_GAMEWATCH_BREATH: p = v3(p.x + lr * ult_vl(w, own, "param_breath", "pos_offset_x"), p.y + ult_vl(w, own, "param_breath", "pos_offset_y"), 0.0F); break;
    case ULT_WK_BRAVE_TORNADO: p = v3(p.x, p.y + (ult_art(e)->status > 0 ? 0.0F : 4.0F), 0.0F); break;   // (Swoosh's and Kaswoosh's at his place, not 4 over it: y 0.01 in the first record, sp_brave_pt_hi 549, sp_brave_pt_hi2 546)
    case ULT_WK_BUDDY_PAD: p.z = 0.0F; break;   // (START rides the fighter's place: sp_buddy_r6_pad 585 .. 598)
    case ULT_WK_PACKUN_POISONBREATH: {   // (the plant's head, its z kept: -0.397 in sp_packun_s_breath 400)
        Vec3 h = p;
        if (!ult_joint_world(w, own, 0x4a7f3f69cull, &h)) h = v3(p.x, p.y + 11.133F, 0.0F);   // ("head")
        p = v3(h.x + lr * PB_OFFX(ult_art(e)), h.y + ult_vl(w, own, "param_special_s", "breath_offset_y"), h.z);
        break;
    }
    default: break;
    }
    e->posture.pos = e->posture.pos_prev = p;
}

static void r6_motion(World *w, Entity *e, const char *motion)
{
    const UltWeaponDef *d = weapon_def(e->art.kind);
    if (!d) return;
    char game[64] = "game_";
    size_t n = 5;
    for (const char *p = motion; *p && n + 1 < sizeof game; p++)
        if (*p != '_') game[n++] = *p;   // (the scripts' names drop the motion's underscores: special_hi1 -> game_specialhi1)
    game[n] = 0;
    ult_article_motion(w, e, d->agent, H(game));
    ult_art(e)->motion = H(motion);   // (the motion kind: the trace's and the effect scripts' key)
}

// a motion of the pad's own list by its kind (the fighter's change_motion and the pad's own): its game script, if any, from frame 0
static void r6_pad_motion(World *w, Entity *e, u64 motion)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    u64 script = 0;
    f32 len = 0.0F;
    a->motion = motion;
    a->frame = 0.0F;
    R6_MEND(a) = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    if (!ult_wpath_motion(c, H("pad"), motion, &script, NULL, &len)) return;
    R6_MEND(a) = len;
    ScriptId sid = script ? ult_article_script_h(c, "buddy_pad", script) : 0;
    if (sid) {
        script_start(&e->scripts[0], sid, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);
    }
}

static void r6_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->air = 1;
    e->situation = SM_AIR;
    e->posture.facing = owner->posture.facing;
    if (r6_cosmetic(d->kind)) {
        ult_world(w)->items_spawned--;
        e->art.id = PRP_ID0 + ult_world(w)->cosm_spawned++;
    }
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    memset(a->pkw, 0, sizeof a->pkw);
    memset(a->pkf, 0, sizeof a->pkf);
    a->speed[0] = a->speed[1] = 0.0F;
    s32 st = 0;
    switch (d->kind) {
    case ULT_WK_ROCKMAN_AIRSHOOTER:
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        a->speed[1] = ult_vl(w, owner, d->params, "speed");
        R6_ACCEL(a) = ult_vl(w, owner, d->params, "accel");
        R6_LIMIT(a) = ult_vl(w, owner, d->params, "limit_speed");
        break;
    case ULT_WK_ROCKMAN_HARDKNUCKLE:
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        a->speed[1] = -ult_vl(w, owner, d->params, "speed");
        break;
    case ULT_WK_GAMEWATCH_BREATH:
        a->init_life = a->life = 0;   // (WAIT: the life is FLY's)
        R6_SCALE(a) = ult_vl(w, owner, d->params, "scale_mul");
        break;
    case ULT_WK_BUDDY_PAD:
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");   // (shown from START on; WAIT counts it down)
        break;
    case ULT_WK_INKLING_SPLASH:
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");   // (NORMAL main: param_splash life, 10; the loop's notify at 0)
        break;
    case ULT_WK_PACKUN_POISONBREATH: {
        bool ok = false;
        const u32 cid = ult_lua_cval("FIGHTER_PACKUN_INSTANCE_WORK_ID_INT_SPECIAL_S_COUNT", &ok);
        s32 n = 0;
        if (ok) (void)ult_wk_get_int(ult_cext(owner), cid, &n);
        const f32 mx = ult_vl(w, owner, "param_special_s", "charge_max_frame");
        f32 t = mx > 0.0F ? (f32)n / mx : 1.0F;
        t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
        a->lerp = t;   // (WEAPON_PACKUN_POISONBREATH_INSTANCE_WORK_ID_FLOAT_CHARGE_RATIO: the scripts' SET_LERP)
        const f32 l0 = ult_vl(w, owner, d->params, "no_charge_life"), l1 = ult_vl(w, owner, d->params, "max_charge_life");
        a->init_life = a->life = (s32)(l0 + (l1 - l0) * t);   // (86 at 2 / 75, 125 at the full charge)
        const f32 o0 = ult_vl(w, owner, "param_special_s", "no_charge_breath_offset_x"), o1 = ult_vl(w, owner, "param_special_s", "max_charge_offset_x");
        PB_OFFX(a) = o0 + (o1 - o0) * t;
        PB_SCALE(a) = ult_vl(w, owner, d->params, "start_scale_mul");
        PB_FULL(a) = 1.0F + (ult_vl(w, owner, d->params, "charge_max_scale_mul") - 1.0F) * t;
        break;
    }
    case ULT_WK_BRAVE_TORNADO: {
        // the status of the motion that made it: special_hi1 / 2 / 3 (the air ones too) -> FLY_S / FLY_M / FLY_L
        const UltExt *ox = ult_cext(owner);
        const UltMotionDef *md = ox->motion >= 0 ? ult_motion_def(w, owner, ox->motion) : NULL;
        st = 0;
        if (md && (md->kind == H("special_hi2") || md->kind == H("special_air_hi2"))) st = 1;
        if (md && (md->kind == H("special_hi3") || md->kind == H("special_air_hi3"))) st = 2;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, st == 0 ? "life_s" : st == 1 ? "life_m" : "life_l");
        if (st == 1) a->speed[1] = -ult_vl(w, owner, d->params, "speed_y_m");
        break;
    }
    default: break;
    }
    e->art.life = (f32)a->life;
    a->status = st;   // (the place reads it: the tornado's height)
    r6_owner_place(w, e, owner);
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    set_status(w, e, st);
}

static void r6_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    switch (e->art.kind) {
    case ULT_WK_ROCKMAN_AIRSHOOTER: r6_motion(w, e, "regular"); break;
    case ULT_WK_ROCKMAN_HARDKNUCKLE:
        if (status == R6_STICK) {
            hitbox_clear_all(&e->hit);
            a->speed[0] = a->speed[1] = 0.0F;
            a->init_life = a->life = (s32)ult_vl(w, e, "param_hardknuckle", "stick_frame");
            e->art.life = (f32)a->life;
            r6_motion(w, e, "stick");
        } else {
            r6_motion(w, e, "regular");
        }
        break;
    case ULT_WK_GAMEWATCH_BREATH:
        if (status == 1) {
            a->init_life = a->life = (s32)ult_vl(w, e, "param_breath", "life");
            R6_BREATH_MOVE(a) = (s32)ult_vl(w, e, "param_breath", "move_interval");
            a->speed[1] = ult_vl(w, e, "param_breath", "speed_y");
            r6_motion(w, e, "attack_air_hi");
        } else {
            a->motion = 0;
            a->frame = 0.0F;
        }
        break;
    case ULT_WK_BRAVE_TORNADO:
        r6_motion(w, e, status == 0 ? "special_hi1" : status == 1 ? "special_hi2" : "special_hi3");
        break;
    case ULT_WK_INKLING_SPLASH: r6_motion(w, e, "normal"); break;
    case ULT_WK_PACKUN_POISONBREATH:
        if (status == 1) {
            a->pkw[7] = (s32)w->tick;   // (the change's record: unmoved, the life as it was, the speed already set: sp_packun_s_breath 424)
            a->speed[0] = (f32)e->posture.facing * ult_vl(w, e, "param_poisonbreath", "speed_x");
            e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
            hitbox_clear_all(&e->hit);   // (the status change clears the attack: the full charge's cloud hits Fox at 799 and again at 802, SHOOT's first record, sp_packun_s_breath)
            r6_motion(w, e, a->lerp >= 1.0F ? "shoot_max" : "shoot");
        } else {
            r6_motion(w, e, a->lerp >= 1.0F ? "start_max" : "start");
        }
        break;
    case ULT_WK_BUDDY_PAD:
        a->pkw[7] = (s32)w->tick;   // (the record of the change shows the new status's place and speed, unmoved)
        if (status == R6_PAD_START) {
            r6_pad_motion(w, e, H("wait"));
            hitbox_clear_all(&e->hit);
        } else if (status == R6_PAD_WAIT) {
            e->situation = SM_GROUND;
            a->speed[0] = a->speed[1] = 0.0F;
            hitbox_clear_all(&e->hit);
            if (a->motion != H("wait") && a->motion != H("bounce")) r6_pad_motion(w, e, H("wait"));
        } else if (status == R6_PAD_FALL) {
            e->situation = SM_AIR;
            a->speed[0] = 0.0F;
            a->speed[1] = -ult_vl(w, e, "param_pad", "speed_y");
            r6_pad_motion(w, e, H("fall"));
        } else {   // BOUND (FALL_HIT: hit_speed_y straight up; else the floor's bound_speed_y and a turn drawn from the weapon stream)
            e->situation = SM_AIR;
            hitbox_clear_all(&e->hit);
            if (a->pkw[5]) {
                a->speed[0] = 0.0F;
                a->speed[1] = ult_vl(w, e, "param_pad", "hit_speed_y");
            } else {
                u32 word = 0;
                (void)ult_game_rand(w, ult_h40("weapon"), &word);   // (BOUND init's sv_math.randf: the turn of the lean, not modelled; the draw is)
                a->speed[0] = 0.0F;
                a->speed[1] = ult_vl(w, e, "param_pad", "bound_speed_y");
            }
        }
        break;
    default: break;
    }
    e->art.life = (f32)a->life;
}

// ArticleModule::shoot: the breath to FLY (from the owner's place of this frame)
static void r6_shoot(World *w, Entity *owner, Entity *e)
{
    (void)owner;
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_BUDDY_PAD && !a->ended && a->status == R6_PAD_START) {   // (the jump's shoot_exist: the pad stays on the floor (WAIT, bounce) or falls from the air (FALL, bounce_air))
        const bool ground = a->pkw[3] != 0;
        set_status(w, e, ground ? R6_PAD_WAIT : R6_PAD_FALL);
        r6_change_motion(w, owner, ULT_BUDDY_ARTICLE_PAD, H(ground ? "bounce" : "bounce_air"));
        return;
    }
    if (a->ended || e->art.kind != ULT_WK_GAMEWATCH_BREATH || a->status != 0) return;
    a->pkw[7] = (s32)w->tick;   // (shot this frame: its place is set again in the collide phase, after the owner's move)
    set_status(w, e, 1);
}

static bool r6_fresh(const World *w, const UltArticle *a) { return a->born == w->tick || (a->pkw[7] != 0 && a->pkw[7] == (s32)w->tick); }

// the script's new boxes: the breath scales their offsets by its model scale (the node's place; the radius is the script's)
static void r6_scale_new(Entity *e)
{
    const f32 k = R6_SCALE(ult_art(e));
    if (e->art.kind != ULT_WK_GAMEWATCH_BREATH || !(k > 0.0F) || k == 1.0F) return;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state != SM_HB_NEW) continue;
        hb->offset = v3(hb->offset.x * k, hb->offset.y * k, hb->offset.z * k);
        hb->offset2 = v3(hb->offset2.x * k, hb->offset2.y * k, hb->offset2.z * k);   // (the radius stays the script's: 3.8 in the records)
    }
}

static void r6_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (r6_fresh(w, a)) {   // (its box stands in the record of its generate or its shoot)
        script_step(w, e, &e->scripts[0], 0.0F, 0.0F);
        r6_scale_new(e);
        if (e->art.kind == ULT_WK_GAMEWATCH_BREATH && a->status == 1) {   // (FLY's loop runs on its first frame: the life and the move frame count down)
            a->life--;
            R6_BREATH_MOVE(a)--;
            e->art.life = (f32)a->life;
        }
        return;
    }
    if (e->art.kind == ULT_WK_GAMEWATCH_BREATH && a->status == 0) { a->frame += a->rate; return; }   // (WAIT: on the owner's mark, no clock of its own)
    if (e->art.kind == ULT_WK_PACKUN_POISONBREATH && a->status == 0) {   // (START: the scale grows; at to_normal_scale_frame the cloud is shot)
        const f32 was = a->frame;
        a->frame += a->rate;
        script_step(w, e, &e->scripts[0], a->rate, was);
        hitbox_tick_records(&e->hit);
        const s32 f = (s32)(w->tick - a->born), n = (s32)ult_vl(w, e, "param_poisonbreath", "to_normal_scale_frame");
        const f32 s0 = ult_vl(w, e, "param_poisonbreath", "start_scale_mul");
        PB_SCALE(a) = s0 + (PB_FULL(a) - s0) / (f32)(n > 0 ? n : 1) * (f32)(f + 1);
        if (f + 1 >= n) {
            PB_FULL(a) = PB_SCALE(a);
            set_status(w, e, 1);
            script_step(w, e, &e->scripts[0], 0.0F, 0.0F);   // (game_shoot's boxes stand in the change's record)
        }
        return;
    }
    if (e->art.kind == ULT_WK_BUDDY_PAD) {
        if (a->pkw[7] == (s32)w->tick) return;   // (the change's own record: frame 0, life as it was)
        const f32 was = a->frame;
        a->frame += a->rate;
        if (R6_MEND(a) > 0.0F && a->frame >= R6_MEND(a)) {   // (bounce / bounce_air end into wait / fall; wait and fall loop)
            if (a->motion == H("bounce")) r6_pad_motion(w, e, H("wait"));
            else if (a->motion == H("bounce_air")) r6_pad_motion(w, e, H("fall"));
            else a->frame -= R6_MEND(a);
        } else {
            script_step(w, e, &e->scripts[0], a->rate, was);
        }
        hitbox_tick_records(&e->hit);
        if (a->status == R6_PAD_WAIT) {
            if (a->life > 0) a->life--;
            e->art.life = (f32)a->life;
            if (a->life <= 0) remove_weapon(w, e);
        }
        return;
    }
    const f32 was = a->frame;
    a->frame += a->rate;
    if (e->art.kind == ULT_WK_BRAVE_TORNADO) a->life--;   // (its exec's count comes before the script, which reads it: the L's last hit at life 2)
    script_step(w, e, &e->scripts[0], a->rate, was);
    r6_scale_new(e);
    hitbox_tick_records(&e->hit);   // (the scripts' rehit rates)
    switch (e->art.kind) {
    case ULT_WK_BRAVE_TORNADO:
        if (a->frame >= 16.0F) a->frame -= 16.0F;   // (the motions loop at 16 frames: special_hi1 back at 0 in sp_brave_r6_woosh 413)
        if (a->status == 1 && a->life == (s32)ult_vl(w, e, "param_tornado", "start_deccel_life_m"))   // (FLY_M: the fall is braked to 0 over the last frames)
            R6_BRAKE(a) = ult_vl(w, e, "param_tornado", "speed_y_m") / ult_vl(w, e, "param_tornado", "start_deccel_life_m");
        break;
    case ULT_WK_PACKUN_POISONBREATH: {   // (SHOOT: the life counts down; over its last frames the scale shrinks)
        a->life--;
        const s32 n = (s32)ult_vl(w, e, "param_poisonbreath", "to_small_scale_start_frame");
        if (a->life <= n && n > 0) PB_SCALE(a) = PB_FULL(a) - (PB_FULL(a) - ult_vl(w, e, "param_poisonbreath", "last_scale")) / (f32)n * (f32)(n - a->life);
        break;
    }
    case ULT_WK_GAMEWATCH_BREATH:
        a->life--;
        if (--R6_BREATH_MOVE(a) <= 0) {
            R6_BREATH_MOVE(a) = (s32)ult_vl(w, e, "param_breath", "move_interval");
            a->pkw[4] = 1;   // (the rise is due in this frame's move)
        }
        break;
    default:
        a->life--;
        break;
    }
    e->art.life = (f32)a->life;
    if (a->life <= 0) remove_weapon(w, e);
}

static void r6_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (r6_fresh(w, a) || a->ended || a->frozen) return;   // (the Hard Knuckle stands in its hit's stop: 8 records at sp_rockman_r6_dair 411 .. 419)
    if (e->art.kind == ULT_WK_GAMEWATCH_BREATH && a->status == 0) return;   // (WAIT: placed in the collide phase)
    switch (e->art.kind) {
    case ULT_WK_ROCKMAN_AIRSHOOTER:
        a->speed[1] += R6_ACCEL(a);
        if (a->speed[1] > R6_LIMIT(a)) a->speed[1] = R6_LIMIT(a);
        break;
    case ULT_WK_ROCKMAN_HARDKNUCKLE:
        if (a->status == R6_STICK) { e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); return; }
        break;
    case ULT_WK_GAMEWATCH_BREATH:
        e->posture.pos_prev = e->posture.pos;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        if (a->pkw[4]) { a->pkw[4] = 0; e->posture.pos.y += a->speed[1]; }   // (Posture.add_pos_2d: a jump, not a speed)
        return;
    case ULT_WK_BUDDY_PAD: {
        if (a->status == R6_PAD_START || a->status == R6_PAD_WAIT || a->pkw[7] == (s32)w->tick) return;   // (START rides him; WAIT stands; the change's record is unmoved)
        a->speed[1] -= ult_vl(w, e, "param_pad", "gravity");
        const f32 lim = ult_vl(w, e, "param_pad", "fall_limit_speed_y");
        if (a->speed[1] < -lim) a->speed[1] = -lim;
        e->posture.pos_prev = e->posture.pos;
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        f32 fy = 0.0F;
        if (a->speed[1] < 0.0F && t3_floor(w, e, 0.0F, &fy)) {
            if (a->status == R6_PAD_BOUND) { remove_weapon(w, e); return; }   // (BOUND's loop: on the floor it goes, in the record of the step: sp_buddy_r6_pad 648)
            e->posture.pos.y = fy;
            set_status(w, e, R6_PAD_BOUND);
        }
        return;
    }
    case ULT_WK_BRAVE_TORNADO:
        if (R6_BRAKE(a) > 0.0F) {
            a->speed[1] += R6_BRAKE(a);
            if (a->speed[1] > 0.0F) a->speed[1] = 0.0F;
        }
        break;
    default: break;
    }
    e->posture.pos_prev = e->posture.pos;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    f32 fy = 0.0F;
    if (e->art.kind == ULT_WK_ROCKMAN_HARDKNUCKLE && a->status == 0 && t3_floor(w, e, 1.0F, &fy)) {   // (the step that ends under the floor: STICK on it)
        e->posture.pos.y = fy;
        set_status(w, e, R6_STICK);
    }
    if (e->art.kind == ULT_WK_ROCKMAN_AIRSHOOTER && t3_floor(w, e, 0.0F, &fy)) remove_weapon(w, e);   // (REGULAR's loop: a ground touch ends it)
    if (e->art.kind == ULT_WK_BRAVE_TORNADO && a->status > 0 && t3_floor(w, e, a->status == 1 ? 2.0F : 3.0F, &fy)) {   // (the M and L stand on the floor, 2 and 3 over it, from the record after
        // the first: sp_brave_pt_hi2 547 (2.01, its fall held), sp_brave_pt_hi 552 (3.01); the S hangs where it was made, 4 over him)
        e->posture.pos.y = fy;   // (its speed stays: the M's records show -1.2 on the floor, sp_brave_pt_hi2 548)
        e->situation = SM_GROUND;
    }
}

static void r6_hit(World *w, Entity *e)
{
    // none of them ends at a hit (the Hard Knuckle's ATTACK_SETOFF_KIND_THRU, the others' multi-hit boxes); the Hard Knuckle stops for its hit's attacker stop, the victim's less one
    // (8 records from the hit's, sp_rockman_r6_dair 411 .. 419), as a needle; the others fly on (no stop in their records)
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_BUDDY_PAD && a->status == R6_PAD_FALL) a->pkw[5] = 1, a->pkw[6] = (s32)w->tick;   // (FALL_HIT: BOUND from the next record, after its stop)
    if (e->art.kind != ULT_WK_ROCKMAN_HARDKNUCKLE && e->art.kind != ULT_WK_BUDDY_PAD && e->art.kind != ULT_WK_INKLING_SPLASH) return;
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) a->hitlag = l->hitstop - 1;
    }
}

// the record it is made (or shot) in: its place is the one after the owner's move; WAIT rides the owner
static void r6_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || a->ended) return;
    const bool held = (e->art.kind == ULT_WK_GAMEWATCH_BREATH || e->art.kind == ULT_WK_BUDDY_PAD) && a->status == 0;
    if (held || (e->art.kind == ULT_WK_BUDDY_PAD || e->art.kind == ULT_WK_PACKUN_POISONBREATH ? a->born == w->tick : r6_fresh(w, a))) r6_owner_place(w, e, own);   // (the poison breath's SHOOT starts where START stood)
    if (held && e->art.kind == ULT_WK_BUDDY_PAD) a->pkw[3] = own->situation == SM_GROUND;   // (START's ground correction: on the floor while he is)
    if (e->art.kind == ULT_WK_BUDDY_PAD) {
        if (a->status == R6_PAD_FALL && a->pkw[5] && a->pkw[6] != (s32)w->tick) set_status(w, e, R6_PAD_BOUND);   // (FALL's loop sees FALL_HIT the record after the hit: sp_buddy_r6_pad 615)
        // the ground pad goes when its fighter, falling back, comes onto it (WAIT's SEARCH; a fit: sp_buddy_r6_pad 475, 0.9 over it, against 2.66 the record before)
        const f32 dx = own->posture.pos.x - e->posture.pos.x, dy = own->posture.pos.y - e->posture.pos.y;
        if (a->status == R6_PAD_WAIT && own->situation == SM_AIR && ult_cext(own)->en[ULT_KE_GRAVITY].speed[1] < 0.0F && dx < 3.5F && dx > -3.5F && dy >= 0.0F && dy < 2.0F)
            remove_weapon(w, e);
    }
}

// the tornado's boxes on its turning joint: (forward, z) of the joint by the motion's frame, read off sp_brave_r6_woosh 397 .. 412 (both uses alike; 4.0 up)
static const f32 kR6TornadoBox[16][2] = {
    { 4.0039F, 3.0F }, { 5.4165F, 2.871F }, { 6.6721F, 2.3666F }, { 7.5903F, 1.305F }, { 8.0141F, -0.0029F }, { 7.5982F, -1.2287F }, { 6.578F, -2.2082F }, { 5.2674F, -2.7947F },
    { 4.0039F, -3.0F }, { 2.607F, -2.8651F }, { 1.2886F, -2.3548F }, { 0.3862F, -1.305F }, { -0.0141F, -0.0029F }, { 0.3862F, 1.3402F }, { 1.2965F, 2.4311F }, { 2.6149F, 2.9003F },
};

// Swoosh's (M) and Kaswoosh's (L) turning joints, (forward, z) of the box at the script's forward offset kR6TornadoBase, read off sp_brave_pt_hi2 546 .. 561 (M) and sp_brave_pt_hi 549 .. 564 (L,
// its even boxes; the odd ones go round opposite, kR6TornadoL1). Each box is at its own height (the script's y: 5 / 16 for the M, 4.5 / 12.5 / 21 for the L's pairs)
static const f32 kR6TornadoM[16][2] = {
    { 2.30F, 3.99F }, { 6.60F, 3.82F }, { 9.78F, 3.15F }, { 11.57F, 1.88F }, { 12.30F, 0.0F }, { 11.86F, -1.76F }, { 10.30F, -2.93F }, { 7.23F, -3.70F },
    { 2.30F, -3.97F }, { -2.44F, -3.79F }, { -5.24F, -3.12F }, { -7.00F, -1.86F }, { -7.70F, 0.0F }, { -7.00F, 1.91F }, { -5.11F, 3.23F }, { -2.02F, 3.86F },
};
static const f32 kR6TornadoL0[16][2] = {
    { -2.29F, 1.91F }, { -0.34F, 3.23F }, { 2.92F, 3.86F }, { 7.39F, 3.99F }, { 11.72F, 3.82F }, { 15.10F, 3.15F }, { 17.09F, 1.88F }, { 17.78F, 0.0F },
    { 17.11F, -1.76F }, { 15.13F, -2.93F }, { 11.87F, -3.70F }, { 7.39F, -3.97F }, { 2.83F, -3.79F }, { -0.47F, -3.12F }, { -2.36F, -1.86F }, { -2.96F, 0.0F },
};
static const f32 kR6TornadoL1[16][2] = {
    { 2.32F, -1.76F }, { 0.34F, -2.93F }, { -2.90F, -3.70F }, { -7.38F, -3.97F }, { -11.92F, -3.79F }, { -15.22F, -3.12F }, { -17.11F, -1.86F }, { -17.70F, 0.0F },
    { -17.04F, 1.91F }, { -15.09F, 3.23F }, { -11.84F, 3.86F }, { -7.38F, 3.99F }, { -3.06F, 3.82F }, { 0.32F, 3.15F }, { 2.30F, 1.88F }, { 2.99F, 0.0F },
};
static const f32 kR6TornadoBase[3] = { 4.0F, 2.3F, 0.0F };

// the tornado's boxes on its turning joint; the others on `top` (the generic place)
static bool r6_place(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_INKLING_SPLASH) {
        // the splash's `top` joint lies on its side: the script's z is the forward line, times the facing (facing left, box 0 at z -7 is at +7: sp_inkling_ground 779)
        const f32 lr = (f32)e->posture.facing;
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            Hitbox *hb = &e->hit.hb[i];
            if (hb->state == SM_HB_OFF) continue;
            hb->pos = hb->pos_prev = v3(e->posture.pos.x + lr * (hb->offset.z + hb->offset.x), e->posture.pos.y + hb->offset.y, 0.0F);
            hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
        }
        return true;
    }
    if (e->art.kind != ULT_WK_BRAVE_TORNADO) return false;
    const f32 lr = (f32)e->posture.facing;
    s32 f = (s32)a->frame;
    f = ((f % 16) + 16) % 16;
    const s32 sz = a->status >= 0 && a->status <= 2 ? a->status : 0;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        const f32 *t = sz == 0 ? kR6TornadoBox[f] : sz == 1 ? kR6TornadoM[f] : (i & 1u) ? kR6TornadoL1[f] : kR6TornadoL0[f];
        const f32 fw = t[0] + (sz == 2 ? 0.0F : hb->offset.z - kR6TornadoBase[sz]);   // (the M's upper box 0.2 further forward: its script's 2.5 against 2.3)
        Vec3 p = v3(e->posture.pos.x + lr * fw, e->posture.pos.y + hb->offset.y, e->posture.pos.z + lr * t[1]);   // (the z turns with the facing too: -3 facing left, sp_brave_pt_hi)
        if (sz == 2 && i == 6) p = v3(e->posture.pos.x, e->posture.pos.y + hb->offset.y, e->posture.pos.z);   // (the L's last hit's box 6 is on `top`, which does not turn: 5 over it, sp_brave_pt_hi 599)
        if (hb->shape == SM_SHAPE_CAPSULE) hb->shape = SM_SHAPE_SPHERE;   // (the tornado's capsule: one point is all the trace shows; claim ult.r6.tornado)
        hb->pos_prev = sz > 0 && hb->state != SM_HB_NEW ? hb->pos : p;   // (the S: no sweep, the records show the box's place twice; the M's and L's sweep from the last record's place)
        hb->pos = p;
        hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
    }
    return true;
}

// ArticleModule::change_status / change_motion from the fighter's statuses (Banjo's jump: WAIT or FALL, bounce or bounce_air)
static bool r6_change_status(World *w, Entity *owner, s32 article_id, s32 status)
{
    if (article_id != ULT_BUDDY_ARTICLE_PAD || strcmp(ult_char(w, owner)->base.name, "buddy")) return false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_BUDDY_PAD && !ult_art(e)->ended && world_entity(w, e->art.spawner) == owner && ult_art(e)->status != status) set_status(w, e, status);
    }
    return true;
}

static bool r6_change_motion(World *w, Entity *owner, s32 article_id, u64 motion)
{
    if (article_id != ULT_BUDDY_ARTICLE_PAD || strcmp(ult_char(w, owner)->base.name, "buddy")) return false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_BUDDY_PAD && !ult_art(e)->ended && world_entity(w, e->art.spawner) == owner && ult_art(e)->motion != motion) {
            const bool keep = ult_art(e)->status == R6_PAD_FALL;   // (FALL's game_fall box stays through bounce_air: its script has no box of its own; sp_buddy_r6_pad 599)
            if (keep) { ult_art(e)->motion = motion; ult_art(e)->frame = 0.0F; f32 len = 0.0F; R6_MEND(ult_art(e)) = ult_wpath_motion(ult_char(w, e), H("pad"), motion, NULL, NULL, &len) ? len : 0.0F; }
            else r6_pad_motion(w, e, motion);
        }
    }
    return true;
}
