// ult_art_turn.c — see ult_art_turn.h.
#include "ult_art_turn.h"

#include <stdlib.h>

#include "ult_article.h"
#include "ult_article_tier1.h"
#include "ult_ft_jack_art_fire.h"
#include "ult_article_tier2.h"
#include "ult_ft_link_art.h"
#include "ult_ft_wiifit_art.h"
#include "ult_game.h"
#include "ult_math.h"

// The angle in (-pi, pi].
static f32 wrap_pi(f32 a)
{
    while (a > ULT_PI) a -= 2.0F * ULT_PI;
    while (a <= -ULT_PI) a += 2.0F * ULT_PI;
    return a;
}

// Link's, Young Link's and Toon Link's bombs roll forward as they fly: the turn follows the sideways move, 10.4 degrees a unit (fitted to the game's frames of
// sp_link_bomb 395 .. 405: the fuse points down at 395, 17.6 units on from the throw, and up again at 403, 34.7 on; after the hit at 413 the bomb drifts back at
// 0.36 .. 0.21 a tick and its turn slows and reverses with it, 412 .. 440). Upright (fuse up, as in the hand) at the throw. The item code's roll is not read
// (it is native, outside lua2cpp_link); claim ult.link.bomb-roll.
#define BOMB_ROLL_PER_UNIT (10.4F * ULT_PI / 180.0F)

// The turn that lays the model (pointing along its facing) along a world heading (radians): the heading's angle above the facing's horizontal, the sign of the
// screen-plane turn by the facing (a nose raised toward the left is a clockwise turn).
static f32 heading_turn(const Entity *e, f32 heading)
{
    return wrap_pi(e->posture.facing < 0 ? heading - ULT_PI : heading);
}

#define EGG_SPIN_SIGN (-1.0F)   // (its spin turns the egg forward, as the bombs: the game's frames, claim ult.yoshi.egg-turn)
#define BBOMB_SPIN_SIGN (-1.0F)   // (the Rear Egg's turn: forward along its flight, claim ult.buddy.bomb-turn)

// Wii Fit Trainer's header ball rolls forward as it flies off the header: its logo turns about 42 degrees a frame counterclockwise over 13 units to the left
// (the game's frames of sp_wiifit_header_hit 367, 369, 371: -90, +10, +80), 13 degrees a unit. Its turns before the header (tossed straight up) are about other axes
// and not drawn: until the header it is held at -95 degrees, the logo on its side as in the game's 335 .. 343 and the header's phase that gives the frames above.
// The item code's roll is native and not read; claim ult.wiifit.ball-roll.
#define BALL_ROLL_PER_UNIT (13.0F * ULT_PI / 180.0F)
#define BALL_TOSS_TURN (-95.0F * ULT_PI / 180.0F)

static bool bomb_kind(s32 k) { return k == ULT_WK_LINK_BOMB || k == ULT_WK_TOONLINK_BOMB || k == ULT_WK_YOUNGLINK_BOMB; }

void ult_art_turn_step(World *w, Entity *e, f32 dx)
{
    const UltArticle *a = ult_cart(e);
    const s32 k = e->art.kind;
    if (bomb_kind(k)) {
        if (a->status == ULT_WS_BOMB_HOLD) e->posture.rot.z = 0.0F;
        else if (a->status == ULT_WS_BOMB_THROWN && dx != 0.0F) e->posture.rot.z = wrap_pi(e->posture.rot.z - BOMB_ROLL_PER_UNIT * dx);
        return;
    }
    // Peach's / Daisy's Vegetable: the thrown one spins as its hitbox node does (ult_ft_peach_art_veg.inc: 13 degrees a record after the tilt and up throws, 16 after the forward smash throw,
    // sp_peach_veg 659 .. 665), a forward roll the way it flies (the facing for a throw straight up or down); upright in the hand and once it has bounced it keeps the turn it had. Drawn
    // without it, the thrown Vegetable flew without turning (the player's peach note 2); claim ult.peach.veg-spin
    if (k == ULT_WK_PEACH_DAIKON || k == ULT_WK_DAISY_DAIKON) {
        if (a->status == ULT_WS_BOMB_HOLD) e->posture.rot.z = 0.0F;
        else if (a->status == ULT_WS_BOMB_THROWN) {
            const f32 lr = a->speed[0] > 0.0F ? 1.0F : a->speed[0] < 0.0F ? -1.0F : (e->posture.facing < 0 ? -1.0F : 1.0F);
            e->posture.rot.z = wrap_pi(-lr * a->pkf[1] * a->frame * (ULT_PI / 180.0F));
        }
        return;
    }
    if (k == ULT_WK_WIIFIT_BALL) {
        if (a->status != ULT_WS_WB_HIT) e->posture.rot.z = BALL_TOSS_TURN;
        else if (dx != 0.0F) e->posture.rot.z = wrap_pi(e->posture.rot.z - BALL_ROLL_PER_UNIT * dx);
        return;
    }
    // Samus's / Dark Samus's homing Missile: lua2cpp_samus samus_missile HOMING exec (+0x2e620) turns its top joint by (IW_FLOAT_ROT + the gravity angle, 90, 0) every frame;
    // IW_FLOAT_ROT is the heading the native homing steers (the sim's pkf[0], degrees in the world; claim ult.samus.missile-cone): it points along its flight (claim ult.samus.missile-turn).
    // The Super Missile's READY turns it by s_rot (2 degrees) in all: not drawn.
    // (the Mii Gunner's homing missile is the same family: drawn along its heading too; R7-U-MIIARTS2)
    if (k == ULT_WK_SAMUS_MISSILE || k == ULT_WK_SAMUSD_MISSILE || k == ULT_WK_MIIGUNNER_MIIMISSILE) {
        if (a->status == ULT_WS_HMISSILE_HOMING) e->posture.rot.z = heading_turn(e, a->pkf[0] * (ULT_PI / 180.0F));
        return;
    }
    // Villager's / Isabelle's Lloid Rocket: lua2cpp_murabito murabito_clayrocket FLY / FALL loops (fn_2f120, fn_30620) take its direction from its speed in the air (from the
    // floor's slope on the floor; the sim's floor is level), its angle above the facing's horizontal held to no lower than -1 radian (-0.6 ridden), and turn
    // CLAYROCKET_IW_FLOAT_MODEL_ANGLE toward it by rot_limit_speed_air / _ground degrees a frame; the native the angle is sent to (event 0x292bc5cec3) noses the model up
    // by it: up as it climbs, down as it falls (claim ult.murabito.rocket-turn). Kept in Posture rot z (the facing's sign: a nose raised toward the left is a clockwise turn).
    if (k == ULT_WK_MURABITO_CLAYROCKET || k == ULT_WK_SHIZUE_CLAYROCKET) {
        if (a->status != ULT_WS_ROCKET_FLY && a->status != ULT_WS_ROCKET_FALL) return;
        const f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F, vx = a->speed[0], vy = e->situation == SM_GROUND ? 0.0F : a->speed[1];
        if (vx * vx + vy * vy <= 0.0001F) return;
        f32 to = ult_atan2(vy, vx * lr);
        const f32 lo = a->pkw[2] ? -0.6F : -1.0F;
        if (to < lo) to = lo;
        const f32 at = lr * e->posture.rot.z;
        const f32 lim = ult_vl(w, e, "param_clayrocket", e->situation == SM_GROUND ? "rot_limit_speed_ground" : "rot_limit_speed_air") * (ULT_PI / 180.0F);
        f32 d = to - at;
        if (d > lim) d = lim;
        if (d < -lim) d = -lim;
        e->posture.rot.z = lr * (at + d);
        return;
    }
    // Yoshi's thrown egg: lua2cpp_yoshi yoshi_tamago THROWED (fn_2e300, each frame) turns its top joint by (the flight's angle, 90 x lr, 0) and spins its rot joint by
    // IW_FLOAT_ROT -= IW_FLOAT_ROT_SPEED; the speed is param_tamago rot_base + rot_coef (-4.8 degrees a frame: the throw's speed is spd_base + spd_coef whatever the
    // stick, claim ult.yoshi.egg-angle). A bound adds the turn of the speed to the spin (not modelled). The spin is kept in pkf[2] (degrees); claim ult.yoshi.egg-turn.
    if (k == ULT_WK_YOSHI_TAMAGO) {
        UltArticle *m = ult_art(e);
        if (a->status != 0 || m->pkw[2]) return;   // (THROWED; not Egg Lay's)
        m->pkf[2] = m->pkf[2] - (ult_vl(w, e, "param_tamago", "rot_base") + ult_vl(w, e, "param_tamago", "rot_coef"));
        if (m->pkf[2] >= 360.0F) m->pkf[2] -= 360.0F;
        const f32 vx = a->speed[0], vy = a->speed[1];
        const f32 fly = vx * vx + vy * vy > 0.0001F ? heading_turn(e, ult_atan2(vy, vx)) : 0.0F;
        e->posture.rot.z = wrap_pi(fly + EGG_SPIN_SIGN * (f32)e->posture.facing * m->pkf[2] * (ULT_PI / 180.0F));
        return;
    }
    // Snake's Nikita: lua2cpp_snake snake_nikitamissile FLY exec (+0x32260) sets Posture rot (-rot_z, 90, 0) on its TOPNB node from the kinetic energy's rot_z, the heading
    // the stick steers (the sim's pkf[0], degrees in the world; claim ult.snake.nikita-steer): the missile points along its heading (claim ult.snake.nikita-turn)
    if (k == ULT_WK_SNAKE_NIKITA_MISSILE) {
        if (a->status == ULT_WS_NMIS_FLY && a->pkw[0] >= 1) e->posture.rot.z = heading_turn(e, a->pkf[0] * (ULT_PI / 180.0F));
        return;
    }
    // Banjo & Kazooie's Rear Egg: the item turns its model param_buddybomb length_angle_z_velocity (12) degrees a frame as it flies (the sim's spin, pkf[0]: it picks the
    // length or side bound); it was drawn without it, upright for its whole flight (the playtest PT1221, banjo 4). Forward along its flight as the bombs roll (one game frame,
    // sp_buddy_art 640, agrees; the sense is not checked over a flight: claim ult.buddy.bomb-turn).
    if (k == ULT_WK_BUDDY_BOMB) {
        if (a->status == ULT_WS_BBOMB_FLY) e->posture.rot.z = wrap_pi(BBOMB_SPIN_SIGN * (f32)e->posture.facing * a->pkf[0] * (ULT_PI / 180.0F));
        return;
    }
    // PT1231b (claim ult.rockman.hardknuckle-turn): Mega Man's Hard Knuckle (the down air) flies fist first down, and stays so stuck in the floor: its model's front
    // laid along its heading (the game's frame of sp_rockman_r6_dair 409 holds it upright under him; ours lay along the facing, the playtest of 2026-12-31 megaman-fox
    // note 2). Its heading, by its speed; kept when it stops
    if (k == ULT_WK_ROCKMAN_HARDKNUCKLE) {
        const f32 vx = a->speed[0], vy = a->speed[1];
        if (vx * vx + vy * vy > 0.0001F) e->posture.rot.z = heading_turn(e, ult_atan2(vy, vx));
        return;
    }
    // Pac-Man's thrown Galaxian points its nose along its flight: nose up as he holds it, forward as it leaves, round with its turn (the game's frames of
    // sp_pacman_pt1231_galaxian after the turn, nose forward again; ours stood nose up through the flight, the playtest of 2026-12-31 pacman-fox 2). The model's nose is
    // its up, so the turn is the heading less a quarter (claim ult.pacman.galaxian-turn)
    if (k == ULT_WK_PACMAN_BOSS) {
        const f32 vx = a->speed[0], vy = a->speed[1];
        if (a->status == ULT_WS_KEY_FLY && vx * vx + vy * vy > 0.0001F) e->posture.rot.z = wrap_pi(ult_atan2(vy, vx) - 0.5F * ULT_PI);
        return;
    }
    // Snake's up smash shell: no status code turns it (lua2cpp_snake snake_trenchmortarbullet has none), yet the game's frames show it nose up as it climbs and nose down as
    // it falls (sp_snake_w51b_usmash_c30 446 and 500; ours lay along the facing, the playtest of 2026-12-19 snake-fox 2): its heading, by its speed (claim ult.snake.mortar-turn).
    if (k == ULT_WK_SNAKE_TRENCHMORTAR_BULLET) {
        const f32 vx = a->speed[0], vy = a->speed[1];
        if (vx * vx + vy * vy > 0.0001F) e->posture.rot.z = heading_turn(e, ult_atan2(vy, vx));
        return;
    }
}
