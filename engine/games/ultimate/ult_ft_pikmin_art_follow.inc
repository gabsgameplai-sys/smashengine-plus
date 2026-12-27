// ult_ft_pikmin_art_follow.inc — Olimar's Pikmin queue follows him (claims ult.pikmin.follow-model, ult.pikmin.follow-start; research/ultimate/status_interpreter.md section 55e).
// Included by ult_article.c after ult_ft_pikmin_art_chain.inc.
//
// ref: lua2cpp_pikmin pikmin_pikmin WAIT 0 / GROUND_FOLLOW 6 read the troop manager's target (IW_FLOAT_TARGET_X, a C++ line of Olimar's trail that is not lifted): the rule below is the measured
// one (sp_pikmin_follow_walk, 300 .. 372: the front Pikmin's place to 0.017 over the whole walk), a fit and not the manager's code.
//   * target: the front Pikmin follows Olimar's place 2.4286 records back, the others the Pikmin in front 3 records back (param_pikmin owner_follow_frame / each_other_follow_frame, 3), 5 behind
//     the way he faces (line_offset);
//   * start: the front one leaves WAIT when it is more than dist_follow_distance (3) from the place 5 behind him (two records later it is in GROUND_FOLLOW); the others start a fixed number of
//     records after the one in front (3, or 5 when the two stood 4.1 apart as at the entrance);
//   * move: speed 0, then follow_walk_speed_accel (0.1) more each record (a run starts at follow_dash_speed 1.95), until the step to the target is smaller; from then on the distance to the
//     target is 0.3 of the record before;
//   * stop: the front one when he has stood still for two records and it is within 0.05 of its target, the others three records after the one in front.
// Per Pikmin: path_hist[20 + tick % 8][0] its place at the end of each record, [..][1] Olimar's; [28][0] the tick it first had a record; [29][0] the tick it began GROUND_FOLLOW, [29][1] the tick
// it stopped; pkf[0] the distance to its target after its last step, pkf[1] the start countdown, pkf[2] this model's GROUND_FOLLOW (the returning Pikmin keep the fit of w34a).

#define OLM_HR 20
#define OLM_FRAC 0.5714F
static f32 *olm_hist(const Entity *e, s32 tick, s32 col) { return &((UltArticle *)ult_cart(e))->path_hist[OLM_HR + (tick & 7)][col]; }

// the queue member of a rank (olm_rank counts the party: waiting, walking, turning, in the air)
static Entity *olm_by_rank(World *w, Entity *owner, s32 rank)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (olm_in_party(o) && world_entity(w, o->art.spawner) == owner && olm_rank(w, o) == rank) return o;
    }
    return NULL;
}

// records of the places: written at the start of each record (the place entering it is the end of the one before)
static void olm_record(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    s32 t = (s32)w->tick;
    if (a->path_hist[28][1] != 7.0F) {   // (first record: fill all, so a reader finds this place for the records before it was born)
        for (s32 k = 0; k < 8; k++) {
            a->path_hist[OLM_HR + k][0] = e->posture.pos.x;
            a->path_hist[OLM_HR + k][1] = own ? own->posture.pos.x : e->posture.pos.x;
        }
        a->path_hist[28][1] = 7.0F;
        a->path_hist[29][0] = a->path_hist[29][1] = -1000.0F;
    }
    *olm_hist(e, t - 1, 0) = e->posture.pos.x;
    *olm_hist(e, t, 1) = own ? own->posture.pos.x : e->posture.pos.x;
}

// Olimar's place n records ago and the target of a Pikmin of the queue, 5 behind the way he faces
static f32 olm_target(World *w, Entity *e, Entity *own, s32 rank)
{
    s32 t = (s32)w->tick;
    f32 d = -(f32)own->posture.facing * 5.0F;   // (the facing of the record before: the turn is seen a record late, sp_pikmin_follow_walk 421)
    if (rank == 0) {
        f32 o3 = *olm_hist(e, t - 2, 1), o2 = *olm_hist(e, t - 1, 1);
        return o3 + 0.5714F * (o2 - o3) + d;
    }
    Entity *lead = olm_by_rank(w, own, rank - 1);
    if (!lead) return e->posture.pos.x + d;
    f32 l3 = *olm_hist(lead, t - 3, 0), l2 = *olm_hist(lead, t - 2, 0);
    return l3 + OLM_FRAC * (l2 - l3) + d;
}

static bool olm_follow_ok(World *w, Entity *e, Entity *own)
{
    return own && own->situation == SM_GROUND && e->situation == SM_GROUND && ult_cext(own)->status != 0x40 && !olc_state(ult_art(e)->status);
}

// the state changes of a Pikmin standing in the queue or following him (the record's first half)
static void olm_queue_decide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    olm_record(w, e);
    if (!own || !olm_follow_ok(w, e, own)) return;
    s32 t = (s32)w->tick, rank = olm_rank(w, e);
    f32 x = e->posture.pos.x, ox = own->posture.pos.x;
    if (a->status == ULT_PK_WAIT) {
        if (a->pkf[1] > 0.0F) {   // (decided two records ago)
            a->pkf[1] -= 1.0F;
            if (a->pkf[1] <= 0.0F) goto begin;
            return;
        }
        if (rank == 0) {
            // (it sets out at once only facing the way it goes; one facing the other way first turns round, TURN_WAIT then TURN, which the sim leaves to the old queue: sp_pikmin_purple_hit 944)
            // (w40e, claim ult.pikmin.follow-idle: a front Pikmin left out of place by a throw does not set out while he stands in WAIT or is in the Chain / Throw: sp_pikmin_grab_bfront 342 .. 541, 4.9 away)
            if (ult_cext(own)->status == 0 || ult_cext(own)->status == ULT_PIKMIN_SPECIAL_S_STATUS || own->sm.frame < 2) return;   // (and the record he sets out in: the dash at 541 sets them out at 544, sp_pikmin_grab_bfront)
            f32 tg0 = olm_target(w, e, own, 0);
            if (sm_absf(x - (ox - (f32)own->posture.facing * 5.0F)) > ult_vl(w, own, "param_pikmin", "dist_follow_distance") && (tg0 >= x) == (e->posture.facing > 0)) a->pkf[1] = 1.0F;   // (the sim's tick runs a record ahead of the trace's: the state shows two records after the decision)
            return;
        }
        {
            Entity *lead = olm_by_rank(w, own, rank - 1);
            if (!lead) return;
            UltArticle *la = ult_art(lead);
            if (lead->art.id == e->art.id || ult_cart(lead)->status != ULT_PK_FOLLOW || la->pkf[2] < 0.5F) return;
            f32 gap = sm_absf(x - *olm_hist(lead, (s32)la->path_hist[29][0] - 1, 0));   // (its place at rest, before the one in front began)
            s32 dly = gap < 4.5F ? 5 : 3;   // (the entrance's places 4.1 apart start five records after the one in front, the 5.0 apart three: sp_pikmin_follow_walk 317 / 427)
            if (t - (s32)la->path_hist[29][0] == dly) goto begin;
        }
        return;
    begin:
        a->pkf[1] = 0.0F;
        {   // a run starts at follow_dash_speed
            bool run = sm_absf(ox - *olm_hist(e, t - 1, 1)) > 1.0F && ult_cext(own)->status != 7;   // (state 7, the dash out of a turn, sets them out from rest: sp_pikmin_grab_yfront 447, sp_pikmin_grab_bfront 544; the dash 3 and the run 4 at follow_dash_speed: sp_pikmin_grab_dash 345)
            f32 tg = olm_target(w, e, own, rank);
            set_status(w, e, ULT_PK_FOLLOW);
            ult_art(e)->frame -= ult_art(e)->rate;   // (the record's own step follows: the clip shows frame 0 first, w40e)
            e->posture.facing = (rank == 0 ? tg : olm_by_rank(w, own, rank - 1)->posture.pos.x) >= x ? 1 : -1;   // (it sets out toward the one in front, whatever side its target is on: sp_pikmin_follow_walk 318)
            a->pkf[2] = 1.0F;
            a->pkf[0] = x - tg;
            a->pkf[3] = run ? 1.0F : 0.0F;
            a->path_hist[29][0] = (f32)t;
        }
        return;
    }
    if (a->status == ULT_PK_FOLLOW && a->pkf[2] > 0.5F) {
        bool stop = false;
        if (a->pkw[4] > 2 && (olm_target(w, e, own, rank) - x) * (f32)e->posture.facing < -0.5F) {   // (the target is behind it now: it turns round, 8 records, and sets out again; sp_pikmin_follow_walk 440 / 448)
            set_status(w, e, ULT_PK_TURN);
            a->frame -= a->rate;
            a->path_hist[30][0] = 1.0F;
            return;
        }
        if (rank == 0) {
            stop = sm_absf(ox - *olm_hist(e, t - 2, 1)) < 1e-4F && sm_absf(a->pkf[0]) < 0.05F && a->pkw[4] > 2;
        } else {
            Entity *lead = olm_by_rank(w, own, rank - 1);
            stop = !lead || (ult_cart(lead)->status == ULT_PK_WAIT && t - (s32)ult_cart(lead)->path_hist[29][1] >= 3 && a->pkw[4] > 2 && sm_absf(a->pkf[0]) < 0.25F);
        }
        if (stop) {
            set_status(w, e, ULT_PK_WAIT);
            a->frame -= a->rate;
            a->path_hist[29][1] = (f32)t;
            a->pkf[2] = 0.0F;
        }
    }
}

// the end of the turn the queue's follow made: it sets out again from rest toward the one in front
static void olm_follow_resume(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (!own) return;
    s32 rank = olm_rank(w, e);
    f32 tg = olm_target(w, e, own, rank);
    set_status(w, e, ULT_PK_FOLLOW);
    e->posture.facing = tg >= e->posture.pos.x ? 1 : -1;
    a->pkf[2] = 1.0F;
    a->pkf[0] = e->posture.pos.x - tg;
    a->pkf[3] = 0.0F;
    a->path_hist[30][0] = 1.0F;
}

// GROUND_FOLLOW's step (the record's second half)
static void olm_follow_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (!own) return;
    s32 rank = olm_rank(w, e);
    f32 x = e->posture.pos.x, tg = olm_target(w, e, own, rank), fr = a->pkw[4] > 1 ? (f32)(a->pkw[4] - 1) : 0.0F;   // (the record the status begins in counts one already)
    f32 accel = olm_ptc(w, e, "follow_walk_speed_accel"), cap = olm_ptc(w, e, "follow_walk_speed_stable");
    f32 ramp = (a->pkf[3] > 0.5F ? olm_ptc(w, e, "follow_dash_speed") : 0.0F) + accel * fr;
    if (ramp > cap) ramp = cap;
    f32 dir = (f32)e->posture.facing, x_exp = tg + 0.3F * a->pkf[0], step_exp = x_exp - x, nx;
    if (fr <= 0.0F) nx = x;
    else if (sm_absf(step_exp) <= ramp && (tg - x) * dir > 0.0F) nx = x_exp;   // (the decay starts once the target is ahead of it)
    else nx = x + dir * ramp;
    a->speed[0] = nx - x;
    e->posture.pos.x = nx;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
    a->pkf[0] = nx - tg;
}

// ---------------------------------------------------------------------------------------------------------------------------------------------------------------------
// PB-U-OLIMAR (2026-12-05): the queue's jump and air follow, and the wait clips (claims ult.pikmin.air-follow, ult.pikmin.wait-clips; a fit of the recorded Switch traces,
// not the troop manager's C++, which is not lifted).
//   * jump: while Olimar is in the air, a Pikmin of the queue standing or walking on the floor leaves it in JUMP (12): the front one two records after he left the floor, each
//     one behind three records after the one in front (sp_pikmin_follow_jump 304 .. 312). The first record stands; then it rises at param_pikmin_particular jump_speed (2.6)
//     less gravity_accel (0.07) a record and closes in on its air target at follow_walk_speed_accel (0.1) more a record, for 12 records (306 .. 318);
//   * air follow: AIR_FOLLOW (8) puts it on its air target: the front one on Olimar's place two records back, each one behind on the place of the one in front three records
//     back (sp_pikmin_follow_jump 320 .. 362: 1e-3 once settled; the first record goes half way). In the air the queue closes up on him: no line offset;
//   * landing: on the floor it walks back to its queue place by the ground follow of wave 39e, turning round first when the place is behind it (366: TURN, then GROUND_FOLLOW);
//   * wait clips: a Pikmin's first wait is wait2 (120 records, every recording's entrance), then each clip that ends draws the next: wait1 (50) most of the time, wait2 (120),
//     wait3 (100) or wait4 (100) otherwise. The game's draw is the RNG oracle; ours is a hash of the Pikmin's id and the tick (the sim's random stream is not touched).
// Per Pikmin: path_hist[31 + tick % 8][0] its y at the end of each record, [..][1] Olimar's (the x are olm_record's); [18][0] the tick Olimar was first seen in the air
// (front one), [18][1] the tick it began its jump; [19][0] 1 once it has waited, [19][1] 7 once the y records are filled (rows 1 .. 8 are olm_boxes').

#define OLM_HY 31
static f32 *olm_hist_y(const Entity *e, s32 tick, s32 col) { return &((UltArticle *)ult_cart(e))->path_hist[OLM_HY + (tick & 7)][col]; }

static bool olm_air_state(s32 st) { return st == ULT_PK_JUMP || st == ULT_PK_AIR_FOLLOW; }

static void olm_record_y(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    s32 t = (s32)w->tick;
    if (a->path_hist[19][1] != 7.0F) {   // (first record: fill all)
        for (s32 k = 0; k < 8; k++) {
            a->path_hist[OLM_HY + k][0] = e->posture.pos.y;
            a->path_hist[OLM_HY + k][1] = own ? own->posture.pos.y : e->posture.pos.y;
        }
        a->path_hist[19][1] = 7.0F;
    }
    *olm_hist_y(e, t - 1, 0) = e->posture.pos.y;
    *olm_hist_y(e, t, 1) = own ? own->posture.pos.y : e->posture.pos.y;
}

// the air target: Olimar's place two records back for the front one, the place of the one in front three records back for the others
static Vec2 olm_air_target(World *w, Entity *e, Entity *own, s32 rank)
{
    s32 t = (s32)w->tick;
    if (rank > 0) {
        Entity *lead = olm_by_rank(w, own, rank - 1);
        if (lead && (olm_air_state(ult_cart(lead)->status) || lead->situation == SM_AIR)) return (Vec2){ *olm_hist(lead, t - 3, 0), *olm_hist_y(lead, t - 3, 0) };
    }
    return (Vec2){ *olm_hist(e, t - 1, 1), *olm_hist_y(e, t - 1, 1) };
}

// whether Olimar's air time takes the queue along (not his up special's: the winged Pikmin carry him, ult_pikmin_status_entered; not his death or entrance)
static bool olm_owner_air(const Entity *own)
{
    if (own->situation != SM_AIR) return false;
    s32 st = ult_cext(own)->status;
    return st != 478 && st != UST_DEAD && st != UST_STANDBY && st != UST_REBIRTH && st != UST_ENTRY;
}

// the wait clip a Pikmin draws (a hash of its id and the tick: no draw from the sim's random stream)
static u64 olm_wait_clip(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->path_hist[19][0] < 0.5F) { a->path_hist[19][0] = 1.0F; return 0x5cac84679ULL; }   // wait2: the first wait
    u32 h = (e->art.id * 2654435761u) ^ ((u32)w->tick * 40503u);
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    u32 r = h % 100u;
    return r < 58u ? 0x553c117c3ULL : r < 72u ? 0x5cac84679ULL : r < 86u ? 0x5bdcf76efULL : 0x523abe34cULL;   // wait1, wait2, wait3, wait4 (the clips started in sp_pikmin_follow_walk / _jump / _hit)
}

static f32 olm_wait_len(u64 motion) { return motion == 0x5cac84679ULL ? 120.0F : motion == 0x5bdcf76efULL || motion == 0x523abe34cULL ? 100.0F : 50.0F; }

// the record's first half for the queue's air follow: the jump's start (from the floor) and its landing hand-over
static void olm_air_decide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    olm_record(w, e);
    olm_record_y(w, e);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    s32 t = (s32)w->tick, rank = olm_rank(w, e);
    bool air = olm_owner_air(own);
    if (rank == 0) {
        if (!air) a->path_hist[18][0] = 0.0F;
        else if (a->path_hist[18][0] <= 0.0F) a->path_hist[18][0] = (f32)t;
    }
    if (olm_air_state(a->status) || e->situation != SM_GROUND || !air) return;
    if (a->status != ULT_PK_WAIT && a->status != ULT_PK_FOLLOW && a->status != ULT_PK_TURN) return;
    bool go;
    if (rank == 0) go = t - (s32)a->path_hist[18][0] >= 2;
    else {
        Entity *lead = olm_by_rank(w, own, rank - 1);
        go = lead && olm_air_state(ult_cart(lead)->status) && t - (s32)ult_cart(lead)->path_hist[18][1] >= 3;
    }
    if (!go) return;
    Vec2 tg = olm_air_target(w, e, own, rank);
    a->pkf[2] = 0.0F;
    set_status(w, e, ULT_PK_JUMP);
    e->posture.facing = tg.x >= e->posture.pos.x ? 1 : -1;
    a->path_hist[18][1] = (f32)t;
}

// JUMP / AIR_FOLLOW's step (the record's second half)
static void olm_air_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (!own) return;
    Vec2 tg = olm_air_target(w, e, own, olm_rank(w, e));
    f32 x = e->posture.pos.x, y = e->posture.pos.y, nx = x, ny = y;
    s32 k = a->pkw[4] - 1;   // (the record the status begins in counts one already)
    if (a->status == ULT_PK_JUMP) {
        if (k >= 1) {
            f32 dx = tg.x - x, dir = dx >= 0.0F ? 1.0F : -1.0F, sp = olm_ptc(w, e, "follow_walk_speed_accel") * (f32)(k + 1), cap = olm_ptc(w, e, "follow_walk_speed_stable");
            if (sp > cap) sp = cap;
            if (sp > dx * dir) sp = dx * dir;
            f32 vy = olm_ptc(w, e, "jump_speed") - olm_ptc(w, e, "gravity_accel") * (f32)(k - 1), lim = olm_ptc(w, e, "gravity_limit_speed");
            if (vy < -lim) vy = -lim;
            nx = x + dir * sp, ny = y + vy;
        }
    } else if (k <= 0) nx = x + 0.5F * (tg.x - x), ny = y + 0.5F * (tg.y - y);   // (the first record of the air follow goes half way: sp_pikmin_follow_jump 318)
    else nx = tg.x, ny = tg.y;
    a->speed[0] = nx - x, a->speed[1] = ny - y;
    e->posture.pos.x = nx, e->posture.pos.y = ny;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    // an airborne Pikmin of the queue faces his way, not its target's: sp_pikmin_follow_jump, _smash, _follow_dashturn list JUMP / AIR_FOLLOW with Olimar's facing on every record (sp_pikmin_air
    // on 272 of 285, the other 13 a record behind his turn); facing the target, those that set out toward a place he had left flew backwards (playtest 2026-12-19, 152202_ultimate_olimar-fox
    // note 2). Claim ult.pikmin.air-facing
    e->posture.facing = own->posture.facing;
}

// JUMP / AIR_FOLLOW's floor and hand-overs (olm_collide)
static void olm_air_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 fd = 0.0F;
    if (a->speed[1] <= 0.0F && a->pkw[4] >= 2 && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0 && e->posture.pos.y <= e->posture.pos_prev.y + fd + 0.01F) {
        e->posture.pos.y = e->posture.pos_prev.y + fd + 0.01F;
        Entity *own = world_entity(w, e->art.spawner);
        f32 tg = own ? olm_target(w, e, own, olm_rank(w, e)) : e->posture.pos.x;
        if ((tg - e->posture.pos.x) * (f32)e->posture.facing >= 0.0F) olm_follow_resume(w, e);
        else {
            set_status(w, e, ULT_PK_TURN);
            a->path_hist[30][0] = 1.0F;   // (the turn goes on into the ground follow: olm_follow_resume)
        }
        return;
    }
    if (a->status == ULT_PK_JUMP && a->pkw[4] >= 12) set_status(w, e, ULT_PK_AIR_FOLLOW);
}
