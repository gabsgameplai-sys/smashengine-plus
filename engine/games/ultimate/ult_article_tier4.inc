// ult_article_tier4.inc — wave 7 (task b) of the weapons (research/ultimate/status_interpreter.md section 23b); included at the end of ult_article.c.

// --- Young Link's bomb (ITEM_KIND_YOUNGLINKBOMB 0x98; claim ult.younglink.bomb) ----------------------------------------------------------------------------------
// ref: sp_younglink_art (the down special at 636: the bomb is pulled out and held until it goes off). The held item's motion: the pull-out plays 66 frames at rate 1, then the
// item's own motion restarts at frame 0 and plays at rate 2, and again at linkbomb_flash_frame (the flash; 154 -> record 153 after the generate). At linkbomb_limit_frame (220 -> record 219)
// it explodes where it is (state 7): a sphere of 7 on the item (2 damage, angle 367, kbg 30, bkb 30, fire) on its records 0, 2 and 4, a sphere of 7.5 (angle 70, kbg 80, bkb 40) on record 6,
// then it is gone. It hits its owner (is_explode_when_hit_fighter 1); the damage of each hit is 2.4 = 2 x 1.2 with no staling.

static void ylb_box(Entity *e, f32 size, s32 angle, f32 kbg, f32 bkb)
{
    UltArticle *a = ult_art(e);
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = 2.0F, hb->angle = angle, hb->kbg = kbg, hb->bkb = bkb, hb->wkb = 0.0F, hb->radius = size;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = 0.5F, hb->sdi_mul = 1.0F;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->move = -1;
    hb->instance = 0;
    a->hb_attr[0] = H("collision_attr_fire");
}

// the explosion's record 0 (the status change itself)
static void ylb_explode_init(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    a->frame = 0.0F;
    a->rate = 1.0F;
    a->speed[0] = a->speed[1] = 0.0F;
    hitbox_clear_all(&e->hit);
    ylb_box(e, 7.0F, 367, 30.0F, 30.0F);
    a->no_stale = 1;
    a->power_mul = 1.0F;
}

// true when the update is the bomb's own (held and exploding); false leaves the thrown bomb to Link's rules
static bool ylb_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_WS_BOMB_EXPLODE && !tbomb_kind(e->art.kind)) {
        a->frame += 1.0F;
        s32 f = (s32)a->frame;
        if (f > 6) { remove_weapon(w, e); return true; }
        if (f == 2 || f == 4) ylb_box(e, 7.0F, 367, 30.0F, 30.0F);
        else if (f == 6) ylb_box(e, 7.5F, 70, 80.0F, 40.0F);
        else hitbox_clear_all(&e->hit);
        return true;
    }
    if (a->status == ULT_WS_BOMB_THROWN && !tbomb_kind(e->art.kind)) {   // the thrown bomb's motion goes on with the held one's clock: the restart at the 66th record after the generate, at rate 2 (sp_younglink_bomb 423: 0, 2, 4 ..)
        s32 kt = (s32)(w->tick - a->pkw[3]);
        if (kt == 66 || kt == (s32)ult_vl(w, e, "param_linkbomb", "linkbomb_flash_frame") - 1) { a->rate = 2.0F; a->frame = -a->rate; }
        return false;
    }
    if (a->status != ULT_WS_BOMB_HOLD) return false;
    s32 k = (s32)(w->tick - a->born);   // (the records since the generate)
    if (tbomb_kind(e->art.kind)) {   // Toon Link's held bomb (claim ult.toonlink.bomb-hold; sp_toonlink_art 637 .. 936): the item's motion plays on from the pull-out for 204 records, restarts at rate 2, restarts again at the flash (record 291) and goes off at record 299
        if (k >= 299) {
            set_status(w, e, ULT_WS_BOMB_EXPLODE);
            return true;
        }
        if (k == 204 || k == 291) { a->frame = 0.0F; a->rate = 2.0F; }
        else a->frame += a->rate;
        return true;
    }
    s32 flash = (s32)ult_vl(w, e, "param_linkbomb", "linkbomb_flash_frame") - 1, limit = (s32)ult_vl(w, e, "param_linkbomb", "linkbomb_limit_frame") - 1;
    if (k >= limit) {
        set_status(w, e, ULT_WS_BOMB_EXPLODE);
        return true;
    }
    if (k == 66 || k == flash) { a->frame = 0.0F; a->rate = 2.0F; }
    else a->frame += a->rate;
    return true;
}

#include "ult_ft_diddy_art_peanut.inc"
#include "ult_ft_diddy_art_banana.inc"
#include "ult_ft_duckhunt_art.inc"
#include "ult_article_breath.inc"
#include "ult_ft_ptrainer_art.inc"
#include "ult_ft_snake_art.inc"
#include "ult_ft_brave_art.inc"
#include "ult_ft_brave_art_spell.inc"   // (Hero's Frizz, Zap's spark and Kazap's bolts: hs_*)
#include "ult_article_explosion.inc"
#include "ult_ft_rockman_art.inc"

// --- the wave 7 dispatch (the w5_* functions call these for the kinds t4_kind() names; Young Link's bomb rides Link's bomb code with the hooks above) -----------------------------------
static bool t4_kind(s32 kind) { return pn_kind(kind) || bn_kind(kind) || dh_kind(kind) || bf_kind(kind) || iv_kind(kind) || sc_kind(kind) || hf_kind(kind) || hs_kind(kind) || ex_kind(kind) || rc_kind(kind); }
static void t4_place_hb(World *w, Entity *e, u32 slot, Vec3 *p) { if (pn_kind(e->art.kind)) pn_place_hb(e, slot, p); else if (bn_kind(e->art.kind)) bn_place_hb(e, slot, p); else if (sc_kind(e->art.kind)) sc_place_hb(w, e, slot, p); else if (lf_kind(e->art.kind)) lf_place_hb(w, e, slot, p); }
static void t4_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d) { if (pn_kind(d->kind)) pn_generate(w, owner, e, d); else if (bn_kind(d->kind)) bn_generate(w, owner, e, d); else if (dh_kind(d->kind)) dh_generate(w, owner, e, d); else if (bf_kind(d->kind)) bf_generate(w, owner, e, d); else if (iv_kind(d->kind)) iv_generate(w, owner, e, d); else if (sc_kind(d->kind)) sc_generate(w, owner, e, d);else if (hf_kind(d->kind)) hf_generate(w, owner, e, d);else if (hs_kind(d->kind)) hs_generate(w, owner, e, d);else if (ex_kind(d->kind)) ex_generate(w, owner, e, d); else if (rc_kind(d->kind)) rc_generate(w, owner, e, d); }
static void t4_status(World *w, Entity *e, s32 status) { (void)w; if (pn_kind(e->art.kind)) pn_status(e, status); else if (bn_kind(e->art.kind)) bn_status(w, e, status); else if (dh_kind(e->art.kind)) dh_status(w, e, status); else if (bf_kind(e->art.kind)) bf_status(w, e, status); else if (iv_kind(e->art.kind)) iv_status(w, e, status); else if (sc_kind(e->art.kind)) sc_status(w, e, status);else if (hf_kind(e->art.kind)) hf_status(w, e, status);else if (hs_kind(e->art.kind)) hs_status(w, e, status);else if (ex_kind(e->art.kind)) ex_status(w, e, status); else if (rc_kind(e->art.kind)) rc_status(w, e, status); }
static void t4_act(World *w, Entity *e) { if (pn_kind(e->art.kind)) pn_act(w, e); else if (bn_kind(e->art.kind)) bn_act(w, e); else if (dh_kind(e->art.kind)) dh_act(w, e); else if (bf_kind(e->art.kind)) bf_act(w, e); else if (iv_kind(e->art.kind)) iv_act(w, e); else if (sc_kind(e->art.kind)) sc_act(w, e);else if (hf_kind(e->art.kind)) hf_act(w, e);else if (hs_kind(e->art.kind)) hs_act(w, e);else if (ex_kind(e->art.kind)) ex_act(w, e); else if (rc_kind(e->art.kind)) rc_act(w, e); }
static void t4_move(World *w, Entity *e) { if (pn_kind(e->art.kind)) pn_move(e); else if (bn_kind(e->art.kind)) bn_move(w, e); else if (dh_kind(e->art.kind)) dh_move(w, e); else if (bf_kind(e->art.kind)) bf_move(w, e); else if (iv_kind(e->art.kind)) iv_move(w, e); else if (sc_kind(e->art.kind)) sc_move(w, e);else if (hf_kind(e->art.kind)) hf_move(w, e);else if (hs_kind(e->art.kind)) hs_move(w, e);else if (ex_kind(e->art.kind)) ex_move(w, e); else if (rc_kind(e->art.kind)) rc_move(w, e); }
static void t4_collide(World *w, Entity *e) { if (pn_kind(e->art.kind)) pn_collide(w, e); else if (bn_kind(e->art.kind)) bn_collide(w, e); else if (dh_kind(e->art.kind)) dh_collide(w, e); else if (bf_kind(e->art.kind)) bf_collide(w, e); else if (iv_kind(e->art.kind)) iv_collide(w, e); else if (sc_kind(e->art.kind)) sc_collide(w, e);else if (hf_kind(e->art.kind)) hf_collide(w, e);else if (hs_kind(e->art.kind)) hs_collide(w, e);else if (ex_kind(e->art.kind)) ex_collide(w, e); else if (rc_kind(e->art.kind)) rc_collide(w, e); }
static void t4_hit(World *w, Entity *e) { if (pn_kind(e->art.kind)) pn_hit(w, e); else if (bn_kind(e->art.kind)) bn_hit(w, e); else if (dh_kind(e->art.kind)) dh_hit(w, e); else if (bf_kind(e->art.kind)) bf_hit(w, e); else if (iv_kind(e->art.kind)) iv_hit(w, e); else if (sc_kind(e->art.kind)) sc_hit(w, e);else if (hf_kind(e->art.kind)) hf_hit(w, e);else if (hs_kind(e->art.kind)) hs_hit(w, e);else if (ex_kind(e->art.kind)) ex_hit(w, e); else if (rc_kind(e->art.kind)) rc_hit(w, e); }

