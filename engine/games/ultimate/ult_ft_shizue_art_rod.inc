// ult_ft_shizue_art_rod.inc — Isabelle's Fishing Rod (WEAPON_KIND_SHIZUE_FISHINGROD 486), the rod in her hand (research/ultimate/status_interpreter.md section 52a).
// Included at the end of ult_article_tier1.inc (the dispatch lines are the `wr_kind` ones of w4_*).
//
// What the recordings show (sp_shizue_side_hit / _air / _ground, sp_shizue_rod_close / _far; claims ult.shizue.rod-*; the lifted lua: lua2cpp_shizue shizue_fishingrod):
//  - the rod is made by the motion's script (frame 1: generate_article FISHINGROD) in START (1): the model's "start" clip plays with the owner's motion (frame and rate equal the fighter's every tick of
//    START and SHOOT), the place follows the hand;
//  - the fighter's main loop sends the Shoot link event when its SHOOT flag is up (script frame 25): SHOOT (2), the clip goes on (rate of the owner's motion) and holds its last frame;
//  - the Reel events of SPECIAL_S_HOOK (518) and SPECIAL_S_HIT put it in REEL (3), "reel" (or "hit" with a catch); SPECIAL_S_END (524) sends the End event: END (9), "end"; THROW (6).

static void wh_act(World *w, Entity *e, Entity *own);   // (wave 37a: the hook's search, ult_ft_shizue_art_rod_hook.inc)
static void wh_shoot(World *w, Entity *e, Entity *own);
static void wh_move(World *w, Entity *e);
static bool wr_kind(s32 k) { return k == ULT_WK_SHIZUE_FISHINGROD || k == ULT_WK_SHIZUE_SWING; }

#define WR_REEL_CLIP 15.0F   // the "reel" clip length (it loops)
#define WR_REEL_LAG 22       // records of the rod REEL before the empty reel line starts to come in (fitted to sp_shizue_rod_empty / _shield: ends 56 after the REEL starts)
#define WR_CLIP_END 49.0F   // the "start" clip's last frame (the trace holds af 49.0 in SHOOT)

static Entity *wr_owner(World *w, const Entity *e)
{
    Entity *o = world_entity(w, e->art.spawner);
    return o && o->kind == SM_KIND_FIGHTER ? o : NULL;
}

// The rod's place: the owner's hand (claim ult.shizue.rod-place)
static void wr_place(World *w, Entity *e)
{
    Entity *own = wr_owner(w, e);
    if (!own) return;
    if (e->art.kind == ULT_WK_SHIZUE_SWING) {   // (the owner's place to the last digit, sp_shizue_air 987 .. 1116)
        e->posture.pos.x = own->posture.pos.x, e->posture.pos.y = own->posture.pos.y;
        return;
    }
    Vec3 hj;
    bool ok = ult_joint_world(w, own, H("havel"), &hj);   // (the item's place is the left hand joint to 1e-4, sp_shizue_rod_far 341 .. 354)
    if (ok) e->posture.pos.x = hj.x, e->posture.pos.y = hj.y;
    if (getenv("ULT_ROD_DEBUG")) {
        Vec3 hl, rj, tj;
        bool o2 = ult_joint_world(w, own, H("havel"), &hl);
        bool o3 = ult_joint_world(w, own, H("rot"), &rj);
        bool o4 = ult_joint_world(w, own, H("throw"), &tj);
        fprintf(stderr, "rod t%u fr %.2f haver %d (%.4f,%.4f) havel %d (%.4f,%.4f) rot %d (%.4f,%.4f) throw %d (%.4f,%.4f)\n", w->tick, ult_art(e)->frame, ok, hj.x, hj.y, o2, hl.x, hl.y, o3, rj.x, rj.y, o4, tj.x, tj.y);
    }
}

static void wr_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    e->posture.facing = owner->posture.facing;
    e->situation = SM_AIR;
    a->pending = 0;
    a->fresh = 1;
    a->visible = 1;
    a->init_life = a->life = 0;
    a->rate = 1.0F;
    if (d->kind == ULT_WK_SHIZUE_SWING) {   // (made by the up special's script at its first frame: no status, the owner's place, the ground for its first record, then the air; sp_shizue_air 987 .. 988)
        e->situation = SM_GROUND;
        a->status = -1;
        a->motion = 0x6d9d451a9ULL;
        a->frame = 0.0F;
        return;
    }
    set_status(w, e, ULT_WS_ROD_START);
    wr_place(w, e);
    e->posture.pos_prev = e->posture.pos;
}

static void wr_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    switch (status) {
    case ULT_WS_ROD_START: a->motion = H("start"); a->frame = 0.0F; break;
    case ULT_WS_ROD_SHOOT: {
        a->pkf[0] = ult_vl(w, e, "param_fishingrod", "shoot_limit_length");
        Entity *own = wr_owner(w, e);
        if (own) wh_shoot(w, e, own);
        break;
    }   // (no motion change: the "start" clip goes on; the line is cast out to its limit)
    case ULT_WS_ROD_REEL: a->motion = H("reel"); a->frame = 0.0F; a->pkw[4] = 0; break;
    case ULT_WS_ROD_END: a->motion = H("end"); a->frame = 0.0F; break;
    default: break;
    }
}

static void wr_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = wr_owner(w, e);
    if (!own) { remove_weapon(w, e); return; }
    if (e->art.kind == ULT_WK_SHIZUE_SWING) {   // (a motion that counts a frame a record from the change, whatever the owner's rate)
        a->frame += 1.0F;
        if (a->motion == 0x8c74ede53ULL && a->frame >= 60.0F) a->frame -= 60.0F;   // (the loop of the climb is 60 frames: 59, then 0, sp_shizue_air 1066 .. 1067; wave 38h)
        e->situation = SM_AIR;
        return;
    }
    if (a->status == ULT_WS_ROD_START || a->status == ULT_WS_ROD_SHOOT) {
        a->frame = ult_cext(own)->status == 477 ? ult_cext(own)->frame : a->frame + ult_cext(own)->rate;
        if (a->frame > WR_CLIP_END) a->frame = WR_CLIP_END;
    } else if (!(a->status == ULT_WS_ROD_REEL && ult_cext(own)->status == 519 && ult_cext(own)->catch_target >= 0 && (s32)w->tick - a->pkw[1] < 12)) {   // (the hit clip holds through her stop, ult_ft_shizue_art_rod_hook.inc)
        a->frame += a->rate;
        if (a->status == ULT_WS_ROD_REEL && ult_cext(own)->catch_target < 0 && a->frame >= WR_REEL_CLIP) a->frame -= WR_REEL_CLIP;   // (the reel clip of the empty reel loops: 14, then 0 at 605 of sp_shizue_rod_empty; ult.shizue.rod-reel-lag)
    }
    wh_act(w, e, own);
}

static void wr_move(World *w, Entity *e)
{
    wr_place(w, e);
}

// The owner's rod (an index into w->entities, -1 none)
s32 ult_rod_find(const World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_ULTIMATE && e->art.kind == ULT_WK_SHIZUE_FISHINGROD && world_entity((World *)w, e->art.spawner) == owner && !ult_cart(e)->ended) return i;
    }
    return -1;
}

// WEAPON_SHIZUE_FISHINGROD_INSTANCE_WORK_ID_FLOAT_LINE_LENGTH (the only float of the rod's accessor the fighter's lua reads): the line from the hand to the hook (pkf[0])
bool ult_article_work_float(const World *w, const Entity *art, u32 id, f32 *out)
{
    (void)w;
    (void)id;
    if (art->art.kind != ULT_WK_SHIZUE_FISHINGROD) return false;
    *out = ult_cart(art)->pkf[0];
    return true;
}

// The owner's link event: its own status says which one it is
void ult_shizue_rod_event(World *w, Entity *owner)
{
    s32 st = ult_cext(owner)->status;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->art.kind != ULT_WK_SHIZUE_FISHINGROD || wr_owner(w, e) != owner || ult_art(e)->ended) continue;
        s32 to = -1;
        if (st == 477) {   // (the Cliff event of the main goes nowhere; the loop's Shoot event is sent with the script's SHOOT flag still up)
            bool ok = false, fl = false;
            u32 id = ult_lua_cval("FIGHTER_SHIZUE_STATUS_WORK_ID_SPECIAL_S_FLAG_SHOOT", &ok);
            if (ok) (void)ult_wk_get_flag(ult_cext(owner), id, &fl);
            if (fl) to = ULT_WS_ROD_SHOOT;
        }
        else if (st == 518 || st == 519) to = ULT_WS_ROD_REEL;
        else if (st == 517) to = ULT_WS_ROD_REEL;   // (SPECIAL_S_REEL past reel_delay_frame: fn_22200(reel_speed, FISHINGROD_S_REEL), the line reels in, ult_ft_shizue_art_rod_hook.inc wh_act)
        else if (st == 524) to = ULT_WS_ROD_END;
        else if (st == 522) to = ULT_WS_ROD_THROW;   // (SPECIAL_S_THROW's init sends weapon_shizue_fishingrod_throw: the rod's THROW, wave 37a)
        if (to >= 0 && ult_art(e)->status != to) set_status(w, e, to);
    }
}
