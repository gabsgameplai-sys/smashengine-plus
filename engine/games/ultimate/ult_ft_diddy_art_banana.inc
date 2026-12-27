// ult_ft_diddy_art_banana.inc — Diddy Kong's Banana Peel (PB-U-DIDDY; included by ult_article_tier4.inc). Claims ult.diddy.banana-*.
//
// ref: Diddy's game_speciallw (lua2cpp_diddy): frame 3 ArticleModule::generate_article(FIGHTER_DIDDY_GENERATE_ARTICLE_ITEM_BANANA 9), frame 14 FLAG_ITEM_THROW, frame 20
//      ArticleModule::shoot(ITEM_BANANA); param_special_lw (special_lw_throw_ang 105, special_lw_throw_spd_x 2.2, special_lw_banana_num_max 1); the item's own animcmd
//      (item/banana/script/animcmd/body/game.lc: game_Throw / game_SpecialLwThrow, two spheres of 3 at the item, damage 0, angle 361, bkb 50, one for a victim on the floor and
//      one for a victim in the air; game_SetSlipCallback, two spheres of 3 at y -3, collision_attr_slip, the floor's fighters' bodies and legs only). The item's code is native
//      (lua2cpp_item holds only its status table) and not read: the numbers below are the traces' (sp_diddy_banana_place / _trip / _own / _throw).
//
// ITEM_KIND_BANANA (0x41; the common item, the probe's "banana"): HAVE 2 in the hand, THROW 5 in flight, LIE 4 on the floor, LOST 6 (one record, then gone).
//   - made in the hand at the generate (the HaveR joint's x and y a step of his speed ahead, z 0, on that record), then there every record (claim ult.diddy.banana-hold);
//   - the shoot lets it go 8.8971 behind and 20.1201 up of him at 0.85 x special_lw_throw_spd_x (x special_lw_smash_throw_spd_mul for a flicked stick: 2.5806) along special_lw_throw_ang
//     (105 degrees from the facing: back over his head),
//     facing as he does; a picked-up banana leaves by the throw's offset (ult_item_throw) at the throw's own speed (claim ult.diddy.banana-throw);
//   - the flight: the speed first (x worn 0.005 toward 0, y down 0.074 to at most 2.2 a tick), then the move; its boxes hit for 1 + 1.7 |v| (the move's speed; x 1.2 in 1v1:
//     5.7346 at |v| 2.2229, 6.2206 at 2.4612), the floor's victim trips into SLIP_DAMAGE (claim ult.diddy.banana-hit);
//   - a hit sends it back at 0.2 + 0.03 |vx| against the way it came and up at 1.9 + 0.03 vy, flying on with its boxes (claim ult.diddy.banana-rebound);
//   - the floor 3.9 under its centre lays it down (LIE, motion landing to frame 10): from the next record its two slip boxes at 3 under it trip a standing fighter that touches
//     them (SLIP, no damage, no event: ult.hit.slip-attr), never Diddy himself (sp_diddy_banana_own: he walks across it); one that trips somebody is LOST (sys_erace_smoke on it,
//     se_item_item_vanish) and gone the record after (claim ult.diddy.banana-lie);
//   - under the blast zone's floor it is LOST the same way, and so is one that has lain 500 frames (claim ult.diddy.banana-life);
//   - one banana per Diddy (special_lw_banana_num_max 1): the generate makes nothing while his banana is out (sp_diddy_banana_place 480).
#define BN_RADIUS 3.9F                 // its floor contact: 3.9 over the line (3.9103 over a floor at 0.0002595 + the 0.01 skin)
#define BN_STEPX(a) ((a)->pkf[0])      // the speed of this update's move (the hit's power and the rebound read it)
#define BN_STEPY(a) ((a)->pkf[1])
#define BN_HOLDK(a) ((a)->pkw[0])      // the records held (the have motion's frame alternates 0, 1)
#define BN_LOSTSE(a) ((a)->pkw[1])     // the vanish sound is due on the next record (the one it is gone in)
#define BN_TRIPPED(a) ((a)->pkw[2])    // it tripped somebody: LOST on the next record
enum { BN_HAVE = 2, BN_LIE = 4, BN_THROW = 5, BN_LOST = 6 };
static const u64 kBnHave = 0x4d27eea40ULL, kBnSpin = 0x103f7de3a7ULL, kBnThrow = 0x54f934137ULL, kBnLanding = 0x7ef3ace15ULL, kBnLost = 0x4404584aaULL;   // (have, the toss's motion, throw, landing, lost)

static bool bn_kind(s32 kind) { return kind == ULT_WK_DIDDY_BANANA; }

// the flight's two boxes (game_Throw): 0 for a victim on the floor (it trips: the trip rate 1 of the sim's rule, SLIP_DAMAGE), 1 for one in the air
static void bn_fly_boxes(Entity *e)
{
    UltArticle *a = ult_art(e);
    hitbox_clear_all(&e->hit);
    for (u32 i = 0; i < 2; i++) {
        hitbox_activate(&e->hit, i, 0);
        Hitbox *hb = &e->hit.hb[i];
        hb->bone = ULT_BONE_TOP;
        hb->damage = 1.0F, hb->angle = 361, hb->kbg = 0.0F, hb->bkb = 50.0F, hb->wkb = 0.0F, hb->radius = 3.0F;
        hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
        hb->shape = SM_SHAPE_SPHERE;
        hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;
        hb->flags = i == 0 ? SM_HBF_GROUND : SM_HBF_AIR;
        hb->trip = i == 0 ? 1.0F : 0.0F;
        hb->move = -1;
        hb->instance = 0;
        a->hb_attr[i] = H(i == 0 ? "collision_attr_slip" : "collision_attr_normal");   // (the traces' elements; the listed damage is 0, the sim keeps the speed's damage in the box: the trace writer lists 0)
    }
    a->no_stale = 1;
}

// the lying banana's two slip boxes (game_SetSlipCallback): 3 under it, the floor's fighters only, no damage
static void bn_lie_boxes(Entity *e)
{
    UltArticle *a = ult_art(e);
    hitbox_clear_all(&e->hit);
    for (u32 i = 0; i < 2; i++) {
        hitbox_activate(&e->hit, i, 0);
        Hitbox *hb = &e->hit.hb[i];
        hb->bone = ULT_BONE_TOP;
        hb->damage = 0.0F, hb->angle = 361, hb->kbg = 0.0F, hb->bkb = 50.0F, hb->wkb = 0.0F, hb->radius = 3.0F;
        hb->offset = hb->offset2 = v3(0.0F, -3.0F, 0.0F);
        hb->shape = SM_SHAPE_SPHERE;
        hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;
        hb->flags = SM_HBF_GROUND;
        hb->trip = 0.0F;
        hb->move = -1;
        hb->instance = 0;
        a->hb_attr[i] = H("collision_attr_slip");
    }
    a->no_stale = 1;
}

static void bn_place_hb(Entity *e, u32 slot, Vec3 *p)
{
    *p = v3(e->posture.pos.x + e->hit.hb[slot].offset.x, e->posture.pos.y + e->hit.hb[slot].offset.y, e->posture.pos.z);
}

// the banana in the hand: its place is the holder's HaveR joint's own (claim ult.diddy.banana-hold: rms 6e-6 over sp_diddy_banana_place 344 .. 359)
static void bn_hold_place(World *w, Entity *e, Entity *owner)
{
    if (!owner || owner->kind != SM_KIND_FIGHTER) return;
    Vec3 p = owner->posture.pos;
    if (!ult_joint_world(w, owner, H("haver"), &p)) return;
    f32 v[2];   // (a step of the holder's speed ahead: 1.75 under the joint through Diddy's air Banana Peel, sp_diddy_banana_place 669 .. 677; standing it is the joint itself)
    ult_sum_speed_rec(owner, v);
    e->posture.pos = v3(p.x + v[0], p.y + v[1], p.z);
}

static void bn_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    const f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->born = w->tick;
    // (the generate's record lists the HaveR joint's x and y a step of his speed ahead, z 0: (37.2126, 3.9063) with Diddy standing, sp_diddy_banana_place 343; in the air 1.75 under, 669)
    Vec3 hj = v3(owner->posture.pos.x - lr * 1.2126F, owner->posture.pos.y + 3.896F, 0.0F);
    if (ult_joint_world(w, owner, H("haver"), &hj)) {
        f32 v[2];
        ult_sum_speed_rec(owner, v);
        hj = v3(hj.x + v[0], hj.y + v[1], 0.0F);
    }
    e->posture.pos = e->posture.pos_prev = hj;
    e->posture.facing = 1;   // (the held banana lists facing 1 whichever way Diddy faces)
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    a->speed[0] = a->speed[1] = 0.0F;
    BN_HOLDK(a) = 0;
    BN_LOSTSE(a) = 0;
    BN_TRIPPED(a) = 0;
    e->situation = SM_AIR;
    hitbox_clear_all(&e->hit);
    UltExt *x = ult_ext(owner);
    x->held_item = entity_handle(w, e);
    x->holds_item = 1;
    a->status = a->prev_status = BN_HAVE;
    a->status_frame = 0;
    a->motion = kBnHave;
    a->frame = 0.0F;
}

// The flight from a release: the place and speed given, the motion and its boxes
static void bn_fly(World *w, Entity *e, Vec3 at, f32 vx, f32 vy, s32 facing, u64 motion)
{
    UltArticle *a = ult_art(e);
    e->posture.pos = e->posture.pos_prev = at;
    e->posture.facing = facing;
    e->situation = SM_AIR;
    a->speed[0] = vx, a->speed[1] = vy;
    BN_STEPX(a) = vx, BN_STEPY(a) = vy;
    a->prev_status = a->status;
    a->status = BN_THROW;
    a->status_frame = 0;
    a->motion = motion;
    a->frame = 0.0F;
    bn_fly_boxes(e);
    e->hit.hb[0].damage = e->hit.hb[1].damage = 1.0F + 1.7F * sm_sqrtf(vx * vx + vy * vy);
    a->fresh = 1;
    a->born = w->tick;
}

// ArticleModule::shoot(ITEM_BANANA) in the down special: back over his head (claim ult.diddy.banana-throw)
static void bn_shoot(World *w, Entity *owner, Entity *e)
{
    const f32 lr = (f32)owner->posture.facing;
    f32 sn, cs;
    // the status's toss (fn_1d3f0 of lua2cpp_diddy: special_lw_throw_spd_x, x special_lw_smash_throw_spd_mul when its FLAG_SMASH is on: the stick flicked down) at 0.85 of it
    // (FITTED: 2.5806 = 2.2 x 1.38 x 0.85 for the flicked down B of sp_diddy_banana_place 360)
    bool ok = false, smash = false;
    const u32 fid = ult_lua_cval("FIGHTER_DIDDY_STATUS_SPECIAL_LW_FLAG_SMASH", &ok);
    if (ok) (void)ult_wk_get_flag(ult_cext(owner), fid, &smash);
    // (the interpreted main does not raise the flag in our runs: it asks FLICK_Y < attack_lw4_flick_y with the stick at or under attack_lw4_stick_y, reaches the call with FLICK_Y 0, and
    // the flag is still off at the generate; the cause is not found, divergence ult.diddy.banana-smash-flag. Until it is, the shoot asks the pad the same question about the status's
    // first frame: the stick crossed down at most attack_lw4_flick_y - 1 frames before it, sp_diddy_banana_place 341 (flicked: 2.5806) against sp_diddy_banana_soft 347 (pressed slowly: 1.87))
    if (!smash) {
        const UltExt *ox = ult_cext(owner);
        const s32 since = (s32)ox->pad.flick_after[1] - (s32)ox->status_frame;
        smash = ox->pad.flick_after[1] < 254 && since < (s32)ult_cp(w, owner, "attack_lw4_flick_y");   // (the crossing's side is not kept once the stick is back: the down B's own down press is taken for it)
    }
    const f32 ang = ult_vl(w, owner, "param_special_lw", "special_lw_throw_ang");
    const f32 sp = ult_vl(w, owner, "param_special_lw", "special_lw_throw_spd_x") * (smash ? ult_vl(w, owner, "param_special_lw", "special_lw_smash_throw_spd_mul") : 1.0F) * 0.85F;
    ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
    bn_fly(w, e, v3(owner->posture.pos.x - lr * 8.8971F, owner->posture.pos.y + 20.1201F, 0.0F), lr * sp * cs, sp * sn, owner->posture.facing, kBnSpin);
    ult_ext(owner)->holds_item = 0;
}

// a picked-up banana thrown (ult_item_throw): the throw's place and speed, its own motion
static void bn_item_throw(World *w, Entity *owner, Entity *e, Vec3 at, f32 vx, f32 vy)
{
    bn_fly(w, e, at, vx, vy, owner->posture.facing, kBnThrow);
    ult_ext(owner)->holds_item = 0;
}

static void bn_lost(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    hitbox_clear_all(&e->hit);
    a->prev_status = a->status;
    a->status = BN_LOST;
    a->status_frame = 0;
    a->motion = kBnLost;
    a->frame = 0.0F;
    a->speed[0] = a->speed[1] = 0.0F;
    e->situation = SM_AIR;
    BN_LOSTSE(a) = 1;
    a->visible = 0;   // (the LOST record lists it hidden: the smoke stands in its place)
    ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, ult_h40("sys_erace_smoke"), ult_h40("top"), NULL, NULL, 1.0F);
}

static void bn_status(World *w, Entity *e, s32 status) { (void)w, (void)e, (void)status; }

static void bn_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == BN_LOST) {
        if (BN_LOSTSE(a)) {   // (se_item_item_vanish on the record it is gone in)
            const u64 sh = ult_h40("se_item_item_vanish");
            u32 sev[USE_NARGS] = { (u32)sh, (u32)(sh >> 32), 0, 0, 0 };
            sim_emit(w, e, ULT_EV_SE, sev, USE_NARGS);
        }
        remove_weapon(w, e);
        return;
    }
    if (a->status == BN_HAVE) {
        Entity *own = pk_holder(w, e);
        if (!own) {   // (let go without a throw: the holder was hit, or the status left it; divergence ult.item.drop)
            remove_weapon(w, e);
            return;
        }
        BN_HOLDK(a)++;
        a->frame = (f32)(BN_HOLDK(a) & 1);
        bn_hold_place(w, e, own);
        return;
    }
    if (a->status == BN_LIE) {
        if (BN_TRIPPED(a)) {
            bn_lost(w, e);
            return;
        }
        a->speed[0] = a->speed[1] = 0.0F;
        if (a->frame < 10.0F) a->frame += 1.0F;
        if (a->status_frame >= 499) bn_lost(w, e);   // (its life on the floor: LOST 499 records after the landing record, 500 frames as Brawl's; sp_diddy_banana_life 454 .. 953, 1094 .. 1593)
        return;
    }
    // THROW: the speed, then the move (pn_move)
    a->frame += 1.0F;
    if (a->frame >= 26.0F) a->frame -= 26.0F;   // (both motions are 26 frames long and loop)
    a->speed[0] = a->speed[0] > 0.005F ? a->speed[0] - 0.005F : a->speed[0] < -0.005F ? a->speed[0] + 0.005F : 0.0F;
    a->speed[1] -= 0.074F;
    if (a->speed[1] < -2.2F) a->speed[1] = -2.2F;
    BN_STEPX(a) = a->speed[0], BN_STEPY(a) = a->speed[1];
    e->hit.hb[0].damage = e->hit.hb[1].damage = 1.0F + 1.7F * sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]);
}

static void bn_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != BN_THROW) {
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->situation = SM_AIR;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    const Stage *st = world_stage(w);
    if (st && e->posture.pos.y < st->blast.bottom) bn_lost(w, e);   // (sp_diddy_banana_place 500: listed to -139.21, LOST at -141.41)
}

static void bn_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 y = 0.0F;
    if (a->status != BN_THROW || a->speed[1] > 0.0F) return;
    if (!t3_floor(w, e, BN_RADIUS, &y)) return;
    e->posture.pos.y = y;
    e->situation = SM_GROUND;
    // (the landing record lists the fall's speed, the next (0, 0); the slip boxes are up from the landing record, listed at places of their own on it and the next: windowed)
    bn_lie_boxes(e);
    a->prev_status = a->status;
    a->status = BN_LIE;
    a->status_frame = 0;
    a->motion = kBnLanding;
    a->frame = 0.0F;
    const u64 sh = ult_h40("se_item_banana_landing");
    u32 sev[USE_NARGS] = { (u32)sh, (u32)(sh >> 32), 0, 0, 0 };
    sim_emit(w, e, ULT_EV_SE, sev, USE_NARGS);
}

static void bn_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == BN_LIE) {   // (a fighter tripped on it: LOST from the next record, sp_diddy_banana_trip 506 / 507)
        if (a->hit_victim >= 0) BN_TRIPPED(a) = 1;
        return;
    }
    if (a->status != BN_THROW || a->hit_victim < 0) return;
    // the rebound (claim ult.diddy.banana-rebound; sp_diddy_banana_trip 450: (-0.3179, -2.2) -> (0.2095, 1.834); sp_diddy_banana_throw 634: (-2.4605, 0.0527) -> (0.2738, 1.9016))
    const f32 vx = BN_STEPX(a), vy = BN_STEPY(a);
    const f32 ax = vx < 0.0F ? -vx : vx;
    a->speed[0] = (vx < 0.0F ? 1.0F : -1.0F) * (0.2F + 0.03F * ax);
    a->speed[1] = 1.9F + 0.03F * vy;
}
