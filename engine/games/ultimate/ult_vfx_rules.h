// ult_vfx_rules.h — small rules read off an effect emitter's record (ult_eff.h, ULT_EFF_REC bytes, little-endian words), kept apart so a test can
// check them on synthetic records (engine/games/ultimate/tests/vfx_rules.c), and the effect scripts' *_WORK effect kinds. Presentation only.
#ifndef ULT_VFX_RULES_H
#define ULT_VFX_RULES_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static inline uint32_t ult_vfx_rec32(const uint8_t *rec, uint32_t off)
{
    return (uint32_t)rec[off] | (uint32_t)rec[off + 1] << 8 | (uint32_t)rec[off + 2] << 16 | (uint32_t)rec[off + 3] << 24;
}

// Whether a mesh emitter's start angles (0x700 .. 0x708) turn its model. Two conditions, each from a measured case:
//  - the emitter kind 0x8C4 without bit 3 (DK's smash slap, kind 19, turns by Ry(0x704); his down smash lines, kind 27, do not: claim ult.vfx.fighter-mesh-xform);
//  - the low byte of 0x754 set (the slap's 0x754 is 0x1; Mewtwo's tail swipes, kind 19 with 0x754 = 0x100 and a start Rx(90), lie flat along the sweep in the
//    game, sp_mewtwo_nrm_ftilt / _dtilt: claim ult.vfx.mesh-start-angle-754).
static inline bool ult_vfx_mesh_start_angles(const uint8_t *rec)
{
    return !(ult_vfx_rec32(rec, 0x8C4) & 8u) && (ult_vfx_rec32(rec, 0x754) & 0xFFu) != 0;
}

// The emitter set of a handle's k-th group element (claim ult.eff.handle-group): the package's group table `grp` (ng little-endian words after the handle
// records), the handle's grp_start (1-based; 0 none); a word holds the set + 1 in its high half (Cloud's CLOUD_KYOGIRI_STROKE1_L: grp_start 5, word
// 0x00150001, set 20 P_CloudKyogiriStroke1; SYS_BOMB_A: words 0x006a0001 / 0x006b0001, sets 105 P_CmnBombMain1 and 106 P_CmnBombStart1). -1 none.
static inline int32_t ult_eff_group_set(const uint8_t *grp, uint32_t ng, uint32_t grp_start, uint32_t k, uint32_t nset)
{
    if (!grp_start || grp_start - 1u + k >= ng) return -1;
    const int32_t si = (int32_t)(ult_vfx_rec32(grp, 4u * (grp_start - 1u + k)) >> 16) - 1;
    return si >= 0 && (uint32_t)si < nset ? si : -1;
}

// The effect an effect script's *_WORK command names (EFFECT_FOLLOW_WORK, EFFECT_OFF_KIND_WORK, ...: the effect is WorkModule::get_int64 of an
// INSTANCE_WORK_ID_INT_EFFECT_KIND_* id). The fighter's set-up in the executable writes those works from its costume slot
// (FIGHTER_INSTANCE_WORK_ID_INT_COLOR) and no lua status code does; the hash40 for (fighter folder, costume, work id), 0 when not read here.
// Claim ult.vfx.work-effect-kind.
//  - cloud (ref: main+0x8db868 .. 0x8db948): costume & 1 picks the second set; 0xC1 SWORD_FLARE cloud_sword_flare / 2, 0xC2 SWORD_FLARE_LB
//    cloud_sword_flare_lb / _lb2, 0xC3 CLIMHAZZARD_SWORD cloud_climhazzard_sword / 2, 0xC4 CLIMHAZZARD_SWORD_LB cloud_climhazzard_sword_lb / _lb2;
//  - brave (ref: main+0x852404 .. 0x852490, the tables at 0x453cbe0 / 0x453cc20): costume % 4 picks brave_swordflare1 .. 4 (0xC6 SWORD_FLARE) and
//    brave_lightning_swordflare1 .. 4 (0xC7 LIGHTNING_SWORD_FLARE).
//  - buddy (ref: main+0x891270, the eight-entry tables built from 0x8913d4; PB-W-UFX-WEAPONS): the costume slot (0 .. 7) picks buddy_flying_01 .. 08
//    (0xC2 EFFECT_KIND_FLYING), buddy_rolling_01 .. 08 (0xC3 _ROLLING), buddy_scatter_01 .. 08 (0xC4 _SCATTER): Kazooie's feathers;
//  - bayonetta (ref: main+0x81a050, the table at 0x453c108; PB-W-UFX-WEAPONS): a style 1 / 2 kept in INT 0x100000E7 from a byte of the fighter's entry (+0x51,
//    taken as the costume slot: 1 for an odd one but 4, else 0, 2 when even ... the code: (v & 1) << 1, 1 for v == 4); style 2 picks the _red set, else _blue:
//    0xCA .. 0xD5 bayonetta_attack_line1 / line2 / arc1 / arc2 / arc3 / 100a / 100b / 100end, bayonetta_stiletto, _afterburner_line, _witchtwist_wind / _spiral;
// Not read: bayonetta 0xD6 .. 0xD9 (EFFECT_KIND_11 .. 14), miiswordsman (0xBD .. 0xBF).
static inline uint64_t ult_vfx_work_effect(const char *fighter, int32_t costume, uint32_t work_id)
{
    if (!fighter || costume < 0) return 0;
    if (!strcmp(fighter, "cloud") && work_id >= 0x100000C1u && work_id <= 0x100000C4u) {
        static const uint64_t k[4][2] = { { 0x111db1c826ull, 0x12c8c58a38ull }, { 0x1471d07053ull, 0x15e8c66e33ull },
                                          { 0x175f8557beull, 0x183653a5d1ull }, { 0x1a55bdfb39ull, 0x1b45858bfeull } };
        return k[work_id - 0x100000C1u][costume & 1];
    }
    if (!strcmp(fighter, "brave") && (work_id == 0x100000C6u || work_id == 0x100000C7u)) {
        static const uint64_t k[2][4] = { { 0x11fc7cb530ull, 0x116575e48aull, 0x111272d41cull, 0x118c1641bfull },
                                          { 0x1bdbb7ceb5ull, 0x1b42be9f0full, 0x1b35b9af99ull, 0x1babdd3a3aull } };
        return k[work_id - 0x100000C6u][costume % 4];
    }
    if (!strcmp(fighter, "bayonetta") && work_id >= 0x100000CAu && work_id <= 0x100000D5u) {
        static const uint64_t k[12][2] = {
            { 0x1b9c2b5663ull, 0x1a8a6e824cull }, { 0x1b1abf24cdull, 0x1acdcef89cull }, { 0x1aa30626aaull, 0x19121896eaull }, { 0x1a25925404ull, 0x1955b8ec3aull },
            { 0x1aeece87a1ull, 0x1968d8c58aull }, { 0x1aa45f5991ull, 0x1926a3b4eeull }, { 0x1a22cb2b3full, 0x196103ce3eull }, { 0x1c2c3d2931ull, 0x1b4c89f236ull },
            { 0x177c852c89ull, 0x16f1fd7646ull }, { 0x1f0f9e8a7full, 0x1e364d03c1ull }, { 0x1ee09b6684ull, 0x1de6b1d282ull }, { 0x208668d667ull, 0x1f133afb58ull } };
        const int style = costume == 4 ? 1 : (costume & 1) << 1;
        return k[work_id - 0x100000CAu][style == 2];
    }
    if (!strcmp(fighter, "buddy") && work_id >= 0x100000C2u && work_id <= 0x100000C4u && costume < 8) {
        static const uint64_t k[3][8] = {
            { 0x0fec74a3d3ull, 0x0f757df269ull, 0x0f027ac2ffull, 0x0f9c1e575cull, 0x0feb1967caull, 0x0f72103670ull, 0x0f051706e6ull, 0x0f95a81b77ull },
            { 0x10925b2a1eull, 0x100b527ba4ull, 0x107c554b32ull, 0x10e231de91ull, 0x109536ee07ull, 0x100c3fbfbdull, 0x107b388f2bull, 0x10eb8792baull },
            { 0x10fbc6f2b5ull, 0x1062cfa30full, 0x1015c89399ull, 0x108bac063aull, 0x10fcab36acull, 0x1065a26716ull, 0x1012a55780ull, 0x10821a4a11ull } };
        return k[work_id - 0x100000C2u][costume];
    }
    return 0;
}

// The colour component an effect script reads from a work float (PB-E6-INK, claim ult.vfx.work-colour): the effect scripts of Inkling and her weapons colour
// their ink with `LAST_PARTICLE_SET_COLOR(get_float(R), get_float(G), get_float(B))` (a callscript sub-script after each ink request: 143 calls in her module),
// and no lua writes those works: the set-up in the executable copies fighter/common/param/effect.prc's ink_effect_color[costume] into them (the fighter's
// FIGHTER_INKLING_INSTANCE_WORK_ID_FLOAT_INK_R .. B, 0x4F .. 0x51; each weapon's own WEAPON_INKLING_<ARTICLE>_INSTANCE_WORK_ID_FLOAT_R .. B). Returns the
// component (0 r, 1 g, 2 b) of ink_effect_color for (module, agent: NULL or the module's own name for the fighter, "inkling_<article>" for a weapon, work id),
// -1 when the work is not a colour read here. Only Inkling's module carries such works (lua_const: the *_FLOAT_INK_* and WEAPON_INKLING_*_FLOAT_R ids).
static inline int ult_vfx_work_colour(const char *module, const char *agent, uint32_t id)
{
    if (!module || strcmp(module, "inkling")) return -1;
    if (!agent || !strcmp(agent, module)) return id >= 0x4Fu && id <= 0x51u ? (int)(id - 0x4Fu) : -1;
    static const struct { const char *agent; uint32_t r; } kArt[] = {
        { "inkling_blaster", 3 }, { "inkling_brush", 3 }, { "inkling_slosher", 3 }, { "inkling_splash", 3 }, { "inkling_squid", 3 },
        { "inkling_megaphonelaser", 4 }, { "inkling_roller", 4 }, { "inkling_inkbullet", 5 }, { "inkling_rollerink", 5 }, { "inkling_splashbomb", 9 },
    };
    for (uint32_t i = 0; i < sizeof kArt / sizeof kArt[0]; i++)
        if (!strcmp(agent, kArt[i].agent)) return id >= kArt[i].r && id <= kArt[i].r + 2u ? (int)(id - kArt[i].r) : -1;
    return -1;
}

// A script name by the fighters' naming from a motion name: the category, '_', then the motion's name without its underscores ("effect", "charge_max" ->
// "effect_chargemax"; the weapons' unlisted motions, claim ult.vfx.weapon-unlisted-motion). Writes at most n bytes with the terminator.
static inline void ult_vfx_script_name(const char *category, const char *motion, char *out, uint32_t n)
{
    uint32_t k = 0;
    if (!n) return;
    for (const char *p = category; *p && k + 1 < n; p++) out[k++] = *p;
    if (k + 1 < n) out[k++] = '_';
    for (const char *p = motion; *p && k + 1 < n; p++)
        if (*p != '_') out[k++] = *p;
    out[k] = 0;
}

// Lucario's hand aura (claim ult.lucario.aura-effect): the aura power's place between param_aurascale min_aura_power and max_aura_power, t in 0 .. 1, picks the
// kind (0 LUCARIO_HADOU on HaveL / HaveR, 1 LUCARIO_HADOU_M on HandL / HandR from effect_kind_m, 2 LUCARIO_HADOU_L_L / _L_R from effect_kind_l) and the size,
// lerp(min_scale, max_scale, t). The game requested HADOU at 0 %, HADOU_M at 40 %, the L pair at 100 % and 150 % (sp_lucario_*, PB-E2-LU).
typedef struct UltAuraScale { float min_scale, min_power, max_scale, max_power, kind_m, kind_l; } UltAuraScale;
static inline int ult_vfx_aura_kind(const UltAuraScale *p, float power, float *size)
{
    const float span = p->max_power - p->min_power;
    float t = span > 0.0F ? (power - p->min_power) / span : 0.0F;
    t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
    if (size) *size = p->min_scale + (p->max_scale - p->min_scale) * t;
    return t >= p->kind_l ? 2 : t >= p->kind_m ? 1 : 0;
}

// A hit on a shield (claim ult.vfx.special-shield-sets): the guard mark at the contact always; the three SYS_SHIELD_DAMAGE glows on the shield's joint only for
// the guard bubble (FIGHTER_STATUS_KIND_GUARD_ON .. GUARD_DAMAGE, 0x1B .. 0x1E). A special's own shield (a status script's MA_MSC_CMD_SHIELD_ON: Sephiroth's
// Scintilla, sp_edge_ctr_d 350, logs the mark and its own success effects, no glow) asks none. 15 modules raise such shields (Pit / Dark Pit 12 each, Joker 6, ...).
static inline bool ult_vfx_guard_glow(uint32_t victim_status)
{
    return victim_status >= 0x1Bu && victim_status <= 0x1Eu;
}

// The random place offset of a hit set (claim ult.vfx.hit-rand-ofs, PB-U-WFX): by the hit's collision attribute (its hash40's low word), 0 no offset (the cut,
// sting and one 34-letter attribute: their sets keep the contact), 2 the rush table (rush_hit_effect_rand_ofs_x/y/z, 7, 7, 0), 1 the others (hit_effect_rand_ofs_x/y/z,
// 2, 2, 0); each axis is the table's value times a uniform draw in [-1, 1).
// ref: main 13.0.2 sub_3fd370 (the attr compares, three draws of the effect RNG (xorshift128) as 2 r / 2^32 - 1, times the battle_object.prc floats).
static inline int ult_vfx_hit_rand_kind(uint32_t attr)
{
    if (attr == 0x860b0639u || attr == 0x860b063au || attr == 0x604c88a3u || attr == 0x0dccfa64u) return 0;   // (collision_attr_cutup, _sting, ...)
    return attr == 0x135c5462u ? 2 : 1;   // (collision_attr_rush)
}
// The hits that may ask SYS_HIT_SWEAT on their victim (claim ult.vfx.hit-sweat), by the collision attribute's hash40 low word: normal, cutup, sting,
// sting_flash, sting_bowarrow, pierce, rush, grass, auto_shift, odin_slash, leviathan_wave, leviathan_wave_owner and one unnamed 34-letter attribute.
// Every other attribute (fire, elec, purple, ice, cutup_poison, the bullets' own ...) asks none.
// ref: main 13.0.2 0x6c1590 (the fighter's hit-effect callback, after the spark's sub_3fd0b0: the attr compare tree, then the victim's skin_kind and
// common bio_disp_prob, below)
static inline bool ult_vfx_sweat_attr(uint32_t attr)
{
    static const uint32_t k[13] = { 0xa2c502b3u, 0x860b063au, 0x604c88a3u, 0xa2fd0729u, 0x7a481588u, 0x8507c5b5u, 0x135c5462u,
                                    0x3be20fe4u, 0x3bdcb0ccu, 0x7da285b7u, 0xc3c2ee10u, 0x9ec77f51u, 0x0dccfa64u };
    for (int i = 0; i < 13; i++)
        if (attr == k[i]) return true;
    return false;
}

// Whether such a hit asks the sweat (claim ult.vfx.hit-sweat): only on a victim whose fighter_param skin_kind is FIGHTER_SKIN_KIND_BIO (0; Samus, Dark Samus,
// R.O.B. and Mega Man are _KIKAI, 1), then when a draw of the effect RNG is 0 modulo effect.prc's bio_disp_prob (4): one hit in four. The game's draw comes from
// an RNG the sim does not keep (the same as the spark's random offset), so `draw` is the caller's own presentation-side number.
// ref: main 13.0.2 0x6c1968 .. 0x6c19fc (WorkModule::get_param_int(skin_kind, 0) != 0 skips; get_param_int(common, bio_disp_prob); xorshift128 % that)
static inline bool ult_vfx_sweat_roll(int skin_kind, int bio_disp_prob, uint32_t draw)
{
    if (skin_kind != 0) return false;
    if (bio_disp_prob <= 0) bio_disp_prob = 4;   // (effect.prc not loaded)
    return draw % (uint32_t)bio_disp_prob == 0u;
}

// A hit's contact point, where its sets are placed before the random offset (claim ult.vfx.hit-contact): the point the game's hit loop stores in the pair's
// shapes (+0x60) when the attack shape meets the hurtbox capsule wa-wb (radius R). Two cases, after the shapes:
//  - a sphere hitbox (radius r) swept from t1 (its last centre) to t0: q = the hurt segment's point nearest t1, D = |q - t1|. When D < r + R:
//    with a sweep (t1 != t0, unit direction u): t1 + r u if the sphere lies inside the capsule (r + D <= R), q - R u if the capsule's point lies inside the
//    sphere (R + D <= r), else the middle of t1 and q; without one: t1 if D is 0, the sphere's surface toward q (t1 + r (q - t1) / D) if r <= R, else the capsule's
//    surface toward t1 (q - R (q - t1) / D). Otherwise the sweep's touch: p = the one hurt point tried (the segment's point nearest the sweep's line), the centre
//    tc where the sweep first comes within r + R of it, and the point p + R / (r + R) (tc - p).
//  - a capsule hitbox (radius r, ends a0, a1): the closest points ph (hitbox) and pu (hurt), d = |ph - pu|: the middle of the two if d <= R and d <= r, ph if only
//    d <= R, pu if only d <= r, else the hurt capsule's surface toward ph (pu + R (ph - pu) / d).
// ref: main 13.0.2 sub_51ee70 (the sphere against a capsule) and sub_51d780 (the capsule pair with uniform scales; sub_51e860 the same rule with a non-uniform one).
// false when the shapes do not meet (the caller keeps its own point).
static inline float ult_vfx_dot3(const float a[3], const float b[3]) { return (a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]); }
static inline bool ult_vfx_hit_contact(bool capsule, const float a0[3], const float a1[3], float r, const float wa[3], const float wb[3], float R, float out[3])
{
    const float eps = 1.0e-5F;
    if (capsule) {
        // the closest points of the two segments (clamped; parallel segments take the hitbox's first end)
        float d1[3], d2[3], w0[3];
        for (int k = 0; k < 3; k++) d1[k] = a1[k] - a0[k], d2[k] = wb[k] - wa[k], w0[k] = a0[k] - wa[k];
        const float a = ult_vfx_dot3(d1, d1), e = ult_vfx_dot3(d2, d2), f = ult_vfx_dot3(d2, w0);
        float s = 0.0F, t = 0.0F;
        if (a <= 1.0e-12F && e > 1.0e-12F) t = f / e;
        else if (a > 1.0e-12F) {
            const float c = ult_vfx_dot3(d1, w0);
            if (e <= 1.0e-12F) s = -c / a;
            else {
                const float b = ult_vfx_dot3(d1, d2), den = (a * e) - (b * b);
                s = den > 1.0e-12F ? ((b * f) - (c * e)) / den : 0.0F;
                s = s < 0.0F ? 0.0F : s > 1.0F ? 1.0F : s;
                t = ((b * s) + f) / e;
                if (t < 0.0F) t = 0.0F, s = -c / a;
                else if (t > 1.0F) t = 1.0F, s = (b - c) / a;
            }
        }
        s = s < 0.0F ? 0.0F : s > 1.0F ? 1.0F : s;
        t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
        float ph[3], pu[3], v[3];
        for (int k = 0; k < 3; k++) ph[k] = a0[k] + (d1[k] * s), pu[k] = wa[k] + (d2[k] * t), v[k] = ph[k] - pu[k];
        const float d = sqrtf(ult_vfx_dot3(v, v));
        if (d > r + R) return false;
        const bool in_u = d <= R, in_h = d <= r;
        for (int k = 0; k < 3; k++)
            out[k] = in_u && in_h ? 0.5F * (ph[k] + pu[k]) : in_u ? ph[k] : in_h ? pu[k] : pu[k] + (v[k] * (R / d));
        return true;
    }
    const float rr = r + R;
    float dS[3], dT[3], rv[3], q[3], v23[3];
    for (int k = 0; k < 3; k++) dS[k] = wa[k] - wb[k], dT[k] = a1[k] - a0[k], rv[k] = wb[k] - a0[k];
    const float cS = ult_vfx_dot3(dS, dS), cT = ult_vfx_dot3(dT, dT);
    float tt = 0.0F;
    if (cS >= eps) {
        tt = -ult_vfx_dot3(dS, rv) / cS;
        tt = tt < 0.0F ? 0.0F : tt > 1.0F ? 1.0F : tt;
    }
    for (int k = 0; k < 3; k++) q[k] = wb[k] + (dS[k] * tt), v23[k] = q[k] - a0[k];
    const float D2 = ult_vfx_dot3(v23, v23);
    if (D2 < rr * rr) {
        const float D = sqrtf(D2), lT = sqrtf(cT);
        if (lT >= eps) {
            for (int k = 0; k < 3; k++)
                out[k] = r + D <= R ? a0[k] + (dT[k] * (r / lT)) : R + D <= r ? q[k] - (dT[k] * (R / lT)) : a0[k] + (0.5F * v23[k]);
        } else if (D < eps) {
            for (int k = 0; k < 3; k++) out[k] = a0[k];
        } else {
            for (int k = 0; k < 3; k++) out[k] = r <= R ? a0[k] + (v23[k] * (r / D)) : q[k] - (v23[k] * (R / D));
        }
        return true;
    }
    if (cT < eps) return false;
    float p[3] = { wb[0], wb[1], wb[2] };
    if (cS >= eps) {
        const float b = ult_vfx_dot3(dS, dT), den = (cS * cT) - (b * b);
        if (den >= eps) {
            const float s = ((b * ult_vfx_dot3(dT, rv)) - (cT * ult_vfx_dot3(dS, rv))) / den;
            for (int k = 0; k < 3; k++) p[k] = s <= 0.0F ? wb[k] : s >= 1.0F ? wa[k] : wb[k] + (dS[k] * s);
        }
    }
    float dp[3];
    for (int k = 0; k < 3; k++) dp[k] = p[k] - a0[k];
    const float s3 = ult_vfx_dot3(dT, dp), disc = (s3 * s3) - (cT * (ult_vfx_dot3(dp, dp) - (rr * rr)));
    if (disc < 0.0F) return false;
    const float tau = (s3 - sqrtf(disc)) / cT;
    if (tau < 0.0F || tau > 1.0F) return false;
    for (int k = 0; k < 3; k++) out[k] = p[k] + ((a0[k] + (dT[k] * tau) - p[k]) * (R / rr));
    return true;
}

// The draw: the game's is its effect RNG, whose state the sim does not keep (presentation only); ours is a hash of the hit (tick, victim, event order) so a
// replay or a resimulation places the set where it did. Uniform in [-1, 1).
static inline uint32_t ult_vfx_hit_hash(uint32_t tick, uint32_t ent, uint32_t seq, uint32_t axis)
{
    uint32_t h = tick * 0x9E3779B1u ^ (ent + 1u) * 0x85EBCA77u ^ (seq + 1u) * 0xC2B2AE3Du ^ (axis + 1u) * 0x27D4EB2Fu;
    h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
    return h;
}
static inline float ult_vfx_hit_rand(uint32_t tick, uint32_t ent, uint32_t seq, uint32_t axis)
{
    return (float)(ult_vfx_hit_hash(tick, ent, seq, axis) >> 8) * (2.0F / 16777216.0F) - 1.0F;
}

// The hit set's roll (claim ult.vfx.hit-rotz-roll): the hit-effect request's rotation is (0, 0, 2 pi r), r the effect RNG's next draw after the place offset's
// three (r / 2^32), for every set but those the hit framed by its direction (the cut and sting sets, the shocks; the sweat, meteor and curse sets come
// with their own rotation). Ours: a fourth draw of the same hash, in [0, 2 pi), so a replay turns the set as it did; the game's turn is not ours (its RNG).
// ref: main 13.0.2 sub_3fb290 0x3fb2ec .. 0x3fb340 (xorshift128 step, ucvtf, x 2^-32 (0x4472710), x pi (0x4470d10), doubled, into the rotation's z)
static inline float ult_vfx_hit_rotz(uint32_t tick, uint32_t ent, uint32_t seq)
{
    return (float)(ult_vfx_hit_hash(tick, ent, seq, 4u) >> 8) * (6.2831853F / 16777216.0F);
}
// Whether a hit's set (its lowercase name: sys_hit_normal_s, demon_hit_normal_m ...) takes the roll: a hit set ("_hit_" in the name) that is not a cut, sting,
// shock, sweat, meteor or curse set. The sweep's game logs: 1661 requests of the rolled sets, all (0, 0, z) with z over [0, 2 pi) but three at 0; the cut / sting
// / shock sets carry their frame (claim ult.vfx.hit-dir), SYS_HIT_CURSE asks (0, 0, 0).
static inline bool ult_vfx_hit_set_rolls(const char *set)
{
    static const char *const kNo[] = { "_cut", "_sting", "_shock", "_sweat", "_meteor", "_curse" };
    if (!set || !strstr(set, "_hit_")) return false;
    for (unsigned i = 0; i < sizeof kNo / sizeof *kNo; i++)
        if (strstr(set, kNo[i])) return false;
    return true;
}

// The attack lines' cylinder (claim ult.vfx.attack-cylinder, PB-E7-MARIO): SYS_ATTACK_LINE / SYS_ATTACK_LINE_B's cylinder1, a horn-shaped mesh along the model's z
// (p_cmnattackline_cylinder1: z 2.35 .. 18.49, radius 0 .. 1.09, vertex alpha 0 at the tip), the orange glow along a fighter's arm or weapon in the game (sp_mario_moves_fx
// 342 .. 345). 60 fighters' scripts ask SYS_ATTACK_LINE (315 calls), 18 SYS_ATTACK_LINE_B (69). The record has no turn of its own, so the model's z is the script
// frame's forward (x), and the draw is the one-texture one (the EFT combine drew a flat rod), at 1.25 x the record's size.
static inline bool ult_vfx_attack_cylinder(const char *set, const char *emitter)
{
    return set && emitter && !strncmp(set, "SYS_ATTACK_LINE", 15) && !strncmp(emitter, "cylinder", 8);
}
// The smash attacks' smoke wedge (SYS_ATK_SMOKE's impact1 / impact2 meshes, p_cmnattacksmoke_impact1 / 2: z -47 .. 1, tapering backward) is in the same frame, the model's
// z forward (a fighter's facing), its tail behind him (sp_mario_moves_fx 666 .. 670). 95 fighters' scripts ask the set (1238 calls).
static inline bool ult_vfx_attack_smoke_mesh(const char *set, const char *emitter)
{
    if (!set || !emitter || strncmp(emitter, "impact", 6) != 0 || emitter[6] < '1' || emitter[6] > '3') return false;
    // (PB-E8-FOX, claim ult.vfx.attack-smoke-mesh: the horizontal smokes A / B, Fox Illusion's start, the dashes' and the air dodges' bursts, use the same models
    // on their impact1 .. 3 emitters; SYS_ATK_SMOKE's impact3 is a sprite, so only its first two are meshes)
    if (!strcmp(set, "SYS_ATK_SMOKE")) return emitter[6] <= '2';
    if (!strcmp(set, "SYS_H_SMOKE_B")) return emitter[6] != '1';   // (B's impact1 is a flat plane model of its own)
    return !strcmp(set, "SYS_H_SMOKE_A");
}
// The orange of the attack sets' glow meshes (SYS_ATTACK_LINE*'s cylinder1, SYS_ATTACK_ARC*'s arccylinder1 .. 3): white in the record, orange in the game (Mario's jab 343,
// forward tilt 424 .. 426), the tint draw_attack fits for the lines' sprites. Any emitter of those sets with "cylinder" in its name.
static inline bool ult_vfx_attack_glow(const char *set, const char *emitter)
{
    return set && emitter && (!strncmp(set, "SYS_ATTACK_LINE", 15) || !strncmp(set, "SYS_ATTACK_ARC", 14)) && strstr(emitter, "cylinder");
}
// ax: the script frame (x forward, y up, z across) in, the model frame (z forward, x across) out.
static inline void ult_vfx_attack_cylinder_axes(float ax[3][3])
{
    float t[3][3];
    memcpy(t, ax, sizeof t);
    memcpy(ax[0], t[2], sizeof t[0]);
    memcpy(ax[2], t[0], sizeof t[0]);
}
// The common flare sheets (claims ult.vfx.quadrant-flare, ult.vfx.quadrant-flare-all, PB-E9-PIKACHU): ef_cmn_flare00 / 01 / 03 hold ONE quarter of a glow disc, the bright
// corner at the sheet's lower right (a gradient whose centre is a corner); an emitter on one is the whole glow, drawn as four mirrored quarters. 29 handles of ef_common
// (39 emitters: SYS_DAMAGE_ELEC / SYS_HIT_ELEC impactflash2_flare1, ...) and 21 of Pikachu's own (25: PIKACHU_ELEC, _CHEEK2, _ROCKET_BOMB ...).
static inline bool ult_vfx_quad_flare_tex(const char *name)
{
    return name && (!strcmp(name, "ef_cmn_flare00") || !strcmp(name, "ef_cmn_flare01") || !strcmp(name, "ef_cmn_flare03"));
}

// Whether a hit set's model emitter of facing kind `kind` (0x8AA; 0 faces the camera) placed in the world turns by the hit request's rotation: the shock
// sets' only (claim ult.vfx.hit-model-turn, ult_vfx_pbnd.inc hit_model_turn; SYS_HIT_CUT_SHOCK shockwave1 is kind 3).
static inline bool ult_vfx_hit_model_turn(const char *set, uint8_t kind)
{
    return set && kind != 0 && !strncmp(set, "SYS_HIT_", 8) && strstr(set, "_SHOCK") != NULL;
}

// Whether a hit set placed in the world is drawn in the frame of its request's rotation (R7-U-HITFX, claim ult.vfx.hit-set-frame): every hit set (SYS_HIT_*,
// Kazuya's DEMON_HIT_* and Sora's TRAIL_HIT_*). The game's set matrix is the request's: the cut / sting / shock sets' frame from the hit (ult_hitdir.c), the
// others' random roll (0, 0, 2 pi r) (claims ult.vfx.hit-dir, ult.vfx.hit-rotz-roll). SYS_HIT_CUT's streak (line1_alpha, a model moving along its z) runs 15
// degrees over the horizontal in sp_cloud_hit 335; in the world's axes it ran along the depth and was drawn steep, and the normal sets' wind never turned.
static inline bool ult_vfx_hit_set_frame(const char *set)
{
    return set && (!strncmp(set, "SYS_HIT_", 8) || !strncmp(set, "DEMON_HIT_", 10) || !strncmp(set, "TRAIL_HIT_", 10));
}

// The particles of emission j (0-based) of an emitter making `rate` particles an emission, the fractions carried over (FORMAT.md "emission"): floor((j + 1) rate) -
// floor(j rate). A one-shot emitter (0x7F0) whose `nem` emissions add up to less than one particle still makes one on its first (claim ult.vfx.oneshot-min-one,
// PB-W-UFX-NODRAW): DONKEY_GIANTPUNCH_HOLD's four emitters (rate 0.5 / 0.3, one emission) are drawn by the game (19k-172k pixels in the fx sweep's level-3 frames)
// where the carry alone gave them none (its flash1 is a model emitter: the model paths take this count too). Continuous emitters keep the plain carry.
static inline uint32_t ult_vfx_emit_count(float rate, int32_t j, bool once, uint32_t nem)
{
    uint32_t c = (uint32_t)floorf((float)(j + 1) * rate) - (uint32_t)floorf((float)j * rate);
    if (once && j == 0 && c == 0 && rate > 0.0F && floorf((float)nem * rate) < 1.0F) c = 1;
    return c;
}

// Emission duration (claim ult.vfx.emit-duration, PB-E8-FOX): record word 0x7FC is how many frames an emitter keeps emitting; 1 is a single burst. True when the particle of
// life `life` has ended (age >= start + life) while the emitter still emits (age < start + dur, dur capped at 300) and the emitter is a fighter's own package's (`own`), not a
// weapon's, the stage's or a hit set's: its cycle then starts over.
static inline bool ult_vfx_emit_duration(uint32_t dur, uint32_t life, uint32_t age, uint32_t start, bool art, bool amb, bool hit, bool own)
{
    if (!own || art || amb || hit || life == 0 || life > 600 || dur <= life || dur > 300) return false;
    return age >= start + life && age < start + dur;
}

// A flat model has no rim (claim ult.vfx.flat-no-rim, PB-E10-LINK): the effect shader fades a mesh by smoothstep(0x5C8, 0x5CC, |n . v|) of its normal against the view, which hides
// the grazing edge of a tube or a ring. A model that is a plane (its thinnest bbox extent under 3 % of its widest: Link's Spin Attack lines, p_linkkaitengirisword_line1 .. 3, the
// attack arcs, the tail swipes) lying in the effect's x-z plane stands at a grazing angle to the camera in the side view: the geometric normal's fade drew them nearly invisible
// (alpha x 0.06 at the game's 9 degrees of elevation) where the game's frames show them bright (sp_link_spin 404 .. 418). The fade is kept for solid models.
// 8315 of 13706 mesh emitters of the roster's effect packages are flat, 3049 of them with a fade range (0x5C8 < 0x5CC) in 92 packages; the ones that reach the effect-mesh draw
// are every fighter's flat arcs and rings.
static inline bool ult_vfx_mesh_flat(float ex0, float ex1, float ex2)
{
    float lo = ex0 < ex1 ? ex0 : ex1, hi = ex0 > ex1 ? ex0 : ex1;
    lo = lo < ex2 ? lo : ex2, hi = hi > ex2 ? hi : ex2;
    return hi > 0.0F && lo < 0.03F * hi;
}

// The thinnest of a model's three extents (0 x, 1 y, 2 z; ties to the lower index): a kind 4 / 6 emitter's model whose thinnest axis is y already lies in its
// x-z plane (claim ult.vfx.plane-emitter-xz-model, ult_vfx_pbnd.inc).
// A model particle of facing kind 6 (record byte 0x8AA) is laid into the effect's ground plane only when it is flat in its own x-y plane (its z extent under 2 % of
// its widest x / y reach), as the effect-model path lays kinds 4 / 6 (ult_vfx.c, "a standing model keeps its own axes"); a solid kind 6 model stands. Samus's
// entrance capsule (SAMUS_ENTRY_L / _R glass1, glass1_alpha, samus1: a cylinder and her figure, 0x754 = 0x1000001 / 1) lay on its side across the floor beside
// the door (the 2026-12-28 playtest, samus 1); the game's frames show them standing in the capsule (claim ult.vfx.plane-emitter-k6-standing). Kind 4 models
// keep their lay-down whatever their shape (claim ult.vfx.plane-emitter-lay-after).
// A colour ramp texture (ef_cmn_grade00 ..): as a sprite's second sampler it masks the first (claim ult.vfx.sprite-ramp-mask, ult_vfx_ptcl_draw.inc).
static inline bool ult_vfx_ramp_tex(const char *name) { return name && !strncmp(name, "ef_cmn_grade", 12); }

// PT1230 (ULT-FXMD, claim ult.vfx.plane-emitter-k6-xz-ring): a kind 6 model that already lies in its own x-z plane (its y extent under a quarter of its x and z
// extents: DONKEY_SPIN_WIND's rings, p_cmnspinwind_wind1, 45 x 9.6 x 45) is laid too. Left standing by the rule above, the emitter's Rx(90) (0x788) stood Spinning
// Kong's rings on edge, two upright strips through him where the game draws flat rings round his arms (sp_donkey_spinair 412 .. 424, the playtest of
// 2026-12-30). The capsule (as deep as it is wide, taller than both) still stands. SM_PBND_K6RINGSTAND=1: the rings stand, as before.
static inline bool ult_vfx_k6_lays3(float xext, float yext, float zext)
{
    const float xy = xext > yext ? xext : yext;
    return zext < 0.02F * xy || (yext < 0.25F * xext && yext < 0.25F * zext);
}
static inline bool ult_vfx_k6_lays(float zext, float xyext) { return zext < 0.02F * xyext; }
// PT1230b (claim ult.vfx.plane-emitter-k6-994): a kind 6 model whose record has bit 1 of word 0x994 set is laid down too, whatever its shape. Kirby's Inhale rings
// (KIRBY_VACUUM tornado1_b / _f, tornado3_b / _f: p_kirbyvacuum_tornado1 / 2, wavy rings 19 x 12 x 20 in their x-z plane, 0x994 = 2) stand across the pull in the
// game's draws (sp_kirby_inhale_hold 356 .. 372: world extents x 11, y 25, z 25 in front of him), where neither shape rule laid them: ours lay flat, a horizontal
// streak (the 2026-12-30 playtest, kirby 1: "radial, not a vortex"). The bit is set on DK's Spinning Kong rings (laid by the shape rule already) and clear on Samus's
// entrance capsule and every other standing kind 6 model checked; 34 kind 6 emitters of the roster have it and were left standing before (Dedede's Inhale, the
// Zero Laser's beam, Bowser Jr.'s forward smash tornado, Charizard's Flare Blitz smoke, Joker's Gokumon wave ...), only Kirby's compared. SM_PBND_NO994=1: as before.
static inline bool ult_vfx_k6_lays994(uint32_t w994) { return (w994 & 2u) != 0; }

static inline int ult_vfx_mesh_thin_axis(float ex0, float ex1, float ex2)
{
    return ex1 < ex0 && ex1 <= ex2 ? 1 : ex2 < ex0 && ex2 < ex1 ? 2 : 0;
}

// SYS_WHIRLWIND_L / _R (claim ult.vfx.whirlwind-foot-size, PB-E10-LINK): the wind funnel (p_cmnwhirlwindl_impact1, 30 units across) and its disc (circle1, 21) that Link's Spin Attack
// asks with FOOT_EFFECT at size 0.9 stand at the full request size in the game (sp_link_spin 404 .. 418: a ring about 14 units in radius round him), not the 0.45 x the foot
// requests' models took (fitted on DK's camera-facing crown). 68 fighters' scripts ask each set (LANDING_EFFECT 383 calls, FOOT_EFFECT 51, EFFECT 40).
static inline bool ult_vfx_whirlwind(const char *set)
{
    return set && (!strcmp(set, "SYS_WHIRLWIND_L") || !strcmp(set, "SYS_WHIRLWIND_R"));
}

// The emitter animations (claim ult.vfx.emitter-anim, PB-U-PTCLALL): attribute sections after the record, one per animated field, keyed on the emitter's own clock.
// A section's data: byte 0 on, byte 1 loops, byte 2 random start, word 1 the key count, then from +0xC 16-byte keys (x, y, z, frame). The value replaces the
// record's field: EAC0 / EAC1 the emitter colours 0x7AC / 0x7BC, EAA0 / EAA1 their alphas 0x7B8 / 0x7C8, EAET / EAER / EAES the emitter's translation 0x770,
// rotation 0x788 (degrees here, radians in the record) and scale 0x7A0, EATR the emission rate 0x800, EAPL the particle life 0x8B8, EASL the particle base size
// 0x9C0, EAOV / EADV the speeds 0x964 / 0x968, EASS the volume scale 0x868.
enum {
    ULT_EA_COL0, ULT_EA_COL1, ULT_EA_ALPHA0, ULT_EA_ALPHA1, ULT_EA_TRANS, ULT_EA_ROT, ULT_EA_SCALE, ULT_EA_RATE, ULT_EA_LIFE, ULT_EA_PSIZE, ULT_EA_VALL,
    ULT_EA_VDIR, ULT_EA_SHAPE,
    // PB-U-PTCL2: the field sections of the same chain (their payload, not key tracks: ult_vfx_fields): "FSPN" spin, "FMAG" magnet, "FCOV" convergence,
    // "FPAD" position add, "FRN1" random; PB-W-UFX-NOISE: "FCLN" curl noise, "FRND" the wave field (ult_vfx_field_fcln / ult_vfx_field_frnd)
    ULT_EA_FSPN, ULT_EA_FMAG, ULT_EA_FCOV, ULT_EA_FPAD, ULT_EA_FRN1, ULT_EA_FCLN, ULT_EA_FRND, ULT_EA_FCOL, ULT_EA_N
};

// An emitter animation's value at the emitter's frame t (claim ult.vfx.emitter-anim, PB-U-PTCLALL): the attribute sections after an emitter's record ("EASL", "EAC0",
// "EAA0" ...: ult_eff.h ULT_EA_*). Data: byte 0 on, byte 1 loops, word 1 the key count, from +0xC keys of (x, y, z, frame); linear between keys, the first
// and last held outside them, a looping track wrapping at its last key's frame. Traced on Pikachu's Skull Bash charge (PIKACHU_ROCKET_HOLD2, sp_pikachu_skull_long):
// flare1_add2's "EASL" keys 0.7 at 0 and 1.4 at 60 are the size attribute of its particles born at clock 14 / 29 / 43 / 63 (0.863 / 1.038 / 1.202 / 1.4) where the
// record's base size is 1; impactring1's "EAC0" keys (0.23, 0.654, 1) at 0 and (0.46, 0.784, 1) at 25 are the draw's colour words at clock 17 (0.386, 0.742, 1).
// False (out untouched) when the track is absent or off.
static inline bool ult_vfx_emitter_anim(const uint8_t *ea, float t, float out[3]);

// PB-U-PTCL2 (claim ult.vfx.scale-wave): a particle's size (and alpha) wave, from the model vertex program 83ae4725 (FOX_REF_LOOP's hexagons): the size
// attribute is multiplied by a wave of the particle's age, phase = (age + 0xF8) / 0xE8 + r x 0xF0 (r the particle's random), amplitude 0xE0:
//   sine  1 - amp x (cos(2 pi phase) / 2 + 1 / 2)      saw  |1 - fract(phase) x amp|      square  fract(phase) < 1 / 2 ? |1 - amp| : 1
// the kind in record byte 0x9E7 (8 / 16 / 32: the program's flag bits 1 / 2 / 4), applied to the size when 0x9E5 is set and to the alpha when 0x9E4 is.
// The game's hexagons: ref3 (amplitude 0.25, period 6, random phase 1, r 0.1417) is drawn at 0.796 x its size on every sixth frame from its first,
// ref1_1 (0.4, 8) at 0.674 then 0.779 at age 13, ref1_2 (0.2, 8) at 0.837, flare1 (0.4, 7, r 0.1933) at 0.730: each the sine's value. 0x9E6 (the y
// axis by its own parameters 0xE4 / 0xEC / 0xF4 / 0xFC) is read by the field's name, not traced. Returns false when the record has no wave.
// out: size x, size y, alpha.
static inline bool ult_vfx_scale_wave(const uint8_t *d, float age, float r, float out[3])
{
    out[0] = out[1] = out[2] = 1.0F;
    const uint8_t kind = d[0x9E7] & 0x38;
    if (!kind || !(d[0x9E4] | d[0x9E5])) return false;
    float w[2];
    for (int a = 0; a < 2; a++) {
        const uint32_t o = a && d[0x9E6] ? 4u : 0u;
        float amp, per, rp, p0;
        memcpy(&amp, d + 0xE0 + o, 4), memcpy(&per, d + 0xE8 + o, 4), memcpy(&rp, d + 0xF0 + o, 4), memcpy(&p0, d + 0xF8 + o, 4);
        if (!(per > 0.0F)) per = 1.0F;
        const float ph = (age + p0) / per + r * rp, fr = ph - floorf(ph);
        float v = 0.0F;
        if (kind & 8) v += 1.0F - amp * (cosf(ph * 6.2831853F) * 0.5F + 0.5F);
        if (kind & 16) v += fabsf(1.0F - fr * amp);
        if (kind & 32) v += fr >= 0.5F ? 1.0F : fabsf(1.0F - amp);
        w[a] = v;
    }
    if (d[0x9E5]) out[0] = w[0], out[1] = w[1];
    if (d[0x9E4]) out[2] = w[0];
    return true;
}

// PB-U-PTCL2 (claim ult.vfx.fields): one frame of an emitter's fields on a particle, after its velocity step (pos, vel in the emitter's frame; `fld` the
// emitter's sections, ULT_EA_F*; r01 a random in 0 .. 1 per call; frame the particle's age in frames).
//   spin (traced: MARIO_SUPERMANT_WIND_L kirakira1, 0.2618 rad about y, 0.05 out: the game's instance record goes (-1.077, 0.5226) -> (-1.469, 0.8634)
//   in x / z with velocity (-0.0839, 0.6561), which is this to four digits): the position turns about the axis (word 1: 0 x, 1 y, 2 z) by word 0
//   radians, then moves away from the axis by word 2;
//   magnet, convergence, position add, random: by the public field table of the format (not traced): vel += (target - pos - vel) x power on the flagged
//   axes; pos += (target - pos) x ratio; pos += add; every `blank` frames vel += (r - 1 / 2) x strength.
// PB-W-UFX-NOISE: the curl noise ("FCLN") and the wave field ("FRND") in the game's order around these (`cx`, NULL: neither); PB-W-UFX-RENDER: the
// collision ("FCOL", ult_vfx_field_fcol) first, as the game's update calls it.
//
// What the two noise fields need of the particle and its emitter at this step.
typedef struct UltVfxFieldCtx {
    float etime;           // the emitter's frame (the game's emitter clock, +0x44 of its instance)
    float age;             // the particle's age in frames before this step
    float drag;            // the record's drag (0xC0)
    float rnd[3];          // the particle's own randoms in 0 .. 1 (the game keeps a vector of four per particle)
    const int8_t *curl;    // the curl table (ult_exefs_curl_table: cn^3 cells of three signed bytes), NULL: FCLN is not evaluated
    uint32_t cn;
} UltVfxFieldCtx;

static inline float ult_vfx_frd(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }

// PB-W-UFX-NOISE (claim ult.vfx.curl-noise; main 13.0.2 sub_98450, sub_98930 the trilinear sample): the curl table's vector at a point of noise space.
// Nearest (byte 0 bit 0 clear): the cell (|trunc x| mod n, |trunc y| mod n, |trunc z| mod n). Trilinear: between that cell and the next one, the next of
// a negative index i < -1 being -i - 1 (the table mirrored, not wrapped), weighted by x - trunc x (negative below 0, as the game's code does).
static inline void ult_vfx_curl_sample(const int8_t *tab, uint32_t n, const uint8_t *f, const float p[3], float out[3])
{
    int32_t i0[3], i1[3];
    float fr[3];
    for (int c = 0; c < 3; c++) {
        const int32_t t = (int32_t)p[c];
        i0[c] = (int32_t)((uint32_t)(t < 0 ? -t : t) % n);
        i1[c] = (int32_t)((uint32_t)(t >= -1 ? t + 1 : -t - 1) % n);
        fr[c] = p[c] - (float)t;
    }
    const int32_t N = (int32_t)n;
#define ULT_CURL_AT(x, y, z, c) ((float)tab[3 * (((x) * N + (y)) * N + (z)) + (c)] / 127.0F)
    for (int c = 0; c < 3; c++) {
        if (!(f[0] & 1u)) {
            out[c] = ULT_CURL_AT(i0[0], i0[1], i0[2], c);
            continue;
        }
        const float a = ULT_CURL_AT(i0[0], i0[1], i0[2], c) + (ULT_CURL_AT(i1[0], i0[1], i0[2], c) - ULT_CURL_AT(i0[0], i0[1], i0[2], c)) * fr[0];
        const float b = ULT_CURL_AT(i0[0], i1[1], i0[2], c) + (ULT_CURL_AT(i1[0], i1[1], i0[2], c) - ULT_CURL_AT(i0[0], i1[1], i0[2], c)) * fr[0];
        const float e = ULT_CURL_AT(i0[0], i0[1], i1[2], c) + (ULT_CURL_AT(i1[0], i0[1], i1[2], c) - ULT_CURL_AT(i0[0], i0[1], i1[2], c)) * fr[0];
        const float g = ULT_CURL_AT(i0[0], i1[1], i1[2], c) + (ULT_CURL_AT(i1[0], i1[1], i1[2], c) - ULT_CURL_AT(i0[0], i1[1], i1[2], c)) * fr[0];
        const float ab = a + (b - a) * fr[1], eg = e + (g - e) * fr[1];
        out[c] = ab + (eg - ab) * fr[2];
    }
#undef ULT_CURL_AT
}

// The curl noise field "FCLN" (claim ult.vfx.curl-noise; main 13.0.2 sub_98450), once a frame after the velocity step: vel += power x the table's vector
// at speed x the emitter's clock + pos x scale + offset. Payload: byte 0 bit 0 trilinear (else the nearest cell), byte 1 bit 0 the offset times the
// particle's first random, byte 2 the point and the vector in world space (not done here: the emitter's frame is used; divergence ult.vfx.fields-open),
// +0x4 speed xyz, +0x10 power xyz, +0x1C scale, +0x20 offset. (The game multiplies the power by its emitter's frame rate, 1 outside the hit stop.)
static inline void ult_vfx_field_fcln(const uint8_t *f, const float pos[3], float vel[3], const UltVfxFieldCtx *cx)
{
    if (!cx || !cx->curl || !cx->cn) return;
    const float sc = ult_vfx_frd(f + 0x1C), of = ult_vfx_frd(f + 0x20) * ((f[1] & 1u) ? cx->rnd[0] : 1.0F);
    float p[3], nv[3];
    for (int c = 0; c < 3; c++) {
        p[c] = ult_vfx_frd(f + 4 + 4 * c) * cx->etime + pos[c] * sc + of;
        if (!(p[c] > -1.0e9F && p[c] < 1.0e9F)) return;
    }
    ult_vfx_curl_sample(cx->curl, cx->cn, f, p, nv);
    for (int c = 0; c < 3; c++) vel[c] += ult_vfx_frd(f + 0x10 + 4 * c) * nv[c];
}

// The wave of the "FRND" field: sum of a_k sin(x / p_k) over its four octaves (+0x1C amplitudes, +0x2C periods; every package's are 4, 3, 2, 1.5 and
// 0.6, 0.42, 0.23, 0.15, which main 13.0.2 sub_97f00 has built in).
static inline float ult_vfx_frnd_wave(const uint8_t *f, float x)
{
    float s = 0.0F;
    for (int k = 0; k < 4; k++) {
        const float per = ult_vfx_frd(f + 0x2C + 4 * k);
        if (per != 0.0F) s += ult_vfx_frd(f + 0x1C + 4 * k) * sinf(x / per);
    }
    return s;
}

// The "FRND" field (claim ult.vfx.wave-field; main 13.0.2 sub_973e0), once a frame after the velocity step and before every other field: it moves the
// POSITION by amp x (W(b) - W(a)) per axis, W the wave above, a = (t + r x T) x 2 pi / T, b = a + 2 pi / T: each particle follows amp x W along its own
// phase (its random r per axis), one cycle every T = the int at +0x10 frames. t is the particle's age, or with byte 2 set the distance a unit speed
// covers under the drag in that time ((1 - drag^age) / (1 - drag)). Payload: byte 0 the 3-D kind (3 emitters in the game: not done), byte 1 the octaves
// from the payload instead of the built-in ones (no emitter), +0x4 amp xyz (animated when the word at +0x3C is set: 2 emitters, the static value used).
static inline void ult_vfx_field_frnd(const uint8_t *f, float pos[3], const UltVfxFieldCtx *cx)
{
    int32_t T;
    memcpy(&T, f + 0x10, 4);
    if (!cx || f[0] || T <= 0) return;
    float t = cx->age;
    if (f[2] && cx->drag > 0.0F && cx->drag != 1.0F) t = (1.0F - powf(cx->drag, t)) / (1.0F - cx->drag);
    const float w = 6.2831853F / (float)T;
    for (int c = 0; c < 3; c++) {
        const float a = (t + cx->rnd[c] * (float)T) * w;
        pos[c] += ult_vfx_frd(f + 4 + 4 * c) * (ult_vfx_frnd_wave(f, a + w) - ult_vfx_frnd_wave(f, a));
    }
}

// PB-W-UFX-RENDER (claim ult.vfx.collision-field): the collision section FCOL (20 bytes: word 0 its kind, 1 the plane's height on the emitter's y, 2 the bounce,
// 3 the bounces allowed (-1 any), 4 the friction), read by the public field table of the format, not traced: a particle that has gone below the plane is put
// back on it, its fall turned up x the bounce and its run along the plane x the friction. Six sections: Mega Man's Spark Shock (ROCKMAN_SPARKSHOCK
// Ball2 / Spark, -12.5, 0.8), three Final Smash stones and a can. Kind 1 (Sora's stones: perhaps the world's plane) and a bounce count are not told apart.
static inline void ult_vfx_field_fcol(const uint8_t *f, float pos[3], float vel[3])
{
    float y, b, fr;
    memcpy(&y, f + 4, 4), memcpy(&b, f + 8, 4), memcpy(&fr, f + 16, 4);
    if (!(y > -1.0e6F && y < 1.0e6F) || pos[1] >= y) return;
    pos[1] = y;
    if (vel[1] < 0.0F) vel[1] = -vel[1] * (b >= 0.0F && b <= 10.0F ? b : 1.0F);
    if (fr >= 0.0F && fr <= 1.0F) vel[0] *= fr, vel[2] *= fr;
}

static inline void ult_vfx_fields(const uint8_t *const *fld, float pos[3], float vel[3], uint32_t frame, float (*r01)(void *), void *ru,
                                  const UltVfxFieldCtx *cx)
{
    const uint8_t *f;
    float v[4];
    if ((f = fld[ULT_EA_FCOL]) != NULL) ult_vfx_field_fcol(f, pos, vel);
    if ((f = fld[ULT_EA_FRND]) != NULL) ult_vfx_field_frnd(f, pos, cx);
    if ((f = fld[ULT_EA_FSPN]) != NULL) {
        uint32_t ax;
        memcpy(v, f, 4), memcpy(&ax, f + 4, 4), memcpy(v + 1, f + 8, 4);
        const int a = ax == 0 ? 1 : ax == 1 ? 2 : 0, b = ax == 0 ? 2 : ax == 1 ? 0 : 1;   // (y: z' = z cos + x sin, x' = x cos - z sin)
        const float c = cosf(v[0]), s = sinf(v[0]), pa = pos[a] * c + pos[b] * s, pb = pos[b] * c - pos[a] * s;
        pos[a] = pa, pos[b] = pb;
        const float l = sqrtf(pa * pa + pb * pb);
        if (v[1] != 0.0F && l > 1e-6F) pos[a] += pa / l * v[1], pos[b] += pb / l * v[1];
    }
    if ((f = fld[ULT_EA_FMAG]) != NULL) {
        memcpy(v, f + 4, 16);
        for (int c = 0; c < 3; c++)
            if (f[1 + c]) vel[c] += (v[1 + c] - pos[c] - vel[c]) * v[0];
    }
    if ((f = fld[ULT_EA_FCOV]) != NULL) {
        memcpy(v, f + 4, 16);
        for (int c = 0; c < 3; c++) pos[c] += ((f[0] ? 0.0F : v[c]) - pos[c]) * v[3];
    }
    if ((f = fld[ULT_EA_FCLN]) != NULL) ult_vfx_field_fcln(f, pos, vel, cx);
    if ((f = fld[ULT_EA_FPAD]) != NULL) {
        memcpy(v, f, 12);
        for (int c = 0; c < 3; c++) pos[c] += v[c];
    }
    if ((f = fld[ULT_EA_FRN1]) != NULL) {
        uint32_t blank;
        memcpy(v, f, 12), memcpy(&blank, f + 12, 4);
        if (blank < 1 || blank > 100000u) blank = 1;
        if (frame % blank == 0)
            for (int c = 0; c < 3; c++) vel[c] += (r01(ru) - 0.5F) * v[c];
    }
}

// PB-U-PTCL2 (claim ult.vfx.weapon-frame): a weapon's request has the frame a fighter's "top" request has, the facing's turn: z along the facing, x across
// (SYS_DOWN_SMOKE asked by Thunder Jolt flying left: the game's set matrix axes (0, 0, 1) (0, 1, 0) (-1, 0, 0)). ax[c]: the world direction of the frame's axis c.
static inline void ult_vfx_weapon_frame(float fx, float ax[3][3])
{
    memset(ax, 0, sizeof(float) * 9);
    ax[0][2] = -fx, ax[1][1] = 1.0F, ax[2][0] = fx;
}

// PB-U-PTCL2 (claim ult.vfx.weapon-stretch): the scale two weapons give their own effect along one axis as they leave, from the set block's scale words:
// Fox's blaster bolt along z, 0.6225 a tick in play up to 3 (0.62, 1.25, 1.87, 2.49, 3.00, 3.00 ...), the set twice that behind the bolt;
// Thunder's bolt along y, the distance from its "end" joint (8 over the place it was made at, 40 over the bolt at most) / 40 (0.2, 0.3 ... 1.0).
static inline float ult_vfx_bolt_stretch(uint32_t ticks_in_play)
{
    const float k = 0.6225F * (float)ticks_in_play;
    return k < 3.0F ? k : 3.0F;
}
// PB-U-PTCL3 (claim ult.vfx.weapon-stretch): Falco's bolt by the same rule at its own speed: 0.4089 a tick up to 3 (the game's set block: 0.410, 0.819, 1.228,
// 1.637, 2.045, 2.454, 2.863, 3.000), the set 3.5 x that behind the bolt (its translation minus the bolt's traced place: 1.43, 2.86 ... 10.02, 10.5, 10.5).
// Both rates are the bolt's speed x 0.0889 (Fox 7 a tick, Falco 4.6). `back`: how far behind the bolt the set stands, per unit of the scale.
static inline float ult_vfx_bolt_stretch_falco(uint32_t ticks_in_play, float *back)
{
    const float k = 0.40886F * (float)ticks_in_play;
    *back = 3.5F;
    return k < 3.0F ? k : 3.0F;
}
static inline float ult_vfx_thunder_stretch(float made_y, float y)
{
    const float up = made_y + 8.0F - y;
    return up < 0.0F ? 0.0F : up < 40.0F ? up / 40.0F : 1.0F;
}

// PB-U-PTCL2 (claim ult.vfx.hitstop-rate): the step of a fighter's own effects' clocks on a frame of its hit stop (the game's set block words 10 / 11).
static inline float ult_vfx_hitstop_rate(void) { return 1.0F / 44.0F; }

// PB-U-PTCL2 (claim ult.vfx.fade-out): what an emitter does once its effect is told to end, `n` frames ago (n >= 0). Record 0x754: its emission stops;
// 0x755: its alpha falls to nothing over 0x768 frames and the emitter goes; with 0x755 and not 0x754 it keeps emitting while it fades. From
// PIKACHU_ROCKET_HOLD2 after the status change (the draws' set block word 12): flash1 and impactring1 (0x754 clear, 0x755 set, 0x768 = 6) 0.833, 0.667 ..
// 0.167 over five more frames, a particle still made on the second; flare1_add2 (0x768 = 13) 0.923 .. 0.077 over twelve, made on the fifth and the
// twelfth. An emitter with neither flag stops emitting and its particles run out (as before: not traced).
// Returns the alpha factor (0: gone); *emits: whether it still emits.
static inline float ult_vfx_fade_out(const uint8_t *d, float n, bool *emits)
{
    uint32_t ft;
    memcpy(&ft, d + 0x768, 4);
    *emits = false;
    if (!d[0x755]) return 1.0F;
    if (ft < 1 || ft > 100000u || n >= (float)ft) return 0.0F;
    *emits = !d[0x754];
    return 1.0F - n / (float)ft;
}

static inline bool ult_vfx_emitter_anim(const uint8_t *ea, float t, float out[3])
{
    if (!ea || !ea[0]) return false;
    uint32_t n = ult_vfx_rec32(ea, 4);
    if (n < 1 || n > 64) return false;
    float kv[2][4];
    memcpy(kv[0], ea + 12, 16), memcpy(kv[1], ea + 12 + 16 * (n - 1), 16);
    if (ea[1] && kv[1][3] > 0.0F && t > kv[1][3]) t -= kv[1][3] * (float)(int)(t / kv[1][3]);
    if (n == 1 || t <= kv[0][3]) return memcpy(out, kv[0], 12), true;
    if (t >= kv[1][3]) return memcpy(out, kv[1], 12), true;
    for (uint32_t i = 1; i < n; i++) {
        float a[4], b[4];
        memcpy(a, ea + 12 + 16 * (i - 1), 16), memcpy(b, ea + 12 + 16 * i, 16);
        if (t <= b[3]) {
            const float f = b[3] > a[3] ? (t - a[3]) / (b[3] - a[3]) : 1.0F;
            for (int c = 0; c < 3; c++) out[c] = a[c] + (b[c] - a[c]) * f;
            return true;
        }
    }
    return memcpy(out, kv[1], 12), true;
}


// PB-U-DRAWDIFF: the draw state and the camera offset of an emitter record (the game's draws against the records: docs/porting/ult-effects/drawdiff.md).
// 0x899: the depth test (LEQUAL; no effect draw writes depth). 0x89F: face culling, 0 none, 1 the back faces, 2 the front faces (claim ult.vfx.record-state).
// 0xD8: the geometry's offset toward the camera along the eye ray, in world units whatever the request size (claim ult.vfx.camera-offset).
static inline bool ult_vfx_rec_ztest(const unsigned char *d) { return d[0x899] != 0; }
// PB-U-ALPHA (claim ult.vfx.refraction-emitter): the record's word 0x910 = 1 is a frame-buffer refraction (0 the plain combine, 2 sampler 0 warping sampler 1). The
// game's program draws the scene behind it, its lookup moved by the texture's alpha, x colour 0 x the vertex colour, at alpha 0 x the vertex alpha: a ripple of the
// scene, not the texture (Luigi's Cyclone tornado1_f_rif, program 076aa126). All 125 such emitters over 60 packages are named for it (_rif, refraction,
// distortion, indirect, blur, raster). Drawn as a texture they were milky sheets; not drawn now (the ripple is not done).
// PB-U-ALPHA (claim ult.vfx.sprite-erode): the soft edge of an eroding sprite, in the second sampler's alpha (the program's fragment constant buffer 13 word 0: 0.1 on the logged draws).
#define ULT_ERODE_EDGE 0.1F
static inline bool ult_vfx_rec_refraction(const unsigned char *d)
{
    unsigned int w;
    memcpy(&w, d + 0x910, 4);
    return w == 1u;
}
// PB-W-UFX-RENDER (claim ult.vfx.refraction-draw): how a refraction emitter (0x910 = 1) moves its lookup of the scene. Read from the game's fragment programs
// (076aa126 Luigi's Cyclone tornado1_f_rif, 8eacd2f3 / cf310ebf Meta Knight's Dimensional Cape lineL2 / lineL1, with their draws): the warp vector comes from
// sampler 0, (a, a) when byte 0x900 is 1 (`alpha`), else (2 r - 1, 2 g - 1) x a; it is scaled by (0x100, 0x104) x the curve at 0x680 (its key count 0x74, on
// the particle's age over its life; the vertex program's out 4.y) and is an offset in clip space: x 25 / w (the view depth: a world-sized ripple) when byte
// 0x901 is 1 (`depth`), as it is (a screen-sized one) when 0. The lookup is then (clip + offset) / w, half that in texture units. The colour is the scene
// there x colour 0 x the vertex colour x 2 x the gain (about the scene itself), the alpha alpha 0 x the vertex alpha x the program's masks (other samplers).
typedef struct UltVfxRefract {
    bool alpha, depth;
    float k[2];
} UltVfxRefract;
static inline bool ult_vfx_rec_refract(const unsigned char *d, UltVfxRefract *o)
{
    o->alpha = d[0x900] == 1, o->depth = d[0x901] == 1;
    memcpy(&o->k[0], d + 0x100, 4), memcpy(&o->k[1], d + 0x104, 4);
    for (int c = 0; c < 2; c++)
        if (!(o->k[c] > -100.0F && o->k[c] < 100.0F)) o->k[c] = 0.0F;
    unsigned int w;
    memcpy(&w, d + 0x910, 4);
    return w == 1u;
}
// The lookup's move in texture units (x of the target's width, y of its height) for a warp vector of 1: curve the 0x680 curve's value, depth the view depth.
static inline void ult_vfx_refract_uv(const UltVfxRefract *r, float curve, float depth, float out[2])
{
    const float s = 0.5F * curve * (r->depth ? 25.0F / (depth > 1.0F ? depth : 1.0F) : 1.0F);
    out[0] = r->k[0] * s, out[1] = r->k[1] * s;
}
static inline int ult_vfx_rec_cull(const unsigned char *d) { return d[0x89F] == 1 ? 1 : d[0x89F] == 2 ? 2 : 0; }
static inline float ult_vfx_rec_camera_offset(const unsigned char *d)
{
    float f;
    memcpy(&f, d + 0xD8, 4);
    return f;
}
// R5-U-LOOKS2 (claim ult.vfx.camera-offset-depth): with the record's offset type 0x8AC = 0 the camera offset is a depth offset only. The effect vertex
// programs add it to the view-space z that gives gl_Position.z alone; x, y and w come from the point as it was, so on screen it stays where it is, its
// size unchanged (the other branch, the runtime's word 0x50 bit 30, moves the point toward the eye in the world). Drawn by moving each point along its
// own eye ray (the same pixels, a nearer depth). Type 0 is 568 of ef_common's 760 offset emitters; 1 and 2 keep the world move (not checked).
static inline int ult_vfx_rec_camera_offset_depth_only(const unsigned char *d) { return d[0x8AC] == 0; }
// The scale about the eye that brings a point `dist` from the eye `off` units nearer along its ray (the depth-only offset of a whole sprite or model)
static inline float ult_vfx_camera_offset_keep_size(float dist, float off)
{
    return dist > 1e-3F && dist - off > 1e-3F ? (dist - off) / dist : 1.0F;
}

// PB-U-DRAWDIFF (claim ult.vfx.velocity-stretch): a sprite corner `p` of a particle at `c` under the stretch vector `sv` (the record's 0x5F0 x the particle's
// last step in the world): moved along sv by the cosine of the angle between sv and the corner's direction from the particle. A corner at right angles to
// the step stays; a square's corners with the step along a side move 0.7071 of it each way, so the side grows by 1.4142 x |sv| whatever the quad's size.
static inline void ult_vfx_velocity_stretch(float p[3], const float c[3], const float sv[3])
{
    const float d[3] = { p[0] - c[0], p[1] - c[1], p[2] - c[2] };
    const float dl = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], sl = sv[0] * sv[0] + sv[1] * sv[1] + sv[2] * sv[2];
    if (!(dl > 0.0F) || !(sl > 0.0F)) return;
    float il = dl * sl, x = il, h = 0.5F * il;   // 1 / sqrt(dl x sl) without libm (presentation, but the header is shared with the tests)
    {
        uint32_t u;
        memcpy(&u, &x, 4);
        u = 0x5F3759DFu - (u >> 1);
        memcpy(&x, &u, 4);
        for (int k = 0; k < 3; k++) x = x * (1.5F - h * x * x);
    }
    const float cs = (d[0] * sv[0] + d[1] * sv[1] + d[2] * sv[2]) * x;
    p[0] += sv[0] * cs, p[1] += sv[1] * cs, p[2] += sv[2] * cs;
}

// PB-U-DRAWDIFF (claim ult.vfx.particle-follow): record 0x753, how a particle follows its emitter: 0 it moves and turns with it, 1 it keeps the emitter's
// frame of the tick it was made on (the game's draws carry that matrix per particle: 33 of 33 such emitters against 0 of 44 with 0), 2 it moves with the
// emitter but keeps the turn and scale of its birth (PB-W-UFX-SOFT, claim ult.vfx.particle-follow-pos). True for 1 and 2: the birth frame is needed.
static inline bool ult_vfx_rec_particle_stays(const unsigned char *d) { return d[0x753] == 1 || d[0x753] == 2; }
// PB-W-UFX-SOFT (claim ult.vfx.soft-particle): a soft particle. Record byte 0x994 = 2 selects the game's fragment soft fade, alpha x
// clamp((the scene's view depth - the fragment's) / record 0x5F4) (fragment programs f05b29bf, bcced8f8: c9 word 381); 0x5F4 alone is not it (the
// knockdown and landing smoke carry 3.0 with 0x994 = 0 and are drawn by programs that read no depth). The width in world units, 0 = none.
static inline float ult_vfx_rec_soft(const unsigned char *d)
{
    float f;
    memcpy(&f, d + 0x5F4, 4);
    return d[0x994] == 2 && f > 0.0F ? f : 0.0F;
}

// PB-W-UFX-SOFT2 (claim ult.vfx.stage-box-fade): the stage box fade. An emitter whose custom shader (record word 0x924 = 4) has switch bit 0x20 of word
// 0x928 is drawn by a program that hides it inside the stage's effect box and fades it in over CSDP word 12 units outside (programs 8247c8c9 and five
// more: alpha x clamp(max over the axes of (|p - centre| - half) / w12)): the knockdown, landing, shield and bound smokes, Ike's eruption ... The width
// (CSDP word 12; `csdp` the section's floats, NULL none), 0 = no fade.
static inline float ult_vfx_rec_box_fade(const unsigned char *d, const unsigned char *csdp)
{
    unsigned int s, f;
    float w;
    memcpy(&s, d + 0x924, 4);
    memcpy(&f, d + 0x928, 4);
    if (s != 4 || !(f & 0x20) || !csdp) return 0.0F;
    memcpy(&w, csdp + 12 * 4, 4);
    return w > 0.0F ? w : 0.0F;
}

// Type 2 alone: the particle's place takes the emitter's place of now, its axes those of its birth.
static inline bool ult_vfx_rec_particle_follows_pos(const unsigned char *d) { return d[0x753] == 2; }

// PB-U-LAUNCHFX2 (claim ult.vfx.emit-distance): an emission by distance. Record byte 0x7F2 set (36 of ef_common's 1348 emitters: the flight smoke and aura,
// the burning flight's fire, steam, the status-up sparkles ...): the emitter emits as it travels, not on a clock. Each frame's travel of its place (effect
// units) is clamped to [0x828, 0x82C]; one emission each time the clamped total since its first frame passes a multiple of 0x824, at that point of the
// frame's path between its previous place and its new one; at most 0x834 particles a frame. The clock fields (0x808 interval) do not apply.
// SYS_FLYROLL_AURA's ring (unit 22, at most 5 a frame) shows 4 .. 5 frames after the request in the game, round where the fighter then was, and stays there.
typedef struct UltVfxEmitDist {
    float unit, lo, hi;
    unsigned max;   // particles a frame
} UltVfxEmitDist;
static inline bool ult_vfx_rec_emit_distance(const unsigned char *d, UltVfxEmitDist *o)
{
    if (!d[0x7F2]) return false;
    float f[3];
    memcpy(f, d + 0x824, sizeof f);
    unsigned mx;
    memcpy(&mx, d + 0x834, sizeof mx);
    if (!(f[0] > 0.0F)) return false;
    o->unit = f[0], o->lo = f[1] > 0.0F ? f[1] : 0.0F, o->hi = f[2] > o->lo ? f[2] : o->lo;
    o->max = mx ? mx : 64u;
    return true;
}

// PB-U-LAUNCHFX2 (claim ult.vfx.emitter-velocity): record 0x990, the share of the emitter's own velocity (at its emission) a particle takes, after the velocity
// fields of the VFXB layout (all-direction 0x964, directed 0x968 / 0x96C, cone 0x978, xz spread 0x97C, spread 0x980, speed spread 0x98C). The flight smoke
// has -0.05 / -0.13 and the aura's ring -0.3, its trails -0.2: they drift back along the flight, and the smoke's velocity stretch (0x5F0, 5 .. 15) draws
// each puff as a streak at speed (the game's smooth trail at 118 %, puffs at 68 %).
static inline float ult_vfx_rec_velocity_inherit(const unsigned char *d)
{
    float v;
    memcpy(&v, d + 0x990, sizeof v);
    return v == v && v > -10.0F && v < 10.0F ? v : 0.0F;
}

// One frame's travel as the emission by distance counts it (clamped to the record's range).
static inline float ult_vfx_emit_distance_step(const UltVfxEmitDist *e, float travel)
{
    return travel < e->lo ? e->lo : travel > e->hi ? e->hi : travel;
}

// PB-U-PTCL3 (claim ult.vfx.track-loop): a particle track can loop. Flags 0x8D8 + k (k: 0 colour 0, 1 alpha 0, 2 colour 1, 3 alpha 1, 4 size), a random phase with
// 0x8DD + k, the period in frames at 0x8E4 + 4 k. A looping track runs on (age mod period) / period, whatever the particle's life: PIKACHU_CHEEK's cheek1 never dies
// (0x8A8) and cycles its colour 0 and alpha 0 keys every 5 frames in the game's draws (the vertex program's colour output per clock: green 0.627, 0.627, 0.349, 0.105,
// 0.112 and alpha 1, 1, 1, 1, 0.111, then again). `t` is the track's time without a loop (age / floor(life)), `r` a random in 0 .. 1 of the particle.
static inline float ult_vfx_track_time(const unsigned char *d, unsigned k, float age, float t, float r)
{
    if (k > 4 || !d[0x8D8 + k]) return t;
    const uint32_t per = ult_vfx_rec32(d, 0x8E4 + 4 * k);
    if (per < 1 || per > 100000u) return t;
    const float a = age + (d[0x8DD + k] ? r * (float)per : 0.0F);
    return (a - floorf(a / (float)per) * (float)per) / (float)per;
}

// PB-U-PTCL3 (claim ult.vfx.velocity-model): the axes of a particle whose facing kind is 5: y along its velocity `v` (world), x = y cross the direction to the
// camera `toc`, z = x cross y. A particle at rest, or one flying straight at the camera, takes the camera's right `cr` / up `cu`.
static inline void ult_vfx_velocity_axes(const float v[3], const float toc[3], const float cr[3], const float cu[3], float ax[3][3])
{
    float y[3] = { v[0], v[1], v[2] };
    const float vl = sqrtf(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
    if (vl < 1e-12F) memcpy(y, cu, sizeof y);
    else y[0] /= vl, y[1] /= vl, y[2] /= vl;
    float x[3] = { y[1] * toc[2] - y[2] * toc[1], y[2] * toc[0] - y[0] * toc[2], y[0] * toc[1] - y[1] * toc[0] };
    const float xl = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    if (xl < 1e-9F) memcpy(x, cr, sizeof x);
    else x[0] /= xl, x[1] /= xl, x[2] /= xl;
    memcpy(ax[0], x, sizeof x), memcpy(ax[1], y, sizeof y);
    ax[2][0] = x[1] * y[2] - x[2] * y[1], ax[2][1] = x[2] * y[0] - x[0] * y[2], ax[2][2] = x[0] * y[1] - x[1] * y[0];
}

// PB-U-PTCL3 (claim ult.vfx.stripe-kinds): the emitter plug-in sections. EP01 joins the emitter's live particles into one ribbon (newest first), EP02 / EP03 draw
// one ribbon per particle through its own last places; EP04 is not a ribbon (its particles wrap inside a box: drawn as ordinary particles).
enum { ULT_STRIPE_NONE = 0, ULT_STRIPE_JOIN = 1, ULT_STRIPE_HIST2 = 2, ULT_STRIPE_HIST = 3 };

// The points a history ribbon (EP03) holds for a particle of true age `age` (frames since it was made) and floor(life) `life`, with `hist` places kept: one a
// frame while it lives, at most `hist`; once it is dead its head stays and the oldest point goes each frame (EDGE_FIRE1_BULLET fireline1, life 16, 20 kept:
// 4 points at age 3, 11 at 10, 14 at 17, 13 at 18, 7 at 24, 6 at 25). 0: nothing left.
static inline uint32_t ult_vfx_stripe_points(float age, float life, uint32_t hist)
{
    if (age < 0.0F || life < 1.0F || hist < 2) return 0;
    const float top = life < (float)hist ? life : (float)hist;
    const float n = age < life ? (age + 1.0F < top ? age + 1.0F : top) : top - (age - (life - 1.0F));
    return n >= 1.0F ? (uint32_t)n : 0u;
}

// A ribbon's centre line between its points (claim ult.vfx.stripe-spline): `div` more points on each span, on the Hermite curve whose tangent at a point is half
// the step between its neighbours (the one step at an end): PALUTENA_WAND_LIGHT4 trace1_2 (5 divisions) from (-32.31, 4.985) to (-31.18, 4.868) with the next
// point at (-26.11, 2.042) passes (-32.17, 4.997), (-31.99, 5.096), (-31.60, 5.044). p: n points; out: (n - 1) * (div + 1) + 1 points; returns that count.
static inline uint32_t ult_vfx_stripe_spline(const float (*p)[3], uint32_t n, uint32_t div, float (*out)[3], uint32_t max)
{
    if (n < 2) return 0;
    uint32_t m = 0;
    for (uint32_t i = 0; i + 1 < n; i++) {
        float m0[3], m1[3];
        for (int c = 0; c < 3; c++) {
            m0[c] = i == 0 ? p[1][c] - p[0][c] : 0.5F * (p[i + 1][c] - p[i - 1][c]);
            m1[c] = i + 2 >= n ? p[i + 1][c] - p[i][c] : 0.5F * (p[i + 2][c] - p[i][c]);
        }
        for (uint32_t s = 0; s <= div; s++) {
            if (m >= max) return m;
            const float t = (float)s / (float)(div + 1u), t2 = t * t, t3 = t2 * t;
            const float h00 = 2.0F * t3 - 3.0F * t2 + 1.0F, h10 = t3 - 2.0F * t2 + t, h01 = -2.0F * t3 + 3.0F * t2, h11 = t3 - t2;
            for (int c = 0; c < 3; c++) out[m][c] = h00 * p[i][c] + h10 * m0[c] + h01 * p[i + 1][c] + h11 * m1[c];
            m++;
        }
    }
    if (m < max) memcpy(out[m], p[n - 1], sizeof(float) * 3), m++;
    return m;
}

// PB-W-UFX-RENDER (claim ult.vfx.child-inherit): what a child emitter's particles take from the parent particle they are made on, the record's inherit block
// (the VFXB layout's order): bytes 0x7D8 velocity, 0x7D9 scale, 0x7DA rotation, 0x7DB colour scale, 0x7DC / 0x7DD colour 0 / 1, 0x7DE / 0x7DF alpha 0 / 1,
// 0x7E0 draw path, 0x7E1 drawn before the parent, 0x7E2 / 0x7E3 the alphas every frame, 0x7E4 the parent's own particles; 0x7E8 the velocity's share, 0x7EC
// the scale's. Of 219 children: draw path 172, 0x7E4 90, rotation 63, alphas 55 / 56, before 45, scale 31, colours 25 / 26, velocity 13 (SYS_HIT_ICE's
// flash2 at 0.8: its sparkle drifts on with the fragment it was made on, about 0.25 units a frame in the game's draws, where ours stood still).
typedef struct UltVfxInherit {
    unsigned char vel, scale, rot, cscale, c0, c1, a0, a1;
    float vrate, srate;
} UltVfxInherit;
static inline bool ult_vfx_rec_inherit(const unsigned char *d, UltVfxInherit *o)
{
    o->vel = d[0x7D8], o->scale = d[0x7D9], o->rot = d[0x7DA], o->cscale = d[0x7DB];
    o->c0 = d[0x7DC], o->c1 = d[0x7DD], o->a0 = d[0x7DE], o->a1 = d[0x7DF];
    memcpy(&o->vrate, d + 0x7E8, 4), memcpy(&o->srate, d + 0x7EC, 4);
    if (!(o->vrate > -10.0F && o->vrate < 10.0F)) o->vrate = 0.0F;
    if (!(o->srate > 0.0F && o->srate < 100.0F)) o->srate = 1.0F;
    return o->vel || o->rot || o->c0 || o->c1 || o->a0 || o->a1;
}

#endif
