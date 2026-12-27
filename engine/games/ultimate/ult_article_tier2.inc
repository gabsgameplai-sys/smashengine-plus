// ult_article_tier2.inc — research/ultimate/status_interpreter.md section 21a: the weapons tier 1 left open (Sora's spells, Lucas's PK moves, ...). Included at the
// end of ult_article.c after ult_article_tier1.inc; the w4_* dispatch points call the w5_* functions below for the kinds t2_kind() names, so this file holds each kind's whole model.
// The kinds' UltWeaponDef rows are in ult_article_tier2_defs.inc, their enums in ult_article_tier2.h.

static bool jfire_kind(s32 kind) { return kind == ULT_WK_JACK_FIRE; }   // (wave 20d: Joker's fire rides Sora's: the same fly / burst, other numbers)
static bool tfire_kind(s32 kind) { return kind == ULT_WK_TRAIL_FIRE || jfire_kind(kind); }
static bool lfire_kind(s32 kind) { return kind == ULT_WK_LUCAS_PK_FIRE || kind == ULT_WK_NESS_PK_FIRE; }   // (Ness's PK Fire: wave 27b)
static bool lthun_kind(s32 kind) { return kind == ULT_WK_LUCAS_PK_THUNDER || kind == ULT_WK_NESS_PK_THUNDER; }
static bool mpump_kind(s32 kind) { return kind == ULT_WK_MARIO_PUMP; }   // (wave 27b, ult_ft_ness_art_pkfire.inc)
static bool mwat_kind(s32 kind) { return kind == ULT_WK_MARIO_PUMP_WATER; }
static bool mpw_kind(s32 kind) { return mpump_kind(kind) || mwat_kind(kind); }
static bool yeg_kind(s32 kind);   // (wave 28a: Yoshi's egg, ult_ft_yoshi_art.inc)
static void yeg_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void yeg_status(World *w, Entity *e, s32 status);
static void yeg_act(World *w, Entity *e);
static void yeg_move(World *w, Entity *e);
static void yeg_collide(World *w, Entity *e);
static void yeg_hit(World *w, Entity *e);
static void yeg_place_hb(World *w, Entity *e, u32 slot, Vec3 *p);
static void mpw_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void mpw_status(World *w, Entity *e, s32 status);
static void mpw_act(World *w, Entity *e);
static void mpw_move(World *w, Entity *e);
static void mpw_collide(World *w, Entity *e);
static void mpw_hit(World *w, Entity *e);
static bool nmis_kind(s32 kind) { return kind == ULT_WK_SNAKE_NIKITA_MISSILE; }
static bool tramp_kind(s32 kind) { return kind == ULT_WK_PACMAN_TRAMPOLINE; }
static bool pspike_kind(s32 kind);   // (wave 7: ult_ft_packun_art.inc)
static bool t2_kind(s32 kind) { return mpw_kind(kind) || yeg_kind(kind) || bike_kind(kind) || t3_kind(kind) || t4_kind(kind) || tfire_kind(kind) || lfire_kind(kind) || lthun_kind(kind) || nmis_kind(kind) || tramp_kind(kind) || pspike_kind(kind) || wb_kind(kind) || ew_kind(kind) || ic_kind(kind); }
// the kinds the ArticleModule holds one of (a second generate_article while one is out makes nothing)
static bool t2_single(s32 kind) { return tramp_kind(kind) || pspike_kind(kind); }

// --- Pac-Man's trampoline ------------------------------------------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_pacman pacman_trampoline START (main +0x46ba0: INT_LIFE = param_trampoline life, the body area off), SHAKE (+0x471b0), WAIT (+0x479a0: the owner's and the body's areas on) and the fighter's
// SPECIAL_HI (generate_article at its first update): made 3.369 above the fighter (sp_pacman_art 761: (36, 48.595) from (36, 45.226)), its life counting down from 300; its 47-frame animation (state 1) ends
// in the wait (state 2, frame held at 47). A fighter falling helpless (FALL_SPECIAL) that reaches it (after its fall, at the trampoline's y + 0.75 .. 0.96) is put 3.369 under it and enters SPECIAL_HI again,
// the animation starting over (841, 919). Claims ult.pacman.trampoline-*.
#define TR_DY 3.3695F
// (the engine's fighter is 0.1555 above the game's at the start of the hop, sp_pacman_art 761: the water's lift is 1.962 a tick against the game's 1.9683 and the hop's first update adds more; the
// trampoline is put at the game's place, 48.595, by this fit, which keeps its height for the bounce test; divergence ult.pacman.trampoline-fit)
#define TR_FIT 0.1555F
// the kinds whose hits the probe logs as a hit event plus a damage event naming the item (not the Nikita missile's: its burst shows the damage event alone, sp_snake_art 558)
static bool t2_new_events(s32 kind) { return !nmis_kind(kind) && kind != ULT_WK_NESS_PK_THUNDER; }   // (Ness's PK Thunder head: the damage event alone, without an attacker, sp_ness_pkthunder_hit 362; ult.ness.thunder-event)

// --- Snake's Nikita missile ----------------------------------------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_snake snake_nikitamissile FLY (pre +0x2ff70; main +0x301b0: motion "fly", the normal energy on, the stick turns it in exec +0x32260; the speed gains param_nikitamissile accel from init_speed to
// stable_speed) and EXPLOSION (main +0x31b10: motion hi_explosion past hi_explosion_frame of flight, else explosion; life 5); the fighter's game_specialsstart sets the launcher's SHOOT flag at frame 41 and the
// launcher makes the missile 11.018 forward and 8.429 up of Snake (sp_snake_art 521: (24.982, 8.439) from (36, 0.01)). The flight's ATTACK (damage 0, size 3.5) makes it burst on a fighter; the burst's
// ATTACK (game_hiexplosion: 14, angle 50, bkb 75, size 13) is the hit. The stick's turn is not modelled (every recording flies it straight). Claims ult.snake.nikita-*.
#define NM_FRAMES(a) ((a)->pkw[0])   // updates of flight so far

// --- Lucas's PK Thunder --------------------------------------------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_lucas lucas_pkthunder MOVE (pre +0x2c2f0 init_settings NONE; main +0x2b720: INT_LIFE = param_pkthunder life, the motion "move"; exec +0x2a1d0: the stick (past stick_min) turns the flight by
// add_angle degrees toward it, FLOAT_ANGLE, and the speed is param speed along the angle), VANISH (+0x2bab0: every speed and hitbox cleared). Made at (0.059 forward, 9.803 up, 1.378 deep) of Lucas
// (sp_lucas_art 780: (38.991, 9.813, -1.378) from (39.05, 0.01)), up (param angle 90) at 1.5 for 120 ticks; its head hitbox (script game_move) and six trailing hitboxes (C++: size 2.5, damage 0.75,
// angle 80, kbg 40, bkb 4, group 1) ride the path 6 units apart, held at the place it was made. Claims ult.lucas.thunder-*.
#define LT_ANGLE(a) ((a)->pkf[0])   // the flight's angle in degrees (WEAPON_LUCAS_PK_THUNDER_STATUS_WORK_ID_FLOAT_ANGLE)
#define LT_TRAIL 6

static void lt_push(UltArticle *a, f32 x, f32 y)
{
    for (int i = 39; i > 0; i--) { a->path_hist[i][0] = a->path_hist[i - 1][0]; a->path_hist[i][1] = a->path_hist[i - 1][1]; }
    a->path_hist[0][0] = x;
    a->path_hist[0][1] = y;
}

// the point `dist` back along the head's path (the oldest place when the path is shorter)
static void lt_back(const UltArticle *a, f32 dist, f32 *ox, f32 *oy)
{
    f32 left = dist;
    for (int i = 0; i < 39; i++) {
        f32 dx = a->path_hist[i + 1][0] - a->path_hist[i][0], dy = a->path_hist[i + 1][1] - a->path_hist[i][1], len = sm_sqrtf(dx * dx + dy * dy);
        if (len >= left && len > 0.0F) {
            *ox = a->path_hist[i][0] + dx * (left / len);
            *oy = a->path_hist[i][1] + dy * (left / len);
            return;
        }
        left -= len;
    }
    *ox = a->path_hist[39][0];
    *oy = a->path_hist[39][1];
}

static void t3_place_hb(World *w, Entity *e, u32 slot, Vec3 *p);
static bool t3_shoot(World *w, Entity *owner, Entity *e);
static void ps_place_hb(World *w, Entity *e, u32 slot, Vec3 *p);
static void t2_place_hb(World *w, Entity *e, u32 slot, Vec3 *p)
{
    if (yeg_kind(e->art.kind)) { yeg_place_hb(w, e, slot, p); return; }
    if (t4_kind(e->art.kind)) { t4_place_hb(w, e, slot, p); return; }
    if (t3_kind(e->art.kind)) { t3_place_hb(w, e, slot, p); return; }
    if (pspike_kind(e->art.kind)) { ps_place_hb(w, e, slot, p); return; }
    if (tramp_kind(e->art.kind)) {   // the break's box rides the board's node: its z runs along the facing, the model is 1.1 times the script's units (sp_pacman_uphit_r 584: (0, 0.3, 0.5) -> +0.55 forward, 0.33 up)
        const Hitbox *hb = &e->hit.hb[slot];
        f32 lr = (f32)e->posture.facing;
        *p = v3(e->posture.pos.x + lr * 1.1F * hb->offset.z, e->posture.pos.y + 1.1F * hb->offset.y, e->posture.pos.z + lr * 1.1F * hb->offset.x);
        return;
    }
    if (jfire_kind(e->art.kind)) {
        // Joker's fire: the node turns with the flight (the script's z runs along it, y across it, up), upright from the burst's second record; claim ult.jack.fire-node; sp_jack_hook_hit 342 .. 346
        const UltArticle *ja = ult_cart(e);
        const Hitbox *hb = &e->hit.hb[slot];
        f32 lr = (f32)e->posture.facing, ux = lr, uy = 0.0F, vl = sm_sqrtf(ja->speed[0] * ja->speed[0] + ja->speed[1] * ja->speed[1]);
        if (ja->status == 0 && vl > 0.0F) ux = ja->speed[0] / vl, uy = ja->speed[1] / vl;
        else if (ja->status == 1 && ja->frame < 0.5F && ja->path_hist[0][0] != 0.0F) ux = ja->path_hist[0][0], uy = ja->path_hist[0][1];   // (the burst's first record keeps the flight's direction)
        *p = v3(e->posture.pos.x + ux * hb->offset.z - lr * uy * hb->offset.y, e->posture.pos.y + uy * hb->offset.z + lr * ux * hb->offset.y, e->posture.pos.z - lr * hb->offset.x);
        return;
    }
    (void)w;
    if (!lthun_kind(e->art.kind) || slot == 0 || slot > LT_TRAIL) return;
    const UltArticle *a = ult_cart(e);
    f32 x, y;
    lt_back(a, (e->art.kind == ULT_WK_NESS_PK_THUNDER ? 8.0F : 6.0F) * (f32)slot, &x, &y);   // (Ness's trail boxes ride 8 apart: sp_ness_thunder 344, claim ult.ness.thunder-trail)
    *p = v3(x, y, e->posture.pos.z);
}

// --- Lucas's PK Fire -----------------------------------------------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_lucas lucas_pkfire SHOOT (pre +0x24220 init_settings NONE / KINETIC NONE; main +0x233d0: INT_LIFE = param_pkfire life, the motion "shoot", the normal energy on, gravity off) and PILLAR (+0x237d0,
// the flame column a touch of the stage makes: not modelled); made 9.695 forward and 6.684 up of Lucas (sp_lucas_art 501: (26.305, 6.694) from (36, 0.01)) flying at param_pkfire speed_ground (speed_air in
// the air) up angle_ground (angle_air) degrees from the facing for its life's 18 ticks. Claims ult.lucas.fire-*.

// --- Sora's Fire -------------------------------------------------------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_trail trail_fire FLY (pre +0x31ab0 init_settings AIR / KINETIC NORMAL; main +0x31cf0: INT_LIFE = param_fire life, the motion by the weapon's MOTION_KIND, the energy at param_fire
// speed x lr; exec +0x31a30: the life counts down every update) and BURST (pre +0x321a0 AIR / RESET; main +0x323e0: collidable off, the motion 0x057d3ea0b0 "burst"); made at (13.6 forward, 7.41 up)
// of Sora (sp_trail_art 356: (22.4, 7.41) from (36, 0.01)); the flight is a straight line to the hit, which bursts it on the update after (388, having moved once more).
// Claims ult.trail.fire-*.
static void ps_generate(World *w, Entity *owner, Entity *e);
static void ps_status(World *w, Entity *e, s32 status);
static void ps_act(World *w, Entity *e);
static void ps_move(World *w, Entity *e);
static void t2_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (mpw_kind(d->kind)) { mpw_generate(w, owner, e, d); return; }
    if (yeg_kind(d->kind)) { yeg_generate(w, owner, e, d); return; }
    if (bike_kind(d->kind)) { bike_generate(w, owner, e, d); return; }
    if (ew_kind(d->kind)) { ew_generate(w, owner, e, d); return; }
    if (wb_kind(d->kind)) { wb_generate(w, owner, e, d); return; }
    if (ic_kind(d->kind)) { ic_generate(w, owner, e, d); return; }
    if (t4_kind(d->kind)) { t4_generate(w, owner, e, d); return; }
    if (t3_kind(d->kind)) { t3_generate(w, owner, e, d); return; }
    if (pspike_kind(d->kind)) { ps_generate(w, owner, e); return; }
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    if (tramp_kind(d->kind)) {
        // (made exactly 3.0 over the fighter's place before the start's dip, in the air too (sp_pacman_uphit 337: 0.0103 -> 3.0103; sp_pacman_uphit_r in the air, sp_pacman_art 761); the dip then is 3.0 - 3.3695, -3.48, -3.5065 under it; claim ult.pacman.trampoline-origin)
        const f32 tdy = 3.0F;
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y + tdy, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        e->situation = SM_AIR;
        set_status(w, e, ULT_WS_TRAMP_START);
    } else if (nmis_kind(d->kind)) {
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 11.018F, owner->posture.pos.y + 8.429F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        a->speed[0] = lr * ult_vl(w, owner, d->params, "init_speed");
        a->speed[1] = 0.0F;
        NM_FRAMES(a) = 0;
        e->situation = SM_AIR;
        set_status(w, e, ULT_WS_NMIS_FLY);
    } else if (lthun_kind(d->kind)) {
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 0.059F, owner->posture.pos.y + 9.803F + (a->air ? 1.0F : 0.0F), lr * 1.378F);   // (in the air 1.0 higher: sp_lucas_air 1006, fitted from the one air shot, claim ult.lucas.thunder-air-offset)
        if (d->kind == ULT_WK_NESS_PK_THUNDER)   // (Ness's: sp_ness_thunder 340 (36, 0.0103) -> (35.5493, 6.5061, -0.0378); sp_ness_air 1006 (37.4925, 16.265) -> (37.0423, 21.4141, -0.0259); claim ult.ness.thunder-place)
            e->posture.pos = e->posture.pos_prev = a->air ? v3(owner->posture.pos.x + lr * 0.4502F, owner->posture.pos.y + 5.1491F, -0.0259F) : v3(owner->posture.pos.x + lr * 0.4507F, owner->posture.pos.y + 6.4958F, -0.0378F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        LT_ANGLE(a) = ult_vl(w, owner, d->params, "angle");
        f32 sn, cs, sp = ult_vl(w, owner, d->params, "speed");
        ult_sincos(LT_ANGLE(a) * (ULT_PI / 180.0F), &sn, &cs);
        a->speed[0] = sp * cs;
        a->speed[1] = sp * sn;
        for (int i = 0; i < 40; i++) { a->path_hist[i][0] = e->posture.pos.x; a->path_hist[i][1] = e->posture.pos.y; }
        e->situation = owner->situation == SM_GROUND ? SM_GROUND : SM_AIR;   // (the first record shows the floor under the made place)
        set_status(w, e, 0);
    } else if (lfire_kind(d->kind)) {
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 9.695F, owner->posture.pos.y + 6.684F, 0.0F);
        f32 pf[2] = { 0.0F, 0.0F };
        if (d->kind == ULT_WK_NESS_PK_FIRE && a->air) ult_sum_speed(owner, pf);   // (the script runs after his move: the place is the one he moves to, sp_ness_air 564 falls 1.31 in the record)
        if (d->kind == ULT_WK_NESS_PK_FIRE)   // (Ness's: sp_ness_pkfire_hit 344 (-9.1259, 0.0103) -> (-22.0133, 4.6616); sp_ness_air 564 (35.45, 1.3349) -> (27.9043, 1.3442), in the air; claim ult.ness.fire-place)
            e->posture.pos = e->posture.pos_prev = a->air ? v3(owner->posture.pos.x + lr * 7.5457F + pf[0], owner->posture.pos.y + 0.0093F + pf[1], 0.0F) : v3(owner->posture.pos.x + lr * 12.8874F, owner->posture.pos.y + 4.6513F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        f32 ang = ult_vl(w, owner, d->params, a->air ? "angle_air" : "angle_ground") * (ULT_PI / 180.0F), sp = ult_vl(w, owner, d->params, a->air ? "speed_air" : "speed_ground"), sn, cs;
        ult_sincos(ang, &sn, &cs);
        a->speed[0] = lr * sp * cs;
        a->speed[1] = sp * sn;
        e->situation = a->air || d->kind == ULT_WK_NESS_PK_FIRE ? (d->kind == ULT_WK_NESS_PK_FIRE ? SM_GROUND : SM_AIR) : SM_GROUND;   // (the first record shows the floor under it; Ness's shows the ground flag in the air too, sp_ness_air 564)
        set_status(w, e, 0);
    } else if (tfire_kind(d->kind)) {
        bool jf = jfire_kind(d->kind);
        // (Joker's: param_special_s fire_offset_x / _y from the fighter, the flight along param_fire angle (-17 degrees, down) at speed 2.4; sp_jack_hook_hit 342: (-24.68, 16.01) from (-17.68, 0.01), (-2.295, -0.702) a tick)
        e->posture.pos = e->posture.pos_prev = jf ? v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_s", "fire_offset_x"), owner->posture.pos.y + ult_vl(w, owner, "param_special_s", "fire_offset_y"), 0.0F)
                                                  : v3(owner->posture.pos.x + lr * 13.6F, owner->posture.pos.y + 7.4F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        if (jf) {
            f32 sn, cs, sp = ult_vl(w, owner, d->params, "speed");
            ult_sincos(ult_vl(w, owner, d->params, "angle") * (ULT_PI / 180.0F), &sn, &cs);
            a->speed[0] = lr * sp * cs;
            a->speed[1] = sp * sn;
        } else {
            a->speed[0] = lr * ult_vl(w, owner, d->params, "speed");
            a->speed[1] = 0.0F;
        }
        set_status(w, e, 0);
    }
}

static void t2_status(World *w, Entity *e, s32 status)
{
    if (mpw_kind(e->art.kind)) { mpw_status(w, e, status); return; }
    if (yeg_kind(e->art.kind)) { yeg_status(w, e, status); return; }
    if (bike_kind(e->art.kind)) { bike_set_status(w, e, status); return; }
    if (ew_kind(e->art.kind)) { ew_status(w, e, status); return; }
    if (wb_kind(e->art.kind)) { wb_status(w, e, status); return; }
    if (ic_kind(e->art.kind)) { ic_status(w, e, status); return; }
    if (t4_kind(e->art.kind)) { t4_status(w, e, status); return; }
    if (t3_kind(e->art.kind)) { t3_status(w, e, status); return; }
    if (pspike_kind(e->art.kind)) { ps_status(w, e, status); return; }
    UltArticle *a = ult_art(e);
    if (tramp_kind(e->art.kind)) {
        a->speed[0] = a->speed[1] = 0.0F;
        if (status == ULT_WS_TRAMP_START) {
            a->motion = H("start");
            a->frame = 0.0F;
        } else if (status == ULT_WS_TRAMP_BREAK) {
            xart_motion(w, e, "break", "game_break");   // (the break clip's script makes the one-record box at its frame 3: damage 0, angle 90, size 2.0; sp_pacman_uphit_r 584)
        } else {
            a->motion = H("wait");
            a->frame = 47.0F;
        }
    } else if (nmis_kind(e->art.kind)) {
        if (status == ULT_WS_NMIS_FLY) {
            xart_motion(w, e, "fly", "game_fly");
        } else {   // EXPLOSION: the flight's speed and hitbox gone; the burst's script by how long it flew
            a->speed[0] = a->speed[1] = 0.0F;
            hitbox_clear_all(&e->hit);
            if (NM_FRAMES(a) > (s32)ult_vl(w, e, "param_nikitamissile", "hi_explosion_frame")) xart_motion(w, e, "hi_explosion", "game_hiexplosion");
            else xart_motion(w, e, "explosion", "game_explosion");
            a->life = 5;
            e->art.life = 5.0F;
        }
    } else if (lthun_kind(e->art.kind)) {
        if (status == 1) {   // VANISH (ref: lua2cpp_lucas lucas_pkthunder VANISH +0x2bab0: every speed and hitbox cleared); the motion and its frame go on, the life is held
            hitbox_clear_all(&e->hit);
            a->speed[0] = a->speed[1] = 0.0F;
            a->wpn_b[2] = 0;
            return;
        }
        xart_motion(w, e, "move", "game_move");
        for (u32 i = 1; i <= LT_TRAIL; i++) {   // the trailing hitboxes (C++), the head's staleness identity
            if (!hitbox_activate(&e->hit, i, 1)) continue;
            Hitbox *hb = &e->hit.hb[i], *h0 = &e->hit.hb[0];
            hb->bone = ULT_BONE_TOP;
            hb->damage = 0.75F, hb->angle = 80, hb->kbg = 40.0F, hb->bkb = 4.0F, hb->wkb = 0.0F, hb->radius = 2.5F;
            if (e->art.kind == ULT_WK_NESS_PK_THUNDER) hb->damage = 1.0F, hb->angle = 361, hb->kbg = 60.0F, hb->bkb = 20.0F, hb->radius = 2.3F;   // (Ness's trail: sp_ness_thunder 345, claim ult.ness.thunder-trail)
            hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
            hb->shape = SM_SHAPE_SPHERE;
            hb->hitlag_mul = 0.5F, hb->sdi_mul = 2.0F;
            if (e->art.kind == ULT_WK_NESS_PK_THUNDER) hb->hitlag_mul = 0.0F, hb->sdi_mul = 1.0F;
            hb->flags = h0->flags;
            hb->element = h0->element;
            hb->sound = h0->sound;
            hb->move = h0->move;
            hb->instance = h0->instance;
            hb->part = h0->part;
            a->hb_attr[i] = a->hb_attr[0];
        }
    } else if (lfire_kind(e->art.kind)) {
        if (status == 1) {   // PILLAR (ref: lua2cpp_lucas lucas_pkfire PILLAR init +0x23060, main +0x237d0): up pillar_offset_y, life pillar_life, the flight's box gone, the pillar's script, gravity
            hitbox_clear_all(&e->hit);
            e->posture.pos.y += ult_vl(w, e, "param_pkfire", "pillar_offset_y");
            a->speed[0] = a->speed[1] = 0.0F;
            a->life = a->init_life = (s32)ult_vl(w, e, "param_pkfire", "pillar_life");
            e->art.life = (f32)a->life;
            a->pkf[0] = 1.0F;
            xart_motion(w, e, "pillar", "game_pillar");
        } else {
            xart_motion(w, e, "shoot", "game_shoot");
        }
    } else if (tfire_kind(e->art.kind)) {
        if (status == 0) {
            xart_motion(w, e, "fly", "game_fly");
        } else if (jfire_kind(e->art.kind)) {   // HIT: the burst box (8.5, 2.0, angle 75) for param_fire hit_life frames
            { f32 vl = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]); a->path_hist[0][0] = vl > 0.0F ? a->speed[0] / vl : 0.0F; a->path_hist[0][1] = vl > 0.0F ? a->speed[1] / vl : 0.0F; }
            a->speed[0] = a->speed[1] = 0.0F;
            a->life = a->init_life = (s32)ult_vl(w, world_entity(w, e->art.spawner), "param_fire", "hit_life");
            e->art.life = (f32)a->life;
            hitbox_clear_all(&e->hit);   // (game_hit's first line clears the flight's boxes)
            xart_motion(w, e, "hit", "game_hit");
            ult_article_place(w, e);     // (the burst box is at its place in the record of the contact)
        } else {   // BURST
            hitbox_clear_all(&e->hit);
            a->speed[0] = a->speed[1] = 0.0F;
            a->motion = 0x057d3ea0b0ULL;
            a->frame = 0.0F;
        }
    }
}

static void t2_act(World *w, Entity *e)
{
    if (mpw_kind(e->art.kind)) { mpw_act(w, e); return; }
    if (yeg_kind(e->art.kind)) { yeg_act(w, e); return; }
    if (bike_kind(e->art.kind)) { bike_act(w, e); return; }
    if (ew_kind(e->art.kind)) { ew_act(w, e); return; }
    if (wb_kind(e->art.kind)) { wb_act(w, e); return; }
    if (ic_kind(e->art.kind)) { ic_act(w, e); return; }
    if (t4_kind(e->art.kind)) { t4_act(w, e); return; }
    if (t3_kind(e->art.kind)) { t3_act(w, e); return; }
    if (pspike_kind(e->art.kind)) { ps_act(w, e); return; }
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    if (tramp_kind(e->art.kind)) {
        if (a->status == ULT_WS_TRAMP_BREAK) {   // (its life stands still: 56 through the nine records of the break, sp_pacman_uphit_r 581 .. 589)
            a->frame += a->rate;
            script_step(w, e, &e->scripts[0], a->rate, a->frame - a->rate);   // (game_break: the box at frame 3, cleared at 4)
            if (a->frame >= 9.0F) remove_weapon(w, e);
            return;
        }
        if (--a->life <= 0) { remove_weapon(w, e); return; }
        e->art.life = (f32)a->life;
        if (a->status == ULT_WS_TRAMP_START) {
            a->frame += a->rate;
            if (a->frame >= 47.0F) set_status(w, e, ULT_WS_TRAMP_WAIT);
        }
        return;
    }
    if (nmis_kind(e->art.kind)) {
        // a missile past the blast lines is gone and the launcher's operation ends as for a burst that hit nothing (TRANS_AWAY_END, 0x2100000D). The sim flies it at stable_speed
        // for good (the game's brake after start_brake_frame and its fall are not modelled), so one steered away never came back and Snake stood in SPECIAL_S_OPERATION
        // for the rest of the match (fuzzer stuck_status 497, PB-FZ-C; no trace: claim ult.snake.nikita-away)
        const Stage *bst = world_stage(w);
        if (bst && (e->posture.pos.x < bst->blast.left || e->posture.pos.x > bst->blast.right || e->posture.pos.y < bst->blast.bottom || e->posture.pos.y > bst->blast.top)) {
            Entity *own = world_entity(w, e->art.spawner);
            if (own && own->kind == SM_KIND_FIGHTER && own->game == SM_GAME_ULTIMATE) (void)ult_wk_set_flag(ult_ext(own), 0x2100000Du, true);
            remove_weapon(w, e);
            return;
        }
        a->frame += a->rate;
        if (a->frame > 2.0F && a->status == ULT_WS_NMIS_FLY) a->frame = 2.0F;   // (the flight's motion is two frames long and holds the last: sp_snake_art 523 .. 556)
        NM_FRAMES(a)++;
        // the stick steers it (claim ult.snake.nikita-steer; sp_snake_nikita_steer 361 .. 450): the heading (pkf[0], degrees) turns toward the stick's angle by rot_limit_speed a tick (half of it inside brake_rot_diff, none
        // inside rot_limit_speed itself); a turn tick aims the speed at turn_stable_speed (it falls brake_speed a tick from above), a straight one at stable_speed (it gains accel a tick from below)
        if (a->status != ULT_WS_NMIS_FLY) { script_step(w, e, &e->scripts[0], a->rate, was); return; }   // (the burst stands still)
        f32 lr = (f32)e->posture.facing;
        if (NM_FRAMES(a) == 1) a->pkf[0] = lr < 0.0F ? 180.0F : 0.0F, a->pkf[1] = sm_absf(a->speed[0]);   // (the first update: the made speed init_speed along the facing)
        Entity *nown = world_entity(w, e->art.spawner);
        bool turned = false;
        if (nown && nown->kind == SM_KIND_FIGHTER) {
            f32 sx = ult_ext(nown)->pad.stick[0], sy = ult_ext(nown)->pad.stick[1];
            if (sx != 0.0F || sy != 0.0F) {
                f32 diff = ult_atan2(sy, sx) * (180.0F / ULT_PI) - a->pkf[0];
                if (diff != 0.0F) {
                    if (diff < -180.0F) diff += 360.0F;
                    if (diff > 180.0F) diff -= 360.0F;
                    f32 lim = ult_vl(w, e, "param_nikitamissile", "rot_limit_speed"), ad = sm_absf(diff), step = 0.0F;
                    if (ad > lim) step = diff >= 0.0F ? lim : -lim;
                    if (ad < ult_vl(w, e, "param_nikitamissile", "brake_rot_diff")) step *= 0.5F;
                    if (step != 0.0F) {
                        a->pkf[0] += step;
                        if (a->pkf[0] > 180.0F) a->pkf[0] -= 360.0F;
                        if (a->pkf[0] <= -180.0F) a->pkf[0] += 360.0F;
                        turned = true;
                    }
                }
            }
        }
        f32 st = ult_vl(w, e, "param_nikitamissile", turned ? "turn_stable_speed" : "stable_speed"), spd = a->pkf[1];
        if (spd < st) { spd += ult_vl(w, e, "param_nikitamissile", "accel"); if (spd > st) spd = st; }
        else if (spd > st) { spd -= ult_vl(w, e, "param_nikitamissile", "brake_speed"); if (spd < st) spd = st; }
        a->pkf[1] = spd;
        f32 hs, hc;
        ult_sincos(a->pkf[0] * (ULT_PI / 180.0F), &hs, &hc);
        a->speed[0] = spd * hc;
        a->speed[1] = spd * hs;
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (lthun_kind(e->art.kind)) {
        a->frame += a->rate;
        if (a->status == 1) {   // VANISH: the motion goes on, the life is held, and after ten records it is gone (sp_ness_thunder_self 409 .. 418; claim ult.thunder.vanish)
            if (++a->wpn_b[2] >= 10) remove_weapon(w, e);
            return;
        }
        if (--a->life <= 0) { remove_weapon(w, e); return; }   // (the life out: gone, sp_lucas_art 900)
        e->art.life = (f32)a->life;
        // the stick turns the flight toward it by add_angle degrees a tick once it is past stick_min (the lua's exec; the turn's exact rule is not traced: every recording holds the stick still)
        Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER) {
            f32 sx = ult_ext(own)->pad.stick[0], sy = ult_ext(own)->pad.stick[1], mn = ult_vl(w, e, "param_pkthunder", "stick_min");
            if (sm_absf(sx) > mn || sm_absf(sy) > mn) {
                f32 want = ult_atan2(sy, sx) * (180.0F / ULT_PI), diff = want - LT_ANGLE(a), step = ult_vl(w, e, "param_pkthunder", "add_angle");
                while (diff > 180.0F) diff -= 360.0F;
                while (diff <= -180.0F) diff += 360.0F;   // (a half turn goes counter-clockwise: sp_ness_thunder_self 373, the head up and the stick straight down)
                // (the turn: add_angle degrees a tick while the stick is 45 degrees or more away, add_angle x diff / 45 inside that: Ness's sp_ness_thunder 340 .. 372, 90 -> 138 in six steps of 8, then
                // 7.4667 = 42 x 8 / 45, 6.1393 ..; claim ult.ness.thunder-turn)
                f32 ad = sm_absf(diff);
                if (ad < 45.0F) step = step * ad / 45.0F;
                LT_ANGLE(a) += diff > step ? step : diff < -step ? -step : diff;
                f32 sn, cs, sp = ult_vl(w, e, "param_pkthunder", "speed");
                ult_sincos(LT_ANGLE(a) * (ULT_PI / 180.0F), &sn, &cs);
                a->speed[0] = sp * cs;
                a->speed[1] = sp * sn;
            }
        }
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (lfire_kind(e->art.kind)) {
        if (a->wpn_b[3] && a->status == 0) { remove_weapon(w, e); return; }   // (it touched the floor in the record before: ult.ness.fire-floor)
        a->frame += a->rate;
        if (a->status == 1) {   // PILLAR exec: the scale from the life before it counts down (claim ult.lucas.fire-pillar)
            f32 smin = ult_vl(w, e, "param_pkfire", "pillar_scale_min");
            a->pkf[0] = smin + (f32)a->life * (1.0F - smin) / (f32)(s32)ult_vl(w, e, "param_pkfire", "pillar_life");
        }
        if (a->status == 1 && e->art.kind == ULT_WK_NESS_PK_FIRE) hitbox_tick_records(&e->hit);   // (ATTACK's rehit 7: Ness's pillar hits again every 7 updates, sp_ness_pkfire_hit 349, 356, 363 ..)
        if (--a->life <= 0) { remove_weapon(w, e); return; }   // (the life out: gone, sp_lucas_art 519)
        e->art.life = (f32)a->life;
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (tfire_kind(e->art.kind)) {
        if (a->status == 1 && !jfire_kind(e->art.kind)) { remove_weapon(w, e); return; }   // (BURST lasts one record)
        a->frame += a->rate;
        a->life--;
        e->art.life = (f32)a->life;
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    a->frame += a->rate;
}

static void t2_move(World *w, Entity *e)
{
    if (mpw_kind(e->art.kind)) { mpw_move(w, e); return; }
    if (yeg_kind(e->art.kind)) { yeg_move(w, e); return; }
    if (bike_kind(e->art.kind)) { bike_move(w, e); return; }
    if (ew_kind(e->art.kind)) return;   // (the sword moves in its act, ult_ft_wario_art.inc)
    if (wb_kind(e->art.kind)) { wb_move(w, e); return; }
    if (ic_kind(e->art.kind)) { ic_move(w, e); return; }
    if (t4_kind(e->art.kind)) { t4_move(w, e); return; }
    if (t3_kind(e->art.kind)) { t3_move(w, e); return; }
    if (pspike_kind(e->art.kind)) { ps_move(w, e); return; }
    UltArticle *a = ult_art(e);
    if (nmis_kind(e->art.kind)) {
        if (a->status != ULT_WS_NMIS_FLY) return;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        f32 fy = 0.0F;   // its rhombus (map_collision_nikitamissile down -2.0) on the floor: held at floor + 2.0 and the flight ends in EXPLOSION in that update (sp_snake_nikita_steer 471; claim ult.snake.nikita-floor)
        if (!a->frozen && t3_floor(w, e, -ult_vl(w, e, "map_collision_nikitamissile", "down"), &fy)) {
            e->posture.pos.y = fy;
            set_status(w, e, ULT_WS_NMIS_EXPLOSION);
            a->notest = 1;
            a->pkw[3] = 1;
            a->speed[0] = a->speed[1] = 0.0F;   // (Kinetic.unable_energy: the burst stands still)
            e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
            e->situation = SM_GROUND;
            e->art.life = 5.0F;
        }
        return;
    }
    if (lthun_kind(e->art.kind)) {
        if (a->status == 1) { e->situation = SM_AIR; e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); return; }
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        lt_push(a, e->posture.pos.x, e->posture.pos.y);
        e->situation = SM_AIR;
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        {   // its circle (map_collision_pkthunder radius 2) on the floor: held at floor + radius; the update after the first touch ends the flight in VANISH (sp_ness_thunder_self 408 / 409)
            f32 fd = 0.0F;
            a->wpn_b[0] = a->wpn_b[1];
            a->wpn_b[1] = 0;
            if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &fd) >= 0) {
                f32 rest = e->posture.pos.y + 1.0F + fd + 0.01F + ult_vl(w, e, "map_collision_pkthunder", "radius");
                if (e->posture.pos.y < rest) { e->posture.pos.y = rest; e->situation = SM_GROUND; a->wpn_b[1] = 1; }
            }
        }
        {   // past the blast zone the head is gone in that record (sp_ness_thunder 627: x 241.92 beyond the stage's 240); claim ult.thunder.blast-zone
            const Stage *st = world_stage(w);
            if (st && (e->posture.pos.x < st->blast.left || e->posture.pos.x > st->blast.right)) remove_weapon(w, e);   // (the sides only: Lucas's head flies up to y 188 and lives its 120 ticks, sp_lucas_art 899)
        }
        return;
    }
    if (lfire_kind(e->art.kind)) {
        if (e->art.kind == ULT_WK_NESS_PK_FIRE && a->status == 1) {
            // Ness's pillar rests on the floor: its circle (map_collision_pkfire radius 0.1, scaled by the pillar's scale) touches it, the update after that touch is a rest (no energy, no ground flag, the
            // speed reads 0) and the speed goes on from the touch (sp_ness_pkfire_hit 384 .. 447: y = floor + 0.1 x scale on every other record, the speed -0.36, 0, -0.37, 0 ..); claim ult.ness.fire-rest
            if (a->wpn_b[1]) {
                a->wpn_b[1] = 0;
                a->wpn_f[0] = a->speed[1];
                a->wpn_b[2] = 1;
                a->speed[1] = 0.0F;
                e->situation = SM_AIR;
                e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
                return;
            }
            if (a->wpn_b[2]) { a->speed[1] = a->wpn_f[0]; a->wpn_b[2] = 0; }
            a->speed[1] -= ult_vl(w, e, "param_pkfire", "pillar_accel_y");
            f32 mx = ult_vl(w, e, "param_pkfire", "pillar_speed_max_y");
            if (a->speed[1] < -mx) a->speed[1] = -mx;
            e->posture.pos.y += a->speed[1];
            f32 fd = 0.0F;
            e->situation = SM_AIR;
            if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &fd) >= 0) {
                f32 rest = e->posture.pos.y + 1.0F + fd + 0.01F + ult_vl(w, e, "map_collision_pkfire", "radius") * a->pkf[0];
                if (e->posture.pos.y < rest) {
                    e->posture.pos.y = rest;
                    e->situation = SM_GROUND;
                    a->wpn_b[1] = 1;
                }
            }
            e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
            return;
        }
        if (a->status == 1) {   // the pillar falls: pillar_accel_y a tick up to pillar_speed_max_y
            a->speed[1] -= ult_vl(w, e, "param_pkfire", "pillar_accel_y");
            f32 mx = ult_vl(w, e, "param_pkfire", "pillar_speed_max_y");
            if (a->speed[1] < -mx) a->speed[1] = -mx;
        }
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->situation = SM_AIR;
        if (e->art.kind == ULT_WK_NESS_PK_FIRE && a->status == 0) {
            // the spark's circle (radius 0.1) on the floor: it stops there at floor + 0.1 for one record and is gone (sp_ness_pkfire_reflect 374: y 0.1103, ground, the last record); claim ult.ness.fire-floor
            f32 fd = 0.0F;
            if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &fd) >= 0) {
                f32 rest = e->posture.pos.y + 1.0F + fd + 0.01F + ult_vl(w, e, "map_collision_pkfire", "radius");
                if (e->posture.pos.y < rest) { e->posture.pos.y = rest; e->situation = SM_GROUND; a->wpn_b[3] = 1; }
            }
        }
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (tfire_kind(e->art.kind)) {
        if (a->status != 0) return;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    }
}

static void t2_collide(World *w, Entity *e)
{
    if (mpw_kind(e->art.kind)) { mpw_collide(w, e); return; }
    if (yeg_kind(e->art.kind)) { yeg_collide(w, e); return; }
    if (bike_kind(e->art.kind)) { bike_collide(w, e); return; }
    if (ew_kind(e->art.kind)) return;
    if (wb_kind(e->art.kind)) { wb_collide(w, e); return; }
    if (ic_kind(e->art.kind)) { ic_collide(w, e); return; }
    if (t4_kind(e->art.kind)) { t4_collide(w, e); return; }
    if (t3_kind(e->art.kind)) { t3_collide(w, e); return; }
    UltArticle *a = ult_art(e);
    if (lthun_kind(e->art.kind) && a->status == 0 && a->wpn_b[0]) { set_status(w, e, 1); return; }   // (VANISH, the update after its first floor touch: ult.thunder.vanish)
    if (tramp_kind(e->art.kind)) {   // (a bounce: the fighter falls helpless onto it, 3.369 under it)
        Entity *own = world_entity(w, e->art.spawner);
        // (only the board under him: a board of an earlier hop that is still standing, off at its own place, takes no dip of this one; fuzz: the Pac-Jump out of LANDING_FALL_SPECIAL put him 25.6 under the floor)
        if (own && own->kind == SM_KIND_FIGHTER && ult_cext(own)->status == UST_SPECIAL_HI && ult_cext(own)->status_frame <= 2 &&
            sm_absf(own->posture.pos.x - e->posture.pos.x) < 8.0F && own->posture.pos.y >= e->posture.pos.y - 6.0F && own->posture.pos.y <= e->posture.pos.y + 0.742F) {
            // the first three frames of the hop the fighter rides the trampoline's squash: 3.3695, 3.4800 and 3.5065 under it (sp_pacman_art 761 .. 763 and 841 .. 843: 45.2255, 45.115, 45.089 under 48.595)
            static const f32 kDip[3] = { TR_DY, 3.4800F, 3.5065F };
            own->posture.pos.y = e->posture.pos.y - kDip[ult_cext(own)->status_frame];
        }
        if (own && own->kind == SM_KIND_FIGHTER && a->pkw[1] && ult_cext(own)->prev_status == UST_SPECIAL_HI && ult_cext(own)->status != UST_SPECIAL_HI && ult_cext(own)->status_frame == 0) {
            // the hop that follows a bounce rises height_mul (1.5) times as high as the one before it: the jump's height is v0^2 / (2 accel) - v0 / 2 (the discrete sum of the speeds), so the speed
            // the status set is solved again for 1.5^bounces of the height it gave (sp_pacman_art 844: 4.0199 -> 4.9031, 922: 5.9848; claim ult.pacman.trampoline-height)
            UltEnergy *g = &ult_ext(own)->en[ULT_KE_GRAVITY];
            f32 acc = ult_vl(w, own, "param_special_hi", "accel_y"), m = 1.0F, hm = ult_vl(w, e, "param_trampoline", "height_mul"), v0 = g->speed[1];
            for (s32 i = 0; i < a->pkw[0]; i++) m *= hm;
            f32 hgt = (v0 * v0 / (2.0F * acc) - v0 * 0.5F) * m;
            g->speed[1] = (acc + sm_sqrtf(acc * acc + 8.0F * acc * hgt)) * 0.5F;
            a->pkw[1] = 0;
        }
        if (own && own->kind == SM_KIND_FIGHTER && own->situation == SM_AIR && a->status != ULT_WS_TRAMP_BREAK) {
            const UltExt *ox = ult_cext(own);
            if ((ox->status == UST_FALL_SPECIAL || ox->status == UST_FALL || ox->status == UST_FALL_AERIAL) && sm_absf(own->posture.pos.x - e->posture.pos.x) < 8.0F && own->posture.pos.y <= e->posture.pos.y + 0.742F &&   // (the game's contact is 0.749 .. 0.96 over the trampoline in its own arc; the engine's first arc runs 0.2147 under the game's because of the water's lift, see TR_FIT, so 0.742 gives the ticks of both traced bounces, 841 and 919)
                
                own->posture.pos.y >= e->posture.pos.y - 6.0F) {
                if (a->pkw[0] >= 2) {   // the third contact is no bounce: four records held on the place, the trampoline breaks (claim ult.pacman.trampoline-third)
                    own->posture.pos.y = e->posture.pos.y;
                    ult_change_status(w, own, ULT_ST_TRAMP_HOLD);
                    ult_ext(own)->sf[0] = e->posture.pos.y;
                    ult_ext(own)->sf[1] = 0.0F;
                    ult_ext(own)->jump_count = 0;
                    set_status(w, e, ULT_WS_TRAMP_BREAK);
                    return;
                }
                own->posture.pos.y = e->posture.pos.y - TR_DY;
                ult_change_status(w, own, UST_SPECIAL_HI);
                ult_ext(own)->prev_status = 207;   // (the game enters SPECIAL_HI out of a status 207 that lasts no tick: the trace's prev_state, sp_pacman_uphit_r 395)
                ult_ext(own)->jump_count = 1;   // (the bounce leaves one jump used whatever he had spent: 2 -> 1, sp_pacman_air 1045; claim ult.pacman.bounce-jumps)
                {   // (IW_INT_SPECIAL_HI_JUMP_NUM counts the bounces: the loop scales its attack by attack_size_mul and attack_mul to that power, ult.pacman.hi-attack-scale)
                    bool okj = false;
                    u32 jid = ult_lua_cval("FIGHTER_PACMAN_INSTANCE_WORK_ID_INT_SPECIAL_HI_JUMP_NUM", &okj);
                    if (okj) (void)ult_wk_set_int(ult_ext(own), jid, a->pkw[0] + 1);
                }
                set_status(w, e, ULT_WS_TRAMP_START);
                a->pkw[0]++;   // the bounces so far
                a->pkw[1] = 1;
            }
        }
        // another fighter falling onto the trampoline after its two bounces gets the same hold and the trampoline breaks (Fox in a hit tumble, sp_pacman_uphit 521: put on its x and y, 207 for four records, then FALL_SPECIAL)
        if (a->pkw[0] >= 2 && a->status != ULT_WS_TRAMP_BREAK) {
            for (s32 i = 0; i < w->nentities; i++) {
                Entity *f = &w->entities[i];
                if (f == own || f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_ULTIMATE || f->situation != SM_AIR) continue;
                if (sm_absf(f->posture.pos.x - e->posture.pos.x) >= 9.0F || f->posture.pos.y > e->posture.pos.y + 0.742F || f->posture.pos.y < e->posture.pos.y - 6.0F) continue;   // (9: Fox was 8.65 away; the area's width is a guess, tier 4)
                f->posture.pos.x = e->posture.pos.x;
                f->posture.pos.y = e->posture.pos.y;
                ult_change_status(w, f, ULT_ST_TRAMP_HOLD);
                ult_ext(f)->sf[0] = e->posture.pos.y;
                ult_ext(f)->sf[1] = 0.0F;
                ult_ext(f)->jump_count = 0;
                ult_ext(f)->landing_frame = 29.0F;   // (the fall's landing plays the clip at 1.0 over its 29 records: no move gave the fall a lag, sp_pacman_uphit 530)
                set_status(w, e, ULT_WS_TRAMP_BREAK);
                break;
            }
        }
        return;
    }
    if (nmis_kind(e->art.kind)) {
        if (a->status == ULT_WS_NMIS_EXPLOSION) return;
        if (a->status == ULT_WS_NMIS_FLY && a->touched_hit && !a->frozen) {
            set_status(w, e, ULT_WS_NMIS_EXPLOSION);
            a->notest = 1;   // (the burst's hitbox, made in this update, first hits on the next tick: sp_snake_art 557 -> 558)
        }
        return;
    }
    if (tfire_kind(e->art.kind)) {
        if (a->status == 0 && a->touched_hit && !a->frozen) set_status(w, e, 1);   // (the hit's update: it has moved once more)
        else if (a->status == 0 && a->life <= 0) a->ended = 1;
        else if (a->status == 1 && jfire_kind(e->art.kind) && a->life <= 0) a->ended = 1;   // (the burst's hit_life is spent)
    }
}

// The bolt of PK Fire that hits becomes the pillar where it is, in the same update (claim ult.lucas.fire-pillar)
static void lfire_hit(World *w, Entity *e)
{
    if (ult_art(e)->status == 1) return;   // (the pillar's hits go on)
    set_status(w, e, 1);
    ult_article_place(w, e);
}

static void t2_hit(World *w, Entity *e)
{
    if (mpw_kind(e->art.kind)) { mpw_hit(w, e); return; }
    if (yeg_kind(e->art.kind)) { yeg_hit(w, e); return; }
    if (bike_kind(e->art.kind)) { bike_hit(w, e); return; }
    if (ew_kind(e->art.kind)) { ew_hit(w, e); return; }
    if (wb_kind(e->art.kind)) { wb_hit(w, e); return; }
    if (ic_kind(e->art.kind)) { ic_hit(w, e); return; }
    if (t4_kind(e->art.kind)) { t4_hit(w, e); return; }
    if (t3_kind(e->art.kind)) { t3_hit(w, e); return; }
    UltArticle *a = ult_art(e);
    if (tfire_kind(e->art.kind)) {
        if (e->art.outcome & SM_AOUT_SHIELD) { a->ended = 1; return; }
        if (jfire_kind(e->art.kind)) {   // Joker's bursts in the record of the contact (sp_jack_hook_hit 345: state 1, the box 8.5 at the flight's place); Sora's on the update after
            if (a->status == 0) set_status(w, e, 1);
            return;
        }
        a->touched_hit = 1;
        return;
    }
    if (nmis_kind(e->art.kind)) {
        if (a->status == ULT_WS_NMIS_FLY) a->touched_hit = 1;   // (the burst's own hit leaves it as it is)
        return;
    }
    if (lfire_kind(e->art.kind) && (e->art.outcome & SM_AOUT_HIT)) { lfire_hit(w, e); return; }
    if (e->art.kind == ULT_WK_LUCAS_PK_THUNDER && !(e->art.outcome & SM_AOUT_SHIELD)) return;   // (Lucas's PK Thunder head pierces a fighter: it flies on to the floor, sp_lucas_w42e_thunder_steer 408 .. 416; claim ult.lucas.thunder-pierce)
    a->ended = 1;
}

static bool t2_reach(World *w, const Entity *e, f32 radius, f32 *out)
{
    (void)w;
    (void)e;
    (void)radius;
    (void)out;
    return false;
}

static bool ps_shoot(World *w, Entity *owner, Entity *e);
static bool t2_shoot(World *w, Entity *owner, Entity *e)
{
    if (pspike_kind(e->art.kind)) return ps_shoot(w, owner, e);   // (Piranha Plant's spike ball blown from the mouth, ult_ft_packun_art.inc)
    if (ic_kind(e->art.kind)) return ic_shoot(w, owner, e);
    if (ew_kind(e->art.kind)) return ew_shoot(w, owner, e);
    if (sc_kind(e->art.kind)) return sc_shoot(w, owner, e);   // (wave 11c: the Cypher is cut loose)
    if (t3_kind(e->art.kind)) return t3_shoot(w, owner, e);
    (void)w;
    (void)owner;
    (void)e;
    return true;
}

static bool t2_change_motion(World *w, Entity *owner, s32 article_id, u64 motion)
{
    (void)w;
    (void)owner;
    (void)article_id;
    (void)motion;
    return false;
}

static void prp_set_flag(World *w, Entity *owner, s32 article_id, bool on, u32 flag);

void ult_article_set_flag(World *w, Entity *owner, s32 article_id, bool on, u32 flag)
{
    prp_set_flag(w, owner, article_id, on, flag);   // (a prop's own work flag: Villager's slingshot's direction)
    if (!on || strcmp(ult_char(w, owner)->base.name, "snake") || article_id != ULT_SNAKE_ARTICLE_NIKITA) return;
    bool ok;
    u32 shoot = ult_lua_cval("WEAPON_SNAKE_NIKITA_INSTANCE_WORK_ID_FLAG_SHOOT", &ok);
    if (ok && flag == shoot) {
        (void)ult_article_generate(w, owner, ULT_SNAKE_ARTICLE_NIKITA_MISSILE);
        sc_nikita_shoot(w, owner);   // (wave 11c: the launcher's shot motion)
    }
    u32 away = ult_lua_cval("WEAPON_SNAKE_NIKITA_INSTANCE_WORK_ID_FLAG_AWAY", &ok);
    if (ok && flag == away) sc_nikita_away(w, owner);   // (48d: the away end drops the launcher at his feet, playing its own motion)
}

// A weapon's game script op the shared handler does not know (true: handled, *ret is the answer)
static bool t2_script_op(World *w, Entity *e, u32 op, u32 name, const u32 *args, u32 nargs, u32 *ret)
{
    (void)w;
    UltArticle *a = ult_art(e);
    if (ew_kind(e->art.kind) && op == ULT_SOP_MOTION && name == crc("MotionModule::set_rate")) {   // (the sword's scripts set the rate itself: 1.3 in the flight, 1.2 .. 0.5 in the spin)
        f32 r = ult_arg_num(args, nargs, 1);
        if (r > 0.0F) a->rate = r;
        *ret = SM_SOP_NEXT;
        return true;
    }
    if (ew_kind(e->art.kind) && op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_add_reaction_frame")) {   // (self, id, frames, bool: the frames the victim's reaction gains; the sword's spin boxes 25, claim ult.eflame.esword-react)
        u32 rid = ult_arg_word(args, nargs, 1);
        if (rid < SM_HITBOXES) a->hb_react[rid] = ult_arg_num(args, nargs, 2);
        *ret = SM_SOP_NEXT;
        return true;
    }
    if (ew_kind(e->art.kind) && op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::clear")) {   // (the sword's scripts clear boxes one by one: ids 0 and 1 at frames 21 .. 23)
        u32 cid = ult_arg_word(args, nargs, 1);
        if (cid < SM_HITBOXES) e->hit.hb[cid].state = SM_HB_OFF;
        *ret = SM_SOP_NEXT;
        return true;
    }
    if (ew_kind(e->art.kind) && op == ULT_SOP_HITBOX && name == crc("macros::ATTACK")) ew_attack_note(e, args, nargs);
    if (mw_kind(e->art.kind) && op == ULT_SOP_HITBOX && name == crc("macros::ATTACK")) mw_attack_note(e, args, nargs);
    if (e->art.kind == ULT_WK_ZELDA_PHANTOM && op == ULT_SOP_HITBOX && name == crc("macros::ATTACK")) zp_attack_note(e, args, nargs);
    if (e->art.kind == ULT_WK_ZELDA_PHANTOM && op == ULT_SOP_VARIABLE && name == crc("WorkModule::inc_int")) {   // (the build script's BUILD_NEXT, claim ult.zelda.phantom-steps)
        zp_build_next(e);
        *ret = SM_SOP_NEXT;
        return true;
    }
    if (op == ULT_SOP_HITBOX && name == crc("macros::ATTACK")) {   // (a new ATTACK on a slot drops what the slot's last one added)
        u32 id = ult_arg_word(args, nargs, 1);
        if (id < SM_HITBOXES) a->hb_react[id] = 0.0F;
        return false;
    }
    if (olm_kind(e->art.kind) && op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::clear")) {   // (the Pikmin's smash scripts clear box 1 at frame 2; claim ult.pikmin.hi4-boxes)
        u32 cid = ult_arg_word(args, nargs, 1);
        if (cid < SM_HITBOXES) e->hit.hb[cid].state = SM_HB_OFF;
        *ret = SM_SOP_NEXT;
        return true;
    }
    if (hf_kind(e->art.kind) && op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::clear")) {   // (the burst's pull boxes 2 and 3 end at frame 16, where its blast boxes 0 and 1 begin; claim ult.brave.explosion-pull)
        u32 cid = ult_arg_word(args, nargs, 1);
        if (cid < SM_HITBOXES) e->hit.hb[cid].state = SM_HB_OFF;
        *ret = SM_SOP_NEXT;
        return true;
    }
    if ((hf_kind(e->art.kind) || (hado_kind(e->art.kind) && a->pkw[1])) && op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_add_reaction_frame")) {   // (Hero's Explosion in flight: 4 frames; claim ult.brave.explosion-reaction; the Shakunetsu Hadoken's 10 then 4: ult.ryu.shakunetsu)
        u32 rid = ult_arg_word(args, nargs, 1);
        if (hado_kind(e->art.kind)) {   // (the half circle's boxes all carry it: the script names box 0 and the box 1 hits get the same 10 frames, sp_ryu_w47a_c41236 476 .. 480)
            for (u32 k = 0; k < SM_HITBOXES; k++) a->hb_react[k] = ult_arg_num(args, nargs, 2);
        } else
        if (rid < SM_HITBOXES) a->hb_react[rid] = ult_arg_num(args, nargs, 2);
        *ret = SM_SOP_NEXT;
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_add_reaction_frame_revised")) {
        // (self, id, frames, bool): the frames the victim's reaction gains (Sora's Fire, 9 .. 5; claim ult.hit.add-reaction)
        u32 id = ult_arg_word(args, nargs, 1);
        if (id < SM_HITBOXES) a->hb_react[id] = ult_arg_num(args, nargs, 2);
        *ret = SM_SOP_NEXT;
        return true;
    }
    return false;
}

// The late phase of a wave 5 weapon (after the tick's hits): the burst of Snake's missile is listed for one record, hits on the next tick and is gone at the end of that one (sp_snake_art 557, 558)
static void t2_late(World *w, Entity *e)
{
    if (mpw_kind(e->art.kind) || yeg_kind(e->art.kind)) return;
    if (ic_kind(e->art.kind)) return;
    if (t4_kind(e->art.kind) || wb_kind(e->art.kind) || bike_kind(e->art.kind) || ew_kind(e->art.kind)) return;
    if (t3_kind(e->art.kind)) { t3_late(w, e); return; }
    UltArticle *a = ult_art(e);
    if (nmis_kind(e->art.kind) && a->status == ULT_WS_NMIS_EXPLOSION && a->pkw[3]) {   // a burst on the floor hit nothing and lives its life 5 (sp_snake_nikita_steer 471 .. 475, gone at 476)
        Entity *own = world_entity(w, e->art.spawner);
        if (a->pkw[2] >= 1) e->situation = SM_AIR;   // (the ground flag of the touch shows in the first record only)
        if (a->pkw[2] >= 5) a->ended = 1;
        else a->pkw[2]++;
        a->life = 6 - a->pkw[2], e->art.life = (f32)a->life;
        if (a->pkw[2] == 5 && own && own->kind == SM_KIND_FIGHTER) (void)ult_wk_set_flag(ult_ext(own), 0x2100000Du, true);   // (TRANS_AWAY_END: nobody was hit; the owner status SPECIAL_S_AWAY_END starts in the record the missile is gone, 476)
    } else if (nmis_kind(e->art.kind) && a->status == ULT_WS_NMIS_EXPLOSION && a->pkw[2]++ >= 1) {
        a->ended = 1;
        // the burst over, the launcher's operation ends: the owner's flag SPECIAL_S_OPERATION_FLAG_TRANS_HIT_END (0x2100000C), which the status turns into SPECIAL_S_HIT_END on its next update
        // (sp_snake_art: the missile's last record 557, the burst's hit 558, SPECIAL_S_HIT_END from 559; claim ult.snake.nikita-hit-end)
        Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER) (void)ult_wk_set_flag(ult_ext(own), 0x2100000Cu, true);
    }
}

