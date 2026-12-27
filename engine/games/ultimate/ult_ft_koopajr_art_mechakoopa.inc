// ult_ft_koopajr_art_mechakoopa.inc — Bowser Jr.'s Mechakoopa (down special; R7-U-MECHAKOOPA, wave PT1219 round 7). Included by ult_article.c after ult_article_throwaway.inc.
// Claims ult.koopajr.mk-*; divergence ult.koopajr.mk-open. Kinds and statuses in ult_ft_koopajr_art_mechakoopa.h.
//
// The item is native code (lua2cpp_item holds only its status table), so its rules are read off the Eden recordings tests/ultimate/sp_koopajr_mk_* and
// sp_koopajr_dwnhit2, with the numbers of the fighter's vl group param_mechakoopa (gravity 0.1, shoot_speed_x 1.7, shoot_brake 0.03, speed_x 1.2, burst_frame 210,
// count_down_frame 60, hop_speed_x 0.3, hop_speed_y 1.6, hop_burst_frame 22, dead_burst_frame 10, shield_lost_frame 60, stop_speed_mul 0.7, stop_brake 0.04, hp 7,
// limit_speed_y 2) and its own scripts (item/mechakoopa/script/animcmd/body/{game,effect,sound}.lc, read with tools/ult/ultlc.py):
//   - INJECTION (0x41, motion "injection"): SPECIAL_LW's generate makes it at param_special_lw (offset_x 2.6 forward, offset_y 1.2 up) of Bowser Jr. at shoot_speed_x along his
//     facing, listed from that record; each later record the speed first (x worn by shoot_brake, y down by gravity to limit_speed_y), then the step. The step that ends
//     under the floor puts it on the floor (0.01 over the line) in GETUP (claim ult.koopajr.mk-shoot; sp_koopajr_dwnhit2 383 .. 388).
//   - GETUP (0x43, "getup", 29 frames) then MOVE (0x44, "move", a 24-frame loop): speed_x along its facing, listed from MOVE's first record, which takes no step; its
//     contact box (game_Hit: 2 damage, angle 80, kbg 100, set knockback 68, size 2.7 at (1.5, 3) of `top`, which lies 1.5 across the screen) from the second. It keeps the
//     throw's way: it does not turn toward a fighter (sp_koopajr_mk_turn: thrown right with Fox to the left, it walks right to the floor's end).
//   - the floor's end: a MOVE record whose step leaves no floor 1.8 ahead of it (3.0 ahead of the step's start) goes to TURN (0x45, "turn", 7 frames) with no speed,
//     and MOVE again the other way (claim ult.koopajr.mk-turn; sp_koopajr_mk_turn 469 .. 476, sp_koopajr_mk_timer 527 .. 534).
//   - the timer: burst_frame from MOVE's first record, one less every record (TURN's too); under count_down_frame it goes to STOP (0x46, "stop", a 7-frame loop) at
//     stop_speed_mul x speed_x, worn by stop_brake a record (the speed first); at 0 it goes off (BORN). Picking it up starts the timer again (claim
//     ult.koopajr.mk-timer; sp_koopajr_mk_timer 437 / 588 / 647, sp_koopajr_mk_hold 474 / 684).
//   - its contact box on a fighter: it clings (the probe's HAVE, motion "hop") to the fighter it hit, at a joint of his (pose-driven: the place is the joint's), through the
//     hit's stop and hop_burst_frame - 1 frames after it, then goes off there (claim ult.koopajr.mk-cling; sp_koopajr_dwnhit2 418 .. 445, sp_koopajr_mk_turn 571 .. 598).
//     On a shield it hops off (HOP_TO_LOST 0x48, "hop": hop_speed_x back, hop_speed_y up, through the shield's stop, then twice gravity a record), lies where it lands
//     (worn by shoot_brake), and is gone shield_lost_frame - 1 frames in (claim ult.koopajr.mk-shield; sp_koopajr_mk_shield 453 .. 515).
//   - a fighter's attack that takes its hp (7) away: DEAD (0x49, "dead") with the HOP_TO_LOST hop, through the attacker's stop, and off dead_burst_frame - 1 frames on
//     (claim ult.koopajr.mk-dead; sp_koopajr_mk_fsmash 474 .. 497). A weaker hit only takes hp (not recorded: divergence ult.koopajr.mk-open).
//   - anyone picks it up from the floor (MOVE, GETUP, TURN, STOP, HOP_TO_LOST: sp_koopajr_mk_hold, _own, _upthrow, _catch) as a light item (HAVE 2, "have", a 39-frame loop)
//     and throws it (THROW 5, "throw", a 39-frame loop): its contact box rides `top`, which turns 12.657 degrees a frame along its facing, 0.02 less each frame; the speed
//     first (x worn 0.0025 a record, y down by gravity), then the step. The thrown one goes off at its first hit or at the floor (claim ult.koopajr.mk-throw;
//     sp_koopajr_mk_catch 507 .. 511, _own 501 .. 523, _upthrow 442 .. 551).
//   - BORN (7, "born", game_Born): the blast (7 damage, angle 50, kbg 70, bkb 70, size 10, fire) at (0, 3) of `top` as it stands, hidden, gone at frame 2 (IT_REMOVE).
//   - effects and sounds (effect.lc / sound.lc): STOP's koopajr_mekakoopa_spark on `top` (effect_Flash), the blast's sys_bomb_a and koopajr_mekakoopa_zenmai
//     (effect_Born), se_koopajr_special_l05_03 (sound_Getup), se_koopajr_special_l02 (sound_Move, a status sound each loop), se_koopajr_special_l06 (sound_Stop),
//     se_common_bomb_m (sound_Born).
#define MK_T(a) ((a)->pkw[0])        // the timer: records left to the blast (-1: not started)
#define MK_C(a) ((a)->pkw[1])        // HOP / HOP_TO_LOST / DEAD: frames counted out of the stop
#define MK_VIC(a) ((a)->pkw[2])      // the clung fighter's entity index + 1
#define MK_HANDBLAST(a) ((a)->pkw[3])   // BORN in a hand: the blast takes its holder too (sp_koopajr_mk_hold 684; a thrown one's spares its thrower, sp_koopajr_mk_upthrow 551)
#define MK_LANDED(a) ((a)->pkw[4])   // HOP_TO_LOST: on the floor (records since the landing + 1)
#define MK_FLASH(a) ((a)->pkw[5])    // the count-down's spark is on
#define MK_HPLAST(a) ((a)->pkw[6])   // the last attack that took hp (attack instance + 1)
#define MK_HP(a) ((a)->pkf[0])       // the hp taken
#define MK_ANG(a) ((a)->pkf[1])      // THROW: the turn of `top`, degrees along its facing
#define MK_SPIN(a) ((a)->pkf[2])     // ... a frame
#define MK_ANG_BORN(a) ((a)->pkf[3]) // the blast's turn of `top`
#define MK_DVX(a) ((a)->pkf[4])      // DEAD: the strike's push, not in the listed speed (hop_speed_x along the attacker's facing: sp_koopajr_mk_fsmash 474 .. 496 steps 0.6 a record with 0.3 listed)
static const u64 kMkInjection = 0x991f1ed54ULL, kMkGetup = 0x5b07d6772ULL, kMkMove = 0x4ef3e3778ULL, kMkTurn = 0x420201547ULL, kMkStop = 0x4b95616b6ULL,
                 kMkHop = 0x30be545deULL, kMkDead = 0x4ed254924ULL, kMkHave = 0x4d27eea40ULL, kMkThrow = 0x54f934137ULL, kMkBorn = 0x444e33ba2ULL;
#define MK_GETUP_LEN 29.0F
#define MK_MOVE_LEN 24.0F
#define MK_TURN_LEN 7.0F
#define MK_STOP_LEN 7.0F
#define MK_HAVE_LEN 39.0F
#define MK_THROW_LEN 39.0F
#define MK_HOP_LEN 15.0F             // (the hop motion holds its last frame, 15: sp_koopajr_mk_shield 471 ..)
#define MK_AHEAD 1.8F                // the floor's end: none 1.8 ahead of the step's end (bracketed 1.351 .. 2.151 by the two recordings' turns)
#define MK_HOP_GRAV 0.2F             // HOP_TO_LOST / DEAD fall 0.2 a record (1.6, 1.4, 1.2 ..: twice param gravity)
#define MK_THROW_BRAKE 0.0025F       // the thrown item's x brake (3.2992, 3.2967, 3.2942: sp_koopajr_mk_catch 507 ..)
#define MK_SPIN0 12.657F             // the thrown item's turn a frame: 12.657 - 0.02 (k - 1) (a fit over sp_koopajr_mk_upthrow's 109 frames, every frame within 0.1 degree)
#define MK_SPIN_DEC 0.02F
#define MK_THROW_SMASH 3.64F         // the forward / back smash throw's speed before throw_item_speed_mul (Fox 3.3610 / 0.92333, Bowser Jr. 3.7369 / 1.02667), 11 degrees up
#define MK_CLING_X 1.70F            // the clinging item's place in the fighter's KneeL joint (sp_koopajr_mk_turn 578 .. 597: constant to 0.01 in every record out of the stop)
#define MK_CLING_Y 0.30F
#define MK_CLING_Z 0.70F
#define MK_THROW_HI 4.1F             // the up smash throw's (Bowser Jr. 4.2093 / 1.02667)

static bool mk_kind(s32 kind) { return kind == ULT_WK_KOOPAJR_MECHAKOOPA; }
static f32 mk_p(World *w, Entity *e, const char *name) { return ult_vl(w, e, "param_mechakoopa", name); }

static void mk_se(World *w, Entity *e, const char *label, u32 flags)
{
    const u64 sh = ult_h40(label);
    u32 sev[USE_NARGS] = { (u32)sh, (u32)(sh >> 32), flags, 0, 0 };
    sim_emit(w, e, ULT_EV_SE, sev, USE_NARGS);
}

static void mk_status_se_stop(World *w, Entity *e)
{
    u32 a[3] = { 0, 0, USTOP_STATUS };
    sim_emit(w, e, ULT_EV_SE_STOP, a, 3);
}

static void mk_set(World *w, Entity *e, s32 status, u64 motion)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_MK_MOVE || a->status == ULT_MK_STOP) mk_status_se_stop(w, e);   // (sound_Move / sound_Stop are PLAY_STATUS: they end with the status)
    a->prev_status = a->status;
    a->status = status;
    a->status_frame = 0;
    a->motion = motion;
    a->frame = 0.0F;
    MK_C(a) = 0;
}

// The spark of the count-down (effect_Flash: EFFECT_FOLLOW koopajr_mekakoopa_spark on top at (0, 3, 0)), off with the blast (effect_FlashOff)
static void mk_flash(World *w, Entity *e, bool on)
{
    UltArticle *a = ult_art(e);
    if (on == (MK_FLASH(a) != 0)) return;
    MK_FLASH(a) = on;
    if (on) ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, ult_h40("koopajr_mekakoopa_spark"), ult_h40("top"), (const f32[3]){ 0.0F, 3.0F, 0.0F }, NULL, 1.0F);
    else ult_fxreq_emit(w, e, UFX_KILL_KIND, 0, ult_h40("koopajr_mekakoopa_spark"), 0, NULL, NULL, 0.0F);
}

// the contact box (game_Hit): 2 damage, angle 80, kbg 100, set knockback 68, size 2.7 at (1.5, 3, 0) of `top` (its x lies across the screen: z -1.5 x the facing)
static void mk_contact_box(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    hitbox_clear_all(&e->hit);
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = 2.0F, hb->angle = 80, hb->kbg = 100.0F, hb->bkb = 0.0F, hb->wkb = 68.0F, hb->radius = 2.7F;
    hb->offset = hb->offset2 = v3(1.5F, 3.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F, hb->trip = 0.0F;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->sound = 2u | 2u << 8;   // (COLLISION_SOUND_ATTR_KICK, ATTACK_SOUND_LEVEL_L)
    hb->move = -1;
    hb->instance = (u32)w->tick * 8u + (u32)entity_index(w, e) + 1u;
    a->hb_attr[0] = H("collision_attr_normal");
    a->no_stale = 1;
}

// the blast (game_Born): 7 damage, angle 50, kbg 70, bkb 70, size 10, fire, at (0, 3, 0) of `top`
static void mk_born(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    mk_flash(w, e, false);
    if (a->status == ULT_MK_HAVE && !MK_VIC(a)) {   // (in a hand: let go; the blast faces as its holder does, sp_koopajr_mk_hold 684)
        Entity *h = pk_holder(w, e);
        if (h) e->posture.facing = h->posture.facing, ult_ext(h)->holds_item = 0;
        MK_HANDBLAST(a) = 1;
    }
    mk_set(w, e, ULT_MK_BORN, kMkBorn);
    MK_ANG_BORN(a) = a->prev_status == ULT_MK_THROW ? MK_ANG(a) : 0.0F;
    MK_VIC(a) = 0;
    a->speed[0] = a->speed[1] = 0.0F;
    a->visible = 0;
    e->situation = SM_AIR;
    hitbox_clear_all(&e->hit);
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = 7.0F, hb->angle = 50, hb->kbg = 70.0F, hb->bkb = 70.0F, hb->wkb = 0.0F, hb->radius = 10.0F;
    hb->offset = hb->offset2 = v3(0.0F, 3.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F, hb->trip = 0.0F;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->sound = 11u | 2u << 8;   // (COLLISION_SOUND_ATTR_BOMB, ATTACK_SOUND_LEVEL_L)
    hb->move = -1;
    hb->instance = (u32)w->tick * 8u + (u32)entity_index(w, e) + 5u;
    a->hb_attr[0] = H("collision_attr_fire");
    a->no_stale = 1;
    {   // placed now: a blast made in the hit phase (a thrown item's contact) is listed in that record (sp_koopajr_mk_own 523)
        f32 bs, bc;
        ult_sincos(MK_ANG_BORN(a) * (ULT_PI / 180.0F), &bs, &bc);
        hb->pos = hb->pos_prev = v3(e->posture.pos.x + (f32)e->posture.facing * 3.0F * bs, e->posture.pos.y + 3.0F * bc, e->posture.pos.z);
        hb->state = SM_HB_FIRST;
    }
    // effect_Born / sound_Born: the blast's two effects at (0, 2.5, 0.1) of `top`, the camera's quake (not modelled), se_common_bomb_m
    f32 sn, cs;
    ult_sincos(MK_ANG_BORN(a) * (ULT_PI / 180.0F), &sn, &cs);
    const f32 lr = (f32)e->posture.facing;
    const f32 p[3] = { e->posture.pos.x + lr * 2.5F * sn, e->posture.pos.y + 2.5F * cs, e->posture.pos.z + 0.1F };
    ult_fxreq_emit(w, e, UFX_REQ, UFX_F_WORLD, ult_h40("sys_bomb_a"), 0, p, NULL, 0.75F);
    ult_fxreq_emit(w, e, UFX_REQ, UFX_F_WORLD, ult_h40("koopajr_mekakoopa_zenmai"), 0, p, NULL, 1.0F);
    mk_se(w, e, "se_common_bomb_m", USE_F_REMAIN);
}

// made by SPECIAL_LW's generate (ArticleModule::generate_article, FIGHTER_KOOPAJR_GENERATE_ARTICLE_MECHAKOOPA): INJECTION, listed from this record
static void mk_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    const f32 lr = (f32)owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->no_stale = 1;
    a->visible = 1;
    a->power_mul = 1.0F;
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    e->situation = SM_AIR;
    e->posture.facing = owner->posture.facing;
    e->art.credit = (s8)entity_index(w, owner);
    for (u32 i = 0; i < 8; i++) a->pkw[i] = 0, a->pkf[i] = 0.0F;
    MK_T(a) = -1;
    hitbox_clear_all(&e->hit);
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_lw", "offset_x"),
                                              owner->posture.pos.y + ult_vl(w, owner, "param_special_lw", "offset_y"), 0.0F);
    a->status = a->prev_status = ULT_MK_INJECTION;
    a->status_frame = 0;
    a->motion = kMkInjection;
    a->frame = 0.0F;
    a->speed[0] = lr * mk_p(w, e, "shoot_speed_x");
    a->speed[1] = 0.0F;
    a->pkw[7] = 2;   // (placed again in the late phase: the game's place is off Bowser Jr. after this record's step, sp_koopajr_dwnhit2 383)
}

// The clung fighter's joint (claim ult.koopajr.mk-cling)
static bool mk_cling_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const s32 vi = MK_VIC(a) - 1;
    if (vi < 0 || vi >= w->nentities) return false;
    Entity *v = &w->entities[vi];
    if (v->kind != SM_KIND_FIGHTER || !entity_live(v)) return false;
    const UltChar *c = ult_char(w, v);
    const s16 j = ult_bone_find(c, ult_h40("kneel"));
    Mat43 pm[SM_MAX_BONES];
    if (j < 0 || ult_pose_world(w, v, pm) <= (u32)j) return false;
    const Mat43 *m = &pm[j];
    Vec3 p;
    p.x = m->m[3][0] + MK_CLING_X * m->m[0][0] + MK_CLING_Y * m->m[1][0] + MK_CLING_Z * m->m[2][0];
    p.y = m->m[3][1] + MK_CLING_X * m->m[0][1] + MK_CLING_Y * m->m[1][1] + MK_CLING_Z * m->m[2][1];
    p.z = m->m[3][2] + MK_CLING_X * m->m[0][2] + MK_CLING_Y * m->m[1][2] + MK_CLING_Z * m->m[2][2];
    e->posture.pos = p;
    return true;
}

// in a hand: the right one (HaveR; the game's place keeps to the right arm, a fixed point of ArmR in every held record of sp_koopajr_mk_hold (Fox) and _own (Bowser Jr.);
// our hand's pose puts HaveR within about a unit of it: divergence ult.koopajr.mk-open)
static void mk_have_place(World *w, Entity *e)
{
    Entity *h = pk_holder(w, e);
    if (!h) return;
    Vec3 p = h->posture.pos;
    if (ult_joint_world(w, h, ult_h40("haver"), &p)) e->posture.pos = p;
}

static void mk_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_MK_BORN) {   // (IT_REMOVE at frame 2: listed at frames 0 and 1)
        a->frame += 1.0F;
        if (a->frame >= 2.0F) remove_weapon(w, e);
        return;
    }
    // the timer (MOVE, TURN, STOP, HAVE in a hand)
    if (MK_T(a) > 0 && (a->status == ULT_MK_MOVE || a->status == ULT_MK_TURN || a->status == ULT_MK_STOP || (a->status == ULT_MK_HAVE && !MK_VIC(a)))) {
        MK_T(a)--;
        if (MK_T(a) <= 0) { mk_born(w, e); return; }
        if (MK_T(a) < (s32)mk_p(w, e, "count_down_frame")) mk_flash(w, e, true);
    }
    switch (a->status) {
    case ULT_MK_INJECTION:
        a->frame += 1.0F;
        a->speed[0] = t3_brake(a->speed[0], mk_p(w, e, "shoot_brake"));
        a->speed[1] -= mk_p(w, e, "gravity");
        if (a->speed[1] < -mk_p(w, e, "limit_speed_y")) a->speed[1] = -mk_p(w, e, "limit_speed_y");
        break;
    case ULT_MK_GETUP:
        a->frame += 1.0F;
        if (a->frame >= MK_GETUP_LEN) {   // MOVE: the speed listed from here, the first step on the next record
            mk_set(w, e, ULT_MK_MOVE, kMkMove);
            a->speed[0] = (f32)e->posture.facing * mk_p(w, e, "speed_x");
            if (MK_T(a) < 0) MK_T(a) = (s32)mk_p(w, e, "burst_frame");
            mk_se(w, e, "se_koopajr_special_l02", USE_F_STATUS);
        }
        break;
    case ULT_MK_MOVE:
        a->frame += 1.0F;
        if (a->frame >= MK_MOVE_LEN) {
            a->frame -= MK_MOVE_LEN;
            mk_se(w, e, "se_koopajr_special_l02", USE_F_STATUS);   // (the motion's loop runs sound_Move again)
        }
        if (e->hit.hb[0].state == SM_HB_OFF) mk_contact_box(w, e);
        break;
    case ULT_MK_TURN:
        a->frame += 1.0F;
        if (a->frame >= MK_TURN_LEN) {
            e->posture.facing = (s8)-e->posture.facing;
            mk_set(w, e, ULT_MK_MOVE, kMkMove);
            a->speed[0] = (f32)e->posture.facing * mk_p(w, e, "speed_x");
            mk_se(w, e, "se_koopajr_special_l02", USE_F_STATUS);
        }
        break;
    case ULT_MK_STOP:
        a->frame += 1.0F;
        if (a->frame >= MK_STOP_LEN) {
            a->frame -= MK_STOP_LEN;
            mk_se(w, e, "se_koopajr_special_l06", USE_F_STATUS);
        }
        a->speed[0] = t3_brake(a->speed[0], mk_p(w, e, "stop_brake"));
        break;
    case ULT_MK_HAVE:
        if (MK_VIC(a)) {   // clinging: the hop's frames, then the blast where it is
            MK_C(a)++;
            a->frame = (f32)MK_C(a);
            if (MK_C(a) >= (s32)mk_p(w, e, "hop_burst_frame") - 1) {   // (the blast stands on the joint as the fighter's record ends: placed in the late phase, sp_koopajr_dwnhit2 445)
                const s32 vic = MK_VIC(a);
                mk_born(w, e);
                MK_VIC(a) = vic, a->pkw[7] = 3;
            }
            return;
        }
        a->frame += 1.0F;
        if (a->frame >= MK_HAVE_LEN) a->frame -= MK_HAVE_LEN;
        break;
    case ULT_MK_HOP_TO_LOST:
    case ULT_MK_DEAD:
        MK_C(a)++;
        if (a->frame < MK_HOP_LEN || a->status == ULT_MK_DEAD) a->frame += 1.0F;
        if (a->status == ULT_MK_HOP_TO_LOST && MK_C(a) >= (s32)mk_p(w, e, "shield_lost_frame") - 1) {   // (gone: not listed from this record, sp_koopajr_mk_shield 515)
            ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, ult_h40("sys_erace_smoke"), ult_h40("top"), NULL, NULL, 1.0F);
            mk_se(w, e, "se_item_item_vanish", 0);
            remove_weapon(w, e);
            return;
        }
        if (MK_LANDED(a)) {   // on the floor: the x worn by shoot_brake, the y listed falling on (0.2 once, then 0.1 to limit_speed_y)
            a->speed[0] = t3_brake(a->speed[0], mk_p(w, e, "shoot_brake"));
            a->speed[1] -= MK_LANDED(a) == 1 ? MK_HOP_GRAV : mk_p(w, e, "gravity");
            MK_LANDED(a)++;
        } else {
            a->speed[1] -= MK_HOP_GRAV;
        }
        if (a->speed[1] < -mk_p(w, e, "limit_speed_y")) a->speed[1] = -mk_p(w, e, "limit_speed_y");
        if (a->status == ULT_MK_DEAD && MK_C(a) >= (s32)mk_p(w, e, "dead_burst_frame") - 1) a->pkw[7] = 1;   // (its last step still runs: the blast stands where this record's step ends, sp_koopajr_mk_fsmash 497)
        break;
    case ULT_MK_THROW:
        a->frame += 1.0F;
        if (a->frame >= MK_THROW_LEN) a->frame -= MK_THROW_LEN;
        MK_ANG(a) += MK_SPIN(a);
        MK_SPIN(a) -= MK_SPIN_DEC;
        a->speed[0] = t3_brake(a->speed[0], MK_THROW_BRAKE);
        a->speed[1] -= mk_p(w, e, "gravity");
        if (a->speed[1] < -mk_p(w, e, "limit_speed_y")) a->speed[1] = -mk_p(w, e, "limit_speed_y");
        break;
    default: break;
    }
}

static void mk_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const Stage *st = world_stage(w);
    switch (a->status) {
    case ULT_MK_INJECTION:
    case ULT_MK_THROW: {
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->situation = SM_AIR;
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        f32 y = 0.0F;
        if (a->speed[1] < 0.0F && t3_floor(w, e, 0.0F, &y)) {
            e->posture.pos.y = y;
            if (a->status == ULT_MK_THROW) { mk_born(w, e); break; }   // (a thrown one goes off at the floor: sp_koopajr_mk_upthrow 551)
            mk_set(w, e, ULT_MK_GETUP, kMkGetup);
            a->speed[0] = a->speed[1] = 0.0F;
            e->situation = SM_GROUND;
            mk_se(w, e, "se_koopajr_special_l05_03", 0);
        }
        break;
    }
    case ULT_MK_MOVE:
    case ULT_MK_STOP: {
        if (a->status_frame == 0) break;   // (MOVE's first record lists the speed and takes no step)
        const f32 vx = a->status == ULT_MK_MOVE ? (f32)e->posture.facing * mk_p(w, e, "speed_x") : a->speed[0];
        e->posture.pos.x += vx;
        e->kin.ch[KIN_SELF] = v3(vx, 0.0F, 0.0F);
        e->situation = SM_GROUND;
        if (a->status != ULT_MK_MOVE) break;
        // the count-down, then the floor's end (the step of the record is taken first: sp_koopajr_mk_timer 588, sp_koopajr_mk_turn 469)
        if (MK_T(a) >= 0 && MK_T(a) < (s32)mk_p(w, e, "count_down_frame")) {
            mk_set(w, e, ULT_MK_STOP, kMkStop);
            hitbox_clear_all(&e->hit);
            a->speed[0] = (f32)e->posture.facing * mk_p(w, e, "speed_x") * mk_p(w, e, "stop_speed_mul");
            mk_se(w, e, "se_koopajr_special_l06", USE_F_STATUS);
            break;
        }
        f32 fd = 0.0F;
        if (env_floor_below(w, (Vec2){ e->posture.pos.x + (f32)e->posture.facing * MK_AHEAD, e->posture.pos.y + 1.0F }, &fd) < 0 || fd > 1.5F) {
            mk_set(w, e, ULT_MK_TURN, kMkTurn);
            hitbox_clear_all(&e->hit);
            a->speed[0] = 0.0F;
        }
        break;
    }
    case ULT_MK_HOP_TO_LOST:
    case ULT_MK_DEAD: {
        const f32 dvx = a->status == ULT_MK_DEAD ? MK_DVX(a) : 0.0F;
        e->posture.pos.x += a->speed[0] + dvx;
        if (!MK_LANDED(a)) e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], MK_LANDED(a) ? 0.0F : a->speed[1], 0.0F);
        f32 y = 0.0F;
        if (!MK_LANDED(a) && a->speed[1] < 0.0F && t3_floor(w, e, 0.01F, &y)) {   // (a step that ends on the floor's line lands too: sp_koopajr_mk_shield 471, 1.41 - 1.4)
            e->posture.pos.y = y - 0.01F;
            e->situation = SM_GROUND;
            MK_LANDED(a) = 1;
        }
        if (a->status == ULT_MK_DEAD && a->pkw[7]) { a->pkw[7] = 0; mk_born(w, e); }
        break;
    }
    case ULT_MK_HAVE:
        if (!MK_VIC(a)) mk_have_place(w, e);
        break;
    default: break;
    }
    if (st && e->posture.pos.y < st->blast.bottom && a->status != ULT_MK_BORN) remove_weapon(w, e);
}

// the boxes ride `top`: the contact box 1.5 across the screen and 3 up, turned with the thrown item; the blast's (0, 3) turned as it went off
static void mk_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    (void)w;
    Hitbox *hb = &e->hit.hb[0];
    if (hb->state == SM_HB_OFF) return;
    const f32 lr = (f32)e->posture.facing;
    const f32 ang = a->status == ULT_MK_THROW ? MK_ANG(a) : a->status == ULT_MK_BORN ? MK_ANG_BORN(a) : 0.0F;
    f32 sn, cs;
    ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
    const f32 oy = hb->offset.y;
    const Vec3 p = v3(e->posture.pos.x + lr * oy * sn, e->posture.pos.y + oy * cs, e->posture.pos.z - lr * hb->offset.x);
    if (hb->state == SM_HB_NEW) hb->pos = hb->pos_prev = p, hb->state = SM_HB_FIRST;
    else hb->pos_prev = hb->pos, hb->pos = p, hb->state = SM_HB_SWEPT;
}

// the tick's late phase: the clinging item rides the fighter's joint as this tick's pose stands (its stop included)
static void mk_late(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->ended) return;
    if (a->pkw[7] == 2) {   // the made record: off Bowser Jr. where his step put him
        a->pkw[7] = 0;
        const Entity *own = (e->art.credit >= 0 && e->art.credit < w->nentities) ? &w->entities[e->art.credit] : NULL;
        if (own && own->kind == SM_KIND_FIGHTER && a->status == ULT_MK_INJECTION)
            e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + (f32)e->posture.facing * ult_vl(w, (Entity *)own, "param_special_lw", "offset_x"),
                                                      own->posture.pos.y + ult_vl(w, (Entity *)own, "param_special_lw", "offset_y"), 0.0F);
        return;
    }
    if (a->pkw[7] == 3) {   // the clinging item's blast: on the joint as the record ends, its box with it
        a->pkw[7] = 0;
        (void)mk_cling_place(w, e);
        MK_VIC(a) = 0;
        Hitbox *hb = &e->hit.hb[0];
        if (hb->state != SM_HB_OFF) hb->pos = hb->pos_prev = v3(e->posture.pos.x, e->posture.pos.y + hb->offset.y, e->posture.pos.z);
        return;
    }
    if (a->status != ULT_MK_HAVE || !MK_VIC(a)) return;
    if (!mk_cling_place(w, e)) { MK_VIC(a) = 0; mk_born(w, e); }   // (the fighter is gone: it goes off where it is; not recorded)
}

// its box met somebody: the contact box clings to the fighter it hit (or hops off a shield), the thrown one goes off
static void mk_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_MK_THROW && (a->hit_victim >= 0 || a->shield_victim >= 0)) { mk_born(w, e); return; }
    if (a->status != ULT_MK_MOVE) return;
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER) {
        const s32 lag = t3_victim_lag(w, e);
        mk_set(w, e, ULT_MK_HAVE, kMkHop);
        MK_VIC(a) = a->hit_victim + 1;
        a->hitlag = lag;
        a->speed[0] = a->speed[1] = 0.0F;
        e->situation = SM_AIR;
        hitbox_clear_all(&e->hit);
        (void)mk_cling_place(w, e);
        return;
    }
    if (a->shield_victim >= 0 && a->shield_victim < w->nentities && w->entities[a->shield_victim].kind == SM_KIND_FIGHTER) {
        Entity *sv = &w->entities[a->shield_victim];   // (the shield's stop, as the fighter's: 3 for 3 in sp_koopajr_mk_shield 453)
        const s32 lag = ult_hitstop_frames(w, sv, e->hit.hb[0].damage, e->hit.hb[0].hitlag_mul * ult_shield_hitstop_mul(w, sv)) - 1;
        mk_set(w, e, ULT_MK_HOP_TO_LOST, kMkHop);
        a->hitlag = lag > 0 ? lag : 0;
        a->speed[0] = -(f32)e->posture.facing * mk_p(w, e, "hop_speed_x");
        a->speed[1] = mk_p(w, e, "hop_speed_y");
        MK_LANDED(a) = 0;
        e->situation = SM_AIR;
        hitbox_clear_all(&e->hit);
    }
}

// --- items: lying, picked up, thrown -------------------------------------------------------------------------------------------------------------------------------------------

static bool mk_lying(const Entity *e)
{
    const s32 s = ult_cart(e)->status;
    return s == ULT_MK_GETUP || s == ULT_MK_MOVE || s == ULT_MK_TURN || s == ULT_MK_STOP || s == ULT_MK_HOP_TO_LOST;
}

static void mk_pickup(World *w, Entity *f, Entity *e)
{
    UltArticle *a = ult_art(e);
    (void)f;
    mk_set(w, e, ULT_MK_HAVE, kMkHave);
    hitbox_clear_all(&e->hit);
    a->speed[0] = a->speed[1] = 0.0F;
    MK_VIC(a) = 0;
    // the timer starts again (burst_frame from the pickup's record; the item's own update skips this one: sp_koopajr_mk_hold 474 / 684)
    MK_T(a) = (s32)mk_p(w, e, "burst_frame") - 1;
    mk_flash(w, e, false);
}

// a fighter's throw of the held item (ult_item_throw): THROW from the script's offset along the throw's direction (claim ult.koopajr.mk-throw)
static void mk_throw(World *w, Entity *owner, Entity *e, f32 ox, f32 oy)
{
    UltArticle *a = ult_art(e);
    const f32 lr = (f32)owner->posture.facing;
    const UltMotionDef *md = ult_motion_def(w, owner, ult_cext(owner)->motion);
    const u64 k = md ? md->kind : 0;
    f32 ang = 11.0F, sp = MK_THROW_SMASH, sn, cs;
    // (a back throw has turned the thrower by its release: the item goes his new way, sp_koopajr_mk_own 501)
    if (k == H("item_light_throw_hi") || k == H("item_light_throw_hi4") || k == H("item_light_throw_air_hi") || k == H("item_light_throw_air_hi4")) ang = 90.0F, sp = MK_THROW_HI;
    else if (k == H("item_light_throw_lw") || k == H("item_light_throw_lw4") || k == H("item_light_throw_air_lw") || k == H("item_light_throw_air_lw4")) ang = 270.0F, sp = MK_THROW_HI;
    ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
    sp *= ult_fp(w, owner, "throw_item_speed_mul");
    ult_ext(owner)->holds_item = 0;
    e->posture.facing = owner->posture.facing;
    e->art.credit = (s8)entity_index(w, owner);
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, 0.0F);
    e->situation = SM_AIR;
    mk_set(w, e, ULT_MK_THROW, kMkThrow);
    a->speed[0] = lr * sp * cs;
    a->speed[1] = sp * sn;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    MK_ANG(a) = 0.0F;
    MK_SPIN(a) = MK_SPIN0;
    mk_flash(w, e, false);
    mk_contact_box(w, e);
    a->fresh = 1;
}

// --- a fighter's attack on it (ult_hit.c strike_items) -----------------------------------------------------------------------------------------------------------------------

static bool mk_strikable(const World *w, const Entity *art, f32 *r)
{
    const UltArticle *a = ult_cart(art);
    (void)w;
    if (a->ended || a->pending || a->fresh || a->hitlag > 0) return false;
    if (!(a->status == ULT_MK_GETUP || a->status == ULT_MK_MOVE || a->status == ULT_MK_TURN || a->status == ULT_MK_STOP || a->status == ULT_MK_INJECTION)) return false;
    *r = 4.0F;   // (hit_data_mechakoopa: a sphere of 4 at (0, 3, 0) of top)
    return true;
}

static bool mk_struck(World *w, Entity *art, Entity *atk, u32 hbi)
{
    UltArticle *a = ult_art(art);
    const Hitbox *hb = &atk->hit.hb[hbi];
    if (art->art.credit >= 0 && art->art.credit < w->nentities && &w->entities[art->art.credit] == atk) return false;   // (its owner's attacks pass through it: not recorded)
    const s32 inst = (s32)(ult_cext(atk)->attack_instance * 4096u + (ult_cext(atk)->status_serial & 4095u)) + 1;
    if (MK_HPLAST(a) == inst) return false;
    MK_HPLAST(a) = inst;
    MK_HP(a) += hb->damage;
    UltExt *x = ult_ext(atk);
    const s32 n = ult_hitstop_frames(w, atk, ult_stale_damage(w, atk, hb, false), hb->hitlag_mul);
    if (n - 1 > x->stop_hit) {
        x->stop_hit = n - 1;
        x->stop_hit_total = n - 1;
        x->stop_frame0 = x->frame;
        x->stop_age = 0;
    }
    x->jostle_ignore = (s32)ult_cp(w, atk, "hit_stop_invalid_jostle_frame");
    if (MK_HP(a) < mk_p(w, art, "hp")) return true;   // (a hit under its hp: not recorded, divergence ult.koopajr.mk-open)
    // DEAD: the hop of HOP_TO_LOST, through the attacker's stop (14 for 14: sp_koopajr_mk_fsmash 474)
    mk_status_se_stop(w, art);
    mk_set(w, art, ULT_MK_DEAD, kMkDead);
    a->hitlag = x->stop_hit;
    a->speed[0] = -(f32)art->posture.facing * mk_p(w, art, "hop_speed_x");
    a->speed[1] = mk_p(w, art, "hop_speed_y");
    MK_DVX(a) = (f32)atk->posture.facing * mk_p(w, art, "hop_speed_x");
    art->posture.pos.x += MK_DVX(a);   // (the push moves it in the strike's record already: -53.85 - 1.2 + 0.3, sp_koopajr_mk_fsmash 474)
    MK_LANDED(a) = 0;
    art->situation = SM_AIR;
    hitbox_clear_all(&art->hit);
    mk_flash(w, art, false);
    return true;
}
