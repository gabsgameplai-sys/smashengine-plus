// ult_ft_brave_art.inc — Hero's Flash and Explosion (research/ultimate/status_interpreter.md section 27d, claims ult.brave.flash-*, ult.brave.explosion-*; sp_brave_m2, _m4, _m5);
// included by ult_article_tier4.inc.
//
// ref: lua2cpp_brave brave_flash START1 / START2 (pre: AIR / WEAPON_KT_NORMAL; main: motion flash1 / flash2; loop: a touch of the stage (Ground.is_touch ALL) goes on to HIT1 / HIT2; exec: the life counts
// down and the weapon ends at 0) and HIT1 / HIT2 (main: motion flash_hit1 / _hit2, all speed cleared, life = INIT_LIFE = param_flash pillar_life1 / _2; exec: the life counts down, the scale goes from
// final_scale to 1); brave_explosion MOVE1 / MOVE2 (motion move1 / move2; exec: the life counts down; loop: a touch of the stage or the life out goes on to EXPLODE1 / 2) and EXPLODE1 / 2 (motion explode1 /
// explode2, life = param_explosion life1_explode / life2_explode; exec: the life counts down, the weapon ends at 0). The flight is the C++ of the weapon: speed1 / speed2 along the facing for life1 / life2
// frames, from the fighter's place plus param_special_lw flash1 / flash2_offset (8, 9 / 12, 9) or explosion1 / explosion2_offset (12, 8) forward and up. Which of the pair the fighter's command makes is
// its START_FLAG_STRENGTH (the second: Flash2 and the second Explosion, whose script sets it). A hit on a fighter (the box is not piercing) goes on to the HIT / EXPLODE status in the record the hit is
// dealt (sp_brave_m2: the START2 box hits Fox at 1667, HIT2 begins in the record 1668 with the weapon one step further on, its speed cleared); so does the explosion's travel when its life runs out.
// The trace's state: START / MOVE 1 is 0, HIT / EXPLODE 1 is 1, the second pair 2 and 3.
#define HF_STRONG(a) ((a)->pkw[0])    // the strong one of the pair: the second set of parameters, motions and scripts

static bool hf_kind(s32 kind) { return kind == ULT_WK_BRAVE_FLASH || kind == ULT_WK_BRAVE_EXPLOSION || kind == ULT_WK_BRAVE_CRASH || kind == ULT_WK_BRAVE_DEATHBALL; }
static bool hf_dball(const Entity *e) { return e->art.kind == ULT_WK_BRAVE_DEATHBALL; }
static bool hf_crash(const Entity *e) { return e->art.kind == ULT_WK_BRAVE_CRASH; }
static bool hf_expl(const Entity *e) { return e->art.kind == ULT_WK_BRAVE_EXPLOSION; }

static u32 hf_strength_flag(void)
{
    static u32 id;
    static bool tried;
    if (!tried) {
        tried = true;
        bool ok;
        id = ult_lua_cval("FIGHTER_BRAVE_STATUS_SPECIAL_LW_START_FLAG_STRENGTH", &ok);
        if (!ok) id = 0;
    }
    return id;
}

static void hf_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    bool strong = HF_STRONG(a) != 0, ex = hf_expl(e);
    const char *pr = ex ? "param_explosion" : "param_flash";
    a->status = status + (strong ? 2 : 0);   // (the trace's state)
    if (hf_dball(e)) {   // (Deathball: START1 / START2, motion deathball1 / deathball2, no second status; ref: lua2cpp_brave brave_deathball START1 / START2 main)
        xart_motion(w, e, strong ? "deathball2" : "deathball1", strong ? "game_deathball2" : "game_deathball1");
        return;
    }
    if (hf_crash(e)) {   // (Crash: START1 / START2, motion crash1 / crash2, no second status)
        xart_motion(w, e, strong ? "crash2" : "crash1", strong ? "game_crash2" : "game_crash1");
        return;
    }
    if (status == ULT_WS_HF_HIT) {
        hitbox_clear_all(&e->hit);   // (the flight's box and what it hit stay behind)
        a->speed[0] = a->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        a->init_life = a->life = (s32)ult_vl(w, e, pr, ex ? (strong ? "life2_explode" : "life1_explode") : (strong ? "pillar_life2" : "pillar_life1"));
        e->art.life = (f32)a->life;
        if (ex) xart_motion(w, e, strong ? "explode2" : "explode1", strong ? "game_explode2" : "game_explode1");
        else xart_motion(w, e, strong ? "flash_hit2" : "flash_hit1", strong ? "game_flashhit2" : "game_flashhit1");
        ult_article_place(w, e);   // (the box of the first frame is on the record of the hit)
    } else if (ex) {
        xart_motion(w, e, strong ? "move2" : "move1", strong ? "game_move2" : "game_move1");
    } else {
        xart_motion(w, e, strong ? "flash2" : "flash1", strong ? "game_flash2" : "game_flash1");
    }
}

static void hf_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    bool ex = d->kind == ULT_WK_BRAVE_EXPLOSION, cr = d->kind == ULT_WK_BRAVE_CRASH, db = d->kind == ULT_WK_BRAVE_DEATHBALL;
    f32 lr = (f32)owner->posture.facing;
    u32 flag = hf_strength_flag();
    bool strong = false;
    if (d->kind == ULT_WK_BRAVE_DEATHBALL) {   // the command that made it: Deathball (int 5, the flying ball) or the second one (int 6, a blast standing 30 units out; claim ult.brave.deathball2)
        s32 cmd = -1;
        (void)ult_wk_get_int(ult_ext(owner), 0x11000005u, &cmd);
        strong = cmd == 6;
    } else if (flag && (flag >> 24) == 0x21) strong = ult_sflag(ult_cext(owner), (int)(flag & 0xFF));
    HF_STRONG(a) = strong;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    const char *ox = db ? (strong ? "deathball2_offset_x" : "deathball1_offset_x") : cr ? (strong ? "crash2_offset_x" : "crash1_offset_x") : ex ? (strong ? "explosion2_offset_x" : "explosion1_offset_x") : (strong ? "flash2_offset_x" : "flash1_offset_x");
    const char *oy = db ? (strong ? "deathball2_offset_y" : "deathball1_offset_y") : cr ? (strong ? "crash2_offset_y" : "crash1_offset_y") : ex ? (strong ? "explosion2_offset_y" : "explosion1_offset_y") : (strong ? "flash2_offset_y" : "flash1_offset_y");
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, e, "param_special_lw", ox), owner->posture.pos.y + (owner->situation != SM_GROUND && !hf_dball(e) ? ult_gravity_next_step(w, owner) : 0.0F) + ult_vl(w, e, "param_special_lw", oy) + (cr && !strong ? 10.655233F : 0.0F), 0.0F);   // (Fullburst's crash1: the param's offset is 0, the game's blast stands 10.655 up on the floor in sp_brave_m18 2125: claim ult.brave.fullburst)
    a->speed[0] = cr || (db && strong) ? 0.0F : lr * ult_vl(w, e, d->params, db ? "speed1" : strong ? "speed2" : "speed1");   // (the first Deathball's path after its first step is the animation's: not modelled, a straight flight stands in)
    a->speed[1] = 0.0F;
    e->posture.facing = owner->posture.facing;
    a->pkf[0] = e->posture.pos.x;   // (the Deathball's path is relative to where it was made)
    a->pkf[1] = e->posture.pos.y;
    a->pending = 0;   // (listed from the record of its generate, like the sleep box)
    a->fresh = 1;
    a->init_life = a->life = (s32)ult_vl(w, e, d->params, strong ? "life2" : "life1");
    e->art.life = (f32)a->life;
    a->no_stale = 0;   // (the fighter's staleness queue, claim ult.brave.flash-stale: the HIT box takes the fresh 1.05 as well)
    a->power_mul = 1.0F;
    if (cr && !strong) {   // (Fullburst's blast scales with the points Hero had when the cast began (START's saved SP, the points themselves are 0 by now): 0.68 at 61 of 100 (sp_brave_fullburst) and 1.0 at 100 (sp_brave_cmd7); a line through the two points, claim ult.brave.fullburst-power)
        bool ok = false;
        u32 id = ult_lua_cval("FIGHTER_BRAVE_STATUS_SPECIAL_LW_START_WORK_FLOAT_SP", &ok);
        f32 sp = 61.0001F, mx = 100.0F;
        if (ok && ult_wk_get_float(ult_ext(owner), id, &sp)) (void)ult_wk_get_float(ult_ext(owner), 0x52u, &mx);
        if (mx > 0.0F) {
            f32 r = sp / mx;
            a->power_mul = 0.2F + 0.8F * (r > 1.0F ? 1.0F : r < 0.0F ? 0.0F : r);   // (0.2 + 0.008 sp: 1.0 at 100, 0.496 at 37 (sp_brave_cmd7_sp33), 0.68 at the 60 the game held in sp_brave_fullburst; claim ult.brave.fullburst-sp)
        }
    }   // (Fullburst's blast hits for 0.68 of its box: 3.5986 from 4.2 x 1.05 x 1.2 at every hit of sp_brave_fullburst 2128 .. 2174; claim ult.brave.fullburst-power)
    e->situation = SM_AIR;
    set_status(w, e, ULT_WS_HF_START);
}

static void hf_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    a->life--;
    e->art.life = (f32)a->life;
    if (hf_crash(e) && !HF_STRONG(a))   // (the blast's later boxes (60 .. 65 wide) carry the first one's rehit rate of 9: sp_brave_fullburst 2200, 2209)
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF && !e->hit.hb[i].rehit) e->hit.hb[i].rehit = 9;
    if (((a->status & 1) == ULT_WS_HF_HIT && was > 0.0F) || hf_crash(e)) hitbox_tick_records(&e->hit);   // (Fullburst's blast hits again after its rehit rate, sp_brave_fullburst 2128, 2137 ... 2200; claim ult.brave.fullburst-rehit)
       // (the burst's pull boxes hit every tick: rehit 1, claim ult.brave.explosion-pull)
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (hf_crash(e) && !HF_STRONG(a) ? a->life >= 0 : a->life > 0) return;   // (Fullburst's blast, START1, tests its life before counting it down: it stands one record more, sp_brave_m18 2215)
    if (hf_expl(e) && (a->status & 1) == ULT_WS_HF_START) set_status(w, e, ULT_WS_HF_HIT);   // (the travel's end is the burst)
    else remove_weapon(w, e);
}

static void hf_move(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    e->situation = SM_AIR;
    if (hf_dball(e) && !HF_STRONG(a)) {   // the flying Deathball: its flight along the facing at speed1 plus the motion's "Trans" translation (z forward, y up) from where it was made (claim ult.brave.deathball-path:
        f32 t[12];                       // x = x0 + lr (1.3 age + z(age)), y = y0 + y(age), to the digit over the 40 records of sp_brave_m17 461 .. 500)
        if (ult_wpath_get(ult_char(w, e), H("deathball"), H("trans"), a->motion, a->frame, t)) {
            f32 lr = (f32)e->posture.facing, age = a->frame;
            f32 nx = a->pkf[0] + lr * (ult_vl(w, e, "param_deathball", "speed1") * age + t[2]), ny = a->pkf[1] + t[1];
            a->speed[0] = nx - e->posture.pos.x;
            a->speed[1] = ny - e->posture.pos.y;
            e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
            e->posture.pos.x = nx;
            e->posture.pos.y = ny;
            return;
        }
    }
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void hf_collide(World *w, Entity *e) { (void)w, (void)e; }

static void hf_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (hf_dball(e) && (e->art.outcome & (SM_AOUT_HIT | SM_AOUT_SHIELD))) { ult_article_hit_stale(w, e); remove_weapon(w, e); return; }   // (the ball is gone in the record of its hit: sp_brave_m17 501)
    if (!hf_crash(e) && !hf_dball(e) && (a->status & 1) == ULT_WS_HF_START && (e->art.outcome & (SM_AOUT_HIT | SM_AOUT_SHIELD))) set_status(w, e, ULT_WS_HF_HIT);
}
