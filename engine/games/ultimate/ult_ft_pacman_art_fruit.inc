// ult_ft_pacman_art_fruit.inc — Pac-Man's Bonus Fruit: the held fruit cycling over his head and the eight thrown fruits (wave PT1219; included by ult_article.c).
//
// ref: Eden traces sp_pacman_fruit_a .. _d, sp_pacman_hold, sp_pacman_art (claims ult.pacman.fruit-*); vl.prc param_<fruit> and map_collision_<fruit>.
// The fruits are ITEMs (ITEM_KIND_PACMAN* 133 .. 140, which share numbers with weapon kinds: the sim keeps cherry .. bell apart with the 0x40000 bit, the key
// keeps 0x8C). Held (state 65) the item stands on his havel joint from the record SPECIAL_N_HOLD (481) begins, and its kind follows the hold's frame:
// cherry, strawberry at 12, orange 24, apple 44, melon 64, Galaxian 84, bell 104, key 124. SPECIAL_N_SHOOT's throw event sends the held one flying (state 5)
// from 16.637 ahead and 6.004 up of him; it is gone (state 6, then removed) at its life, at its last allowed floor touch, or at a hit.

// the fruits in kind order (cherry .. bell, then the key): the article id the sim gives each, the vl group, the box of the item's own script (damage, size,
// angle, kbg, bkb, hitlag multiplier, attribute: read off the traces' first flight record) and how it flies
enum { FR_ARC, FR_STRAIGHT, FR_BOSS, FR_BELL };
typedef struct FruitDef { s32 kind; const char *group; const char *mc; f32 dmg, size; s32 angle; f32 kbg, bkb, hitlag; const char *attr; u8 mode; } FruitDef;
static const FruitDef kFruits[8] = {
    { ULT_WK_PACMAN_CHERRY, "param_cherry", "map_collision_cherry", 4.3F, 3.5F, 55, 71.0F, 41.0F, 1.0F, "collision_attr_normal", FR_ARC },
    { ULT_WK_PACMAN_STRAWBERRY, "param_strawberry", "map_collision_strawberry", 6.0F, 3.5F, 55, 71.0F, 41.0F, 1.0F, "collision_attr_normal", FR_ARC },
    { ULT_WK_PACMAN_ORANGE, "param_orange", "map_collision_orange", 7.5F, 3.5F, 30, 68.0F, 51.0F, 1.0F, "collision_attr_normal", FR_STRAIGHT },
    { ULT_WK_PACMAN_APPLE, "param_apple", "map_collision_apple", 9.5F, 3.5F, 80, 91.0F, 61.0F, 1.0F, "collision_attr_normal", FR_ARC },
    { ULT_WK_PACMAN_MELON, "param_melon", "map_collision_melon", 12.0F, 3.8F, 60, 94.0F, 39.0F, 1.0F, "collision_attr_normal", FR_ARC },
    { ULT_WK_PACMAN_BOSS, "param_boss", "map_collision_boss", 9.0F, 4.0F, 70, 72.0F, 41.0F, 1.0F, "collision_attr_normal", FR_BOSS },
    { ULT_WK_PACMAN_BELL, "param_bell", "map_collision_bell", 7.5F, 4.7F, 55, 54.0F, 70.0F, 0.5F, "collision_attr_paralyze", FR_BELL },
    { ULT_WK_PACMAN_KEY, "param_key", "map_collision_key", 16.0F, 3.5F, 48, 68.0F, 55.0F, 1.0F, "collision_attr_normal", FR_STRAIGHT },
};
#define FR_ITEM_SCALE 1.25F   // the items' scale: the floor touch stands map_collision down x 1.25 over the floor (3.75 for the cherry, 3.125 for the strawberry), the key's box 1.25 x 3.5 (ult.pacman.key-scale)
#define FR_BOUNCES(a) ((a)->pkw[0])   // the floor touches it bounced off
#define FR_BOUNCE(a) ((a)->pkw[1])    // a touch in the update before: this update turns the speed
#define FR_FALL(a) ((a)->pkw[2])      // the bell: 1 dropping straight down from fall_frame, 2 after its first bounce
#define FR_HITREB(a) ((a)->pkw[3])    // a hit on a fighter: 1 its stop and the step after, 2 the rise and fall that follow (fruit_hit)
#define FR_HITSTEP(a) ((a)->pkw[4])   // the steps of that rise and fall

// The sounds (claim ult.pacman.fruit-sound; the game's log of sp_pacman_pt1231, PT1231b). Pac-Man plays se_pacman_special_n01 .. n08 as the held fruit
// becomes each kind in turn (the hold's first record the cherry, then each change); the thrown fruit plays se_item_item_throw as it leaves his hand (the
// Galaxian instead its flight loop, 0xe563a63f2, stopped with it) and se_item_item_vanish at its end; a fruit's hit on a fighter is a KICK hit at level S
// (se_common_kick_hit_s through play_hit_se), the bell's a PACMAN_BELL one. Presentation only: cosmetic events.
static const char *const kFruitRankSe[8] = { "se_pacman_special_n01", "se_pacman_special_n02", "se_pacman_special_n03", "se_pacman_special_n04",
                                             "se_pacman_special_n05", "se_pacman_special_n06", "se_pacman_special_n07", "se_pacman_special_n08" };
#define FR_BOSS_LOOP_SE 0xe563a63f2ULL   // (the Galaxian's flight; its name is not known)

static void fruit_se(World *w, Entity *on, u64 h)
{
    u32 ev[USE_NARGS] = { (u32)h, (u32)(h >> 32), 0, 0, 0 };
    sim_emit(w, on, ULT_EV_SE, ev, USE_NARGS);
}

static const FruitDef *fruit_def(s32 kind)
{
    for (u32 i = 0; i < 8; i++)
        if (kFruits[i].kind == kind) return &kFruits[i];
    return NULL;
}

static f32 fruit_p(World *w, const Entity *e, const char *name) { const FruitDef *f = fruit_def(e->art.kind); return f ? ult_vl(w, e, f->group, name) : 0.0F; }

static void fruit_have_place(World *w, Entity *e, const Entity *own)
{
    Vec3 j;
    if (ult_joint_world(w, own, H("havel"), &j)) e->posture.pos = j;
    e->posture.facing = own->posture.facing;
    UltArticle *a = ult_art(e);
    a->speed[0] = 0.0F, a->speed[1] = -0.074F * a->frame;
    e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);   // (the probe reads a gravity the held item gathers and does not use: 0.074 a frame from the kind's start; Tier 4)
}

// the kind his charge has reached, from IW_INT_SPECIAL_N_CHARGE_RANK (0x100000c1; 0 .. PACMAN_SPECIAL_N_RANK_MAX 12, a step each charge_up_frame (12) to rank 2, then
// each changed_charge_up_frame (10)): ranks 0, 1, 2 the cherry, strawberry, orange, then a kind each two ranks, the key at 12. The kinds change at the hold's frames
// 12, 24, 44, 64, 84, 104, 124 in every trace (sp_pacman_fruit_a .. d); the game's own rank-to-item table is not read (claim ult.pacman.fruit-rank)
static s32 fruit_rank(const Entity *own)
{
    s32 r = 0;
    if (!ult_wk_get_int(ult_cext(own), 0x100000C1u, &r) || r < 0) r = 0;
    if (r > 12) r = 12;
    return r <= 2 ? r : (r + 2) / 2;
}

// the first record of SPECIAL_N_HOLD, or of SPECIAL_N_SHOOT with none held (a stored full charge goes straight there, holding the key: sp_pacman_hold 541),
// makes the fruit of his charge rank on his hand (called from the fighter's late phase, ult_hit_late)
void ult_article_pacman_hold(World *w, Entity *owner)
{
    const UltExt *x = ult_cext(owner);
    if ((x->status != 481 && x->status != 482) || x->status_frame != 0 || strcmp(ult_char(w, owner)->base.name, "pacman")) return;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && key_kind(o->art.kind) && world_entity(w, o->art.spawner) == owner && ult_cart(o)->status == ULT_WS_FRUIT_HAVE && !ult_cart(o)->ended) return;
    }
    Entity *e = ult_article_generate(w, owner, ULT_PACMAN_ARTICLE_CHERRY);
    if (!e) return;
    const s32 k = fruit_rank(owner);
    e->art.kind = kFruits[k].kind;
    if (x->status == 481) fruit_se(w, owner, ult_h40(kFruitRankSe[k]));   // (the game's se_pacman_special_n01 on the hold's first record: sp_pacman_pt1231 337, 467, ..)
}

static void fruit_generate(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    a->pending = 0;
    a->fresh = 0;   // (made in the late phase, after this tick's act: the next act counts its frame)
    a->rate = 1.0F;
    a->init_life = a->life = 0;
    a->no_stale = 1;   // (an item's attack: unstaled, no fighter multiplier; ult.pacman.key-throw)
    a->power_mul = 1.0F;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    e->situation = SM_AIR;
    set_status(w, e, ULT_WS_FRUIT_HAVE);
    fruit_have_place(w, e, owner);
    e->posture.pos_prev = e->posture.pos;
}

static void fruit_status(World *w, Entity *e, s32 status)
{
    (void)w;
    UltArticle *a = ult_art(e);
    const FruitDef *f = fruit_def(e->art.kind);
    a->frame = 0.0F;
    if (status == ULT_WS_FRUIT_HAVE) {
        hitbox_clear_all(&e->hit);
        a->motion = 0x4d27eea40ULL;   // (the held item's motion)
        a->visible = 1;
    } else if (status == ULT_WS_KEY_FLY && f) {
        a->motion = 0x54f934137ULL;   // (the thrown item's motion, as the bombs')
        hitbox_activate(&e->hit, 0, 0);
        Hitbox *hb = &e->hit.hb[0];
        hb->bone = ULT_BONE_TOP;
        hb->damage = f->dmg, hb->angle = f->angle, hb->kbg = f->kbg, hb->bkb = f->bkb, hb->wkb = 0.0F, hb->radius = f->size;
        hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
        hb->shape = SM_SHAPE_SPHERE;
        hb->hitlag_mul = f->hitlag, hb->sdi_mul = 1.0F;
        hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
        hb->rehit = f->mode == FR_BOSS ? 30u : 0u;   // (the Galaxian's records lapse: fruit_move)
        hb->sound = f->mode == FR_BELL ? 0x2Bu : 2u;   // (COLLISION_SOUND_ATTR_KICK at ATTACK_SOUND_LEVEL_S, the bell's PACMAN_BELL: the game's play_hit_se plays se_common_kick_hit_s for the others, the bell's 0x155ac8748c; sp_pacman_pt1231_*)
        hb->move = (s32)(u32)H("special_n");
        hb->instance = a->use;
        a->hb_attr[0] = H(f->attr);
    } else {   // END: gone the record after, hidden, no hitbox
        if (status == ULT_WS_KEY_END) fruit_se(w, e, ult_h40("se_item_item_vanish"));   // (sp_pacman_pt1231 392, 534, .., 1729)
        hitbox_clear_all(&e->hit);
        a->speed[0] = a->speed[1] = 0.0F;
        a->visible = 0;
        a->motion = 0x4404584aaULL;
    }
}

// SPECIAL_N_SHOOT's throw event: the held fruit leaves his hand (a throw with none held makes the key, the sim's old rule)
static void fruit_throw(World *w, Entity *owner)
{
    Entity *e = NULL;
    for (s32 i = 0; i < w->nentities && !e; i++) {
        Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && key_kind(o->art.kind) && world_entity(w, o->art.spawner) == owner && ult_cart(o)->status == ULT_WS_FRUIT_HAVE && !ult_cart(o)->ended) e = o;
    }
    if (!e) {
        e = ult_article_generate(w, owner, ULT_PACMAN_ARTICLE_KEY);
        if (!e) return;
        e->art.kind = ULT_WK_PACMAN_KEY;
    }
    UltArticle *a = ult_art(e);
    const FruitDef *f = fruit_def(e->art.kind);
    f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    // (every fruit leaves from the same place: sp_pacman_art 492 the key, the fruit traces' first flight records)
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 16.6367F, owner->posture.pos.y + 6.00415F, 0.0F);
    a->init_life = a->life = (s32)fruit_p(w, e, "life");
    e->art.life = (f32)a->life;
    FR_BOUNCES(a) = FR_BOUNCE(a) = FR_FALL(a) = FR_HITREB(a) = FR_HITSTEP(a) = 0;
    if (!f || f->mode == FR_STRAIGHT || f->mode == FR_BOSS) a->speed[0] = lr * fruit_p(w, e, f && e->art.kind == ULT_WK_PACMAN_ORANGE ? "start_speed" : "speed"), a->speed[1] = 0.0F;
    else a->speed[0] = lr * fruit_p(w, e, "start_x_speed"), a->speed[1] = fruit_p(w, e, "start_y_speed");
    set_status(w, e, ULT_WS_KEY_FLY);
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    fruit_se(w, e, f && f->mode == FR_BOSS ? FR_BOSS_LOOP_SE : ult_h40("se_item_item_throw"));   // (the fruit's own, as it leaves: sp_pacman_pt1231 351, 1224)
}

// the flight of an update (after the act's frame count): the speed of a bounce, the gravity, the step, the floor
static void fruit_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const FruitDef *f = fruit_def(e->art.kind);
    if (a->status != ULT_WS_KEY_FLY || !f) return;
    if (FR_HITREB(a) == 2) {   // (after a hit: straight up from 2.0, 0.1 less each frame, no floor; it ends with its 32nd such step: sp_pacman_pt1231 362 .. 393, every kind)
        a->speed[0] = 0.0F;
        a->speed[1] -= 0.1F;
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        if (++FR_HITSTEP(a) >= 32) set_status(w, e, ULT_WS_KEY_END);
        return;
    }
    f32 lr = (f32)e->posture.facing;
    if (FR_BOUNCE(a) == 2) { set_status(w, e, ULT_WS_KEY_END); FR_BOUNCE(a) = 0; e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); return; }   // (the last touch's record still flies; END the update after, where it lies: sp_pacman_fruit_b 454/455)
    if (FR_BOUNCE(a)) {   // the touch of the update before turns the speed (reflection_x / _y_speed_mul), then the update goes on as any
        a->speed[0] *= fruit_p(w, e, "reflection_x_speed_mul");
        a->speed[1] = -a->speed[1] * fruit_p(w, e, "reflection_y_speed_mul");
        FR_BOUNCE(a) = 0;
    }
    if (f->mode == FR_BOSS) {
        // the Galaxian flies straight at its speed, then from rot_start_frame turns rot_angle_speed degrees a frame through one whole turn (rot_min_time 36 frames;
        // the game may draw the length between rot_min_time and rot_max_time: one sample, 36) gaining after_rot_accel a frame to after_rot_max_speed; the step
        // of the record is the speed the update before left (sp_pacman_fruit_c 467 .. 502)
        hitbox_tick_records(&e->hit);   // (its box's records lapse 30 updates after a hit, so it hits the fighter it passed again: sp_pacman_pt1231_galaxian 436 / 466 / 491; fruit_hit)
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        s32 k = (s32)a->frame - (s32)fruit_p(w, e, "rot_start_frame") + 1;
        if (k >= 1) {
            f32 sp = fruit_p(w, e, "speed") + fruit_p(w, e, "after_rot_accel") * (f32)k, mx = fruit_p(w, e, "after_rot_max_speed");
            if (sp > mx) sp = mx;
            s32 turn = (s32)fruit_p(w, e, "rot_min_time");
            f32 deg = k <= turn ? fruit_p(w, e, "rot_angle_speed") * (f32)k : 0.0F, sn, cs;
            ult_sincos(deg * (ULT_PI / 180.0F), &sn, &cs);
            a->speed[0] = lr * sp * cs, a->speed[1] = sp * sn;
        }
    } else {
        bool grav = f->mode == FR_ARC || (f->mode == FR_BELL && FR_FALL(a) != 1);
        if (grav) {
            a->speed[1] -= fruit_p(w, e, "accel_y");
            f32 mx = fruit_p(w, e, "fall_y_speed_max");
            if (mx > 0.0F && a->speed[1] < -mx) a->speed[1] = -mx;
        }
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        // the bell drops straight down at fall_y_speed from its fall_frame (the 29th update: sp_pacman_fruit_d 489), no gravity until its first bounce
        if (f->mode == FR_BELL && !FR_FALL(a) && a->frame >= fruit_p(w, e, "fall_frame") - 1.0F) {
            a->speed[0] = 0.0F, a->speed[1] = -fruit_p(w, e, "fall_y_speed");
            FR_FALL(a) = 1;
        }
    }
    // the floor: the rhombus's bottom (map_collision down x the item scale) under it; a touch bounces it while reflection_max_num allows, the next one ends it there
    if (a->speed[1] < 0.0F && f->mode != FR_STRAIGHT && f->mode != FR_BOSS && !(f->mode == FR_BELL && a->frame < fruit_p(w, e, "no_collision_frame"))) {
        f32 fd = 0.0F, down = -ult_vl(w, e, f->mc, "down") * FR_ITEM_SCALE;
        if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
            f32 floor_y = e->posture.pos_prev.y + fd;
            f32 rest = floor_y + down + 0.01F;   // (it rests 0.01 over the floor: 3.135 for the apple, sp_pacman_fruit_b 454)
            if (e->posture.pos.y < rest && e->posture.pos_prev.y >= rest - 0.5F) {
                e->posture.pos.y = rest;
                // a touch with bounces left (reflection_max_num) turns it the update after; with none left it ends there, at once when it came slower than
                // bound_min_speed (the cherry's second touch at 0.872, sp_pacman_fruit_a 400), else the update after (the apple at 1.876, _b 454/455; the bell at 0.979, _d 553/554)
                if (FR_BOUNCES(a) < (s32)fruit_p(w, e, "reflection_max_num")) {
                    FR_BOUNCES(a)++;
                    FR_BOUNCE(a) = 1;
                    if (f->mode == FR_BELL) FR_FALL(a) = 2;
                } else if (-a->speed[1] < fruit_p(w, e, "bound_min_speed")) {
                    set_status(w, e, ULT_WS_KEY_END);
                    return;
                } else {
                    FR_BOUNCE(a) = 2;
                }
            }
        }
    }
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    if (FR_HITREB(a) == 1) {   // (the step after its stop took the hit's speed; from here it rises at 2.0: the record after shows (0, 2.0), sp_pacman_pt1231 361)
        a->speed[0] = 0.0F, a->speed[1] = 2.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 2.0F, 0.0F);
        FR_HITREB(a) = 2;
        FR_HITSTEP(a) = 0;
    }
}

// A hit on a fighter (claim ult.pacman.fruit-hit; the game's sp_pacman_pt1231, each kind into an idle Fox). The cherry, strawberry, orange, apple and melon stop for
// the victim's hit stop less one (as a needle), turn back to (-0.12 vx, 1.5 + 0.12 vy) for the one step after it (the apple's (1.8, -2.2) gave (-0.216, 1.236)),
// then rise at 2.0 losing 0.1 a frame and end with the 32nd such step, whatever their life (cherry .. melon alike). The Galaxian, the bell and the key fly on through,
// unchanged; the Galaxian's box forgets a fighter 30 updates after hitting him, so its turn brings it back into him for a second hit (sp_pacman_pt1231_galaxian 436 / 491)
static void fruit_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const FruitDef *f = fruit_def(e->art.kind);
    if (!f || a->status != ULT_WS_KEY_FLY || !(e->art.outcome & SM_AOUT_HIT)) return;
    if (f->mode == FR_BOSS || f->mode == FR_BELL || e->art.kind == ULT_WK_PACMAN_KEY) return;
    if (FR_HITREB(a)) return;
    s32 lag = 0;
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
    }
    a->hitlag = lag;
    a->speed[0] = -0.12F * a->speed[0];
    a->speed[1] = 1.5F + 0.12F * a->speed[1];
    FR_HITREB(a) = 1;
}

// the late phase: a held fruit rides the hand as this tick's pose stands and turns into the kind the hold has reached; it goes with the hold
static void fruit_late(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_FRUIT_HAVE) return;
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || (ult_cext(own)->status != 481 && ult_cext(own)->status != 482)) { remove_weapon(w, e); return; }
    if (ult_cext(own)->status == 481) {
        s32 k = fruit_rank(own);
        if (e->art.kind != kFruits[k].kind) {
            e->art.kind = kFruits[k].kind;
            a->frame = 0.0F;
            fruit_se(w, (Entity *)own, ult_h40(kFruitRankSe[k]));   // (Pac-Man's: sp_pacman_pt1231 1547 .. 1671, n01 .. n08)
        }
    }
    fruit_have_place(w, e, own);
}

// SPECIAL_N's end command 0x27becd9186 counts the fruits he has out (STATUS_SPECIAL_N_WORK_INT_TARGET_NUM); at target_max_num (1) the start ends in SPECIAL_N_CANCEL (483),
// as with the Galaxian of sp_pacman_fruit_c at 568 (thrown 467, out to 572). The game's count may take in more than a flying fruit (one an opponent holds); one sample
bool ult_article_pacman_fruit_out(const World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && key_kind(o->art.kind) && world_entity((World *)w, o->art.spawner) == owner && ult_cart(o)->status == ULT_WS_KEY_FLY && !ult_cart(o)->ended) return true;
    }
    return false;
}
