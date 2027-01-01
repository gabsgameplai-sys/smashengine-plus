// sm4sh_weapon.c — Smash 4's weapons as core articles (sm4sh_weapon.h).
//
// A weapon's tick as the game runs it (the probe's syscall trace of Fox's blaster bullet): its MSC exec
// in the exec phase after the fighters', its flight, its MSC system control and main after the
// fighters' mains, then the hit phases. Generated from an owner's ACMD during the owner's motion
// update, it runs its whole first frame at once (the entry's setup, the change to its first status,
// that status's first main) and neither flies nor runs its exec on that tick; its main runs again in the
// main phase (claim sm4sh.weapon.first-frame: the bullet's life counts down twice on its first tick).
#include "sm4sh_weapon.h"
#include "sm4sh_msc_fx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm_sim.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_pikmin.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"


static void grav_orbit(World *w, Entity *e);
static void grav_catch(World *w, Entity *e);
#define GRAV_HOLD 4   // (Gravitational Pull: the ticks a caught weapon's boxes hold at the catch place, her vl group 15 column 5; grav_orbit)

u32 *sm4sh_weapon_serial(World *w) { return (u32 *)(void *)&w->game_ext[SM_GAME_SM4SH][0]; }

static Entity *limb_of(World *w, const Entity *owner, s32 article);
static void limb_act(World *w, Entity *e);

// An anchored limb's place: its owner's model origin, the owner's place less the root motion its motion has carried it (TransN's translation
// at the owner's frame, along the facing, at the owner's size). Corrin's kick off her stuck lance (0x15F, SpecialSWallAttackF, whose TransN goes
// 15 forward over frames 4 .. 8): the lance's row holds at the stick point (29.13, 9.66) while she springs 14.85 ahead (420 .. 429, to the
// digit), then moves with her within 0.4 (430 ..: divergence sm4sh.kamui.lance-kick-item), sp_kamui_s_pin_kick; claim sm4sh.kamui.limb-row
static Vec3 limb_anchor(const World *w, const Entity *o)
{
    Vec3 p = o->posture.pos;
    if (o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_SM4SH) return p;
    const Sm4shExt *ox = sm4sh_cext(o);
    const Vec3 t = sm4sh_trans_at(w, o, ox->motion, ox->frame);
    const f32 s = sm4sh_fp((World *)w, (Entity *)o, SM4SH_FP_SIZE), lr = o->posture.facing < 0.0F ? -1.0F : 1.0F;
    p.x -= lr * s * t.z;
    p.y -= s * t.y;
    p.z += lr * s * t.x;
    return p;
}
static void limb_script(World *w, Entity *e, bool lag);
static void rider_place(World *w, Entity *e, Entity *o);
static void limb_place(World *w, Entity *e);
// A standing article (the Phantom) in its first statuses: at its owner's place plus its offset (spawn_x along the facing, spawn_y), so it rises
// and falls with an owner in the air (sp_zelda_lw_air_hold 392 .. 430: its y is Zelda's every tick). Made in the air, it reaches the offset
// over 4 ticks, the offset times 3t^2 - 2t^3 at t = (age + 1) / 4 (-1.5625, -5, -8.4375, -10: sp_zelda_lw_air 392 .. 395); made on the
// ground it stands at the offset from its first tick (sp_zelda_lw 380). Claim sm4sh.zelda.phantom-air.
// Ryu's Hadoken: the strength's column of its speed (0 .. 2) and life (3 .. 5) in the vl group: W 0, M 1, S 2 (its int 8 is 2, 1, 0; claim sm4sh.ryu.hadoken-strength)
static s32 art_ryu_k(const Sm4shWeaponExt *x) { return x->iint[8] < 0 ? 2 : x->iint[8] > 2 ? 0 : 2 - x->iint[8]; }

// Robin's Thunder (S4ART_THUNDER, kind 182; claim sm4sh.reflet.thunder-article): the game's code starts it in the status of its owner's level
// (instance int 0x85: 0 Thunder, 1 Elthunder, 2 Arcthunder's shot, 3 Thoron's beam, status 4), the status's own motion 4 x level (the
// file's motions come in fours, the custom variants; sp_reflet_n_press 430 `18: 9 -> 1`, motion 4; n_full 619 status 4, motion 16)
static s32 art_thunder_first(World *w, Entity *owner)
{
    s32 lv = sm4sh_work_int(w, owner, 0x10000085u);
    return lv <= 0 ? 0 : lv >= 3 ? 4 : lv;
}
// Thoron's beam (statuses 4 and 5): its head runs at column 9 (7) a tick from where it was made, its box stays at that start and stretches to the
// head for 13 ticks, then (status 5, the game's code) the whole beam of 13 x 7 flies on at that speed (sp_reflet_n_full 619 .. 631, 632 ..; fitted)
enum { THORON_GROW = 13 };
// How far above and under its path Thoron's head meets the stage: the beam made under Final Destination's left edge touches the underside
// on its first step, where the head passes 3.65 under the line, and not where it was made, 11.9 under the slope (sp_reflet_n_arc 1031 / 1032;
// fitted inside that bracket, claim sm4sh.reflet.thoron-touch)
#define THORON_REACH 4.0F
// Elwind's blade (S4ART_ELWIND, kind 183; Robin's vl group 18, a column pair per blade: 0 / 1 the angle in degrees, 2 / 3 the first speed 0.3, 4 / 5
// its gain a tick 0.25, 8 / 9 the life; claim sm4sh.reflet.elwind-article): the first gust's blade is status 0, the second's (SpecialHi2) status 1,
// motion 4 / 8; it falls from where Robin is along (cos a x facing, -sin a): 97 and 93 degrees, a little behind him (sp_reflet_hi_air 399,
// hi_one 407: (-0.0366, -0.2978), (-0.0157, -0.2996)); its floor touch 2 under it ends it (gone at 1.57, 1.54, 1.16 above FD's floor: hi_air 405, 432,
// hi_one 418)
static void art_elwind_dir(World *w, Entity *e, f32 *dx, f32 *dy)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    f32 sn, cs;
    sm4sh_sincos(sm4sh_art_param(w, e, (u32)(x->status & 1)) * 0.0174532925F, &sn, &cs);
    *dx = cs * (f32)x->lr, *dy = -sn;
}

static void art_stand_place(World *w, Entity *e, const Entity *owner, const Sm4shWeaponDef *d)
{
    (void)w;
    if (!owner) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 m = 1.0F;
    if (x->stand_air && x->stand_age < 3) {
        f32 t = (f32)(x->stand_age + 1) * 0.25F;
        m = t * t * (3.0F - 2.0F * t);
    }
    e->posture.pos = v3(owner->posture.pos.x + d->spawn_x * m * (f32)x->lr, owner->posture.pos.y + d->spawn_y, owner->posture.pos.z);
}

static void art_hold_place(World *w, Entity *e, const Entity *owner);
// Force Palm's blast goes with Lucario: his place + (column 0 facing-signed, column 1 on the floor, column 3 in the air): 13 ahead, 7 or 11 up
// (sp_lucario_s_air 427 .. 436: 11 over him as he falls, 7 from his landing; sp_lucario_s_miss 413)
static void blast_follow(World *w, Entity *e, const Entity *owner)
{
    const f32 dy = sm4sh_art_param(w, e, owner->situation == SM_GROUND ? 1u : 3u);
    e->posture.pos = v3(owner->posture.pos.x + sm4sh_art_param(w, e, 0) * (f32)sm4sh_cwext(e)->lr, owner->posture.pos.y + dy, owner->posture.pos.z);
}

// A blast (S4ART_BLAST): made at the owner's joint (Sm4shWeaponDef.hold_joint: Charizard's Flare Blitz at his head, claim
// sm4sh.lizardon.blitz-blast), where it stands, or with the owner (Lucario's Force Palm, blast_follow; claim sm4sh.lucario.force-palm-blast),
// facing the owner's way
static void blast_place(World *w, Entity *e, const Entity *owner)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d || !owner) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    if (d->hold_joint >= 0) art_hold_place(w, e, owner);
    else {
        blast_follow(w, e, owner);
        // (Force Palm's: its boxes' places scale by his aura times its column 4 (1.12): 4 and 2 ahead are 2.957 and 1.478 at 0 %, aura 0.66,
        // sp_lucario_s_miss 413; the sizes as the script has them)
        x->size_mul = sm4sh_meter_power(w, owner) * sm4sh_art_param(w, e, 4);
    }
    e->posture.pos_prev = e->posture.pos;
}

static bool art_cross(World *w, Vec2 a, Vec2 b, u8 kind, f32 *hx, f32 *hy, f32 *nx, f32 *ny);
static void art_move(World *w, Entity *e, const Sm4shWeaponDef *d);
// The stuck Crash Bomb's place: its victim's virtual hit node of the hurtbox it touched, moving with the victim's pose (claims sm4sh.hit.virtual-node,
// sm4sh.rockman.crash-stick); a victim with no node table, the fitted offset of its place
static void crash_ride(const World *w, Entity *e, const Entity *v)
{
    const Sm4shWeaponExt *x = sm4sh_wext(e);
    Vec3 p;
    if (x->stuck_node > 0 && sm4sh_hit_node(w, v, x->stuck_node - 1, &p, NULL)) e->posture.pos = p;
    else e->posture.pos = v3(v->posture.pos.x + x->stuck_off[0], v->posture.pos.y + x->stuck_off[1], v->posture.pos.z + x->stuck_off[2]);
}
static void leaf_place(World *w, Entity *e);
static Entity *art_of(World *w, const Entity *owner, s32 article);
static void art_contact(World *w, Entity *e, const Sm4shWeaponDef *d);
static void art_pkfire_contact(World *w, Entity *e, const Sm4shWeaponDef *d, Vec3 p0, Vec3 p1);
static void art_pkfire_kinetic(World *w, Entity *e);
static void art_resolve(World *w, Entity *e, s8 me);
static void art_owner_status(World *w, Entity *owner, s32 to);
static bool art_shot(const Sm4shWeaponDef *d);
static void art_egg_speed(World *w, Entity *e, const Entity *owner);
// The egg's flight and hold (its statuses' type 0 told apart by the status: sm4sh_art_kinetic)
enum { ART_KIN_EGG_FLY = 5, ART_KIN_EGG_HOLD = 7 };
enum { ART_KIN_HOLD = 0, ART_KIN_THROW = 0x20, ART_KIN_DROP = 0x21, ART_KIN_DROP_THROW = 0x22, ART_KIN_HOP = 0x27 };
static void art_pot_bounce(World *w, Entity *e);
// Villager's Lloid Rocket (S4ART_ROCKET): its flight, its stage touch and its hit (the game's code beside its MSC)
static void art_rocket_kinetic(World *w, Entity *e, s32 kin);
static void art_rocket_move(World *w, Entity *e);
static void art_rocket_contact(World *w, Entity *e, const Sm4shWeaponDef *d);
static bool art_rocket_resolve(World *w, Entity *e, s32 hitlag);
static void art_rocket_carry(World *w, Entity *e);
static void blade_generate(World *w, Entity *owner, s32 def);
static void blade_act(World *w, Entity *e);
static void blade_move(World *w, Entity *e);

const Sm4shWeaponDef *sm4sh_weapon_def(const World *w, const Entity *e)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    if (x->mitem) return NULL;   // (a match item: its definition is the item table's, sm4sh_item_def)
    const CharData *cd = world_char(w, x->chr);
    if (!cd || cd->game != SM_GAME_SM4SH) return NULL;
    const Sm4shChar *ch = (const Sm4shChar *)cd;
    return x->def < ch->nweapons ? &ch->weapons[x->def] : NULL;
}

// --- status changes and the MSC's phases ----------------------------------------------------------------

static void status_change(World *w, Entity *e, s32 status)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->next_status = status;
    sm4sh_msc_slot(w, e, S4MSC_SLOT_END);
    // AttackModule and the status work go with the status (Thoron's box stays into its touch end, status 6: the tail's box, sp_reflet_n_arc 1032)
    const Sm4shWeaponDef *td = sm4sh_weapon_def(w, e);
    // (and Link's arrow keeps its box in the record of the tick it sticks in the stage, gone from the next: sp_link_n_tap 338 / 339, sm4sh_art_link.c)
    if (!(td && td->art == S4ART_THUNDER && status == 6 && (x->status == 4 || x->status == 5)) && !(td && td->art == S4ART_ARROW && status == 2))
        hitbox_clear_all(&e->hit);
    x->prev_status = x->status;
    x->status = status;
    x->status_frame = 0.0F;
    x->changing = 1;
    sm4sh_msc_slot(w, e, S4MSC_SLOT_SHIFT);
    x->next_status = -1;
    if (td && td->art == S4ART_PKFIRE) art_pkfire_kinetic(w, e);   // (its MSC keeps the kinetic type: the game's code flies it, art_pkfire_kinetic)
    // Rush Coil's spring throws its rider: the gravity energy's speed 9, which falls by the rider's gravity (sp_rockman_hi 385: 9, 7.7, 6.4; claim sm4sh.rockman.rush-open)
    const Sm4shWeaponDef *rd = sm4sh_weapon_def(w, e);
    Entity *ro = rd && rd->art == S4ART_RUSH && status == 4 ? article_owner(w, e) : NULL;
    // (from the air 9.27, 9 x (1 + its column 8, 0.03): sp_rockman_hi_air 335; claim sm4sh.rockman.rush-air)
    if (ro && ro->kind == SM_KIND_FIGHTER && ro->game == SM_GAME_SM4SH) {
        f32 v = 9.0F;
        if (x->stand_air) v *= 1.0F + sm4sh_art_param(w, e, 8);
        sm4sh_ext(ro)->en[S4_KE_GRAVITY].speed[1] = v;
        sm4sh_ext(ro)->en[S4_KE_GRAVITY].accel[1] = -1.3F;
    }
}

// A change of a ported article's status made inside another object's call, its main run there too (Greninja's 0x21 0x3F3 starts his held
// shuriken's charge: sm4sh_art_samus.c)
void sm4sh_art_status_now(World *w, Entity *e, s32 status)
{
    status_change(w, e, status);
    sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
}

// The system control and main; a change they ask for is made at once and its main runs (as a fighter's).
void sm4sh_weapon_motion_start(World *w, Entity *e, s32 motion);
static void run_main(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    for (int depth = 0; depth < 4 && e->kind == SM_KIND_ARTICLE && !x->removed; depth++) {
        sm4sh_msc_slot(w, e, S4MSC_SLOT_CONTROL);
        sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
        x->changing = 0;
        if (x->next_status < 0) break;
        status_change(w, e, x->next_status);
    }
}

// A weapon's sound script (script/animcmd/weapon/<name>/sound.bin; claim sm4sh.weapon.sound-thread): a thread on the weapon's own motion clock
// that only emits (sm4sh_sound.h), started with each motion and stepped beside the game script, on the motion's frame itself (the game script
// runs a frame behind it, the sounds do not).
// Whether two motions of a weapon play the same sound script (word for word).
static bool wsound_same(const World *w, const Sm4shWeaponDef *d, s32 m0, s32 m1)
{
    if (m0 == m1) return true;
    if (!d || !d->sound || m0 < 0 || m1 < 0 || (u32)m0 >= d->nmotions || (u32)m1 >= d->nmotions || !d->sound[m0] || !d->sound[m1]) return false;
    const Script *a = world_script(w, d->sound[m0]), *b = world_script(w, d->sound[m1]);
    return a && b && a->nwords == b->nwords && !memcmp(a->words, b->words, sizeof(u32) * a->nwords);
}

// An item's sound script (the item module's) runs a frame behind its motion as its game script does: Sheik's Burst Grenade's fuse and burst
// (frame 0 of motion 13, frame 19 of motion 9) at 466 and 486 (sp_sheik_s), and Peach's turnip's landing (frame 0 of its motion 1) a tick
// after it lands (sp_peach_lw_item_far 482, landed 481; claim sm4sh.item.sound-lag). The turnip's runs on its frame all the same: it is
// gone the tick after its landing, so a lagged thread would never play it (a tick early, divergence sm4sh.item.sound-lag)
// (Greninja's Water Shuriken's the same: its shot's N02 / N04, on its motion's first frame, play the tick after the shoot, sp_gekkouga_n_tap 400,
// sp_gekkouga_n_hold 440; claim sm4sh.gekkouga.shuriken)
static bool wsound_lags(const Sm4shWeaponDef *d) { return d && (d->art == S4ART_SGRENADE || d->art == S4ART_GSHURIKEN); }

static void wsound_start(World *w, Entity *e, const Sm4shWeaponDef *d, s32 motion, f32 rate)
{
    ScriptThread *th = &e->scripts[SM4SH_SOUND_THREAD];
    Sm4shWeaponExt *x = sm4sh_wext(e);
    // A second start on the tick of the first, to the same motion or one with the same sound script, runs once: the game plays a weapon's
    // sound script once a tick, on its motion then (Pac-Man's hydrant: made, its status sets motion 8 again, one L01 at sp_pacman_lw_fx 388;
    // its water made on motion 0 and sent up on 4, both L02, one at 484). The check does not need the thread running: a one-command script
    // has ended by then. (A change to a motion with another script on that tick still plays both: their emits cannot be taken back.)
    if (x->snd_tick == w->tick + 1 && wsound_same(w, d, x->snd_motion, motion)) return;
    if (th->script) sm4sh_sound_motion(w, e);   // (a motion change: the old motion's transient sounds end)
    memset(th, 0, sizeof *th);
    if (!d || !d->sound || motion < 0 || (u32)motion >= d->nmotions || !d->sound[motion]) return;
    x->snd_tick = w->tick + 1, x->snd_motion = motion;
    script_start(th, d->sound[motion], rate, 0.0F, false);
    script_step(w, e, th, rate, wsound_lags(d) ? -rate : 0.0F);
}

static void wsound_step(World *w, Entity *e, f32 rate, f32 frame)
{
    script_step(w, e, &e->scripts[SM4SH_SOUND_THREAD], rate, wsound_lags(sm4sh_weapon_def(w, e)) ? frame - rate : frame);
}

// (sound: false keeps the sound thread as it is: a held charge shot's sound started when it was made, held_*)
static void motion_start_ex(World *w, Entity *e, s32 motion, bool sound)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    x->motion = motion;
    x->frame = 0.0F;
    x->rate = 1.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    if (sound) wsound_start(w, e, d, motion, x->rate);
    if (d && motion >= 0 && (u32)motion < d->nmotions && d->game[motion]) {
        // a weapon's game script runs a frame behind its motion (claim sm4sh.msc.acmd-lag: the bullet's
        // WAIT 2 power change shows on its 2nd frame, the first hitbox at once)
        script_start(&e->scripts[0], d->game[motion], x->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], x->rate, -x->rate);
    }
}

static void motion_start(World *w, Entity *e, s32 motion) { motion_start_ex(w, e, motion, true); }

// --- held simple weapons (Sm4shWeaponDef.hold: a charged special's shot; sm4sh_match.c kSimpleWeapons) ---
// The charge makes the shot at its start (Samus's GENERATE_ARTICLE_ENABLE(0) at SpecialNStart's frame 13, Link's GENERATE_ARTICLE(1) at
// SpecialNStart's), and the game keeps it in the hand until the owner lets it go (the bow's arrow on the bow in sp_link_n_charge until the
// MSC's shoot after B is let go, 305 .. 350; Aura Sphere's ball at Lucario's hands through its charge, sp_lucario_n_full_miss). The simple
// weapon stands at the owner's spawn point meanwhile, with no box, no flight and no life taken; the owner leaving the special (a common
// status: the charge stored or cancelled, a hit) takes it away (claim sm4sh.weapon.held-charge). The held shot's growth with the charge,
// and the box Aura Sphere's ball has in the hand, are not modelled (divergence sm4sh.weapon.held-charge).
static Entity *held_of(World *w, const Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || !sm4sh_wext(e)->held || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->article == article) return e;
    }
    return NULL;
}

// Shadow Ball in SpecialNStart (its status 0): the hand's path from Mewtwo, by his motion frame 0 .. 16 (sp_mewtwo_n_fire_hit 372 .. 388, the ball's
// record; the hand's joint is not followed); claim sm4sh.mewtwo.shadowball
static const f32 kSballStart[17][2] = {
    { 0.71F, 9.32F }, { 1.31F, 9.73F }, { 1.75F, 10.12F }, { 1.8F, 10.41F }, { 1.36F, 10.57F }, { 0.46F, 10.66F }, { -0.68F, 10.68F }, { -1.88F, 10.67F },
    { -2.97F, 10.65F }, { -3.77F, 10.6F }, { -4.33F, 10.51F }, { -4.82F, 10.36F }, { -5.26F, 10.15F }, { -5.64F, 9.94F }, { -5.97F, 9.71F }, { -6.22F, 9.51F },
    { -6.39F, 9.36F },
};

static void held_place(Entity *e, const Entity *o, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->lr = (s8)o->posture.facing;
    e->posture.facing = x->lr;
    const bool at_hold = x->held && d->hold_x != 0.0F;
    f32 hx = at_hold ? d->hold_x : d->spawn_x, hy = at_hold ? d->hold_y : d->spawn_y;
    if (at_hold && d->sball && x->status == 0) {
        s32 f = (s32)sm4sh_cext(o)->frame;
        f = f < 0 ? 0 : f > 16 ? 16 : f;
        hx = kSballStart[f][0], hy = kSballStart[f][1];
    }
    e->posture.pos = v3(o->posture.pos.x + hx * (f32)x->lr, o->posture.pos.y + hy, o->posture.pos.z);
}

// Mewtwo's Shadow Ball (Sm4shWeaponDef.sball; claim sm4sh.mewtwo.shadowball). Its charge is the ticks of the hold (his 0x157) plus 5, over the full
// charge (group 12 column 0, 120): the ball's MSC reads them as its ints 7 and 0xB at the release (sp_mewtwo_n_fire_miss 423: 14 / 120 after 9 ticks of
// the hold, 409 .. 417), its speed 1.6 + 0.7 x that and its boxes the blend of its flight script's two by it (ATK_LERP(0, 1), AttackModule 0x2730:
// _fire_hit's 5.5 at 16 / 120). Its flight (the ball's kinetic type 5, the game's code) weaves about the straight line: each turn of 10 ticks a step d
// is drawn, the move off the line 4d on the turn's first tick and one d less on each after (4d .. -5d); d's way is up and 45 degrees either side
// on the first turn, then the last way turned 180 and 45 either side (the recordings' 17 turns: 136 .. 200 degrees), its size 0.28 at a full charge and
// 0.28 x the root of the speed under it (0.3635 at 1.6817, 0.3649 at 1.6933: fitted; the game's draw is its own, here the sim's)
static f32 sball_charge(const Sm4shWeaponDef *d, const Sm4shWeaponExt *x)
{
    f32 c = d->sball_full > 0.0F ? (x->ifloat[0] + 5.0F) / d->sball_full : 1.0F;   // (ifloat 0: the ticks it saw its owner in the hold)
    return c > 1.0F ? 1.0F : c;
}

static void sball_turn(World *w, Entity *e, Sm4shWeaponExt *x)
{
    const f32 deg = (f32)rng_gameplay(w, entity_index(w, e), "sball_weave", 901u) * 0.1F - 45.0F;   // (-45 .. 45 in tenths)
    x->ifloat[3] = x->ifloat[3] + 180.0F + deg;
    if (x->ifloat[3] >= 360.0F) x->ifloat[3] -= 360.0F;
    f32 sn, cs;
    sm4sh_sincos(x->ifloat[3] * 0.0174532925F, &sn, &cs);
    x->ifloat[4] = cs * x->ifloat[2] * (f32)x->lr, x->ifloat[5] = sn * x->ifloat[2];   // (the step d, facing-signed ahead)
    x->ifloat[6] = 4.0F;   // (the next tick's move off the line, in steps)
}

static void sball_release(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const f32 c = sball_charge(d, x);
    const f32 v = d->speed + d->charge_speed * c;
    x->speed[0] = v * (f32)x->lr, x->speed[1] = 0.0F;
    x->ifloat[1] = x->speed[0];   // (the line's speed)
    x->ifloat[10] = c;            // (its instance float 0xA: the sound script's charge, sm4sh_acmd_cond.c)
    x->ifloat[2] = c >= 1.0F ? 0.28F : 0.28F * sm_sqrtf(v);
    x->ifloat[3] = 270.0F;        // (so the first turn's way is 90 .. 45 either side)
    sball_turn(w, e, x);
    x->status = 2;
    x->iint[3] = x->iint[4] = d->life + 1;   // (its update on the release's tick takes one: the probe reads the life, 80, on it)
    e->art.life = (f32)d->life;
    motion_start_ex(w, e, 2, false);   // (its flight motion: the box script, its effect script's 0x03330001, its sound script's fire)
    sm4sh_arts_lerp(e, c);
    x->ifloat[7] = 1.0F;   // (its flight's sound script starts on its first flight tick: the fire 0x0BFC0049 at 406 after the release at 405, sp_mewtwo_n_fire_hit)
    x->ifloat[8] = c, x->ifloat[9] = 1.0F;   // (and its owner's push back after his move this tick: sball_kick)
}

// Its owner is pushed back on the ground: the stop energy at 0.2 .. 1.4 by the charge (his vl group 12 columns 1 / 2), braked by his ground friction under a
// full charge and twice it at one (sp_mewtwo_n_fire_hit 405: -0.36 at 16 / 120, then 0.04 a tick; _full_hit 565: -1.4, then 0.08 a tick; the cut between is
// assumed at the full charge, two recordings); not in the air (unrecorded). The game sets it after his move on the release's tick (the record shows it, he
// moves by it from the next): here in the ball's update of that tick, which runs after its owner's
static void sball_kick(World *w, Entity *e, const Sm4shWeaponDef *d, f32 c)
{
    Entity *o = article_owner(w, e);
    if (!o || o->situation != SM_GROUND || d->sball_kick1 <= 0.0F) return;
    const f32 fr = sm4sh_fp(w, o, SM4SH_FP_GROUND_FRICTION);
    sm4sh_energy_reset(w, o, S4_KE_STOP, 0, -(d->sball_kick0 + (d->sball_kick1 - d->sball_kick0) * c) * (f32)o->posture.facing, 0.0F);
    sm4sh_energy_enable(o, S4_KE_STOP, true);
    sm4sh_ext(o)->en[S4_KE_STOP].brake[0] = c < 1.0F ? fr : 2.0F * fr;
}

// the flight's move this tick: the line's speed and the weave (sball_release)
static void sball_weave(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (x->ifloat[7] > 0.0F) x->ifloat[7] = 0.0F, wsound_start(w, e, d, 2, 1.0F);
    if (x->ifloat[6] < -5.0F) sball_turn(w, e, x);
    x->speed[0] = x->ifloat[1] + x->ifloat[4] * x->ifloat[6];
    x->speed[1] = x->ifloat[5] * x->ifloat[6];
    x->ifloat[6] -= 1.0F;
}

bool sm4sh_weapon_release_held(World *w, Entity *owner, s32 article)
{
    Entity *e = held_of(w, owner, article);
    if (!e) return false;
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->held = 0;
    held_place(e, owner, d);
    e->posture.pos_prev = e->posture.pos;
    const f32 charge = d->charge_status ? (x->ifloat[0] > 1.0F ? x->ifloat[0] : 1.0F) : 0.0F;   // (the ticks of the charge it was held through, at least 1: held_charge)
    x->speed[0] = (d->speed + d->charge_speed * charge) * (f32)x->lr;
    if (d->hi_flag && !sm4sh_work_flag(w, owner, d->hi_flag)) {   // (the shot aimed up: its parameters' columns 4 / 5 are its speed, Pit's the same as 1 / 2)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + d->hi_x * (f32)x->lr, owner->posture.pos.y + d->hi_y, owner->posture.pos.z);
        x->speed[1] = x->speed[0] * (f32)x->lr;
        x->speed[0] = 0.0F;
    }
    const s32 life = d->life + (s32)(d->charge_life * charge);
    x->iint[3] = x->iint[4] = life;
    e->art.life = (f32)life;
    x->move = sm4sh_cext(owner)->motion;   // (the shot's staleness is the release's move)
    x->instance = sm4sh_cext(owner)->attack_instance;
    motion_start_ex(w, e, 0, false);   // (its sound script began when it was made: it runs from that tick, though its unk_5FC8FA49 plays nothing, claim sm4sh.weapon.sound-op)
    if (d->hold_x != 0.0F && !d->sball) wsound_start(w, e, d, 0, 1.0F);   // (Pit's arrow: its sound begins on the release, see the making above)
    // its power by the charge (the arrow's MSC sets AttackModule's power of box 0 from its parameters: its script's box says 1; sp_pit_look 319
    // 3.29 at a tap, sp_pit_n_hold 4.73 after 16 ticks of the charge, sp_pitb_look 4.3125; claim sm4sh.pit.arrow-charge)
    if (d->charge_status) x->status = 1;   // (the probe's state: 0 held, 1 flying)
    if (d->charge_status)
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = d->charge_power0 + d->charge_power * charge;
    if (d->sball) sball_release(w, e, d);
    x->created = 1;   // (its first frame is this one: it flies from its next update)
    return true;
}

// The owner's status changed: a held shot goes as the owner enters its release status, and is taken away when the owner is back in a common one.
static void held_owner_status(World *w, Entity *owner, s32 to)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || !sm4sh_wext(e)->held || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (!d) continue;
        if (d->sball && to == 0x157 && sm4sh_wext(e)->status == 0) {   // (the hold: the ball's status 1, its motion 1, whose effect script asks 0x03330002)
            sm4sh_wext(e)->status = 1;
            motion_start_ex(w, e, 1, false);
        }
        if (d->release_status > 0 && to == d->release_status) sm4sh_weapon_release_held(w, owner, d->article);
        else if (to < 0x152) sm4sh_wext(e)->removed = 1;
    }
}

// Kirby's copy statuses (his neutral special's past its first, a copy held) make the copied fighter's articles: the copy's MSC asks for that
// fighter's article numbers and the game makes that fighter's weapon kinds (sp_kirby_copy_link_b3 530: Link's arrow, kind 8; _pikachu_b3 548:
// Thunder Jolt, kind 21; _koopa_b3 552: Fire Breath, kind 95; _ness_b3 546 `20: 2710 0`, PK Flash). Kirby can copy only a fighter in the match:
// its character is loaded, and the weapon is that character's (its definition and parameters), owned by Kirby (claim sm4sh.kirby.copy-articles).
s32 sm4sh_kirby_copy_chr(const World *w, const Entity *owner)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    const Sm4shExt *ox = sm4sh_cext(owner);
    if (strcmp(ch->base.name, "kirby") || ox->mw.special != 0 || ox->status <= ch->msc_first) return -1;
    if (!sm4sh_work_flag((World *)w, (Entity *)owner, 0x2000009Au)) return -1;
    const s32 kind = sm4sh_work_int((World *)w, (Entity *)owner, 0x100000A4u);
    const MatchAssets *a = world_assets(w);
    for (u32 i = 0; i < a->nchars; i++) {
        const CharData *cd = a->chars[i];
        if (cd && cd->game == SM_GAME_SM4SH && cd->kind == kind && strcmp(cd->name, "kirby")) return (s32)i;
    }
    return -1;
}

// A throw's shot (Fox's and Falco's bullets, aim_joint1) plays the bullet's FlyThrowB / FlyThrowHi / FlyThrowLw by the throw (claim
// sm4sh.fox.throw-laser-aim): Fox's box 9.6 at 8 back along the flight, 2 / 2 / 1.5 damage (the FX sweep's fox throw_u 412: the box 7.99 under
// the shot); Falco's 3 at 50 degrees / 4 at 90 / 2 at 50 (throw_falco_u 432: Fox launched straight up for 4.2). Else `dflt`.
static s32 throw_shot_motion(const Sm4shWeaponDef *d, s32 throw_motion, s32 dflt)
{
    const u32 want = throw_motion == S4M_THROW_B ? 0x4F4AB498u : throw_motion == S4M_THROW_HI ? 0xE2188F39u : throw_motion == S4M_THROW_LW ? 0x7C7B775Eu : 0;
    for (u32 k = 0; want && d->motion_hash && k < d->nmotions; k++)
        if (d->motion_hash[k] == want) return (s32)k;
    return dflt;
}

// A charged special's held shot made by a throw's script flies at once as a straight shot of the throw (Mewtwo's forward throw: five
// GENERATE_ARTICLE(0) at ThrowF's frames 32 .. 60, each a Shadow Ball playing ShootThrowF, 2 damage at 43 degrees; claim
// sm4sh.mewtwo.throw-f-balls). Cemu, throw_mewtwo_f 444 .. 475: each first seen 6.5 ahead of and 16.1 over Mewtwo, 9.0 a tick at 29.9 to
// 36.2 degrees (the spread not modelled: its mean; divergence sm4sh.mewtwo.throw-f-balls), life 13
static const struct {
    const char *fighter, *weapon;
    u32 motion;
    f32 speed, angle, x, y;
    s32 life;
} kThrowShots[] = {
    { "mewtwo", "shadowball", 0x23A275CDu, 9.0F, 32.5F, 6.6F, 16.1F, 13 },
};

static s32 throw_shot_of(const World *w, const Entity *owner, const Sm4shWeaponDef *d)
{
    if (sm4sh_cext(owner)->status != S4ST_THROW) return -1;
    const char *n = sm4sh_char(w, owner)->base.name;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kThrowShots); i++)
        if (!strcmp(kThrowShots[i].fighter, n) && !strcmp(kThrowShots[i].weapon, d->name)) return (s32)i;
    return -1;
}

// --- Cloud's Blade Beam wave (Sm4shWeaponDef.cwave; claim sm4sh.cloud.wave) ---
// The wave's MSC (cloud wave.mscsb, statuses 0 and 1) is not run: what it does on the recorded paths is here. Its row (instance int 5: 1 for the
// Limit's) is his motion's: SpecialN_LB 0x212 / SpecialAirN_LB 0x214 make the Limit's wave (meter_cloud_limit_n 500: motion 1, int 5 1). On
// the ground it is made on the floor 12 ahead of him and rides it; in the air 2 up, flying level. Its motion: 0 + the row on the ground, 2 +
// the row in the air (status 0); a hit puts the Limit's in status 1 where it stands, motion 4 + 1 / 6 + 1 (the wave's scripts 53 .. 55), with no
// life taken any more; the plain one is gone with its hit.
#define CW_M_LIMIT_GROUND 0x212
#define CW_M_LIMIT_AIR 0x214

static void cwave_made(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shExt *ox = sm4sh_ext(owner);
    const s32 row = ox->motion == CW_M_LIMIT_GROUND || ox->motion == CW_M_LIMIT_AIR ? 1 : 0;
    const bool air = owner->situation != SM_GROUND;
    x->iint[5] = row;
    x->iint[3] = x->iint[4] = (s32)d->cwave_life[row];
    x->speed[0] = (air ? d->cwave_vair[row] : d->cwave_vground[row]) * (f32)x->lr;
    x->speed[1] = 0.0F;
    x->situation = air ? 2 : 0;
    e->posture.pos.x = owner->posture.pos.x + (air ? d->air_spawn_x : d->spawn_x) * (f32)x->lr;
    e->posture.pos.y = owner->posture.pos.y + (air ? d->air_spawn_y : d->spawn_y);
    e->posture.pos_prev = e->posture.pos;
    motion_start(w, e, (air ? 2 : 0) + row);
}

// After its move: on the ground it keeps to the floor under it (it flies on level off the floor's end); its life; the Limit's in status 1 is gone
// with its last box (its motion 5's Remove_All_Hitboxes at frame 30: meter_cloud_limit_n 561 its last record).
static void cwave_collide(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status == 1) {
        bool any = false;
        for (u32 i = 0; i < SM_HITBOXES; i++) any |= e->hit.hb[i].state != SM_HB_OFF;
        if (!any && x->frame >= 1.0F) x->removed = 1;
        x->created = 0;
        return;
    }
    // (the air wave's height is its owner's after this tick's move, 2 over him: meter_cloud_limit_n_air 491, 31.19 over his 29.19; made in his
    // script before he moves, ours stood one tick's rise lower)
    const Entity *o = x->created && x->situation == 2 ? article_owner(w, e) : NULL;
    const Sm4shWeaponDef *od = o ? sm4sh_weapon_def(w, e) : NULL;
    if (o && od) e->posture.pos.y = e->posture.pos_prev.y = o->posture.pos.y + od->air_spawn_y;
    if (x->situation == 0) {
        f32 dd = 0.0F;
        Vec2 p = { e->posture.pos.x, e->posture.pos.y + 5.0F };
        if (env_floor_below(w, p, &dd) >= 0 && dd > -10.0F) e->posture.pos.y = p.y + dd + 0.01F;
        else x->situation = 2;
        x->hit_ground = 0;
    }
    if ((!x->created && --x->iint[4] <= 0) || x->hit_ground) x->removed = 1;   // (its first record reads the whole life: 41, meter_cloud_limit_n 495)
    x->created = 0;
}

// A hit: the Limit's wave stops where it is in status 1 (its hold-and-hit motion), the plain one is gone.
static bool cwave_hit(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->iint[5] != 1 || x->status != 0) return false;
    x->status = 1;
    x->speed[0] = x->speed[1] = 0.0F;
    for (u32 i = 0; i < SM_HITBOXES; i++) e->hit.hb[i].state = SM_HB_OFF, hitbox_clear_records(&e->hit.hb[i]);   // (the flight's boxes go with its motion)
    motion_start(w, e, (x->situation == 0 ? 4 : 6) + 1);
    sm4sh_weapon_place(w, e);   // (its new box is in the hit tick's record: meter_cloud_limit_n 532)
    return true;
}

void sm4sh_weapon_generate(World *w, Entity *owner, s32 article)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    Sm4shExt *ox = sm4sh_ext(owner);
    CharId wchr = owner->fighter.chr;   // (the weapon's character: its owner's, or the copied fighter's for Kirby's copy)
    const s32 src = sm4sh_kirby_copy_chr(w, owner);
    if (src >= 0) wchr = (CharId)src, ch = (const Sm4shChar *)world_char(w, wchr);
    s32 def = -1;
    for (u32 i = 0; i < ch->nweapons; i++)
        if (ch->weapons[i].article == article && ch->weapons[i].prop != 2) def = (s32)i;   // (an entrance weapon is made by the entrance alone)
    u32 *serial = sm4sh_weapon_serial(w);
    // (a copied article made by its own path, an item or a limb: not yet; the generic MSC weapons and simple shots only)
    if (src >= 0 && def >= 0 && (ch->weapons[def].limb || ch->weapons[def].prop || ch->weapons[def].art == S4ART_BLADE || ch->weapons[def].art == S4ART_LBOMB ||
                                 ch->weapons[def].art == S4ART_CLOUD || ch->weapons[def].art == S4ART_TURNIP || ch->weapons[def].art == S4ART_PIKMIN || ch->weapons[def].art == S4ART_SGRENADE ||
                                 sm4sh_arti_is(&ch->weapons[def]))) {
        if (sim_warn_once(w, S4_WARN_WEAPON | 0x200u | (u32)(article & 0xFF)))
            fprintf(stderr, "sm4sh: kirby's copy of %s: article %d isn't made\n", ch->base.name, article);
        return;
    }
    if (def < 0 && sm4sh_item_mecha_generate(w, owner, article)) return;   // (Bowser Jr.'s Mechakoopa: an item, sm4sh_item.c)
    if (def >= 0 && sm4sh_ride_is(&ch->weapons[def]) && src < 0) {   // (Villager's balloons and helmet: sm4sh_art_dhj.c)
        sm4sh_ride_generate(w, owner, def);
        return;
    }
    if (def < 0) {
        if (sim_warn_once(w, S4_WARN_WEAPON | (u32)(article & 0xFF)))
            fprintf(stderr, "sm4sh: %s's article %d isn't loaded\n", ch->base.name, article);
        return;
    }
    const Sm4shWeaponDef *d = &ch->weapons[def];
    if (d->art == S4ART_LEAF && art_of(w, owner, article) && sm4sh_wext(art_of(w, owner, article))->status == 0)
        return;   // (one Leaf Shield over him: the landing's SpecialLw replays the air one's script, the game makes no second, sp_rockman_lw_air 331)
    // (a new shield puts his instance flag 0x78 down, which the throw put up (0x157's script, 2710 at 480): his attacks' pres read it down again
    // with the second shield and throw it, sp_rockman_lw_attack 640 / 1020, with no native call between in the game; claim sm4sh.rockman.leaf-attack)
    if (d->art == S4ART_LEAF) sm4sh_work_flag_set(w, owner, 0x20000078u, false);
    if (d->art == S4ART_BLADE) {   // Mega Man's Metal Blade: an item, numbered as the items (no weapon id taken)
        blade_generate(w, owner, def);
        return;
    }
    if (d->art == S4ART_LBOMB) {   // Link's bomb: an item too (sm4sh_art_link.c)
        sm4sh_artl_bomb_pull(w, owner, def);
        return;
    }
    if (d->art == S4ART_JOLT) {   // Pikachu's Thunder Jolt (sm4sh_art_pika.c; Kirby's copy too, with Pikachu's definitions)
        sm4sh_artk_jolt_generate(w, owner, def, wchr);
        return;
    }
    if (d->art == S4ART_JOLTG) return;   // (the ball on a surface is the air ball's, or the generate's on the ground)
    if (d->art == S4ART_CLOUD) {   // Pikachu's Thunder cloud (sm4sh_art_pika.c)
        sm4sh_artk_cloud_generate(w, owner, def);
        return;
    }
    if (d->art == S4ART_KAMINARI) return;   // (its bolts are the cloud's)
    if (sm4sh_arti_is(d)) return;   // (the spat star and Egg Lay's egg are the captures': sm4sh_art_inhale.c)
    if (d->art == S4ART_TURNIP) {   // Peach's turnip: an item too (sm4sh_art_peach.c)
        sm4sh_artp_turnip_pull(w, owner, def);
        return;
    }
    if (d->art == S4ART_SGRENADE) return;   // (Sheik's Burst Grenade: made by her MSC's 0x2728 alone, sm4sh_art_sheik.c)
    if (d->art == S4ART_PIKMIN) {   // Olimar's Pluck (claim sm4sh.pikmin.party): the party's next colour comes out of the ground
        sm4sh_pikmin_pluck(w, owner);
        return;
    }
    if (d->art == S4ART_ELWIND && owner->situation == SM_GROUND) return;   // (a blade made on the ground touches it at once: the probe never sees it and
                                                                            // numbers the next one 1, sp_reflet_hi_one 387, 407)
    if (d->prop) {   // a prop (sm4sh_match.c kPropArticles): known to exist until removed, no weapon id of the probe's numbering
        if (article >= 0 && article < 32) ox->mw.articles |= 1u << article;
        return;
    }
    if (d->limb) {   // an anchored limb: one at a time, standing at its owner, still until the owner sets its motion
        // (its situation reads 0 on the tick a generate reaches it, made or already standing, 2 after: sp_kamui_fsmash 401,
        // sp_kamui_s_attack 380 and 390; claim sm4sh.kamui.limb-articles)
        Entity *old = limb_of(w, owner, article);
        if (old) {
            sm4sh_wext(old)->situation = 0;
            sm4sh_wext(old)->created = 1;
            return;
        }
        Entity *e = article_spawn(w, &kSm4shGame, owner, d->kind, (*serial)++, SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE);
        if (!e) return;
        memset(e->game_ext, 0, sizeof e->game_ext);
        Sm4shWeaponExt *x = sm4sh_wext(e);
        x->magic = S4_WEAPON_MAGIC;
        x->def = (u8)def;
        x->chr = owner->fighter.chr;
        x->lr = (s8)owner->posture.facing;
        x->situation = 0;
        x->status = 0;
        x->prev_status = x->next_status = -1;
        x->atk_mul = 1.0F;
        x->move = ox->motion;
        x->instance = ox->attack_instance;
        x->motion = -1;
        x->rate = 1.0F;
        e->posture.facing = x->lr;
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        e->situation = owner->situation;
        for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
        x->created = 1;
        if (article >= 0 && article < 32) ox->mw.articles |= 1u << article;
        if (d->limb == 3) {   // a joint rider: on its owner's joint from the start, in its motion 0 (state 0, motion 0: nrm_ness_usmash 600)
            x->motion = 0;   // (its place comes with its boxes', from the owner's pose in his new motion: sm4sh_weapon_place)
            x->frame = 0.0F;
            limb_script(w, e, false);
        }
        if (d->limb == 2) {   // a still limb: 1 over its owner, its motion the owner's by name, its frame the owner's since now (sp_bayonetta_fsmash_weave 404:
            e->posture.pos.y += 1.0F;   // (24.94, 1.01) by her (24.94, 0.01), motion 0 (AttackS4's hash), frame 0 by her 4; claim sm4sh.bayonetta.weave-arm)
            e->posture.pos_prev = e->posture.pos;
            const Sm4shChar *oc = sm4sh_char(w, owner);
            const u32 h = ox->motion >= 0 && (u32)ox->motion < oc->nmotions ? oc->motions[ox->motion].hash : 0;
            x->sfloat[3] = ox->frame;
            x->iint[0] = ox->motion, x->iint[1] = ox->status;
            for (u32 k = 0; h && k < d->nmotions; k++)
                if (d->motion_hash[k] == h) {
                    x->motion = (s32)k;
                    x->frame = 0.0F;
                    limb_script(w, e, false);
                }
        }
        return;
    }
    if (d->hold && !d->msc && held_of(w, owner, article)) return;
    // (one Gale Boomerang: SpecialAirS1's landing switch replays the ground motion's script from its frame, the game makes no second, sp_link_s_air 340)
    if (d->art == S4ART_BOOMERANG && art_of(w, owner, article)) return;   // (one held shot at a time: a landing that replays the start's script makes none)
    u32 id = (*serial)++;
    if (!d->msc && !d->nmotions) {   // presentation only (Fox's blaster gun): counted, known to exist until removed
        if (article >= 0 && article < 32) ox->mw.articles |= 1u << article;
        return;
    }
    Entity *e = article_spawn(w, &kSm4shGame, owner, d->kind, id, SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE);
    if (!e) {
        if (sim_warn_once(w, S4_WARN_WEAPON | 0x100u)) fprintf(stderr, "sm4sh: no entity slot for a weapon\n");
        return;
    }
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->magic = S4_WEAPON_MAGIC;
    x->def = (u8)def;
    x->chr = wchr;
    x->lr = (s8)owner->posture.facing;
    x->situation = 2;
    x->status = x->prev_status = -1;
    x->next_status = -1;
    x->atk_mul = 1.0F;
    // staleness: the move that fired it, this use of it (claim sm4sh.stale.instance)
    x->move = ox->motion;
    x->instance = ox->attack_instance;
    x->iint[3] = x->iint[4] = d->life;
    x->speed[0] = d->speed * (f32)x->lr;
    e->posture.facing = x->lr;
    e->posture.pos = e->posture.pos_prev =
        v3(owner->posture.pos.x + d->spawn_x * (f32)x->lr, owner->posture.pos.y + d->spawn_y, owner->posture.pos.z);
    // Fox's throws' lasers (claim sm4sh.fox.throw-laser-aim): the gun on his RHaveN aims them: from (-0.628, 0.907, 5.962) in the joint's frame,
    // along (0, 0.1959, 0.9806) in it, its x / y made the speed's direction (the FX sweep's fox throw_u: 86.6, 92.3, 89.6 degrees; throw_b:
    // 127.1, 139.5, 135.0; within 0.02 degrees and 0.14 of the place)
    if (d->aim_joint1 > 0 && sm4sh_cext(owner)->status == S4ST_THROW) {
        Mat43 m[SM_MAX_BONES];
        u32 nb = sm4sh_pose_world(w, owner, m);
        u32 j = (u32)(d->aim_joint1 - 1);
        if (j < nb) {
            static const f32 kOff[3] = { -0.6284F, 0.907F, 5.9619F }, kDir[3] = { 0.0F, 0.1959F, 0.9806F };
            f32 p[3], v[3];
            for (int c = 0; c < 3; c++) {
                p[c] = m[j].m[3][c] + kOff[0] * m[j].m[0][c] + kOff[1] * m[j].m[1][c] + kOff[2] * m[j].m[2][c];
                v[c] = kDir[0] * m[j].m[0][c] + kDir[1] * m[j].m[1][c] + kDir[2] * m[j].m[2][c];
            }
            f32 len = sm_sqrtf(v[0] * v[0] + v[1] * v[1]);
            if (len > 0.0F) {
                x->speed[0] = d->speed * v[0] / len;
                x->speed[1] = d->speed * v[1] / len;
                e->posture.pos = e->posture.pos_prev = v3(p[0], p[1], owner->posture.pos.z);
            }
        }
    }
    e->situation = SM_AIR;
    // a standing one (speed 0: Sheik's Vanish burst) is no shot: it stays through its hit for its box's frames (sp_sheik_hi_vanish 435 .. 438)
    if (!d->art && !d->msc && d->speed == 0.0F && !d->hold) e->art.flags |= SM_ARTF_PIERCE;
    if (d->ballistic && d->damage_mul > 0.0F) x->atk_mul = d->damage_mul;   // (Dr. Mario's Megavitamin deals 1.12 times its script's damage: claim sm4sh.mariod.capsule-damage)
    if (d->glide) {   // (the tornado: its place by the situation, its first speeds; it flies on through what it hits; claim sm4sh.mii.gale-tornado)
        e->art.flags |= SM_ARTF_PIERCE;
        bool air = owner->situation != SM_GROUND;
        x->speed[0] = d->speed * (f32)x->lr;
        x->speed[1] = d->glide_vy;
        e->posture.pos.x = owner->posture.pos.x + (air ? d->air_spawn_x : d->spawn_x) * (f32)x->lr;
        e->posture.pos.y = owner->posture.pos.y + (air ? d->air_spawn_y : d->spawn_y);
        e->posture.pos_prev = e->posture.pos;
    }
    if (d->ballistic) {   // the ball leaves at its angle (below the horizontal) from the hand: the situation picks the start (claim sm4sh.mario.fireball-flight)
        f32 sn, cs;
        sm4sh_sincos(d->angle * 0.0174532925F, &sn, &cs);
        x->speed[0] = d->speed * cs * (f32)x->lr;
        x->speed[1] = d->speed * sn;
        bool air = owner->situation != SM_GROUND;
        e->posture.pos.x = owner->posture.pos.x + (air ? d->air_spawn_x : d->spawn_x) * (f32)x->lr;
        e->posture.pos.y = owner->posture.pos.y + (air ? d->air_spawn_y : d->spawn_y);
        e->posture.pos_prev = e->posture.pos;
    }
    e->art.life = (f32)d->life;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    if (!d->msc) {   // a simple weapon (an approximate special's; sm4sh_match.c kSimpleWeapons): no MSC
        x->status = 0;
        const s32 ts = d->hold ? throw_shot_of(w, owner, d) : -1;
        if (ts >= 0) {
            f32 sn, cs;
            sm4sh_sincos(kThrowShots[ts].angle * 0.0174532925F, &sn, &cs);
            x->speed[0] = kThrowShots[ts].speed * cs * (f32)x->lr;
            x->speed[1] = kThrowShots[ts].speed * sn;
            e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + kThrowShots[ts].x * (f32)x->lr, owner->posture.pos.y + kThrowShots[ts].y, 0.0F);
            e->art.life = (f32)kThrowShots[ts].life;
            x->iint[3] = x->iint[4] = kThrowShots[ts].life;
            s32 k = 0;
            for (u32 j = 0; d->motion_hash && j < d->nmotions; j++)
                if (d->motion_hash[j] == kThrowShots[ts].motion) k = (s32)j;
            motion_start(w, e, k);
            x->created = 1;
            return;
        }
        if (d->hold) {   // a charged special's shot: held at the owner's spawn point until it is let go (held_*), no motion (no box) yet
            x->held = 1;
            x->speed[0] = 0.0F;
            x->motion = -1;
            if (d->sball) {   // (Shadow Ball: in the hand from its first tick, motion 0, no life read until its release: sp_mewtwo_n_fire_hit 372)
                held_place(e, owner, d), e->posture.pos_prev = e->posture.pos;
                x->motion = 0, x->iint[3] = x->iint[4] = 0;
            }
            // (its sound script plays from the tick it is made, as a shot's: claim sm4sh.weapon.sound-thread. Pit's and Dark Pit's arrow, drawn at the
            // bow, starts it as it is let go: the game's Transient_SE 0x4002D is on the release's tick 319, not the making's 306; sp_pit_look)
            if (d->hold_x == 0.0F) wsound_start(w, e, d, 0, 1.0F);
            x->created = 1;
            return;
        }
        if (d->cwave) {   // Cloud's Blade Beam wave (Sm4shWeaponDef.cwave; claim sm4sh.cloud.wave)
            cwave_made(w, e, owner, d);
            x->created = 1;
            return;
        }
        if (d->smash_shot) {   // (Mega Man's Charge Shot by his forward smash's charge: claim sm4sh.rockman.charge-shot)
            const f32 c = (f32)ox->smash_charge / 60.0F;
            x->speed[0] = (d->speed + d->charge_speed * c) * (f32)x->lr;
            x->size_mul = 1.0F + d->shot_scale * c;
            // (its power by the charge, in place of the smash's own 1 + 0.4 c, which a weapon doesn't take: Fox took 20.475 from a full charge
            // (10 x 1.95 x 1.05) and 13.615 from 11 ticks (10 x 1.2967 x 1.05), sp_rockman_fsmash_full_hit 490, _h20_hit 446; ours dealt 10.5 at
            // every charge, the 2026-12-30 playtest's "about 9% in ours, 15% in the game". Claim sm4sh.rockman.charge-shot-power)
            if (d->shot_pow > 0.0F) x->atk_pow = d->shot_pow + d->shot_pow_charge * c;
            const s32 life = (s32)((f32)d->life + d->charge_life * c);
            // (the probe's count is its instance int 3; the life it reads, 2 under it, on its first record: 24 / 22 at a tap, rm_fsmash_tap 398)
            x->iint[3] = life;
            x->iint[4] = life - 1;   // (its update on the making's tick takes one)
            e->art.life = (f32)life;
        }
        // (Bayonetta's shots from Bullet Climax's fire after its charge (0x15B entered from the hold 0x15A): their motion 1, 96AD85E5 (2.7 at 50
        // degrees, knockback 150 / 20, size 2), not the Bullet Arts' motion 0 (1.35, 0 degrees, 45): sp_bayonetta_n_mash 441 .., n_hold 541 ..;
        // ours fired the weak ones. A tap (0x15B straight from 0x152) fires motion 0: sp_bayonetta_n_fire 403, 1.4175. Claim sm4sh.bayonetta.climax-bullets)
        const bool climax = ox->status == 0x15B && ox->prev_status == 0x15A && !strcmp(d->name, "specialn_bullet") && !strcmp(sm4sh_char(w, owner)->base.name, "bayonetta");
        // (Corrin's Dragon Fang Shot ball by her charge, her float 0x1000007 that her shot's main sets just before the generate (kamui.mscsb script_2279:
        // her hold's float 6 over its full count, at most 1); the ball's own MSC starts motion 1 at a charge of exactly 1, else motion 0 (ryusensya.mscsb
        // script_46), whose two boxes the script's ATK_LERP blends by it. gfx_kamui_n_far 407: 1.33 a tick, the 4 % box, life 45; gfx_kamui_n_far_hold 437:
        // 2.8, the 11 % box of motion 1, life 43. Before, every ball the tapped one: the 2026-12-30 playtest's "the charged ball stays small and slow";
        // claim sm4sh.kamui.shot-charge)
        s32 m0 = 0;
        if (d->bite_charge) {
            f32 c = sm4sh_work_float(w, owner, 0x01000007u);
            c = !(c > 0.0F) ? 0.0F : c > 1.0F ? 1.0F : c;
            x->charge = c;
            x->speed[0] = (d->speed + d->charge_speed * c) * (f32)x->lr;
            const s32 life = (s32)((f32)d->life + d->charge_life * c);
            x->iint[3] = x->iint[4] = life;
            e->art.life = (f32)life;
            x->size_mul = d->ball_scale + d->ball_scale_charge * c;   // (its boxes' radius 5 x 0.45 = 2.25 tapped, 4.7 x 1.35 = 6.345 full: the probe's)
            m0 = c >= 1.0F ? 1 : 0;
        }
        motion_start(w, e, d->aim_joint1 > 0 && ox->status == S4ST_THROW ? throw_shot_motion(d, ox->motion, 0) : climax ? 1 : m0);
        x->created = 1;
        return;
    }
    sm4sh_msc_state_init(&x->msc, d->msc);
    if (d->art) {   // a ported article: no flight until its status asks for one; it starts in its owner's hand, facing nowhere (the probe's
                    // facing reads 0 until the shoot, its life the parameter's column 0 from the first tick: sp_dedede_gordo_far 380)
        x->speed[0] = x->speed[1] = 0.0F;
        // (the flowerpot and the egg read no life until their flight's main sets it, and face their owner's way while held: sp_murabito_pot_land
        // 377 .. 388, sp_yoshi_egg_back 383)
        if (d->art != S4ART_POT && d->art != S4ART_EGG)
            x->iint[3] = x->iint[4] = d->life_col >= 0 ? (s32)sm4sh_art_param(w, e, (u32)d->life_col) : 0;
        if (d->art == S4ART_BSHOOT) x->iint[3] = x->iint[4] = 16;
        if (d->art == S4ART_BLAST && d->hold_joint >= 0) x->iint[3] = x->iint[4] = 3;   // (Flare Blitz's blast: 1 after its first tick's two mains, gone at -1 on its third, sp_lizardon_s_hit 411 .. 413; fitted. Force Palm's ends by its game script)
        if (d->art == S4ART_SBURST_S) x->iint[3] = x->iint[4] = 60;   // (the Stealth Burst's blast: 60 and 58 after its first two mains, mii_g_s2_art 441; no vl column holds it: the game's code)   // (Lunar Launch's blast: the probe reads 14 on its first tick, mii_g_ahi 406; fitted: the game's code holds it)
        if (d->art == S4ART_HADOKEN) {   // Ryu's Hadoken: his strength (status int 2: W 2, M 1, S 0) is the article's instance int 8; its life is the strength's column
            x->iint[8] = ox->mw.sint[2];
            x->iint[3] = x->iint[4] = (s32)sm4sh_art_param(w, e, 3 + (u32)art_ryu_k(x));
        }
        x->kin = d->art == S4ART_SPRING ? 0x30 : 0;   // (the spring stays where it is made: no hold, no flight until its fall)
        x->stuck_vic = -1;
        if (d->art == S4ART_RUSH) x->iint[7] = 5;   // the launch's countdown its status 3 runs down (read 5 on its first tick, sp_rockman_hi 380; claim sm4sh.rockman.rush-launch)
        if (d->art == S4ART_RUSH && owner->situation != SM_GROUND) {   // made in the air: its rider stops falling on that tick (his kinetic type 0x65:
            Sm4shExt *rx = sm4sh_ext(owner);                           // gravity 0 from sp_rockman_hi_air 330, the lift next, then still to the spring)
            rx->en[S4_KE_GRAVITY].speed[1] = rx->en[S4_KE_GRAVITY].accel[1] = 0.0F;
        }
        x->gen_status = ox->status;
        x->iflag = d->init_iflags;
        if (d->art == S4ART_EGG) x->iint[8] = 20;   // the break's life (its status 1 reads instance int 8: 20 in every recording, sp_yoshi_egg_*; claim sm4sh.egg.break)
        if (d->art == S4ART_ROCKET) {   // the Lloid Rocket waits where it is made, 11.5 ahead and 7 above Villager, in the air, and stays there
            // when he falls (sp_murabito_s_tap 380: -48.5, 7.01 against -60, 0.01; s_air 392: -48.44, 17.03 against -59.94, 10.03; claim
            // sm4sh.murabito.rocket); its hit points (instance float 1: 12, column 21) are the game's code's
            x->kin = 0x30;
            x->situation = 2;
            x->rider = -1;
            x->ifloat[1] = sm4sh_art_param(w, e, 21);
            e->posture.pos = v3(owner->posture.pos.x + d->spawn_x * (f32)x->lr, owner->posture.pos.y + d->spawn_y, owner->posture.pos.z);
        } else if (d->art == S4ART_SPROUT) {   // Timber's sprout: on the floor under the plant's point (10 ahead and 5 above Villager, the test of his pre
            // line's sys 0x21 0x3F6), 0.06 over it, standing there (sp_murabito_lw_full 394: -50, 0.06 over FD's floor at 0, 0.061 from 395)
            x->kin = 0x30;
            x->situation = 0;
            Vec2 pp = { owner->posture.pos.x + d->spawn_x * (f32)x->lr, owner->posture.pos.y + 5.0F };
            f32 dd = 0.0F;
            s32 line = env_floor_below(w, pp, &dd);
            f32 fy = owner->posture.pos.y - 0.01F;
            if (line >= 0) {
                f32 hx, hy, nx, ny;
                if (art_cross(w, pp, (Vec2){ pp.x, pp.y - 20.0F }, SM_LINE_FLOOR, &hx, &hy, &nx, &ny)) fy = hy;
            }
            e->posture.pos = v3(pp.x, fy + d->spawn_y, owner->posture.pos.z);
            // (it faces +x whichever way he faces, and the tree and stump it makes with it: sp_murabito_lw_hit_l 414 .., Villager at -1, claim
            // sm4sh.murabito.tree-fall)
            x->lr = 1;
            e->posture.facing = 1;
        } else if (d->stand) {   // standing where it is made, facing the owner's way (the Phantom: 10 behind Zelda, on the ground on its first tick,
                          // sp_zelda_lw 380)
            x->situation = d->art == S4ART_RUSH && owner->situation != SM_GROUND ? 2 : 0;   // (Rush Coil made in the air falls)
            x->stand_air = owner->situation != SM_GROUND;
            x->stand_age = 0;
            art_stand_place(w, e, owner, d);
        } else if (d->art == S4ART_DEIN_S || d->art == S4ART_SBURST_S) {   // (placed by the flame that makes it: sm4sh_art_spawn_from; on the ground its first record, in the
            x->kin = 0x30;                       // air after, sp_zelda_s_dein 460 / 461)
            x->situation = 0;
        } else if (d->art == S4ART_BLAST) {
            x->kin = 0x30;
            x->situation = d->hold_joint >= 0 ? 2 : 0;   // (Force Palm's on the ground on its first record, air or ground: sp_lucario_s_air 427)
            blast_place(w, e, owner);
        } else if (!art_shot(d)) {
            if (d->art == S4ART_GORDO) x->lr = 0;
            x->situation = 0;
            art_hold_place(w, e, owner);
            if (d->art == S4ART_LEAF) leaf_place(w, e), x->situation = 2;   // (over him, off the ground: sp_rockman_lw_throw 391)
        } else {   // a shot: made at its place by the owner, facing the owner's way (sp_mewtwo_lw_miss 405: 7.814, 11.395, 0.783 from Mewtwo;
                   // in the air its own place: sp_mewtwo_lw_air 419, 13.895 up); the owner's flag may send it the other way (Dedede's
                   // second star: SpecialHiLandingL's ON_FLAG 0x21000011 before its second GENERATE_ARTICLE, sp_dedede_hi_star 470)
            x->situation = 2;
            x->shot_dir = (s8)(d->mirror_flag && sm4sh_sflag(ox, (int)(d->mirror_flag & 0xFFFFFF)) ? -1 : 1);
            bool air = owner->situation != SM_GROUND && (d->air_spawn_x != 0.0F || d->air_spawn_y != 0.0F);
            e->posture.pos = v3(owner->posture.pos.x + (air ? d->air_spawn_x : d->spawn_x) * (f32)(x->lr * x->shot_dir),
                                owner->posture.pos.y + (air ? d->air_spawn_y : d->spawn_y), d->spawn_z);
            if (d->hold_joint >= 0) art_hold_place(w, e, owner);
            if (d->art == S4ART_PKFIRE) x->stand_air = air;
            if (d->art == S4ART_DEIN || d->art == S4ART_SBURST) x->sfloat[3] = sm4sh_art_param(w, e, 5), x->speed[0] = x->sfloat[3] * (f32)x->lr;   // (0.5 on its first record, sp_zelda_s_far 426)   // (PK Fire's flight: the ground's or the air's, art_pkfire_kinetic)   // (made at the owner's joint: the water at Greninja's LHaveN, sp_gekkouga_hi 397, 402)
        }
        e->posture.pos_prev = e->posture.pos;
        e->art.life = 0.0F;
        if (sm4sh_artv_is(d)) sm4sh_artv_generate(w, e, owner, d);
    }
    // the first frame: its first status (0) set up and run, then its motion 0 and game script started (the
    // status change would clear the script's first hitbox; the probe shows it on the first tick); an article of no motions has none (the
    // seed's motion reads -1, sp_murabito_lw_full 382)
    x->motion = d->nmotions ? 0 : -1;
    if (d->aim_joint1 > 0 && ox->status == S4ST_THROW) x->motion = throw_shot_motion(d, ox->motion, x->motion);
    // (the Mii Gunner's back and up throws' Rapid Shot bullet plays FlyThrowB / FlyThrowHi: motions 1 / 2, their box at 361 / 89 degrees;
    // throw_miigunner_b 450, _u 448; its place and flight: sm4sh_art_dhj.c mii_generate; claim sm4sh.miigunner.throw-shots)
    if (d->art == S4ART_RAPIDSHOT && ox->status == S4ST_THROW) x->motion = throw_shot_motion(d, ox->motion, x->motion);
    s32 first = d->art ? d->first_status : 0;
    if (d->art == S4ART_THUNDER) {
        first = art_thunder_first(w, owner);
        x->motion = first <= 2 ? 4 * first : 0;
        if (first == 4) {   // (Thoron is made 7.405 ahead, 12.265 up and 0.2006 in front of Robin, not at the shots' place: sp_reflet_n_full 619;
                            // in the air 7.4145 ahead, 12.2696 up and 0.0884 in front, sp_reflet_n_arc 1031: the air motion's hand)
            bool air = owner->situation != SM_GROUND;
            e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + (air ? 7.4145F : 7.4055F) * (f32)x->lr,
                                                      owner->posture.pos.y + (air ? 12.2696F : 12.2546F), air ? 0.0884F : 0.2006F);
            x->stuck_off[0] = e->posture.pos.x;   // (the beam's start)
            x->stuck_off[1] = e->posture.pos.y - owner->posture.pos.y;   // (its height over Robin, which the beam keeps while it grows: art_move)
        }
    }
    if (d->art == S4ART_ELWIND) {
        first = ox->status == ch->msc_first + 10 ? 1 : 0;   // (the second gust's status, SpecialHi2: Robin's own 0x15C)
        x->motion = 4 * (first + 1);
    }
    if (d->art == S4ART_GIGAFIRE) x->motion = 4;
    if (sm4sh_artm_is(d)) first = sm4sh_artm_first(w, e, owner, d);   // (Fox's Illusion: the copy or its trail, sm4sh_art_more.c)   // (its flight's motion: status 0 goes to 1 before its first main, sm4sh_weapon_collide)
    status_change(w, e, first);
    run_main(w, e);
    motion_start(w, e, x->motion);
    x->created = 1;
    // (Wario's bike: the game's code starts its engine, Appear01, and its Special_S04 as it is made, and stops S04 two ticks later
    // (sm4sh_art_vet.c); no script or MSC call asks them: sp_wario_s_wheelie 380, 382; claim sm4sh.wario.bike-sounds)
    if (d->art == S4ART_WBIKE) sm4sh_sound_play(w, e, 0x001A0083u, 0, 0), sm4sh_sound_play(w, e, 0x001A0067u, 0, 0);
}

void sm4sh_weapon_motion_start(World *w, Entity *e, s32 motion) { motion_start(w, e, motion); }

void sm4sh_weapon_advance(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->frame += x->rate;
    x->status_frame += 1.0F;
    wsound_step(w, e, x->rate, x->frame);
    script_step(w, e, &e->scripts[0], x->rate, x->frame - x->rate);
}

// The entrance weapon (Sm4shWeaponDef.prop 2; claim sm4sh.entry.weapons): the game makes it with the entrance (the traces show it from the
// entrance's first frame to its last at the fighter's place and facing, motion EntryL / EntryR, its frame the fighter's). It has no MSC, no
// boxes and no flight: it stands, shows the fighter's entrance frame and goes with the entrance.
void sm4sh_weapon_entry(World *w, Entity *owner)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    for (u32 def = 0; ch && def < ch->nweapons; def++) {   // (each of them: Wii Fit Trainer's board and the board she kicks away)
        const Sm4shWeaponDef *d = &ch->weapons[def];
        if (d->prop != 2) continue;
        u32 *serial = sm4sh_weapon_serial(w);
        Entity *e = article_spawn(w, &kSm4shGame, owner, d->kind, (*serial)++, 0);
        if (!e) return;
        memset(e->game_ext, 0, sizeof e->game_ext);
        Sm4shWeaponExt *x = sm4sh_wext(e);
        x->magic = S4_WEAPON_MAGIC;
        x->def = (u8)def;
        x->chr = owner->fighter.chr;
        x->lr = (s8)owner->posture.facing;
        x->situation = 0;
        x->status = x->prev_status = x->next_status = -1;
        x->atk_mul = 1.0F;
        x->motion = owner->posture.facing < 0 ? 0 : 1;   // (the mtable's EntryL, EntryR: the traces' motion 0 for a left-facing fighter, 1 for a right-facing one)
        x->rate = 1.0F;
        x->frame = sm4sh_cext(owner)->frame;
        e->posture.facing = x->lr;
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        e->situation = owner->situation;
        x->created = 1;
        wsound_start(w, e, d, x->motion, 1.0F);
    }
}

static void entry_weapon_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Entity *o = article_owner(w, e);
    if (!o || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_SM4SH || sm4sh_cext(o)->status != S4ST_ENTRY) {   // (the entrance has ended)
        x->removed = 1;
        return;
    }
    x->frame = sm4sh_cext(o)->frame;
    wsound_step(w, e, 1.0F, x->frame);
}

void sm4sh_weapon_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->mitem) {   // (a match item: sm4sh_item.c)
        sm4sh_item_act(w, e);
        return;
    }
    if (x->removed) return;
    if (x->created) {
        const Sm4shWeaponDef *cd = sm4sh_weapon_def(w, e);
        if (cd && cd->art == S4ART_LBOMB) sm4sh_artl_bomb_act(w, e);   // (Link's bomb's fuse burns on through its throw's tick: sm4sh_art_link.c)
        return;
    }
    e->posture.pos_prev = e->posture.pos;
    if (x->caught) return;   // (in a Pocket its own update stops: its frame, its life and its box hold, sp_murabito_n_laser_385 402 .. 420)
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (x->held) {   // (a held shot waits in the hand: no life taken, no stage test; held_*)
        if (d && d->charge_status) x->frame += 1.0F;   // (a charged one's motion plays on: frame 0 .. 28 through sp_pit_n_charge 306 .. 334)
        return;
    }
    if (d && d->prop == 2) {
        entry_weapon_act(w, e);
        return;
    }
    if (sm4sh_ride_is(d)) {   // (Villager's balloons and helmet: sm4sh_art_dhj.c)
        sm4sh_ride_act(w, e);
        return;
    }
    if (d && d->limb) {
        limb_act(w, e);
        return;
    }
    if (d && d->art == S4ART_PIKMIN) {
        sm4sh_pikmin_act(w, e);
        return;
    }
    if (d && d->art == S4ART_BLADE) {
        blade_act(w, e);
        return;
    }
    if (d && d->art == S4ART_LBOMB) {
        sm4sh_artl_bomb_act(w, e);
        return;
    }
    if (sm4sh_artk_is(d)) {
        sm4sh_artk_act(w, e);
        return;
    }
    if (sm4sh_artr_is(d)) {
        sm4sh_artr_act(w, e);
        return;
    }
    if (sm4sh_artg_is(d)) {
        sm4sh_artg_act(w, e);
        return;
    }
    if (sm4sh_arti_is(d)) {
        sm4sh_arti_act(w, e);
        return;
    }
    if (d && d->art == S4ART_TURNIP) {
        sm4sh_artp_turnip_act(w, e);
        return;
    }
    if (d && d->art == S4ART_SGRENADE) {
        sm4sh_artsg_act(w, e);
        return;
    }
    if (d && d->art && x->fade && !--x->fade) {   // (its fade's flag goes when the count runs out, its opacity set: sm4sh_msc_sys_art.c)
        x->iflag &= ~(1u << 5);
        x->ifloat[2] = x->fade_in ? 1.0F : 0.0F;
    }
    // (Greninja's shuriken's records count on the tick its stop ends too: its pulls 8 ticks apart over a 3-tick stop at rate 6, 453, 461, 469,
    // sp_gekkouga_n_hold_hit)
    const bool stop_ends = d && d->art == S4ART_GSHURIKEN && x->stop == 1;
    if (d && (d->art || d->glide || d->cwave) && (!x->stop || stop_ends)) hitbox_tick_records(&e->hit);   // (a box's rehit rate lapses its records: the Phantom's box 0 pushes Fox again 4 ticks
                                                                  // after, sp_zelda_lw_max_near 474, 478; the tornado's 6, mii_sw_n 459, 465;
                                                                  // the Limit wave's hold 6, meter_cloud_limit_n 533 .. 557)
    if (d && d->art && x->shoot_pending == 1) return;   // let go by the owner's game script this tick: the shoot is made after the owner moved
    if (d && d->art && x->stop) x->stop--;   // a ported article in a hit's stop: its motion holds while the count is up (15 .. 1 over
                                             // sp_dedede_gordo_hit 420 .. 434, its hit status on the tick it reads 0)
    if (d && d->art == S4ART_THUNDER && x->status == 4 && x->status_frame >= (f32)(THORON_GROW - 1)) {
        // Thoron's flight (status 5) is the game's code, at the start of the beam's 13th tick: no main of the beam that tick, its box kept (the
        // motion goes on), the flight's init (its main, this tick's) moves it one step (sp_reflet_n_full 632 `18: 9 -> 5`, then life 69, 38.406)
        Hits keep = e->hit;
        status_change(w, e, 5);
        e->hit = keep;
    }
    if (d && d->msc) sm4sh_msc_slot(w, e, S4MSC_SLOT_SYSTEM);
    if (d && d->art && x->stop) return;
    // the motion: a frame counter (the bullet's motions have no animation), its game script a frame behind
    if (x->motion_changed) {
        x->motion_changed = 0;
        motion_start(w, e, x->motion);
        return;
    }
    x->frame += x->rate;
    if (d && d->art == S4ART_RCLOWN && x->motion == 0 && x->frame > 15.0F) x->frame = 15.0F;   // (Bowser Jr.'s falling car: its fall's motion holds its
                                                                                              // last frame, sp_koopajr_hi_ground 410 .. 433)
    if (d && d->art == S4ART_ROCKET && (x->motion == 4 || x->motion == 8)) {   // (the rider's wait and the flight loop: 47 then 0, sp_murabito_s_tap 472 / 473;
        f32 end = sm4sh_art_motion_end(w, e);                                // 23 then 0, s_hold 403 / 404)
        if (end > 0.0F && x->frame >= end) x->frame -= end;
    }
    if (d && d->art == S4ART_HOOP && x->status == 0) {   // (Wii Fit Trainer's hoop: its Wait loops on its 35 frames, 34 then 0: sp_wiifit_hi_hoop 438 / 439)
        f32 end = sm4sh_art_motion_end(w, e);
        if (end > 0.0F && x->frame >= end) x->frame -= end;
    }
    if (d && d->art == S4ART_LEAF) {   // (its orbit and flight loop on their animation's 45 frames: 44 then 0, sp_rockman_lw_throw 471 / 472)
        f32 end = sm4sh_art_motion_end(w, e);
        if (end > 0.0F && x->frame >= end && x->motion != 0 && x->motion != 12) x->frame -= end;
    }
    if (d && (d->art == S4ART_SPRING || d->art == S4ART_TRAMP)) {   // (its motions do not loop: the frame stays on the last one, 48 in its idle status, sp_sonic_hi_spring 430 ..;
                                                                    // the trampoline's 47 waiting, sp_pacman_hi 427 ..)
        f32 end = sm4sh_art_motion_end(w, e);
        if (end > 0.0F && x->frame > end) x->frame = end;
    }
    if (d && (d->art == S4ART_WBIKE || d->art == S4ART_SMISSILE || d->art == S4ART_HMISSILE)) {   // (Wario's bike's drive loops: 38.158 is 0.172, sp_wario_s_ground 409; the Super Missile's flight
        f32 end = d->art != S4ART_WBIKE ? 28.0F : sm4sh_art_motion_end(w, e);   // at 28, its frame 0 again at 428, sp_samus_s_ground: no model of its own loaded; the homing one's the same, sp_samus_s_homing 425)
        // (the turn's start, loop and end do not: their MSC goes on as each one's motion ends, sp_wario_s_turn 442, 486; the start's runs
        // over 12 ticks, 2.146 a tick on its 25.75 frames, claim sm4sh.wario.bike-turn)
        // (the wheelie's start and end (motions 18, 22) the same, its loop (14) loops on its 40: sp_wario_s_wheelie 425, 457; claim sm4sh.wario.bike-wheelie)
        const bool turn = d->art == S4ART_WBIKE && ((x->status >= 5 && x->status <= 7) || (x->status == 3 && x->motion != 14));
        if (turn) {
            if (end > 0.0F && x->frame > end) x->frame = end;
        } else if (end > 0.0F && x->frame >= end) x->frame -= end;
    }
    x->status_frame += 1.0F;
    wsound_step(w, e, x->rate, x->frame);
    script_step(w, e, &e->scripts[0], x->rate, x->frame - x->rate);
}

static void pocket_pull(World *w, Entity *e);
void sm4sh_weapon_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->mitem) {
        sm4sh_item_move(w, e);
        return;
    }
    if (x->removed) return;
    if (x->caught) {
        if (x->grav) grav_orbit(w, e);
        else pocket_pull(w, e);
        return;
    }
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (x->held) {   // a held shot stands at its owner's spawn point as the owner moved (held_*)
        Entity *o = article_owner(w, e);
        if (o && d) held_place(e, o, d), e->posture.pos_prev = e->posture.pos;
        else x->removed = 1;
        // held_charge: a charged shot counts its owner's ticks in the charge status, the one it leaves it on too (instance float 0). Pit's
        // SpecialNHold counts its status int 0x11000002 up each frame it runs, the frame its change is asked on included, and the int is kept
        // through the aim's turn (0x158) back into the hold: sp_pit_look 434 .. 455 and 462 .. 470 read 1 .. 31, the arrow's power 3.2 + 0.09 x 31.
        // (the weapon moves before its owner: it sees the owner's last tick, the new status's first at age 1)
        if (o && d && d->sball && sm4sh_cext(o)->status == 0x157) x->ifloat[0] += 1.0F;   // (sball_charge)
        if (o && d && d->charge_status) {
            const Sm4shExt *ox = sm4sh_cext(o);
            if (ox->status == d->charge_status || (ox->prev_status == d->charge_status && ox->status_age == 1)) x->ifloat[0] += 1.0F;
        }
        return;
    }
    if (d && d->prop == 2) return;   // an entrance weapon stands where it was made
    if (sm4sh_ride_is(d)) {   // on its owner's joint, or floating off (sm4sh_art_dhj.c)
        sm4sh_ride_move(w, e);
        return;
    }
    if (d && d->art == S4ART_PIKMIN) return;   // a Pikmin's own tick placed it
    if (d && d->art == S4ART_BLADE) {
        blade_move(w, e);
        return;
    }
    if (d && d->art == S4ART_LBOMB) {
        sm4sh_artl_bomb_move(w, e);
        return;
    }
    if (sm4sh_artk_is(d)) {
        sm4sh_artk_move(w, e);
        return;
    }
    if (sm4sh_artr_is(d)) {
        sm4sh_artr_move(w, e);
        return;
    }
    if (sm4sh_artg_is(d)) {
        sm4sh_artg_move(w, e);
        return;
    }
    if (sm4sh_arti_is(d)) {
        sm4sh_arti_move(w, e);
        return;
    }
    if (d && d->art == S4ART_TURNIP) {
        sm4sh_artp_turnip_move(w, e);
        return;
    }
    if (d && d->art == S4ART_SGRENADE) {
        sm4sh_artsg_move(w, e);
        return;
    }
    if (d && d->limb == 2) return;   // (a still limb stands where it was made)
    if (d && d->limb == 3) {   // a joint rider: on its owner's joint (the owner moved first)
        Entity *o = article_owner(w, e);
        if (o) rider_place(w, e, o);
        return;
    }
    if (d && d->limb) {   // a limb stands at its owner (the owner moved first)
        Entity *o = article_owner(w, e);
        if (o) {
            e->posture.pos = limb_anchor(w, o);
            e->posture.facing = o->posture.facing;
            x->lr = (s8)o->posture.facing;
            e->situation = o->situation;
        }
        return;
    }
    if (d && d->art && x->created && x->straight) {   // a shot stands at its place by the owner as the owner moved this tick (Mewtwo
        Entity *o = article_owner(w, e);                // falling in his air Disable: sp_mewtwo_lw_air 419, 13.895 above his traced place)
        bool air = o && o->situation != SM_GROUND && (d->air_spawn_x != 0.0F || d->air_spawn_y != 0.0F);
        if (o) e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + (air ? d->air_spawn_x : d->spawn_x) * (f32)(x->lr * x->shot_dir),
                                                          o->posture.pos.y + (air ? d->air_spawn_y : d->spawn_y), d->spawn_z);
        if (o && d->hold_joint >= 0) art_hold_place(w, e, o), e->posture.pos_prev = e->posture.pos;
        return;
    }
    if (d && d->art && x->shoot_pending == 1) {   // let go by the owner's game script this tick: the shoot is this update's whole work (no
        x->shoot_pending = 2;                       // other main run), made from where the owner stands after its move (its status 1 at its
        if (sm4sh_artl_is(d)) sm4sh_artl_shoot(w, e, d);   // place on the tick, life 59, frame 0: nrm_murabito_dash 392; Link's: the floats it flies by)
        if (sm4sh_arts_is(d)) sm4sh_arts_shoot(w, e, d);   // (Samus's Charge Shot: its charge)
        status_change(w, e, sm4sh_arts_shoot_status(e, d));   // (Greninja's shuriken: 2, or 4 at the full charge)
        if (sm4sh_artl_is(d) || sm4sh_arts_is(d) || sm4sh_artd_mii(d)) sm4sh_msc_slot(w, e, S4MSC_SLOT_CONTROL);   // (Link's: its init runs before the main, its speed set on the tick)
        sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
        if (sm4sh_artd_is(d)) sm4sh_artd_move(w, e, d);   // (Villager's slingshot shot: its place by him at the shot, sm4sh_art_dhj.c)
        return;
    }
    if (d && d->art == S4ART_LEAF && x->status == 0) {   // over him after his move, its first tick too (made as he lands: sp_rockman_lw_air 331)
        leaf_place(w, e);
        return;
    }
    if (x->created && sm4sh_artd_mii(d)) {   // (the Gunner's laser: from where he stands after his move, mii_g_an2 406; sm4sh_art_dhj.c)
        sm4sh_artd_mii_made(w, e, d);
        return;
    }
    if (x->created && d && d->glide) {   // (the tornado: from where its owner stands after its move, mii_sw_n 422: 7 ahead of 13.655)
        const Entity *o = article_owner(w, e);
        if (o) {
            bool air = o->situation != SM_GROUND;
            e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + (air ? d->air_spawn_x : d->spawn_x) * (f32)x->lr, o->posture.pos.y + (air ? d->air_spawn_y : d->spawn_y), e->posture.pos.z);
        }
        return;
    }
    if (x->created && sm4sh_artm_made_is(d)) {   // (Mega Man's Air Shooter and Hard Knuckle: by him after his move, sm4sh_art_more.c)
        sm4sh_artm_made(w, e, d);
        return;
    }
    if (x->created && d && d->art == S4ART_HYDRANT) {   // (Pac-Man's Fire Hydrant: at his place after his move, sp_pacman_lw 388, _air 400; sm4sh_art_more.c)
        const Entity *o = article_owner(w, e);
        if (o) e->posture.pos = e->posture.pos_prev = o->posture.pos;
        return;
    }
    if (x->created && d && d->art == S4ART_ESA) {   // (Pac-Man's Power Pellet: sm4sh_art_dhj.c)
        sm4sh_artd_esa_made(w, e);
        return;
    }
    if (x->created && d && d->sball && x->ifloat[9] > 0.0F) x->ifloat[9] = 0.0F, sball_kick(w, e, d, x->ifloat[8]);   // (the Shadow Ball's release: sball_kick)
    if (x->created) {   // (the seed made in the owner's motion update stands in the hand as the owner moved this tick: sp_murabito_lw_air 397, 19.34)
        if (d && d->art == S4ART_SEED) art_hold_place(w, e, article_owner(w, e)), e->posture.pos_prev = e->posture.pos;
        return;
    }
    if (d && d->art) {
        art_move(w, e, d);
        return;
    }
    if (d && d->ballistic) x->speed[1] -= d->grav, x->situation = 2;
    if (d && d->sball && !d->msc) sball_weave(w, e);
    if (d && d->glide) {
        f32 ax = (x->speed[0] < 0.0F ? -x->speed[0] : x->speed[0]) + d->glide_ax;
        if (ax > d->glide_vmax) ax = d->glide_vmax;
        x->speed[0] = (x->lr < 0 ? -ax : ax);
        if (x->situation != 0) x->speed[1] -= d->glide_ay;
    }
    e->posture.pos.x += x->speed[0];
    if (!(d && d->glide && x->situation == 0)) e->posture.pos.y += x->speed[1];   // (riding the floor its fall speed waits: mii_sw_n 429 -0.509, 483 -0.496)
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
}

// The stage touch the MSC asks about (GroundModule, sys 0x1A selector 0x2722): which kinds of line the
// flight from the last position crossed: 1 a floor, 2 a wall facing right, 4 a wall facing left, 8 a
// ceiling (claim sm4sh.weapon.touch: the bullet's mask is the walls ahead and floors and ceilings for its
// first 6 frames, anything after).
static u8 stage_touch(World *w, const Entity *e)
{
    Stage st = world_stage_view(w);
    Vec2 a = { e->posture.pos_prev.x, e->posture.pos_prev.y }, b = { e->posture.pos.x, e->posture.pos.y };
    u8 bits = 0;
    for (s32 l = 0; l < st.nlines; l++) {
        if (!stage_line_own(&st, l) && !stage_line_on(&st, l)) continue;   // a runtime piece's empty slot
        for (s32 s = 0; s < stage_line_nsegs(&st, l); s++) {
            Vec2 p = stage_line_vert(&st, l, s), q = stage_line_vert(&st, l, s + 1);
            f32 d = (b.x - a.x) * (q.y - p.y) - (b.y - a.y) * (q.x - p.x);
            if (d == 0.0F) continue;
            f32 t = ((p.x - a.x) * (q.y - p.y) - (p.y - a.y) * (q.x - p.x)) / d;
            f32 u = ((p.x - a.x) * (b.y - a.y) - (p.y - a.y) * (b.x - a.x)) / d;
            if (t < 0.0F || t > 1.0F || u < 0.0F || u > 1.0F) continue;
            u8 k = st.lines[l].kind;
            bits |= k == SM_LINE_FLOOR ? 1 : k == SM_LINE_RWALL ? 2 : k == SM_LINE_LWALL ? 4 : 8;
        }
    }
    return bits;
}

u8 sm4sh_weapon_stage_touch(World *w, const Entity *e) { return stage_touch(w, e); }

// The floor the ball's lowest point (its radius under the centre) crossed this tick: the height of the line there.
static bool floor_under(World *w, const Entity *e, f32 radius, f32 *y_out)
{
    Stage st = world_stage_view(w);
    // (touching counts: a ball that lands exactly on the floor plus its radius's 0.01 bounces on that tick, sp_mario_n_air 468)
    Vec2 a = { e->posture.pos_prev.x, e->posture.pos_prev.y - radius }, b = { e->posture.pos.x, e->posture.pos.y - radius };
    for (s32 l = 0; l < st.nlines; l++) {
        if (!stage_line_own(&st, l) && !stage_line_on(&st, l)) continue;
        if (st.lines[l].kind != SM_LINE_FLOOR) continue;
        if (b.y > a.y) continue;   // (rising: the tick after a bounce starts on the line)
        for (s32 s = 0; s < stage_line_nsegs(&st, l); s++) {
            Vec2 p = stage_line_vert(&st, l, s), q = stage_line_vert(&st, l, s + 1);
            f32 d = (b.x - a.x) * (q.y - p.y) - (b.y - a.y) * (q.x - p.x);
            if (d == 0.0F) continue;
            f32 t = ((p.x - a.x) * (q.y - p.y) - (p.y - a.y) * (q.x - p.x)) / d;
            f32 u = ((p.x - a.x) * (b.y - a.y) - (p.y - a.y) * (b.x - a.x)) / d;
            if (t < 0.0F || t > 1.0001F || u < 0.0F || u > 1.0F) continue;
            *y_out = a.y + (b.y - a.y) * t;
            return true;
        }
    }
    return false;
}

void sm4sh_weapon_collide(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->mitem) {
        sm4sh_item_collide(w, e);
        return;
    }
    if (x->removed) return;
    if (x->caught) return;
    if (x->held) {   // a held shot: no life taken, no stage touch (held_*)
        x->created = 0;
        return;
    }
    {   // (Force Palm's blast where Lucario is once his tick is done: his landing's place, sp_lucario_s_air 436; blast_follow)
        const Sm4shWeaponDef *bd = sm4sh_weapon_def(w, e);
        const Entity *o = bd && bd->art == S4ART_BLAST && bd->hold_joint < 0 ? article_owner(w, e) : NULL;
        if (o) blast_follow(w, e, o);
    }
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (d && d->prop == 2) {   // an entrance weapon: no stage touch
        x->created = 0;
        return;
    }
    if (sm4sh_ride_is(d)) {   // Villager's balloons and helmet: no stage touch, on their owner's joint (sm4sh_art_dhj.c)
        sm4sh_ride_collide(w, e);
        return;
    }
    if (d && d->art == S4ART_BLADE) {   // the Metal Blade: its floor is its flight's (blade_move)
        x->created = 0;
        return;
    }
    if (sm4sh_artk_is(d)) {   // Pikachu's cloud and bolts: their floor is the bolt's move (sm4sh_art_pika.c)
        sm4sh_artk_collide(w, e);
        return;
    }
    if (sm4sh_artr_is(d)) {   // Robin's thrown tome or sword: its floor is its move's (sm4sh_art_robin.c)
        sm4sh_artr_collide(w, e);
        return;
    }
    if (sm4sh_artg_is(d)) {   // R.O.B.'s Gyro: its floor is its move's (sm4sh_art_gyro.c)
        sm4sh_artg_collide(w, e);
        return;
    }
    if (sm4sh_arti_is(d)) {   // the spat star, Egg Lay's egg: no touch of their own (their fighter's: sm4sh_art_inhale.c)
        sm4sh_arti_collide(w, e);
        return;
    }
    if (d && d->art == S4ART_LBOMB) {   // Link's bomb: its touches and its blast (sm4sh_art_link.c)
        sm4sh_artl_bomb_collide(w, e);
        x->created = 0;
        return;
    }
    if (d && d->art == S4ART_TURNIP) {   // Peach's turnip: its floor (sm4sh_art_peach.c)
        sm4sh_artp_turnip_collide(w, e);
        x->created = 0;
        return;
    }
    if (d && d->art == S4ART_SGRENADE) {   // Sheik's Burst Grenade: its floor and its pull (sm4sh_art_sheik.c)
        sm4sh_artsg_collide(w, e);
        return;
    }
    if (d && d->art == S4ART_PIKMIN) {   // a Pikmin: no stage touch of the weapon's; it goes with its owner
        if (!article_owner(w, e)) x->removed = 1;
        x->created = 0;
        return;
    }
    if (d && d->limb) {   // a limb: no stage touch; it goes with its owner
        if (!article_owner(w, e)) x->removed = 1;
        x->created = 0;
        return;
    }
    x->hit_ground = stage_touch(w, e);
    if (d && d->resident) {   // the duck: stands where it is
        x->created = 0;
        return;
    }
    if (d && d->glide && !d->msc) {   // the tornado: its ground point on a floor puts it on the floor, where it rides; a wall ends it
        f32 fy;
        bool on;
        if (x->situation == 0) {   // riding: a floor still under its ground point (probed 1 down), else it glides off the floor's end (mii_sw_n 482)
            const Vec3 pp = e->posture.pos_prev, p = e->posture.pos;
            e->posture.pos_prev = v3(p.x, p.y + 0.5F, p.z), e->posture.pos.y = p.y - 1.0F;
            on = floor_under(w, e, d->floor_r + 0.01F, &fy);
            e->posture.pos_prev = pp, e->posture.pos = p;
        } else on = x->speed[1] <= 0.0F && floor_under(w, e, d->floor_r + 0.01F, &fy);
        if (on) {
            e->posture.pos.y = fy + d->floor_r + 0.01F;
            x->situation = 0;
            x->hit_ground &= (u8)~1u;
        } else {
            if (x->situation == 0) e->posture.pos.y += 0.01F;   // (off the floor's end it stands 0.01 higher on that tick: mii_sw_n 481 3.51, 482 3.52)
            x->situation = 2;
        }
        if (--x->iint[4] <= 0 || x->hit_ground) x->removed = 1;
        x->created = 0;
        return;
    }
    if (d && d->ballistic && !d->msc) {   // a ball: the floor under it throws it up again, anything else it hits ends it (claim sm4sh.mario.fireball-flight)
        f32 fy;
        if (floor_under(w, e, d->floor_r + 0.01F, &fy)) {
            e->posture.pos.y = fy + d->floor_r + 0.01F;
            f32 vb = -x->speed[1] * d->bounce_k;
            x->speed[1] = vb < d->bounce ? d->bounce : vb > d->bounce_max ? d->bounce_max : vb;
            x->situation = 0;   // (the probe's ground flag is up on the tick of the bounce)
            x->hit_ground &= (u8)~1u;
        }
        if (--x->iint[4] <= 0 || x->hit_ground) x->removed = 1;
        x->created = 0;
        return;
    }
    if (d && d->cwave) {   // Cloud's wave: its floor, its life, its end (cwave_*)
        cwave_collide(w, e);
        return;
    }
    if (d && !d->msc) {   // a simple weapon: its life, the stage
        if (--x->iint[4] <= 0 || x->hit_ground) x->removed = 1;
        // (Pit's arrow is gone past the blast zone: shot up, its last record 179.24 over FD's floor, sp_pit_look 504; the other simple weapons are not checked)
        if ((d->charge_status || d->sball) && sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;   // (the Shadow Ball the same: sp_mewtwo_n_full_miss2 659, past -240)
        x->created = 0;
        return;
    }
    // (shot inside its owner's call this tick, its init and main run there: no update of its own after it, a whole one on the next tick, which reads
    // the life the shoot set: Greninja's shuriken, sp_gekkouga_n_tap 399 / 400)
    if (d && d->art && x->shoot_pending == 4) x->shoot_pending = 0;
    if (d && d->art && x->shoot_pending == 3) {
        x->shoot_pending = 4;
        x->created = 0;
        return;
    }
    if (d && d->art && x->shoot_pending == 2) {
        if (sm4sh_artl_is(d)) sm4sh_artl_shoot_place(w, e, d);   // (Link's boomerang: from where its owner's landing put him)
        x->shoot_pending = 0;
        x->created = 0;
        return;
    }
    if (d && d->art) {
        art_contact(w, e, d);
        if (x->hit_pending && !x->stop) {   // the stop over: the hit's status (the Gordo's hop, 8: sp_dedede_gordo_hit 435, after the move)
            x->hit_pending = 0;
            if (d->art == S4ART_HADOKEN) x->removed = 1;
            if (d->hit_status >= 0) status_change(w, e, d->hit_status);
        }
    }
    if (d && d->art == S4ART_GIGAFIRE && x->status == 0) {   // made in status 0, Arcfire flies in 1 from its first main (the probe's first record
        Hits keep = e->hit;                                   // shows status 1, life 34 of 35 and the flight's box, sp_reflet_s_tap 396)
        status_change(w, e, 1);
        e->hit = keep;
    }
    if (d && d->art == S4ART_ELWIND && x->created) {   // (made by Robin's game script, the blade's one main of that tick is its generate's: life 25
        x->created = 0;                                 // of 26 on its first record, sp_reflet_hi_one 407)
        return;
    }
    bool drop2 = d && d->art && x->drop_pending && x->status == d->drop_status && x->status_frame >= 1.0F;
    run_main(w, e);
    if (d && d->art == S4ART_GIGAFIRE && x->stand_air && x->status == 4) x->unlisted = 1;   // (a hit's pillar in the air: its end not listed, art_move)
    if (sm4sh_arts_is(d)) sm4sh_arts_after_main(w, e, d);   // (Samus's bomb's explosion: sm4sh_art_samus.c)
    if (sm4sh_artv_is(d)) sm4sh_artv_after_main(w, e, d);   // (Wario's bike's rider in the wheelie: sm4sh_art_vet.c)
    if (sm4sh_artd_is(d)) sm4sh_artd_after_main(w, e, d);   // (Duck Hunt's can: the floor under its throw's place, sm4sh_art_dhj.c)
    if (drop2 && !x->removed) {   // the drop's second tick, after its own exec: thrown, the hitter's (the probe's owner: the hitter's port)
        x->drop_pending = 0;
        Entity *to = x->drop_to >= 0 && x->drop_to < w->nentities ? &w->entities[x->drop_to] : NULL;
        if (to && to->kind == SM_KIND_FIGHTER) e->art.credit = x->drop_to;
        x->atk_mul = d->drop_dmg_mul;
        status_change(w, e, d->drop_status2);
        x->main_stopped = 1;   // (its main reads a stop: no life taken, sp_dedede_gordo_cut 384)
        sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
        x->main_stopped = 0;
    }
    x->created = 0;
}

// --- hitboxes ----------------------------------------------------------------------------------------------

static u32 pw(const u32 *a, u32 n, u32 k) { return 2 + k < n ? a[2 + k] : 0; }
static s32 pi_(const u32 *a, u32 n, u32 k) { return (s32)pw(a, n, k); }
static f32 pf(const u32 *a, u32 n, u32 k)
{
    u32 v = pw(a, n, k);
    f32 f;
    memcpy(&f, &v, sizeof f);
    return f;
}

enum { OP_HITBOX = 0xB738EABDu, OP_SPECIAL_HITBOX = 0x14FCC7E4u, OP_EXTENDED_HITBOX = 0x2988D50Fu,
       OP_EXTENDED_SPECIAL_HITBOX = 0x7075DC5Au, OP_REMOVE_ALL_HITBOXES = 0x9245E1A8u, OP_CHANGE_DAMAGE = 0xDFA4517Au, OP_CHANGE_SIZE = 0x684264C9u,
       OP_ATTACK_FP_ATKW = 0x7640AEEBu };   // (an item's box, Special_Hitbox's arguments with the damage an int code the item's code replaces: Peach's turnip)

// The hitbox commands as on a fighter (sm4sh_hit.c op_hitbox), on the weapon's top node.
static f32 hf(const World *w, const Entity *e, u32 marker, u32 slot, f32 v) { return sm4sh_move_arg(w, e, marker, slot, v); }
static s32 hi(const World *w, const Entity *e, u32 marker, u32 slot, s32 v) { return (s32)sm4sh_move_arg(w, e, marker, slot, (f32)v); }

static void weapon_hitbox(const World *w, Entity *e, u32 opcode, const u32 *a, u32 n)
{
    const u32 mk = n > 1 ? a[1] : SM4SH_NO_TARGET;   // (the command's source position: lab mode's name for its arguments, sm4sh_tune.c)
    Sm4shWeaponExt *x = sm4sh_wext(e);
    u32 id = pw(a, n, 0);
    if (id >= SM_HITBOXES) return;
    Hitbox *hb = &e->hit.hb[id];
    const Sm4shWeaponDef *wd = sm4sh_weapon_def(w, e);
    HitRecord keep[SM_HIT_RECORDS];
    memcpy(keep, hb->rec, sizeof keep);
    hitbox_activate(&e->hit, id, (u8)pw(a, n, 1));
    // (the Lloid Rocket's boxes are one attack through its statuses: the explosion does not hit the one its flight hit, sp_murabito_s_hit 461 / 462)
    // (and Link's Gale Boomerang's: its return's wind does not push again the one its throw's wind pushed, sp_link_s_miss 372 / 373)
    if (wd && (wd->art == S4ART_ROCKET || wd->art == S4ART_BOOMERANG)) memcpy(hb->rec, keep, sizeof keep);
    x->hb_joint[id] = (s16)pi_(a, n, 2);
    hb->bone = S4_BONE_TOP;
    hb->damage = hf(w, e, mk, 0, pf(a, n, 3));
    hb->angle = (s16)hi(w, e, mk, 1, pi_(a, n, 4));
    hb->kbg = (f32)hi(w, e, mk, 2, pi_(a, n, 5));
    hb->wkb = (f32)hi(w, e, mk, 3, pi_(a, n, 6));
    hb->bkb = (f32)hi(w, e, mk, 4, pi_(a, n, 7));
    hb->radius = hf(w, e, mk, 5, pf(a, n, 8));
    hb->offset = v3(hf(w, e, mk, 6, pf(a, n, 9)), hf(w, e, mk, 7, pf(a, n, 10)), hf(w, e, mk, 8, pf(a, n, 11)));
    hb->element = (u8)pi_(a, n, 12);
    hb->trip = hf(w, e, mk, 9, pf(a, n, 13));
    hb->hitlag_mul = hf(w, e, mk, 10, pf(a, n, 14));
    hb->sdi_mul = hf(w, e, mk, 11, pf(a, n, 15));
    hb->shield_damage = (f32)hi(w, e, mk, 12, pi_(a, n, 18));
    // its hit sound, as a fighter's box (arguments 19, 20: level, kind): left 0, every weapon's hit played punch_hit_s (Toon Link's
    // arrow, level 1 kind 3, plays sword_hit_m in the game: snd_toonlink_bow_hold 486, sp_toonlink_n_charge 382; Pit's arrow, type 3,
    // sword_hit_s on Fox: sp_pit_n_charge 357; claims sm4sh.audio.weapon-hit-sound, sm4sh.audio.hit-se)
    sm4sh_sound_hitbox(hb, pi_(a, n, 19), pi_(a, n, 20));
    s32 sit = pi_(a, n, 21);
    hb->flags = 0;
    if (sit & 1) hb->flags |= SM_HBF_GROUND;
    if (sit & 2) hb->flags |= SM_HBF_AIR;
    if (pi_(a, n, 16)) hb->flags |= SM_HBF_CLANK | SM_HBF_REBOUND;
    u32 np = n > 2 ? n - 2 : 0;
    hb->shape = SM_SHAPE_SPHERE;
    hb->offset2 = hb->offset;
    if (opcode == OP_EXTENDED_HITBOX && np >= 27) {
        hb->shape = SM_SHAPE_CAPSULE;
        hb->offset2 = v3(hf(w, e, mk, 13, pf(a, n, 24)), hf(w, e, mk, 14, pf(a, n, 25)), hf(w, e, mk, 15, pf(a, n, 26)));
    } else if (opcode == OP_EXTENDED_SPECIAL_HITBOX && np >= 43) {
        hb->shape = SM_SHAPE_CAPSULE;
        hb->offset2 = v3(hf(w, e, mk, 13, pf(a, n, 40)), hf(w, e, mk, 14, pf(a, n, 41)), hf(w, e, mk, 15, pf(a, n, 42)));
    }
    if ((opcode == OP_SPECIAL_HITBOX || opcode == OP_EXTENDED_SPECIAL_HITBOX || opcode == OP_ATTACK_FP_ATKW) && np >= 40) {
        if (pi_(a, n, 29)) hb->flags |= SM_HBF_REFLECTABLE;
        if (pi_(a, n, 30)) hb->flags |= SM_HBF_ABSORBABLE;
        hb->rehit = (u8)pi_(a, n, 31);
        if (pi_(a, n, 37)) hb->flags |= SM_HBF_NO_HITLAG;
        if (pi_(a, n, 39)) hb->flags |= SM_HBF_FLINCHLESS;
    }
    // its FacingRestrict (0 on the Gordo's boxes, 3 on the flowerpot's and the egg's: the hit's side, sm4sh_damage.c apply_damage)
    sm4sh_hb_check_inherit(&e->hit, id);
    x->hb_face[id] = (u8)((opcode == OP_SPECIAL_HITBOX || opcode == OP_EXTENDED_SPECIAL_HITBOX || opcode == OP_ATTACK_FP_ATKW) && np >= 40 ? pi_(a, n, 34) : 0);
    hb->move = x->move;
    hb->instance = x->instance;
    e->art.flags = article_flags(e) | SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE;
}

bool sm4sh_weapon_script(World *w, Entity *e, u32 op, u32 opcode, const u32 *a, u32 n)
{
    if (sm4sh_cwext(e)->mitem && sm4sh_item_script(w, e, op, opcode, a, n)) return true;   // (a match item's own commands; its boxes as a weapon's)
    (void)op;
    if ((opcode == 0x23A9AC4Bu || opcode == 0x326E0EB5u) && sm4sh_artd_script(w, e, opcode, pw(a, n, 0), pw(a, n, 1))) return true;   // (sm4sh_art_dhj.c)
    s32 chk = sm4sh_hb_check_op(opcode);
    if (chk > 0) {   // (ATTACK_SET_CHECK_FRONT_LR: Mewtwo's bindball; sm4sh_hit.c)
        sm4sh_hb_check_set(&e->hit, pw(a, n, 0), chk);
        return true;
    }
    switch (opcode) {
    case 0x7172A764u: {   // Set_Frame_Duration(d): its motion at 1 / d from the next tick (the Phantom's FRAME 59 (2) and 69 (1): frames 60, 60.5 ..
        // 70, 71, sp_zelda_lw 459 .. 480)
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (!d || !d->art) return false;
        f32 v = pf(a, n, 0);
        sm4sh_wext(e)->rate = v > 0.0F ? 1.0F / v : 1.0F;
        return true;
    }
    case OP_HITBOX: case OP_SPECIAL_HITBOX: case OP_EXTENDED_HITBOX: case OP_EXTENDED_SPECIAL_HITBOX: case OP_ATTACK_FP_ATKW: {
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        weapon_hitbox(w, e, opcode, a, n);
        // (a limb's boxes are a melee move's: a shield stops them, a hit doesn't end the limb, nothing reflects them)
        if (d && d->limb) {
            e->art.flags = (article_flags(e) & ~(u32)(SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE)) | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE;
            // a counter's hit-back on a limb (Corrin's waterdragon): the damage the counter computed (sp_kamui_lw_hit: 17.64 on the item)
            Entity *o = article_owner(w, e);
            u32 id = pw(a, n, 0);
            f32 cd = o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? sm4sh_counter_damage(w, o) : -1.0F;
            if (cd > 0.0F && id < SM_HITBOXES) e->hit.hb[id].damage = cd;
        }
        return true;
    }
    case OP_REMOVE_ALL_HITBOXES:
        hitbox_clear_all(&e->hit);
        return true;
    case 0xCC26B487u: {   // ATK_LERP(a, b): Greninja's Water Shuriken's boxes blended by its charge (sm4sh_art_samus.c); the others' scripts keep both boxes
        // (and Corrin's ball's motion 0: its 4 % box and 9 % box blended by her charge, the Charge Shot's blend; a tap's ball shows the 4 % box alone,
        // gfx_kamui_n_far 407; claim sm4sh.kamui.shot-charge)
        const Sm4shWeaponDef *ld = sm4sh_weapon_def(w, e);
        if (ld && ld->bite_charge && pw(a, n, 0) == 0 && pw(a, n, 1) == 1) {
            sm4sh_arts_lerp(e, sm4sh_cwext(e)->charge);
            return true;
        }
        // (Corrin's dragonhand: the bite's 10 % box and 18 % box blended into one by her float 0x1000009, which her shot's main (kamui.mscsb
        // script_2279) sets as the bite starts; the probe lists one box: sp_kamui_n_hold 448, 10.516; claim sm4sh.kamui.bite-lerp)
        if (ld && ld->limb && ld->kind == 384 && pw(a, n, 0) == 0 && pw(a, n, 1) == 1) {
            Entity *o = article_owner(w, e);
            f32 r = o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? sm4sh_work_float(w, o, 0x01000009u) : 0.0F;
            r = !(r > 0.0F) ? 0.0F : r > 1.0F ? 1.0F : r;
            sm4sh_arts_lerp(e, r);
            return true;
        }
        return sm4sh_arts_gs_lerp(e, ld, pw(a, n, 0), pw(a, n, 1));
    }
    case 0x300A0A85u: {   // (unnamed in the command table) the flowerpot's break motion starts with it and the pot is gone on that tick: its status
        // end runs right after the motion change and the probe lists it no more (sp_murabito_pot_land 404; claim sm4sh.pot.break)
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art) sm4sh_wext(e)->removed = 1;
        return true;
    }
    case 0x3341CBFEu: {   // (unnamed) PK Flash's / PK Freeze's burst script ends with it after its box: the burst is gone (sp_ness_n_hold 435,
        // sp_lucas_n_hold 426; claim sm4sh.pk.flash-burst)
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_PKFLASH) sm4sh_wext(e)->removed = 1;
        return d && d->art == S4ART_PKFLASH;
    }
    case OP_CHANGE_SIZE: {   // Change_Hitbox_Size(id, size): the Hadoken's box shrinks from 5 to 3 two frames after it is made (sp_ryu_n_tap 334)
        u32 id = pw(a, n, 0);
        if (id < SM_HITBOXES) e->hit.hb[id].radius = pf(a, n, 1);
        return true;
    }
    case OP_CHANGE_DAMAGE: {   // Change_Hitbox_Damage(id, damage)
        u32 id = pw(a, n, 0);
        if (id < SM_HITBOXES) e->hit.hb[id].damage = pf(a, n, 1);
        return true;
    }
    default:
        return false;
    }
}

// A hitbox point on the weapon: its position plus the offset in its own frame, whose z runs backward
// along its facing (claim sm4sh.weapon.hitbox-frame: the bullet's capsule from z 0.8 to 9 trails it,
// from 0.8 behind its position to 9 behind).
// An item's x runs to the far side (Mechakoopa's walk box, x 1.5, facing right: the game's contact at z -1.5, sp_koopajr_lw 512; claim
// sm4sh.koopajr.mechakoopa-box).
static Vec3 weapon_point(const Entity *e, Vec3 off, bool z_fwd)
{
    f32 lr = (f32)sm4sh_cwext(e)->lr;
    const f32 zs = sm4sh_cwext(e)->mitem ? -1.0F : 1.0F;
    return v3(e->posture.pos.x + (z_fwd ? off.z : -off.z) * lr, e->posture.pos.y + off.y, e->posture.pos.z + zs * off.x * lr);
}

void sm4sh_weapon_place(World *w, Entity *e)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (d && d->resident) return;   // (the duck's shot box is placed by its shot: sm4sh_duck_shot)
    // (a caught weapon's boxes hold where they were: the probe's -29.19 through sp_murabito_n_laser_385 402 .. 420; Gravitational Pull's for its first
    // four ticks in orbit, then they follow it: sp_rosetta_lw_laser 402 .. 405 at -29.19, 406 on its place)
    if (sm4sh_cwext(e)->caught && (!sm4sh_cwext(e)->grav || sm4sh_cwext(e)->caught_n <= GRAV_HOLD)) return;
    if ((d && d->prop == 2) || sm4sh_ride_is(d)) return;   // an entrance weapon, Villager's balloons and helmet: no boxes
    if (d && (d->limb || (d->art && d->limb_sk.njoints))) {
        limb_place(w, e);
        return;
    }
    // the flying egg's joint turns with its flight: its box offsets turn by the speed's angle (the box 1 under it is ahead and under along
    // the throw, sp_yoshi_egg_far 394: 0.894, -0.447 at 63.4 degrees; 410: 0.026, -1.0 level; 420: -0.77, -0.64 falling; claim sm4sh.egg.box-turn)
    const Sm4shWeaponExt *wx = sm4sh_cwext(e);
    // (the Hadoken's z runs forward: its capsule trails behind it, sp_ryu_n_hit: the hit at 441, not 438; Arcthunder's blast's too: its box 1 at
    // 12 ahead and 12 up, sp_reflet_n_arc 571; PK Fire's pillar's: Lucas's boxes at 2 and 9 ahead, sp_lucas_s_pillar 422)
    bool zf = d && (d->art == S4ART_HADOKEN || d->art == S4ART_THUNDER || d->art == S4ART_PKFIRE);
    bool turn = d && d->art == S4ART_EGG && wx->kin == ART_KIN_EGG_FLY;
    turn |= d && d->z_forward;   // (Pit's arrow: its box 1.5 behind its point along the flight, level or straight up: sp_pit_look 319, 476)
    turn |= d && (d->aim_joint1 > 0 || d->art == S4ART_RAPIDSHOT) && wx->motion > 0 && d->motion_hash && (u32)wx->motion < d->nmotions && (d->motion_hash[wx->motion] == 0x4F4AB498u || d->motion_hash[wx->motion] == 0xE2188F39u || d->motion_hash[wx->motion] == 0x7C7B775Eu);   // (Fox's throws' lasers: their box 8 back along the flight, fox throw_b 410: 4.82 right, 6.38 down of the shot)
    f32 tsn = 0.0F, tcs = 1.0F;
    // (thrown straight up it keeps the throw's 90 degrees on the way down: sp_yoshi_egg_back2 394 .. 430, the box 1 ahead throughout)
    if (turn) sm4sh_sincos(sm_absf(wx->speed[0]) > 1e-4F ? sm4sh_atan2(wx->speed[1], wx->speed[0] * (f32)wx->lr) : 1.5707963F, &tsn, &tcs);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        if (wx->atk_off) continue;   // (a box that hits nothing stays where it was: Duck Hunt's clay, slow, 49.08 from 378 on, sp_duckhunt_s_miss)
        if (d && d->art == S4ART_THUNDER && i >= 2) {   // (Thunder's attack module holds two slots: the blast's script sets three boxes, the game lists
            hb->state = SM_HB_OFF;                       // 0 and 1, sp_reflet_n_arc 571; claim sm4sh.reflet.arcthunder)
            continue;
        }
        Vec3 o1 = hb->offset, o2 = hb->offset2;
        if (d && (d->art == S4ART_PKFIRE || d->art == S4ART_BLAST) && wx->size_mul > 0.0F) {   // (PK Fire's pillar shrinks: its boxes' places with its scale, 3.1 up -> 3.085 at 0.995,
            o1 = v3(o1.x * wx->size_mul, o1.y * wx->size_mul, o1.z * wx->size_mul);   // sp_ness_s_pillar 423; claim sm4sh.ness.pkfire-pillar)
            o2 = v3(o2.x * wx->size_mul, o2.y * wx->size_mul, o2.z * wx->size_mul);
        }
        if (d && d->art == S4ART_GSHURIKEN) {   // (Greninja's Water Shuriken: its boxes' x runs along its flight, at its scale: the full one's box 1, x 3, at
            const f32 k = wx->size_mul > 0.0F ? wx->size_mul : 1.0F;   // 3.6 ahead of it, sp_gekkouga_n_hold 439; claim sm4sh.gekkouga.shuriken)
            o1 = v3(o1.z * k, o1.y * k, -o1.x * k);
            o2 = v3(o2.z * k, o2.y * k, -o2.x * k);
        }
        if (d && (d->z_forward || d->art == S4ART_BLAST)) o1.z = -o1.z, o2.z = -o2.z;   // (its z runs forward: made weapon_point's -z for the turn below; a blast's too, Force Palm's 4 ahead)
        if (turn) {   // (weapon_point's forward is -z: the offset's (forward, up) turned by the angle)
            f32 u = -o1.z, v = o1.y;
            o1.z = -(u * tcs - v * tsn), o1.y = u * tsn + v * tcs;
            u = -o2.z, v = o2.y;
            o2.z = -(u * tcs - v * tsn), o2.y = u * tsn + v * tcs;
        }
        if (d && (d->glide || d->cwave)) o1.z = -o1.z, o2.z = -o2.z;   // (the tornado's boxes sit ahead of it, the other side to their offset's sign: 1.2 ahead in the
                                                          // game, mii_sw_n 422, 459; its joint is turned round; claim sm4sh.mii.gale-tornado. Cloud's wave's sit
                                                          // behind it the same way: z -6.1 is 6.1 behind, meter_cloud_limit_n 500: -40.1 against its -34)
        Vec3 p = weapon_point(e, o1, zf);
        // (Mechakoopa's walking box meets Fox where the last tick left it, unswept: no hit at 511 with the box 2.644 from his body at its own place and
        // radius 2.7, the hit at 512 at 2.641 from where 511 left it; sp_koopajr_lw, claim sm4sh.koopajr.mechakoopa-box)
        if (wx->mitem && wx->status == 12 && sm4sh_item_def(w, e) && sm4sh_item_def(w, e)->kind == 141) {
            hb->pos = hb->pos_prev = v3_sub(p, v3_sub(e->posture.pos, e->posture.pos_prev));
            hb->state = SM_HB_FIRST;
            continue;
        }
        if (sm4sh_artd_box(w, e, i, hb, p)) continue;   // (Duck Hunt's Wild Gunman's shot: sm4sh_art_dhj.c)
        if (d && d->art == S4ART_THUNDER && wx->status >= 4) {   // Thoron's beam: the box from its tail to the head (the probe's box at the tail, its
            f32 tail = wx->status != 5 ? wx->stuck_off[0]        // sweep the beam's length; the touch end's, status 6, at the tail it had)
                                       : e->posture.pos.x - sm4sh_art_param(w, e, 9) * (f32)THORON_GROW * (f32)wx->lr;
            hb->shape = SM_SHAPE_CAPSULE;
            hb->pos = v3(tail, p.y, p.z);
            hb->pos_prev = p;
            hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
            continue;
        }
        if (hb->shape == SM_SHAPE_CAPSULE) {
            hb->pos = p;
            hb->pos_prev = weapon_point(e, o2, zf);
            hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
            continue;
        }
        if (hb->state == SM_HB_NEW) {
            hb->pos = hb->pos_prev = p;
            hb->state = SM_HB_FIRST;
        } else {
            hb->pos_prev = hb->pos;
            hb->pos = p;
            hb->state = SM_HB_SWEPT;
        }
    }
}

// --- detection: reflectors ---------------------------------------------------------------------------------

static void hb_segment(const Hitbox *hb, Vec3 *a, Vec3 *b)
{
    *a = hb->state == SM_HB_FIRST && hb->shape != SM_SHAPE_CAPSULE ? hb->pos : hb->pos_prev;
    *b = hb->pos;
}

// The victim's reflector against every weapon's reflectable hitboxes (Smash 4 tests the reflector before
// the body: the probe's reflected laser never hits the reflector's hurtboxes). A reflected weapon's hitbox
// group is recorded against the victim, so the core's hurtbox pass skips it.
void sm4sh_weapon_detect_reflect(World *w, Entity *vic)
{
    if (vic->kind != SM_KIND_FIGHTER || !vic->hit.reflect.mode) return;
    const Reflector *r = &vic->hit.reflect;
    s32 vi = entity_index(w, vic);
    for (s32 ai = 0; ai < w->nentities; ai++) {
        Entity *atk = &w->entities[ai];
        if (!sm4sh_is_weapon(atk) || sm4sh_wext(atk)->removed || sm4sh_wext(atk)->atk_off || article_credit(w, ai) == vi) continue;
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            Hitbox *hb = &atk->hit.hb[i];
            if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || !(hb->flags & ((r->mode & SM_RFL_ABSORB) ? SM_HBF_ABSORBABLE : SM_HBF_REFLECTABLE))) continue;
            if (!hitbox_may_hit(hb, (s8)vi)) continue;
            Vec3 a, b;
            hb_segment(hb, &a, &b);
            if (!hit_test_capsules(a, b, hb->radius, r->pos, r->pos, r->radius)) continue;
            if (r->mode & SM_RFL_ABSORB) {   // (an absorber: PSI Magnet, Oil Panic; sm4sh_msc_sys_s4x.c)
                f32 dmg = sm4sh_stale_damage(w, atk, hb) * sm4sh_wext(atk)->atk_mul;
                if (r->max_damage > 0 && dmg > (f32)r->max_damage) continue;
                if (!article_absorb(w, atk, i, vic)) continue;
                sm4sh_wext(atk)->removed = 1;
                hitbox_record_group(&atk->hit, hb->group, (s8)vi, SM_REC_ABSORB, 0, SM_HIT_RECORDS);
                HitEvent *ev = hitlog_add(w, SM_HEV_ABSORB, (s8)ai, (s8)vi);
                if (ev) {
                    ev->hitbox = (s8)i;
                    ev->damage = dmg;
                    ev->game[S4_EV_ITEM] = (s32)atk->art.id + 1;
                }
                sm4sh_ext(vic)->mw.reflected = 1;
                break;
            }
            if (!article_reflect(w, atk, i, vic)) continue;
            hitbox_record_group(&atk->hit, hb->group, (s8)vi, SM_REC_REFLECT, 0, SM_HIT_RECORDS);
            HitEvent *ev = hitlog_add(w, SM_HEV_REFLECT, (s8)ai, (s8)vi);
            if (ev) {
                ev->hitbox = (s8)i;
                ev->game[S4_EV_ITEM] = (s32)atk->art.id + 1;   // (the trace's attacker_item)
                ev->mute = (u8)(sm4sh_wext(atk)->mitem != 0);   // (a match item's reflect leaves no event in the probe's log: pac_cherry_reflect 424)
            }
            sm4sh_ext(vic)->mw.reflected = 1;
            break;
        }
    }
}

// --- resolution ----------------------------------------------------------------------------------------------

// A reflect (the reflector's multipliers; claim sm4sh.reflect.effect): the weapon turns round, flies at
// speed x the speed multiplier, deals damage x the damage multiplier from now on, its life starts over
// (instance int 4 back to int 3), and belongs to the reflector (article_take_reflect). A hit on a fighter
// ends it (a laser isn't piercing).
void sm4sh_weapon_resolve(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->mitem) {
        sm4sh_item_resolve(w, e);
        return;
    }
    Article *ar = &e->art;
    if (ar->outcome & SM_AOUT_REFLECT) {
        x->lr = (s8)-x->lr;
        e->posture.facing = x->lr;
        x->speed[0] = -x->speed[0] * ar->speed_mul;
        x->speed[1] = x->speed[1] * ar->speed_mul;
        x->atk_mul *= ar->dmg_mul;
        x->iint[4] = x->iint[3];
        article_take_reflect(w, e);
        // the Cape's reflect shortens the new life (the S row's life column, 0.75: 22 -> 16, sp_mario_s_laser 404; claim sm4sh.mario.cape-reflect),
        // the Guardian Orbitars' too (their row's column 8, 0.7: 22 -> 15, sp_pit_lw_laser 369; claim sm4sh.pit.orbitar-reflect)
        if (ar->credit >= 0) {
            f32 lm = sm4sh_msc_s4n_reflect_life(w, &w->entities[ar->credit]);
            if (lm > 0.0F) x->iint[4] = (s32)((f32)x->iint[3] * lm);
        }
        // its hitboxes may hit anyone again (the new owner's foe included)
        for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    }
    s8 me = (s8)entity_index(w, e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (d && d->art == S4ART_PIKMIN) {
        sm4sh_pikmin_resolve(w, e);
        return;
    }
    if (sm4sh_artk_is(d)) {   // Thunder's bolt falls on through its hits (unrecorded: Tier 4, as Brawl's and Ultimate's)
        // (the Thunder Jolt is gone with its hit, out of that tick's record: sp_pikachu_n_ground 496, sp_pikachu_n_air 513)
        for (u32 i = 0; (d->art == S4ART_JOLT || d->art == S4ART_JOLTG) && i < w->hitlog.n; i++)
            if (w->hitlog.ev[i].attacker == me && w->hitlog.ev[i].kind == SM_HEV_HIT) x->removed = 1;
        ar->outcome = 0;
        return;
    }
    if (sm4sh_artr_is(d)) {   // (no box)
        ar->outcome = 0;
        return;
    }
    if (sm4sh_artg_is(d)) {   // R.O.B.'s Gyro goes on through its hits (unrecorded: Tier 4, sm4sh_art_gyro.c)
        ar->outcome = 0;
        return;
    }
    if (sm4sh_arti_is(d)) {   // the spat star flies on through its hits (its fighter's path: unrecorded, Tier 4)
        ar->outcome = 0;
        return;
    }
    if (d && d->art == S4ART_BLADE) {   // the Metal Blade goes on through its hits, unstopped (sp_rockman_n_hit 432 .. 438)
        ar->outcome = 0;
        return;
    }
    if (d && d->art == S4ART_LBOMB) {   // Link's bomb's blast stays its two ticks through its hits
        sm4sh_artl_bomb_resolve(w, e);
        ar->outcome = 0;
        return;
    }
    if (d && d->art == S4ART_TURNIP) {   // Peach's turnip: its hit's stop, then the bounce
        sm4sh_artp_turnip_resolve(w, e);
        ar->outcome = 0;
        return;
    }
    if (d && d->art == S4ART_SGRENADE) {   // Sheik's Burst Grenade goes on through its hits
        sm4sh_artsg_resolve(w, e);
        ar->outcome = 0;
        return;
    }
    if (d && d->limb) {
        // a limb's hit or shield contact stops it and its owner for the hit's hitlag (the owner's motion holds, no creep; the event's
        // hitlag_attacker reads 0: sp_kamui_fsmash 409, claim sm4sh.kamui.limb-stop)
        s32 best = 0;
        for (u32 i = 0; i < w->hitlog.n; i++) {
            const HitEvent *ev = &w->hitlog.ev[i];
            if (ev->attacker != me || ev->hitbox < 0 || (ev->kind != SM_HEV_HIT && ev->kind != SM_HEV_SHIELD)) continue;
            const Hitbox *hb = &e->hit.hb[ev->hitbox];
            s32 n = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : sm4sh_hitlag_frames(w, sm4sh_stale_damage(w, e, hb), ev->kind == SM_HEV_HIT ? hb->hitlag_mul * sm4sh_elec_mul(w, hb) : sm4sh_shield_hitlag_mul(hb->hitlag_mul));
            if (n > best) best = n;
        }
        for (u32 i = 0; i < w->hitlog.n; i++) {
            HitEvent *ev = &w->hitlog.ev[i];
            if (ev->attacker == me && (ev->kind == SM_HEV_DAMAGE || ev->kind == SM_HEV_SHIELD_RESOLVE) && ev->hitlag_attacker < 0) ev->hitlag_attacker = 0;
        }
        if (best > 0) {
            // (a still limb's hit is its owner's: she creeps through the stop as through her own hit, 1/56 of a frame a tick, the arm
            // unstopped and its frame hers: sp_bayonetta_fsmash_weave 418 .. 431; claim sm4sh.bayonetta.weave-arm)
            x->stop = d->limb == 2 ? 0 : (u8)(best > 255 ? 255 : best);
            Entity *o = article_owner(w, e);
            if (o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH) {
                sm4sh_attack_stop_plain(w, o, best);
                if (d->limb == 2 && sm4sh_ext(o)->stop_attack == best) sm4sh_ext(o)->creep = 1;
            }
        }
        ar->outcome = 0;
        return;
    }
    if (d && d->art) {   // a ported article: a hit stops it for the hit's hitlag, then its hit status (claim sm4sh.gordo.hit)
        art_resolve(w, e, me);
        ar->outcome = 0;
        return;
    }
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->attacker == me && ev->kind == SM_HEV_HIT) ar->outcome |= SM_AOUT_HIT;
    }
    if ((ar->outcome & SM_AOUT_HIT) && d && d->cwave && (x->status == 1 || cwave_hit(w, e))) ar->outcome &= ~(u32)SM_AOUT_HIT;   // (the Limit's wave stays: cwave_hit)
    if ((ar->outcome & SM_AOUT_HIT) && !(ar->flags & SM_ARTF_PIERCE)) x->removed = 1;
    if (ar->outcome & SM_AOUT_ABSORB) x->removed = 1;   // (another game's absorber: sm_xhit.h)
    ar->outcome = 0;
}

// The reflector's side: a reflect this tick puts it in its reflect status (Fox: SpecialLwHit, set by the
// native reflector callback, after every fighter's main: claim sm4sh.reflect.status), whose first main runs
// at once.
void sm4sh_weapon_reflector_resolve(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!x->mw.reflected) return;
    x->mw.reflected = 0;
    const Sm4shChar *ch = sm4sh_char(w, e);
    s32 to = ch->msc_reflect_hit;
    bool keep = false;
    if (e->hit.reflect.mode == SM_RFL_ABSORB) {   // an absorb (sm4sh_msc_sys_s4x.c): each weapon this tick, then the absorb status if any
        to = -1;
        for (u32 i = 0; i < w->hitlog.n; i++) {
            const HitEvent *ev = &w->hitlog.ev[i];
            if (ev->kind != SM_HEV_ABSORB || ev->victim != (s8)entity_index(w, e)) continue;
            s32 s = sm4sh_msc_s4x_absorbed(w, e, ev->damage);
            if (s >= 0 || (s == -2 && to < 0)) to = s;
        }
        if (to == -2) to = x->status, keep = true;   // (the main runs now and changes status itself: Oil Panic's catch)
        else if (to < 0) return;
    }
    if (sm4sh_counter_ready(w, e)) {   // a counter took the weapon (sm4sh_hit.c counter_detect_weapons)
        sm4sh_counter_enter(w, e, x->mw.counter_in, e->posture.pos.x + (f32)e->posture.facing);
        return;
    }
    if (to < 0 || !sm4sh_msc_status(w, e, x->status)) return;
    if (!keep) sm4sh_change_status(w, e, to);   // (a second absorb starts the absorb status over: s4a_lucas_magnet 437)
    for (int depth = 0; depth < 4; depth++) {
        s32 before = x->status;
        bool changed = false;
        sm4sh_status_main(w, e);
        if (x->next_status >= 0) {
            s32 s = x->next_status;
            x->next_status = -1;
            sm4sh_change_status(w, e, s);
            changed = true;
        }
        if (x->status == before && !(changed && sm4sh_msc_status(w, e, x->status))) break;
    }
}

void sm4sh_weapon_late(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->mitem) {
        sm4sh_item_late(w, e);
        return;
    }
    grav_catch(w, e);   // (Rosalina's Gravitational Pull takes it at its tick's end: below)
    e->art.life = (f32)x->iint[4];
    if (!x->removed && x->kin == ART_KIN_HOLD) {   // a standing one ends the tick at its owner's place after the owner's landing (sp_zelda_lw_air_hold
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);   // 427: Zelda's floor, not her place before the landing put her on it)
        if (d && d->stand && d->art != S4ART_RUSH) art_stand_place(w, e, article_owner(w, e), d);   // (Rush Coil stays where it was made: it falls
    }                                                                                                // below its rider in the air, sp_rockman_hi_air 331 ..)
    if (!x->removed && x->status == 0) {   // (the Leaf Shield too: over him where his landing put him, sp_rockman_lw_air 331)
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_LEAF) leaf_place(w, e);
        if (d && d->art == S4ART_HOOP) art_hold_place(w, e, article_owner(w, e));   // (Wii Fit Trainer's hoop: on her joint as her new motion shows it, sp_wiifit_hi_hoop 405, 450)
    }
    if (x->removed) {
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        Entity *o = world_entity(w, e->art.spawner);
        // a ported article's owner counts it in a work int its generate checks (Dedede's 0x10000084): back to 0 once it is gone (the
        // count reads 0 again at the next throw after the first Gordo went, sp_dedede_gordo_twice 600; claim sm4sh.gordo.count)
        if (d && d->art && d->count_int && o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH) sm4sh_work_int_set(w, o, d->count_int, 0);
        if (d && d->sound) sm4sh_sound_weapon_gone(w, e);   // (its looping sounds end with it)
        world_despawn(w, e);
    }
}

// --- anchored limbs (Sm4shWeaponDef.limb: Corrin's dragon parts) ----------------------------------------------
// What the recordings show (sp_kamui_fsmash, sp_kamui_n_*, claims sm4sh.kamui.limb-*): the article stands at its owner's position and
// facing; its motion frame starts where the owner sets it (SET_FRAME_ARTICLE 8 in the forward smash) and steps 1 a tick; its game
// script starts from its beginning at that frame (the forward smash's WAIT_REL 8 boxes come at the article's frame 16); a hit stops
// the article and its owner for the hit's hitlag, and the article's frame holds through it.

static Entity *limb_of(World *w, const Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || article_owner(w, e) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->limb && (article < 0 || d->article == article)) return e;
    }
    return NULL;
}

// Start the limb's game script for its motion at its frame (the script counts from that frame).
static void limb_script(World *w, Entity *e, bool lag)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    if (!lag) hitbox_clear_all(&e->hit);   // (a frame-behind motion keeps the boxes until its script's own Remove_All: the lance's hang, below)
    x->frame0 = x->frame;
    wsound_start(w, e, d, x->motion, 1.0F);
    if (!d || x->motion < 0 || (u32)x->motion >= d->nmotions || !d->game[x->motion]) return;
    script_start(&e->scripts[0], d->game[x->motion], 1.0F, 0.0F, false);
    if (d->limb == 3 || lag) return;   // (a joint rider's script runs a frame behind its motion, as a weapon's: the head's frame-0 box from its frame 1, nrm_ness_usmash 605)
    script_step(w, e, &e->scripts[0], 1.0F, 0.0F);
}

bool sm4sh_limb_motion_ex(World *w, Entity *owner, s32 article, s32 motion, bool lag)
{
    Entity *e = limb_of(w, owner, article);
    if (!e) return false;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->motion = motion;
    x->frame = 0.0F;
    x->created = 1;   // (the new motion shows frame 0 on this tick, whatever phase set it: sp_kamui_n_hold 402)
    x->move = sm4sh_stale_move(w, owner);   // (its hits stale as the owner's move)
    x->instance = sm4sh_ext(owner)->attack_instance;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    x->limb_lag = lag;
    limb_script(w, e, lag);
    return true;
}

// (Corrin's Dragon Lunge stab, SpecialSAttack 0x15B, sets its spear's motion from its game script and its MSC both: the spear's boxes come a frame
// behind its script, at the record's status frames 3 and 9 for WAIT_ABS 2 / 8: sp_kamui_s_stab 393, sp_kamui_s_wall_b368 377. The hang's, 0x15D
// (motion 10, whose script is Remove_All at its frame 0), the same: the stab's boxes stay through the tick it sticks and hit there, gone at its
// frame 1 (sp_kamui_s_pin 391 .. 398, the spear's stop 7 holding frame 0; sp_kamui_s_wall_b370 379 / 380); claim sm4sh.kamui.lance-stick)
// (Dragon Fang Shot's bite, 0x159, the same: the dragonhand's bite box listed from its script's WAIT_ABS 7 a frame late, hitting Fox at the
// game's tick: sp_kamui_n_tap 416, sp_kamui_n_hold 448; claim sm4sh.kamui.bite-lerp)
bool sm4sh_limb_motion(World *w, Entity *owner, s32 article, s32 motion)
{
    const s32 st = sm4sh_ext(owner)->status;
    const bool lag = (st == 0x15B || st == 0x15D || st == 0x159) && !strcmp(sm4sh_char(w, owner)->base.name, "kamui");
    return sm4sh_limb_motion_ex(w, owner, article, motion, lag);
}

// The owner set at a new place by its MSC (PostureModule set_pos): its anchored limbs stand with it at once (Corrin's hang init on her stuck
// lance: the spear's place 9.658 on the tick she is raised to it, sp_kamui_s_pin 391; claim sm4sh.kamui.lance-stick-height)
void sm4sh_limbs_follow(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || article_owner(w, e) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->limb == 1) e->posture.pos = limb_anchor(w, owner);
    }
}

bool sm4sh_limb_frame(World *w, Entity *owner, s32 article, f32 frame)
{
    Entity *e = limb_of(w, owner, article);
    if (!e) return false;
    sm4sh_wext(e)->frame = frame;
    limb_script(w, e, false);
    return true;
}

bool sm4sh_limb_remove(World *w, Entity *owner, s32 article)
{
    bool any = false;
    for (Entity *e; (e = limb_of(w, owner, article)) != NULL;) {
        Sm4shWeaponExt *x = sm4sh_wext(e);
        x->removed = 1;
        hitbox_clear_all(&e->hit);
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->article >= 0 && d->article < 32) sm4sh_ext(owner)->mw.articles &= ~(1u << d->article);
        any = true;
    }
    return any;
}

// --- joint riders (Sm4shWeaponDef.limb 3: Ness's yo-yo; claim sm4sh.ness.yoyo) --------------------------------------------------------------
// What nrm_ness_usmash and nrm_ness_dsmash show: his up and down smashes' start (AttackHi4Start 0x31, AttackLw4Start 0x2E: their MSC line 3, native
// 0x3EA) makes the string (article 4) and then the head (5), state 0, motion 0, on the tick the start begins; the attack's main (0x33 / 0x30:
// ArticleModule 0x2719 on article 5) puts the head in its state 1, motion 1 for the up smash, 2 for the down smash, whose game script holds the boxes
// on its joint 2001. The head stands on his ThrowN as his pose puts it (the trace's place and its boxes' to 0.0001), and no lower than 1.7 over
// the floor under him (the down smash's sweep along the floor: its place's y holds at 1.71 over a floor at 0.01). Both go at the smash's
// Remove_Article (frame 55 / 53) or when the smash gives way to a status that doesn't carry it on (the attack's end line, 0x2712 on 4 and 5).

#define RIDER_FLOOR_RISE 1.7F

static void rider_place(World *w, Entity *e, Entity *o)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    Mat43 om[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world(w, o, om);
    if (d && d->limb_attach >= 0 && (u32)d->limb_attach < nb) e->posture.pos = v3(om[d->limb_attach].m[3][0], om[d->limb_attach].m[3][1], om[d->limb_attach].m[3][2]);
    else e->posture.pos = o->posture.pos;
    // (held up at the floor it reads its situation 0, the ground, else 2: nrm_ness_usmash 636 .. 640, the head's last sweep along the floor)
    const f32 floor = o->situation == SM_GROUND ? o->posture.pos.y : e->posture.pos.y;
    const bool low = e->posture.pos.y <= floor + RIDER_FLOOR_RISE;
    if (low) e->posture.pos.y = floor + RIDER_FLOOR_RISE;
    sm4sh_wext(e)->situation = low ? 0 : 2;
    e->situation = low ? SM_GROUND : SM_AIR;
    // (it faces its owner's way in the up smash and the other way in the down smash, which swings it behind him first: nrm_ness_dsmash 600 .., -1
    // by Ness's 1, from its making in AttackLw4Start)
    const s32 st = sm4sh_cext(o)->status;
    const s8 lr = (s8)(o->posture.facing * (st == S4ST_ATTACK_LW4_START || st == S4ST_ATTACK_LW4_HOLD || st == S4ST_ATTACK_LW4 ? -1 : 1));
    sm4sh_wext(e)->lr = lr;
    e->posture.facing = lr;
}

static bool rider_keeps(s32 from, s32 to)
{
    if (to == S4ST_REBOUND_STOP) return true;
    if (from == S4ST_ATTACK_HI4_START) return to == S4ST_ATTACK_HI4_HOLD || to == S4ST_ATTACK_HI4;
    if (from == S4ST_ATTACK_HI4_HOLD) return to == S4ST_ATTACK_HI4;
    if (from == S4ST_ATTACK_LW4_START) return to == S4ST_ATTACK_LW4_HOLD || to == S4ST_ATTACK_LW4;
    if (from == S4ST_ATTACK_LW4_HOLD) return to == S4ST_ATTACK_LW4;
    return false;
}

static void rider_status(World *w, Entity *owner, s32 from, s32 to)
{
    if (owner->kind != SM_KIND_FIGHTER || owner->game != SM_GAME_SM4SH || sm4sh_kirby_copy_chr(w, owner) >= 0) return;
    const Sm4shChar *ch = sm4sh_char(w, owner);
    bool any = false;
    for (u32 i = 0; i < ch->nweapons; i++) any = any || ch->weapons[i].limb == 3;
    if (!any) return;
    for (s32 i = 0; i < w->nentities; i++) {   // (the ones the move doesn't carry on go first)
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || article_owner(w, e) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (!d || d->limb != 3 || rider_keeps(from, to)) continue;
        sm4sh_wext(e)->removed = 1;
        hitbox_clear_all(&e->hit);
        if (d->article >= 0 && d->article < 32) sm4sh_ext(owner)->mw.articles &= ~(1u << d->article);
    }
    if (to == S4ST_ATTACK_HI4_START || to == S4ST_ATTACK_LW4_START)
        for (u32 i = 0; i < ch->nweapons; i++)
            if (ch->weapons[i].limb == 3) sm4sh_weapon_generate(w, owner, ch->weapons[i].article);
    if (to == S4ST_ATTACK_HI4 || to == S4ST_ATTACK_LW4)
        for (u32 i = 0; i < ch->nweapons; i++) {
            const Sm4shWeaponDef *d = &ch->weapons[i];
            const s32 m = to == S4ST_ATTACK_HI4 ? d->limb_hi : d->limb_lw;
            Entity *e = d->limb == 3 && m >= 0 ? limb_of(w, owner, d->article) : NULL;
            if (!e || !sm4sh_limb_motion(w, owner, d->article, m)) continue;
            sm4sh_wext(e)->status = 1;
        }
}

// Corrin's status end scripts (her MSC's line 2 of Attack, AttackS4Start / Hold / AttackS4, AttackAir, ReboundStop ..., the scripts
// after 0x5514e of kamui.mscsb) remove the limbs unless the next status carries the move on: the forward smash's start into its hold
// or the smash, the hold into the smash, any of them into ReboundStop (0x23), and 0x10F. The interpreted specials remove their own
// (their end lines run before this); one still standing when a special gives way to a common status goes then.
void sm4sh_limb_status(World *w, Entity *owner, s32 from, s32 to)
{
    art_owner_status(w, owner, to);
    held_owner_status(w, owner, to);
    sm4sh_ride_owner_status(w, owner, to);
    // (a still limb goes when its owner starts another smash: the Wicked Weave arm of her up smash ends (its state 2) at her down smash's
    // AttackLw4Start, sp_bayonetta_smash_hi_lw 480, and is gone at 481, its motion not played out; ours ends it on the change's tick; S4P-G4)
    if (to == S4ST_ATTACK_S4_START || to == S4ST_ATTACK_HI4_START || to == S4ST_ATTACK_LW4_START)
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *e = &w->entities[i];
            if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || article_owner(w, e) != owner) continue;
            const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
            if (!d || d->limb != 2) continue;
            sm4sh_wext(e)->removed = 1;
            hitbox_clear_all(&e->hit);
            if (d->article >= 0 && d->article < 32) sm4sh_ext(owner)->mw.articles &= ~(1u << d->article);
        }
    rider_status(w, owner, from, to);
    if ((from >= 0x152 && to >= 0x152) || !limb_of(w, owner, -1)) return;
    if (to == S4ST_REBOUND_STOP || to == 0x10F) return;
    if (from == S4ST_ATTACK_S4_START && (to == S4ST_ATTACK_S4_HOLD || to == S4ST_ATTACK_S4)) return;
    if (from == S4ST_ATTACK_S4_HOLD && to == S4ST_ATTACK_S4) return;
    for (s32 i = 0; i < w->nentities; i++) {   // (a still limb lives its motion out: the Wicked Weave arm to 522 after her Wait at 486)
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || article_owner(w, e) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (!d || d->limb != 1) continue;
        sm4sh_wext(e)->removed = 1;
        hitbox_clear_all(&e->hit);
        if (d->article >= 0 && d->article < 32) sm4sh_ext(owner)->mw.articles &= ~(1u << d->article);
    }
}

static void limb_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (d && d->limb == 2) {   // a still limb: on the floor where made, its frame its owner's since then (through her hit's stop too: 418 .., 14.0178)
        Entity *o = article_owner(w, e);
        if (x->motion < 0) return;
        // (its owner hit out of the smash: it ends, held on its frame through her hitlag, and is gone on the tick after it, the motion not
        // played out: gfx_s4fx_bayonetta_weave_hit, her up smash's arm made at 607 as Fox's jab meets her, its state 2 at frame 0 to 612, gone
        // at 613 where her damage motion goes on at 612; ours played it out to 650 and its boxes hit him; S4-BAYO2)
        if (o && sm4sh_ext(o)->status >= S4ST_DAMAGE && sm4sh_ext(o)->status <= S4ST_DAMAGE_FALL) {
            if (sm4sh_cext(o)->stopped) return;
            if (x->iint[0] != -2) {   // (her first tick out of the hitlag: still there, gone on the next)
                x->iint[0] = -2;
                return;
            }
            x->removed = 1;
            hitbox_clear_all(&e->hit);
            if (d->article >= 0 && d->article < 32) sm4sh_ext(o)->mw.articles &= ~(1u << d->article);
            return;
        }
        // (its owner's frame while she plays the move it was made in, 1 a tick after: 69 at her Wait 486, 105 at 522, gone at its motion's end 523)
        // (and not through her Bullet Arts hold: her frame stops there and the limb goes on at 1 a tick, on its own clock from then on, its end
        // with it: sp_bayonetta_bat_fsmash 462 .. 550, _usmash, _dsmash; S4-BAYO2)
        const bool with = o && sm4sh_ext(o)->motion == x->iint[0] && sm4sh_ext(o)->status == x->iint[1] && !sm4sh_guns_used(o);
        const f32 f = with ? sm4sh_ext(o)->frame - x->sfloat[3] : x->frame + 1.0F, df = f - x->frame;
        if (!with) x->iint[0] = -1;   // (once left it stays on its own clock)
        x->frame = f;
        x->status_frame += 1.0F;
        const ClipId c = (u32)x->motion < d->nmotions && d->limb_clip ? d->limb_clip[x->motion] : 0;
        if (c && x->frame >= world_clip(w, c)->length) {
            x->removed = 1;
            hitbox_clear_all(&e->hit);
            if (o && d->article >= 0 && d->article < 32) sm4sh_ext(o)->mw.articles &= ~(1u << d->article);
            return;
        }
        if (df > 0.0F) {
            wsound_step(w, e, df, x->frame - x->frame0);
            script_step(w, e, &e->scripts[0], df, x->frame - x->frame0 - df);   // (a frame behind, as a weapon's: WAIT_ABS 13's boxes at its frame 14, 418)
        }
        return;
    }
    x->situation = 2;
    if (x->stop) {
        if (--x->stop) return;
    }
    // (an anchored limb's frame holds while its owner stands in a stop: Corrin's up throw's water dragon at its frame 11 through her throw's
    // 11-tick stop, where her own frame creeps, throw_kamui_u 419 .. 429; then on at 1 a tick less the owner's creep, so it stays that far behind
    // her (430: 11.77 against 12.00; her kick off the lance's spear 9.775 against 10.000 after her 9-tick creep of 0.225, sp_kamui_s_pin_kick 439);
    // claim sm4sh.kamui.limb-owner-stop)
    f32 lag = 0.0F;
    if (d && d->limb == 1 && x->motion >= 0) {
        const Entity *o = article_owner(w, e);
        if (o && o->kind == SM_KIND_FIGHTER && sm4sh_cext(o)->stopped) {
            const Sm4shExt *ox = sm4sh_cext(o);
            x->owner_creep = ox->frame - ox->stop_frame0 > 0.0F ? ox->frame - ox->stop_frame0 : 0.0F;
            return;
        }
        lag = x->owner_creep;
        x->owner_creep = 0.0F;
    }
    // (a joint rider's box's rehit rate lapses its records: the down smash's frame-17 box, rehit 4, strikes Fox again on its frame-20 box, nrm_ness_dsmash 622, 630)
    if (d && d->limb == 3) hitbox_tick_records(&e->hit);
    if (x->motion < 0) return;
    x->frame += x->rate - lag;
    x->status_frame += 1.0F;
    wsound_step(w, e, x->rate - lag, x->frame - x->frame0);
    script_step(w, e, &e->scripts[0], x->rate - lag, x->frame - x->frame0 - ((d && d->limb == 3) || x->limb_lag ? x->rate : 0.0F));
}

bool sm4sh_weapon_own_joint(World *w, Entity *e, s32 joint, f32 frame, Vec2 *out)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    Entity *o = article_owner(w, e);
    if (!d || !o || d->limb || joint <= 2000 || (u32)(joint - 2001) >= d->limb_njtb || d->limb_jtb[joint - 2001] < 0 ||
        d->limb_jtb[joint - 2001] >= (s16)d->limb_sk.njoints)
        return false;
    f32 s0 = sm4sh_fp(w, o, SM4SH_FP_SIZE), lr0 = x->lr < 0 ? -1.0F : 1.0F;
    Mat43 base, am[SM_MAX_BONES];
    memset(&base, 0, sizeof base);
    base.m[0][2] = -lr0 * s0, base.m[1][1] = s0, base.m[2][0] = lr0 * s0;
    if (d->art == S4ART_JOLTG) sm4sh_artk_jolt_base(e, &base);
    base.m[3][0] = e->posture.pos.x, base.m[3][1] = e->posture.pos.y, base.m[3][2] = e->posture.pos.z;
    BonePose b[SM_MAX_BONES];
    u16 n = d->limb_sk.njoints > SM_MAX_BONES ? SM_MAX_BONES : d->limb_sk.njoints;
    anim_pose_rest(&d->limb_sk, b);
    ClipId c = x->motion >= 0 && (u32)x->motion < d->nmotions ? d->limb_clip[x->motion] : 0;
    if (c) anim_pose_apply(world_clip(w, c), frame, b, n);
    sm4sh_pose_chain(&d->limb_sk, b, &base, am);
    const Mat43 *m = &am[d->limb_jtb[joint - 2001]];
    *out = (Vec2){ m->m[3][0], m->m[3][1] };
    return true;
}

// A box's centre on joint 0 (the article's top: its position, z along the facing, unscaled) or on the article's joint 2000 + k, k >= 1
// (model.jtb entry k - 1, as a fighter's joint k: the article's skeleton posed by its motion's animation, its root on the owner's
// TransN; the offset along the joint's axes times the owner's size, as a fighter's). Fitted on sp_kamui_fsmash: the forward smash's
// box 0 on joint 2008 within 0.04 summed over five recorded ticks (claim sm4sh.kamui.limb-joints).
static void limb_place(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    Entity *o = article_owner(w, e);
    bool posed = false;
    Mat43 am[SM_MAX_BONES];
    f32 sc = 1.0F;
    if (d && d->limb == 3 && o) rider_place(w, e, o);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        if (d && d->art == S4ART_HOOP && i >= 2) {   // (the hoop's attack holds two boxes: its script's third, on joint 2003, is never there in the game,
            hb->state = SM_HB_OFF;                   // sp_wiifit_hi_hoop 404 .. 451; claim sm4sh.wiifit.hulahoop)
            continue;
        }
        s32 j = x->hb_joint[i];
        Vec3 p[2];
        if (d && d->limb == 3) j = 0;   // (a joint rider's boxes, on its joint 2001, stand on its place: nrm_ness_usmash 604 .., the item's place to 0.0001)
        if (j > 2000 && d && o && (u32)(j - 2001) < d->limb_njtb && d->limb_jtb[j - 2001] >= 0 && d->limb_jtb[j - 2001] < (s16)d->limb_sk.njoints) {
            if (!posed) {
                Mat43 om[SM_MAX_BONES];
                Mat43 base;
                u32 onb = d->art == S4ART_HOOP ? sm4sh_pose_world(w, o, om) : 0;
                if (d->art == S4ART_HOOP && d->hold_joint >= 0 && (u32)d->hold_joint < onb) {   // (Wii Fit Trainer's hoop: its root on her joint, turned
                    base = om[d->hold_joint];                                                    // with it: sp_wiifit_hi_hoop 405 ..; claim sm4sh.wiifit.hulahoop)
                    // (it grows over its first four frames: 0.3, 0.5, 0.7, 0.9, then 1, its boxes' places and sizes with it, 404 .. 408)
                    f32 k = 0.3F + 0.2F * x->status_frame;
                    if (x->status != 0 || k > 1.0F) k = 1.0F;
                    x->size_mul = k;
                    for (int r = 0; r < 3; r++) base.m[r][0] *= k, base.m[r][1] *= k, base.m[r][2] *= k;
                } else if (!d->limb) {   // a ported article's own joints: its skeleton from its own place, facing its way, at its owner's size (the
                                  // Phantom's sword, joint 2020: sp_zelda_lw_max 525; claim sm4sh.zelda.phantom-joints)
                    f32 s0 = sm4sh_fp(w, o, SM4SH_FP_SIZE), lr0 = x->lr < 0 ? -1.0F : 1.0F;
                    memset(&base, 0, sizeof base);
                    base.m[0][2] = -lr0 * s0, base.m[1][1] = s0, base.m[2][0] = lr0 * s0;
                    if (d->art == S4ART_JOLTG) sm4sh_artk_jolt_base(e, &base);   // (the ball turned to its surface: sm4sh_art_pika.c)
                    if (d->art == S4ART_LEAF) {   // the Leaf Shield's leaves turn in the stage's plane at its column 0's size (0.88), its x along
                        f32 k = s0 * sm4sh_art_param(w, e, 0);   // the facing (sp_rockman_lw_throw 429 .. 439; claim sm4sh.rockman.leaf-boxes)
                        memset(&base, 0, sizeof base);
                        base.m[0][0] = lr0 * k, base.m[1][1] = k, base.m[2][2] = lr0 * k;
                    }
                    base.m[3][0] = e->posture.pos.x, base.m[3][1] = e->posture.pos.y, base.m[3][2] = e->posture.pos.z;
                } else {
                    u32 nb = sm4sh_pose_world(w, o, om);
                    if (d->limb_attach >= 0 && (u32)d->limb_attach < nb) base = om[d->limb_attach];
                    else sm4sh_pose_root(w, o, sm4sh_model_lr(w, o), &base);
                }
                BonePose b[SM_MAX_BONES];
                u16 n = d->limb_sk.njoints > SM_MAX_BONES ? SM_MAX_BONES : d->limb_sk.njoints;
                anim_pose_rest(&d->limb_sk, b);
                ClipId c = x->motion >= 0 && (u32)x->motion < d->nmotions ? d->limb_clip[x->motion] : 0;
                f32 cf = x->frame;
                s32 tm;
                f32 tf, turn = 0.0F;
                if (sm4sh_art_tree_pose(w, e, &tm, &tf, &turn)) c = d->limb_clip[tm], cf = tf;   // (the bounding trunk: its fall's last pose, turned on)
                if (c) anim_pose_apply(world_clip(w, c), cf, b, n);
                if (d->art == S4ART_TREE && x->tree_fall && n > 1) {   // (the fall's translation is in its place: sm4sh_art_dhj.c tree_fall; claim sm4sh.murabito.tree-fall)
                    // The game plays the fall mirrored through the model's z = 0 plane: TreeCutR leans the trunk toward the model's -z and its place
                    // goes that way, yet the fall goes ahead (+x at facing 1) with the boxes' own z offsets (box 1's 3.5) on its far side: sp_murabito_lw_hit
                    // 780 .. 798, box 1 at 10 along the trunk and 3.5 ahead of it
                    for (u16 k = 0; k < n; k++) b[k].t.z = -b[k].t.z, b[k].r[0] = -b[k].r[0], b[k].r[1] = -b[k].r[1];
                    b[1].t = d->limb_sk.rest_translate ? d->limb_sk.rest_translate[1] : v3(0.0F, 0.0F, 0.0F);
                    if (turn != 0.0F) {   // (about its place, in the stage's plane)
                        f32 sn, cs;
                        sm4sh_sincos(turn, &sn, &cs);
                        for (int r = 0; r < 3; r++) {
                            f32 bx = base.m[r][0], by = base.m[r][1];
                            base.m[r][0] = bx * cs - by * sn, base.m[r][1] = bx * sn + by * cs;
                        }
                    }
                }
                // (Wario's bike in its wheelie: its place is where its body is, its motions' root's travel (back 10.52 over the start) already in it, so
                // the boxes leave that travel out: its box 1.0 ahead of its place, sp_wario_s_wheelie 458 .. 460, where through the travel it stood
                // 9.5 behind and missed Fox; claim sm4sh.wario.bike-wheelie)
                if (d->art == S4ART_WBIKE && x->status == 3 && n > 0 && d->limb_sk.rest_translate) b[0].t.z = d->limb_sk.rest_translate[0].z;   // (its root, TransN)
                sm4sh_pose_chain(&d->limb_sk, b, &base, am);
                sc = sm4sh_fp(w, o, SM4SH_FP_SIZE);
                posed = true;
            }
            const Mat43 *m = &am[d->limb_jtb[j - 2001]];
            for (int k = 0; k < 2; k++) {
                Vec3 off = k ? hb->offset2 : hb->offset;
                Vec3 q = v3(m->m[3][0], m->m[3][1], m->m[3][2]);
                const f32 *of = &off.x;
                for (int r = 0; r < 3; r++) {
                    f32 l2 = m->m[r][0] * m->m[r][0] + m->m[r][1] * m->m[r][1] + m->m[r][2] * m->m[r][2];
                    if (!(l2 > 0.0F) || of[r] == 0.0F) continue;
                    f32 s = of[r] * sc / sm_sqrtf(l2);
                    q.x += m->m[r][0] * s, q.y += m->m[r][1] * s, q.z += m->m[r][2] * s;
                }
                p[k] = q;
            }
        } else {
            f32 lr = (f32)x->lr;
            p[0] = v3(e->posture.pos.x + hb->offset.z * lr, e->posture.pos.y + hb->offset.y, e->posture.pos.z - hb->offset.x * lr);
            p[1] = v3(e->posture.pos.x + hb->offset2.z * lr, e->posture.pos.y + hb->offset2.y, e->posture.pos.z - hb->offset2.x * lr);
        }
        if (hb->shape == SM_SHAPE_CAPSULE) {
            hb->pos = p[0];
            hb->pos_prev = p[1];
            hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
        } else if (hb->state == SM_HB_NEW) {
            hb->pos = hb->pos_prev = p[0];
            hb->state = SM_HB_FIRST;
        } else {
            hb->pos_prev = hb->pos;
            hb->pos = p[0];
            hb->state = SM_HB_SWEPT;
        }
    }
}

// --- ArticleRules ---------------------------------------------------------------------------------------------

static void rules_destroy(World *w, Entity *a) { sm4sh_wext(a)->removed = 1, (void)w; }

// A reflect another game's reflector detected: taken in this weapon's Resolve (article_reflect recorded it).
static void rules_reflect(World *w, Entity *a, u32 hb, Entity *by, const ReflectParams *p) { (void)w, (void)a, (void)hb, (void)by, (void)p; }

const ArticleRules kSm4shArticleRules = {
    .destroy = rules_destroy,
    .reflect = rules_reflect,
};

// --- trace -------------------------------------------------------------------------------------------------------
// The probe's items (probes/TRACE.md §2.2, "Smash 4"): id (the spawn number), kind, owner, status, motion
// frame, position, the flight speed, facing, situation, life, hitlag, hitboxes; the game's extras in x.

static void put_v3(FILE *o, const char *key, Vec3 v) { fprintf(o, ",\"%s\":[%.9g,%.9g,%.9g]", key, v.x, v.y, v.z); }

// --- the ported articles (Sm4shWeaponDef.art; claims sm4sh.gordo.*) ------------------------------------------------------------
// The status logic is the article's own MSC; what the natives leave to the game's code is here: its kinetic types (the flight a
// status's init_settings asks for), its touch of the stage (GroundModule's touch flags, point and normal), the bounce its 0x21 0xA
// native asks for, a hit's stop and the status that follows, and ArticleModule's shoot from the owner. The numbers come from the
// article's parameter row (sm4sh_art_param: the Gordo's vl group 20) and, where the game's code holds them, from its recordings
// (tests/sm4sh/sp_dedede_gordo_*.txt).

// The Gordo's parameter columns (vl group 20; claim sm4sh.gordo.params): the brake, the air speed the brake stops at, the gravity,
// the fall speed limit, the bounce's speed factors along and across the surface, the bounces, the hop's speeds and life
enum { GP_BRAKE = 1, GP_STABLE_X = 2, GP_GRAVITY = 3, GP_FALL_MAX = 4, GP_BOUNCE_ALONG = 8, GP_BOUNCE_ACROSS = 9, GP_BOUNCES = 12, GP_HOP_X = 26, GP_HOP_Y = 27, GP_HOP_LIFE = 28 };
// The Phantom's (vl group 19; claim sm4sh.zelda.phantom-params): the slide's speed, its brake, the speed and the power per charge level
enum { PH_SPEED = 0, PH_BRAKE = 1, PH_SPEED_LEVEL = 2, PH_POWER_LEVEL = 3 };

// The flowerpot's parameter columns (its block of Villager's group 16; claim sm4sh.pot.params): the life, the throw's speeds, the brake,
// the gravity, the fall limit, the chance (in percent) a floor touch breaks it, the life after a bounce
enum { PP_VX = 1, PP_VY = 2, PP_BRAKE = 3, PP_GRAVITY = 4, PP_FALL_MAX = 5, PP_BREAK_CHANCE = 7, PP_BOUNCE_LIFE = 8, PP_BOUNCE_VX = 9, PP_BOUNCE_VY = 10 };
// Yoshi's egg's (his group 16, the variant's row; claim sm4sh.egg.params): the life, the throw's speed at no hold, its gain per tick of B held,
// the vertical factor, the gravity
enum { EP_SPEED = 1, EP_VY_MUL = 2, EP_SPEED_HOLD = 3, EP_GRAVITY = 7 };
// and the owner's up special row (Yoshi's vl group 14, the variant's row; claim sm4sh.egg.throw-angle): the throw's angle with the stick let go,
// held back and held forward, the stick tilt that gives the full angle
enum { EGG_OWNER_GROUP = 14, EA_NEUTRAL = 6, EA_BACK = 7, EA_FORWARD = 8, EA_FULL_TILT = 9 };

// Each article's flight: its brake, the speed the brake stops at, its gravity and its fall limit as parameter columns (-1: none)
static const struct { s8 brake, stable, grav, fall_max; } kArtFlight[] = {
    [S4ART_GORDO] = { GP_BRAKE, GP_STABLE_X, GP_GRAVITY, GP_FALL_MAX },
    [S4ART_POT] = { PP_BRAKE, -1, PP_GRAVITY, PP_FALL_MAX },
    [S4ART_EGG] = { -1, -1, EP_GRAVITY, -1 },
    [S4ART_IRONBALL] = { -1, -1, 2, 3 },   // (the Shot Put: no brake, gravity 0.22 to a fall of 4, its group 17 columns 2 and 3; claim sm4sh.mii.shot-put)
};

static bool art_flies(const Sm4shWeaponDef *d, u8 kin)
{
    if (d && d->art == S4ART_EGG) return kin == ART_KIN_EGG_FLY;
    return (kin >= ART_KIN_THROW && kin <= 0x23) || kin == ART_KIN_HOP;
}
static bool art_moving(const Sm4shWeaponDef *d, const Sm4shWeaponExt *x) { return x->straight || art_flies(d, x->kin); }
static f32 art_col(World *w, const Entity *e, s32 col) { return col >= 0 ? sm4sh_art_param(w, e, (u32)col) : 0.0F; }
static bool art_shot(const Sm4shWeaponDef *d) { return d->straight_col >= 0 || d->shot_speed > 0.0F || d->art == S4ART_PKTHUNDER || d->art == S4ART_PKFIRE || d->art == S4ART_PKFLASH || d->art == S4ART_SMISSILE ||
                                                   d->art == S4ART_DEIN || d->art == S4ART_SBURST || sm4sh_arts_is(d); }

// Held (kinetic type 0): at the owner's hold joint, the def's offset in the joint's frame (no hitbox while held: the place is an
// approximation, claim sm4sh.gordo.hold).
static void art_hold_place(World *w, Entity *e, const Entity *owner)
{
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d || !owner) return;
    Vec3 p = owner->posture.pos;
    if (d->hold_joint >= 0) {
        Mat43 om[SM_MAX_BONES];
        u32 nb = sm4sh_pose_world(w, owner, om);
        if ((u32)d->hold_joint < nb) {
            const Mat43 *m = &om[d->hold_joint];
            const f32 o[3] = { d->hold_dx, d->hold_dy, d->hold_dz };
            p = v3(m->m[3][0], m->m[3][1], m->m[3][2]);
            for (int r = 0; r < 3; r++) p.x += m->m[r][0] * o[r], p.y += m->m[r][1] * o[r], p.z += m->m[r][2] * o[r];
        }
    }
    e->posture.pos = p;
}

// Robin's articles' flight (the game's code: every status asks for kinetic type 0; claims sm4sh.reflet.thunder-article, sm4sh.reflet.elwind-article).
// Thunder's statuses 0 and 1 are a straight shot at their speed column (Thunder 4, Elthunder 2.5: columns 0, 2), Arcthunder's (2) speeds up to its
// column 7 (3.8); the blast and
// the end (3, 6) stand; Thoron's head (4) runs in art_move, its flight (5) at the speed its init sets (KineticModule 0x11). Elwind's blade falls
// from where it is made (art_move). None of them is held (kinetic type 0x30: it stays where it is unless a flight moves it).
// Ness's PK Fire (S4ART_PKFIRE, kind 86; parameters vl group 18: 0 / 1 the ground flight's angle -3.6 and speed 2.5, 2 / 3 the air's -43 and 2.8,
// 4 the bullet's life 20, 5 the pillar's 100, 6 the pillar's rise over the bullet 3, 7 / 8 its gravity 0.01 and fall limit 0.8, 10 its last scale
// 0.5; claim sm4sh.ness.pkfire-pillar). pkfire.mscsb: status 0 the bullet (its life, gone at its life's end or any touch), status 1 the pillar
// (made by the game's code on the bullet's hit: raised by column 6 in its init, its scale 1 -> column 10 over its life in its exec, gravity off
// while it stands). The bullet flies along its angle under its facing: (2.495, -0.157) on the ground, (2.048, -1.910) in the air (sp_ness_s_pillar
// 422, sp_ness_s_air_pillar 434).
// The Mii Gunner's Flame Pillar (flamepillar, kind 291) is the same article with its own MSC on the Gunner's vl group 30 (0 the bullet's life 20,
// 1 the pillar's 40, 2 its rise 2, 3 / 4 its gravity 0.05 and fall limit 1.5, 6 its last scale 0.7, 8 its ground point 2.4), the flight's angles and
// speeds his side special's group 13 row 0 (-15 at 2.5 on the ground, -43 at 2.8 in the air: (2.4148, -0.647), (2.0478, -1.9096), mii_g_s 420,
// mii_g_as 415), and the bullet's floor touch makes the pillar too (its MSC's status 1: on 2.41 over FD's floor, then its rise, 4.41 at mii_g_s 429;
// claim sm4sh.mii.flame-pillar)
#define PKF_DEG2RAD 0.0174532925F
static bool pkf_mii(const Sm4shWeaponDef *d) { return d && d->kind == 291; }
// Its game code's columns: 0 rise, 1 gravity, 2 fall limit (Ness's / Lucas's 6, 7, 8; the Gunner's 2, 3, 4)
static f32 pkf_param(World *w, const Entity *e, const Sm4shWeaponDef *d, u32 k) { return sm4sh_art_param(w, e, (pkf_mii(d) ? 2u : 6u) + k); }
static void art_pkfire_kinetic(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    x->straight = 1;
    x->kin = 0x30;   // (no hold)
    if (x->status == 0) {
        x->situation = 0;
        u32 k = x->stand_air ? 2u : 0u;
        const Entity *o = pkf_mii(d) ? article_owner(w, e) : NULL;
        const Sm4shChar *och = o ? sm4sh_char(w, o) : NULL;
        f32 sn, cs, v = och ? sm4sh_vl(w, e, och, 13, k + 1) : sm4sh_art_param(w, e, k + 1);
        sm4sh_sincos((och ? sm4sh_vl(w, e, och, 13, k) : sm4sh_art_param(w, e, k)) * PKF_DEG2RAD, &sn, &cs);
        x->speed[0] = v * cs * (f32)x->lr, x->speed[1] = v * sn;
    } else {
        x->speed[0] = x->speed[1] = 0.0F;
    }
}

// The pillar's place on the floor: its ground point 0.1 x its scale under it, 0.01 over the line (its y falls with the scale as it stands: 0.086
// at 0.76, 0.061 at 0.515, sp_ness_s_pillar 470, 519)
static f32 pkfire_stand_y(const Sm4shWeaponDef *d, const Sm4shWeaponExt *x)
{
    return x->stuck_off[1] + 0.01F + d->ground_dy * (x->size_mul > 0.0F ? x->size_mul : 1.0F);
}

// The pillar's fall (art_move): in the air its gravity (column 7) a tick to its fall limit (column 8), then the straight step (5.583, 5.573,
// 5.553 .., sp_ness_s_pillar 422 .. 424). Once down (stand_age 1) it stands, its exec's gravity off on a tick that touched the floor and on
// again on the next: on the ground one tick at its place for its scale, in the air the next at the same place (0.0935 on the ground at 455,
// in the air at 456, 0.0925 on the ground at 457 ..)
static bool art_pkfire_fall(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->stand_age) {
        if (x->situation == 0 && !pkf_mii(d)) x->situation = 2;   // (the Gunner's stays on the ground, placed each tick: mii_g_s 439 .. 441)
        else x->situation = 0, e->posture.pos.y = pkfire_stand_y(d, x);
        x->speed[0] = x->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return true;
    }
    x->situation = 2;
    x->speed[1] -= pkf_param(w, e, d, 1);
    f32 lim = pkf_param(w, e, d, 2);
    if (x->speed[1] < -lim) x->speed[1] = -lim;
    return false;
}

// Its touches: the bullet's any (its MSC removes it), the pillar's floor (it stands there)
static void art_pkfire_contact(World *w, Entity *e, const Sm4shWeaponDef *d, Vec3 p0, Vec3 p1)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 hx, hy, nx, ny;
    if (x->status == 0) {
        if (x->status_frame >= 1.0F) x->situation = 2;   // (the bullet reads the ground on its first record, the air after: sp_ness_s_far 330 / 331)
        if (p1.y < p0.y && art_cross(w, (Vec2){ p0.x, p0.y - d->ground_dy }, (Vec2){ p1.x, p1.y - d->ground_dy }, SM_LINE_FLOOR, &hx, &hy, &nx, &ny)) {
            x->touch |= 8;
            if (pkf_mii(d)) e->posture.pos.y = hy + d->ground_dy + 0.01F;   // (the Gunner's: on the floor, where its pillar stands up)
        }
        if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, p1.y })) x->removed = 1;
        return;
    }
    if (x->stand_age) {
        if (x->situation == 0) x->touch |= 8;
        return;
    }
    if (p1.y >= p0.y) return;
    f32 g = d->ground_dy * (x->size_mul > 0.0F ? x->size_mul : 1.0F);
    if (art_cross(w, (Vec2){ p0.x, p0.y - g }, (Vec2){ p1.x, p1.y - g }, SM_LINE_FLOOR, &hx, &hy, &nx, &ny)) {
        x->touch |= 8;
        x->situation = 0;
        x->stand_age = 1;
        x->stuck_off[1] = hy;
        e->posture.pos.y = pkfire_stand_y(d, x);
    }
}

static void art_reflet_kinetic(World *w, Entity *e, const Sm4shWeaponDef *d, s32 kin)
{
    (void)kin;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->kin = 0x30;
    x->speed[0] = x->speed[1] = 0.0F;
    x->situation = 2;
    if (d->art == S4ART_ELWIND) {
        f32 dx, dy, v = sm4sh_art_param(w, e, 2 + (u32)(x->status & 1));
        art_elwind_dir(w, e, &dx, &dy);
        x->straight = 1;
        x->speed[0] = v * dx, x->speed[1] = v * dy;
        return;
    }
    if (d->art == S4ART_GIGAFIRE) {   // Arcfire's flight: column 1 (2) at column 0 (25) degrees under its facing (sp_reflet_s_tap 396: (1.8126, -0.8452));
        x->straight = 1;               // the pillar's statuses take the speed their init sets (KineticModule 0x11) and stand once on the floor (art_move)
        if (x->status <= 1) {
            f32 sn, cs, v = sm4sh_art_param(w, e, 1);
            sm4sh_sincos(sm4sh_art_param(w, e, 0) * 0.0174532925F, &sn, &cs);
            x->speed[0] = v * cs * (f32)x->lr, x->speed[1] = -v * sn;
        }
        if (x->status == 4 && x->motion != 16) sm4sh_art_motion(w, e, 16, 1.0F);   // (the end's motion is the game code's: sp_reflet_s_tap 466)
        return;
    }
    if (x->status <= 1) {
        x->straight = 1;
        x->speed[0] = sm4sh_art_param(w, e, x->status == 0 ? 0u : 2u) * (f32)x->lr;
    } else if (x->status == 2) {   // Arcthunder's shot starts at rest and gains its column 6 (0.078) a tick up to column 7 (3.8), moving by the new
        x->straight = 1;           // speed (art_move; sp_reflet_n_arc 520: 0 at its place, 521: 0.078, 569: 3.8)
    } else if (x->status == 5) {
        x->straight = 1;
    }
}

void sm4sh_art_kinetic(World *w, Entity *e, s32 kin)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    x->straight = 0;
    x->slide = 0;
    if (!d) return;
    // the egg's statuses all ask for type 0 (its init_settings): the game's code for it flies in the shoot's status and holds in the first
    // (sp_yoshi_egg_far: status 2 held 383 .. 393, status 0 flying from 394); here those are types of their own
    if (d->art == S4ART_EGG && kin == 0) kin = x->status == d->shoot_status ? ART_KIN_EGG_FLY : x->status == d->first_status ? ART_KIN_EGG_HOLD : 2;
    x->kin = (u8)kin;
    if (d->art == S4ART_ROCKET) {
        art_rocket_kinetic(w, e, kin);
        return;
    }
    if (sm4sh_artv_is(d)) {
        sm4sh_artv_kinetic(w, e, d, kin);
        return;
    }
    if (d->art == S4ART_THUNDER || d->art == S4ART_ELWIND || d->art == S4ART_GIGAFIRE) {
        art_reflet_kinetic(w, e, d, kin);
        return;
    }
    if (d->art == S4ART_PKFIRE) {
        art_pkfire_kinetic(w, e);
        return;
    }
    if (d->art == S4ART_DEIN || d->art == S4ART_DEIN_S || d->art == S4ART_SBURST || d->art == S4ART_SBURST_S || d->art == S4ART_BLAST) {   // (its MSC sets its speed: KineticModule 0x11, sm4sh_msc_sys_art.c)
        x->kin = 0x30;
        x->straight = d->art == S4ART_DEIN || d->art == S4ART_SBURST;
        if (d->art == S4ART_DEIN || d->art == S4ART_SBURST) x->situation = 2;
        return;
    }
    if (kin == 0 && d->straight_col >= 0) {   // a straight shot at its parameter's speed (the bindball: 2.9, vl group 19 column 1)
        x->straight = 1;
        f32 v = sm4sh_art_param(w, e, (u32)d->straight_col + (d->art == S4ART_HADOKEN ? (u32)art_ryu_k(x) : 0u));
        Entity *o = d->back_float ? article_owner(w, e) : NULL;
        if (o) {   // against the owner's direction (the water: 4 against Greninja's (0, 1) and (0.7071, 0.7071), sp_gekkouga_hi 397, _diag 397)
            x->speed[0] = -v * sm4sh_work_float(w, o, d->back_float);
            x->speed[1] = -v * sm4sh_work_float(w, o, d->back_float + 1);
        } else {
            x->speed[0] = v * (f32)x->lr;
            x->speed[1] = 0.0F;
        }
        x->situation = 2;
    } else if (kin == 0 && d->shot_speed > 0.0F) {   // a straight shot at the game code's speed and angle (the star: (1.4095, 0.5130) and
        x->straight = 1;                              // its mirror, sp_dedede_hi_star 470: 1.5 at 20 degrees)
        f32 sn, cs;
        sm4sh_sincos(d->shot_angle * 0.0174532925F, &sn, &cs);
        x->speed[0] = d->shot_speed * cs * (f32)(x->lr * (x->shot_dir ? x->shot_dir : 1));
        x->speed[1] = d->shot_speed * sn;
        x->situation = 2;
    } else if (kin == ART_KIN_THROW && d->art == S4ART_PHANTOM) {   // the Phantom's slide: its speed column 0 plus column 2 per charge level (its
        // instance float 4), braking by column 1 to a stop on the ground (3.5, 3.2, 2.9 .. at level 0, sp_zelda_lw 399; 5.74 at 7, _max 507)
        x->slide = 1;
        x->speed[0] = (sm4sh_art_param(w, e, PH_SPEED) + sm4sh_art_param(w, e, PH_SPEED_LEVEL) * x->ifloat[4]) * (f32)x->lr;
        x->speed[1] = 0.0F;
        x->situation = 0;
    } else if ((kin == ART_KIN_THROW && d->art != S4ART_EGG) || (kin == ART_KIN_EGG_FLY && d->art == S4ART_EGG)) {
        // thrown from the owner (the Gordo's status 1: sp_dedede_gordo_* 408, the place and speed of the shoot's tick; the flowerpot's
        // status 1 at 8.8754 ahead and 6.106 up of Villager at its parameters' speed, sp_murabito_pot_land 389, nrm_murabito_dash 392;
        // the egg's status 0 at 5 ahead and 13 up of Yoshi, sp_yoshi_egg_* 394)
        Entity *o = article_owner(w, e);
        if (!o) return;
        x->lr = (s8)o->posture.facing;
        e->posture.facing = x->lr;
        e->posture.pos = e->posture.pos_prev =
            v3(o->posture.pos.x + d->shoot_dx * (f32)x->lr, o->posture.pos.y + d->shoot_dy, o->posture.pos.z);
        x->speed[0] = d->shoot_vx * (f32)x->lr;
        x->speed[1] = d->shoot_vy;
        if (d->art == S4ART_POT) x->speed[0] = sm4sh_art_param(w, e, PP_VX) * (f32)x->lr, x->speed[1] = sm4sh_art_param(w, e, PP_VY);
        if (d->art == S4ART_EGG) art_egg_speed(w, e, o);
        x->situation = 2;
        if (d->art == S4ART_GORDO) x->sint_hi[3] = (s32)sm4sh_art_param(w, e, GP_BOUNCES);   // its bounces (status int 7: 3 at the first, sp_dedede_gordo_far 425)
    } else if (kin == ART_KIN_DROP && d->art == S4ART_GORDO) {   // let go: by the owner, no speed (sp_dedede_gordo_cut 383)
        Entity *o = world_entity(w, e->art.spawner);
        if (o) {
            x->lr = (s8)o->posture.facing;
            e->posture.facing = x->lr;
            e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + d->drop_dx * (f32)x->lr, o->posture.pos.y + d->drop_dy, 0.0F);
        }
        x->speed[0] = x->speed[1] = 0.0F;
        x->situation = 2;
    } else if (kin == ART_KIN_DROP_THROW && d->art == S4ART_GORDO) {   // knocked away by the hit, along its facing (sp_dedede_gordo_cut 384: 3.6143, 0)
        x->speed[0] = d->drop_vx * (f32)x->lr;
        x->speed[1] = 0.0F;
        x->situation = 2;
        x->sint_hi[3] = (s32)sm4sh_art_param(w, e, GP_BOUNCES);
    } else if (kin == ART_KIN_HOP && d->art == S4ART_GORDO) {   // the hop off the one it hit, away from it (sp_dedede_gordo_hit 435: -0.6, 2.2)
        if (x->hit_lr) x->lr = x->hit_lr;
        e->posture.facing = x->lr;
        x->speed[0] = sm4sh_art_param(w, e, GP_HOP_X) * (f32)x->lr;
        x->speed[1] = sm4sh_art_param(w, e, GP_HOP_Y);
        x->situation = 2;
        x->sint_hi[4] = (s32)sm4sh_art_param(w, e, GP_HOP_LIFE);   // the hop's life (status int 8, read by its main: 60, sp_dedede_gordo_hit 435)
    } else if (kin == ART_KIN_DROP && d->art == S4ART_POT) {   // the bounce off the floor its main asks for (status 1's second flight)
        art_pot_bounce(w, e);
    } else if (!art_flies(d, (u8)kin)) {
        x->speed[0] = x->speed[1] = 0.0F;
    }
}

// The flight: the brake toward the air speed it keeps, the gravity to its fall limit (the Gordo: 0.01 to 0.3, 0.15 to 3: the
// recordings' speed x and steps of y), then the move.
// The Leaf Shield over its owner (status 0: 6.755 above his place, following him; claim sm4sh.rockman.leaf-place, sp_rockman_lw_throw 391 ..).
#define LEAF_DY 6.755028F
static void leaf_place(World *w, Entity *e)
{
    const Entity *o = article_owner(w, e);
    if (o) e->posture.pos = v3(o->posture.pos.x, o->posture.pos.y + LEAF_DY, o->posture.pos.z);
}

static void art_move(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (d->art == S4ART_LEAF) {   // over him while it orbits; thrown (status 1) a straight flight at its init's speed, through what it hits
        if (x->status == 0) leaf_place(w, e), e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        else e->posture.pos.x += x->speed[0], e->posture.pos.y += x->speed[1], e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
        return;
    }
    if (x->stop) {   // (Wario's bike in its stop: its rider's frames in the air count on, sp_wario_s_ground 461 .. 465)
        Entity *ro = d->art == S4ART_WBIKE ? article_owner(w, e) : NULL;
        if (ro && ro->kind == SM_KIND_FIGHTER && ro->game == SM_GAME_SM4SH && sm4sh_cext(ro)->stop_attack > 0) sm4sh_ext(ro)->air_frames++;
        return;
    }
    if (sm4sh_artv_is(d) && sm4sh_artv_move(w, e, d)) return;
    if (d->art == S4ART_ROCKET) {
        art_rocket_move(w, e);
        return;
    }
    if (d->art == S4ART_THUNDER && x->status == 4) {   // Thoron's head: 7 a tick, its traced speed 0 (the flight: sm4sh_weapon_act); the beam stays at
        e->posture.pos.x += sm4sh_art_param(w, e, 9) * (f32)x->lr;   // its height over the falling Robin (1.5 lower with him, sp_reflet_n_arc 1032)
        const Entity *o = article_owner(w, e);
        if (o) e->posture.pos.y = o->posture.pos.y + x->stuck_off[1];
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    if (d->art == S4ART_PKFIRE && x->status == 1 && art_pkfire_fall(w, e, d)) return;
    if (d->art == S4ART_DEIN_S || d->art == S4ART_SBURST_S || d->art == S4ART_BLAST) {   // the explosion stands where it was made
        if (x->status_frame >= 1.0F) x->situation = 2;
        if (d->art == S4ART_BLAST && d->hold_joint < 0) {   // (Force Palm's goes with Lucario)
            const Entity *o = article_owner(w, e);
            if (o) blast_follow(w, e, o);
        }
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    if (d->art == S4ART_GIGAFIRE && x->status >= 2 && x->stand_air) {   // a pillar made by a hit in the air (art_resolve): it sinks at column 4 (0.1) a
        // tick from its second tick (the FX sweep's reflet sp_s: 14.1 at 440, 13.7 at 444 .. 9.7 at 484); its end (status 4) is not listed and its fire
        // ends on that tick, after the end's box hit Fox (488: 13.65); a floor under it takes it as the flight's landing does (not recorded)
        x->speed[0] = x->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        if (x->status == 4) {
            x->removed = 1;
            return;
        }
        if (x->status_frame < 1.0F) return;
        const f32 dy = -sm4sh_art_param(w, e, 4);
        f32 hx, hy, nx, ny;
        const Vec3 p0 = e->posture.pos;
        if (art_cross(w, (Vec2){ p0.x, p0.y - d->ground_dy }, (Vec2){ p0.x, p0.y + dy - d->ground_dy }, SM_LINE_FLOOR, &hx, &hy, &nx, &ny)) {
            e->posture.pos.y = x->stuck_off[1] = hy + d->ground_dy + 0.01F;
            x->stand_air = 0;
            return;
        }
        e->posture.pos.y += dy;
        e->kin.ch[KIN_SELF] = v3(0.0F, dy, 0.0F);
        return;
    }
    if (d->art == S4ART_GIGAFIRE && x->status >= 2 && x->status_frame >= 1.0F) {   // the pillar stands on the floor from its second tick: its ground
        e->posture.pos.y = x->stuck_off[1];                                          // point 2 under it, 0.01 over the line (sp_reflet_s_tap 419: 2.01)
        x->speed[0] = x->speed[1] = 0.0F;
        x->situation = x->status == 2 && x->status_frame == 1.0F ? 0 : 2;   // (on the ground the tick it is put there, in the air after: 419, 420)
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    if (x->straight && d->art == S4ART_THUNDER && x->status == 2) {   // Arcthunder's shot: column 6 more a tick, to column 7 (art_reflet_kinetic)
        f32 v = (x->speed[0] < 0.0F ? -x->speed[0] : x->speed[0]) + sm4sh_art_param(w, e, 6), mx = sm4sh_art_param(w, e, 7);
        x->speed[0] = (v < mx ? v : mx) * (f32)x->lr;
    }
    if (x->straight && d->art == S4ART_ELWIND) {   // the blade gains its column 4 / 5 a tick along its way, and moves by the new speed
        f32 dx, dy, a = sm4sh_art_param(w, e, 4 + (u32)(x->status & 1));
        art_elwind_dir(w, e, &dx, &dy);
        x->speed[0] += a * dx, x->speed[1] += a * dy;
    }
    if (x->straight) {
        e->posture.pos.x += x->speed[0];
        e->posture.pos.y += x->speed[1];
        e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
        return;
    }
    if (x->slide) {   // the Phantom's slide: the brake, then the move (its first record shows the full speed at its place, sp_zelda_lw 399 / 400)
        f32 ax = x->speed[0] < 0.0F ? -x->speed[0] : x->speed[0];
        ax -= sm4sh_art_param(w, e, PH_BRAKE);
        if (ax < 0.0F) ax = 0.0F;
        x->speed[0] = x->speed[0] < 0.0F ? -ax : ax;
        e->posture.pos.x += x->speed[0];
        e->kin.ch[KIN_SELF] = v3(x->speed[0], 0.0F, 0.0F);
        return;   // (its situation is the one its status 2 set: the air one slides at the height it was let go, sp_zelda_lw_air 411 ..)
    }
    if (d->art == S4ART_SPRING && (x->status == 2 || x->status == 3)) {   // made in the air it is no ground spring: its motion restarts as the air is
        f32 fd;                                                          // seen (366), and when that ends it is status 4, the fall (sp_sonic_hi_air 365 .. 368)
        s32 fl = env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &fd);
        if (fl >= 0 && sm_absf(fd) > 1.5F) {
            x->situation = 2;
            if (x->status == 3 || x->status_frame >= 3.0F) status_change(w, e, 4), run_main(w, e);
            else if (!x->sint_hi[1]) x->sint_hi[1] = 1, motion_start(w, e, x->motion);
        }
    }
    if (d->art == S4ART_SPRING) {   // Sonic's spring: falls in its status 4 and hops in 6 by the gravity of column 5 (-0.05); stays otherwise
        if (x->status == 4 || x->status == 6) {
            if (x->status_frame >= 1.0F) x->speed[1] += sm4sh_art_param(w, e, 5);   // (-0.05 a tick: the move of a tick is made with the speed after it, as the recording's)
            e->posture.pos.y += x->speed[1];
            e->kin.ch[KIN_SELF] = v3(0.0F, x->speed[1], 0.0F);
            x->situation = 2;
        }
        return;
    }
    if (d->art == S4ART_CRASH && x->status == 1 && x->stuck_vic >= 0 && x->stuck_vic < (s8)w->nentities) {   // the stuck bomb rides its victim
        crash_ride(w, e, &w->entities[x->stuck_vic]);
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    if (d->art == S4ART_RUSH && x->status == 3 && x->status_frame == 1.0F) {   // the rider is lifted 5.2 (column 5) on the tick after it is made (sp_rockman_hi 381)
        Entity *ro = article_owner(w, e);
        if (ro && ro->kind == SM_KIND_FIGHTER && ro->game == SM_GAME_SM4SH) { f32 lift = sm4sh_art_param(w, e, 5); ro->posture.pos.y += lift; ro->posture.pos_prev.y += lift; ro->situation = SM_AIR; sm4sh_ext(ro)->en[S4_KE_GRAVITY].speed[1] = sm4sh_ext(ro)->en[S4_KE_GRAVITY].accel[1] = 0.0F; }
    }
    if (d->art == S4ART_RUSH && x->status == 4 && x->status_frame == 5.0F) {   // the throw slows by 1.3 a tick for five ticks (sp_rockman_hi 386 .. 390: 7.7 .. 2.5), then his own gravity
        Entity *ro = article_owner(w, e);
        if (ro && ro->kind == SM_KIND_FIGHTER && ro->game == SM_GAME_SM4SH) sm4sh_ext(ro)->en[S4_KE_GRAVITY].accel[1] = -sm4sh_fp(w, ro, SM4SH_FP_GRAVITY);
    }
    if (d->art == S4ART_RUSH) {   // Rush Coil: stands where it was made, and in the air falls by its gravity (column 0) to its fall limit (column 1)
        // (sp_rockman_hi_air 330 .. 342: 3.33, 3.28, 3.18, 3.03 .. the step grows by 0.05 a tick; claim sm4sh.rockman.rush-fall)
        if (x->situation == 2) {
            x->speed[1] -= sm4sh_art_param(w, e, 0);
            f32 fm = sm4sh_art_param(w, e, 1);
            if (fm > 0.0F && x->speed[1] < -fm) x->speed[1] = -fm;
            e->posture.pos.y += x->speed[1];
        } else {
            x->speed[1] = 0.0F;
        }
        e->kin.ch[KIN_SELF] = v3(0.0F, x->speed[1], 0.0F);
        return;
    }
    if (d->art == S4ART_EGG && !art_flies(d, x->kin) && x->kin != ART_KIN_EGG_HOLD) {   // the broken egg stands where it broke; the ground flag of
        x->situation = 2;                                                                  // its touch's tick goes (sp_yoshi_egg_far 431 / 432)
        return;
    }
    if (x->kin == ART_KIN_HOLD || (d->art == S4ART_EGG && x->kin == ART_KIN_EGG_HOLD)) {
        if (!d->stand) art_hold_place(w, e, article_owner(w, e));
        else {
            if (x->stand_age < 255) x->stand_age++;
            art_stand_place(w, e, article_owner(w, e), d);
        }
        x->situation = 2;   // (the Phantom standing: 2 from its second tick, sp_zelda_lw 381)
        return;
    }
    if (!art_flies(d, x->kin)) return;
    u8 k = d->art < SM_ARRAY_COUNT(kArtFlight) ? d->art : S4ART_GORDO;
    f32 brake = art_col(w, e, kArtFlight[k].brake), stable = art_col(w, e, kArtFlight[k].stable);
    f32 ax = x->speed[0] < 0.0F ? -x->speed[0] : x->speed[0];
    if (ax > stable) {
        ax -= brake;
        if (ax < stable) ax = stable;
        x->speed[0] = x->speed[0] < 0.0F ? -ax : ax;
    }
    f32 fmax = art_col(w, e, kArtFlight[k].fall_max);
    // The Shot Put falling at its limit is taken away 7 ticks on: the game's code turns its instance flag 0x20000006 on the tick after its fall
    // reaches the limit, and its MSC counts instance int 8 down from 7 and removes it at 0, with a puff (mii_b_n: the fall at 4 from 486, the
    // count 6 at 487, gone at 493 at (111.1, -64.5); mii_b_an: 448, 449, gone at 455 at (100.7, -23.4)); claim sm4sh.mii.shot-put-removal
    if (d->art == S4ART_IRONBALL) {
        if (x->iint[8] > 0) {
            if (--x->iint[8] == 0) x->removed = 1;
        } else if (fmax > 0.0F && x->speed[1] <= -fmax) x->iint[8] = 6;
    }
    x->speed[1] -= art_col(w, e, kArtFlight[k].grav);
    if (fmax > 0.0F && x->speed[1] < -fmax) x->speed[1] = -fmax;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    x->situation = 2;
}

// The segment a -> b against the stage's lines of kind `kind`: the first crossing's point and the line's normal (facing a).
static bool art_cross(World *w, Vec2 a, Vec2 b, u8 kind, f32 *hx, f32 *hy, f32 *nx, f32 *ny)
{
    Stage st = world_stage_view(w);
    f32 best = 2.0F;
    for (s32 l = 0; l < st.nlines; l++) {
        if (!stage_line_own(&st, l) && !stage_line_on(&st, l)) continue;
        if (st.lines[l].kind != kind) continue;
        for (s32 sg = 0; sg < stage_line_nsegs(&st, l); sg++) {
            Vec2 p = stage_line_vert(&st, l, sg), q = stage_line_vert(&st, l, sg + 1);
            f32 dd = (b.x - a.x) * (q.y - p.y) - (b.y - a.y) * (q.x - p.x);
            if (dd == 0.0F) continue;
            f32 t = ((p.x - a.x) * (q.y - p.y) - (p.y - a.y) * (q.x - p.x)) / dd;
            f32 u = ((p.x - a.x) * (b.y - a.y) - (p.y - a.y) * (b.x - a.x)) / dd;
            if (t < 0.0F || t > 1.0F || u < 0.0F || u > 1.0F || t >= best) continue;
            best = t;
            f32 ex = q.x - p.x, ey = q.y - p.y, el = sm_sqrtf(ex * ex + ey * ey);
            f32 mx = el > 0.0F ? -ey / el : 0.0F, my = el > 0.0F ? ex / el : 1.0F;
            if (mx * (a.x - b.x) + my * (a.y - b.y) < 0.0F) mx = -mx, my = -my;
            *hx = p.x + ex * u;
            *hy = p.y + ey * u;
            *nx = mx;
            *ny = my;
        }
    }
    return best <= 1.0F;
}

// For the articles that move by their own rules (Olimar's Pikmin, sm4sh_pikmin.c): a step a -> b against the stage's floors (true with the floor's
// height at the crossing) and the blast zone test (the generic end of a weapon's flight, below).
bool sm4sh_weapon_line_cross(World *w, Vec2 a, Vec2 b, u8 kind, f32 *hx, f32 *hy, f32 *nx, f32 *ny) { return art_cross(w, a, b, kind, hx, hy, nx, ny); }

bool sm4sh_weapon_floor_cross(World *w, Vec2 a, Vec2 b, f32 *hy)
{
    f32 hx, nx, ny;
    return art_cross(w, a, b, SM_LINE_FLOOR, &hx, hy, &nx, &ny);
}

bool sm4sh_weapon_offset_cross(World *w, Vec2 a, Vec2 b, f32 off, Vec2 *hit, Vec2 *n)
{
    Stage st = world_stage_view(w);
    f32 best = 2.0F;
    for (s32 l = 0; l < st.nlines; l++) {
        if (!stage_line_own(&st, l) && !stage_line_on(&st, l)) continue;
        for (s32 sg = 0; sg < stage_line_nsegs(&st, l); sg++) {
            Vec2 p = stage_line_vert(&st, l, sg), q = stage_line_vert(&st, l, sg + 1);
            f32 ex = q.x - p.x, ey = q.y - p.y, el = sm_sqrtf(ex * ex + ey * ey);
            if (!(el > 0.0F)) continue;
            f32 mx = -ey / el, my = ex / el;
            const u8 kind = st.lines[l].kind;
            if (kind == SM_LINE_FLOOR || kind == SM_LINE_CEIL) {
                // a floor is met from above and a ceiling from below only: past the end of a short wall (another game's stage, Brawl's
                // Final Destination) the ball's turn round the corner misses the wall's offset and would come back up under the floor
                if ((kind == SM_LINE_FLOOR) != (my > 0.0F)) mx = -mx, my = -my;
                if (mx * (a.x - p.x) + my * (a.y - p.y) < 0.0F) continue;
            } else if (mx * (a.x - p.x) + my * (a.y - p.y) < 0.0F) {
                mx = -mx, my = -my;   // (the side the step starts on)
            }
            p.x += mx * off, p.y += my * off, q.x += mx * off, q.y += my * off;
            f32 dd = (b.x - a.x) * (q.y - p.y) - (b.y - a.y) * (q.x - p.x);
            if (dd == 0.0F) continue;
            f32 t = ((p.x - a.x) * (q.y - p.y) - (p.y - a.y) * (q.x - p.x)) / dd;
            f32 u = ((p.x - a.x) * (b.y - a.y) - (p.y - a.y) * (b.x - a.x)) / dd;
            if (t < 0.0F || t > 1.0F || u < 0.0F || u > 1.0F || t >= best) continue;
            best = t;
            *hit = (Vec2){ p.x + ex * u, p.y + ey * u };
            *n = (Vec2){ mx, my };
        }
        // A wall's ends are rounded `off` out too: where two lines meet at a convex corner their moved copies leave a gap, and on a
        // stage whose walls are short (Brawl's Final Destination: 6.6 down the side, then a slope in) the ball's turn round the corner
        // would pass through it. (Smash 4's own corners are met by the moved lines first: its traces are unchanged.)
        const u8 kind = st.lines[l].kind;
        if (kind != SM_LINE_LWALL && kind != SM_LINE_RWALL) continue;
        for (s32 v = 0; v <= stage_line_nsegs(&st, l); v++) {
            const Vec2 c = stage_line_vert(&st, l, v);
            const f32 dx = b.x - a.x, dy = b.y - a.y, fx = a.x - c.x, fy = a.y - c.y;
            const f32 A = dx * dx + dy * dy, B = 2.0F * (fx * dx + fy * dy), C = fx * fx + fy * fy - off * off;
            if (!(A > 0.0F) || C <= 0.0F) continue;   // (a step that starts inside the round end isn't met by it)
            const f32 disc = B * B - 4.0F * A * C;
            if (disc < 0.0F) continue;
            const f32 t = (-B - sm_sqrtf(disc)) / (2.0F * A);
            if (t < 0.0F || t > 1.0F || t >= best) continue;
            best = t;
            *hit = (Vec2){ a.x + dx * t, a.y + dy * t };
            *n = (Vec2){ (hit->x - c.x) / off, (hit->y - c.y) / off };
        }
    }
    return best <= 1.0F;
}

bool sm4sh_weapon_out_of_blast(World *w, Vec2 p)
{
    Stage st = world_stage_view(w);
    return p.y < st.blast.bottom || p.x < st.blast.left || p.x > st.blast.right || p.y > st.blast.top;
}

// GroundModule's touches of this tick: the ground point (ground_dy above the position) against the floors, the side points (side_r
// either side at side_dy) against the walls, the top against the ceilings. The floor's touch point is the article's x at the
// line's height plus 0.01 (sp_dedede_gordo_far 425: -6.684, 0.01 on FD's floor at 0, the position -6.684, -2.986 before the bounce).
static void art_contact(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->touch = 0;
    if (d->art == S4ART_ROCKET) {
        art_rocket_contact(w, e, d);
        return;
    }
    if (sm4sh_arts_contact(w, e, d)) return;   // (Samus's bomb: sm4sh_art_samus.c)
    if (sm4sh_artd_contact(w, e, d)) return;   // (sm4sh_art_dhj.c)
    if (d->art == S4ART_WBIKE) {   // (Wario's bike finds its floor itself and goes with its rider: sm4sh_art_vet.c bike_move)
        // past the blast line it goes (a riderless bike falling off the stage was kept falling for ever, and Wario's side special could only
        // search for it after: the 2026-12-20 playtest. The game's own riderless bike stops at the edge and turns into an item (kind 120),
        // which is not ported: sp_wario_s_twice 496 .. 599; claim sm4sh.wario.bike-search)
        // (riderless only, statuses 8 and 9: a ridden one goes with its rider's KO, sm4sh_art_vet.c bike_move, sp_wario_s_ground 610)
        if (x->status >= 8 && sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
        return;
    }
    if (d->art == S4ART_SPRING) {   // the falling spring lands on the floor under it (its position is its foot): the touch of the tick it arrives
        if ((x->status == 4 || x->status == 6) && e->posture.pos.y < e->posture.pos_prev.y) {
            Vec3 q0 = e->posture.pos_prev, q1 = e->posture.pos;
            f32 hx, hy, nx, ny;
            if (art_cross(w, (Vec2){ q0.x, q0.y }, (Vec2){ q1.x, q1.y }, SM_LINE_FLOOR, &hx, &hy, &nx, &ny)) {
                x->touch |= 8;
                e->posture.pos.y = hy + 0.01F;
                x->situation = 0;
                x->speed[1] = sm4sh_art_param(w, e, 9);   // (the hop's 1.5, shown on the landing's tick: sp_sonic_hi_air 394)
            }
        }
        return;
    }
    if (d->art == S4ART_RUSH) {   // the coil lands on the floor it falls onto: 0.01 over the line, as a fighter stands (sp_rockman_hi_air 342)
        Vec3 q0 = e->posture.pos_prev, q1 = e->posture.pos;
        f32 gx, gy, gnx, gny;
        if (x->situation == 2 && q1.y < q0.y && art_cross(w, (Vec2){ q0.x, q0.y }, (Vec2){ q1.x, q1.y }, SM_LINE_FLOOR, &gx, &gy, &gnx, &gny)) {
            e->posture.pos.y = gy + 0.01F;
            x->situation = 0;
            x->speed[1] = 0.0F;
            x->touch |= 8;
        }
        return;
    }
    // Thoron's head touches any line of the stage within THORON_REACH above or under its path, or across its place (status 6 follows: thunder.mscsb
    // script_66 / 70); a beam that ran past the blast zone is gone
    if (d->art == S4ART_THUNDER && (x->status == 4 || x->status == 5) && !x->stop) {
        static const u8 kKind[4] = { SM_LINE_FLOOR, SM_LINE_LWALL, SM_LINE_RWALL, SM_LINE_CEIL };
        Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
        f32 hx, hy, nx, ny;
        for (int k = 0; k < 4 && !x->touch; k++) {
            if (art_cross(w, (Vec2){ p1.x, p1.y - THORON_REACH }, (Vec2){ p1.x, p1.y + THORON_REACH }, kKind[k], &hx, &hy, &nx, &ny)) x->touch |= 1;
            for (int sd = -1; sd <= 1 && !x->touch; sd += 2)
                if (art_cross(w, (Vec2){ p0.x, p0.y + THORON_REACH * (f32)sd }, (Vec2){ p1.x, p1.y + THORON_REACH * (f32)sd }, kKind[k], &hx, &hy, &nx, &ny))
                    x->touch |= 1;
        }
        if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, p1.y })) x->removed = 1;
        return;
    }
    if (!art_moving(d, x) || x->stop) return;
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    f32 hx, hy, nx, ny;
    if (d->art == S4ART_PKFIRE) {
        art_pkfire_contact(w, e, d, p0, p1);
        return;
    }
    if (d->art == S4ART_GIGAFIRE) {   // Arcfire's flight lands with its ground point (2 under it) on the floor: 2.01 over the line, where its main reads
        if (x->status <= 1 && p1.y < p0.y &&   // its place before it drops 3 for the pillar (sp_reflet_s_tap 418: -0.99, then 2.01)
            art_cross(w, (Vec2){ p0.x, p0.y - d->ground_dy }, (Vec2){ p1.x, p1.y - d->ground_dy }, SM_LINE_FLOOR, &hx, &hy, &nx, &ny)) {
            x->touch |= 8;
            e->posture.pos.y = x->stuck_off[1] = hy + d->ground_dy + 0.01F;
        }
        return;   // (its walls: not reached by a recording)
    }
    if (x->straight && d->art == S4ART_BSHOOT) {   // Lunar Launch's blast: its ground point, 2.5 under it, on or in a floor (on its first tick on the
        // ground, mii_g_hi 411: never listed; 1.80 over FD's floor, mii_g_ahi 412: gone; fitted, claim sm4sh.mii.lunar-launch)
        if (art_cross(w, (Vec2){ p1.x, p1.y + 0.01F }, (Vec2){ p1.x, p1.y - d->ground_dy }, SM_LINE_FLOOR, &hx, &hy, &nx, &ny)) x->touch |= 8;
        goto blast;
    }
    if (x->straight) {   // (a shot asks GroundModule 0x2722, the bullet's touch: sm4sh_weapon_collide); one with a ground point, its floor touch
        // (the water: gone on the tick it moves from 2.15 to -1.85, 4.84 to 0.84, 5.19 to 1.19 over FD's floor at 0, sp_gekkouga_hi 399, 408, 419)
        if (d->ground_dy > 0.0F && p1.y < p0.y &&
            art_cross(w, (Vec2){ p0.x, p0.y - d->ground_dy }, (Vec2){ p1.x, p1.y - d->ground_dy }, SM_LINE_FLOOR, &hx, &hy, &nx, &ny)) {
            x->touch |= 8;
            // (Link's arrow stops where its path meets the floor 0.11 up: sp_link_n_tap 338, (9.6756, 0.11) on the way from (8.4743, 0.5026))
            if (d->art == S4ART_ARROW) e->posture.pos = v3(hx, hy + d->ground_dy, p1.z);
        }
        goto blast;
    }
    if (p1.y < p0.y && art_cross(w, (Vec2){ p0.x, p0.y + d->ground_dy }, (Vec2){ p1.x, p1.y + d->ground_dy }, SM_LINE_FLOOR, &hx, &hy, &nx, &ny)) {
        x->touch |= 8;
        f32 *t = x->touch_at[3];
        t[0] = p1.x, t[1] = hy + (p1.x - hx) * (ny != 0.0F ? -nx / ny : 0.0F) + 0.01F, t[2] = nx, t[3] = ny;   // (0.01 over the line, as a fighter stands)
        // the egg stands on the floor at once, its ground point on the touch (4.01 over FD's floor: sp_yoshi_egg_far 431); the Gordo's and the
        // flowerpot's own bounce native puts them there
        if (d->art == S4ART_EGG) e->posture.pos.y = t[1] - d->ground_dy, x->situation = 0;
        // the Shot Put bounces off a floor in its flight's own code (its MSC asks only the walls' bounce): along x 0.7, across x 0.5, its
        // place 2.4 over the touch (mii_b_n 461: 2.41 over FD's floor, then (1.1137, 1.2945) less its gravity; claim sm4sh.mii.shot-put)
        if (d->art == S4ART_IRONBALL) sm4sh_art_bounce(w, e, t[0], t[1], 0.0F);
    }
    for (int sd = 0; sd < 2; sd++) {   // 2: a wall on its right, 4: on its left
        f32 o = sd == 0 ? d->side_r : -d->side_r;
        if (!(sd == 0 ? p1.x > p0.x : p1.x < p0.x)) continue;
        Vec2 a = { p0.x + o, p0.y + d->side_dy }, b = { p1.x + o, p1.y + d->side_dy };
        if (art_cross(w, a, b, SM_LINE_LWALL, &hx, &hy, &nx, &ny) || art_cross(w, a, b, SM_LINE_RWALL, &hx, &hy, &nx, &ny)) {
            u8 bit = sd == 0 ? 2 : 4;
            x->touch |= bit;
            f32 *t = x->touch_at[bit == 2 ? 1 : 2];
            t[0] = hx - o, t[1] = p1.y, t[2] = nx, t[3] = ny;
        }
    }
    if (p1.y > p0.y) {
        f32 top = d->side_dy * 2.0F - d->ground_dy;
        if (art_cross(w, (Vec2){ p0.x, p0.y + top }, (Vec2){ p1.x, p1.y + top }, SM_LINE_CEIL, &hx, &hy, &nx, &ny)) {
            x->touch |= 1;
            f32 *t = x->touch_at[0];
            t[0] = p1.x, t[1] = hy, t[2] = nx, t[3] = ny;
        }
    }
blast:;   // past the blast zone it is gone (sp_dedede_gordo_miss: the last record 3.0 above FD's bottom line, -115, falling 3.0 a tick)
    // (PK Thunder's head flies on above the top line: 240.5 over FD's floor, sp_ness_hi_ground 516; as Brawl's, brawl.pk.thunder)
    // (Link's boomerang flies on under the bottom line to its life's end: -244 under FD's floor at 562, still listed, the FX sweep's
    // link sp_s_air; claim sm4sh.link.boomerang-blast)
    if (d->art == S4ART_BOOMERANG) return;
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ p1.x, d->art == S4ART_PKTHUNDER && p1.y > 0.0F ? 0.0F : p1.y })) x->removed = 1;
}

// The bounce (the article's native 0x21 0xA at the touch point, with the surface's angle): its ground point onto the touch point,
// the speed reflected, the part along the surface times one factor and the part across it times the other, one of the status's
// bounces used (the Gordo's status int 7: 3, 2, 1 in sp_dedede_gordo_far 425, 452, 481; the hop's 1 ends it).
void sm4sh_art_bounce(World *w, Entity *e, f32 px, f32 py, f32 angle)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d) return;
    f32 sn, cs;
    sm4sh_sincos(angle, &sn, &cs);
    f32 nx = -sn, ny = cs;   // (angle = atan2(-nx, ny): the floor's (0, 1) -> 0)
    f32 vn = x->speed[0] * nx + x->speed[1] * ny, tx = x->speed[0] - vn * nx, ty = x->speed[1] - vn * ny;
    // (the Shot Put's: its group 17 columns 6 and 7, 0.7 and 0.5; claim sm4sh.mii.shot-put)
    const bool ib = d->art == S4ART_IRONBALL;
    f32 ka = sm4sh_art_param(w, e, ib ? 6u : (u32)GP_BOUNCE_ALONG), kc = sm4sh_art_param(w, e, ib ? 7u : (u32)GP_BOUNCE_ACROSS);
    x->speed[0] = tx * ka - vn * nx * kc;
    x->speed[1] = ty * ka - vn * ny * kc;
    if (ny > 0.5F) {   // a floor: the ground point on it, standing this tick
        e->posture.pos.x = px;
        e->posture.pos.y = py - d->ground_dy;
        x->situation = 0;
    } else if (ny > -0.5F) {
        e->posture.pos.x = px;
    }
    if (x->sint_hi[3] > 0) x->sint_hi[3]--;
}

// A hit this tick: the stop for the hit's hitlag (the attacker's), the side to hop to; its hit status follows the stop.
static void art_resolve(World *w, Entity *e, s8 me)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    s32 best = -1;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->attacker != me || ev->hitbox < 0 || ev->kind != SM_HEV_HIT) continue;
        const Hitbox *hb = &e->hit.hb[ev->hitbox];
        s32 n = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : sm4sh_hitlag_frames(w, sm4sh_stale_damage(w, e, hb), hb->hitlag_mul * sm4sh_elec_mul(w, hb));
        if (n > best) best = n;
        if (ev->victim >= 0 && ev->victim < w->nentities)
            x->hit_lr = (s8)(e->posture.pos.x < w->entities[ev->victim].posture.pos.x ? -1 : 1);
    }
    if (best < 0) return;
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (d && d->art == S4ART_ROCKET && art_rocket_resolve(w, e, best)) return;
    if (sm4sh_artl_is(d) && sm4sh_artl_resolve(w, e, best)) return;   // (Link's arrow and boomerang: sm4sh_art_link.c)
    if (sm4sh_artd_is(d) && sm4sh_artd_resolve(w, e, best)) return;   // (sm4sh_art_dhj.c)
    if (d && d->art == S4ART_LEAF && x->status == 1) {   // a thrown leaf that hits is gone: its box and its instance flag 4 + n (its Fly script
        for (u32 i = 0; i < w->hitlog.n; i++) {          // makes no box for it again; sp_rockman_lw_air 457, the hit at leaf 0's place and
            const HitEvent *ev = &w->hitlog.ev[i];         // box 1 alone after; claim sm4sh.rockman.leaf-fly)
            if (ev->attacker != me || ev->hitbox < 0 || ev->hitbox >= 4 || ev->kind != SM_HEV_HIT) continue;
            e->hit.hb[ev->hitbox].state = SM_HB_OFF;
            x->iflag &= ~(1u << (4 + ev->hitbox));
        }
        return;
    }
    // (PK Freeze's burst is gone with its hit on a fighter: not in the record of the hit's tick, sp_lucas_n_freeze 644, _freeze50, _freeze100; claim
    // sm4sh.damage.ice. PK Flash's hit is not recorded: it keeps the stop below)
    if (d && d->art == S4ART_PKFLASH && !strcmp(d->name, "pkfreeze") && x->status == 2) {
        bool vic = false;
        for (u32 i = 0; i < w->hitlog.n; i++) vic = vic || (w->hitlog.ev[i].attacker == me && w->hitlog.ev[i].kind == SM_HEV_HIT);
        if (vic) {
            x->removed = 1;
            x->unlisted = 1;
            hitbox_clear_all(&e->hit);
            // its burst: the game's code asks Lucas's 0x0335000C at its place, placed, size 1, as it goes (sp_lucas_n_freeze / 50 / 100 644,
            // the tick of its hit; claim sm4sh.damage.ice)
            Entity *o = article_owner(w, e);
            if (o) {
                u32 ev[12];
                memset(ev, 0, sizeof ev);
                const f32 one = 1.0F;
                ev[0] = S4CODE_PLACE, ev[1] = 0x0335000Cu, ev[2] = (u32)S4CODE_JOINT_WORLD;
                memcpy(&ev[3], &e->posture.pos.x, 4), memcpy(&ev[4], &e->posture.pos.y, 4), memcpy(&ev[5], &e->posture.pos.z, 4), memcpy(&ev[9], &one, 4);
                ev[11] = sm4sh_code_fx_handle(w->tick, (s32)(e - w->entities));
                sim_emit(w, o, S4_EV_CODE_FX, ev, 12);
            }
            return;
        }
    }
    // (Greninja's full Water Shuriken takes the stop and flies on, its box hitting again at its rate: 453, 461, 469, its last box at 475,
    // sp_gekkouga_n_hold_hit; the part-charged one is gone with its hit, sp_gekkouga_n_hit 406)
    if (d && (d->hit_status == -2 || (d->art == S4ART_GSHURIKEN && x->status == 4))) {   // it takes the stop and goes on (the Phantom: 19 ticks of hitlag on its hit, then its motion again, sp_zelda_lw_max_near 481 .. 500)
        x->stop = (u8)(best > 255 ? 255 : best);
        // (the shuriken's stop is 3 ticks at each hit, its pulls' (0.735 damage, Fox's hitlag 0) and its last box's (9.45, Fox's 12) alike:
        // sp_gekkouga_n_hold_hit 453 .. 455, 475 .. 477; fitted, the game's code)
        if (d->art == S4ART_GSHURIKEN) x->stop = 3;
        // (Wario's bike: its rider takes the same stop, his motion held with the bike's: sp_wario_s_ground 460 .. 465, hitlag 6 .. 1)
        Entity *ro = d->art == S4ART_WBIKE ? article_owner(w, e) : NULL;
        if (ro && ro->kind == SM_KIND_FIGHTER && ro->game == SM_GAME_SM4SH && sm4sh_cext(ro)->status == sm4sh_char(w, ro)->msc_first + 0x12)
            sm4sh_ext(ro)->stop_attack = x->stop;
        return;
    }
    if (d && d->art == S4ART_THUNDER && x->status >= 3) return;   // (Arcthunder's blast and Thoron's beam stay through their hits: Thoron's box
                                                                   // hits Fox every 4 ticks, its rehit rate, sp_reflet_n_full 635 .. 647)
    if (d && d->art == S4ART_THUNDER && x->status == 2) {   // Arcthunder's shot bursts on its hit, no stop: the blast (status 3) and its first main on the hit's
        status_change(w, e, 3);                              // tick, its boxes a new attack (they hit Fox again on the next tick, then every 6: sp_reflet_n_arc 571,
        for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);   // 572, 578 ..; life 36 read 35 at 571; claim sm4sh.reflet.arcthunder)
        sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
        sm4sh_weapon_place(w, e);
        return;
    }
    if (d && d->art == S4ART_PKFIRE) {   // PK Fire's bullet becomes the pillar on its hit, no stop: status 1 and its first main on the hit's tick, the pillar's
        if (x->status != 0) return;      // boxes a new attack (Fox hit by the bullet at 422 and the pillar at 423, then every 11: sp_ness_s_pillar)
        status_change(w, e, 1);
        if (!pkf_mii(d)) e->posture.pos.y += pkf_param(w, e, d, 0);   // (its rise over the bullet: its init's add_pos, sm4sh_msc_sys_art.c; the Gunner's
                                                                       // init runs it: mii_g_as 431, 2 over the bullet's place on the hit's tick)
        // (its first record keeps the bullet's situation: the ground on the bullet's own first tick, sp_ness_s_pillar 422, the air after, _air_pillar 435)
        for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
        if (pkf_mii(d)) sm4sh_msc_slot(w, e, S4MSC_SLOT_CONTROL);   // (the Gunner's: its init, the rise, on the hit's tick)
        sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
        sm4sh_weapon_place(w, e);
        return;
    }
    // Robin's Arcfire flight becomes the pillar where it hits a fighter, no stop: status 2 (motion 8) and its first main on the hit's tick, at the
    // hit's place, where it then sinks at its column 4 (0.1) a tick; the pillar's boxes a new attack (the FX sweep's reflet sp_s, the game trace: the
    // flight's hit on Fox at 440, the pillar listed there at (57.9, 14.1) that tick, 13.7 at 444; Fox hit again at 441, then every 8). Before, the
    // flight went on through him onto the floor 27 further on: the 2026-12-28 evening playtest's "the shot isn't fired, it travels down in a
    // straight line" (claim sm4sh.reflet.arcfire-hit)
    if (d && d->art == S4ART_GIGAFIRE) {
        if (x->status != 1) return;
        status_change(w, e, 2);
        x->stand_air = 1;
        for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
        sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
        sm4sh_weapon_place(w, e);
        return;
    }
    if (d && d->pierce) return;   // (the flowerpot flies on through the one it hit, no stop: nrm_murabito_dash 392 .. 394)
    if (d && d->art == S4ART_HADOKEN) {   // the Hadoken is in the record of its hit's tick and gone from the next (sp_ryu_n_hit 441 / 442; no stop on it)
        x->hit_pending = 1;
        return;
    }
    if (d && d->hit_status < 0) {   // a shot with no hit status ends on its hit (the bindball: gone the tick after, sp_mewtwo_lw_hit 393)
        x->removed = 1;
        return;
    }
    if (d && d->art == S4ART_CRASH) {   // the bomb sticks at once, no stop (its box's hitlag is 0), on the victim's virtual hit node of the hurtbox it touched
        if (x->status != 0) return;     // (claim sm4sh.hit.virtual-node; crash_ride)
        for (u32 i = 0; i < w->hitlog.n; i++) {
            const HitEvent *ev = &w->hitlog.ev[i];
            if (ev->attacker != me || ev->kind != SM_HEV_HIT || ev->victim < 0 || ev->victim >= w->nentities) continue;
            const Entity *v = &w->entities[ev->victim];
            x->stuck_vic = ev->victim;
            x->stuck_node = (s8)(sm4sh_hit_node_row(w, v, ev->other) + 1);
            x->stuck_off[0] = (e->posture.pos.x < v->posture.pos.x ? -1.818F : 1.818F);   // (no node: the fit of a standing Fox's chest hit, sp_rockman_s_far 449)
            x->stuck_off[1] = 7.393F;
            x->stuck_off[2] = -0.538F;
            crash_ride(w, e, v);
            break;
        }
        status_change(w, e, d->hit_status);
        for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
        run_main(w, e);   // (its first main, which loads the stuck life 120 less 1: read 119 on the tick it sticks, sp_rockman_s_far 449)
        sm4sh_weapon_place(w, e);
        return;
    }
    if (d && (d->art == S4ART_SMISSILE || d->art == S4ART_HMISSILE)) {   // Samus's Super Missile (her homing Missile too) explodes on its hit at once: its status 1 on the hit's tick, no stop (sp_samus_s_ground 452)
        if (x->status != 0) return;
        status_change(w, e, d->hit_status);
        sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
        x->straight = 0;
        x->speed[0] = x->speed[1] = 0.0F;
        return;
    }
    if (d && d->art == S4ART_SBOMB && x->status != 0) {   // Samus's bomb's blast is gone with its hit (sp_samus_lw_touch 523, _hit 541: not in the next record)
        x->removed = 1;
        return;
    }
    if (d && (d->art == S4ART_EGG || d->art == S4ART_SBOMB || d->art == S4ART_GRENADE || d->art == S4ART_GBOMB)) {   // the flying egg breaks on its hit at once, no stop: its break status and that status's main on the hit's tick,
        if (d->art == S4ART_EGG && x->status != d->shoot_status) return;
        if (d->art == S4ART_GRENADE && x->status != 0) return;   // (the Gunner's grenade the same: its blast on the contact's tick, mii_g_an3_art 470)
        if (d->art == S4ART_GBOMB && x->status != 0) {   // (his bomb's blast is gone with its hit: mii_g_alw2_art 466)
            x->removed = 1;
            return;
        }
        if (d->art == S4ART_GBOMB) x->iint[10] = 0;   // the explosion's box placed in that tick's record (sp_yoshi_egg_hit 394; it hits at 395; claim sm4sh.egg.hit)
        // (Samus's bomb the same: its fuse's box touching Fox explodes it on that tick, the blast hitting him on the next, sp_samus_lw_touch 522 / 523)
        status_change(w, e, d->hit_status);
        for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);   // (the explosion is a new attack: it hits the one the flight hit)
        sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
        sm4sh_weapon_place(w, e);
        return;
    }
    x->stop = (u8)(best > 255 ? 255 : best);
    x->hit_pending = 1;
}

// A ported article's motion change: at once (its frame 0 on the call's tick, 1 on the next: sp_dedede_gordo_far 408 / 409, 536).
void sm4sh_art_motion(World *w, Entity *e, s32 motion, f32 rate)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    motion_start(w, e, motion);
    if (rate > 0.0F) x->rate = rate;
    x->motion_changed = 0;
}

// Whether `owner` has a live ported article `article` (ArticleModule's can_generate answers 0 then: Dedede's second side special while
// the first Gordo bounces, sp_dedede_gordo_twice 470, takes its empty-handed status 0x169).
bool sm4sh_art_alive(World *w, const Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        // (a held charge shot counts: Greninja's shot status lets the shuriken go only while it exists, sp_gekkouga_n_hold 345)
        if (d && (d->art || sm4sh_cwext(e)->held) && d->article == article) return true;
    }
    return false;
}

// The owner still holds a live ported article of that number: one not let go (Yoshi's egg: is_exist reads 0 once 0x2719 threw it, its flight
// and break left to it, so the next Egg Throw makes its own egg while the last flies: sp_yoshi_hi_spam 442 `20: 2717 1 -> 0` with the egg of 400
// out, then 2710; claim sm4sh.yoshi.hi-egg-exist)
bool sm4sh_art_held_alive(World *w, const Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art && d->article == article && sm4sh_cwext(e)->status == d->first_status && !sm4sh_cwext(e)->shoot_pending) return true;
    }
    return false;
}

// The status of the owner's first live ported article of that number (-1: none)
s32 sm4sh_art_status_of(World *w, const Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art && d->article == article) return sm4sh_cwext(e)->status;
    }
    return -1;
}

u32 sm4sh_art_count(World *w, const Entity *owner, s32 article)
{
    u32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art && d->article == article) n++;
    }
    return n;
}

bool sm4sh_art_remove(World *w, Entity *owner, s32 article)
{
    bool any = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art >= S4ART_RUSH && d->article == article) sm4sh_wext(e)->removed = 1, any = true;   // (Mega Man's only: the older ports ignore the call, as recorded)
    }
    return any;
}

bool sm4sh_art_take(World *w, Entity *owner, s32 article)
{
    bool any = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art && d->article == article) sm4sh_wext(e)->removed = 1, any = true;
    }
    return any;
}

bool sm4sh_art_take_held(World *w, Entity *owner, s32 article)
{
    bool any = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art && d->article == article && sm4sh_wext(e)->status == d->first_status) sm4sh_wext(e)->removed = 1, any = true;
    }
    return any;
}

// The owner's status changed: a ported article still held (status 0) is dropped when the owner leaves the status it was made in
// (sp_dedede_gordo_cut 383: Fox's dash attack takes Dedede out of the throw; the Gordo goes to status 5 on that tick and to status 2
// on the next, credited to Fox; claim sm4sh.gordo.cut), or goes if it has no drop status.
static void art_owner_status(World *w, Entity *owner, s32 to)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        Sm4shWeaponExt *x = sm4sh_wext(e);
        if (!d || !d->art || art_shot(d) || d->stand || x->status != d->first_status || x->gen_status == to) continue;   // (a shot flies on: the water through Greninja's 0x15f, sp_gekkouga_hi 406)
        if (sm4sh_artk_is(d)) continue;   // (Pikachu's cloud and bolts go by their own rules: sm4sh_art_pika.c)
        if (sm4sh_ride_is(d)) continue;   // (and Villager's balloons and helmet: sm4sh_ride_owner_status)
        if (sm4sh_arti_is(d)) continue;   // (and the captures' star, egg and hat: sm4sh_art_inhale.c)
        if (d->art == S4ART_LEAF) continue;   // (the Leaf Shield stays over him when his special ends: sp_rockman_lw_throw 438 .., its own life ends it)
        if (d->art == S4ART_DEIN_S || d->art == S4ART_SBURST_S || d->art == S4ART_BLAST) continue;   // (Din's Fire's explosion lives its life out: sp_zelda_s_dein 460 .. 518, Zelda in Wait from 494)
        if (d->art == S4ART_RCLOWN) continue;   // (Bowser Jr.'s falling car falls on through his SpecialHi's next statuses: sp_koopajr_hi_attack 430 .. 435)
        // (Villager's articles stay: the rocket waits for his shoot, the seed for his plant, the sprout stands on its own)
        if ((d->art >= S4ART_ROCKET && d->art <= S4ART_TREE) || d->art == S4ART_STUMP) continue;
        if (d->art == S4ART_ESA) continue;   // (Pac-Man's Power Pellet lives through his SpecialS statuses: sm4sh_art_dhj.c esa_move)
        if (d->art == S4ART_BBALL) continue;   // (his held bowling ball goes with his forward smash's three statuses itself: sm4sh_art_dhj.c)
        if (d->art == S4ART_ASHOOTER || d->art == S4ART_HKNUCKLE || d->art == S4ART_GRENADE || d->art == S4ART_GBOMB) continue;
        if (d->art == S4ART_HOOP) continue;   // (Wii Fit Trainer's hoop rides her up special's three statuses: sp_wiifit_hi_hoop 404 .. 452)   // (the Gunner's grenade and bomb too: mii_g_an3_art 465; Mega Man's Air Shooter rises on after his landing: sp_rockman_uair_far 413 ..)
        if (d->art == S4ART_HYDRANT || d->art == S4ART_HWATER) continue;   // (Pac-Man's hydrant and its water live their own lives: sp_pacman_lw 485, the
                                                                            // water on through his Fall; sm4sh_art_more.c)
        if (d->drop_status < 0) {
            x->removed = 1;
            continue;
        }
        // dropped: its drop status at once, then (the next tick, the collide phase) its thrown status, credited to the one whose hit
        // made the owner let go
        const Sm4shDamageLog *l = &sm4sh_cext(owner)->dlog;
        x->drop_to = (s8)(l->attacker >= 0 ? article_credit(w, l->attacker) : -1);
        x->drop_pending = 1;
        status_change(w, e, d->drop_status);
        x->main_stopped = 1;   // (the owner's hit stops it on that tick: its main takes no life, sp_dedede_gordo_cut 383)
        sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
        x->main_stopped = 0;
    }
}

// SHOOT_ARTICLE from the owner's game script (the motion update, before the articles' own update): the held one is let go at its next update.
void sm4sh_art_shoot_later(World *w, Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        // (Greninja's shuriken is let go out of its charge, status 1: sp_gekkouga_n_tap 399)
        const bool held = d && (sm4sh_wext(e)->status == d->first_status || (d->art == S4ART_GSHURIKEN && sm4sh_wext(e)->status == 1));
        if (d && d->art && d->article == article && d->shoot_status >= 0 && held && !sm4sh_wext(e)->shoot_pending)
            sm4sh_wext(e)->shoot_pending = 1;
    }
}

bool sm4sh_art_shoot_now(World *w, Entity *owner, s32 article)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    for (u32 i = 0; ch && i < ch->nweapons; i++)
        if (ch->weapons[i].article == article && ch->weapons[i].art == S4ART_ARROW) {
            // Link's arrow: let go inside his main, its shoot status, init and main on the call's tick (sp_link_n_charge 345: `20: 2719 1`, then the arrow's
            // `18: 9 -> 1` and its init's speed at once; life 39 on that record); shown at its place, unmoved, on that tick (sm4sh_art_link.c)
            Entity *e = art_of(w, owner, article);
            if (!e || sm4sh_wext(e)->status != ch->weapons[i].first_status) return true;
            sm4sh_artl_shoot(w, e, &ch->weapons[i]);
            status_change(w, e, ch->weapons[i].shoot_status);
            sm4sh_msc_slot(w, e, S4MSC_SLOT_CONTROL);
            sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
            sm4sh_wext(e)->shoot_pending = 2;
            return true;
        }
    for (u32 i = 0; ch && i < ch->nweapons; i++)
        if (ch->weapons[i].article == article && ch->weapons[i].art == S4ART_GSHURIKEN) {
            // Greninja's Water Shuriken: let go inside his main (his 0x158 / 0x15A's 0x2719(0)), its shot status's init and main inside the call
            // (sp_gekkouga_n_tap 399 `20: 2719 0`, the shuriken's `18: 9 -> 2` under it); shown at its place, unmoved, on that tick, with no update of
            // its own after the call; the next tick's a whole one (life 16 then 15: 399, 400; sm4sh_art_samus.c)
            Entity *e = art_of(w, owner, article);
            if (!e || sm4sh_wext(e)->status > 1 || sm4sh_wext(e)->shoot_pending) return true;
            const Sm4shWeaponDef *d = &ch->weapons[i];
            sm4sh_arts_shoot(w, e, d);
            status_change(w, e, sm4sh_arts_shoot_status(e, d));
            sm4sh_msc_slot(w, e, S4MSC_SLOT_CONTROL);
            sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
            sm4sh_wext(e)->shoot_pending = 3;
            return true;
        }
    for (u32 i = 0; ch && i < ch->nweapons; i++)
        if (ch->weapons[i].article == article && ch->weapons[i].art == S4ART_LEAF) {
            if (sm4sh_art_shoot(w, owner, article)) {   // (its main of this tick was the shoot's: life 59 of 60 on the record, sp_rockman_lw_throw 460)
                Entity *e = art_of(w, owner, article);
                if (e) {   // (and its status 1 init, leafshield.mscsb script_56: column 3 along its facing, 2.3 on that record)
                    Sm4shWeaponExt *x = sm4sh_wext(e);
                    x->speed[0] = sm4sh_art_param(w, e, 3) * (f32)x->lr, x->speed[1] = 0.0F;
                    x->shoot_pending = 2;
                }
            }
            return true;
        }
    return false;
}

bool sm4sh_art_shoot(World *w, Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (!d || !d->art || d->article != article || d->shoot_status < 0) continue;
        // only a held one (status 0) is let go: a motion change that inherits the frame replays the motion's script from its start in
        // the sim, and Dedede's landing in the air throw (sp_dedede_gordo_air 424) set the throw's flag again: the game asks no second
        // shoot there (claim sm4sh.gordo.shoot)
        if (sm4sh_wext(e)->status != d->first_status && !(d->stand && sm4sh_wext(e)->status == 1)) return false;   // (the Phantom: from its charge status 1)
        if (d->shoot_float) sm4sh_wext(e)->ifloat[4] = sm4sh_work_float(w, owner, d->shoot_float);   // (its charge level, read by status 2: 7 in
                                                                                                    // sp_zelda_lw_max 507, 0 in sp_zelda_lw 399)
        // (a standing one reads its owner's situation at the shoot in its instance int 7: the Phantom's air attack is 2, sp_zelda_lw_air 411; one made
        // in the air and let go after Zelda landed reads 0, sp_zelda_lw_air_hold 432; claim sm4sh.zelda.phantom-air)
        if (d->stand) sm4sh_wext(e)->iint[7] = owner->situation == SM_GROUND ? 0 : 2;
        status_change(w, e, d->shoot_status);
        sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
        return true;
    }
    return false;
}

static Entity *art_of(World *w, const Entity *owner, s32 article)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art && d->article == article) return e;
    }
    return NULL;
}

// Mega Man's Leaf Shield up over him (status 0, not thrown): his attacks' pres go to its throw then (claim sm4sh.rockman.leaf-attack)
bool sm4sh_rockman_leaf_up(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_LEAF && sm4sh_wext(e)->status == 0) return true;
    }
    return false;
}

void sm4sh_art_spawn_from(World *w, Entity *art, s32 article)
{
    Entity *o = article_owner(w, art);
    if (!o || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_SM4SH) return;
    sm4sh_weapon_generate(w, o, article);
    Entity *n = art_of(w, o, article);
    if (!n || n == art) return;
    n->posture.pos = n->posture.pos_prev = art->posture.pos;
    sm4sh_wext(n)->lr = sm4sh_wext(art)->lr;
    n->posture.facing = art->posture.facing;
}

// --- Sonic's spring under a falling fighter (claim sm4sh.sonic.spring-bounce; sp_sonic_hi_spring 486 / 604, sp_sonic_hi_fox_jump 463) ---------
// A fighter falling (Fall, FallAerial, Jump, JumpAerial) into the standing spring's area (its status 1 or 3) is put on the spring's top (its x,
// its y plus column 2, 10.5) in common status 0xCA: JumpFront with the jump's energies from rest, the gravity energy at 1.925 + 25 x the
// fighter's gravity (Sonic 4.175 for 0.09, Fox 6.675 for 0.19; Mega Man on Rush Coil 4.602 for 0.1071 the same law: three recordings,
// fitted), to the motion's end (38 frames for Sonic, 40 for Fox), then Fall. The spring plays its spring status (3) again. The area: caught at
// 12.38 over the spring and 6.96 to the side, not at 13.14 over it (the same as Ultimate's, ult.spring.area: 12.5 high, 8.5 either side).
#define SPRING_AREA_TOP 12.5F
#define SPRING_AREA_HALF_W 8.5F
#define SPRING_SPEED_BASE 1.925F
#define SPRING_SPEED_PER_GRAVITY 25.0F
#define SPRING_JUMP_STATUS 0xCA   // (the common status the Pac-Man trampoline's other fighter jumps off in: sm4sh_art_dhj.c tramp_ride_other)

bool sm4sh_spring_catch(World *w, Entity *f)
{
    if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_SM4SH || f->situation == SM_GROUND) return false;
    Sm4shExt *fx = sm4sh_ext(f);
    if (fx->status != S4ST_FALL && fx->status != S4ST_FALL_AERIAL && fx->status != S4ST_JUMP && fx->status != S4ST_JUMP_AERIAL) return false;
    if (fx->captured || fx->stopped || !(f->posture.pos.y < f->posture.pos_prev.y)) return false;   // (falling)
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *s = &w->entities[i];
        if (!sm4sh_is_weapon(s) || sm4sh_wext(s)->removed) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, s);
        Sm4shWeaponExt *sx = sm4sh_wext(s);
        if (!d || d->art != S4ART_SPRING || (sx->status != 1 && sx->status != 3)) continue;
        f32 dx = sm_absf(f->posture.pos.x - s->posture.pos.x), dy = f->posture.pos.y - s->posture.pos.y;
        if (dx > SPRING_AREA_HALF_W || dy < 0.0F || dy > SPRING_AREA_TOP) continue;
        f->posture.pos.x = s->posture.pos.x;
        f->posture.pos.y = s->posture.pos.y + sm4sh_art_param(w, s, 2);
        const u8 jumps = fx->jump_count;
        sm4sh_change_status(w, f, SPRING_JUMP_STATUS);
        fx->prev_status = SPRING_JUMP_STATUS - 1;   // (entered through common status 0xC9, which lasts no tick: the trace's prev_state 201, 486 / 463)
        sm4sh_sflag_set(fx, S4_SF_JUMP_MINI, false);
        sm4sh_change_kinetic(w, f, S4KT_JUMP);
        fx->kinetic_type = S4KT_JUMP;
        for (int k = 0; k < S4_KE_COUNT; k++) if (k != S4_KE_GRAVITY) fx->en[k].speed[0] = fx->en[k].speed[1] = 0.0F;
        fx->en[S4_KE_GRAVITY].speed[0] = 0.0F;
        fx->en[S4_KE_GRAVITY].speed[1] = SPRING_SPEED_BASE + SPRING_SPEED_PER_GRAVITY * sm4sh_fp_plain(w, f, SM4SH_FP_GRAVITY);
        sm4sh_change_motion(w, f, S4M_JUMP_F, 0.0F, 1.0F);
        fx->jump_count = jumps;   // (the jumps stay as they were: Fox's 1 after his own jump, 463)
        status_change(w, s, 3);
        return true;
    }
    return false;
}

bool sm4sh_art_is(World *w, const Entity *owner, s32 article, u8 art)
{
    const Entity *e = art_of(w, owner, article);
    const Sm4shWeaponDef *d = e ? sm4sh_weapon_def(w, e) : NULL;
    return d && d->art == art;
}

bool sm4sh_art_status_only(World *w, Entity *owner, s32 article, s32 status)
{
    Entity *e = art_of(w, owner, article);
    if (!e) return false;
    status_change(w, e, status);
    return true;
}

void sm4sh_art_set_status(World *w, Entity *e, s32 status)
{
    status_change(w, e, status);
    run_main(w, e);
}

bool sm4sh_art_status(World *w, Entity *owner, s32 article, s32 status)
{
    if (sm4sh_ride_status(w, owner, article, status)) return true;   // (Villager's balloons let go: sm4sh_art_dhj.c)
    Entity *e = art_of(w, owner, article);
    if (!e) return false;
    status_change(w, e, status);
    sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
    return true;
}

bool sm4sh_art_owner_motion(World *w, Entity *owner, s32 article, s32 motion)
{
    Entity *e = art_of(w, owner, article);
    if (!e) return false;
    sm4sh_art_motion(w, e, motion, 1.0F);
    return true;
}

f32 sm4sh_art_motion_end(const World *w, const Entity *e)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d || !d->limb_clip || x->motion < 0 || (u32)x->motion >= d->nmotions || !d->limb_clip[x->motion]) return 0.0F;
    return world_clip(w, d->limb_clip[x->motion])->length;
}

void sm4sh_trace_items(const World *w, FILE *o)
{
    s32 order[SM_MAX_ENTITIES], n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->unlisted) continue;
        s32 k = n++;
        while (k > 0 && w->entities[order[k - 1]].art.id > e->art.id) order[k] = order[k - 1], k--;
        order[k] = i;
    }
    bool luma = sm4sh_tico_listed(w);   // (Rosalina's Luma, a companion fighter of ours, is the game's item 0: listed first, sm4sh_tico.c)
    if (luma) {
        fputs(",\"items\":[", o);
        sm4sh_tico_trace_row(w, o);
    }
    for (s32 j = 0; j < n; j++) {
        const Entity *e = &w->entities[order[j]];
        const Sm4shWeaponExt *x = sm4sh_cwext(e);
        s32 owner = article_credit_port(w, order[j]);
        const Sm4shWeaponDef *od = sm4sh_weapon_def(w, e);
        if (od && (od->art == S4ART_BLADE || od->art == S4ART_LBOMB || od->art == S4ART_TURNIP || od->art == S4ART_DISCARD || od->art == S4ART_SGRENADE || od->art == S4ART_GYRO)) owner = -1;   // (an item: the probe reads no owner, sp_rockman_n_fwd 386)
        if (x->mitem) owner = -1;   // (a match item too, in a hand or thrown: item_bat_fox 1157 .. 1430)
        // (a motion begun in a stop reads its unstepped -1 until it steps: the launched Fire Hydrant, sp_pacman_lw_smash 482 .. 491; the duck's -7 start
        // reads 0)
        fprintf(o, "%s{\"id\":%u,\"kind\":%d,\"owner\":%d,\"state\":%d,\"anim_frame\":%.9g", j || luma ? "," : ",\"items\":[", e->art.id,
                e->art.kind, owner, x->mitem ? sm4sh_item_trace_state(w, e) : x->status, x->frame < 0.0F && !x->stop ? 0.0F : x->frame);
        put_v3(o, "pos", e->posture.pos);
        // (a ported article's fall is a gravity energy of its own, not the flight energy the probe reads: its y reads 0, sp_dedede_gordo_*;
        // a straight shot's is the flight's, sp_dedede_hi_star 470)
        const Sm4shWeaponDef *wd = sm4sh_weapon_def(w, e);
        f32 vy = wd && wd->art && wd->art != S4ART_EGG && wd->art != S4ART_BOOMERANG && wd->art != S4ART_SPRING && wd->art != S4ART_RUSH && wd->art != S4ART_ESA && !sm4sh_arts_is(wd) && !sm4sh_artd_is(wd) && wd->art != S4ART_KAMINARI && wd->art != S4ART_JOLT && wd->art != S4ART_SPITSTAR && !sm4sh_ride_is(wd) && (!x->straight || wd->art == S4ART_PKFLASH) ? 0.0F : x->speed[1];   // (Rush Coil's fall reads too: -0.05 .. at sp_rockman_hi_air 331)   // (the egg's flight is one energy, a straight shot's is the flight's: their y reads, sp_yoshi_egg_far, sp_dedede_hi_star 470)
        if (wd && wd->art == S4ART_WBIKE) vy = sm4sh_artv_trace_vy(w, e);
        if (wd && wd->art == S4ART_TREE) vy = 0.0F;   // (the bounding trunk's fall is its gravity's energy: the probe's y reads 0, sp_murabito_lw_hit 799 ..)
        fprintf(o, ",\"vel\":[%.9g,%.9g],\"facing\":%d,\"ground\":%s,\"lifetime\":%d,\"hitlag\":%d", wd && wd->art == S4ART_WBIKE ? sm4sh_artv_trace_vx(w, e) : x->speed[0], vy,
                x->held && wd && wd->charge_status ? 0 : x->lr, x->situation == 0 ? "true" : "false", wd && (wd->art == S4ART_CAN || wd->art == S4ART_CLAY) ? -1 : x->iint[4], x->stop);   // (the can's life is its MSC's int 4; the probe's field reads -1)
        fputs(",\"hitboxes\":[", o);
        int nh = 0;
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            const Hitbox *hb = &e->hit.hb[i];
            if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW) continue;
            // (the probe lists two of the Leaf Shield's four boxes, ids 0 and 1, in every record; the other two hit too (Fox at the third leaf's
            // place, sp_rockman_lw_throw 507): written as the probe sees them; claim sm4sh.rockman.leaf-boxes)
            if (wd && wd->art == S4ART_LEAF && i >= 2) continue;
            fprintf(o, "%s{\"id\":%u,\"bone\":%d", nh++ ? "," : "", i, x->hb_joint[i]);
            put_v3(o, "pos", hb->pos);
            fprintf(o, ",\"size\":%.9g,\"damage\":%.9g,\"angle\":%d,\"kbg\":%d,\"bkb\":%d,\"wkb\":%d", hb->radius, wd && wd->art && wd->art != S4ART_WBIKE ? hb->damage * x->atk_mul : hb->damage,
                    hb->angle, (s32)hb->kbg, (s32)hb->bkb, (s32)hb->wkb);
            Vec3 d = hb->shape == SM_SHAPE_CAPSULE ? v3_sub(hb->pos_prev, hb->pos) : hb->state == SM_HB_FIRST ? v3(0.0F, 0.0F, 0.0F)
                                                                                                             : v3_sub(hb->pos, hb->pos_prev);
            fprintf(o, ",\"x\":{\"sm4sh.radius\":%.9g", x->size_mul > 0.0F ? hb->radius * x->size_mul : hb->radius);
            put_v3(o, "sm4sh.sweep", d);
            fputs("}}", o);
        }
        fprintf(o, "],\"x\":{\"sm4sh.motion\":%d,\"sm4sh.situation\":%d", x->motion, x->situation);
        put_v3(o, "sm4sh.prev_pos", e->posture.pos_prev);
        fprintf(o, ",\"sm4sh.work_int\":[%d,%d,%d,%d,%d,%d]}}", x->iint[0], x->iint[1], x->iint[2], x->iint[3], x->iint[4],
                x->iint[5]);
    }
    if (n || luma) fputc(']', o);
}

// --- Duck Hunt's duck -------------------------------------------------------------------------------------------------
// The game keeps a weapon of kind 268 (owner: the fighter) from the first tick to the end of the match; the probe lists it in the
// items (claim sm4sh.duckhunt.resident-item). It does nothing a hit sees, except for his specials' shots (below: claim sm4sh.duckhunt.duck-shot) and the three smashes: their boxes (the body's
// ACMD) are the duck's, which gets its place from the animation 5 ticks after the box is made, and until then the box reads 0 and
// hits nothing (claim sm4sh.duckhunt.smash-delay). The duck's own motion (its trace field) is a table of the smashes' kinds.

enum { S4_DUCK_KIND = 268, S4_DUCK_LIFE = 7 };

static Entity *duck_of(World *w, const Entity *owner)
{
    s32 oi = entity_index(w, owner);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || e->art.kind != S4_DUCK_KIND) continue;
        if (article_credit(w, i) == oi) return e;
    }
    return NULL;
}

void sm4sh_duck_ensure(World *w)
{
    // (after the match's fighters: an entity's slot is its index, the fighters come first)
    s32 nf = 0;
    for (s32 i = 0; i < w->nentities; i++) nf += w->entities[i].kind == SM_KIND_FIGHTER;
    if (nf < 2 || sim_ofc(w)->entity_cap - w->nentities < 4) return;   // (and leave the weapons their slots in a match with a small cap)
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_SM4SH || !sm4sh_char(w, o)->duck || duck_of(w, o)) continue;
        const Sm4shChar *ch = sm4sh_char(w, o);
        s32 def = -1;
        for (u32 k = 0; k < ch->nweapons; k++)
            if (ch->weapons[k].resident) def = (s32)k;
        if (def < 0) continue;
        u32 mine = 0;
        for (s32 k = 0; k < w->nentities; k++)
            if (sm4sh_is_weapon(&w->entities[k]) && w->entities[k].art.kind == S4_DUCK_KIND) mine++;
        // (its spawn number: the trace's items count them from 0 and the harness has numbered the entrance's weapons past them)
        u32 *serial = sm4sh_weapon_serial(w);
        if (*serial <= mine) *serial = mine + 1;   // (outside the harness nothing numbered it: later weapons must not share its number)
        Entity *e = article_spawn(w, &kSm4shGame, o, S4_DUCK_KIND, mine, 0);
        if (!e) return;
        memset(e->game_ext, 0, sizeof e->game_ext);
        Sm4shWeaponExt *x = sm4sh_wext(e);
        x->magic = S4_WEAPON_MAGIC;
        x->def = (u8)def;
        x->chr = o->fighter.chr;
        x->lr = -1;
        x->situation = 2;
        x->status = x->prev_status = 0;
        x->next_status = -1;
        x->motion = -1;
        x->frame = -7.0F;   // (made on tick 0, the probe lists it from tick 4: 0 on ticks 4 to 6, then a frame a tick)
        x->rate = 1.0F;
        e->posture.facing = x->lr;
        e->posture.pos = e->posture.pos_prev = o->posture.pos;
        e->situation = SM_AIR;
    }
}

// The smashes' motion kinds and the duck's own (claim sm4sh.duckhunt.smash-duck: up smash 28, down smash 32, forward smash 16).
static s32 duck_motion_of_status(s32 status)
{
    switch (status) {
    case S4ST_ATTACK_HI4_START: case S4ST_ATTACK_HI4: return 28;
    case S4ST_ATTACK_LW4_START: case S4ST_ATTACK_LW4: return 32;
    case S4ST_ATTACK_S4_START: case S4ST_ATTACK_S4: return 16;
    default: return -1;
    }
}

// The specials that shoot (statuses 0x152 the can's and 0x153 the clay's, on the ground and in the air): the duck's motion becomes 4 / 8, its frame
// running on, and it lists its shot's box at (0, 0, 0), hitting nothing, until a shot places it (sp_duckhunt_n_throw 300 .., sp_duckhunt_s_miss
// 300 .., sp_duckhunt_s_air 314; claim sm4sh.duckhunt.duck-shot)
enum { S4_DUCK_SPECIAL_N = 0x152, S4_DUCK_SPECIAL_S = 0x153 };

// Its shot's box: no script has it (the game's code): the probe's (1.8 damage at 60, size 4.3 growth 10 base 10 for the clay's, size 6 growth 100
// base 30 for the can's; hitlag x2, both situations)
static void duck_shot_box(World *w, Entity *d, f32 size, u32 kbg, u32 bkb)
{
    u32 a[2 + 22] = { 0, SM4SH_NO_TARGET };
    const f32 dmg = 1.8F, lag = 2.0F, sdi = 1.0F;
    memcpy(&a[2 + 3], &dmg, 4);
    a[2 + 4] = 60, a[2 + 5] = kbg, a[2 + 7] = bkb;
    memcpy(&a[2 + 8], &size, 4);
    memcpy(&a[2 + 14], &lag, 4);
    memcpy(&a[2 + 15], &sdi, 4);
    a[2 + 16] = 1, a[2 + 21] = 3;
    weapon_hitbox(w, d, OP_HITBOX, a, (u32)(sizeof a / sizeof a[0]));
    Hitbox *hb = &d->hit.hb[0];
    hb->pos = hb->pos_prev = v3(0.0F, 0.0F, 0.0F);
    hb->state = SM_HB_FIRST;
    sm4sh_wext(d)->atk_off = 1;
    sm4sh_wext(d)->atk_mul = 1.0F;
    d->art.flags = (article_flags(d) & ~(u32)SM_ARTF_PROJECTILE) | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE;   // (its hit leaves it: no shot of its own)
}

void sm4sh_duck_motion(World *w, Entity *fighter, s32 motion)
{
    Entity *d = duck_of(w, fighter);
    if (!d) return;
    sm4sh_wext(d)->motion = motion;
    sm4sh_wext(d)->frame = 0.0F;
}

// A shot: its box at that place for that tick's hits (a new attack each), the duck there too; between shots the box stays and hits nothing
void sm4sh_duck_shot(World *w, Entity *fighter, Vec3 at, bool fire)
{
    Entity *d = duck_of(w, fighter);
    if (!d) return;
    Sm4shWeaponExt *x = sm4sh_wext(d);
    Hitbox *hb = &d->hit.hb[0];
    if (!fire || hb->state == SM_HB_OFF) {
        x->atk_off = 1;
        return;
    }
    hitbox_clear_records(hb);
    hb->pos = hb->pos_prev = at;
    x->atk_off = 0;
    sm4sh_duck_place(w, fighter, at);
}

void sm4sh_duck_status(World *w, Entity *fighter, s32 status)
{
    if ((status == S4_DUCK_SPECIAL_N || status == S4_DUCK_SPECIAL_S) && sm4sh_char(w, fighter)->duck) {
        Entity *d = duck_of(w, fighter);
        if (!d) return;
        bool can = status == S4_DUCK_SPECIAL_N;
        sm4sh_wext(d)->motion = can ? 4 : 8;
        if (can) duck_shot_box(w, d, 6.0F, 100, 30);
        else duck_shot_box(w, d, 4.3F, 10, 10);
        return;
    }
    s32 m = duck_motion_of_status(status);
    Entity *d = m >= 0 ? duck_of(w, fighter) : NULL;
    if (!d) return;
    Sm4shWeaponExt *x = sm4sh_wext(d);
    x->motion = m;
    x->frame = 0.0F;   // (the game restarts its motion on the tick the status begins: 0 now, a frame a tick after)
    x->motion_changed = 0;
}

void sm4sh_duck_place(World *w, Entity *fighter, Vec3 pos)
{
    Entity *d = duck_of(w, fighter);
    if (!d) return;
    d->posture.pos_prev = d->posture.pos;
    d->posture.pos = pos;
    sm4sh_wext(d)->lr = (s8)fighter->posture.facing;   // (it turns with its first place: the game lists the old facing until then)
    d->posture.facing = fighter->posture.facing;
}

u8 sm4sh_duck_box_life(const World *w, const Entity *fighter, s32 motion)
{
    if (!sm4sh_char(w, fighter)->duck) return 0;
    return motion == S4M_ATTACK_S4 || motion == S4M_ATTACK_HI4 || motion == S4M_ATTACK_LW4 ? S4_DUCK_LIFE : 0;
}

// The forward smash's three boxes stand 2.13 and 3.08 below the script's height and 4.20 above (nrm_duckhunt_x_fsmash 400, 411, 422: the
// duck's own animation, claim sm4sh.duckhunt.fsmash-height); the up and down smashes' boxes are at the script's offsets exactly.
f32 sm4sh_duck_box_dy(s32 motion, u32 hb_id)
{
    static const f32 kFsmash[3] = { -2.13399982F, -3.07834315F, 4.20373011F };
    return motion == S4M_ATTACK_S4 && hb_id < 3 ? kFsmash[hb_id] : 0.0F;
}

// --- Yoshi's egg (S4ART_EGG; claims sm4sh.egg.*) ------------------------------------------------------------------------------------
// The throw's speed (the game's code at Yoshi's shoot, ArticleModule 0x2719: no native gives it): fitted to the recordings.
// The speed is (col 1 + col 3 x the ticks B was held, Yoshi's status int 2) along the throw's angle, its vertical part times col 2 (the five holds
// of sp_yoshi_egg_far / _hold4 / _hold7 / _hold10 / _hold at 2 / 4 / 7 / 10 / 15 ticks: 1.2 + 0.088 n, the angle's sine x 1.25 up); the angle is
// the owner's row's 58 with the stick let go (or up: _up), toward 18 held forward and 90 held back, reached at a tilt of 0.8 (_half's 0.5 throws at
// 33 = 58 - 40 x 0.625; _fwd, _back2, _hold_fwd); the stick as it stands on the shoot's tick.
static void art_egg_speed(World *w, Entity *e, const Entity *owner)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shChar *ch = owner ? sm4sh_char(w, owner) : NULL;
    f32 neutral = 58.0F, back = 90.0F, fwd = 18.0F, full = 0.8F;
    if (ch && ch->nvl > EGG_OWNER_GROUP && ch->vl[EGG_OWNER_GROUP].v && ch->vl[EGG_OWNER_GROUP].per > EA_FULL_TILT) {
        const Sm4shVlGroup *g = &ch->vl[EGG_OWNER_GROUP];
        u32 row = x->iint[5] >= 0 && x->iint[5] < g->count ? (u32)x->iint[5] : 0;
        neutral = sm4sh_vl(w, owner, ch, EGG_OWNER_GROUP, row * g->per + EA_NEUTRAL), back = sm4sh_vl(w, owner, ch, EGG_OWNER_GROUP, row * g->per + EA_BACK);
        fwd = sm4sh_vl(w, owner, ch, EGG_OWNER_GROUP, row * g->per + EA_FORWARD);
        full = sm4sh_vl(w, owner, ch, EGG_OWNER_GROUP, row * g->per + EA_FULL_TILT);
    }
    f32 s = owner ? sm4sh_cext(owner)->pad.stick[0] * (f32)x->lr : 0.0F;
    f32 t = full > 0.0F ? (s < 0.0F ? -s : s) / full : 0.0F;
    if (t > 1.0F) t = 1.0F;
    f32 ang = neutral + ((s < 0.0F ? back : fwd) - neutral) * t;
    // (the count as Yoshi's main leaves it on the shoot's tick, which counts B held on that tick too: the sim's main for the tick has not run yet)
    s32 held = owner ? sm4sh_work_int(w, (Entity *)owner, 0x11000002u) + (s32)((sm4sh_cext(owner)->pad.button >> 1) & 1) : 0;
    f32 speed = sm4sh_art_param(w, e, EP_SPEED) + sm4sh_art_param(w, e, EP_SPEED_HOLD) * (f32)held;
    f32 sn, cs;
    sm4sh_sincos(ang * 0.0174532925F, &sn, &cs);
    x->speed[0] = speed * cs * (f32)x->lr;
    x->speed[1] = speed * sn * sm4sh_art_param(w, e, EP_VY_MUL);
}

// --- Villager's flowerpot (S4ART_POT; claims sm4sh.pot.*) ---------------------------------------------------------------------------
// The bounce its status 1 main asks for (KineticModule change to 0x21) when a floor touch doesn't break it (the draw against parameter 7).
// The pot stays where its step took it (no snap: sp_murabito_pot_land6 405, 3.18 under the floor), standing that tick, and leaves at
// its parameters' bounce speed along its facing (0.7, 1.5: the next steps 0.691 and 1.41 after the brake and the gravity; _land7 413).
static void art_pot_bounce(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->speed[0] = sm4sh_art_param(w, e, PP_BOUNCE_VX) * (f32)x->lr;
    x->speed[1] = sm4sh_art_param(w, e, PP_BOUNCE_VY);
    x->situation = 0;
}

// --- Villager's Lloid Rocket (S4ART_ROCKET; claims sm4sh.murabito.rocket*) ----------------------------------------------------------------
// Its MSC (fighter/murabito/script/msc/clayrocket: status 0 waits, 1 waits for its rider, 2 flies, 3 slows down, 4 explodes) asks for the kinetic
// types; what they do is the game's code, read off the recordings' steps against its parameter row (Villager's vl group 17 row 0):
// - 0x20 (the flight, status 2): its speed along its facing gains column 1 (0.05) a tick up to column 2 (1.8) in the air, and falls by column 3
//   (0.003) a tick, the first step moving it level (its steps -0.006, -0.009 ..: sp_murabito_s_tap 426 .. 461, s_air 438 ..); on the ground it eases by the
//   same gain to column 19 (1.6) and stands on its ground point 5 under it (462 ..). Ridden (instance flag 4) the gain is column 15 (0.07) and the
//   top speeds are times column 11 (1.3: 2.34 in the air, 2.08 on the ground, sp_murabito_s_hold 421 .. 461).
// - 0x21 (the slowdown, status 3): it brakes by column 6 (0.025) a tick and falls by column 7 (0.04) in the air from a fall of 0 (s_tap 497 ..,
//   s_air 509 ..).
// - 2 (the explosion, status 4): it stops.
enum { RP_GAIN = 1, RP_AIR_MAX = 2, RP_FALL = 3, RP_FALL_MAX = 4, RP_BRAKE = 6, RP_FALL3 = 7, RP_RIDE_MUL = 11, RP_RIDE_GAIN = 15, RP_RIDE_POWER = 16, RP_GROUND_MAX = 19 };
enum { ROCKET_RIDDEN_FLAG = 4, ROCKET_SHOT_FLAG = 0xC, ROCKET_HIT_FLAG = 9 };

static bool rocket_ridden(const Sm4shWeaponExt *x) { return (x->iflag >> ROCKET_RIDDEN_FLAG) & 1; }
static void art_rocket_explode(World *w, Entity *e);

// Its rider (Villager in his ride status 0x15C, kinetic type 0x33: nothing of his own moves him) stands where it is, every tick of the ride
// (sp_murabito_s_hold 420 .. 483: his place is the rocket's).
static Entity *rocket_rider(World *w, Entity *e)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    if (x->rider < 0 || x->rider >= w->nentities) return NULL;
    Entity *r = &w->entities[x->rider];
    if (r->kind != SM_KIND_FIGHTER || r->game != SM_GAME_SM4SH) return NULL;
    const Sm4shChar *ch = sm4sh_char(w, r);
    return sm4sh_cext(r)->status == ch->msc_first + 10 ? r : NULL;   // (0x15C, SpecialSRide)
}

static void art_rocket_carry(World *w, Entity *e)
{
    Entity *r = rocket_rider(w, e);
    if (!r) return;
    r->posture.pos = e->posture.pos;
}

static void art_rocket_kinetic(World *w, Entity *e, s32 kin)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->kin_age = 0;
    if (kin == 2) x->speed[0] = x->speed[1] = 0.0F;   // (the explosion stands: sp_murabito_s_tap 507, 508)
    if (kin == 2) art_rocket_explode(w, e);
    if (kin == 0x21) x->speed[1] = 0.0F;              // (the slowdown's fall starts from 0: -0.04, -0.08, -0.12, sp_murabito_s_air 509 .. 511)
}

static void art_rocket_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 lr = (f32)x->lr, v = x->speed[0] * lr;
    if (x->kin == 0x20) {
        bool ride = rocket_ridden(x);
        f32 mul = ride ? sm4sh_art_param(w, e, RP_RIDE_MUL) : 1.0F, gain = sm4sh_art_param(w, e, ride ? RP_RIDE_GAIN : RP_GAIN);
        if (x->situation == 2) {
            f32 top = sm4sh_art_param(w, e, RP_AIR_MAX) * mul;
            v = v + gain > top ? (v > top ? v : top) : v + gain;
            x->speed[1] -= sm4sh_art_param(w, e, RP_FALL);
            f32 fm = sm4sh_art_param(w, e, RP_FALL_MAX);
            if (fm > 0.0F && x->speed[1] < -fm) x->speed[1] = -fm;
        } else {
            f32 top = sm4sh_art_param(w, e, RP_GROUND_MAX) * mul;
            v = v > top ? (v - gain < top ? top : v - gain) : (v + gain > top ? top : v + gain);
            x->speed[1] = 0.0F;
        }
    } else if (x->kin == 0x21) {
        v -= sm4sh_art_param(w, e, RP_BRAKE);
        if (v < 0.0F) v = 0.0F;
        if (x->situation == 2) x->speed[1] -= sm4sh_art_param(w, e, RP_FALL3);
        else x->speed[1] = 0.0F;
    } else {
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    x->speed[0] = v * lr;
    f32 vy = x->kin == 0x20 && x->kin_age == 0 ? 0.0F : x->speed[1];   // (the flight's first step is level; its fall shows from the second, -0.006)
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += vy;
    e->kin.ch[KIN_SELF] = v3(x->speed[0], vy, 0.0F);
    if (x->kin_age < 0xFFFF) x->kin_age++;
    art_rocket_carry(w, e);
}

// Its ground point (5 under it) on the floor: it lands with that point 0.01 over the line (5.01 over FD's floor, sp_murabito_s_tap 462) and reads
// the floor's touch (8, normal (0, 1)) every tick it stands there (GroundModule 0xA, 0x2722 8, 0x1B 5 / 6 8: s_tap 495); with no floor under
// it, it is in the air. The explosion (kinetic type 2) holds no ground (its situation 2 from its second tick: 508). Its walls are not recorded.
static void art_rocket_contact(World *w, Entity *e, const Sm4shWeaponDef *d)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->kin != 0x20 && x->kin != 0x21) {
        if (x->kin == 2) x->situation = 2;
        return;
    }
    Vec3 p0 = e->posture.pos_prev, p1 = e->posture.pos;
    f32 gd = -d->ground_dy, hx, hy, nx, ny;
    if (x->situation == 2) {
        if (p1.y < p0.y && art_cross(w, (Vec2){ p0.x, p0.y - gd }, (Vec2){ p1.x, p1.y - gd }, SM_LINE_FLOOR, &hx, &hy, &nx, &ny)) {
            e->posture.pos.y = hy + 0.01F + gd;
            x->situation = 0;
            x->speed[1] = 0.0F;
        }
    } else {
        f32 dd = 0.0F;   // (it keeps its height along the floor: slopes are not recorded, its turn along them is presentation)
        s32 line = env_floor_below(w, (Vec2){ p1.x, p1.y - gd + 0.5F }, &dd);
        if (line < 0 || sm_absf(dd) > 1.5F) x->situation = 2;
    }
    if (x->situation == 0) {
        x->touch |= 8;
        f32 *t = x->touch_at[3];
        t[0] = e->posture.pos.x, t[1] = e->posture.pos.y - gd, t[2] = 0.0F, t[3] = 1.0F;
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) x->removed = 1;
}

// A hit: the game's code raises instance flag 9, whose test in the next main explodes it (status 4: sp_murabito_s_tap 506 / 507, s_hit 461 / 462).
// Flown alone it takes no stop (the probe's hitlag 0); ridden it takes the hit's (11 at sp_murabito_s_hold 483, counting down through the explosion).
static bool art_rocket_resolve(World *w, Entity *e, s32 hitlag)
{
    (void)w;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->iflag |= 1u << ROCKET_HIT_FLAG;
    if (rocket_ridden(x)) {
        x->stop = (u8)(hitlag > 255 ? 255 : hitlag);
        Entity *r = rocket_rider(w, e);   // (its rider stops with it: 11 at s_hold 483)
        if (r) sm4sh_attack_stop_plain(w, r, hitlag);
    }
    return true;
}

// The ridden rocket's explosion throws its rider off into a full jump backward (status 0xB, motion JumpBack, his jump speed 2.2907 up and none
// across, one more jump used; his stop goes on: s_hold 484, hitlag 10, the rise from 494). The game's code: no MSC of his asks for it.
static void art_rocket_explode(World *w, Entity *e)
{
    Entity *r = rocket_rider(w, e);
    if (!r) return;
    Sm4shExt *rx = sm4sh_ext(r);
    sm4sh_change_status(w, r, S4ST_JUMP);
    sm4sh_sflag_set(rx, S4_SF_JUMP_MINI, false);
    sm4sh_change_kinetic(w, r, S4KT_JUMP);
    sm4sh_change_motion(w, r, S4M_JUMP_B, 0.0F, 1.0F);
    rx->jump_count++;
    sm4sh_wext(e)->rider = -1;
}

// ArticleModule's shoot (0x2719) on the rocket: what it does is the owner's status int 3, which Villager's SpecialS sets just before
// (script_2311): 0 let it fly alone (instance flag 0xC, which its waiting status reads at its motion's end: sp_murabito_s_tap 396, 425), 1 wait
// for the rider (status 1 at once: s_hold 396), 2 fly ridden (instance flag 4, status 2 at once: s_hold 420), 3 the rider got off (instance
// flag 6, which its flight's main turns into flag 5 and a new life). Claim sm4sh.murabito.rocket-shoot.
bool sm4sh_art_rocket_shoot(World *w, Entity *owner, s32 article)
{
    Entity *e = art_of(w, owner, article);
    if (!e) return false;
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d || d->art != S4ART_ROCKET) return false;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    s32 mode = sm4sh_work_int(w, owner, 0x11000003u);
    if (mode == 0) x->iflag |= 1u << ROCKET_SHOT_FLAG;
    else if (mode == 1 && x->status == 0) status_change(w, e, 1), run_main(w, e);
    else if (mode == 2 && x->status <= 1) {
        x->iflag |= 1u << ROCKET_RIDDEN_FLAG;
        x->rider = (s8)entity_index(w, owner);
        x->atk_pow = sm4sh_art_param(w, e, RP_RIDE_POWER);   // (ridden its boxes deal column 16 times theirs: 7 x 2.3 x 1.05 = 16.905, s_hold 483)
        status_change(w, e, 2), run_main(w, e);
    } else if (mode == 3) x->iflag |= 1u << 6, x->rider = -1;
    return true;
}

// --- Rosalina's Gravitational Pull (claim sm4sh.rosetta.pull-capture) ----------------------------------------------------------------------
// Her SpecialLw (0x155) sets a catch box at its start with the Pocket's 18-argument call (sys 0x31 0: box kind 0x1D, radius 35 at 5 up: her vl
// group 15 columns 4 and 3, sp_rosetta_lw_laser 392); no call takes it down before the status ends (440). The game's code takes a weapon of another
// fighter whose place is inside it (Fox's laser at 30.31 from its centre, 401: its place the tick before was 37.25 out) and credits it to her (the
// probe's owner 0 from 401); the weapon's own update stops (its frame 11 and life 9 hold) and it orbits the box's centre: its angle about it on with
// column 6 (16 degrees) a tick, counter-clockwise for her facing right, its radius kept for three ticks, then less column 8 (1.3) a tick from the
// fourth (column 5: 4), and it is gone when the radius would fall below 0 (402 .. 427, gone at 428: the polar place to the last digit). Its box holds
// at the catch place for those four ticks, then follows it. One recording: the way for her facing left, a weapon caught while she moves and what
// the box hits are Tier 4 (divergence sm4sh.rosetta.pull-open).
enum { GRAV_COL_DY = 3, GRAV_COL_R = 4, GRAV_COL_SHRINK_FROM = 5, GRAV_COL_STEP = 6, GRAV_COL_SHRINK = 8, GRAV_GROUP = 15 };
static const u32 kGravOn = 0x10FF0006u;   // (the engine's own: her status + 1 while the catch box is up)

static f32 grav_col(const World *w, const Entity *v, u32 k) { return sm4sh_vl(w, v, sm4sh_char(w, v), GRAV_GROUP, k); }

void sm4sh_grav_box(World *w, Entity *v, bool on) { sm4sh_work_int_set(w, v, kGravOn, on ? sm4sh_cext(v)->status + 1 : 0); }

static Vec3 grav_centre(const World *w, const Entity *v) { return v3(v->posture.pos.x, v->posture.pos.y + grav_col(w, v, GRAV_COL_DY), 0.0F); }

void sm4sh_grav_exec(World *w, Entity *v)
{
    const s32 on = sm4sh_work_int(w, v, kGravOn);
    if (on && on != sm4sh_cext(v)->status + 1) sm4sh_work_int_set(w, v, kGravOn, 0);   // (her status ended: the box with it)
}

// A weapon's tick end (its move, main, boxes and hits done: its life 9 and its box at -29.19 on the catch tick, 401): a Gravitational Pull box it
// is now inside takes it (the probe credits it to her on that tick).
static void grav_catch(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->removed || x->caught || x->mitem || x->created) return;
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d || d->prop || d->limb || d->resident || sm4sh_arti_is(d) || sm4sh_ride_is(d)) return;
    const s32 me = entity_index(w, e), cr = article_credit(w, me);
    for (s32 vi = 0; vi < w->nentities; vi++) {
        Entity *v = &w->entities[vi];
        if (v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_SM4SH || vi == cr) continue;
        const s32 on = sm4sh_work_int(w, v, kGravOn);
        if (!on || on != sm4sh_cext(v)->status + 1) continue;
        const f32 r = grav_col(w, v, GRAV_COL_R);
        const Vec3 c = grav_centre(w, v);
        const f32 dx = e->posture.pos.x - c.x, dy = e->posture.pos.y - c.y;
        if (dx * dx + dy * dy > r * r) continue;
        x->caught = (u8)(vi + 1);
        x->caught_n = 0;
        x->grav = (s8)(v->posture.facing < 0 ? -1 : 1);
        x->caught_from[0] = sm4sh_atan2(dy, dx);
        x->caught_from[1] = sm_sqrtf(dx * dx + dy * dy);
        e->art.credit = (s8)vi;   // (hers from the catch: the probe's owner)
        return;
    }
}

static void grav_orbit(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const s32 vi = (s32)x->caught - 1;
    if (vi < 0 || vi >= w->nentities || w->entities[vi].kind != SM_KIND_FIGHTER) {   // (its catcher is gone: it goes too)
        x->removed = 1;
        return;
    }
    const Entity *v = &w->entities[vi];
    if (x->caught_n < 255) x->caught_n++;
    if (x->caught_n >= (u8)grav_col(w, v, GRAV_COL_SHRINK_FROM)) x->caught_from[1] -= grav_col(w, v, GRAV_COL_SHRINK);
    if (x->caught_from[1] < 0.0F) {   // (it reached her: gone)
        x->removed = 1;
        hitbox_clear_all(&e->hit);
        return;
    }
    x->caught_from[0] += (f32)x->grav * grav_col(w, v, GRAV_COL_STEP) * 0.0174532925F;
    f32 sn, cs;
    sm4sh_sincos(x->caught_from[0], &sn, &cs);
    const Vec3 c = grav_centre(w, v);
    e->posture.pos = v3(c.x + x->caught_from[1] * cs, c.y + x->caught_from[1] * sn, c.z);
}

// --- Villager's Pocket (claim sm4sh.murabito.pocket) -----------------------------------------------------------------------------------------
// His SpecialN (0x157) sets a catch box with one 18-argument MSC call (sys 0x31: box kind 0x15, its size and its place in his frame: his special
// floats 0x5000000 .. 2, radius 23 at 12 ahead and 8 up) and its main waits for the catch (status flag 0x2100000D, then sys 0x21 0x3EB). The game's
// code takes the first weapon of another fighter whose place is inside the box (Fox's laser at 18.05 from its centre, sp_murabito_n_laser_* 401;
// the four recordings catch it at 401 and complete at 407 whatever tick Villager pressed B), raises the flag for his next main and pulls it in:
// the weapon's own update stops (its frame 11, its life 9 and its box hold; it hits nothing) and it moves along a straight line from where it was
// to a point by his hand, 0.3058, 0.527, 0.6847, 0.7952, 0.8714 of the way on the five ticks 402 .. 406 and there on the sixth, when 0x3EB answers
// 1 (status 0x158). In 0x158 it stays at that point until his 0x3F0 answers 1 (its 15th call, 421): the weapon goes, stored (his int 0x89: 1).
// The place the pull ends at is a fit (10 ahead, 6.573 up, 1.088 behind him: sp_murabito_n_laser_385 407), the hand's joint is not followed
// (408 .. 420); the suite leaves the caught weapon's places out (sm4sh.murabito.pocket-path).
static const u32 kPocketOn = 0x10FF0003u, kPocketStore = 0x10FF0004u;   // (the engine's own: the catch box is up, the store's ticks)
static const u32 kPocketChr = 0x10FF0006u, kPocketDef = 0x10FF0007u;   // (and the stored weapon's fighter + 1 and definition)
static const f32 kPocketPull[5] = { 0.3058F, 0.527F, 0.6847F, 0.7952F, 0.8714F };

static Entity *pocket_weapon(World *w, const Entity *v)
{
    s32 vi = entity_index(w, v);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (sm4sh_is_weapon(e) && !sm4sh_wext(e)->removed && sm4sh_wext(e)->caught == (u8)(vi + 1)) return e;
    }
    return NULL;
}

static Vec3 pocket_point(const Entity *v)
{
    f32 lr = (f32)v->posture.facing;
    return v3(v->posture.pos.x + 9.978F * lr, v->posture.pos.y + 6.573F, v->posture.pos.z - 1.088F);
}

void sm4sh_pocket_exec(World *w, Entity *v)
{
    if (!sm4sh_work_int(w, v, kPocketOn)) return;
    f32 lr = (f32)v->posture.facing, r = sm4sh_work_float(w, v, 0x05000000u);
    Vec3 c = v3(v->posture.pos.x + sm4sh_work_float(w, v, 0x05000001u) * lr, v->posture.pos.y + sm4sh_work_float(w, v, 0x05000002u), 0.0F);
    s32 vi = entity_index(w, v);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_wext(e)->removed || sm4sh_wext(e)->caught || article_credit(w, i) == vi) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (!d || d->prop || d->limb || d->resident || sm4sh_ride_is(d)) continue;
        f32 dx = e->posture.pos.x - c.x, dy = e->posture.pos.y - c.y;
        if (dx * dx + dy * dy > r * r) continue;
        Sm4shWeaponExt *x = sm4sh_wext(e);
        x->caught = (u8)(vi + 1);
        x->caught_n = 0;
        x->caught_from[0] = e->posture.pos.x, x->caught_from[1] = e->posture.pos.y, x->caught_from[2] = e->posture.pos.z;
        // (the item code's pick-up sparkle, PtcCommon 0x01000034, on the world point where the caught object is, from him: sp_murabito_n_laser_385 401
        // at the laser's (-29.986, 9.228, 0); claim sm4sh.item.common-fx)
        u32 ev[12];
        memset(ev, 0, sizeof ev);
        const f32 one = 1.0F;
        ev[0] = S4CODE_PLACE, ev[1] = 0x01000034u, ev[2] = (u32)S4CODE_JOINT_WORLD;
        memcpy(&ev[3], &e->posture.pos.x, 4), memcpy(&ev[4], &e->posture.pos.y, 4), memcpy(&ev[5], &e->posture.pos.z, 4);
        memcpy(&ev[9], &one, 4);
        ev[11] = sm4sh_code_fx_handle(w->tick, vi);
        sim_emit(w, v, S4_EV_CODE_FX, ev, 12);
        sm4sh_work_int_set(w, v, kPocketOn, 0);
        sm4sh_work_flag_set(w, v, 0x2100000Du, true);
        // (his status int 3, 0x50000000 "nothing" until then, takes the caught object's handle: 0x101D0000 in every recording, an opaque id)
        sm4sh_work_int_set(w, v, 0x11000003u, 0x101D0000);
        return;
    }
}

static void pocket_pull(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    s32 vi = (s32)x->caught - 1;
    if (vi < 0 || vi >= w->nentities || w->entities[vi].kind != SM_KIND_FIGHTER) {   // (its catcher is gone: it goes too)
        x->removed = 1;
        return;
    }
    Vec3 t = pocket_point(&w->entities[vi]);
    if (x->caught_n < 255) x->caught_n++;
    if (x->caught_n <= 5) {
        f32 f = kPocketPull[x->caught_n - 1];
        t = v3(x->caught_from[0] + (t.x - x->caught_from[0]) * f, x->caught_from[1] + (t.y - x->caught_from[1]) * f,
               x->caught_from[2] + (t.z - x->caught_from[2]) * f);
    }
    e->posture.pos = t;
}

bool sm4sh_pocket_pulled(World *w, const Entity *v)
{
    const Entity *e = pocket_weapon(w, v);
    return e && sm4sh_cwext(e)->caught_n >= 6;   // (its move runs before his main: the sixth pull of 407 is in when his main asks)
}

// 0x3EF arms the store's count when a weapon is caught (0x158); with nothing caught (the release's 0x15A asks it too) the count is -1 and 0x3F0
// answers 1 at once without storing: before, the release's 15th tick stored "something" again (his int 0x89 back to 1), so every later B
// went to the release (0x15A) and the Pocket never caught again (playtest 2026-12-28 Villager note 1).
void sm4sh_pocket_store_begin(World *w, Entity *v)
{
    sm4sh_work_int_set(w, v, kPocketStore, pocket_weapon(w, v) ? 0 : -1);
}

bool sm4sh_pocket_store(World *w, Entity *v)
{
    if (sm4sh_work_int(w, v, kPocketStore) < 0) return true;
    s32 n = sm4sh_work_int(w, v, kPocketStore) + 1;
    sm4sh_work_int_set(w, v, kPocketStore, n);
    if (n < 15) return false;
    Entity *e = pocket_weapon(w, v);
    if (e) {   // (what is stored: its fighter and definition, for the release)
        sm4sh_wext(e)->removed = 1;
        sm4sh_work_int_set(w, v, kPocketChr, (s32)sm4sh_wext(e)->chr + 1);
        sm4sh_work_int_set(w, v, kPocketDef, (s32)sm4sh_wext(e)->def);
    }
    sm4sh_work_int_set(w, v, 0x10000089u, 1);
    return true;
}

// The release (claim sm4sh.murabito.pocket-release): his 0x15A's main asks 0x3ED (0) once its game script raises status flag 0x2100000F (frame 4:
// sp_murabito_n_laser_385 474, _air 484) and the game's code makes the stored weapon again, his now: a weapon of its own fighter's definition (Fox's
// bullet, kind 0x1B: its own MSC, life 21, speed 7) that runs its first frame inside the call (the systrace's bullet lines nest in the 0x3ED line).
// The probe does not list it; it hits Fox 16 ticks later (490, 500) for its damage x his special's column 4 (1.9: 1.4 x 1.9 x 1.05 = 2.793). It
// comes out 6 ahead of him at the pull's height (6.573 up, 1.088 behind): the place is bounded only by those hits (from 0.2 to 8 short of the pull's
// point, 9.978 ahead, both recordings' hit ticks hold; the middle is taken). The Pocket is empty again (his int 0x89: 6).
bool sm4sh_pocket_release(World *w, Entity *v)
{
    s32 c1 = sm4sh_work_int(w, v, kPocketChr);
    if (c1 <= 0 || sm4sh_work_int(w, v, 0x10000089u) == 6) return false;
    sm4sh_work_int_set(w, v, kPocketChr, 0);
    sm4sh_work_int_set(w, v, 0x10000089u, 6);
    const CharData *cd = world_char(w, (CharId)(c1 - 1));
    if (!cd || cd->game != SM_GAME_SM4SH) return false;
    const Sm4shChar *ch = (const Sm4shChar *)cd;
    s32 def = sm4sh_work_int(w, v, kPocketDef);
    if (def < 0 || (u32)def >= ch->nweapons || !ch->weapons[def].msc || ch->weapons[def].art) return false;
    const Sm4shWeaponDef *d = &ch->weapons[def];
    Entity *e = article_spawn(w, &kSm4shGame, v, d->kind, S4_UNLISTED_ITEM_ID, SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE);
    if (!e) return false;
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Sm4shExt *ox = sm4sh_ext(v);
    x->magic = S4_WEAPON_MAGIC;
    x->def = (u8)def;
    x->chr = (CharId)(c1 - 1);
    x->unlisted = 1;
    x->lr = (s8)v->posture.facing;
    x->situation = 2;
    x->status = x->prev_status = x->next_status = -1;
    x->atk_mul = sm4sh_work_float(w, v, 0x05000004u);
    if (x->atk_mul <= 0.0F) x->atk_mul = 1.0F;
    x->move = ox->motion;
    x->instance = ox->attack_instance;
    x->iint[3] = x->iint[4] = d->life;
    x->speed[0] = d->speed * (f32)x->lr;
    e->posture.facing = x->lr;
    e->posture.pos = e->posture.pos_prev = v3(v->posture.pos.x + 6.0F * (f32)x->lr, v->posture.pos.y + 6.573F, v->posture.pos.z - 1.088F);
    e->situation = SM_AIR;
    e->art.life = (f32)d->life;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    sm4sh_msc_state_init(&x->msc, d->msc);
    x->motion = d->nmotions ? 0 : -1;
    status_change(w, e, 0);
    run_main(w, e);
    motion_start(w, e, x->motion);
    x->created = 1;
    return true;
}

// --- Mega Man's Metal Blade ---------------------------------------------------------------------------------------------
// An item of the game's item module (item/etc/metalblade, item kind 112), not one of his weapons: the probe lists it with the pool's items
// (ids from 1000, owner -1) and it has no MSC (sm4sh_match.c blade_item). What the recordings show (sp_rockman_n_*, claims sm4sh.rockman.blade-*):
// his SpecialN's GENERATE_ARTICLE_ENABLE(15) makes it at his hand (status 2, motion 6), riding the hand's joint; SHOOT_EXIST_ARTICLE(15) throws
// it (status 5, motion 5) from 9.599 ahead of him and 5.99 up, at 1.9 (his vl group 20 column 0) along the direction his SpecialN stored (the
// stick in his work floats 0x1000006 / 7 when his status flag 0x21000010 is up, else ahead), for 50 ticks (column 5) counting the throw's; it
// goes on through what it hits, its box his vl group 22 (the custom row) every 6 ticks. Thrown into the floor it sticks 1.65 above it (status 10,
// motion 3, no box) for 160 ticks, shows status 6 (motion 0) once and is gone.

enum { BLADE_HELD = 2, BLADE_FLY = 5, BLADE_LOST = 6, BLADE_STUCK = 10 };
enum { BLADE_M_LOST = 0, BLADE_M_STUCK = 3, BLADE_M_FLY = 5, BLADE_M_HELD = 6 };
enum { BLADE_ATTACK_GROUP = 22, BLADE_STUCK_LIFE = 160, BLADE_ITEM_ID0 = 1000 };
#define BLADE_THROW_DX 9.59948F   // (sp_rockman_n_fwd / _hit 395: -50.4005 from -60, -14.5243 from -24.1238)
#define BLADE_THROW_DY 5.98978F   // (5.99978 above a fighter at 0.01)
#define BLADE_FLOOR_DY 1.65F      // (sp_rockman_n_down 398: stuck at 1.65 over FD's floor)

// The match-wide item counter (World.game_ext after the weapons' serial): the trace's item ids 1000 + n.
static u32 *item_serial(World *w) { return (u32 *)(void *)&w->game_ext[SM_GAME_SM4SH][4]; }
u32 *sm4sh_item_serial(World *w) { return item_serial(w); }
void sm4sh_art_hold_place(World *w, Entity *e, const Entity *owner) { art_hold_place(w, e, owner); }

static void blade_motion(World *w, Entity *e, s32 status, s32 motion)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->prev_status = x->status;
    x->status = status;
    x->status_frame = 0.0F;
    x->motion = motion;
    x->frame = 0.0F;
    x->rate = 1.0F;
    wsound_start(w, e, sm4sh_weapon_def(w, e), motion, 1.0F);
}

static void blade_generate(World *w, Entity *owner, s32 def)
{
    Sm4shExt *ox = sm4sh_ext(owner);
    const Sm4shWeaponDef *d = &sm4sh_char(w, owner)->weapons[def];
    u32 *serial = item_serial(w);
    Entity *e = article_spawn(w, &kSm4shGame, owner, d->kind, BLADE_ITEM_ID0 + (*serial)++, SM_ARTF_PIERCE);
    if (!e) return;
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->magic = S4_WEAPON_MAGIC;
    x->def = (u8)def;
    x->chr = owner->fighter.chr;
    x->lr = (s8)owner->posture.facing;
    x->situation = 2;   // (held, the probe reads it off the ground)
    x->status = -1;
    x->next_status = -1;
    x->atk_mul = 1.0F;
    x->move = ox->motion;
    x->instance = ox->attack_instance;
    x->gen_status = ox->status;
    x->stuck_vic = -1;
    e->posture.facing = x->lr;
    e->situation = SM_AIR;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    blade_motion(w, e, BLADE_HELD, BLADE_M_HELD);
    art_hold_place(w, e, owner);
    e->posture.pos_prev = e->posture.pos;
    x->created = 1;
}

static Entity *blade_of(World *w, const Entity *owner, s32 status)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || world_entity(w, e->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_BLADE && sm4sh_cwext(e)->status == status) return e;
    }
    return NULL;
}

// The box: the owner's vl group 22, its custom row, read as a Special_Hitbox's 41 arguments (damage 3, angle 70, kbg 50, bkb 20, size 2,
// rehit 6 on the default row: Fox's 3% at 432 and 438 of sp_rockman_n_hit, launched at 70 degrees).
static void blade_box(World *w, Entity *e, const Entity *owner)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    if (!ch || (u32)BLADE_ATTACK_GROUP >= ch->nvl) return;
    const Sm4shVlGroup *g = &ch->vl[BLADE_ATTACK_GROUP];
    if (!g->v || g->per < 40) return;
    u32 row = sm4sh_cwext(e)->iint[5] >= 0 && sm4sh_cwext(e)->iint[5] < g->count ? (u32)sm4sh_cwext(e)->iint[5] : 0;
    u32 a[2 + 41];
    a[0] = OP_SPECIAL_HITBOX, a[1] = SM4SH_NO_TARGET;
    u32 np = g->per < 41 ? g->per : 41;
    for (u32 k = 0; k < np; k++) {
        f32 v = g->v[row * g->per + k];   // (the command's float words: damage, size, the offsets, trip, hitlag and SDI multipliers; the rest ints)
        bool fl = k == 3 || (k >= 8 && k <= 11) || (k >= 13 && k <= 15);
        if (fl) memcpy(&a[2 + k], &v, sizeof v);
        else a[2 + k] = (u32)(s32)v;
    }
    weapon_hitbox(w, e, OP_SPECIAL_HITBOX, a, 2 + np);
    e->art.flags |= SM_ARTF_PIERCE;
}

// A Special_Hitbox's 41 arguments as the script gives them (the floats damage, size, offsets, trip, hitlag and SDI multipliers; the rest ints), on
// weapon `e` (R.O.B.'s Gyro: sm4sh_art_gyro.c)
void sm4sh_weapon_box_args(World *w, Entity *e, const f32 *args)
{
    u32 a[2 + 41];
    a[0] = OP_SPECIAL_HITBOX, a[1] = SM4SH_NO_TARGET;
    for (u32 k = 0; k < 41; k++) {
        const bool fl = k == 3 || (k >= 8 && k <= 11) || (k >= 13 && k <= 15);
        if (fl) memcpy(&a[2 + k], &args[k], sizeof args[k]);
        else a[2 + k] = (u32)(s32)args[k];
    }
    weapon_hitbox(w, e, OP_SPECIAL_HITBOX, a, 2 + 41);
}

void sm4sh_blade_shoot(World *w, Entity *owner, s32 article)
{
    const Sm4shChar *ch = sm4sh_char(w, owner);
    bool mine = false;
    for (u32 i = 0; ch && i < ch->nweapons; i++)
        if (ch->weapons[i].article == article && ch->weapons[i].art == S4ART_BLADE) mine = true;
    Entity *e = mine ? blade_of(w, owner, BLADE_HELD) : NULL;
    if (!e) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    // its way: the stick his SpecialN stored, on the nearest of the eight directions (sp_rockman_n_up / _down / _diag 396: 1.9 up, 1.9 down, 1.3435
    // on both axes), else straight ahead (claim sm4sh.rockman.blade-aim)
    f32 dx = (f32)x->lr, dy = 0.0F;
    if (sm4sh_work_flag(w, owner, 0x21000010u)) {
        f32 sx = sm4sh_work_float(w, owner, 0x1000006u), sy = sm4sh_work_float(w, owner, 0x1000007u);
        f32 a = sm4sh_atan2(sy, sx), step = 0.785398163F;
        f32 k = a / step;
        s32 n = (s32)(k < 0.0F ? k - 0.5F : k + 0.5F);
        sm4sh_sincos((f32)n * step, &dy, &dx);
        if (sm_absf(dx) < 1e-6F) dx = 0.0F;
        if (sm_absf(dy) < 1e-6F) dy = 0.0F;
    }
    f32 speed = sm4sh_art_param(w, e, 0);
    x->speed[0] = dx * speed, x->speed[1] = dy * speed;
    x->iint[3] = (s32)sm4sh_art_param(w, e, 5);
    x->iint[4] = x->iint[3] - 1;   // (the throw's tick counts: the last record 49 ticks on, sp_rockman_n_fwd 395 .. 443)
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + BLADE_THROW_DX * (f32)x->lr, owner->posture.pos.y + BLADE_THROW_DY, 0.0F);
    x->move = sm4sh_ext(owner)->motion;
    x->instance = sm4sh_ext(owner)->attack_instance;
    blade_motion(w, e, BLADE_FLY, BLADE_M_FLY);
    blade_box(w, e, owner);
    x->created = 1;   // (it stands at the throw's place on this tick: its flight starts on the next)
}

static void blade_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    switch (x->status) {
    case BLADE_HELD: {   // held while the special that made it runs (a held blade whose owner left the status is not recorded: it goes)
        const Entity *o = article_owner(w, e);
        if (!o || o->kind != SM_KIND_FIGHTER || sm4sh_cext(o)->status != x->gen_status) {
            x->removed = 1;
            return;
        }
        break;
    }
    case BLADE_FLY:
        hitbox_tick_records(&e->hit);
        if (--x->iint[4] <= 0) {   // (its flight's end: the common item poof as it goes, sp_rockman_n_fwd 444; claim sm4sh.fx.item-lost-poof)
            sm4sh_item_lost_poof(w, e);
            x->removed = 1;
            return;
        }
        break;
    case BLADE_STUCK:
        if (--x->iint[4] <= 1) {   // (the last record shows it lost, sp_rockman_n_down 557, gone the next; the poof on that tick)
            blade_motion(w, e, BLADE_LOST, BLADE_M_LOST);
            sm4sh_item_lost_poof(w, e);
            x->situation = 2;
            e->situation = SM_AIR;
            return;
        }
        break;
    default:
        x->removed = 1;
        return;
    }
    x->frame += x->rate;
    x->status_frame += 1.0F;
    wsound_step(w, e, x->rate, x->frame);
}

static void blade_move(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status == BLADE_HELD) {   // it rides his hand as his pose has it this tick
        art_hold_place(w, e, article_owner(w, e));
        if (x->created) e->posture.pos_prev = e->posture.pos;
        return;
    }
    if (x->status != BLADE_FLY || x->created) return;
    Vec3 p0 = e->posture.pos;
    e->posture.pos.x += x->speed[0];
    e->posture.pos.y += x->speed[1];
    e->kin.ch[KIN_SELF] = v3(x->speed[0], x->speed[1], 0.0F);
    f32 hy;
    Vec2 a = { p0.x, p0.y - BLADE_FLOOR_DY }, b = { e->posture.pos.x, e->posture.pos.y - BLADE_FLOOR_DY };
    if (x->speed[1] < 0.0F && sm4sh_weapon_floor_cross(w, a, b, &hy)) {
        e->posture.pos.y = hy + BLADE_FLOOR_DY;   // into the floor: it sticks there (claim sm4sh.rockman.blade-stick)
        x->speed[0] = x->speed[1] = 0.0F;
        hitbox_clear_all(&e->hit);
        blade_motion(w, e, BLADE_STUCK, BLADE_M_STUCK);
        x->situation = 0;
        e->situation = SM_GROUND;
        x->iint[3] = x->iint[4] = BLADE_STUCK_LIFE;
    }
}
