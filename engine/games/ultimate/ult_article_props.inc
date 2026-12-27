// ult_article_props.inc — the props the fighters' scripts ask for (PB-U-PROPS; defs in ult_article_props_defs.inc). Included at the end of ult_article.c.
//
// ref: the fighters' game scripts (ArticleModule::generate_article / change_motion / remove_exist) and the weapon agents' lua statuses. A prop is a model-only article: no hitbox,
// a place that follows its owner (a joint or the owner's own), and a motion of its own list (fighter/<owner>/motion/<article>/c00, loaded by ult_match.c load_wpaths).

static const char *prp_part(const UltWeaponDef *d) { return d->agent + strlen(d->fighter) + 1; }

// Whether the scripts make this agent's article as a prop (the entrance's guessed rows of ult_article_entry_defs.inc then stand down)
static bool prp_has_agent(const char *agent)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPRP); i++)
        if (!strcmp(kWeaponsPRP[i].agent, agent)) return true;
    return false;
}

// The def of the owner's article of that id (the lua constant FIGHTER_<OWNER>_GENERATE_ARTICLE_<NAME>, found once)
static const UltWeaponDef *prp_def(const char *fighter, s32 article_id)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPRP); i++) {
        UltWeaponDef *d = &kWeaponsPRP[i];
        if (strcmp(d->fighter, fighter)) continue;
        if (d->article_id == -1) {
            char nm[96];
            size_t n = (size_t)snprintf(nm, sizeof nm, "FIGHTER_%s_GENERATE_ARTICLE_%s", d->fighter, prp_part(d));
            for (size_t k = 0; k < n; k++)
                if (nm[k] >= 'a' && nm[k] <= 'z') nm[k] = (char)(nm[k] - 32);
            bool ok;
            const u32 id = ult_lua_cval(nm, &ok);
            d->article_id = ok ? (s32)id : -2;
        }
        if (d->article_id == article_id) return d;
    }
    return NULL;
}

// The motion's script (its game script's hash from the weapon's list), started at frame 0
static void prp_motion(World *w, Entity *e, u64 motion)
{
    UltArticle *a = ult_art(e);
    const UltWeaponDef *d = weapon_def(e->art.kind);
    a->motion = motion;
    a->frame = 0.0F;
    a->pkw[2] = 0;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    u64 script = 0;
    if (d && ult_wpath_motion(ult_char(w, e), H(prp_part(d)), motion, &script, NULL, NULL) && script) {
        ScriptId s = ult_article_script_h(ult_char(w, e), d->agent, script);
        if (s) {
            script_start(&e->scripts[0], s, a->rate, 0.0F, false);
            script_step(w, e, &e->scripts[0], a->rate, -a->rate);
        }
    }
}

static bool prp_has_motion(World *w, const Entity *e, u64 motion)
{
    const UltWeaponDef *d = weapon_def(e->art.kind);
    return d && ult_wpath_motion(ult_char(w, e), H(prp_part(d)), motion, NULL, NULL, NULL);
}

static bool prp_motion_length(World *w, const Entity *e, u64 motion, f32 *len)
{
    const UltWeaponDef *d = weapon_def(e->art.kind);
    return d && ult_wpath_motion(ult_char(w, e), H(prp_part(d)), motion, NULL, NULL, len);
}

// The owner's motion as the weapon knows it: the air variants of a weapon's motions are the ground ones (the Parasol's special_hi_start under Peach's special_air_hi_start, sp_peach_air 987)
static u64 prp_owner_motion(World *w, const Entity *own)
{
    static u64 air[1][2];
    if (!air[0][0]) air[0][0] = ult_hash40("special_air_hi_start"), air[0][1] = ult_hash40("special_hi_start");
    const UltChar *oc = ult_char(w, own);
    const UltExt *ox = ult_cext(own);
    const u64 k = ox->motion >= 0 && (u32)ox->motion < oc->nmotions ? oc->motions[ox->motion].kind : 0;
    for (u32 i = 0; i < SM_ARRAY_COUNT(air); i++)
        if (air[i][0] == k) return air[i][1];
    return k;
}

// The owner's body set at the option the row shows the prop with (the set's reset option is the hidden one)
static bool prp_vis_shown(const World *w, const Entity *own, const PrpRow *r)
{
    const UltChar *c = ult_char(w, own);
    for (u32 k = 0; c && k < c->nvis; k++) {
        if (c->vis_set[k] != r->vis_set) continue;
        const u32 sel = ult_cext(own)->vis_sel[k];
        return sel > 0 && c->vis_opt[k][sel - 1] == r->vis_shown;
    }
    return true;
}

// The owner's joint place plus the row's offset in its frame (x and y: a weapon stands in the plane)
static bool prp_joint_place(World *w, const Entity *own, const PrpRow *r, Vec3 *out)
{
    Mat43 m[SM_MAX_BONES];
    u32 n = ult_pose_world(w, own, m);
    s16 b = ult_bone_find(ult_char(w, own), r->joint[0] == '0' && r->joint[1] == 'x' ? (u64)strtoull(r->joint, NULL, 16) : H(r->joint));   // (a joint the labels do not name: its hash)
    if (b < 0 || (u32)b >= n) return false;
    const Mat43 *j = &m[b];
    *out = v3(j->m[3][0] + r->off[0] * j->m[0][0] + r->off[1] * j->m[1][0] + r->off[2] * j->m[2][0],
              j->m[3][1] + r->off[0] * j->m[0][1] + r->off[1] * j->m[1][1] + r->off[2] * j->m[2][1], 0.0F);
    return true;
}

static void prp_place(World *w, Entity *e)
{
    if (ult_cart(e)->pkw[7] > 1) return;   // (let go: its place is its own)
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    const PrpRow *r = prp_row(e->art.kind);
    e->posture.facing = own->posture.facing;
    Vec3 p;
    if (r && r->mode == PRP_TETHER) {   // family C: the rope's root rides the owner's hand until the owner hangs, then stays (claim ult.props.tether-rope)
        if ((ult_cart(e)->status == 0 || ult_cart(e)->status == 7) && r->joint && prp_joint_place(w, own, r, &p)) e->posture.pos = p;
        return;
    }
    if (r && r->mode == PRP_TARGET) return;   // (it stays where it was made: the opponent's waist point of that tick)
    const UltArticle *pa = ult_cart(e);
    if (r && r->mode == PRP_HAND && (r->flags & PRP_F_ENDLINK) && !pa->pkw[2] && ult_joint_world(w, own, H("trans"), &p)) e->posture.pos = v3(p.x, p.y, 0.0F);
    else if (r && r->mode == PRP_FOLLOW && r->anchor && ult_cext(own)->status == UST_ENTRY && ult_joint_world(w, own, H(r->anchor), &p)) e->posture.pos = v3(p.x, p.y, 0.0F);   // (Daisy's entrance: the Parasol on her HaveR, exact over sp_daisy_air 4 .. 123; Peach's does not ride a joint)
    else if (r && r->mode == PRP_HAND && (!r->hand_st || ult_cext(own)->status == r->hand_st) && prp_joint_place(w, own, r, &p)) e->posture.pos = p;
    else if (r && r->mode == PRP_PATH) {   // the clip's joint from the place of the owner's anchor joint at the generate (kept in pkw[0..1]; Aether's sword: the owner's `sword` joint, then it is caught)
        const UltWeaponDef *dd = weapon_def(e->art.kind);
        const UltArticle *aa = ult_cart(e);
        if (aa->frame >= r->off[2]) {   // (caught: it rides the owner's joint)
            Mat43 m[SM_MAX_BONES];
            const u32 n = ult_pose_world(w, own, m);
            const s16 b = ult_bone_find(ult_char(w, own), H(r->joint));
            if (b >= 0 && (u32)b < n) { e->posture.pos = v3(m[b].m[3][0], m[b].m[3][1], 0.0F); return; }
        }
        f32 o[12] = { 0 }, ax, ay;
        if (dd) (void)ult_wpath_get(ult_char(w, e), H(prp_part(dd)), H(r->joint), aa->motion, aa->frame, o);
        memcpy(&ax, &aa->pkw[0], sizeof ax), memcpy(&ay, &aa->pkw[1], sizeof ay);
        e->posture.pos = v3(ax + (f32)own->posture.facing * o[2], ay + o[1], 0.0F);
    }
    else {   // the weapon stands where the fighter's kinetic place is, without the motion's own root move (its Trans joint): the model rides the joint (Peach's rise: 49.285 up of the pose is the animation's, the article stays on the floor line: sp_peach_uphit 345 .. 388)
        const UltExt *ox = ult_cext(own);
        const bool tm = ult_trans_move_on(w, own);
        e->posture.pos = v3(own->posture.pos.x - (tm ? (f32)own->posture.facing * ox->trans.z : 0.0F), own->posture.pos.y - (tm ? ox->trans.y : 0.0F), 0.0F);
    }
}

static void prp_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    const PrpRow *r0 = prp_row(e->art.kind);
    if (!r0 || !r0->ord) {
        ult_world(w)->items_spawned--;   // (the probe numbers these cosmetic items from 1000, apart from the weapons)
        e->art.id = PRP_ID0 + ult_world(w)->cosm_spawned++;
    }
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->init_life = a->life = 0;
    a->next_status = -1;   // (no status asked by its lua yet)
    a->pkw[0] = ult_cext(owner)->status;   // (the owner's status it was made in)
    a->pkf[1] = ult_cext(owner)->frame;
    a->air = owner->situation != SM_GROUND;
    e->situation = SM_AIR;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    {   // (the clip's origin: the owner's anchor joint of this tick)
        const PrpRow *r = prp_row(e->art.kind);
        Vec3 aj;
        if (r && r->anchor && ult_joint_world(w, owner, H(r->anchor), &aj)) memcpy(&a->pkw[0], &aj.x, sizeof(s32)), memcpy(&a->pkw[1], &aj.y, sizeof(s32));
    }
    prp_place(w, e);
    e->posture.pos_prev = e->posture.pos;
    { const PrpRow *r = prp_row(e->art.kind); if (r && r->vis_set) a->visible = prp_vis_shown(w, owner, r), a->pkw[6] = a->visible ? 2 : 1; }
    // its motion: the owner's, where the weapon has it (the Parasol opens with the move), else the list's first
    if (r0 && r0->mode == PRP_TETHER) {   // (the rope plays "wait" in every status, its frame the rope's length: prp_tether_frame)
        static u64 wait;
        if (!wait) wait = ult_hash40("wait");
        if (prp_has_motion(w, e, wait)) prp_motion(w, e, wait);
        else a->motion = wait;
        a->rate = 0.0F;
        a->frame = 0.0F;
        if (r0->hide0) a->motion = ult_hash40("invalid"), a->visible = 0;
        set_status(w, e, 0);
        return;
    }
    if (r0 && r0->mode == PRP_TARGET) {   // the opponent's waist point, the row's motion from its first frame
        f32 tx, ty;
        if (ult_sonic_target(w, owner, &tx, &ty)) e->posture.pos = v3(tx, ty, 0.0F);
        e->posture.pos_prev = e->posture.pos;
        if (prp_has_motion(w, e, r0->mot)) prp_motion(w, e, r0->mot);
        else a->motion = r0->mot;
        a->frame = 0.0F;
        a->pending = 1;   // (made at the START status's frame, listed from the next record: sp_sonic_homing_hit 398 / 399)
        a->fresh = 0;
        set_status(w, e, 0);
        return;
    }
    const u64 om = prp_owner_motion(w, owner);
    if (prp_has_motion(w, e, om)) prp_motion(w, e, om);
    else a->motion = PRP_NOMOTION;
    const PrpRow *r = prp_row(e->art.kind);
    if (r && (r->flags & PRP_F_SITUATION)) ult_wpn_set(a, 0x1000000Au, owner->situation == SM_GROUND ? 0u : 2u);   // (the weapon's work int 0x1000000A, which the hoop's lua compares with 1 and 2 to pick its motion: 2 from an air Up special, 0 from the ground's; tier 4)
    if (r && (r->flags & PRP_F_LATE)) a->pkf[3] = 1.0F;   // (status 0 in the collide phase)
    else set_status(w, e, 0);
}

// The status's lua (the agent's own), when it has any: the old status's end, the new one's pre / init / main, as the bike's
static void prp_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    s32 old = a->prev_status;
    if (old >= 0 && old != status) ult_lua_wpn_exit(w, e, old, status);
    u32 keep = 0;
    if (!ult_lua_wpn_pre(w, e, status, &keep)) keep = 0xFFFFFFFFu;
    ult_wpn_status_work(a, keep != 0);
    (void)ult_lua_wpn_enter(w, e, status);
    const PrpRow *r = prp_row(e->art.kind);
    if (r && status >= 0 && status < 3 && r->st_motion[status]) {   // (a motion the clips list may lack: the name is the record's)
        prp_motion(w, e, ult_hash40(r->st_motion[status]));
        a->rate = 1.0F;
    }
}

// The rope's clip frame is its length: the row's REACH frames, the hang's, and shortening with the owner's rewind (claim ult.props.tether-rope)
static void prp_tether_frame(World *w, Entity *e, const Entity *own, const PrpRow *r)
{
    UltArticle *a = ult_art(e);
    f32 f = 0.0F;
    if (a->status == 7) f = (f32)r->rf[a->pkw[2] > 0 && a->pkw[2] <= 2 ? a->pkw[2] - 1 : 0];
    else if (a->status == 5) f = (f32)r->tfr;
    else if (a->status == 6) {
        const f32 n = ult_vl(w, own, "air_lasso_data", "rewind_frame");
        f = (f32)r->tfr * (n > 0.0F ? 1.0F - (f32)ult_cext(own)->status_frame / n : 0.0F);
        if (f < 0.0F) f = 0.0F;
        f = (f32)(s32)f;
    }
    a->frame = f;
}

static void prp_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return; }
    const PrpRow *r = prp_row(e->art.kind);
    if (ult_cext(own)->stopped && ult_cext(own)->stopped_by_hit) return;   // (its owner's hit stop: the prop stands still with it, sp_ike_airhit_u 347 .. 355)
    const f32 was = a->frame;
    const u64 om = prp_owner_motion(w, own);
    if (r && r->mode == PRP_TETHER) return;   // (its place, status and frame are set in the collide phase: prp_collide)
    if (r && r->mode == PRP_TARGET && ult_cext(own)->status != 481 && ult_cext(own)->status != 482) { remove_weapon(w, e); return; }   // (the marker goes with the dash: sp_sonic_homing_hit 419)
    if (a->pkw[4] && (s32)w->tick > a->pkw[5]) a->visible = a->pkw[4] == 2, a->pkw[4] = 0;   // (the call of an earlier tick)
    if (r && r->vis_set) {   // (the entrance's clock: the record shows the set's pick a tick after the script made it)
        const bool now = prp_vis_shown(w, own, r);
        a->visible = a->pkw[6] == 2, a->pkw[6] = now ? 2 : 1;
    }
    if (r && (r->mode == PRP_FOLLOW || (r->flags & PRP_F_OWNMOTION))) {   // (it plays the owner's motion as the owner does, at the owner's frame and rate: the landing's 1.15)
        if (a->motion != om && prp_has_motion(w, e, om)) prp_motion(w, e, om);
        a->frame = ult_cext(own)->frame;
        a->rate = ult_cext(own)->rate;
    } else {
        if (r && r->mode == PRP_ROOT) {   // (its own rate, none through the owner's hit stop, and the owner's short step on the tick the stop ends: sp_murabito_nrm_usmash_dsmash_ftilt 1188)
            const f32 of = ult_cext(own)->frame;
            const f32 step = of - a->pkf[1];
            if (!ult_cext(own)->stopped) a->frame += step > 0.0F && step < a->rate ? step : a->rate;
            a->pkf[1] = of;
        } else if (a->pkf[2] != 0.0F) {
            a->pkf[2] = 0.0F;   // (the tick it was let go: its new motion starts at frame 0 and stays)
        } else if (!ult_cext(own)->stopped) {
            if (r && (r->flags & PRP_F_OWNRATE) && !a->pkw[7]) a->rate = ult_cext(own)->rate;
            a->frame += a->rate;   // (the owner's hit stop holds it)
            f32 ln;
            if (r && (r->flags & PRP_F_OWNRATE) && !a->pkw[7] && a->motion && prp_motion_length(w, e, a->motion, &ln) && a->frame >= ln) a->frame -= ln;
        }
        const PrpRow *pr = prp_row(e->art.kind);
        f32 len;
        if (pr && (pr->flags & PRP_F_ENDLINK) && a->motion && prp_motion_length(w, e, a->motion, &len) && a->frame > len) {   // (the motion ends on its last frame and stays: the game's frame reads 29.0 on)
            a->frame = len;
            a->pkw[2] = 1;
        }
    }
    if (a->pkw[7] == 2 && r) {   // (let go: the fitted flight, the first speed up, the fall per tick to the terminal speed; status 2 after fly[3] ticks: sp_wiifit_hoop_hit 384 .. 437)
        e->posture.pos_prev = e->posture.pos;
        e->posture.pos.y += a->speed[1];
        a->speed[1] -= r->fly[1];
        const f32 lim = r->fly[2] + (ult_wpn_get(a, 0x1000000Au) == 2 ? r->fly[4] : 0.0F);
        if (a->speed[1] < -lim) a->speed[1] = -lim;
        if (a->status == 1 && a->status_frame >= (s32)r->fly[3]) set_status(w, e, 2);
        if (a->status == 2 && a->status_frame >= (s32)r->fly[5]) {   // (its break is over)
            remove_weapon(w, e);
            return;
        }
    }
    if (a->status_frame > 0) {
        (void)ult_lua_wpn_loop(w, e);
        if (a->next_status >= 0) {
            s32 n = a->next_status;
            a->next_status = -1;
            set_status(w, e, n);
        }
    }
    script_step(w, e, &e->scripts[0], a->rate, was);
    // K. Rool's Propellerpack: LANDING's and DAMAGE_END's ends tell the owner (notify_event_msc_cmd 0x199c462b5d), whose C++ removes it (sp_krool_s_up2 597; PB-U-KROOL)
    f32 kl;
    if (e->art.kind == ULT_WK_KROOL_BACKPACK && (a->status == 5 || a->status == 6) && a->motion && prp_motion_length(w, e, a->motion, &kl) && a->frame >= kl) remove_weapon(w, e);
}

// MotionModule::change_motion by the prop's own status code (ult_wpn_motion): the motion at the frame (the current one's with `inherit`) and rate
static void prp_wpn_motion(World *w, Entity *e, u64 motion, f32 frame, f32 rate, bool inherit)
{
    UltArticle *a = ult_art(e);
    const f32 f = inherit ? a->frame : frame;
    prp_motion(w, e, motion);
    a->frame = f;
    a->rate = rate;
}

// ArticleModule::change_status on a prop: its lua's next status
static bool prp_change_status(World *w, Entity *owner, s32 article_id, s32 status)
{
    bool any = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || !prp_kind(e->art.kind) || !article_is(w, owner, e, article_id)) continue;
        any = true;
        if (ult_cart(e)->status != status) set_status(w, e, status);
    }
    return any;
}

// The place is the owner's after its move (the record shows the owner's own place of the tick: the articles' act runs before the fighters' move)
static void prp_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const Entity *own = world_entity(w, e->art.spawner);
    const PrpRow *r = prp_row(e->art.kind);
    if (own && own->kind == SM_KIND_FIGHTER && r && r->mode == PRP_TETHER) {   // the owner's air tether: REACH for the row's ticks (riding the hand), HANG, REWIND (the owner's statuses 0xF9 .. 0xFB)
        const s32 os = ult_cext(own)->status;
        if (a->pkw[6] != (s32)w->tick + 1) {   // (pkw[6]: the vis_set clock of family A, free on a rope; pkw[4] / pkw[5] are every prop's delayed visibility)
            a->pkw[6] = (s32)w->tick + 1;
            s32 want = a->status;
            if (os == UST_AIR_LASSO_REWIND) want = 6;
            else if (os == UST_AIR_LASSO_REACH || os == UST_AIR_LASSO_HANG) {
                want = a->pkw[2] < (s32)r->nreach ? 7 : 5;
                if (want == 7) a->pkw[2]++;
            }
            for (u32 i = 0; i < 3 && r->link[i][0]; i++)   // (a rope that is also a grab's: the beam's PULL with the owner's CATCH_PULL)
                if (r->link[i][0] == os) want = r->link[i][1];
            if (want != a->status) {
                set_status(w, e, want);
                if (r->hide0 && want != 0) a->motion = ult_hash40("wait"), a->visible = 1;
            }
        }
        prp_place(w, e);
        prp_tether_frame(w, e, own, r);
        return;
    }
    if (own && own->kind == SM_KIND_FIGHTER && r && (r->flags & PRP_F_SAMESTATUS) && ult_cext(own)->status != a->pkw[0]) {   // (the owner's status end removes it)
        remove_weapon(w, e);
        return;
    }
    if (own && own->kind == SM_KIND_FIGHTER && r && (r->flags & PRP_F_OWNMOTION)) {   // (the owner's motion by name, as prp_act: it may have changed in the owner's own transition)
        const u64 om = prp_owner_motion(w, own);
        if (a->motion != om && prp_has_motion(w, e, om)) prp_motion(w, e, om);
        a->frame = ult_cext(own)->frame;
    }
    if (a->pkw[7] == 1) {   // (the tick it is let go: its last place on the owner)
        a->pkw[7] = 0;
        prp_place(w, e);
        a->pkw[7] = 2;
        a->speed[1] = r ? r->fly[0] - (ult_wpn_get(a, 0x1000000Au) == 2 ? r->fly[4] : 0.0F) : 0.0F;
        return;
    }
    if (a->pkf[3] != 0.0F) {
        a->pkf[3] = 0.0F;
        if (own && own->kind == SM_KIND_FIGHTER && r && r->wflag && r->wflag_motion) {
            const UltChar *oc = ult_char(w, own);
            const UltExt *ox = ult_cext(own);
            const u64 k = ox->motion >= 0 && (u32)ox->motion < oc->nmotions ? oc->motions[ox->motion].kind : 0;
            ult_wpn_set(a, r->wflag, k == ult_hash40(r->wflag_motion) ? 1 : 0);
        }
        if (own && own->kind == SM_KIND_FIGHTER && r && r->map_from) {
            const UltChar *oc = ult_char(w, own);
            const UltExt *ox = ult_cext(own);
            const u64 k = ox->motion >= 0 && (u32)ox->motion < oc->nmotions ? oc->motions[ox->motion].kind : 0;
            if (k == ult_hash40(r->map_from) && prp_has_motion(w, e, ult_hash40(r->map_to))) prp_motion(w, e, ult_hash40(r->map_to));
        }
        set_status(w, e, 0);
    }
    if (own && own->kind == SM_KIND_FIGHTER && r) {   // the owner's status it follows into another of its own (the owner's transitions have run: its collide phase)
        const s32 os = ult_cext(own)->status;
        if (a->pkw[3] != os + 1) {
            a->pkw[3] = os + 1;
            for (u32 i = 0; i < 3 && r->link[i][0]; i++)
                if (r->link[i][0] == os && a->status != r->link[i][1]) set_status(w, e, r->link[i][1]);
        }
    }
    if (own && own->kind == SM_KIND_FIGHTER && r && (r->flags & PRP_F_OWNERVIS)) a->visible = ult_cext(own)->vis_off ? 0 : 1;   // (a model held on a joint goes when its owner's whole model is hidden: Sheik's Vanish, sp_sheik_air 1022 .. 1041)
    prp_place(w, e);
}

// ArticleModule::change_motion on a prop
static bool prp_change_motion(World *w, Entity *owner, s32 article_id, u64 motion)
{
    bool any = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || !prp_kind(e->art.kind) || !article_is(w, owner, e, article_id)) continue;
        const f32 f = ult_art(e)->frame;
        prp_motion(w, e, motion);
        if (ult_article_chm_inherit) ult_art(e)->frame = f;
        any = true;
    }
    return any;
}

// ArticleModule::set_flag on a prop: a flag of the article's own work (its lua reads it with WorkModule::is_flag: Villager's slingshot picks shoot_f / shoot_b by it)
static void prp_set_flag(World *w, Entity *owner, s32 article_id, bool on, u32 flag)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || !prp_kind(e->art.kind) || !article_is(w, owner, e, article_id)) continue;
        ult_wpn_set(ult_art(e), flag, on ? 1 : 0);
    }
}

// ArticleModule::shoot on a prop that is let go: its status 1 from here, no longer on the owner
static bool prp_shoot(World *w, Entity *owner, s32 article_id)
{
    bool any = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        const PrpRow *r = e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_ULTIMATE && prp_kind(e->art.kind) ? prp_row(e->art.kind) : NULL;
        if (!r || !(r->flags & PRP_F_SHOOT) || !article_is(w, owner, e, article_id)) continue;
        ult_art(e)->pkf[2] = 1.0F;
        ult_art(e)->pkw[7] = 1;   // (placed once more in this tick's collide phase, then it flies)
        set_status(w, e, 1);
        any = true;
    }
    return any;
}

// For the draw layer: a tether rope prop (PRP_TETHER) and the owner's joint it leaves from (its row's joint: a name, or a hash written 0x...)
bool ult_prp_tether_joint(s32 kind, u64 *joint)
{
    const PrpRow *r = prp_kind(kind) ? prp_row(kind) : NULL;
    if (!r || r->mode != PRP_TETHER || !r->joint) return false;
    *joint = r->joint[0] == '0' && r->joint[1] == 'x' ? (u64)strtoull(r->joint, NULL, 16) : H(r->joint);
    return true;
}
