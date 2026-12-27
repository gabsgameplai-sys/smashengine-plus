// ult_ft_rockman_art_leafshield.inc — Mega Man's Leaf Shield (research/ultimate/status_interpreter.md section 32c); included at the end of ult_ft_rockman_art_crashbomb.inc.

// --- Mega Man's Leaf Shield (claims ult.rockman.leafshield-*; sp_rockman_art 629 .. 716) --------------------------------------------------------------------------------------------------------
// ref: lua2cpp_rockman rockman_leafshield SHIELD (main: motion start / start_reverse by the facing; the loop: when the motion ends, motion shield / shield_reverse, looping) and FLY (init: speed
// param speed x lr on the NORMAL energy; main: life = param life_fly, the motion fly / fly_reverse continued from the frame it was at; the weapon pierces, param is_penetration 1). The fighter
// makes it at frame 4 of special_lw (generate_article_enable) and lets it go at frame 12 of the shoot (Article.shoot). The scripts (rockman.acmd, agent rockman_leafshield): game_start /
// game_shield (four capsules 1.3 on the nodes of the model's leaves: damage 1.5, angle 361, kbg 20, bkb 35) and game_fly (3.8, 65, 70 / 50), each with a "reverse" twin for the left side.
// The leaves' places are the model's (Leafshield1 .. 4 over the motion, ult_wpath_get; ult_match.c load_wpaths) times 1.1 from the second record (the first shows the model unscaled), at the
// article's place, which stands LF_UP over Mega Man's (6.7547: sp_rockman_art 629 .. 716) and follows him while it is held.
enum { LF_SHIELD = 0, LF_FLY = 1 };
#define LF_UP 6.7547F
#define LF_SCALE 1.1F
#define LF_SET(a) ((a)->pkw[2])   // the tick the status was set (the fighter's update: the article's own update that tick leaves life and place alone)

static bool lf_kind(s32 kind) { return kind == ULT_WK_ROCKMAN_LEAFSHIELD; }

// the motion and its script (the same for the start, the shield loop and the flight)
static void lf_play(World *w, Entity *e, s32 status, bool start, f32 frame)
{
    UltArticle *a = ult_art(e);
    bool rev = e->posture.facing < 0;
    const char *m = status == LF_FLY ? (rev ? "fly_reverse" : "fly") : start ? (rev ? "start_reverse" : "start") : (rev ? "shield_reverse" : "shield");
    const char *s = status == LF_FLY ? (rev ? "game_flyreverse" : "game_fly") : start ? (rev ? "game_startreverse" : "game_start") : (rev ? "game_shieldreverse" : "game_shield");
    hitbox_clear_all(&e->hit);
    xart_motion(w, e, m, s);
    a->frame = frame;
}

static void lf_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    f32 keep = a->frame;
    LF_SET(a) = (s32)w->tick;
    if (status == LF_FLY) {
        a->init_life = a->life = (s32)ult_vl(w, e, "param_leafshield", "life_fly");
        e->art.life = (f32)a->life;
        a->speed[0] = (f32)e->posture.facing * ult_vl(w, e, "param_leafshield", "speed");
        a->speed[1] = 0.0F;
        lf_play(w, e, status, false, keep);   // (Motion.frame() carried: the flight continues the shield's frame)
    } else {
        a->speed[0] = a->speed[1] = 0.0F;
        lf_play(w, e, status, true, 0.0F);
    }
}

static void lf_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y + LF_UP, 0.0F);
    a->pending = 0;
    a->fresh = 1;   // (made in the fighter's update and listed in its record)
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    e->situation = SM_AIR;
    (void)ult_wk_set_flag(ult_ext(owner), 0x200000E0u, true);   // FIGHTER_ROCKMAN_INSTANCE_WORK_ID_FLAG_SPECIAL_LW_LEAFSHIELD: the native Rockman.set_leafshield(1) the generate does; SPECIAL_LW_SHOOT's request reads it
    set_status(w, e, LF_SHIELD);
}

// Article.shoot: the shield flies off (FLY)
static void lf_shoot(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (own && own->kind == SM_KIND_FIGHTER) (void)ult_wk_set_flag(ult_ext(own), 0x200000E0u, false);   // (Rockman.set_leafshield(0) after the shoot)
    if (a->status == LF_SHIELD) set_status(w, e, LF_FLY);
}

static void lf_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    bool fresh = LF_SET(a) == (s32)w->tick && a->status == LF_FLY;
    bool starting = a->motion == H("start") || a->motion == H("start_reverse");
    a->frame += a->rate;
    f32 len = 0.0F;
    if (ult_wpath_motion(ult_char(w, e), ult_hash40("leafshield"), a->motion, NULL, NULL, &len) && a->frame >= len) {
        if (starting) { lf_play(w, e, LF_SHIELD, false, 0.0F); return; }   // (the start over: the shield loop, its script begins)
        a->frame -= len;   // (the loop)
    }
    if (a->status == LF_FLY && !fresh) {
        a->life--;
        e->art.life = (f32)a->life;
        if (a->life <= 0) { remove_weapon(w, e); return; }
    }
    script_step(w, e, &e->scripts[0], a->rate, was);
    hitbox_tick_records(&e->hit);   // (game_shield's and game_fly's ATTACK rehit 11: the same fighter is hit again 11 updates on, the flight's two hits on Fox at 417 and 428 of the
                                    // 2026-12-19 recording sc/mm_lf_b; claim ult.rockman.leafshield-rehit)
}

static void lf_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    if (a->status == LF_FLY) {
        if (LF_SET(a) != (s32)w->tick) {
            e->posture.pos.x += a->speed[0];
            e->posture.pos.y += a->speed[1];
            e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        }
        return;
    }
    Entity *own = world_entity(w, e->art.spawner);
    if (own && own->kind == SM_KIND_FIGHTER) e->posture.pos.x = own->posture.pos.x, e->posture.pos.y = own->posture.pos.y + LF_UP;
}

// the leaf's node (the model's bone `slot` + 1 over the motion at its frame) in the world, scaled, and the hitbox's offset
static bool lf_node(World *w, Entity *e, u32 slot, Vec3 off, Vec3 *out)
{
    UltArticle *a = ult_art(e);
    static const char *const kBones[4] = { "leafshield1", "leafshield2", "leafshield3", "leafshield4" };
    f32 t[12];
    if (slot > 3 || !ult_wpath_get(ult_char(w, e), ult_hash40("leafshield"), ult_hash40(kBones[slot]), a->motion, a->frame, t)) return false;
    f32 k = a->born == w->tick ? 1.0F : LF_SCALE;
    *out = v3(e->posture.pos.x + k * t[0] + off.x, e->posture.pos.y + k * t[1] + off.y, e->posture.pos.z + k * t[2] + off.z);
    return true;
}

static void lf_place_hb(World *w, Entity *e, u32 slot, Vec3 *p)
{
    (void)lf_node(w, e, slot, e->hit.hb[slot].offset, p);
}

static void lf_end2(World *w, Entity *e, u32 slot, Vec3 *out)
{
    (void)lf_node(w, e, slot, e->hit.hb[slot].offset2, out);
}

// The held Leaf Shield (claim ult.rockman.leafshield-hold). SPECIAL_LW's main leaves to WAIT / FALL instead of SPECIAL_LW_SHOOT when the special button is still held at
// its motion's end; the shield then stays over Mega Man (its SHIELD status) while the button is held, and his frame code (C++, not interpreted) throws it: the update after
// the button is let go, or the hold_frame'th (param_special_lw, 40) update of the hold, it changes his status to SPECIAL_LW_SHOOT (482 .. 481: the shoot's own script
// raises REQUEST_SHOOT at its frame 12). The rockman module's ground / air callbacks keep the attack and special terms off while the flag is up, so no other move starts
// in the hold. Read off the Eden recordings of 2026-12-19 (PT1219, sc/mm_lf*.txt): held to 380 -> SHOOT at 381; held to 480 -> SHOOT at 416, 40 records after WAIT
// began at 376 (an A, a B or a jump after the let-go comes too late: the shoot has begun). A hit or any other status in the hold takes the shield away (assumed: the
// recordings hold none; the old rule kept it over him for the match and every later move refused, the 2026-12-19 playtest).
#define LF_HOLD(a) ((a)->pkw[3])   // updates of the hold so far
static bool lf_free_status(s32 s) { return s >= UST_WAIT && s <= UST_LANDING_LIGHT && s != 0x10; }   // (the ground and air moves the hold allows: not FALL_SPECIAL)
void ult_rockman_leafshield_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    bool on = false;
    if (x->stopped || !ult_wk_get_flag(x, 0x200000E0u, &on) || !on || strcmp(ult_char(w, e)->base.name, "rockman")) return;
    if (x->status == 479 || x->status == 481) return;   // (SPECIAL_LW decides the hold itself; SHOOT lets it go at its frame 12)
    Entity *sh = NULL;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && lf_kind(o->art.kind) && world_entity(w, o->art.spawner) == e && !ult_art(o)->ended && ult_art(o)->status == LF_SHIELD) { sh = o; break; }
    }
    if (!sh) { (void)ult_wk_set_flag(x, 0x200000E0u, false); return; }   // (the flag outlived its shield: the specials free again)
    if (!lf_free_status(x->status)) {   // (a hit, a grab, a KO: the shield goes)
        (void)ult_wk_set_flag(x, 0x200000E0u, false);
        remove_weapon(w, sh);
        return;
    }
    UltArticle *a = ult_art(sh);
    LF_HOLD(a)++;
    s32 hold = (s32)ult_vl(w, e, "param_special_lw", "hold_frame");
    if ((x->pad.button & 0x2u) && LF_HOLD(a) < (hold > 0 ? hold : 40)) return;
    ult_change_status(w, e, 481);
}
