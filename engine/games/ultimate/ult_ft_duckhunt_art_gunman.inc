// ult_ft_duckhunt_art_gunman.inc — Duck Hunt's Wild Gunman (WEAPON_KIND_DUCKHUNT_GUNMAN 286) and his shot (287; claims ult.duckhunt.gunman-*,
// research/ultimate/status_interpreter.md section 50e). Included by ult_article.c after ult_ft_gamewatch_art.inc.
//
// ref: lua2cpp_duckhunt duckhunt_gunman (statuses READY 0, SHOOT 1; param_gunman ready_minutes_<kind>, wait_frames_after_shoot 100) and duckhunt_gunmanbullet (one status; its
// ACMD makes five ATTACKs, id N for the Gunman of kind N's table row; the status keeps the one of its kind). Read off sp_duckhunt_gunman2 and _gunman_far (the items 286 / 287):
//  - made by the Down Special's script (generate_article 0) in the record of the generate, 10 units in front of Duck Hunt on his floor (-5.281 -> -15.281; 36 -> 26), facing as he does;
//    one of five kinds (hige, noppo, kurofuku, sonburero, boss; WORK_ID_KIND), drawn by the game (the harness feeds it: oracle dh.gunman_life; live play draws the match RNG);
//  - READY (motion 0x78cb3810b): life = ready_minutes_<kind> x 60 (60 / 72 traced), the animation counts a frame a record from 0; two records before the life would end it goes to SHOOT
//    (motion 0x57044fcbe, life 100 = wait_frames_after_shoot, animation from 0) and fires in the same record; SHOOT's life counts down to 0 and the Gunman is gone;
//  - the shot (listed from the record of the SHOOT, life 8) stands at the Gunman + (3 forward, 9.768 up) for the hige and (4, 7.763) for the noppo (a gun joint of his animation; the other
//    kinds use the hige's: untraced); its box (the table kDhgAtk row of the kind: damage / angle / size) is made two records on, SPHERE, and is logged at the origin in that record (as the Master's
//    arrow2 ray: ult.master.arrow2), while it hits in the next, on the nearest fighter's hurtbox end point, which the game's offset (a distance along the shot's z) reaches to 0.3
//    (claim ult.duckhunt.gunman-aim: the rule that picks the point is not found); the hit removes the shot in that record.
// Not modelled: the Gunman as a target (hp 5, flies off when hit), the Gunman's fall in the air (param air_start_add_speed_y, fall_accel, fall_max_speed: untraced), the shot's life ending.

#define DHG_AGE(a) ((a)->pkw[0])    // records in the status (the animation's frame while READY / SHOOT)
#define DHG_KIND(a) ((a)->pkw[1])   // the Gunman's kind 0 .. 4
#define DHG_LIFE0(a) ((a)->pkw[2])  // READY's life
#define DHG_NTH(a) ((a)->pkw[3])    // the shot: how many shots its owner had made before (a work int of the owner's, 0x100000F3: the Game & Watch food count's id, a fighter that is never Duck Hunt)
#define DHG_COUNT_ID 0x100000F3u
#define DHG_HP(a) ((a)->pkf[0])      // the Gunman: hit points (param_gunman hp)
#define DHG_LAST(a) ((a)->pkw[4])    // the attack (identity + 1) of the last hit he took
#define DHG_DYING(a) ((a)->pkw[5])   // struck dead: DEAD begins when his stop is over

static bool dhg_kind(s32 kind) { return kind == ULT_WK_DH_GUNMAN || kind == ULT_WK_DH_GUNMAN_BULLET; }

typedef struct DhgKind {
    s32 life;            // READY's life: the shot comes 2 records before it ends
    f32 dx, dy;          // the muzzle: forward / up of the Gunman
    f32 reach;           // how far the shot's box goes from the muzzle at most (0 = to the target)
} DhgKind;
// The five Gunmen, by the game's WORK_ID_KIND (= the ACMD ATTACK id of the kind's shot). Read off sp_duckhunt_gunkinds_a / _b, gunman2 and gunman_far (claim ult.duckhunt.gunman-kinds): the lives are
// 72 / 84 / 60 / 66 / 48 (ready_minutes_<name> x 60 only fits three of them), the muzzles the shots' places; the third kind's shot reached 50.0 at most (it missed a Fox 80 away).
static const DhgKind kDhgKinds[5] = {
    { 72, 4.0F, 7.763F, 0.0F },
    { 84, 3.5F, 8.65F, 0.0F },
    { 60, 3.0F, 9.768F, 0.0F },
    { 66, 4.0F, 6.0F, 50.0F },
    { 48, 4.378F, 8.869F, 0.0F },
};
typedef struct DhgAtk { f32 damage; s16 angle; f32 kbg, radius; u64 attr; } DhgAtk;
static const DhgAtk kDhgAtk[5] = {   // the ATTACKs of duckhunt_gunmanbullet's game script (bkb 30 all)
    { 8.0F, 65, 105.0F, 1.2F, 0x15a2c502b3ULL },
    { 8.0F, 65, 112.0F, 1.2F, 0x15a2c502b3ULL },
    { 9.0F, 50, 105.0F, 1.2F, 0x15a2c502b3ULL },
    { 11.0F, 70, 105.0F, 4.0F, 0x13beb18342ULL },
    { 10.0F, 65, 105.0F, 4.0F, 0x15a2c502b3ULL },
};

s32 ult_dhg_kind(const Entity *e) { return e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_DH_GUNMAN ? DHG_KIND(ult_cart(e)) : -1; }

static s32 dhg_draw_kind(World *w, Entity *owner)
{
    s32 fed = 0;
    if (oracle(w, owner, "dh.gunman_life", &fed, sizeof fed)) {   // (a harness replays the traced Gunman: the game's draw is not reproducible)
        for (s32 k = 0; k < 5; k++)
            if (kDhgKinds[k].life == fed) return k;
    }
    return (s32)rng_gameplay(w, (s32)(owner - w->entities), "ult.duckhunt.gunman-kind", 5u);
}

static void dhg_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 10.0F, owner->posture.pos.y, owner->posture.pos.z);
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    DHG_KIND(a) = dhg_draw_kind(w, owner);
    DHG_LIFE0(a) = kDhgKinds[DHG_KIND(a)].life;
    a->init_life = a->life = DHG_LIFE0(a);
    e->art.life = (f32)a->life;
    // ref: param_gunman air_start_add_speed_y (0.3), fall_accel (0.02), fall_max_speed (0.5): made in the air (the Down Special's script runs on at its place) he rises by the first and falls by the others until
    // the floor catches him (claim ult.duckhunt.gunman-air; sp_duckhunt_gunair2 332 .. 387)
    DHG_HP(a) = ult_vl(w, owner, "param_gunman", "hp");
    a->air = owner->situation != SM_GROUND;
    a->speed[0] = 0.0F;
    a->speed[1] = a->air ? ult_vl(w, owner, "param_gunman", "air_start_add_speed_y") : 0.0F;
    set_status(w, e, ULT_WS_GUNMAN_READY);
}

static void dhg_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    DHG_AGE(a) = 0;
    a->frame = 0.0F;
    e->situation = SM_AIR;   // (the first record of a status shows the air: the ground check lands it in the next)
    if (e->art.kind == ULT_WK_DH_GUNMAN_BULLET) {
        a->motion = 0x4ef3e3778ULL;
        return;
    }
    a->motion = status == ULT_WS_GUNMAN_READY ? 0x78cb3810bULL : status == ULT_WS_GUNMAN_DEAD ? 0x4ed254924ULL : 0x57044fcbeULL;
    if (status == ULT_WS_GUNMAN_DEAD) {   // ref: sp_duckhunt_gunhit3 401 .. 640: the motion "dead" for 240 records (the life), then he is gone; the stand stays, off the floor flag
        a->speed[0] = a->speed[1] = 0.0F;
        a->init_life = a->life = 240;
        e->art.life = 240.0F;
        hitbox_clear_all(&e->hit);
        return;
    }
    if (status == ULT_WS_GUNMAN_SHOOT) {
        a->speed[0] = a->speed[1] = 0.0F;   // (made in the air and still falling when READY ends, he hangs there: sp_duckhunt_gunair2 598)
        const Entity *own = world_entity(w, e->art.spawner);
        a->init_life = a->life = own ? (s32)ult_vl(w, (Entity *)own, "param_gunman", "wait_frames_after_shoot") : 100;
        e->art.life = (f32)a->life;
        // the shot: a weapon of the Gunman's making, listed from this record
        const UltWeaponDef *bd = &kWeaponsDuckhuntGunman[1];
        Entity *b = article_spawn(w, entity_game(w, e), own ? (Entity *)own : e, bd->kind, 0, bd->flags);
        if (!b) return;
        b->art.id = next_item_id(w);
        b->fighter.chr = e->fighter.chr;
        b->fighter.port = -1;
        UltArticle *ba = ult_art(b);
        ba->hit_victim = ba->shield_victim = ba->clank_other = -1;
        ba->power_mul = ba->speed_mul = 1.0F;
        ba->visible = 1;
        ba->rate = 1.0F;
        b->posture.facing = e->posture.facing;
        const DhgKind *k = &kDhgKinds[DHG_KIND(a)];
        b->posture.pos = b->posture.pos_prev = v3(e->posture.pos.x + (f32)e->posture.facing * k->dx, e->posture.pos.y + k->dy, e->posture.pos.z);
        ba->pending = 0;
        ba->fresh = 1;
        ba->born = w->tick;
        DHG_KIND(ba) = DHG_KIND(a);
        s32 nth = 0;
        if (own) {
            (void)ult_wk_get_int(ult_cext(own), DHG_COUNT_ID, &nth);
            (void)ult_wk_set_int(ult_cext(own), DHG_COUNT_ID, nth + 1);
        }
        DHG_NTH(ba) = nth;
        ba->init_life = ba->life = 8;
        b->art.life = 8.0F;
        ba->use = own ? ult_cext(own)->attack_instance * 4096u + (ult_cext(own)->status_serial & 4095u) + 1u : 1u;
        set_status(w, b, 0);
    }
}

static void dhg_hitbox(Entity *e)
{
    UltArticle *a = ult_art(e);
    const DhgAtk *t = &kDhgAtk[DHG_KIND(a)];
    if (!hitbox_activate(&e->hit, (u32)DHG_KIND(a), 0)) return;
    Hitbox *hb = &e->hit.hb[DHG_KIND(a)];
    hb->bone = ULT_BONE_TOP;
    hb->damage = t->damage, hb->angle = t->angle, hb->kbg = t->kbg, hb->bkb = 30.0F, hb->wkb = 0.0F, hb->radius = t->radius;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;   // (COLLISION_SITUATION_MASK_GA)
    hb->hitlag_mul = 1.5F, hb->sdi_mul = 0.5F;
    hb->pos = hb->pos_prev = v3(0.0F, 0.0F, 0.0F);
    hb->move = (s32)(u32)H("special_lw");   // (the Down Special's move in the owner's queue; a use of its own: the shot's)
    hb->instance = a->use;
    a->hb_attr[DHG_KIND(a)] = t->attr;
}

// The can the shot goes for (claim ult.duckhunt.gunman-can; sp_duckhunt_gunkick 675): the Gunman aims at the nearest target, a fighter's hurtbox or its owner's can that lies out (not held), by the
// distance of the shot's place; the shot that hits the can takes the same hop the owner's second Trick Shot gives it (its DH_SHOT tick, ult_ft_duckhunt_art.inc) and is gone in that record
static Entity *dhg_can_target(World *w, Entity *e)
{
    Entity *own = world_entity(w, e->art.spawner);
    Entity *can = NULL;
    f32 best = 1e30F;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (x->kind == SM_KIND_ARTICLE && x->art.kind == ULT_WK_DUCKHUNT_CAN && x->art.spawner == e->art.spawner && !ult_art(x)->ended && ult_art(x)->status != 0) {
            f32 d = sm_absf(x->posture.pos.x - e->posture.pos.x) + sm_absf(x->posture.pos.y - e->posture.pos.y);
            if (d < best) best = d, can = x;
        }
    }
    if (!can) return NULL;
    s32 fed = 0;
    if (oracle(w, own ? own : e, "dh.gunman_can", &fed, sizeof fed)) return fed ? can : NULL;   // (a harness replays the traced choice: the game's rule is not found)
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f == own || f->game != SM_GAME_ULTIMATE) continue;
        if (sm_absf(f->posture.pos.x - e->posture.pos.x) + sm_absf(f->posture.pos.y - e->posture.pos.y) < best) return NULL;
    }
    return can;
}

static void dhg_fall(World *w, Entity *e);

static void dhg_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_DH_GUNMAN && DHG_DYING(a)) {
        DHG_DYING(a) = 0;
        set_status(w, e, ULT_WS_GUNMAN_DEAD);
        e->situation = SM_AIR;
        return;
    }
    if (e->art.kind == ULT_WK_DH_GUNMAN && a->status == ULT_WS_GUNMAN_DEAD) {
        a->frame += a->rate;
        a->life--;
        e->art.life = (f32)a->life;
        e->situation = SM_AIR;
        if (a->life <= 0) remove_weapon(w, e);
        return;
    }
    a->frame += a->rate;
    DHG_AGE(a)++;
    a->life--;
    e->art.life = (f32)a->life;
    if (e->art.kind == ULT_WK_DH_GUNMAN && a->air && a->status == ULT_WS_GUNMAN_READY && DHG_AGE(a) >= 1) dhg_fall(w, e);   // (the kinetics run before the status loop that ends READY)
    if (DHG_AGE(a) >= 1 && e->art.kind == ULT_WK_DH_GUNMAN && !a->air) e->situation = SM_GROUND;   // (the shot flies: its ground flag stays false)
    if (e->art.kind == ULT_WK_DH_GUNMAN_BULLET) {
        if (DHG_AGE(a) == 2) dhg_hitbox(e);
        if (DHG_AGE(a) == 3) {
            Entity *can = dhg_can_target(w, e);
            if (can) {
                // ref: sp_duckhunt_gunkick 675 .. 681 (claim ult.duckhunt.gunman-can, Tier 4: one sample): the can stands in its stop (hit_stop_frames - 1) with no speed, and its flight begins when the stop is over with a
                // speed along the shot's angle (65 degrees for the first kind, away from the Gunman) of 2.4181 and the fall accel 0.0815
                UltArticle *ca = ult_art(can);
                f32 sn, cs;
                ult_sincos((f32)kDhgAtk[DHG_KIND(a)].angle * (ULT_PI / 180.0F), &sn, &cs);
                ca->pkw[4] = (s32)w->tick;   // (DH_SHOT)
                ca->pkw[6] = 1;
                ca->pkf[2] = (f32)e->posture.facing * 2.4180715F * cs;
                ca->pkf[3] = 2.4180715F * sn;
                if (kDhgAtk[DHG_KIND(a)].angle == 65) ca->pkf[2] = (f32)e->posture.facing * 1.0219212F, ca->pkf[3] = 2.191517F;   // (the sample's own digits)
                remove_weapon(w, e);
                return;
            }
        }
        if (a->life <= 0) remove_weapon(w, e);
        return;
    }
    if (a->status == ULT_WS_GUNMAN_READY && DHG_AGE(a) >= DHG_LIFE0(a) - 2) {
        set_status(w, e, ULT_WS_GUNMAN_SHOOT);
        return;
    }
    if (a->life <= 0) remove_weapon(w, e);
}

static void dhg_fall(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind != ULT_WK_DH_GUNMAN || !a->air || a->status != ULT_WS_GUNMAN_READY) return;
    a->speed[1] -= ult_vl(w, e, "param_gunman", "fall_accel");
    f32 mx = ult_vl(w, e, "param_gunman", "fall_max_speed");
    if (a->speed[1] < -mx) a->speed[1] = -mx;
    e->posture.pos.y += a->speed[1];
    e->situation = SM_AIR;
    f32 fd = 0.0F;
    if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
        // the floor catches him within 1.3 of it (landed with 1.1172 left in the record, not with 1.6172: sp_duckhunt_gunair2 387; Tier 4)
        f32 line = e->posture.pos_prev.y + fd;
        if (e->posture.pos.y <= line + 0.0102595F + 1.3F) {
            e->posture.pos.y = line + 0.0102595F;
            a->speed[1] = 0.0F;
            a->air = 0;
            e->situation = SM_GROUND;
        }
    }
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void dhg_move(World *w, Entity *e)
{
    (void)w, (void)e;
}

// the box of the shot: the origin in the record it is made in, the nearest fighter's hurtbox end point after
static void dhg_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind != ULT_WK_DH_GUNMAN_BULLET) return;
    Entity *own = world_entity(w, e->art.spawner);
    Entity *tg = NULL;
    f32 best = 1e30F;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f == own || f->game != SM_GAME_ULTIMATE) continue;
        if ((f->posture.pos.x - e->posture.pos.x) * (f32)e->posture.facing < -4.0F) continue;   // (he looks along his facing: a fighter more than a few units behind him is no target, 6.5 behind is not hit (sp_duckhunt_gunshot 388) and 0.75 behind is (sp_duckhunt_gunhit2 389); the limit 4 is between, Tier 4; claim ult.duckhunt.gunman-facing)
        f32 d = sm_absf(f->posture.pos.x - e->posture.pos.x) + sm_absf(f->posture.pos.y - e->posture.pos.y);
        if (d < best) best = d, tg = f;
    }
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        Vec3 p = DHG_AGE(a) <= 2 && DHG_NTH(a) > 0 ? e->posture.pos : v3(0.0F, 0.0F, 0.0F);   // (the record the box is made in: the origin for the first shot of the match, its own place after: sp_duckhunt_gunman_far 418 / 586)
        if (DHG_AGE(a) > 2 && tg) {
            f32 bd = 1e30F;
            for (u32 h = 0; h < ult_char(w, tg)->nhurt; h++) {
                Vec3 q;
                if (!ult_hurt_end_point(w, tg, h, &q)) continue;
                f32 d = (q.x - e->posture.pos.x) * (q.x - e->posture.pos.x) + (q.y - e->posture.pos.y) * (q.y - e->posture.pos.y);
                if (d < bd) bd = d, p = q;
            }
            // a kind whose shot has a limit stops its box there along the aim (the Gunman of life 66 misses a Fox 80 away)
            f32 rc = kDhgKinds[DHG_KIND(a)].reach;
            if (rc > 0.0F && bd > rc * rc) {
                f32 k = rc / sm_sqrtf(bd);
                p = v3(e->posture.pos.x + (p.x - e->posture.pos.x) * k, e->posture.pos.y + (p.y - e->posture.pos.y) * k, p.z);
            }
        }
        hb->pos_prev = hb->pos = p;
        hb->state = SM_HB_FIRST;
    }
}

static void dhg_hit(World *w, Entity *e)
{
    if (e->art.kind == ULT_WK_DH_GUNMAN_BULLET) { ult_article_hit_stale(w, e); ult_art(e)->ended = 1; }   // (a hit on a fighter takes the shot away in that record; its owner's queue takes the entry first)
}

// The Gunman as a target (hit_data_gunman: a capsule from 2.5 to 13 up the node, size 4; param_gunman hp 5; claim ult.duckhunt.gunman-hit, sp_duckhunt_gunhit3 388): a fighter's box that reaches
// him takes his hit points off; with none left he stands in his stop (the attacker's) and then plays "dead" for 240 records. One sample: Fox's up smash (11 after the staling); the other kinds'
// capsules (noppo, kurofuku, sonburero, boss) are untraced.
static bool dhg_strikable(const World *w, const Entity *art, f32 *r)
{
    const UltArticle *a = ult_cart(art);
    if (art->art.kind != ULT_WK_DH_GUNMAN || a->ended || a->pending || a->fresh || a->status == ULT_WS_GUNMAN_DEAD || DHG_DYING(a) || a->hitlag > 0) return false;
    *r = 4.0F;
    (void)w;
    return true;
}

static bool dhg_struck(World *w, Entity *art, Entity *atk, u32 hbi)
{
    UltArticle *a = ult_art(art);
    const Hitbox *hb = &atk->hit.hb[hbi];
    s32 inst = (s32)(ult_cext(atk)->attack_instance * 4096u + (ult_cext(atk)->status_serial & 4095u)) + 1;
    if (DHG_LAST(a) == inst) return false;
    DHG_LAST(a) = inst;
    DHG_HP(a) -= hb->damage;
    UltExt *x = ult_ext(atk);
    s32 n = ult_hitstop_frames(w, atk, ult_stale_damage(w, atk, hb, false), hb->hitlag_mul);
    if (n - 1 > x->stop_hit) {
        x->stop_hit = n - 1;
        x->stop_hit_total = n - 1;
        x->stop_frame0 = x->frame;
        x->stop_age = 0;
    }
    x->jostle_ignore = (s32)ult_cp(w, atk, "hit_stop_invalid_jostle_frame");
    a->hitlag = x->stop_hit;   // (he stands in the same stop as the attacker, 12 for 12 in the record of the hit)
    if (DHG_HP(a) <= 0.0F) DHG_DYING(a) = 1;
    return true;
}
