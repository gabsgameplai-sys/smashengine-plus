// ult_sound_native.c — weapon, hit-element and shield-break sounds (see ult_sound_native.h).
//
// Every rule below was read off the game's SoundModule log (run_probe.py --soundlog, tools/ult_sndcmp.py): the label, the weapon that
// plays it (a play_se / play_status_se whose boma is a weapon, port -1 in the log) and the tick relative to the weapon's own trace
// record. Claims ult.audio.weapon-se (research/ultimate/claims.toml) lists the samples of each rule. Nothing here reads or writes a
// sim state: the article fields it looks at (status, status_frame, born, hit_victim, situation) are the ones the weapon keeps anyway.
#include "ult_sound_native.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_article.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_lua.h"
#include "ult_sound.h"

// WEAPON_KIND_* of the weapons with a rule here (the trace's item kind)
enum {
    K_LINK_ARROW = 0x1F, K_TOON_ARROW = 0xC3, K_YOUNG_ARROW = 0x1A8,
    K_LINK_BOOM = 0x1D, K_TOON_BOOM = 0xC1, K_YOUNG_BOOM = 0x1A6,
    K_LINK_BOMB = 0x78, K_TOON_BOMB = 0x7B, K_YOUNG_BOMB = 0x98,
    K_SAMUS_CSHOT = 0x25, K_SAMUS_SUPERMISSILE = 0x2B,
    K_MARIO_FIREBALL = 0x15, K_MARIOD_CAPSULE = 0xD7,
    K_WOLF_BULLET = 0xCA, K_PIT_ARROW = 0x91, K_PITB_ARROW = 0xE5,
    K_PIKACHU_JOLT = 0x4D, K_NESS_PK_FIRE = 0x60, K_NESS_PK_THUNDER = 0x61,
    K_SHEIK_NEEDLE = 0x73, K_SAMUS_MISSILE = 0x27, K_ROCKMAN_BLADE = 0x8E, K_ROCKMAN_COIL = 0x147, K_SIMON_CROSS = 0x1AF, K_RICHTER_CROSS = 0x1C0, K_SNAKE_GRENADE = 0x96,
    K_RIDLEY_BREATH = 0x1B7, K_INKLING_INKBULLET = 0x185, K_INKLING_SPLASHBOMB = 0x186,
};

enum {   // when a rule fires
    T_BORN,     // the tick the weapon was made
    T_STATUS,   // the tick it entered `status` (status_frame 0)
    T_AFTER,    // `frame` ticks into `status`
    T_HIT,      // the tick it hurt a fighter
    T_BOUNCE,   // the tick a bouncing shot is on the floor (its bounce record)
    T_TOUCH,    // the tick it meets the stage without a hit (Ground.is_touch in its loop; PB-U-WLUA)
    T_LIFE,     // the tick its life (WEAPON_INSTANCE_WORK_ID_INT_LIFE, the port's) is `frame` in `status` (PB-U-WLUA)
};

enum { F_STATUS = 1 };   // play_status_se: ends with the weapon's status

typedef struct Rule {
    s32 kind;
    u8 when;
    s32 status;       // T_STATUS / T_AFTER
    u32 frame;        // T_AFTER
    s32 prev;         // T_STATUS: the status it came from (-1: any)
    const char *fmt;  // the label; "%s" is the owner's fighter folder (se_<fighter>_special_N05)
    u32 flags;
} Rule;

// ref: lua2cpp_<fighter> weapon statuses (native play_se) and the weapons' sound scripts (link_boomerang: PLAY_STATUS S04 at frame 1, S05 at 4);
// the samples are in claims ult.audio.weapon-se
static const Rule kRules[] = {
    // PB-U-WSND (2026-11-22): the rows that stood in for the weapons' own sound scripts are gone; those scripts now run (ult_sound.c ult_sound_weapon, claim
    // ult.audio.weapon-sound-scripts): the arrows' N05 in STAY (sound_stick), the boomerangs' S04 / S05 (sound_fly / sound_turn), Samus's charge shot (now by its
    // charge: n02 .. n05), super missile S04 / bomb_l and homing missile S02 / bomb_s, Wolf's bullet N01, Pit's and Dark Pit's arrow N03, Ness's PK Fire S01 / S02
    // and PK Thunder H02, Sheik's needle N02, the crosses' S02 / S03 / S04, Rush Coil's H04. Each played twice with the script. What stays is the weapons' status
    // code and C++ (no sound script has it):
    // the bouncing shots: N02 on each bounce (their sound script only registers it, REG_LANDING_SE; the C++ plays it on the landing)
    { K_MARIO_FIREBALL, T_BOUNCE, 0, 0, -1, "se_mario_special_N02", 0 },
    { K_MARIOD_CAPSULE, T_BOUNCE, 0, 0, -1, "se_mariod_special_N02", 0 },
    // made: Pikachu's jolt N01 (status), Ness's PK Thunder H03 (status)
    { K_PIKACHU_JOLT, T_STATUS, 0, 0, -1, "se_pikachu_special_N01", F_STATUS },
    { K_NESS_PK_THUNDER, T_STATUS, 0, 0, -1, "se_ness_special_H03", F_STATUS },
    // explosions: Snake's grenade N04; Link's bomb L03 (and L02 nine ticks after it is pulled out), Toon Link's L02 when pulled out and the common bomb sound (m) as it goes off
    { K_SNAKE_GRENADE, T_STATUS, ULT_WS_BOMB_EXPLODE, 0, -1, "se_snake_special_N04", 0 },
    { K_LINK_BOMB, T_AFTER, ULT_WS_BOMB_HOLD, 9, -1, "se_link_special_L02", 0 },
    { K_LINK_BOMB, T_STATUS, ULT_WS_BOMB_EXPLODE, 0, -1, "se_link_special_L03", 0 },
    { K_TOON_BOMB, T_STATUS, ULT_WS_BOMB_HOLD, 0, -1, "se_toonlink_special_L02", 0 },
    { K_TOON_BOMB, T_STATUS, ULT_WS_BOMB_EXPLODE, 0, -1, "se_common_bomb_m", 0 },
    // Mega Man: the Metal Blade's throw N01; Rush Coil H02 when it springs a second time (status 4 from 0)
    { K_ROCKMAN_BLADE, T_STATUS, ULT_WS_BLADE_FLY, 0, -1, "se_rockman_special_N01", 0 },
    { K_ROCKMAN_COIL, T_STATUS, 4, 0, 0, "se_rockman_special_H02", 0 },
    // PB-U-WLUA, the weapons' main loops' play_se (lua2cpp: ridley_breath FLY, inkling_inkbullet HIT, inkling_splashbomb THROWN): Ridley's breath N05 on each
    // floor bounce; the ink bullet N02 where it meets the stage (its ripple); the Splat Bomb L03 with its sign at param_splashbomb start_signal_frame (30) of its life
    // (its L02 on each bound is played by the port's bound, ult_article.c sbomb_loop)
    { K_RIDLEY_BREATH, T_BOUNCE, 0, 0, -1, "se_ridley_special_N05", 0 },
    { K_INKLING_INKBULLET, T_TOUCH, 0, 0, -1, "se_inkling_special_N02", 0 },
    { K_INKLING_SPLASHBOMB, T_LIFE, 1, 30, -1, "se_inkling_special_L03", 0 },
};

// (the bank's labels are hashed lowercase: se_link_special_n05 for the entry named N05)
static void emit_label(World *w, Entity *e, const char *name, u32 flags)
{
    char lo[96];
    size_t n = 0;
    for (; name[n] && n + 1 < sizeof lo; n++) lo[n] = name[n] >= 'A' && name[n] <= 'Z' ? (char)(name[n] + 32) : name[n];
    lo[n] = 0;
    u64 h = ult_h40(lo);
    u32 ev[USE_NARGS] = { (u32)h, (u32)(h >> 32), flags, 0, 0 };
    sim_emit(w, e, ULT_EV_SE, ev, USE_NARGS);
}

static const char *owner_name(World *w, const Entity *e)
{
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || own->game != SM_GAME_ULTIMATE) return NULL;
    return ult_kind_name(ult_char(w, own)->base.kind);
}


void ult_sound_native_late(World *w, Entity *e)
{
    const UltArticle *a = ult_cart(e);
    for (u32 i = 0; i < sizeof kRules / sizeof kRules[0]; i++) {
        const Rule *r = &kRules[i];
        if (r->kind != e->art.kind) continue;
        bool fire = false;
        switch (r->when) {
        case T_BORN: fire = a->born == w->tick; break;
        // (status_frame stays 0 through the weapon's own hitlag after a hit on its first tick: only the entry tick counts, not the frozen ones)
        case T_STATUS: fire = a->status == r->status && a->status_frame == 0 && !a->frozen && (r->prev < 0 || a->prev_status == r->prev); break;
        case T_AFTER: fire = a->status == r->status && a->status_frame == r->frame; break;
        case T_HIT: fire = a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER; break;
        case T_BOUNCE: fire = e->situation == SM_GROUND && !a->ended; break;
        case T_TOUCH: fire = a->touched && !a->touched_hit && a->hit_victim < 0; break;
        case T_LIFE: fire = a->status == r->status && a->life == (s32)r->frame && !a->frozen; break;
        default: break;
        }
        if (!fire) continue;
        char name[96];
        if (strstr(r->fmt, "%s")) {
            const char *on = owner_name(w, e);
            if (!on) continue;
            snprintf(name, sizeof name, r->fmt, on);
        } else {
            snprintf(name, sizeof name, "%s", r->fmt);
        }
        emit_label(w, e, name, (r->flags & F_STATUS) ? USE_F_STATUS : 0);
    }
}

// --- hits ---------------------------------------------------------------------------------------------------------------------

enum { EL_NONE, EL_FIRE, EL_ELEC };
enum { A_KICK = 2, A_BOMB = 0xB };
enum { ST_SHIELD_BREAK_FLY = 92, ST_DEAD = 181 };   // FIGHTER_STATUS_KIND_DEAD (0xB5)   // FIGHTER_STATUS_KIND_SHIELD_BREAK_FLY (0x5C), the trace's state 92

// A weapon whose hit has a sound label of its own, played on the victim in place of the common hit sound: the cross (sound attribute 0x62, "se_<fighter>_special_s06_")
// and Dr. Mario's capsule (0x31, "se_mariod_special_n03"). The generic hit event is turned into attribute 0xFE, which the presentation plays as nothing.
static const char *own_hit_label(const Entity *atk)
{
    if (!atk || atk->kind != SM_KIND_ARTICLE) return NULL;
    switch (atk->art.kind) {
    case K_SIMON_CROSS: return "se_simon_special_s06";
    case K_RICHTER_CROSS: return "se_richter_special_s06";
    case K_MARIOD_CAPSULE: return "se_mariod_special_n03";
    default: return NULL;
    }
}

// The natively made hitboxes: ATTACK never ran for them, so the hitbox carries no sound attribute (ult_sound_attack) and the element is only the collision attr
// the weapon's table gave (UltArticle.hb_attr); the game's values are read off its play_hit_se / play_damage_se rows (claim ult.audio.native-hit-attr)
u32 ult_sound_native_hit_fix(const Entity *atk, u32 *attr, u32 *level)
{
    if (!atk || atk->kind != SM_KIND_ARTICLE) return EL_NONE;
    if (own_hit_label(atk)) { *attr = 0xFEu; return EL_NONE; }
    switch (atk->art.kind) {
    case K_LINK_BOMB: if (!*attr) *attr = A_KICK; return EL_NONE;
    case K_ROCKMAN_BLADE: if (!*attr) *attr = 3, *level = 2; return EL_NONE;   // (cutup: se_common_sword_hit_l, sp_rockman_blade 365, sp_rockman_ground 385)
    case K_SNAKE_GRENADE: if (!*attr) *attr = A_BOMB, *level = 2; return EL_FIRE;   // (sp_snake_grenade_cook 469: bomb_damage_l + fire_l_damage)
    case K_TOON_BOMB: case K_YOUNG_BOMB: if (!*attr) *attr = A_BOMB; return EL_FIRE;
    default: return EL_NONE;
    }
}

void ult_sound_native_hit(World *w, Entity *victim, const Entity *atk, const struct Hitbox *hb, u32 attr, u32 level, u32 native_elem)
{
    (void)attr;
    const char *own = own_hit_label(atk);
    if (own) {
        u64 oh = ult_h40(own);
        u32 oev[USE_NARGS] = { (u32)oh, (u32)(oh >> 32), 0, 0, 0 };
        sim_emit(w, victim, ULT_EV_SE, oev, USE_NARGS);
    }
    u32 el = native_elem;
    if (atk && hb) {
        s32 hbi = (s32)(hb - atk->hit.hb);
        if (hbi >= 0 && hbi < SM_HITBOXES) {
            u64 at = atk->kind == SM_KIND_ARTICLE ? ult_cart(atk)->hb_attr[hbi] : ult_cext(atk)->hb_attr[hbi];
            static u64 fire, elec;
            if (!fire) fire = ult_h40("collision_attr_fire"), elec = ult_h40("collision_attr_elec");
            if (at == fire) el = EL_FIRE;
            else if (at == elec) el = EL_ELEC;
        }
    }
    if (el == EL_NONE) return;
    // the victim's element sound by the hit's sound level (play_damage_se's second argument: 0 s, 1 m, 2 l; ll plays l)
    static const char *const kLv[4] = { "s", "m", "l", "l" };
    char name[64];
    snprintf(name, sizeof name, "se_common_%s_%s_damage", el == EL_FIRE ? "fire" : "elec", kLv[level & 3u]);
    u64 h = ult_h40(name);
    u32 ev[USE_NARGS] = { (u32)h, (u32)(h >> 32), 0, 0, 0 };
    sim_emit(w, victim, ULT_EV_SE, ev, USE_NARGS);
}

// --- shield break ---------------------------------------------------------------------------------------------------------------

void ult_sound_native_status(World *w, Entity *e, s32 old_status, s32 new_status)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    // the shield's break (SHIELD_BREAK_FLY): se_common_guardbreak on the fighter (claim ult.audio.shield-break-se)
    if (new_status == ST_SHIELD_BREAK_FLY && old_status != ST_SHIELD_BREAK_FLY) emit_label(w, e, "se_common_guardbreak", 0);
    // Hero's Command Selection (claim ult.audio.brave-command-se): the menu's opening se_brave_special_l18 as SPECIAL_LW_START (479) begins, the pick's se_brave_special_l01 as
    // the chosen command starts (SPECIAL_LW_SELECT 493 -> 497); the game plays both from its C++ (play_se_no3d, no script line): sp_brave_m10 1527 / 1677, every sp_brave_m* and vk_*
    if (new_status != old_status && (new_status == 479 || (new_status == 497 && old_status == 493))) {
        const char *fn = ult_kind_name(ult_char(w, e)->base.kind);
        if (fn && !strcmp(fn, "brave")) emit_label(w, e, new_status == 479 ? "se_brave_special_l18" : "se_brave_special_l01", 0);
    }
    // the KO (DEAD): se_common_stage_fall and the fighter's own cry vc_<fighter>_missfoot01 (claim ult.audio.ko-se: Mario 1 sample, Fox 11, of which 2 are the cry's 02 take; the
    // take is the game's own random pick, ours plays 01). Where the interpreter runs the Dead status (every fighter by default) its init plays both itself
    // (sub_dead_uniq_process_init: se_common_stage_fall and get_common_sound_label(DEAD); claim ult.dead.area-out): this is only for a fighter on its hand port
    if (new_status == ST_DEAD && old_status != ST_DEAD && !ult_lua_runs_dead(w, e)) {
        emit_label(w, e, "se_common_stage_fall", 0);
        const char *fn = ult_kind_name(ult_char(w, e)->base.kind);
        if (fn) {
            char vc[64];
            snprintf(vc, sizeof vc, "vc_%s_missfoot01", fn);
            emit_label(w, e, vc, 0);
        }
    }
}

// --- the native sounds of a motion change (PB-NOTES-D) ----------------------------------------------------------------------------------

// Link's bow charged in full: the status code changes the motion to special_n / special_air_n and plays se_link_special_n04 on that tick (pbnd link.txt:
// the game's sound log 630, the motion is special_n from the 631 record; the sound script's N02 loop follows from 631, which the sim already plays).
// ref: claim ult.audio.link-arrow-max (the status code's own play_se; not in sound_specialn)
void ult_sound_native_motion(World *w, Entity *e, u64 old_kind, u64 new_kind)
{
    if (e->kind != SM_KIND_FIGHTER || old_kind == new_kind) return;
    static u64 k_n, k_an;
    if (!k_n) k_n = ult_h40("special_n"), k_an = ult_h40("special_air_n");
    if ((new_kind != k_n && new_kind != k_an) || old_kind == k_n || old_kind == k_an) return;   // (not the air / ground switch of a landing)
    const char *fn = ult_kind_name(ult_char(w, e)->base.kind);
    if (fn && !strcmp(fn, "link")) emit_label(w, e, "se_link_special_n04", 0);
}
