// ult_ft_rockman_art.inc — wave 15c of the weapons (research/ultimate/status_interpreter.md section 31c); included by ult_article_tier4.inc after ult_article_explosion.inc.

// --- the spring both Mega Man's Rush Coil and Sonic's spring give a falling fighter (claims ult.spring.area, ult.spring.jump; sp_rockman_art 829, sp_sonic_art 862) ---------------------------------
// ref: the weapons' Area (W@RUSHCOIL_AREA_KIND_SPRING; the area data is the game's C++, not in a prc): a fighter falling into it is put into the common status GIMMICK_SPRING_JUMP (208) at
// the spring's y plus param shoot_offset_y with the vertical speed below. The area is read off the two traces: the bounce comes the tick the falling fighter's place first lies in 12.4 .. 12.9 over
// the article (Mega Man 14.17 -> 12.37 yes, Sonic 12.97 -> 11.32 yes, 12.97 itself and 14.17 no): SPRING_TOP; its half width is the Eden recording sp_rockman_coil's (SPRING_HALF_W).
#define SPRING_TOP 12.5F
#define SPRING_HALF_W 8.5F   // (bracketed by the Eden recording sp_rockman_coil: caught 7.95 to the side, not caught 9.24; the middle)

// The spring's speed: a fighter's own number, not derived (4.175 for Sonic, 4.6 for Mega Man, both decaying by their own air_accel_y: claim ult.spring.jump); 4.2 for the others
static f32 spring_speed(const World *w, const Entity *f)
{
    const char *n = ult_char(w, f)->base.name;
    if (!strcmp(n, "sonic")) return 4.175F;
    if (!strcmp(n, "rockman")) return 4.6F;
    return 4.2F;
}

static bool spring_catches(const World *w, const Entity *f, const Entity *art)
{
    if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_ULTIMATE || f->situation != SM_AIR) return false;
    const UltExt *x = ult_cext(f);
    if (x->status != UST_FALL && x->status != UST_FALL_AERIAL && x->status != UST_JUMP && x->status != UST_JUMP_AERIAL) return false;
    if (f->posture.pos.y >= f->posture.pos_prev.y) return false;   // (falling)
    f32 dx = f->posture.pos.x - art->posture.pos.x, dy = f->posture.pos.y - art->posture.pos.y;
    if (dx < 0.0F) dx = -dx;
    return dx <= SPRING_HALF_W && dy >= 0.0F && dy <= SPRING_TOP;
}

// The first fighter in the entity order the spring catches this tick, or NULL (the status change is the caller's)
static Entity *spring_scan(World *w, const Entity *art)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (spring_catches(w, f, art)) return f;
    }
    return NULL;
}

// --- Mega Man's Rush Coil (claim ult.rockman.rush-coil; sp_rockman_art 761 .. 889) ------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_rockman rockman_rushcoil statuses (COIL_SQUAT 3, COIL 4, WAIT 0, REMOVE 5): made under him by the up special's squat; the squat shows 6 records (the motion coil_squat holds its frame 3),
// COIL 22 records (motion coil), WAIT (wait) until param_rushcoil life (120 records from the first) has run out, REMOVE 9 records (the motion's name is not known: its hash 0x49409840e)
#include "ult_ft_rockman_art_crashbomb.inc"   // (the Crash Bomber, cb_*, wave 16c)
#include "ult_ft_sheik_art.inc"   // (Sheik's Burst Grenade, bg_*, wave 17c)
#include "ult_ft_simon_art.inc"   // (Simon's and Richter's Holy Water, hw_*, wave 34c)
static bool rc_kind(s32 kind) { return kind == ULT_WK_ROCKMAN_RUSHCOIL || cb_kind(kind) || lf_kind(kind) || bg_kind(kind) || zp_kind(kind) || hw_kind(kind) || shw_kind(kind); }

// The coil's motion for a status: coil_squat / coil / wait / remove on the floor; made in the air (the up special out of a jump) its squat and coil are their air
// forms (0xeb9781e34, 0x8e5cefefe: the fxsweep recording's ub_air window, 4071 .. 4087) until it lands (claim ult.rockman.rush-coil-fall); an air wait was not seen
static u64 rc_motion(const Entity *e, s32 status)
{
    const bool air = e->situation != SM_GROUND;
    return status == ULT_WS_RC_SQUAT ? (air ? 0xeb9781e34ULL : 0xa30afa6cdULL) : status == ULT_WS_RC_COIL ? (air ? 0x8e5cefefeULL : 0x4bb67f671ULL) :
           status == ULT_WS_RC_REMOVE ? 0x49409840eULL : 0x47dee83e5ULL;
}

static void rc_status(World *w, Entity *e, s32 status)
{
    if (cb_kind(e->art.kind)) { cb_status(w, e, status); return; }
    if (bg_kind(e->art.kind)) { bg_status(w, e, status); return; }
    if (hw_kind(e->art.kind)) { hw_status(w, e, status); return; }
    if (shw_kind(e->art.kind)) { shw_status(w, e, status); return; }
    if (zp_kind(e->art.kind)) { zp_status(w, e, status); return; }
    if (lf_kind(e->art.kind)) { lf_status(w, e, status); return; }
    UltArticle *a = ult_art(e);
    a->frame = 0.0F;
    a->motion = rc_motion(e, status);
}

static void rc_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (cb_kind(d->kind)) { cb_generate(w, owner, e, d); return; }
    if (bg_kind(d->kind)) { bg_generate(w, owner, e, d); return; }
    if (hw_kind(d->kind)) { hw_generate(w, owner, e, d); return; }
    if (shw_kind(d->kind)) { shw_generate(w, owner, e, d); return; }
    if (zp_kind(d->kind)) { zp_generate(w, owner, e, d); return; }
    if (lf_kind(d->kind)) { lf_generate(w, owner, e, d); return; }
    UltArticle *a = ult_art(e);
    // under him: on the floor when he stands, in the air at his place when he is in the air (it falls from there: rc_move; PT1231b, the player's "floats in
    // the air instead of falling", claim ult.rockman.rush-coil-fall)
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    e->posture.facing = owner->posture.facing;
    a->speed[0] = a->speed[1] = 0.0F;
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = (s32)ult_vl(w, e, "param_rushcoil", "life");
    e->art.life = (f32)a->life;
    e->situation = owner->situation == SM_GROUND ? SM_GROUND : SM_AIR;
    set_status(w, e, ULT_WS_RC_SQUAT);
}

static void rc_act(World *w, Entity *e)
{
    if (cb_kind(e->art.kind)) { cb_act(w, e); return; }
    if (bg_kind(e->art.kind)) { bg_act(w, e); return; }
    if (hw_kind(e->art.kind)) { hw_act(w, e); return; }
    if (shw_kind(e->art.kind)) { shw_act(w, e); return; }
    if (zp_kind(e->art.kind)) { zp_act(w, e); return; }
    if (lf_kind(e->art.kind)) { lf_act(w, e); return; }
    UltArticle *a = ult_art(e);
    if (a->status == ULT_WS_RC_REMOVE) {
        if (a->status_frame >= 1) e->situation = SM_AIR;   // (the record shows the ground flag off from its second frame: 882 of sp_rockman_art)
        if (a->frame >= 8.0F) { remove_weapon(w, e); return; }   // (nine records: 881 .. 889)
        a->frame += a->rate;
        return;
    }
    a->frame += a->rate;
    if (a->status == ULT_WS_RC_SQUAT && a->frame > 3.0F) a->frame = 3.0F;   // (the motion holds its last frame, 3)
    if (a->status == ULT_WS_RC_WAIT && a->frame >= 75.0F) a->frame -= 75.0F;   // (the wait loops at 75 frames: sp_rockman_coil 1544)
    a->life--;
    e->art.life = (f32)a->life;
    if (a->life <= 0) { set_status(w, e, ULT_WS_RC_REMOVE); return; }
    if (a->status == ULT_WS_RC_SQUAT && a->status_frame >= 6) set_status(w, e, ULT_WS_RC_COIL);
    else if (a->status == ULT_WS_RC_COIL && a->status_frame >= 22) set_status(w, e, ULT_WS_RC_WAIT);
}

// A coil made in the air falls: from the record after it is made its speed gains param_rushcoil fall_accel (0.05) a record, down to 0.8 in the recording with no
// cap seen (fall_speed_max 0.7 is not reached by the rule the game uses: unread, Tier 4); on the floor it stands (speed 0, the ground flag, the floor forms of its
// motions, the frame kept). (claim ult.rockman.rush-coil-fall: the fxsweep recording's ub_air window, 4071 .. 4088)
static void rc_fall(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->situation == SM_GROUND || a->status == ULT_WS_RC_REMOVE || a->born == w->tick) { e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); return; }
    a->speed[1] -= ult_vl(w, e, "param_rushcoil", "fall_accel");
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
    f32 fy;
    if (!t3_floor(w, e, 0.0F, &fy)) return;
    e->posture.pos.y = fy;
    a->speed[1] = 0.0F;
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    e->situation = SM_GROUND;
    a->motion = rc_motion(e, a->status);
}

static void rc_move(World *w, Entity *e) { if (cb_kind(e->art.kind)) { cb_move(w, e); return; } if (bg_kind(e->art.kind)) { bg_move(w, e); return; } if (hw_kind(e->art.kind)) { hw_move(w, e); return; } if (shw_kind(e->art.kind)) { shw_move(w, e); return; } if (zp_kind(e->art.kind)) { zp_move(w, e); return; } if (lf_kind(e->art.kind)) { lf_move(w, e); return; } rc_fall(w, e); }

// The fighters have moved: one falling into the area is bounced (the coil springs again for its 22 records)
static void rc_collide(World *w, Entity *e)
{
    if (bg_kind(e->art.kind)) { bg_collide(w, e); return; }
    if (zp_kind(e->art.kind) || hw_kind(e->art.kind) || shw_kind(e->art.kind)) return;
    if (cb_kind(e->art.kind) || lf_kind(e->art.kind)) return;
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_RC_COIL && a->status != ULT_WS_RC_WAIT) return;
    Entity *f = spring_scan(w, e);
    if (!f) return;
    ult_spring_bounce(w, f, e->posture.pos, ult_vl(w, e, "param_rushcoil", "shoot_offset_y"));
    set_status(w, e, ULT_WS_RC_COIL);
}
static void rc_hit(World *w, Entity *e) { if (cb_kind(e->art.kind)) cb_hit(w, e); else if (bg_kind(e->art.kind)) bg_hit(w, e); else if (zp_kind(e->art.kind)) zp_hit(w, e); else if (hw_kind(e->art.kind)) hw_hit(w, e); else if (shw_kind(e->art.kind)) shw_hit(w, e); }

// Sonic's spring (claim ult.sonic.spring-cycle): waiting or springing, it bounces a falling fighter (the spring's motion starts again, state SPRING 3)
static void sspring_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if ((a->status == 4 || a->status == 6) && a->speed[1] < 0.0F) {   // FALL / BOUND coming down: the floor under it (claim ult.sonic.spring-fall)
        f32 fd = 0.0F;
        if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y + 0.5F }, &fd) >= 0) {
            f32 floor_y = e->posture.pos_prev.y + 0.5F + fd + 0.01F;
            if (e->posture.pos.y <= floor_y) {
                e->posture.pos.y = floor_y;
                if (a->status == 6) { set_status(w, e, 5); a->ended = 1; return; }   // the bound's landing removes it (the record after it lists none: 416 / 417)
                set_status(w, e, 6);   // the fall's landing bounds it up at bound_speed_y (357 .. 358: +1.45 after the next frame's accel)
                a->speed[1] = ult_vl(w, e, "param_gimmickjump", "bound_speed_y");
            }
        }
        return;
    }
    if (a->status == 4 || a->status == 6) return;
    if (a->status != 1 && a->status != 3) return;
    Entity *f = spring_scan(w, e);
    if (!f) return;
    ult_spring_bounce(w, f, e->posture.pos, ult_vl(w, e, "param_gimmickjump", "shoot_offset_y"));
    set_status(w, e, 3);
}

// The fighter side: the spring jump (the status is ult_status.c's; the place and speed are the spring's)
void ult_spring_bounce(World *w, Entity *f, Vec3 spring, f32 offset_y)
{
    f->posture.pos.x = spring.x;   // (the spring draws the fighter to its own x: sp_rockman_coil, 0.5 .. 3.6 off before, 0.0 after)
    f->posture.pos.y = spring.y + offset_y;
    ult_change_status(w, f, ULT_ST_SPRING_JUMP);
    ult_spring_energies(w, f, spring_speed(w, f));
    if (!strcmp(ult_char(w, f)->base.name, "sonic")) (void)ult_wk_set_flag(ult_ext(f), 0x200000E0u, false);   // (FIGHTER_SONIC_INSTANCE_WORK_FLAG_SPECIAL_HI_FALL, set by his up special: the common Fall's motion is fall_special while it stands; the bounce ends it, sp_sonic_art 900)
    ult_ext(f)->prev_status = 207;   // (the game enters 208 out of a status 207 that lasts no tick: the trace's prev_state, sp_sonic_art 862)
}
