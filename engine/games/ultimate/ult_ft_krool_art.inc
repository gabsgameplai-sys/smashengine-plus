// ult_ft_krool_art.inc — K. Rool's Crownerang (WEAPON_KIND_KROOL_CROWN 0x1A1; claims ult.krool.crown*, research/ultimate/status_interpreter.md section 50d).
// Included by ult_article.c after ult_ft_gamewatch_art.inc.
//
// Read off sp_krool_s_hit2 / sp_krool_away2 (claim ult.krool.crown): made by SPECIAL_S_THROW's script 20.863 in front of K. Rool and 9.012 up (z +0.3033), listed from that record in state 0
// (the thrown motion 0x54f934137, 78 frames, frame +1 a record, lifetime 0 counting down) STANDING STILL while its one hitbox rides the model's `rot` joint through the path of that motion
// (out and back); at frame 78 it takes the end motion (0x300fc33b1) and falls back the way it came, bounds once on the floor and on the second contact becomes the crown item
// (PB-U-KROOL, below). K. Rool's catch search takes it on the way (SPECIAL_S_CATCH); while it is out his head shows no crown (ult_krool_crown.c).

#define CR_THROWN_MOTION 0x54f934137ULL
#define CR_RETURN_MOTION 0x300fc33b1ULL
#define CR_LEN 78.0F
static bool cr_kind(s32 kind) { return kind == ULT_WK_KROOL_CROWN; }

#define CR_BACK(a) ((a)->pkw[0])   // the end motion's fall (the status number stays 0 in the trace)
#define CR_BOUND(a) ((a)->pkw[1])  // its first floor contact bounded it
#define CR_TAKEN(a) ((a)->pkw[2])  // its owner caught it this frame: gone in the next
#define KC_END(a) ((a)->pkw[5])    // (the crown and its item) its owner's stock ended: gone this frame

static void cr_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    (void)status;
    a->frame = 0.0F;
    CR_BACK(a) = 0;
    a->motion = CR_THROWN_MOTION;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    ScriptId s = 0;
    u64 gs = 0;
    (void)ult_wpath_motion(c, H("crown"), CR_THROWN_MOTION, &gs, NULL, NULL);   // (the motion's game script name from the motion list)
    for (u32 i = 0; gs && i < c->nascripts && !s; i++)
        if (c->ascripts[i].agent == H("krool_crown") && c->ascripts[i].name == gs) s = c->ascripts[i].script;
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);
    }
}

static void cr_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    f32 lr = (f32)owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;
    a->notest = 1;   // (the record of the throw is not tested: Fox is hit in the next, sp_krool_s_hit2 413 against 412)
    a->born = w->tick;
    e->situation = SM_AIR;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 20.86326F, owner->posture.pos.y + 9.01199F, owner->posture.pos.z + 0.3033247F);
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    // one use of the move for all its hits, its staleness the owner's queue when it was made: the way back hits for 7 x 1.05 x 1.2 = 8.82 as the way out for 9 x 1.05 x 1.2 (claim ult.krool.crown-stale)
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->stale_fix = ult_stale_mul(w, e, (s32)(u32)H("special_s"), a->use);
    set_status(w, e, ULT_WS_CROWN_THROWN);
}

// The crown's place: its box's (the model's `rot` joint over the motion, as cr_place puts it), the place K. Rool's catch search meets
static Vec3 cr_point(World *w, const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    const f32 lr = (f32)e->posture.facing;
    f32 t[12] = { 0 };
    (void)ult_wpath_get(ult_char(w, e), H("crown"), H("rot"), a->motion, a->frame, t);
    return v3(e->posture.pos.x + lr * t[2], e->posture.pos.y + t[1], 0.0F);
}

// K. Rool's catch search (main+0xC069D0, armed at each status change while the crown is off his head): a capsule of special_s_catch_radius (6) from (offset_x1, offset_y1)
// to (offset_x2, offset_y2) ((4, 5) .. (4, 14)) of his place along his facing. Its hit names his own Crownerang (slot 48: kind 0x1A1, his id) and the next frame's slot 49
// catches it. The crown's box place is caught within 10.1 of the capsule, read off six records: a catch at 8.15 (sp_krool_away2 585, standing) and 9.91 (sp_krool_crown_catch
// 580, dashing at it), none at 10.35 (sp_krool_away2 584), 14.07 (sp_krool_crown_catch 579), 15.67 (sp_krool_crown_drop 611) or 15.12 (sp_krool_crown_item 611). The crown's own
// search shape is in data we do not read (claim ult.krool.crown-catch).
#define CR_CATCH_REACH 10.1F
static f32 kc_capsule_dist(World *w, const Entity *own, Vec3 p)
{
    const f32 lr = (f32)own->posture.facing;
    const f32 x1 = own->posture.pos.x + lr * ult_vl(w, own, "param_special_s", "special_s_catch_offset_x1"), y1 = own->posture.pos.y + ult_vl(w, own, "param_special_s", "special_s_catch_offset_y1");
    const f32 x2 = own->posture.pos.x + lr * ult_vl(w, own, "param_special_s", "special_s_catch_offset_x2"), y2 = own->posture.pos.y + ult_vl(w, own, "param_special_s", "special_s_catch_offset_y2");
    const f32 dx = x2 - x1, dy = y2 - y1, l2 = dx * dx + dy * dy;
    f32 u = l2 > 0.0F ? ((p.x - x1) * dx + (p.y - y1) * dy) / l2 : 0.0F;
    u = u < 0.0F ? 0.0F : u > 1.0F ? 1.0F : u;
    const f32 ex = p.x - (x1 + u * dx), ey = p.y - (y1 + u * dy);
    return sm_sqrtf(ex * ex + ey * ey) - ult_vl(w, own, "param_special_s", "special_s_catch_radius");
}

static void ci_from_crown(World *w, Entity *crown, Entity *own, bool respawn);

// The catch at the end of the crown's frame: the owner's search meets it (slot 48), and the next frame's slot 49 takes it: SPECIAL_S_CATCH where its motion may play (asked of
// his next main), else the crown shows at once. The crown is listed in the frame of the hit and gone in the next (sp_krool_crown_catch 580 / 581).
static void cr_catch(World *w, Entity *e)
{
    Entity *own = world_entity(w, e->art.spawner);
    if (CR_TAKEN(ult_art(e)) || !own || !ult_krool_is(w, own) || !ult_krool_crown_dropped(own) || kc_capsule_dist(w, own, cr_point(w, e)) > CR_CATCH_REACH) return;
    CR_TAKEN(ult_art(e)) = 1;
}

static void cr_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    if (KC_END(a)) { remove_weapon(w, e); return; }
    if (CR_TAKEN(a)) {   // (slot 49 of the frame after the search's hit)
        Entity *own = world_entity(w, e->art.spawner);
        remove_weapon(w, e);
        if (own && ult_krool_is(w, own)) ult_krool_crown_back(w, own, true, ULT_KROOL_ST_CATCH);
        return;
    }
    a->frame += a->rate;
    a->life--;
    e->art.life = (f32)a->life;
    {
        hitbox_tick_records(&e->hit);   // (ATTACK's rehit 44: the hit list empties 44 records after the hit, so the crown hits again on its way back: 457, 483)
        if (e->scripts[0].script && !CR_BACK(a)) script_step(w, e, &e->scripts[0], a->rate, was);
        if (a->frame >= CR_LEN && !CR_BACK(a)) {   // the throw's motion is over uncaught: the end motion and the fall (THROW main loop: IS_THROW_MOTION_END, WEAPON_KINETIC_TYPE_KROOL_CROWN_FALL)
            f32 lr = (f32)e->posture.facing;
            CR_BACK(a) = 1;
            a->motion = CR_RETURN_MOTION;
            a->frame = 0.0F;
            a->speed[0] = -lr * 2.035288F;
            a->speed[1] = -0.22218513F;
            e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        }
    }
}

// The fall (WEAPON_KINETIC_TYPE_KROOL_CROWN_FALL: param_crown fall_accel_x 0.01 off the speed, fall_accel_y 0.02 down to fall_limit_speed_y 2.1) and its two floor contacts
// (krool_crown fn_2d650): the first puts the crown back by its step and bounds it (BOUND: x bound_mul_spd_x 0.6, y -bound_mul_spd_y 0.6, then bound_acl_y 0.08 down to
// bound_max_spd_y), the second sends its owner 0x193084a015, whose handler makes the item (generate article ITEM_CROWN) and removes the crown. The contact is 1.59 over the
// floor line (1.603 is none, 1.254 and 1.001 are: sp_krool_crown_drop 602 / 603 / 612; claim ult.krool.crown-drop).
static void cr_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    e->situation = SM_AIR;
    if (CR_BACK(a) && a->frame > 0.0F) {
        f32 lr = (f32)e->posture.facing;
        a->speed[0] -= -lr * ult_vl(w, e, "param_crown", "fall_accel_x");
        a->speed[1] -= ult_vl(w, e, "param_crown", CR_BOUND(a) ? "bound_acl_y" : "fall_accel_y");
        const f32 lim = ult_vl(w, e, "param_crown", CR_BOUND(a) ? "bound_max_spd_y" : "fall_limit_speed_y");
        if (a->speed[1] < -lim) a->speed[1] = -lim;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        f32 fd = 0.0F;
        const Stage *st = world_stage(w);
        if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0 && e->posture.pos.y < e->posture.pos_prev.y + fd + 1.59F) {
            e->posture.pos.x -= a->speed[0];
            e->posture.pos.y -= a->speed[1];
            e->situation = SM_GROUND;   // (the contact's record shows it on the ground: sp_krool_crown_drop 603)
            {   // (the contact's effect and sound, presentation only: the first's effect_bound (EFFECT 0x0e963002d8 on top, 3 down, at 0.4) and sound script 0xdb33d7390
                // (PLAY_STATUS 0x145d612b35), the second's sound script 0xd2a34222a (PLAY_STATUS 0x142a661ba3); fn_2d650's call_script_single)
                const u64 se = CR_BOUND(a) ? 0x142a661ba3ull : 0x145d612b35ull;
                u32 ev[USE_NARGS] = { (u32)se, (u32)(se >> 32), 0, 0, 0 };
                sim_emit(w, e, ULT_EV_SE, ev, USE_NARGS);
                if (!CR_BOUND(a)) ult_fxreq_emit(w, e, UFX_REQ, UFX_F_WORLD, 0x0e963002d8ull, 0, (const f32[3]){ e->posture.pos.x, e->posture.pos.y - 3.0F, 0.0F }, NULL, 0.4F);
            }
            if (!CR_BOUND(a)) {
                CR_BOUND(a) = 1;
                a->speed[0] *= ult_vl(w, e, "param_crown", "bound_mul_spd_x");
                a->speed[1] *= -ult_vl(w, e, "param_crown", "bound_mul_spd_y");
            } else {
                Entity *own = world_entity(w, e->art.spawner);
                if (own && ult_krool_is(w, own)) ci_from_crown(w, e, own, false);
                remove_weapon(w, e);
                return;
            }
        } else if (st && e->posture.pos.y < st->blast.bottom) {   // (fallen out of the stage: the item waits to come back by its owner, ITEM_KROOLCROWN_STATUS_KIND_WAIT_RESPAWN)
            Entity *own = world_entity(w, e->art.spawner);
            if (own && ult_krool_is(w, own)) ci_from_crown(w, e, own, true);
            remove_weapon(w, e);
            return;
        }
    }
    if (CR_BACK(a)) e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    cr_catch(w, e);
}

// the hitbox rides the model's `rot` joint: the joint's place over the thrown motion (ult_match.c load_wpaths), z along the facing as the other models' nodes; the script's capsule (the
// first two records) has its far end at the joint's rotation applied to the offset2
static void cr_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing;
    const UltChar *c = ult_char(w, e);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        f32 t[12] = { 0 };
        (void)ult_wpath_get(c, H("crown"), H("rot"), a->motion, a->frame, t);
        Vec3 p = v3(e->posture.pos.x + lr * t[2], e->posture.pos.y + t[1], e->posture.pos.z - lr * t[0]);
        if (hb->shape == SM_SHAPE_CAPSULE) {
            f32 o2[3] = { hb->offset2.x, hb->offset2.y, hb->offset2.z }, q[3];
            for (int k = 0; k < 3; k++) q[k] = t[k] + t[3 + 3 * k] * o2[0] + t[4 + 3 * k] * o2[1] + t[5 + 3 * k] * o2[2];
            hb->pos = p;
            hb->pos_prev = v3(e->posture.pos.x + lr * q[2], e->posture.pos.y + q[1], e->posture.pos.z - lr * q[0]);
            hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
        } else if (hb->state == SM_HB_NEW) {
            hb->pos = hb->pos_prev = p;
            hb->state = SM_HB_FIRST;
        } else {
            hb->pos_prev = hb->pos;
            hb->pos = p;
            hb->state = SM_HB_SWEPT;
        }
    }
}

// --- the crown that fell: ITEM_KIND_KROOLCROWN (claims ult.krool.crown-item*) ---------------------------------------------------------------------------------------------
// ref: lua2cpp_item, the kroolcrown item's statuses (INITIALIZE, HAVE "have", FALL "fall", LANDING "landing", THROW "throw", LOST "lost", WAIT_RESPAWN), its param_itemcrown
//      (fighter/krool vl.prc: spd_mul_x 0.4, brake_x 0.03, spd_y 0.6, acl_y 0.1, spd_max_y 2.1, hit_spd_x 0.8, hit_spd_y 1.3, spawn_frame 90 / _add 90 / _max 450,
//      spawn_frame_get_krool_only 30, delete_frame 600, delete_flash_frame 180); K. Rool's C++ (main+0xC06B80) makes it where the missed Crownerang lands.
// Read off the recordings (sp_krool_crown_drop, sp_krool_crown_item, sp_krool_crown_fox): made 0.77 behind the crown's place (toward where it came back from) and 0.251 up, with
// the crown's speed of the frame; FALL brakes x by brake_x and falls acl_y to spd_max_y; the floor makes LANDING (speed 0). A fighter picks it up from FALL / LANDING as a light
// item (ITEM_LIGHT_PICKUP: HAVE, the picker its owner); its own search meets K. Rool (not in THROW, not held): it is gone and he wears the crown (SPECIAL_S_GET where its motion
// may play). Thrown (THROW): 11 degrees at 3.6397 x the thrower's throw_item_speed_mul (Fox's tilt-or-smash throw: (3.299, 0.641), sp_krool_crown_fox 747), braking and
// falling as FALL, spinning 12.2 degrees a frame (its box 2.436 from its place on that turn: a sphere of 3.5, damage 6, angle 50, kbg 100, bkb 30); its hit turns it back
// (hit_spd_x against its flight, hit_spd_y up) and halves the spin. LANDING lasts delete_frame (600) frames, then LOST and gone, and K. Rool wears his crown again (the
// item's end, event 0x1b609402fc). Out of the stage it waits (WAIT_RESPAWN) spawn_frame frames (90, + 90 each time, up to 450), comes back 20 + half his width beside him and 20
// up, K. Rool's alone for spawn_frame_get_krool_only frames.
static bool ci_kind(s32 kind) { return kind == ULT_WK_KROOL_ITEMCROWN; }
#define CI_LAND(a) ((a)->pkw[0])     // LANDING's frames (self+0x468 landing count)
#define CI_WAIT(a) ((a)->pkw[1])     // WAIT_RESPAWN's frames left
#define CI_SPAWN(a) ((a)->pkw[2])    // the next respawn's wait (self+0x468 0xea3ffc86a)
#define CI_ONLY(a) ((a)->pkw[3])     // the frames only K. Rool may take it
#define CI_TAKEN(a) ((a)->pkw[4])    // its owner took it: the frames it is still listed (request_remove)
#define CI_ANG(a) ((a)->pkf[0])      // THROW's spin (degrees)
#define CI_SPIN(a) ((a)->pkf[1])     // ... a frame
#define CI_THROW_BASE 3.6397F       // (3.3607 / Fox's throw_item_speed_mul 0.923333)
#define CI_SPIN0 12.2F
// the throw's power (ITEM_FIGHTER_VAR_FLOAT_ITEM_THROW_POWER, set by the throw status: not read) on its damage: 1.7132 for Fox's forward throw (sp_krool_crown_fox 753: 12.335 = 6 x 1.2 x 1.7132);
// the other throws' powers are not recorded (claim ult.krool.crown-item-throw)
#define CI_THROW_POWER 1.7131972F
#define CI_BOX_R 2.436F
// The reach of its search for its owner, its place from K. Rool's catch capsule (kc_capsule_dist): taken at 15.61 and 15.73 (sp_krool_crown_drop 612 running,
// sp_krool_crown_item 612 jumping: its first frames), not at 25.4 (sp_krool_crown_jump 612) nor further (sp_krool_crown_fox 797); 20 lies between. The item's own search shape
// is not in the data we read (claim ult.krool.crown-item-get)
#define CI_GET_REACH 20.0F

static Entity *ci_owner(World *w, const Entity *e)
{
    Entity *own = world_entity(w, e->art.spawner);
    return own && ult_krool_is(w, own) ? own : NULL;
}

static void ci_set(World *w, Entity *e, s32 status, const char *motion)
{
    UltArticle *a = ult_art(e);
    (void)w;
    a->prev_status = a->status;
    a->status = status;
    a->status_frame = 0;
    a->motion = H(motion);
    a->frame = 0.0F;
}

static void ci_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->no_stale = 1;
    a->visible = 1;
    e->situation = SM_AIR;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    CI_SPAWN(a) = (s32)ult_vl(w, e, "param_itemcrown", "spawn_frame");
    ci_set(w, e, ULT_IS_CROWN_FALL, "fall");
}

static void ci_respawn_start(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    ci_set(w, e, ULT_IS_CROWN_RESPAWN, "fall");
    a->visible = 0;
    a->speed[0] = a->speed[1] = 0.0F;
    CI_WAIT(a) = CI_SPAWN(a);
    CI_SPAWN(a) += (s32)ult_vl(w, e, "param_itemcrown", "spawn_frame_add");
    const s32 mx = (s32)ult_vl(w, e, "param_itemcrown", "spawn_frame_max");
    if (CI_SPAWN(a) > mx) CI_SPAWN(a) = mx;
    hitbox_clear_all(&e->hit);
}

// Its search at the end of its frame (FALL, LANDING: not held, not in THROW, fn_6c1c10): its owner without his crown takes it (0x1e21f6648d). He wears it (SPECIAL_S_GET asked
// of his next main where its motion may play); the item is listed one more frame and gone in the next (request_remove: sp_krool_crown_drop 612 / 613 / 614).
static void ci_search(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (CI_TAKEN(a) || (a->status != ULT_IS_CROWN_FALL && a->status != ULT_IS_CROWN_LANDING)) return;
    Entity *own = ci_owner(w, e);
    if (!own || !ult_krool_crown_dropped(own) || kc_capsule_dist(w, own, e->posture.pos) > CI_GET_REACH) return;
    CI_TAKEN(a) = 2;
}

// K. Rool's C++ on 0x193084a015 (the crown's second floor contact) or a crown out of the stage: the item where the crown stood
static void ci_from_crown(World *w, Entity *crown, Entity *own, bool respawn)
{
    Entity *e = ult_article_generate(w, own, ULT_KROOL_ARTICLE_ITEMCROWN);
    if (!e) return;
    UltArticle *a = ult_art(e);
    const UltArticle *c = ult_cart(crown);
    const f32 lr = (f32)crown->posture.facing;
    e->posture.facing = crown->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(crown->posture.pos.x - lr * 0.77F, crown->posture.pos.y + 0.251F, 0.0F);
    a->speed[0] = c->speed[0];
    a->speed[1] = c->speed[1];
    e->art.credit = (s8)entity_index(w, own);
    if (respawn) ci_respawn_start(w, e);
    else ci_search(w, e);
}

// Can a fighter pick it up (ult_article_pickup.inc pk_lying)? FALL and LANDING, not while only K. Rool may
static bool ci_lying(const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    return (a->status == ULT_IS_CROWN_FALL || a->status == ULT_IS_CROWN_LANDING) && CI_ONLY(a) <= 0;
}

static void ci_pickup(World *w, Entity *f, Entity *e)
{
    UltArticle *a = ult_art(e);
    (void)f;
    a->speed[0] = a->speed[1] = 0.0F;
    hitbox_clear_all(&e->hit);
    ci_set(w, e, ULT_IS_CROWN_HAVE, "have");
}

// ItemModule::throw_item on the held crown: THROW from the script's offset along the throw's direction (the back / up / down throws as the Metal Blade's directions: not recorded)
static void ci_throw(World *w, Entity *owner, Entity *e, f32 ox, f32 oy)
{
    UltArticle *a = ult_art(e);
    const f32 lr = (f32)owner->posture.facing;
    const UltMotionDef *md = ult_motion_def(w, owner, ult_cext(owner)->motion);
    const u64 k = md ? md->kind : 0;
    f32 ang = 11.0F, dir = lr;
    if (k == H("item_light_throw_b") || k == H("item_light_throw_b4") || k == H("item_light_throw_air_b") || k == H("item_light_throw_air_b4")) dir = -lr;
    else if (k == H("item_light_throw_hi") || k == H("item_light_throw_hi4") || k == H("item_light_throw_air_hi") || k == H("item_light_throw_air_hi4")) ang = 90.0F;
    else if (k == H("item_light_throw_lw") || k == H("item_light_throw_lw4") || k == H("item_light_throw_air_lw") || k == H("item_light_throw_air_lw4")) ang = 270.0F;
    f32 sn, cs;
    ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
    const f32 sp = CI_THROW_BASE * ult_fp(w, owner, "throw_item_speed_mul");
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, 0.0F);
    e->posture.facing = owner->posture.facing;
    e->situation = SM_AIR;
    a->speed[0] = dir * sp * cs;
    a->speed[1] = sp * sn;
    ci_set(w, e, ULT_IS_CROWN_THROW, "throw");
    CI_ANG(a) = 0.0F;
    CI_SPIN(a) = CI_SPIN0;
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = 6.0F, hb->angle = 50, hb->kbg = 100.0F, hb->bkb = 30.0F, hb->wkb = 0.0F, hb->radius = 3.5F;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->move = -1;
    hb->instance = 0;
    a->hb_attr[0] = H("collision_attr_normal");
    a->power_mul = CI_THROW_POWER;
    a->no_stale = 1;
    a->fresh = 1;
    ult_ext(owner)->holds_item = 0;
}

// Its hit (fn_6c1840): back against its flight at hit_spd_x, up at hit_spd_y, the spin halved (kinetic_energy_rot x 0.5)
static void ci_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_IS_CROWN_THROW) return;
    s32 lag = 0;   // (it stops for the attacker hitlag, the victim's stop less one, as the thrown bomb: sp_krool_crown_fox 753 .. 764)
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
    }
    a->hitlag = lag;
    const f32 hx = ult_vl(w, e, "param_itemcrown", "hit_spd_x");
    a->speed[0] = a->speed[0] > 0.0F ? -hx : hx;
    a->speed[1] = ult_vl(w, e, "param_itemcrown", "hit_spd_y");
    CI_SPIN(a) *= 0.5F;
}

static void ci_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (KC_END(a)) { remove_weapon(w, e); return; }
    if (a->frozen) return;
    if (CI_TAKEN(a) == 2) {   // (its owner's handler of the frame after the search's hit)
        Entity *own = ci_owner(w, e);
        if (own) ult_krool_crown_back(w, own, true, ULT_KROOL_ST_GET);
    }
    if (CI_TAKEN(a) && --CI_TAKEN(a) == 0) { remove_weapon(w, e); return; }
    a->status_frame++;
    if (a->status == ULT_IS_CROWN_RESPAWN) {
        if (--CI_WAIT(a) > 0) return;
        Entity *own = ci_owner(w, e);
        if (!own) { remove_weapon(w, e); return; }
        // (main of WAIT_RESPAWN: beside him, 20 + half his ground width out on the side with a floor under it (both: a coin toss in the game; the side he faces here), 20 up)
        const f32 lr = (f32)own->posture.facing, off = 25.0F;   // (20 + half his ground width: the width is the map collision box we do not read, taken 10; tier 4)
        f32 fd = 0.0F;
        const f32 sx = env_floor_below(w, (Vec2){ own->posture.pos.x + lr * off, own->posture.pos.y + 20.0F }, &fd) >= 0 ? lr : -lr;
        e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + sx * off, own->posture.pos.y + 20.0F, 0.0F);
        a->visible = 1;
        CI_ONLY(a) = (s32)ult_vl(w, e, "param_itemcrown", "spawn_frame_get_krool_only");
        (void)ult_wk_set_int(ult_ext(own), ULT_KROOL_INT_GET_SKIP, (s32)ult_vl(w, own, "param_special_s", "special_s_get_motion_skip_frame"));
        e->art.credit = (s8)entity_index(w, own);
        ci_set(w, e, ULT_IS_CROWN_FALL, "fall");
        return;
    }
    if (a->status == ULT_IS_CROWN_LOST) {   // (LOST's end: gone, and its owner wears the crown again: 0x1b609402fc)
        Entity *own = ci_owner(w, e);
        remove_weapon(w, e);
        if (own && ult_krool_crown_dropped(own)) ult_krool_crown_back(w, own, false, 0);
        return;
    }
    a->frame += 1.0F;
    if (CI_ONLY(a) > 0) CI_ONLY(a)--;
    if (a->status == ULT_IS_CROWN_LANDING && ++CI_LAND(a) > (s32)ult_vl(w, e, "param_itemcrown", "delete_frame")) { ci_set(w, e, ULT_IS_CROWN_LOST, "lost"); return; }
}

static void ci_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_IS_CROWN_HAVE) {   // in its holder's hand; dropped when the holder is hit or gone (as the bomb's: divergence ult.item.drop)
        Entity *own = pk_holder(w, e);
        const s32 st = own ? ult_cext(own)->status : UST_DEAD;
        if ((st >= UST_DAMAGE && st <= UST_DAMAGE_FALL) || st == UST_DEAD || st == UST_STANDBY || st == UST_REBIRTH) {
            if (own) ult_ext(own)->holds_item = 0;
            ci_set(w, e, ULT_IS_CROWN_FALL, "fall");
            return;
        }
        pk_hold_place(w, e, own);
        return;
    }
    if (a->status == ULT_IS_CROWN_LANDING) {
        a->speed[0] = a->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        ci_search(w, e);
        return;
    }
    if (a->status != ULT_IS_CROWN_FALL && a->status != ULT_IS_CROWN_THROW) return;
    const f32 brake = ult_vl(w, e, "param_itemcrown", "brake_x"), lim = ult_vl(w, e, "param_itemcrown", "spd_max_y");
    if (a->status_frame > 1 || a->status == ULT_IS_CROWN_FALL) {   // (THROW's first record shows its first speed: sp_krool_crown_fox 747)
        a->speed[0] = a->speed[0] > brake ? a->speed[0] - brake : a->speed[0] < -brake ? a->speed[0] + brake : 0.0F;
        a->speed[1] -= ult_vl(w, e, "param_itemcrown", "acl_y");
        if (a->speed[1] < -lim) a->speed[1] = -lim;
    }
    if (a->status == ULT_IS_CROWN_THROW && a->status_frame > 1) CI_ANG(a) += CI_SPIN(a);
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    f32 fd = 0.0F;
    const Stage *st = world_stage(w);
    if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0 && e->posture.pos.y <= e->posture.pos_prev.y + fd + 0.01F) {
        e->posture.pos.y = e->posture.pos_prev.y + fd + 0.01F;   // (it lies 0.01 over the line, as a fighter: sp_krool_crown_drop 616)
        e->situation = SM_GROUND;
        hitbox_clear_all(&e->hit);
        Entity *own = world_entity(w, e->art.spawner);
        if (own) e->art.credit = (s8)entity_index(w, own);   // (the landed crown is its maker's again: sp_krool_crown_fox 799)
        CI_LAND(a) = 0;
        ci_set(w, e, ULT_IS_CROWN_LANDING, "landing");   // (the landing's record shows the speed of the step, the next 0: sp_krool_crown_jump 616 / 617)
    } else if (st && e->posture.pos.y < st->blast.bottom) {
        ci_respawn_start(w, e);
        return;
    }
    ci_search(w, e);
}

// THROW's box: CI_BOX_R from its place, turned by the spin along its facing
static void ci_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    (void)w;
    Hitbox *hb = &e->hit.hb[0];
    if (hb->state == SM_HB_OFF) return;
    f32 sn, cs;
    ult_sincos(CI_ANG(a) * (ULT_PI / 180.0F), &sn, &cs);
    const Vec3 p = v3(e->posture.pos.x + (f32)e->posture.facing * CI_BOX_R * sn, e->posture.pos.y + CI_BOX_R * cs, 0.0F);
    if (hb->state == SM_HB_NEW) hb->pos = hb->pos_prev = p, hb->state = SM_HB_FIRST;
    else hb->pos_prev = hb->pos, hb->pos = p, hb->state = SM_HB_SWEPT;
}

// K. Rool's stock ends (main+0xC08430 / +0xC041C0: the crown article removed, the item with it): both are listed in the frame of DEAD and gone in the next (sp_krool_crown_jump 719 / 720)
void ult_krool_crown_articles_end(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (x->kind != SM_KIND_ARTICLE || x->game != SM_GAME_ULTIMATE || (!cr_kind(x->art.kind) && !ci_kind(x->art.kind)) || ult_art(x)->ended) continue;
        if (world_entity(w, x->art.spawner) == owner) KC_END(ult_art(x)) = 1;
    }
}

// K. Rool's Propellerpack (a prop: ult_article_props_defs.inc) carries an attack in its fly / fly_wind game scripts (a capsule of 6 from (2, 0, 0) to (-2, 0, 0) on WingL1, damage 3,
// angle 80, kbg 30, bkb 90; claim ult.krool.backpack): the box rides the pack model's WingL1 joint over its own motion, the model laid at its owner's place as the prop's motions
// are (+z along the facing); the capsule's far end turns with the joint as the Crownerang's (cr_place). The record's place of the pack itself is not its owner's (a joint of
// his we did not find: divergence ult.krool.backpack-place).
static void kbp_place(World *w, Entity *e)
{
    const UltArticle *a = ult_cart(e);
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    const f32 lr = (f32)own->posture.facing;
    const UltChar *c = ult_char(w, e);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        f32 t[12] = { 0 };
        if (!ult_wpath_get(c, H("backpack"), H("wingl1"), a->motion, a->frame, t)) continue;
        const f32 o1[3] = { hb->offset.x, hb->offset.y, hb->offset.z }, o2[3] = { hb->offset2.x, hb->offset2.y, hb->offset2.z };
        f32 p1[3], p2[3];
        for (int k = 0; k < 3; k++) {
            p1[k] = t[k] + t[3 + 3 * k] * o1[0] + t[4 + 3 * k] * o1[1] + t[5 + 3 * k] * o1[2];
            p2[k] = t[k] + t[3 + 3 * k] * o2[0] + t[4 + 3 * k] * o2[1] + t[5 + 3 * k] * o2[2];
        }
        const Vec3 q1 = v3(own->posture.pos.x - lr * p1[0], own->posture.pos.y + p1[1], own->posture.pos.z + lr * p1[2]);
        const Vec3 q2 = v3(own->posture.pos.x - lr * p2[0], own->posture.pos.y + p2[1], own->posture.pos.z + lr * p2[2]);
        if (hb->shape == SM_SHAPE_CAPSULE) {
            hb->pos = q1, hb->pos_prev = q2;
            hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
        } else if (hb->state == SM_HB_NEW) {
            hb->pos = hb->pos_prev = q1, hb->state = SM_HB_FIRST;
        } else {
            hb->pos_prev = hb->pos, hb->pos = q1, hb->state = SM_HB_SWEPT;
        }
    }
}
