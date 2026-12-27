// ult_ft_pikmin_art_chain.inc — Olimar's Chain (the grab) as the Pikmin's states 33 .. 44 (the front Pikmin) and 57 .. 65 (the two behind it); claims ult.pikmin.chain-*.
// Included by ult_article.c after ult_ft_pikmin_art.inc.
//
// ref: lua2cpp_pikmin pikmin_pikmin CATCH_START / CATCH_DASH / CATCH_HIT / CATCH_WAIT / CATCH_CUT / THROW_* statuses (the weapon's scripts game_catchstart, game_catchdash, game_throwb ..), and the
// fighter's CATCH (0x37) which only plays its motion: the catch boxes (macros::CATCH in game_catchdash, a sphere on the ground and one in the air) belong to the Pikmin, the fighter stays in CATCH
// when they hit (the victim goes to CAPTURE_PULLED at once, sp_pikmin_grab_hit 349) and takes CATCH_WAIT at the end of the grab motion.
//
// A Pikmin of the Chain: pkw[2] its rank (0 the front one), pkw[4] frames in the status (as the other states), pkf[0] the lerp step of the start.

enum {
    OLC_START = 33, OLC_DASH = 34, OLC_FAIL = 35, OLC_HIT = 37, OLC_WAIT = 38, OLC_CUT = 39, OLC_THROW_B = 41, OLC_THROW_F = 42, OLC_THROW_HI = 43, OLC_THROW_LW = 44,
    OLC_F_START = 57, OLC_F_DASH = 58, OLC_F_WAIT = 60, OLC_F_CUT = 61, OLC_F_THROW_B = 62, OLC_F_THROW_F = 63, OLC_F_THROW_HI = 64, OLC_F_THROW_LW = 65
};

static bool olc_state(s32 st) { return (st >= OLC_START && st <= OLC_THROW_LW) || (st >= OLC_F_START && st <= OLC_F_THROW_LW) || st == OLC_FAIL; }
static bool olc_lead_state(s32 st) { return st >= OLC_START && st <= OLC_THROW_LW && st != OLC_FAIL; }
static bool olc_throw_state(s32 st) { return (st >= OLC_THROW_B && st <= OLC_THROW_LW) || (st >= OLC_F_THROW_B && st <= OLC_F_THROW_LW); }

// ref: sp_pikmin_grab_hit 344 .. 349 (claim ult.pikmin.chain-dash): the speeds of CATCH_DASH, v(f) = V0 - A f (the first record shows V0 and does not move), per rank; the game's 3.9 and -0.2 of
// param_pikmin_particular catch_dash_speed_x / catch_dash_accel_x scaled by the motion (0.866 / 0.875) and the two behind by 0.8043 and 0.6174 (the 0.85 and 0.7 motion rates' ratio is not the
// cause: the numbers are the trace's)
static const f32 kOlcV0[3] = { 3.3758938F, 2.7153418F, 2.0840783F };
static const f32 kOlcA[3] = { 0.1750458F, 0.1407955F, 0.1080633F };
// the same out of a run (CATCH_DASH 0x39, sp_pikmin_grab_dash 376 .. 379, claim ult.pikmin.chain-run-dash)
static const f32 kOlcV0Run[3] = { 4.504943F, 3.9460466F, 3.4133646F };
static const f32 kOlcARun[3] = { 0.231023F, 0.202361F, 0.175044F };
// wave 39e (55e, claim ult.pikmin.chain-dash-mul): the dash speed is the Pikmin's own colour param (catch_speed_x 2.7 red / yellow / blue, 3.0 white, 2.4 purple; catch_dash_speed_x 3.9 .. out of a run, the
// acceleration -0.14 / -0.2) times a factor of how many Pikmin run the Chain and the rank: one out 1.0 (sp_pikmin_grab_bfront / _wfront / _vfront: 2.7 / 3.0 / 2.4), two out 1.1669 / 0.7904 (yellow front,
// sp_pikmin_grab_yfront), three out the red tables above divided by 2.7 (1.2503 / 1.0057 / 0.7719). The factors are the trace's (the lua's catch_move_mul_2 / _3, 1.2 / 1.3, do not give them); a run
// with fewer than three out is unrecorded: the stand factors times the three-out run / stand ratio of the rank
static Entity *olc_member(World *w, Entity *owner, s32 rank);
static const f32 kOlcMul2[2] = { 1.1669F, 0.7904F };   // (3.1505961 / 2.7, 2.1340725 / 2.7)
static void olc_dash_speed(World *w, const Entity *e, s32 rank, s32 n, bool run, f32 *v0, f32 *acc)
{
    f32 mul = 1.0F;
    if (n >= 3) mul = run ? kOlcV0Run[rank] / 3.9F : kOlcV0[rank] / 2.7F;
    else if (n == 2) {
        mul = kOlcMul2[rank > 1 ? 1 : rank];
        if (run) mul *= (kOlcV0Run[rank > 1 ? 1 : rank] / 3.9F) / (kOlcV0[rank > 1 ? 1 : rank] / 2.7F);
    }
    u32 col = (u32)(ult_cart(e)->pkw[0] % 5);
    f32 sp = ult_vl_at(w, e, "param_pikmin_particular", col, run ? "catch_dash_speed_x" : "catch_speed_x");
    f32 ac = ult_vl_at(w, e, "param_pikmin_particular", col, run ? "catch_dash_accel_x" : "catch_accel_x");
    *v0 = sp * mul;
    *acc = (ac < 0.0F ? -ac : ac) * mul;
}
static s32 olc_count(World *w, Entity *owner)
{
    s32 n = 0;
    for (s32 r = 0; r < 3; r++) if (olc_member(w, owner, r)) n++;
    return n;
}

// the Pikmin behind the front one while the victim is held (CATCH_HIT .. CATCH_WAIT): their places from the front one's, per record of the motion (sp_pikmin_grab_hit 350 .. 390, claim
// ult.pikmin.chain-hold; the clip's own steps, the last is held)
static const f32 kOlcHold1[41] = { -8.2078F, -8.1120F, -7.6729F, -7.4326F, -7.4427F, -7.4934F, -7.6266F, -7.7700F, -7.8958F, -8.0284F, -8.1373F, -8.1522F, -8.1215F, -8.1582F, -8.1642F, -8.1566F, -8.1364F, -8.1252F, -8.1501F, -8.1472F, -8.1431F, -8.1385F, -8.1338F, -8.1296F, -8.1262F, -8.1238F, -8.1227F, -8.1230F, -8.1248F, -8.1279F, -8.1320F, -8.1364F, -8.1434F, -8.1499F, -8.1495F, -8.1352F, -8.1247F, -8.1337F, -8.1459F, -8.1527F, -8.1582F };
static const f32 kOlcHold2[41] = { -4.4800F, -4.6756F, -4.8816F, -4.9829F, -5.0085F, -5.0589F, -5.1722F, -5.3113F, -5.4472F, -5.5805F, -5.6939F, -5.7072F, -5.6806F, -5.7059F, -5.7172F, -5.7032F, -5.6960F, -5.6883F, -5.7003F, -5.6976F, -5.6946F, -5.6919F, -5.6894F, -5.6878F, -5.6868F, -5.6868F, -5.6877F, -5.6895F, -5.6919F, -5.6947F, -5.6974F, -5.6998F, -5.7011F, -5.7126F, -5.6968F, -5.6804F, -5.6775F, -5.6951F, -5.6979F, -5.7074F, -5.6962F };
static const f32 kOlcHoldZ1[41] = { -1.2292F, -1.0671F, -0.3592F, 0.0573F, 0.0685F, 0.0708F, 0.0749F, 0.0814F, 0.0888F, 0.0911F, 0.0910F, 0.0687F, 0.0591F, 0.0637F, 0.0800F, 0.0788F, 0.0779F, 0.0788F, 0.0782F, 0.0781F, 0.0787F, 0.0797F, 0.0811F, 0.0829F, 0.0848F, 0.0868F, 0.0888F, 0.0907F, 0.0924F, 0.0941F, 0.0958F, 0.0980F, 0.1022F, 0.1008F, 0.0971F, 0.0973F, 0.0923F, 0.0849F, 0.0813F, 0.0794F, 0.0710F };
static const f32 kOlcHoldZ2[41] = { 3.8747F, 3.9361F, 3.9497F, 3.9278F, 3.9072F, 3.9275F, 3.9475F, 3.9573F, 3.9429F, 3.9275F, 3.9297F, 3.9209F, 3.9255F, 3.9265F, 3.9158F, 3.9289F, 3.9482F, 3.9506F, 3.9341F, 3.9364F, 3.9383F, 3.9400F, 3.9419F, 3.9437F, 3.9456F, 3.9477F, 3.9500F, 3.9527F, 3.9554F, 3.9583F, 3.9610F, 3.9634F, 3.9649F, 3.9673F, 3.9712F, 3.9793F, 3.9786F, 3.9611F, 3.9527F, 3.9448F, 3.9348F };   // (their depth: the clip's root, z against the front one's plane)
// CATCH_CUT's retreat toward the owner (all three alike, sp_pikmin_grab_hit 474 .. 520, claim ult.pikmin.chain-cut): the step of each record from the second, then it is over at record 48
static const f32 kOlcCut[47] = { 2.78541F, 0.80439F, 0.79781F, 0.78774F, 0.77417F, 0.75711F, 0.73655F, 0.69927F, 0.64980F, 0.60367F, 0.56088F, 0.52140F, 0.48540F, 0.45570F, 0.43180F, 0.40970F, 0.38960F, 0.37140F, 0.35240F, 0.33180F, 0.31230F, 0.29390F, 0.27640F, 0.26020F, 0.24080F, 0.20860F, 0.16271F, 0.10340F, 0.04220F, 0.00160F, -0.01920F, -0.01980F, -0.01079F, -0.00590F, -0.00230F, 0.00050F, 0.00210F, 0.00280F, 0.00250F, 0.00110F, 0.00010F, 0.00020F, 0.00010F, 0.00010F, 0.00020F, 0.00010F, 0.00010F };
// the records the two behind stay in their throw states (sp_pikmin_grab_dthrow 491 / 495, sp_pikmin_grab_bthrow 496 / 497; f / hi: sp_pikmin_grab_fthrow / _uthrow2, see their rows)
static const s32 kOlcThrowLen[4][3] = { { 54, 55, 56 }, { 53, 54, 55 }, { 66, 62, 63 }, { 54, 50, 54 } };

static Entity *olc_member(World *w, Entity *owner, s32 rank)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind != SM_KIND_ARTICLE || o->game != SM_GAME_ULTIMATE || !olm_kind(o->art.kind) || ult_art(o)->ended || world_entity(w, o->art.spawner) != owner) continue;
        if (olc_state(ult_art(o)->status) && ult_art(o)->pkw[2] == rank) return o;
    }
    return NULL;
}

static bool olc_pikmin_owner(World *w, const Entity *owner)
{
    return owner && owner->kind == SM_KIND_FIGHTER && owner->game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, (Entity *)owner)->base.name, "pikmin");
}

// the Pikmin leaves the Chain for the queue: the front one walks back, the others turn (or fall in step in the air)
static void olc_to_queue(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    a->pkw[2] = 0;
    if (a->pkw[2] == 0 && olc_lead_state(a->status)) set_status(w, e, ULT_PK_FOLLOW);
    else set_status(w, e, own && own->situation == SM_AIR ? ULT_PK_AIR_FOLLOW : ULT_PK_TURN);
}

// ref: FIGHTER_STATUS_KIND_CATCH (0x37) init: the troop manager sends the front three Pikmin of the queue into CATCH_START (the front one) / its follower state (claim ult.pikmin.chain-start)
static void olc_start(World *w, Entity *owner, s32 owner_run)
{
    Entity *pick[3] = { NULL, NULL, NULL };
    for (s32 r = 0; r < 3; r++) {
        Entity *best = NULL;
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *o = &w->entities[i];
            if (o->kind != SM_KIND_ARTICLE || o->game != SM_GAME_ULTIMATE || !olm_kind(o->art.kind) || ult_art(o)->ended || world_entity(w, o->art.spawner) != owner) continue;
            if (!olm_queue_state(ult_art(o)->status) || o == pick[0] || o == pick[1]) continue;
            if (!best || olm_key(o) < olm_key(best)) best = o;
        }
        pick[r] = best;
        if (!best) break;
    }
    for (s32 r = 0; r < 3 && pick[r]; r++) {
        Entity *p = pick[r];
        p->posture.facing = owner->posture.facing;
        ult_art(p)->pkw[2] = r;
        ult_art(p)->pkw[3] = owner_run;   // (the grab out of a run: CATCH_DASH, 5 behind him and the run's speeds)
        if (r == 0) olm_left_queue(w, p);   // (the front one goes to the back of the queue: sp_pikmin_grab_dthrow 530, the others keep their order)
        set_status(w, p, r == 0 ? OLC_START : OLC_F_START);
    }
}

void ult_pikmin_chain_owner(World *w, Entity *owner, s32 status)
{
    if (!olc_pikmin_owner(w, owner)) return;
    Entity *lead = olc_member(w, owner, 0);
    if (status == 0x37 || status == 0x39) {   // CATCH / CATCH_DASH
        if (!lead) olc_start(w, owner, status == 0x39);
        return;
    }
    if (!lead && !olc_member(w, owner, 1)) return;
    if (status == 0x3C) {   // CATCH_WAIT
        if (lead && ult_art(lead)->status == OLC_HIT) set_status(w, lead, OLC_WAIT);
        return;
    }
    if (status == 0x3D) {   // CATCH_ATTACK: the pummel. ref: the hold is re-timed at each pummel with the percent before its hit: 90 + catch_add_frame per Pikmin beyond the first + percent x capture_cut_frame_damage
        // (sp_pikmin_grab_hit: the third pummel at 461 found 2.352 % and the hold broke at 473, 124 records after the catch; claim ult.pikmin.chain-hold-time)
        Entity *vic = ult_ext(owner)->catch_target >= 0 ? &w->entities[ult_ext(owner)->catch_target] : NULL;
        if (vic && lead && vic->kind == SM_KIND_FIGHTER && vic->game == SM_GAME_ULTIMATE) {
            s32 extra = (s32)(vic->fighter.percent * ult_cp(w, vic, "capture_cut_frame_damage") + 0.5F);
            ult_ext(vic)->capture_timer = (s16)(ult_ext(vic)->capture_timer + extra - (s32)ult_art(lead)->pkf[6]);
            ult_art(lead)->pkf[6] = (f32)extra;
        }
        return;
    }
    if (status == 0x3E) {   // CATCH_CUT
        for (s32 r = 0; r < 3; r++) {
            Entity *m = olc_member(w, owner, r);
            if (m && (ult_art(m)->status == OLC_HIT || ult_art(m)->status == OLC_WAIT || ult_art(m)->status == OLC_F_WAIT)) set_status(w, m, r == 0 ? OLC_CUT : OLC_F_CUT);
        }
        return;
    }
    if (status == 0x40) {   // THROW: ult_pikmin_chain_late has the direction. ref: the throw scripts' ATTACK_ABS read THROW_PIKMIN_VARIATION, the front one's colour, in the status's first record
        // (7.0 for a yellow front, 11.9 blue, 5.6 red: sp_pikmin_grab_hopfox, where the yellow Pikmin leads the second Chain); it is set as the status begins, before that script runs
        if (lead) {
            bool ok;
            u32 id = ult_lua_cval("FIGHTER_PIKMIN_INSTANCE_WORK_INT_THROW_PIKMIN_VARIATION", &ok);
            if (ok) (void)ult_wk_set_int(ult_ext(owner), id, ult_art(lead)->pkw[0]);
        }
        return;
    }
    // anything else ends the Chain at once (the owner was hit, let go: THROW's end sends the front one home, the rest count their own records)
    for (s32 r = 0; r < 3; r++) {
        Entity *m = olc_member(w, owner, r);
        if (!m) continue;
        s32 st = ult_art(m)->status;
        if (st == OLC_CUT || st == OLC_F_CUT) continue;
        if (r == 0 && olc_throw_state(st)) olc_to_queue(w, m);
        else if (!olc_throw_state(st)) olc_to_queue(w, m);
    }
}

// ref: sp_pikmin_grab_uthrow2 461: the up throw's box logs the throw's own damage (6.804 = 4.5 x 1.512) and a damage event with the throw's knockback, as Fox's and Link's catch-only boxes do (hits_throw_fm_f 430),
// where the down throw's box (sp_pikmin_grab_dthrow 463) is a plain no-reaction hit; the forward throw is taken with the up one (claim ult.pikmin.chain-throw-box)
const Entity *ult_pikmin_chain_thrower(const World *w, const Entity *atk)
{
    if (atk->kind != SM_KIND_ARTICLE || atk->game != SM_GAME_ULTIMATE || atk->art.kind != ULT_WK_PIKMIN) return NULL;
    s32 st = ult_cart(atk)->status;
    if (st != OLC_THROW_HI && st != OLC_THROW_F) return NULL;
    return world_entity((World *)w, atk->art.spawner);
}

bool ult_pikmin_chain_owner_lag(const Entity *art)
{
    return art->kind == SM_KIND_ARTICLE && art->game == SM_GAME_ULTIMATE && art->art.kind == ULT_WK_PIKMIN && ult_cart(art)->status >= OLC_THROW_B && ult_cart(art)->status <= OLC_THROW_LW;
}

u64 ult_throw_motion(World *w, Entity *e);   // (ult_attack.c)

void ult_pikmin_chain_late(World *w, Entity *owner)
{
    if (!olc_pikmin_owner(w, owner) || ult_cext(owner)->status != 0x40) return;
    Entity *lead0 = olc_member(w, owner, 0);
    if (!lead0 || ult_art(lead0)->status != OLC_WAIT) return;
    u64 motion = ult_throw_motion(w, owner);   // (the stick's choice, as CATCH_WAIT made it: the status's motion is set after this point of the tick)
    s32 k = motion == ult_h40("throw_b") ? 0 : motion == ult_h40("throw_f") ? 1 : motion == ult_h40("throw_hi") ? 2 : 3;
    {   // ref: the Chain's THROW (the weapon's throw status sends the held fighter its Thrown status with the thrown_* motion; the game's record shows it in the throw's first: sp_pikmin_grab_dthrow 441)
        UltExt *x = ult_ext(owner);
        if (x->catch_target >= 0 && x->catch_target < w->nentities && w->entities[x->catch_target].game == SM_GAME_ULTIMATE) {
            Entity *v = &w->entities[x->catch_target];
            static const char *const kThrown[4] = { "thrown_b", "thrown_f", "thrown_hi", "thrown_lw" };
            ult_change_status(w, v, UST_THROWN);
            ult_change_motion(w, v, ult_thrown_motion(w, v, ult_h40(kThrown[k])), 0.0F, 1.0F);
        }
    }
    s32 n = 0;
    for (s32 r = 0; r < 3; r++) if (olc_member(w, owner, r)) n++;
    // ref: param_pikmin throw_power_mul_2 / _3 (1.1 / 1.2): every hit of the throw, the front Pikmin's box and the throw itself, is that much harder for two / three Pikmin out (sp_pikmin_grab_dthrow
    // 463 and 476: 1.512 = 1.0 x 1.2 x 1.26 and 8.4672 = 5.6 x 1.512; claim ult.pikmin.chain-throw-power)
    f32 tmul = n >= 3 ? ult_vl(w, owner, "param_pikmin", "throw_power_mul_3") : n == 2 ? ult_vl(w, owner, "param_pikmin", "throw_power_mul_2") : 1.0F;
    ult_ext(owner)->dmg_mul = tmul;   // (the damage alone: the knockback keeps the move's, sp_pikmin_grab_bthrow 461: 64.78 against 65.44 with it in)
    for (s32 r = 0; r < 3; r++) {
        Entity *m = olc_member(w, owner, r);
        if (!m) continue;
        ult_art(m)->pkw[6] = k;
        set_status(w, m, r == 0 ? OLC_THROW_B + k : OLC_F_THROW_B + k);
        ult_art(m)->power_mul = kOlmPower[ult_art(m)->pkw[0] % 5] * tmul;
    }
}

// ref: FIGHTER_STATUS_KIND_CATCH main (claims ult.pikmin.chain-rate, ult.pikmin.chain-hold): one record after the Chain's dash begins the motion plays at param_pikmin catch_motion_rate_3 / _2 (0.7 / 0.85) for
// three / two Pikmin out (sp_pikmin_grab_hit 345; the miss keeps it to the motion's end); two records after the catch it goes on to catch_wait, and the status to CATCH_WAIT when the front Pikmin's
// CATCH_HIT (12 records) is over
void ult_pikmin_chain_main(World *w, Entity *owner)
{
    if (!olc_pikmin_owner(w, owner) || (ult_cext(owner)->status != UST_CATCH && ult_cext(owner)->status != 0x39)) return;
    Entity *lead = olc_member(w, owner, 0);
    if (!lead) return;
    UltArticle *a = ult_art(lead);
    UltExt *x = ult_ext(owner);
    if (a->status == OLC_DASH && a->pkw[4] == 1) {
        s32 n = 0;
        for (s32 r = 0; r < 3; r++) if (olc_member(w, owner, r)) n++;
        x->rate = n >= 3 ? ult_vl(w, owner, "param_pikmin", "catch_motion_rate_3") : n == 2 ? ult_vl(w, owner, "param_pikmin", "catch_motion_rate_2") : 1.0F;
    } else if (a->status == OLC_HIT && a->pkw[4] == 2) {
        ult_change_motion(w, owner, H("catch_wait"), 0.0F, 1.0F);
        x->rate = 1.0F;
        x->en[ULT_KE_MOTION].speed[0] = x->en[ULT_KE_MOTION].speed[1] = 0.0F;   // (the run's slide ends with the grab motion: sp_pikmin_grab_dash 382)
    } else if (a->status == OLC_HIT && a->pkw[4] >= 12) {
        ult_request_status(owner, UST_CATCH_WAIT);
    }
}

bool ult_pikmin_chain_caught(World *w, Entity *owner, Entity *victim)
{
    if (!olc_pikmin_owner(w, owner)) return false;
    for (s32 r = 0; r < 3; r++) {
        Entity *m = olc_member(w, owner, r);
        if (!m) continue;
        if (ult_art(m)->status == OLC_DASH) set_status(w, m, OLC_HIT);
        else if (ult_art(m)->status == OLC_F_DASH) set_status(w, m, OLC_F_WAIT);
    }
    ult_hit_clear_grabs(owner);
    {   // ref: param_pikmin catch_add_frame: every Pikmin beyond the first holds the victim 15 records longer (sp_pikmin_grab_dash: three Pikmin, no pummel, the hold breaks 120 records after the catch)
        s32 n = 0;
        for (s32 r = 0; r < 3; r++) if (olc_member(w, owner, r)) n++;
        if (victim && n > 1) ult_ext(victim)->capture_timer = (s16)(ult_ext(victim)->capture_timer + (s32)(ult_vl(w, owner, "param_pikmin", "catch_add_frame") * (f32)(n - 1)));
        Entity *lead = olc_member(w, owner, 0);
        if (lead) ult_art(lead)->pkf[6] = 0.0F;
    }
    return true;
}

// ref: LinkModule's capture link: the held fighter's Rot joint goes to the front Pikmin's node (claim ult.pikmin.chain-hold-point; the offsets are fitted to the held fighter's place in
// sp_pikmin_grab_hit 361 .. 440, where Fox stands 2.05 behind the Pikmin)
static const f32 kOlcHoldY[12] = { 0.0F, 0.0F, 0.0F, -0.117F, 0.0F, 0.7101F, 1.8056F, 3.2656F, 4.8889F, 6.6372F, 8.0F, 8.1944F };   // (the node rises 8 over the same records: the pull's gap in y)
static const f32 kOlcHoldTab[12] = { 0.0F, 0.00255F, 0.00731F, 0.00987F, -0.00881F, -0.06479F, -0.15799F, -0.28704F, -0.4355F, -0.58076F, -0.70001F, -0.72129F };   // (the node's drift over CATCH_HIT's 12 records, then -0.70001)
bool ult_pikmin_chain_hold(World *w, Entity *owner, Vec3 *joint)
{
    if (!olc_pikmin_owner(w, owner)) return false;
    Entity *lead = olc_member(w, owner, 0);
    if (!lead) return false;
    s32 st = ult_art(lead)->status;
    if (st != OLC_HIT && st != OLC_WAIT && !olc_throw_state(st)) return false;
    UltArticle *la = ult_art(lead);
    f32 tab = st == OLC_HIT ? kOlcHoldTab[la->pkw[4] < 0 ? 0 : la->pkw[4] > 11 ? 11 : la->pkw[4]] : kOlcHoldTab[10];
    f32 hy = st == OLC_HIT ? kOlcHoldY[la->pkw[4] < 0 ? 0 : la->pkw[4] > 11 ? 11 : la->pkw[4]] : kOlcHoldY[10];   // (the pull reads the joint of the record before: one index on)
    *joint = v3(lead->posture.pos.x - (f32)lead->posture.facing * tab, lead->posture.pos.y + hy, 0.0F);
    return true;
}

// ref: LinkModule's constraint of the thrown fighter (status_Thrown_common) is on the thrower weapon's `Throw` node: the Pikmin's model node, sampled from its clip (claim ult.pikmin.chain-thrown-node).
// The model's axes in the world are (x, y, z) -> (facing z, y, facing x) as the Hip box of the purple flight shows (ult.pikmin.box-bone). The matrix is the node's basis (rows) and place.
bool ult_pikmin_chain_node(const World *w, const Entity *victim, Mat43 *out)
{
    const UltExt *xv = ult_cext(victim);
    if (xv->captured_by < 0 || xv->captured_by >= w->nentities) return false;
    World *wm = (World *)w;
    Entity *owner = &wm->entities[xv->captured_by];
    if (!olc_pikmin_owner(wm, owner)) return false;
    Entity *lead = olc_member(wm, owner, 0);
    if (!lead || !olc_throw_state(ult_art(lead)->status)) return false;
    const UltArticle *a = ult_cart(lead);
    f32 t[12], r[12];
    if (!ult_wpath_get(ult_char(w, lead), H("pikmin"), H("throw"), a->motion, a->frame, t)) return false;
    if (!ult_wpath_get(ult_char(w, lead), H("pikmin"), H("trans"), a->motion, a->frame, r)) return false;
    const f32 lr = (f32)lead->posture.facing;
    for (int c = 0; c < 3; c++) {
        out->m[c][0] = lr * t[3 + 6 + c];
        out->m[c][1] = t[3 + 3 + c];
        out->m[c][2] = lr * t[3 + c];
    }
    // (the weapon stands where the Trans node's travel put it, olc_root: the node is the clip's pose less that travel, in the facing it has now)
    out->m[3][0] = lead->posture.pos.x + lr * (t[2] - r[2]);
    out->m[3][1] = lead->posture.pos.y + (t[1] - r[1]);
    out->m[3][2] = lead->posture.pos.z + lr * (t[0] - r[0]);
    return true;
}

// the catch box rides the front Pikmin: macros::CATCH's offset is (0, 4.5, 1.0) on the Pikmin's node (size 3.0 on the ground, 1.5 / 4.5 / 1.5 in the air); the node's y is the Pikmin's up here
bool ult_pikmin_chain_box(World *w, Entity *owner, UltGrabBox *g, Vec3 *p)
{
    if (!olc_pikmin_owner(w, owner) || g->capsule) return false;
    Entity *lead = olc_member(w, owner, 0);
    if (!lead || ult_art(lead)->status != OLC_DASH) return false;
    f32 lr = (f32)lead->posture.facing;
    // (fitted: the sphere sits 0.5 lower than the script's 4.5 -- sp_pikmin_grab_bfront 588 is a knife-edge miss of Fox's hand by 0.05 and the other Chain scenarios hold for 0.06 .. 1.0 lower; claim ult.pikmin.chain-box)
    *p = v3(lead->posture.pos.x + lr * g->offset.z, lead->posture.pos.y + g->offset.y - 0.5F, 0.0F);
    return true;
}

// the Pikmin's scripts make the catch boxes (macros::CATCH) on the owner's grab slots; only the front one's count (the others' are the same boxes at their own places)
static bool olc_script_op(World *w, Entity *e, u32 op, u32 name, const u32 *args, u32 nargs, u32 *ret)
{
    if (name == crc("macros::REVERSE_LR") && olc_state(ult_art(e)->status)) {   // the back throw turns the Pikmin round (game_throwb frame 20: sp_pikmin_grab_bthrow 461)
        e->posture.facing = -e->posture.facing;
        *ret = SM_SOP_NEXT;
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_catch_only_all") && olc_state(ult_art(e)->status)) {   // the throw's box meets only the held fighter
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) {
                if (ult_arg_word(args, nargs, 1)) e->hit.hb[i].flags |= ULT_HBF_CATCH_ONLY;
                else e->hit.hb[i].flags &= ~(u32)ULT_HBF_CATCH_ONLY;
            }
        *ret = SM_SOP_NEXT;
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("macros::ATK_HIT_ABS") && olc_state(ult_art(e)->status)) {   // the throw's hit comes from the front Pikmin's script (frame 30 of game_throwlw)
        Entity *own = world_entity(w, e->art.spawner);
        if (olc_pikmin_owner(w, own) && ult_art(e)->pkw[2] == 0) {
            u32 fake[2] = { name, 1u };
            ult_throw_hit_abs(w, own, fake, 2);
        }
        *ret = SM_SOP_NEXT;
        return true;
    }
    if (op != ULT_SOP_GRAB) return false;
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (!olc_pikmin_owner(w, own) || !olc_state(a->status)) return false;
    *ret = SM_SOP_NEXT;
    if (a->pkw[2] != 0) return true;
    if (name == crc("macros::CATCH")) {
        u32 id = ult_arg_word(args, nargs, 1);
        if (id >= ULT_GRABBOXES) return true;
        UltGrabBox *g = &ult_ext(own)->grab[id];
        memset(g, 0, sizeof *g);
        g->active = 1;
        g->bone = -1;
        g->size = ult_arg_num(args, nargs, 3);
        g->offset = g->offset2 = v3(ult_arg_num(args, nargs, 4), ult_arg_num(args, nargs, 5), ult_arg_num(args, nargs, 6));
        u32 vs = ult_arg_word(args, nargs, 10);
        g->_pad1[1] = (u8)vs;
        g->situation = (u8)((ult_arg_word(args, nargs, 11) & 3u) | (vs & 0x100u ? 0x80u : 0u) | 0x40u);   // (0x40 marks the Pikmin's box: placed on the front Pikmin, not listed in the trace)
        g->fresh = 1;
    } else if (name == crc("grab!") || name == crc("GrabModule::clear_all")) {
        ult_hit_clear_grabs(own);
    }
    return true;
}

static void olc_motion(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    u64 mot = 0;
    const char *scr = NULL;
    switch (status) {
    case OLC_START: case OLC_F_START: mot = 0xb73650128ULL; scr = "game_catchstart"; break;
    case OLC_DASH: mot = 0xae4c85cc1ULL; scr = "game_catchdash"; break;
    case OLC_F_DASH: mot = 0xe1a7abeb6ULL; break;
    case OLC_FAIL: mot = 0x12b778fc8bULL; break;
    case OLC_HIT: mot = 0x10fc2c34e8ULL; break;
    case OLC_WAIT: mot = 0xa02480224ULL; break;
    case OLC_F_WAIT: mot = 0xeef13d300ULL; break;
    case OLC_CUT: mot = 0x97c7ceeb1ULL; break;
    case OLC_F_CUT: mot = 0xdc9e2449eULL; break;
    case OLC_THROW_B: mot = 0x74e9acdb1ULL; scr = "game_throwb"; break;
    case OLC_THROW_F: mot = 0x749f709a8ULL; scr = "game_throwf"; break;
    case OLC_THROW_HI: mot = 0x8a0abc72cULL; scr = "game_throwhi"; break;
    case OLC_THROW_LW: mot = 0x83ec83f4bULL; scr = "game_throwlw"; break;
    case OLC_F_THROW_B: mot = 0xb331ab9cdULL; break;
    case OLC_F_THROW_F: mot = 0xbc69a1f0dULL; break;
    case OLC_F_THROW_HI: mot = 0xcf048cdafULL; break;
    case OLC_F_THROW_LW: mot = 0xcb409a65aULL; break;
    default: break;
    }
    // ref: the weapon's scripts exist per colour (game_catchdash, _y, _b, _w, _v: red, yellow, blue, white, purple; the catch spheres and the throw's damage differ) and only the front Pikmin runs them
    // (the others' boxes are not in the game's records; claim ult.pikmin.chain-script)
    char nm[40];
    if (scr && !(a->pkw[2] > 0)) {
        static const char *const kSfx[5] = { "", "_y", "_b", "_w", "_v" };
        snprintf(nm, sizeof nm, "%s%s", scr, kSfx[a->pkw[0] % 5]);
        scr = nm;
    } else if (a->pkw[2] > 0) {
        scr = (status == OLC_F_START ? scr : NULL);
    }
    olm_motion(w, e, mot, scr);
}

// ref: game_throwhi's ATTACK sits on a bone of the Pikmin model (hash 0x057ac2c32e, not the top node): at the script's frame 20 it stands 12.21 above the Pikmin, a tenth ahead of it (sp_pikmin_grab_uthrow2 461;
// claim ult.pikmin.chain-hi-box); the others' boxes (game_throwlw: offset 4 up on the top node) are the script's
static Vec3 olc_hb_place(const Entity *e, const Hitbox *hb, Vec3 p)
{
    (void)hb;
    if (ult_cart(e)->status != OLC_THROW_HI) return p;
    f32 lr = (f32)e->posture.facing;
    return v3(e->posture.pos.x + lr * 0.1065F, e->posture.pos.y + 12.2131F, -lr * 0.49085F);
}

// the front Pikmin's box hit the thrown fighter: it stops with the victim (sp_pikmin_grab_dthrow 463: 5 records for the lead, the owner and Fox)
static void olc_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) a->hitlag = ult_cext(&w->entities[a->hit_victim])->stop_damage;
}

static void olc_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing;
    s32 rank = a->pkw[2] < 0 || a->pkw[2] > 2 ? 0 : a->pkw[2];
    e->situation = SM_GROUND;
    if (status == OLC_DASH || status == OLC_F_DASH) {
        f32 v0, ac;
        olc_dash_speed(w, e, rank, olc_count(w, world_entity(w, e->art.spawner)), a->pkw[3] != 0, &v0, &ac);
        a->speed[0] = lr * v0;
    }
    e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
    a->pkw[7] = 0;
    if (status >= OLC_F_THROW_B && status <= OLC_F_THROW_LW && rank == 2) e->posture.pos.x += lr * 3.0F;   // (the third Pikmin steps 3.0 on in the throw's first record: sp_pikmin_grab_bthrow 441, all four throws; claim ult.pikmin.chain-throw-followers)
    if (olc_throw_state(status)) a->pkf[2] = e->posture.pos.x, a->pkf[3] = e->posture.pos.y, a->pkf[4] = lr;   // (the place and facing the throw's root motion starts from, olc_root)
    if (status >= OLC_F_THROW_B && status <= OLC_F_THROW_LW && rank > 0) {   // (the two behind keep the hold's clip for one / two records more: sp_pikmin_grab_dthrow 441 .. 443)
        a->pkw[7] = rank;
        return;
    }
    olc_motion(w, e, status);
}

// ref: the throw clips move the Pikmin's Trans node (throw_b: 25 along its facing in 20 records) and the weapon follows it: its place is where the throw began plus the node's travel in the facing of the
// beginning (a back throw turns the Pikmin round at frame 20 and it stays where it stood: sp_pikmin_grab_bthrow 449 .. 461, the item from -31.016 to -6.016 = 25; claim ult.pikmin.chain-root-motion)
static void olc_root(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 t[12];
    if (a->pkw[7] > 0 || !ult_wpath_get(ult_char(w, e), H("pikmin"), H("trans"), a->motion, a->frame, t)) return;   // (the front one only: the two behind travel 1.315 / 1.08 times the clip, claim ult.pikmin.chain-root-motion)
    static const f32 kRear[3] = { 1.0F, 1.3153F, 1.0798F };   // (the two behind travel these multiples of the clip's Trans: sp_pikmin_grab_bthrow 443 .. 461, fthrow 442; the same in all four throws)
    e->posture.pos.x = a->pkf[2] + a->pkf[4] * t[2] * kRear[a->pkw[2] < 0 || a->pkw[2] > 2 ? 0 : a->pkw[2]];
    e->posture.pos.y = a->pkf[3] + t[1];
}

// ref: sp_pikmin_grab_bfront 662 .. 671 and 713 .. 724 (claim ult.pikmin.chain-blue-stop): a lone blue front Pikmin does not run its hold / cut clip through the owner's hit stop: from the
// record after the stop's first (the owner's hit stop H, the sim's stop_hit reads H - 1 there) the clip creeps 1 / (4 (H + 1)) a record for H records, and the record after shows the next
// whole frame (the clip's step is made from the whole frame it stopped on). Why the white single one (sp_pikmin_grab_wfront) runs on is not known.
// pkw[1] = H * 64 + the owner's stop of the record before, pkf[5] = 1 while it creeps. Returns true when the Pikmin creeps this record (nothing else of the record runs).
static bool olc_blue_stop(World *w, Entity *e, Entity *own, s32 st)
{
    UltArticle *a = ult_art(e);
    a->pkf[5] = 0.0F;
    if (!own || own->kind != SM_KIND_FIGHTER || (st != OLC_WAIT && st != OLC_CUT) || a->pkw[0] % 5 != 2 || olc_count(w, own) != 1) { a->pkw[1] = 0; return false; }
    s32 sh = ult_cext(own)->stop_hit > ult_cext(own)->stop_damage ? ult_cext(own)->stop_hit : ult_cext(own)->stop_damage, h = a->pkw[1] >> 6, prev = a->pkw[1] & 63;
    if (h == 0) {
        if (sh <= 0) return false;
        h = sh + 1;
    } else if (prev == 0) {   // (the stop is over: this record steps on from the whole frame it stopped on)
        a->pkw[1] = 0;
        a->frame = (f32)(s32)a->frame;
        return false;
    }
    a->pkw[1] = h * 64 + (sh > 63 ? 63 : sh);
    a->frame += 1.0F / (4.0F * (f32)(h + 1));
    a->pkf[5] = 1.0F;
    return true;
}

static void olc_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (a->pkw[7] > 0) {   // (the throw's clip starts a record late for the second and third Pikmin)
        a->pkw[4]++;
        if (--a->pkw[7] == 0) { olc_motion(w, e, a->status); if (a->status != OLC_F_THROW_HI) e->posture.pos.z = 0.0F; }   // (the two behind stand in the front one's plane from the clip's first record, the up throw's keep the hold's depth: sp_pikmin_grab_bthrow 443, uthrow2)
        return;
    }
    f32 was = a->frame;
    s32 st = a->status;
    if (olc_blue_stop(w, e, own, st)) return;
    a->frame += a->rate;
    a->pkw[4]++;
    if (st == OLC_WAIT && a->frame >= 40.0F) a->frame -= 40.0F;   // (the front one's wait loops its 40 records)
    if (st == OLC_F_WAIT && a->frame > 40.0F) a->frame = 40.0F;   // (the others' plays once and holds its last record)
    if (e->scripts[0].script) script_step(w, e, &e->scripts[0], a->rate, was);
    olm_boxes(w, e);
    if (!own || own->kind != SM_KIND_FIGHTER) { set_status(w, e, ULT_PK_WAIT); return; }
    switch (st) {
    case OLC_START:
    case OLC_F_START:
        if (a->pkw[4] >= 7) set_status(w, e, st == OLC_START ? OLC_DASH : OLC_F_DASH);   // (game_catchstart raises DASH_START_WORK_FLAG at frame 7: sp_pikmin_grab_hit 344)
        break;
    case OLC_DASH:
    case OLC_F_DASH:
        if (a->pkw[4] >= 28) {   // (nothing caught: 28 records, then 4 of CATCH_FAIL: sp_pikmin_grab_miss 348 .. 380, claim ult.pikmin.chain-miss)
            ult_hit_clear_grabs(own);
            set_status(w, e, OLC_FAIL);
        }
        break;
    case OLC_FAIL:
        if (a->pkw[4] >= 4) olc_to_queue(w, e);
        break;
    case OLC_CUT:
    case OLC_F_CUT:
        if (a->pkw[4] >= 48) olc_to_queue(w, e);   // (the clip's 48 records: sp_pikmin_grab_hit 473 -> 521)
        break;
    case OLC_F_THROW_B: case OLC_F_THROW_F: case OLC_F_THROW_HI: case OLC_F_THROW_LW:
        if (a->pkw[4] >= kOlcThrowLen[a->pkw[6] & 3][a->pkw[2] > 2 ? 2 : a->pkw[2]]) olc_to_queue(w, e);
        break;
    case OLC_THROW_B: case OLC_THROW_F: case OLC_THROW_HI: case OLC_THROW_LW:
        if (ult_cext(own)->status != 0x40) olc_to_queue(w, e);   // (the throw is over: the front one turns back at the record the owner stands again)
        break;
    default:
        break;
    }
}

static void olc_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (!own) return;
    s32 rank = a->pkw[2] < 0 || a->pkw[2] > 2 ? 0 : a->pkw[2];
    f32 lr = (f32)e->posture.facing;
    s32 f = a->pkw[4];
    a->speed[0] = 0.0F;
    if (a->pkf[5] > 0.5F && (a->status == OLC_WAIT || a->status == OLC_CUT)) { e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); return; }   // (creeping through the owner's hit stop, olc_blue_stop)
    switch (a->status) {
    case OLC_START:
    case OLC_F_START:
        {   // half of the way to the place behind the owner (4, 7, 10 behind: param_pikmin catch_offset_x -4 for the front one, 3 apart; 5 out of a run, catch_dash_offset_x), then all of it, then it rides it
            f32 slot = own->posture.pos.x - (f32)own->posture.facing * ((a->pkw[3] ? 5.0F : 4.0F) + 3.0F * (f32)rank), was = e->posture.pos.x;
            if (f == 1) e->posture.pos.x += (slot - e->posture.pos.x) * 0.5F;
            else if (f >= 2) e->posture.pos.x = slot;
            a->speed[0] = e->posture.pos.x - was;
        }
        break;
    case OLC_DASH:
    case OLC_F_DASH: {
        f32 v0, ac;
        olc_dash_speed(w, e, rank, olc_count(w, own), a->pkw[3] != 0, &v0, &ac);
        if (f == 0 && a->pkw[3]) {   // (out of a run it still rides its place behind him on the record the dash begins)
            e->posture.pos.x = own->posture.pos.x - (f32)own->posture.facing * (5.0F + 3.0F * (f32)rank);
            a->speed[0] = lr * v0;
        } else if (f >= 1 && !a->pkw[5]) {   // (the step that takes the speed through zero is made, then the speed reads 0 and it stands: sp_pikmin_grab_miss 367 .. 368)
            f32 mag = v0 - ac * (f32)f;
            e->posture.pos.x += lr * mag;
            if (mag < 0.0F) a->pkw[5] = 1, mag = 0.0F;
            a->speed[0] = lr * mag;
        } else if (f < 1) {
            a->speed[0] = lr * v0;
        }
        break;
    }
    case OLC_F_WAIT: {
        Entity *lead = olc_member(w, own, 0);
        if (lead && f >= 1) {
            s32 i = f > 41 ? 40 : f - 1;
            e->posture.pos.x = lead->posture.pos.x + (rank == 1 ? kOlcHold1[i] : kOlcHold2[i]);
            e->posture.pos.z = lead->posture.pos.z + (rank == 1 ? kOlcHoldZ1[i] : kOlcHoldZ2[i]);
        }
        break;
    }
    case OLC_CUT:
    case OLC_F_CUT:
        if (f >= 1 && f <= 47) {
            a->speed[0] = -(f32)own->posture.facing * kOlcCut[f - 1];
            e->posture.pos.x += a->speed[0];
        }
        if (f >= 1) e->posture.pos.z = 0.0F;   // (all three step alike and stand in the front one's plane from the second record: sp_pikmin_grab_hit 474, sp_pikmin_grab_uthrow 474)
        break;
    case OLC_THROW_B: case OLC_THROW_F: case OLC_THROW_HI: case OLC_THROW_LW:
    case OLC_F_THROW_B: case OLC_F_THROW_F: case OLC_F_THROW_HI: case OLC_F_THROW_LW:
        {
            f32 was = e->posture.pos.x;
            olc_root(w, e);
            a->speed[0] = e->posture.pos.x - was;
        }
        break;
    default:
        break;
    }
    e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
}
