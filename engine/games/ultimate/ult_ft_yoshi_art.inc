// ult_ft_yoshi_art.inc — Yoshi's egg (WEAPON_KIND_YOSHI_TAMAGO 0x39). Included by ult_article.c after ult_ft_ness_art_pkfire.inc (research/ultimate/status_interpreter.md section 44a).
//
// ref: lua2cpp_yoshi yoshi_tamago: HAVE (2: carried; the Egg Throw's hand, the Egg Lay's victim), THROWED (0: flies and falls), BURST (1: the burst's sphere). The egg is made by the fighter's move script
// flag EGG_APPEAR (FIGHTER_YOSHI_STATUS_SPECIAL_HI_FLAG_EGG_APPEAR 0x2100000C, game_specialhi frame 4) and thrown by EGG_SHOOT (0x2100000D, frame 18). Read off sp_yoshi_egg_throw / _egg_shield
// (claims ult.yoshi.egg-*):
//  - THROWED is made at the owner + (egg_offs_x forward, egg_offs_y up) (param_special_hi), moving at (spd_base + spd_coef) along the angle the stick gives (egg_angle_min .. std .. max), its y speed
//    x spd_y_mul; each update after the first the fall adds acl_y before the move; the life (46) counts down; a floor under the rhombus (4) turns the fall round (both speeds x
//    speed_mul_after_bound) while it fell slower than bound_speed_y and fewer than max_bound_num bounces were made, else it bursts;
//  - BURST (the game_burst script: a sphere of 6.5 for three records) stands 20 records, held at floor + 4.0103 when the floor made it;
//  - the throwing script's box (damage 6, angle 70) rides a node that turns with the velocity: it stands one unit off the egg, to the side the velocity's perpendicular gives.
enum { YEG_THROWED = 0, YEG_BURST = 1, YEG_HAVE = 2 };   // (Egg Lay's egg around the swallowed fighter is HAVE too in the trace, the fighter's YOSHI_EGG status tells them apart; claim ult.yoshi.egg-lay-egg)
#define YEG_BOUNCES(a) ((a)->pkw[0])   // the floor bounces made
#define YEG_TICK0(a) ((a)->pkw[1])     // the tick it was made on

static bool ys_kind(s32 kind) { return kind == ULT_WK_YOSHI_STAR; }
static bool yeg_kind(s32 kind) { return kind == ULT_WK_YOSHI_TAMAGO || ys_kind(kind); }   // (the egg and the Yoshi Bomb's star share the dispatch)

// The egg in the owner's left hand: 4.06 along the HaveL joint's y axis (fitted to the 22 held records of sp_yoshi_egg_throw to 0.13; the egg model's Have to Egg node distance is 3.4; claim ult.yoshi.egg-hand)
static const f32 kYegHand = 4.0608F;
static const f32 kYegBoundPush = 0.525F;   // (a slow floor contact moves the egg its whole step and 0.525 along +x, whichever way it flies: dx - vx = 0.527 / 0.534 going left, 0.511 going right; claim ult.yoshi.egg-bound)
static const f32 kYegHandZ = 5.3791785F;   // (the depth of the carried egg: -5.3791785 on every throw, the facing's too)
static bool yeg_hand(World *w, Entity *owner, Vec3 *out)
{
    Mat43 m[SM_MAX_BONES];
    u32 n = ult_pose_world(w, owner, m);
    s16 b = ult_bone_find(ult_char(w, owner), H("havel"));
    if (b < 0 || (u32)b >= n) return false;
    *out = mat43_apply(&m[b], v3(0.0F, kYegHand, 0.0F));
    return true;
}

// --- the Yoshi Bomb's stars (WEAPON_KIND_YOSHI_STAR 0x38, claims ult.yoshi.star-*; sp_yoshi_bomb) -------------------------------------------------------------------------------------------
// ref: lua2cpp_yoshi yoshi_star MOVE (param_star: spd_x 0.6 sideways, spd_y 2.0 up, acl_y -0.2 added before each move after the first record; the script game_move: a box of 4 (damage 4, angle 50) from
// frame 3 to 13, WEAPON_YOSHI_STAR_STATUS_WORK_FLAG_REMOVE at frame 18). The fighter's SPECIAL_LW_LANDING makes two on the floor, 8 (param_special_lw offs_x) to each side of it, resting on their rhombus
// (4.0103 over the floor); the first flies away from the facing, the second along it.
static void ys_generate(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {   // the stars this tick already made
        const Entity *o = &w->entities[i];
        if (o != e && o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && ys_kind(o->art.kind) && o->art.spawner == e->art.spawner && ult_cart(o)->born == w->tick) n++;
    }
    f32 lr = (f32)owner->posture.facing, side = n == 0 ? -lr : lr, fd = 0.0F;
    e->posture.facing = (s8)side;
    f32 y = owner->posture.pos.y + ult_vl(w, owner, "param_special_lw", "offs_y");
    f32 px = owner->posture.pos.x + side * ult_vl(w, owner, "param_special_lw", "offs_x");
    if (env_floor_below(w, (Vec2){ px, owner->posture.pos.y + 1.0F }, &fd) >= 0) {
        f32 rest = owner->posture.pos.y + 1.0F + fd + 0.0102595F + ult_vl(w, owner, "map_collision_star", "up");
        if (y < rest) y = rest;
    }
    e->posture.pos = e->posture.pos_prev = v3(px, y, 0.0F);
    a->speed[0] = side * ult_vl(w, owner, "param_star", "spd_x");
    a->speed[1] = ult_vl(w, owner, "param_star", "spd_y");
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->init_life = a->life = 0;
    e->situation = SM_AIR;
    set_status(w, e, 0);
}

static void ys_status(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    hitbox_clear_all(&e->hit);
    xart_motion(w, e, "move", "game_move");
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].move = (s32)(u32)H("special_lw"), e->hit.hb[i].instance = a->use;
}

static void ys_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    if (a->frame >= 18.0F) { remove_weapon(w, e); return; }   // (the script's REMOVE flag at frame 18)
    a->speed[1] += ult_vl(w, e, "param_star", "acl_y");
    f32 lim = ult_vl(w, e, "param_star", "spd_y_max");
    if (a->speed[1] > lim) a->speed[1] = lim;
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static void ys_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    e->situation = SM_AIR;
}

static void yeg_status(World *w, Entity *e, s32 status)
{
    if (ys_kind(e->art.kind)) { ys_status(w, e); return; }
    UltArticle *a = ult_art(e);
    HitRecord keep[SM_HIT_RECORDS];   // (the burst's sphere is the same attack as the throw's box: whoever the box hit is not hit again, sp_yoshi_egg_shield 400)
    bool kept = status == YEG_BURST && e->hit.hb[0].state != SM_HB_OFF;
    if (kept) memcpy(keep, e->hit.hb[0].rec, sizeof keep);
    hitbox_clear_all(&e->hit);
    a->frame = 0.0F;
    if (status == YEG_HAVE) {
        a->motion = 0x4ef68ddf5ULL;
        a->speed[0] = a->speed[1] = 0.0F;
    } else if (status == YEG_THROWED) {
        a->init_life = a->life = (s32)ult_vl(w, e, "param_tamago", "life");
        e->art.life = (f32)a->life;
        YEG_BOUNCES(a) = 0;
        xart_motion(w, e, "throwed", "game_throwed");
        for (u32 i = 0; i < SM_HITBOXES; i++)   // (the script's capsule from the node to 1 down is tested as the sphere it sweeps: the shield is met a record later than the capsule would, sp_yoshi_egg_shield 398 / 399)
            if (e->hit.hb[i].state != SM_HB_OFF) {
                e->hit.hb[i].shape = SM_SHAPE_SPHERE;
                e->hit.hb[i].move = (s32)(u32)H("special_hi");   // (staled as Yoshi's up special: the queue of the fighter it scores for)
                e->hit.hb[i].instance = a->use;
            }
    } else {
        a->speed[0] = a->speed[1] = 0.0F;
        a->init_life = a->life = (s32)ult_vl(w, e, "special_hi_data", "burst_frame");
        e->art.life = (f32)a->life;
        xart_motion(w, e, "burst", "game_burst");
        if (kept && e->hit.hb[0].state != SM_HB_OFF) memcpy(e->hit.hb[0].rec, keep, sizeof keep);
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].move = (s32)(u32)H("special_hi"), e->hit.hb[i].instance = a->use;   // (the burst stales as the throw)
    }
}

static void yeg_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (ys_kind(d->kind)) { ys_generate(w, owner, e); return; }
    UltArticle *a = ult_art(e);
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    Vec3 h;
    if (yeg_hand(w, owner, &h)) e->posture.pos = e->posture.pos_prev = v3(h.x, h.y, -kYegHandZ);   // (the carried egg's depth is -5.379 whatever the facing: sp_yoshi_egg_angle_a 474, a throw facing +1)
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->init_life = a->life = 0;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;   // (staled as the move that threw it)
    e->situation = SM_AIR;
    set_status(w, e, YEG_HAVE);
}

// EGG_APPEAR: the egg in the hand
void ult_yoshi_egg_appear(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {   // one egg in the hand: a thrown or bursting egg has left the ArticleModule (sp_yoshi_pbn2_uphi 579: a new egg while the last one bursts; claim ult.yoshi.egg-throw)
        const Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && yeg_kind(o->art.kind) && !ult_cart(o)->ended && world_entity(w, o->art.spawner) == owner && ult_cart(o)->status == YEG_HAVE) return;
    }
    (void)ult_article_generate(w, owner, ULT_YOSHI_ARTICLE_TAMAGO);
}

// EGG_SHOOT: the egg leaves the hand
void ult_yoshi_egg_shoot(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || !yeg_kind(e->art.kind) || ult_cart(e)->ended || world_entity(w, e->art.spawner) != owner) continue;
        UltArticle *a = ult_art(e);
        if (a->status != YEG_HAVE) continue;
        f32 lr = (f32)owner->posture.facing, sx = ult_ext(owner)->trace_stick[0], sy = ult_ext(owner)->trace_stick[1];
        f32 std = ult_vl(w, e, "param_special_hi", "egg_angle_std"), amin = ult_vl(w, e, "param_special_hi", "egg_angle_min"), amax = ult_vl(w, e, "param_special_hi", "egg_angle_max");
        f32 xmax = ult_vl(w, e, "param_special_hi", "egg_stick_x_max"), fx = sx * lr / xmax, ang;
        fx = fx > 1.0F ? 1.0F : fx < -1.0F ? -1.0F : fx;
        ang = fx >= 0.0F ? std + (amin - std) * fx : std + (amax - std) * -fx;   // (forward x: toward the minimum; back: toward the maximum; claim ult.yoshi.egg-angle)
        // the speed is spd_base + spd_coef whatever the stick does: six throws at |stick| 0 .. 1 all leave at 1.582 (claim ult.yoshi.egg-angle; sp_yoshi_egg_angle_a / _b)
        f32 sp = ult_vl(w, e, "param_tamago", "spd_base") + ult_vl(w, e, "param_tamago", "spd_coef"), sn, cs;
        (void)sy;
        ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, e, "param_special_hi", "egg_offs_x"), owner->posture.pos.y + ult_vl(w, e, "param_special_hi", "egg_offs_y"), 0.0F);
        e->posture.facing = owner->posture.facing;
        set_status(w, e, YEG_THROWED);
        a->speed[0] = lr * sp * cs;
        a->speed[1] = sp * sn * ult_vl(w, e, "param_tamago", "spd_y_mul");
        a->fresh = 1;
        a->born = w->tick;
        e->situation = SM_AIR;
    }
}

static void yeg_act(World *w, Entity *e)
{
    if (ys_kind(e->art.kind)) { ys_act(w, e); return; }
    UltArticle *a = ult_art(e);
    if (a->wpn_b[0]) { a->wpn_b[0] = 0; e->situation = SM_AIR; }   // (the floor shows in the record of the touch only)
    Entity *own = world_entity(w, e->art.spawner);
    if (a->status == YEG_HAVE && own && own->kind == SM_KIND_FIGHTER && ult_cext(own)->status == 0xF4) {
        a->frame += a->rate;
        if (a->frame >= 13.0F) a->frame -= 13.0F;
        return;
    }
    if (a->status == YEG_HAVE) {
        a->frame += a->rate;
        if (a->frame >= 13.0F) a->frame -= 13.0F;
        Vec3 h;
        if (own && own->kind == SM_KIND_FIGHTER && yeg_hand(w, own, &h)) e->posture.pos.x = h.x, e->posture.pos.y = h.y;
        return;
    }
    f32 was = a->frame;
    a->frame += a->rate;
    if (a->status == YEG_THROWED) {
        --a->life;
        e->art.life = (f32)a->life;
        a->speed[1] -= ult_vl(w, e, "param_tamago", "acl_y");
        f32 lim = ult_vl(w, e, "param_tamago", "spd_y_max");
        if (a->speed[1] < -lim) a->speed[1] = -lim;
        a->pkf[0] = a->speed[0], a->pkf[1] = a->speed[1];   // (the box's node turns with this: the bounce's new speed shows in the next record's)
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (--a->life <= 0) { remove_weapon(w, e); return; }
    e->art.life = (f32)a->life;
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static void yeg_move(World *w, Entity *e)
{
    if (ys_kind(e->art.kind)) { ys_move(w, e); return; }
    UltArticle *a = ult_art(e);
    if (a->status != YEG_THROWED) return;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    e->situation = SM_AIR;
    f32 fd = 0.0F;
    if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
        f32 rest = e->posture.pos_prev.y + fd + 0.0102595F + ult_vl(w, e, "map_collision_tamago", "up");
        // (only a rhombus that was over the floor in the last record meets it: an egg whose bottom is already under a platform falls on through it, sp_yoshi_pbn2_uphi 343 on Dream Land's
        // top platform; claim ult.yoshi.egg-bound)
        if (e->posture.pos.y <= rest && e->posture.pos_prev.y >= rest) {
            e->situation = SM_GROUND;
            a->wpn_b[0] = 1;
            bool slow = -a->speed[1] < ult_vl(w, e, "param_tamago", "bound_speed_y");
            if (slow) {   // a slow contact makes only part of the sideways step (fitted to the three slow contacts of sp_yoshi_egg_throw 378 / 402 and sp_yoshi_egg_shield 602: 0.649 and 0.5557 of it where the vertical step
                          // reaches 0.762 and 0.327; a fast one makes it whole, 618; claim ult.yoshi.egg-bound)
                f32 plain = (e->posture.pos_prev.y - rest) / -a->speed[1];
                plain = plain < 0.0F ? 0.0F : plain > 1.0F ? 1.0F : plain;
                (void)plain;
                e->posture.pos.x = e->posture.pos_prev.x + a->speed[0] + kYegBoundPush;
            }
            e->posture.pos.y = rest;
            if (slow && YEG_BOUNCES(a) < (s32)ult_vl(w, e, "param_tamago", "max_bound_num")) {
                f32 m = ult_vl(w, e, "param_tamago", "speed_mul_after_bound");
                a->speed[0] *= m;
                a->speed[1] = -a->speed[1] * m;
                YEG_BOUNCES(a)++;
                e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
            } else {
                set_status(w, e, YEG_BURST);
            }
        }
    }
    if (a->status == YEG_THROWED && a->life <= 0 && !a->wpn_b[0]) set_status(w, e, YEG_BURST);   // (the life's end bursts it in the record of the move; one that touched the floor in that record bursts a record later: sp_yoshi_egg_shield 602, sp_yoshi_egg_angle_b 662)   // (the life's end bursts it after the move: the record of life 0 is still the flight's, sp_yoshi_egg_shield 602)
}

static void yeg_collide(World *w, Entity *e)
{
    if (ys_kind(e->art.kind)) return;
    Entity *own = world_entity(w, e->art.spawner);
    if (ult_cart(e)->pkw[2] && (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status != 0xF4)) {   // (Egg Lay's egg goes with the fighter's YOSHI_EGG: its exit sends the removal event, sp_yoshi_egg_lay 492)
        // PT1230b ULT-YOSHI (claim ult.yoshi.egg-lay-break-fx): the shell breaks into YOSHI_TAMAGO_KAKERA on the egg's "have" joint (the game's effect log of
        // Egg Lay in fxsweep yoshi: req_on_joint by the egg, the one request of the break); asked by the spitter (its package), placed at the egg, the colour
        // by its costume (ult_vfx.c variation_effect). A cosmetic event: nothing read back
        const s32 yi = (s32)ult_cart(e)->pkw[3] - 1;
        const Entity *ye = yi >= 0 && yi < w->nentities ? &w->entities[yi] : NULL;
        // (at size 1: at the egg's 1.5 the pieces flew half again as far and big as the game's, sidebyside sp_yoshi_egg_lay 493 .. 499)
        if (ye && ye->kind == SM_KIND_FIGHTER && ye->game == SM_GAME_ULTIMATE)
            ult_fxreq_emit(w, ye, UFX_REQ, UFX_F_WORLD, ult_h40("tamago_kakera"), 0, (const f32[3]){ e->posture.pos.x, e->posture.pos.y, e->posture.pos.z }, NULL, 1.0F);
        remove_weapon(w, e);
        return;
    }
    if (ult_cart(e)->status != YEG_HAVE || !own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status != 0xF4) return;
    e->posture.facing = own->posture.facing;
    if (ult_cart(e)->born == w->tick) return;   // (the record of the spit keeps the place it was made at)
    {
        // the egg hangs on the fighter's trans by the model constraint; the fighter's scale (YOSHI_EGG's counter: reduct_scale growing to egg_scale x its own) carries it up: the offset is
        // 6.2445 at the full scale for Fox (the mean of egg_collision_offset_1_y / _2_y is 5.875: the number is taken in that ratio for the others, claim ult.yoshi.egg-lay-egg)
        f32 full = ult_fp(w, own, "scale") * ult_fp(w, own, "egg_scale");
        f32 mean = 0.5F * (ult_fp(w, own, "egg_collision_offset_1_y") + ult_fp(w, own, "egg_collision_offset_2_y"));
        f32 f = full > 0.0F ? own->posture.scale / full : 1.0F;
        e->posture.pos.x = own->posture.pos.x;
        e->posture.pos.y = own->posture.pos.y + 6.2445F / 5.875F * mean * f;
        e->posture.pos.z = 1.35F;
    }
}


static void yeg_hit(World *w, Entity *e)
{
    if (ys_kind(e->art.kind)) return;   // (a star goes on through what it hits)
    if (ult_art(e)->status != YEG_THROWED) return;
    set_status(w, e, YEG_BURST);
    ult_article_place(w, e);   // (the burst's sphere stands in the record of the hit, sp_yoshi_egg_shield 399)
}

// The thrown egg's box: on a node that turns with the velocity, one unit to the side; the first record's node has not turned (claim ult.yoshi.egg-box)
static void yeg_place_hb(World *w, Entity *e, u32 slot, Vec3 *p)
{
    (void)slot;
    if (ys_kind(e->art.kind)) return;   // (the star's box stays on its node)
    const UltArticle *a = ult_cart(e);
    if (a->status != YEG_THROWED) { *p = e->posture.pos; return; }
    f32 lr = (f32)e->posture.facing, vl = sm_sqrtf(a->pkf[0] * a->pkf[0] + a->pkf[1] * a->pkf[1]);
    if (a->born == w->tick || vl <= 0.0F) *p = v3(e->posture.pos.x - lr, e->posture.pos.y, e->posture.pos.z);
    else *p = v3(e->posture.pos.x + lr * a->pkf[1] / vl, e->posture.pos.y - lr * a->pkf[0] / vl, e->posture.pos.z);
}

// ref: yoshi SPECIAL_N_2 / fn_281e0 SPIT: the egg is made (HAVE in the hand), the throw event reaches the swallowed fighter and its YOSHI_EGG status takes the egg for its object
// (IW_INT_YOSHI_EGG_OBJECT_ID); the egg is the fighter's own article from then (the trace's owner is the fighter) and rides it. Claim ult.yoshi.egg-lay-egg
Entity *ult_yoshi_egg_lay(World *w, Entity *yoshi, Entity *victim)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || e->art.kind != ULT_WK_YOSHI_TAMAGO || ult_cart(e)->ended || world_entity(w, e->art.spawner) != yoshi) continue;
        if (ult_cart(e)->status != YEG_HAVE || ult_cart(e)->born != w->tick) continue;
        e->art.spawner = entity_handle(w, victim);
        e->art.credit = entity_handle(w, victim);
        ult_art(e)->pkw[2] = 1;   // (Egg Lay's)
        ult_art(e)->pkw[3] = entity_index(w, yoshi) + 1;   // (the spitter: the egg's param reads are its, ult_lua.c boma_hook, after the capture is cut)
        ult_art(e)->motion = H("special_n_egg");   // (WEAPON_YOSHI_TAMAGO_STATUS_KIND_SPIT: the status number the trace shows is 2)
        ult_art(e)->frame = 0.0F;
        e->posture.facing = yoshi->posture.facing;   // (the fighter takes the spitter's facing, Link.parent_lr, in its init)
        {   // the record of the spit: the egg stands where the swallowed pose's joint gave it (fitted to the one recording, the spitter facing -1: x 0.77 behind, y 2.88 up at the starting scale)
            e->posture.pos = e->posture.pos_prev = v3(victim->posture.pos.x + 0.7717F * (f32)yoshi->posture.facing, victim->posture.pos.y + 2.8801F, 1.35F);
        }
        return e;
    }
    return NULL;
}

// Egg Throw in the air: the carried egg and the throw's first place follow the owner's place after its move of the record (the game's article reads the hand / the owner after the
// fighter moved: sp_yoshi_pbn2_uphi 390 .. 402, a whole step of the rise behind before). The hitbox phase comes after every move; on the floor nothing moves and the act's place stands.
// Claim ult.yoshi.egg-throw-air
static void yeg_place(World *w, Entity *e)
{
    if (ys_kind(e->art.kind) || ult_cart(e)->pkw[2]) return;
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || own->situation != SM_AIR) return;
    UltArticle *a = ult_art(e);
    Vec3 h;
    if (a->status == YEG_THROWED && a->born == w->tick) {
        const f32 lr = (f32)own->posture.facing;
        e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + lr * ult_vl(w, e, "param_special_hi", "egg_offs_x"), own->posture.pos.y + ult_vl(w, e, "param_special_hi", "egg_offs_y"), 0.0F);
    } else if (a->status == YEG_HAVE && yeg_hand(w, own, &h)) {
        e->posture.pos.x = h.x, e->posture.pos.y = h.y;
    }
}
