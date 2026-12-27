// ssb64_ft_tmpl.c — approximate special moves for every SSB64 fighter (data/fighters.toml
// `specials = "approximate"`), from a small template engine instead of per-fighter code.
//
// Not trace-checked. Each special is a short chain of *phases*; a phase is one of the fighter's
// own statuses (kSSB64Specials: the motion, so the move's real hitboxes and TransN come from the
// ROM's motion scripts) plus a physics mode, an end condition and a few flags. The phase chains
// follow the decomp's status flow (src/ft/ftchar/ft<name>/ft<name>special*.c) and its constants
// (ft<name>.h), simplified: no charge levels, no command grabs, no Kirby copy, no absorb, no
// items. What each fighter lacks is listed in research/ssb64/divergences.toml ("approximate
// specials"). Also here: the common FallSpecial / LandingFallSpecial statuses the recoveries end in
// (ref: src/ft/ftcommon/ftcommonfallspecial.c, ftcommonlanding.c) and a generic weapon for the
// fighters' projectiles (ref: src/wp/wp<name>/*.c, their lifetimes and speeds, simplified).
//
// Fox's specials are all in ssb64_ft_fox.c (traced).
#include <string.h>

#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_states.h"
#include "ssb64_weapon.h"
#include "ssb64_tmpl.h"

#define LR(e) S64_LR(e)
#define FLAG(e, i) S64_FLAG(e, i)
#define VEL_AIR(e) S64_VEL_AIR(e)
#define VEL_GROUND(e) S64_VEL_GROUND(e)

// --- the template ----------------------------------------------------------------------------------
enum { TP_STAND, TP_AUTO, TP_VEL, TP_HOVER, TP_POUND };   // physics
enum { TE_ANIM, TE_TIMER, TE_RELEASE, TE_TAP, TE_LAND };  // end
enum {
    F_HELPLESS = 1 << 0,     // finishing in the air: FallSpecial (drift, lag); landing: LandingFallSpecial
    F_SETVEL = 1 << 1,       // entry velocity (vx along the facing, vy)
    F_STICKANG = 1 << 2,     // ... of speed vx in the stick's direction (straight up without one)
    F_CLIFF = 1 << 3,        // the ledge can be caught
    F_FORCEAIR = 1 << 4,     // the phase starts airborne
    F_SLIDE = 1 << 5,        // TP_VEL: a landing carries on along the ground
    F_ZEROVY = 1 << 6,       // airborne entry: the fall stops, the drift slows (Mario's air up B)
    F_STICKX = 1 << 7,       // the stick steers horizontally
    F_SPAWN_ENTRY = 1 << 8,  // the phase's weapon comes out on its first frame (else on script flag 0)
    F_FLAG1GRAV = 1 << 9,    // TP_VEL: full gravity once the script sets flag 1 (Link's spin)
    F_KEEPFX = 1 << 10,      // the phase keeps the fighter's attached effects (FTSTATUS_PRESERVE_EFFECT; cosmetic)
};
typedef struct TP {
    s16 st[2];               // the status grounded, airborne; -1 = use the other; -2 = skip the phase there
    u8 phys, end;
    u16 flags;
    s16 frames, min;         // TE_TIMER length; TE_RELEASE / TE_TAP / TE_LAND cap and minimum
    s8 next, land;           // 1 + the next phase (0 = done); 1 + the phase a landing enters (0 = default)
    s8 spawn;                // weapon slot (1, 2) the phase fires, 0 = none
    s8 spawn_at;             // ... on this frame if the script's flag hasn't come (0 = only the flag)
    f32 vx, vy, grav, decel; // F_SETVEL velocity (or TP_VEL / TP_POUND speed), gravity scale, decay
    f32 vmul;                // entry: the velocity scaled by this (0 = kept)
    f32 drift, lag;          // F_HELPLESS: FallSpecial drift, LandingFallSpecial animation speed
} TP;
typedef struct TM { const TP *p; s32 n; } TM;
// A weapon slot: its kind, where it comes out (facing-relative), its launch.
typedef struct TW { s16 kind; f32 ox, oy, speed, angle; } TW;
typedef struct TF { TM m[3]; TW wp[2]; } TF;   // m: neutral, up, down (SSB64_SPECIAL_* % 3)

// Per-state variables (StateMachine.vars; kept across the phases of one special).
typedef struct TV { u8 move, phase, spawned, _pad; s32 timer; f32 speed, angle; } TV;
#define TVARS(e) S64_VARS(e, TV)

#define M(arr) { arr, (s32)SM_ARRAY_COUNT(arr) }
#define DEG(d) F_CLC_DTOR32(d)

// --- the fighters (ref: dFTCommonSpecial*StatusList per kind; statuses from kSSB64Specials) -----------
// Mario and Luigi: every special is hand-ported (ssb64_ft_mario.c).
static const TF kMario = { { { NULL, 0 }, { NULL, 0 }, { NULL, 0 } }, { { 0 } } };
// Fox: every special is hand-ported (ssb64_ft_fox.c).
static const TF kFox = { { { NULL, 0 }, { NULL, 0 }, { NULL, 0 } }, { { 0 } } };
// Donkey Kong: every special is hand-ported (ssb64_ft_donkey.c).
static const TF kDonkey = { { { NULL, 0 }, { NULL, 0 }, { NULL, 0 } }, { { 0 } } };
// Samus: every special is hand-ported (ssb64_ft_samus.c).
static const TF kSamus = { { { NULL, 0 }, { NULL, 0 }, { NULL, 0 } }, { { 0 } } };
// Link: every special is hand-ported (ssb64_ft_link.c).
static const TF kLink = { { { NULL, 0 }, { NULL, 0 }, { NULL, 0 } }, { { 0 } } };
// Yoshi: every special is hand-ported (ssb64_ft_yoshi.c).
static const TF kYoshi = { { { NULL, 0 }, { NULL, 0 }, { NULL, 0 } }, { { 0 } } };   // hand-ported (ssb64_ft_yoshi.c)
// Captain Falcon: every special is hand-ported (ssb64_ft_captain.c).
static const TF kCaptain = { { { NULL, 0 }, { NULL, 0 }, { NULL, 0 } }, { { 0 } } };
// Kirby: every special is hand-ported (ssb64_ft_kirby.c).
static const TF kKirby = { { { NULL, 0 }, { NULL, 0 }, { NULL, 0 } }, { { 0 } } };
// Pikachu: hand-ported (ssb64_ft_pikachu.c), no template row.
static const TF kPikachu = { { { NULL, 0 }, { NULL, 0 }, { NULL, 0 } }, { { 0 } } };
// Jigglypuff: every special is hand-ported (ssb64_ft_purin.c).
static const TF kPurin = { { { NULL, 0 }, { NULL, 0 }, { NULL, 0 } }, { { 0 } } };
// Ness: every special is hand-ported (ssb64_ft_ness.c).
static const TF kNess = { { { NULL, 0 }, { NULL, 0 }, { NULL, 0 } }, { { 0 } } };   // hand-ported (ssb64_ft_ness.c)

static const TF *const kTmpl[12] = { &kMario, &kFox, &kDonkey, &kSamus, &kMario, &kLink,
                                     &kYoshi, &kCaptain, &kKirby, &kPikachu, &kPurin, &kNess };

static const TF *tmpl_of(const World *w, const Entity *e)
{
    s32 k = ssb64_char(w, e)->base.kind;
    return (k >= 0 && k < SM_ARRAY_COUNT(kTmpl)) ? kTmpl[k] : NULL;
}
static const TP *phase_of(const World *w, const Entity *e)
{
    const TF *f = tmpl_of(w, e);
    const TV *v = (const TV *)e->sm.vars;
    if (!f || v->move >= 3 || v->phase >= f->m[v->move].n) return NULL;
    return &f->m[v->move].p[v->phase];
}

// --- the weapons (generic: straight, arcing, bouncing, rolling, returning, following) ---------------
typedef struct TWK { s16 kind; u8 slot, follow, stage_end, pierce; f32 grav, tvel, bounce; s16 life; f32 decel; s16 damage, size; } TWK;
static const TWK kWeapons[] = {
    { SSB64_WP_CHARGESHOT, 0, 0, 1, 0, 0, 0, -1, 90, 0, 12, 160 },         // wpsamuschargeshot.c: level 3 of 7
    { SSB64_WP_EGGTHROW, 0, 0, 1, 0, 2.7F, 120.0F, -1, 50, 0, 0, 0 },            // wpyoshieggthrow.c: WPEGGTHROW_*
};
typedef struct TWV { s32 life; f32 ox, oy; } TWV;   // SSB64Weapon.vars

static const TWK *wkind(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeapons); i++)
        if (kWeapons[i].kind == kind) return &kWeapons[i];
    return NULL;
}

// The weapons' effects at their ends and hits (cosmetic: only emits). ref: wpmariofireball.c (DustExpandSmall at
// expiry, FireGrind per bounce, SparkleWhite on a hit), wpsamuschargeshot.c (DustExpandSmall at a wall,
// ImpactShock on a hit), wpsamusbomb.c (SparkleWhiteMultiExplode), wpkirbycutter.c (DustExpandSmall, SparkleWhite
// on a hit and a clank), wpyoshieggthrow.c (YoshiEggExplode + EggBreak; Quake(2) and dust off the stage),
// wpnesspkfire.c (DustExpandSmall), wppikachuthunderjolt.c (DustExpandSmall, ImpactShock), wplinkboomerang.c
// (DustCollide on a surface).
enum { WFX_EXPIRE, WFX_STAGE, WFX_BOUNCE, WFX_HIT, WFX_END };
static void wp_fx(World *w, Entity *wp, s32 what)
{
    if (!ssb64_fx_live(w)) return;
    Vec3 p = wp->posture.pos;
    s32 k = wp->art.kind;
    u32 dust = SSB64_EFX_DUST_EXPAND_SMALL;
    switch (k) {
    case SSB64_WP_CHARGESHOT:
        if (what == WFX_STAGE) ssb64_fx_at(w, wp, dust, p, 0, 1.0F, 0);
        else if (what == WFX_HIT) ssb64_fx_at(w, wp, SSB64_EFX_IMPACT_SHOCK, p, 0, 0.0F, ssb64_weapon(wp)->damage);
        break;
    case SSB64_WP_EGGTHROW:
        if (what == WFX_STAGE) ssb64_fx_at(w, wp, SSB64_EFX_QUAKE, p, 0, 0.0F, 2);
        if (what != WFX_BOUNCE) {
            ssb64_fx_at(w, wp, SSB64_EFX_YOSHI_EGG_EXPLODE, p, 0, 0.0F, 0);
            ssb64_fx_at(w, wp, SSB64_EFX_EGG_BREAK, p, 0, 0.0F, 0);
        }
        if (what == WFX_STAGE) ssb64_fx_at(w, wp, dust, p, 0, 1.0F, 0);
        break;
    default: break;
    }
}

static bool wp_update(World *w, Entity *wp)
{
    const TWK *k = wkind(wp->art.kind);
    TWV *v = (TWV *)ssb64_weapon(wp)->vars;
    if (!k || --v->life <= 0) { wp_fx(w, wp, WFX_EXPIRE); return true; }
    Vec3 *vel = &wp->kin.ch[KIN_SELF];
    if (k->follow) {   // stays on its owner (Link's spin): it moves with the owner's position
        Entity *o = article_owner(w, wp);
        if (!o || o->game != wp->game) return true;   // (reflected to another game's fighter: it ends)
        Vec3 want = v3(o->posture.pos.x + v->ox * (f32)o->posture.facing, o->posture.pos.y + v->oy, o->posture.pos.z);
        *vel = v3_sub(want, wp->posture.pos);
        return false;
    }
    if (k->grav > 0.0F) {
        vel->y -= k->grav;
        if (vel->y < -k->tvel) vel->y = -k->tvel;
    }
    if (k->decel > 0.0F) vel->x -= k->decel * (f32)wp->posture.facing;   // slows, turns and comes back
    ssb64_weapon(wp)->rotate.z = syUtilsArcTan2(vel->y, vel->x);
    return false;
}

static bool wp_map(World *w, Entity *wp)
{
    const TWK *k = wkind(wp->art.kind);
    if (!k || k->follow) return false;
    u32 ev = env_air(w, wp, SM_AIR_PROJECT);
    if (ev & (SM_ENV_HIT_WALL | SM_ENV_HIT_CEIL)) {
        if (k->stage_end) wp_fx(w, wp, WFX_STAGE);
        return k->stage_end;
    }
    if (ev & SM_ENV_LANDED) {
        if (k->bounce < 0.0F) {
            if (k->stage_end) wp_fx(w, wp, WFX_STAGE);
            return k->stage_end;
        }
        if (k->bounce > 0.0F) wp_fx(w, wp, WFX_BOUNCE);
        wp->kin.ch[KIN_SELF].y = k->bounce;   // bounce (the fireball) or roll on (0: the jolt, the bomb)
        wp->situation = SM_AIR;
    }
    return false;
}

static bool wp_hit(World *w, Entity *wp)
{
    wp_fx(w, wp, WFX_HIT);
    return !(wkind(wp->art.kind) && wkind(wp->art.kind)->pierce);
}
static bool wp_end(World *w, Entity *wp)
{
    wp_fx(w, wp, WFX_END);
    return true;
}
static bool wp_reflector(World *w, Entity *wp) { ssb64_weapon_reflector_set_lr(w, wp); return false; }

#define WD(k, n) { .kind = (k), .name = (n), .proc_update = wp_update, .proc_map = wp_map, .proc_hit = wp_hit, \
                   .proc_shield = wp_end, .proc_setoff = wp_end, .proc_reflector = wp_reflector, .proc_absorb = wp_end, \
                   .stage_end = true }
static const SSB64WeaponDesc kDescs[] = {
    WD(SSB64_WP_EGGTHROW, "egg_throw"),
};

const SSB64WeaponDesc *ssb64_tmpl_weapon_desc(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kDescs); i++)
        if (kDescs[i].kind == kind) return &kDescs[i];
    return NULL;
}
u8 ssb64_tmpl_weapon_slot(s32 kind) { return wkind(kind) ? wkind(kind)->slot : 0; }

// ref: ft<name>.c ftXxInit / the Special1 files: the weapons' WPAttributes
void ssb64_tmpl_load_weapons(SSB64Char *c, s32 fkind)
{
    switch (fkind) {
    case 0: c->wp_attr = ssb64_file_load(llMarioSpecial1FileID) + llMarioSpecial1FireballWeaponAttributes; break;
    case 3:
        c->wp_attr = ssb64_file_load(llSamusSpecial1FileID) + llSamusSpecial1ChargeShotWeaponAttributes;
        c->wp_attr2 = ssb64_file_load(llSamusMainFileID) + llSamusMainBombWeaponAttributes;
        break;
    case 4: c->wp_attr = ssb64_file_load(llLuigiSpecial1FileID) + llLuigiSpecial1FireballWeaponAttributes; break;
    case 5:   // Link: the boomerang (gFTDataLinkSpecial1), the spin attack and the bomb item (gFTDataLinkMain)
        c->wp_attr = ssb64_file_load(llLinkSpecial1FileID) + llLinkSpecial1BoomerangWeaponAttributes;
        c->wp_attr2 = ssb64_file_load(llLinkMainFileID) + llLinkMainSpinAttackWeaponAttributes;
        c->wp_attr3 = ssb64_file_load(llLinkMainFileID) + llLinkMainBombItemAttributes;
        break;
    case 6:   // Yoshi: the egg (ssb64_ft_yoshi.c) and the Yoshi Bomb's star
        c->wp_attr = ssb64_file_load(llYoshiMainFileID) + llYoshiMainEggThrowWeaponAttributes;
        c->wp_attr2 = ssb64_file_load(llYoshiMainFileID) + llYoshiMainStarWeaponAttributes;
        break;
    case 11:   // Ness: the PK Fire spark and the pillar it leaves (ITAttributes)
        c->wp_attr = ssb64_file_load(llNessSpecial1FileID) + llNessSpecial1PKFireWeaponAttributes;
        c->wp_attr2 = ssb64_file_load(llNessSpecial1FileID) + llNessSpecial1PKFireItemAttributes;
        break;
    default: break;
    }
}

static void spawn(World *w, Entity *e, s32 slot)
{
    const TF *f = tmpl_of(w, e);
    if (!f || slot < 1 || slot > 2) return;
    const TW *t = &f->wp[slot - 1];
    if (!t->ox && !t->oy && !t->speed) return;   // no weapon in that slot
    f32 lr = (f32)LR(e);
    Entity *wp = ssb64_weapon_make(w, e, t->kind, v3(e->posture.pos.x + t->ox * lr, e->posture.pos.y + t->oy, 0.0F));
    if (!wp) return;
    const TWK *k = wkind(t->kind);
    TWV *v = (TWV *)ssb64_weapon(wp)->vars;
    v->life = k ? k->life : 60;
    if (k && k->damage) ssb64_weapon(wp)->damage = k->damage;   // the kind's own table (a charge level)
    if (k && k->size) ssb64_weapon(wp)->size = (f32)k->size * 0.5F;
    v->ox = t->ox;
    v->oy = t->oy;
    f32 a = DEG(t->angle);
    wp->kin.ch[KIN_SELF] = v3(__cosf(a) * t->speed * lr, __sinf(a) * t->speed, 0.0F);
    ssb64_weapon(wp)->rotate.z = syUtilsArcTan2(wp->kin.ch[KIN_SELF].y, wp->kin.ch[KIN_SELF].x);
}

// --- FallSpecial and LandingFallSpecial: the common statuses (ssb64_states.c ssb64_fallspecial_set) -----
// The template's recoveries fall accelerating, always land with lag, and the landing can't be
// interrupted (the common choice across ftCommonFallSpecialSetStatus's callers).
static void fallspecial_set(World *w, Entity *e, f32 drift, f32 lag)
{
    ssb64_fallspecial_set(w, e, drift, true, true, lag > 0.0F ? lag : 1.0F, false);
}

static void landingfallspecial_set(World *w, Entity *e, f32 lag)
{
    ssb64_landingfallspecial_set(w, e, false, lag > 0.0F ? lag : 1.0F);
}

// --- the phase machine ------------------------------------------------------------------------------

static s32 pick(const TP *p, bool air)
{
    s32 st = p->st[air ? 1 : 0];
    if (st == -1) st = p->st[air ? 0 : 1];
    return st;
}

static void finish(World *w, Entity *e, const TP *p)
{
    if (e->situation == SM_GROUND) ssb64s_wait_set(w, e);
    else if (p && (p->flags & F_HELPLESS)) fallspecial_set(w, e, p->drift, p->lag);
    else ssb64s_fall_set(w, e);
}

// The effects the decomp's status entries attach (cosmetic: only emits). ref: ftNessSpecialLwInitVars
// (efManagerNessPsychicMagnetMakeEffect on the hold), ftNessSpecialHiHoldInitStatusVars
// (efManagerNessPKThunderWaveMakeEffect on the hold). The flag-driven ones (Falcon Punch and Kick, Sing, Final
// Cutter, Link's spin) come from the scripts' flags (SSB64_EV_FLAG).
static void tmpl_entry_effects(World *w, Entity *e, s32 st)
{
    if (!ssb64_fx_live(w) || ssb64_char(w, e)->base.kind != 11) return;   // nFTKindNess
    if (st == 238 || st == 242) ssb64_fx_attach(w, e, SSB64_EFX_NESS_PSYCHIC_MAGNET, v3(0.0F, 0.0F, 0.0F), 0, 0.0F);
    else if (st == 229 || st == 233) ssb64_fx_attach(w, e, SSB64_EFX_NESS_PK_THUNDER_WAVE, v3(0.0F, 0.0F, 0.0F), 0, 0.0F);
}

// Enter phase `ph` of move `mv` (from its first frame, or at `frame` keeping its variables: a
// ground/air switch).
static void phase_enter(World *w, Entity *e, u8 mv, s32 ph, bool keep, f32 frame)
{
    const TF *f = tmpl_of(w, e);
    const TP *p = NULL;
    for (; ph >= 0 && ph < f->m[mv].n; ph++) {   // phases skipped in this situation (st -2)
        p = &f->m[mv].p[ph];
        if (pick(p, e->situation == SM_AIR) != -2 || (p->flags & F_FORCEAIR)) break;
    }
    if (ph < 0 || ph >= f->m[mv].n) { finish(w, e, p); return; }
    TV keepv = *TVARS(e);
    // Without a stick direction of its own the phase carries on the previous one's (Firefox's end)
    f32 angle = keepv.angle, speed = keepv.speed;
    if (p->flags & F_STICKANG) angle = DEG(90.0F), speed = p->vx;
    if (!keep && (p->flags & F_STICKANG)) {
        s32 sx = e->input.stick_x, sy = e->input.stick_y;
        if ((sx * sx) + (sy * sy) >= 20 * 20) {
            if ((sx * LR(e)) < -20) LR(e) = -LR(e);
            angle = ssb64s_stick_angle(e);
        }
        if (e->situation == SM_GROUND && __sinf(angle) > 0.2F) ssb64s_set_air(e);
        else if (e->situation == SM_GROUND) angle = 0.0F;
    }
    if (!keep && (p->flags & F_FORCEAIR) && e->situation == SM_GROUND) ssb64s_set_air(e);
    s32 st = pick(p, e->situation == SM_AIR);
    if (st < 0) st = p->st[0] >= 0 ? p->st[0] : p->st[1];
    if (!keep) FLAG(e, 0) = FLAG(e, 1) = FLAG(e, 2) = FLAG(e, 3) = 0;
    // (cosmetic: a ground/air switch keeps the effects and the colour animation, as the decomp's *SwitchStatus*
    // calls pass FTSTATUS_PRESERVE_EFFECT | _COLANIM; F_KEEPFX phases keep the effects)
    u32 keepfx = keep ? (SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM) : (p->flags & F_KEEPFX) ? SSB64_PRESERVE_EFFECT : 0;
    ssb64_set_status(w, e, st, keep ? frame : 0.0F, 1.0F, SSB64_PRESERVE_NONE | keepfx);
    TV *v = TVARS(e);
    if (keep) { *v = keepv; return; }
    tmpl_entry_effects(w, e, st);
    memset(v, 0, sizeof *v);
    v->move = mv;
    v->phase = (u8)ph;
    v->angle = angle;
    v->speed = speed;
    if (p->vmul > 0.0F) {
        VEL_AIR(e).x *= p->vmul, VEL_AIR(e).y *= p->vmul;
        VEL_GROUND(e).x *= p->vmul;
    }
    if ((p->flags & F_ZEROVY) && e->situation == SM_AIR) {
        VEL_AIR(e).y = 0.0F;
        VEL_AIR(e).x /= 1.5F;
    }
    if (p->flags & F_SETVEL) {
        if (p->flags & F_STICKANG) {
            VEL_AIR(e) = v3(__cosf(angle) * speed * (f32)LR(e), __sinf(angle) * speed, 0.0F);
            VEL_GROUND(e).x = speed;
        } else if (e->situation == SM_AIR) {
            VEL_AIR(e).x = p->vx * (f32)LR(e);
            VEL_AIR(e).y = p->vy;
        } else {
            VEL_GROUND(e).x = p->vx;
        }
    }
    if (p->flags & F_SPAWN_ENTRY) { spawn(w, e, p->spawn); v->spawned = 1; }
}

static void advance(World *w, Entity *e, const TP *p)
{
    if (p->next > 0) phase_enter(w, e, TVARS(e)->move, p->next - 1, false, 0.0F);
    else finish(w, e, p);
}

static void tmpl_update(World *w, Entity *e)
{
    const TP *p = phase_of(w, e);
    if (!p) { finish(w, e, NULL); return; }
    TV *v = TVARS(e);
    v->timer++;
    if (p->spawn && !v->spawned && (FLAG(e, 0) || (p->spawn_at && v->timer >= p->spawn_at))) {
        FLAG(e, 0) = 0;
        v->spawned = 1;
        spawn(w, e, p->spawn);
    }
    bool held = (e->input.hold & SM_BTN_B) != 0, tap = (e->input.tap & SM_BTN_B) != 0;
    bool done = false;
    switch (p->end) {
    case TE_ANIM: done = S64_ANIM_FRAME(e) <= 0.0F || e->anim.looped; break;   // a looping motion ends at its wrap
    case TE_TIMER: done = v->timer >= p->frames; break;
    case TE_RELEASE: done = (v->timer >= p->min && !held) || v->timer >= p->frames; break;
    case TE_TAP: done = (v->timer >= p->min && tap) || v->timer >= p->frames; break;
    case TE_LAND: done = p->frames && v->timer >= p->frames; break;
    }
    if (done) advance(w, e, p);
}

// The stick steers (the spinning moves): toward stick * accel, clamped to the air speed.
static void steer_x(World *w, Entity *e, f32 *vx, f32 lr)
{
    f32 max = ATTR(w, e, air_speed_max_x), acc = ATTR(w, e, air_accel);
    if (s64_iabs(e->input.stick_x) >= 8) *vx += (f32)e->input.stick_x * acc * lr;
    if (*vx > max) *vx = max;
    else if (*vx < -max) *vx = -max;
}

// ref: ftPhysicsApplyAirVelTransNAll (ftPhysicsGetAirVelTransN)
static void air_transn(Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    f32 scale = e->posture.scale;
    f32 az = (x->transn.z - x->anim_vel.z) * (f32)LR(e) * scale;
    f32 ay = (x->transn.y - x->anim_vel.y) * scale;
    f32 c = __cosf(x->transn_rot_z), s = __sinf(x->transn_rot_z);
    VEL_AIR(e) = v3((az * c) - (ay * s), (az * s) + (ay * c), (x->transn.x - x->anim_vel.x) * -(f32)LR(e) * scale);
}

static void tmpl_physics(World *w, Entity *e)
{
    const TP *p = phase_of(w, e);
    if (!p) return;
    TV *v = TVARS(e);
    SSB64Ext *x = ssb64_ext(e);
    bool transn = (x->anim_flags & SSB64_ANIM_TRANSN) != 0;
    if (e->situation == SM_GROUND) {
        if (p->phys == TP_AUTO && transn) {
            // TransN lifting the body off the floor takes it airborne (the ground up specials)
            if ((x->transn.y - x->anim_vel.y) * e->posture.scale > 0.5F) {
                ssb64s_set_air(e);
                air_transn(e);
                return;
            }
            ssb64s_phys_ground_transn(w, e);
        } else if (p->phys == TP_VEL) {
            if (p->decel > 0.0F && (v->speed -= p->decel) < 0.0F) v->speed = 0.0F;
            if (p->flags & F_STICKANG) VEL_GROUND(e).x = v->speed;
            ssb64s_ground_transfer_air(e);
        } else {
            ssb64s_phys_ground_friction(w, e);
            if (p->flags & F_STICKX) {
                f32 vx = VEL_GROUND(e).x;
                steer_x(w, e, &vx, (f32)LR(e));
                VEL_GROUND(e).x = vx * 0.5F;
                ssb64s_ground_transfer_air(e);
            }
        }
        return;
    }
    f32 g = ATTR(w, e, gravity), tv = ATTR(w, e, tvel_base);
    switch (p->phys) {
    case TP_AUTO:
        if (transn) air_transn(e);
        else ssb64s_phys_air_drift(w, e);
        break;
    case TP_VEL:
        if ((p->flags & F_STICKANG) || p->decel > 0.0F) {   // along the launch direction, slowing
            if (p->decel > 0.0F && (v->speed -= p->decel) < 0.0F) v->speed = 0.0F;
            VEL_AIR(e).x = __cosf(v->angle) * v->speed * (f32)LR(e);
            VEL_AIR(e).y = __sinf(v->angle) * v->speed;
        }
        if (p->grav > 0.0F) ssb64s_gravity(e, g * (((p->flags & F_FLAG1GRAV) && FLAG(e, 1)) ? 1.0F : p->grav), tv);
        if (p->flags & F_STICKX) steer_x(w, e, &VEL_AIR(e).x, 1.0F);
        break;
    case TP_HOVER:
        ssb64s_gravity(e, g * p->grav, tv);
        if (p->flags & F_STICKX) steer_x(w, e, &VEL_AIR(e).x, 1.0F);
        else if (!ssb64s_air_x_dec(e, ATTR(w, e, air_speed_max_x))) ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
        break;
    case TP_POUND:   // ref: ftPurinSpecialAirNProcPhysics (Captain Falcon's air punch the same)
        if (FLAG(e, 1) != 0) {
            FLAG(e, 1) = 0;
            s32 sy = s64_iabs(e->input.stick_y);
            if (sy > 50) sy = 50;
            sy -= 10;
            if (sy < 0) sy = 0;
            if (e->input.stick_y < 0) sy = -sy;
            f32 a = DEG((f32)(sy * 20) / 40.0F);
            VEL_AIR(e).y = __sinf(a) * p->vx;
            VEL_AIR(e).x = __cosf(a) * (f32)LR(e) * p->vx;
        }
        if (FLAG(e, 2) == 1) {
            VEL_AIR(e).x *= 0.92F;
            VEL_AIR(e).y *= 0.92F;
        } else if (FLAG(e, 2) == 2) {
            ssb64s_phys_air_drift_fastfall(w, e);
        } else {
            ssb64s_phys_air_friction(w, e);
        }
        break;
    default:
        ssb64s_phys_air_drift(w, e);
        if (p->flags & F_STICKX) steer_x(w, e, &VEL_AIR(e).x, 1.0F);
        break;
    }
}

static void tmpl_map(World *w, Entity *e)
{
    const TP *p = phase_of(w, e);
    if (!p) return;
    TV *v = TVARS(e);
    if (e->situation == SM_GROUND) {
        if (ssb64s_map_on_edge(w, e)) return;
        // Off the edge: the phase's air status from the same frame, else the move ends in a fall.
        ssb64s_set_air(e);
        s32 st = p->st[1];
        if (st >= 0 && st != e->sm.id) phase_enter(w, e, v->move, v->phase, true, S64_ANIM_FRAME(e));
        else if (st < 0 && st != -1) finish(w, e, p);
        return;
    }
    u32 ev = ssb64_env_air(w, e, (p->flags & F_CLIFF) ? ssb64s_cliff_flag(e) : 0);
    if (ev & SM_ENV_CLIFF) { ssb64s_cliffcatch_set(w, e); return; }
    if (!(ev & SM_ENV_LANDED)) return;
    ssb64s_set_ground(e);
    if (p->land > 0) { phase_enter(w, e, v->move, p->land - 1, false, 0.0F); return; }
    if (p->end == TE_LAND) { advance(w, e, p); return; }
    if (p->phys == TP_VEL && (p->flags & F_SLIDE) && p->st[0] >= 0) {   // along the ground at the same speed
        VEL_GROUND(e).x = v->speed;
        v->angle = 0.0F;
        phase_enter(w, e, v->move, v->phase, true, S64_ANIM_FRAME(e));
        return;
    }
    if (p->flags & F_HELPLESS) { landingfallspecial_set(w, e, p->lag); return; }
    s32 st = p->st[0];
    if (st >= 0 && st != e->sm.id) phase_enter(w, e, v->move, v->phase, true, S64_ANIM_FRAME(e));
    else if (st == -2) ssb64s_wait_or_landing(w, e);   // an air-only phase: its landing
    // else the same status carries on grounded
}

// --- the tables the common code reads ---------------------------------------------------------------
static StateDef s_defs[12][96];

// Filled on first use from kSSB64Specials (idempotent: every caller writes the same values).
static void tmpl_init(void)
{
    if (s_defs[0][0].name) return;
    for (s32 k = 0; k < 12 && k < SM_ARRAY_COUNT(kSSB64Specials); k++)
        for (s32 i = 0; i < kSSB64Specials[k].n && i < 96; i++)
            s_defs[k][i] = (StateDef){ kSSB64Specials[k].s[i].name, SSB64_ST_SPECIALSTART + i, -1, tmpl_update, NULL,
                                       tmpl_physics, tmpl_map };
}

// The status is one of the fighter's template phases.
const StateDef *ssb64_tmpl_state(s32 fkind, s32 status)
{
    if (fkind < 0 || fkind >= 12 || !kTmpl[fkind]) return NULL;
    tmpl_init();
    const TF *f = kTmpl[fkind];
    for (s32 m = 0; m < 3; m++)
        for (s32 i = 0; i < f->m[m].n; i++)
            if (f->m[m].p[i].st[0] == status || f->m[m].p[i].st[1] == status) {
                s32 k = status - SSB64_ST_SPECIALSTART;
                if (k < 0 || k >= 96 || !s_defs[fkind][k].name) return NULL;
                return &s_defs[fkind][k];
            }
    return NULL;
}

bool ssb64_tmpl_special(World *w, Entity *e, s32 which, bool enter)
{
    const TF *f = tmpl_of(w, e);
    u8 mv = (u8)(which % 3);
    if (!f || !f->m[mv].n) return false;
    tmpl_init();
    if (enter) phase_enter(w, e, mv, 0, false, 0.0F);
    return true;
}

// A split match's twin waking helpless (sm_split.h, ssb64_split.c): FallSpecial with the full air drift and the
// landing at speed 1 (the special that made the other body helpless isn't this fighter's).
void ssb64_split_fallspecial(World *w, Entity *e) { fallspecial_set(w, e, 1.0F, 1.0F); }
