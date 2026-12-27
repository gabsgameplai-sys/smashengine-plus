// ult_article_explosion.inc — wave 11e of the weapons (research/ultimate/status_interpreter.md section 27e); included by ult_article_tier4.inc before its dispatch.

// --- Charizard's Flare Blitz explosion (claim ult.plizardon.explosion; sp_plizardon_art) ---------------------------------------------------------------------------------------------
// ref: lua2cpp_plizardon SPECIAL_S_BLOWN main (+0x45d0 / loop +0x9210: generate_article_enable(EXPLOSION) the tick EXPLOSION_DELAY_FRAME (param_special_s explosion_delay_frame_ + 1) runs out) and
// plizardon_explosion START (main +0x13740: motion "start"; loop +0x13a80 counts WEAPON_IW_INT_LIFE down: param_explosion life 3 records). The hitboxes (two spheres of 11.0 at its place,
// damage 18, angle 361, bkb 70 / kbg 77) are the game script's. The place is the game's own (the trace shows 10.5 forward and 7.8 up, 0.56 deep of the fighter at the moment: no joint of his pose
// is there; the harness gives it, oracle item.spawn; live play uses that offset, a fit of one record).
#define SF_UP 5.0F       // Sheik's Vanish burst stands 5 over him (sp_sheik_ground 796)
#define SF_LIFE 4        // records it exists (the box 3, then one more before the script's notify_event removes it)
#define EX_FWD 10.516F
#define EX_UP 7.786F
#define EX_Z 0.5616F
#define ES_FWD 10.0F   // Mythra's Explosive Shot appears 10 forward and 3 up of her (26, 42.59 from 36, 39.59; sp_eflame_art 800)
#define ES_UP 3.0F
#define ES_RADIUS 2.0F   // its floor contact: the shot rests 2.0 over the floor (sp_eflame_art 808: 2.01)

static bool ex_boom(s32 kind) { return kind == ULT_WK_PLIZARDON_EXPLOSION || kind == ULT_WK_SHEIK_FUSIN; }   // (+ Sheik's Vanish burst, wave 14e: the same standing script box)
static bool ex_shot(s32 kind) { return kind == ULT_WK_ELIGHT_EXPLOSIVE; }
#include "ult_ft_zelda_art_dein.inc"   // (Zelda's Din's Fire: dn_*, wave 15e)
static bool ex_kind(s32 kind) { return ex_boom(kind) || ex_shot(kind) || dn_kind(kind); }

static void ex_status(World *w, Entity *e, s32 status)
{
    if (dn_kind(e->art.kind)) { dn_status(w, e, status); return; }
    if (ex_shot(e->art.kind)) {
        UltArticle *a = ult_art(e);
        if (status == ULT_WS_ES_BURST) {
            a->speed[0] = a->speed[1] = 0.0F;
            a->init_life = a->life = (s32)ult_vl(w, e, "param_exprosiveshot", "life_burst");
            e->art.life = (f32)a->life;
            ult_hit_clear_attacks(e);   // (the burst's boxes are new attacks: Fox hit by the flying shot is hit again at once, sp_elight_uphit 364)
            xart_motion(w, e, "burst", "game_burst");
        } else {
            xart_motion(w, e, "fly", "game_fly");
        }
        return;
    }
    if (e->art.kind == ULT_WK_SHEIK_FUSIN) xart_motion(w, e, "explosion", "game_explosion");   // ref: sheik_fusin has no lua statuses; the C++ plays the motion "explosion" and its game script (claim ult.sheik.fusin)
    else xart_motion(w, e, "start", "game_start");
}

static void ex_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (dn_kind(d->kind)) { dn_generate(w, owner, e, d); return; }
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    if (ex_shot(d->kind)) {   // ref: lua2cpp_elight elight_exprosiveshot FLY main (+0x1c470): life, motion "fly", the speed (param speed at param angle, mirrored by the facing) on the NORMAL energy
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        a->air = owner->situation != SM_GROUND;
        a->born = w->tick;
        f32 sp[5], sn, cs, ang = ult_vl(w, e, "param_exprosiveshot", "angle") * (ULT_PI / 180.0F), spd = ult_vl(w, e, "param_exprosiveshot", "speed");
        if (oracle(w, owner, "item.spawn", sp, sizeof sp)) e->posture.pos = e->posture.pos_prev = v3(sp[0], sp[1], sp[4]);
        else e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ES_FWD, owner->posture.pos.y + ES_UP, 0.0F);   // (a fit: 10 forward and 3 up of her)
        ult_sincos(ang, &sn, &cs);
        a->speed[0] = lr * spd * cs;
        a->speed[1] = spd * sn;
        e->posture.facing = owner->posture.facing;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, e, "param_exprosiveshot", "life");
        e->art.life = (f32)a->life;
        e->situation = SM_AIR;
        set_status(w, e, ULT_WS_ES_FLY);
        return;
    }
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    f32 sp[5];
    if (oracle(w, owner, "item.spawn", sp, sizeof sp)) e->posture.pos = e->posture.pos_prev = v3(sp[0], sp[1], sp[4]);
    else e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * EX_FWD, owner->posture.pos.y + EX_UP, EX_Z);
    e->posture.facing = owner->posture.facing;
    a->speed[0] = a->speed[1] = 0.0F;
    a->pending = 0;
    a->fresh = 1;   // (made in the fighter's main, listed in the record of its generate)
    a->init_life = a->life = d->kind == ULT_WK_SHEIK_FUSIN ? SF_LIFE : (s32)ult_vl(w, e, "param_explosion", "life");
    if (d->kind == ULT_WK_SHEIK_FUSIN) {   // Vanish's burst: 5 over his place, the script's box (frames 0 .. 2) and its notify_event at frame 4 end it: four records (sp_sheik_ground 796 .. 799)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y + SF_UP, 0.0F);
        a->init_life = a->life = SF_LIFE;
    }
    e->art.life = (f32)a->life;
    // (staled like any attack: 22.68 = 18 x 1.2 x 1.05, the freshness bonus of a move not in the owner's queue, and the knockback's term 18 x 1.015 = 18.27; claim ult.plizardon.explosion)
    e->situation = d->kind == ULT_WK_SHEIK_FUSIN && ult_cext(owner)->prev_sit == SM_GROUND ? SM_GROUND : SM_AIR;   // (the Vanish burst's first record shows the ground flag, sp_sheik_art 796; wave 17c)
    set_status(w, e, ULT_WS_EX_START);
}

static void ex_act(World *w, Entity *e)
{
    if (dn_kind(e->art.kind)) { dn_act(w, e); return; }
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    a->life--;
    e->art.life = (f32)a->life;
    if (e->art.kind == ULT_WK_SHEIK_FUSIN) e->situation = SM_AIR;
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (a->life <= 0) remove_weapon(w, e);
}

// The shot: FLY moves by its speed; the first floor contact under its rhombus (2.0 over the line) after the first frame turns it into BURST at the x it reached, resting on the floor
static void ex_move(World *w, Entity *e)
{
    if (dn_kind(e->art.kind)) { dn_move(w, e); return; }
    UltArticle *a = ult_art(e);
    if (ex_shot(e->art.kind) && a->status == ULT_WS_ES_FLY) {
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        f32 y;
        if (a->status_frame >= 1 && t3_floor(w, e, ES_RADIUS, &y)) {
            e->posture.pos.y = y;
            set_status(w, e, ULT_WS_ES_BURST);
            e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        } else if (a->touched_hit) {   // it hit last tick: it flew one more step and bursts there, the burst's boxes the same tick (Ray of Punishment into Fox, sp_elight_uphit 363 / 364; claim ult.elight.ray-article)
            a->touched_hit = 0;
            set_status(w, e, ULT_WS_ES_BURST);
            e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        }
        return;
    }
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
}
static void ex_collide(World *w, Entity *e) { (void)w, (void)e; }
// A shot that hits bursts where it is
static void ex_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (ex_shot(e->art.kind) && a->status == ULT_WS_ES_FLY && (e->art.outcome & (SM_AOUT_HIT | SM_AOUT_SHIELD))) a->touched_hit = 1;   // (the burst follows after the next step, ex_move)
}
