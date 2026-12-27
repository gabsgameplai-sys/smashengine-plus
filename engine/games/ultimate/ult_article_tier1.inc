// ult_article_tier1.inc — research/ultimate/status_interpreter.md section 20a: the weapons that hit the dummy or that a fighter's status waits on, for Kamui,
// Ridley, Dark Samus, Snake, Wario, Villager, Byleth, Yoshi, Sonic, Pac-Man, Lucas and Hero. Included at the end of ult_article.c (it uses that file's statics), so that the
// wave 4 work stays in one place and the dispatch points in the shared phases are single lines (`if (t1_kind(..)) { w4_xxx(..); return; }`).
//
// Each kind has a UltWeaponDef row in kWeapons (the character, the article id the fighter's script passes, the agent whose scripts it plays, the flags of its hits and the vl.prc group of
// its params). The fighter's lua / ACMD makes it (ult_article_generate -> t1_generate), changes its motion and removes it; its own phases are the w4_* functions below, one block per kind.

// --- the kinds ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
static bool kryu_kind(s32 kind) { return kind == ULT_WK_KAMUI_RYUSENSYA || zpar_kind(kind) || kfcs_kind(kind); }   // (ZSS's Paralyzer shot rides it: ult_ft_szerosuit_art.inc)
static bool kmodel_kind(s32 kind) { return kind == ULT_WK_KAMUI_DRAGONHAND || kind == ULT_WK_KAMUI_SPEARHAND || kind == ULT_WK_KAMUI_WATERDRAGON || kind == ULT_WK_NESS_YOYO_HEAD || kind == ULT_WK_BAYO_WWARM || kind == ULT_WK_BAYO_WWLEG || kind == ULT_WK_PICKEL_PUSHOBJECT; }   // (and Ness's yo-yo head, Bayonetta's Wicked Weave limbs, Steve's piston: ult_article_scripted.inc)
static bool marrow_kind(s32 kind) { return kind == ULT_WK_MASTER_ARROW1 || kind == ULT_WK_MASTER_ARROW2; }
static bool mprop_kind(s32 kind) { return kind == ULT_WK_MASTER_BOW || kind == ULT_WK_MASTER_AXE || kind == ULT_WK_MASTER_SPEAR || kind == ULT_WK_MASTER_SWORD || kind == ULT_WK_MASTER_BATON || kind == ULT_WK_MASTER_SWORDFLARE; }
static bool sgren_kind(s32 kind) { return kind == ULT_WK_SNAKE_GRENADE_ITEM; }
static bool smorph_kind(s32 kind) { return kind == ULT_WK_SAMUS_BOMB || kind == ULT_WK_SAMUSD_BOMB; }
static bool rbreath_kind(s32 kind) { return kind == ULT_WK_RIDLEY_BREATH; }
static bool mrocket_kind(s32 kind) { return kind == ULT_WK_MURABITO_CLAYROCKET || kind == ULT_WK_SHIZUE_CLAYROCKET; }   // (wave 20d: Isabelle's Lloid Rocket is Villager's)
static bool mballoon_kind(s32 kind) { return kind == ULT_WK_MURABITO_BALLOON || kind == ULT_WK_SHIZUE_BALLOON; }
static bool mhouse_kind(s32 kind) { return kind == ULT_WK_MURABITO_HOUSE; }
// the models that only follow the fighter's calls (Kamui's hands and dragon, Villager's balloons, helmet, seed, sprout and house)
static bool wmodel_kind(s32 kind)
{
    return kmodel_kind(kind) || mprop_kind(kind) || kind == ULT_WK_SNAKE_GRENADE_PIN || mballoon_kind(kind) || kind == ULT_WK_MURABITO_HELMET || kind == ULT_WK_MURABITO_SEED || kind == ULT_WK_MURABITO_SPROUT || mhouse_kind(kind);
}
#include "ult_ft_murabito_art_balloon.inc"
static void mw_act(World *w, Entity *e);   // (wave 37d)
static void mw_start(World *w, Entity *e);
static void mw_attack_note(Entity *e, const u32 *args, u32 nargs);
static void ww_generate(World *w, Entity *owner, Entity *e);   // (PB-W-U-DESYNC4: Bayonetta's Wicked Weave limbs)
static void pk_piston_generate(World *w, Entity *owner, Entity *e);   // (Steve's throws' piston)
static bool wr_kind(s32 kind);   // (wave 36a: Isabelle's Fishing Rod, ult_ft_shizue_art_rod.inc)
static bool wt_kind(s32 kind);   // (wave 35e: Villager's sprout, tree, stump and water, ult_ft_murabito_art_tree.inc)
static void vfw_shoot(World *w, Entity *e);   // (wave 53b: Villager's firework, ult_ft_murabito_art_weeds.inc)
static void wr_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void wr_status(World *w, Entity *e, s32 status);
static void wr_act(World *w, Entity *e);
static void wr_move(World *w, Entity *e);
static void wh_move(World *w, Entity *e);   // (wave 37a: the rod's first hook search, ult_ft_shizue_art_rod_hook.inc)
static void wr_place(World *w, Entity *e);
static void wt_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void wt_status(World *w, Entity *e, s32 status);
static void wt_act(World *w, Entity *e);
static void wt_move(World *w, Entity *e);
static void wt_collide(World *w, Entity *e);
static void wt_hit(World *w, Entity *e);
static bool sspring_kind(s32 kind) { return kind == ULT_WK_SONIC_GIMMICKJUMP; }
// wave 5 (ult_article_tier2.inc, included after this file): its kinds ride the same dispatch points
static bool t2_kind(s32 kind);
static bool t3_kind(s32 kind);
static bool t3_no_lag(s32 kind);   // (wave 6, ult_article_tier3.inc: reached through t2_kind and the w5_* functions)
static bool t2_new_events(s32 kind);
static bool t2_single(s32 kind);
static void t2_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void t2_status(World *w, Entity *e, s32 status);
static void t2_act(World *w, Entity *e);
static void t2_move(World *w, Entity *e);
static void t2_collide(World *w, Entity *e);
static void t2_hit(World *w, Entity *e);
static bool t2_reach(World *w, const Entity *e, f32 radius, f32 *out);
static bool t2_shoot(World *w, Entity *owner, Entity *e);
static bool t2_change_motion(World *w, Entity *owner, s32 article_id, u64 motion);
static bool t1_kind(s32 kind) { return t2_kind(kind) || sgren_kind(kind) || kind == ULT_WK_SNAKE_GRENADE_PIN || marrow_kind(kind) || mprop_kind(kind) || sspring_kind(kind) || kryu_kind(kind) || wmodel_kind(kind) || smorph_kind(kind) || rbreath_kind(kind) || mrocket_kind(kind) || wt_kind(kind) || wr_kind(kind); }
// the kinds whose hits the probe logs as a hit event plus a damage event naming the item (the others show the damage event alone: Kamui's shot, whose hit is paralysis, and Ridley's fireball)
// the kinds whose hit leaves the weapon without a hitlag of its own in the log (the damage event's hitlag_attacker is 0): all but the rocket, which stops for the hit
static bool dh_kind(s32 kind);   // (wave 7: Duck Hunt's clay and can stop for their hits, ult_ft_duckhunt_art.inc)
static bool t1_no_attacker_lag(s32 kind) { return t1_kind(kind) && kind != ULT_WK_KAMUI_WATERDRAGON && kind != ULT_WK_ZELDA_PHANTOM && !kfcs_kind(kind) && !mrocket_kind(kind) && kind != ULT_WK_MURABITO_TREE && kind != ULT_WK_MURABITO_FLOWERPOT && kind != ULT_WK_SHIZUE_POT && kind != ULT_WK_MURABITO_BOWLINGBALL && !dh_kind(kind) && (!t3_kind(kind) || t3_no_lag(kind)); }
static bool t1_new_events(s32 kind) { return t1_kind(kind) && (!kryu_kind(kind) || kfcs_kind(kind)) && !rbreath_kind(kind) && !marrow_kind(kind) && kind != ULT_WK_NESS_YOYO_HEAD && kind != ULT_WK_BAYO_WWARM && kind != ULT_WK_BAYO_WWLEG && kind != ULT_WK_PICKEL_PUSHOBJECT && t2_new_events(kind); }   // (the yo-yo head, the Wicked Weave limbs, Steve's piston: the probe lists their damage event alone, with no attacker)
// the kinds whose hitbox offset z runs along the flight (the arrows': the script's z 1.5 is 1.5 ahead of the node)
static bool t1_zs_along(s32 kind) { return kind == ULT_WK_KAMUI_WATERDRAGON || zpar_kind(kind) || kfcs_kind(kind) || marrow_kind(kind) || kind == ULT_WK_ROBOT_BEAM || ew_kind(kind); }
// the kinds the ArticleModule holds one of (a second generate_article while one is out makes nothing)
static bool t1_single(s32 kind) { return t2_single(kind) || sspring_kind(kind) || kmodel_kind(kind) || kind == ULT_WK_MURABITO_HELMET || kind == ULT_WK_MURABITO_HOUSE || mrocket_kind(kind) || kind == ULT_WK_MURABITO_SPROUT || kind == ULT_WK_MURABITO_TREE || kind == ULT_WK_MURABITO_FIREWORK || kind == ULT_WK_MURABITO_FLOWERPOT || kind == ULT_WK_SHIZUE_POT || kind == ULT_WK_MURABITO_BOWLINGBALL || wr_kind(kind); }   // (the bowling ball: the smash's hold replays generate_article_enable)

// --- Kamui ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_kamui kamui_ryusensya REGULAR (pre +0x22420 init_settings AIR / KINETIC NORMAL; main +0x22660: motion "regular" (0x74a7103d4), or 0x8fb0d5477 at HOLD_RATE 1.0; every update the
// life counts down, fn_22a50 ends it) and the fighter's SPECIAL_N shoot: the Dragon Fang Shot is made param_special_n shoot_offset_x forward and shoot_offset_y up of the fighter, at param_ryusensya
// speed_min .. speed_max for life_min .. life_max by the charge. The dragon hand (kind 373), the spear hand (374) and the water dragon (375) are the models of the other specials and the
// entrance: they hold no hitbox of their own beyond the fighter's scripts' and follow the fighter's calls.

// the charge ratio of the shot (the fighter's hold over param_special_n max_hold_frame); 0 for a tap
static f32 kryu_rate(World *w, Entity *owner)
{
    // (the status code keeps the hold in the float 0x01000007 and its ratio to param_special_n max_hold_frame in 0x01000008, FIGHTER_KAMUI_STATUS_SPECIAL_N_WORK_FLOAT_HOLD_RATE;
    // the shot reads it as WEAPON_KAMUI_RYUSENSYA_INSTANCE_WORK_ID_FLOAT_HOLD_RATE: sp_kamui_charge, speed 1.33 .. 2.8 over r = 0 .. 1; claim ult.kamui.charge)
    (void)w;
    f32 r = 0.0F;
    (void)ult_wk_get_float(ult_cext(owner), 0x01000008u, &r);
    return r < 0.0F ? 0.0F : r > 1.0F ? 1.0F : r;
}

// --- Samus's and Dark Samus's bomb ---------------------------------------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_samus(d) WEAPON_SAMUS_BOMB FALL (pre +0x259b0: init_settings AIR / KINETIC RESET, INT_LIFE = param_bomb life; main +0x254c0: motion "fall") and BURST_ATTACK (main +0x25620:
// motion "burst_attack"); the C++ gives the flight: it leaves the morph ball up at param_bomb firing_speed_y, falling by accele_gravity a tick to max_falling_speed, and bursts when
// its life is out (sp_samusd_art 631 .. 718: made at (35.993, 8.305) from (36, 5.185), vy 0.5 -0.03 a tick, the burst on the 71st record). Claim ult.samusd.bomb.
#define SMB_FUSE(a) ((a)->pkw[0])   // updates left before the burst

// the floor under the rhombus (map_collision_bomb, half-diagonals 2.5): the bomb rests on its bottom vertex; a fall faster than min_bound_enable_speed bounces at 0.6 of the speed (sp_samusd_art 673: -0.76 gives 0.456 less one gravity step)
static void smorph_floor(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 fd = 0.0F, down = ult_vl(w, e, "map_collision_bomb", "down");   // (down is negative)
    if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &fd) < 0) return;
    f32 floor_y = e->posture.pos.y + 1.0F + fd, bottom = e->posture.pos.y + down;
    if (bottom > floor_y + 0.01F || a->speed[1] > 0.0F) return;
    e->posture.pos.y = floor_y + 0.01F - down;   // (it rests 0.01 over the floor: sp_samusd_art 673, y 2.51)
    e->situation = SM_GROUND;   // (the record of the touch shows the floor: sp_samus_bomb_jump 393, 453)
    f32 mn = ult_vl(w, e, "param_bomb", "min_bound_enable_speed");
    a->speed[1] = -a->speed[1] >= mn ? -a->speed[1] * 0.6F : 0.0F;   // (0.6: param_bomb's unnamed 0x1c309814d2; the bounce of 673 is 0.76 -> 0.456, then gravity)
}

// the model's scale: 1 until the script's CHANGE_SCALE (frame 31), then down to param_breath vanish_scale at the end of the life
static f32 rbreath_scale(World *w, const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    f32 v = ult_vl(w, e, "param_breath", "vanish_scale"), life = (f32)a->init_life;
    if (a->frame <= 31.0F || life <= 30.0F) return 1.0F;
    f32 t = (a->frame - 31.0F) / (life - 30.0F);
    return 1.0F - (1.0F - v) * (t > 1.0F ? 1.0F : t);
}

// The bomb jump: the burst's first record after it began throws its owner up when he stands in its blast. The C++ (the bomb's BOMBJUMP int, set when the burst starts, and the fighter's
// reply) is not read: the sphere is param_special_lw sp_lw_bj_hit_size (7.4) round the bomb against the owner's column, the statuses that take it are the free ones and the morph ball's (a
// Charge Shot held in SPECIAL_N does not: sp_samusd_bomb 421), straight up (the stick's lean is untraced). The status is SAMUS_STATUS_KIND_BOMB_JUMP (0x1E8), whose pre sends it on to
// BOMB_JUMP_A and whose init throws the fighter at sp_lw_bj_spd0 along FLOAT_BOMBJUMP_ANG (sp_samusd_art 701 / 702, sp_samusd_bomb 807 / 808, 847 / 848). Claim ult.samusd.bomb-jump.
static void smorph_bomb_jump(World *w, Entity *e)
{
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || !ult_cext(own)->in_play) return;
    s32 st = ult_cext(own)->status;
    bool free_st = st == UST_WAIT || st == UST_WALK || st == UST_DASH || st == UST_RUN || st == UST_FALL || st == UST_LANDING || st == UST_LANDING_LIGHT || st == 0x1E6 || st == 0x1E7;   // (the landing lag of a hop too: Samus in LANDING 22 is thrown up by the bomb 15.8 over her, sp_samus_bomb_jump 582; claim ult.samus.bomb-jump-landing)
    // (and the crouch: Samus crouching on her own bomb is thrown into the ball, pt_samus_bomb_squat 422 from SQUAT_WAIT; the playtest 2026-12-19. SQUAT / SQUAT_RV are taken with it, untraced)
    free_st = free_st || st == UST_SQUAT || st == UST_SQUAT_WAIT || st == UST_SQUAT_RV;
    if (!free_st) return;
    f32 r = ult_vl(w, own, "param_special_lw", "sp_lw_bj_hit_size");
    f32 dx = own->posture.pos.x - e->posture.pos.x, by = e->posture.pos.y - own->posture.pos.y;
    f32 cy = by < 0.0F ? 0.0F : by > 10.0F ? 10.0F : by;   // (the closest point of the owner's column, 10 high)
    f32 dy = cy - by;
    if (dx * dx + dy * dy > r * r) return;
    (void)ult_wk_set_float(ult_cext(own), 0x4Du, ULT_PI * 0.5F);
    ult_change_status(w, own, 0x1E8);
}

static void t1_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (t2_kind(d->kind)) { t2_generate(w, owner, e, d); return; }
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    if (wt_kind(d->kind)) { wt_generate(w, owner, e, d); return; }
    if (wr_kind(d->kind)) { wr_generate(w, owner, e, d); return; }
    if (zpar_kind(d->kind)) { zpar_generate(w, owner, e, d); return; }
    if (kfcs_kind(d->kind)) { kfcs_generate(w, owner, e, d); return; }
    if (kryu_kind(d->kind)) {
        f32 r = kryu_rate(w, owner);
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_n", "shoot_offset_x"), owner->posture.pos.y + ult_vl(w, owner, "param_special_n", "shoot_offset_y"), 0.0F);
        a->pending = 0;
        a->fresh = 1;
        f32 lo = ult_vl(w, owner, d->params, "life_min"), hi = ult_vl(w, owner, d->params, "life_max");
        a->init_life = a->life = (s32)(lo + (hi - lo) * r - 2.0F);   // (the first record shows two ticks less than the param: 54 for 56.2, 48 for 50.2, 43 for 45)
        e->art.life = (f32)a->life;
        lo = ult_vl(w, owner, d->params, "speed_min"), hi = ult_vl(w, owner, d->params, "speed_max");
        a->speed[0] = lr * (lo + (hi - lo) * r);
        a->speed[1] = 0.0F;
        a->lerp = r;
        set_status(w, e, 0);
    } else if (smorph_kind(d->kind)) {
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x - 0.0073F, owner->posture.pos.y + 3.12F, 0.0F);   // (the morph ball's centre: sp_samusd_art 631, the fighter at y 5.185 and the bomb at 8.305; the ground case is the same joint, untraced)
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;   // (the probe's lifetime shows INT_LIFE's start value all through)
        SMB_FUSE(a) = a->life - 2;
        a->speed[0] = 0.0F;
        a->speed[1] = ult_vl(w, owner, d->params, "firing_speed_y");
        e->situation = SM_AIR;
        set_status(w, e, 0);
    } else if (rbreath_kind(d->kind)) {
        // ref: param_special_n shoot_offset_x / _y (14.8, 11.5: sp_ridley_art 369, (21.2, 11.51) from (36, 0.0103)) and param_breath: life, and the launch at init_degree +- random_degree and
        // min_init_speed .. max_init_speed (the traced launch, 1.8 at 31 degrees, replays: oracle item.launch)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_n", "shoot_offset_x"), owner->posture.pos.y + ult_vl(w, owner, "param_special_n", "shoot_offset_y"), 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        f32 launch[2] = { 0.0F, 0.0F };
        if (oracle(w, owner, "item.launch", launch, sizeof launch)) {
            a->speed[0] = launch[0];
            a->speed[1] = launch[1];
        } else {
            f32 deg = ult_vl(w, owner, d->params, "init_degree") + ult_vl(w, owner, d->params, "random_degree") * ((f32)rng_gameplay(w, entity_index(w, owner), "ult.ridley.breath-angle", 201) / 100.0F - 1.0F);
            f32 sp = ult_vl(w, owner, d->params, "min_init_speed"), sn, cs;
            ult_sincos(deg * (ULT_PI / 180.0F), &sn, &cs);
            a->speed[0] = lr * sp * cs;
            a->speed[1] = sp * sn;
        }
        a->pkw[0] = 0;   // the bounces so far
        {   // ref: param_breath max_attack_mul over the charge rate (the fighter's SPECIAL_N charge count over param_special_n max_charge_frame, not clamped: the held breath's 27 of 26 gives
            // 7.1420193 = 4.5 x 1.05 x 1.2 x (1 + 0.25 x 27 / 26), sp_ridley_nhold 420; claim ult.ridley.breath-charge)
            bool cok = false;
            u32 cid = ult_lua_cval("FIGHTER_RIDLEY_STATUS_SPECIAL_N_WORK_INT_CHARGE_COUNT", &cok);
            s32 cnt = 0;
            f32 mx = ult_vl(w, owner, "param_special_n", "max_charge_frame");
            if (cok && mx > 0.0F && ult_wk_get_int(ult_cext(owner), cid, &cnt) && cnt > 0) a->power_mul = 1.0F + (ult_vl(w, owner, d->params, "max_attack_mul") - 1.0F) * ((f32)cnt / mx);
        }
        set_status(w, e, ULT_WS_BREATH_FLY);
    } else if (mrocket_kind(d->kind)) {
        // ref: lua2cpp_murabito murabito_clayrocket READY (pre +0x2b910, main +0x2bb50: motion "ready"): made in front of him, 11.419 forward and 6.961 up (sp_murabito_art 481: (24.581, 6.961) from (36, 0.0103), a fit
        // of the joint it rides), waiting until the fighter's shoot
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 11.419F, owner->posture.pos.y + 6.951F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        a->pkw[0] = 0;   // on the floor
        e->situation = SM_AIR;
        if (d->kind == ULT_WK_SHIZUE_CLAYROCKET) {   // Isabelle's: put on the floor 6.8 ahead of her (sp_shizue_down_hit 356: (-11.466, 0.01) from (-4.666, 0.0103)), waiting for a second press
            e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 6.8F, owner->posture.pos.y, 0.0F);
            e->situation = SM_GROUND;
        }
        set_status(w, e, ULT_WS_ROCKET_READY);
    } else if (sgren_kind(d->kind)) {
        // ref: the script game_specialnstart (frame 0: generate_article GRENADE and GRENADE_PIN): the grenade is in his hand from the record of the generate (state 2, the hand's animation is not
        // imported: its place is not compared), life param_snakegrenade life; the fuse runs from the pull (sp_snake_art 341 .. 490)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x - lr * 0.608F, owner->posture.pos.y + 10.52F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        a->pkw[0] = (s32)(w->tick + (u32)ult_vl(w, owner, d->params, "life") - 1u);   // the tick of the explosion (the fuse runs through the item's own hit stop)
        e->posture.facing = -owner->posture.facing;   // (the held item shows the other facing)
        e->situation = SM_AIR;
        set_status(w, e, ULT_WS_SGREN_HAVED);
    } else if (d->kind == ULT_WK_SNAKE_GRENADE_PIN) {
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        e->situation = SM_GROUND;
        e->posture.facing = owner->posture.facing;
        a->visible = 0;
        set_status(w, e, 0);
        // the probe lists the weapon born with the item before it (the weapons' battle object ids sort first): the pin is id 0 and the grenade id 1 although the script makes the grenade first
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *g = &w->entities[i];
            if (g != e && g->kind == SM_KIND_ARTICLE && g->art.kind == ULT_WK_SNAKE_GRENADE_ITEM && g->art.spawner == e->art.spawner && ult_cart(g)->born == w->tick && g->art.id + 1 == e->art.id) {
                u32 t = g->art.id;
                g->art.id = e->art.id;
                e->art.id = t;
            }
        }
        a->born = w->tick;
    } else if (marrow_kind(d->kind)) {
        // ref: lua2cpp_master master_arrow1 HAVED (held on the bow, life 17 = param_arrow1 life) and FLY (init +0xe80: speed param_arrow1 speed_x x lr, the motion "fly", exec +0x1180: the life counts down): let go by
        // the shoot at arrow_offset_x forward and arrow_offset_y up of the fighter (param_special_n; the _max pair for the full charge), sp_master_art 385: (21, 10.01) from (36, 0.0103)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 2.0F, owner->posture.pos.y + 10.0F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        e->situation = SM_AIR;
        set_status(w, e, 0);
    } else if (mprop_kind(d->kind)) {
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        e->situation = mw_kind(d->kind) ? SM_GROUND : SM_AIR;   // (the axe's first record shows the ground flag, in the air too: sp_master_dhit 339, sp_master_dhit_air 353)
        set_status(w, e, 0);
    } else if (sspring_kind(d->kind)) {
        // ref: lua2cpp_sonic sonic_gimmickjump (START main +0x20f30, WAIT +0x21510, SPRING_SQUAT +0x22640, SPRING +0x22a90: the exist counter param_gimmickjump exist_frame counts down in each, the motions "spring_squat" /
        // "spring"): made at his place by the up special, born in SPRING_SQUAT (sp_sonic_art 761)
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        a->pkw[0] = (s32)ult_vl(w, owner, d->params, "exist_frame");
        {   // made in the air (no floor at its feet; the fighter's situation is already the air's on the floor too): the squat ends in FALL, not SPRING; claim ult.sonic.spring-fall
            f32 fd = 0.0F;
            a->pkw[1] = env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 0.5F }, &fd) < 0 || fd < -1.5F;   // (fd: the floor's offset from the point, below it negative)
        }
        e->situation = SM_GROUND;   // (it stands on the floor: the record shows the ground flag, the air one's making too)
        set_status(w, e, 2);
    } else if (mballoon_kind(d->kind)) {
        // the balloons of Balloon Trip: the fighter's SPECIAL_HI_BALLOON_NUM (0x100000bf) counts those he has made (the C++ of the generate; status 489 reads it, sp_murabito_art 781)
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        e->situation = SM_AIR;
        s32 n = 0;
        (void)ult_wk_get_int(ult_cext(owner), 0x100000bfu, &n);
        (void)ult_wk_set_int(ult_ext(owner), 0x100000bfu, n + 1);
        ult_kinetic_balloon_refresh(w, owner);
        set_status(w, e, 0);
        e->posture.facing = 0;   // (the balloons' records show facing 0)
        e->situation = SM_GROUND;   // (the record of the making shows the ground flag, the next ones none)
        mb_place(w, e);
        // one generate_article makes the pair: the trace lists two balloons (ids 4 and 5) born together at 768 although the status code calls it once (the count then reads 2; claim ult.murabito.balloon-pair)
        if (!a->pkw[3] && n == 0) {
            Entity *twin = article_spawn(w, entity_game(w, owner), owner, d->kind, 0, d->flags);
            if (twin) {
                UltArticle *b = ult_art(twin);
                twin->art.id = next_item_id(w);
                twin->fighter.chr = owner->fighter.chr;
                twin->fighter.port = -1;
                b->hit_victim = b->shield_victim = b->clank_other = -1;
                b->power_mul = b->speed_mul = 1.0F;
                b->visible = 1;
                b->rate = 1.0F;
                twin->posture.facing = 0;
                twin->posture.pos = twin->posture.pos_prev = e->posture.pos;
                twin->situation = SM_GROUND;
                b->pending = 0;
                b->fresh = 1;
                b->pkw[3] = 1;
                (void)ult_wk_set_int(ult_ext(owner), 0x100000bfu, n + 2);
                ult_kinetic_balloon_refresh(w, owner);
                set_status(w, twin, 0);
                b->born = w->tick;
                mb_place(w, twin);
            }
        }
    } else if (mhouse_kind(d->kind)) {
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y, -10.0F);   // (the entrance's house stands 10 behind: sp_murabito_art 4)
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        e->situation = SM_AIR;
        set_status(w, e, 1);
        a->motion = 0x7997fc339ULL;
    } else {
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        e->situation = SM_AIR;
        set_status(w, e, 0);
        if (d->kind == ULT_WK_BAYO_WWARM || d->kind == ULT_WK_BAYO_WWLEG) ww_generate(w, owner, e);   // (the Wicked Weave limb plays its fighter's motion: ult_article_scripted.inc)
        if (d->kind == ULT_WK_PICKEL_PUSHOBJECT) pk_piston_generate(w, owner, e);   // (Steve's piston: ult_article_scripted.inc)
    }
}

static void t1_status(World *w, Entity *e, s32 status)
{
    if (mballoon_kind(e->art.kind)) { mb_status(w, e, status); return; }   // (wave 38h)
    if (t2_kind(e->art.kind)) { t2_status(w, e, status); return; }
    if (wt_kind(e->art.kind)) { wt_status(w, e, status); return; }
    if (wr_kind(e->art.kind)) { wr_status(w, e, status); return; }
    UltArticle *a = ult_art(e);
    if (zpar_kind(e->art.kind)) { zpar_status(w, e); return; }
    if (kfcs_kind(e->art.kind)) { kfcs_status(w, e); return; }
    if (kryu_kind(e->art.kind)) {
        if (a->lerp >= 1.0F) {   // (main: HOLD_RATE 1.0 plays the other motion, 0x8fb0d5477, whose script is 0xcac81cb1c: damage 11, angle 55, bkb 40)
            ult_article_motion(w, e, "kamui_ryusensya", 0xcac81cb1cULL);
            a->motion = 0x8fb0d5477ULL;
        } else {
            xart_motion(w, e, "regular", "game_regular");
        }
    } else if (sgren_kind(e->art.kind)) {
        if (status == ULT_WS_SGREN_HAVED) {
            a->motion = 0x4d27eea40ULL;
            a->frame = 0.0F;
        } else if (status == ULT_WS_SGREN_THROWN) {
            a->frame = 0.0F;   // (the thrown item's motion starts over: 369 shows frame 0)
            // the thrown grenade's attack (the item's script is not in the extraction: the trace's values): a sphere of 1.6 on the item, damage 1.0, angle 361, no knockback, hitlag 0.5; the hit deals 2.6553 = 1.0
            // x 1.2 x 2.2127 (the factor is one sample's; claim ult.snake.grenade-damage)
            a->motion = 0x54f934137ULL;
            hitbox_activate(&e->hit, 0, 0);
            Hitbox *hb = &e->hit.hb[0];
            hb->bone = ULT_BONE_TOP;
            hb->damage = 1.0F, hb->angle = 361, hb->kbg = 0.0F, hb->bkb = 0.0F, hb->wkb = 0.0F, hb->radius = 1.6F;
            hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
            hb->shape = SM_SHAPE_SPHERE;
            hb->hitlag_mul = 0.5F, hb->sdi_mul = 1.0F;
            hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
            hb->move = -1;
            hb->instance = 0;
            a->hb_attr[0] = H("collision_attr_normal");
            a->no_stale = 1;
            a->power_mul = 2.2127338F;
            e->situation = SM_AIR;
        } else {   // EXPLODE: the item stands where it is; a sphere of 12 then 20 (damage 9, angle 80, kbg 69, bkb 60, fire)
            a->motion = 0x444e33ba2ULL;
            a->frame = 0.0F;
            a->speed[0] = a->speed[1] = 0.0F;
            hitbox_clear_all(&e->hit);   // (the explosion's hit list starts empty: 490 shows none, 491 the dummy)
            hitbox_activate(&e->hit, 0, 0);
            Hitbox *hb = &e->hit.hb[0];
            hb->bone = ULT_BONE_TOP;
            hb->damage = 9.0F, hb->angle = 80, hb->kbg = 69.0F, hb->bkb = 60.0F, hb->wkb = 0.0F, hb->radius = 12.0F;
            hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
            hb->shape = SM_SHAPE_SPHERE;
            hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;
            hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
            hb->move = -1;
            hb->instance = 0;
            a->hb_attr[0] = H("collision_attr_fire");
            a->no_stale = 1;
            a->power_mul = 1.0132F;   // (the hit deals 10.94256 = 9 x 1.2 x 1.0132: the staleness and freshness of the move whose queue the flight's hit entered; one sample, claim ult.snake.grenade-damage)
        }
    } else if (marrow_kind(e->art.kind)) {
        if (status == 0) {
            a->motion = 0x5eed375b6ULL;   // (the held arrow's motion: sp_master_art 341)
            a->frame = 0.0F;
        } else if (status == 3) {   // SEARCH (the full charge's ray: ult.master.arrow2-search)
            xart_motion(w, e, "search", "game_search");
        } else {
            a->speed[0] = (f32)e->posture.facing * ult_vl(w, e, e->art.kind == ULT_WK_MASTER_ARROW2 ? "param_arrow2" : "param_arrow1", "speed_x");
            a->speed[1] = 0.0F;
            xart_motion(w, e, "fly", "game_fly");
        }
    } else if (sspring_kind(e->art.kind)) {
        // the motions: SPRING_SQUAT 0xcb6b2c79c, SPRING and WAIT 0x66b3e1469 (the held last frame); the model is not imported, the motion is named by hash
        a->motion = status == 2 ? 0xcb6b2c79cULL : status == 5 ? 0x66b3e1469ULL : 0x66b3e1469ULL;
        if (status != 1 && status != 6) a->frame = 0.0F;   // (BOUND plays on in the fall's motion: 357 shows frame 25)
        if (status == 2 || status == 3) a->pkw[0]--;   // (SPRING_SQUAT and SPRING count the exist counter in their init too: the spring of sp_sonic_pt_spring2 goes at 717, 236 records after it was made, through its squat and three SPRINGs; claim ult.sonic.spring-replace)
        if (status == 4) xart_motion(w, e, "fall", "game_fall");   // FALL: game_fall's box (4%, 48 degrees, kbg 90, bkb 30, size 6 at 6 up) the whole fall (sp_sonic_w53d_spring_air 332 .. 356)
        else if (status == 6 || status == 5) hitbox_clear_all(&e->hit), memset(&e->scripts[0], 0, sizeof e->scripts[0]);   // (BOUND lists no box: 357)
    } else if (e->art.kind == ULT_WK_SHIZUE_CLAYROCKET && status != ULT_WS_ROCKET_READY) {
        // Isabelle's Lloid Trap is not Villager's rocket: it takes off straight up out of the floor (lua2cpp_shizue shizue_clayrocket FLY pre / main: param_clayrocket init_speed along the
        // floor's normal, accel to limit_speed, the motion "fly"; BURST main: the motion "burst", hidden). Its statuses carry the game's numbers (FLY 1, BURST 2). Claim ult.shizue.lloid-fly
        if (status == ULT_WS_LLOID_FLY) {
            a->speed[0] = 0.0F;
            a->speed[1] = ult_vl(w, e, "param_clayrocket", "init_speed");
            e->situation = SM_AIR;
            xart_motion(w, e, "fly", "game_fly");
        } else if (status == ULT_WS_LLOID_BURST) {
            a->speed[0] = a->speed[1] = 0.0F;
            a->visible = 0;
            xart_motion(w, e, "burst", "game_burst");
        }
    } else if (mrocket_kind(e->art.kind)) {
        if (status == ULT_WS_ROCKET_READY) {
            xart_motion(w, e, "ready", "game_ready");
        } else if (status == ULT_WS_ROCKET_RIDE) {
            xart_motion(w, e, "ride", "game_ride");
        } else if (status == ULT_WS_ROCKET_FLY) {
            a->speed[0] = (f32)e->posture.facing * ult_vl(w, e, "param_clayrocket", a->pkw[2] ? "ride_init_speed" : "fly_speed");
            a->speed[1] = 0.0F;
            xart_motion(w, e, "fly", "game_fly");
        } else if (status == ULT_WS_ROCKET_FALL) {   // (the flight's end after fall_start_frame: ult.murabito.rocket-fall)
            // (the motion goes on at its frame; the weapon's lua makes its attack again, weaker and smaller, not swept: 5.0 damage, 3.0, angle 55, bkb 60 at 663 of sp_murabito_air)
            Hitbox *hb = &e->hit.hb[0];
            hb->damage = 5.0F; hb->radius = 3.0F; hb->angle = 55; hb->bkb = 60.0F;
            hb->state = SM_HB_NEW;   // (placed again without a sweep)
            a->speed[1] = 0.0F;
        } else if (status == ULT_WS_ROCKET_BURST) {   // (main: the energy off, the motion "burst" and its script's hitbox, which takes over the flight's slot: its first record sweeps from the last place and keeps the hit list)
            a->speed[0] = a->speed[1] = 0.0F;
            xart_motion(w, e, "burst", "game_burst");
        }
    } else if (rbreath_kind(e->art.kind)) {
        if (status == ULT_WS_BREATH_FLY) {
            xart_motion(w, e, "fly", "game_fly");
        } else {   // the end: no hitbox, the motion 0x5672ed073 (the flight goes on at the speed it had)
            hitbox_clear_all(&e->hit);
            a->motion = 0x5672ed073ULL;
            a->frame = 0.0F;
        }
    } else if (smorph_kind(e->art.kind)) {
        if (status == 0) {
            xart_motion(w, e, "fall", "game_fall");
        } else {   // BURST_ATTACK (pre: GROUND_CORRECT_KIND_NONE; init: the energy off, hidden): the ball stands where it was, its hitboxes the burst's
            hitbox_clear_all(&e->hit);
            a->speed[0] = a->speed[1] = 0.0F;
            xart_motion(w, e, "burst_attack", "game_burstattack");
        }
    }
}

// ref: the water dragon's weapon code sets its attacks' power from the owner's SPECIAL_LW_HIT work (FLOAT 0x1000007: the absorbed damage x attack_mul, at least attack_min, clamped by the
// status init): claim ult.kamui.counter
static void wd_power(World *w, Entity *e)
{
    const Entity *own = world_entity(w, e->art.spawner);
    f32 p = 0.0F;
    if (!own || own->kind != SM_KIND_FIGHTER || !ult_wk_get_float(ult_cext(own), 0x01000007u, &p) || p <= 0.0F) return;
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = p;
}

// Villager's Balloon Trip helmet: the up special's common end (lua2cpp_murabito fn_1e7c0, from SPECIAL_HI's end and the last frames of its end clips) sets the
// fighter's IW_INT_SPECIAL_HI_HIDE_HELMET_FRAME to 6 with the erase smoke; the count down and the removal are the main executable's (no lua reads it). Here the
// helmet counts it down once a record and goes when it reaches 0. Before it the helmet stayed on the stage after the move for good (the fuzzer's obj_stuck /
// obj_long_lived 263). Claim ult.murabito.helmet-hide
static bool mhelmet_act(World *w, Entity *e)
{
    if (e->art.kind != ULT_WK_MURABITO_HELMET) return false;
    UltArticle *a = ult_art(e);
    a->frame += a->rate;
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return true; }
    bool ok = false;
    u32 id = ult_lua_cval("FIGHTER_MURABITO_INSTANCE_WORK_ID_INT_SPECIAL_HI_HIDE_HELMET_FRAME", &ok);
    s32 n = 0;
    if (!ok || !ult_wk_get_int(ult_cext(own), id, &n) || n <= 0) return true;
    (void)ult_wk_set_int(ult_ext(own), id, n - 1);
    if (n - 1 <= 0) remove_weapon(w, e);
    return true;
}

// The helmet rides Villager's head: its place is the `head` joint's of his pose after this frame's move, every record from the one after it is made through the rise,
// the float and the landing (sp_murabito_balloon 329 .. 690: x equal to 0.01, y to the float step; taken before his move it ran a record behind, the gap his y speed).
// The game links the weapon to the joint (its own code: no lua reads it). Before, it stood where it was made (36, 0.01) for the whole move. Claim ult.murabito.helmet-head
static void mhelmet_place(World *w, Entity *e)
{
    const Entity *own = world_entity(w, e->art.spawner);
    Vec3 hp;
    if (!own || own->kind != SM_KIND_FIGHTER || !ult_joint_world(w, own, ult_h40("head"), &hp)) return;
    e->posture.pos = v3(hp.x, hp.y, 0.0F);
}

static void t1_act(World *w, Entity *e)
{
    if (mballoon_kind(e->art.kind)) { mb_act(w, e); return; }   // (wave 38h)
    if (mhelmet_act(w, e)) return;
    if (t2_kind(e->art.kind)) { t2_act(w, e); return; }
    if (wt_kind(e->art.kind)) { wt_act(w, e); return; }
    if (wr_kind(e->art.kind)) { wr_act(w, e); return; }
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    if (zpar_kind(e->art.kind)) { zpar_act(w, e); return; }
    if (kfcs_kind(e->art.kind)) { kfcs_act(w, e); return; }
    if (kryu_kind(e->art.kind)) {
        a->frame += a->rate;
        a->life--;
        e->art.life = (f32)a->life;
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (sgren_kind(e->art.kind)) {
        a->frame += a->rate;
        if (a->status == ULT_WS_SGREN_EXPLODE) {
            if (a->status_frame >= 2) { remove_weapon(w, e); return; }   // (two records, then gone)
            e->hit.hb[0].radius = a->status_frame >= 1 ? 20.0F : 12.0F;
            return;
        }
        if (a->status == ULT_WS_SGREN_THROWN) {
            f32 vx = a->speed[0];
            {
                static const f32 kZ[6] = { 0.0F, 0.3F, 0.4F, 0.3F, 0.2F, 0.1F };
                e->posture.pos.z = a->pkw[2] > 0 && a->pkw[2] < 6 ? kZ[a->pkw[2]] : 0.0F;
                if (a->pkw[2] > 0) a->pkw[2]++;
                if (a->pkw[2] >= 6) a->pkw[2] = 0;
            }
            if (a->pkw[1]) {
                // the floor was touched on the last record (which showed the fall speed): the bounce turns the fall round at 0.5747 of its speed less the tick's gravity and slows the sideways speed (466 .. 467:
                // -1.048 -> 0.631, 0.0111 -> 0.00527)
                a->pkw[1] = 0;
                vx = (vx > 0.0F ? vx - 0.0025F : vx < 0.0F ? vx + 0.0025F : 0.0F) * 0.6129F;
                a->speed[1] = -0.5747F * (a->speed[1] - 0.05F);
            } else {
                // gravity 0.05 a tick, the sideways speed wearing off by 0.0025 (sp_snake_art 369 .. 421)
                if (vx > 0.0F) vx = vx - 0.0025F < 0.0F ? 0.0F : vx - 0.0025F;
                else if (vx < 0.0F) vx = vx + 0.0025F > 0.0F ? 0.0F : vx + 0.0025F;
                a->speed[1] -= 0.05F;
                if (a->speed[1] < -2.0F) a->speed[1] = -2.0F;   // (the fall stops at 2.0, fitted: sp_snake_grenade_hit 424 .. 485; claim ult.snake.grenade-fall-cap)
            }
            a->speed[0] = vx;
            script_step(w, e, &e->scripts[0], a->rate, was);
        }
        return;
    }
    if (e->art.kind == ULT_WK_SNAKE_GRENADE_PIN) { a->frame += a->rate; e->situation = SM_AIR; return; }   // (the ground flag shows on the record of its making only)
    if (marrow_kind(e->art.kind)) {
        a->frame += a->rate;
        // the held arrow's charge motion (PT1221, claim ult.master.arrow-haved2): the game's arrow1 goes from "haved" to "haved_2", its frame kept, in the record
        // Byleth's neutral special reaches motion frame 44 (sp_master_ncharge 367, the trace's item motion 0x726dd60ba); its effect_haved2 is the charge's second
        // glow (MASTER_BOW_HOLD2 at 49) and the full charge's flash (MASTER_BOW_FLASH at 105). Which lua call makes the change is not read
        if (a->status == 0 && e->art.kind == ULT_WK_MASTER_ARROW1 && a->motion == 0x5eed375b6ULL) {
            const Entity *own = world_entity(w, e->art.spawner);
            if (own && own->kind == SM_KIND_FIGHTER && ult_cext(own)->status == UST_SPECIAL_N && ult_cext(own)->frame >= 44.0F) a->motion = 0x726dd60baULL;   // haved_2
        }
        if (a->status == 1) {
            if (a->life >= 0) a->life--;   // (exec: the life counts down to -1; the flight is over when it is out)
            e->art.life = (f32)a->life;
            script_step(w, e, &e->scripts[0], a->rate, was);
        }
        return;
    }
    if (mw_kind(e->art.kind)) { mw_act(w, e); return; }   // (Byleth's axe: ult_article_scripted.inc)
    if (mprop_kind(e->art.kind)) { a->frame += a->rate; return; }
    if (sspring_kind(e->art.kind)) {
        if (a->status == 5) { remove_weapon(w, e); return; }   // REMOVE
        if (a->status == 4 || a->status == 6) {   // FALL / BOUND: fall_accel_y a frame to fall_limit_speed_y, then the move (claim ult.sonic.spring-fall; the landing is the collide's)
            e->situation = SM_AIR;
            a->speed[1] += ult_vl(w, e, "param_gimmickjump", "fall_accel_y");
            f32 lim = ult_vl(w, e, "param_gimmickjump", "fall_limit_speed_y");
            if (a->speed[1] < -lim) a->speed[1] = -lim;
            e->posture.pos.y += a->speed[1];
            e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        }
        a->frame += a->rate;
        if (a->status == 2 && a->pkw[1]) {   // the air spring squats three records, then falls from rest (fall_speed_y): sp_sonic_w53d_spring_air 329 .. 332
            e->situation = SM_AIR;
            if (a->frame >= 3.0F) { set_status(w, e, 4); a->speed[1] = -ult_vl(w, e, "param_gimmickjump", "fall_speed_y"); }
        }
        else if (a->status == 2 && a->frame >= 2.0F) set_status(w, e, 3);          // the squat lasts two records
        else if (a->status == 3 && a->frame >= 48.0F) { set_status(w, e, 1); a->frame = 48.0F; }   // the spring's motion is 48 frames; WAIT holds the last
        else if (a->status == 1) a->frame = 48.0F;
        if (--a->pkw[0] <= 0) { remove_weapon(w, e); return; }   // (the exist counter; each status counts it down; at 0 it is gone from that record, no REMOVE record: sp_sonic_pt_spring2 717)
        return;
    }
    if (mrocket_kind(e->art.kind)) {
        if (a->status == ULT_WS_ROCKET_READY) {
            a->frame += a->rate;
            if (e->art.kind == ULT_WK_SHIZUE_CLAYROCKET && a->frame > 19.0F) a->frame = 19.0F;   // (her rocket's "ready" motion is 19 frames and holds its last: sp_shizue_down_hit 375 on)
            if (a->pkw[1] && a->frame >= 45.0F) { set_status(w, e, ULT_WS_ROCKET_FLY); a->fresh = 1; }   // (FLY's first record shows where it stood, frame 0)
            // Isabelle's Lloid Trap left in the floor: READY's loop sends it to DISAPPEAR at param_clayrocket erase_time status frames, hidden and out of the hit
            // from then, removed at DISAPPEAR's status frame 5 (lua2cpp_shizue shizue_clayrocket READY main.loop, DISAPPEAR main / loop). Before it the trap waited
            // for the match (the fuzzer's obj_long_lived 485). Claim ult.shizue.lloid-erase
            if (e->art.kind == ULT_WK_SHIZUE_CLAYROCKET) {   // (a shot taken (pkw[1]) does not stop it: her rocket's ready clip holds at 19, so READY ends only here, at the trap's touch or at its damage)
                s32 er = (s32)ult_vl(w, e, "param_clayrocket", "erase_time");
                if (er > 0 && (s32)a->status_frame >= er + 5) { remove_weapon(w, e); return; }
                if (er > 0 && (s32)a->status_frame >= er) { a->visible = 0; hitbox_clear_all(&e->hit); }
            }
            return;
        }
        if (e->art.kind == ULT_WK_SHIZUE_CLAYROCKET) {   // her trap's flight and burst (sp_shizue_moves_fx 1961 .. 2016)
            if (a->status == ULT_WS_LLOID_BURST) {   // (BURST's loop: gone at its status frame 5, 2011 -> 2016)
                if (a->status_frame >= 5) { remove_weapon(w, e); return; }
            } else {
                // FLY's loop: speed up by accel to limit_speed (0.6, 0.63 .. 1.6), burst at burst_time status frames (50: 1961 -> 2011). The first record off the floor stands 5.0 above
                // it (1962: 0.0103 -> 5.0103, the speed then 0.63): the floor lets it go at the top of its ground box, a fit
                f32 v = a->speed[1] + ult_vl(w, e, "param_clayrocket", "accel"), lim = ult_vl(w, e, "param_clayrocket", "limit_speed");
                a->speed[1] = v > lim ? lim : v;
                e->posture.pos.y += a->status_frame == 1 ? 5.0F : a->speed[1];
                e->situation = a->status_frame == 1 ? SM_GROUND : SM_AIR;   // (that record still reads the floor)
                if ((s32)a->status_frame >= (s32)ult_vl(w, e, "param_clayrocket", "burst_time")) { set_status(w, e, ULT_WS_LLOID_BURST); return; }
            }
            a->frame += a->rate;
            if (a->status == ULT_WS_LLOID_FLY && a->frame >= 48.0F) a->frame -= 48.0F;   // (the flight's motion loops: 47 then 0)
            script_step(w, e, &e->scripts[0], a->rate, was);
            return;
        }
        if (a->status == ULT_WS_ROCKET_BURST) e->situation = SM_AIR;   // (BURST's pre: init_settings AIR; the first record of the burst still shows the floor, the second the air)
        if (a->status == ULT_WS_ROCKET_BURST && a->status_frame >= 2) { remove_weapon(w, e); return; }   // (two records, then gone: sp_murabito_art 584, 585)
        a->frame += a->rate;
        if (a->status == ULT_WS_ROCKET_FLY && a->pkw[2]) {
            // ridden (claim ult.murabito.rocket-ride, sp_murabito_ride 344 .. 428): from ride_init_speed it gains ride_accel a tick to fly_limit_speed_air x ride_limit_speed_mul (x _positive with the
            // rider's stick ahead, x _negative with it back), and over that limit (the stick let go) loses ride_accel a tick down to it; it falls by fly_gravity a tick to fly_limit_gravity x
            // ride_limit_gravity_mul (the stick's effect two records late, as the rider's status reads it)
            Entity *rider = world_entity(w, e->art.spawner);
            f32 lr = (f32)e->posture.facing, acc = ult_vl(w, e, "param_clayrocket", "ride_accel"), st = rider && rider->kind == SM_KIND_FIGHTER ? ult_cext(rider)->pad.prev[0] * lr : 0.0F;
            const char *mul = st > 0.2F ? "ride_limit_speed_mul_positive" : st < -0.2F ? "ride_limit_speed_mul_negative" : "ride_limit_speed_mul";
            f32 lim = ult_vl(w, e, "param_clayrocket", "fly_limit_speed_air") * ult_vl(w, e, "param_clayrocket", mul), v = a->speed[0] * lr;
            if (a->status_frame > 0) v = v < lim ? (v + acc > lim ? lim : v + acc) : (v - acc < lim ? lim : v - acc);
            a->speed[0] = v * lr;
            if (a->status_frame > 0) a->speed[1] -= ult_vl(w, e, "param_clayrocket", "fly_gravity");
            f32 lg = ult_vl(w, e, "param_clayrocket", "fly_limit_gravity") * ult_vl(w, e, "param_clayrocket", "ride_limit_gravity_mul");
            if (a->speed[1] < -lg) a->speed[1] = -lg;
            if (a->frame >= 48.0F) a->frame -= 48.0F;
        } else if (a->status == ULT_WS_ROCKET_FLY) {
            // ref: param_clayrocket: the flight gains fly_accel a tick along the facing to fly_limit_speed_air (on the floor it slows by the same to fly_limit_speed_ground), and falls by fly_gravity
            // more every tick to fly_limit_gravity (sp_murabito_art 527 .. 574)
            f32 lr = (f32)e->posture.facing, acc = ult_vl(w, e, "param_clayrocket", "fly_accel");
            if (a->pkw[0]) {
                f32 lim = ult_vl(w, e, "param_clayrocket", "fly_limit_speed_ground"), v = a->speed[0] * lr;
                if (v > lim) v -= acc, v = v < lim ? lim : v;
                a->speed[0] = v * lr;
                a->speed[1] = 0.0F;
            } else {
                f32 lim = ult_vl(w, e, "param_clayrocket", "fly_limit_speed_air"), v = a->speed[0] * lr + acc;
                a->speed[0] = (v > lim ? lim : v) * lr;
                a->speed[1] -= ult_vl(w, e, "param_clayrocket", "fly_gravity");
                f32 lg = ult_vl(w, e, "param_clayrocket", "fly_limit_gravity");
                if (a->speed[1] < -lg) a->speed[1] = -lg;
            }
            if (a->frame >= 48.0F) a->frame -= 48.0F;   // (the flight's motion loops at 48: 47 then 0)
        }
        if (a->status == ULT_WS_ROCKET_FALL) {
            // ref: param_clayrocket fall_decel / fall_gravity / fall_limit_gravity: the speed along the facing falls to 0 by fall_decel a tick and the fall gains fall_gravity a tick to fall_limit_gravity
            // (sp_murabito_air 664 .. 722; claim ult.murabito.rocket-fall)
            f32 lr = (f32)e->posture.facing, v = a->speed[0] * lr - ult_vl(w, e, "param_clayrocket", "fall_decel");
            a->speed[0] = (v < 0.0F ? 0.0F : v) * lr;
            a->speed[1] -= ult_vl(w, e, "param_clayrocket", "fall_gravity");
            f32 lg = ult_vl(w, e, "param_clayrocket", "fall_limit_gravity");
            if (a->speed[1] < -lg) a->speed[1] = -lg;
            if (a->frame >= 48.0F) a->frame -= 48.0F;
        }
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (mhouse_kind(e->art.kind)) {   // the entrance's: gone when the entrance's motion ends
        Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status != UST_ENTRY || ult_cext(own)->motion_ended) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        return;
    }
    if (rbreath_kind(e->art.kind)) {
        if (a->status == ULT_WS_BREATH_END && a->status_frame >= 2) { remove_weapon(w, e); return; }   // (two records in the end state, then gone: sp_ridley_away 419, 420)
        a->frame += a->rate;
        if (a->status == ULT_WS_BREATH_FLY) {
            a->life--;
            e->art.life = (f32)a->life;
            a->speed[1] -= ult_vl(w, e, "param_breath", "accel_y");
            f32 mx = ult_vl(w, e, "param_breath", "max_speed_y");
            if (a->speed[1] < -mx) a->speed[1] = -mx;
            script_step(w, e, &e->scripts[0], a->rate, was);
        }
        return;
    }
    if (smorph_kind(e->art.kind)) {
        a->frame += a->rate;
        if (a->status == 0) {
            f32 g = ult_vl(w, e, "param_bomb", "accele_gravity");
            a->speed[1] -= g;   // (no cap at max_falling_speed: the bomb that falls 58 ticks reaches -1.27, sp_samusd_bomb 794 .. 796; claim ult.samusd.bomb-fall)
        } else if (!a->pkw[1]++) {   // (the first record after the burst began)
            smorph_bomb_jump(w, e);
        } else if (a->frame >= 18.0F) {   // (the burst's motion is 18 frames long: the last record of sp_samusd_art shows frame 17)
            remove_weapon(w, e);
            return;
        }
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    a->frame += a->rate;
    if (e->art.kind == ULT_WK_KAMUI_WATERDRAGON) {   // the strike's hitboxes (its script's 8 is replaced by the fighter's power: sp_kamui_counter 419 .. 436 show 10 on all four)
        script_step(w, e, &e->scripts[0], a->rate, was);
        wd_power(w, e);
    }
}

static void t1_move(World *w, Entity *e)
{
    if (mballoon_kind(e->art.kind)) { mb_move(w, e); return; }   // (wave 38h)
    if (t2_kind(e->art.kind)) { t2_move(w, e); return; }
    if (wt_kind(e->art.kind)) { wt_move(w, e); return; }
    if (wr_kind(e->art.kind)) { wr_move(w, e); return; }
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_KAMUI_SPEARHAND || e->art.kind == ULT_WK_KAMUI_DRAGONHAND) {
        // Corrin's lance and dragon head stand where her Trans joint does (the record's place follows her through the lunge's leap, sp_kamui_moves_fx
        // 641 .. 670, and the forward smash's root motion: 1.04 ahead at 354); they stood where they were made, and were drawn there. Claim ult.kamui.limb-follow
        const Entity *own = world_entity(w, e->art.spawner);
        Vec3 p;
        if (own && own->kind == SM_KIND_FIGHTER && ult_joint_world(w, own, H("trans"), &p)) e->posture.pos.x = p.x, e->posture.pos.y = p.y;
        return;
    }
    if (kryu_kind(e->art.kind)) {
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    } else if (sgren_kind(e->art.kind)) {
        if (a->status != ULT_WS_SGREN_THROWN) return;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        // the floor: its rhombus (half 1.6) sits 1.6 over the floor line (0.0103 over it: y 1.6103 at 422 and 466); the record of the touch keeps the fall speed and the bounce comes with the next tick
        f32 fd = 0.0F;
        e->situation = SM_AIR;
        if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
            f32 rest = e->posture.pos_prev.y + fd + 0.0102595F + 1.6F;
            if (e->posture.pos.y <= rest) {
                e->posture.pos.y = rest;
                a->pkw[1] = 1;
            }
        }
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    } else if (marrow_kind(e->art.kind)) {
        if (a->status != 1) return;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    } else if (mrocket_kind(e->art.kind)) {
        if (e->art.kind == ULT_WK_SHIZUE_CLAYROCKET) return;   // (her trap's flight moves in its act; its statuses' numbers are not Villager's)
        if (a->status != ULT_WS_ROCKET_FLY && a->status != ULT_WS_ROCKET_FALL) return;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        // map_collision_clayrocket: it flies a circle of radius 5 over the floor (0.0103 above it): the touch sets it on the floor (sp_murabito_art 562, y 5.01)
        f32 fd = 0.0F;
        if (!a->pkw[0] && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
            f32 rest = e->posture.pos_prev.y + fd + 0.0102595F + 5.0F;
            if (e->posture.pos.y <= rest) {
                e->posture.pos.y = rest;   // (the record of the touch keeps the fall speed: -0.108; the next one has none)
                a->pkw[0] = 1;
            }
        }
        e->situation = a->pkw[0] ? SM_GROUND : SM_AIR;
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        // the rider on it (SPECIAL_S_RIDE's end: LinkModule::set_model_constraint_pos_ort to the rocket's "top"): his place is the rocket's in every record of RIDE_LOOP (sp_murabito_ride 344 ..
        // 438), and the floor or the blast line takes him with it
        Entity *rider = world_entity(w, e->art.spawner);
        if (a->pkw[2] && rider && rider->kind == SM_KIND_FIGHTER && ult_cext(rider)->status == 486) rider->posture.pos = e->posture.pos;
    } else if (rbreath_kind(e->art.kind)) {
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        // the floor (param_breath bound_y_mul, max_bound_num; map_collision_breath is a circle of radius 1 that shrinks with the model from the script's CHANGE_SCALE (frame 31) to vanish_scale at
        // the end of the life): a fall that would take its bottom through the floor stands it on the floor (0.0103 over it, as the fighters) and turns the speed round; the ground flag shows on
        // that record (sp_ridley_away 386: y 1.0103 at radius 1; 409: 0.853 at radius 0.8425 = 1 - 0.35 x 9 / 20)
        e->situation = SM_AIR;
        if (a->status == ULT_WS_BREATH_FLY && a->speed[1] < 0.0F && a->pkw[0] < (s32)ult_vl(w, e, "param_breath", "max_bound_num")) {
            f32 fd = 0.0F, rad = rbreath_scale(w, e) * ult_vl(w, e, "map_collision_breath", "radius");
            if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
                f32 rest = e->posture.pos_prev.y + fd + 0.0102595F + rad;
                if (e->posture.pos.y <= rest) {
                    e->posture.pos.y = rest;
                    a->speed[1] = -a->speed[1] * ult_vl(w, e, "param_breath", "bound_y_mul");
                    a->pkw[0]++;
                    e->situation = SM_GROUND;
                }
            }
        }
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    } else if (smorph_kind(e->art.kind) && a->status == 0) {
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->situation = SM_AIR;   // (GROUND_CORRECT_KIND_AIR: the floor shows on the record of a touch only)
        smorph_floor(w, e);
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    }
}

static void t1_collide(World *w, Entity *e)
{
    if (t2_kind(e->art.kind)) { t2_collide(w, e); return; }
    if (wt_kind(e->art.kind)) { wt_collide(w, e); return; }
    if (e->art.kind == ULT_WK_SHIZUE_SWING) { wr_place(w, e); return; }   // (the swing hangs on the owner's place after the owner's own collide: the record of a landing shows the floor, sp_shizue_air 1087; wave 39m)
    if (wr_kind(e->art.kind)) { wh_move(w, e); return; }   // (the rod's first search: the fighters' status mains run in the collide phase, so the Shoot event has come by now; wave 37a)
    UltArticle *a = ult_art(e);
    if (mballoon_kind(e->art.kind)) { mb_collide(w, e); return; }   // (wave 38h)
    if (sspring_kind(e->art.kind)) {
        sspring_collide(w, e);
    } else if (kryu_kind(e->art.kind)) {
        if (a->life <= 0) a->ended = 1;
        if (kfcs_kind(e->art.kind)) kfcs_collide(w, e);
    } else if (sgren_kind(e->art.kind)) {
        if (a->status != ULT_WS_SGREN_EXPLODE && w->tick >= (u32)a->pkw[0]) set_status(w, e, ULT_WS_SGREN_EXPLODE);   // (the fuse is out: the explosion on this record)
    } else if (marrow_kind(e->art.kind)) {
        if (a->status == 3 && w->tick > a->born + 1) a->ended = 1;   // (the ray's weapon is gone the record after the one its boxes hit in)
        if (a->status == 1 && a->life < 0) a->ended = 1;   // (VANISH's slowing and hiding are not traced: gone with the life)
    } else if (mrocket_kind(e->art.kind)) {
        const Entity *own = world_entity(w, e->art.spawner);
        if (a->status == ULT_WS_ROCKET_READY && e->art.kind == ULT_WK_MURABITO_CLAYROCKET && own && own->kind == SM_KIND_FIGHTER)   // (it rides the fighter's hand: his dash's steps move it, after the move of that tick: sp_murabito_sidehit 327 .. 332; claim ult.murabito.rocket-follow)
            e->posture.pos.x = own->posture.pos.x + (f32)e->posture.facing * 11.419F;   // (x only: in the air it stays where it was made while he falls, sp_murabito_air 575 .. 640)
        // the ride (claim ult.murabito.rocket-ride): the special held, the rider's SPECIAL_S_RIDE (485) puts the rocket in RIDE in the same record, and his RIDE_LOOP (486; the main's
        // fn_23390(CLAYROCKET_SHOOT_FLY)) sends it off from where he stands, ridden (sp_murabito_ride 320, 344)
        if (e->art.kind == ULT_WK_MURABITO_CLAYROCKET && own && own->kind == SM_KIND_FIGHTER) {
            s32 os = ult_cext(own)->status;
            if (a->status == ULT_WS_ROCKET_READY && os == 485) { a->pkw[2] = 1; set_status(w, e, ULT_WS_ROCKET_RIDE); }
            // RIDE holds the rocket on the rider's "throw" joint: his special_s_ride motion draws it back under him (sp_murabito_ride 321 .. 343 equal to 0.003; the record of the change
            // keeps its place; claim ult.murabito.rocket-ride)
            else if (a->status == ULT_WS_ROCKET_RIDE && os == 485) {
                Vec3 jp;
                if (ult_joint_world(w, own, H("throw"), &jp)) e->posture.pos.x = jp.x, e->posture.pos.y = jp.y;
            }
            else if (a->status == ULT_WS_ROCKET_RIDE && os == 486) {
                e->posture.pos = e->posture.pos_prev = own->posture.pos;
                e->posture.facing = own->posture.facing;
                set_status(w, e, ULT_WS_ROCKET_FLY);
            } else if (a->status == ULT_WS_ROCKET_RIDE && os != 485) a->pkw[2] = 0, set_status(w, e, ULT_WS_ROCKET_FLY);   // (let go before the take-off: it flies off alone)
            if (a->pkw[2] && (os == UST_DEAD || os == UST_STANDBY)) { remove_weapon(w, e); return; }   // (the rider KO'd on it: the rocket is gone in the same record, sp_murabito_ride 439)
            if (a->pkw[2] && a->status == ULT_WS_ROCKET_BURST && os == 486) {
                // the ridden rocket bursts (a hit, a wall: fn_2edf0 / fn_312c0 send the rider the clayrocket end event): he leaves RIDE_LOOP for SPECIAL_S_FALL, whose end the RIDE_LOOP's end
                // expects besides the jump (no recording: Tier 4, claim ult.murabito.rocket-ride). Left in RIDE_LOOP he hung in the air for good (fuzz murabito seed 3)
                bool ok = false;
                u32 fall = ult_lua_cval("FIGHTER_MURABITO_STATUS_KIND_SPECIAL_S_FALL", &ok);
                a->pkw[2] = 0;
                if (ok) ult_change_status(w, own, (s32)fall);
            }
            if (a->pkw[2] && os != 485 && os != 486) a->pkw[2] = 0;   // (the rider got off: SPECIAL_S_JUMP / _FALL; the rocket flies on alone)
        }
        if (e->art.kind == ULT_WK_SHIZUE_CLAYROCKET) {}   // (her trap's statuses change in its act)
        else if ((a->status == ULT_WS_ROCKET_FLY || a->status == ULT_WS_ROCKET_FALL) && a->touched_hit && !a->frozen) set_status(w, e, ULT_WS_ROCKET_BURST);
        else if (a->status == ULT_WS_ROCKET_FLY && a->status_frame >= (s32)(ult_vl(w, e, "param_clayrocket", "fall_start_frame") * (a->pkw[2] ? ult_vl(w, e, "param_clayrocket", "ride_frame_mul") : 1.0F)) + 1) set_status(w, e, ULT_WS_ROCKET_FALL);   // (ridden: x ride_frame_mul, fn_2deb0: 85 records, sp_murabito_ride 344 .. 429)   // (592 .. 663 of sp_murabito_air)
        else if (a->status == ULT_WS_ROCKET_FALL && a->status_frame >= (s32)ult_vl(w, e, "param_clayrocket", "fall_frame")) set_status(w, e, ULT_WS_ROCKET_BURST);   // (663 .. 723)   // (its hit's stop is over: it bursts, having moved once more)
    } else if (rbreath_kind(e->art.kind)) {
        if (a->status == ULT_WS_BREATH_FLY && a->life <= 0) set_status(w, e, ULT_WS_BREATH_END);
    } else if (smorph_kind(e->art.kind) && a->status == 0) {
        if (--SMB_FUSE(a) <= 0) set_status(w, e, 1);   // (the fuse is out: the burst starts on this record, the ball having moved)
    }
}

// ArticleModule::change_motion / set_frame on the owner's wave 4 articles of that id (the fighter's game scripts call them; the lua statuses through ult_lua_nat)
static bool t1_change_motion(World *w, Entity *owner, s32 article_id, u64 motion)
{
    bool any = t2_change_motion(w, owner, article_id, motion);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (article_is(w, owner, x, article_id) && wr_kind(x->art.kind)) {   // (Isabelle's swing: the up special's script names its motion, ult_ft_shizue_art_rod.inc)
            ult_art(x)->motion = motion;
            ult_art(x)->frame = 0.0F;
            any = true;
            continue;
        }
        if (!article_is(w, owner, x, article_id) || !wmodel_kind(x->art.kind)) continue;
        UltArticle *a = ult_art(x);
        a->motion = motion;
        a->frame = 0.0F;
        any = true;
        if (mw_kind(x->art.kind)) mw_start(w, x);   // (the axe's weapon script and its boxes: ult_article_scripted.inc)
        if (x->art.kind == ULT_WK_KAMUI_WATERDRAGON) {   // the water dragon's strike is its own game script (game_special_lw_hit; claim ult.kamui.counter): started with the motion, stepped by the article's clock
            const UltChar *c = ult_char(w, x);
            ScriptId sid = motion == H("special_lw_hit") ? ult_article_script(c, "kamui_waterdragon", "game_speciallwhit") :
                           motion == H("special_air_lw_hit") ? ult_article_script(c, "kamui_waterdragon", "game_specialairlwhit") : 0;
            hitbox_clear_all(&x->hit);
            memset(&x->scripts[0], 0, sizeof x->scripts[0]);
            if (sid) {
                script_start(&x->scripts[0], sid, a->rate, 0.0F, false);
                script_step(w, x, &x->scripts[0], a->rate, -a->rate);
            }
            // (the game runs the status' first main in the tick of the hit, the sim a tick later: the motion shows its frame 1 on the next record, sp_kamui_counter 394)
            a->frame = 1.0F;
            if (sid) script_step(w, x, &x->scripts[0], a->rate, 0.0F);
        }
    }
    return any;
}

void ult_article_set_frame(World *w, Entity *owner, s32 article_id, f32 frame)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (article_is(w, owner, x, article_id) && (wmodel_kind(x->art.kind) || prp_kind(x->art.kind) || (squid_kind(x->art.kind) && !ult_art(x)->pkw[0]))) ult_art(x)->frame = frame;   // (the props too: PB-ACC-U-VIS; Inkling's squid takes her frame, claim ult.r7.inkling-squid)
    }
}

// ref: ArticleModule::set_rate(boma, article, rate) / the game scripts' SET_RATE_ARTICLE: the motion rate of the owner's model article or prop (Peach's and Daisy's Parasol
// in the float landing, Bowser Jr.'s magic hand, Meta Knight's wings; claim ult.article.set-rate). A tether rope's frame is its length (prp_tether_frame) and keeps rate 0.
void ult_article_set_rate(World *w, Entity *owner, s32 article_id, f32 rate)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (!article_is(w, owner, x, article_id) || !(wmodel_kind(x->art.kind) || prp_kind(x->art.kind) || (squid_kind(x->art.kind) && !ult_art(x)->pkw[0]))) continue;
        const PrpRow *r = prp_kind(x->art.kind) ? prp_row(x->art.kind) : NULL;
        if (r && r->mode == PRP_TETHER) continue;
        ult_art(x)->rate = rate;
    }
}

// the radius the hitboxes reach with in the contact test
bool ult_article_tier1_reach(World *w, const Entity *e, f32 radius, f32 *out)
{
    if (t2_kind(e->art.kind)) return t2_reach(w, e, radius, out);
    if (zpar_kind(e->art.kind) || kfcs_kind(e->art.kind)) return false;
    if (kryu_kind(e->art.kind)) {   // (the model's scale: param_ryusensya scale_min .. scale_max by the charge; sp_kamui_art: the tap hits at 400 with a size of 5 x 0.45)
        f32 lo = ult_vl(w, e, "param_ryusensya", "scale_min"), hi = ult_vl(w, e, "param_ryusensya", "scale_max");
        *out = radius * (lo + (hi - lo) * ult_cart(e)->lerp) - 0.22F;   // (and the 0.22 of the ink: sp_kamui_chargehit 397 overlaps by 0.002 at scale 0.5 and the game's hit is the record after; claim ult.kamui.shot-reach)
        return true;
    }
    if (marrow_kind(e->art.kind)) {   // (the arrow overlaps the dummy by 0.188 at 391 of sp_master_art and the game's hit is the record after: the 0.22 of the ink, Robin's thunder and Greninja's shuriken; claim ult.master.arrow-reach)
        *out = radius - 0.22F;
        return true;
    }
    if (mrocket_kind(e->art.kind)) {   // (the rocket hits at 576 of sp_murabito_art, not at 575: the sphere of 3.3 overlaps by 0.781 at 575 and 1.964 at 576, so it reaches with 1.34 .. 2.52; 0.6 of it, the middle; claim ult.murabito.rocket-reach)
        *out = ult_cart(e)->pkw[0] ? radius - 0.8F : radius;   // (in the air it reaches with the whole sphere: sp_murabito_sidehit 389, overlap 0.258 hits and the 0.479 gap before does not, so 3.04 .. 3.78; claim ult.murabito.rocket-reach-air)
        return true;
    }
    if (rbreath_kind(e->art.kind)) {   // (the fireball's shape shrinks with its model after the script's CHANGE_SCALE; untraced for the hitboxes)
        *out = radius * rbreath_scale(w, e);
        return true;
    }
    return false;
}

// ArticleModule::shoot on a wave 4 article: the Lloid Rocket leaves READY for FLY (its own update of that tick is over: it shows FLY's frame 0 where it stood)
static bool t1_shoot(World *w, Entity *owner, Entity *e)
{
    if (t2_kind(e->art.kind)) return t2_shoot(w, owner, e);
    (void)owner;
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_MURABITO_FIREWORK || e->art.kind == ULT_WK_MURABITO_FLOWERPOT || e->art.kind == ULT_WK_SHIZUE_POT || e->art.kind == ULT_WK_MURABITO_BOWLINGBALL) {   // (the up smash lights it: the "shoot" motion, wave 53b; the pot and the ball are let go, PB-W-U-DESYNC4)
        vfw_shoot(w, e);
        return true;
    }
    if (sgren_kind(e->art.kind) && a->status == ULT_WS_SGREN_HAVED) {   // the throw: from his hand, by the throw's variant (param_special_n throw_hi / _m / _lw)
        f32 lr = (f32)owner->posture.facing;
        const UltExt *ox = ult_cext(owner);
        u64 mk = ox->motion >= 0 ? ult_motion_def(w, owner, ox->motion)->kind : 0;
        const char *sx = "throw_m_speed_x", *sy = "throw_m_speed_y";
        if (mk == H("special_n_throw_hi")) sx = "throw_hi_speed_x", sy = "throw_hi_speed_y";
        else if (mk == H("special_n_throw_lw")) sx = "throw_lw_speed_x", sy = "throw_lw_speed_y";
        e->posture.facing = owner->posture.facing;
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 11.435F, owner->posture.pos.y + 18.7817F, -lr * 0.191F);   // (the hand at the release of throw_m: sp_snake_art 369; its z fades on the next record)
        set_status(w, e, ULT_WS_SGREN_THROWN);
        a->speed[0] = lr * ult_vl(w, owner, "param_special_n", sx);
        a->speed[1] = ult_vl(w, owner, "param_special_n", sy);
        a->fresh = 1;
    }
    if (marrow_kind(e->art.kind) && a->status == 0) {   // let go from the bow
        f32 lr = (f32)owner->posture.facing;
        bool mx = e->art.kind == ULT_WK_MASTER_ARROW2;
        e->posture.facing = owner->posture.facing;
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_n", mx ? "arrow_offset_x_max" : "arrow_offset_x"), owner->posture.pos.y + ult_vl(w, owner, "param_special_n", mx ? "arrow_offset_y_max" : "arrow_offset_y"), 0.0F);
        set_status(w, e, mx ? 3 : 1);
        a->fresh = 1;
        if (mx) {
            // ref: lua2cpp_master 0xd2a8c3366 SEARCH (MasterArrow1::set_search): the full charge is a ray of param_arrow2 distance; its capsules reach the first fighter ahead (length 65.638 for Fox 62.0 ahead,
            // sp_master_ncharge 435: the 3.638 is his hurtbox, fitted); claim ult.master.arrow2-search
            f32 reach = ult_vl(w, owner, "param_arrow2", "distance");
            for (s32 i = 0; i < w->nentities; i++) {
                const Entity *t = &w->entities[i];
                if (t == owner || t->kind != SM_KIND_FIGHTER) continue;
                f32 dx = (t->posture.pos.x - e->posture.pos.x) * lr, dy = t->posture.pos.y + 8.0F - e->posture.pos.y;
                if (dx > 0.0F && dx + 3.638F < reach && dy > -12.0F && dy < 12.0F) reach = dx + 3.638F;
            }
            a->lerp = reach;
        }
    }
    if (e->art.kind == ULT_WK_SHIZUE_CLAYROCKET && a->status == ULT_WS_ROCKET_READY) {   // her trap goes at once (FLY's frame 0 where it lay, the record of the shoot: sp_shizue_moves_fx 1961)
        set_status(w, e, ULT_WS_LLOID_FLY);
        a->fresh = 1;
        return true;
    }
    if (mrocket_kind(e->art.kind) && a->status == ULT_WS_ROCKET_READY) a->pkw[1] = 1;   // (the rocket leaves READY when its motion ends: 45 frames, whenever the fighter shot; sp_murabito_art 481 .. 526)
    return true;
}

// ArticleModule::change_status_exist / change_status on a wave 4 article
static bool t1_change_status(World *w, Entity *owner, s32 article_id, s32 status)
{
    bool any = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (!article_is(w, owner, x, article_id) || !t1_kind(x->art.kind)) continue;
        any = true;
        if (ult_art(x)->status != status) set_status(w, x, status);
    }
    return any;
}

// A hit (or shield contact) of a wave 4 weapon's hitbox: what it does to the weapon
static void t1_hit(World *w, Entity *e)
{
    if (wt_kind(e->art.kind)) { wt_hit(w, e); return; }
    if (t2_kind(e->art.kind)) { t2_hit(w, e); return; }
    UltArticle *a = ult_art(e);
    u32 out = e->art.outcome;
    if (mrocket_kind(e->art.kind)) {   // it stops for the hit's frames like a boomerang (the victim's stop less one) and bursts when they are over
        s32 lag = 0;
        if ((out & SM_AOUT_SHIELD) && !(out & SM_AOUT_HIT)) {   // a shield stops it like a body (claim ult.murabito.rocket-shield): it stands for the shield's stop (Fox's 6 -> 7 records), then bursts
            if (a->shield_victim >= 0 && a->shield_victim < w->nentities && w->entities[a->shield_victim].kind == SM_KIND_FIGHTER && w->entities[a->shield_victim].game == SM_GAME_ULTIMATE) lag = ult_cext(&w->entities[a->shield_victim])->stop_damage + 1;
            a->hitlag = lag;
            if (a->status == ULT_WS_ROCKET_FLY || a->status == ULT_WS_ROCKET_FALL) a->touched_hit = 1;
            return;
        }
        if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
            const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
            if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
        }
        a->hitlag = lag;
        if (a->status == ULT_WS_ROCKET_FLY || a->status == ULT_WS_ROCKET_FALL) a->touched_hit = 1;
        return;
    }
    if (e->art.kind == ULT_WK_KAMUI_WATERDRAGON) {   // the counter's strike stays through its hit and stands still for the stop (sp_kamui_counter 419: hitlag 14 on it, the owner and the victim; claim ult.kamui.counter)
        s32 lag = 0;
        if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
            const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
            if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
        }
        a->hitlag = lag;
        Entity *own = world_entity(w, e->art.spawner);   // (the owner stands still with it: sp_kamui_counter 419, hitlag 14 on Corrin too)
        if (own && own->kind == SM_KIND_FIGHTER && lag > ult_cext(own)->stop_hit) {
            UltExt *ox = ult_ext(own);
            ox->stop_hit = lag;
            ox->stop_hit_total = 0;
            ox->stop_frame0 = ox->frame;
            ox->stop_age = 0;
        }
        return;
    }
    if (kfcs_kind(e->art.kind)) {   // Kirby's Final Cutter shot runs on through a hit (is_penetration 0 is a bullet's flag, the script's boxes have none) and stands still for the hit's stop (sp_kirby_cutter_hit 445 .. 450)
        if (out & SM_AOUT_SHIELD) { a->ended = 1; return; }
        s32 lag = 0;
        if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
            const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
            if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
        }
        a->hitlag = lag;
        return;
    }
    if (sgren_kind(e->art.kind)) {   // a thrown grenade's hit on a fighter: it stops for the hit's frames and bounces off (sp_snake_art 422: (-0.97, -1.6) -> (0.116, 1.052), hitlag 2; the factors are one sample's)
        if (a->status != ULT_WS_SGREN_THROWN || (out & SM_AOUT_SHIELD)) return;
        s32 lag = 0;   // (a hit without a reaction leaves no damage log: its stop is the formula's, at the hitbox's hitlag multiplier 0.5)
        if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
            lag = ult_hitstop_frames(w, &w->entities[a->hit_victim], e->hit.hb[0].damage * a->power_mul, e->hit.hb[0].hitlag_mul) - 1;
            if (lag < 0) lag = 0;
        }
        a->hitlag = lag;
        a->speed[0] = -0.11938F * a->speed[0];
        a->speed[1] = 1.052F;
        a->pkw[1] = 0;
        a->pkw[2] = 1;   // the z wobble that follows the hit (sp_snake_art 425 .. 429: 0.3, 0.4, 0.3, 0.2, 0.1)
        return;
    }
    if (mw_kind(e->art.kind)) return;       // (Byleth's axe stays through its hit: it is his fighter's weapon, ult_article_scripted.inc)
    if (smorph_kind(e->art.kind)) return;   // (the bomb's hits do not end it)
    a->ended = 1;                           // (the others end on a hit or a shield: Kamui's shot, Ridley's fireball)
}

bool ult_article_constrained(const World *w, const Entity *owner, s32 article_id)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *x = &w->entities[i];
        if (!article_is(w, owner, x, article_id)) continue;
        if (sgren_kind(x->art.kind) && ult_cart(x)->status == ULT_WS_SGREN_HAVED) return true;
    }
    return false;
}

#include "ult_ft_shizue_art_rod.inc"   // (wave 36a: Isabelle's Fishing Rod, wr_*)
#include "ult_ft_shizue_art_rod_hook.inc"   // (wave 37a: the rod's hook, pull and throw, wh_*)
#include "ult_ft_murabito_art_tree.inc"   // (wave 35e: Villager's sprout, tree and water, wt_*)
#include "ult_ft_murabito_art_weeds.inc"   // (wave 53b: Villager's weeds and firework, vfw_*)
