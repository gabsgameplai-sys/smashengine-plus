// ult_ft_sheik_art.inc — wave 17c of the weapons (research/ultimate/status_interpreter.md section 33c); included by ult_ft_rockman_art.inc (its rc_* functions call the bg_* ones below for the kinds
// bg_kind() names).

// --- Sheik's Burst Grenade (claims ult.sheik.burstgrenade*; sp_sheik_art 481 .. 571) -------------------------------------------------------------------------------------------------------------
// ref: ITEM_KIND_EXPLOSIONBOMB (0x82), the game's native item code (no lua or script drives it; the values below are the trace's and the fighter's vl.prc group param_explosionbomb):
// HAVED (2): carried on the fighter's HaveR joint by generate_article_have_item(FIGHTER_SHEIK_GENERATE_ARTICLE_EXPLOSIONBOMB 4), let go by the status code's item!(7, throw_angle, throw_speed, ...)
// THROWN (5): a sphere of 0.9 (damage 1, angle 57), gravity `gravity` and the sideways speed wearing off 0.005 a record; the floor 1.5 under it turns it to
// BURST (7): the hop (wire_speed_x, wire_speed_y, wire_gravity; ignition_frame - 1 records of the motion 0x9ea461f0c), a hidden fall (the explosion motion with its two pulling spheres), the bounce
// on the floor (wire_bound_mul_y), it stands at motion frame 18 and bursts at frame 21 (a sphere of 12, damage 13, and two pulling ones), gone at frame 25
enum { BG_HAVED = 2, BG_THROWN = 5, BG_BURST = 7 };
enum { BG_HOP = 0, BG_HIDE = 1, BG_FALL = 2 };
#define BG_PH(a) ((a)->pkw[0])       // BURST's phase
#define BG_BOUNCE(a) ((a)->pkw[1])   // the floor was touched on the last record (the bounce comes with the next one)
#define BG_HITHOP(a) ((a)->pkw[3])   // THROWN: a fighter was hit; the hop comes with the first move after the stop
#define BG_FUSE(a) ((a)->pkw[4])     // THROWN: records since the throw (the fuse counts through the grenade's own stop; its motion frame does not)
#define BG_STOP(a) ((a)->pkw[2])     // the speed is zeroed after this record's move

#include "ult_ft_zelda_art_phantom.inc"   // (Zelda's Phantom, zp_*)
static bool bg_kind(s32 kind) { return kind == ULT_WK_SHEIK_BURSTGRENADE; }

// The held place in the HaveR joint frame (claim ult.sheik.burstgrenade-hand: fitted to the ten held records of sp_sheik_art to 6e-6, z included)
static const f32 kBgHand[3] = { 0.15F, 0.0F, 0.2F };

static bool bg_hand(World *w, Entity *owner, Vec3 *out)
{
    Mat43 m[SM_MAX_BONES];
    u32 n = ult_pose_world(w, owner, m);
    s16 b = ult_bone_find(ult_char(w, owner), H("haver"));
    if (b < 0 || (u32)b >= n) return false;
    *out = mat43_apply(&m[b], v3(kBgHand[0], kBgHand[1], kBgHand[2]));
    return true;
}

static void bg_box(Entity *e, u32 slot, f32 radius, f32 damage, s32 angle, f32 bkb, f32 wkb, f32 hitlag, const char *attr, u32 flags)
{
    UltArticle *a = ult_art(e);
    hitbox_activate(&e->hit, slot, 0);
    Hitbox *hb = &e->hit.hb[slot];
    hb->bone = ULT_BONE_TOP;
    hb->damage = damage, hb->angle = angle, hb->kbg = 100.0F, hb->bkb = bkb, hb->wkb = wkb, hb->radius = radius;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = hitlag, hb->sdi_mul = 1.0F;
    hb->flags = flags;
    hb->move = -1;
    hb->instance = 0;
    a->hb_attr[slot] = H(attr);
}

static void bg_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    a->frame = 0.0F;
    hitbox_clear_all(&e->hit);
    if (status == BG_HAVED) {
        a->motion = 0x4d27eea40ULL;
    } else if (status == BG_THROWN) {
        a->motion = 0xa55434783ULL;
        bg_box(e, 0, 0.9F, 1.0F, 57, 20.0F, 0.0F, 1.0F, "collision_attr_normal", SM_HBF_GROUND | SM_HBF_AIR);
        a->no_stale = 1;
        BG_FUSE(a) = 0;
        BG_HITHOP(a) = 0;
        e->situation = SM_AIR;
    } else {
        // ref: the hop off the floor: wire_speed_x sideways against the way it was thrown, wire_speed_y up
        f32 sx = e->posture.facing < 0 ? 1.0F : -1.0F;   // (against the way it was thrown: the facing of the throw, not a speed a hit has turned)
        a->motion = 0x9ea461f0cULL;
        a->speed[0] = sx * ult_vl(w, e, "param_explosionbomb", "wire_speed_x");
        a->speed[1] = ult_vl(w, e, "param_explosionbomb", "wire_speed_y");
        BG_PH(a) = BG_HOP;
        BG_BOUNCE(a) = 0;
        BG_STOP(a) = 0;
    }
}

static void bg_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    // ref: ArticleModule::generate_article_have_item: made in the hand; the record of the generate shows it at the fighter (sp_sheik_art 481: 0.0094 behind and 10.02 over his place)
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 0.0094F, owner->posture.pos.y + 10.0206F, 0.0F);
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    a->born = w->tick;
    e->posture.facing = -owner->posture.facing;   // (the held item shows the other facing)
    e->situation = SM_AIR;
    set_status(w, e, BG_HAVED);
}

// ref: item!(MA_MSC_ITEM_THROW 7, throw_angle, throw_speed, power, ...): the held grenade leaves the hand at the angle and speed (sp_sheik_art 492: (-1.4772, 0.2605) = 1.5 at 10 degrees)
void ult_item_throw_angle(World *w, Entity *owner, f32 angle, f32 speed)
{
    Entity *e = ult_item_held(w, owner);
    if (!e || !bg_kind(e->art.kind)) return;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing, sn, cs;
    ult_sincos(angle * (ULT_PI / 180.0F), &sn, &cs);
    Vec3 p;
    if (bg_hand(w, owner, &p)) {   // (the first thrown record sweeps from the place it was held at on the record before: sp_sheik_art 492 pos_prev (35.4515, 8.4379), pos (31.6548, 13.377); sp_sheik_bomb_hit 344 hits Fox by that sweep; claim ult.sheik.grenade-throw-sweep)
        e->posture.pos_prev = e->posture.pos;
        e->posture.pos = v3(p.x, p.y, 0.0F);
    }
    e->posture.facing = owner->posture.facing;
    a->speed[0] = lr * speed * cs;
    a->speed[1] = speed * sn;
    a->fresh = 1;
    a->notest = 1;   // (the record of the throw is not tested: Fox is hit on the next, sp_sheik_bomb_hit 345 against 344)
    a->born = w->tick;
    set_status(w, e, BG_THROWN);
    ult_ext(owner)->holds_item = 0;
}

static f32 bg_toward_zero(f32 v, f32 d) { return v > 0.0F ? (v - d < 0.0F ? 0.0F : v - d) : v < 0.0F ? (v + d > 0.0F ? 0.0F : v + d) : 0.0F; }

// The thrown grenade's fuse: its motion counts on (also through its own hit stop) and it ignites at ignition_frame - 1 (BURST's hop starts there, the record showing frame 0 and the hop speeds);
// sp_sheik_bomb_hit 371: 27 records after the throw in the air, five of them in the stop. True when it ignited this record.
static bool bg_fuse(World *w, Entity *e, bool stopped)
{
    UltArticle *a = ult_art(e);
    if (!stopped) a->frame += a->rate;
    BG_FUSE(a)++;
    return false;
}

static void bg_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == BG_HAVED) {
        a->frame += a->rate;
        Entity *own = world_entity(w, e->art.spawner);
        Vec3 p;
        if (own && bg_hand(w, own, &p)) e->posture.pos = p;
        return;
    }
    if (a->status == BG_THROWN) {
        if (bg_fuse(w, e, false)) return;
        a->speed[0] = bg_toward_zero(a->speed[0], 0.005F);
        a->speed[1] -= ult_vl(w, e, "param_explosionbomb", "gravity");
        return;
    }
    // BURST
    f32 g = ult_vl(w, e, "param_explosionbomb", "wire_gravity");
    if (BG_PH(a) == BG_HOP) {
        a->frame += a->rate;
        a->speed[0] = bg_toward_zero(a->speed[0], 0.005F);
        a->speed[1] -= g;
        return;
    }
    if (BG_PH(a) == BG_HIDE) {   // the explosion motion starts (its record shows frame 0) with the two pulling spheres; the fall goes on
        BG_PH(a) = BG_FALL;
        a->motion = 0x444e33ba2ULL;
        a->frame = 0.0F;
        bg_box(e, 0, 13.0F, 0.0F, 140, 0.0F, 20.0F, 0.0F, "collision_attr_normal", SM_HBF_GROUND | SM_HBF_AIR);
        bg_box(e, 1, 24.0F, 0.0F, 140, 0.0F, 25.0F, 0.0F, "collision_attr_normal", SM_HBF_GROUND | SM_HBF_AIR);
    } else {
        a->frame += a->rate;
    }
    if (BG_BOUNCE(a)) {   // the floor was touched on the last record: the fall turns round at wire_bound_mul_y, and the record does not move
        BG_BOUNCE(a) = 0;
        a->speed[1] = -ult_vl(w, e, "param_explosionbomb", "wire_bound_mul_y") * (a->speed[1] - g);
        BG_STOP(a) = -1;
    } else if (!BG_STOP(a)) {
        a->speed[1] -= g;
    }
    if (a->frame >= 25.0F) { remove_weapon(w, e); return; }
    if (a->frame == 18.0F) { hitbox_clear_all(&e->hit); BG_STOP(a) = 1; }   // (it stands: the pulling spheres are over)
    if (a->frame == 21.0F) {   // the burst
        bg_box(e, 0, 12.0F, 13.0F, 40, 35.0F, 0.0F, 1.2F, "collision_attr_fire", SM_HBF_GROUND | SM_HBF_AIR);
        bg_box(e, 1, 24.0F, 0.0F, 361, 0.0F, 40.0F, 0.0F, "collision_attr_normal", SM_HBF_GROUND);
        bg_box(e, 2, 24.0F, 0.0F, 361, 0.0F, 30.0F, 0.0F, "collision_attr_normal", SM_HBF_AIR);
    }
}

static void bg_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == BG_HAVED) return;
    if (a->status == BG_THROWN) {
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        if (BG_HITHOP(a) && a->hitlag <= 0) {   // after the stop it moves once more, then bounces off the fighter: the sideways speed turns round at hop_spped_mul_x, up at hop_spped_y (sp_sheik_bomb_hit 351: 0.1467 = 0.1 x 1.4672, 0.7; claim ult.sheik.grenade-hit-hop)
            a->speed[0] = -ult_vl(w, e, "param_explosionbomb", "hop_spped_mul_x") * a->speed[0];
            a->speed[1] = ult_vl(w, e, "param_explosionbomb", "hop_spped_y");
            BG_HITHOP(a) = 0;
        }
        // the floor: the item's shape sits 1.5 over the line (0.0103 over the stage's); touching it turns the throw into the hop on the same record, the place unclipped
        f32 fd = 0.0F;
        if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0 && e->posture.pos.y <= e->posture.pos_prev.y + fd + 0.0102595F + 1.5F) set_status(w, e, BG_BURST);
        else if ((f32)BG_FUSE(a) >= ult_vl(w, e, "param_explosionbomb", "ignition_frame") - 1.0F) set_status(w, e, BG_BURST);   // (the fuse is out: ignites after the step, in the air as well)
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (BG_STOP(a) < 0) {   // (the bounce record: the speed turned, the place stays)
        BG_STOP(a) = 0;
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        return;
    }
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    if (BG_PH(a) == BG_HOP) {
        if (a->frame >= ult_vl(w, e, "param_explosionbomb", "ignition_frame") - 1.0F) {   // the hop is over: hidden, the sideways speed gone, the fall goes on
            BG_PH(a) = BG_HIDE;
            a->motion = 0x65f5f0dd6ULL;
            a->frame = 0.0F;
            a->visible = 0;
            a->speed[0] = 0.0F;
        }
    } else {
        f32 fd = 0.0F;
        if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
            f32 rest = e->posture.pos_prev.y + fd + 0.0102595F + 0.7F;
            if (e->posture.pos.y <= rest) { e->posture.pos.y = rest; BG_BOUNCE(a) = 1; }
        }
        if (BG_STOP(a) > 0) { a->speed[0] = a->speed[1] = 0.0F; BG_STOP(a) = 1; }
    }
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void bg_collide(World *w, Entity *e) { (void)w; (void)e; }
// a hit on a fighter (sp_sheik_bomb_hit 345): the grenade stops for the victim's stop (items.hitlag 5 against Fox's 5), shields excepted
static void bg_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.outcome & SM_AOUT_SHIELD) return;
    bool dmg = false;
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if ((a->rec_new[i] != 0) && e->hit.hb[i].damage > 0.0F) dmg = true;
    if (dmg) { a->hitlag = t3_victim_lag(w, e); if (a->status == BG_THROWN) BG_HITHOP(a) = 1; }
}
