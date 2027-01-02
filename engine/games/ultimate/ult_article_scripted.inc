// ult_article_scripted.inc — research/ultimate/status_interpreter.md section 53d: Byleth's axe (Aymr, the down special) is a weapon with a script of its own
// (master_axe, game_speciallw / game_specialairlw: one ATTACK on its model's HaveR bone at frame 61). The axe follows its fighter (its place is his) and its animation is the
// weapon model's own: the box rides the model's HaveR bone over that animation (claim ult.master.axe-hit). Included at the end of ult_article.c (it uses that file's statics).
// PB-W-U-DESYNC3: Corrin's lance (kamui_spearhand: the forward smash's game_attacks4, the Dragon Lunge's game_specialsattack / _airsattack) is the same kind of weapon: its
// scripts' boxes ride the lance model's Drag2 / Drag6 / Drag7 / Drag8 over its own motion, which shows the fighter's frame (claim ult.kamui.lance-hit).

// the kinds with a script and boxes of their own (the other props stay models)
static bool mw_kind(s32 kind) { return kind == ULT_WK_MASTER_AXE || kind == ULT_WK_KAMUI_SPEARHAND || kind == ULT_WK_NESS_YOYO_HEAD || kind == ULT_WK_BAYO_WWARM || kind == ULT_WK_BAYO_WWLEG || kind == ULT_WK_PICKEL_PUSHOBJECT; }

// The weapon model's path part (ult_match.c load_wpaths: fighter/master/{model,motion}/axe, fighter/kamui/{model,motion}/spearhand)
static u64 mw_part(s32 kind)
{
    return kind == ULT_WK_KAMUI_SPEARHAND ? H("spearhand") : kind == ULT_WK_NESS_YOYO_HEAD ? H("yoyohead") : kind == ULT_WK_BAYO_WWARM ? H("wickedweavearm") : kind == ULT_WK_BAYO_WWLEG ? H("wickedweaveleg") : kind == ULT_WK_PICKEL_PUSHOBJECT ? H("pushobject") : H("axe");
}

// Ness's yo-yo head: its place is Ness's Throw joint. HAVE holds it there (the generate's link), SHOT moves it each frame by the change of Throw's place from Top's
// (ref: lua2cpp_ness WEAPON_NESS_YOYO_HEAD SHOT exec +0x2a110: sv_kinetic_energy::set_speed of that change over the owner's scale), TAKEUP ties its Attach to Throw again
// (main +0x2c7b0: set_model_constraint_pos_ort(Attach, Throw) with an offset it eases out over 5 frames). SHOT_FALL (the smash's hold) hangs it on the string's end, which is
// not modelled: it stays on Throw. The head faces away from Ness (the damage logs' lr is 1 for Ness facing left: the down smash's ATTACK_LR_CHECK_B box at frame 22 launches
// forward of Ness, fx sweep ness dsmash 1386). The probe does not list the head, so the place is read off the hits only (claim ult.ness.yoyo-hit)
static Vec3 yy_place(World *w, const Entity *e)
{
    const Entity *own = world_entity(w, e->art.spawner);
    Vec3 p = e->posture.pos;
    if (own && own->kind == SM_KIND_FIGHTER && ult_joint_world(w, own, H("throw"), &p)) p.z = 0.0F;
    return p;
}

// the bones a box may ride (index + 1 in 3 bits a slot of pkw[4]; 0: the model's `top`)
static const char *const kMwBone[] = { "haver", "drag2", "drag6", "drag7", "drag8", "push" };   // (push: Steve's piston, its box rides the piston's head)

// ArticleModule::change_motion: the motion's own game script starts (its name is in the motion list: the weapon's agent holds the script by that hash)
static void mw_start(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    const UltWeaponDef *d = weapon_def(e->art.kind);
    // The lance's stick (Corrin's SPECIAL_S_WALL, its game script's frame 0 changes the lance's motion to special_s_wall) comes after the lance's own step of the
    // tick, which ran the lunge script's frame 9 (game_specialairsattack: the stab's two boxes and PIERCE_GROUND). change_motion clears no box: they stay until the wall
    // script's frame 1 clears them, on the next record, or after the hit's stop when they hit (sp_kamui_pierce_28 382 / sp_kamui_pierce_24 382 .. 392). Claim ult.kamui.lance-stab-keep
    const bool lance_wall = e->art.kind == ULT_WK_KAMUI_SPEARHAND && (a->motion == H("special_s_wall") || a->motion == H("special_air_s_wall"));
    if (!lance_wall) {
        hitbox_clear_all(&e->hit);
        a->pkw[1] = 0;
    }
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    u64 sh = 0;
    ScriptId sid = 0;
    if (d && ult_wpath_motion(c, mw_part(e->art.kind), a->motion, &sh, NULL, NULL)) sid = ult_article_script_h(c, d->agent, sh);
    if (e->art.kind == ULT_WK_KAMUI_SPEARHAND) {   // (the lance's motion shows the fighter's frame, its script runs from 0 at the change: the forward smash's boxes 8 records after it, fx sweep kamui fsmash 1071 / 1079)
        const Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER) a->frame = ult_cext(own)->frame;
        a->rate = 1.0F;
        a->pkf[7] = 0.0F;
        if (!lance_wall) a->pkw[4] = 0;   // (the stab's boxes keep their bones)
        if (sid) {
            script_start(&e->scripts[0], sid, a->rate, 0.0F, false);
            script_step(w, e, &e->scripts[0], a->rate, -a->rate);
        }
        return;
    }
    if (sid) {
        script_start(&e->scripts[0], sid, a->rate, 0.0F, false);   // (a resume at a later frame starts the script at 0 and waits to the frame by its absolute waits)
        script_step(w, e, &e->scripts[0], a->rate, a->frame - a->rate);
    }
}

// the axe's update: it stands where its fighter does, its motion runs with the fighter's clock and stands still through his hit stop
static void mw_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    a->frozen = 0;
    e->situation = SM_AIR;
    if (own && own->kind == SM_KIND_FIGHTER) {
        // (the yo-yo rides Ness's Throw joint: mw_place; Bayonetta's Wicked Weave limbs stay where they were made, ww_generate)
        if (e->art.kind != ULT_WK_NESS_YOYO_HEAD && e->art.kind != ULT_WK_BAYO_WWARM && e->art.kind != ULT_WK_BAYO_WWLEG) e->posture.pos = own->posture.pos;
        e->posture.facing = e->art.kind == ULT_WK_NESS_YOYO_HEAD ? -own->posture.facing : own->posture.facing;   // (the yo-yo head faces away from Ness: yy_place)
        if (ult_cext(own)->stopped && ult_cext(own)->stopped_by_hit) {   // (sp_master_dhit 401 .. 413: the frame stays 62 through the fighter's 25 stopped ticks)
            a->frozen = 1;
            for (u32 i = 0; i < SM_HITBOXES; i++)
                if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].pos_prev = e->hit.hb[i].pos;
            return;
        }
    }
    // Steve's piston: it goes with the throw (the scripts' remove_exist at frame 44 / 47; a throw cut short takes it too), and it stands still while he does (the thrown
    // fighter's stop after the piston's hit holds his throw: pk_piston_holds)
    if (e->art.kind == ULT_WK_PICKEL_PUSHOBJECT) {
        if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status != UST_THROW) {
            remove_weapon(w, e);
            return;
        }
        if (ult_cext(own)->stopped) {
            a->frozen = 1;
            for (u32 i = 0; i < SM_HITBOXES; i++)
                if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].pos_prev = e->hit.hb[i].pos;
            return;
        }
    }
    hitbox_tick_records(&e->hit);
    if ((e->art.kind == ULT_WK_BAYO_WWARM || e->art.kind == ULT_WK_BAYO_WWLEG) && (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status < 0x2D || ult_cext(own)->status > UST_ATTACK_HI4)) {
        remove_weapon(w, e);   // (the limb goes with its smash: ATTACK_S4_START .. ATTACK_HI4; the game's own end, its INTERRUPTION status and REMOVE flag, is not traced)
        return;
    }
    if (e->art.kind == ULT_WK_KAMUI_SPEARHAND) {   // (the motion: the fighter's frame; the script: its own clock, pkf[7], at its FT_MOTION_RATE)
        if (own && own->kind == SM_KIND_FIGHTER) a->frame = ult_cext(own)->frame;
        f32 was = a->pkf[7];
        a->pkf[7] += a->rate;
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    f32 was = a->frame;
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, was);
}

// The ATTACK a script makes: which bone it rides (bit i of pkw[1]: slot i on HaveR, else the model's `top`), and the slot's first place has no sweep (pkw[3])
static void mw_attack_note(Entity *e, const u32 *args, u32 nargs)
{
    UltArticle *a = ult_art(e);
    if (nargs < 11) return;
    u32 id = args[6];
    u64 bone = ((u64)(args[9] & 0xFF) << 32) | args[10];
    if (id >= SM_HITBOXES || id >= 10) return;
    s32 b = 0;
    for (u32 k = 0; k < sizeof kMwBone / sizeof kMwBone[0]; k++)
        if (bone == H(kMwBone[k])) b = (s32)k + 1;
    if (b) a->pkw[1] |= 1 << id;
    else a->pkw[1] &= ~(1 << id);
    a->pkw[4] = (a->pkw[4] & ~(7 << (3 * id))) | (b << (3 * id));
    a->pkw[3] |= 1 << id;
}

// The boxes' places: HaveR's place over the weapon's motion (the model's translation times the fighter's scale, the offset along the bone's unit axes), turned to the facing
// (model x side, y up, z forward: the Roller's mapping); claim ult.master.axe-hit, sp_master_dhit 400 / 401
static void mw_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing;
    const UltChar *c = ult_char(w, e);
    const Entity *own = world_entity(w, e->art.spawner);
    f32 sc = own && own->kind == SM_KIND_FIGHTER ? ult_fp(w, own, "scale") : 1.0F;
    Vec3 base = e->posture.pos;
    if (own && own->kind == SM_KIND_FIGHTER) base = own->posture.pos;   // (the record shows the fighter's place of the end of the tick: the fighters moved before the places)
    if (e->art.kind == ULT_WK_NESS_YOYO_HEAD) base = yy_place(w, e);   // (the yo-yo's own place: Ness's Throw joint; its box rides its Attach, the model's root)
    if (e->art.kind != ULT_WK_KAMUI_SPEARHAND) e->posture.pos = base;   // (the lance's own place is the fighter's Trans joint, t1_move; its bones stand on the fighter's place)
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        Vec3 p1, p2;
        f32 t[12];
        const s32 bi = i < 10 ? (a->pkw[4] >> (3 * i) & 7) : 0;
        if ((a->pkw[1] >> i & 1) && bi > 0 && ult_wpath_get(c, mw_part(e->art.kind), H(kMwBone[bi - 1]), a->motion, a->frame, t)) {
            f32 o1[3] = { hb->offset.x, hb->offset.y, hb->offset.z }, o2[3] = { hb->offset2.x, hb->offset2.y, hb->offset2.z }, q1[3], q2[3];
            for (int k = 0; k < 3; k++) {   // (the bone's axes without its scale: the lance's Drag6 stretches 2.35 along x at frame 18 of attack_s4_s, the box's capsule stays 11 long, fx sweep kamui fsmash 1079)
                f32 l = sm_sqrtf(t[3 + k] * t[3 + k] + t[6 + k] * t[6 + k] + t[9 + k] * t[9 + k]);
                if (l > 0.000001F) t[3 + k] /= l, t[6 + k] /= l, t[9 + k] /= l;
            }
            for (int k = 0; k < 3; k++) {
                q1[k] = sc * t[k] + t[3 + 3 * k] * o1[0] + t[4 + 3 * k] * o1[1] + t[5 + 3 * k] * o1[2];
                q2[k] = sc * t[k] + t[3 + 3 * k] * o2[0] + t[4 + 3 * k] * o2[1] + t[5 + 3 * k] * o2[2];
            }
            p1 = v3(base.x + lr * q1[2], base.y + q1[1], base.z - lr * q1[0]);
            p2 = v3(base.x + lr * q2[2], base.y + q2[1], base.z - lr * q2[0]);
        } else {
            p1 = v3(base.x + lr * hb->offset.z, base.y + hb->offset.y, base.z + lr * hb->offset.x);
            p2 = v3(base.x + lr * hb->offset2.z, base.y + hb->offset2.y, base.z + lr * hb->offset2.x);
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

// Link.send_event_nodes(LINK_NO_ARTICLE, event): the fighter's landing statuses tell the axe (SPECIAL_LW_LANDING_1 / _2 send 0x1c2942a423 / 0x1cb04bf599); the axe goes to its LANDING_1 / _2 status
// and plays the landing motion (sp_master_dhit_air 375: item state 4, motion special_lw_landing_1; the statuses WEAPON_MASTER_AXE_STATUS_KIND_*)
void ult_master_axe_event(World *w, Entity *owner, u64 event)
{
    s32 status = event == 0x1c2942a423ull ? 4 : event == 0x1cb04bf599ull ? 5 : event == 0x1a645976e2ull ? 0 : -1;
    if (status < 0) return;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (x->kind != SM_KIND_ARTICLE || x->game != SM_GAME_ULTIMATE || !mw_kind(x->art.kind) || !article_is(w, owner, x, ULT_MASTER_ARTICLE_AXE)) continue;
        UltArticle *a = ult_art(x);
        if (a->ended || a->status == status) continue;
        set_status(w, x, status);
        if (status == 0) {   // the resume (the fighter's SPECIAL_LW after a landing status or a turn, event 0x1a645976e2): the special's motion at the fighter's frame, its script from there
            a->motion = owner->situation == SM_GROUND ? H("special_lw") : H("special_air_lw");
            a->frame = ult_cext(owner)->frame;
            mw_start(w, x);
            continue;
        }
        a->motion = status == 4 ? H("special_lw_landing_1") : H("special_lw_landing_2");
        a->frame = 0.0F;
        a->pkw[1] = a->pkw[4] = 0;
        hitbox_clear_all(&x->hit);
        memset(&x->scripts[0], 0, sizeof x->scripts[0]);
    }
}

// The yo-yo's generate: lua2cpp_ness ATTACK_HI4_START / ATTACK_LW4_START init (+0x45e0) sends notify_event_msc_cmd 0x3182c12213, whose C++ makes the head (and the string, a
// model only, not made here) in HAVE; HAVE's main (+0x2b5f0) plays attack_hi4 with the up smash's flag ATTACK_HI, else attack_lw4, and its game script (game_attackhi4: the box
// on Attach at frame 11 under FT_MOTION_RATE 0.74; game_attacklw4: four boxes from frame 11) runs with it
void ult_ness_yoyo_generate(World *w, Entity *owner)
{
    Entity *e = ult_article_generate(w, owner, ULT_NESS_ARTICLE_YOYO_HEAD);
    if (!e) return;
    UltArticle *a = ult_art(e);
    ult_world(w)->items_spawned--;   // (the probe lists no head: it takes a cosmetic id, as the props do, and leaves the weapons' ordinal alone)
    e->art.id = PRP_ID0 + ult_world(w)->cosm_spawned++;
    a->motion = ult_cext(owner)->status == UST_ATTACK_HI4_START ? H("attack_hi4") : H("attack_lw4");
    a->frame = 0.0F;
    a->rate = 1.0F;
    e->posture.pos = e->posture.pos_prev = yy_place(w, e);
    e->posture.facing = -owner->posture.facing;
    mw_start(w, e);
}

// ArticleModule::change_status on the head: SHOT_FALL (the smash's hold, ATTACK_HI4_HOLD / ATTACK_LW4_HOLD main) plays attack_hi4_hold / attack_lw4_hold and its game script (the
// small repeated box, game_attackhi4charge); TAKEUP (the smash after the hold, ATTACK_HI4 / ATTACK_LW4 main: set_frame to the restart frame first) plays the smash's motion
// again from the frame it has (change_motion_inherit_frame). After no hold the head is on the smash's motion
// already and its script goes on
static bool yy_change_status(World *w, Entity *owner, s32 article_id, s32 status)
{
    if (article_id != ULT_NESS_ARTICLE_YOYO_HEAD || strcmp(ult_char(w, owner)->base.name, "ness")) return false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (x->kind != SM_KIND_ARTICLE || x->game != SM_GAME_ULTIMATE || x->art.kind != ULT_WK_NESS_YOYO_HEAD || !article_is(w, owner, x, article_id)) continue;
        UltArticle *a = ult_art(x);
        if (a->ended) continue;
        const bool hi = a->motion == H("attack_hi4") || a->motion == H("attack_hi4_hold");
        if (status == 2) {   // SHOT_FALL
            a->motion = hi ? H("attack_hi4_hold") : H("attack_lw4_hold");
            a->frame = 0.0F;
            a->rate = 1.0F;
            mw_start(w, x);
        } else if (status == 3 && a->motion != (hi ? H("attack_hi4") : H("attack_lw4"))) {   // TAKEUP after a hold
            a->motion = hi ? H("attack_hi4") : H("attack_lw4");
            a->rate = 1.0F;
            mw_start(w, x);   // (the resume at the set frame: the script from 0 to it, its box made; unrecorded, the sweep holds no smash)
        }
        a->status = status;
    }
    return true;
}

// Bayonetta's Wicked Weave limbs (PB-W-U-DESYNC4, claim ult.bayonetta.wicked-weave): the smashes' game scripts make them (game_attacks4: generate_article WICKEDWEAVEARM at frame 3;
// game_attackhi4, game_attacklw4 the arm / the leg); the limb's status (lua2cpp_bayonetta wickedweavearm ATTACK_S4 main +0x32210: change_motion INT_MOTION_KIND, the C++ generate's
// copy of the fighter's motion) plays its fighter's motion (attack_s4_s / _hi / _lw, attack_hi4, attack_lw4 are in its list) from frame 0 and runs that motion's game script of its
// own agent, whose boxes stand on `top` (the limb's place, the fighter's) with the script's offsets
static void ww_generate(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    const UltMotionDef *md = ult_motion_def(w, owner, ult_cext(owner)->motion);
    ult_world(w)->items_spawned--;   // (the probe lists no limb: a cosmetic id, as the props, the weapons' ordinal left alone)
    e->art.id = PRP_ID0 + ult_world(w)->cosm_spawned++;
    a->motion = md ? md->kind : 0;
    a->frame = 0.0F;
    a->rate = 1.0F;
    e->posture.facing = owner->posture.facing;
    // (the limb stays on the place it was made at while she slides on through the smash: the forward smash's ring, fist and streaks stand 6 units behind her
    // by its end in the game's frames of sp_bayonetta_smash 355 .. 371 (she goes from -9.06 to -15.4); following her they tracked her hips, playtest
    // 2026-12-31 bayonetta-fox note at 11932; claim ult.bayonetta.wicked-weave-place)
    e->posture.pos = owner->posture.pos;
    mw_start(w, e);
}

// Steve's piston (WEAPON_KIND_PICKEL_PUSHOBJECT; claim ult.pickel.piston): the forward and up throws' game scripts make it at frame 6 (game_throwf / game_throwhi: generate_article
// PUSHOBJECT, change_motion throw_f / throw_hi) and take it away at frame 44 / 47 (remove_exist). It stands on Steve's place facing his way and plays its own motion, whose game script
// (agent pickel_pushobject) puts one box on its `push` joint at frame 7 (throw_f) / 12 (throw_hi): 3 damage, set_ignore_capture_cut. The probe lists no piston (its kind has no name
// there): a cosmetic id, as the props take, the weapons' ordinal left alone. What its box does to the fighter Steve throws is ult_pickel_piston_thrower's (ult_damage.c)
static void pk_piston_generate(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    ult_world(w)->items_spawned--;
    e->art.id = PRP_ID0 + ult_world(w)->cosm_spawned++;
    a->frame = 0.0F;
    a->rate = 1.0F;
    e->posture.facing = owner->posture.facing;
}

// The thrower whose thrown fighter `atk` (Steve's piston) is hitting, NULL when atk is no piston of a throw or vic is not the fighter it throws. The game takes that hit as the
// thrower's catch-only boxes on a thrown fighter are taken (ult.grab.thrown-hit): the percent takes the box's 3 (3.78 at 1.26), the log carries the throw's own damage and its
// knockback, the fighter stays thrown; and it logs the damage alone (no hit event) with source "throw", Steve as the attacker and no stop of his: sp_pickel_steve_grab_f 493
const Entity *ult_pickel_piston_thrower(const World *w, const Entity *atk, const Entity *vic)
{
    if (atk->kind != SM_KIND_ARTICLE || atk->game != SM_GAME_ULTIMATE || atk->art.kind != ULT_WK_PICKEL_PUSHOBJECT || !vic || vic->kind != SM_KIND_FIGHTER || vic->game != SM_GAME_ULTIMATE) return NULL;
    const Entity *own = world_entity((World *)w, atk->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || own->game != SM_GAME_ULTIMATE) return NULL;
    const UltExt *xo = ult_cext(own);
    if (xo->status != UST_THROW || !xo->throw_set || xo->catch_target != (s8)entity_index((World *)w, vic) || ult_cext(vic)->status != UST_THROWN) return NULL;
    return own;
}

// Steve stands still in his throw while the fighter he throws is in the stop of the piston's hit (his frame 12 of throw_f held 8 records, 493 .. 500, his own hit stop 0 in
// every one, sp_pickel_steve_grab_f): the thrown fighter's stop holds the throw. Checked in his act phase, before the thrown fighter's count drops
bool ult_pickel_piston_holds(const World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    if (x->status != UST_THROW || x->catch_target < 0 || x->catch_target >= w->nentities || strcmp(ult_char((World *)w, e)->base.name, "pickel")) return false;
    const Entity *v = &w->entities[x->catch_target];
    if (v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_ULTIMATE || ult_cext(v)->status != UST_THROWN || ult_cext(v)->stop_damage <= 0) return false;
    for (s32 i = 0; i < w->nentities; i++) {   // (the stop is the piston's: the hit's piston is still out)
        const Entity *p = &w->entities[i];
        if (p->kind == SM_KIND_ARTICLE && p->game == SM_GAME_ULTIMATE && p->art.kind == ULT_WK_PICKEL_PUSHOBJECT && world_entity((World *)w, p->art.spawner) == e && !ult_cart(p)->ended) return true;
    }
    return false;
}
