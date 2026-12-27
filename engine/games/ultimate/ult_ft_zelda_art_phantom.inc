// ult_ft_zelda_art_phantom.inc — Zelda's Phantom (research/ultimate/status_interpreter.md section 33c, claims ult.zelda.phantom-*); included by ult_ft_sheik_art.inc (zp_*).
// ref: lua2cpp_zelda zelda_phantom (WEAPON_KIND_ZELDA_PHANTOM 0x71, FIGHTER_ZELDA_GENERATE_ARTICLE_PHANTOM 2): BUILD 3 (the motion build, its script game_build counts BUILD_NEXT up), ATTACK 1 (the
// motion of the step reached; the script's boxes), END 2 (the motion end), then gone. Made 15 behind the fighter by the down special (sp_zelda_art 621); a build the fighter does not hold runs its
// 120 records out and attacks at the full step.
// The attack's script (the strongest of the motion list's six) makes a capsule and a sphere over the first six frames (damage 0, at the top node: 13 in front, 8 up) and from frame 6 three spheres
// of 6.0 (damage 6, angle 46) along the right hand (HandR: 1.5, 9.0, 16.5 along the bone), the hand's path read from the model (fighter/zelda/model/phantom).
enum { ZP_ATTACK = 1, ZP_END = 2, ZP_BUILD = 3 };
#define ZP_LAND 0.5F        // (the reach of its floor test while it falls built in the air: unverified, one landing)
#define ZP_BACK_AIR 14.55F   // (cast in the air: 50.375 from 35.825, sp_zelda_air 768; one sample, claim ult.zelda.phantom-air-build)
#define ZP_BACK 15.0F        // made this far behind the fighter (sp_zelda_art 621: 51 from 36, facing -1)
#define ZP_BUILD_LEN 120
#define ZP_MIN_AGE 15        // the earliest record (after the build's start) a second press releases the attack: sp_zelda_ph_a10 (pressed at 10, the attack at 15)
#define ZP_MAX_STEPS 9       // the build steps of an untouched build: speed 2.5 + 9 x speed_charge 0.45 = 6.55 (sp_zelda_art 741)
#define ZP_MIN_STEPS 3
#define ZP_K 1.0F            // the phantom's model scale against its animation
#define ZP_CNT(a) ((a)->pkw[0])    // records in the status
#define ZP_NOMOVE(a) ((a)->pkw[1]) // the status' first record: it shows the speed and does not move
#define ZP_BONES(a) ((a)->pkw[2])  // bit i: slot i rides HandR
#define ZP_NEW(a) ((a)->pkw[3])    // slots a script has just made
#define ZP_NEXT(a) ((a)->pkw[4])   // the build script's BUILD_NEXT count (WorkModule::inc_int at its frames 0, 2, 9, 12, 14, 17, 19, 27, 29, 31, 37, 44, 49)
#define ZP_REL(a) ((a)->pkw[5])    // the owner pressed the special button again (the attack is released at the next record, from ZP_MIN_AGE on)
#define ZP_MOT(a) ((a)->pkw[6])    // the record after a release whose down special began on its own record: her second motion starts then
#define ZP_ADD(a) ((a)->pkf[0])    // AttackModule::set_power_add_status: attack_add_charge x the build steps, added to every damaging box (ult_damage.c hb_damage)

static bool zp_kind(s32 kind) { return kind == ULT_WK_ZELDA_PHANTOM; }

// the power a weapon adds to its damaging boxes (ult_damage.c hb_damage)
f32 ult_art_power_add(const Entity *e) { return e->art.kind == ULT_WK_ZELDA_PHANTOM ? ult_cart(e)->pkf[0] : 0.0F; }

// the script's WorkModule::inc_int on BUILD_NEXT (hook in ult_article_tier2.inc)
static void zp_build_next(Entity *e) { ZP_NEXT(ult_art(e))++; }

// The attack motion of the steps reached (the model's five attack motions: the damage 2, 3, 4, 5 and 6 of their scripts; claim ult.zelda.phantom-steps)
static u64 zp_attack_motion(s32 steps)
{
    static const u64 m[] = { 0xbe9ce1ee8ULL, 0xcf2adf55cULL, 0x8cc9b876fULL, 0x841938a9aULL, 0xae4e0921dULL };
    s32 k = steps <= 3 ? 0 : steps == 4 ? 1 : steps <= 6 ? 2 : steps <= 8 ? 3 : 4;   // (steps 3 / 4 / 5 and 6 / 7 and 8 / 9: sp_zelda_ph_a10, a26, a28 + b30, a40 + a46, a55)
    return m[k];
}

static void zp_motion(World *w, Entity *e, u64 motion)
{
    UltArticle *a = ult_art(e);
    u64 script = 0;
    hitbox_clear_all(&e->hit);
    ZP_BONES(a) = ZP_NEW(a) = 0;
    a->rate = 1.0F;
    a->motion = motion;
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    if (!ult_wpath_motion(ult_char(w, e), H("phantom"), motion, &script, NULL, NULL)) return;
    const UltChar *c = ult_char(w, e);
    u64 ag = ult_h40("zelda_phantom");
    ScriptId sid = 0;
    for (u32 i = 0; i < c->nascripts && !sid; i++)
        if (c->ascripts[i].agent == ag && c->ascripts[i].name == script) sid = c->ascripts[i].script;
    if (sid) {
        script_start(&e->scripts[0], sid, 1.0F, 0.0F, false);
        script_step(w, e, &e->scripts[0], 1.0F, -1.0F);
    }
}

static void zp_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing;
    ZP_CNT(a) = 0;
    ZP_NOMOVE(a) = 1;
    if (status == ZP_BUILD) {
        a->speed[0] = a->speed[1] = 0.0F;
        zp_motion(w, e, 0x5bda0f2dbULL);
    } else if (status == ZP_ATTACK) {
        s32 steps = ZP_NEXT(a) - 4;   // (BUILD_STEP: the increments reached less four, at least 3: sp_zelda_ph_a* 15 .. 72)
        steps = steps < ZP_MIN_STEPS ? ZP_MIN_STEPS : steps > ZP_MAX_STEPS ? ZP_MAX_STEPS : steps;
        a->speed[0] = lr * (ult_vl(w, e, "param_phantom", "speed") + (f32)steps * ult_vl(w, e, "param_phantom", "speed_charge"));
        a->speed[1] = 0.0F;
        a->power_mul = 1.0F;
        ZP_ADD(a) = ult_vl(w, e, "param_phantom", "attack_add_charge") * (f32)steps;
        zp_motion(w, e, zp_attack_motion(steps));
    } else {
        a->speed[0] = a->speed[1] = 0.0F;
        zp_motion(w, e, 0x928166ab1ULL);
    }
}

static void zp_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x - lr * (owner->situation == SM_GROUND ? ZP_BACK : ZP_BACK_AIR), owner->posture.pos.y, owner->posture.pos.z);   // (the depth is hers when she casts, then fixed: sp_zelda_ph_tap 341 shows z 0.1 while she is still drifting back to 0)
    e->posture.facing = owner->posture.facing;
    e->situation = owner->situation == SM_GROUND ? SM_GROUND : SM_AIR;
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    a->born = w->tick;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;   // (one use: its zero-damage first frames do not stale the damaging ones, sp_zelda_ph_a26 375)
    ZP_NEXT(a) = ZP_REL(a) = 0;
    ZP_ADD(a) = 0.0F;
    set_status(w, e, ZP_BUILD);
}

static void zp_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    if (a->status == ZP_END) { remove_weapon(w, e); return; }
    a->frame += a->rate;
    ZP_CNT(a)++;
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (a->status == ZP_BUILD && e->situation == SM_AIR) {   // built in the air: it falls with her, at her height, and stands on the floor when it meets it (sp_zelda_air 767 .. 790: y 13.987, 13.035 ... = hers, then the floor 0.01 a record before her; claim ult.zelda.phantom-air-build)
        Entity *ow = world_entity(w, e->art.spawner);
        if (ow && ow->kind == SM_KIND_FIGHTER) {   // (this record's act runs before her step: her next height is her fall's next step)
            const UltEnergy *g = &ult_ext(ow)->en[ULT_KE_GRAVITY];
            f32 ns = g->speed[1] + g->accel[1];
            f32 cap = -ult_fp(w, ow, "air_speed_y_stable");   // (1.35 for Zelda; the gravity energy of the type holds no cap of its own)
            if (ns < cap) ns = cap;
            e->posture.pos.y = e->posture.pos_prev.y = ow->posture.pos.y + ns;
            f32 fd = 0.0F;
            if (env_floor_below(w, (Vec2){ e->posture.pos.x, ow->posture.pos.y }, &fd) >= 0 && e->posture.pos.y - (ow->posture.pos.y + fd + 0.01F) < ZP_LAND) {   // (it stands on the floor a step before she does: 0.46 over it for her, 0.01 for the phantom)
                e->posture.pos.y = e->posture.pos_prev.y = ow->posture.pos.y + fd + 0.01F;
                e->situation = SM_GROUND;
            }
        }
    }
    if (a->status == ZP_BUILD) {   // (the build motion holds its last frame)
        f32 len = 0.0F;
        if (ult_wpath_motion(ult_char(w, e), H("phantom"), a->motion, NULL, NULL, &len) && a->frame > len) a->frame = len;
        // a second press of the special button releases the attack at the next record, from record 15 of the build on (sp_zelda_ph_a10 .. a55); an untouched build attacks at 120
        Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER && (ult_cext(own)->pad.trigger & 2u) && ZP_CNT(a) > 1) ZP_REL(a) = 1;   // (the pad reads the press of record t in the update that writes t + 1: the attack starts on this record)
        if ((ZP_REL(a) && ZP_CNT(a) >= ZP_MIN_AGE) || ZP_CNT(a) >= ZP_BUILD_LEN) {
            // the release plays her second motion (0x11b7bf50dd, 54 records) from its start, in the status she is in (the first press's, or a new down special's: sp_zelda_ph_b70 413)
            ZP_MOT(a) = 0;
            if (ZP_REL(a) && own && own->kind == SM_KIND_FIGHTER) {
                if (ult_ext(own)->status == UST_SPECIAL_LW) ult_change_motion(w, own, 0x11b7bf50ddULL, 0.0F, 1.0F);
                else ZP_MOT(a) = (s32)w->tick + 1;   // (a new down special starts on this record: her motion is set on the next, one frame in)
            }
            set_status(w, e, ZP_ATTACK);
            return;
        }
        return;
    }
    if (ZP_MOT(a)) {   // the release that started her status on its own record (sp_zelda_ph_b70 413)
        Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER && ult_ext(own)->status == UST_SPECIAL_LW) ult_change_motion(w, own, 0x11b7bf50ddULL, (f32)((s32)w->tick - (ZP_MOT(a) - 1)), 1.0F);
        ZP_MOT(a) = 0;
    }
    // ATTACK: the speed wears off by `brake` a record from the second
    f32 b = ult_vl(w, e, "param_phantom", "brake");
    a->speed[0] = a->speed[0] > 0.0F ? (a->speed[0] - b < 0.0F ? 0.0F : a->speed[0] - b) : (a->speed[0] + b > 0.0F ? 0.0F : a->speed[0] + b);
    f32 mlen = 120.0F;   // (the attack motion's length: 49, 59, 65, 80 and 120 frames for the five)
    if (!ult_wpath_motion(ult_char(w, e), H("phantom"), a->motion, NULL, NULL, &mlen)) mlen = 120.0F;
    if (a->frame >= mlen) set_status(w, e, ZP_END);
}

static void zp_move(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    if (ZP_NOMOVE(a)) ZP_NOMOVE(a) = 0;   // (the status' first record shows the speed and does not move)
    else if (a->status == ZP_ATTACK) e->posture.pos.x += a->speed[0];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
}

// a hit on a fighter: the phantom stops for the victim's stop (the log shows the same count on both)
static void zp_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.outcome & SM_AOUT_SHIELD) return;
    bool dmg = false;
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if ((a->rec_new[i] != 0) && e->hit.hb[i].damage > 0.0F) dmg = true;
    if (dmg) a->hitlag = t3_victim_lag(w, e);
}

// The ATTACK a script makes: which bone it rides (bit i of pkw[2]: slot i on HandR, else the "top" node)
static void zp_attack_note(Entity *e, const u32 *args, u32 nargs)
{
    UltArticle *a = ult_art(e);
    if (nargs < 11) return;
    u32 id = args[6];
    u64 bone = ((u64)(args[9] & 0xFF) << 32) | args[10];
    if (id >= SM_HITBOXES) return;
    if (bone == H("handr")) ZP_BONES(a) |= 1 << id;
    else ZP_BONES(a) &= ~(1 << id);
    ZP_NEW(a) |= 1 << id;
}

// The hitboxes' places: "top" is the phantom's place (z along its facing), HandR the bone's path over the motion (the sword's mapping: model z forward, y up, x side)
static void zp_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing;
    const UltChar *c = ult_char(w, e);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        Vec3 p1, p2;
        f32 t[12];
        if ((ZP_BONES(a) >> i & 1) && ult_wpath_get(c, H("phantom"), H("handr"), a->motion, a->frame, t)) {
            f32 o1[3] = { hb->offset.x, hb->offset.y, hb->offset.z }, o2[3] = { hb->offset2.x, hb->offset2.y, hb->offset2.z }, q1[3], q2[3];
            for (int k = 0; k < 3; k++) {
                q1[k] = ZP_K * t[k] + t[3 + 3 * k] * o1[0] + t[4 + 3 * k] * o1[1] + t[5 + 3 * k] * o1[2];
                q2[k] = ZP_K * t[k] + t[3 + 3 * k] * o2[0] + t[4 + 3 * k] * o2[1] + t[5 + 3 * k] * o2[2];
            }
            p1 = v3(e->posture.pos.x + lr * q1[2], e->posture.pos.y + q1[1], e->posture.pos.z - lr * q1[0]);
            p2 = v3(e->posture.pos.x + lr * q2[2], e->posture.pos.y + q2[1], e->posture.pos.z - lr * q2[0]);
        } else {
            p1 = v3(e->posture.pos.x + lr * hb->offset.z, e->posture.pos.y + hb->offset.y, e->posture.pos.z + lr * hb->offset.x);
            p2 = v3(e->posture.pos.x + lr * hb->offset2.z, e->posture.pos.y + hb->offset2.y, e->posture.pos.z + lr * hb->offset2.x);
        }
        if (hb->shape == SM_SHAPE_CAPSULE) {
            hb->pos = p1;
            hb->pos_prev = p2;
        } else if (hb->state == SM_HB_NEW || (ZP_NEW(a) >> i & 1)) {
            hb->pos = hb->pos_prev = p1;
            hb->state = SM_HB_NEW;
        } else {
            hb->pos_prev = hb->pos;
            hb->pos = p1;
        }
        hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
    }
    ZP_NEW(a) = 0;
}
