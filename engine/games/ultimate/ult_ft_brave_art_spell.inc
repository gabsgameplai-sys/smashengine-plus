// ult_ft_brave_art_spell.inc — Hero's Frizz / Frizzle / Kafrizz (brave_fireball), the spark of Zap / Zapple / Kazap (brave_spark) and Kazap's falling bolts (brave_lightning);
// included by ult_article_tier4.inc. Claims ult.brave.fireball-*, ult.brave.spark-*, ult.brave.lightning-*; sp_brave_pt_n, _n2, _s, _s2.
//
// ref: lua2cpp_brave brave_fireball FLY_S / FLY_M / FLY_L main (life = param_fireball life_s / _m / _l, motion special_n1 / _n2 / _n3, the speed along the facing: speed_x_s, speed_x_m, or init_speed_x_l
// growing by accel_x_l to max_speed_x_l); FLY_S's loop brakes it at speed_x_s / deccel_start_frame_s a frame from the life deccel_start_frame_s on (it stops as the life runs out); each FLY's loop goes
// to its BURST when WEAPON_BRAVE_FIREBALL_INSTANCE_WORK_ID_FLAG_ATTACK is up (the weapon's C++ raises it on a hit: the record after the hit, one step further on, sp_brave_pt_n2) or the life is out
// (then the weapon is gone, no burst); FLY_M's two boxes go one by one (Attack.is(0 / 1): the box that hit is cleared, the flag waits for both). BURST_S / _M (motion burst_s / _m, all speed cleared)
// stand their three frames; BURST_L (motion burst_l, life burst_frame_l) counts its life down.
// brave_spark S1 / S2 / S32 main (life = param_spark life_s / _m / _l, motion special_s1 / _s2 / _s32; the loop ends it when the life is out); the fighter's side special makes it (fn_28ce0) at
// STATUS_SPECIAL_S_WORK_FLOAT_TARGET_GENERATE_X / _Y facing _LR, the place its CHECK_ATTACK line stored (ult_brave.c ult_brave_check_attack).
// brave_lightning REGULAR main (life = flying_dist x 10 / -speed, motion regular) and its C++: it falls at param_lightning speed from the fighter's place plus LIGHTNING_OFFSET_X and
// param_special_s offset_y_lightning; the fighter's SPECIAL_S_ATTACK3 asks its bolts (link event 0x170f3942d7) whether one has reached him and then sends 0x1e72e7f68e, which takes them away
// (ult_brave_link_event below).
#define HS_LEVEL(a) ((a)->pkw[0])     // the fireball's and the spark's size: 0 S, 1 M, 2 L (the status's offset)
#define HS_ATTACK(a) ((a)->pkw[1])    // WEAPON_BRAVE_FIREBALL_INSTANCE_WORK_ID_FLAG_ATTACK
#define HS_MBOX(a) ((a)->pkw[2])      // the Frizzle's boxes still up: bit 0 box 0, bit 1 box 1
#define HS_LAST(a) ((a)->pkf[0])      // the fireball's speed of the step before the burst (the burst's record is one step on)
#define HS_TOP(a) ((a)->pkf[1])       // the bolt's start height

static bool hs_kind(s32 kind) { return kind == ULT_WK_BRAVE_FIREBALL || kind == ULT_WK_BRAVE_SPARK || kind == ULT_WK_BRAVE_LIGHTNING; }

static const char *const kHsFireMotion[6][2] = { { "special_n1", "game_specialn1" }, { "special_n2", "game_specialn2" }, { "special_n3", "game_specialn3" },
                                                 { "burst_s", "game_bursts" }, { "burst_m", "game_burstm" }, { "burst_l", "game_burstl" } };
static const char *const kHsSparkMotion[3][2] = { { "special_s1", "game_specials1" }, { "special_s2", "game_specials2" }, { "special_s32", "game_specials32" } };

static void hs_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    a->status = status;
    if (e->art.kind == ULT_WK_BRAVE_FIREBALL) {
        if (status >= 3) {   // a burst: no more flight, its own boxes from its script
            HS_LAST(a) = a->speed[0];
            a->speed[0] = a->speed[1] = 0.0F;
            hitbox_clear_all(&e->hit);
            if (status == 5) {
                a->init_life = a->life = (s32)ult_vl(w, e, "param_fireball", "burst_frame_l");
                e->art.life = (f32)a->life;
            }
        }
        xart_motion(w, e, kHsFireMotion[status][0], kHsFireMotion[status][1]);
    } else if (e->art.kind == ULT_WK_BRAVE_SPARK) {
        xart_motion(w, e, kHsSparkMotion[status][0], kHsSparkMotion[status][1]);
    } else {
        xart_motion(w, e, "regular", "game_regular");
    }
}

static s32 hs_owner_level(World *w, const Entity *owner, const char *m1, const char *m2, const char *a1, const char *a2)
{
    const UltExt *ox = ult_cext(owner);
    u64 mk = ox->motion >= 0 ? ult_motion_def(w, owner, ox->motion)->kind : 0;
    return mk == H(m2) || mk == H(a2) ? 2 : mk == H(m1) || mk == H(a1) ? 1 : 0;
}

static void hs_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    const f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    a->pending = 0;
    a->fresh = 1;
    a->no_stale = 0;
    a->power_mul = 1.0F;
    a->speed[0] = a->speed[1] = 0.0F;
    e->posture.facing = owner->posture.facing;
    e->situation = SM_AIR;
    HS_ATTACK(a) = 0;
    if (d->kind == ULT_WK_BRAVE_FIREBALL) {
        // the size is the motion the shoot plays (special_n1 / _n2 / _n3: SPECIAL_N_SHOOT picks it by the hold), the place param_special_n offset_x_ / offset_y_ of it
        const s32 lv = hs_owner_level(w, owner, "special_n2", "special_n3", "special_air_n2", "special_air_n3");
        static const char *const ox[3] = { "offset_x_s", "offset_x_m", "offset_x_l" }, *const oy[3] = { "offset_y_s", "offset_y_m", "offset_y_l" };
        static const char *const lf[3] = { "life_s", "life_m", "life_l" };
        HS_LEVEL(a) = lv;
        HS_MBOX(a) = 3;
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_n", ox[lv]), owner->posture.pos.y + (owner->situation != SM_GROUND ? ult_gravity_next_step(w, owner) : 0.0F) + ult_vl(w, owner, "param_special_n", oy[lv]), 0.0F);   // (in the air, from where Hero falls to this record: 27.46 at 927 of sp_brave_pt_n2)
        a->init_life = a->life = (s32)ult_vl(w, e, "param_fireball", lf[lv]);
        a->speed[0] = lr * ult_vl(w, e, "param_fireball", lv == 0 ? "speed_x_s" : lv == 1 ? "speed_x_m" : "init_speed_x_l");
        e->art.life = (f32)a->life;
        set_status(w, e, lv);
        return;
    }
    if (d->kind == ULT_WK_BRAVE_SPARK) {
        // the size is the fighter's status (SPECIAL_S_ATTACK1 / _ATTACK2 / _ATTACK3_APPEND); the place and facing its status work (fn_28ce0)
        const s32 st = ult_cext(owner)->status;
        const s32 lv = st == 0x1EA ? 2 : st == 0x1E8 ? 1 : 0;
        f32 gx = owner->posture.pos.x, gy = owner->posture.pos.y, glr = lr;
        (void)ult_wk_get_float(ult_ext(owner), 0x100000Bu, &gx);   // FIGHTER_BRAVE_STATUS_SPECIAL_S_WORK_FLOAT_TARGET_GENERATE_X
        (void)ult_wk_get_float(ult_ext(owner), 0x100000Cu, &gy);   // _Y
        (void)ult_wk_get_float(ult_ext(owner), 0x100000Du, &glr);  // _LR
        HS_LEVEL(a) = lv;
        e->posture.facing = glr < 0.0F ? -1 : 1;
        e->posture.pos = e->posture.pos_prev = v3(gx, gy, 0.0F);
        static const char *const lf[3] = { "life_s", "life_m", "life_l" };
        a->init_life = a->life = (s32)ult_vl(w, e, "param_spark", lf[lv]);
        e->art.life = (f32)a->life;
        set_status(w, e, lv);
        return;
    }
    // the bolt: from the fighter's place plus STATUS_SPECIAL_S_WORK_FLOAT_LIGHTNING_OFFSET_X (the lean's share) and offset_y_lightning up, falling at speed (sp_brave_pt_s2 633: 30, 85.01 over Hero at 30, 0.01)
    f32 ox = 0.0F;
    (void)ult_wk_get_float(ult_ext(owner), 0x100000Eu, &ox);
    const f32 sp = ult_vl(w, e, "param_lightning", "speed");
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + ox, owner->posture.pos.y + ult_vl(w, owner, "param_special_s", "offset_y_lightning"), 0.0F);
    HS_TOP(a) = e->posture.pos.y;
    a->speed[1] = sp;
    a->init_life = a->life = sp < 0.0F ? (s32)(ult_vl(w, e, "param_lightning", "flying_dist") * 10.0F / -sp) : 30;
    e->art.life = (f32)a->life;
    set_status(w, e, 0);
}

static void hs_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (e->art.kind == ULT_WK_BRAVE_FIREBALL) {
        if (a->status <= 2) {
            // the exec counts the life down, then the loop: the attack flag bursts it, an empty life ends it (gone in the record its life reaches 0: sp_brave_pt_n2 983); FLY_S brakes from
            // deccel_start_frame_s on
            a->life--;
            e->art.life = (f32)a->life;
            if (a->life <= 0 && !HS_ATTACK(a)) { remove_weapon(w, e); return; }
            if (a->status == 0 && a->life < (s32)ult_vl(w, e, "param_fireball", "deccel_start_frame_s")) {   // (the brake set at the life 30 acts from the step after: 1.6 to 346, 1.5467 at 347)
                const f32 v0 = ult_vl(w, e, "param_fireball", "speed_x_s"), n = ult_vl(w, e, "param_fireball", "deccel_start_frame_s");
                const f32 s = a->speed[0] < 0.0F ? -a->speed[0] : a->speed[0], b = n > 0.0F ? v0 / n : s, ns = s > b ? s - b : 0.0F;
                a->speed[0] = a->speed[0] < 0.0F ? -ns : ns;
            }
            if (a->status == 2) {
                const f32 mx = ult_vl(w, e, "param_fireball", "max_speed_x_l"), ac = ult_vl(w, e, "param_fireball", "accel_x_l");
                const f32 s = (a->speed[0] < 0.0F ? -a->speed[0] : a->speed[0]) + ac, ns = s > mx ? mx : s;
                a->speed[0] = e->posture.facing < 0 ? -ns : ns;
            }
            if (HS_ATTACK(a)) set_status(w, e, a->status + 3);   // (the burst's record: the step and the life of a flight record, then the burst: sp_brave_pt_n2 348, 1.49 on, life 28)
            return;
        }
        if (a->status == 5) {
            a->life--;
            e->art.life = (f32)a->life;
            if (a->life <= 0) { remove_weapon(w, e); return; }
            hitbox_tick_records(&e->hit);   // (the multi-hit box: rehit 6)
            return;
        }
        if (a->status_frame >= 3) remove_weapon(w, e);   // (BURST_S / _M: their three frames, the scripts' length)
        return;
    }
    a->life--;   // (the spark's and the bolt's exec, then the loop's end at 0: the spark's eight records, sp_brave_pt_s2 322 .. 329)
    e->art.life = (f32)a->life;
    if (a->life <= 0) remove_weapon(w, e);
}

static void hs_move(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    e->situation = SM_AIR;
    f32 dx = a->speed[0], dy = a->speed[1];
    if (e->art.kind == ULT_WK_BRAVE_FIREBALL && a->status >= 3 && a->status_frame == 0) dx = HS_LAST(a);   // (the burst stands one step past the record of the hit: sp_brave_pt_n2)
    e->posture.pos.x += dx;
    e->posture.pos.y += dy;
    e->kin.ch[KIN_SELF] = v3(dx, dy, 0.0F);
}

static void hs_collide(World *w, Entity *e) { (void)w, (void)e; }

static void hs_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind != ULT_WK_BRAVE_FIREBALL || a->status > 2 || !(e->art.outcome & (SM_AOUT_HIT | SM_AOUT_SHIELD))) return;
    if (a->status != 1) { HS_ATTACK(a) = 1; return; }
    const s32 me = (s32)(e - w->entities);
    for (u32 i = 0; i < w->hitlog.n; i++) {   // the Frizzle: the box that hit goes; the flag waits for the other
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->attacker != me || (ev->kind != SM_HEV_HIT && ev->kind != SM_HEV_SHIELD) || ev->hitbox < 0 || ev->hitbox > 1) continue;
        HS_MBOX(a) &= ~(1 << ev->hitbox);
        e->hit.hb[ev->hitbox].state = SM_HB_OFF;
    }
    if (!HS_MBOX(a)) HS_ATTACK(a) = 1;
}

// The Frizzle's boxes ride its two orbiting joints (fireball1, fireball2; their paths sampled from special_n2, ult_match.c kW); the rest stand on the weapon's place plus their offsets.
static bool hs_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind != ULT_WK_BRAVE_FIREBALL || a->status != 1) return false;
    const f32 lr = (f32)e->posture.facing;
    static const char *const kJ[2] = { "fireball2", "fireball1" };   // (box 0 rides 0x090520fbdf fireball2, box 1 0x099c29aa65 fireball1: the script's ATTACK lines)
    for (u32 i = 0; i < 2; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        f32 t[12];
        Vec3 p = e->posture.pos;
        if (ult_wpath_get(ult_char(w, e), H("fireball"), H(kJ[i]), H("special_n2"), a->frame, t)) p = v3(e->posture.pos.x + lr * t[2], e->posture.pos.y + t[1], -lr * t[0]);   // (the model turned to its facing: z forward, x the depth the other way)
        const bool fresh = hb->state == SM_HB_NEW;
        hb->pos_prev = fresh ? p : hb->pos;
        hb->pos = p;
        if (fresh) safepos_spawn_prev(w, e, hb);   // (its first record sweeps from Hero's rhombus centre, as the Frizz's: claim ult.w52b.spawn-pos-prev)
        hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
    }
    return true;
}

// Kazap: the fighter's SPECIAL_S_ATTACK3 asks its bolts whether the head one has come down to him (link event 0x170f3942d7: its answer, the event's 0x7ad7b88f7, sends him to
// SPECIAL_S_ATTACK3_APPEND), then sends 0x1e72e7f68e, which takes the bolts away. The head bolt's reach: 15 above the fighter's feet, its eighth record (it stood at 25 above him at 639 of
// sp_brave_pt_s and _s2, and the append began at 640 with the bolts gone; claim ult.brave.lightning-reach, one height sampled).
bool ult_brave_link_event(World *w, Entity *owner, u64 kind)
{
    bool reached = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->art.kind != ULT_WK_BRAVE_LIGHTNING || ult_art(e)->ended || world_entity(w, e->art.spawner) != owner) continue;
        if (kind == 0x1e72e7f68eull) remove_weapon(w, e);
        else if (e->posture.pos.y <= owner->posture.pos.y + 15.5F) reached = true;
    }
    return reached;
}
