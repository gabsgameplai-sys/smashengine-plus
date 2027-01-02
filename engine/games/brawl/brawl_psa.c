// brawl_psa.c — Brawl's script runtime: the SOP_GAME ops of action and subaction scripts,
// requirements, IC-Basic values, work variables, the interrupt terms and the transition check.
//
// Requirements (ref: soGeneralTermDisideModuleImpl::checkEstablishSub, ftGeneralTermDisideModuleImpl
// ::checkEstablishSub), IC-Basic values (ref: ftValueAccesser::getVariableFloatCore/IntCore,
// getConstant*Core) and transitions (ref: soStatusModuleImpl::checkTransition,
// soTransitionModuleImpl::checkEstablish) are implemented for what the movement statuses' scripts
// use; anything else reports once (sim_warn_once) and reads as false / 0.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_cliff.h"
#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_fxevent.h"
#include "brawl_fighters.h"
#include "brawl_hit.h"
#include "brawl_kcopy.h"
#include "brawl_kirby_copy.h"
#include "brawl_uniq.h"
#include "sm_param.h"
#include "brawl_math.h"
#include "brawl_script.h"
#include "brawl_wall.h"
#include "brawl_status.h"
#include "brawl_tread.h"
#include "sm_devenv.h"

// --- script args ----------------------------------------------------------------------------------
// A SOP_GAME op's args: [0] the raw event, [1] branch target, then (type, value) pairs.
typedef struct Pair { u32 type, value; } Pair;

static f32 as_scalar(u32 v) { return (f32)(s32)v / 60000.0F; }

// --- work variables (ref: soWorkManageModuleImpl) ----------------------------------------------------
// PSA variable word: mem << 28 (0 IC, 1 LA, 2 RA), type << 24 (0 basic, 1 float, 2 bit), index.

static bool warn_var(World *w, u32 var)
{
    if (sim_warn_once(w, BRAWL_WARN_VAR | (var >> 8 & 0xFFFFFF)))
        fprintf(stderr, "brawl: variable %08X out of range\n", var);
    return false;
}

// Project+Ex's "Bit Variables Beyond 255 and Negative Offset Variables" hook decodes every work index as a
// 23-bit sign-magnitude number: bit 23 is the sign, the low 23 bits the magnitude. Bit variables keep the
// sign on the word index only; the bit within the word is the raw low five bits (so negative bit offsets
// are sign | (word_magnitude << 5) | bit). The work module indexes its arrays unchecked, and our LA block
// is flat (brawl_game.h BRAWL_LA_BLOCK), so in-block accesses alias the adjacent work types/spare bytes.
static s32 work_index(u32 var)
{
    s32 mag = (s32)(var & 0x7FFFFFu);
    return (var & 0x800000u) ? -mag : mag;
}

static s32 work_bit_word(u32 var)
{
    s32 w = (s32)((var & 0x7FFFFFu) >> 5);
    return (var & 0x800000u) ? -w : w;
}

static bool la_read_u32(World *w, u32 var, const BrawlExt *x, s64 off, u32 *out)
{
    if (off < 0 || off > BRAWL_LA_BLOCK - 4) return warn_var(w, var);
    memcpy(out, x->la_mem + off, 4);
    return true;
}

static bool la_write_u32(World *w, u32 var, BrawlExt *x, s64 off, u32 v)
{
    if (off < 0 || off > BRAWL_LA_BLOCK - 4) { warn_var(w, var); return false; }
    memcpy(x->la_mem + off, &v, 4);
    return true;
}

s32 brawl_var_get_i(World *w, Entity *e, u32 var)
{
    BrawlExt *x = brawl_ext(e);
    u32 mem = var >> 28, type = (var >> 24) & 0xF, raw_idx = var & 0xFFFFFF;
    s32 idx = work_index(var);
    if (mem == 0) return type == 1 ? (s32)brawl_ic_basic_f(w, e, (s32)raw_idx) : brawl_ic_basic_i(w, e, (s32)raw_idx);
    if (type == 1) return (s32)brawl_var_get_f(w, e, var);
    if (mem == 1) {
        u32 v = 0;
        if (type == 2) {
            s64 off = (s64)BRAWL_LA_BIT_OFF + (s64)work_bit_word(var) * 4;
            if (!la_read_u32(w, var, x, off, &v)) return 0;
            return (s32)((v >> (var & 31)) & 1);
        }
        if (!la_read_u32(w, var, x, (s64)idx * 4, &v)) return 0;
        return (s32)v;
    }
    if (type == 2) {
        s32 word = work_bit_word(var);
        if (word < 0 || word >= (s32)SM_ARRAY_COUNT(x->ra_bit)) return warn_var(w, var);
        return (x->ra_bit[word] >> (var & 31)) & 1;
    }
    if (mem == 2 && idx >= 0 && idx < (s32)SM_ARRAY_COUNT(x->ra_int)) return x->ra_int[idx];
    return warn_var(w, var);
}

f32 brawl_var_get_f(World *w, Entity *e, u32 var)
{
    BrawlExt *x = brawl_ext(e);
    u32 mem = var >> 28, type = (var >> 24) & 0xF, raw_idx = var & 0xFFFFFF;
    s32 idx = work_index(var);
    // IC-Basic: the index says whether it is a float or an int, whatever the type bits
    if (mem == 0) return brawl_ic_basic_f(w, e, (s32)raw_idx);
    if (type != 1) return (f32)brawl_var_get_i(w, e, var);
    if (mem == 1) {
        u32 bits;
        f32 v;
        if (!la_read_u32(w, var, x, (s64)BRAWL_LA_FLOAT_OFF + (s64)idx * 4, &bits)) return 0.0F;
        memcpy(&v, &bits, 4);
        return v;
    }
    if (mem == 2 && idx >= 0 && idx < (s32)SM_ARRAY_COUNT(x->ra_float)) return x->ra_float[idx];
    return (f32)warn_var(w, var);
}

void brawl_var_set_i(World *w, Entity *e, u32 var, s32 v)
{
    BrawlExt *x = brawl_ext(e);
    u32 mem = var >> 28, type = (var >> 24) & 0xF;
    s32 idx = work_index(var);
    if (mem == 0) return;   // IC-Basic is read-only
    if (type == 1) { brawl_var_set_f(w, e, var, (f32)v); return; }
    if (mem == 1) {
        if (type == 2) {
            s64 off = (s64)BRAWL_LA_BIT_OFF + (s64)work_bit_word(var) * 4;
            u32 bits;
            if (!la_read_u32(w, var, x, off, &bits)) return;
            if (v) bits |= 1u << (var & 31);
            else bits &= ~(1u << (var & 31));
            la_write_u32(w, var, x, off, bits);
            return;
        }
        la_write_u32(w, var, x, (s64)idx * 4, (u32)v);
        return;
    }
    if (type == 2) {
        s32 word = work_bit_word(var);
        if (word < 0 || word >= (s32)SM_ARRAY_COUNT(x->ra_bit)) { warn_var(w, var); return; }
        if (v) x->ra_bit[word] |= 1u << (var & 31);
        else x->ra_bit[word] &= ~(1u << (var & 31));
        return;
    }
    if (mem == 2 && idx >= 0 && idx < (s32)SM_ARRAY_COUNT(x->ra_int)) x->ra_int[idx] = v;
    else warn_var(w, var);
}

void brawl_var_set_f(World *w, Entity *e, u32 var, f32 v)
{
    BrawlExt *x = brawl_ext(e);
    u32 mem = var >> 28, type = (var >> 24) & 0xF;
    s32 idx = work_index(var);
    if (mem == 0) return;
    if (type != 1) { brawl_var_set_i(w, e, var, (s32)v); return; }
    if (mem == 1) {
        u32 bits;
        memcpy(&bits, &v, 4);
        la_write_u32(w, var, x, (s64)BRAWL_LA_FLOAT_OFF + (s64)idx * 4, bits);
        return;
    }
    if (mem == 2 && idx >= 0 && idx < (s32)SM_ARRAY_COUNT(x->ra_float)) x->ra_float[idx] = v;
    else warn_var(w, var);
}

// --- IC-Basic values ----------------------------------------------------------------------------------

static bool warn_ic(World *w, s32 ic)
{
    if (sim_warn_once(w, BRAWL_WARN_IC | ((u32)ic & 0xFFFFFF))) fprintf(stderr, "brawl: IC-Basic %d not implemented\n", ic);
    return false;
}

static f32 lr(const Entity *e) { return (f32)e->posture.facing; }

// A copy ability's donor code running under Kirby's status reads its own 4000+k / 24000+k where Kirby's file holds them under other numbers (ref:
// ftKirbyCopyAbilityIdConverter::convertId, table 1; brawl_kcopy.h): the number Kirby's constants block has, `ic` itself outside a copy
static s32 kc_ic(const BrawlExt *x, s32 ic)
{
    if (!x->kb_ic) return ic;
    const BrawlKcopy *k = brawl_kcopy_for_kind(x->kb_ic - 1);
    s32 m = k ? brawl_kcopy_ic(k, ic) : ic;
    return m;
}

// ref: ftValueAccesser::getVariableFloatCore (1000..1036), getConstantFloatCore (3000+: the
// fighter's attribute floats; 3117+: the common parameters)
static f32 ic_basic_f_raw(World *w, Entity *e, s32 ic)
{
    const BrawlExt *x = brawl_cext(e);
    const BrawlPad *p = brawl_pad(e);
    switch (ic) {
    case 1000: {   // speed magnitude (sum of the energies)
        f32 sx = 0.0F, sy = 0.0F;
        for (int i = 0; i < BRAWL_KE_COUNT; i++)
            if (x->en_on >> i & 1) { sx += x->en[i].speed[0]; sy += x->en[i].speed[1]; }
        return sm_sqrtf(sx * sx + sy * sy);
    }
    case 1001: case 1002: {   // ftValueAccesser::getVariableFloatCore 1 / 2 (808548A4): the main energies' summed speed, x / y (Peach's float terms ask the y)
        f32 v = 0.0F;
        for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
            if (x->en_on >> i & 1) v += x->en[i].speed[ic == 1002 ? 1 : 0];
        return v;
    }
    case 23: case 28: {   // the speed's y (23) / x (28), the sum of the energies (BrawlRE Variables/Overview: "Vertical /
        // Horizontal Character Velocity", tier 4)
        f32 v = 0.0F;
        for (int i = 0; i < BRAWL_KE_COUNT; i++)
            if (x->en_on >> i & 1) v += x->en[i].speed[ic == 23 ? 1 : 0];
        return v;
    }
    case 1010: return p->stick[0];
    case 1011: return p->stick[0] * lr(e);
    case 1012: return p->stick[0] * -lr(e);
    case 1013: return sm_absf(p->stick[0]);
    case 1014: return -p->stick[0];
    case 1015: return p->stick[0] * x->ra_float[4];
    case 1016: return p->stick[0] * -x->ra_float[4];
    case 1018: return p->stick[1];
    case 1019: return sm_absf(p->stick[1]);
    case 1020: return -p->stick[1];
    case 1021:   // soControllerModuleImpl::getStickDir (0x807641F4): atan2(y, |x|), radians
        return BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(p->stick[1], sm_absf(p->stick[0])));
    case 1022: return p->prev[0];
    case 1023: return p->prev[0] * lr(e);
    case 1024: return p->prev[0] * -lr(e);
    case 1025: return sm_absf(p->prev[0]);
    case 1026: return p->prev[1];
    case 1027: return sm_absf(p->prev[1]);
    case 1028: return -p->prev[1];
    // ftValueAccesser::getVariableFloatCore case 32 (0x808548A4): read by Item_Get's script to take LightGet (standing) or LightWalkGet (moving): the walk's top speed
    // here (the probe's pickups at speeds 0.41 and 0.72 of a walk take LightGet; a run was not recorded taking one). Claim brawl.item.pickup-walk, unverified
    case 1032: return ic_basic_f_raw(w, e, 3003);   // (3003 = 1.45 for Fox: a pickup at his walk's 0.89 still takes LightGet, probe gyro_pkwalk; 3002 was 0.1, which sent every pickup that is not at rest to LightWalkGet)
    // ftValueAccesser::getVariableFloatCore case 33: the swing's rate, itemSwingData[item class][swing kind] (Fighter.pac's common data, 5 x 5 floats, all 1.0)
    case 1033: {
        s32 k, wk;
        u32 tr;
        s32 ic_ = brawl_item_held(w, e, &k, &wk, &tr) ? (k == 33 ? 1 : k == 31 ? 2 : k == 58 ? 3 : k == 46 ? 4 : 0) : 0;
        s32 st = x->status, sc = st == 0x9E ? 0 : st == 0x9F ? 1 : st == 0xA0 || st == 0xA1 ? 2 : st == 0xA2 ? 3 : 4;
        return brawl_item_swing_rate(w, ic_, sc);
    }
    // ftValueAccesser::getVariableFloatCore case 34: the footstool jump's speed after LA-Basic 5 footstools, which the CHK_AIR_TREAD_JUMP terms
    // ask to be at least IC 3227 (brawl_tread.c; claim brawl.tread.chain)
    case 1034: return brawl_tread_jump_speed_ic(w, e);
    case 1035: return x->frame;   // ref: ftValueAccesser::getVariableFloatCore (0x808548A4) case 35: Motion.getFrame (Bitten_Wario_Start's term into Bitten_Wario)
    case 1036: return x->rate;    // ... case 36: Motion.getRate
    case 1: return x->frame;   // the animation's frame as a float (Snake's SpecialS operation keeps it: Set Animation Frame IC-Basic 1)
    case 2: return e->fighter.percent;   // damage (soValueAccesser::getVariableFloatCore case 2: getDamage)
    case 39: return 1.0F;   // floor traction (Final Destination: normal)
    // soValueAccesser::getVariableFloatCore cases 22 / 27 / 29 (the main energies' summed speed's x, its size, and x against the facing: Sonic's
    // Spin Dash end loops while |x| is above IC 4036; claim brawl.sonic.speed-ic) and 25 / 26 (the stick's x along / against the facing)
    case 22: case 27: case 29: {
        f32 v = 0.0F;
        for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
            if (x->en_on >> i & 1) v += x->en[i].speed[0];
        return ic == 22 ? v : ic == 27 ? sm_absf(v) : -v * lr(e);
    }
    case 25: return p->stick[0] * lr(e);
    case 26: return p->stick[0] * -lr(e);
    case 24: return x->rate;   // Motion.getRate (soValueAccesser::getVariableFloatCore case 24: Mach Tornado's end test)
    // ftValueAccesser::getVariableFloatCore 3 / 4 (0x808548A4): Motion.getTransMoveSpeed, this frame's TransN move, forward (x lr) / up.
    // Dolphin Slash's landing term asks 1004 < 0 (it lands only while its animation descends); read as 0 before, a slash that met a
    // platform on its way down stood in the status for good (fuzzer frozen 276, claim brawl.psa.ic-trans-move)
    // ftValueAccesser::getVariableFloatCore 5..9 (0x808548A4): the damage energy's speed, its size (5), x (6), -x (7), y (8), -y (9);
    // the meteor cancel's terms ask 1008 < 0, the fly reflections 1006 / 1007 / 1008 against IC 3284
    case 1005: {
        const f32 *v = x->en[BRAWL_KE_DAMAGE].speed;
        f32 l2 = v[0] * v[0] + v[1] * v[1];
        return sm_absf(l2) > 1.1754944e-38F ? sm_sqrtf(l2) : 0.0F;
    }
    case 1006: return x->en[BRAWL_KE_DAMAGE].speed[0];
    case 1007: return -x->en[BRAWL_KE_DAMAGE].speed[0];
    case 1008: return x->en[BRAWL_KE_DAMAGE].speed[1];
    case 1009: return -x->en[BRAWL_KE_DAMAGE].speed[1];
    case 1003: return x->transn_delta.z * lr(e);
    case 1004: return x->transn_delta.y;
    default: break;
    }
    if (ic >= 3000 && ic < 3117) {
        const BrawlChar *c = brawl_char(w, e);
        s32 k = ic - 3000;
        for (s32 i = 0; i < x->nattr_ov; i++)
            if (x->attr_ov_idx[i] == k) return x->attr_ov_val[i];   // P+Ex 12 20..24: an edited attribute float
        f32 v = k < SM_ARRAY_COUNT(c->icf) ? c->icf[k] : 0.0F;
        return brawl_tune_active(w) ? brawl_tune_f(w, (u32)c->base.kind & 0xFFFF, ic, v) : v;   // (a lab-mode commit or pack value: brawl_tune.c)
    }
    if ((ic >= 3117 && ic < 3117 + 382) || (ic >= 2002 && ic < 2042)) return brawl_icf(w, ic);
    // the fighter's own constants (its specials' parameters; brawl_article.c)
    if (ic >= 4000 && ic < 4000 + (s32)SM_ARRAY_COUNT(((BrawlChar *)0)->spf)) {
        const BrawlChar *c = brawl_char(w, e);
        const s32 m = kc_ic(x, ic);   // (the slot read: Kirby's copy abilities hold the donor's constants under other numbers)
        const f32 v = c->spf[m - 4000];
        return brawl_tune_active(w) ? brawl_tune_f(w, (u32)c->base.kind & 0xFFFF, m, v) : v;
    }
    if (ic < 1000 || ic >= 20000) return (f32)brawl_ic_basic_i(w, e, ic);
    warn_ic(w, ic);
    return 0.0F;
}

// ref: ftValueAccesser::getVariableIntCore (21000..21029), soValueAccesser::getVariableIntCore
// (20000..), getConstantIntCore (23000+)
static s32 ic_basic_i_raw(World *w, Entity *e, s32 ic)
{
    const BrawlExt *x = brawl_cext(e);
    const BrawlPad *p = brawl_pad(e);
    switch (ic) {
    case 0: return (s32)x->frame;
    case 8: return e->posture.facing < 0 ? -1 : 1;   // the facing (LR; the taunt picks its L subaction by it): claim brawl.ic.lr
    case 20000: return x->motion;
    case 20001: return x->status;
    case 20003: return x->prev_status;
    case 20009: {   // held item kind (Link's bomb: 85)
        s32 k, wk;
        u32 tr;
        return brawl_item_held(w, e, &k, &wk, &tr) ? k : -1;
    }
    case 21000: return x->combo_count;   // ftComboModuleImpl::getCount (combo module slot 35, vtable +0x1C)
    case 21001: return p->flick[0];
    case 21002: return p->flick[1];
    case 21003: return p->flick_nr[0];
    case 21004: return p->flick_nr[1];
    case 21005: return p->flick_after[0];
    case 21006: return p->flick_after[1];
    case 21007: return p->flick_dir[0];
    case 21008: return p->flick_dir[1];
    // the x flick's frames when it went forward (21019) / back (21020), the after-count's when back (21021); 254
    // otherwise (ref: ftValueAccesser::getVariableIntCore 0x808552CC cases 19-21; Meta Knight's Fly arms the glide
    // with them; claim brawl.jump.multi)
    case 21019: return (p->flick_dir[0] > 0) == (e->posture.facing > 0) && p->flick_dir[0] != 0 ? p->flick[0] : 254;
    case 21020: return (p->flick_dir[0] < 0) == (e->posture.facing > 0) && p->flick_dir[0] != 0 ? p->flick[0] : 254;
    case 21021:
        return (p->flick_after_dir[0] < 0) == (e->posture.facing > 0) && p->flick_after_dir[0] != 0 ? p->flick_after[0] : 254;
    case 21026: {   // item wait kind (Link's bomb: 5)
        s32 k, wk;
        u32 tr;
        return brawl_item_held(w, e, &k, &wk, &tr) ? wk : 0;
    }
    // ref: ftValueAccesser::getVariableIntCore cases 22..25: the swing subactions of the held item's kind (a sword 4: Swing1 289, Swing3 290, Swing4 292, SwingDash 295;
    // 31: 300.., 33: 296.., 46: 314.., 58: 307..; any other kind the sword's); claim brawl.item.swing-subs
    case 21022: case 21023: case 21024: case 21025: {
        static const s16 kSwing[5][4] = { { 289, 290, 292, 295 }, { 300, 301, 303, 306 }, { 296, 297, 298, 299 }, { 314, 315, 317, 320 }, { 307, 308, 310, 313 } };
        s32 k, wk;
        u32 tr;
        s32 row = 0;
        if (brawl_item_held(w, e, &k, &wk, &tr)) row = k == 31 ? 1 : k == 33 ? 2 : k == 46 ? 3 : k == 58 ? 4 : 0;
        return kSwing[row][ic - 21022];
    }
    case 21027: return 0;
    default: break;
    }
    if (ic >= 21009 && ic <= 21018) {   // trigger counts of buttons 0..4: 21009+2k now, 21010+2k before
        // (21014, button slot 2's count before its last press, is read only by the meteor cancel's terms, against IC 23053: a press
        // that came too soon after the one before is refused; rule.meteor_cancel.lockout 0 reads it as long ago)
        if (ic == 21014 && brawl_rule_i(w, SM_P_RULE_METEOR_LOCKOUT, 1) == 0) return 254;
        s32 k = (ic - 21009) / 2;
        return (ic - 21009) % 2 ? p->count[k][0] : p->count[k][1];
    }
    if (ic == 23026) {
        // ref: ftStatusUniqProcessThrow::initStatus (0x808838D4) tests bit (throw - 114) of it: the
        // weight-independent throws; the game reads 0 for Marth where the attribute-order count
        // (claim brawl.ic.attr-order) lands on 0x294 (6). Attribute 0x2DC (brawllib_rs
        // weight_dependent_throw_flags) holds 0 for both fighters; claim brawl.ic.throw-flags.
        const BrawlChar *c = brawl_char(w, e);
        return c->throw_flags;
    }
    if (ic >= 23000 && ic < 23030) {
        const BrawlChar *c = brawl_char(w, e);
        s32 k = ic - 23000;
        s32 v = k < SM_ARRAY_COUNT(c->ici) ? c->ici[k] : 0;
        return brawl_tune_active(w) ? brawl_tune_i(w, (u32)c->base.kind & 0xFFFF, ic, v) : v;
    }
    if (ic >= 23180 && ic < 23194) return brawl_char(w, e)->icc[ic - 23180];
    if (ic >= 24000 && ic < 24000 + (s32)SM_ARRAY_COUNT(((BrawlChar *)0)->spi)) {
        const BrawlChar *c = brawl_char(w, e);
        const s32 m = kc_ic(x, ic);
        const s32 v = c->spi[m - 24000];
        return brawl_tune_active(w) ? brawl_tune_i(w, (u32)c->base.kind & 0xFFFF, m, v) : v;
    }
    if (ic >= 4000 && ic < 4000 + (s32)SM_ARRAY_COUNT(((BrawlChar *)0)->spf)) return (s32)brawl_ic_basic_f(w, e, ic);
    if ((ic >= 23030 && ic < 23030 + 141) || (ic >= 22001 && ic < 22006)) return brawl_ici(w, ic);
    if (ic >= 1000 && ic < 1100) return (s32)brawl_ic_basic_f(w, e, ic);
    if (ic >= 3000 && ic < 3500) return (s32)brawl_ic_basic_f(w, e, ic);
    warn_ic(w, ic);
    return 0;
}

// --- requirements --------------------------------------------------------------------------------------

static f32 pair_f(World *w, Entity *e, Pair p)
{
    switch (p.type) {
    case 1: return as_scalar(p.value);
    case 5: return brawl_var_get_f(w, e, p.value);
    case 3: return p.value ? 1.0F : 0.0F;
    default: return (f32)(s32)p.value;
    }
}

static s32 pair_i(World *w, Entity *e, Pair p)
{
    switch (p.type) {
    case 1: return (s32)as_scalar(p.value);
    case 5: return brawl_var_get_i(w, e, p.value);
    default: return (s32)p.value;
    }
}

static bool compare(f32 l, u32 method, f32 r)
{
    switch (method) {
    case 0: return l < r;
    case 1: return l <= r;
    case 2: return l == r;
    case 3: return l != r;
    case 4: return l >= r;
    default: return l > r;
    }
}

static bool req_eval(World *w, Entity *e, u32 id, const Pair *a, u32 n)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlPad *p = brawl_pad(e);
    switch (id) {
    case 0x00: return true;                              // character exists
    case 0x01: return x->motion_ended != 0;              // soMotionModuleImpl::isEnd
    case 0x02: return x->motion_looped != 0;             // isLooped
    case 0x03: return e->situation == SM_GROUND;
    case 0x04: return e->situation == SM_AIR;
    case 0x05: return e->situation == SM_LEDGE;
    // on a drop-through floor (soGroundModuleImpl::isPassableGround: the touched floor's drop-through flag); Guard's
    // term into Pass asks it (claim brawl.pass.guard)
    case 0x06: return e->situation == SM_GROUND && (e->coll.floor_flags & SM_SURF_PASS) != 0;
    case 0x07:                                          // compare: lhs, method, rhs
        if (n < 3) return false;
        return compare(pair_f(w, e, a[0]), a[1].value, pair_f(w, e, a[2]));
    case 0x08: return n >= 1 && brawl_var_get_i(w, e, a[0].value) != 0;
    case 0x2B: {   // Roll A Die (n): randi(n) == 0, one draw (soGeneralTermDisideModuleImpl::checkEstablishSub 0x80784...: the
                   // probe's call at +0x1e2c; Luigi's Green Missile misfires with n = IC 24001 = 8; claim brawl.luigi.misfire)
        s32 sides = n >= 1 ? pair_i(w, e, a[0]) : 0;
        return sides > 0 && (s32)rng_gameplay(w, entity_index(w, e), "die", (u32)sides) == 0;
    }
    case 0x2C: {                                         // the fighter has subaction n
        const BrawlChar *c = brawl_char(w, e);
        s32 sub = n >= 1 ? pair_i(w, e, a[0]) : -1;
        return sub >= 0 && (u32)sub < c->nsubs && c->subs[sub].clip != 0;
    }
    // Attack.isInflict (soCollisionAttackModuleImpl::m_isInflict, checkEstablishSub case 11): a hitbox of ours landed on the
    // last collision update; Luigi's Green Missile ends on it (SpecialS: Change Action Status 10147 -> SpecialSEnd)
    case 0x0B: return x->inflict != 0;
    case 0x3D: return x->inflict_status != 0;   // Attack.isInflictStatus: a hit has landed since this status began (Link's jab goes on to its second hit)
    // Is in Hitlag (soStopModuleImpl::isStop; 0x8078333C): the stop module's hit stop is active. The probe's hitlag hides a
    // Cape hit's and an article hit's stop (cape_hide / hl_hide: brawl_hit.c, brawl_article.c)
    case 0x14: return e->fighter.hitlag > 0 && !x->cape_hide && !x->hl_hide;
    // Change in Air/Ground State (soSituationModuleImpl::isSituationChanged; 0x80783B3C)
    case 0x1B: return x->sit_changed != 0;
    // Is in Water (soAreaModuleImpl::getEnviromentElementChecker + getWaterAreaId; 0x80784198): the engine has no water areas
    case 0x2A: return false;
    // Is Being Thrown by Someone (1)/(2) (soCaptureModuleImpl 0x80784860; soLinkModuleImpl::isModelConstraint 0x807848AC):
    // held or thrown by another fighter (the capture/link between the two)
    case 0x37: case 0x38: return x->captured_by >= 0;
    // an area instance exists (soAreaModuleImpl::isExistAreaInstance 0x807841C4): no area instances are modelled
    case 0x48: return false;
    // Project+Ex Custom Requirements v1.3 (hook 0x807854B0 on soGeneralTermDisideModuleImpl::checkEstablishSub, RSBE01.TXT):
    // SDI Input (4D), Any Shield Input (4E-4F), Any Taunt Input (50-51).
    case 0x4D: {   // SDI Input: not both sticks flicked these last 2 frames, and |stick| past IC 3173
        f32 k;
        if (p->flick_nr[0] >= 2 && p->flick_nr[1] >= 2) return false;
        k = brawl_ic_basic_f(w, e, 3173);
        return p->stick[0] * p->stick[0] + p->stick[1] * p->stick[1] >= k * k;
    }
    case 0x4E:     // Any Shield Input: shield pressed this frame, or LA-Basic 77 == 1
        return ((p->button & ~p->button_prev) & 0x8u) != 0 || x->la_int[77] == 1;
    case 0x4F:     // Any Shield Held: shield held, or LA-Basic 77 >= 1
        return (p->button & 0x8u) != 0 || x->la_int[77] >= 1;
    case 0x50:     // Any Taunt Press: a D-pad button (up/side/down) pressed this frame
        return ((p->button & ~p->button_prev) & 0x1C00u) != 0;
    case 0x51:     // Any Taunt Held: a D-pad button held
        return (p->button & 0x1C00u) != 0;
    case 0x60: {   // Thread is Null (Custom): Project+Ex hook 0x8078250C (requirement 60): true when no
                   // active Brawl thread has the id in the first argument (a non-Int argument reads true)
        if (n < 1 || a[0].type != 0) return true;
        u32 id = a[0].value;
        for (int i = 2; i < BRAWL_THREAD_OTHER; i++)
            if (x->thr_kind[i] && x->loop_id[i] == id) return false;
        return true;
    }
    case 0x09: return e->posture.facing > 0;
    case 0x0A: return e->posture.facing < 0;
    // Ground.isTouch(mask): the touch kinds by bit (soGroundModuleImpl::isTouch 0x80732324 -> grCollStatus::isTouch);
    // bit 3 (8) the floor, which Down's script asks before it falls (Change Action Fall unless 8); 1 the ceiling, 2 a wall
    // on the body's left, 4 one on its right (brawl_wall.c; claims brawl.req.touch, brawl.wall.touch)
    // Without arguments it is isTouch(255, 0): any contact of the body with the map (Sonic's Homing Attack ends on it, claim brawl.sonic.touch)
    case 0x0C:
        if (n == 0) return (e->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL)) != 0;
        return brawl_ground_touch(w, e, (u32)pair_i(w, e, a[0]));
    case 0x3E: return x->wall_attach != 0;   // Ground.isAttach (soGroundModuleImpl::isAttach 0x80734DD8): clinging to a wall
    case 0x2711: return brawl_wall_jump_term(w, e);    // the wall jump (ftGeneralTermDisideModuleImpl case 10001, brawl_wall.c)
    case 0x2712: return brawl_wall_cling_term(w, e);   // the wall cling (case 10002)
    // ftUtil::checkTread (checkEstablishSub case 10003, 0x8085E10C): the footstool's contact; a boolean argument picks the no-trigger mode
    // (brawl_tread.c; claim brawl.tread.check)
    case 0x2713: return brawl_tread_check(w, e, n >= 1 && a[0].type == 3 && a[0].value != 0);
    // Link.isLink(n) (soGeneralTermDisideModuleImpl::checkEstablishSub case 13): only the tread link (3) is kept: Tread_Jump's script jumps
    // once it is gone (claim brawl.tread.constraint)
    case 0x0D:
        if (n >= 1 && a[0].type == 0 && a[0].value == 3) return brawl_tread_linked(e);
        break;
    case 0x2715: return brawl_body_up(w, e);   // ftUtil::isBodyUp (checkEstablishSub case 10005; claim brawl.down.body-up)
    case 0x0F: return true;                              // always (jump table 0x80AE7DB0, case 0x80783120)
    // Controller.getClatterTime(idx) <= 0 (case 0x8078448C): the held fighter's time to break the grab is up (Capture_Wait's
    // terms into Capture_Cut / Capture_Jump; claim brawl.grab.clatter)
    case 0x2E: return x->clat <= 0.0F;
    case 0x1C: return n >= 1 && brawl_art_available(w, e, pair_i(w, e, a[0]));   // Article Available (brawl_article.c)
    // Article exists (index), and Snake's second (index[, value]): the article's state for his terms (brawl_article.c; claim
    // brawl.snake.req, unverified beyond the grenade's: held)
    case 0x15:
        // (Ness and Lucas ask it of their PK Flash / Freeze, article 0: the hold goes on to the shot when it is gone; Olimar's SpecialHi asks it of the Chain, article 2, in the air)
        if (brawl_char(w, e)->base.kind != 0x2E && brawl_char(w, e)->base.kind != 0x0A && brawl_char(w, e)->base.kind != 0x1A && brawl_char(w, e)->base.kind != 0x0D &&
            brawl_char(w, e)->base.kind != 0x04 && brawl_char(w, e)->base.kind != 0x19 && brawl_char(w, e)->base.kind != 0x05)   // (and Kirby wearing Ness or Lucas: his scripts ask it of the PK Flash, his article 13)
            break;
        return n >= 1 && brawl_art_exists(w, e, pair_i(w, e, a[0]));
    case 0x18:
        // (Peach asks it of her umbrella: her Fall_Special override's first term, "Change Action 282 if the stick is up past IC 3138", needs article 0 in state 2 --
        // the umbrella is out; claim brawl.peach.parasol-reopen)
        if (brawl_kirby_copy_code_kind(w, e) != 0x2E && brawl_char(w, e)->base.kind != 0x0C) break;   // (and Kirby wearing Snake's: his article 11)
        return n >= 1 && brawl_art_state_req(w, e, pair_i(w, e, a[0]), n >= 2 ? pair_i(w, e, a[1]) : -1);
    case 0x1D: return n >= 1 && x->term_id == (u32)pair_i(w, e, a[0]);   // the transition's term (status id)
    case 0x1F: case 0x20: {   // ItemManage.isHaveItem; and a held item whose trait word has one of the argument's bits (Link's bomb only)
        s32 k, wk;
        u32 tr;
        if (!brawl_item_held(w, e, &k, &wk, &tr)) return false;
        return id == 0x1F || (n >= 1 && (tr & (u32)pair_i(w, e, a[0])) != 0);
    }
    // ItemManage.getPickableItemSize == 0 (light) / == 1 (heavy): a banana in reach of a fighter holding nothing (brawl_art_diddy.c; claim brawl.item.pickup)
    case 0x21: return brawl_item_pickable_size(w, e) == 0;
    case 0x22: return brawl_item_pickable_size(w, e) == 1;
    case 0x24: return brawl_ext(e)->turn_step != 0;   // Turn.isTurn (ref: soGeneralTermDisideModuleImpl::checkEstablishSub case 36): Item_Lift_Turn's end
    // ref: ftGeneralTermDisideModuleImpl::checkEstablishSub case 10009 (0x8085CF04): the pickable item's trait has 0x2060, or it is kind 69, or he holds nothing (of
    // the items here only food has the first)
    case 0x2719: {
        s32 k, wk;
        u32 tr;
        return (brawl_item_pickable_trait(w, e) & 0x2060) || !brawl_item_held(w, e, &k, &wk, &tr);
    }
    // ref: soGeneralTermDisideModuleImpl::checkEstablishSub case 35 (0x8078249C): a pickable item whose trait has one of the argument's bits (Item_Pickup_Light's
    // "If Value 0x23 8192": a food is eaten, LightEat 249 / LightWalkEat 250; claim brawl.item.food-eat)
    case 0x23: return n >= 1 && (brawl_item_pickable_trait(w, e) & (u32)pair_i(w, e, a[0])) != 0;
    case 0x47:
        return false;                                    // items
    case 0x2714:                                         // ftUtil::isSlip (brawl_damage.c), its kind the argument
        return n >= 1 && brawl_slip(w, e, pair_i(w, e, a[0]));
    case 0x1E: return false;
    case 0x30: return n >= 1 && (p->trigger & brawl_button_mask(pair_i(w, e, a[0]))) != 0;
    case 0x31: return n >= 1 && (p->release & brawl_button_mask(pair_i(w, e, a[0]))) != 0;
    case 0x32: return n >= 1 && (p->button & brawl_button_mask(pair_i(w, e, a[0]))) != 0;
    case 0x33: return n >= 1 && !(p->button & brawl_button_mask(pair_i(w, e, a[0])));
    // the stick's dominant axis: the tilts' terms (CHK_GROUND_ATTACK: AttackS3 and the side item throws ask 0x34
    // after "stick x past IC 3151", AttackHi3 / AttackLw3 ask 0x35 after "stick y past IC 3154 / 3155"), so a
    // diagonal picks one tilt (claim brawl.req.stick-axis, unverified)
    case 0x34: return sm_absf(p->stick[0]) >= sm_absf(p->stick[1]);
    case 0x35: return sm_absf(p->stick[1]) > sm_absf(p->stick[0]);
    case 0x39: return brawl_cliff_st(w, e);              // a ledge to catch (soGroundModuleImpl::isStCliff)
    case 0x271A: {
        // a ledge for the air tether (ref: ftGeneralTermDisideModuleImpl::checkEstablishSub case 10010, 0x8085E42C): the ledge found in the box
        // the status selected (08 02) with the way it faces toward where the fighter is, or above her (claim brawl.zss.cliff-req)
        if (!brawl_cliff_st(w, e)) return false;
        f32 lr = x->cliff_dir > 0 ? -1.0F : 1.0F;
        f32 s = x->cliff_pos.x - e->posture.pos.x >= 0.0F ? 1.0F : -1.0F;
        return lr == s || x->cliff_pos.y >= e->posture.pos.y;
    }
    case 0x3A: return brawl_ottotto(w, e, 1.5F);         // Ground.isOttotto(1.5, 0): the edge it faces is close (Ottoto's term; brawl_env.c)
    case 0x3B: return x->miss_step != 0;                 // Ground.isMissStepR / L: the last ground correction went off a floor's end (claim brawl.slip.miss-foot)
    case 0x2710: {
        // another midair jump for a multi-jumper (ref: ftGeneralTermDisideModuleImpl::checkEstablishSub 0x8085CF04 case
        // 10000; CHK_AIR_JUMP_AERIAL's Jump_Aerial_Multi term 10068, with LA-Basic 1 < IC 23003 after it): the
        // fighter's multijump constant (IC 23185) 2 or 3, a jump used besides the ground one (LA-Basic 1 >= 2), and
        // the jump button held (3: pressed), or the stick up past IC 3138 with tap jump on; in Fly (0x0D) or the
        // screw attack's jump (0xB0) only once its script has set RA-Bit 17 (Meta Knight's JumpAerialF* at frame 24);
        // not right after a footstool jump (Tread_Jump, 0x6D) still rising. Claim brawl.jump.multi.
        s32 mj = brawl_char(w, e)->icc[23185 - 23180];
        if ((mj != 2 && mj != 3) || x->la_int[1] < 2) return false;
        u32 jb = brawl_button_mask(2);
        bool jump = (mj == 2 ? p->button : p->trigger) & jb;
        if (!jump && !(p->stick[1] >= brawl_ic_basic_f(w, e, 3138) && (p->button & brawl_button_mask(16)) &&
                       !(p->button & brawl_button_mask(15))))
            return false;
        if ((x->status == 0x0D || x->status == 0xB0) && !((x->ra_bit[0] >> 17) & 1)) return false;
        if (x->prev_status == 0x6D) {
            f32 vy = 0.0F;
            for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
                if ((x->en_on >> i) & 1) vy += x->en[i].speed[1];
            if (vy > 0.0F) return false;
        }
        return true;
    }
    case 0x2725:                                          // tap jump on (ref: ftGeneralTermDisideModuleImpl 10021)
        return !(p->button & brawl_button_mask(15)) && (p->button & brawl_button_mask(16));
    case 0x2716:                                          // falling, and the stick flicked down: fast fall
        return brawl_can_fastfall(w, e);
    case 0x2723:   // in a damage hitlag, or RA-Basic 2 > 0 (ref: ftGeneralTermDisideModuleImpl::checkEstablishSub
                   // case 10019: stop module isDamage, work RA-Basic 2)
        return e->fighter.hitlag > 0 || x->ra_int[2] > 0;
    case 0x271D:
        // forward smash input (ref: ftGeneralTermDisideModuleImpl::checkEstablishSub 0x8085CF04, case
        // 10013): the C-stick (the smash button, slot 5) pressed with the stick's y inside IC 3160..3158,
        // or attack pressed with |stick x| >= the first argument within the second's frames of its flick
        if (n < 2) return false;
        if (p->trigger & brawl_button_mask(5))
            return p->stick[1] < brawl_ic_basic_f(w, e, 3158) && p->stick[1] > brawl_ic_basic_f(w, e, 3160);
        if (!(p->trigger & brawl_button_mask(0))) return false;
        if (!(sm_absf(p->stick[0]) >= pair_f(w, e, a[0]))) return false;
        return (f32)p->flick[0] < pair_f(w, e, a[1]);
    default:
        // The Project+Ex hook returns true for its own ids 0x53..0x270F (and the wrapper routes ids <= 0x270F there;
        // 0x2710 and up go to the ft-specific module, the cases above).
        if (id >= 0x53 && id <= 0x270F) return true;
        break;
    }
    if (sim_warn_once(w, BRAWL_WARN_REQ | id)) fprintf(stderr, "brawl: requirement 0x%X not implemented (false)\n", id);
    return false;
}

bool brawl_requirement(World *w, Entity *e, u32 req, const u32 *pairs, u32 npairs)
{
    Pair a[8];
    u32 n = npairs < 8 ? npairs : 8;
    for (u32 i = 0; i < n; i++) a[i] = (Pair){ pairs[2 * i], pairs[2 * i + 1] };
    bool v = req_eval(w, e, req & 0xFFFF, a, n);
    return (req >> 31) ? !v : v;
}

// --- terms -------------------------------------------------------------------------------------------
// A term: a Change Action op (02 00 status id, action, requirement...; 02 01 action,
// requirement...) and the Additional Requirement ops (02 04 / 02 05) that follow it.

static bool op_at(const Script *s, u32 pc, u32 *gop, u32 *ev, const u32 **args, u32 *nargs)
{
    if (pc >= s->nwords) return false;
    u32 h = s->words[pc];
    if (SM_SCRIPT_OP(h) != SOP_GAME || SM_SCRIPT_NARGS(h) < 3) return false;
    *gop = s->words[pc + 1];
    *ev = s->words[pc + 2];
    *args = &s->words[pc + 2];   // [0] raw event, [1] target, [2..] pairs
    *nargs = SM_SCRIPT_NARGS(h) - 1;
    return true;
}

// A requirement's out-flag (bit 0: it read the controller, so a transition it helped establish
// clears the input log). ref: soGeneralTermDisideModuleImpl::checkEstablishSub (0x8078249C): a table
// (0x80AD7798) gives 1 for requirements 0x30..0x35, and 7 / 0x4A add 1 for each operand that
// isControllerValue (an IC-Basic 25-26, 1010-1028, 20000-20016, 21001-21020);
// ftGeneralTermDisideModuleImpl::checkEstablishSub (0x8085CF04): 10013..10015 add 1
static bool ic_controller(u32 type, u32 v)
{
    if (type != 5 || (v >> 28) != 0) return false;
    u32 i = v & 0xFFFFFF;
    return (i >= 25 && i <= 26) || (i >= 1010 && i <= 1028) || (i >= 20000 && i <= 20016) || (i >= 21001 && i <= 21020);
}

static u32 req_out_flags(u32 req, const u32 *pairs, u32 npairs)
{
    u32 id = req & 0xFFFF;
    if (id >= 0x30 && id <= 0x35) return 1;
    if (id == 0x271D || id == 0x271E || id == 0x271F) return 1;
    if (id == 0x07 || id == 0x4A)
        for (u32 i = 0; i < npairs; i++)
            if (ic_controller(pairs[2 * i], pairs[2 * i + 1])) return 1;
    return 0;
}

// Whether the term at (script, pc) holds; *action = its target, *flags ORs its requirements'
// out-flags. On a logged input only terms whose event's option byte has bit 0 may match (ref:
// soTransitionTermGroup::checkEstablish 0x807B5D08 filters by the term's attribute, which
// soTransitionModuleImpl::notifyEventAnimCmd 0x80781790 takes from the event's 4th byte).
static bool term_holds(World *w, Entity *e, const Script *s, u32 pc, s32 *action, u32 *flags, bool logged)
{
    u32 gop, ev, nargs;
    const u32 *args;
    if (!op_at(s, pc, &gop, &ev, &args, &nargs)) return false;
    if (logged && !(ev & 1)) return false;
    u32 code = (ev >> 16) & 0xFF;
    const u32 *pr = args + 2;
    u32 np = (nargs - 2) / 2;
    u32 skip = code == 0x00 ? 1 : code == 0x03 ? 3 : 0;   // 02 00: status id first (02 03, Peach's group script: group, id, flags)
    if (np < skip + 2) return false;
    *action = pair_i(w, e, (Pair){ pr[2 * skip], pr[2 * skip + 1] });   // a value or a variable (RA-Basic 2)
    const u32 *req = pr + 2 * (skip + 1);
    u32 f = 0;
    if (!brawl_requirement(w, e, req[1], req + 2, np - skip - 2)) return false;
    f |= req_out_flags(req[1], req + 2, np - skip - 2);
    // additional requirements
    for (u32 q = pc + 1 + SM_SCRIPT_NARGS(s->words[pc]); op_at(s, q, &gop, &ev, &args, &nargs);
         q += 1 + SM_SCRIPT_NARGS(s->words[q])) {
        u32 c2 = (ev >> 16) & 0xFF;
        if (gop != BRAWL_SOP_INTERRUPT || (ev >> 24) != 0x02 || c2 != 0x04) break;   // (02 05: add_general_term)
        u32 n2 = (nargs - 2) / 2;
        if (n2 < 1) continue;
        if (!brawl_requirement(w, e, args[3], args + 4, n2 - 1)) return false;
        f |= req_out_flags(args[3], args + 4, n2 - 1);
    }
    *flags = f;
    return true;
}

// The requirement an 02 05 (add_general_term) put on a local term: the op's pairs are (group, id, requirement, its
// arguments...)
static bool general_holds(World *w, Entity *e, const BrawlLocalTerm *t)
{
    if (!t->xpc) return true;
    u32 gop, ev, nargs;
    const u32 *args;
    if (!op_at(world_script(w, t->xscript), t->xpc - 1u, &gop, &ev, &args, &nargs)) return true;
    u32 n2 = (nargs - 2) / 2;
    if (n2 < 3) return true;
    return brawl_requirement(w, e, args[7], args + 8, n2 - 3);
}

static bool status_id_off(const BrawlExt *x, u16 id)
{
    if (id >= 1 && id < 8) return (x->lid_off >> id) & 1;   // an action's own ids (Change Action Status 1 .. 7)
    if (id < 10000 || id >= 10000 + 8 * sizeof x->id_off) return false;
    u32 k = id - 10000u;
    return (x->id_off[k / 8] >> (k % 8)) & 1;
}

// A special the fighter cannot start now (brawl_special_refuse) does not hold as a term, and the search goes on to the lower terms: the Pokemon Change before the
// Trainer is ready is the stick down's crouch on the same tick (the probe, sp_pokemon_change_ready)
static bool refused_term(World *w, Entity *e, s32 action)
{
    return brawl_is_pokemon(brawl_char(w, e)->base.kind) && brawl_special_refuse(w, e, action);
}

// ref: soTransitionModuleImpl::checkEstablish — group 0 (the action's own terms), then groups
// 1..19 in order; within a group, terms in creation order (the fighter's static terms first).
static bool find_transition(World *w, Entity *e, s32 *action, u32 *flags, u32 *group, bool logged)
{
    brawl_ext(e)->term_id = 0;
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    for (u32 g = 0; g < BRAWL_NGROUPS; g++) {
        if (g > 0 && !((x->groups >> g) & 1)) continue;
        *group = g;
        if (g > 0) {
            for (u32 k = c->group_first[g]; k < c->group_first[g + 1]; k++) {
                const BrawlTerm *t = &c->terms[k];
                if ((x->term_off[k / 32] >> (k % 32)) & 1) continue;
                if (t->status_id && status_id_off(x, t->status_id)) continue;
                if (term_holds(w, e, world_script(w, t->script), t->pc, action, flags, logged)) {
                    if (refused_term(w, e, *action)) continue;
                    x->term_id = t->status_id;
                    return true;
                }
            }
        }
        for (u32 k = 0; k < x->nlterms; k++) {
            const BrawlLocalTerm *t = &x->lterm[k];
            if ((x->lterm_group[k] & 0x3F) != g || t->status_id == 0xFFFF) continue;
            u8 sit = x->lterm_group[k] >> 6;
            if (sit && (sit == 1) != (e->situation == SM_GROUND)) continue;
            if (t->status_id && status_id_off(x, t->status_id)) continue;
            if (term_holds(w, e, world_script(w, t->script), t->pc, action, flags, logged) && general_holds(w, e, t)) {
                if (refused_term(w, e, *action)) continue;
                x->term_id = t->status_id;
                return true;
            }
        }
    }
    return false;
}

// ref: soStatusModuleImpl::checkTransition — the current input, then the logged inputs from the
// oldest (the input buffer; only bufferable terms, claim brawl.input.buffer); a transition found on
// a logged input keeps only the newer entries.
bool brawl_check_transition(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 action;
    u32 flags = 0, group = 0;
    x->pad_view = 0;
    bool found = find_transition(w, e, &action, &flags, &group, false);
    if (found) {
        // the log goes only when the transition read the controller (ref: checkTransition 0x8077F0C4,
        // getLastTransitionInfo()->flags & 1)
        if (flags & 1) brawl_pad_clear_log(e);
    } else {
        // the player's buffer option: only the newest entries of the log are replayed (research/ui/controls_plan.md §4.3)
        s32 newest = brawl_buffer_entries(w, e);
        for (s32 k = x->log_count < newest ? x->log_count : newest; k > 0 && !found; k--) {
            x->pad_view = k;
            found = find_transition(w, e, &action, &flags, &group, true);
            // ref: ftStatusUniqProcessDamage::checkTransitionPrecede (0x808770E0): out of a damage
            // status, groups 12, 14 and 15 don't take a logged input
            if (found && x->status >= 0x43 && x->status <= 0x46 &&   // (Damage_Fly_Roll's is DamageFly's, so Damage's)
                (group == 12 || group == 14 || group == 15))
                found = false;
        }
        if (found) brawl_pad_clear_log(e);
    }
    if (found && brawl_special_refuse(w, e, action)) found = false;
    if (!found) {
        x->pad_view = 0;
        x->term_id = 0;
        return false;
    }
    // (the new status's first script step reads the controller as the transition did: a smash found on a logged input turns
    // the fighter by the stick of that entry, not by the live one; claim brawl.input.buffer-view)
    if (x->pad_view > 0) x->pad_view = -x->pad_view;   // (the view was set before the log was cut: still the entry the transition read)
    x->enter_by_transition = 1;
    {   // ref: soItemPickTransactor::pickup (a fighter's own override, King Dedede's m117:11fc0): out of any status but the item pick-ups, what he can pick of his own is taken instead of an item
        s32 own;
        if (action == 0x96 && brawl_special_pick_ready(w, e, &own)) action = own;
    }
    brawl_change_status(w, e, action);
    x->pad_view = 0;
    return true;
}

// --- threads ----------------------------------------------------------------------------------------

static s32 thread_index(Entity *e, const ScriptThread *th) { return (s32)(th - e->scripts); }

// Project+Ex Independent Subroutines (RSBE01.GCT hooks 0x8077CFB4 / 0x8077D098 / 0x8077D0CC):
// Brawl's thread slots 2..6 (ids 4..9 in the scripts) hold concurrent infinite loops (type bit 4) and
// independent subroutines (type bit 0x10, set by 0D 07 before 0D 05). Loops restart their body every
// frame; an independent subroutine keeps its interpreter state across status changes and runs at
// frame rate 1 (ignoring frame speed modifiers) until terminated (0D 06) or its script returns.
enum { BRAWL_THR_NONE = 0, BRAWL_THR_LOOP = 1, BRAWL_THR_INDEP = 2 };

static void thr_ensure(BrawlExt *x)
{
    if (x->thr_init) return;
    for (int i = 0; i < (int)SM_ARRAY_COUNT(x->thr_type); i++) x->thr_type[i] = 0x04;
    x->thr_init = 1;
}

static u16 thr_type_of(BrawlExt *x, u32 id)
{
    thr_ensure(x);
    return id < SM_ARRAY_COUNT(x->thr_type) ? x->thr_type[id] : 0x04;
}

static int thr_slot(const BrawlExt *x, u32 id)
{
    for (int i = 2; i < BRAWL_THREAD_OTHER; i++)
        if (x->thr_kind[i] && x->loop_id[i] == id) return i;
    return -1;
}

static void thr_clear(BrawlExt *x, Entity *e, int i)
{
    x->thr_kind[i] = BRAWL_THR_NONE;
    x->thr_fresh[i] = 0;
    x->loop_id[i] = 0;
    x->loop_body[i] = 0;
    x->loop_script[i] = 0;
    x->switch_value[i] = 0;
    x->switch_done[i] = 0;
    x->waited &= ~(1u << i);
    memset(x->mterm_pc[i], 0, sizeof x->mterm_pc[i]);
    memset(&e->scripts[i], 0, sizeof e->scripts[i]);
}

static int thr_claim(BrawlExt *x, Entity *e, u32 id)
{
    int i = thr_slot(x, id);
    if (i >= 0) { thr_clear(x, e, i); return i; }
    for (int k = 2; k < BRAWL_THREAD_OTHER; k++)
        if (!x->thr_kind[k]) { thr_clear(x, e, k); return k; }
    return -1;
}

// 0D 00 Concurrent Infinite Loop: a thread that runs its body from the start every frame.
static void start_loop(World *w, Entity *e, ScriptThread *parent, u32 id, u32 body)
{
    BrawlExt *x = brawl_ext(e);
    if (!(thr_type_of(x, id) & 0x04)) return;
    int i = thr_claim(x, e, id);
    if (i < 0) {
        if (sim_warn_once(w, BRAWL_WARN_EVENT | 0x0D0E)) fprintf(stderr, "brawl: no free thread slot for loop %u\n", id);
        return;
    }
    x->thr_kind[i] = BRAWL_THR_LOOP;
    x->loop_id[i] = (u8)id;
    x->loop_body[i] = body;
    x->loop_script[i] = parent->script;
}

// 0D 05 Independent Subroutine (Custom): start the body on a thread whose type has bit 0x10.
static void start_independent(World *w, Entity *e, ScriptThread *parent, u32 id, u32 body)
{
    BrawlExt *x = brawl_ext(e);
    if (!(thr_type_of(x, id) & 0x10)) return;
    int i = thr_claim(x, e, id);
    if (i < 0) {
        if (sim_warn_once(w, BRAWL_WARN_EVENT | 0x0D0F)) fprintf(stderr, "brawl: no free thread slot for independent subroutine %u\n", id);
        return;
    }
    x->thr_kind[i] = BRAWL_THR_INDEP;
    x->loop_id[i] = (u8)id;
    x->loop_body[i] = body;
    x->loop_script[i] = parent->script;
    x->thr_fresh[i] = 1;
    script_start_at(&e->scripts[i], parent->script, body, 1.0F, 0.0F, false);
}

// 0D 01 / 0D 06: stop the thread id when its type has the event's type bit.
static void stop_thread(Entity *e, u32 id, u16 type_bit)
{
    BrawlExt *x = brawl_ext(e);
    if (!(thr_type_of(x, id) & type_bit)) return;
    int i = thr_slot(x, id);
    if (i >= 0) thr_clear(x, e, i);
}

// 0D 07 Set Thread Type (Custom): thread id, type bitmask.
static void set_thread_type(BrawlExt *x, u32 id, u32 type)
{
    thr_ensure(x);
    if (id < SM_ARRAY_COUNT(x->thr_type)) x->thr_type[id] = (u16)type;
}

// One frame of an independent subroutine (rate 1: frame speed modifiers do not apply). A script that
// reaches Return / End frees the thread slot (the requirement 0x60 "Thread is Null" then holds).
static void step_independent(World *w, Entity *e, BrawlExt *x, int i)
{
    ScriptThread *th = &e->scripts[i];
    if (!th->script) { thr_clear(x, e, i); return; }
    if (th->timer > 0.0F) x->waited |= 1u << i;
    script_step(w, e, th, 1.0F, 0.0F);
    th->fast_forward = false;
    x->thr_fresh[i] = 0;
    if (!th->script) thr_clear(x, e, i);
}

// --- the ops -----------------------------------------------------------------------------------------

static bool warn_event(World *w, u32 ev)
{
    if (sim_warn_once(w, BRAWL_WARN_EVENT | (ev >> 8))) fprintf(stderr, "brawl: event %08X (%s) not implemented\n", ev, brawl_event_name(ev));
    return false;
}

// A run of 04 02/03 at `pc`: each 04 02 starts a term, each 04 03 adds a requirement to the term before it; true if
// any term holds.
static bool motion_terms_hold(World *w, Entity *e, const Script *sc, u32 pc)
{
    bool ok = false, term = false, any = false;
    for (u32 at = pc; at + 3 < sc->nwords && SM_SCRIPT_OP(sc->words[at]) == SOP_GAME && sc->words[at + 1] == BRAWL_SOP_MOTION;) {
        u32 nev = sc->words[at + 2], nn = SM_SCRIPT_NARGS(sc->words[at]);
        u32 nnp = nn >= 3 ? (nn - 3) / 2 : 0, nc = (nev >> 16) & 0xFF;
        if ((nev >> 24) != 0x04 || nc < 0x01 || nc > 0x03) break;
        u32 skip = nc == 0x01 ? 1 : 0;   // (04 01: a value first, then the requirement)
        bool r = nnp >= 1 + skip && at + 4 + 2 * nnp <= sc->nwords &&
                 brawl_requirement(w, e, sc->words[at + 5 + 2 * skip], &sc->words[at + 6 + 2 * skip], nnp - 1 - skip);
        if (nc != 0x03 || !any) {
            if (any && term) ok = true;
            term = r;
            any = true;
        } else {
            term = term && r;
        }
        at += 1 + nn;
    }
    return ok || (any && term);
}

static void add_term(Entity *e, ScriptThread *th, u16 status_id)
{
    BrawlExt *x = brawl_ext(e);
    if (x->nlterms >= BRAWL_MAX_LOCAL_TERMS) return;
    BrawlLocalTerm *t = &x->lterm[x->nlterms++];
    t->script = th->script;
    t->pc = (u16)th->pc;
    t->status_id = status_id;
    t->xpc = 0;
    t->xscript = 0;
    x->lterm_group[t - x->lterm] = x->term_group;
}

static void unable_term(World *w, Entity *e, u32 group, u32 id);

static void add_general_term(World *w, Entity *e, const ScriptThread *th, const u32 *pr, u32 np)
{
    BrawlExt *x = brawl_ext(e);
    if (np < 3) return;
    u32 group = pr[1], id = pr[3];
    if (group == 0) {
        for (u32 k = 0; k < x->nlterms; k++)
            if ((x->lterm_group[k] & 0x3F) == 0 && x->lterm[k].status_id == id) {
                x->lterm[k].xscript = th->script;
                x->lterm[k].xpc = (u16)(th->pc + 1);
            }
        return;
    }
    // a group's own terms: only "never" (requirement !0x0F) is kept, as 02 09 does it
    if (pr[4] == 6 && pr[5] == 0x8000000Fu) unable_term(w, e, group, id);
    else if (sim_warn_once(w, BRAWL_WARN_EVENT | 0x020500u)) fprintf(stderr, "brawl: 02 05 on group %u not implemented\n", group);
}

static void set_status_id(World *w, Entity *e, u32 id, bool off)
{
    BrawlExt *x = brawl_ext(e);
    if (id >= 1 && id < 8) {   // an action's own id: Disable / Enable Action Status ID with the id its Change Action Status gave
        x->lid_off = off ? (u8)(x->lid_off | (1u << id)) : (u8)(x->lid_off & ~(1u << id));
        return;
    }
    if (id < 10000 || id >= 10000 + 8 * sizeof x->id_off) return;
    u32 k = id - 10000;
    if (off) {
        x->id_off[k / 8] |= (u8)(1u << (k % 8));
        return;
    }
    x->id_off[k / 8] &= (u8)~(1u << (k % 8));
    // enabling an id also undoes 02 09 on the group terms with it (Landing: 02 09 8 10051, then
    // 02 06 10051 the next frame)
    const BrawlChar *c = brawl_char(w, e);
    for (u32 t = 0; t < c->nterms; t++)
        if (c->terms[t].status_id == id) x->term_off[t / 32] &= ~(1u << (t % 32));
}

// 02 09 (group, status id): the group's static term with that id is off for this action.
static void unable_term(World *w, Entity *e, u32 group, u32 id)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    if (group >= BRAWL_NGROUPS) return;
    if (group == 0) {
        for (u32 k = 0; k < x->nlterms; k++)
            if (x->lterm[k].status_id == id) x->lterm[k].status_id = 0xFFFF;   // never matches
        return;
    }
    for (u32 k = c->group_first[group]; k < c->group_first[group + 1]; k++)
        if (c->terms[k].status_id == id) x->term_off[k / 32] |= 1u << (k % 32);
}

// --- the combo module (jab strings) ------------------------------------------------------------------
// ref: ftComboModuleImpl::clearSetting (0x8085AAEC)
static void combo_clear(BrawlExt *x)
{
    x->combo_kind = -1;
    x->combo_count = 0;
    x->combo_timer = -1;
    x->combo_status = -1;
}

// ref: ftComboModuleImpl::set (0x8085A8C0): the count goes on while the window (frames from IC 3034..
// 3038, the fighter's jab2/jab3/ftilt2/ftilt3/fsmash2 windows) is open in the same status; kind 1 jab,
// 2 forward tilt, 3 forward smash (ftComboModuleImpl::set lifted: switch a1 case 3 -> IC 3038)
static void combo_set(World *w, Entity *e, s32 kind)
{
    BrawlExt *x = brawl_ext(e);
    if (x->combo_kind != kind) combo_clear(x);
    bool more = x->combo_timer >= 0 && x->combo_status == x->status;
    x->combo_count = more ? x->combo_count + 1 : 1;
    s32 ic = 0;
    if (kind == 1) ic = x->combo_count == 1 ? 3034 : x->combo_count == 2 ? 3035 : 0;
    else if (kind == 2) ic = x->combo_count == 1 ? 3036 : x->combo_count == 2 ? 3037 : 0;
    else if (kind == 3) ic = x->combo_count == 1 ? 3038 : 0;
    if (ic) x->combo_timer = (s32)brawl_ic_basic_f(w, e, ic);
    if ((kind == 2 || kind == 3) && x->combo_timer == 0) x->combo_timer = -1;
    x->combo_status = x->status;
    x->combo_kind = kind;
}

// ref: ftComboModuleImpl::update (0x8085A848), not during hitlag
void brawl_combo_update(Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (e->fighter.hitlag > 0 || x->combo_timer <= 0) return;
    if (--x->combo_timer <= 0) combo_clear(x);
}

// ref: ftComboModuleImpl::notifyEventChangeStatus (0x8085AB08): a closed window, or any status but
// Wait, Walk, Attack (0x24), AttackS3 (0x27) and AttackS4 (0x2C), ends the combo
void brawl_combo_status(Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (x->combo_timer < 0 || (status != 0 && status != 1 && status != 0x24 && status != 0x27 && status != 0x2C))
        combo_clear(x);
}

// ref: ftSwitchDecideModuleImpl::decideSwitch — 1000/1001: a random idle motion from the fighter's
// table (misc[0] / IC-Basic indefinite 43009; 43017) while `base` plays: -1 = replay it, n = base + n.
// 10000: the value of the variable `base` names.
static s32 decide_switch(World *w, Entity *e, u32 type, s32 base)
{
    BrawlExt *x = brawl_ext(e);
    if (type == 10000) return brawl_var_get_i(w, e, (u32)base);
    if (type != 1000 && type != 1001) {
        if (sim_warn_once(w, BRAWL_WARN_EVENT | 0x100000u | type)) fprintf(stderr, "brawl: switch type %u not implemented\n", type);
        return 0;
    }
    if (x->motion != base) return 0;
    const BrawlChar *c = brawl_char(w, e);
    const s32 *tab = type == 1000 ? c->wait_table : c->squat_wait_table;
    // ref: soParamUtility::getRandomMotionKind: r = randi(100) + 1 against the weights' running sum
    u32 r = rng_gameplay(w, entity_index(w, e), type == 1000 ? "wait_motion" : "squat_wait_motion", 100) + 1;
    s32 kind = base, sum = 0;
    for (int i = 0; i + 1 < 16 && tab[i] != -1; i += 2) {
        sum += tab[i + 1];
        if ((s32)r <= sum) { kind = tab[i]; break; }
    }
    return kind == base ? -1 : kind - base;
}

// The End Switch that closes the switch the op at `args` is in (the ops' args start two words
// after their header).
static u32 switch_end(World *w, const ScriptThread *th, const u32 *args)
{
    const Script *s = world_script(w, th->script);
    u32 pc = (u32)(args - s->words) - 2;
    int depth = 0;
    for (u32 q = pc + 1 + SM_SCRIPT_NARGS(s->words[pc]); q < s->nwords; q += 1 + SM_SCRIPT_NARGS(s->words[q])) {
        u32 h = s->words[q];
        if (SM_SCRIPT_OP(h) != SOP_GAME || SM_SCRIPT_NARGS(h) < 1) continue;
        u32 g = s->words[q + 1];
        if (g == BRAWL_SOP_SWITCH) depth++;
        else if (g == BRAWL_SOP_END_SWITCH && depth-- == 0) return q;
    }
    return SM_SOP_NEXT;
}

// 0E 01 Add/Subtract Character Momentum (x, y). ref: soKineticModuleImpl::notifyEventAnimCmd case 1 ->
// ftKineticTransactor::addSpeed (0x8086ae08): nothing while ftUtil::isEnableSpeedOperation says no (LA-Bit 57
// on and the damage energy faster than IC 3298); y goes to the first enabled of the gravity energy (and the
// fast fall, RA-Bit 2, ends), the stop energy, the motion energy; x times the facing to the control, stop or
// motion energy. Claim brawl.pass.ignore-line.
static void add_speed(World *w, Entity *e, f32 sx, f32 sy)
{
    BrawlExt *x = brawl_ext(e);
    if ((x->la_bit[57 / 32] >> (57 % 32)) & 1) {
        const f32 *d = x->en[BRAWL_KE_DAMAGE].speed;
        f32 lim = brawl_ic_basic_f(w, e, 3298);
        if (d[0] * d[0] + d[1] * d[1] > lim * lim) return;
    }
    sx *= (f32)e->posture.facing;
    static const int kY[3] = { BRAWL_KE_GRAVITY, BRAWL_KE_STOP, BRAWL_KE_MOTION };
    static const int kX[3] = { BRAWL_KE_CONTROL, BRAWL_KE_STOP, BRAWL_KE_MOTION };
    if (sy != 0.0F)
        for (int i = 0; i < 3; i++) {
            if (!(x->en_on >> kY[i] & 1)) continue;
            x->en[kY[i]].speed[1] += sy;
            if (i == 0) x->ra_bit[0] &= ~(1u << 2);
            break;
        }
    if (sx != 0.0F)
        for (int i = 0; i < 3; i++) {
            if (!(x->en_on >> kX[i] & 1)) continue;
            x->en[kX[i]].speed[0] += sx;
            if (i == 0) {
                x->en[kX[i]].speed[1] = 0.0F;
                x->ra_bit[0] &= ~(1u << 2);
            }
            break;
        }
}

// Kinetic.addSpeed from a uniq process (Mario's F.L.U.D.D. recoil): the same call as 0E 01
void brawl_add_speed(World *w, Entity *e, f32 sx, f32 sy) { add_speed(w, e, sx, sy); }

static u32 fbits(f32 v)
{
    u32 u;
    memcpy(&u, &v, sizeof u);
    return u;
}

// The graphic-effect commands (module 11) as one cosmetic event with its parameters resolved (brawl_fxevent.h):
// 11 00 (graphic, bone, x y z offset, x y z rotation, scale, x y z random offset, x y z random rotation, boolean),
// 11 01 / 11 02 / 11 1A..1C (graphic, bone, offset, rotation, scale, boolean), 11 15 (graphic, two booleans).
// The parameter order is the game's (soEffectModuleImpl::notifyEventAnimCmd 0x807A552C reads the first scalar into the
// vector's x). Claims brawl.fx.events, brawl.fx.args.
void brawl_gfx_event(World *w, const Entity *e, u32 ev, const f32 *f, const s32 *iv, u32 n)
{
    u32 code = (ev >> 16) & 0xFF;
    // 11 19 (Wolf's Reflector start): a reqFollow like 11 01 whose group flag has bit 1 set; the argument list is 11 01's
    // (ref: soEffectModuleImpl::notifyEventAnimCmd 0x807A552C, the reqFollow branch for types 1, 2, 10, 17, 19, 25). Claim brawl.fx.follow-19.
    const bool norot = code == 0x19;   // (placed by the node's position only: see BGFX_FLAGS bit 4)
    if (code == 0x19) code = 0x01, ev = (ev & 0xFF00FFFFu) | 0x00010000u;
    u32 a[BGFX_NARGS];
    memset(a, 0, sizeof a);
    a[BGFX_WORD] = ev;
    if (n >= 1) a[BGFX_ID] = (u32)iv[0];
    if (code == 0x15) {
        if (n >= 2) a[BGFX_POS] = (u32)iv[1] != 0;
        if (n >= 3) a[BGFX_POS + 1] = (u32)iv[2] != 0;
        sim_emit(w, e, ev >> 16, a, 5);
        return;
    }
    if (code == 0x03 || code == 0x04) {   // Sword Glow: (type, count, node, x y z, node, x y z, boolean, graphic, node, x y z, rx ry rz, scale[, sides, axis, radius])
        // ref: soEffectModuleImpl::notifyEventAnimCmd 0x807A552C case 3/4 -> reqAfterImage 0x807A491C. Claims brawl.trail.args
        memset(a, 0, sizeof a);
        a[BGFX_WORD] = ev;
        if (n < 11) return;
        a[BTR_TYPE] = (u32)iv[0], a[BTR_COUNT] = (u32)iv[1], a[BTR_NODE1] = (u32)iv[2], a[BTR_NODE2] = (u32)iv[6];
        for (u32 i = 0; i < 3; i++) a[BTR_OFF1 + i] = fbits(f[3 + i]), a[BTR_OFF2 + i] = fbits(f[7 + i]);
        a[BTR_FLAGS] = iv[10] != 0;
        if (n >= 20) a[BTR_ATTACH] = (u32)iv[11];
        if (code == 0x04 && n >= 23) a[BTR_SIDES] = (u32)iv[20], a[BTR_AXIS] = (u32)iv[21], a[BTR_RADIUS] = fbits(f[22]);
        sim_emit(w, e, ev >> 16, a, BTR_NARGS);
        if (n >= 20 && iv[11] != 0) {   // the glow effect the trail attaches to its node (ecTraceMgr::setAttachEffect), as an 11 01 on that node
            u32 g[BGFX_NARGS];
            memset(g, 0, sizeof g);
            g[BGFX_WORD] = 0x11010000u, g[BGFX_ID] = (u32)iv[11], g[BGFX_BONE] = (u32)iv[12];
            for (u32 i = 0; i < 3; i++) g[BGFX_POS + i] = fbits(f[13 + i]), g[BGFX_ROT + i] = fbits(f[16 + i]);
            g[BGFX_SCALE] = fbits(f[19]);
            g[BGFX_FLAGS] = iv[10] != 0;
            sim_emit(w, e, 0x1101, g, BGFX_NARGS);
        }
        return;
    }
    if (code == 0x05) {   // Terminate Sword Glow (fade frames): removeAllAfterImage(0, frames)
        a[1] = n >= 1 ? (u32)iv[0] : 0;
        sim_emit(w, e, ev >> 16, a, 2);
        return;
    }
    if (n >= 2) a[BGFX_BONE] = (u32)iv[1];
    for (u32 i = 0; i < 3; i++) {
        if (n >= 3 + i) a[BGFX_POS + i] = fbits(f[2 + i]);
        if (n >= 6 + i) a[BGFX_ROT + i] = fbits(f[5 + i]);
    }
    a[BGFX_SCALE] = fbits(n >= 9 ? f[8] : 1.0F);
    // (11 1A..1C come in two layouts: the short one with its boolean at 9, and Falcon's Kick smoke / others with the 11 00 layout, 16 arguments, boolean at 15)
    if (code == 0x00 || n >= 16) {
        for (u32 i = 0; i < 3; i++) {
            if (n >= 10 + i) a[BGFX_RPOS + i] = fbits(f[9 + i]);
            if (n >= 13 + i) a[BGFX_RROT + i] = fbits(f[12 + i]);
        }
        if (n >= 16) a[BGFX_FLAGS] = iv[15] != 0;
    } else if (n >= 10) {
        a[BGFX_FLAGS] = iv[9] != 0;
    }
    if (norot) a[BGFX_FLAGS] |= 16u;
    if (code >= 0x1A && code <= 0x1C && e->kind == SM_KIND_FIGHTER && e->situation == SM_GROUND && e->coll.floor_material != 0) {
        // ref: soEffectModuleImpl::notifyEventAnimCmd 0x807A552C (types 26-28): on a floor whose touch material is not 0 the stage's collision-attr table
        // (SCLA) gives that material's own effect, requested first (id 0 = nothing), and the script's id only where the entry's flag byte is set.
        // Claims brawl.fx.material-effects, brawl.fx.material-table.
        const MatchAssets *as = world_assets(w);
        DataAddr at = as ? as->game_words[SM_GAME_BRAWL][BRAWL_WORD_MATFX] : 0;
        if (at) {
            const u8 *p = data_ptr(world_data(w, SM_GAME_BRAWL), at);
            u32 cnt = be_u32(p);
            for (u32 i = 0; i < cnt; i++) {
                const u8 *m = p + 4 + 24 * i;
                if (be_u32(m) != e->coll.floor_material) continue;
                u32 eff = be_u32(m + 8 + 4 * (code - 0x1A));
                bool keep = (be_u32(m + 4) >> (code - 0x1A) & 1) != 0;
                if (eff) {
                    u32 t[BGFX_NARGS];
                    memcpy(t, a, sizeof t);
                    t[BGFX_ID] = eff;
                    for (u32 k = 0; k < 3; k++) t[BGFX_ROT + k] = t[BGFX_RPOS + k] = t[BGFX_RROT + k] = 0;
                    sim_emit(w, e, ev >> 16, t, BGFX_NARGS);
                }
                if (!keep) return;
                break;
            }
        }
    }
    // (ef_common's EFLS entry 0 is empty: a script id of 0 requests nothing; King Dedede's Walk steps on a material-0 floor, probe sp_dedede_hi_left)
    if (code >= 0x1A && code <= 0x1C && a[BGFX_ID] == 0) return;
    if (e->kind == SM_KIND_ARTICLE) {
        a[BGFX_APOS] = fbits(e->posture.pos.x), a[BGFX_APOS + 1] = fbits(e->posture.pos.y), a[BGFX_APOS + 2] = fbits(e->posture.pos.z);
        a[BGFX_FLAGS] |= 4u | (e->posture.facing < 0 ? 8u : 0u);
    }
    sim_emit(w, e, ev >> 16, a, BGFX_NARGS);
}

// A graphic effect the game's own code requests at a world position (soEffectModuleImpl::req(id, pos, rot): the KO burst), as a 11 02 with
// BGFX_FLAGS bit 1 set (placed in the world, not on a bone). `rot` in degrees.
void brawl_gfx_world(World *w, const Entity *e, u32 id, Vec3 pos, Vec3 rot, f32 scale)
{
    u32 a[BGFX_NARGS];
    memset(a, 0, sizeof a);
    a[BGFX_WORD] = 0x11020000u;
    a[BGFX_ID] = id;
    a[BGFX_POS] = fbits(pos.x), a[BGFX_POS + 1] = fbits(pos.y), a[BGFX_POS + 2] = fbits(pos.z);
    a[BGFX_ROT] = fbits(rot.x), a[BGFX_ROT + 1] = fbits(rot.y), a[BGFX_ROT + 2] = fbits(rot.z);
    a[BGFX_SCALE] = fbits(scale);
    a[BGFX_FLAGS] = 2;
    sim_emit(w, e, 0x1102, a, BGFX_NARGS);
}

// The graphic the game's status code attaches to the fighter (attachEffect: the revival platform): a 11 01 on the root, ending with the status.
void brawl_gfx_attach(World *w, const Entity *e, u32 id, f32 scale)
{
    u32 a[BGFX_NARGS];
    memset(a, 0, sizeof a);
    a[BGFX_WORD] = 0x11010000u;
    a[BGFX_ID] = id;
    a[BGFX_SCALE] = fbits(scale);
    a[BGFX_FLAGS] = 1;
    sim_emit(w, e, 0x1101, a, BGFX_NARGS);
}

// 12 0A / 12 0B (Bit Variable Set / Clear) in the effect thread: the game's effect thread is a script like any other and sets bits the status's code reads
// (Kirby's StoneStart: RA-Bit 19 asks for its sparkle). Only these two run there; the cosmetic thread otherwise runs no gameplay op.
void brawl_gfx_bit_op(World *w, Entity *e, u32 ev, const u32 *pr, u32 np)
{
    u32 code = (ev >> 16) & 0xFF;
    // (Kirby's alone for now: the other fighters' effect threads were not probed for bits the code reads)
    if (brawl_char(w, e)->base.kind != 0x05) return;
    if (np >= 1 && (code == 0x0A || code == 0x0B)) brawl_var_set_i(w, e, pr[1], code == 0x0A);
}

// An effect the game's code requests and keeps on a model node (soEffectModuleImpl::req + setPos from Model.getNodeGlobalPosition each tick: Kirby's
// StoneStart): a 11 01 on `bone` with an offset, ending with the status ().
void brawl_gfx_follow(World *w, const Entity *e, u32 id, s32 bone, Vec3 off, f32 scale)
{
    u32 a[BGFX_NARGS];
    memset(a, 0, sizeof a);
    a[BGFX_WORD] = 0x11010000u;
    a[BGFX_ID] = id;
    a[BGFX_BONE] = (u32)bone;
    a[BGFX_POS] = fbits(off.x), a[BGFX_POS + 1] = fbits(off.y), a[BGFX_POS + 2] = fbits(off.z);
    a[BGFX_SCALE] = fbits(scale);
    sim_emit(w, e, 0x1101, a, BGFX_NARGS);   // (no group flag: the code ends it itself)
}

// reqContinual (soEffectModuleImpl, 0x807A41D8): graphic `id` puffs from bone `bone` every `dist` units the bone travels, while the status lasts
// (0x110B event: presentation walks the bone, brawl_vfx.c).
void brawl_gfx_continual(World *w, const Entity *e, u32 id, s32 bone, f32 dist)
{
    u32 a[BGFX_NARGS];
    memset(a, 0, sizeof a);
    a[BGFX_WORD] = 0x110B0000u;
    a[BGFX_ID] = id;
    a[BGFX_BONE] = (u32)bone;
    a[BGFX_POS] = fbits(dist);
    sim_emit(w, e, 0x110B, a, 5);
}

// removeContinual (soEffectModuleImpl 0x807A4540): the 0x1120 event {word, graphic}; presentation stops that entity's continual of that graphic.
void brawl_gfx_continual_end(World *w, const Entity *e, u32 id)
{
    u32 a[BGFX_NARGS];
    memset(a, 0, sizeof a);
    a[BGFX_WORD] = 0x11200000u;
    a[BGFX_ID] = id;
    sim_emit(w, e, 0x1120, a, 5);
}

// A common-effect script's colour flash (soEffectModuleImpl::reqCommon(index) runs scripts of module 0x21 commands; presentation plays the ones it
// A camera quake the game's own code asks for (cmQuake::reqQuake; the shield break's landing): the 0x2111 event, args {word, 0, cmQuake kind 1..5}. Presentation only.
void brawl_gfx_quake(World *w, const Entity *e, u32 kind)
{
    u32 a[3] = { 0x21110000u, 0u, kind };
    sim_emit(w, e, 0x2111, a, 3);
}

// knows, brawl_vfx.c kFlash*): the 0x2110 event, args {word, index}.
void brawl_gfx_common_flash(World *w, const Entity *e, u32 index)
{
    u32 a[2] = { 0x21100000u, index };
    sim_emit(w, e, 0x2110, a, 2);
}

// The same for a kept script (the table entry's flag: 26, 37..40) whose remover is known, so it runs through status changes until brawl_gfx_common_remove
// (args[2] bit 0; brawl_vfx.c kCommonPrio). Claim brawl.fx.common-priority
void brawl_gfx_common_flash_keep(World *w, const Entity *e, u32 index)
{
    u32 a[3] = { 0x21100000u, index, 1u };
    sim_emit(w, e, 0x2110, a, 3);
}

// soEffectModuleImpl::removeCommon(index): ends the common script if it is the one running (the 0x2112 event, args {word, index}).
void brawl_gfx_common_remove(World *w, const Entity *e, u32 index)
{
    u32 a[2] = { 0x21120000u, index };
    sim_emit(w, e, 0x2112, a, 2);
}

void brawl_gfx_kill_all(World *w, const Entity *e)
{
    u32 a[2] = { 0x21130000u, 0 };
    sim_emit(w, e, 0x2113, a, 2);
}

bool brawl_gfx_op(World *w, Entity *e, u32 ev, const u32 *pr, u32 np)
{
    if ((ev >> 24) == 0x21) {   // 21 00 Terminate Flash Effect, 21 01 Flash Overlay Effect (r g b a), 21 02 Change Flash Overlay Color (frames r g b a):
        u32 a[7] = { ev, 0, 0, 0, 0, 0, 0 };   // the parameters resolved as integers (brawl_fxevent.h; claims brawl.fx.flash-overlay, brawl.fx.flash-light)
        u32 n = np < 6 ? np : 6;
        for (u32 i = 0; i < n; i++) a[1 + i] = (u32)pair_i(w, e, (Pair){ pr[2 * i], pr[2 * i + 1] });
        sim_emit(w, e, ev >> 16, a, ((ev >> 16) & 0xFF) == 0 ? 2 : 1 + n);
        return true;
    }
    if ((ev >> 24) != 0x11) return false;
    f32 f[24];
    s32 iv[24];
    u32 n = np < 24 ? np : 24;
    for (u32 i = 0; i < n; i++) {
        Pair pa = { pr[2 * i], pr[2 * i + 1] };
        f[i] = pair_f(w, e, pa), iv[i] = pair_i(w, e, pa);
    }
    // 11 1E Set Flashing Effect (index): the effect module's common-effect script `index` (F.L.U.D.D.'s pump max and Luigi's full Green Missile charge
    // run 26: the actions 0x117 of both fighters; 11 1F ends it, and script 26 ends itself). ref: probe reqCommon 26 from notifyEventAnimCmd
    if (((ev >> 16) & 0xFF) == 0x1E && n >= 1) {
        brawl_gfx_common_flash(w, e, (u32)iv[0]);
        return true;
    }
    brawl_gfx_event(w, e, ev, f, iv, n);
    return true;
}

static void step_thread(World *w, Entity *e, int i, f32 rate, f32 frame);
static void hb_shift(World *w, Entity *e, f32 frame);

u32 brawl_script_flow(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs)
{
    if (e->kind == SM_KIND_ARTICLE) return brawl_art_script_flow(w, e, th, op, args, nargs);
    u32 tuned[BRAWL_TUNE_ARGS];
    if (brawl_tune_active(w)) args = brawl_tune_args(w, e, op, args, nargs, tuned);   // (a hitbox command's committed arguments: brawl_tune.c)
    BrawlExt *x = brawl_ext(e);
    u32 ev = args[0], target = args[1];
    const u32 *pr = args + 2;
    u32 np = nargs >= 2 ? (nargs - 2) / 2 : 0;
    u32 module = ev >> 24, code = (ev >> 16) & 0xFF;
    s32 ti = thread_index(e, th);
    // a hitbox event the earlier-hitbox shift already ran (hb_shift): the main thread reaches the ones it ran in their order
    if (x->hb_ahead_n && ti == 0 && (op == BRAWL_SOP_HITBOX || op == BRAWL_SOP_HITBOX_MOD)) {
        if (--x->hb_ahead_n == 0) x->hb_ahead_pc = 0;
        return SM_SOP_NEXT;
    }
    // the "other" thread: flow and slope contour; its rumble and the like aren't simulated (its 0C 25 Tag Display is: the entrances' tag).
    // Mod movesets put gameplay logic there (Shovel Knight's Down Special menu, etc.): run every op for them.
    const BrawlFighterFiles *offf = brawl_fighter_by_kind(brawl_char(w, e)->base.kind);
    bool other_full = offf && offf->mod;
    if (!other_full && ti == BRAWL_THREAD_OTHER && (op == BRAWL_SOP_HITBOX || op == BRAWL_SOP_HITBOX_MOD || op == BRAWL_SOP_HURTBOX ||
                                     op == BRAWL_SOP_COLLISION || op == BRAWL_SOP_GRAB || op == BRAWL_SOP_MOTION ||
                                     op == BRAWL_SOP_INTERRUPT || op == BRAWL_SOP_KINETIC || op == BRAWL_SOP_VARIABLE ||
                                     op == BRAWL_SOP_IASA || op == BRAWL_SOP_OTHER || (op == BRAWL_SOP_FIGHTER && !(module == 0x0C && code == 0x25))))
        return SM_SOP_NEXT;
    if (sm_param_on) brawl_move_params(w, e, th, op, args, nargs);
    switch (op) {
    case BRAWL_SOP_IF:
    case BRAWL_SOP_AND:
    case BRAWL_SOP_OR:
        if (np < 1) return SM_SOP_NEXT;
        if (!brawl_requirement(w, e, pr[1], pr + 2, np - 1) && target != BRAWL_NO_TARGET) return target;
        return SM_SOP_NEXT;
    case BRAWL_SOP_SWITCH:
        if (ti >= 0 && ti < SM_SCRIPT_THREADS_MAX) {
            x->switch_value[ti] = np >= 2 ? decide_switch(w, e, pr[1], (s32)pr[3]) : 0;
            x->switch_done[ti] = 0;
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_CASE:
    case BRAWL_SOP_DEFAULT:
        // a case body runs into the next Case / Default, which ends the switch
        if (ti < 0 || ti >= SM_SCRIPT_THREADS_MAX) return SM_SOP_NEXT;
        if (x->switch_done[ti]) return switch_end(w, th, args);
        if (op == BRAWL_SOP_CASE && np >= 1 && x->switch_value[ti] != (s32)pr[1] && target != BRAWL_NO_TARGET) return target;
        x->switch_done[ti] = 1;
        return SM_SOP_NEXT;
    case BRAWL_SOP_END_SWITCH:
        if (ti >= 0 && ti < SM_SCRIPT_THREADS_MAX) x->switch_done[ti] = 0;
        return SM_SOP_NEXT;
    case BRAWL_SOP_REST:
        // a pending run of motion terms (04 02/03) holds the thread here until one of them holds
        if (ti >= 0 && ti < (s32)SM_ARRAY_COUNT(x->mterm_pc) && x->mterm_pc[ti][0]) {
            // (every run the thread passed since its last rest is a term: any holding lets it past)
            bool any = false;
            for (u32 k = 0; k < SM_ARRAY_COUNT(x->mterm_pc[0]) && x->mterm_pc[ti][k]; k++)
                any = any || motion_terms_hold(w, e, world_script(w, th->script), (u32)x->mterm_pc[ti][k] - 1);
            if (!any) {
                th->timer = 0.0F;   // run this op again next step
                x->waited |= 1u << ti;
                return SM_SOP_STOP;
            }
            memset(x->mterm_pc[ti], 0, sizeof x->mterm_pc[ti]);
        }
        // Loop Rest: skip the yield after it when this thread already waited since the last rest
        if (ti >= 0 && ti < SM_SCRIPT_THREADS_MAX && (x->waited >> ti & 1)) {
            x->waited &= ~(1u << ti);
            return target;
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_INTERRUPT:
        switch (code) {
        case 0x00:   // Change Action Status. Its id 0 and 1 (Ness's and Lucas's SpecialHiEnd, Pikachu's Thunder Jolt: "0 0" then "1 14") are the
                     // ground and the air: the Wait term is taken on the floor, the Fall term in the air (the probe: Ness's PK Thunder 2 ends in
                     // Fall_Special, not Wait, off the stage)
            add_term(e, th, np >= 1 ? (u16)pr[1] : 0);
            // (...when the action has both: a lone id 0 term is a plain term, Samus's Screw Attack takes it in the air too)
            if (np >= 1 && pr[1] < 2 && x->nlterms > 0) {
                bool both = false;
                for (u32 k = 0; k + 1 < x->nlterms; k++)
                    if ((x->lterm_group[k] & 0x3F) == x->term_group && x->lterm[k].status_id == (u16)(1u - pr[1])) both = true;
                if (both)
                    for (u32 k = 0; k < x->nlterms; k++)
                        if ((x->lterm_group[k] & 0x3F) == x->term_group && x->lterm[k].status_id < 2 && !(x->lterm_group[k] >> 6))
                            x->lterm_group[k] |= (u8)((x->lterm[k].status_id + 1) << 6);
            }
            break;
        case 0x01: add_term(e, th, 0); break;                              // Change Action
        case 0x04: break;                                                  // extra requirements: read with their term
        // 02 05 (group, status id, requirement...): a requirement added to the terms with that id already made
        // (ref: soTransitionModuleImpl::notifyEventAnimCmd 0x80781790 case 5: addGeneralTerm(group, id, args)); Meta
        // Knight's Catch_Wait override puts "never" on the common 10102 -> Throw so its own 10102 -> Throw_Kirby
        // (made after) goes (claim brawl.psa.add-general-term)
        case 0x05: add_general_term(w, e, th, pr, np); break;
        case 0x06: if (np >= 1) set_status_id(w, e, pr[1], false); break;     // Enable Action Status ID
        case 0x08: if (np >= 1) set_status_id(w, e, pr[1], true); break;      // Disable Action Status ID
        case 0x09: if (np >= 2) unable_term(w, e, pr[1], pr[3]); break;    // (group, id) off
        case 0x0A: if (np >= 1 && pr[1] < BRAWL_NGROUPS) x->groups |= 1u << pr[1]; break;
        case 0x0B: if (np >= 1 && pr[1] < BRAWL_NGROUPS) x->groups &= ~(1u << pr[1]); break;
        case 0x0C: if (np >= 1 && pr[1] < BRAWL_NGROUPS) x->term_group = (u8)pr[1]; break;   // terms go to group n
        case 0x0D: break;                                                  // Change Reading Action (pre scripts)
        default: warn_event(w, ev); break;
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_IASA:
        // 64 00 Allow Interrupt / 64 01 Disallow: the situation's standard interrupt groups
        // (claim brawl.psa.allow-interrupt)
        x->iasa = code == 0x00;
        if (code == 0x00) x->groups |= e->situation == SM_GROUND ? 0x1FEu : 0x7FE00u;
        else x->groups = 0;
        return SM_SOP_NEXT;
    case BRAWL_SOP_MOTION:
        switch (code) {
        case 0x00:   // Change Subaction (sub [, pass frame [, rate: a scalar or a float variable]])
            if (np >= 1) {
                bool pass = np >= 2 && pr[3];
                f32 rate = np >= 3 ? pair_f(w, e, (Pair){ pr[4], pr[5] }) : 1.0F;
                s32 sub = pair_i(w, e, (Pair){ pr[0], pr[1] });
                // after an action's first frame, the subaction already playing isn't restarted (the probe:
                // SpecialN's action loop asks for SpecialNEnd every frame and it plays through, while Standby
                // entered from Dead restarts the no-motion -1 it already had; claim
                // brawl.psa.change-same-subaction)
                ScriptId was = th->script;
                bool snake_keep = e->sm.frame == 0 && sub == x->motion && sub >= 0 && brawl_char(w, e)->base.kind == 0x2E;   // (Snake's SpecialS operation asks for the SpecialSStart it is in on its first frame and plays on)
                // Chef's repeat (Mr. Game & Watch): Set Animation Frame and then the same subaction over again, which the game plays from the top at that frame
                // (his action asks every frame in the other loops and these play through; claim brawl.gnw.restart)
                bool frame_set = x->frame_set && brawl_kirby_copy_code_kind(w, e) == 0x12;   // (and Kirby's copy of it)
                x->frame_set = 0;
                bool restart = sub != x->motion || (e->sm.frame == 0 && !snake_keep) || frame_set;
                // ...unless one of the requirements that follow it (04 01 / 04 02 / 04 03: each a term on the
                // change, soMotionModuleImpl::notifyEventAnimCmd 0x80723FBC cases 1-2 adding it to the term module)
                // holds now: the term re-applies the change and the same subaction starts over (the probe: Fox's
                // SpecialNLoop asks for itself on its animation's end and replays, tests/brawl/proj_laser_repeat;
                // claim brawl.psa.change-same-subaction). An action loop asks every frame, so checking its terms
                // when it asks stands in for the term module's own check.
                if (!restart) {
                    const Script *sc = world_script(w, th->script);
                    u32 nx = th->pc + 1 + SM_SCRIPT_NARGS(sc->words[th->pc]);
                    bool term = false, any = false;
                    while (!restart && nx + 3 < sc->nwords && SM_SCRIPT_OP(sc->words[nx]) == SOP_GAME &&
                           sc->words[nx + 1] == BRAWL_SOP_MOTION) {
                        u32 nev = sc->words[nx + 2], nn = SM_SCRIPT_NARGS(sc->words[nx]);
                        u32 nnp = nn >= 3 ? (nn - 3) / 2 : 0, nc = (nev >> 16) & 0xFF;
                        if ((nev >> 24) != 0x04 || nc < 0x01 || nc > 0x03) break;
                        bool r = nnp >= 1 && nx + 4 + 2 * nnp <= sc->nwords &&
                                 brawl_requirement(w, e, sc->words[nx + 5], &sc->words[nx + 6], nnp - 1);
                        if (nc != 0x03 || !any) {   // 04 01 / 04 02 start a term, 04 03 adds to it
                            if (any && term) restart = true;
                            term = r;
                            any = true;
                        } else {
                            term = term && r;
                        }
                        nx += 1 + nn;
                    }
                    if (any && term) restart = true;
                }
                if (restart) brawl_change_motion(w, e, sub, pass ? x->frame : 0.0F, rate);
                // a subaction's own thread changing its subaction (mods' looping idles) was replaced by the new
                // one's: this thread's next op is gone (its first step comes at the fix position's end)
                if ((ti == 0 || ti == BRAWL_THREAD_OTHER) &&
                    th->script != was)
                    return SM_SOP_STOP;
            }
            return SM_SOP_NEXT;
        case 0x01: case 0x02: case 0x03: {   // the motion's transition terms: the thread goes on, and rests at its next Loop Rest
            // until one holds (motion_terms_hold). A run of them: each 04 02 starts a term, each 04 03 (Extra) adds a
            // requirement to the term before it; any term holding lets the thread past its rest (the probe: Fox's
            // Illusion asks for SpecialSStart with "in the air" or "animation end" and moves on at its end on the
            // ground; Attack's 04 02 + 04 03 is one term; Meta Knight's SpecialNEnd sets its status ids after its
            // terms, and they hold: tests/brawl/sp_metaknight_tornado_mash; claim brawl.psa.subaction-term)
            const Script *sc = world_script(w, th->script);
            u32 at = th->pc, end = th->pc;
            while (at + 3 < sc->nwords && SM_SCRIPT_OP(sc->words[at]) == SOP_GAME && sc->words[at + 1] == BRAWL_SOP_MOTION) {
                u32 nev = sc->words[at + 2], nn = SM_SCRIPT_NARGS(sc->words[at]);
                u32 nc = (nev >> 16) & 0xFF;
                if ((nev >> 24) != 0x04 || nc < 0x01 || nc > 0x03) break;
                end = at;
                at += 1 + nn;
            }
            if (ti >= 0 && ti < (s32)SM_ARRAY_COUNT(x->mterm_pc)) {
                u32 k = 0;
                while (k + 1 < SM_ARRAY_COUNT(x->mterm_pc[0]) && x->mterm_pc[ti][k]) k++;   // (a run a rest has not consumed yet stays: Snake's AppealWait)
                x->mterm_pc[ti][k] = (u16)(th->pc + 1);
            }
            return end + 1 + SM_SCRIPT_NARGS(sc->words[end]);   // past the run
        }
        case 0x06:   // Set Animation Frame
            // (a subaction this very action script started has run its first step by now: soMotionModuleImpl::changeMotion
            // steps its main thread at frame 0, before the frame is set; its waits count from there. Yoshi's SpecialAirLw
            // starts at frame 20 and never makes the frame-19 hitbox, the ground one's staying in force; claim brawl.psa.change-motion-frame0)
            if (x->main_fresh) {
                x->main_fresh = 0;   // (cleared first: a mod script asking for this from its own frame-0 step must not step it again)
                step_thread(w, e, 0, 1.0F, x->frame);
                hb_shift(w, e, x->frame);
            }
            if (np >= 1) brawl_set_motion_frame(w, e, pair_f(w, e, (Pair){ pr[0], pr[1] }));
            x->frame_set = 1;
            return SM_SOP_NEXT;
        case 0x14:   // Set Animation & Timer Frame
            if (np >= 1) {
                // the frame and the subaction's timer restart; not a motion change: a blend running
                // goes on, none starts (the probe's Wait1 replays show no blend)
                s32 m2 = x->motion2;
                f32 f2 = x->frame2, r2 = x->rate2, e2 = x->end2, wt = x->weight, wr = x->weight_rate;
                u8 l2 = x->loop2;
                brawl_change_motion(w, e, x->motion, as_scalar(pr[1]), x->rate);
                x->motion2 = m2, x->frame2 = f2, x->rate2 = r2, x->end2 = e2, x->weight = wt, x->weight_rate = wr;
                x->loop2 = l2;
            }
            return SM_SOP_NEXT;
        case 0x07:   // Frame Speed Modifier (a value or a variable: Meta Knight's spin starts at IC-Basic 4002)
            if (np >= 1) x->rate = pair_f(w, e, (Pair){ pr[0], pr[1] });
            return SM_SOP_NEXT;
        case 0x0A:   // add the 2nd animation (soMotionModuleImpl::add2ndAnimChr: Snake's aim, SpecialSOperation over SpecialSStart; asked
                     // every frame of the loop, a no-op when it is already there; its frame and weight are the status's own code)
            if (np >= 1) {
                s32 m = pair_i(w, e, (Pair){ pr[0], pr[1] });
                if (x->motion2 != m) {
                    x->motion2 = m;
                    x->frame2 = 0.0F;
                    x->rate2 = 0.0F;
                    x->end2 = brawl_motion_end(w, e, m);
                    x->loop2 = 0;
                    x->weight = 1.0F;
                    x->weight_rate = 0.0F;
                }
            }
            return SM_SOP_NEXT;
        case 0x0B:   // (its companion: the 2nd animation's rate, set by the status's code here)
            return SM_SOP_NEXT;
        default:
            warn_event(w, ev);
            return SM_SOP_NEXT;
        }
    case BRAWL_SOP_VARIABLE:
        if (np < 1) return SM_SOP_NEXT;
        // (Mr. Game & Watch: a bit a part-way start passes isn't set again. Chef landing from the air at frame 31 of SpecialAirN goes on in SpecialN without a
        // second food from its frame-17 RA-Bit 17; tests/brawl/sp_gnw_chef_air, claim brawl.gnw.catch-up-bits)
        if (th->fast_forward && (th->timer < 0.0F || (th->timer == 0.0F && brawl_char(w, e)->base.kind == 0x23)) && (code == 0x0A || code == 0x0B) && (brawl_kirby_copy_code_kind(w, e) == 0x12 || brawl_char(w, e)->base.kind == 0x23)) return SM_SOP_NEXT;   // (R.O.B.: the frame it is caught up to too, the old thread made that frame's bits this tick: Robo Beam landing in its frame 24 sets RA-Bit 19 once, claim brawl.rob.beam-land)
        //   // (and R.O.B.'s Arm Rotor landing: its frame-1 RA-Bit 20, the push, isn't set again; claim brawl.rob.arm-land)
        switch (code) {
        case 0x00: if (np >= 2) brawl_var_set_i(w, e, pr[3], pair_i(w, e, (Pair){ pr[0], pr[1] })); break;
        case 0x01: if (np >= 2) brawl_var_set_i(w, e, pr[3], brawl_var_get_i(w, e, pr[3]) + pair_i(w, e, (Pair){ pr[0], pr[1] })); break;
        case 0x02: if (np >= 2) brawl_var_set_i(w, e, pr[3], brawl_var_get_i(w, e, pr[3]) - pair_i(w, e, (Pair){ pr[0], pr[1] })); break;
        case 0x03: brawl_var_set_i(w, e, pr[1], brawl_var_get_i(w, e, pr[1]) + 1); break;
        case 0x04: brawl_var_set_i(w, e, pr[1], brawl_var_get_i(w, e, pr[1]) - 1); break;
        case 0x06: if (np >= 2) brawl_var_set_f(w, e, pr[3], pair_f(w, e, (Pair){ pr[0], pr[1] })); break;
        case 0x07: if (np >= 2) brawl_var_set_f(w, e, pr[3], brawl_var_get_f(w, e, pr[3]) + pair_f(w, e, (Pair){ pr[0], pr[1] })); break;
        case 0x08: if (np >= 2) brawl_var_set_f(w, e, pr[3], brawl_var_get_f(w, e, pr[3]) - pair_f(w, e, (Pair){ pr[0], pr[1] })); break;
        case 0x0A: brawl_var_set_i(w, e, pr[1], 1); break;
        case 0x0B: brawl_var_set_i(w, e, pr[1], 0); break;
        // ref: soWorkManageModuleImpl::notifyEventAnimCmd (0x807ACE74): 12 05 random int, 12 09 random float,
        // 12 0D / 0E int multiply / divide, 12 0F / 10 float multiply / divide, 12 11 / 12 absolute value (source in arg 0, dest last)
        case 0x05:
            if (np >= 3) {
                s32 a = pair_i(w, e, (Pair){ pr[0], pr[1] }), b = pair_i(w, e, (Pair){ pr[2], pr[3] });
                if (a > b) { s32 t = a; a = b; b = t; }
                u32 r = rng_gameplay(w, entity_index(w, e), "psa_irand", (u32)((s64)b - a + 1));
                brawl_var_set_i(w, e, pr[5], a + (s32)r);
            }
            break;
        case 0x09:
            if (np >= 3) {
                f32 a = pair_f(w, e, (Pair){ pr[0], pr[1] }), b = pair_f(w, e, (Pair){ pr[2], pr[3] });
                if (a > b) { f32 t = a; a = b; b = t; }
                f32 r = (f32)rng_gameplay(w, entity_index(w, e), "psa_frand", 65536u) / 65536.0F;
                brawl_var_set_f(w, e, pr[5], a + (b - a) * r);
            }
            break;
        case 0x0D: if (np >= 2) brawl_var_set_i(w, e, pr[3], brawl_var_get_i(w, e, pr[3]) * pair_i(w, e, (Pair){ pr[0], pr[1] })); break;
        case 0x0E:
            if (np >= 2) {
                s32 d = pair_i(w, e, (Pair){ pr[0], pr[1] });
                if (d) brawl_var_set_i(w, e, pr[3], brawl_var_get_i(w, e, pr[3]) / d);
            }
            break;
        case 0x0F: if (np >= 2) brawl_var_set_f(w, e, pr[3], brawl_var_get_f(w, e, pr[3]) * pair_f(w, e, (Pair){ pr[0], pr[1] })); break;
        case 0x10:
            if (np >= 2) {
                f32 d = pair_f(w, e, (Pair){ pr[0], pr[1] });
                if (d != 0.0F) brawl_var_set_f(w, e, pr[3], brawl_var_get_f(w, e, pr[3]) / d);
            }
            break;
        case 0x11: if (np >= 2) { s32 v = pair_i(w, e, (Pair){ pr[0], pr[1] }); brawl_var_set_i(w, e, pr[3], v < 0 ? -v : v); } break;
        case 0x12: if (np >= 2) brawl_var_set_f(w, e, pr[3], sm_absf(pair_f(w, e, (Pair){ pr[0], pr[1] }))); break;
        // P+Ex on-the-fly attribute range modification: 12 20..24 (value, BBBAAA packed): the float attributes
        // AAA..BBB (inclusive) are set / added to / subtracted from / multiplied / divided
        case 0x20: case 0x21: case 0x22: case 0x23: case 0x24:
            if (np >= 2) {
                f32 v = pair_f(w, e, (Pair){ pr[0], pr[1] });
                u32 r = pr[3];
                s32 a = (s32)(r & 0xFFF), b = (s32)((r >> 12) & 0xFFF);
                if (b > 116) b = 116;
                for (s32 i = a; i <= b && i <= 116; i++) {
                    s32 k = i;
                    f32 old = ic_basic_f_raw(w, e, 3000 + k);
                    f32 nv = old;
                    switch (code) {
                    case 0x20: nv = v; break;
                    case 0x21: nv = old + v; break;
                    case 0x22: nv = old - v; break;
                    case 0x23: nv = old * v; break;
                    default: nv = v != 0.0F ? old / v : old; break;
                    }
                    s32 slot = -1;
                    for (s32 j = 0; j < x->nattr_ov; j++) if (x->attr_ov_idx[j] == k) { slot = j; break; }
                    if (slot >= 0) x->attr_ov_val[slot] = nv;
                    else if (x->nattr_ov < (s32)SM_ARRAY_COUNT(x->attr_ov_idx)) {
                        slot = x->nattr_ov++;
                        x->attr_ov_idx[slot] = (s16)k;
                        x->attr_ov_val[slot] = nv;
                    }
                    if (i >= b) break;
                }
            }
            break;
        // P+Ex maths (Source/Community/PSA/Maths.asm): 12 50..57 sin, cos, asin, acos, atan2, sqrt, pow, getPI
        case 0x50: case 0x51:
            if (np >= 2) {
                f32 s, c;
                brawl_sincos_rad(pair_f(w, e, (Pair){ pr[0], pr[1] }), &s, &c);
                brawl_var_set_f(w, e, pr[3], code == 0x50 ? s : c);
            }
            break;
        case 0x52: if (np >= 2) brawl_var_set_f(w, e, pr[3], brawl_asinf(pair_f(w, e, (Pair){ pr[0], pr[1] }))); break;
        case 0x53: if (np >= 2) brawl_var_set_f(w, e, pr[3], brawl_acosf(pair_f(w, e, (Pair){ pr[0], pr[1] }))); break;
        case 0x54:
            if (np >= 3) {
                f32 a = pair_f(w, e, (Pair){ pr[0], pr[1] }), b = pair_f(w, e, (Pair){ pr[2], pr[3] });
                brawl_var_set_f(w, e, pr[5], brawl_atan2_rad(b, a));   // atan2(arg1, arg0) as the P+Ex command's f2/f1 order
            }
            break;
        case 0x55: if (np >= 2) { f32 v = pair_f(w, e, (Pair){ pr[0], pr[1] }); brawl_var_set_f(w, e, pr[3], v > 0.0F ? sm_sqrtf(v) : 0.0F); } break;
        case 0x56:
            if (np >= 3) {
                f32 a = pair_f(w, e, (Pair){ pr[0], pr[1] }), b = pair_f(w, e, (Pair){ pr[2], pr[3] });
                brawl_var_set_f(w, e, pr[5], brawl_powf(b, a));   // pow(arg1, arg0)
            }
            break;
        case 0x57: brawl_var_set_f(w, e, pr[1], 3.1415927F); break;
        default: warn_event(w, ev); break;
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_THREAD:
        switch (code) {
        case 0x00:
            if (np >= 2 && pr[3] != BRAWL_NO_TARGET) start_loop(w, e, th, pr[1], pr[3]);
            else warn_event(w, ev);
            break;
        case 0x01:
            if (np >= 1) stop_thread(e, pr[1], 0x04);
            else warn_event(w, ev);
            break;
        case 0x05:
            if (np >= 2 && pr[3] != BRAWL_NO_TARGET) start_independent(w, e, th, pr[1], pr[3]);
            else warn_event(w, ev);
            break;
        case 0x06:
            if (np >= 1) stop_thread(e, pr[1], 0x10);
            else warn_event(w, ev);
            break;
        case 0x07:
            if (np >= 2) set_thread_type(x, pr[1], pr[3]);
            else warn_event(w, ev);
            break;
        default: warn_event(w, ev); break;
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_CONTROLLER:
        switch (code) {
        case 0x00: x->pad.flick[0] = 254; x->pad.flick_dir[0] = 0; break;    // ResetFlickX
        case 0x01: x->pad.flick[1] = 254; x->pad.flick_dir[1] = 0; break;    // ResetFlickY
        case 0x02: x->pad.trigger = 0; break;                                 // ResetTrigger
        case 0x06: break;                                                     // Controller 06 (soControllerModuleImpl::notifyEventAnimCmd 0x80763DA0: no-op)
        case 0x0C: x->log_count = -1; break;                                  // ClearLog
        default: warn_event(w, ev); break;
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_POSTURE:
        // (an lr change a part-way start passes isn't made: Meta Knight's SpecialAirLw landing into SpecialLw at frame 5
        // keeps the facing its frame 1 turned, not turned back; claim brawl.psa.catch-up-attacks)
        if (th->fast_forward && th->timer < 0.0F) return SM_SOP_NEXT;
        // ref: soPostureModuleImpl::notifyEventAnimCmd (0x8072E8F4): 05 00 reverseLr, 05 01 / 05 02 lr -1 / +1,
        // 05 03 setStickLR(arg, default 0: the stick past it either way turns the fighter to it; Fox's Illusion),
        // 05 04 updateRotYLr (the model's facing, rotYLr = lr), 05 0C reverseRotYLr. Claims brawl.psa.posture,
        // brawl.posture.rot-ylr: lr changes alone leave the model drawn the old way (rot_lr) until a status change
        // or 05 04.
        {
            s32 was = e->posture.facing;
            if (code <= 0x03 && !x->rot_lr_on) x->rot_lr_on = 1, x->rot_lr = (s8)was;
            if (code == 0x04) x->rot_lr_on = 0;
            else if (code == 0x0C) {
                x->rot_lr = (s8)-(x->rot_lr_on ? x->rot_lr : was);
                x->rot_lr_on = 1;
            } else if (code == 0x00) e->posture.facing = -e->posture.facing;
            else if (code == 0x01 || code == 0x02) e->posture.facing = code == 0x01 ? -1 : 1;
            else if (code == 0x03) {
                f32 d = np >= 1 ? pair_f(w, e, (Pair){ pr[0], pr[1] }) : 0.0F;
                if (x->pad.stick[0] > d) e->posture.facing = 1;
                else if (x->pad.stick[0] < -d) e->posture.facing = -1;
            } else if (code == 0x06) {
                // Rotate Character Model (soPostureModuleImpl): a model rotation (presentation only; the physics
                // facing and lr are unchanged)
            } else if (code != 0x04 && code != 0x0C) warn_event(w, ev);
            if (x->rot_lr_on && x->rot_lr == e->posture.facing) x->rot_lr_on = 0;
            // (the uniq process's onChangeLr: Marth's Dolphin Slash drops its tilt)
            if (e->posture.facing != was) brawl_special_lr_changed(w, e, x->status);
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_GROUND:
        // 08 00 Set Edge Slide: soGroundModuleImpl::setCorrect. The movement statuses all run off edges here;
        // the kind is kept for Correct_Air_Passable (6: Pass's script), which passes drop-through floors
        // (R.O.B.'s Arm Rotor landing: the ground SpecialS started part-way passes its frame-0 air correction; the probe's landing stays on the floor;
        // claim brawl.rob.arm-land)
        if (code == 0x00 && np >= 1 && !(th->fast_forward && th->timer < 0.0F && brawl_char(w, e)->base.kind == 0x23)) x->correct = (u8)pr[1];
        // 08 02 Edge Interaction (soGroundModuleImpl::selectCliffHangData): the hang data entry the ledge check's box comes from
        // (Zero Suit Samus's Plasma Whip and Wire pick her large ones, RA-Basic 2 = 2 / 3; the status change puts entry 0 back;
        // claim brawl.zss.cliff-box)
        if (code == 0x02 && np >= 1) {
            s32 sel = pair_i(w, e, (Pair){ pr[0], pr[1] });
            if (sel >= 0 && sel < 4) x->cliff_sel = (u8)sel;
        }
        // 08 07 (Pass's script): soGroundModuleImpl::ignoreTouchLine(8, ...) (0x8073327c) makes the floor line
        // touched the collision status's ignored line (grCollStatus::setIgnoreLine); brawl_env_update lets it go
        // once the body is clear of it. Claim brawl.pass.ignore-line.
        if (code == 0x07 && e->coll.floor_line >= 0) e->coll.ignore_line = e->coll.floor_line;
        return SM_SOP_NEXT;
    case BRAWL_SOP_COSMETIC:
        // 0B 02 Visibility (soVisibilityModule: the whole model on / off; Meta Knight's Dimensional Cape hides him from
        // SpecialLwStart's frame 12 until he reappears; the actions' exit scripts turn it back on): drawn or not
        if ((ev >> 16) == 0x0B02 && np >= 1) x->hidden = pr[1] == 0;
        // 0B 00 Model Changer (switch, group): the visibility state stays with the model across subactions (ref: soVisibilityModuleImpl::set; claim brawl.model.changer-persists)
        if ((ev >> 16) == 0x0B00 && np >= 2 && pr[1] < 8 && pr[3] < 255) x->vis_ev[pr[1]] = (u8)(pr[3] + 1);
        // 0B 01 (switch, group): setStatusDefault(switch, group, 1), the group the switch takes now and at every status change, on every model of the fighter
        // (the switch is the same one 0B 00 sets: the references of the visibility data are the models, not the events). Meta Knight's cape (0), wings (1)
        // or neither (2) and Pit's weapons are all 0B 01. 0B 03 (switch) sets the switch back to that default. ref: soVisibilityModuleImpl::notifyEventAnimCmd
        // (0x80766288, types 1 and 3), setStatusDefault (0x80765EA4); claim brawl.model.visibility-ref
        if ((ev >> 16) == 0x0B01 && np >= 2 && pr[1] < 8 && pr[3] < 255) x->vis_ev[pr[1]] = x->vis_def[pr[1]] = (u8)(pr[3] + 1);
        if ((ev >> 16) == 0x0B03 && np >= 1 && pr[1] < 8) x->vis_ev[pr[1]] = x->vis_def[pr[1]];
        // 1A 00 Screenshake (n): cmQuake::reqQuake from the script, the camera shake of Ganondorf's specials, Warlock Punch, ... (kind 1 weak, 2 strong;
        // the probe's cmReqQuake row on the event's tick; claim brawl.fx.screenshake). Presentation only.
        if ((ev >> 16) == 0x1A00 && np >= 1) {
            if (e->kind == SM_KIND_FIGHTER && brawl_cext(e)->status == 0x8A) return SM_SOP_NEXT;   // (Slip_Down: the hit's own quake, brawl_damage.c)
            if (th->timer <= -1.0F) return SM_SOP_NEXT;   // (the wait was passed before the thread started, as in a motion taken over mid-way: Wario's Waft air twin takes over mid-motion and the game shakes once, claim brawl.wario.waft-flash)
            s32 kind = pair_i(w, e, (Pair){ pr[0], pr[1] });
            // ref: notifyEventAnimCmd (camera group, type 0) -> soCameraModuleSimple::reqQuake(type) -> cmQuake kind {3, 4, 5, 1, 2}[type]
            u32 a[3] = { 0x21110000u, 0u, kind >= 0 && kind < 5 ? (u32[]){ 3, 4, 5, 1, 2 }[kind] : 4u };
            sim_emit(w, e, 0x2111, a, 3);
            return SM_SOP_NEXT;
        }
        if (brawl_gfx_op(w, e, ev, pr, np)) return SM_SOP_NEXT;   // graphic effects: the parameters resolved (brawl_fxevent.h)
        sim_emit(w, e, ev >> 16, args, nargs < SM_EVENT_ARGS ? nargs : SM_EVENT_ARGS);
        return SM_SOP_NEXT;
    case BRAWL_SOP_LOOP_REST:
        return SM_SOP_NEXT;
    case BRAWL_SOP_OTHER:
        if (module == 0x13) {   // ref: ftComboModuleImpl::notifyEventAnimCmd (0x8085AB50): 13 00 set, 13 01 clear
            if (code == 0x00) combo_set(w, e, np >= 1 ? (s32)pr[1] : 0);
            else if (code == 0x01) combo_clear(x);
            return SM_SOP_NEXT;
        }
        if (module == 0x0F && code == 0x03 && np >= 2) {   // ref: soLinkModuleImpl::notifyEventAnimCmd: 0F 03 (index, event) = sendEventParents
            if (brawl_wario_to_bike(w, e, (s32)pr[1], (s32)pr[3])) return SM_SOP_NEXT;   // (Wario's script talking to his bike, link 6)
            brawl_link_event_parent(w, e, (s32)pr[3]);   // (Donkey Kong's cargo victim asks to be let go with event 1107; claim brawl.donkey.cargo-victim)
            return SM_SOP_NEXT;
        }
        if (module == 0x65 && code == 0x2C && brawl_poke_event(w, e, code)) return SM_SOP_NEXT;   // Charizard's Rock Smash: the rock is struck (brawl_ft_poke.c)
        // (R.O.B.'s Arm Rotor: the ground SpecialS takes off at its frame 0, and the action loop starts it again part-way on landing: the passed
        // take-off is not made, the probe's landing stays on the ground; claim brawl.rob.arm-land)
        if (module == 0x09 && code == 0x00 && th->fast_forward && th->timer < 0.0F && brawl_char(w, e)->base.kind == 0x23) return SM_SOP_NEXT;
        // ref: soTurnModuleImpl::notifyEventAnimCmd (0x807748E8): 20 00 (variable, [flag]) = set(the table the variable gives, the flag, default 1: turn lr
        // round), 20 01 = end. The only vanilla use is Item_Lift_Turn's 20 00 IC-Basic 43028: the common 8-step table (34.6 .. 180), the Cape hit's;
        // the probe's sp_items_bike_walk turns lr on the third update and leaves the status after the eighth (claim brawl.item.heavy-walk)
        if (module == 0x20 && code == 0x00 && np >= 1) {
            brawl_turn_set(e, 2);
            return SM_SOP_NEXT;
        }
        if (module == 0x20 && code == 0x01) {
            brawl_turn_end(e);
            return SM_SOP_NEXT;
        }
        // Physics 01 (0x8071D9D0) / Module19 01 (0x807C14C0) clear a module flag the common scripts set; no
        // movement or attack effect we model
        if ((module == 0x17 || module == 0x19) && code == 0x01) return SM_SOP_NEXT;
        if (module == 0x09 && code == 0x00 && np >= 1) {   // ref: soSituationModuleImpl::notifyEventAnimCmd (0x8074041C):
            u32 k = pr[1];                                  // 09 00 n = setKind(n) (Marth's Dolphin Slash takes off)
            brawl_set_situation(w, e, k == 2 ? SM_AIR : k == 1 ? SM_LEDGE : SM_GROUND);
            return SM_SOP_NEXT;
        }
        warn_event(w, ev);
        return SM_SOP_NEXT;
    case BRAWL_SOP_HITBOX:
        if (th->fast_forward && th->timer < 0.0F) return SM_SOP_NEXT;   // passed while catching up (brawl_change_motion)
        // (R.O.B.'s Arm Rotor: the action loop turns SpecialS into SpecialAirS at frame 1 on the frame the old one made its hitboxes; the new script's frame-1
        // hitboxes, due exactly at the frame it starts at, are not made either: the probe keeps the old ones; claim brawl.rob.arm-air)
        if (th->fast_forward && th->timer == 0.0F && brawl_char(w, e)->base.kind == 0x23) return SM_SOP_NEXT;
        brawl_psa_collision(w, e, ev, pr, np);
        return SM_SOP_NEXT;
    case BRAWL_SOP_HITBOX_MOD:
    case BRAWL_SOP_HURTBOX:
    case BRAWL_SOP_COLLISION:
        // (a Body Collision passed while catching up sets the state without its flash: Zelda landing in Nayru's Love at frame 32 makes no second
        // common script 0 for the 06 05 2 / 06 05 0 pair she already ran in the air, probe sp_zelda_nayru_air; claim brawl.psa.catch-up-body)
        if (module == 0x06 && code == 0x05 && th->fast_forward && th->timer < 0.0F && np >= 1) {
            e->hit.body.state = (u8)pr[1];
            return SM_SOP_NEXT;
        }
        brawl_psa_collision(w, e, ev, pr, np);
        return SM_SOP_NEXT;
    case BRAWL_SOP_KINETIC:
        // (a Set/Add Momentum (0E 08) a part-way start passes isn't made: Ike's Quick Draw landing in the ground SpecialSAttack at
        // frame 18 keeps the speed its air attack had, not the frame-0 momentum of 1; claim brawl.psa.catch-up-attacks)
        if (module == 0x0E && code == 0x08 && th->fast_forward && th->timer < 0.0F) return SM_SOP_NEXT;
        // (R.O.B.'s Arm Rotor landing: nor is the passed 0E 00 10 of the ground SpecialS's frame 0; the probe keeps the air energies a tick; claim brawl.rob.arm-land)
        if (module == 0x0E && code == 0x00 && th->fast_forward && th->timer < 0.0F && brawl_char(w, e)->base.kind == 0x23) return SM_SOP_NEXT;
        // 0E nn: soKineticModuleImpl::notifyEventAnimCmd (0x80792B40). 0E 00: case 0, changeKinetic(arg)
        // (changeKinetic 0x80791BD8 only stores the type; the energies change when it differs from the one in
        // force: an action loop asking for its type every frame leaves them be; claim brawl.ke.same-type)
        if (module == 0x0E && code == 0x00 && np >= 1) {
            if ((s32)pr[1] != x->kinetic_asked) brawl_change_kinetic(w, e, (s32)pr[1]);
        }
        else if (module == 0x0E && code == 0x01 && np >= 2) add_speed(w, e, pair_f(w, e, (Pair){ pr[0], pr[1] }), pair_f(w, e, (Pair){ pr[2], pr[3] }));
        // 0E 02 [n]: energy n's speed cleared; 0E 03 [a]: the speeds of attribute a's energies (clearSpeed: 1 the main
        // ones, motion to stop; -1 or none: all); 0E 04 / 05 n: energy n on / off (its "+5" bit; the speed stays):
        // Meta Knight's SpecialLwEnd turns gravity on and the controller off. 0E 08 (x, y, z [, a]): attribute a's
        // speeds cleared (none: all), then x (along the facing) and y added as 0E 01 does (his SpecialAirSEnd's
        // bounce). 0E 06 / 07 (suspend / resume) aren't read here.
        else if (module == 0x0E && (code == 0x02 || code == 0x03 || code == 0x08)) {
            s32 a = code == 0x08 ? (np >= 4 ? (s32)pr[7] : -1) : (np >= 1 ? (s32)pr[1] : -1);
            for (int i = 0; i < BRAWL_KE_COUNT; i++) {
                bool hit = code == 0x02 ? (np < 1 || a == i) : (a == 1 ? i <= BRAWL_KE_STOP : true);
                if (hit) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
            }
            if (code == 0x08 && np >= 2) add_speed(w, e, pair_f(w, e, (Pair){ pr[0], pr[1] }), pair_f(w, e, (Pair){ pr[2], pr[3] }));
        } else if (module == 0x0E && (code == 0x04 || code == 0x05) && np >= 1 && pr[1] < BRAWL_KE_COUNT) {
            if (code == 0x04) {
                // (the game's energies keep the parameters of their last reset through a kinetic change, which only
                // clears and disables them: gravity turned back on falls by the fighter's gravity; Meta Knight's
                // SpecialAirLwB at frame 20. Ours clears them, so they come back here; claim brawl.ke.enable-params)
                if (pr[1] == BRAWL_KE_GRAVITY && x->en[BRAWL_KE_GRAVITY].accel[1] == 0.0F) brawl_gravity_params(w, e);
                x->en_on |= 1u << pr[1];
            }
            else x->en_on &= ~(1u << pr[1]);
        } else if (module == 0x17 && code == 0x01) {
            // Physics 01: clears the module's flag (no movement effect modelled)
        } else if (module == 0x0E && (code == 0x06 || code == 0x07) && np >= 1 && pr[1] < BRAWL_KE_COUNT && (brawl_char(w, e)->base.kind == 0x0E || brawl_char(w, e)->base.kind == 0x18 || brawl_char(w, e)->base.kind == 0x23 || x->status == 0x7E || (brawl_fighter_by_kind(brawl_char(w, e)->base.kind) && brawl_fighter_by_kind(brawl_char(w, e)->base.kind)->mod))) {   // (Sheik's, Zero Suit Samus's and R.O.B.'s bair, and the common Miss_Foot's control energy for its first 8 frames (the probe's Nana, sp_popo_nana_ledge; claim brawl.slip.miss-foot): the other fighters' are unread and unprobed; the mods' scripts use it)
            // 0E 06 / 07 n: energy n suspended / resumed ("Disallow Certain Movements": Sheik's down air sets the control energy's speed and it holds, no
            // friction, to the frame it resumes it; the probe, claim brawl.ke.suspend): its update is skipped, its speed still counts
            if (code == 0x06) x->ke_susp |= (u8)(1u << pr[1]);
            else x->ke_susp &= (u8)~(1u << pr[1]);
        } else warn_event(w, ev);
        return SM_SOP_NEXT;
    case BRAWL_SOP_GRAB:
        brawl_psa_grab(w, e, ev, pr, np);
        return SM_SOP_NEXT;
    case BRAWL_SOP_SLOPE:
        brawl_psa_slope(w, e, ev, pr, np);
        return SM_SOP_NEXT;
    case BRAWL_SOP_ARTICLE:
        // (an article a part-way start passes isn't made either: Pikachu landing in SpecialAirN at frame 54 goes on in
        // SpecialN without a second Thunder Jolt from its frame 18; claim brawl.psa.catch-up-attacks)
        if (th->fast_forward && th->timer < 0.0F && ((ev >> 16) & 0xFF) == 0x00) return SM_SOP_NEXT;
        brawl_psa_article(w, e, ev, pr, np);
        if (((ev >> 16) & 0xFF) == 0x0C && np >= 2) {   // Article Frame Speed (article, rate: a value or a float variable): the article's motion rate
            brawl_art_set_rate(w, e, (u32)pr[1], pair_f(w, e, (Pair){ pr[2], pr[3] }));
        }
        brawl_sound_article(w, e, ev, pr, np);   // its sfx thread (cosmetic)
        return SM_SOP_NEXT;
    case BRAWL_SOP_FIGHTER:
        if (module == 0x0C && code == 0x05 && brawl_form_terminate(w, e)) return SM_SOP_NEXT;   // (Zelda's and Sheik's transformation: brawl_players.c)
        // 0C 1C (log kind, log id, force): ref: Fighter::notifyEventAnimCmd (0x8083E4B8) ->
        // ftLogTransactor::resetLogActionInfo (0x808E0E48): kind 2 starts a new attack (its serial and power
        // multiplier; Fox's SpecialNLoop replay)
        if (module == 0x0C && code == 0x1C && np >= 2 && pr[1] == 2) brawl_pow_mul_reset_ex(w, e, true);
        // 0C 09 Allow/Disallow Ledgegrab: the argument is the new cliff check kind (ref: Fighter::notifyEventAnimCmd 0x8083E4B8,
        // code 9: enable/unableTransitionTermGroup(G_Chk_Air_Cliff) by nonzero, then soGroundModuleImpl::setCliffCheck(kind, 0)):
        // 0 switches the catch off, 1/2 are the front / both-sides checks without the drop condition of kinds 3/4 (Fox's and
        // Falcon's specials; claims brawl.psa.ledge-allow, brawl.cliff.psa-kind)
        // 0C 25 Tag Display (bool): ref: Fighter::notifyEventAnimCmd (0x8083E4B8) type 37: LA-Bit 28 (Name_Cursor) = the argument. The entrances turn
        // the tag off while the fighter is away (Fox's Arwing to frame 38, Mario's pipe to 29, Wario's bike to 68); the HUD reads it (hud.c). Claim brawl.entry.tag-display
        if (module == 0x0C && code == 0x25 && np >= 1) x->tag_off = pr[1] == 0;
        // 0C 2B (the techs' and wall jumps' first event): ref: Fighter::notifyEventAnimCmd type 43: the hitstun (LA-Basic 56), the combo's
        // hit count and damage (LA-Basic 44, LA-Float 13) and the fly-reflect count (LA-Basic 61) go to 0 (claim brawl.wall.tech-reset)
        if (module == 0x0C && code == 0x2B) {
            x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] = 0;
            x->la_int[44] = 0;
            x->la_float[13] = 0.0F;
            x->la_int[61] = 0;
        }
        if (module == 0x0C && code == 0x09 && np >= 1) {
            x->cliff_check = (u8)(pr[1] & 7);
            if (x->cliff_check) x->groups |= 1u << 10;
            else x->groups &= ~(1u << 10);
        }
        // 0C 04 (StageObject::notifyEventAnimCmd 0x80710C84, case 4): Situation.setKind(air), Ground.setCorrect(5): a ground
        // special takes off (Mario's and Luigi's Super Jump Punch; claim brawl.psa.takeoff)
        if (module == 0x0C && code == 0x04 && brawl_uniq_for(w, e)) {   // (for the ported fighters: the unported ones would change)
            brawl_set_situation(w, e, SM_AIR);
            x->correct = 5;
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_DAMAGE:
        // 1E 00 Super/Heavy Armor (kind, tolerance): ref: ftDamageTransactor / soDamageModule's armor (Ike's SpecialHi2 holds
        // kind 1 for its first 21 frames; claim brawl.ike.armor): its victim takes the hit's damage, no hitstun, knockback or
        // hitlag (brawl_damage_apply)
        if (module == 0x1E && code == 0x00 && np >= 2) {
            x->armor_kind = (u8)pr[1];
            x->armor_tol = pair_f(w, e, (Pair){ pr[2], pr[3] });
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_ITEM:
        // 1F 0E Throw Item (x, y offset from the fighter, then the speed's three): Link's bomb (brawl_art_link.c)
        if (module == 0x1F && code == 0x0E && np >= 2)
            brawl_item_throw(w, e, pair_f(w, e, (Pair){ pr[0], pr[1] }), pair_f(w, e, (Pair){ pr[2], pr[3] }), false);
        else if (module == 0x1F && code == 0x0C && np >= 1) brawl_peach_item_action(w, e, (s32)pr[1]);   // setHaveItemAction (the swing's animation)
        else if (module == 0x1F && code == 0x00) brawl_item_pickup(w, e);   // Pickup Item (the LightGet's first frame)
        else if (module == 0x1F && code == 0x03) brawl_food_consume(w, e);   // Consume Item (LightEat's frame 5: the food in his hand is eaten)
        else if (module == 0x1F && code == 0x01)   // the same without the offsets (the up throw)
            brawl_item_throw(w, e, 0.0F, 0.0F, true);
        return SM_SOP_NEXT;   // other aspects
    default:
        (void)module;
        warn_event(w, ev);
        return SM_SOP_NEXT;
    }
}

// --- the earlier-hitbox shift (brawl.time.<subaction>.h; brawl_tune.c) ---------------------------------------------------------

// The ops the shift's scan may pass over: they keep their own frames (the cosmetic ones, the hurtbox, grab, interrupt, movement and the
// like). Anything that branches, changes the clock or a variable a later event could read ends the scan.
static bool hb_pass(u32 k)
{
    switch (k) {
    case BRAWL_SOP_COSMETIC: case BRAWL_SOP_OTHER: case BRAWL_SOP_INTERRUPT: case BRAWL_SOP_IASA: case BRAWL_SOP_POSTURE:
    case BRAWL_SOP_GRAB: case BRAWL_SOP_HURTBOX: case BRAWL_SOP_COLLISION: case BRAWL_SOP_KINETIC: case BRAWL_SOP_GROUND:
    case BRAWL_SOP_SLOPE: case BRAWL_SOP_CONTROLLER: case BRAWL_SOP_FIGHTER: case BRAWL_SOP_DAMAGE: case BRAWL_SOP_ARTICLE:
    case BRAWL_SOP_ITEM:
        return true;
    default:
        return false;
    }
}

// The main thread is waiting: its hitbox events due within the subaction's shift (frames) run now, the rest of the script at its own
// frames. The scan walks the script from the thread's place, adding up its timers, over the ops hb_pass allows only (a straight run:
// the main thread will reach every event it ran, in order, before anything that branches), and runs each hitbox event (and change or
// removal of one) whose frame is at most the shift away; the main thread skips as many hitbox events as were run ahead
// (brawl_script_flow). A pack or an edit only, after the thread's step (the frame-0 one included: an event at frame <= the shift comes on
// the subaction's first tick). The motion-timing knots step the thread's clock, so a shift is in the script's frames either way.
static void hb_shift(World *w, Entity *e, f32 frame)
{
    if (!brawl_tune_active(w) && !sm_param_on) return;
    BrawlExt *x = brawl_ext(e);
    ScriptThread *th = &e->scripts[0];
    const f32 shift = brawl_tune_hit_shift(w, e);   // (noted for the lab panel on every main step, whatever the thread waits on)
    if (shift <= 0.0F || !th->script || th->fast_forward || !(th->timer > 0.0F) || th->timer > 1.0e30F) return;
    const Script *sc = world_script(w, th->script);
    f32 lead = th->timer;   // frames until the op at p runs
    for (u32 p = th->pc, guard = 0; p < sc->nwords && guard < 256; guard++) {
        const u32 hdr = sc->words[p], op = SM_SCRIPT_OP(hdr), nargs = SM_SCRIPT_NARGS(hdr), next = p + 1 + nargs;
        if (next > sc->nwords) break;
        if (op == SOP_WAIT_REL && nargs >= 1) {
            f32 n;
            memcpy(&n, &sc->words[p + 1], 4);
            lead += n;
        } else if (op == SOP_WAIT_ABS && nargs >= 1) {
            f32 n;
            memcpy(&n, &sc->words[p + 1], 4);
            lead = n - (frame - th->clock_off);
        } else if (op == SOP_GAME && nargs >= 1) {
            const u32 k = sc->words[p + 1];
            if (k == BRAWL_SOP_HITBOX || k == BRAWL_SOP_HITBOX_MOD) {
                if (lead > shift + 1e-3F) break;
                if (p >= x->hb_ahead_pc && next <= 0xFFFFu) {   // (not run yet: a scan on an earlier tick ran those before hb_ahead_pc)
                    const u8 n = x->hb_ahead_n;
                    x->hb_ahead_n = 0;   // (so brawl_script_flow runs it instead of skipping it)
                    brawl_script_flow(w, e, th, k, &sc->words[p + 2], nargs - 1);
                    x->hb_ahead_n = (u8)(n + 1);
                    x->hb_ahead_pc = (u16)next;
                }
            } else if (!hb_pass(k)) {
                break;
            }
        } else {
            break;
        }
        if (lead > shift + 1e-3F) break;
        p = next;
    }
}

// --- the fix-position phase -------------------------------------------------------------------------------

static void step_thread(World *w, Entity *e, int i, f32 rate, f32 frame)
{
    BrawlExt *x = brawl_ext(e);
    ScriptThread *th = &e->scripts[i];
    if (!th->script) return;
    // A thread resuming from a wait (a timer, a yield or a blocked requirement) has waited since
    // its last Loop Rest.
    if (th->timer > 0.0F) x->waited |= 1u << i;
    script_step(w, e, th, rate, frame);
    th->fast_forward = false;   // caught up (brawl_change_motion)
}

// After the frame's transition check: rule.physics.delay 0's instant fast fall.
static void gfx_step(World *w, Entity *e) { brawl_rule_instant_fastfall(w, e); }

// The end of the fix-position phase. A subaction started by this frame's transition runs its
// frame-0 slope commands first: they override the new status's reset of the slope status
// (brawl_slope_status) before the update (the probe: Run_Brake -> Wait keeps the leg IK on the
// change frame). ref: StageObject::processFixPosition (0x8070FF50) ends with the slope update.
static void slope_end(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->other_fresh) {
        x->other_fresh = 0;
        step_thread(w, e, BRAWL_THREAD_OTHER, x->rate, x->frame);
    }
    // likewise its main thread's frame-0 events (the probe: the ledge options' Body Collision 2 is on
    // the change tick; asynchronous timers keep their frames)
    if (x->main_fresh) {
        x->main_fresh = 0;
        step_thread(w, e, 0, 1.0F, x->frame);
        hb_shift(w, e, x->frame);
    }
    brawl_sound_step(w, e, true);   // a fresh sfx thread's first step (cosmetic)
    brawl_slope_update(w, e);
}

// A status changed outside the fix position (a counter in Resolve): its subaction's frame-0 events run now, as
// soMotionModuleImpl::changeMotion runs them (the probe: Marth's SpecialLwHit is intangible from its first frame,
// a hitlag frame)
void brawl_psa_run_fresh(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!x->main_fresh) return;
    x->main_fresh = 0;
    step_thread(w, e, 0, 1.0F, x->frame);
    hb_shift(w, e, x->frame);
}

void brawl_psa_step_loops(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 status = x->status;
    for (int i = 2; i < BRAWL_THREAD_OTHER && x->status == status; i++) {
        if (x->thr_kind[i] != BRAWL_THR_LOOP || !x->loop_body[i]) continue;
        script_start_at(&e->scripts[i], x->loop_script[i], x->loop_body[i], 1.0F, 0.0F, false);
        script_step(w, e, &e->scripts[i], 1.0F, 0.0F);
    }
}

// ref: StageObject::processFixPosition — the subaction's script (soMotionModuleImpl::interpretCmd),
// the action's (soStatusModuleImpl::processFixPosition), then soStatusModuleImpl::checkTransition.
// --- Acting out of lag (rule.act.*; the rhythm fight's mode, research/ui/rhythm_fight.md §16, research/rules/knobs.md) ----------------------
// Melee's rules (melee_states.c melee_act_cancel) on Brawl's statuses: each names a frame of a lag status (e->sm.frame: frames since entering
// it, hitlag included) from which a NEW input (a button pressed this frame, or the stick crossing Brawl's flick threshold) leaves it. The way
// out is the game's own: the situation's standard interrupt groups, as an action script's Allow Interrupt (64 00) turns them on (ground 1..8,
// air 9..18), for this frame's transition check. The damage statuses end the same way when their hitstun is out. With no input those terms
// take, nothing changes and the groups go back. Every rule's default is -1 (never), so without the mode's commits nothing runs past the
// input test. Not Brawl behaviour: a mode rule.
static u32 act_rule(s32 s)
{
    if (s >= BST_DAMAGE && s <= BST_DAMAGE_FALL) return SM_P_RULE_ACT_HITSTUN;                      // (Damage .. Damage_Fly_Reflect_U, Damage_Fall)
    if (s >= BST_GUARD_ON && s <= BST_GUARD_DAMAGE) return SM_P_RULE_ACT_SHIELDSTUN;                // (Guard_On, Guard, Guard_Off, Guard_Damage)
    if (s >= BST_LANDING && s <= BST_LANDING_FALL_SPECIAL) return SM_P_RULE_ACT_LANDING;            // (Landing, Landing_Light, Landing_Attack_Air, ..._Fall_Special)
    if (s >= BST_ESCAPE && s <= BST_ESCAPE + 2) return SM_P_RULE_ACT_DODGE;                         // (Escape, Escape_F, Escape_B: not the air dodge)
    if ((s >= 0x4A && s <= 0x52) || s == 0x54 || s == 0x55 || s == 0x60 || s == 0x61) return SM_P_RULE_ACT_GETUP;   // (Down_Bound .. Down_Roll, Down_Damage, Passive, Passive_Stand)
    if (s == BST_REBOUND_STOP || s == BST_REBOUND) return SM_P_RULE_ACT_REBOUND;
    return SM_P_NONE;
}

// Turbo-always (World.rules.turbo & 4, the rhythm fight's end-lag rule; Melee's melee_turbo_cancel_always): a common normal (Attack11 .. Attack_Air)
// left at any frame for the action a new input asks. Brawl's module reads only this bit.
static bool turbo_always(const World *w, const BrawlExt *x) { return (w->rules.turbo & 4) && x->status >= BST_ATTACK && x->status <= BST_ATTACK_AIR; }

static bool act_fresh(const BrawlExt *x)
{
    return (x->pad.trigger & (0x1u | 0x2u | 0x4u | 0x8u | 0x100u)) || x->pad.flick[0] == 0 || x->pad.flick[1] == 0;   // (attack, special, jump, guard, smash)
}

bool brawl_act_window(const World *w, const Entity *e)
{
    if (e->fighter.hitlag > 0 || (e->situation != SM_GROUND && e->situation != SM_AIR)) return false;
    const BrawlExt *x = brawl_cext(e);
    if (turbo_always(w, x)) return true;
    const u32 sym = act_rule(x->status);
    if (sym == SM_P_NONE) return false;
    const f32 v = brawl_rule_f(w, sym);
    return v >= 0.0F && e->sm.frame >= (u32)(s32)(v + 0.5F);
}

static u32 s_act_cancels;
u32 brawl_act_cancels(void) { return s_act_cancels; }

void brawl_fix_position(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->status_depth = 0;
    x->main_fresh = 0;
    // A fighter a throw let go earlier in this tick (the thrower's fix position came first: brawl_grab_exit's held_tick) makes no fix position of
    // its own this tick: the game's throw is a hit its victim takes after every fighter's fix position, as any other hit, so its new status's scripts
    // start the next tick (the probe: the thrown Fox's Damage_Fly turns its body hitbox harmful on the action's frame 3 counted from the release,
    // and its execFixPos re-sets the hitbox the tick after; hits_bowser_dthrow, hits_gnw_dthrow; claim brawl.grab.release-fixpos)
    if (x->held_tick == w->tick && x->held_by >= 0 && x->held_by != entity_index(w, e) && !x->frozen) return;
    brawl_status_fixpos(w, e);
    if (x->pending_status >= 0) {
        s32 s = x->pending_status;
        x->pending_status = -1;
        x->landed = 0;
        brawl_change_status(w, e, s);
        gfx_step(w, e);
        slope_end(w, e);
        return;
    }
    brawl_special_fixpos_pre(w, e, x->status);   // (a ported fighter's execFixPosCounter: before the frame's scripts)
    u32 landing_group = x->groups & (1u << 9);   // CHK_AIR_LANDING as the frame began
    const f32 rate = brawl_motion_step(w, e, x->frame_prev);   // (the step the motion made this frame: x->rate unless timed, brawl_tune.c)
    step_thread(w, e, 0, rate, x->frame);
    if (!x->main_fresh) hb_shift(w, e, x->frame);   // (a subaction the step changed to scans after its own first step)
    step_thread(w, e, BRAWL_THREAD_OTHER, rate, x->frame);
    x->other_fresh = 0;
    s32 status = x->status;
    step_thread(w, e, 1, 1.0F, (f32)e->sm.frame);
    for (int i = 2; i < BRAWL_THREAD_OTHER && x->status == status; i++) {
        if (x->thr_kind[i] == BRAWL_THR_LOOP) {
            if (!x->loop_body[i]) continue;
            script_start_at(&e->scripts[i], x->loop_script[i], x->loop_body[i], 1.0F, 0.0F, false);
            script_step(w, e, &e->scripts[i], 1.0F, 0.0F);
        } else if (x->thr_kind[i] == BRAWL_THR_INDEP) {
            step_independent(w, e, x, i);
        }
    }
    // the Throw Applier's hit (06 0F) is made after the script step, so a back throw's turn that follows it in the same frame is
    // already made (claim brawl.grab.throw-lr; brawl_grab_phase makes one a thread outside this step left)
    if (x->throw_pend) {
        x->throw_pend = 0;
        brawl_throw_apply(w, e);
    }
    // the uniq process's execFixPos after the scripts (Damage_Fly's body hitbox follows the one
    // its action script just made)
    if (x->status == status && !brawl_damage_fixpos(w, e, x->status) && !brawl_cliff_fixpos(w, e, x->status) &&
        !brawl_wall_fixpos(w, e, x->status) && !brawl_special_fixpos(w, e, x->status))
        brawl_grab_fixpos(w, e, x->status);
    if (x->pending_status >= 0) {
        s32 s = x->pending_status;
        x->pending_status = -1;
        brawl_change_status(w, e, s);
    }
    // On the frame it lands, the landing group (CHK_AIR_LANDING, 9) is checked as the frame began, even
    // if the action script just turned it off on reading the ground (the probe: SpecialAirN's loop does,
    // and that landing still takes Landing_Light; claim brawl.psa.landing-group)
    u32 keep = x->groups;
    if (x->landed && x->status == status) x->groups |= landing_group;
    x->landed = 0;
    // (rule.act.* / Turbo-always, the rhythm fight's mode: a lag status's way out opened on a fresh input; nothing without the mode's commits)
    const bool act = x->status == status && act_fresh(x) && brawl_act_window(w, e);
    if (act) x->groups |= e->situation == SM_GROUND ? 0x1FEu : 0x7FE00u;
    if (!brawl_check_transition(w, e) && x->status == status) x->groups = keep;
    else if (act && x->status != status) s_act_cancels++;
    // the running sfx thread (cosmetic) steps after the transition check as the effect thread does: a status change ends the old status's
    // sounds before that tick's (the probe: Dedede's last footstep of a run that ends, tick 231 of land_dedede_nair; claim brawl.sound.sfx-after-transition)
    brawl_damage_fly_se(w, e);
    brawl_sound_step(w, e, false);
    brawl_gfx_step(w, e);
    gfx_step(w, e);
    slope_end(w, e);
}

// ref: soStatusModuleImpl::changeStatus — exit the old status, enter the new one (situation,
// energies, per-action work, the uniq process's init), start the action script and run its first
// step, then check transitions again (a chain).
void brawl_change_status(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    // (Kirby's copy ability's code names the statuses by the donor's numbers: they are the ability's block of his, brawl_kcopy.h)
    if (x->kb_ic && status >= BRAWL_FIRST_OWN_STATUS) {
        const BrawlKcopy *k = brawl_kcopy_for_kind(x->kb_ic - 1);
        s32 m = k ? brawl_kcopy_status(k, status) : -1;
        if (m >= 0) status = m;
    }
    if (x->rule_airdodge) status = brawl_rule_status_redirect(w, e, x->status, status);   // (rule.airdodge.mode 2: 0 without the rule)
    bool by_transition = x->enter_by_transition;   // (the action's own Change Action, found by the transition check)
    x->enter_by_transition = 0;
    if (x->status_depth++ > 8) return;
    // The old action's exit script, with the status already the new one (Catch_Wait's picks the
    // throw from IC-Basic 20001 == 60 and the term taken, requirement 0x1D; the probe shows its
    // variable writes before Fighter::notifyEventChangeStatus). It runs to its end at once.
    ScriptId xs = (x->status >= 0 && (u32)x->status < c->nactions && c->exit_actions) ? c->exit_actions[x->status] : 0;
    if (xs) {
        s32 old = x->status;
        x->status = status;
        script_start(&e->scripts[1], xs, 1.0F, 0.0F, false);
        script_step(w, e, &e->scripts[1], 1.0F, 0.0F);
        x->status = old;
    }
    if (x->status >= 0) brawl_status_exit(w, e, x->status, status);
    brawl_hit_status_changed(w, e, x->status, status);
    brawl_sound_status_changed(w, e, status, status >= 0 && (u32)status < c->nactions && c->status_data ? c->status_data[status][3] : 0);
    brawl_slope_status(w, e, status);
    brawl_combo_status(e, status);
    // ref: soVisibilityModuleImpl::notifyEventChangeStatus (0x80766634): setDefaultAll unless the new status's data word 3 has bit 6 (claim brawl.model.changer-persists):
    // Sonic's spin statuses show the ball with a Model Changer and the Homing Attack's hit status (no event) has the body back
    if (x->status != status) {
        bool keep = status >= 0 && (u32)status < c->nactions && c->status_data && (c->status_data[status][3] >> 6 & 1);
        if (!keep) memcpy(x->vis_ev, x->vis_def, sizeof x->vis_ev);   // (setDefaultAll: each switch back to its status default)
    }
    brawl_cliff_status(w, e, status);
    brawl_art_owner_status(w, e, status);
    x->prev_status = x->status;
    x->status = status;
    x->inflict_status = 0;
    x->rot_lr_on = 0;   // ref: soPostureModuleImpl::notifyEventChangeStatus (0x8072E8B4): updateRotYLr
    // ref: Fighter::notifyEventChangeStatus (0x8083BDA0): a status whose ftStatusData word 1 has bit 24 turns the fighter
    // to the stick as it starts (Posture.setStickLR(IC 3184, the B-reverse sensitivity), then updateRotYLr: the model
    // follows). Claim brawl.status.start-turn.
    // (the fighter can name flagged statuses the game never turns in: Samus's Neutral B, claim brawl.samus.neutral-b-no-turn)
    const BrawlUniq *uq = brawl_uniq_for(w, e);
    if (status >= 0 && (u32)status < c->nactions && c->ft_status && (c->ft_status[status][1] & (1u << 24)) &&
        !(uq && uq->no_start_turn && uq->no_start_turn(status))) {
        f32 d = brawl_ic_basic_f(w, e, 3184);
        if (x->pad.stick[0] > d) e->posture.facing = 1;
        else if (x->pad.stick[0] < -d) e->posture.facing = -1;
    }
    if (x->xangle_on) x->xangle_on = 2;   // (a uniq process's ftUtil::setXAngle outlasts its status by this frame)
    if (brawl_char(w, e)->base.kind == 0x23) {   // (R.O.B.'s head aim outlasts the Robo Beam by this frame: the probe's first Wait row still has it turned)
        if (x->nov[0].on) x->nov[0].on = 2;
        x->nov[1].on = 0;
    } else x->nov[0].on = x->nov[1].on = 0;      // (a node override goes with it: the probe's Quick Attack end)
    if (brawl_char(w, e)->base.kind == 0x19 && x->prev_status >= 0) brawl_olimar_status_change(w, e, x->prev_status, status);   // (ftPikmin::notifyEventChangeStatus: his Pikmin at the ledge)
    x->atk_mul_status = 1.0F;
    x->atk_add_status = 0.0F;
    x->armor_kind = 0;
    x->armor_tol = 0.0F;
    x->ke_susp = 0;   // (an energy a script suspended is let go with the status: 0E 06 / 07)
    e->sm.id = status;
    e->sm.frame = 0;
    // the transition module's per-action state (the work variables: brawl_status_enter)
    x->groups = 0;
    // ref: ftCancelModuleImpl::notifyEventChangeStatus (0x8084bb3c): a status whose data checks for
    // ledges (brawl_cliff_status) gets the ledge catch group (10, CHK_AIR_CLIFF) on, unless LA-Bit 11,
    // 24, 45 or 34 is set (hammer, knocked out, ...)
    if (x->cliff_check) {
        u32 lb = 0;
        static const u8 kNoCliff[] = { 11, 24, 45, 34 };
        for (u32 i = 0; i < sizeof kNoCliff; i++) lb |= (x->la_bit[kNoCliff[i] / 32] >> (kNoCliff[i] % 32)) & 1;
        if (!lb) x->groups |= 1u << 10;
    }
    memset(x->term_off, 0, sizeof x->term_off);
    memset(x->id_off, 0, sizeof x->id_off);
    x->lid_off = 0;
    x->nlterms = 0;
    x->term_group = 0;
    x->iasa = 0;
    // Threads: the new status starts its main (0), action (1) and other (7) threads afresh and
    // replaces the old status's concurrent loops; P+Ex independent subroutines (2..6, kind 2)
    // persist across the status / subaction change (IndependentSub.asm; claim brawl.psa.indep-sub).
    x->waited &= ~((1u << 0) | (1u << 1) | (1u << BRAWL_THREAD_OTHER));
    memset(x->mterm_pc[0], 0, sizeof x->mterm_pc[0]);
    memset(x->mterm_pc[1], 0, sizeof x->mterm_pc[1]);
    memset(x->mterm_pc[BRAWL_THREAD_OTHER], 0, sizeof x->mterm_pc[BRAWL_THREAD_OTHER]);
    memset(&e->scripts[1], 0, sizeof e->scripts[1]);
    x->switch_value[1] = 0;
    x->switch_done[1] = 0;
    for (int i = 2; i < BRAWL_THREAD_OTHER; i++) {
        if (x->thr_kind[i] == BRAWL_THR_INDEP) continue;
        thr_clear(x, e, i);
    }
    brawl_status_enter(w, e, status);
    // ref: soStatusModuleImpl::changeStatus: the uniq process's initStatus, then the action script (its first step
    // here): what the init set up, the script's 0E 00 may change (Fox's SpecialHiHold turns gravity on, the
    // ground loop's kinetic type 6 turns it off; brawl_uniq.h)
    if (x->status == status) brawl_special_init(w, e, status);
    if (x->status == status && status < 0x112) brawl_special_init_common(w, e, status);
    // (the init handed over to another status at once - Kirby's SpecialN with a copy ability, m96 initStatus's changeStatusRequest: that status
    // has started in full, this one's action script does not run)
    if (x->status != status) return;
    ScriptId s = (status >= 0 && (u32)status < c->nactions) ? c->actions[status] : 0;
    if (!brawl_status_name(status) && sim_warn_once(w, BRAWL_WARN_STATUS | (u32)status))
        fprintf(stderr, "brawl: status 0x%X has no uniq process or table entry here\n", status);
    if (s) {
        script_start(&e->scripts[1], s, 1.0F, 0.0F, false);
        script_step(w, e, &e->scripts[1], 1.0F, 0.0F);
        // the subaction the action's first step chose runs its frame-0 events as soMotionModuleImpl::changeMotion starts it, before
        // the action's concurrent loops first run (Ness's SpecialNHold sets RA-Bit 17 on frame 0 and the loop makes the PK Flash
        // on it in the same tick; claim brawl.psa.change-motion-frame0;
        // Ganondorf's Dark Dive raises RA-Bit 18 on frame 0 for its loop's turn-round check the same way)
        if (x->main_fresh && x->status == status) {
            x->main_fresh = 0;
            step_thread(w, e, 0, 1.0F, x->frame);
            hb_shift(w, e, x->frame);
        }
        for (int i = 2; i < BRAWL_THREAD_OTHER && x->status == status; i++) {
            if (x->thr_kind[i] != BRAWL_THR_LOOP || !x->loop_body[i] || e->scripts[i].script) continue;
            script_start_at(&e->scripts[i], x->loop_script[i], x->loop_body[i], 1.0F, 0.0F, false);
            script_step(w, e, &e->scripts[i], 1.0F, 0.0F);
        }
    }
    x->term_id = 0;
    if (x->status == status) brawl_check_transition(w, e);
    // ... and, entered by the transition check, its execFixPosCounter too (the probe: Jigglypuff's Rollout, entered from its start, has its
    // first attack part cleared by the counter on that very frame; entered by the turn's own execFixPos it has not)
    if (by_transition && x->status == status && brawl_uniq_for(w, e)) brawl_special_fixpos_pre(w, e, status);
    // a ported fighter's new status runs its execFixPos on the frame it starts (the probe: Pikachu's Quick Attack zip
    // is stretched along its way on its first frame, which only the warp's execFixPos does; claim brawl.uniq.entry-fixpos)
    if (x->status == status && brawl_uniq_for(w, e)) brawl_special_fixpos(w, e, status);
    // ... and so does Donkey Kong's cargo victim's next status (Shouldered_Donkey_Start -> Shouldered_Donkey -> Shouldered_Donkey_Thrown): placed from its
    // new motion at once (the probe's sp_donkey_cargo_start, the first Shouldered_Donkey frame; claim brawl.donkey.cargo-victim)
    if (x->status == status && BRAWL_IS_SHOULDERED(status) && BRAWL_IS_SHOULDERED(x->prev_status)) brawl_grab_fixpos(w, e, status);
}

// --- the parameter accessor (sm_param.h) --------------------------------------------------------------------------
// Every IC-Basic read is one of these two. A value that is data a player could tune (the fighter's attributes and
// special-move constants, the common parameters) is noted for the lab mode's "recently used" list and the census;
// state (variables, counters, 1000..1036, 21000..) is not. The overlay of tuned values will apply here as well.

// The parameter id of an IC-Basic constant, or 0 when it is state (the fighter's ftKind is looked up only for a
// constant, so a read by an entity without a character never reaches brawl_char).
static SmParamId param_of(u32 table, s32 ic, World *w, Entity *e)
{
#define own ((u32)brawl_char(w, e)->base.kind & 0xFFFF)
    if (table == 0) {
        if (ic >= 3000 && ic < 3117) return sm_param_id(SM_PARAM_GAME_BRAWL, own, 0, (u32)ic);
        if ((ic >= 3117 && ic < 3117 + 382) || (ic >= 2002 && ic < 2042)) return sm_param_id(SM_PARAM_GAME_BRAWL, SM_PARAM_COMMON, 0, (u32)ic);
        if (ic >= 4000 && ic < 4000 + (s32)SM_ARRAY_COUNT(((BrawlChar *)0)->spf)) return sm_param_id(SM_PARAM_GAME_BRAWL, own, 0, (u32)kc_ic(brawl_cext(e), ic));
        return 0;
    }
    if (ic >= 23000 && ic < 23030) return sm_param_id(SM_PARAM_GAME_BRAWL, own, 1, (u32)ic);
    if ((ic >= 23030 && ic < 23030 + 141) || (ic >= 22001 && ic < 22006)) return sm_param_id(SM_PARAM_GAME_BRAWL, SM_PARAM_COMMON, 1, (u32)ic);
    if (ic >= 23180 && ic < 23194) return sm_param_id(SM_PARAM_GAME_BRAWL, own, 1, (u32)ic);
    if (ic >= 24000 && ic < 24000 + (s32)SM_ARRAY_COUNT(((BrawlChar *)0)->spi)) return sm_param_id(SM_PARAM_GAME_BRAWL, own, 1, (u32)kc_ic(brawl_cext(e), ic));
    return 0;
#undef own
}

f32 brawl_ic_basic_f(World *w, Entity *e, s32 ic)
{
    f32 v = ic_basic_f_raw(w, e, ic);
    if (sm_param_on) {
        SmParamId id = param_of(0, ic, w, e);
        if (id) sm_param_note(id, w->tick, v);
    }
    return v;
}

s32 brawl_ic_basic_i(World *w, Entity *e, s32 ic)
{
    s32 v = ic_basic_i_raw(w, e, ic);
    if (sm_param_on) {
        SmParamId id = param_of(1, ic, w, e);
        if (id) sm_param_note(id, w->tick, (f32)v);
    }
    return v;
}

// --- move-level parameters (sm_param.h "move-level parameters") ---------------------------------------------------
// The literal arguments of an event that are values a player could tune. Called by the two script_flow entry points when
// the recorder is on, once per executed event; it reads the op's arguments only, never the world's state beyond the
// fighter's kind. An argument that is a variable (type 5) is not noted: it is state, or an IC read that is noted at the read.
// Notes one parameter and, the first time it is read, labels it with the script that read it.
static void move_note(World *w, ScriptThread *th, SmParamId id, f32 val, u32 fc, u32 owner, u32 slot)
{
    sm_param_note(id, w->tick, val);
    if (sm_param_has_label(id)) return;
    const Script *s = world_script(w, th->script);
    char label[112];
    snprintf(label, sizeof label, "%s ev@%s0x%X %04X", s && s->name ? s->name : "?", owner == SM_PARAM_COMMON ? "common:" : "", slot << 3, fc);
    sm_param_set_label(id, label);
}

void brawl_move_params(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs)
{
    if (!brawl_sop_has_src(op) || nargs < 4 || args[1] == BRAWL_NO_TARGET) return;
    u32 fc = args[0] >> 16, np = (nargs - 2) / 2;
    const u32 *pr = args + 2;
    const BrawlChar *c = e->kind == SM_KIND_ARTICLE ? brawl_art_char(w, e) : brawl_char(w, e);
    u32 owner = args[1] & BRAWL_SRC_COMMON ? SM_PARAM_COMMON : (u32)c->base.kind & 0xFFFF, slot = args[1] & BRAWL_SRC_SLOT;
    for (u32 i = 0; i < np && i < 32; i++) {
        u8 k = brawl_move_arg_kind(fc, i);
        u32 type = pr[2 * i], v = pr[2 * i + 1];
        if (k == BRAWL_MA_NONE) continue;
        u32 ps;
        bool sc;
        if ((type == 0 || type == 1) && slot < (1u << 19)) {   // a hitbox command's argument lab mode can edit (brawl_tune.c): marked, noted as the sim reads it
            const bool packed = k == BRAWL_MA_PACKED;
            bool tun = false;
            for (u32 lane = packed ? 1 : 0; lane <= (packed ? 2u : 0u) && !tun; lane++) tun = brawl_tune_hitbox_slot(fc, i, lane, &ps, &sc);
            if (tun) {
                for (u32 lane = packed ? 1 : 0; lane <= (packed ? 2u : 0u); lane++) {
                    if (!brawl_tune_hitbox_slot(fc, i, lane, &ps, &sc)) continue;
                    const u32 mi = sm_param_move_index(slot, lane, i) | 0x80u;
                    f32 val = packed ? (f32)(lane == 1 ? (s16)(v >> 16) : (s16)(v & 0xFFFF)) : sc ? as_scalar(v) : (f32)(s32)v;
                    move_note(w, th, sm_param_id(SM_PARAM_GAME_BRAWL, owner, SM_PARAM_T_MOVE, mi), val, fc, owner, slot);
                }
                continue;
            }
        }
        if (type != 0 && type != 1) {   // not a literal: nothing to tune here. The census alone (SM_PARAM_CENSUS_VARS=1) counts these, as lane 3
            static s8 vars = -1;
            if (vars < 0) vars = sm_dev_env(SM_DEV_PARAM_CENSUS_VARS) != NULL;
            if (vars && k == BRAWL_MA_PLAIN)
                move_note(w, th, sm_param_move_id(SM_PARAM_GAME_BRAWL, owner, slot, 3, i), (f32)type, fc, owner, slot);
            continue;
        }
        if (k == BRAWL_MA_PACKED) {
            move_note(w, th, sm_param_move_id(SM_PARAM_GAME_BRAWL, owner, slot, SM_PARAM_MOVE_LANE_HI, i), (f32)(s16)(v >> 16), fc, owner, slot);
            move_note(w, th, sm_param_move_id(SM_PARAM_GAME_BRAWL, owner, slot, SM_PARAM_MOVE_LANE_LO, i), (f32)(s16)(v & 0xFFFF), fc, owner, slot);
        } else {
            move_note(w, th, sm_param_move_id(SM_PARAM_GAME_BRAWL, owner, slot, SM_PARAM_MOVE_LANE_WHOLE, i),
                      type == 1 ? as_scalar(v) : (f32)(s32)v, fc, owner, slot);
        }
    }
}
