// ult_ft_gaogaen_art.inc — Incineroar's Alolan Whip rope (WEAPON_KIND_GAOGAEN_ROPE 0x1BA) and the swing it drives; claims ult.gaogaen.rope-*, research/ultimate/status_interpreter.md 52b.
// Included by ult_article.c after ult_ft_robot_art.inc.
//
// Read off sp_gaogaen_whip_rope / _follow / _shield / _air (four recordings, the rope item named in the probe's items.rs): the catch sends Incineroar to SPECIAL_S_THROW (481), whose main calls
// FighterSpecializer_Gaogaen::generate_rope on its first tick (E0 = the catch). The rope is made 40 behind him (his place minus facing x 40), faces him, and plays its statuses on the clock
// (identical in all four recordings, whatever the places): APPEAR (motion 0x66c767e32) frames 0 .. 14, WAIT (0x47dee83e5, a 6-frame loop) from E0 + 15, and when the holder's script raises
// THROW_ROPE (the motion frame 37; the main then sends the held fighter its THROWN event and the rope its throw event, tick E) BEND (0x44fd60a37) from E + 2 (frames 0 .. 11), the frame 36
// from E + 14 (param_rope bend_time 12 .. the rebound) to 59, END (0x66c767e32) from E + 38 for 15 records and gone. The held fighter (the lifted common statuses) is THROWN at E, ATTACH_ROPE
// at E + 2 (hanging from the rope's Throw_TR node: its Rot joint at the node plus the offset (0, -7.19, -0.27) in the node's frame, equal to 0.003 over the 12 records), RETURN at E + 14
// (flying back 2.8 a tick), FAILURE at E + 27 with the holder's SPECIAL_S_FAILURE (the failure area of the holder's `top` node, claim ult.gaogaen.rope-areas).

#define RP_BEHIND 40.0F
#define RP_APPEAR_LEN 15.0F
#define RP_WAIT_LEN 6.0F
#define RP_END_LEN 15.0F
#define RP_EV(a) ((a)->pkw[0])   // the tick of the throw event (0 = not yet)

static const u64 kRpMotion[5] = { 0x66c767e32ULL, 0x47dee83e5ULL, 0x44fd60a37ULL, 0x47dee83e5ULL, 0x66c767e32ULL };

static bool rp_kind(s32 kind) { return kind == ULT_WK_GAOGAEN_ROPE; }

static u32 rp_cv(const char *name)
{
    bool ok;
    u32 v = ult_lua_cval(name, &ok);
    return ok ? v : 0u;
}

// a status flag the way a game script raises it (ult_game.c on_flag): the first 32 live in the status flag word
static void rp_hflag(UltExt *x, u32 id, bool on)
{
    if (!id) return;
    if ((id >> 24) == 0x21 && (id & 0xFF) < 32) ult_sflag_set(x, (int)(id & 0xFF), on);
    else (void)ult_wk_set_flag(x, id, on);
}

static Entity *rp_find(World *w, const Entity *holder)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && o->art.kind == ULT_WK_GAOGAEN_ROPE && world_entity(w, o->art.spawner) == holder && !ult_art(o)->ended) return o;
    }
    return NULL;
}

static Entity *rp_victim(World *w, const Entity *holder)
{
    const UltExt *xh = ult_cext(holder);
    if (xh->catch_target < 0 || xh->catch_target >= w->nentities) return NULL;
    Entity *v = &w->entities[xh->catch_target];
    return v->kind == SM_KIND_FIGHTER && v->game == SM_GAME_ULTIMATE ? v : NULL;
}

static void rp_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->pending = 0;
    a->fresh = 0;
    a->notest = 1;
    a->born = w->tick;
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    RP_EV(a) = 0;
    e->posture.facing = (s8)-owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x - lr * RP_BEHIND, owner->posture.pos.y, owner->posture.pos.z);
    e->situation = SM_AIR;
    set_status(w, e, ULT_WS_ROPE_APPEAR);
}

static void rp_status(World *w, Entity *e, s32 status)
{
    (void)w;
    UltArticle *a = ult_art(e);
    a->frame = 0.0F;
    a->motion = kRpMotion[status >= 0 && status < 5 ? status : 0];
    e->situation = SM_AIR;
}

static void rp_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;   // (listed from the record of the generate, motion frame 0)
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) {
        remove_weapon(w, e);
        return;
    }
    const s32 hs = ult_cext(own)->status;
    if (RP_EV(a)) {
        const s32 k = (s32)w->tick - RP_EV(a);
        Entity *v = rp_victim(w, own);
        if (k == 2) {
            set_status(w, e, ULT_WS_ROPE_BEND);
            if (v && ult_cext(v)->status == (s32)rp_cv("FIGHTER_STATUS_KIND_SWING_GAOGAEN_THROWN")) ult_change_status(w, v, (s32)rp_cv("FIGHTER_STATUS_KIND_SWING_GAOGAEN_ATTACH_ROPE"));
            return;
        }
        if (a->status == ULT_WS_ROPE_BEND) {
            if (k < 14) a->frame = (f32)(k - 2);
            else if (k < 38) a->frame = (f32)(36 + k - 14);
            else {
                set_status(w, e, ULT_WS_ROPE_END);
                return;
            }
            return;
        }
    }
    if (a->status == ULT_WS_ROPE_APPEAR) {
        a->frame += 1.0F;
        e->situation = SM_GROUND;   // (listed on the floor from its second record, in the air again from WAIT)
        if (a->frame >= RP_APPEAR_LEN) set_status(w, e, ULT_WS_ROPE_WAIT);
    } else if (a->status == ULT_WS_ROPE_WAIT) {
        a->frame += 1.0F;
        if (a->frame >= RP_WAIT_LEN) a->frame -= RP_WAIT_LEN;
    } else if (a->status == ULT_WS_ROPE_END) {
        a->frame += 1.0F;
        if (a->frame >= RP_END_LEN) remove_weapon(w, e);
    }
    if (hs < 481 || hs > 485) {   // (the holder was knocked out of the move: the rope goes)
        if (a->status != ULT_WS_ROPE_END) set_status(w, e, ULT_WS_ROPE_END);
    }
}

static void rp_move(World *w, Entity *e)
{
    (void)w;
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
}

void ult_gaogaen_rope_generate(World *w, Entity *holder)
{
    bool ok;
    u32 id = ult_lua_cval("FIGHTER_GAOGAEN_GENERATE_ARTICLE_ROPE", &ok);
    if (!ok || rp_find(w, holder)) return;
    Entity *e = ult_article_generate(w, holder, (s32)id);
    if (!e) return;
    // the held fighter reads the HOLDER's work in its CATCHED init (the lifted common status, get_parent_id -> module_accessor): GENERATED_ROPE (0x200000EA) and the rope's x (0x1000007)
    UltExt *xh = ult_ext(holder);
    (void)ult_wk_set_flag(xh, rp_cv("FIGHTER_GAOGAEN_INSTANCE_WORK_ID_FLAG_SPECIAL_S_GENERATED_ROPE"), true);
    (void)ult_wk_set_float(xh, rp_cv("FIGHTER_GAOGAEN_STATUS_SPECIAL_S_FLOAT_ROPE_X"), e->posture.pos.x);
    xh->catch_clatter = 0.0F;
    // the Lariat's motion rate runs from the fighter's travel between the two areas over their distance (SPECIAL_S_LARIAT main: |BUTTON_PUSH_POS_X - AREA_HIT_POS_X| / AREA_LENGTH, rate min + (max - min) x it); the length is
    // the lariat area less the lariat end area along the line (24 - 10 = 14: 11.2 of travel is 0.8, the game's rate 1.8 of sp_gaogaen_whip_ld; claim ult.gaogaen.lariat-rate)
    (void)ult_wk_set_float(xh, rp_cv("FIGHTER_GAOGAEN_INSTANCE_WORK_ID_FLOAT_SPECIAL_S_LARIAT_AREA_LENGTH"), sm_absf(ult_vl(w, holder, "param_special_s", "special_s_lariat_offset_x1") - ult_vl(w, holder, "param_special_s", "special_s_lariat_end_offset_x1")));
}

void ult_gaogaen_whip_event(World *w, Entity *holder, int which)
{
    if (which == 0) {
        Entity *v = rp_victim(w, holder);
        if (v && ult_cext(v)->status == (s32)rp_cv("FIGHTER_STATUS_KIND_SWING_GAOGAEN_CATCHED")) ult_change_status(w, v, (s32)rp_cv("FIGHTER_STATUS_KIND_SWING_GAOGAEN_THROWN"));
    } else {
        Entity *r = rp_find(w, holder);
        if (r) RP_EV(ult_art(r)) = (s32)w->tick;
    }
}

// the Throw_TR node of the rope in the world (rows: the node's axes, row 3: its place) and the held fighter's offset in its frame (fitted on the 12 records of ATTACH_ROPE, 391 .. 402 of sp_gaogaen_whip_rope)
bool ult_gaogaen_rope_node(const World *w, const Entity *victim, Mat43 *out, f32 off[3])
{
    const UltExt *xv = ult_cext(victim);
    if (xv->captured_by < 0 || xv->captured_by >= w->nentities) return false;
    World *wm = (World *)w;
    Entity *r = rp_find(wm, &w->entities[xv->captured_by]);
    if (!r) return false;
    const UltArticle *a = ult_art(r);
    f32 t[12];
    if (!ult_wpath_get(ult_char(w, r), H("rope"), H("throw_tr"), a->motion, a->frame, t)) return false;
    const f32 lr = (f32)r->posture.facing;
    for (int c = 0; c < 3; c++) {
        out->m[c][0] = lr * t[3 + 6 + c];
        out->m[c][1] = t[3 + 3 + c];
        out->m[c][2] = -lr * t[3 + c];
    }
    out->m[3][0] = r->posture.pos.x + lr * t[2];
    out->m[3][1] = r->posture.pos.y + t[1];
    out->m[3][2] = r->posture.pos.z - lr * t[0];
    off[0] = 0.0F;
    off[1] = -7.1877F;
    off[2] = -0.271F;
    return true;
}

// The holder's areas (param_special_s special_s_lariat / _lariat_end / _failure: a size-2 capsule on the `top` node, 24 / 10 / 6 behind him) against the fighter flying back (RETURN): the
// flags are raised from where it stands when the holder's main runs. Along the line they are tested as |distance - offset| <= 9.4 (fitted: the returning Fox's hurtboxes reach the capsule
// from 9.4; the bracket over the four recordings is 8.6 .. 10.2, claim ult.gaogaen.rope-areas)
void ult_gaogaen_whip_areas(World *w, Entity *victim, Entity *holder)
{
    UltExt *xh = ult_ext(holder);
    if (!xh->stopped && xh->status >= 481 && xh->status <= 485) xh->catch_clatter += 1.0F;   // (the holder's frames since the catch, the hit's stop not counted; zero at the catch, ult_gaogaen_rope_generate)
    // the catch names the held fighter in IW_INT_BATTLE_OBJECT_ID_SWING_THROWN_FIGHTER (the lash's C++ hit callback; the Lariat's area code reads its place). Set from the victim's first tick: the holder's
    // first loop (the catch's own tick) still finds the victim outside the swing statuses and would end the move
    (void)ult_wk_set_int(xh, rp_cv("FIGHTER_GAOGAEN_INSTANCE_WORK_ID_INT_BATTLE_OBJECT_ID_SWING_THROWN_FIGHTER"), (s32)(0x50000001u + (u32)entity_index(w, victim)));
    // the failure's throw hit lets the held fighter go 12 records after the holder's SPECIAL_S_FAILURE starts (hitlag 7 and the 5 frames of the FAILURE motion; DAMAGE_AIR at 428 of sp_gaogaen_whip_rope)
    if (ult_cext(victim)->status == 0x17C && xh->status == 484 && xh->status_frame >= 5 && xh->throw_set) {
        xh->throw_pending = 1;   // (the ABS data's own damage, 0: the launch)
    }
    // the held fighter hangs in the air from the record after the catch (ground in the catch's own, sp_gaogaen_whip_rope 366 / 367)
    if ((ult_cext(victim)->status == (s32)rp_cv("FIGHTER_STATUS_KIND_SWING_GAOGAEN_CATCHED") || ult_cext(victim)->status == 0x17C || ult_cext(victim)->status == 0x17A || ult_cext(victim)->status == 0x17B) && (ult_cext(victim)->status_frame >= 1 || (ult_cext(victim)->stop_damage > 0 && (ult_cext(victim)->stop_damage < 7 || ult_cext(victim)->status == 0x17A || ult_cext(victim)->status == 0x17B))) && victim->situation == SM_GROUND) ult_set_situation(w, victim, SM_AIR);
    // THROWN starts in the air at the holder's floor height and stands on the floor from its second record, the full step taken (sp_gaogaen_whip_rope 389 / 390)
    if (ult_cext(victim)->status == (s32)rp_cv("FIGHTER_STATUS_KIND_SWING_GAOGAEN_THROWN") && ult_cext(victim)->status_frame >= 1 && victim->situation == SM_AIR && victim->posture.pos.y <= holder->posture.pos.y + 0.05F)
        ult_set_situation(w, victim, SM_GROUND);
    // The Shoulder (482) and the Lariat (483) the button chose: the flying fighter is taken into SWING_GAOGAEN_SHOULDER (379) / _LARIAT (378) 7 / 5 records after the holder's status starts and let go by the
    // ABS throw hit of the script (angle 105 / 145, kbg 280 / 454) 19 / 35 records on (sp_gaogaen_whip_la / _ld: 410 -> 417 -> 429 and 414 -> 419 -> 449). The game takes it when the holder's box meets it;
    // the box is not modelled, so the counts stand in (claim ult.gaogaen.rope-swing, open)
    if ((xh->status == 482 || xh->status == 483) && !strcmp(ult_char(w, holder)->base.name, "gaogaen")) {
        const bool sh = xh->status == 482;
        const s32 held = sh ? 0x17B : 0x17A;
        // (the box takes the fighter in the hit loop: ult_gaogaen_follow_hit; the release is the ABS throw hit)
        if (ult_cext(victim)->status == held && xh->throw_set) {
            // the Shoulder lets go when the holder passes its motion frame 17; the Lariat 57 unstopped frames after the catch (sp_gaogaen_whip_ld / _l410 / _l411 / _l412: the hit comes at 418 or 419 and the
            // release at 449 in all four; the holder's frames since the catch less the hit's stop are 57 each; claim ult.gaogaen.follow-release)
            const bool go = sh ? xh->frame >= 17.0F : xh->catch_clatter >= 57.0F;
            if (go) xh->throw_pending = 1;
        }
        return;
    }
    if (ult_cext(victim)->status != (s32)rp_cv("FIGHTER_STATUS_KIND_SWING_GAOGAEN_RETURN") || xh->status < 481 || xh->status > 485) return;
    const f32 lr = (f32)holder->posture.facing;
    const f32 dist = (victim->posture.pos.x - holder->posture.pos.x) * -lr;
    const f32 T = 9.4F;
    const f32 a_lar = -ult_vl(w, holder, "param_special_s", "special_s_lariat_offset_x1");
    const f32 a_end = -ult_vl(w, holder, "param_special_s", "special_s_lariat_end_offset_x1");
    const f32 a_fail = -ult_vl(w, holder, "param_special_s", "special_s_failure_offset_x1");
    const bool lar = sm_absf(dist - a_lar) <= T, end = sm_absf(dist - a_end) <= T, fail = sm_absf(dist - a_fail) <= T;
    const u32 f_lar = rp_cv("FIGHTER_GAOGAEN_STATUS_SPECIAL_S_FLAG_LARIAT_AREA"), f_first = rp_cv("FIGHTER_GAOGAEN_STATUS_SPECIAL_S_FLAG_LARIAT_AREA_FIRST");
    bool was = false;
    (void)ult_wk_get_flag(xh, f_lar, &was);
    if (lar && !was) rp_hflag(xh, f_first, true);
    rp_hflag(xh, f_lar, lar);
    rp_hflag(xh, rp_cv("FIGHTER_GAOGAEN_STATUS_SPECIAL_S_FLAG_LARIAT_END_AREA"), end);
    rp_hflag(xh, rp_cv("FIGHTER_GAOGAEN_STATUS_SPECIAL_S_FLAG_FAILURE_AREA"), fail);
}

// The held fighter turns to RETURN after its ATTACH_ROPE step has been taken (E + 14: the record shows the status with the place it had, the flight starts the next tick; sp_gaogaen_whip_rope 403)
bool ult_gaogaen_return_due(World *w, const Entity *victim)
{
    const UltExt *xv = ult_cext(victim);
    if (xv->captured_by < 0 || xv->captured_by >= w->nentities || xv->status != (s32)rp_cv("FIGHTER_STATUS_KIND_SWING_GAOGAEN_ATTACH_ROPE")) return false;
    Entity *r = rp_find(w, &w->entities[xv->captured_by]);
    return r && ult_art(r)->pkw[0] && (s32)w->tick - ult_art(r)->pkw[0] >= 14;
}

void ult_gaogaen_whip_after(World *w, Entity *victim)
{
    if (ult_gaogaen_return_due(w, victim)) ult_change_status(w, victim, (s32)rp_cv("FIGHTER_STATUS_KIND_SWING_GAOGAEN_RETURN"));
}

// --- wave 37b: the Shoulder / Lariat box against the fighter flying back (claim ult.gaogaen.follow-hit) ---------------------------------------------------------------------------------
// SPECIAL_S_SHOULDER (482) / SPECIAL_S_LARIAT (483): the script's ATTACK id 0 (damage 12 / 20, size 6 / 7, on `top`) is a plain hitbox that meets the fighter the holder holds while it flies back (RETURN
// 377, still linked): the hit loop tests it like any box (the geometry decides the record, sp_gaogaen_whip_la 417, _ld 419). The hit is a bare one (no reaction: the probe logs no_reaction), the
// victim goes to SWING_GAOGAEN_SHOULDER / _LARIAT in that record.
bool ult_gaogaen_follow_hit(const World *w, const Entity *atk, const Entity *vic)
{
    if (atk->kind != SM_KIND_FIGHTER || vic->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE || vic->game != SM_GAME_ULTIMATE) return false;
    const UltExt *xa = ult_cext(atk), *xv = ult_cext(vic);
    if (xa->status != 482 && xa->status != 483) return false;
    if (xv->status != 0x179 || xv->captured_by != (s8)entity_index(w, atk) || xa->catch_target != (s8)entity_index(w, vic)) return false;
    return !strcmp(ult_char(w, atk)->base.name, "gaogaen");
}

void ult_gaogaen_follow_taken(World *w, Entity *atk, Entity *vic)
{
    ult_change_status(w, vic, ult_cext(atk)->status == 482 ? 0x17B : 0x17A);
    ult_thrown_place(w, vic);   // (hung from the holder's node in the record of the hit: sp_gaogaen_whip_la 417)
}

// the pair in any record of the follow-up hit (the victim may already be in SHOULDER / LARIAT): the box's no-hitlag flag does not apply to it, the held fighter and the holder stop for the plain formula's frames
bool ult_gaogaen_follow_pair(const World *w, const Entity *atk, const Entity *vic)
{
    if (atk->kind != SM_KIND_FIGHTER || vic->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE || vic->game != SM_GAME_ULTIMATE) return false;
    const UltExt *xa = ult_cext(atk), *xv = ult_cext(vic);
    if ((xa->status != 482 && xa->status != 483) || xv->status < 0x179 || xv->status > 0x17B || xv->captured_by != (s8)entity_index(w, atk)) return false;
    return !strcmp(ult_char(w, atk)->base.name, "gaogaen");
}

// the Lariat's hit is a plain one in the log (a damage event, the knockback computed) whose status is the held fighter's LARIAT, not a damage status (ult_damage.c ult_damage_frame)
bool ult_gaogaen_lariat_status(World *w, Entity *vic, s32 attacker)
{
    if (attacker < 0 || attacker >= w->nentities) return false;
    const Entity *atk = &w->entities[attacker];
    if (!ult_gaogaen_follow_pair(w, atk, vic) || ult_cext(atk)->status != 483 || ult_cext(vic)->status != 0x179) return false;
    ult_change_status(w, vic, 0x17A);
    // the hit moves nobody (the game's record: hitstun 0, no damage energy), and its contact event shows no damage of its own: the damage event carries it
    UltExt *xv = ult_ext(vic);
    ult_energy_reset(w, vic, ULT_KE_DAMAGE, 0, 0.0F, 0.0F);
    ult_energy_reset(w, vic, ULT_KE_DAMAGE_NO_STOP, 0, 0.0F, 0.0F);
    xv->reaction_frame = 0.0F;
    for (u32 i = 0; i < w->hitlog.n; i++)
        if (w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].victim == (s8)entity_index(w, vic)) w->hitlog.ev[i].damage = 0.0F;
    ult_thrown_place(w, vic);
    return true;
}

// the held fighter let go by the Shoulder / Lariat hit leaves from the place it hung at (the record of the release shows the hang's pose and place, then the flight)
bool ult_gaogaen_swing_release(const World *w, const Entity *atk, const Entity *vic)
{
    if (atk->kind != SM_KIND_FIGHTER || vic->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE || vic->game != SM_GAME_ULTIMATE) return false;
    const s32 hs = ult_cext(atk)->status, vs = ult_cext(vic)->status;
    return (hs == 482 && vs == 0x17B) || (hs == 483 && vs == 0x17A) || (hs == 484 && vs == 0x17C);   // (the failure's release too: 428 of sp_gaogaen_whip_le shows 427's place, claim ult.gaogaen.failure-place)
}
