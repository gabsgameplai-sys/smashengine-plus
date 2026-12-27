// brawl_hitfx.c — the plan of a Brawl hit's victim-side effects (see brawl_hitfx.h). Pure and cosmetic.
#include "brawl_hitfx.h"

#include <string.h>

static f32 fb(u32 u)
{
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

enum { EC_HIT_NORMAL_WEAK_ORIENT = 2, EC_HIT_FIRE = 3, EC_HIT_ELEC = 4, EC_HIT_CUT = 5, EC_HIT_CUT_MODEL = 6, EC_HIT_NORMAL = 1, EC_HIT_NORMAL_B = 81,
       EC_HIT_NORMAL_STRONG = 16, EC_DAMAGE_SHIEN = 82, EC_DAMAGE_HADOU = 48, EC_DAMAGE_FIRE = 18, EC_DAMAGE_ELEC = 19, EC_HIT_FREEZE = 63, EC_HIT_FREEZE2 = 64, EC_HIT_COIN = 87 };

static void add(BrawlHitPlan *p, u32 idx, f32 rx, f32 ry, f32 rz, f32 scale)
{
    if (p->nspawn >= BHF_MAX_SPAWNS) return;
    BrawlHitSpawn *s = &p->spawn[p->nspawn++];
    s->id = idx;   // file 0 (ef_common)
    s->rot[0] = rx, s->rot[1] = ry, s->rot[2] = rz;
    s->scale = scale;
}

// ref: soDamageEffectorImpl::reqCommonEffectParam (0x8076B6F0), the constants ftCommonParam +0x36C..+0x37C (measured with the lifter on a RAM dump):
// scale = clamp(0.3 + damage x 0.04, 0.3, 1.5); a normal hit is "strong" from a knockback of 160. The id table is claim brawl.fx.req-id.
void brawl_hitfx_plan(const u32 *a, u32 seed, BrawlHitPlan *out)
{
    memset(out, 0, sizeof *out);
    const u32 elem = a[BHF_ELEM] & 31;
    const f32 dmg = fb(a[BHF_DAMAGE]), kb = fb(a[BHF_KB]), lr = fb(a[BHF_LR]), ang = fb(a[BHF_ANGLE]);
    f32 sc = 0.3F + dmg * 0.04F;
    sc = sc < 0.3F ? 0.3F : sc > 1.5F ? 1.5F : sc;
    // the game's random spin (e1 = 2 pi randf()): a cosmetic hash of the hit
    u32 h = seed * 2654435761u + 40503u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    const f32 spin = 6.2831853F * (f32)(h & 0xFFFFFF) / 16777216.0F;
    const f32 half_pi = 1.5707964F;
    const f32 tilt = (ang == 361.0F ? 0.0F : 0.017453292F * ang) * -lr;   // (the attack's angle; 361, the auto angle, gives none)
    if (elem == 20) {   // Paralyzer: ZSS's own hit effect (ef_szerosuit 7), from ftDamageTransactorImpl::onParalyzeDamage
        add(out, (25u << 16) | 7u, 0.0F, lr == -1.0F ? half_pi : -half_pi, 0.0F, 1.0F);

    } else if (elem <= 18) {
        switch (elem) {
        case 0: case 7: case 18:
            if (kb >= 160.0F) add(out, EC_HIT_NORMAL_STRONG, 0, 0, 0, 1.0F);
            // ref: reqCommonEffectParam: a weak hit's spark is HitNormalA or, on a coin flip of the game's effect RNG (randi), HitNormalB
            else add(out, (h >> 24) & 1u ? EC_HIT_NORMAL_B : EC_HIT_NORMAL, 0, 0, spin, sc);
            add(out, EC_HIT_NORMAL_WEAK_ORIENT, 0, half_pi * -lr, tilt, sc);
            break;
        case 2: case 17:
            // ref: reqCommonEffectParam asm 0x8076b984..0x8076b9b0: the slash's ring (HitCutShockWave) is turned like the weak spark, the
            // attack's angle about z (claim brawl.fx.hit-cut-tilt)
            add(out, EC_HIT_CUT, 0, 0, spin, sc);
            add(out, EC_HIT_CUT_MODEL, 0, -half_pi * lr, tilt, sc);
            break;
        case 3: add(out, EC_HIT_ELEC, 0, 0, spin, 1.0F); break;
        case 4:
            add(out, EC_HIT_FREEZE, 0, 0, spin, 1.0F);
            add(out, EC_HIT_FREEZE2, 0, 0, spin, 1.0F);   // (the same spin: sp28 holds e1 from the function's start, asm 0x8076b7bc)
            break;
        case 5: add(out, EC_HIT_FIRE, 0, 0, spin, 1.0F); break;
        case 6: add(out, EC_HIT_COIN, 0, 0, 0, 1.0F); break;
        default: break;   // 1, 8-16: nothing
        }
    }
    if (a[BHF_FLAGS] & BHF_F_THROW) out->nspawn = 0;
    // Lucario's aura (element 21): the victim's body script 15 + level (levels 1..3: 16, 17, 18), a loop of ef_common 48 (DamageHadou) every 6 ticks, 4 / 8 / 12 spawns (probe
    // sp_lucario_sphere_hit, _sphere_max, _lw_hit; his Aura Sphere is a weapon and still makes it). Claim brawl.fx.hadou-body
    if (elem == 21 && (a[BHF_FLAGS] & BHF_F_NOREACT)) {   // (his throws: setupDamageStatusNoReaction, script 16, 4 spawns; probe hits_lucario_fthrow)
        out->body_id = EC_DAMAGE_HADOU, out->body_period = 6, out->body_index = 16, out->body_count = 4;
        return;
    }
    if (elem == 21) {
        const u32 lv = a[BHF_LEVEL] < 1 ? 1 : a[BHF_LEVEL] > 3 ? 3 : a[BHF_LEVEL];   // (level 0 never measured: taken as level 1)
        out->body_id = EC_DAMAGE_HADOU, out->body_period = 6, out->body_index = 15 + lv, out->body_count = 4 * lv;
    }
    if (a[BHF_FLAGS] & BHF_F_WEAPON) return;   // (a minion has no body effect, no shake, no quake: the probe's HitNormalA + ShockWave, HitElec only)
    // A flame hit that leaves the victim as it is (the Falcon Dive's grab: setupDamageStatusNoReaction) still runs a body script, index 3: two
    // DamageFire spawns six ticks apart (probe sp_captain_dive_hit, claim brawl.fx.hit-body-noreact)
    if ((a[BHF_FLAGS] & BHF_F_NOREACT) && elem == 5) {
        out->body_id = EC_DAMAGE_FIRE, out->body_period = 6, out->body_index = 3, out->body_count = 2;
        return;
    }
    if ((a[BHF_FLAGS] & BHF_F_NOREACT) && elem != 3 && elem != 19) return;   // (an electric / dark held hit still runs its body script: claim brawl.fx.held-hit)
    // The victim's body effect: setupDamageStatusNormal -> ftDamageEffectorImpl::reqUniqEffect -> soEffectModuleImpl::reqCommon(0, index), a
    // script of the victim's own that spawns the body effect every few ticks (claim brawl.fx.hit-body-script). Measured: flame by the damage
    // level (3: index 6, 12 spawns 6 ticks apart; 2: index 5, 8 spawns), electric index 8, 8 spawns 5 ticks apart. Level 1 flame is a guess; level 0: index 3, 2 spawns.
    const u32 level = a[BHF_LEVEL];
    if (elem == 5) {
        out->body_id = EC_DAMAGE_FIRE, out->body_period = 6;
        out->body_index = 3 + (level >= 3 ? 3 : level);   // (index 3 + level: level 0 = Luigi's fireball, probe: index 3, 2 spawns)
        out->body_count = level >= 3 ? 12 : level == 2 ? 8 : level == 1 ? 4 : 2;
    } else if (elem == 3) {
        out->body_id = EC_DAMAGE_ELEC, out->body_period = 5;   // the script's index is 7 + level: a loop of 4 x (level + 1) spawns
        // (level 0: Falco's laser, 3.15%, probe: index 7, 4 spawns; level 3: Ness's dash attack, probe hits_ness_dash: index 10, 16 spawns 5 ticks apart)
        const u32 el = level > 3 ? 3 : level;
        out->body_index = 7 + el, out->body_count = 4 * (el + 1);
    } else if (elem == 19) {
        // Ganondorf's dark element (smashes, Flame Choke's throw): script 11 + level, a loop of ef_common 82 (DamageShien) every 6 ticks, 8 spawns
        // at index 13 (level 2), 12 at 14 (level 3); level 1 a guess (claim brawl.fx.shien-body)
        out->body_id = EC_DAMAGE_SHIEN, out->body_period = 6;
        out->body_index = 11 + (level < 1 ? 1 : level > 3 ? 3 : level);
        out->body_count = level >= 3 ? 12 : level == 2 ? 8 : 4;
    }
    out->shake = a[BHF_SHAKE];
    out->quake = a[BHF_QUAKE];
    // The Paralyzer's hit effect (ef_szerosuit 7) is requested from game code with a handle kept in RA-Basic 3 and ends when the paralysis does, not
    // with the status (the victim's Damage lasts 44 ticks, the effect 25). Two measurements: shake 21 -> 25 ticks, shake 37 -> 46; a line through them
    // (divergence brawl.fx.paralyzer-life: the real end is the paralysis's own).
    if (elem == 20 && out->nspawn) out->spawn[0].life = (u32)(25.0F + 1.3125F * ((f32)a[BHF_SHAKE] - 21.0F) + 0.5F);
}
