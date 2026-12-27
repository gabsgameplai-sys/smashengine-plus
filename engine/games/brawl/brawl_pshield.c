// brawl_pshield.c — Link's and Toon Link's passive shield (see brawl_pshield.h; claim brawl.link.passive-shield).

#include "brawl_pshield.h"

#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_hit.h"
#include "brawl_sound.h"
#include "brawl_status.h"

enum { LA_PSHIELD = 65, LA_HIT_REFLECTOR = 53 };

static bool has_pshield(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return false;
    u32 k = brawl_char(w, e)->base.kind;
    return k == 0x02 || k == 0x29;   // Link, Toon Link (the two fighters whose ft_*.rel overrides processFixPosition with it)
}

static bool la_bit(const BrawlExt *x, int n) { return (x->la_bit[n / 32] >> (n % 32)) & 1; }

// ref: ftLink processFixPosition (m93:96b8 in the linkfox dump, vtable ftLink+0x20), after Fighter::processFixPosition:
//   flag clear: LA-Bit 65 and no item -> Shield.setStatus(0, 1, 1) unless LA-Bit 53; flag set
//   flag set:   LA-Bit 65 off, or an item in hand -> Shield.setStatus(0, 0, 1); flag clear
void brawl_pshield_fix(World *w, Entity *e)
{
    if (!has_pshield(w, e)) return;
    BrawlExt *x = brawl_ext(e);
    s32 k, wk;
    u32 tr;
    bool bit = la_bit(x, LA_PSHIELD);
    if (!(x->psh_on & 2)) {
        if (bit && !brawl_item_held(w, e, &k, &wk, &tr)) x->psh_on = (u8)(2 | (la_bit(x, LA_HIT_REFLECTOR) ? 0 : 1));
    } else if (!bit || brawl_item_held(w, e, &k, &wk, &tr)) {
        x->psh_on = 0;
    }
}

// The status change clears LA-Bit 65 (measured: the part is down from the first frame of Walk and of an attack, and up again
// from the first frame of the next Wait, which ftLink's flag allows only if the bit went in between; the clearing code itself
// was not found)
void brawl_pshield_status_change(World *w, Entity *e)
{
    if (!has_pshield(w, e)) return;
    BrawlExt *x = brawl_ext(e);
    x->la_bit[LA_PSHIELD / 32] &= ~(1u << (LA_PSHIELD % 32));
}

// The part's shape: the shield module's group 1 (the probe reads it, PSH_ALL), on the Hylian shield's node TateN, its ends in the
// node's frame, radius times the node's scale (soCollisionShieldPart::update).
// Link: a sphere of radius 1 at (-0.3626, 0.322, -0.48) on node 70, the floats of FitLink.pac's data header word 23 record (bone 70;
// brawllib_rs calls it samus_arm_cannon_positions); the probe's centre is that point to 1e-4 (claim brawl.link.passive-shield).
// Toon Link: the probe reads a capsule of radius 1 (x 0.79) on node 73 whose ends are fitted below; his record (bone 73,
// (-0.2533, 0, -0.586)) does not give them, and that capsule as read does not reach the bullet the game blocks 3 units above it,
// so the radius here is fitted to the blocks: the two standing blocks need at least 1.65 and 2.04, the crouching hit at most 4.58
// (divergence brawl.toonlink.passive-shield-shape).
static const struct { u32 kind; s16 bone; f32 a[3], b[3], r; } kShape[] = {
    { 0x02, 70, { -0.3626F, 0.322F, -0.48F }, { -0.3626F, 0.322F, -0.48F }, 1.0F },
    { 0x29, 73, { -2.6532F, -0.0139F, -1.1456F }, { -0.2532F, -0.0198F, -1.3857F }, 2.2F },
};

void brawl_pshield_place(World *w, Entity *e, const Mat43 *m, u32 nb)
{
    BrawlExt *x = brawl_ext(e);
    if (!(x->psh_on & 1)) return;
    u32 k = brawl_char(w, e)->base.kind;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kShape); i++) {
        if (kShape[i].kind != k || (u32)kShape[i].bone >= nb) continue;
        const Mat43 *bm = &m[kShape[i].bone];
        x->psh_pos = mat43_apply(bm, v3(kShape[i].a[0], kShape[i].a[1], kShape[i].a[2]));
        x->psh_pos2 = mat43_apply(bm, v3(kShape[i].b[0], kShape[i].b[1], kShape[i].b[2]));
        x->psh_r = kShape[i].r * sm_sqrtf(bm->m[0][0] * bm->m[0][0] + bm->m[0][1] * bm->m[0][1] + bm->m[0][2] * bm->m[0][2]);
    }
}

bool brawl_pshield_up(const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && (brawl_cext(e)->psh_on & 1) && brawl_cext(e)->psh_r > 0.0F;
}

bool brawl_pshield_test(const Entity *vic, const Hitbox *hb)
{
    const BrawlExt *x = brawl_cext(vic);
    Vec3 a0 = hb->state == SM_HB_SWEPT ? hb->pos_prev : hb->pos;
    return hit_test_capsules(a0, hb->pos, hb->radius, x->psh_pos, x->psh_pos2, x->psh_r);
}

// Fighter::notifyEventCollisionShield (0x8084025C) only gathers the power in the guard statuses, so the guard's own
// health, Guard_Damage and stun stay out of it. What the probe shows instead (proj_passive_link_wait, _toonlink_wait): the
// fighter stays in his status, stops for the shield's hitlag of the truncated power (5 for Fox's 2.1 laser) and is pushed
// away from the weapon by Guard_Damage's push (ftStatusUniqProcessGuardDamage::initStatus, brawl_guard.c: ((power x (1 - IC 3249))
// x IC 3242 + IC 3243) x IC 3244, at most IC 3245, braking traction x IC 3293: 0.5449 then 0.064 a frame for 2.1), with no
// shield stun or status. Which code applies it to a fighter outside a guard was not found.
bool brawl_pshield_resolve(World *w, Entity *e)
{
    if (!has_pshield(w, e)) return false;
    BrawlExt *x = brawl_ext(e);
    if (x->status == BST_GUARD_ON || x->status == BST_GUARD || x->status == BST_GUARD_DAMAGE) return false;
    s8 me = (s8)entity_index(w, e);
    f32 max = 0.0F, lr = 0.0F;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != SM_HEV_SHIELD || ev->victim != me) continue;
        // ref: ftLink / ftToonLink notifyEventCollisionShield (linkfox m93:a0e4, toonlinkfox m121's twin): each contact of power above 0 plays
        // Sound.playSE(544) (Toon Link 0x1828): the probe's sndModPlay 544 on Link at both blocks of proj_passive_link_wait (claim
        // brawl.link.passive-shield-sound)
        if (ev->damage > 0.0F) brawl_sound_play(w, e, brawl_char(w, e)->base.kind == 0x29 ? 0x1828u : 544u);
        if (ev->damage > max) {
            max = ev->damage;
            f32 hx = e->posture.pos.x;
            if (ev->attacker >= 0 && ev->hitbox >= 0) hx = w->entities[ev->attacker].hit.hb[ev->hitbox].pos.x;
            lr = e->posture.pos.x > hx ? -1.0F : 1.0F;
        }
    }
    if (!(max > 0.0F)) return true;
    s32 hs = brawl_hitlag(w, e, (f32)(s32)max, 1.0F);
    if (hs > e->fighter.hitlag) e->fighter.hitlag = hs;
    if (e->situation == SM_GROUND) {
        f32 t = 1.0F - brawl_ic_basic_f(w, e, 3249);
        t = max * t;
        t = brawl_ic_basic_f(w, e, 3242) * t;
        t = brawl_ic_basic_f(w, e, 3243) + t;
        f32 v = t * brawl_ic_basic_f(w, e, 3244);
        f32 cap = brawl_ic_basic_f(w, e, 3245);
        if (v > cap) v = cap;
        brawl_energy_reset(e, BRAWL_KE_DAMAGE, 11, v * -lr, 0.0F, brawl_ic_basic_f(w, e, 3004) * brawl_ic_basic_f(w, e, 3293));
    }
    return true;
}
