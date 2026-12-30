// sm4sh_msc_sys_art.c — the natives of the ported articles' MSC (Sm4shWeaponDef.art; task PB-S-ART2): the weapon side of
// WorkModule, StatusModule, GroundModule's touch queries and the article's own natives that a weapon file like the Gordo's calls
// and the blaster bullet's (sm4sh_msc_sys.c sys_weapon) does not. Tried before sys_weapon's own table, for a ported article only,
// so the traced bullet's calls stay as they were.
//
// Every binding was read off the game's own calls: the Cemu systraces of the article scenarios (tests/sm4sh/sp_dedede_gordo_*.txt,
// `run_probe.py --systrace`: arguments and result per call) against the probe's item record of the same tick (claims
// sm4sh.gordo.*). What the kinetic types do (the flight, the stop) is sm4sh_weapon.c's art_move.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_msc.h"
#include "sm4sh_sound.h"
#include "sm4sh_weapon.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

static f32 asf(u32 u)
{
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static u32 asu(f32 f)
{
    u32 u;
    memcpy(&u, &f, sizeof u);
    return u;
}

// The article's parameter k (column k of its custom row in the owner's vl group; claim sm4sh.gordo.params).
f32 sm4sh_art_param(const World *w, const Entity *e, u32 k)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    const CharData *cd = world_char(w, x->chr);
    if (!d || !cd || d->pgroup <= 0) return 0.0F;
    const Sm4shChar *ch = (const Sm4shChar *)cd;
    if ((u32)d->pgroup >= ch->nvl) return 0.0F;
    const Sm4shVlGroup *g = &ch->vl[d->pgroup];
    if (d->pcol > 0) {   // a block of a group read flat (the flowerpot's: Villager's group 16 from value 12; claim sm4sh.pot.params)
        u32 at = (u32)d->pcol + k;
        return g->v && at < (u32)g->count * g->per ? sm4sh_vl(w, e, ch, (u32)d->pgroup, at) : 0.0F;
    }
    u32 row = x->iint[5] >= 0 && x->iint[5] < g->count ? (u32)x->iint[5] : 0;
    return k < g->per && g->v ? sm4sh_vl(w, e, ch, (u32)d->pgroup, row * g->per + k) : 0.0F;
}

// Wario's bike's status float 0xA (its turn loop's frame at the stop, which the end reads for its motion's first frame) is kept in status float 3,
// which the bike does not use (the article keeps 4 status floats)
static bool bike_turn_float(const Sm4shWeaponDef *d, u32 id) { return d && d->art == S4ART_WBIKE && id == 0x0100000Au; }

static s32 *work_int(Sm4shWeaponExt *x, u32 id)
{
    u32 k = id & 0xFFFFFF;
    if ((id >> 24) == 0x10 && k < (u32)SM_ARRAY_COUNT(x->iint)) return &x->iint[k];
    if ((id >> 24) == 0x11 && k < 4) return &x->sint[k];
    return NULL;
}

// Status ints past the four the bullet uses (the Gordo's 6, 7, 8): kept in the status float slots' neighbours would grow the ext;
// the Gordo's status ints 6..8 live in sint_hi.
static s32 *work_int_hi(Sm4shWeaponExt *x, u32 id)
{
    u32 k = id & 0xFFFFFF;
    if ((id >> 24) == 0x11 && k >= 4 && k < 12) return &x->sint_hi[k - 4];
    return NULL;
}

static bool flag_get(const Sm4shWeaponExt *x, u32 id)
{
    u32 k = id & 0xFFFFFF;
    if ((id >> 24) == 0x21) return k < 32 && (x->sflag >> k & 1);
    if ((id >> 24) == 0x20) return k < 32 && (x->iflag >> k & 1);
    return false;
}

static void flag_set(Sm4shWeaponExt *x, u32 id, bool v)
{
    u32 k = id & 0xFFFFFF, *p = (id >> 24) == 0x21 ? &x->sflag : (id >> 24) == 0x20 ? &x->iflag : NULL;
    if (!p || k >= 32) return;
    if (v) *p |= 1u << k;
    else *p &= ~(1u << k);
}

static s32 side_index(u32 bit) { return bit == 1 ? 0 : bit == 2 ? 1 : bit == 4 ? 2 : bit == 8 ? 3 : -1; }

bool sm4sh_msc_sys_art(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    World *w = c->w;
    Entity *e = c->e;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    if (!d || !d->art) return false;
    u32 sel = n ? a[0] : 0;
    *ret = 0;
    if (sm4sh_artl_sys(c, id, a, n, ret)) return true;   // (Link's articles: sm4sh_art_link.c)
    if (sm4sh_arts_sys(c, id, a, n, ret)) return true;   // (Samus's homing Missile and bomb: sm4sh_art_samus.c)
    if (sm4sh_artd_sys(c, id, a, n, ret)) return true;   // (Duck Hunt's, Bowser Jr.'s, Pac-Man's and Villager's: sm4sh_art_dhj.c)
    if (d->art == S4ART_PKFIRE) {   // Ness's PK Fire (pkfire.mscsb; sm4sh_weapon.c art_pkfire_*, claim sm4sh.ness.pkfire-pillar)
        switch (SYS(id, sel)) {
        // PostureModule add_pos (0, column 6, 0): the pillar's rise over the bullet's place, which the game shows on the hit's tick (5.583 over 2.583,
        // sp_ness_s_pillar 422) where this file's dispatcher runs the init line a tick later: made in art_resolve as the pillar is made
        case SYS(0x14, 0x2716):   // (the Mii Gunner's Flame Pillar: its init's add_pos is its rise, on the tick it is made, mii_g_s 429, mii_g_as 431)
            if (d->kind == 291 && n >= 4) e->posture.pos.y += asf(a[2]), e->posture.pos_prev.y = e->posture.pos.y;
            return true;
        case SYS(0x14, 0x2713): if (n >= 2) x->size_mul = asf(a[1]); return true;   // set_scale: the pillar's, its boxes' too (radius 6.4675 at 0.995, 423)
        case SYS(0x10, 0xB): case SYS(0x10, 0xC): return true;   // KineticModule's energies on / off: the flight and the gravity (art_pkfire_kinetic, _fall)
        case SYS(0x21, 9): x->removed = 1; return true;   // gone: its life's end, the bullet's touch
        case SYS(0x2D, 0x2712): case SYS(0x1C, 3): return true;   // (an attack setting nothing reads; its end's effect: presentation)
        default: break;
        }
    }
    // Zelda's Din's Fire (dein.mscsb, dein_s.mscsb; claims sm4sh.zelda.dein-*); the Mii Gunner's Stealth Burst runs the same natives (stealthbomb.mscsb,
    // stealthbomb_s.mscsb; claim sm4sh.miigunner.stealth-burst)
    if (d->art == S4ART_DEIN || d->art == S4ART_DEIN_S || d->art == S4ART_SBURST || d->art == S4ART_SBURST_S) {
        switch (SYS(id, sel)) {
        case SYS(0x10, 0x11):   // KineticModule 0x11 (energy, x, y): its flight's speed, its line 4's every frame
            if (n >= 4) x->speed[0] = asf(a[2]), x->speed[1] = asf(a[3]);
            return true;
        case SYS(0x0A, 4): case SYS(0x0A, 5): {   // cos / sin (radians): its angle
            f32 s, cs;
            sm4sh_sincos(n >= 2 ? asf(a[1]) : 0.0F, &s, &cs);
            *ret = asu(sel == 4 ? cs : s);
            return true;
        }
        case SYS(0x0F, 1): {   // ControlModule: its owner's stick y (it turns the flame while its flag 0 is off)
            const Entity *o = world_entity(w, e->art.spawner);
            *ret = asu(o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? sm4sh_cext(o)->pad.stick[1] : 0.0F);
            return true;
        }
        case SYS(0x16, 2):   // WorkModule add_float (value, id): its life and the burst's countdown (status floats 0, 1)
            if (n >= 3 && (a[2] >> 24) == 0x01 && (a[2] & 0xFFFFFF) < 4) x->sfloat[a[2] & 0xFFFFFF] += asf(a[1]);
            return true;
        // the explosion at its place: (3, article) in both files, Zelda's (3, 1) and the Gunner's (3, 9); Zelda's def numbers her explosion 3 (its
        // first argument), the Gunner's takes the article from the second
        case SYS(0x20, 0x271B):
            if (n >= 3 && d->art == S4ART_SBURST) sm4sh_art_spawn_from(w, e, (s32)a[2]);
            else if (n >= 2) sm4sh_art_spawn_from(w, e, (s32)a[1]);
            return true;
        case SYS(0x21, 9): case SYS(0x21, 0xD): x->removed = 1; return true;   // gone
        case SYS(0x21, 0xE): case SYS(0x0E, 0x2714): return true;   // (its burst's and the explosion's effects: presentation)
        case SYS(0x14, 0x2713): case SYS(0x0D, 0x2710): return true;   // (the Stealth Burst's bomb grows 1 .. 1.5 with its age (no box), its blast's camera shake: presentation)
        default: break;
        }
    }
    switch (SYS(id, sel)) {
    // --- the runtime's random numbers (as a fighter's, sm4sh_msc_sys_wide.c): the Gordo's wall stick is a draw against a parameter ---
    case SYS(0x09, 0): *ret = n >= 2 && (s32)a[1] > 0 ? rng_gameplay(w, entity_index(w, e), "msc_rand", a[1]) : 0; return true;
    case SYS(0x0A, 6): *ret = asu((f32)rng_gameplay(w, entity_index(w, e), "msc_randf", 1u << 24) * (1.0F / 16777216.0F)); return true;
    // --- math: selector 1 atan2(y, x) (the Gordo's touch normal (0, 1) -> -0.0 for atan2(-nx, ny)) ---
    case SYS(0x0A, 1): *ret = n >= 3 ? asu(sm4sh_atan2(asf(a[1]), asf(a[2]))) : 0; return true;
    // --- KineticModule: selector 1 / 2 (energy 1) the flight's speed y / x (the Gordo's bounce reads y before it bounces:
    // sp_dedede_gordo_far 425, -1.823 = the last tick's -1.674 less the gravity) ---
    case SYS(0x11, 1): *ret = asu(x->speed[1]); return true;
    case SYS(0x11, 2): *ret = asu(x->speed[0]); return true;
    // (KineticModule 0 (energy): Wario's bike's speed along its facing, which its wheelie reads to end itself under its column 43, 1.5: sp_wario_s_wheelie
    // 414 `11: 0 1 -> 3ffeb83f` 1.99 .. 470 1.49 and its end motion; claim sm4sh.wario.bike-wheelie)
    case SYS(0x11, 0): if (d->art != S4ART_WBIKE) return false; *ret = asu(x->speed[0] * (f32)x->lr); return true;
    // --- KineticModule: change_kinetic (type): the flowerpot's bounce off the floor (0x21, its status 1 main) ---
    case SYS(0x10, 0): if (n >= 2) sm4sh_art_kinetic(w, e, (s32)a[1]); return true;
    // --- Robin's articles (claim sm4sh.reflet.thunder-article): KineticModule 0x11 (energy, x, y) sets the flight's speed (Thoron's status 5: 7 along
    // its facing; Arcfire's pillar: 0, -column 4), 0xF (energy, x, y) its acceleration (0 in every call); PostureModule 0x14 3 (x, y, z) sets its
    // place, 0x15 6 its rotation (0: the shots fly level) ---
    case SYS(0x10, 0x11):   // (and the Leaf Shield's throw: 2.3 along its facing, its status 1 init, sp_rockman_lw_throw 460)
        if (d->art < S4ART_THUNDER && d->art != S4ART_LEAF) return false;
        if (n >= 4) x->speed[0] = asf(a[2]), x->speed[1] = asf(a[3]);
        return true;
    case SYS(0x10, 0xF): case SYS(0x10, 0x15): if (d->art < S4ART_THUNDER && d->art != S4ART_LEAF) return false; return true;
    case SYS(0x14, 3):
        if (d->art < S4ART_THUNDER) return false;
        if (n >= 4) e->posture.pos = v3(asf(a[1]), asf(a[2]), asf(a[3]));
        return true;
    case SYS(0x15, 6): if (d->art < S4ART_THUNDER) return false; *ret = 0; return true;
    case SYS(0x0A, 4): case SYS(0x0A, 5): {   // cos / sin (radians; Thoron's flight along its rotation)
        if (d->art < S4ART_THUNDER || n < 2) return false;
        f32 sn, cs;
        sm4sh_sincos(asf(a[1]), &sn, &cs);
        *ret = asu(sel == 4 ? cs : sn);
        return true;
    }
    // ControlModule 0: Wario's bike reads its rider's stick x as it drives, and turns (its status 5) on one pushed back (sp_wario_s_turn 430
    // `f: 0 -> bf800000`, then `18: 9 -> 5`; unbound, the bike never turned: the 2026-12-20 playtest; claim sm4sh.wario.bike-turn)
    // (ControlModule 1, the stick y: its wheelie (status 3) goes on while it is held up, its end on its let go: sp_wario_s_wheelie 413 `f: 1 -> 3f19999a`,
    // 470 the end; claim sm4sh.wario.bike-wheelie)
    case SYS(0x0F, 0): case SYS(0x0F, 1): {
        if (d->art != S4ART_WBIKE) return false;
        const Entity *o = world_entity(w, e->art.spawner);
        *ret = asu(o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? sm4sh_cext(o)->pad.stick[sel] : 0.0F);
        return true;
    }
    // --- MotionModule: change_motion (motion, frame, rate) in its other forms; the frame ---
    case SYS(0x12, 1): case SYS(0x12, 0x26): case SYS(0x12, 0x2B): case SYS(0x12, 0x38):
        if (n >= 2) sm4sh_art_motion(w, e, (s32)a[1], n >= 4 ? asf(a[3]) : 1.0F);
        // (the Leaf Shield's throw goes on from the orbit's frame, Fly from frame 33 of Shield, sp_rockman_lw_throw 460; Rush Coil's landing keeps its
        // spring's frame, motion 20 from 7, sp_rockman_hi_air 342; the older ports start at 0)
        if (n >= 3 && sel == 1 && (d->art == S4ART_LEAF || d->art == S4ART_RUSH) && asf(a[2]) > 0.0F) x->frame = asf(a[2]);
        // (Wario's bike's turn end from the frame its MSC picks by the loop's length: motion 0x2A from 4, sp_wario_s_turn 465)
        if (n >= 3 && sel == 1 && d->art == S4ART_WBIKE && asf(a[2]) > 0.0F) x->frame = asf(a[2]);
        return true;
    case SYS(0x12, 3): case SYS(0x12, 0x25): {   // (motion[, frame]): the motion kept, its frame as given
        f32 fr0 = x->frame;
        if (n >= 2 && (s32)a[1] != x->motion) {
            sm4sh_art_motion(w, e, (s32)a[1], x->rate);
            // (Wario's bike: its start's ground motion to the air one keeps the frame, 0 -> 1 over the change: sp_wario_s_ground 381)
            if (d->art == S4ART_WBIKE) x->frame = fr0;
        }
        // (the Lloid Rocket's slowdown: motion 12 from frame 23, the flight's frame, sp_murabito_s_tap 496 `12: 3 c 41b80000`, then frame 23)
        // (and its rider's wait, motion 4 with no frame given: the frame goes on, 16, 17 .., s_hold 396)
        if (sel == 3 && d->art >= S4ART_ROCKET) x->frame = n >= 3 ? asf(a[2]) : fr0;
        return true;
    }
    case SYS(0x12, 7): *ret = (u32)x->motion; return true;
    // (an article with an animation, the Phantom: 0 its end frame as an int, 0x2712 whether the motion is at its end: motion 12 ends on
    // frame 79 (0x4F), its status 4 on that tick, sp_zelda_lw 482, 488)
    case SYS(0x12, 0):
        if (!d->limb_clip) return false;
        *ret = (u32)(s32)sm4sh_art_motion_end(w, e);
        return true;
    case SYS(0x12, 0x2712):
        if (!d->limb_clip) return false;
        *ret = x->frame >= sm4sh_art_motion_end(w, e);
        return true;
    // --- PostureModule: 0 the facing as a float, 3 the position's z (0 on the stage plane) ---
    case SYS(0x15, 0): *ret = asu((f32)x->lr); return true;
    case SYS(0x15, 3): *ret = asu(e->posture.pos.z); return true;
    case SYS(0x15, 1): *ret = asu(e->posture.pos.x); return true;   // (1 / 2 the position's x / y: the Phantom's -70, 0.01, sp_zelda_lw 399)
    case SYS(0x15, 2): *ret = asu(e->posture.pos.y); return true;
    case SYS(0x1A, 0x1A): return true;   // (the Phantom's ground point at its place: it stands on the floor already)
    case SYS(0x14, 2): case SYS(0x14, 0x271C): return true;   // (the Gordo's unused turn helper)
    // --- WorkModule: set / get float (0x01 status floats; 0x02 parameters), ints (0x10 instance, 0x11 status, 0x12 parameters),
    // flags (0x20 instance, 0x21 status) ---
    case SYS(0x16, 0):
        if (n >= 3 && bike_turn_float(d, a[2])) x->sfloat[3] = asf(a[1]);
        if (n >= 3 && (a[2] >> 24) == 0x01 && (a[2] & 0xFFFFFF) < 4) x->sfloat[a[2] & 0xFFFFFF] = asf(a[1]);
        if (n >= 3 && (a[2] >> 24) == 0x00 && (a[2] & 0xFFFFFF) < SM_ARRAY_COUNT(x->ifloat)) x->ifloat[a[2] & 0xFFFFFF] = asf(a[1]);
        return true;
    case SYS(0x17, 0):
        if (n < 2) return true;
        if (d->art == S4ART_THUNDER && x->status == 6 && a[1] == 1) {   // Thoron's touch end reads its float 1 till it is under 0: 7, 0, -7 on its three
            *ret = asu(sm4sh_art_param(w, e, 9) * (1.0F - x->status_frame));   // mains (the head's step less a step a tick), gone on the third
            return true;                                                         // (sp_reflet_n_arc 1032 .. 1034 `17: 0 1`; claim sm4sh.reflet.thoron-touch)
        }
        if (bike_turn_float(d, a[1])) *ret = asu(x->sfloat[3]);
        else if ((a[1] >> 24) == 0x01 && (a[1] & 0xFFFFFF) < 4) *ret = asu(x->sfloat[a[1] & 0xFFFFFF]);
        else if ((a[1] >> 24) == 0x02) *ret = asu(sm4sh_art_param(w, e, a[1] & 0xFFFFFF));
        else if ((a[1] >> 24) == 0x00 && (a[1] & 0xFFFFFF) < SM_ARRAY_COUNT(x->ifloat)) *ret = asu(x->ifloat[a[1] & 0xFFFFFF]);   // (instance floats: the Phantom's charge 4)
        return true;
    case SYS(0x16, 6): case SYS(0x16, 7): case SYS(0x16, 9): case SYS(0x16, 0xA): {
        u32 wid = sel == 7 ? (n >= 3 ? a[2] : 0) : (n >= 2 ? a[1] : 0);
        if ((wid >> 24) == 0x12) {
            if (sel == 6) *ret = (u32)(s32)sm4sh_art_param(w, e, wid & 0xFFFFFF);
            return true;
        }
        s32 *p = work_int(x, wid);
        if (!p) p = work_int_hi(x, wid);
        if (!p) return false;
        if (sel == 6) *ret = (u32)*p;
        else if (sel == 7) *p = (s32)a[1];
        else if (sel == 9) (*p)++;
        else (*p)--;
        return true;
    }
    case SYS(0x16, 0x10): case SYS(0x16, 0x2712): *ret = n >= 2 && flag_get(x, a[1]); return true;   // (0x2712: the same test, Mega Man's articles)
    case SYS(0x16, 0x2710): if (n >= 2) flag_set(x, a[1], true); *ret = 1; return true;
    case SYS(0x16, 0x2711): if (n >= 2) flag_set(x, a[1], false); *ret = 1; return true;
    // --- StatusModule: init_settings (situation, kinetic type, ground correct, ...): the kinetic type starts its flight
    // (sm4sh_weapon.c art_kinetic) ---
    // is_changing: 1 in the main run of the tick the status was changed (Rush Coil's countdown skips that run's tick: sp_rockman_hi 380)
    case SYS(0x18, 6):   // is_changing: the spring's first main of a status reads 1 (its motion is set there; sp_sonic_hi_spring 486: 15c6 18:6 -> 1)
        if (d->art == S4ART_SPRING) { *ret = x->status_frame == 0.0F || x->next_status >= 0; return true; }
        if (d->art < S4ART_RUSH) return false;
        *ret = x->changing || x->next_status >= 0; return true;
    case SYS(0x18, 5):
        if (n >= 4) {
            if (a[1] != 0xFFFFFFFFu) x->situation = (u8)a[1];
            x->ground_correct = (s32)a[3];
            // (arguments 6 .. 8 -1: the status's flags, ints and floats are kept; the Lloid Rocket's slowdown counts on from its flight's count,
            // sp_murabito_s_tap 496 `18: 5 ffffffff 21 7 0 0 ffffffff ffffffff ffffffff 0`, then int 0x11000000 reads 0x47; the older articles' calls keep
            // the reset they were fitted with)
            // (and Wario's bike's turn end, status 7, which picks its motion's first frame by the loop's float 0xA: sp_wario_s_turn 465)
            bool keep = (d->art >= S4ART_ROCKET || (d->art == S4ART_WBIKE && x->status == 7)) && n >= 9;
            if (!keep || a[6] != 0xFFFFFFFFu) x->sflag = 0;
            if (!keep || a[7] != 0xFFFFFFFFu) memset(x->sint, 0, sizeof x->sint), memset(x->sint_hi, 0, sizeof x->sint_hi);
            if (!keep || a[8] != 0xFFFFFFFFu) memset(x->sfloat, 0, sizeof x->sfloat);
            if (a[2] != 0xFFFFFFFFu) sm4sh_art_kinetic(w, e, (s32)a[2]);
        }
        return true;
    // --- GroundModule: 0xA the sides touched this tick (1 up, 2 the right wall, 4 the left, 8 down: sp_dedede_gordo_far 425 -> 8
    // on the floor), 0xD on the ground, 0xF (sides) whether the touched wall takes a stuck article (FD's walls: never reached),
    // 0x2719 / 0x271A stick to the wall on a side / let go ---
    case SYS(0x1A, 0xA): *ret = x->touch; return true;
    // 0x2722 (mask): whether it touched the stage this tick, in the bullet's bits (1 a floor, 2 / 4 a wall, 8 a ceiling: claim
    // sm4sh.weapon.touch) from its ground and side points (the egg's floor touch, sp_yoshi_egg_far 431); 0x16 (sides): 1 for FD's floor
    // (the flowerpot's break test, sp_murabito_pot_land 404: 0x16 8 -> 1; what else it answers is unrecorded)
    // (with no mask: any side touched; Greninja's water reads its floor touch, sp_gekkouga_hi 399 -> 1)
    case SYS(0x1A, 0x2722): {
        if (n < 2) {
            *ret = x->touch != 0;
            return true;
        }
        u32 t = (x->touch & 8 ? 1u : 0u) | (x->touch & 6) | (x->touch & 1 ? 8u : 0u);
        if (d->art >= S4ART_THUNDER) t = x->touch;   // (Robin's articles ask in the touch's own bits: Arcfire's floor is 8, sp_reflet_s_tap 418)
        *ret = n >= 2 && (t & a[1]) != 0;
        return true;
    }
    // (PK Flash's rise asks 0x16 0xff every tick and answers 0 in the air: sp_ness_n_hold 396 .. 419; its floor touch is its ground point's)
    case SYS(0x1A, 0x16): *ret = d->art == S4ART_PKFLASH ? (x->touch & 8) != 0 : 1; return true;
    // WorkModule 0xF (int, floor): one less down to the floor, answering whether it is there now (PK Flash's burst countdown, instance int 9: 15 at
    // the detonate, its burst status 13 ticks on, sp_ness_n_hold 420 / 433; PK Freeze's 6 and 4 ticks, sp_lucas_n_hold 420 / 424)
    case SYS(0x16, 0xF): {
        s32 *p = n >= 3 ? work_int(x, a[1]) : NULL;
        if (!p) return false;
        if (*p > (s32)a[2]) (*p)--;
        *ret = *p <= (s32)a[2];
        return true;
    }
    case SYS(0x1A, 0xD): *ret = x->situation == 0; return true;
    case SYS(0x1A, 0xF): *ret = 1; return true;
    case SYS(0x1A, 0x2719): case SYS(0x1A, 0x271A): return true;
    case SYS(0x1A, 0x2710): return true;   // (set_correct: the article's ground correction type, not modelled)
    // --- 0x1B (selector 3..6, side): the touch's point x, y and the surface normal x, y (sp_dedede_gordo_far 425: -6.684, 0.01,
    // 0, 1 on the floor) ---
    case SYS(0x1B, 3): case SYS(0x1B, 4): case SYS(0x1B, 5): case SYS(0x1B, 6): {
        s32 s = n >= 2 ? side_index(a[1]) : -1;
        *ret = s >= 0 ? asu(x->touch_at[s][sel - 3]) : 0;
        return true;
    }
    // --- the article's own: 0xA (x, y, z, 0, 0, angle) the bounce off the touched surface at that point (sm4sh_weapon.c
    // art_bounce), 0xD remove it, 0x3E8 (an effect at its end: presentation), 0x19 (unused by the Gordo's statuses) ---
    case SYS(0x21, 0xA):
        if (n >= 7) sm4sh_art_bounce(w, e, asf(a[1]), asf(a[2]), asf(a[6]));
        return true;
    case SYS(0x21, 0xD): x->removed = 1; return true;
    // (0x3E8 / 0x3E9 (frames): its fade in / out, instance flag 5 up for that many ticks: the Phantom's status 2 start and its end, 6 each,
    // flag 5 read 1 over sp_zelda_lw 399 .. 404 and 484 .. 488, 0 at 489 when its vanish status removes it; its opacity, instance float 2,
    // reads 1 once the fade in is over (405); claim sm4sh.zelda.phantom-fade)
    case SYS(0x21, 0x3E8): case SYS(0x21, 0x3E9):
        if (n >= 2 && a[1] > 0 && a[1] < 256) x->fade = (u8)a[1], x->fade_in = sel == 0x3E8, x->iflag |= 1u << 5;
        return true;
    case SYS(0x21, 0x19): return true;
    // --- an article's sounds (the flowerpot's bounce and break, 0x1E 0x2710 / 0x2716): emitted as its owner's (claim sm4sh.audio.msc-sound) ---
    // (0x271E (id): is the article's sound of that id playing; Wario's bike asks it before each start of Appear01 and plays it only on 0,
    // sp_wario_s_wheelie 399 -> 1 (the start's Appear01 of 380 still sounding), 492 -> 0. The sim doesn't know what sounds: it answers 0, and
    // the play that follows goes out as a unique play the presentation drops while that sound plays on (claim sm4sh.wario.bike-sounds))
    case SYS(0x1E, 0x271E): c->se_unique = n >= 2 ? a[1] : 0; *ret = 0; return true;
    case SYS(0x1E, 0x2710): case SYS(0x1E, 0x2714): case SYS(0x1E, 0x2715): case SYS(0x1E, 0x2716): case SYS(0x1E, 0x2717): case SYS(0x1E, 0x2718): {
        const Entity *o = world_entity(w, e->art.spawner);
        u32 kind = o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? (u32)sm4sh_char(w, o)->base.kind : 0;
        if (sel == 0x2710 && n >= 2 && c->se_unique && a[1] == c->se_unique) {
            sm4sh_sound_play(w, e, a[1], S4SE_F_UNIQUE, a[1]);
            c->se_unique = 0;
            *ret = a[1];   // (the handle: the id, as sm4sh_sound_msc answers)
            return true;
        }
        sm4sh_sound_msc(w, e, kind, sel, a, n, ret);
        return true;
    }
    // --- StopModule: whether the article is in a hit's stop (the Gordo's 9 ticks after it hit Fox: sp_dedede_gordo_hit 426..434
    // -> 1), the stop's frames (49 2 / 3) ---
    case SYS(0x30, 1): *ret = x->stop > 0 || x->main_stopped; return true;
    case SYS(0x49, 2): case SYS(0x49, 3): case SYS(0x4C, 0): return true;
    // --- AttackModule / HitModule: 0x2D 0x2710 (3) at the dead and stuck statuses (the article's hurtbox off), visibility 0x39 ---
    case SYS(0x2D, 0x2710): *ret = 1; return true;
    // AttackModule 0x272D (power): added to its boxes' damage (the Phantom's charge level x 1.2: its boxes 3 and 5 deal 11.97 and 14.07 to Fox
    // at level 7, x 1.05 staleness, sp_zelda_lw_max_near 481, 506)
    case SYS(0x2E, 0x272D): if (n >= 2) x->atk_add = asf(a[1]); *ret = 1; return true;
    case SYS(0x1C, 0x26): return true;   // (the Phantom's effect)
    case SYS(0x39, 0x2710): *ret = 1; return true;
    // (the Leaf Shield's four leaves, 0x2711 / 0x2716 (leaf, state): their hit parts switched with its statuses; answered 1 in every recorded call,
    // sp_rockman_lw_throw 391, 427; what they switch, the leaves' own collision with shots, is not modelled)
    case SYS(0x39, 0x2711): case SYS(0x39, 0x2716): if (d->art != S4ART_LEAF) return false; *ret = 1; return true;
    case SYS(0x29, 0x2714): return true;   // (Sonic's spring: a statement of its air start's status, no answer read; unrecorded)
    case SYS(0x29, 0x2712): *ret = 1; return true;   // (Rush Coil's hit state switches (0 / 1, 0 / 1): answered 1 in every recorded call, sp_rockman_hi 385)
    default: break;
    }
    if (d->art < S4ART_ROCKET) return false;
    // --- the Lloid Rocket's (and the later Villager articles') natives, each read off sp_murabito_s_tap's systrace (claim sm4sh.murabito.rocket) ---
    switch (SYS(id, sel)) {
    // WorkModule 0xB (value, int): adds to the int (the slowdown's life: 60 + the flight's count of 0x46, 496 `16: b 46 11000001`, then 0x82)
    case SYS(0x16, 0xB): {
        s32 *p = n >= 3 ? work_int(x, a[2]) : NULL;
        if (!p && n >= 3) p = work_int_hi(x, a[2]);
        if (p) *p += (s32)a[1];
        return true;
    }
    // KineticModule 0xA (energy): the flight's speed along its way (0.05, 0.1 .. 1.8: its x speed, 426 .. 461; the sound's pitch reads it)
    case SYS(0x11, 0xA): *ret = asu(x->speed[0] < 0.0F ? -x->speed[0] : x->speed[0]); return true;
    // its own presentation natives: 0x3EA (angle) its model's turn along its way, 0x3EB / 0x3EC its effects; sounds' pitch 0x1E 0x271B
    case SYS(0x21, 0x3EA): case SYS(0x21, 0x3EB): case SYS(0x21, 0x3EC): case SYS(0x1E, 0x271B): return true;
    // GroundModule 0x17 (sides): a touch of a damaging surface (0 on FD in every call)
    case SYS(0x1A, 0x17): return true;
    // GroundModule 0x1B 0x1A / 0x1B: the waiting rocket keeps its place in floats 5 / 6 and hands them to 0x1A 0x1A at its launch (no effect seen)
    case SYS(0x1B, 0x1A): *ret = asu(e->posture.pos.x); return true;
    case SYS(0x1B, 0x1B): *ret = asu(e->posture.pos.y); return true;
    // 0xA 3 (x, y, z): the vector's length
    case SYS(0x0A, 3): {
        f32 vx = n >= 2 ? asf(a[1]) : 0.0F, vy = n >= 3 ? asf(a[2]) : 0.0F, vz = n >= 4 ? asf(a[3]) : 0.0F;
        *ret = asu(sm_sqrtf(vx * vx + vy * vy + vz * vz));
        return true;
    }
    // WorkModule 0xF (int, floor): one less down to the floor, 1 when it is there (the sprout's life, 840 less 1 a tick and once more on its first
    // tick: 838 at sp_murabito_lw_full 394; its status 1, the withering, at 0)
    case SYS(0x16, 0xF): {
        s32 *p = n >= 2 ? work_int(x, a[1]) : NULL;
        s32 fl = n >= 3 ? (s32)a[2] : 0;
        if (p && *p > fl) (*p)--;
        *ret = p && *p <= fl;
        return true;
    }
    // Timber's articles' own: 0x31 (an 18-argument search box: the sprout's for the water, size column 3), GroundModule 0x2716 (stand on the floor),
    // HitModule 0x2716, PostureModule 0x14 4 (its turn along the floor), 0x27 6 (its fade): answered as recorded (1, 1, 0, 0, 0)
    case SYS(0x31, 0): *ret = 1; return true;
    case SYS(0x2A, 2): case SYS(0x2A, 0x2713):   // (the watered sprout: its tree, sm4sh_art_dhj.c)
        if (d && d->art == S4ART_SPROUT) return sm4sh_artd_sprout_sys(c->w, e, a[0], ret);
        return false;
    case SYS(0x1A, 0x2716): *ret = 1; return true;
    case SYS(0x2D, 0x2716): case SYS(0x14, 4): case SYS(0x27, 6): return true;
    // ControlModule 0xF 0: its rider's stick x (the ridden rocket's steering, instance int 7; unrecorded: no recording steers)
    case SYS(0x0F, 0): {
        const Entity *o = x->rider >= 0 && x->rider < w->nentities ? &w->entities[x->rider] : NULL;
        *ret = asu(o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_SM4SH ? sm4sh_cext(o)->pad.stick[0] : 0.0F);
        return true;
    }
    default:
        return false;
    }
}
