// sm4sh_msc_sys_s4n.c — natives and rules of the specials of Mario and Dr. Mario (task S4-26), bound from the Cemu systrace of their
// recordings (tests/sm4sh/sp_{mario,mariod}_*.txt). Tried after the sword fighters' and Little Mac / Jigglypuff / Peach's files and before the
// shared table, only for these two fighters, so Fox's verified scripts and the other fighters' do not see them. Each binding names the
// recording that showed it; the claims are in research/sm4sh/claims.toml (the S4-26 header).
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

bool sm4sh_msc_s4n_fighter(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const char *nm = sm4sh_char(w, e)->base.name;
    return !strcmp(nm, "mario") || !strcmp(nm, "mariod");
}

// The game scripts and hitboxes a landing's motion switch keeps (between the pre and post forms of one call).
static ScriptThread s_scripts[SM_SCRIPT_THREADS_MAX];
static Hitbox s_hb[SM_HITBOXES];
static bool s_keep;

// Returns true with *ret set when this file binds the native (before the shared table).
bool sm4sh_msc_sys_s4n(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    if (!sm4sh_msc_s4n_fighter(c->w, c->e)) return false;
    (void)a;
    (void)n;
    // MotionModule::change_motion_inherit_frame (sel 3) in a special (the air move landing into its ground motion): the game keeps the old motion's game script
    // thread running and does not start the new motion's, so the hitboxes it set stay (sp_mariod_lw_air 430: the Tornado's air boxes, kbg 100 / angle 366, go on
    // after the landing where the sim started the ground script's); the pre form keeps them, the post form puts them back (claim sm4sh.mario.landing-script)
    if (id == 0x12 && n == 2 && a[0] == 3 && sm4sh_cext(c->e)->mw.special <= 3) {
        memcpy(s_scripts, c->e->scripts, sizeof s_scripts);
        memcpy(s_hb, c->e->hit.hb, sizeof s_hb);
        s_keep = true;
    }
    switch (SYS(id, n ? a[0] : 0)) {
    // StatusModule selector 0xD (the status's end, asked in a status's last tick): -1, as the other fighters' specials answer
    // (sp_mario_lw_*: the FLUDD's first status at its 18th frame; claim sm4sh.msc.prev-status-end)
    case SYS(0x18, 0xD): *ret = 0xFFFFFFFFu; return true;
    // The rules the sword fighters' recordings gave (sm4sh_msc_sys_s4l.c, claims sm4sh.msc.*), found again here: the first tick of a status sees its own
    // press as spent, the attacker's hit stop is the attack stop (sys 0x49 selectors 2 and 3) or, for the specials listed in kPlainStop of s4l, the
    // plain stop (sys 0x30)
    case SYS(0x0E, 0x2710):
        if (sm4sh_cext(c->e)->status_frame == 0) {
            *ret = 0;
            return true;
        }
        return false;
    case SYS(0x30, 1):
        *ret = sm4sh_cext(c->e)->stop_victim > 0 || (sm4sh_cext(c->e)->stop_attack > 0 && sm4sh_msc_s4l_plain_stop(c->w, c->e));
        return true;
    case SYS(0x49, 2): sm4sh_ext(c->e)->mw.stop_q = sm4sh_cext(c->e)->stop_attack > 0; *ret = sm4sh_cext(c->e)->stop_attack > 0; return true;
    case SYS(0x49, 3): *ret = sm4sh_cext(c->e)->mw.stop_q; return true;
    // F.L.U.D.D.'s shot (SpecialLwShoot's init, status 0x158; task R2-S4-ARTICLES, sp_mario_lw_shoot / _shoot_mid / _shoot_air): sys 0x21 0x3E8 gives the
    // charge's ratio (int 0x10000083 over 80: 1 full, 0.2875 at 23), ArticleModule 0x2713 (2, 1) puts the pump in its shooting status (its shots:
    // sm4sh_art_more.c pw_*, claim sm4sh.mario.pumpwater-shots), and KineticModule 0x2710 (-1.6 x the ratio, 0) pushes Mario back (claim
    // sm4sh.mario.pumpwater-recoil): on the ground the stop energy at that speed, braking by twice his ground friction when it starts faster than his
    // walk (-1.6: 0.09 a tick to 0) and by once under it (-0.46: 0.045; the landing's carry, -0.865: 0.045); in the air the control energy at it,
    // held to his air speed (-1.15) and braking by the air friction (0.015)
    case SYS(0x21, 0x3E8):
        if (n >= 2 && sm4sh_cext(c->e)->mw.special == 3 && !strcmp(sm4sh_char(c->w, c->e)->base.name, "mario")) memcpy(&sm4sh_ext(c->e)->mw.pump_ratio, &a[1], sizeof(f32));
        return false;
    case SYS(0x20, 0x2715):
        if (n >= 3 && a[1] == 2 && a[2] < 256 && !strcmp(sm4sh_char(c->w, c->e)->base.name, "mario")) {
            sm4sh_ext(c->e)->mw.pump_motion = (u8)a[2];
            sm4sh_ext(c->e)->mw.pump_mseq++;
        }
        return false;
    case SYS(0x20, 0x2713):
        if (n >= 3 && a[1] == 2 && a[2] == 1 && !strcmp(sm4sh_char(c->w, c->e)->base.name, "mario")) sm4sh_artm_pump_start(c->w, c->e);
        return false;
    case SYS(0x10, 0x2710):
        if (n >= 3 && sm4sh_cext(c->e)->mw.special == 3 && !strcmp(sm4sh_char(c->w, c->e)->base.name, "mario")) {
            Entity *e = c->e;
            f32 vx, vy;
            memcpy(&vx, &a[1], sizeof vx);
            memcpy(&vy, &a[2], sizeof vy);
            vx *= (f32)e->posture.facing;
            if (e->situation == SM_GROUND) {
                sm4sh_energy_reset(c->w, e, S4_KE_STOP, 0, vx, vy);   // (its brake: the change_kinetic(6) that follows, sm4sh_msc_sys_s4n_post)
                sm4sh_energy_enable(e, S4_KE_STOP, true);
            } else {
                f32 cap = sm4sh_fp(c->w, e, SM4SH_FP_AIR_SPEED);
                sm4sh_energy_reset(c->w, e, S4_KE_CONTROL, 0, vx > cap ? cap : vx < -cap ? -cap : vx, 0.0F);
                sm4sh_energy_enable(e, S4_KE_CONTROL, true);
            }
            *ret = 0;
            return true;
        }
        return false;
    // the status data of a special's first tick: whether it starts in the air (the rise's scale and the fall carried into it read this)
    case SYS(0x18, 0x2713):
        sm4sh_ext(c->e)->mw.air_start = c->e->situation != SM_GROUND;
        return false;
    default: return false;
    }
}

// The shared table ran the native and gave *ret; the kinetic types of the Super Jump Punch (SpecialHi) are set up here after it.
void sm4sh_msc_sys_s4n_post(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    (void)ret;
    if (!sm4sh_msc_s4n_fighter(c->w, c->e)) return;
    Entity *e = c->e;
    Sm4shExt *x = sm4sh_ext(e);
    if (s_keep) {
        s_keep = false;
        if (id == 0x12 && n == 2 && a[0] == 3) {
            memcpy(e->scripts, s_scripts, sizeof s_scripts);
            memcpy(e->hit.hb, s_hb, sizeof s_hb);
        }
    }
    // StopModule's energy reset (sys 0x10 selector 0xE on energy 3) of the air Cape (kinetic type 0x32): the stop energy takes the jump's drift (0.4 x 0.08 =
    // 0.032, braking by the S row's column 1) and the control energy goes off (the probe's mask 250; sp_mario_s_air 404: energy 2 stays 0, the sim kept the
    // jump's drift on it for 5 ticks; claim sm4sh.mario.cape-air)
    if (id == 0x10 && n >= 2 && a[0] == 0xE && a[1] == S4_KE_STOP && e->situation != SM_GROUND && x->mw.special == 1)
    {
        sm4sh_energy_enable(e, S4_KE_CONTROL, false);
        x->en[S4_KE_CONTROL].speed[0] = x->en[S4_KE_CONTROL].speed[1] = 0.0F;
    }
    // MotionModule::change_motion_inherit_frame (sel 3) in the Cape's landing (SpecialAirS to SpecialS on the tick the air motion reaches its end): the
    // new motion reads as ended at once, as the frame is already at its end (sp_mario_s_air 445: sys12(2712) -> 1 where the sim said 0; claim sm4sh.mario.cape-end)
    if (id == 0x12 && n == 2 && a[0] == 3) {
        const Sm4shMotionDef *m = sm4sh_motion_def(c->w, e, x->motion);
        if (m && m->end > 0.0F && x->frame >= m->end) x->motion_ended = 1;
    }
    // F.L.U.D.D.'s push back on the ground (SpecialLwShoot's init: KineticModule 0x2710 then change_kinetic(6), which keeps the speed on the stop energy):
    // braked by twice the ground friction when it starts faster than his walk (sp_mario_lw_shoot 529: -1.6, 0.09 a tick to 0), by once under it
    // (_shoot_mid 430: -0.46, 0.045; claim sm4sh.mario.pumpwater-recoil)
    if (id == 0x10 && n >= 2 && a[0] == 0 && a[1] == 6 && x->status == 0x158 && x->mw.special == 3 && e->situation == SM_GROUND && !strcmp(sm4sh_char(c->w, e)->base.name, "mario")) {
        f32 fr = sm4sh_fp(c->w, e, SM4SH_FP_GROUND_FRICTION);
        x->en[S4_KE_STOP].brake[0] = sm_absf(x->en[S4_KE_STOP].speed[0]) > sm4sh_fp(c->w, e, SM4SH_FP_WALK_MAX) ? 2.0F * fr : fr;
    }
    if (id == 0x10 && n >= 2 && a[0] == 0) {
        // Super Jump Punch, air start (change_kinetic 0x41, the first five frames): gravity goes on falling at the Hi row's column 1 (0.5 a
        // tick against the jump's 0.087) from the jump's speed, with no root motion and no control (sp_mario_hi_air 404: energy 1 0.921,
        // 0.421, -0.079 ..; claim sm4sh.mario.hi-air-gravity)
        if (a[1] == 0x41 && e->situation != SM_GROUND) {
            f32 g = sm4sh_work_float(c->w, e, 0x08000001u);
            if (g > 0.0F) sm4sh_gravity_accel(e, g);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
        }
        // the rise (0x42): the root motion alone, x and y at the Hi row's column 7 (1.1), on the ground and in the air alike; no gravity, no
        // control (the probe's mask 241; sp_mario_hi_miss 396: 8.416 up against the animation's 7.651; claim sm4sh.mario.hi-rise)
        if (a[1] == 0x42) {
            // (in the air the shared super jump type has set the energies up, the carried speed shown: sm4sh_kinetic.c S4KT_SJP_AIR_TRANS)
            const bool shared = e->situation != SM_GROUND && sm4sh_msc_approx(c->w, e);
            f32 gy = x->en[S4_KE_GRAVITY].speed[1];
            if (!shared) {
                sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
                sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
                sm4sh_energy_enable(e, S4_KE_CONTROL, false);
                sm4sh_energy_reset(c->w, e, S4_KE_MOTION, 4, 0.0F, 0.0F);
                sm4sh_energy_enable(e, S4_KE_MOTION, true);
            }
            // (the air rise runs the root motion x column 10, 1.08; the ground one x column 7, 1.1)
            bool air_start = x->mw.air_start != 0;
            f32 k = sm4sh_work_float(c->w, e, air_start ? 0x0800000Au : 0x08000007u);
            if (k > 0.0F) x->en[S4_KE_MOTION].mul_x = k;
            // the air start's fall goes on as the motion energy's first speed, clamped at the fall speed (sp_mario_hi_air 409: e0 [0, -1.5])
            if (air_start && !shared) {
                f32 fs = -sm4sh_fp(c->w, e, SM4SH_FP_FALL_SPEED);
                gy -= sm4sh_work_float(c->w, e, 0x08000001u);   // (one more tick of the 0.5)
                x->en[S4_KE_MOTION].speed[1] = gy < fs ? fs : gy;
            }
        }
    }
}

// The Cape's reflector (SpecialS's game script: SHIELD_ON on frame 6, Shield_Off2 on frame 21). Its sphere is the Cape's own second hitbox (the script's
// Hitbox 1: size 5 at 5.0 forward, 6.7 up: the shot that spawns 3.9 in front of Mario is reflected on its spawn tick, Dr. Mario's, 11.3 in front, a tick later); what it turns is limited by the reflect row's column 0 (50), its damage multiplied by column 5 (1.5), its speed by column 6 (1) and its life by column 7 (0.75)
// (vl group 16 row 0: the reflected shot of sp_mario_s_laser deals 3.15 = 2 x 1.5 x the staling 1.05, flies as fast and lives 16 of 22). The shape is fitted to the one reflect the recordings hold (the shot spawns 3.9 in front and 9.2 above), claim
// sm4sh.mario.cape-reflect.
// The Mii Swordfighter's Reversal Slash (his down special's second variant) is the Cape's reflector: SpecialLw2's game script turns it on at frame 5
// and off at 22 with the same SHIELD_ON / Shield_Off2, its second hitbox the same sphere (5 at 5.0 forward, 6.7 up), its reflect row his vl group 20,
// the Cape's numbers (mii_sw_lw2_laser 412: Fox's laser turned 10 ahead of him, life 22 x 0.75 = 16, it hits Fox for 1.4 x 1.5 x 1.05 = 2.205 at
// 417; claim sm4sh.mii.reversal-slash). The turn of a fighter it hits is not recorded.
bool sm4sh_msc_s4n_cape(const World *w, const Entity *e)
{
    if (sm4sh_msc_s4n_fighter(w, e)) return true;
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH || strcmp(sm4sh_char(w, e)->base.name, "miiswordsman")) return false;
    const Sm4shExt *x = sm4sh_cext(e);
    return x->mw.special == 3 && x->mw.variant == 1;
}

// Ness's bat and Lucas's stick (their forward smash, status AttackS4 0x2D): the status's main turns a reflector on as the game script's
// ON_FLAG 0x2100000D comes (sys 0x36 (0, 3, 0, 1, 3), the call the Mii Gunner's Reflector makes) and off at 0x2100000E (sys 0x36 (0, 3, 0, 0, 3));
// Ness 618 .. 630, Lucas 610 .. 619 in nrm_ness_fsmash_laser / nrm_lucas_fsmash_laser. The reflector is a row of their parameters laid out
// as the Home-Run Bat's REFLECTOR (claim sm4sh.item.bat-reflect): the most damage it turns, -, y up, z ahead, size, damage and speed
// multipliers, the turned shot's life. Lucas's at vl group 16 column 8 (50, 0, 6, 9, 10, 1.5, 1.5, 0.7), Ness's in his group 15 at flat
// column 70 (80, 0, 6, 9, 10, 2, 2.5, 0.5). Fox's laser comes back at 2.5 / 1.5 x 7, dealing 2 / 1.5 x its 1.4 (x 1.05), with 11 / 15 of
// its 22 ticks of life, owned by the reflector; a sphere of 10 at (9 ahead, 6 up) turns it 12.3 / 14 ahead of the fighter and not 19.3 / 21
// ahead (claim sm4sh.pk.bat-reflector).
#define S4N_BAT_LIMIT 0u
#define S4N_BAT_Y 2u
#define S4N_BAT_Z 3u
#define S4N_BAT_SIZE 4u
#define S4N_BAT_DMG 5u
#define S4N_BAT_SPEED 6u
#define S4N_BAT_LIFE 7u
static bool pk_bat_row(const World *w, const Entity *e, u32 *g, u32 *c)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!strcmp(ch->base.name, "ness")) *g = 15u, *c = 70u;
    else if (!strcmp(ch->base.name, "lucas")) *g = 16u, *c = 8u;
    else return false;
    return ch->nvl > *g && (u32)ch->vl[*g].count * ch->vl[*g].per > *c + S4N_BAT_LIFE;
}

bool sm4sh_msc_s4n_pk_bat_has(const World *w, const Entity *e)
{
    u32 g, c;
    return pk_bat_row(w, e, &g, &c);
}

bool sm4sh_msc_s4n_pk_bat(World *w, Entity *e, bool on)
{
    u32 g, c;
    if (!pk_bat_row(w, e, &g, &c)) return false;
    Reflector *r = &e->hit.reflect;
    memset(r, 0, sizeof *r);
    if (!on) return true;
    const Sm4shChar *ch = sm4sh_char(w, e);
    r->mode = SM_RFL_REFLECT;
    r->bone = -1;
    r->offset = v3(sm4sh_vl(w, e, ch, g, c + S4N_BAT_Z) * (f32)e->posture.facing, sm4sh_vl(w, e, ch, g, c + S4N_BAT_Y), 0.0F);
    r->radius = sm4sh_vl(w, e, ch, g, c + S4N_BAT_SIZE) * sm4sh_fp(w, e, SM4SH_FP_SIZE);
    r->max_damage = (s32)sm4sh_vl(w, e, ch, g, c + S4N_BAT_LIMIT);
    r->dmg_mul = sm4sh_vl(w, e, ch, g, c + S4N_BAT_DMG);
    r->speed_mul = sm4sh_vl(w, e, ch, g, c + S4N_BAT_SPEED);
    r->pos = v3_add(e->posture.pos, r->offset);
    return true;
}

f32 sm4sh_msc_s4n_reflect(const World *w, const Entity *e, u32 col)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    const u32 g = sm4sh_msc_s4n_fighter(w, e) ? 16u : 20u;
    return ch->nvl > g && ch->vl[g].per > col ? sm4sh_vl(w, e, ch, g, col) : 0.0F;
}

// What a reflect by this fighter's reflector does to the turned shot's life (0: it starts over whole): the Cape's column 7, the Guardian
// Orbitars' row's column 8 (vl group 15 row 0: 0.7, sp_pit_lw_laser 369: Fox's laser of life 22 turned with 15 left).
f32 sm4sh_msc_s4n_reflect_life(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return 0.0F;
    if (sm4sh_msc_s4n_cape(w, e)) return sm4sh_msc_s4n_reflect(w, e, 7);
    const Sm4shChar *ch = sm4sh_char(w, e);
    if ((!strcmp(ch->base.name, "pit") || !strcmp(ch->base.name, "pitb")) && ch->nvl > 15 && ch->vl[15].per > 8) return sm4sh_vl(w, e, ch, 15, 8);
    u32 g, c;
    if (pk_bat_row(w, e, &g, &c)) return sm4sh_vl(w, e, ch, g, c + S4N_BAT_LIFE);   // (the PK bat's and stick's: 0.5 / 0.7, below)
    return 0.0F;
}

void sm4sh_msc_s4n_reflector(World *w, Entity *e, bool on)
{
    Reflector *r = &e->hit.reflect;
    if (!on) {
        memset(r, 0, sizeof *r);
        return;
    }
    memset(r, 0, sizeof *r);
    r->mode = SM_RFL_REFLECT;
    r->bone = -1;
    r->offset = v3(5.0F * (f32)e->posture.facing, 6.7F, 0.0F);
    r->radius = 5.0F * sm4sh_fp(w, e, SM4SH_FP_SIZE);
    r->max_damage = (s32)sm4sh_msc_s4n_reflect(w, e, 0);
    r->dmg_mul = sm4sh_msc_s4n_reflect(w, e, 5);
    r->speed_mul = sm4sh_msc_s4n_reflect(w, e, 6);
    r->pos = v3_add(e->posture.pos, r->offset);
}

// Pit's and Dark Pit's Guardian Orbitars (SpecialLwHold's game script: SHIELD_ON(2, 0, 1) / (2, 1, 1) / (3, 0, 4) / (3, 1, 4) on frames 0, 7, 14 and 21 of the
// 42-frame loop, no Shield_Off: the status's end puts it away). The game turns Fox's laser round 9 ahead of Pit (sp_pit_lw_laser 369: the laser at 7 a tick is
// 16 ahead the tick before, 9 the tick it turns; both orbitars circle him, so the reflector is one sphere round him), as 1.5 x the damage at 1.7 x the speed (his
// vl group 15's first row, columns 6 and 7: the game's reflect multipliers; column 5, 50, is the most damage it turns, as the Cape's). The sphere's size is a fit
// to that one reflect (tier 4: radius 10 at the middle of his body, y 9); the orbitars' own hit points are not looked at. Claim sm4sh.pit.orbitar-reflect.
bool sm4sh_msc_s4n_orbitars(World *w, Entity *e, bool on)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (strcmp(ch->base.name, "pit") && strcmp(ch->base.name, "pitb")) return false;
    Reflector *r = &e->hit.reflect;
    memset(r, 0, sizeof *r);
    if (!on) return true;
    r->mode = SM_RFL_REFLECT;
    r->bone = -1;
    r->offset = v3(0.0F, 9.0F, 0.0F);
    r->radius = 10.0F * sm4sh_fp(w, e, SM4SH_FP_SIZE);
    r->max_damage = (s32)sm4sh_vl(w, e, ch, 15, 5);
    r->dmg_mul = sm4sh_vl(w, e, ch, 15, 6);
    r->speed_mul = sm4sh_vl(w, e, ch, 15, 7);
    r->pos = v3_add(e->posture.pos, r->offset);
    return true;
}
