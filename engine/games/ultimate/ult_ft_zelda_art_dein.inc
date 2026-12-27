// ult_ft_zelda_art_dein.inc — wave 15e of the weapons (research/ultimate/status_interpreter.md section 31e); included by ult_article_explosion.inc (its ex_* functions call the dn_* ones below for the kinds
// dn_kind() names).

// --- Zelda's Din's Fire (claims ult.zelda.dein-*; sp_zelda_art) ----------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_zelda zelda_dein MOVE (pre: init_settings AIR / NORMAL / GC_AIR; main: INT life = param_dein life, motion "move"; exec +0x14b80: the stick's y turns the heading by angle_add degrees a tick
// (x lr) once past stick_min, up to angle_max; the speed gains accel up to speed_max; the NORMAL energy is speed x (cos, sin) of the heading, a facing left adding pi), the loop: the life counts down and
// the ground (or the life out) goes to TAME; TAME: motion "tame", the speed 0, life = bang_time, counting down a tick, then zelda_dein_s is generated and the fire ends (fn_15e70). The fighter's
// SPECIAL_S start raises FLAG_1 at motion frame 13 (generate), SPECIAL_S_END FLAG_2 at its frame 0 (ArticleModule::change_status(DEIN, TAME)). zelda_dein_s S_BANG: motion "move" and the game
// script's two spheres (damage 2 and 1, frames 0 .. 5), life 60 counting down a record, gone below 0.
enum { DN_MOVE = 0, DN_TAME = 1 };
#define DN_LIFE_S 60       // zelda_dein_s's WEAPON_IW_INT_LIFE (read off the trace, sp_zelda_art 524 .. 584)
// the fire is made at the fighter's hand: this far in front of and above her place at the generate (the trace: 9.494 / 14.737 of a fighter standing at 36 facing left, to 1e-3)
#define DN_FWD 9.4942F
#define DN_UP 14.7367F

static bool dn_kind(s32 kind) { return kind == ULT_WK_ZELDA_DEIN || kind == ULT_WK_ZELDA_DEIN_S; }

static void dn_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_ZELDA_DEIN_S) {
        hitbox_clear_all(&e->hit);
        xart_motion(w, e, "move", "game_move");
        return;
    }
    if (status == DN_TAME) {
        a->pkf[1] = 0.0F;
        a->pkf[2] = ult_vl(w, e, "param_dein", "bang_time") - 1.0F;   // (the tick TAME starts in already counts one down)
        xart_motion(w, e, "tame", "game_tame");
    } else {
        a->pkf[0] = 0.0F;                                    // the heading's offset (radians)
        a->pkf[1] = ult_vl(w, e, "param_dein", "speed");     // the speed
        a->pkf[2] = ult_vl(w, e, "param_dein", "life");      // the life (WEAPON_INT_LIFE stays 0: the trace's lifetime)
        xart_motion(w, e, "move", "game_move");
    }
}

static void dn_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    e->posture.facing = owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;   // (made in the fighter's update and listed in its record)
    e->situation = SM_AIR;
    if (d->kind == ULT_WK_ZELDA_DEIN) {
        // the Head joint plus param_special_s x_pos along the facing and y_pos up (claim ult.zelda.dein-head: 0.4942 + 9 = 9.4942 and 15.5366 - 0.8 = 14.7367 on the floor, -1.4868 + 9 and 13.2125 - 0.8 in sp_zelda_air 559)
        Vec3 hd;
        if (ult_joint_world(w, owner, ult_hash40("head"), &hd)) hd = v3(hd.x + lr * ult_vl(w, owner, "param_special_s", "x_pos"), hd.y + ult_vl(w, owner, "param_special_s", "y_pos"), 0.0F);
        else hd = v3(owner->posture.pos.x + lr * DN_FWD, owner->posture.pos.y + DN_UP, 0.0F);
        e->posture.pos = e->posture.pos_prev = hd;
        a->init_life = a->life = 0;
        e->art.life = 0.0F;
        a->speed[0] = a->speed[1] = 0.0F;
        set_status(w, e, DN_MOVE);
        a->speed[0] = lr * a->pkf[1];   // (the first record shows the start speed on the heading)
        e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
        return;
    }
    // zelda_dein_s: made by the fire's tame (dn_act), at its place
    a->speed[0] = a->speed[1] = 0.0F;
    e->situation = SM_GROUND;   // (the trace lists it on the ground: SIT_NONE keeps the flag the maker had)
    a->init_life = a->life = DN_LIFE_S;
    e->art.life = (f32)a->life;
    set_status(w, e, 0);
}

static void dn_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    if (e->art.kind == ULT_WK_ZELDA_DEIN_S) {
        a->life--;
        e->art.life = (f32)a->life;
        e->situation = SM_AIR;
        script_step(w, e, &e->scripts[0], a->rate, was);
        if (a->life < 0) remove_weapon(w, e);
        return;
    }
    Entity *own = world_entity(w, e->art.spawner);
    if (a->status == DN_MOVE) {
        // exec: the heading and the speed, then the energy
        f32 lr = (f32)e->posture.facing;
        if (own && own->kind == SM_KIND_FIGHTER) {
            f32 sy = ult_ext(own)->pad.stick[1], mn = ult_vl(w, e, "param_dein", "stick_min");
            if (mn < sm_absf(sy)) {
                f32 mx = ult_vl(w, e, "param_dein", "angle_max") * (ULT_PI / 180.0F), add = ult_vl(w, e, "param_dein", "angle_add") * (ULT_PI / 180.0F);
                f32 t = a->pkf[0] + add * sy * lr;
                a->pkf[0] = sm_absf(t) > mx ? (t > 0.0F ? mx : -mx) : t;
            }
        }
        f32 sp = a->pkf[1] + ult_vl(w, e, "param_dein", "accel"), spmax = ult_vl(w, e, "param_dein", "speed_max");
        a->pkf[1] = sp > spmax ? spmax : sp;
        f32 h = (lr <= 0.0F ? ULT_PI : 0.0F) + a->pkf[0], sn, cs;
        ult_sincos(h, &sn, &cs);
        a->speed[0] = a->pkf[1] * cs;
        a->speed[1] = a->pkf[1] * sn;
        a->pkf[2] -= 1.0F;
    } else {
        a->speed[0] = a->speed[1] = 0.0F;
        if (a->pkf[2] <= 0.0F) {   // the bang: zelda_dein_s at the fire's place, the fire gone
            Vec3 at = e->posture.pos;
            if (own && own->kind == SM_KIND_FIGHTER) {
                Entity *b = ult_article_generate(w, own, ULT_ZELDA_ARTICLE_DEIN_S);
                if (b) b->posture.pos = b->posture.pos_prev = at, b->posture.facing = e->posture.facing;
            }
            remove_weapon(w, e);
            return;
        }
        a->pkf[2] -= 1.0F;
    }
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static void dn_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_ZELDA_DEIN && a->status == DN_MOVE) {
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        f32 y;
        if (a->status_frame >= 1 && a->pkf[2] > 0.0F && t3_floor(w, e, 2.0F, &y)) set_status(w, e, DN_TAME);   // (Ground.is_touch(GT_ALL): the map_collision_dein rhombus, 2 down; not traced)
        else if (a->status_frame >= 1 && a->pkf[2] <= 0.0F) set_status(w, e, DN_TAME);                          // (the life out)
        return;
    }
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
}
