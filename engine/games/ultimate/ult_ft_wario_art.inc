// ult_ft_wario_art.inc — Wario's bike (research/ultimate/status_interpreter.md section 26a). Included by ult_article.c after ult_article_breath.inc.
//
// The bike is the first weapon whose statuses run from its own agent's lua (ult_lua_wpn.c): START, RIDE, DRIVE, WHEELIE, BUMP, the turn, ESCAPE, DOWN, APPEAL. The lua picks the motions, the work flags and the
// kinetic types; this file is the game's C++ around it (claims ult.wario.bike-*): the kinetic types' energies (param_wariobike), the ground check and the situation the lua reads, the motion clock and the
// rider. The fighter's side (Wario's SPECIAL_S_START .. DOWN) is his lua too, on the fighter interpreter; the two meet in ult_bike_fighter_status.
//
// ref: lua2cpp_wario wario_wariobike (status_funcs.py / ultimate_lift.py status: the agent's 69 functions), param_wariobike (vl.prc), sp_wario_art (SPECIAL_S at 480 on Final Destination: START 481, DRIVE 500,
// the bike leaves the floor at 581, the fighter jumps off at 621).

static bool bike_real(s32 kind) { return kind == ULT_WK_WARIO_BIKE; }
static bool bikei_kind(s32 kind) { return kind == ULT_WK_WARIO_BIKE_ITEM; }   // (the abandoned bike, an item: bike_throw)
static bool bike_kind(s32 kind) { return bike_real(kind) || bikei_kind(kind); }
static Entity *bike_of(World *w, const Entity *owner);

#define BK(w, e, n) ult_vl((w), (e), "param_wariobike", (n))
// WEAPON_KINETIC_TYPE_WARIO_WARIOBIKE_*
enum { BKT_START = 0x1F, BKT_GROUND = 0x20, BKT_AIR = 0x21, BKT_WHEELIE = 0x22, BKT_TURN = 0x23, BKT_GROUND_NO_RIDER = 0x24, BKT_AIR_NO_RIDER = 0x25, BKT_GROUND_DOWN = 0x26, BKT_AIR_DOWN = 0x27 };
// GROUND_CORRECT_KIND_*
enum { BGC_NONE = 0, BGC_GROUND = 1, BGC_GROUND_CLIFF_STOP = 2, BGC_AIR = 5 };
// the bike's own cells in UltArticle: wpn_b[0] the motion has ended (MotionModule::is_end); wpn_b[1] the motion loops; wpn_f[0] the motion's length
#define BK_ENDED(a) ((a)->wpn_b[0])
#define BK_LOOPS(a) ((a)->wpn_b[1])
#define BK_LEN(a) ((a)->wpn_f[0])
// the ground energy's drift: the game turns the speed onto the floor's line every update and it gains a little (sp_wario_art: 2.0 -> 2.0010 over ten updates, +0.0001 each; while the brake works
// each step is 0.014874, not the 0.015 of param brake_x_ground); claim ult.wario.bike-drift. The floor gives it a small y speed too (-0.0029 alternating with 0), not modelled (the bike keeps the floor)
#define BK_DRIFT 1.0e-4F
#define BK_DRIFT_BRAKE 1.26e-4F
#define BK_SHIFT_Z 0.4074F   // the model sits this far back of the bike's place (and BK_SHIFT_Y above it) at the first frame of DRIVE (see bike_place_hb)
#define BK_SHIFT_Y 0.0897F
#define BK_STICK_TURN 0.25F
#define BK_STICK 0.5F   // the wheelie's stick: above it (0.5000 did nothing, 0.5083 started it; sp_wario_stickyb_art)

Entity *ult_wpn_owner(World *w, const Entity *art)
{
    Entity *o = world_entity(w, art->art.spawner);
    return o && o->kind == SM_KIND_FIGHTER ? o : NULL;
}

bool ult_article_agent(World *w, const Entity *art, const char **module, const char **agent)
{
    (void)w;
    const UltWeaponDef *d = weapon_def(art->art.kind);
    if (!d || !d->agent) return false;
    *module = d->fighter;
    *agent = d->agent;
    return true;
}

// The lua agent of a weapon kind (NULL: no def), for the presentation's per-agent tables (ult_vfx_wfx.inc, PB-U-WFX)
const char *ult_article_kind_agent(s32 kind)
{
    const UltWeaponDef *d = weapon_def(kind);
    return d ? d->agent : NULL;
}

// The bike's shape against the stage (claim ult.wario.bike-rhombus): vl.prc says "grcorrect_shape_rhombus_modify" (up 1, down 0, half width 0.5) and the walls it meets are 10 units further out: the bumps of
// sp_wario_bumpa/b/c_art fit side points BK_RH_HW to each side of the place and BK_RH_CY over it (the first record of each BUMP and the wall it is held against to 0.015). Only the side points meet walls here;
// the shape between them and the top are not modelled (the later records of the bumps, where the bike slides along the corner, differ)
#define BK_RH_HW 10.5F
#define BK_RH_CY 9.2F
#define BK_TOUCH_R 32     // wpn_b[3]: the last correction left the right side point on a wall / the left
#define BK_TOUCH_L 64
#define BK_WALL_MARGIN 0.01F   // the ground correction's margin

// GroundModule::correct for the bike's walls: a side point inside the stage's solid is put back on the wall's line (x only; the body's underside slope is a wall line too); the touch bits are what the next
// update's lua reads with is_touch. x0: the place before this update's move (a point that was far inside a step ago is behind another part of the stage: the other end's wall)
static void bike_wall_correct(World *w, Entity *e, f32 x0)
{
    UltArticle *a = ult_art(e);
    a->wpn_b[3] &= (u8)~(BK_TOUCH_R | BK_TOUCH_L);
    const Stage *st0 = world_stage(w);
    if (!st0) return;
    Stage live = world_stage_view(w);
    f32 py = e->posture.pos.y + BK_RH_CY;
    for (s32 side = 0; side < 2; side++) {   // 0: the right point meets lines of the stage's left faces (kind LWALL), 1: the left point meets RWALL lines
        f32 sx = side ? -BK_RH_HW : BK_RH_HW, best = 0.0F;
        bool have = false;
        for (s32 i = 0; i < st0->nlines; i++) {
            const Stage *st = st0;
            if (!stage_line_own(st0, i)) {
                if (!stage_line_on(&live, i)) continue;
                st = &live;
            }
            const StageLine *ln = &st->lines[i];
            if (ln->kind != (side ? SM_LINE_RWALL : SM_LINE_LWALL)) continue;
            for (s32 k = 0; k + 1 < ln->nverts; k++) {
                if (stage_line_flags(st, i, k) & SM_SURF_PASS) continue;
                Vec2 p = stage_line_vert(st, i, k), q = stage_line_vert(st, i, k + 1);
                f32 lo = p.y < q.y ? p.y : q.y, hi = p.y < q.y ? q.y : p.y;
                if (py < lo || py > hi || hi == lo) continue;
                f32 xl = p.x + (py - p.y) * (q.x - p.x) / (q.y - p.y);
                if (!have || (side ? xl > best : xl < best)) best = xl, have = true;
            }
        }
        if (!have) continue;
        f32 px = e->posture.pos.x + sx, prev = x0 + sx;
        if (side ? prev < best - 1.0F : prev > best + 1.0F) continue;   // (it was well inside a step ago: another wall)
        f32 lim = side ? best + BK_WALL_MARGIN : best - BK_WALL_MARGIN;   // where the side point rests against the line
        if (side ? px < lim : px > lim) {
            e->posture.pos.x = lim - sx;
            a->wpn_b[3] |= side ? BK_TOUCH_L : BK_TOUCH_R;
        } else if (sm_absf(px - lim) < 0.001F) {
            a->wpn_b[3] |= side ? BK_TOUCH_L : BK_TOUCH_R;
        }
    }
}

// The floor under the bike: its height at x (the line under the top of the rhombus, up 1.0), the skin 0.01 on it as the fighters'; false with no floor
static bool bike_floor(World *w, const Entity *e, f32 *fy)
{
    f32 d = 0.0F;
    f32 top = e->posture.pos.y + 1.0F;
    // the rhombus (half width 0.5) needs the floor under both of its sides: the bike leaves the end of the floor when its leading side passes it (sp_wario_art 581)
    f32 hw = 0.0F * ult_vl(w, e, "map_collision_wariobike", "half_width");   // (the center alone decides: right-bound the bike leaves at 80.79 = 79.99 + 0.8 (sp_wario_turn 542), left-bound at -80.43 (sp_wario_art 581); 0.5 either side does not fit both)
    f32 d2;
    if (env_floor_below(w, (Vec2){ e->posture.pos.x - hw, top }, &d2) < 0 || env_floor_below(w, (Vec2){ e->posture.pos.x + hw, top }, &d2) < 0) return false;
    if (env_floor_below(w, (Vec2){ e->posture.pos.x, top }, &d) < 0) return false;
    *fy = top + d + 0.01F;   // (the distance is signed: the floor's height less the query's)
    return true;
}

// The bike's rider: the owner fighter, in one of the statuses the bike carries him in
static bool bike_carries(s32 st)
{
    return st == ULT_WARIO_S_ESCAPE_START || st == ULT_WARIO_S_ESCAPE || st == ULT_WARIO_S_RIDE || st == ULT_WARIO_S_DRIVE || st == ULT_WARIO_S_WHEELIE || st == ULT_WARIO_S_BUMP || st == ULT_WARIO_S_TURN_START || st == ULT_WARIO_S_TURN_LOOP ||
           st == ULT_WARIO_S_TURN_END || st == ULT_WARIO_S_APPEAL;
}

// The motion of a bike status: the model's motion list (wario/wariobike, ult_match.c wpath) gives its length, its loop flag and its game script
static void bike_motion(World *w, Entity *e, u64 motion, f32 frame, f32 rate)
{
    UltArticle *a = ult_art(e);
    u64 script = 0;
    u32 fl = 0;
    f32 len = 0.0F;
    a->motion = motion;
    a->frame = frame;
    a->rate = rate;
    BK_ENDED(a) = 0;
    BK_LOOPS(a) = 0;
    BK_LEN(a) = 0.0F;
    if (ult_wpath_motion(ult_char(w, e), H("wariobike"), motion, &script, &fl, &len)) {
        BK_LEN(a) = len;
        BK_LOOPS(a) = (fl & 2) != 0;
        a->rate = rate;
        ult_article_motion(w, e, "wario_wariobike", script);   // (its FT_MOTION_RATE may set the rate: the wheelie's 0.8 and 0.6, claim ult.wario.bike-wheelie)
        a->motion = motion;
        a->frame = frame;
    } else {
        memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    }
}

void ult_wpn_motion(World *w, Entity *art, u64 motion, f32 frame, f32 rate, bool inherit)
{
    if (prp_kind(art->art.kind)) { prp_wpn_motion(w, art, motion, frame, rate, inherit); return; }   // (a prop's own status code: ult_article_props.inc)
    if (!bike_kind(art->art.kind)) return;
    UltArticle *a = ult_art(art);
    f32 f = inherit ? a->frame : frame, len = 0.0F;
    if (a->status == ULT_WS_BIKE_WHEELIE && a->status_frame > 0 && a->rate > 0.0F) rate = a->rate;   // (the wheelie's loop plays at the start's rate whatever the lua passes, sp_wario_wheelie 393)
    // an inherited frame past the end of the new motion restarts it (DOWN's air twin is shorter than the frame the floor's one reached: sp_wario_dismount 445 shows frame 0 after 14)
    if (inherit && ult_wpath_motion(ult_char(w, art), H("wariobike"), motion, NULL, NULL, &len) && f >= len) f = 0.0F;
    if (inherit && a->status == ULT_WS_BIKE_DOWN && motion == H("special_air_s_down")) f = 0.0F;   // (the floor's DOWN becomes the air's from its frame 0 although the lua inherits: sp_wario_dismount 445 shows 0, both are 50 frames long; claim ult.wario.bike-down-air)
    bike_motion(w, art, motion, f, rate);
}

void ult_wpn_set_rate(World *w, Entity *art, f32 rate)
{
    (void)w;
    ult_art(art)->rate = rate;
}

void ult_wpn_ground_correct(World *w, Entity *art, s32 kind)
{
    (void)w;
    if (bike_kind(art->art.kind)) ult_art(art)->gcorrect = (u8)(kind + 1);
}

// GroundModule::is_touch on the bike's rhombus: the sides the last correction found the stage's walls against (wave 13a, claim ult.wario.bike-rhombus). The bike's shape is "grcorrect_shape_rhombus_modify"
// (up 1, down 0, half width 0.5 in vl.prc); the walls it meets are 10 units further out than that rhombus reaches and the point that meets them 9.x over its place, so the shape is modified to the model:
// a diamond with its side points BK_RH_HW to each side of the place and BK_RH_CY over it (fitted at three bumps on the battle_common body; only the walls are tested, the floor is the centre's)
bool ult_wpn_ground_touch(World *w, Entity *art, u32 mask)
{
    (void)w;
    if (!bike_kind(art->art.kind)) return false;
    const UltArticle *a = ult_art(art);
    u32 t = 0;
    if (a->wpn_b[3] & BK_TOUCH_R) t |= 4;   // GROUND_TOUCH_FLAG_RIGHT
    if (a->wpn_b[3] & BK_TOUCH_L) t |= 2;   // LEFT
    if (art->situation == SM_GROUND) t |= 8;
    return (mask & t) != 0;
}

// KineticModule::change_kinetic: the energies of the bike's types start from the speed they find (claim ult.wario.bike-kinetic: the numbers are param_wariobike's, the starts are read off sp_wario_art)
void ult_wpn_kinetic_change(World *w, Entity *art, s32 kt)
{
    if (!bike_kind(art->art.kind)) return;
    UltArticle *a = ult_art(art);
    a->kt = (s16)kt;
    f32 lr = (f32)art->posture.facing;
    f32 fy;
    bool floor = bike_floor(w, art, &fy) && art->posture.pos.y <= fy + 0.001F;
    if ((kt == BKT_GROUND || kt == BKT_AIR) && a->speed[0] == 0.0F && a->status == ULT_WS_BIKE_DRIVE)
    {
        a->speed[0] = lr * BK(w, art, floor ? "start_speed_x_ground" : "start_speed_x_air");   // (DRIVE's first update: -2.0 on the floor although the situation is still air)
        if (!floor) a->speed[1] = BK(w, art, "start_speed_y_add_air");   // (the air start leaps: sp_wario_airstart 372 shows (-1.8, 1.2))
    }
    if (kt == BKT_GROUND && a->status == ULT_WS_BIKE_TURN_END && a->speed[0] == 0.0F) {   // the turn's end rides off the other way at the slowest speed from its second record (bike_act)
    } else if (kt == BKT_GROUND) {
        a->speed[1] = 0.0F;
        if (a->status != ULT_WS_BIKE_WHEELIE) a->speed[0] += lr * BK_DRIFT;   // (the wheelie's speed is the plain 2.0 and its steps: sp_wario_sticky 392)
    }
    if (kt == BKT_GROUND) a->speed[1] = 0.0F;
}

void ult_wpn_link_event(World *w, Entity *art, s32 link_no, u64 event)
{
    (void)w;
    (void)art;
    (void)link_no;
    (void)event;   // (the bike's events to its rider: landing, bump; the rider's lua does not need them yet)
}

// --- the bike in the world -------------------------------------------------------------------------------------------------------------------------------

// The rider's statuses and the bike's go together (claim ult.wario.bike-follow: sp_wario_turn, _wheelie, _appeal show the same tick for both). The rider's side moves the bike for APPEAL and ESCAPE_START (his lua
// and his buttons); the bike's own lua moves it through the turn, the wheelie and back to DRIVE and the rider follows.
static s32 bike_fstatus(s32 bs)
{
    switch (bs) {
    case ULT_WS_BIKE_DRIVE: return ULT_WARIO_S_DRIVE;
    case ULT_WS_BIKE_WHEELIE: return ULT_WARIO_S_WHEELIE;
    case ULT_WS_BIKE_BUMP: return ULT_WARIO_S_BUMP;
    case ULT_WS_BIKE_TURN_START: return ULT_WARIO_S_TURN_START;
    case ULT_WS_BIKE_TURN_LOOP: return ULT_WARIO_S_TURN_LOOP;
    case ULT_WS_BIKE_TURN_END: return ULT_WARIO_S_TURN_END;
    default: return -1;
    }
}
static s32 bike_bstatus(s32 fs)
{
    switch (fs) {
    case ULT_WARIO_S_DRIVE: return ULT_WS_BIKE_DRIVE;
    case ULT_WARIO_S_WHEELIE: return ULT_WS_BIKE_WHEELIE;
    case ULT_WARIO_S_BUMP: return ULT_WS_BIKE_BUMP;
    case ULT_WARIO_S_TURN_START: return ULT_WS_BIKE_TURN_START;
    case ULT_WARIO_S_TURN_LOOP: return ULT_WS_BIKE_TURN_LOOP;
    case ULT_WARIO_S_TURN_END: return ULT_WS_BIKE_TURN_END;
    case ULT_WARIO_S_APPEAL: return ULT_WS_BIKE_APPEAL;
    default: return -1;
    }
}
// the work ids the bike's C++ keeps (WEAPON_WARIO_WARIOBIKE_STATUS_WORK_*)
#define BW_SPEED_LEQUAL_ZERO 0x21000003u

// Put the bike in `status`: the old one's end line, the new one's pre (the work the new status does not keep goes), then init and main
static void bike_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    s32 old = a->prev_status;
    if (old >= 0 && old != status) ult_lua_wpn_exit(w, e, old, status);
    u32 keep = 0;
    if (!ult_lua_wpn_pre(w, e, status, &keep)) keep = 0xFFFFFFFFu;
    ult_wpn_status_work(a, keep != 0);
    (void)ult_lua_wpn_enter(w, e, status);
}

// The abandoned bike (ITEM_KIND_WARIOBIKE 124; claim ult.wario.bike-escape): made at the bike's place (0.1 up) with the speed the bike had when its rider jumped off, listed from the record of the
// generate (state 1); from the next one it is state 3 (a new motion), falling by BKI_ACCEL a record to BKI_FALL_MAX with the x speed braking by BKI_BRAKE; the record it is past the blast zone (y -140.17 of -140,
// sp_wario_art 665, sp_wario_away 661) is state 6, hidden, still, the last; gone the record after
#define BKI_ACCEL 0.094F
#define BKI_FALL_MAX 3.0F
#define BKI_BRAKE 1.0e-5F
#define BKI_REST 0x36   // ITEM_STATUS_KIND_WAIT: the abandoned bike lying on the floor
static void bikei_generate(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *b = bike_of(w, owner);
    if (b) {
        e->posture.pos = e->posture.pos_prev = v3(b->posture.pos.x, b->posture.pos.y + 0.1F, b->posture.pos.z);
        a->speed[0] = ult_cart(b)->speed[0];
        a->speed[1] = ult_cart(b)->speed[1];
    }
    e->posture.facing = owner->posture.facing;
    e->situation = SM_AIR;
    a->prev_sit = (u8)e->situation;
    a->motion = 0x7fb997a80ULL;
    a->frame = 0.0F;
    a->rate = 1.0F;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->init_life = a->life = 0;
    a->next_status = -1;
    a->kt = -1;
    a->status = 1;
    const Stage *st = world_stage(w);   // (made past the blast zone it is state 6 at once)
    if (st && (e->posture.pos.y < st->blast.bottom || e->posture.pos.y > st->blast.top || e->posture.pos.x < st->blast.left || e->posture.pos.x > st->blast.right)) set_status(w, e, 6), a->fresh = 0;   // (the late phase made it: its act of the next record is the one that ends it)
}

static void bike_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    if (bikei_kind(e->art.kind)) { bikei_generate(w, owner, e); return; }
    UltArticle *a = ult_art(e);
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    e->posture.facing = owner->posture.facing;
    // a new weapon is in ENTRY (13) until its owner's lua changes it; the entrance's script makes the bike (the item list shows it from the entrance's first record to its last, its motion counting
    // with the entrance's; claim ult.wario.bike-entry). The first record shows the maker's situation, the entrance's the air
    e->situation = ult_cext(owner)->status != UST_ENTRY ? SM_GROUND : SM_AIR;   // (a new weapon is a ground one until its START changes it: sp_wario_airstart 353 shows ground with the maker in the air)
    a->prev_sit = (u8)e->situation;
    a->motion = 0x7997fc339ULL;
    a->frame = 0.0F;
    a->rate = 1.0F;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->init_life = a->life = 0;
    a->next_status = -1;
    a->kt = -1;
    a->power_mul = 1.0F;
    a->status = ULT_WS_BIKE_ENTRY;
}

// The bump throws the rider off his bike: SPECIAL_S_THROWN_OUT with AIR_STOP at the bike's speed times thrown_out_*_speed_mul, turned thrown_out_*_degree from the way back (105 degrees: forward and up at 75), the
// stop energy braking thrown_out_*_air_brake_x, and a reaction of thrown_out_*_reaction_frame frames per unit of the speed less one (sp_wario_bumpa/b/c_art: 24.2 at 1.8, 23.64 at 1.76 = 14 v - 1; the speeds 1.98 and
// 1.936 = 1.1 v at 75 degrees). The wheelie's variant (flag THROWN_OUT_WHEELIE) takes the wheelie's numbers (untraced)
static void bike_thrown_out(World *w, Entity *e, Entity *own)
{
    UltArticle *a = ult_art(e);
    bool wheelie = a->prev_status == ULT_WS_BIKE_WHEELIE;
    const char *pre = wheelie ? "thrown_out_wheelie_" : "thrown_out_drive_";
    char nm[48];
    snprintf(nm, sizeof nm, "%sspeed_mul", pre);
    f32 mul = ult_vl(w, own, "param_special_s", nm);
    snprintf(nm, sizeof nm, "%sdegree", pre);
    f32 deg = ult_vl(w, own, "param_special_s", nm);
    snprintf(nm, sizeof nm, "%sreaction_frame", pre);
    f32 rf = ult_vl(w, own, "param_special_s", nm);
    snprintf(nm, sizeof nm, "%sair_brake_x", pre);
    f32 brake = ult_vl(w, own, "param_special_s", nm);
    f32 v = sm_absf(a->speed[0]), lr = (f32)e->posture.facing, sn, cs;
    (void)ult_wk_set_flag(ult_ext(own), 0x21000011u, wheelie);   // FIGHTER_WARIO_STATUS_SPECIAL_S_FLAG_THROWN_OUT_WHEELIE
    UltExt *x = ult_ext(own);
    x->reaction_frame = rf * v - 1.0F;   // (before the status: its main's loop reads it in the same record)
    ult_change_status(w, own, ULT_WARIO_S_THROWN_OUT);
    ult_change_kinetic(w, own, 11);   // FIGHTER_KINETIC_TYPE_AIR_STOP
    ult_sincos(deg * (ULT_PI / 180.0F), &sn, &cs);
    x->en[ULT_KE_STOP].speed[0] = -lr * v * mul * cs;
    x->en[ULT_KE_STOP].brake[0] = brake;
    x->en[ULT_KE_GRAVITY].speed[1] = v * mul * sn;
}

// The weapon's status changed (set_status has stored it): the lua's lines run
static void bike_set_status(World *w, Entity *e, s32 status)
{
    if (bikei_kind(e->art.kind)) {   // 1 made, 3 falling, 6 gone (hidden, still)
        UltArticle *a = ult_art(e);
        a->frame = 0.0F;
        if (status == 3) a->motion = 0x4fb50df0cULL;
        if (status == 6) a->motion = 0x4404584aaULL, a->visible = 0, a->speed[0] = a->speed[1] = 0.0F;
        return;
    }
    if (ult_art(e)->status == ULT_WS_BIKE_ENTRY) return;   // (the entrance's: no lua, a model that plays "entry")
    UltArticle *a = ult_art(e);
    // init_settings' FS_KEEP_ATTACK (the last argument): APPEAL, BUMP, ESCAPE_START and DRIVE after an APPEAL keep the hitboxes; every other status clears them (TURN_*, WHEELIE, DOWN: sp_wario_turn 386).
    // The riderless ESCAPE clears them too: its script makes them anew a record later, a fresh attack that hits a fighter the ride hit before (sp_wario_pt_bike_fwd 418 / 419: Fox hit
    // again for 3.15; sp_wario_dismount_art 396, sp_wario_rest_art 378: no boxes in ESCAPE's first record; claim ult.wario.bike-rehit)
    if (!(status == ULT_WS_BIKE_APPEAL || status == ULT_WS_BIKE_BUMP || status == ULT_WS_BIKE_ESCAPE_START || (status == ULT_WS_BIKE_DRIVE && a->prev_status == ULT_WS_BIKE_APPEAL) ||
          status == ULT_WS_BIKE_START || status == ULT_WS_BIKE_RIDE || status == ULT_WS_BIKE_ITEM))
        hitbox_clear_all(&e->hit);
    if (status == ULT_WS_BIKE_ITEM) {   // ITEM: the item is made where the bike is, with its speed, and the bike is hidden and still (from DOWN by the lua, from the rider's jump-off and KO by bike_abandon)
        Entity *io = ult_wpn_owner(w, e);
        if (io) (void)ult_article_generate(w, io, ULT_WARIO_ARTICLE_BIKE_ITEM);
    }
    if (status == ULT_WS_BIKE_APPEAL || status == ULT_WS_BIKE_ESCAPE_START) a->pkw[6] = (a->prev_status == ULT_WS_BIKE_DRIVE || a->prev_status == ULT_WS_BIKE_WHEELIE) ? 0 : a->pkw[6];
    if (status == ULT_WS_BIKE_DRIVE && a->prev_status == ULT_WS_BIKE_TURN_END) e->posture.facing = -e->posture.facing;   // the turn is done: the bike faces the way it rides (the rider a record later)
    bike_status(w, e, status);
    if (status != ULT_WS_BIKE_ESCAPE) a->stale_fix = 0.0F;   // (the riderless ride's fixed freshness is its own, set at ESCAPE's remake)
    if (status == ULT_WS_BIKE_ITEM) { a->speed[0] = a->speed[1] = 0.0F; a->visible = 0; }
    if (status == ULT_WS_BIKE_TURN_START) {   // the motion's rate follows the speed it starts from: turn_frame_rate_min at speed_x_min_ground up to _max at speed_x_max_ground (2.0154 at 1.7631, sp_wario_turn 386)
        f32 mn = BK(w, e, "speed_x_min_ground"), mx = BK(w, e, "speed_x_max_ground"), t = (sm_absf(a->speed[0]) - mn) / (mx - mn);
        t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
        a->rate = BK(w, e, "turn_frame_rate_min") + (BK(w, e, "turn_frame_rate_max") - BK(w, e, "turn_frame_rate_min")) * t;
    }
    if (status == ULT_WS_BIKE_WHEELIE) {   // the wheelie starts in the air at wheelie_start_speed_x (kinetic AIR for the record of the change); the lua's first main, the ground correction and the ground kinetic type, comes the update after (ult.wario.bike-wheelie)
        a->speed[0] = (f32)e->posture.facing * BK(w, e, "wheelie_start_speed_x");
        a->speed[1] = 0.0F;
        a->kt = BKT_AIR;
        a->gcorrect = BGC_NONE + 1;
        e->situation = SM_AIR;
        a->wpn_b[3] |= 4;
        ult_wpn_set(a, 0x11000002u, 0u);
    }
    Entity *own = ult_wpn_owner(w, e);
    s32 fs = bike_fstatus(status);
    if (status == ULT_WS_BIKE_BUMP && own && bike_carries(ult_cext(own)->status)) {   // the bump throws the rider out in the same record (claim ult.wario.bike-bump)
        bike_thrown_out(w, e, own);
        return;
    }
    if (own && fs >= 0 && bike_carries(ult_cext(own)->status) && ult_cext(own)->status != fs) ult_change_status(w, own, fs);
}

static void bike_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_WS_BIKE_ITEM && bike_real(e->art.kind)) {   // the bike that turned into the item is gone a record after (the rider's z is back on the line: the hip's -0.2335 was for the one record)
        Entity *own = ult_wpn_owner(w, e);
        if (own) own->posture.pos.z = 0.0F;
        remove_weapon(w, e);
        return;
    }
    if (bike_real(e->art.kind) && a->status != ULT_WS_BIKE_ENTRY) {
        // a riderless bike past the blast zone (ESCAPE / DOWN off the stage) is gone, as any weapon past the dead area: kept, it was found again by the owner's next side special and
        // driven back from 600 units out through the floor while he hung in DRIVE in the air (fuzz wario seed 1; claim ult.wario.bike-start-left, Tier 4)
        const Stage *st = world_stage(w);
        Entity *own = ult_wpn_owner(w, e);
        bool riding = own && ult_cext(own)->status >= ULT_WARIO_S_START && ult_cext(own)->status <= ULT_WARIO_S_APPEAL && ult_cext(own)->status != ULT_WARIO_S_THROWN_OUT;
        if (!riding && st && (e->posture.pos.y < st->blast.bottom || e->posture.pos.y > st->blast.top || e->posture.pos.x < st->blast.left || e->posture.pos.x > st->blast.right)) {
            remove_weapon(w, e);
            return;
        }
    }
    if (bikei_kind(e->art.kind)) {
        if (a->status == 6) { remove_weapon(w, e); return; }
        if (a->status == 1) { set_status(w, e, 3); }
        else a->frame += a->rate;
        if (a->status == BKI_REST) {   // (lying on the floor: it falls again when the floor goes from under it)
            f32 fy;
            if (bike_floor(w, e, &fy) && e->posture.pos.y <= fy + 0.001F) { a->speed[0] = a->speed[1] = 0.0F; return; }
            set_status(w, e, 3);
        }
        a->speed[1] -= BKI_ACCEL;
        if (a->speed[1] < -BKI_FALL_MAX) a->speed[1] = -BKI_FALL_MAX;
        a->speed[0] += a->speed[0] < 0.0F ? BKI_BRAKE : -BKI_BRAKE;
        return;
    }
    Entity *own = ult_wpn_owner(w, e);
    if (a->status == ULT_WS_BIKE_ENTRY) {   // the entrance's bike: its motion counts with the entrance and it goes when the entrance does (claim ult.wario.bike-entry)
        if (!own || ult_cext(own)->status != UST_ENTRY || ult_cext(own)->motion_ended) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        a->visible = a->frame < 69.0F;   // (the entrance's expression script hides the bike at its frame 69: ArticleModule::set_visibility_whole, sp_wario_art 73)
        return;
    }
    // the energy of the kinetic type: its speeds for this update (the brake first, then the move)
    f32 lr = (f32)e->posture.facing;
    if (a->status == ULT_WS_BIKE_WHEELIE && (a->wpn_b[3] & 4)) {
        a->wpn_b[3] &= ~4;
        a->kt = BKT_GROUND;
        a->gcorrect = BGC_GROUND + 1;
    }
    if (a->status == ULT_WS_BIKE_TURN_END && a->kt == BKT_GROUND && a->speed[0] == 0.0F && a->status_frame >= 1)   // (0.90013 at sp_wario_turn 414: the first record of TURN_END is at rest)
        a->speed[0] = -lr * (BK(w, e, "speed_x_min_ground") + BK_DRIFT);
    // the brake works from the frame past brake_start_frame of the drive (the lua's START_FRAME counts it from DRIVE's main; ESCAPE_START keeps it and the brake goes on)
    bool braking = (f32)(s32)ult_wpn_get(a, 0x11000001u) > BK(w, e, "brake_start_frame") && a->status != ULT_WS_BIKE_TURN_END;   // WEAPON_WARIO_WARIOBIKE_STATUS_WORK_INT_START_FRAME
    // the rider's stick forward (along the heading) speeds the driving bike up by accel_x_rate x the stick a record, to speed_x_max_ground / _air, and holds the brake off (sp_wario_pt_bike_fwd:
    // 2.0 -> 2.15 .. -> 2.6 from 352 and 2.6 to the dismount at 391 with the stick held; Wario ends 71 units further than with the brake. The threshold is the turn's dead zone: assumed;
    // claim ult.wario.bike-accel)
    f32 fwd = 0.0F;
    {
        Entity *rider = ult_wpn_owner(w, e);
        if (rider && a->status == ULT_WS_BIKE_DRIVE && ult_cext(rider)->status == ULT_WARIO_S_DRIVE) fwd = ult_cext(rider)->pad.stick[0] * lr;
        if (fwd < BK_STICK_TURN) fwd = 0.0F;
    }
    if (fwd > 0.0F) braking = false;
    // the motion rate of a driving bike follows the speed it has at the start of the update: vibration_min at speed_x_min up to vibration_max at speed_x_max, the ranges of the floor while the wheels
    // touched it at the start of the last update (sp_wario_art: 3.41176 at 2.0 = 0.5 + 4.5 (2.0 - 0.9) / (2.6 - 0.9), 2.08824 at 1.5 the update after it left the edge, 2.15937 at 1.49 in the air; claim ult.wario.bike-rate)
    if ((a->status == ULT_WS_BIKE_DRIVE || a->status == ULT_WS_BIKE_APPEAL) && (a->kt == BKT_GROUND || a->kt == BKT_AIR) && a->motion != H("special_s_landing")) {   // (the taunt keeps the drive's motion, sp_wario_appeal)
        bool gr = a->wpn_b[2] != 0;
        f32 mn = BK(w, e, gr ? "speed_x_min_ground" : "speed_x_min_air"), mx = BK(w, e, gr ? "speed_x_max_ground" : "speed_x_max_air"), t = (sm_absf(a->speed[0]) - mn) / (mx - mn);
        t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
        a->rate = BK(w, e, "vibration_min") + (BK(w, e, "vibration_max") - BK(w, e, "vibration_min")) * t;
    }
    if (a->kt == BKT_TURN) {   // the turn's brake: turn_brake a record down to rest; the flag the lua reads comes a record after the rest (sp_wario_turn 412 / 413)
        f32 v = sm_absf(a->speed[0]);
        if (v <= 0.0F) ult_wpn_set(a, BW_SPEED_LEQUAL_ZERO, 1);
        v -= BK(w, e, "turn_brake");
        if (v < 0.0F) v = 0.0F;
        a->speed[0] = a->speed[0] < 0.0F ? -v : v;
        a->speed[1] = 0.0F;
    } else if (a->kt == BKT_GROUND_NO_RIDER || a->kt == BKT_GROUND_DOWN) {   // the empty bike on the floor brakes by brake_x_ground_no_rider; below speed_x_min_no_rider it falls over (DOWN, claim ult.wario.bike-down)
        f32 v = sm_absf(a->speed[0]) - BK(w, e, "brake_x_ground_no_rider");
        if (v < 0.0F) v = 0.0F;
        a->speed[0] = a->speed[0] < 0.0F ? -v : v;
        if (a->status == ULT_WS_BIKE_ESCAPE && v < BK(w, e, "speed_x_min_no_rider")) a->next_status = ULT_WS_BIKE_DOWN;   // (sp_wario_dismount 430: 0.77827 after 0.80327)
    } else if (a->kt == BKT_AIR_NO_RIDER || a->kt == BKT_AIR_DOWN) {
        // (run off the floor's end the empty bike falls over too: ESCAPE leaves the floor at sp_wario_pt_bike_fwd 427, 2.32 a record, and is DOWN in the air the record after; claim ult.wario.bike-escape-edge)
        if (a->status == ULT_WS_BIKE_ESCAPE && a->next_status < 0) a->next_status = ULT_WS_BIKE_DOWN;
        if (a->status_frame >= 1 || a->kt == BKT_AIR_NO_RIDER) {   // (the air brake of the empty bike works from the second update: sp_wario_dismount 446, -0.4033 -> -0.4028)
            f32 v = sm_absf(a->speed[0]) - BK(w, e, "brake_x_air_no_rider");
            if (v < 0.0F) v = 0.0F;
            a->speed[0] = a->speed[0] < 0.0F ? -v : v;
        }
        a->speed[1] -= BK(w, e, "accel_y");
        if (a->speed[1] < -BK(w, e, "speed_y_max")) a->speed[1] = -BK(w, e, "speed_y_max");
    } else if (a->status == ULT_WS_BIKE_WHEELIE && (a->kt == BKT_GROUND || a->kt == BKT_AIR)) {
        {   // WEAPON_WARIO_WARIOBIKE_STATUS_WORK_INT_WHEELIE_KEEP_FRAME: the frames the stick has been kept up in the wheelie (the lua ends it past wheelie_max_frame of them, or with the stick down past wheelie_min_frame, or below wheelie_min_speed); sp_wario_sticky_art keeps it up for a few frames and the wheelie lasts 51, sp_wario_wheelie_art for 40
            Entity *wo = ult_wpn_owner(w, e);
            if (wo && a->status_frame >= 1 && ult_cext(wo)->pad.stick[1] > BK_STICK) ult_wpn_set(a, 0x11000002u, ult_wpn_get(a, 0x11000002u) + 1u);
        }   // the wheelie slows by wheelie_dec_speed a record from the second after the start (ult.wario.bike-wheelie)
        f32 v = sm_absf(a->speed[0]);
        if (a->status_frame >= 2) v -= BK(w, e, "wheelie_dec_speed") * 1.00002F;   // (the hair: 50 plain f32 steps of 0.01 from 2.0 land on 1.5000005 where the game's land under wheelie_min_speed 1.5 and the lua ends the wheelie, sp_wario_sticky 442)
        a->speed[0] = a->speed[0] < 0.0F ? -v : v;
        if (a->kt == BKT_AIR) {
            a->speed[1] -= BK(w, e, "accel_y");
            if (a->speed[1] < -BK(w, e, "speed_y_max")) a->speed[1] = -BK(w, e, "speed_y_max");
        }
    } else if (a->kt == BKT_GROUND) {
        if (braking) {
            f32 mn = BK(w, e, "speed_x_min_ground"), br = BK(w, e, "brake_x_ground"), v = sm_absf(a->speed[0]), dec = br - BK_DRIFT_BRAKE;
            if (a->status == ULT_WS_BIKE_APPEAL || a->status == ULT_WS_BIKE_ESCAPE_START) {   // off the drive the brake wanes: 1.105e-4 less every record from the second, down to 0.011308 (sp_wario_appeal 391 .. 432, sp_wario_dismount 381 .. 396; claim ult.wario.bike-brake-wane)
                dec = 0.014874F - (a->status == ULT_WS_BIKE_APPEAL ? 1.13e-4F : 1.33e-4F) * (f32)(a->pkw[6] > 0 ? a->pkw[6] : 0);   // (the slope of the two recordings: the rule behind is not found)
                if (dec < 0.011308F) dec = 0.011308F;
                a->pkw[6]++;
            }
            v = v - br > mn ? v - dec : (v > mn ? mn + 1.25e-4F : v);   // (rests 0.00013 over the minimum: sp_wario_turn 500 .. 640)
            a->speed[0] = lr * v;
        } else if (fwd > 0.0F) {
            f32 v = sm_absf(a->speed[0]) + BK(w, e, "accel_x_rate") * fwd, mx = BK(w, e, "speed_x_max_ground");
            a->speed[0] = lr * (v < mx ? v : mx);
        } else if (a->status != ULT_WS_BIKE_TURN_END) {   // (the turn's end holds its speed, sp_wario_turn 414 .. 434)
            a->speed[0] += lr * BK_DRIFT;
        }
    } else if (a->kt == BKT_AIR) {
        f32 br = braking ? BK(w, e, "brake_x_air") : 0.0F, v = sm_absf(a->speed[0]), mn = BK(w, e, "speed_x_min_air");
        v = v - br > mn ? v - br : (v > mn ? mn : v);   // (the brake stops at speed_x_min_air: sp_wario_away 635, -0.9)
        if (fwd > 0.0F) {
            f32 mx = BK(w, e, "speed_x_max_air");
            v = v + BK(w, e, "accel_x_rate") * fwd;
            if (v > mx) v = mx;
        }
        a->speed[0] = a->speed[0] < 0.0F ? -v : v;
        a->speed[1] -= BK(w, e, "accel_y");
        f32 mx = BK(w, e, "speed_y_max");
        if (a->speed[1] < -mx) a->speed[1] = -mx;
    }
    // the bike's blows hit harder with its speed (C++ around the ATTACK: speed_attack_mul at the top speed, from speed_attack_disable up; sp_wario_art 533: 6.734377 at the speed 1.658975 =
    // 7 x 1.05 x 1.2 x 1.6 (1.658975 - 0.8) / (2.6 - 0.8); claim ult.wario.bike-power)
    if (a->status == ULT_WS_BIKE_DRIVE) {
        f32 dis = BK(w, e, "speed_attack_disable"), mx = BK(w, e, "speed_x_max_ground"), v = sm_absf(a->speed[0]);
        a->power_mul = v >= dis ? BK(w, e, "speed_attack_mul") * (v - dis) / (mx - dis) : 0.0F;
    }
    if (a->status == ULT_WS_BIKE_ESCAPE && a->status_frame == 1) {
        // the riderless ride's boxes come back a record after ESCAPE cleared them: the ride's ATTACKs (the drive motion's game script 0x121ea902e8) made anew, a fresh attack (claim
        // ult.wario.bike-rehit; the ESCAPE motion's own script has none, so what remakes them in the game is not found: Tier 4)
        // The riderless ride's hit takes attack_mul_no_rider (0.5) and is fresh: Fox hit again at 419 for 3.15 = 5 (the air box, Fox in the air) x 0.5 x 1.05 x 1.2, not staled by the
        // ride's first hit at 400 (claim ult.wario.bike-rehit-power; one sample, the C++ around the ATTACK is not read)
        a->power_mul = BK(w, e, "attack_mul_no_rider");
        a->stale_fix = 1.05F;
        const UltChar *c = ult_char(w, e);
        for (u32 i = 0; i < c->nascripts; i++)
            if (c->ascripts[i].agent == H("wario_wariobike") && c->ascripts[i].name == 0x121ea902e8ULL && c->ascripts[i].category == ULT_CAT_GAME) {
                ScriptThread t;
                memset(&t, 0, sizeof t);
                script_start(&t, c->ascripts[i].script, 1.0F, 0.0F, false);
                script_step(w, e, &t, 1.0F, -1.0F);
                break;
            }
    }
    f32 was = a->frame;
    a->frame += a->rate;
    if (a->status == ULT_WS_BIKE_DOWN && a->kt == BKT_AIR_DOWN && a->frame >= 8.0F) a->next_status = ULT_WS_BIKE_ITEM;   // the empty bike falls over for 8 frames in the air, then it is the abandoned item (sp_wario_dismount 453, sp_wario_rest 461; claim ult.wario.bike-down-item)
    if (BK_LEN(a) > 0.0F && a->frame >= BK_LEN(a)) {
        if (BK_LOOPS(a)) a->frame -= BK_LEN(a);
        else { a->frame = BK_LEN(a); BK_ENDED(a) = 1; }
    }
    // the end motion's script waits fractions: its hitbox comes at the update the motion reaches frame 15 with a quarter of the wait left (sp_wario_wheelie_art 430, sp_wario_sticky_art 451); the engine's clock needs another step for it. A tenth more of the step brings it in on time (the motion's other waits do not end earlier by it)
    script_step(w, e, &e->scripts[0], a->motion == H("special_s_wheelie_end") ? a->rate * 1.1F : a->rate, was);
}

// The bike's height over the floor in the wheelie (sp_wario_wheelie_art 382 .. 423; claim ult.wario.bike-wheelie-y): its place rises and falls with the pitch by a curve the game's collision gives and
// this engine does not derive (the rhombus on the pitching model); the start motion's offsets at every 1.25 frames from its 0 (the loop holds the last, the end motion 0.0451 -> 0.0371 over its first 1.67 frames)
static f32 bike_wheelie_y(const Entity *e)
{
    static const f32 kStart[13] = { 0.0F, -0.0205F, 0.0499F, 0.1301F, 0.2082F, 0.2861F, 0.3257F, 0.3359F, 0.3109F, 0.2502F, 0.1730F, 0.0978F, 0.0451F };
    const UltArticle *a = ult_art(e);
    if (a->motion == H("special_s_wheelie_start")) {
        f32 x = a->frame / 1.25F;
        if (x <= 0.0F) return 0.0F;
        if (x >= 12.0F) return kStart[12];
        s32 k = (s32)x;
        return kStart[k] + (kStart[k + 1] - kStart[k]) * (x - (f32)k);
    }
    if (a->motion == H("special_s_wheelie_end")) {
        f32 u = a->frame / 1.66667F;
        return 0.0451F + (0.0371F - 0.0451F) * (u > 1.0F ? 1.0F : u);
    }
    return 0.0451F;
}

static void bike_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (bikei_kind(e->art.kind)) {
        f32 fy;
        const bool over = a->status == 3 && a->speed[1] <= 0.0F && bike_floor(w, e, &fy) && e->posture.pos.y >= fy - 0.001F;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        // the abandoned bike lands on the floor it falls onto and lies there (PT1219: it fell through the stage; the game's item lands, its landing's motion and bounce are not
        // recorded; claim ult.wario.bike-item-land)
        if (over && bike_floor(w, e, &fy) && e->posture.pos.y <= fy) {
            e->posture.pos.y = fy;
            a->speed[0] = a->speed[1] = 0.0F;
            e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
            set_status(w, e, BKI_REST);
        }
        return;
    }
    if (a->status == ULT_WS_BIKE_ENTRY) return;
    {   // do the wheels touch the floor at the start of the update (the next update's motion rate reads it)
        f32 fy0;
        a->wpn_b[2] = bike_floor(w, e, &fy0) && e->posture.pos.y <= fy0 + 0.001F;
    }
    f32 x0 = e->posture.pos.x;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    // GroundModule: what the correction kind makes of the floor under the rhombus (down 0): none leaves the bike in the air, AIR lands it when it falls onto the floor, GROUND keeps it on the floor
    // and lets it run off the end (claim ult.wario.bike-ground: START keeps no floor, DRIVE lands at 501, the bike runs off the edge at 581)
    a->prev_sit = (u8)e->situation;
    s32 sit_was = e->situation;
    s32 gc = a->gcorrect ? a->gcorrect - 1 : BGC_NONE;
    f32 fy;
    bool floor = bike_floor(w, e, &fy);
    // (the ground correction follows the floor it stands on, not any floor below: driven off a platform's end the bike leaves it, it does not drop to the stage's floor 47 units down in one tick,
    // Wario's bike on Battlefield's top platform, fuzzer teleport special_s_turn_loop; the 3.0 reach is ours, a step of a slope is under it)
    if (floor && sit_was == SM_GROUND && e->posture.pos.y - fy > 3.0F && (gc == BGC_GROUND || gc == BGC_GROUND_CLIFF_STOP)) floor = false;
    if (gc == BGC_GROUND || gc == BGC_GROUND_CLIFF_STOP) {
        if (e->situation == SM_GROUND && !floor) {
            e->situation = SM_AIR;
            if (a->status == ULT_WS_BIKE_WHEELIE && a->motion == H("special_s_wheelie")) e->posture.pos.y -= bike_wheelie_y(e);   // (leaving the floor in the loop drops the pitch's height at once: sp_wario_sticky 423)
        } else if (floor && (e->situation == SM_GROUND || (a->speed[1] <= 0.0F && e->posture.pos.y <= fy + 0.001F))) {
            e->posture.pos.y = fy + (a->status == ULT_WS_BIKE_WHEELIE ? bike_wheelie_y(e) : 0.0F);
            a->speed[1] = 0.0F;
            e->situation = SM_GROUND;
        }
    } else if (gc == BGC_AIR) {
        if (floor && a->speed[1] <= 0.0F && e->posture.pos.y <= fy + 0.001F) {
            e->posture.pos.y = fy;
            a->speed[1] = 0.0F;
            e->situation = SM_GROUND;
        } else {
            e->situation = SM_AIR;
        }
    } else {
        e->situation = SM_AIR;
    }
    bike_wall_correct(w, e, x0);
    if (a->status == ULT_WS_BIKE_DRIVE) {
        if (sit_was == SM_GROUND && e->situation == SM_AIR) a->wpn_b[3] |= 16;   // (it left the floor: a landing later plays the landing motion)
        else if (sit_was != SM_GROUND && e->situation == SM_GROUND && (a->wpn_b[3] & 16)) {   // sp_wario_airstart 416: the landing motion, 15 frames at rate 1, then the drive's again (the lua)
            a->wpn_b[3] &= ~16;
            ult_wpn_motion(w, e, H("special_s_landing"), 0.0F, 1.0F, false);
        }
    }
}

// The jump-off's throw (claim ult.wario.bike-escape): at the rider's SPECIAL_S_ESCAPE motion frame 11 his game script raises FIGHTER_WARIO_STATUS_SPECIAL_S_FLAG_ESCAPE; on that update the bike takes ITEM
// (hidden, still, gone the record after) and the abandoned bike item is made in its place; the rider is put on the bike's hip (0.967 behind, 10.797 up of the bike's place, 0.2335 to the side) and flies
// from it with AIR_STOP: param_special_s escape_speed_x / _y turned 5 degrees toward the horizontal, facing away from the bike's heading (gravity y 2.8 -> 2.6586, stop x 1.5 -> 1.7383 at sp_wario_art 636;
// the turn is exactly 5.0000 degrees in both recordings, whatever the bike's speed: 0.96 in _art, 0.9 in _away)
#define BK_ESCAPE_TURN_DEG 5.0F
// The bike becomes the item (ITEM, hidden and still, gone the record after) and the abandoned bike is made where it stood: when the rider jumps off and when he is KO'd (sp_wario_turn 652: DEAD, the
// item made in the same record, past the blast zone at once: state 6)
static void bike_abandon(World *w, Entity *e, Entity *own)
{
    (void)own;
    set_status(w, e, ULT_WS_BIKE_ITEM);   // (bike_set_status makes the item)
}

static void bike_throw(World *w, Entity *e, Entity *own)
{
    f32 lr = (f32)e->posture.facing;
    bool air = e->situation != SM_GROUND;
    ult_set_situation(w, own, SM_AIR);   // (the launch is in the air whatever the bike stood on)
    if (air) bike_abandon(w, e, own);                   // in the air the bike is the item (sp_wario_art 636)
    else { set_status(w, e, ULT_WS_BIKE_ESCAPE); ult_art(e)->wpn_b[3] |= 2; }   // on the floor it goes on without a rider: ESCAPE, then DOWN (sp_wario_dismount 396)
    // the rider's place: the bike's hip joint, which sits on the wheels' contact (0.967 behind and 10.797 up in the air, sp_wario_art 636; 3.245 and 9.155 on the floor, sp_wario_dismount 396: fitted, claim ult.wario.bike-escape)
    own->posture.pos = v3(e->posture.pos.x - lr * (air ? 0.967F : 3.245F), e->posture.pos.y + (air ? 10.797F : 9.155F), e->posture.pos.z - 0.2335F);
    ult_change_kinetic(w, own, 11);   // FIGHTER_KINETIC_TYPE_AIR_STOP
    f32 sx = ult_vl(w, own, "param_special_s", "escape_speed_x"), sy = ult_vl(w, own, "param_special_s", "escape_speed_y"), sn, cs;
    ult_sincos((air ? BK_ESCAPE_TURN_DEG : 0.0127F) * (ULT_PI / 180.0F), &sn, &cs);   // (from the floor: 0.0127 degrees, the slope's trace of the ground energy)
    UltExt *x = ult_ext(own);
    x->en[ULT_KE_STOP].speed[0] = lr * (sx * cs + sy * sn);
    x->en[ULT_KE_GRAVITY].speed[1] = sy * cs - sx * sn;
}

// The rider rides: his place is the bike's with the offset of the saddle, his motion frame the bike's (claim ult.wario.bike-rider)
static void bike_rider(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = ult_wpn_owner(w, e);
    if (own && a->status == ULT_WS_BIKE_START && ult_cext(own)->status == ULT_WARIO_S_START) {   // START: the bike is where the rider is, in the air too (sp_wario_airstart 354 .. 371; claim ult.wario.bike-airstart)
        e->posture.pos.x = own->posture.pos.x;
        e->posture.pos.y = own->posture.pos.y;
        return;
    }
    if (!own || !bike_carries(ult_cext(own)->status) || a->status == ULT_WS_BIKE_ITEM || (a->wpn_b[3] & 2)) return;   // (2: thrown off already)
    if (ult_cext(own)->status == ULT_WARIO_S_ESCAPE && (a->status == ULT_WS_BIKE_ESCAPE_START || a->status == ULT_WS_BIKE_ESCAPE)) {
        bool thrown = false;
        (void)ult_wk_get_flag(ult_cext(own), 0x2100000Du, &thrown);   // FIGHTER_WARIO_STATUS_SPECIAL_S_FLAG_ESCAPE
        if (thrown) { bike_throw(w, e, own); return; }
    }
    f32 lr = (f32)e->posture.facing;
    if (a->wpn_b[3] & 8) {   // the first DRIVE of an air start: the bike is where the rider's fall took it (it was on him in START); he is put on its saddle as always (sp_wario_airstart 372)
        a->wpn_b[3] &= ~8;
        e->posture.pos.y = own->posture.pos.y;
        e->posture.pos.x = own->posture.pos.x;   // (and x: the bike copied the rider's place a record before his fall's last step, 0.39 behind the game's; the wall the bump meets is that close: sp_wario_bumpa_art 396)
    }
    bool off = ult_cext(own)->status == ULT_WARIO_S_ESCAPE_START || ult_cext(own)->status == ULT_WARIO_S_ESCAPE;   // (jumping off: on the bike's place, sp_wario_art 622 .. 635)
    if (ult_cext(own)->status == ULT_WARIO_S_TURN_START || ult_cext(own)->status == ULT_WARIO_S_TURN_LOOP || ult_cext(own)->status == ULT_WARIO_S_TURN_END) off = true;   // (and for the rest of the ride after a turn, sp_wario_turn 386 .. 640)
    if (a->wpn_b[3] & 2) return;   // thrown off: the bike goes on alone
    if (a->prev_status == ULT_WS_BIKE_TURN_END || (a->wpn_b[3] & 1)) { off = true; a->wpn_b[3] |= 1; }
    if (a->motion == H("special_s_landing")) off = true;   // (the landing's pose has no offset to the bike: sp_wario_airstart 416 .. 430)
    if (a->status == ULT_WS_BIKE_DRIVE && a->prev_status == ULT_WS_BIKE_TURN_END && a->status_frame >= 1 && own->posture.facing != e->posture.facing) own->posture.facing = e->posture.facing;
    own->posture.pos.x = e->posture.pos.x - (off ? 0.0F : lr * (BK_SHIFT_Z + 0.04F));   // (the shift of the model, its mean over the drive: it varies 0.38 .. 0.52 with the animation)
    own->posture.pos.y = e->posture.pos.y + (off ? 0.0F : BK_SHIFT_Y + 0.01F);
    // the rider's motion is the bike's (the constraint links the two models' motions by name: DRIVE 0xfcb07f1ed on both from sp_wario_art 500, its frame the bike's)
    s32 fst = ult_cext(own)->status;
    if (fst == ULT_WARIO_S_WHEELIE) {   // the wheelie: the rider keeps his own clock (rate 5/3 against the bike's 1.25); his place is the bike's with his motion's root offset (the rider's Trans z, ahead of the bike: sp_wario_wheelie 381 .. 450; claim ult.wario.bike-wheelie)
        UltExt *rx = ult_ext(own);
        const UltMotionDef *md = ult_motion_def(w, own, rx->motion);
        if (!md || md->kind != a->motion) {   // (his motions follow the bike's by name; the rate multiplier the script set stays through the loop)
            f32 mul = rx->rate_mul;
            ult_change_motion(w, own, a->motion, 0.0F, rx->rate);
            if (rx->rate_mul <= 0.0F) rx->rate_mul = mul;
        }
        Vec3 tt = ult_trans_at(w, own, rx->motion, rx->frame);
        own->posture.pos.x = e->posture.pos.x - lr * tt.z;
        own->posture.pos.y = e->posture.pos.y;
    } else if (fst == ULT_WARIO_S_DRIVE || fst == ULT_WARIO_S_TURN_START || fst == ULT_WARIO_S_TURN_LOOP || fst == ULT_WARIO_S_TURN_END) {
        const UltMotionDef *md = ult_motion_def(w, own, ult_cext(own)->motion);
        if (!md || md->kind != a->motion) ult_change_motion(w, own, a->motion, a->frame, 1.0F);
        ult_ext(own)->frame = a->frame;
    }
}

// A hitbox on the bike's hip joint (the script's node 0x035dbfe258): the joint's place over the motion (the model's path, sampled at load) plus the script's offset, turned by the joint, in the model's space
// (x sideways, y up, z forward), then onto the bike: z along its facing. The model sits (0.4074 back, 0.0897 up) of the bike's place at the first frame of DRIVE (the rider's offset there too: the game puts the model
// on the wheels' contact; the shift varies with the suspension's animation, untraced: claim ult.wario.bike-model-shift)
static void bike_place_hb(World *w, Entity *e, Hitbox *hb)
{
    UltArticle *a = ult_art(e);
    f32 t[12] = { 0 };
    if (!ult_wpath_get(ult_char(w, e), H("wariobike"), H("hip"), a->motion, a->frame, t)) { t[1] = 4.4829F; t[2] = -1.0891F; t[3] = t[7] = t[11] = 1.0F; }
    f32 ox = hb->offset.x, oy = hb->offset.y, oz = hb->offset.z;
    f32 mx = t[0] + t[3] * ox + t[4] * oy + t[5] * oz, my = t[1] + t[6] * ox + t[7] * oy + t[8] * oz, mz = t[2] + t[9] * ox + t[10] * oy + t[11] * oz;
    f32 lr = (f32)e->posture.facing;
    Vec3 p = v3(e->posture.pos.x + lr * (mz - BK_SHIFT_Z), e->posture.pos.y + my + BK_SHIFT_Y, e->posture.pos.z + mx);
    if (hb->state == SM_HB_NEW) {
        hb->pos = hb->pos_prev = p;
        hb->state = SM_HB_FIRST;
    } else {
        hb->pos_prev = hb->pos;
        hb->pos = p;
        hb->state = SM_HB_SWEPT;
    }
}

// The rider's stick on the driving bike (native: neither lua reads it; claim ult.wario.bike-input): the stick pushed back (against the bike's heading) on the floor turns it, pushed up starts the wheelie
// (sp_wario_turn 385 -> TURN_START 386, sp_wario_wheelie 380 -> WHEELIE 381; the thresholds from the ladders of wave 12a: back, anything past the dead zone; up, above 0.5)

static void bike_input(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = ult_wpn_owner(w, e);
    if (!own || a->status != ULT_WS_BIKE_DRIVE || a->next_status >= 0 || ult_cext(own)->status != ULT_WARIO_S_DRIVE || e->situation != SM_GROUND) return;
    f32 sx = ult_cext(own)->pad.stick[0] * (f32)e->posture.facing, sy = ult_cext(own)->pad.stick[1];
    if (ult_wpn_get(a, 0x21000012u)) return;   // WEAPON_WARIO_WARIOBIKE_STATUS_WORK_FLAG_DISABLE_TURN
    if (sx <= -BK_STICK_TURN) set_status(w, e, ULT_WS_BIKE_TURN_START);   // (the stick the game read, 0.2583 for 0.3 asked, turned it; 0.23 asked read 0, so the threshold is somewhere in that dead zone: 0.25; sp_wario_stickx_art 366, _stickxb_art)
    else if (sy > BK_STICK) set_status(w, e, ULT_WS_BIKE_WHEELIE);   // (above 0.5, not at it: 0.5000 did nothing and 0.5083 started it; sp_wario_stickyb_art 366 / 371)
}

static void bike_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (bikei_kind(e->art.kind)) {   // the record past the blast zone is the last that moves it; then it is hidden and still (the record shows the move and the new state together)
        const Stage *st = world_stage(w);
        if (a->status != 6 && st && (e->posture.pos.y < st->blast.bottom || e->posture.pos.y > st->blast.top || e->posture.pos.x < st->blast.left || e->posture.pos.x > st->blast.right)) set_status(w, e, 6);
        return;
    }
    if (a->status == ULT_WS_BIKE_ENTRY) return;
    if (a->status_frame > 0) {
        {   // WEAPON_WARIO_WARIOBIKE_STATUS_WORK_FLOAT_LR (0x1000008): the bike's heading, which the walls' tests in DRIVE / WHEELIE / DOWN read (the lua never sets it; claim ult.wario.bike-lr)
            f32 lrf = (f32)e->posture.facing;
            u32 lrb;
            memcpy(&lrb, &lrf, 4);
            ult_wpn_set(a, 0x01000008u, lrb);
        }
        (void)ult_lua_wpn_loop(w, e);
        if (a->next_status >= 0) {
            s32 n = a->next_status;
            a->next_status = -1;
            set_status(w, e, n);
        }
    }
    bike_input(w, e);
    bike_rider(w, e);
}

static void bike_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (bikei_kind(e->art.kind)) return;
    if (e->art.outcome & SM_AOUT_SHIELD) return;
    a->hitlag = t3_victim_lag(w, e);
}

// --- the fighter's side ------------------------------------------------------------------------------------------------------------------------------

static Entity *bike_of(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *b = &w->entities[i];
        if (b->kind == SM_KIND_ARTICLE && b->game == SM_GAME_ULTIMATE && bike_real(b->art.kind) && world_entity(w, b->art.spawner) == owner && !ult_cart(b)->ended &&
            ult_cart(b)->status != ULT_WS_BIKE_ENTRY)
            return b;
    }
    return NULL;
}

// One bike at a time (claim ult.wario.bike-one): Wario's bike out, as the weapon he rides or as the abandoned bike item, any status (not the entrance's)
static bool bike_out(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *b = &w->entities[i];
        if (b->kind == SM_KIND_ARTICLE && b->game == SM_GAME_ULTIMATE && bike_kind(b->art.kind) && world_entity(w, b->art.spawner) == owner && !ult_cart(b)->ended &&
            ult_cart(b)->status != ULT_WS_BIKE_ENTRY)
            return true;
    }
    return false;
}

// Wario's abandoned bike (the item) lying on the floor within reach of a remount (claim ult.wario.bike-remount), NULL none
#define BK_REMOUNT_X 22.75F   // (22.5 from the item rides, 23 searches: the bound between, not a parameter found)
#define BK_REMOUNT_Y 10.0F
static Entity *bike_item_near(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *b = &w->entities[i];
        if (b->kind != SM_KIND_ARTICLE || b->game != SM_GAME_ULTIMATE || !bikei_kind(b->art.kind) || world_entity(w, b->art.spawner) != owner || ult_cart(b)->ended) continue;
        if (sm_absf(b->posture.pos.x - owner->posture.pos.x) <= BK_REMOUNT_X && sm_absf(b->posture.pos.y - owner->posture.pos.y) <= BK_REMOUNT_Y) return b;
    }
    return NULL;
}

#define BK_INTERVAL_ID 0x100000F6u   // the frames left before the next bike (param_special_s interval_time from the last one's end): a work int of the sim's own
#define BK_SEEN_ID 0x100000F7u       // a bike was out in the frame before (none of Wario's own ids is 0x100000F6 / F7)

// Wario's frame (ult_wario_frame): the interval starts when his last bike is gone (the item fallen off the stage, broken), and counts down each frame after.
// sp_wario_rebike_lost: the item gone at 470, the side special SEARCH up to 811 and START at 850 (470 + 360 = 830); a KO does not end it (SEARCH at 1171 after the
// rebirth, the second bike gone at 944). Tier 4 from the param's name and those records (claim ult.wario.bike-interval)
void ult_bike_owner_frame(World *w, Entity *owner)
{
    UltExt *x = ult_ext(owner);
    s32 left = 0, seen = 0;
    (void)ult_wk_get_int(x, BK_INTERVAL_ID, &left);
    (void)ult_wk_get_int(x, BK_SEEN_ID, &seen);
    const bool out = bike_out(w, owner);
    if (seen && !out) left = (s32)ult_vl(w, owner, "param_special_s", "interval_time");
    else if (left > 0) left--;
    (void)ult_wk_set_int(x, BK_INTERVAL_ID, left);
    (void)ult_wk_set_int(x, BK_SEEN_ID, out ? 1 : 0);
}

void ult_bike_fighter_status(World *w, Entity *owner, s32 status)
{
    if (owner->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, owner)->base.name, "wario")) return;
    if (!ult_lua_has(w, owner, ULT_WARIO_S_START)) return;   // (the hand port has no bike)
    if (status == UST_DEAD) {   // the rider is KO'd: the bike is the item, in the same record
        Entity *k = bike_of(w, owner);
        if (k && ult_cart(k)->status != ULT_WS_BIKE_ITEM) bike_abandon(w, k, owner);
        return;
    }
    if (status == ULT_WARIO_SPECIAL_S) {   // the native part of SPECIAL_S: a free bike is ridden from START at once (claim ult.wario.special-s-start)
        // with his bike out (ridden or abandoned) or its interval running he only looks for it: SEARCH (sp_wario_rebike_near / _far / _lost, claim ult.wario.bike-one).
        // Before, every press made another bike: a dozen of them each running its interpreted statuses every frame (the player's report of 2026-12-30: heavy lag)
        s32 left = 0;
        (void)ult_wk_get_int(ult_ext(owner), BK_INTERVAL_ID, &left);
        // his abandoned bike lying near him on the floor: he gets back on it, RIDE (its main makes the bike anew where he stands; the item is gone in that record). Eden, Final
        // Destination, the item at x -74.2: RIDE with Wario 0 .. 22.5 from it (ahead or behind, facing either way), SEARCH from 23 and in the air (over it too). Tier 3 (claim
        // ult.wario.bike-remount; sp_wario_remount / _far / _air). Before, he only searched for it and the bike could not be ridden again until it was gone
        Entity *item = owner->situation == SM_GROUND ? bike_item_near(w, owner) : NULL;
        if (item) {
            remove_weapon(w, item);
            ult_change_status(w, owner, ULT_WARIO_S_RIDE);
            ult_ext(owner)->status_frame = 1;
            return;
        }
        ult_change_status(w, owner, bike_out(w, owner) || left > 0 ? ULT_WARIO_S_SEARCH : ULT_WARIO_S_START);
        ult_ext(owner)->status_frame = 1;   // (the game's START shows state_frame 1 on its first record: the change is made inside the tick's status update, before its count; claim ult.wario.special-s-start)
        return;
    }
    Entity *b = bike_of(w, owner);
    if (!b) return;
    UltArticle *a = ult_art(b);
    // Wario out of the bike's statuses before he drove it (a hit in SPECIAL_S_START): the bike stays as the abandoned item. Kept as an article in START it was taken for his bike by the next side
    // special, which made another: the old one was driven off through the floor and he hung in DRIVE in the air (fuzz wario seed 1; claim ult.wario.bike-start-left, Tier 4)
    if ((a->status == ULT_WS_BIKE_START || a->status == ULT_WS_BIKE_RIDE) && status != ULT_WARIO_SPECIAL_S && (status < ULT_WARIO_S_START || status > ULT_WARIO_S_APPEAL)) {
        bike_abandon(w, b, owner);
        return;
    }
    if (status == ULT_WARIO_S_DRIVE && (a->status == ULT_WS_BIKE_START || a->status == ULT_WS_BIKE_RIDE)) {   // (claim ult.wario.bike-drive-sync)
        bool air_start = owner->situation == SM_AIR;
        set_status(w, b, ULT_WS_BIKE_DRIVE);
        if (air_start) a->wpn_b[3] |= 8 | 16;
        ult_set_situation(w, owner, SM_AIR);   // (DRIVE asks no ground correction: the rider is in the air with a jump used, as the bike was in START; claim ult.wario.bike-rider-air)
    }
    else if (status == ULT_WARIO_S_ESCAPE_START) set_status(w, b, ULT_WS_BIKE_ESCAPE_START);                                                  // (the link event fighter_wario_bike_escape_start)
    else if (bike_bstatus(status) >= 0 && a->status != bike_bstatus(status) && a->status != ULT_WS_BIKE_ITEM) set_status(w, b, bike_bstatus(status));   // (APPEAL; the others follow the bike, bike_set_status)
}
