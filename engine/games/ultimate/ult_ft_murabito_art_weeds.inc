// ult_ft_murabito_art_weeds.inc — Villager's weeds (down tilt) and firework (up smash) (research/ultimate/status_interpreter.md section 69b). Included at the end of ult_article_tier1.inc;
// the dispatch lines are the `vfw_kind` ones inside the wt_* functions of ult_ft_murabito_art_tree.inc (they ride Timber's dispatch points) and the one in ult_article_place.
//
// What the recordings show (sp_murabito_nrm_dtilt_jab, sp_murabito_nrm_usmash_dsmash_ftilt; claims ult.w53b.*; the lifted lua has no status for either: the weeds' only status plays "ready", the
// firework is a script-and-motion article with no animation file):
//  - the weed (WEAPON_KIND 254) is made at frame 1 of the down tilt (generate_article, FIGHTER_MURABITO_GENERATE_ARTICLE_WEEDS 5), plays "ready" (no clip: its place stays), and the script removes it at
//    frame 9 (ArticleModule::remove): eight records;
//  - the firework (251, article 3) is made at frame 4 of the up smash 3.97 ahead of the fighter on the floor, plays "ready" ten frames (its place rises at frame 8), is shot by the script's
//    ArticleModule::shoot (the "shoot" motion, game_shoot: four 1.5 boxes in four 2-frame bursts and the 4.6 burst at frame 19) and goes at frame 30 of that motion (notify_event_msc_cmd 0x199c462b5d);
//    its motion stands still through its owner's hit stop (the records of a smash that hits at its frame 12 show the "ready" frame 8 four times);
//  - the node ("top") is turned about the item's place by the tumbling of the firework: the boxes' offsets are rotated by an angle that is read at the ten frames the boxes are up (a table: its
//    values are a damped wobble, 14.5 degrees at frame 4 down to -2.4 at frame 16), and the item's place follows a smooth rise and fall over the floor (tables, claim ult.w53b.firework-path).

enum { VFW_READY = 0, VFW_SHOOT = 1, VFW_LIFE = 30 };

// the item's height over the floor by the motion's frame (read off the record of sp_murabito_nrm_usmash_dsmash_ftilt 459 .. 501)
static const f32 kVfwReadyDy[10] = { 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.807256F, 2.074403F };
static const f32 kVfwShootDy[30] = {
    2.297184F, 2.479071F, 2.623507F, 2.733936F, 2.813827F, 2.866608F, 2.895751F, 2.904698F, 2.894537F, 2.861384F, 2.801223F, 2.710035F, 2.583822F, 2.41856F, 2.21024F,
    1.95485F, 1.648378F, 1.024187F, 0.2979F, 0.099297F, 0.067828F, 0.035468F, 0.010198F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F,
};
// the node's turn (degrees) at the frames the boxes are up: 3 4 | 7 8 | 11 12 | 15 16 | 19 20
static const struct { s32 af; f32 deg; } kVfwTurn[10] = {
    { 3, 7.98728F }, { 4, 14.52081F }, { 7, 4.56568F }, { 8, 3.44002F }, { 11, 0.54652F }, { 12, -0.24234F }, { 15, -2.0381F }, { 16, -2.43107F }, { 19, -2.95149F }, { 20, -2.37581F },
};

// PB-W-U-DESYNC4: the dash attack's flowerpot and the forward smash's bowling ball (lua2cpp_murabito murabito_flowerpot CARRIED / THROWED / BURST, murabito_bowlingball; claims
// ult.murabito.flowerpot, ult.murabito.bowlingball). Made by the fighter's game script (generate_article at frame 2) in CARRIED (0), held on the hand; ArticleModule::shoot lets
// it go: THROWED (1, kinetic MURABITO_FLOWERPOT_THROW: param_flowerpot speed_x / speed_y, the x speed worn by decel, the fall by gravity to limit_gravity; game_throwed's box from its
// first record) or the ball's FALL (1: param_bowlingball accel to limit_speed straight down; game_fall's box at its frame 5). Each stops for its hit (the victim's stop less one) and
// passes on (is_penetration). The pot is gone at the end of its life; the ball lands on its 3-radius circle (map_collision_bowlingball) into BURST (2, no box), gone at its frame 40
// (game_burst's notify_event_msc_cmd 0x199c462b5d).
enum { VFP_CARRIED = 0, VFP_THROWED = 1, VFP_BURST = 2 };
static bool vfp_pot(s32 k) { return k == ULT_WK_MURABITO_FLOWERPOT || k == ULT_WK_SHIZUE_POT; }   // (Isabelle's dash attack pot is his: param_pot = param_flowerpot, claim ult.r6.shizue-pot)
static bool vfp_kind(s32 k) { return vfp_pot(k) || k == ULT_WK_MURABITO_BOWLINGBALL; }
static bool vfw_kind(s32 k) { return k == ULT_WK_MURABITO_FIREWORK || k == ULT_WK_MURABITO_WEEDS || vfp_kind(k); }

// CARRIED: both rest on the HaveR joint (exact over fx sweep murabito dash 923 .. 929 and fsmash 1064 .. 1082)
static void vfp_carry(World *w, Entity *e)
{
    const Entity *own = world_entity(w, e->art.spawner);
    Vec3 hr;
    if (!own || own->kind != SM_KIND_FIGHTER || !ult_joint_world(w, own, H("haver"), &hr)) return;
    e->posture.pos_prev = e->posture.pos;
    e->posture.pos = v3(hr.x, hr.y, 0.0F);
}

static void vfp_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    a->pending = 0;
    a->fresh = 1;
    a->visible = 1;
    e->posture.facing = owner->posture.facing;
    e->situation = SM_GROUND;   // (the first record lists it on the ground, the next ones in the air)
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    vfp_carry(w, e);
    e->posture.pos_prev = e->posture.pos;
    a->init_life = a->life = 0;   // (THROWED's main sets the pot's life: the records of CARRIED show 0)
    e->art.life = 0.0F;
    if (d->kind == ULT_WK_SHIZUE_POT) {   // (Isabelle's pot: the probe's presentation range, listed after the traces that came before it)
        ult_world(w)->items_spawned--;
        e->art.id = PRP_ID0 + ult_world(w)->cosm_spawned++;
    }
    set_status(w, e, VFP_CARRIED);
}

static void vfw_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (vfp_kind(d->kind)) { vfp_generate(w, owner, e, d); return; }
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;
    a->visible = 1;
    e->posture.facing = owner->posture.facing;
    e->situation = SM_GROUND;   // (the first record lists it on the ground; the next ones in the air)
    if (d->kind == ULT_WK_MURABITO_FIREWORK) e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 3.9720F, owner->posture.pos.y, 0.0F);   // (sp_murabito_nrm_usmash_dsmash_ftilt 459: 3.972 ahead)
    else e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 13.9020F, owner->posture.pos.y, 0.0F);   // (sp_murabito_nrm_dtilt_jab 452: the weed is pulled 13.902 ahead of where he stood when the script made it; a fit: the hand's reach in the first frames)
    a->pkf[0] = owner->posture.pos.y;   // the floor line it stands on
    set_status(w, e, VFW_READY);
}

static void vfw_status(World *w, Entity *e, s32 status)
{
    (void)w;
    UltArticle *a = ult_art(e);
    if (vfp_kind(e->art.kind)) {   // (CARRIED: the pot's "carried", the ball's "wait"; THROWED / FALL and BURST start their scripts in vfw_shoot / vfp_land)
        a->pkw[0] = status;
        if (status == VFP_CARRIED) {
            memset(&e->scripts[0], 0, sizeof e->scripts[0]);
            a->motion = vfp_pot(e->art.kind) ? H("carried") : H("wait");
            a->frame = 0.0F;
        }
        return;
    }
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    a->motion = H("ready");
    a->frame = 0.0F;
    a->pkw[0] = VFW_READY;
}

// ArticleModule::shoot: the "shoot" motion from its frame 0 (the record of the change shows frame 0, and the log's state stays 0)
static void vfw_shoot(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (vfp_kind(e->art.kind)) {
        if (a->pkw[0] != VFP_CARRIED) return;
        const bool pot = vfp_pot(e->art.kind);
        const char *pp = e->art.kind == ULT_WK_SHIZUE_POT ? "param_pot" : "param_flowerpot";
        set_status(w, e, VFP_THROWED);
        xart_motion(w, e, pot ? "throwed" : "fall", pot ? "game_throwed" : "game_fall");
        a->speed[0] = pot ? (f32)e->posture.facing * ult_vl(w, e, pp, "speed_x") : 0.0F;
        a->speed[1] = pot ? ult_vl(w, e, pp, "speed_y") : -ult_vl(w, e, "param_bowlingball", "speed");
        a->init_life = a->life = pot ? (s32)ult_vl(w, e, pp, "life") : 120;   // (the ball has no life param: its records count down from 120, fx sweep murabito fsmash 1082)
        e->art.life = (f32)a->life;
        a->pkw[7] = (s32)w->tick;   // (the record of the shoot shows the hand's place and frame 0; the flight starts with the next)
        a->notest = 1;   // (the record of the throw is not tested: Mario is hit in the next, fx sweep murabito dash 930 against 929)
        return;
    }
    if (a->pkw[0] != VFW_READY) return;
    a->pkw[0] = VFW_SHOOT;
    xart_motion(w, e, "shoot", "game_shoot");
    a->pkw[7] = (s32)w->tick;
}

static void vfw_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const Entity *own = world_entity(w, e->art.spawner);
    if (own && own->kind == SM_KIND_FIGHTER && ult_cext(own)->stopped && ult_cext(own)->stopped_by_hit) { a->frozen = 1; return; }   // (its owner's hit stop: the motion stands still)
    e->situation = SM_AIR;
    if (vfp_kind(e->art.kind)) {
        if (a->pkw[7] == (s32)w->tick && a->pkw[0] == VFP_THROWED) return;
        f32 was = a->frame;
        a->frame += a->rate;
        if (a->pkw[0] == VFP_CARRIED) return;
        if (a->pkw[0] == VFP_BURST) e->situation = SM_GROUND;
        script_step(w, e, &e->scripts[0], a->rate, was);
        if (a->pkw[0] == VFP_BURST && a->frame >= 40.0F) { remove_weapon(w, e); return; }   // (game_burst: notify_event_msc_cmd 0x199c462b5d at frame 40)
        if (a->pkw[0] != VFP_BURST && --a->life <= 0) { remove_weapon(w, e); return; }   // (BURST counts no life: fx sweep murabito fsmash 1108 ..)
        e->art.life = (f32)a->life;
        return;
    }
    if (a->pkw[7] == (s32)w->tick && a->pkw[0] == VFW_SHOOT) return;   // (the shoot's own record stays at frame 0)
    f32 was = a->frame;
    a->frame += a->rate;
    if (e->art.kind != ULT_WK_MURABITO_FIREWORK) return;
    if (a->pkw[0] == VFW_READY) {
        if (a->frame >= 10.0F) a->frame = 9.0F;   // (the "ready" motion is ten frames and holds its last until the shoot)
    } else {
        script_step(w, e, &e->scripts[0], a->rate, was);
        if (a->frame >= (f32)VFW_LIFE) remove_weapon(w, e);   // (game_shoot's notify_event_msc_cmd at frame 30)
    }
}

// The rise and fall over the floor, by the displayed frame of the motion
static void vfw_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (vfp_kind(e->art.kind)) {
        if (a->frozen || a->ended) return;
        if (a->pkw[0] == VFP_CARRIED || (a->pkw[7] == (s32)w->tick && a->pkw[0] == VFP_THROWED)) { vfp_carry(w, e); return; }
        if (a->pkw[0] != VFP_THROWED) return;
        e->posture.pos_prev = e->posture.pos;
        if (vfp_pot(e->art.kind)) {   // (the decel and the gravity come before the step: 929 -> 930 of the sweep's dash, (-2, 0.1) -> (-1.991, 0.01))
            const char *pp = e->art.kind == ULT_WK_SHIZUE_POT ? "param_pot" : "param_flowerpot";
            const f32 dc = ult_vl(w, e, pp, "decel"), g = ult_vl(w, e, pp, "gravity"), lim = ult_vl(w, e, pp, "limit_gravity");
            if (a->speed[0] > 0.0F) a->speed[0] = a->speed[0] - dc < 0.0F ? 0.0F : a->speed[0] - dc;
            else if (a->speed[0] < 0.0F) a->speed[0] = a->speed[0] + dc > 0.0F ? 0.0F : a->speed[0] + dc;
            a->speed[1] -= g;
            if (a->speed[1] < -lim) a->speed[1] = -lim;
        } else {
            a->speed[1] -= ult_vl(w, e, "param_bowlingball", "accel");
            const f32 lim = ult_vl(w, e, "param_bowlingball", "limit_speed");
            if (a->speed[1] < -lim) a->speed[1] = -lim;
        }
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        const f32 fl = wt_floor(w, e->posture.pos.x, e->posture.pos_prev.y);
        if (e->art.kind == ULT_WK_MURABITO_BOWLINGBALL) {
            const f32 r = ult_vl(w, e, "map_collision_bowlingball", "radius");
            if (a->speed[1] < 0.0F && fl < e->posture.pos_prev.y && e->posture.pos.y - r <= fl) {   // (it lands: BURST on the floor, its circle resting on it, sweep 1107: y 3.01)
                e->posture.pos.y = fl + 0.0102595F + r;   // (the floor line's 0.0103 as the fighters' feet)
                a->speed[0] = a->speed[1] = 0.0F;
                set_status(w, e, VFP_BURST);
                xart_motion(w, e, "burst", "game_burst");
                hitbox_clear_all(&e->hit);
                e->situation = SM_GROUND;
            }
        } else if (a->pkw[6] || (a->speed[1] < 0.0F && fl < e->posture.pos_prev.y && e->posture.pos.y <= fl)) {
            // the pot breaks on the floor: listed (and moving) in the record it reaches it and the next, gone in the one after (fx sweep murabito dash 947 .. 949; its BURST is not modelled)
            if (++a->pkw[6] == 1) a->motion = H("burst");   // (PT1219 round 6: the frame runs on, the records show it; its BURST's motion keys effect_burst / sound_burst, the shards and the crash: sp_shizue_r6_sling_pot 661)
            if (a->pkw[6] >= 3) remove_weapon(w, e);
        }
        return;
    }
    if (e->art.kind != ULT_WK_MURABITO_FIREWORK || a->frozen) return;
    s32 af = (s32)a->frame;
    f32 dy = 0.0F;
    if (a->pkw[0] == VFW_READY) dy = af >= 0 && af < 10 ? kVfwReadyDy[af] : kVfwReadyDy[9];
    else dy = af >= 0 && af < 30 ? kVfwShootDy[af] : 0.0F;
    e->posture.pos_prev = e->posture.pos;
    e->posture.pos.y = a->pkf[0] + dy;
}

// ref: game_shoot's boxes sit on the node `top`, turned about the item's place by the firework's tumble (claim ult.w53b.firework-path); the model faces the fighter's way, so the node's x runs with the facing
static void vfw_place(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    if (vfp_kind(e->art.kind)) {
        if (a->ended || a->pending) return;
        // the pot's box rides Have, whose turn at the throw leans the script's 2.5 up forward and back: (0.6968, 0.6485, -0.3071) of it along (forward, up, z), fx sweep murabito dash
        // 929 .. 948 (a fit; the lean is the hand's at the release, not read). The ball's sits on its place.
        const bool pot = vfp_pot(e->art.kind);
        const f32 lr = (f32)e->posture.facing;
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            Hitbox *hb = &e->hit.hb[i];
            if (hb->state == SM_HB_OFF) continue;
            const f32 o = hb->offset.y;
            Vec3 p = pot ? v3(e->posture.pos.x + lr * 0.6968F * o, e->posture.pos.y + 0.6485F * o, -0.3071F * o) : v3(e->posture.pos.x + lr * hb->offset.z, e->posture.pos.y + o, 0.0F);
            if (hb->state == SM_HB_NEW || a->frozen) {
                hb->pos_prev = hb->state == SM_HB_NEW ? p : hb->pos;
                hb->pos = p;
                if (hb->state == SM_HB_NEW) hb->state = SM_HB_FIRST;
                continue;
            }
            hb->pos_prev = hb->pos;
            hb->pos = p;
            hb->state = SM_HB_SWEPT;
        }
        return;
    }
    if (e->art.kind != ULT_WK_MURABITO_FIREWORK || a->ended || a->pending || a->frozen) return;
    f32 deg = 0.0F;
    s32 af = (s32)a->frame;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kVfwTurn); i++)
        if (kVfwTurn[i].af == af) deg = kVfwTurn[i].deg;
    f32 sn, cs;
    ult_sincos(deg * (ULT_PI / 180.0F), &sn, &cs);
    f32 s = -(f32)e->posture.facing;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        f32 ox = hb->offset.x, oy = hb->offset.y;
        Vec3 p = v3(e->posture.pos.x + s * (ox * cs - oy * sn), e->posture.pos.y + ox * sn + oy * cs, e->posture.pos.z);
        if (hb->state == SM_HB_NEW) {
            hb->pos = hb->pos_prev = p;
            hb->state = SM_HB_FIRST;
        } else {
            hb->pos_prev = hb->pos;
            hb->pos = p;
            hb->state = SM_HB_SWEPT;
        }
    }
}

// Timber's seed (WEAPON_KIND_MURABITO_SEED, ult_article_tier1.inc): a model that hangs on the fighter's own motion for its eleven records, at the same offset from him whatever he is doing
// (sp_murabito_timber and sp_murabito_w51e_timbershield, where he slides in a run brake, give one offset table by the record: claim ult.w53b.seed-path). A fit: from the hand it lifts and swings out
// ahead (9.5 at the last record) and falls to the floor where the sprout grows.
static const f32 kVfwSeedFwd[11] = { -1.86368F, -0.899426F, -0.314068F, 0.16073F, 0.476536F, 0.83168F, 2.256245F, 5.36325F, 7.606415F, 8.688725F, 9.517012F };
static const f32 kVfwSeedY[11] = { 3.256203F, 3.289171F, 3.517199F, 3.914333F, 4.208608F, 4.580772F, 4.473328F, 3.630216F, 2.191417F, 0.862971F, 0.143164F };

static void vfw_seed_place(World *w, Entity *e)
{
    const UltArticle *a = ult_cart(e);
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || a->ended) return;
    s32 k = (s32)w->tick - (s32)a->born;
    if (k < 0) k = 0;
    if (k > 10) k = 10;
    f32 lr = (f32)own->posture.facing;
    e->situation = k == 0 ? SM_GROUND : SM_AIR;   // (the first record lists it on the ground, as the weed and the firework)
    e->posture.pos_prev = e->posture.pos;
    e->posture.pos = v3(own->posture.pos.x + lr * kVfwSeedFwd[k], own->posture.pos.y + kVfwSeedY[k], 0.0F);
}
