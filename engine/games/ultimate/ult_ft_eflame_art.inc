// ult_ft_eflame_art.inc — Pyra's flying sword (research/ultimate/status_interpreter.md section 26b). Included by ult_article.c after ult_article_breath.inc.

// --- Pyra's sword (WEAPON_KIND_EFLAME_ESWORD 0x24C; claims ult.eflame.esword-*) ------------------------------------------------------------------------------------------------------
// ref: lua2cpp_eflame WEAPON_EFLAME_ESWORD_STATUS_KIND_HAVE (0), SPECIAL_S_FLY (1; main +0x1c3a0), SPECIAL_S_ROTATE (3; +0x1d840) and SPECIAL_S_BACK (4; +0x1ddc0), the fighter's side special
// (game_specials: ArticleModule::shoot(ESWORD) at frame 14), param_esword. The sword is held from the first record (its place is the hand's HaveR joint, not compared) and is let go by the shoot:
//  FLY    the motion movel / mover (flicked: 0xbdf7f2e8b / 0xb257013e8; not: 0x583a7027c / 0x579a83f1f), its game script (rate 1.3, hitboxes on "top"). The first update moves it first_speed_x along its
//         facing (the NORMAL energy, then off, the vel shown 0); the rest is the animation's translation, the HaveR bone's path over the frames the update plays, times the model's 1.112 and the param's
//         flick_speed_x_mul 1.5 (ult.eflame.esword-fly: equal to the trace to the f32 bit over the 24 updates). The motion ends at 30 frames: ROTATE.
//  ROTATE the motion "rotate" (d01specials1, 65 frames) drifting rotate_speed_x along its facing; its script rides the Sword1 bone (ids 1 .. 6, capsules at 2.5 / 6 / 9.5 along the blade, the
//         spheres of its last swing) and "top" (the pull). At the motion's end: BACK.
//  BACK   the motion "back": starts straight up at back_speed, speeds up back_accel a tick to back_speed_max and turns toward the fighter's catch point by at most back_angle_speed degrees a tick;
//         caught when the next place is within the two catch radii of the point: the fighter enters SPECIAL_S_CATCH (490), the sword is listed once more and a new held one takes its place.
// pkw[0]: flicked, pkw[1]: the bone mask of the hitboxes (bit i: slot i rides Sword1), pkw[2]: this update is the status' first, pkw[3]: slots a script has just made, pkw[4]: caught, pkf[0]: BACK's
// heading (degrees), pkf[1]: its speed.
#define EW_K 1.112F            // the sword's model is 1.112 times its animation: the bones' places and the flight's steps (param flick_speed_x_mul 1.5 x 1.112 = the 1.668 fitted to the flicked flight), claim ult.eflame.esword-scale
#define EW_TARGET_DY 8.896F    // the catch point above the fighter's place (param catch_pos_offset_y 8 + 0.896 of the top joint, a fit of sp_eflame_art 601 .. 611)
#define EW_STATE_CATCH 490     // FIGHTER_EFLAME_STATUS_KIND_SPECIAL_S_CATCH

// the fighter's FIGHTER_EFLAME_INSTANCE_WORK_ID_FLAG_SPECIAL_S_FLICK (0x200000E3: set by the side special's start when the stick was flicked) is the sword's FLICK
static bool ew_flick(const Entity *own)
{
    bool v = false;
    return own && own->kind == SM_KIND_FIGHTER && ult_wk_get_flag(ult_cext(own), 0x200000E3u, &v) && v;
}

static void ew_hand(World *w, Entity *owner, Entity *e)
{
    const UltChar *oc = ult_char(w, owner);
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, owner, m);
    for (u32 b = 0; b < nb && b < oc->skel.njoints; b++)
        if (oc->bone_hash[b] == H("haver")) e->posture.pos = e->posture.pos_prev = v3(m[b].m[3][0], m[b].m[3][1], 0.0F);
}

// The held sword plays its 20-frame idle clip from the update it is made on, one frame a tick, standing still in its owner's hit stop (claim ult.eflame.esword-held-clip)
static void ew_held_clip(Entity *own, UltArticle *a)
{
    const bool ok = own && own->kind == SM_KIND_FIGHTER;
    if (ok && ult_cext(own)->stopped) {   // (the owner's own hit stop creeps its motion; the sword stands, and takes the creep out of the step that ends the stop: sp_eflame_hit 356 steps 0.8334 as the fighter's 6.1667 -> 7.0001)
        a->pkf[2] = ult_cext(own)->frame;
        a->pkw[6] = 1;
        return;
    }
    f32 step = 1.0F;
    if (a->pkw[6] && ok) {
        f32 d = ult_cext(own)->frame - a->pkf[2];
        if (d > 0.0F && d < 1.0F) step = d;
    }
    a->pkw[6] = 0;
    a->frame += step;
    if (a->frame >= 20.0F) a->frame -= 20.0F;
}

// A Photon Edge clone's sword rides the clone's HaveR joint: the joint's path over the clone's slash clip (special_s<N>, the weapon's motion list on the fighter's skeleton, sampled at load), put
// where the clone stands; the clip's Trans bone displaces the model (the slash is not a moving motion), so the sword leads the clone by the slash's lunge (claim ult.elight.esword-clone-hand)
static void ew_clone_hand(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const Entity *cl = NULL;
    for (s32 i = 0; i < w->nentities && !cl; i++) {
        const Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && o->art.kind == ULT_WK_ELIGHT_BUNSHIN && (s32)o->art.id + 1 == a->pkw[5]) cl = o;
    }
    if (!cl) return;
    f32 t[12];
    if (!ult_wpath_get(ult_char(w, e), H("bunshin"), H("haver"), ult_cart(cl)->motion, ult_cart(cl)->frame, t)) return;
    f32 lr = (f32)cl->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(cl->posture.pos.x + lr * t[2], cl->posture.pos.y + t[1], 0.0F);
}

static void ew_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    e->posture.facing = 0;   // (a held sword has none: the trace's 0.0)
    e->situation = SM_AIR;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->init_life = a->life = 0;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    set_status(w, e, ULT_WS_ESWORD_HAVE);
}

// the sword's motion by its kind hash: the game script is the motion list's
static void ew_motion(World *w, Entity *e, u64 motion)
{
    UltArticle *a = ult_art(e);
    u64 script = 0;
    hitbox_clear_all(&e->hit);
    a->pkw[1] = 0;
    a->rate = 1.0F;
    if (!ult_wpath_motion(ult_char(w, e), H("esword"), motion, &script, NULL, NULL)) {
        a->motion = motion;
        a->frame = 0.0F;
        return;
    }
    // the script from its frame 0 on the new frame's clock: a wait for frame F ends on the update whose animation frame has reached F, several in one update (the sword's scripts step on
    // the frame just reached, not a frame behind as the other weapons': 504's frame(13) at 13.000001, 508's frames 17 and 18 together; claim ult.eflame.esword-script-clock)
    const UltChar *c = ult_char(w, e);
    u64 ag = ult_h40("eflame_esword");
    ScriptId sid = 0;
    for (u32 i = 0; i < c->nascripts && !sid; i++)
        if (c->ascripts[i].agent == ag && c->ascripts[i].name == script) sid = c->ascripts[i].script;
    a->motion = motion;
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    if (sid) {
        script_start(&e->scripts[0], sid, 1.0F, 0.0F, false);
        script_step(w, e, &e->scripts[0], 1.0F, -1.0F);
    }
}

static void ew_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    a->speed[0] = a->speed[1] = 0.0F;
    a->pkw[2] = 1;
    if (status == ULT_WS_ESWORD_HAVE) {
        hitbox_clear_all(&e->hit);
        a->motion = 0x47dee83e5ULL;
        a->frame = 0.0F;
        return;
    }
    f32 lr = (f32)e->posture.facing;
    if (status == ULT_WS_ESWORD_FLY) {
        bool fl = a->pkw[0] != 0;
        u64 mk = lr > 0.0F ? (fl ? 0xb257013e8ULL : 0x579a83f1fULL) : (fl ? 0xbdf7f2e8bULL : 0x583a7027cULL);
        ew_motion(w, e, mk);
        a->speed[0] = lr * ult_vl(w, e, "param_esword", fl ? "first_flick_speed_x" : "first_speed_x");
        a->speed[1] = ult_vl(w, e, "param_esword", fl ? "first_flick_speed_y" : "first_speed_y");
    } else if (status == ULT_WS_ESWORD_ROTATE) {
        ew_motion(w, e, H("rotate"));
        a->speed[0] = lr * ult_vl(w, e, "param_esword", "rotate_speed_x");
    } else if (status == ULT_WS_ESWORD_BACK) {
        ew_motion(w, e, H("back"));
        a->pkf[0] = 90.0F;
        a->pkf[1] = ult_vl(w, e, "param_esword", "back_speed");
        a->speed[1] = a->pkf[1];   // (shown on the record of the change; the first move comes with the next update)
    }
}

// the sword's ArticleModule::shoot: let go of the hand
static bool ew_shoot(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_ESWORD_HAVE) return true;
    e->posture.facing = owner->posture.facing;
    a->pkw[0] = ew_flick(owner);
    set_status(w, e, ULT_WS_ESWORD_FLY);
    a->fresh = 1;
    return true;
}

// the animation's translation of one tick: the HaveR path over the motion, from frame f0 to f1 (model x side, y up, z forward)
static bool ew_path_step(World *w, const Entity *e, u64 motion, f32 f0, f32 f1, f32 d[3])
{
    f32 t0[12], t1[12];
    const UltChar *c = ult_char(w, e);
    if (!ult_wpath_get(c, H("esword"), H("haver"), motion, f0, t0) || !ult_wpath_get(c, H("esword"), H("haver"), motion, f1, t1)) return false;
    for (int i = 0; i < 3; i++) d[i] = t1[i] - t0[i];
    (void)w;
    return true;
}

static void ew_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (a->pkw[4]) { remove_weapon(w, e); return; }   // (caught on the last update)
    if (e->art.kind == ULT_WK_ELIGHT_ESWORD) {   // Mythra's: only held; a clone's goes when the clone does
        if (a->pkw[5]) {
            ew_held_clip(own, a);   // (a clone's sword stands still with its fighter's hit stop too)
            bool alive = false;
            for (s32 i = 0; i < w->nentities && !alive; i++) {
                const Entity *o = &w->entities[i];
                alive = o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && o->art.kind == ULT_WK_ELIGHT_BUNSHIN && (s32)o->art.id + 1 == a->pkw[5] && !ult_cart(o)->ended;
            }
            if (!alive) remove_weapon(w, e);
        } else if (a->status == ULT_WS_ESWORD_HAVE && own && own->kind == SM_KIND_FIGHTER) {
            ew_held_clip(own, a);   // (its place is the hand's, taken in ew_place: Mythra's own sword is in HaveR too, claim ult.elight.esword-hand)
        }
        return;
    }
    if (a->status == ULT_WS_ESWORD_HAVE) {   // held: the hand's place of this update (the shoot lets go of it where it stood)
        ew_held_clip(own, a);
        return;
    }
    if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return; }
    hitbox_tick_records(&e->hit);   // (ATTACK's rehit rate: a record lapses after that many updates, the hit stop's not counted: sp_eflame_art 538 .. 548)
    f32 lr = (f32)e->posture.facing, was = a->frame, len = 0.0F;
    bool first = a->pkw[2] != 0;
    a->pkw[2] = 0;
    (void)ult_wpath_motion(ult_char(w, e), H("esword"), a->motion, NULL, NULL, &len);
    f32 nf = was + a->rate;
    bool over = len > 0.0F && nf >= len && a->status != ULT_WS_ESWORD_BACK;
    if (a->status == ULT_WS_ESWORD_FLY) {
        f32 d[3] = { 0, 0, 0 };
        if (first) {   // the NORMAL energy's one step; the vel shown that record is 0
            e->posture.pos.x += a->speed[0];
            e->posture.pos.y += a->speed[1];
            a->speed[0] = a->speed[1] = 0.0F;
        } else if (ew_path_step(w, e, a->motion, was, over ? len : nf, d)) {
            bool fl = a->pkw[0] != 0;
            a->speed[0] = lr * EW_K * ult_vl(w, e, "param_esword", fl ? "flick_speed_x_mul" : "speed_x_mul") * d[2];
            a->speed[1] = EW_K * ult_vl(w, e, "param_esword", fl ? "flick_speed_y_mul" : "speed_y_mul") * d[1];
            e->posture.pos.x += a->speed[0];
            e->posture.pos.y += a->speed[1];
        }
    } else if (a->status == ULT_WS_ESWORD_ROTATE) {
        e->posture.pos.x += a->speed[0];
    } else if (a->status == ULT_WS_ESWORD_BACK) {
        f32 tx = own->posture.pos.x, ty = own->posture.pos.y + EW_TARGET_DY;
        {
            f32 want = ult_atan2(ty - e->posture.pos.y, tx - e->posture.pos.x) * (180.0F / ULT_PI), cur = a->pkf[0], dd = want - cur;
            while (dd > 180.0F) dd -= 360.0F;
            while (dd < -180.0F) dd += 360.0F;
            f32 lim = ult_vl(w, e, "param_esword", "back_angle_speed");
            dd = dd > lim ? lim : dd < -lim ? -lim : dd;
            a->pkf[0] = cur + dd;
            a->pkf[1] += ult_vl(w, e, "param_esword", "back_accel");
            f32 mx = ult_vl(w, e, "param_esword", "back_speed_max");
            if (a->pkf[1] > mx) a->pkf[1] = mx;
            f32 sn, cs;
            ult_sincos(a->pkf[0] * (ULT_PI / 180.0F), &sn, &cs);
            a->speed[0] = a->pkf[1] * cs;
            a->speed[1] = a->pkf[1] * sn;
            e->posture.pos.x += a->speed[0];
            e->posture.pos.y += a->speed[1];
        }
    }
    a->frame = nf;
    if (a->status == ULT_WS_ESWORD_BACK) {   // (caught: within the two radii of the catch point)
        f32 tx = own->posture.pos.x, ty = own->posture.pos.y + EW_TARGET_DY;
        f32 dx = tx - e->posture.pos.x, dy = ty - e->posture.pos.y;
        if (sm_sqrtf(dx * dx + dy * dy) < ult_vl(w, e, "param_esword", "esword_catch_radius") + ult_vl(w, e, "param_esword", "eflame_catch_radius")) {
            e->posture.pos.x = tx, e->posture.pos.y = ty;
            a->speed[0] = a->speed[1] = 0.0F;
            ult_change_status(w, own, EW_STATE_CATCH);
            a->pkw[4] = 1;   // (gone after this record: the log lists the caught sword and the new one together, sp_eflame_art 611)
            (void)ult_article_generate(w, own, ULT_EFLAME_ARTICLE_ESWORD);   // (the new held sword: another object, made as this one goes)
            return;
        }
    }
    script_step(w, e, &e->scripts[0], a->rate, a->frame - 1.0F);
    if (over) {
        if (a->status == ULT_WS_ESWORD_FLY) set_status(w, e, ULT_WS_ESWORD_ROTATE);
        else if (a->status == ULT_WS_ESWORD_ROTATE) set_status(w, e, ULT_WS_ESWORD_BACK);
    }
}

// a hit on a fighter: the sword stops for the victim's stop (the log shows the same count on both)
static void ew_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.outcome & SM_AOUT_SHIELD) {   // (the sword stops on a shield it hit for the shield's stop less one: items.hitlag 2 beside the shield's 3, sp_eflame_w50e_shield 356; claim ult.w51f.sword-shield)
        if (a->shield_victim >= 0 && a->shield_victim < w->nentities && w->entities[a->shield_victim].game == SM_GAME_ULTIMATE) {
            s32 st = ult_cext(&w->entities[a->shield_victim])->stop_damage;
            a->hitlag = st > 1 ? st - 1 : 0;
        }
        return;
    }
    // (the pull's box has no damage, no hitlag and is flinchless: it leaves no stop on either side, nor a stop in the victim's log to read)
    bool dmg = false;
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if ((a->rec_new[i] != 0) && e->hit.hb[i].damage > 0.0F) dmg = true;
    if (dmg) a->hitlag = t3_victim_lag(w, e);
}

// The ATTACK a script makes: which bone it rides (bit i of pkw[1]: slot i on Sword1, else the "top" node)
static void ew_attack_note(Entity *e, const u32 *args, u32 nargs)
{
    UltArticle *a = ult_art(e);
    if (nargs < 11) return;
    u32 id = args[6];
    u64 bone = ((u64)(args[9] & 0xFF) << 32) | args[10];
    if (id >= SM_HITBOXES) return;
    if (bone == H("sword1")) a->pkw[1] |= 1 << id;
    else a->pkw[1] &= ~(1 << id);
    a->pkw[3] |= 1 << id;   // (a new ATTACK on the slot: its first place has no sweep)
}

// The hitboxes' places: "top" is the sword's place (z along the flight), Sword1 the bone's path over the motion, turned to the sword's facing (the Roller's mapping: model z forward, y up, x side)
static void ew_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_WS_ESWORD_HAVE) {   // held: the hand's place after the fighter's motion of this update (a status change shows its first pose at once, claim ult.eflame.esword-held-place)
        Entity *own = world_entity(w, e->art.spawner);
        if (a->pkw[5]) ew_clone_hand(w, e);
        else if (own && own->kind == SM_KIND_FIGHTER) ew_hand(w, own, e);
        return;
    }
    f32 lr = (f32)e->posture.facing;
    const UltChar *c = ult_char(w, e);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        Vec3 p1, p2;
        f32 t[12];
        if ((a->pkw[1] >> i & 1) && ult_wpath_get(c, H("esword"), H("sword1"), a->motion, a->frame, t)) {
            f32 o1[3] = { hb->offset.x, hb->offset.y, hb->offset.z }, o2[3] = { hb->offset2.x, hb->offset2.y, hb->offset2.z }, q1[3], q2[3], th[12] = { 0 };
            if (a->status == ULT_WS_ESWORD_FLY) (void)ult_wpath_get(c, H("esword"), H("haver"), a->motion, a->frame, th);   // (the flight's model has its HaveR translation moved into the sword's own place: the energy took it)
            for (int k = 0; k < 3; k++) {
                q1[k] = EW_K * (t[k] - th[k]) + t[3 + 3 * k] * o1[0] + t[4 + 3 * k] * o1[1] + t[5 + 3 * k] * o1[2];
                q2[k] = EW_K * (t[k] - th[k]) + t[3 + 3 * k] * o2[0] + t[4 + 3 * k] * o2[1] + t[5 + 3 * k] * o2[2];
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
        } else if (hb->state == SM_HB_NEW || (a->pkw[3] >> i & 1)) {
            hb->pos = hb->pos_prev = p1;
            hb->state = SM_HB_NEW;
        } else {
            hb->pos_prev = hb->pos;
            hb->pos = p1;
        }
        hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
    }
    a->pkw[3] = 0;
}

// A Photon Edge clone's sword: made with the clone (the next object id), gone with it (pkw[5] = the clone's id + 1)
static void ew_clone_sword(World *w, Entity *owner, const Entity *clone)
{
    Entity *s = ult_article_generate(w, owner, ULT_ELIGHT_ARTICLE_ESWORD);
    if (s) ult_art(s)->pkw[5] = (s32)clone->art.id + 1;
}

// The clone is gone: so is its sword, on the same record
static void ew_clone_gone(World *w, const Entity *clone)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && o->art.kind == ULT_WK_ELIGHT_ESWORD && ult_cart(o)->pkw[5] == (s32)clone->art.id + 1) ult_art(o)->ended = 1;
    }
}
