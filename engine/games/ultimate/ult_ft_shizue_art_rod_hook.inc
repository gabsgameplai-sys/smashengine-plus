// ult_ft_shizue_art_rod_hook.inc — Isabelle's Fishing Rod catch, the pull and the throw (research/ultimate/status_interpreter.md section 53a).
// Included at the end of ult_ft_shizue_art_rod.inc (the rod's article code, wr_*).
//
// What twelve recordings of the cast against an idle Fox at 11 .. 48 units (sp_shizue_rod_r312 .. r334, _air314/_air322, _ledge484/_496, sp_shizue_side_hit, _rod_close) say (claims ult.shizue.rod-hook,
// -pull, -throw):
//  - the hook (a ball of param_fishingrod hook_search_size, 3) is searched against the other fighters' hurtboxes from the tick of the Shoot event on (tick 0) and flies out along the facing,
//    18.5 + 2.8 n from her place (n ticks after the event), 4.6 less than the line limit's 38 + her hand's 4.6, at the height of her hand. The rule is the line the recordings bracket (a fit,
//    not the rope's physics, which the lifter shows only as calls): the first tick whose ball touches a hurtbox catches;
//  - the catch puts her in SPECIAL_S_HIT (519) for 11 stopped ticks and the fighter in CAPTURE_PULLED_FISHINGROD (394); the rod is REEL;
//  - 12 ticks after the catch a fighter more than about 22 units away is reeled in along the ground in steps (ult_rod_pull); a nearer one is not;
//  - the throw (522 / THROWN 70) puts the fighter on a path that is the same in every recording relative to her (14 places), then it flies (72).

// The hook flies out of her hand (the rod's place at the Shoot event) along param_fishingrod shoot_angle (16 degrees up); its path length L(n) n ticks after the event is bracketed by the first
// touches of the ten catches (fighters 47.9 .. 11.6 away caught at 9, 7, 4, 3, 1, 1, 0, 0, 0, 0 ticks; L(0) in [10.75, 13.05), L(1) >= 16.35, L(2) < 23.2 <= L(3), L(3) < 27.2 <= L(4),
// L(6) < 33.5 <= L(7), L(8) < 39.9 <= L(9)): this slowing table is one such curve, not the rope's physics (claim ult.shizue.rod-hook). Past it the hook creeps 2.4 a tick to the limit.
static const f32 kHookL[10] = { 11.5F, 16.4F, 20.5F, 24.1F, 27.3F, 30.2F, 33.2F, 35.6F, 38.0F, 40.4F };
#define WH_LIMIT 42.0F   // (the line limit 38 plus the rod)
#define WH_TAUT 48.0F    // (the float held within this of the rod once her hand comes down: a fit, wh_search)

static f32 wh_len(s32 n)
{
    f32 l = n < 10 ? kHookL[n < 0 ? 0 : n] : kHookL[9] + 2.4F * (f32)(n - 9);
    return l > WH_LIMIT ? WH_LIMIT : l;
}

// The pull (claim ult.shizue.rod-pull, a fit of the nine ground catches at 47.9 .. 16.6 away). The caught fighter stands where it was for the 12 ticks of her stop; then the hook reels it in along the
// ground in N steps (N = 9, 7, 5, 5, 3, 3, 0, 0, 0 for 47.9, 42.0, 36.0, 33.1, 27.2, 24.2, 21.2 and nearer): the steps are the same series for every distance (5.3, 5.85, 6.6, then 4.58 slowing to
// 3.51; the first three differ by 0.2 .. 1.0 with the distance and the last is cut short), and the last one ends at a distance that falls with N (9.7, 7.15, 5.27, 3.95 in front of her); from the
// third step the fighter rises along the rope's arc. Her SPECIAL_S_HIT loop leaves for the throw when the rod's line length is 3 or less: the length is held at the limit and falls to 0 with the
// last step (tick 12 + N + 1 after the catch, 12 for N = 0). The rope's own physics (physics_data_fishingrod) is not modelled: the places inside the pull are within about 3 units.
// The catch flown past the path's end (sp_shizue_pt1231 373, Fox 53.55 away) is reeled in 11 steps, the same series with 3.33 and 3.20 more, ending 3.37 in front, 3.48 up.
static const f32 kPullStep[11] = { 5.30F, 5.85F, 6.60F, 4.58F, 4.50F, 4.31F, 4.04F, 3.77F, 3.51F, 3.33F, 3.20F };
static const f32 kPullEndX[5] = { 9.70F, 7.15F, 5.27F, 3.95F, 3.37F };   // (N = 3, 5, 7, 9, 11)
static const f32 kPullEndY[5] = { 0.91F, 2.30F, 2.79F, 3.17F, 3.48F };

static s32 wh_pull_n(f32 front)
{
    return front < 22.5F ? 0 : front < 30.0F ? 3 : front < 39.0F ? 5 : front < 45.0F ? 7 : front < 51.0F ? 9 : 11;
}

// The tick (after the catch) of the throw
static s32 wh_throw_t(s32 n) { return n ? 13 + n : 12; }

// The caught fighter's place t ticks after the catch, in front of her / above her feet (the pull's fit above)
static void wh_pull_at(const UltArticle *a, s32 t, f32 *front, f32 *up)
{
    const s32 n = a->pkw[2];
    *front = a->pkf[5];
    *up = a->pkf[6];
    if (n == 0 || t <= 12) return;
    const s32 idx = n / 2 - 1;   // (3, 5, 7, 9, 11 -> 0 .. 4)
    f32 sum = 0.0F, cum = 0.0F;
    for (s32 j = 0; j < n; j++) sum += kPullStep[j];
    const s32 k = t - 12 > n ? n : t - 12;
    for (s32 j = 0; j < k; j++) cum += kPullStep[j];
    *front = a->pkf[5] - cum * ((a->pkf[5] - kPullEndX[idx]) / sum);
    if (k >= 3) {
        f32 r = (f32)(k - 2) / (f32)(n - 2);
        *up = a->pkf[6] + kPullEndY[idx] * r * sm_sqrtf(r * r * r);   // (r^1.5)
    }
}

// The caught fighter's stop speed in CAPTURE_PULLED_FISHINGROD (the common exec sets it to the distance from the fighter's node to the hook's: here to the fit's place), for the lua native
bool ult_rod_pull_diff(const World *w, const Entity *victim, Vec3 *diff)
{
    const UltExt *xv = ult_cext(victim);
    if (xv->status != 394 || xv->captured_by < 0 || xv->captured_by >= w->nentities) return false;
    const Entity *own = &w->entities[xv->captured_by];
    s32 r = ult_rod_find(w, own);
    if (r < 0) return false;
    const UltArticle *a = ult_cart(&w->entities[r]);
    s32 t = (s32)w->tick - a->pkw[1];
    f32 front, up;
    wh_pull_at(a, t, &front, &up);
    *diff = v3(own->posture.pos.x + (f32)own->posture.facing * front - victim->posture.pos.x, own->posture.pos.y + up - victim->posture.pos.y, 0.0F);
    return true;
}

// The caught fighter stands in the holder's stop (LINK_ATTRIBUTE_REFERENCE_PARENT_STOP): its status frame and motion do not advance for the 12 records of the catch, 346 .. 357 of sp_shizue_rod_r312
bool ult_rod_victim_held(const World *w, const Entity *victim)
{
    const UltExt *xv = ult_cext(victim);
    if (xv->status != 394 || xv->captured_by < 0 || xv->captured_by >= w->nentities) return false;
    s32 r = ult_rod_find(w, &w->entities[xv->captured_by]);
    return r >= 0 && (s32)w->tick - ult_cart(&w->entities[r])->pkw[1] < 12;
}

// The throw (claim ult.shizue.rod-throw): the caught fighter hangs from the rope's end while her SPECIAL_S_THROW swings it round, the 14 places below (in front of her / above her feet) in the 14
// records of THROWN, the same in the six recordings (caught at 12 .. 48 away, on the floor and landing from the air) to 4 decimals: the rope's end follows the swing's clip, not the pull
static const f32 kThrowPath[14][2] = {
    { 10.2135F, 3.9469F }, { 4.6085F, 7.6652F }, { -2.3642F, 7.9445F }, { -8.7746F, 9.4819F }, { -12.9250F, 11.1148F }, { -16.1287F, 11.6424F }, { -19.0183F, 11.1207F },
    { -21.0489F, 9.7864F }, { -21.7856F, 7.3823F }, { -20.9577F, 5.0355F }, { -20.2945F, 3.2693F }, { -16.1428F, 2.6046F }, { -13.1862F, 3.0870F }, { -13.4353F, 13.4499F } };

// The fighter thrown off the rod (THROWN after CAPTURE_PULLED_FISHINGROD): its place on the swing, by its status frame
bool ult_rod_thrown_place(World *w, Entity *v)
{
    UltExt *xv = ult_ext(v);
    if (xv->status != UST_THROWN || xv->prev_status != 394 || xv->captured_by < 0 || xv->captured_by >= w->nentities) return false;
    const Entity *own = &w->entities[xv->captured_by];
    s32 i = (s32)xv->status_frame;
    if (i > 13) i = 13;
    v->posture.pos.x = own->posture.pos.x + (f32)own->posture.facing * kThrowPath[i][0];
    v->posture.pos.y = own->posture.pos.y + kThrowPath[i][1];
    v->posture.pos.z = 0.0F;
    return true;
}

// SPECIAL_S_THROW's power add (Attack.set_power_add_status of min(|pos - prev pos| of the thrown fighter x throw_add_damage_speed_mul, throw_add_damage_max)). The game's value is the damage
// 1.26 x (14 + a) of the recorded throws: a = 1.38, 1.80, 2.34, 1.35, 1.79, 1.79 for the pulls of 9, 7, 5, 5, 3, 3 steps, 0.03, 0.00, 0.52, 1.31 and 1.11 for the catches that were not pulled (the
// step of the thrown fighter in that tick is not what it is computed from: the values do not follow the steps), so a stand-in: 1.5 after a pull, 0.3 without one (claim ult.shizue.rod-throw)
bool ult_rod_throw_add(const World *w, const Entity *owner, f32 *add)
{
    const UltExt *x = ult_cext(owner);
    if (x->status != 522 || x->catch_target < 0 || x->catch_target >= w->nentities) return false;
    s32 r = ult_rod_find(w, owner);
    if (r < 0) return false;
    // the nine ground samples by the distance at the catch (linear between, flat past the ends): damage 1.26 x (14 + a)
    static const f32 kAddAt[10][2] = { { 17.30383F, 0.52346825F }, { 18.28146F, 0.00095F }, { 21.24147F, 0.03183F }, { 24.20152F, 1.79388970F }, { 27.16178F, 1.79388651F }, { 33.08147F, 1.35013889F },
                                       { 36.04144F, 2.34156300F }, { 41.96154F, 1.79869603F }, { 47.88146F, 1.37544603F }, { 53.55F, 1.110365F } };   // (53.55: sp_shizue_pt1231's catch past the path, 19.03906 = 1.26 x (14 + 1.110365))
    const f32 d = ult_cart(&w->entities[r])->pkf[5];
    *add = kAddAt[0][1];
    if (d >= kAddAt[9][0]) *add = kAddAt[9][1];
    for (s32 i = 1; i < 10 && d > kAddAt[0][0]; i++)
        if (d <= kAddAt[i][0]) {
            *add = kAddAt[i - 1][1] + (kAddAt[i][1] - kAddAt[i - 1][1]) * (d - kAddAt[i - 1][0]) / (kAddAt[i][0] - kAddAt[i - 1][0]);
            break;
        }
    return true;
}

// The hook ball (the search ball of param_fishingrod hook_search_size) touches the fighter v at tick n: the catch, true when taken
// The float's place n records after the Shoot event, from the cast point: on the search's path to its end (wh_len), then on (3.4 a tick, slowing by 0.75 a tick, falling 0.35 a tick
// more each tick) to the floor (1.5 over her feet on the ground, 30 under the cast point in the air) where it lies (Eden frames of sp_shizue_rod_far, claim ult.shizue.rod-line)
static void wh_float(const World *w, const Entity *own, const UltArticle *a, s32 n, f32 cs, f32 sn, f32 *fxo, f32 *fyo, bool *down)
{
    s32 nlim = 0;   // (the tick the search's path stops: 10)
    while (nlim < 64 && wh_len(nlim) < WH_LIMIT) nlim++;
    const f32 floor_y = own->situation == SM_GROUND ? own->posture.pos.y + 1.5F : a->pkf[3] - 30.0F;
    const s32 nf = n < nlim ? n : nlim;
    f32 fx = wh_len(nf) * cs, fy = wh_len(nf) * sn;
    f32 vx = 3.4F, vy = 0.0F;
    *down = false;
    const f32 lr = (f32)own->posture.facing;
    for (s32 k = nlim; k < n && k < nlim + 64 && !*down; k++) {
        f32 fl = floor_y, fd = 0.0F;
        // cast from the air, the float lies on the stage's floor where there is one under it (1.5 over it, as on the ground): the cast from a jump at Fox 52.8 from the cast point lands on
        // him and catches him (sp_shizue_pt1231 586); 30 under the cast point only off the stage
        if (own->situation != SM_GROUND && env_floor_below(w, (Vec2){ a->pkf[2] + lr * fx, a->pkf[3] + fy }, &fd) >= 0 && a->pkf[3] + fy + fd + 1.5F > fl) fl = a->pkf[3] + fy + fd + 1.5F;
        fx += vx, fy += vy;
        vx *= 0.75F, vy -= 0.35F;
        if (a->pkf[3] + fy <= fl) fy = fl - a->pkf[3], *down = true;
    }
    *fxo = fx, *fyo = fy;
}

static bool wh_search(World *w, Entity *rod, Entity *own, s32 n)
{
    const f32 lr = (f32)own->posture.facing;
    UltArticle *a = ult_art(rod);
    const f32 ang = ult_vl(w, rod, "param_fishingrod", "shoot_angle") * (ULT_PI / 180.0F), l = wh_len(n);
    f32 sn, cs;
    ult_sincos(ang, &sn, &cs);
    Vec3 hook = v3(a->pkf[2] + lr * l * cs, a->pkf[3] + l * sn, 0.0F);
    // past the path's end the float flies on and falls (wh_float, the drawn float's rule) and searches as it flies, falls and lies (claim ult.shizue.rod-flight-catch):
    //  - on the ground the game's cast catches Fox 53.55 from her (49 from her hand) 12 records after the event (sp_shizue_pt1231 373, the playtest of 2026-12-31 note 1: ours held the
    //    hook at the path's end, 42, and never caught past about 48); the float lies about 55 out, and sp_shizue_rod_far's Fox at 72 is not caught;
    //  - a cast from a jump lands the float on the stage's floor: at Fox 52.8 from the cast point it catches him as she lands (sp_shizue_pt1231 586, ours 583);
    //  - once her hand is more than 5 under the cast point the line holds the float within WH_TAUT of the rod (a fit): a cast from high over Fox 43 away lands past him and is dragged back
    //    onto him (sp_shizue_pt1221_rod: the game's catch at 387, ours 374; at 51 or more ours never catches, at 46 or less the jump cast of sp_shizue_pt1231 does not). The rope's
    //    physics are native and not read (claim ult.shizue.rod-line).
    // SM_ULT_ROD_PATH_ONLY=1: only the path, as before the playtest of 2026-12-21.
    if (!getenv("SM_ULT_ROD_PATH_ONLY")) {
        f32 fx, fy;
        bool down;
        wh_float(w, own, a, n, cs, sn, &fx, &fy, &down);
        const f32 fxw = a->pkf[2] + lr * fx, fyw = a->pkf[3] + fy;
        const f32 dx = fxw - rod->posture.pos.x, dy = fyw - rod->posture.pos.y, d2 = dx * dx + dy * dy;
        if (d2 > WH_TAUT * WH_TAUT && a->pkf[3] - rod->posture.pos.y > 5.0F) {   // (her hand has come down from the cast point)
            const f32 k = WH_TAUT / sm_sqrtf(d2);
            hook = v3(rod->posture.pos.x + dx * k, rod->posture.pos.y + dy * k, 0.0F);
        } else
            hook = v3(fxw, fyw, 0.0F);
    }
    a->pkf[4] = hook.y;   // (the hook's height at the catch: the catch node of the victim's motion pick)
    const f32 size = ult_vl(w, rod, "param_fishingrod", "hook_search_size");
    for (s32 vi = 0; vi < w->nentities; vi++) {
        Entity *v = &w->entities[vi];
        if (v == own || v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_ULTIMATE || !ult_xg_capturable(w, v, own)) continue;
        if (v->hit.shield.active != 0 || v->hit.shield.counter != 0) continue;   // (a raised shield: the hook goes by it, the cast whiffs for its whole 49 frames; sp_shizue_rod_shield 352, claim ult.shizue.rod-shield)
        const f32 sc = ult_fp(w, v, "scale");
        for (u32 i = 0; i < v->hit.body.nhurt; i++) {
            const Hurtbox *hu = &v->hit.hurt[i];
            if (hu->state >= SM_HURT_NORMAL + 2) continue;
            if (hit_test_capsules(hook, hook, size, hu->wa, hu->wb, hu->radius * sc))
            {
                bool ok = false;
                u32 vs = ult_lua_cval("FIGHTER_STATUS_KIND_CAPTURE_PULLED_FISHINGROD", &ok);
                if (!ok) return false;
                a->pkf[5] = (v->posture.pos.x - own->posture.pos.x) * lr;   // (in front of her, the pull's start)
                a->pkf[6] = v->posture.pos.y - own->posture.pos.y;
                a->pkw[1] = (s32)w->tick;
                a->pkw[2] = wh_pull_n(a->pkf[5]);
                return ult_special_catch(w, own, vi, vs);
            }
        }
    }
    return false;
}

// The Shoot event (the tick 0): the hand is where the hook starts, and the first search is made at once (the game's catches at tick 0 are in the record of the event)
static void wh_shoot(World *w, Entity *e, Entity *own)
{
    UltArticle *a = ult_art(e);
    wr_place(w, e);
    a->pkf[2] = e->posture.pos.x, a->pkf[3] = e->posture.pos.y;
    a->pkw[0] = (s32)w->tick;
    a->pkw[3] = 1;   // (the search of the event's own tick waits for the rod's move phase: the event comes from inside her status script)
}

// The rod's move phase: the first search, then the owner's event for a catch
static void wh_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = wr_owner(w, e);
    if (!a->pkw[3] || !own) return;
    a->pkw[3] = 0;
    if (a->status == ULT_WS_ROD_SHOOT && ult_cext(own)->catch_target < 0 && wh_search(w, e, own, 0)) ult_shizue_rod_event(w, own);
}

// The rod's act in SHOOT: the hook's search on the ticks after the event (the rod acts before the fighters in a tick: the Shoot event's own tick was searched by wh_shoot)
static void wh_act(World *w, Entity *e, Entity *own)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_WS_ROD_REEL && ult_cext(own)->catch_target >= 0 && ult_cext(own)->status == 519)   // (the catch: the line is as long as the cast until the last step, then 0)
        a->pkf[0] = (s32)w->tick - a->pkw[1] >= wh_throw_t(a->pkw[2]) ? 0.0F : ult_vl(w, e, "param_fishingrod", "shoot_limit_length");
    if (a->status == ULT_WS_ROD_REEL && ult_cext(own)->status == 519 && (s32)w->tick > a->pkw[1]) {   // (the camera function of SPECIAL_S_HIT, which the loop waits for, gives the stop frame back to the game: fix_camera)
        bool ok = false;
        u32 id = ult_lua_cval("FIGHTER_SHIZUE_STATUS_WORK_ID_SPECIAL_S_INT_HIT_STOP_FRAME", &ok);
        if (ok) (void)ult_wk_set_int(ult_ext(own), id, 0);
    }
    // ref: lua2cpp_shizue SPECIAL_S_REEL main loop: with nothing hooked, from reel_delay_frame on the status sends the rod WeaponShizueFishingrodLinkEventReel(reel_speed) every frame and
    // ends (SPECIAL_S_END) once the rod's LINE_LENGTH is down to reel_length_end x 10; a line that stops shortening for reel_stop_frame_limit frames cuts it (SPECIAL_S_CUT). The line
    // shortens by the event's speed a frame here (param_special_s reel_speed 1.0; the rod's own reel is native and not traced, claim ult.shizue.rod-reel-empty). The rod was never
    // told: the line kept its cast length and the status waited for good (fuzz shizue seed 1: 517 for 1200 ticks)
    if (a->status == ULT_WS_ROD_REEL && ult_cext(own)->status == 517 && ult_cext(own)->catch_target < 0) {
        a->pkw[4]++;
        if (a->pkw[4] >= WR_REEL_LAG) a->pkf[0] -= ult_vl(w, own, "param_special_s", "reel_speed");   // (the line comes in after WR_REEL_LAG records of the REEL: ult.shizue.rod-reel-lag)
        if (a->pkf[0] < 0.0F) a->pkf[0] = 0.0F;
    }
    if (a->status != ULT_WS_ROD_SHOOT || ult_cext(own)->catch_target >= 0 || (s32)w->tick <= a->pkw[0]) return;
    if (wh_search(w, e, own, (s32)w->tick - a->pkw[0])) ult_shizue_rod_event(w, own);
}

// The catch node of the caught fighter's motion pick (getMotionKind: the high form when the node is over the chest, 8.5 up; the ten recordings are all high, the hook's height at the catch is 8.2 .. 15,
// so a stand-in 1.5 over it)
bool ult_rod_catch_node_y(const World *w, const Entity *owner, f32 *y)
{
    s32 r = ult_rod_find(w, owner);
    if (r < 0) return false;
    *y = ult_cart(&w->entities[r])->pkf[4] + 1.5F;
    return true;
}

// The float's place for drawing the line (PB-W-U-ROPE, claim ult.shizue.rod-line; presentation only, nothing here writes the World). The game's line is the rod model's joints
// rod05 .. rod54 (50 links of physics_data_fishingrod joint_length 2) and the float rod55, run by the executable's secondary physics chain (PhysicsModule set_2nd_*: start_shoot
// sets status 0, one fixed tip node, param_fishingrod gravity 0 and air_resistance, node_num_max = the limit / the link length; setup_physics_air_resistance blends the links'
// air_resistance 23 -> air_resistance2 2.2 over shoot_air_resistance_change_frame 24, air_resistance_reel 5 in REEL). Its integrator is native and not read, so the float's place
// is a fit: on the cast the hook search's path (wh_len, ult.shizue.rod-hook); past the path's end the float flies on and falls to the floor (Eden frames); the empty reel
// draws it in with LINE_LENGTH (or the HOOK status's reel clip); a catch puts it on the caught fighter until the throw lets go. `slack` is the line's length over the span, less 1 (the sag); `lead` 1 while the float flies
// ahead of the line (turned along it, param_fishingrod shoot_float_angle -20 under it), 0 when it hangs.
bool ult_rod_hook_place(const World *w, const Entity *rod, Vec3 *hook, f32 *slack, f32 *lead)
{
    *lead = 0.0F;
    if (!rod || rod->art.kind != ULT_WK_SHIZUE_FISHINGROD) return false;
    const UltArticle *a = ult_cart(rod);
    const Entity *own = wr_owner((World *)w, rod);
    if (!own || a->ended || !a->pkw[0]) return false;
    const UltExt *xo = ult_cext(own);
    const f32 lr = (f32)own->posture.facing;
    if (xo->catch_target >= 0 && xo->catch_target < w->nentities && (a->status == ULT_WS_ROD_REEL || a->status == ULT_WS_ROD_THROW)) {   // (on the caught fighter: its chest)
        const Entity *v = &w->entities[xo->catch_target];
        const UltExt *xv = ult_cext(v);
        if (xv->captured_by != (s32)(own - w->entities) || (xv->status != 394 && xv->status != UST_THROWN)) return false;
        *hook = v3(v->posture.pos.x, v->posture.pos.y + 7.0F, 0.0F);
        *slack = a->status == ULT_WS_ROD_THROW ? 0.0F : 0.02F;
        return true;
    }
    if (a->status != ULT_WS_ROD_SHOOT && a->status != ULT_WS_ROD_REEL) return false;
    const s32 n = (s32)w->tick - a->pkw[0];
    f32 sn, cs;
    ult_sincos(16.0F * (ULT_PI / 180.0F), &sn, &cs);   // (param_fishingrod shoot_angle)
    // the cast: on the search's path to its end, then the float flies on (3.4 a tick, slowing by 0.75 a tick, falling 0.35 a tick more each tick) to the floor and lies there. The
    // game's float, unprojected from Eden frames of sp_shizue_rod_far with the game's camera (z 0), from the cast point: (26.7, 8.6) at 366, (40.2, 9.1) at 372, (54.0, 4.0)
    // at 378, (55.1, -2.0) on the floor from 386 (the search's path: (29.0, 8.3), (40.4, 11.6))
    f32 fx, fy;
    bool down;
    wh_float(w, own, a, n, cs, sn, &fx, &fy, &down);
    Vec3 h = v3(a->pkf[2] + lr * fx, a->pkf[3] + fy, 0.0F);
    *slack = 0.10F;
    *lead = down ? 0.0F : 1.0F;
    if (a->status == ULT_WS_ROD_REEL) {   // (the empty reel: the float comes in as LINE_LENGTH falls, lifting off the floor toward the rod's tip, about 10 over her hand, after the first
                                          // fifth: the game's at 504, 510, 514 of sp_shizue_rod_far is 0.20, 0.64, 0.87 of the way in at 2.5, 9.1, 12.6 high, the reel clip's frame / 15)
        const f32 lim = ult_vl((World *)w, (Entity *)rod, "param_fishingrod", "shoot_limit_length");
        f32 r = lim > 0.0F ? a->pkf[0] / lim : 0.0F;
        if (xo->status == 518) r = 1.0F - a->frame / WR_REEL_CLIP;   // (SPECIAL_S_HOOK: the line comes in over the reel clip, sp_shizue_rod_far 501 .. 516)
        if (r < 0.0F) r = 0.0F;
        if (r > 1.0F) r = 1.0F;
        const Vec3 hand = rod->posture.pos;
        const f32 p = 1.0F - r, up = p > 0.2F ? (p - 0.2F) / 0.8F : 0.0F;
        h = v3(h.x + (hand.x - h.x) * p, h.y + (hand.y + 10.0F - h.y) * up, 0.0F);
        *slack = 0.02F;
        *lead = 1.0F;   // (dragged in, it lies along the line with the hook trailing: Eden frames 502 .. 506)
    }
    *hook = h;
    return true;
}
