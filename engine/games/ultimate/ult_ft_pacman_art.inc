// ult_ft_pacman_art.inc — Pac-Man's Power Pellet (WEAPON_KIND_PACMAN_ESA 0x13E, article 0 of his side special) (research/ultimate/status_interpreter.md section 48e).
// Included by ult_article.c after ult_ft_peach_art.inc.
//
// ref: lua2cpp_pacman SPECIAL_S (main +0xec40: the work floats ESA_POS_* and the flags are cleared), SPECIAL_S_MOVE (main +0x10280; its sub status fn_286a0 steers Pac-Man at TOP_ESA_POS_X / _Y, the
// pellet's place the article writes into his work, and when he is within 6 of it sends the msc event 0x29c7b4395f; the status exec then takes SPECIAL_S_DASH once the flag
// IW_FLAG_SPECIAL_S_DAMAGE_POWERESA is up). Read off sp_pacman_pellet and sp_pacman_air (claims ult.pacman.pellet-*):
//  - made at the status frame 4 of SPECIAL_S, param_special_s offset_x (8.0; 8.372 out of a run) in front of Pac-Man and about offset_y (6.0) up, riding
//    him (state 0) until the status changes to SPECIAL_S_LOOP;
//  - state 1 flies at 1.0 a tick (anim frame = the updates since the LOOP started), its heading turned by the stick (pel_steer), until the dot after his chase began (pel_act);
//    state 2 holds the place until Pac-Man eats it;
//  - in the air it is 5.604 over him while it rides and 6.215 over him through the LOOP (it falls with him, sp_pacman_air 554 .. 565) and keeps its height from the CHANGE on;
//  - the pellet's place is the target Pac-Man steers at: it is written into his work floats TOP_ESA_POS_X / _Y at every update.
// The follower item (kind 141, a 3-unit sphere that rides the pellet and falls on its own) is not modelled (divergence ult.pacman.pellet).

#define PEL_LIFE 20
#define PEL_STOP(a) ((a)->pkw[0])    // ESA_IW_FLAG_STOP: Pac-Man has started to chase it; it stops at its next dot (the trace's lifetime stays 0)
#define PEL_PUT(a) ((a)->pkw[1])     // ESA_SW_FLAG_PUT_ESA: a dot is due this update
#define PEL_RIDE_X_GROUND 8.0F
#define PEL_RIDE_X_RUN 0.372F   // (out of a run or a dash the start pose leans 0.372 further: sp_pacman_pellet 335 .. 337 against sp_pacman_pellet_away 347)
#define PEL_RIDE_X_AIR 8.005F
#define PEL_RIDE_Y_GROUND 6.0F
#define PEL_RIDE_Y_AIR 5.604F
#define PEL_LOOP_Y_AIR 6.215F
#define PEL_PREV_X(a) ((a)->pkw[3])   // (f32 bits) the place of the last dot put (ESA_IW_FLOAT_PREV_POS_X / _Y), on the flight's own path (PEL_PATH_*)
#define PEL_PREV_Y(a) ((a)->pkw[4])
#define PEL_ANGLE(a) ((a)->pkw[5])    // (f32 bits) its heading in degrees (ESA_IW_FLOAT_ANGLE: 0 right, 180 left)
#define PEL_PATH_X(a) ((a)->pkw[6])   // (f32 bits) its own steps' sum since the LOOP: the place the dots are measured on (in the air it also falls with him, which the
#define PEL_PATH_Y(a) ((a)->pkw[7])   // game's distance does not see: the dots of sp_pacman_air are 5 of travel apart)
static f32 pel_getf(const s32 *p) { f32 f; memcpy(&f, p, sizeof f); return f; }
static void pel_setf(s32 *p, f32 f) { memcpy(p, &f, sizeof f); }

static bool pel_kind(s32 kind) { return kind == ULT_WK_PACMAN_ESA; }

// the owner's work: the pellet's place for his steering
static void pel_tell(World *w, Entity *e)
{
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    bool ok = false;
    u32 ix = ult_lua_cval("FIGHTER_PACMAN_STATUS_SPECIAL_S_WORK_FLOAT_TOP_ESA_POS_X", &ok);
    if (!ok) return;
    u32 iy = ult_lua_cval("FIGHTER_PACMAN_STATUS_SPECIAL_S_WORK_FLOAT_TOP_ESA_POS_Y", &ok);
    if (!ok) return;
    (void)ult_wk_set_float(ult_cext(own), ix, e->posture.pos.x);
    (void)ult_wk_set_float(ult_cext(own), iy, e->posture.pos.y);
}

// where it rides: in front of and over the owner of this record
static Vec3 pel_ride(const UltArticle *a, const Entity *own)
{
    f32 lr = (f32)own->posture.facing;
    s32 pv = ult_cext(own)->prev_status;
    f32 dx = a->air ? PEL_RIDE_X_AIR : PEL_RIDE_X_GROUND + ((pv == UST_DASH || pv == UST_RUN || pv == UST_RUN_BRAKE) ? PEL_RIDE_X_RUN : 0.0F);
    return v3(own->posture.pos.x + lr * dx, own->posture.pos.y + (a->air ? PEL_RIDE_Y_AIR : PEL_RIDE_Y_GROUND), 0.0F);
}

static void pel_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->air = owner->situation != SM_GROUND;
    e->situation = SM_AIR;
    e->posture.pos = e->posture.pos_prev = pel_ride(a, owner);
    a->init_life = PEL_LIFE;
    a->life = 0;
    e->art.life = 0.0F;
    PEL_STOP(a) = PEL_PUT(a) = 0;
    a->speed[0] = a->speed[1] = 0.0F;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    set_status(w, e, 0);
    pel_tell(w, e);
}

// The chain of dots (claim ult.pacman.pellet-dots): while the pellet flies the game puts a dot every param_esa put_esa_distance x 10 units of its travel (0.5 -> 5) as an effect handle
// and a place relative to the fighter. The put is a message that arrives a record after the pellet's check: the dot sits at the pellet's place of that next record (one step on, the
// speed is 1.0), and a fighter already in MOVE ignores it (sp_pacman_air: the pellet is at 59.1 on the record before MOVE, so only the dots at 50.1 and 55.1 exist and the third
// target is the pellet). The height is the pellet's own over him (6.215 in the air; on the floor the dots are level with the steering origin, offset_y x scale: the heading stays 0).
// SPECIAL_S_MOVE turns them into places and steers through them in turn (the lifted fn_286a0 does that from the work ints / floats: valid handles are the ones not equal to
// EFFECT_INVALID). The handles are 1000 + i; the dots are effects, not objects (each drawn as one, below).
#define PEL_DOT_GAP 5.0F
static void pel_dots(World *w, Entity *e, Entity *own)
{
    UltArticle *a = ult_art(e);
    bool ok = false;
    u32 mv = ult_lua_cval("FIGHTER_PACMAN_STATUS_KIND_SPECIAL_S_MOVE", &ok);
    if (!ok || ((u32)ult_cext(own)->status == mv && ult_cext(own)->status_frame > 0)) return;
    u32 num_id = ult_lua_cval("FIGHTER_PACMAN_SPECIAL_S_PUT_ESA_NUM", &ok);
    if (!ok) num_id = 10;   // (the constant has no value in the const table; the handles run HANDLE0 .. 9)
    u32 h0 = ult_lua_cval("FIGHTER_PACMAN_INSTANCE_WORK_ID_INT_SPECIAL_S_EFFECT_HANDLE0", &ok);
    if (!ok) return;
    u32 fx0 = ult_lua_cval("FIGHTER_PACMAN_STATUS_SPECIAL_S_WORK_FLOAT_ESA_POS_X0", &ok);
    if (!ok) return;
    u32 fy0 = ult_lua_cval("FIGHTER_PACMAN_STATUS_SPECIAL_S_WORK_FLOAT_ESA_POS_Y0", &ok);
    if (!ok) return;
    if (a->pkw[2] < (s32)num_id && PEL_PUT(a)) {   // (pel_act's check)
        s32 i = a->pkw[2]++;
        UltExt *ox = ult_ext(own);
        (void)ult_wk_set_int(ox, h0 + (u32)i, 1000 + i);
        {   // the dot itself: PACMAN_POWER_ESA (set P_PacmanPowerEsa, one billboard "esa1"; Tier 3 from its name and Smash 4's same dot, claim ult.pacman.pellet-dots),
            // asked at the pellet's place for Pac-Man with his handle 1000 + i, which his status code moves (MA_MSC_EFFECT_SET_POS, lua2cpp_pacman fn_bb50) and
            // removes as he eats it (MA_MSC_EFFECT_REMOVE, SPECIAL_S_MOVE). Playtest 2026-12-23 (no dot trail). No rotation (a billboard), no sound of its own
            u32 ev[UFX_NARGS + 1];
            memset(ev, 0, sizeof ev);
            const u64 eff = ult_hash40("pacman_power_esa");
            ev[0] = UFX_REQ | (UFX_F_WORLD | UFX_F_TAG) << 8;
            ev[1] = (u32)eff, ev[2] = (u32)(eff >> 32) & 0xFF;
            const f32 one = 1.0F;
            memcpy(&ev[5], &e->posture.pos.x, 4), memcpy(&ev[6], &e->posture.pos.y, 4), memcpy(&ev[7], &e->posture.pos.z, 4), memcpy(&ev[11], &one, 4);
            ev[UFX_NARGS] = (u32)(1000 + i);
            sim_emit(w, own, ULT_EV_FX, ev, UFX_NARGS + 1);
        }
        bool absolute = (u32)ult_cext(own)->status == mv;   // (the first record of MOVE has turned the earlier dots into places already: this one arrives as one)
        (void)ult_wk_set_float(ox, fx0 + (u32)i, e->posture.pos.x - (absolute ? 0.0F : own->posture.pos.x));
        (void)ult_wk_set_float(ox, fy0 + (u32)i, e->posture.pos.y - (absolute ? 0.0F : own->posture.pos.y));
    }
}

static void pel_status(World *w, Entity *e, s32 status)
{
    (void)w;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing;
    if (status == 1) {
        a->pkw[2] = 0;
        PEL_STOP(a) = PEL_PUT(a) = 0;
        pel_setf(&PEL_PREV_X(a), 0.0F), pel_setf(&PEL_PREV_Y(a), 0.0F), pel_setf(&PEL_PATH_X(a), 0.0F), pel_setf(&PEL_PATH_Y(a), 0.0F);
        pel_setf(&PEL_ANGLE(a), lr < 0.0F ? 180.0F : 0.0F);
        a->speed[0] = lr * 1.0F;
        a->speed[1] = 0.0F;
        a->frame = 0.0F;
    } else if (status == 2) {
        a->speed[0] = a->speed[1] = 0.0F;
    }
}

// The heading follows the owner's stick while it flies (lua2cpp_pacman pacman_esa fn_33a50, SHOOT's sub status, every update before the step): with the stick off
// centre it turns toward the stick by param_esa add_angle (8) degrees, or by the angle between them x add_angle / 45 once that is under 45, the side by the
// cross product (none: clockwise); with the stick at rest it keeps its heading. The speed keeps its length (1.0). Eden sp_pacman_pellet_back (stick behind:
// 172, 164 .. 44, then 36.178 = 44 - 44 x 8 / 45) and sp_pacman_pellet_steer (up, then behind). Claim ult.pacman.pellet-heading; playtest 2026-12-23 ("doesn't let
// him return"). The game's wall and floor rules of the same function (a touch turns the flight along the surface) are not ported (divergence ult.pacman.pellet)
static void pel_steer(World *w, Entity *e, Entity *own)
{
    UltArticle *a = ult_art(e);
    const f32 sx = ult_cext(own)->pad.stick[0], sy = ult_cext(own)->pad.stick[1];
    f32 len = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]), vx = a->speed[0];
    if (len < 1e-5F) len = 1.0F, vx = (f32)e->posture.facing;
    f32 ang = pel_getf(&PEL_ANGLE(a));
    if (sx != 0.0F || sy != 0.0F) {
        const f32 add = ult_vl(w, own, "param_esa", "add_angle");
        const f32 sl = sm_sqrtf(sx * sx + sy * sy), vl = sm_sqrtf(vx * vx + a->speed[1] * a->speed[1]);
        const f32 s0 = sx / sl, s1 = sy / sl, v0 = vl > 0.0F ? vx / vl : 0.0F, v1 = vl > 0.0F ? a->speed[1] / vl : 0.0F;
        const f32 dot = v0 * s0 + v1 * s1, cross = v0 * s1 - v1 * s0;
        f32 diff = 180.0F;
        if (dot >= 1.0F) diff = 0.0F;
        else if (dot > -1.0F) {
            diff = (ult_atan2(s1, s0) - ult_atan2(v1, v0)) * (180.0F / ULT_PI);
            if (diff < 0.0F) diff = -diff;
        }
        const f32 turn = diff < 45.0F ? diff / (45.0F / add) : add;
        ang = cross <= 0.0F ? ang - turn : ang + turn;
    }
    if (ang < -360.0F) ang += 360.0F;
    if (ang > 360.0F) ang -= 360.0F;
    f32 sn, cs;
    ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
    a->speed[0] = len * cs, a->speed[1] = len * sn;
    pel_setf(&PEL_ANGLE(a), ang);
}

static void pel_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == 1) {
        Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER) return;
        a->frame += a->rate;
        // the dots and the stop (fn_33a50, before the step): once the path since the last dot is put_esa_distance x 10 x scale (5) or more, a dot is due, or, when
        // Pac-Man has started to chase it, it stops there (ESA_S_WAIT). So the flight's length is the dots': 20 for a tap (MOVE at 354, the dot at 20), 35 for the
        // full charge, 18 on the curve of sp_pacman_pellet_back (its third dot). Claim ult.pacman.pellet-reach
        const f32 sc = own->posture.scale > 0.0F ? own->posture.scale : 1.0F, gap = ult_vl(w, own, "param_esa", "put_esa_distance") * (10.0F * sc);
        const f32 dx = pel_getf(&PEL_PATH_X(a)) - pel_getf(&PEL_PREV_X(a)), dy = pel_getf(&PEL_PATH_Y(a)) - pel_getf(&PEL_PREV_Y(a));
        PEL_PUT(a) = 0;
        if (!(gap > sm_sqrtf(dx * dx + dy * dy))) {
            if (PEL_STOP(a)) { PEL_PUT(a) = 2; return; }   // (the WAIT the code changes to takes this update's step still, unsteered: pel_collide)
            PEL_PUT(a) = 1;
            PEL_PREV_X(a) = PEL_PATH_X(a), PEL_PREV_Y(a) = PEL_PATH_Y(a);
        }
        pel_steer(w, e, own);
    } else if (a->status == 0) {
        a->frame += a->rate;   // (the model plays from the record of the generate: 0, 1, 2 on the ticks it rides)
    } else if (!ult_cext(world_entity(w, e->art.spawner))->stopped) {
        a->frame += a->rate;   // (the model goes on once the owner's hit stop is over)
    }
}

static void pel_move(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    pel_setf(&PEL_PATH_X(a), pel_getf(&PEL_PATH_X(a)) + a->speed[0]), pel_setf(&PEL_PATH_Y(a), pel_getf(&PEL_PATH_Y(a)) + a->speed[1]);
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

// The pellet lives while Pac-Man is in the side special's own statuses; any other (a hit, a grab, a KO) takes it away in that record: Fox's jab on Pac-Man in
// SPECIAL_S_LOOP, sp_pacman_pellet_cut 319 (DAMAGE): the pellet and its follower are gone in that record. The rule is in the C++ the pellet's WAIT main calls
// (msc events 0x207750f2b7 / 0x195e562e30), not read. Before it a pellet whose move was cut hung there for the match (the fuzzer's obj_long_lived 318).
// Claim ult.pacman.pellet-cut
static bool pel_owner_on(const Entity *own)
{
    static const char *const kSt[] = { "FIGHTER_STATUS_KIND_SPECIAL_S", "FIGHTER_PACMAN_STATUS_KIND_SPECIAL_S_LOOP", "FIGHTER_PACMAN_STATUS_KIND_SPECIAL_S_CHANGE",
                                       "FIGHTER_PACMAN_STATUS_KIND_SPECIAL_S_MOVE", "FIGHTER_PACMAN_STATUS_KIND_SPECIAL_S_DASH" };
    u32 st = (u32)ult_cext(own)->status;
    for (u32 i = 0; i < sizeof kSt / sizeof kSt[0]; i++) {
        bool ok = false;
        u32 v = ult_lua_cval(kSt[i], &ok);
        if (!ok || v == st) return true;   // (a name without a value keeps the old rule: never removed here)
    }
    return false;
}

static void pel_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return; }
    bool ok = false;
    if (!pel_owner_on(own)) { remove_weapon(w, e); return; }
    if (a->status == 0) {
        u32 st = ult_lua_cval("FIGHTER_STATUS_KIND_SPECIAL_S", &ok);
        if (ok && (u32)ult_cext(own)->status != st) {   // (SPECIAL_S_LOOP: it leaves his hand)
            set_status(w, e, 1);
        } else {
            e->posture.pos_prev = e->posture.pos;
            e->posture.pos = pel_ride(a, own);
        }
    }
    if (a->status == 1) {
        u32 lp = ult_lua_cval("FIGHTER_PACMAN_STATUS_KIND_SPECIAL_S_LOOP", &ok);
        bool in_loop = ok && (u32)ult_cext(own)->status == lp;
        if (PEL_PUT(a) == 2) { set_status(w, e, 2); PEL_PUT(a) = 0; }
        if (in_loop && a->air) e->posture.pos.y = own->posture.pos.y + PEL_LOOP_Y_AIR + pel_getf(&PEL_PATH_Y(a));   // (it falls with him while he charges)
        u32 mv = ult_lua_cval("FIGHTER_PACMAN_STATUS_KIND_SPECIAL_S_MOVE", &ok);
        if (ok && (u32)ult_cext(own)->status == mv) PEL_STOP(a) = 1;   // (the chase has started: from the next update it stops at its next dot)
    }
    if (a->status == 1) pel_dots(w, e, own);
    pel_tell(w, e);
}

// the msc event 0x29c7b4395f of SPECIAL_S_MOVE's steering: Pac-Man has reached the pellet; it is gone and the dash is next (claim ult.pacman.pellet-eat)
void ult_article_pacman_eat(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && pel_kind(o->art.kind) && world_entity(w, o->art.spawner) == owner && !ult_art(o)->ended) remove_weapon(w, o);
    }
    bool ok = false;
    u32 id = ult_lua_cval("FIGHTER_PACMAN_INSTANCE_WORK_ID_FLAG_SPECIAL_S_DAMAGE_POWERESA", &ok);
    if (ok) (void)ult_wk_set_flag(ult_cext(owner), id, true);
}
