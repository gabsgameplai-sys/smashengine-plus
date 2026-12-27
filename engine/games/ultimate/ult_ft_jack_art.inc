// ult_ft_jack_art.inc — Joker's Arsene (WEAPON_KIND_JACK_DOYLE). Included by ult_article.c after ult_ft_koopajr_art.inc (research/ultimate/status_interpreter.md section 48b).
//
// Read off sp_jack_arsene_appear / _end (claims ult.jack.doyle-*):
//  - the summon makes him (generate_article 0) at the fighter's x less 4.9 along the way he faces (param_doyle follow_offset_x is 7: the model's scale), z -6.86 (follow_offset_z -5), the
//    fighter's y; ENTRY (state 0, motion `entry`) plays 59 frames, then FOLLOW (3);
//  - FOLLOW: his motion is the fighter's, tick for tick (the walk, the dash, the jump, the attacks: the motion hash equals the fighter's); he stands the offset behind the fighter (the same
//    tick's place) and, on the ground, on the floor; in the air his y follows the fighter's slower (an approach of about 1.8 a tick, not modelled closer: windows in tools/suite.sh);
//    a new motion begins on the fighter's frame and plays on at rate 1 (the doyle agent's fix_camera: Motion.change(motion, parent_frame)), except the motions its exec lists, which take
//    the fighter's rate;
//  - his life (INT_LIFE, init 1800 = param_private doyle_frame) counts down one a tick (the damage the fighter takes takes more off: not modelled); at 0 he is still FOLLOW for that tick, the
//    fighter's flag END is up, the next tick he is LEAVE (state 1, motion `leave`, 69 frames) and the fighter is in DISPATCH (482, motion `dispatch`), and he is gone after the 69th.
// His attacks (the boxes of the doyle agent's scripts on his own model's joints) are not modelled yet.
enum { DY_ENTRY_LEN = 59, DY_LEAVE_LEN = 69 };
#define DY_OFF_X 4.9F
#define DY_OFF_Z (-6.86F)
#define DY_DOWN_STEP 1.79F
#define DY_UP_STEP 2.0F

static void dy_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x - DY_OFF_X * lr, owner->posture.pos.y, owner->posture.pos.z + DY_OFF_Z);
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->init_life = a->life = (s32)ult_param_hash(w, owner, ult_hash40("param_private"), ult_hash40("doyle_frame"));
    a->speed[0] = a->speed[1] = 0.0F;
    a->pkw[0] = 0;
    a->pkw[1] = -1;
    a->pkw[2] = owner->posture.facing < 0 ? 0 : 11;   // (the swing of his side: dy_follow)
    a->pkf[1] = (f32)a->life;   // (the life is a float: the damage takes a fraction, the record shows its floor)
    a->pkf[0] = owner->fighter.percent;
    e->art.life = 0.0F;
    e->situation = SM_AIR;
    set_status(w, e, ULT_WS_DOYLE_ENTRY);
}

static void dy_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    a->pkw[3] = (s32)w->tick;
    a->frame = 0.0F;
    a->rate = 1.0F;
    if (status == ULT_WS_DOYLE_ENTRY) a->motion = ult_hash40("entry");
    else if (status == ULT_WS_DOYLE_LEAVE) a->motion = ult_hash40("leave");
}

// the motions whose frame advances at the fighter's rate (the doyle agent's FOLLOW exec: Motion.set_rate(parent_motion_rate x parent_motion_whole_rate) for a list of the fighter's motions);
// the others (walk, run, jump, fall ..) play at 1 from the frame they began on, which was the fighter's at the change (FOLLOW's fix_camera: Motion.change(motion, parent_frame))
static bool dy_parent_rate(u64 m)
{
    static const char *const k[] = { "run_brake", "walk_brake_r", "walk_brake_l", "turn_run", "run_brake_r", "run_brake_l", "jump_squat", "cliff_catch", "guard_off", "rebound", "attack_11",
        "attack_12", "attack_13", "attack_dash", "attack_s3_hi", "attack_s3_s", "attack_s3_lw", "attack_hi3", "attack_lw3", "attack_s4_start", "attack_s4_s", "attack_s4_hold",
        "attack_hi4", "attack_hi4_hold", "attack_lw4_start", "attack_lw4", "attack_lw4_hold", "attack_air_n", "attack_air_f", "attack_air_b", "attack_air_hi", "attack_air_lw",
        "special_s2", "special_hi", "special_hi_end", "special_lw", "special_lw_counter", "special_lw_reflector", "damage_fly_n", "damage_fly_hi", "damage_fly_lw", "damage_fly_top",
        "damage_fly_meteor", "wall_damage" };
    for (u32 i = 0; i < SM_ARRAY_COUNT(k); i++)
        if (m == ult_hash40(k[i])) return true;
    return false;
}

// FOLLOW (the collide phase, after the fighter's move): the place behind him, the fighter's motion
static void dy_follow(World *w, Entity *e, Entity *own, bool motion)
{
    UltArticle *a = ult_art(e);
    const UltExt *ox = ult_cext(own);
    // the side he stands on swings round in 11 ticks after the fighter turns (the turn at sp_jack_arsene_appear 651: the offset 4.9 .. -4.9 as below, from the tick after the facing changed)
    static const f32 swing[12] = { 1.0F, 0.95306F, 0.82592F, 0.63449F, 0.39980F, 0.13592F, -0.13592F, -0.39980F, -0.63449F, -0.82592F, -0.95306F, -1.0F };
    s32 want = e->posture.facing < 0 ? 0 : 11;   // (his own facing of a tick ago: he follows the fighter's a tick late)
    if (a->pkw[2] < want) a->pkw[2]++;
    else if (a->pkw[2] > want) a->pkw[2]--;
    e->posture.facing = own->posture.facing;
    f32 ox0 = e->posture.pos.x, oy0 = e->posture.pos.y;
    e->posture.pos.x = own->posture.pos.x + DY_OFF_X * swing[a->pkw[2]];
    e->posture.pos.z = DY_OFF_Z;   // (the fighter's z wobbles in a brake; his does not)
    f32 d = own->posture.pos.y - e->posture.pos.y;
    // (in the up special's stance he is bolted to the fighter's height: the rush's 4 units a tick, sp_jack_arsene_up 577 .. 614; claim ult.jack.doyle-stance)
    if (a->status == ULT_WS_DOYLE_SPECIAL_HI) { /* no step limit */ }
    else if (d > DY_UP_STEP) d = DY_UP_STEP;
    else if (d < -DY_DOWN_STEP) d = -DY_DOWN_STEP;
    e->posture.pos.y += d;
    a->speed[0] = e->posture.pos.x - ox0;   // (the record's vel is the step)
    a->speed[1] = e->posture.pos.y - oy0;
    if (!motion) return;
    const UltMotionDef *m = ult_motion_def(w, own, ox->motion);
    u64 mk = m ? m->kind : ult_hash40("invalid");
    // a stance plays its own clip from its first frame at rate 1 (the doyle agent's SPECIAL_* mains: Motion.change(special_s2 / special_hi / special_lw ..), not the fighter's, which is special_hi2 then the rush)
    {
        const char *sm = a->status == ULT_WS_DOYLE_SPECIAL_S ? "special_s2" : a->status == ULT_WS_DOYLE_SPECIAL_HI ? "special_hi" : a->status == ULT_WS_DOYLE_SPECIAL_LW ? "special_lw"
            : a->status == ULT_WS_DOYLE_SPECIAL_LW_COUNTER ? "special_lw_counter" : a->status == ULT_WS_DOYLE_SPECIAL_LW_REFLECTOR ? "special_lw_reflector" : NULL;
        if (a->status == ULT_WS_DOYLE_SPECIAL_HI_END) sm = mk == ult_hash40("special_hi2_b") || a->pkw[4] ? "special_hi_end_b" : "special_hi_end_f";
        if (sm) {
            if (a->status == ULT_WS_DOYLE_SPECIAL_HI) a->pkw[4] = mk == ult_hash40("special_hi2_b");   // (the rush's side, read while it runs)
            u64 want = ult_hash40(sm);
            if (a->motion != want || a->pkw[3] == (s32)w->tick) {
                a->motion = want;
                a->frame = 0.0F;
                a->rate = 1.0F;
            } else if (!ox->stopped) {
                // (the creep's last step is the fighter's, 4.225 at the tick his stop is over, then 5.0001 with him, sp_jack_arsene_guard 620 .. 621)
                if (a->rate == 1.0F && (a->frame != (f32)(s32)a->frame || ox->frame - (f32)(s32)ox->frame > 0.01F)) a->frame = ox->frame;
                else a->frame += a->rate;
            } else if (ox->stop_hit > 0) {
                a->frame += 0.025F;   // (the fighter's attacker hit stop creeps his clip 1/40 a tick, and the doyle's stance clip with it: sp_jack_arsene_guard 612 .. 620; claim ult.jack.guard-counter)
            }
            u32 sf = 0;
            f32 sl = 0.0F;
            if (ult_wpath_motion(ult_char(w, own), ult_hash40("doyle"), a->motion, NULL, &sf, &sl) && !(sf & 2u) && sl > 0.0F && a->frame > sl) a->frame = sl;   // (a clip that does not loop holds its last frame)
            return;
        }
    }
    // his own clips (472 motions of the doyle folder, read at load): a fighter motion he has no clip for plays his wait; a looping clip that is changed to one of the same animation file and game
    // script keeps its frame (Motion.change_motion_kind: his wait, the flinches and the Gun share one clip, sp_jack_arsene_appear 350, 385, _gun 561); any other change begins on the fighter's
    // frame (FOLLOW's fix_camera: Motion.change(motion, parent_frame))
    const UltChar *c = ult_char(w, own);
    u64 doy = ult_hash40("doyle"), cs = 0, ca = 0, ns = 0, na = 0;
    u32 cf = 0;
    f32 clen = 0.0F;
    bool have_cur = a->motion && ult_wpath_motion(c, doy, a->motion, &cs, &cf, &clen) && ult_wpath_anim(c, doy, a->motion, &ca);
    if (!ult_wpath_motion(c, doy, mk, &ns, NULL, NULL)) mk = ult_hash40("wait");   // (no clip of that name)
    bool have_new = ult_wpath_motion(c, doy, mk, &ns, NULL, NULL) && ult_wpath_anim(c, doy, mk, &na);
    if (mk != a->motion && have_cur && have_new && (cf & 2u) && cs == ns && ca == na) {
        a->motion = mk;
        a->pkw[1] = (s32)ox->status_serial;
        if (!ox->stopped) a->frame += a->rate;
    } else if (mk != a->motion || a->pkw[1] != (s32)ox->status_serial) {
        a->motion = mk;
        a->frame = ox->frame;
        a->rate = (mk == ult_hash40("walk_slow") || mk == ult_hash40("walk_middle") || mk == ult_hash40("walk_fast") || mk == ult_hash40("run")) ? 1.0F : ox->rate;
        a->pkw[1] = (s32)ox->status_serial;
    } else if (!ox->stopped) {   // (his hit stop is the fighter's)
        if (dy_parent_rate(mk)) a->rate = ox->rate;
        a->frame += a->rate;
    }
    // a looping clip wraps at its length
    if (a->motion && ult_wpath_motion(c, doy, a->motion, NULL, &cf, &clen) && (cf & 2u) && clen > 0.0F && a->frame >= clen) a->frame -= clen;
}

static void dy_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (a->born == w->tick) return;   // (listed as made in the record of its generate)
    if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return; }
    if (a->pkf[1] > 0.0F && !(a->status >= ULT_WS_DOYLE_SPECIAL_S && (ult_cext(own)->stop_hit > 0 || ult_cext(own)->frame - (f32)(s32)ult_cext(own)->frame > 0.01F))) a->pkf[1] -= 1.0F;   // (his life stands still in the fighter's hit stop while he is in a special's stance)
    a->life = a->pkf[1] > 0.0F ? (s32)a->pkf[1] : 0;
    if (a->status == ULT_WS_DOYLE_ENTRY) {
        a->frame += a->rate;
        if (a->frame >= (f32)DY_ENTRY_LEN) {
            set_status(w, e, ULT_WS_DOYLE_FOLLOW);
            a->motion = 0;   // (mirrored in this tick's collide phase)
        }
    } else if (a->status == ULT_WS_DOYLE_FOLLOW) {
        if (a->life == 0 && !a->pkw[0]) {   // (his time is up: the fighter is told, the next tick he leaves)
            a->pkw[0] = 1;
            ult_jack_doyle_end(w, own);
        }
    } else if (a->status == ULT_WS_DOYLE_LEAVE) {
        if ((u32)a->pkw[3] != w->tick) a->frame += a->rate;   // (the tick of the change shows frame 0)
        if (a->frame >= (f32)DY_LEAVE_LEN) remove_weapon(w, e);
    }
}

static void dy_move(World *w, Entity *e) { (void)w; (void)e; }
static void dy_collide(World *w, Entity *e) { (void)w; (void)e; }
static void dy_late(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (own && a->born == w->tick) a->pkf[0] = own->fighter.percent;   // (a summon by the damage handler is made before the hit's percent lands: that hit is not his to drain, sp_jack_rebel_fill 1692)
    if (a->born == w->tick || !own) return;
    // the damage the fighter takes takes life off him: rebel_gauge_damage_rate (param list, by the number of fighters: 16, 16, 10.2, 8.6, 7.8, 7.0, 6.3) a percent, the record shows the floor
    // (sp_jack_arsene_appear 327 / 350, _hit 572 / 712: 37.3, 20.2, 282.2, 244.6 off for 2.268, 1.26, 17.64, 15.288 percent; claim ult.jack.doyle-damage)
    f32 dp = own->fighter.percent - a->pkf[0];
    a->pkf[0] = own->fighter.percent;
    if (dp > 0.0F && a->status != ULT_WS_DOYLE_LEAVE) {
        static const f32 rate[] = { 16.0F, 16.0F, 10.2F, 8.6F, 7.8F, 7.0F, 6.3F };
        s32 nf = 0;
        for (s32 i = 0; i < w->nentities; i++) nf += w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].game == SM_GAME_ULTIMATE;
        a->pkf[1] -= rate[nf < 1 ? 0 : nf > 7 ? 6 : nf - 1] * dp;
        a->life = a->pkf[1] > 0.0F ? (s32)a->pkf[1] : 0;
    }
    // the stances of the specials (WEAPON_JACK_DOYLE_STATUS_KIND_SPECIAL_S 4, _LW 5, _LW_COUNTER 6, _LW_REFLECTOR 7, _HI 8, _HI_END 9): his status is the fighter's special's, from the tick it starts
    // to the tick it ends (the stance's motion is the fighter's and ends with it, then FOLLOW; sp_jack_arsene_fire 561 / 633, _up 561 / 615 / 659, _guard 561 / 591 / 669; claim ult.jack.doyle-stance)
    if (a->status == ULT_WS_DOYLE_FOLLOW || (a->status >= ULT_WS_DOYLE_SPECIAL_S && a->status <= ULT_WS_DOYLE_SPECIAL_HI_END)) {
        s32 want = ULT_WS_DOYLE_FOLLOW;
        switch (ult_cext(own)->status) {
        case 0x1DD: want = ULT_WS_DOYLE_SPECIAL_S; break;
        case 0x1DE: case 0x1F3: want = ULT_WS_DOYLE_SPECIAL_HI; break;   // (SPECIAL_HI, SPECIAL_HI2_RUSH)
        case 0x1F4: want = ULT_WS_DOYLE_SPECIAL_HI_END; break;
        case 0x1DF: want = ULT_WS_DOYLE_SPECIAL_LW; break;
        case 0x1ED: want = ULT_WS_DOYLE_SPECIAL_LW_COUNTER; break;
        case 0x1EE: want = ULT_WS_DOYLE_SPECIAL_LW_REFLECTOR; break;
        default: break;
        }
        if (a->status == ULT_WS_DOYLE_SPECIAL_HI_END && want == ULT_WS_DOYLE_SPECIAL_HI) want = a->status;   // (the rush's script asks for his end stance a few frames before the fighter's own, sp_jack_arsene_up 612)
        if (want != a->status) set_status(w, e, want);
    }
    if (a->status == ULT_WS_DOYLE_FOLLOW || (a->status >= ULT_WS_DOYLE_SPECIAL_S && a->status <= ULT_WS_DOYLE_SPECIAL_HI_END)) dy_follow(w, e, own, true);
    else if (a->status == ULT_WS_DOYLE_ENTRY) dy_follow(w, e, own, false);
}
static void dy_hit(World *w, Entity *e) { (void)w; (void)e; }
