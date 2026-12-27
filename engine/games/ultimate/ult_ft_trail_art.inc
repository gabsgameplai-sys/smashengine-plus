// ult_ft_trail_art.inc — Sora's Thunder and Blizzard (research/ultimate/status_interpreter.md section 51a). Included by ult_article.c after ult_ft_reflet_art.inc.
//
// Read off sp_trail_magic3 / sp_trail_blizz_hit / sp_trail_thunder_hit (claims ult.trail.thunder-*, ult.trail.ice-*, ult.trail.param-row; fitted, no lifted lua):
//  - Thunder (SPECIAL_N3, game_specialn3 makes the cloud three times, 14 frames apart, with FIGHTER_TRAIL_STATUS_SPECIAL_N3_INT_THUNDER_NUM 0, 1, 2): the cloud (WEAPON_KIND_TRAIL_CLOUD 0x260) is made
//    param_special_n row 2's offsets ahead of and over him ((30, 50), (47.5, 60), (65, 70)), shows its "start" motion's frame all through (no hitbox), and makes the bolt (0x261) in the same record at its place.
//    The bolt waits param_thunder generate_frame (3) records, then FALLs at param_thunder speed (-3.8) with game_fall's boxes (3.6 big, 5.2; fall_last for the third bolt, fall_air / fall_last_air from the air); its
//    rhombus (map_collision_thunder, 1.2) lands it on the floor (pos = floor + 1.2, LANDING in the record of the touch, the boxes gone) or, with no floor, after param_thunder length (90) of fall END (the motion goes on).
//    LANDING / END last detach_frame + 1 (21) records, then the bolt and its cloud are gone together.
//  - Blizzard (SPECIAL_N2, game_specialn2 makes eight shards 2 frames apart; FLOAT_ANGLE 4, 16, -8, 24, -2, 12, -14 and 0 degrees, FLAG_LAST_SHOOT for the last): a shard (WEAPON_KIND_TRAIL_ICE 0x262) is made
//    param_special_n row 1's ice_offset (7.6, 6.8) ahead of and over him, flies at param_ice speed (3.6) along the angle (up from the facing), braking param_ice brake (0.18) a record down to stable_speed (0.2),
//    from the record after its making; game_fly's boxes (2.0 / 1.6) and its notify_event_msc_cmd (frame 13; fly_last: 15) remove it; a floor under its rhombus (1.4) snaps it and removes it one record on; a hit removes it
//    in the record of the hit.
#define TRL_START_MOTION 0x7fb997a80ULL   // the bolt's motion before its first (the probe shows it for the fighters' first record too)

static bool trl_cloud_kind(s32 kind) { return kind == ULT_WK_TRAIL_CLOUD; }
static bool trl_bolt_kind(s32 kind) { return kind == ULT_WK_TRAIL_THUNDER; }
static bool trl_ice_kind(s32 kind) { return kind == ULT_WK_TRAIL_ICE; }
static bool trl_kind(s32 kind) { return kind >= ULT_WK_TRAIL_CLOUD && kind <= ULT_WK_TRAIL_ICE; }

static bool t3_floor(World *w, const Entity *e, f32 r, f32 *y);   // (ult_article_tier3.inc)

static u32 trl_const(const char *name)
{
    bool ok = false;
    u32 v = ult_lua_cval(name, &ok);
    return ok ? v : 0xFFFFFFFFu;
}

// The article ids the fighter's script asks for: the lua constants for the cloud and the ice, a private one for the bolt (made by the cloud)
static const UltWeaponDef *trl_def(s32 article_id)
{
    if (article_id == ULT_TRAIL_ARTICLE_BOLT) return &kWeaponsTrail[1];
    if ((u32)article_id == trl_const("FIGHTER_TRAIL_GENERATE_ARTICLE_CLOUD")) return &kWeaponsTrail[0];
    if ((u32)article_id == trl_const("FIGHTER_TRAIL_GENERATE_ARTICLE_ICE")) return &kWeaponsTrail[2];
    return NULL;
}

// The row of param_special_n a Sora status reads: the spell he casts (the work int MAGIC_KIND: Fire 0, Blizzard 1, Thunder 2). set_customize_no's cell, held for the status (claim ult.trail.param-row)
void ult_trail_status_row(World *w, Entity *e, s32 status)
{
    if (status < 482 || status > 490 || strcmp(ult_char(w, e)->base.name, "trail")) return;
    s32 m = 0;
    (void)ult_wk_get_int(ult_ext(e), 0x100000BFu, &m);
    if (m < 0 || m > 3) m = 0;
    UltExt *x = ult_ext(e);
    x->cust_no = (u8)((x->cust_no & ~3u) | (u32)m);
}

// The place the owner moves to this tick (the script runs before his step): his speeds and the gravity's accel of this tick (sp_trail_airmagic 532: 17.429 against the speeds' 17.490)
static void trl_next_step(World *w, const Entity *owner, f32 pf[2])
{
    pf[0] = pf[1] = 0.0F;
    ult_sum_speed(owner, pf);
    const UltExt *x = ult_cext(owner);
    if ((x->en_on >> ULT_KE_GRAVITY) & 1) {
        f32 v = x->en[ULT_KE_GRAVITY].speed[1], a = ult_fp(w, owner, "air_accel_y") * x->grav_coef, st = -ult_fp(w, owner, "air_speed_y_stable") * x->grav_coef;
        f32 nv = v - a < st && v > st ? st : v - a;
        if (v > st) pf[1] += nv - v;
    }
}

// The floor under the bolt's centre of the record before (the nearest floor line at or under it); the platforms it falls through for the first param_thunder through_length units are not floors
// (sp_trail_thun_bf: from y 74 over Battlefield's top platform (47.2) it lands on the floor; from 94 it lands on the side platform (24.1) it meets after 70; claim ult.trail.thunder-through)
static bool trl_bolt_floor(World *w, const Entity *e, f32 r, bool skip_pass, f32 *y)
{
    if (!world_stage(w)) return false;
    Stage st = world_stage_view(w);
    f32 px = e->posture.pos.x, best = -1.0e30F;
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        for (s32 sg = 0; sg < stage_line_nsegs(&st, l); sg++) {
            if (skip_pass && (stage_line_flags(&st, l, sg) & SM_SURF_PASS)) continue;
            Vec2 a = stage_line_vert(&st, l, sg), b = stage_line_vert(&st, l, sg + 1);
            f32 lo = a.x < b.x ? a.x : b.x, hi = a.x < b.x ? b.x : a.x;
            if (px < lo || px > hi || hi == lo) continue;
            f32 fy = a.y + (b.y - a.y) * (px - a.x) / (b.x - a.x) + 0.01F;
            if (fy <= e->posture.pos_prev.y + 0.01F && fy > best) best = fy;
        }
    }
    if (best < -1.0e29F || !(e->posture.pos.y - r < best - 0.0005F)) return false;
    *y = best + r;
    return true;
}

static Entity *trl_make_cloud_pending;   // the cloud that is making its bolt (the bolt takes its place)

static void trl_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    e->situation = SM_AIR;
    s32 n = 0;
    (void)ult_wk_get_int(ult_cext(owner), trl_const("FIGHTER_TRAIL_STATUS_SPECIAL_N3_INT_THUNDER_NUM"), &n);
    if (n < 0 || n > 2) n = 0;
    if (d->kind == ULT_WK_TRAIL_CLOUD) {
        // (the ground set and the air set of param_special_n row 2's unnamed offsets: sp_trail_airmagic 532, the cloud at (15, 50) of him; the script runs before his step, so his place is the one he moves to)
        static const char *const kx[2][3] = { { "0x0fc08a8b55", "0x0f2bbd3056", "0x0fc47f5b68" }, { "0x13bab01881", "0x13c6d13d5a", "0x135bdedc2c" } },
                               *const ky[2][3] = { { "0x0fb78dbbc3", "0x0f5cba00c0", "0x0fb3786bfe" }, { "0x1387d03131", "0x13fbb114ea", "0x1366bef59c" } };
        s32 set = a->air;   // (the set and the place are the first cloud's for the other two, even if he has landed by then: sp_trail_airmagic 560)
        f32 pf[2] = { 0.0F, 0.0F };
        if (a->air) trl_next_step(w, owner, pf);
        a->pkf[0] = owner->posture.pos.x + pf[0];   // (the place of the first cloud's making: the next two are offset from it, he falls on, sp_trail_airmagic 546 / 560)
        a->pkf[1] = owner->posture.pos.y + pf[1];
        if (n > 0) {
            const Entity *pc = NULL;
            for (s32 i = 0; i < w->nentities; i++) {
                const Entity *o = &w->entities[i];
                if (o != e && o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && o->art.kind == ULT_WK_TRAIL_CLOUD && world_entity(w, o->art.spawner) == owner && !ult_cart(o)->ended && (!pc || o->art.id > pc->art.id)) pc = o;
            }
            if (pc) a->pkf[0] = ult_cart(pc)->pkf[0], a->pkf[1] = ult_cart(pc)->pkf[1], set = ult_cart(pc)->pkw[1];
        }
        a->pkw[1] = set;
        f32 ox = ult_vl_at(w, owner, "param_special_n", 2, kx[set][n]), oy = ult_vl_at(w, owner, "param_special_n", 2, ky[set][n]);
        a->pkf[2] = ox;   // (the first cloud is put where he stands once he has stepped this tick: trl_move)
        a->pkf[3] = oy;
        a->pkw[2] = n > 0;
        e->posture.pos = e->posture.pos_prev = v3(a->pkf[0] + lr * ox, a->pkf[1] + oy, owner->posture.pos.z);
        a->motion = H("start");
        set_status(w, e, 0);
        trl_make_cloud_pending = e;
        Entity *b = ult_article_generate(w, owner, ULT_TRAIL_ARTICLE_BOLT);
        trl_make_cloud_pending = NULL;
        a->pkw[0] = b ? b->art.id : -1;
        return;
    }
    if (d->kind == ULT_WK_TRAIL_THUNDER) {
        const Entity *c = trl_make_cloud_pending;
        if (!c) { a->ended = 1; return; }
        e->posture.pos = e->posture.pos_prev = c->posture.pos;
        a->pkw[0] = c->art.id;
        a->pkw[1] = (n == 2) | (a->air ? 2 : 0);
        a->pkw[2] = -1;
        a->speed[0] = a->speed[1] = 0.0F;
        a->motion = TRL_START_MOTION;
        set_status(w, e, ULT_WS_TH_START);
        return;
    }
    // a shard of Blizzard
    f32 ox = ult_vl_at(w, owner, "param_special_n", 1, "ice_offset_x"), oy = ult_vl_at(w, owner, "param_special_n", 1, "ice_offset_y");
    f32 pf[2] = { 0.0F, 0.0F };
    if (a->air) trl_next_step(w, owner, pf);
    a->pkf[3] = ox;   // (and the shard: trl_move puts it at his place once he has stepped)
    a->pkf[4] = oy;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + pf[0] + lr * ox, owner->posture.pos.y + pf[1] + oy, owner->posture.pos.z);
    f32 ang = 0.0F;
    bool last = false;
    (void)ult_wk_get_float(ult_cext(owner), trl_const("FIGHTER_TRAIL_STATUS_SPECIAL_N2_FLOAT_ANGLE"), &ang);
    (void)ult_wk_get_flag(ult_cext(owner), trl_const("FIGHTER_TRAIL_STATUS_SPECIAL_N2_FLAG_LAST_SHOOT"), &last);
    f32 sn, cs;
    ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
    a->pkf[0] = lr * cs;   // the heading
    a->pkf[1] = sn;
    a->pkf[2] = ult_vl(w, owner, "param_ice", "speed");
    a->speed[0] = a->pkf[0] * a->pkf[2];
    a->speed[1] = a->pkf[1] * a->pkf[2];
    a->pkw[0] = last;
    a->pkw[3] = 0;
    set_status(w, e, 0);
}

static void trl_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (trl_cloud_kind(e->art.kind)) return;   // (its motion "start" was set in the making)
    if (trl_ice_kind(e->art.kind)) {
        xart_motion(w, e, a->pkw[0] ? "fly_last" : "fly", a->pkw[0] ? "game_flylast" : "game_fly");
        return;
    }
    // the bolt
    switch (status) {
    case ULT_WS_TH_START:
        break;
    case ULT_WS_TH_FALL: {
        static const char *const mo[4] = { "fall", "fall_last", "fall_air", "fall_last_air" }, *const sc[4] = { "game_fall", "game_falllast", "game_fallair", "game_falllastair" };
        xart_motion(w, e, mo[a->pkw[1] & 3], sc[a->pkw[1] & 3]);
        a->speed[1] = ult_vl(w, e, "param_thunder", "speed");
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        a->pkw[2] = (s32)w->tick;   // (it falls from the record after)
        break;
    }
    case ULT_WS_TH_LANDING:
        hitbox_clear_all(&e->hit);
        a->speed[0] = a->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        e->situation = SM_GROUND;
        xart_motion(w, e, "landing", "game_landing");
        a->pkw[4] = (s32)ult_vl(w, e, "param_thunder", "detach_frame") + 1;   // (counted down in act; not the exported life)
        break;
    default:   // END: no floor in the whole length; the motion goes on
        hitbox_clear_all(&e->hit);
        a->speed[0] = a->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        a->pkw[4] = (s32)ult_vl(w, e, "param_thunder", "detach_frame") + 1;   // (counted down in act; not the exported life)
        break;
    }
}

static Entity *trl_find(World *w, s32 kind, s32 id)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && o->art.kind == kind && o->art.id == id && !ult_cart(o)->ended) return o;
    }
    return NULL;
}

static void trl_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    f32 was = a->frame;
    if (trl_cloud_kind(e->art.kind)) {
        a->frame += 1.0F;
        if (!trl_find(w, ULT_WK_TRAIL_THUNDER, a->pkw[0])) remove_weapon(w, e);   // (it goes with its bolt)
        return;
    }
    if (trl_ice_kind(e->art.kind)) {
        if (a->pkw[3]) { remove_weapon(w, e); return; }   // (the floor was touched in the record before)
        a->frame += a->rate;
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    a->frame += 1.0F;
    if (a->status == ULT_WS_TH_START) {
        if (a->frame >= (f32)(s32)ult_vl(w, e, "param_thunder", "generate_frame")) set_status(w, e, ULT_WS_TH_FALL);
        return;
    }
    if (a->status == ULT_WS_TH_FALL) {
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (--a->pkw[4] <= 0) {
        Entity *c = trl_find(w, ULT_WK_TRAIL_CLOUD, a->pkw[0]);
        if (c) remove_weapon(w, c);
        remove_weapon(w, e);
        return;
    }
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static void trl_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) {
        // ref: sp_trail_airmagic 532 / 779: an article is put at its owner's place of the record, after the owner's step of the tick (the script that makes it may change his kinetic energies in the same tick)
        const Entity *o = world_entity(w, e->art.spawner);
        f32 lr = (f32)e->posture.facing;
        if (o && trl_cloud_kind(e->art.kind) && !a->pkw[2]) {
            a->pkf[0] = o->posture.pos.x, a->pkf[1] = o->posture.pos.y;
            e->posture.pos = e->posture.pos_prev = v3(a->pkf[0] + lr * a->pkf[2], a->pkf[1] + a->pkf[3], e->posture.pos.z);
        } else if (o && trl_ice_kind(e->art.kind)) {
            e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + lr * a->pkf[3], o->posture.pos.y + a->pkf[4], e->posture.pos.z);
        } else if (trl_bolt_kind(e->art.kind)) {
            const Entity *c = trl_find(w, ULT_WK_TRAIL_CLOUD, a->pkw[0]);
            if (c) e->posture.pos = e->posture.pos_prev = c->posture.pos;
        }
        return;
    }
    if (trl_cloud_kind(e->art.kind)) return;
    f32 y = 0.0F;
    if (trl_ice_kind(e->art.kind)) {
        f32 brake = ult_vl(w, e, "param_ice", "brake"), stable = ult_vl(w, e, "param_ice", "stable_speed");
        a->pkf[2] -= brake;
        if (a->pkf[2] < stable) a->pkf[2] = stable;
        a->speed[0] = a->pkf[0] * a->pkf[2];
        a->speed[1] = a->pkf[1] * a->pkf[2];
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        if (t3_floor(w, e, ult_vl(w, e, "map_collision_ice", "up"), &y)) { e->posture.pos.y = y; remove_weapon(w, e); }   // (shown on the record of the touch, gone from the next: sp_trail_magic3 658)
        return;
    }
    if (a->status != ULT_WS_TH_FALL || a->pkw[2] == (s32)w->tick) return;
    f32 sp = ult_vl(w, e, "param_thunder", "speed");
    e->posture.pos.y += sp;
    a->pkf[0] += sm_absf(sp);   // the length fallen
    a->speed[1] = sp;
    e->kin.ch[KIN_SELF] = v3(0.0F, sp, 0.0F);
    if (trl_bolt_floor(w, e, ult_vl(w, e, "map_collision_thunder", "up"), a->pkf[0] < ult_vl(w, e, "param_thunder", "through_length"), &y)) {
        e->posture.pos.y = y;
        set_status(w, e, ULT_WS_TH_LANDING);
    } else if (a->pkf[0] >= ult_vl(w, e, "param_thunder", "length")) {
        set_status(w, e, ULT_WS_TH_END);
    }
}

static void trl_collide(World *w, Entity *e)
{
    (void)w;
    (void)e;
}

// A shard that hits is gone in the record of the hit
static void trl_hit(World *w, Entity *e)
{
    (void)w;
    if (trl_ice_kind(e->art.kind)) ult_art(e)->ended = 1;
}

// game_fly's notify_event_msc_cmd (0x199c462b5d) takes the shard away (its frame 13, the last shard's 15)
static bool trl_script_op(World *w, Entity *e, u32 op, u32 name, const u32 *args, u32 nargs, u32 *ret)
{
    if (trl_ice_kind(e->art.kind) && op == ULT_SOP_FIGHTER && name == crc("notify_event_msc_cmd!") && ult_arg_word(args, nargs, 1) == 0x9c462b5du) {
        remove_weapon(w, e);
        *ret = SM_SOP_NEXT;
        return true;
    }
    return false;
}
