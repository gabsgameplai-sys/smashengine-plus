// ult_ft_demon_hold.c — Kazuya's Demon Slayer and Rage Drive holds (research/ultimate/status_interpreter.md section 55g).
#include <string.h>

#include "ult_article.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

static bool is_demon(const World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, e)->base.name, "demon");
}

static u32 offset_count_id(void)
{
    static u32 id;
    bool ok = false;
    if (!id) id = ult_lua_cval("FIGHTER_STATUS_DEMON_DIVED_WORK_INT_OFFSET_COUNT", &ok);
    return id;
}

// ref: lua2cpp_common status_DemonDived_Main / sub_uniq_process_DemonDived_exec_fix_camera: the held fighter's constraint offset is demon_special_lw_offset(own kind) x scale, but for the
// first demon_lw_interpolate_frame (3) records of the status it is the offset the constraint began with (the throw table's forward row) blended to zero: 2/3, 1/3, 0 of it, then the full one
// (sp_demon_dhit 354 .. 357: the held Fox 2.5 and 1.25 lower than the full offset puts him, level at 356 .. 357). Claim ult.demon.dive-hold
void ult_demon_hold_offset(const World *w, const Entity *v, const f32 full[3], f32 out[3])
{
    s32 n = 0;
    (void)w;
    UltExt *xv = (UltExt *)ult_cext(v);
    (void)ult_wk_get_int(xv, offset_count_id(), &n);
    const f32 init[3] = { xv->throw_joint.x, xv->throw_joint.y, xv->throw_joint.z };   // (the offset the constraint began with, in the node's frame: ult_demon_hold_begin)
    for (int q = 0; q < 3; q++) out[q] = n <= 2 ? init[q] * (f32)(2 - n) / 3.0F : full[q];
}

// The catch makes the model constraint with the offset that leaves the fighter where he stood (the status's exec_fix_camera reads it as its start, Link.constraint_translate_offset): the world
// vector from where the node puts his Rot joint to where it stood, taken into the node's frame (sp_demon_dhit 354: Fox's Rot joint from 7.4 to 11.2 above the floor at the contact). Claim ult.demon.dive-hold
void ult_demon_hold_begin(World *w, Entity *h, Entity *v, Vec3 prev)
{
    UltExt *xv = ult_ext(v);
    if (!is_demon(w, h) || xv->status != 458) return;
    xv->throw_joint = v3(0.0F, 0.0F, 0.0F);
    (void)ult_wk_set_int(xv, offset_count_id(), 0);
    ult_thrown_place(w, v);   // (the place with no offset)
    f32 m[3][3];
    Vec3 rn;
    if (!ult_thrown_node_frame(w, v, m) || !ult_joint_world(w, v, ult_h40("rot"), &rn)) return;
    const f32 d[3] = { prev.x - rn.x, prev.y - rn.y, prev.z - rn.z };
    f32 k2 = m[0][0] * m[0][0] + m[0][1] * m[0][1] + m[0][2] * m[0][2];
    if (k2 <= 0.0F) return;
    f32 o[3];
    for (int r = 0; r < 3; r++) o[r] = (d[0] * m[r][0] + d[1] * m[r][1] + d[2] * m[r][2]) / k2;   // (the frame is a rotation times k: its inverse is its transpose over k squared)
    xv->throw_joint = v3(o[0], o[1], o[2]);
}

// The fighter Kazuya holds in DEMON_DIVED (458), or NULL.
static Entity *held(World *w, Entity *h)
{
    UltExt *x = ult_ext(h);
    if (!is_demon(w, h) || x->catch_target < 0 || x->catch_target >= w->nentities) return NULL;
    Entity *v = &w->entities[x->catch_target];
    return v->game == SM_GAME_ULTIMATE && ult_ext(v)->status == 458 ? v : NULL;
}

// A link event Kazuya's lifted lua sends on LINK_NO_CAPTURE (LinkModule::send_event_nodes_struct; the event's kind and the motion it names are read from its table by
// LinkEvent::load_from_l2c_table). The fall and ground statuses of the Demon Slayer and the Rage Drive name the motion the held fighter plays (key 0xc3e3c1ede of the table,
// kind 0xb16478559: sp_demon_dhit 406 / 409, sp_demon_w38_rage_lw 505), the ground status's THROW event lets him go ("throw", motion "invalid": his THROWN status, then the throw's
// hit; sp_demon_dhit 421). Claim ult.demon.dive-hold
// ref: lua2cpp_demon fn_20170 (the helper that sends it), SPECIAL_LW_FALL / SPECIAL_LW_GROUND exec, ATTACK_RAGE_FALL / ATTACK_RAGE_GROUND mains
void ult_demon_link_event(World *w, Entity *h, u64 kind, u64 motion)
{
    Entity *v = held(w, h);
    if (!v) return;
    if (kind == (ult_hash40("throw") & 0xFFFFFFFFFFull)) {
        ult_special_catch_throw(w, h);
        return;
    }
    if (kind == 0xb16478559ull && motion) ult_change_motion(w, v, motion, 0.0F, 1.0F);
}

// The held fighter stands in Kazuya's own stop (macros::FT_CATCH_STOP: 2 ticks at the catch, 10 before the throw's hit): its status and motion wait with him and creep as his do
// (sp_demon_dhit 354 .. 356 and 409 .. 419: state_frame 54 held for the ten ticks). Returns true while the stop holds. Claim ult.demon.dive-hold
bool ult_demon_held_stop(World *w, Entity *v)
{
    UltExt *xv = ult_ext(v);
    if (xv->status != 458 || xv->captured_by < 0 || xv->captured_by >= w->nentities) return false;
    s32 n = 0;
    (void)ult_wk_get_int(xv, offset_count_id(), &n);   // (status_DemonDived's exec_fix_camera counts the records of the status: the offset's blend below)
    (void)ult_wk_set_int(xv, offset_count_id(), n + 1);
    const Entity *h = &w->entities[xv->captured_by];
    if (!is_demon(w, h)) return false;
    const UltExt *xh = ult_cext(h);
    bool lower = xv->captured_by < entity_index(w, v);   // (the holder's tick has already counted its stop down)
    if (!(xh->stop_hit > 0 || (lower && xh->stopped_by_hit))) return false;   // (his script set the stop this tick, or his tick counted the last of it down)
    const UltMotionDef *m = ult_motion_def(w, v, xv->motion);
    s32 total = m && m->end > 1.0F ? xh->stop_hit_total : 0;   // (a one-frame motion stands still: the ground phase's clip, sp_demon_dhit 410 .. 419)
    if (xv->stop_hit_total != total) {   // (the first tick of the stop: the creep starts from the frame he is on)
        xv->stop_frame0 = xv->frame;
        xv->stop_hit_total = total;
    }
    return true;
}

// Kazuya in the Rage state (IW_FLAG_ENABLE_RAGE_SYSTEM on and IW_INT_RAGE_SYSTEM_FRAME above 0: ult_demon_damage_taken starts it). Claim ult.demon.rage-power
bool ult_demon_rage_on(const World *w, const Entity *e)
{
    (void)w;
    UltExt *x = (UltExt *)ult_cext(e);
    bool on = false;
    s32 fr = 0;
    return ult_wk_get_flag(x, 0x200000E3u, &on) && on && ult_wk_get_int(x, 0x100000C9u, &fr) && fr > 0;
}

// Kazuya's SPECIAL_LW_GROUND (527) and ATTACK_RAGE_GROUND (512), entered by landing from the dive, stand on the floor in the AIR situation from their second record to the hop of the throw
// (p0.ground False 410 .. 456 of sp_demon_dhit, 509 .. 556 of sp_demon_w38_rage_lw): the ground correction the catch asked for is the air's and a fighter that does not move down does not land;
// the hop (gravity energy on at the HIT flag) takes him up and the landing is the plain one. The status loop's LANDING (the held fighter let go while on the floor) needs it. Claim ult.demon.dive-air
bool ult_demon_hold_air(const World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    if ((x->status != 527 && x->status != 512) || x->status_frame < 1 || ((x->en_on >> ULT_KE_GRAVITY) & 1)) return false;
    return e->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, e)->base.name, "demon");
}

// Sephiroth's Scintilla: the flash article (kind 583) that hits the fighter whose jab the counter slowed (ult_slow_start_edge) stops him hit_stop_slow_frame = 25 ticks (hitlag 24 in the record) on its first hit,
// not the plain formula's 5 (sp_edge_ctr_d 376: hitlag 24 .. 20, then the rehits' 5 from 381); a flash from Octaslash on a fighter that was not slowed stops him the formula's 4 (sp_edge_octa_hit
// 366). Returns the stop (0: not this case) and ends the mark. Claim ult.edge.flash-stop
// ref: lua_bind Shield::set_hit_stop_slow(hit_stop_slow_frame, hit_stop_slow_mag) of the counter's hit (its SlowModule marker is SLOW_T0_ID, ult_brave.c)
s32 ult_edge_flash_stop(World *w, Entity *victim, s32 attacker, s32 credit)
{
    if (attacker < 0 || attacker >= w->nentities || credit < 0 || credit >= w->nentities) return 0;
    const Entity *art = &w->entities[attacker];
    if (art->kind != SM_KIND_ARTICLE || art->art.kind != ULT_WK_EDGE_FLASH || victim->kind != SM_KIND_FIGHTER) return 0;
    UltExt *xv = ult_ext(victim);
    s32 t0 = 0;
    const s32 edge_bit = 1 << 24;
    if (!ult_wk_get_int(xv, 0x100000F2u, &t0) || t0 > -edge_bit) return 0;
    s32 hit_tick = -t0 - edge_bit - 1;
    if ((s32)w->tick - hit_tick > 60) return 0;
    (void)ult_wk_set_int(xv, 0x100000F2u, 0);
    return (s32)ult_vl(w, &w->entities[credit], "param_special_lw", "hit_stop_slow_frame");   // (the stop of 25 shows hitlag 24 in the record)
}
