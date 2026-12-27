// ult_ft_robot_art.inc — R.O.B.'s Gyro (WEAPON_KIND_ROBOT_GYRO 183) and its holder (184); claims ult.robot.gyro-*, research/ultimate/status_interpreter.md section 51d.
// Included by ult_article.c after ult_ft_duckhunt_art_gunman.inc.
//
// ref: lua2cpp_robot SPECIAL_LW / SPECIAL_LW_HOLD / SPECIAL_LW_END (init: link events weapon_robot_gyro_hold / _end to the articles; fn_13310 makes the ITEM_KIND_ROBOTGYRO that rolls away
// when the script's SHOOT flag is set in the end status) and the weapons robot_gyro (START 0, HOLD 1, HOLD_MAX 2: empty statuses) and robot_gyroholder (START 0, HOLD 1, END 2). Read off
// sp_robot_gyro2 / sp_robot_gyro3 (items 183 / 184):
//  - the start status's game script makes both in its first record (the holder second); the hold status (487) sends both to HOLD, the end status (488) sends the holder to END and leaves the
//    Gyro in START; they are gone in the record the fighter leaves SPECIAL_LW / _HOLD / _END (hold timed out 90 ticks after its start, or the throw's end);
//  - the Gyro's place is R.O.B.'s `Throw` joint (x equal to 1e-3 over every record of sp_robot_gyro3's joint dump) and 4.107 below its y; it rides that joint through the throw, which the
//    animation carries off to the left (the joint, not a physics, gives the 2.133 a tick of 614 .. 621 and the 1.14 after; claim ult.robot.gyro-joint). Facing and motion (0x7fb997a80,
//    one motion for every status; its frame counts a record from 0 in the record it is made) stay; ground is true in its first record only;
//  - the holder follows the fighter's Hip joint (36, 0.26 for R.O.B. at 36) within 0.3: its own animation (not in the import) shakes it by 0.25 (the motions start / hold / end are 0x59f79558f /
//    0x41fca0d07 / 0x300fc33b1; the frame counts from 0 in each status).
// Not modelled: the holder's shake, the item's flight and bounces after the throw (ITEM_KIND_ROBOTGYRO is an item, lua2cpp_item).

#define RGY_AGE(a) ((a)->pkw[0])    // records since made

static bool rgy_kind(s32 kind) { return kind == ULT_WK_ROBOT_GYRO || kind == ULT_WK_ROBOT_GYROHOLDER; }
static void rgy_roll(World *w, Entity *e);

static bool rgy_lw_status(s32 st)
{
    bool ok = true;
    static u32 lw, hold, end;
    if (!lw) {
        lw = ult_lua_cval("FIGHTER_STATUS_KIND_SPECIAL_LW", &ok);
        hold = ult_lua_cval("FIGHTER_ROBOT_STATUS_KIND_SPECIAL_LW_HOLD", &ok);
        end = ult_lua_cval("FIGHTER_ROBOT_STATUS_KIND_SPECIAL_LW_END", &ok);
    }
    return (u32)st == lw || (u32)st == hold || (u32)st == end;
}

// the place: the Throw joint (the Gyro) or the Hip joint (the holder) of the owner in this record's pose
static void rgy_snap(World *w, Entity *e)
{
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    Vec3 j;
    if (e->art.kind == ULT_WK_ROBOT_GYRO) {
        if (ult_joint_world(w, own, H("throw"), &j)) e->posture.pos = v3(j.x, j.y - 4.107F, 0.0F);
    } else if (ult_joint_world(w, own, H("hip"), &j)) {
        // the holder's own animation, as an offset from the Hip joint by status and frame (read off sp_robot_gyro3's joint dump: claim ult.robot.gyro-holder)
        static const f32 kEnd[17][2] = { { -0.0098F, -0.25F }, { -0.0098F, -0.3573F }, { 0.0226F, -0.4641F }, { 1.0898F, -0.37F }, { 1.9078F, -0.1464F }, { 1.3055F, -0.1993F },
                                         { 0.6993F, -0.4215F }, { 0.3104F, -0.3749F }, { -0.0126F, -0.2499F }, { -0.0145F, -0.5836F }, { -0.0098F, -0.9174F }, { -0.007F, -0.6079F },
                                         { -0.0088F, -0.25F }, { -0.0092F, -0.4288F }, { 0.0008F, -0.6075F }, { 0.0014F, -0.4567F }, { -0.0043F, -0.25F } };
        s32 f = (s32)ult_art(e)->frame;
        f32 dx = -0.055F, dy = -0.25F;
        if (ult_art(e)->status == 1) {   // HOLD: a wobble of period 4 frames, 0.215 deep, for its 12 frames
            static const f32 kTri[4] = { 0.0F, 1.0F, 2.0F, 1.0F };
            dx = -0.0575F, dy = -0.25F - 0.215F * kTri[f & 3];
        } else if (ult_art(e)->status == 2) {
            if (f >= 0 && f < 17) dx = kEnd[f][0], dy = kEnd[f][1];
            else dx = -0.0085F;
        }
        e->posture.pos = v3(j.x + dx, j.y + dy, 0.0F);
    }
}

static void rgy_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    e->posture.facing = owner->posture.facing;
    e->art.life = 0.0F;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->init_life = a->life = 0;
    a->visible = 1;
    RGY_AGE(a) = 0;
    e->situation = SM_GROUND;   // (the first record shows the ground flag; the next ones do not)
    set_status(w, e, 0);
    rgy_snap(w, e);
    e->posture.pos_prev = e->posture.pos;
}

static void rgy_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_ROBOT_GYRO) {
        a->motion = 0x7fb997a80ULL;   // (one motion for every status; its frame runs on)
        return;
    }
    static const u64 kMot[3] = { 0x59f79558fULL, 0x41fca0d07ULL, 0x300fc33b1ULL };
    a->motion = kMot[status < 0 ? 0 : status > 2 ? 2 : status];
    a->frame = 0.0F;
}

static void rgy_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    a->frame += a->rate;
    if (e->art.kind == ULT_WK_ROBOT_GYROHOLDER) {   // (the holder's clips stop at their last frame: hold 12, end 36)
        f32 mx = a->status == 1 ? 12.0F : a->status == 2 ? 36.0F : 5.0F;
        if (a->frame > mx) a->frame = mx;
    }
    RGY_AGE(a)++;
    e->situation = SM_AIR;   // (the ground flag is true in the first record only)
    rgy_snap(w, e);
    rgy_roll(w, e);
}

static void rgy_move(World *w, Entity *e) { (void)w, (void)e; }
static void rgy_roll(World *w, Entity *e);

// R.O.B.'s status changes (ult_article_status_entered): HOLD sends both articles to HOLD, END the holder to END; leaving the Down Special takes them away
void ult_robgyro_fighter_status(World *w, Entity *owner, s32 status)
{
    if (owner->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, owner)->base.name, "robot")) return;
    bool ok = true;
    u32 hold = ult_lua_cval("FIGHTER_ROBOT_STATUS_KIND_SPECIAL_LW_HOLD", &ok);
    u32 end = ult_lua_cval("FIGHTER_ROBOT_STATUS_KIND_SPECIAL_LW_END", &ok);
    bool lw = rgy_lw_status(status);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || !rgy_kind(e->art.kind) || world_entity(w, e->art.spawner) != owner) continue;
        if (!lw) { remove_weapon(w, e); continue; }
        if ((u32)status == hold) set_status(w, e, 1);
        else if ((u32)status == end && e->art.kind == ULT_WK_ROBOT_GYROHOLDER) set_status(w, e, 2);
    }
}

// --- the thrown Gyro: the rolling item (ITEM_KIND_ROBOTGYRO), stood for by a sphere on the Gyro article ------------------------------------------------------------------------------
// ref: lua2cpp_robot fn_13310 (SPECIAL_LW_END loop, FLAG_SHOOT): sv_item::create_item_init_normal_safe_pos at the `throw` joint + (0, -5, 1) and Item::throw_attack at charge_max_speed (the
// charge is full: 2.8) or start_speed_x + wilycapsule_upper_damage x charge; param_itemgyro: floor_bound_x 0.5, bound_mul 0.12. Read off sp_robot_gyro3 (the pair log of ticks 622 .. 629, claim
// ult.robot.gyro-roll, fitted to that one throw): the item's hit sphere (radius 3.5, 2.5 above the item's place) is made on the record the lua asks (609), 2.018 ahead of the joint's x and 2.5
// under its y, flies at (2.763, -0.412) a record, touches the floor on its 14th (the sphere's centre 2.51 over it: 623), where its speed across halves (floor_bound_x) and it hops up bound_mul x
// that speed (0.3316), the hop falling back by 0.0523 a record, the speed across losing 0.2% a record; it hits Fox at 630 (8.741 = 7.284 x 1.2, knockback 66.67, angle 10). Open: the damage and
// knockback split (one hit is traced), the speed's dependence on the charge and the throw's angle, further bounces, walls, ledges, the item's life, hits on a shield.
#define RGY_THROWN(a) ((a)->pkw[1])   // the World tick the Gyro was thrown on (0 = held)
#define RGY_VX(a) ((a)->pkf[0])
#define RGY_VY(a) ((a)->pkf[1])
#define RGY_CX(a) ((a)->pkf[2])       // the sphere's centre
#define RGY_CY(a) ((a)->pkf[3])
#define RGY_FLOOR(a) ((a)->pkf[4])    // the floor's y at the throw
#define RGY_LANDED(a) ((a)->pkw[2])   // floor touches so far

static Entity *rgy_gyro_of(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_ULTIMATE && e->art.kind == ULT_WK_ROBOT_GYRO && world_entity(w, e->art.spawner) == owner && !ult_art(e)->ended) return e;
    }
    return NULL;
}

static void rgy_sphere(Entity *e)
{
    UltArticle *a = ult_art(e);
    if (!hitbox_activate(&e->hit, 0, 0)) return;
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = 7.284135F, hb->angle = 10, hb->kbg = 71.41F, hb->bkb = 50.0F, hb->wkb = 0.0F, hb->radius = 3.5F;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR | (1u << ULT_HBF_HEIGHT_SHIFT);   // (the item's attack is LOW: Fox plays damage_lw_3, the log's height 0; claim ult.robot.gyro-roll)
    hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;
    hb->move = -1;
    hb->instance = 0;
    hb->pos = hb->pos_prev = v3(RGY_CX(a), RGY_CY(a), 0.0F);
    a->hb_attr[0] = 0x14860b063aULL;   // (the attribute the event logs)
}

void ult_robgyro_throw(World *w, Entity *owner)
{
    Entity *e = rgy_gyro_of(w, owner);
    if (!e || RGY_THROWN(ult_art(e))) return;
    UltArticle *a = ult_art(e);
    Vec3 j = v3(0, 0, 0);
    if (!ult_joint_world(w, owner, H("throw"), &j)) return;
    f32 lr = (f32)owner->posture.facing;
    f32 ch = 90.0F;
    (void)ult_wk_get_float(ult_cext(owner), 0x4Du, &ch);
    f32 mx = ult_vl(w, owner, "param_special_lw", "charge_max_frame");
    f32 sp = ch < mx ? ult_vl(w, owner, "param_special_lw", "start_speed_x") + ult_vl(w, owner, "param_special_lw", "wilycapsule_upper_damage") * ch
                     : ult_vl(w, owner, "param_special_lw", "charge_max_speed");
    RGY_THROWN(a) = (s32)w->tick;
    RGY_LANDED(a) = 0;
    RGY_FLOOR(a) = owner->posture.pos.y;
    RGY_VX(a) = lr * sp * 0.98679F;   // (2.8 x cos 9.3 degrees: the arm's tilt)
    RGY_VY(a) = -sp * 0.14709F;
    RGY_CX(a) = j.x + lr * 2.018F;
    RGY_CY(a) = j.y - 2.5F;
    a->no_stale = 1;   // (an item's attack: unstaled, no first-use bonus)
}

// one record of the rolling item
static void rgy_roll(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (!RGY_THROWN(a) || (u32)RGY_THROWN(a) >= w->tick) return;
    Entity *own = world_entity(w, e->art.spawner);
    f32 hop = 0.12F, bx = 0.5F;
    if (own) hop = ult_vl(w, own, "param_itemgyro", "bound_mul"), bx = ult_vl(w, own, "param_itemgyro", "floor_bound_x");
    RGY_CX(a) += RGY_VX(a);
    RGY_CY(a) += RGY_VY(a);
    f32 fl = RGY_FLOOR(a) + 2.5F;
    if (RGY_CY(a) <= fl && RGY_VY(a) <= 0.0F) {   // a touch of the floor: across halves, a hop of bound_mul x the speed it had
        RGY_CY(a) = fl;
        RGY_VY(a) = hop * sm_absf(RGY_VX(a));
        RGY_VX(a) *= bx;
        if (!RGY_LANDED(a)++) a->pkw[3] = (s32)w->tick;
    } else if (RGY_LANDED(a) > 0) {
        RGY_VY(a) -= 0.0523F;
        RGY_VX(a) *= 0.998F;
    }
    if (RGY_LANDED(a) && w->tick == (u32)a->pkw[3] + 7u) rgy_sphere(e);   // (the item's attack opens seven records after its first touch of the floor: the hit of 630 comes from 629, not 628)
    Hitbox *hb = &e->hit.hb[0];
    hb->pos_prev = hb->pos;
    hb->pos = v3(RGY_CX(a), RGY_CY(a), 0.0F);
}

static void rgy_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    rgy_snap(w, e);
    if (!RGY_THROWN(a) || e->hit.hb[0].state == SM_HB_OFF) return;
    Hitbox *hb = &e->hit.hb[0];   // (the sphere stands where the item is; it sweeps from where it was)
    hb->pos = v3(RGY_CX(a), RGY_CY(a), 0.0F);
    if (hb->state == SM_HB_NEW) hb->pos_prev = hb->pos, hb->state = SM_HB_FIRST;
    else hb->pos_prev = v3(RGY_CX(a) - RGY_VX(a), RGY_CY(a) - RGY_VY(a), 0.0F), hb->state = SM_HB_SWEPT;
}
