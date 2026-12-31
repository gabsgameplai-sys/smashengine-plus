// ult_work.c — WorkModule's variables by the game's ids (ult_work.h).
#include "ult_work.h"

#include <stddef.h>
#include <string.h>

// ids whose state the engine owns in a field of its own (claim ult.work.alias)
typedef struct Alias {
    u32 id;
    const char *name;
    u16 off;
    u8 width;   // 1: u8, 4: s32 / f32
} Alias;

#define IA(n, f, w) { n, #f, (u16)offsetof(UltExt, f), w }
// ref: FIGHTER_INSTANCE_WORK_ID_INT_*
static const Alias kInt[] = {
    IA(0x10000002, jump_count, 4),              // JUMP_COUNT
    IA(0x10000003, jump_count_max, 4),          // JUMP_COUNT_MAX
    IA(0x10000004, no_catch, 4),                // CLIFF_NO_CATCH_FRAME
    IA(0x1000000E, speed_y_stable_frame, 4),    // SPEED_Y_STABLE_FRAME
    IA(0x10000051, air_frame, 4),               // FRAME_IN_AIR
    IA(0x1000005B, jostle_ignore, 4),           // HIT_STOP_IGNORE_JOSTLE_FRAME
    IA(0x10000071, stick_jump_life, 4),         // STICK_JUMP_COMMAND_LIFE
    IA(0x1000009A, shield_recover_delay, 4),    // DISABLE_SHIELD_RECOVERY_FRAME
    IA(0x100000AB, cliff_count, 1),             // CLIFF_COUNT
};
// ref: FIGHTER_INSTANCE_WORK_ID_FLOAT_*
static const Alias kFlt[] = {
    IA(0x00000000, landing_frame, 4),           // LANDING_FRAME
    IA(0x00000013, reaction_frame, 4),          // DAMAGE_REACTION_FRAME
    IA(0x00000014, reaction_last, 4),           // DAMAGE_REACTION_FRAME_LAST
    IA(0x00000017, speed_up_mag, 4),            // DAMAGE_SPEED_UP_MAG
    IA(0x00000018, speed_up_max, 4),            // DAMAGE_SPEED_UP_MAX_MAG
    IA(0x00000031, jostle_rate, 4),             // JOSTLE_SPEED_ATTENUATION_RATE
};

static const Alias *find(const Alias *t, size_t n, u32 id)
{
    for (size_t i = 0; i < n; i++)
        if (t[i].id == id) return &t[i];
    return NULL;
}

bool ult_wk_get_int(const UltExt *x, u32 id, s32 *out)
{
    u32 k = id & 0xFFFFFF;
    switch (id >> 24) {
    case 0x10: {
        const Alias *a = find(kInt, sizeof kInt / sizeof kInt[0], id);
        if (a) {
            const u8 *p = (const u8 *)x + a->off;
            if (a->width == 1) *out = *p;
            else memcpy(out, p, 4);
            return true;
        }
        if (k >= ULT_WK_INT) return false;
        *out = x->wi[k];
        return true;
    }
    case 0x11:
        if (k >= ULT_WK_SINT) return false;
        *out = x->si[k];
        return true;
    }
    return false;
}

static void mark(UltExt *x, u32 idx) { x->wk_set[idx / 32] |= 1u << (idx % 32); }
// Whether the instance variable (int 0x10.., float 0x00.., flag 0x20..) was written since the fighter spawned; the engine-owned ones count as written.
bool ult_wk_written(const UltExt *x, u32 id)
{
    u32 k = id & 0xFFFFFF, idx;
    switch (id >> 24) {
    case 0x10: if (k >= ULT_WK_INT) return true; idx = k; break;
    case 0x00: if (k >= ULT_WK_FLT) return true; idx = ULT_WK_INT + k; break;
    case 0x20: if (k >= ULT_WK_IFLAG) return true; idx = ULT_WK_INT + ULT_WK_FLT + k; break;
    default: return true;
    }
    return (x->wk_set[idx / 32] >> (idx % 32) & 1) != 0;
}

bool ult_wk_set_int(UltExt *x, u32 id, s32 v)
{
    u32 k = id & 0xFFFFFF;
    switch (id >> 24) {
    case 0x10: {
        const Alias *a = find(kInt, sizeof kInt / sizeof kInt[0], id);
        if (a) {
            u8 *p = (u8 *)x + a->off;
            if (a->width == 1) *p = (u8)v;
            else memcpy(p, &v, 4);
            return true;
        }
        if (k >= ULT_WK_INT) return false;
        x->wi[k] = v;
        x->wi_hi[k] = (u32)(v >> 31);
        mark(x, k);
        return true;
    }
    case 0x11:
        if (k >= ULT_WK_SINT) return false;
        // RESERVE_DAMAGE_REFLECT_ESCAPE_DISABLE_FRAME (status int 2) as DamageFlyReflectD sets it (damage_fly_reflect_disable_escape_frame, 18): the game keeps the air dodge shut through the whole
        // bounce, a shield pressed at 436 in a bounce that began at 413 is no dodge (tech3_bounce_tech / _roll; the counter would have run out at 431 here); claim ult.hit.reflect-no-air-dodge
        if (k == 2 && v > 0 && x->status == UST_DAMAGE_FLY_REFLECT_D && x->status_frame == 0) v = 99;
        x->si[k] = v;
        x->si_hi[k] = (u32)(v >> 31);
        return true;
    }
    return false;
}

bool ult_wk_get_float(const UltExt *x, u32 id, f32 *out)
{
    u32 k = id & 0xFFFFFF;
    switch (id >> 24) {
    case 0x00: {
        const Alias *a = find(kFlt, sizeof kFlt / sizeof kFlt[0], id);
        if (a) {
            memcpy(out, (const u8 *)x + a->off, 4);
            // an early victim's exec sees the reaction count the frame began with (the fall's start comes a frame later: down2_getatk_near 624; claim ult.hit.early-victim-display)
            if (k == 0x13 && x->reaction_early == 2 && x->in_hitstun && *out <= 0.0F) *out = 0.01F;
            return true;
        }
        if (k >= ULT_WK_FLT) return false;
        *out = x->wf[k];
        return true;
    }
    case 0x01:
        if (k >= ULT_WK_SFLT) return false;
        *out = x->sf[k];
        return true;
    }
    return false;
}

bool ult_wk_set_float(UltExt *x, u32 id, f32 v)
{
    u32 k = id & 0xFFFFFF;
    switch (id >> 24) {
    case 0x00: {
        const Alias *a = find(kFlt, sizeof kFlt / sizeof kFlt[0], id);
        if (a) {
            memcpy((u8 *)x + a->off, &v, 4);
            return true;
        }
        if (k >= ULT_WK_FLT) return false;
        x->wf[k] = v;
        mark(x, ULT_WK_INT + k);
        return true;
    }
    case 0x01:
        if (k >= ULT_WK_SFLT) return false;
        x->sf[k] = v;
        return true;
    }
    return false;
}

bool ult_wk_get_flag(const UltExt *x, u32 id, bool *out)
{
    u32 k = id & 0xFFFFFF;
    switch (id >> 24) {
    case 0x20:
        if (k >= ULT_WK_IFLAG) return false;
        if (k == 0x89) { *out = x->speed_up != 0; return true; }   // FLAG_DAMAGE_SPEED_UP: the engine's reaction count reads the same field
        *out = ult_iflag(x, (int)k);
        return true;
    case 0x21:
        if (k >= ULT_WK_SFLAG) return false;
        *out = k < 32 ? ((x->sflag >> k) & 1) != 0 : ((x->sflag_hi >> (k - 32)) & 1) != 0;
        return true;
    }
    return false;
}

bool ult_wk_set_flag(UltExt *x, u32 id, bool v)
{
    u32 k = id & 0xFFFFFF;
    switch (id >> 24) {
    case 0x20:
        if (k >= ULT_WK_IFLAG) return false;
        if (k == 0x89) { x->speed_up = v ? 1 : 0; return true; }
        ult_iflag_set(x, (int)k, v);
        mark(x, ULT_WK_INT + ULT_WK_FLT + k);
        return true;
    case 0x21:
        if (k >= ULT_WK_SFLAG) return false;
        if (k == 3 && v && x->nana_ai) return true;   // (RESERVE_JUMP_MINI: the far AI's jumps are full hops, the game's AI pad never lets go of the jump; sp_popo_art 889, claim ult.nana.far-ai)
        if (k < 32) ult_sflag_set(x, (int)k, v);
        else if (v) x->sflag_hi |= 1u << (k - 32);
        else x->sflag_hi &= ~(1u << (k - 32));
        return true;
    }
    return false;
}

// The high word beside an int id's bank entry (NULL for an id the engine aliases onto a field of its own, or outside the banks: those hold 32 bits).
static u32 *hi_word(UltExt *x, u32 id)
{
    u32 k = id & 0xFFFFFF;
    switch (id >> 24) {
    case 0x10: return find(kInt, sizeof kInt / sizeof kInt[0], id) || k >= ULT_WK_INT ? NULL : &x->wi_hi[k];
    case 0x11: return k >= ULT_WK_SINT ? NULL : &x->si_hi[k];
    }
    return NULL;
}

// ref: WorkModule::set_int64 / get_int64 take the same ids as set_int / get_int (no INT64 ids exist: FIGHTER_STATUS_THROWN_WORK_INT_MOTION_KIND holds a hash40,
// get_int64(FIGHTER_INSTANCE_WORK_ID_INT_KIND) answers the kind set_int stored), so each id holds one 64-bit value and an int64 store touches no other id.
// The engine used to keep the high words in six shared slots: a seventh distinct int64 evicted another id's (Min Min's five arm temporaries pushed out
// the arm's own motion kinds; claims ult.work.int64-bank, ult.work.int64-default-kept, ult.tantan.int64-temps). A hand port's direct write to UltExt.si / wi
// leaves the high word as it was; none of those ids is read as an int64.
bool ult_wk_set_int64(UltExt *x, u32 id, u64 v)
{
    if (!ult_wk_set_int(x, id, (s32)(u32)v)) return false;
    u32 *hi = hi_word(x, id);
    if (hi) *hi = (u32)(v >> 32);
    return true;
}

bool ult_wk_get_int64(const UltExt *x, u32 id, u64 *out)
{
    s32 lo;
    if (!ult_wk_get_int(x, id, &lo)) return false;
    const u32 *hi = hi_word((UltExt *)x, id);
    *out = hi ? (u64)(u32)lo | (u64)*hi << 32 : (u64)(s64)lo;
    return true;
}

void ult_wk_status_change(UltExt *x, u32 keep_flags, u32 keep_ints, u32 keep_floats)
{
    s32 si[ULT_WK_SINT];
    u32 si_hi[ULT_WK_SINT];
    f32 sf[ULT_WK_SFLT];
    x->cust_no = 0;   // (set_customize_no holds for the status that set it: Terry's Burn Knuckle reads row 1 for its start and row 0 in the attack status that follows; claim ult.lua.customize-no)
    {   // Joker with Arsene out: FighterSpecializer_Jack's sub_b2f820 sets INT_CUSTOMIZE_SPECIAL_N_NO (0x1000004D, 1) and the other specials' rows with it, for as long as he stays (claim ult.jack.doyle-customize)
        s32 cn = 0;
        if (ult_wk_get_int(x, 0x1000004Du, &cn) && cn) x->cust_no = 0x55;
    }
    memcpy(si, x->si, sizeof si);
    memcpy(si_hi, x->si_hi, sizeof si_hi);
    memcpy(sf, x->sf, sizeof sf);
    memset(x->si, 0, sizeof x->si);
    memset(x->si_hi, 0, sizeof x->si_hi);
    memset(x->sf, 0, sizeof x->sf);
    for (int i = 0; i < 32; i++) {
        if (i < ULT_WK_SINT && (keep_ints >> i & 1)) x->si[i] = si[i], x->si_hi[i] = si_hi[i];
        if (i < ULT_WK_SFLT && (keep_floats >> i & 1)) x->sf[i] = sf[i];
    }
    x->sflag &= keep_flags;
    x->sflag_hi = 0;
    memset(x->term, 0, sizeof x->term);
    memset(x->term_off, 0, sizeof x->term_off);
    memset(x->term_forbid, 0, sizeof x->term_forbid);
    memset(x->term_single, 0, sizeof x->term_single);
    memset(x->term_masked, 0, sizeof x->term_masked);
}

// --- transition terms -------------------------------------------------------------------------------------------
// ref: the game's group table (main's rodata, 18 groups of 81 term ids in all; claim ult.work.term-groups): the groups in id order
// FIGHTER_STATUS_TRANSITION_GROUP_CHK_GROUND_SPECIAL .. _AIR_JUMP_AERIAL, each term as its FIGHTER_STATUS_TRANSITION_TERM_ID_* index.
static const u8 kGroupLen[18] = { 13, 2, 1, 20, 3, 1, 2, 8, 2, 1, 12, 2, 1, 1, 2, 3, 2, 5 };
static const u8 kGroupTerms[81] = {
    0x6a, 0x68, 0x67, 0x69, 0x64, 0x65, 0x66, 0x97, 0x63, 0x9d, 0x9e, 0x9f, 0xa4,                                                   // GROUND_SPECIAL
    0x78, 0x76,                                                                                                                    // GROUND_ITEM
    0x6f,                                                                                                                          // GROUND_CATCH
    0x7d, 0x84, 0x59, 0x5c, 0x5f, 0x56, 0x74, 0x75, 0x7f, 0x57, 0x83, 0x55, 0x80, 0x82, 0x53, 0x52, 0x61, 0xa4, 0xa5, 0xa6,       // GROUND_ATTACK
    0x26, 0x27, 0x28,                                                                                                              // GROUND_ESCAPE
    0x29,                                                                                                                          // GROUND_GUARD
    0x2c, 0x2b,                                                                                                                    // GROUND_JUMP
    0x39, 0x3b, 0x3a, 0x31, 0x2d, 0x34, 0x2f, 0x3c,                                                                                // GROUND
    0x1c, 0x1b,                                                                                                                    // AIR_LANDING
    0x1f,                                                                                                                          // AIR_CLIFF
    0x6a, 0x68, 0x67, 0x69, 0x65, 0x66, 0x64, 0x97, 0x63, 0x9d, 0x9e, 0x9f,                                                        // AIR_SPECIAL
    0x78, 0x76,                                                                                                                    // AIR_ITEM_THROW
    0x51,                                                                                                                          // AIR_LASSO
    0x3d,                                                                                                                          // AIR_ESCAPE
    0x8c, 0x62,                                                                                                                    // AIR_ATTACK
    0x40, 0x41, 0x42,                                                                                                              // AIR_TREAD_JUMP
    0x9a, 0x9b,                                                                                                                    // AIR_WALL_JUMP
    0x3e, 0x3f, 0x44, 0x43, 0x45,                                                                                                  // AIR_JUMP_AERIAL
};

static u32 tn(u32 id) { return (id & 0xFFFFFF); }

bool ult_term_is(const UltExt *x, u32 id) { return ult_term_get(x, tn(id)); }
bool ult_term_is_forbidden(const UltExt *x, u32 id)
{
    u32 n = tn(id);
    return n < ULT_TERM_WORDS * 32 && ((x->term_forbid[n / 32] >> (n % 32)) & 1);
}
// A motion script's enable_transition_term of a term the status forbade by itself (enable_transition_term_forbid: the dash's DASH_TO_RUN after a flipped stick) does nothing. A term a group's
// unable_ex forbade (the turn dash's set-up: term_off is set with it) is not blocked: its script enables it at frame 12 and the run begins (ledge_jump_fox 313; claim ult.dash.no-run)
bool ult_term_script_blocked(const UltExt *x, u32 id) { return ult_term_is_forbidden(x, id) && !ult_term_turned_off(x, id); }
static bool term_enable_core(UltExt *x, u32 id)
{
    u32 n = tn(id);
    if (n >= ULT_TERM_WORDS * 32) return false;
    if (!ult_term_is_forbidden(x, id)) ult_term_set(x, n, true);
    else x->term_masked[n / 32] |= 1u << (n % 32);
    x->term_off[n / 32] &= ~(1u << (n % 32));
    return true;
}
// enable_transition_term: the term on by itself. A later unable_transition_term_group leaves it on (the air dodge enables LANDING in its set-up
// and its first main unables the AIR_LANDING group, yet the dodge lands: claim ult.work.single-terms).
bool ult_term_enable(UltExt *x, u32 id)
{
    if (!term_enable_core(x, id)) return false;
    u32 n = tn(id);
    x->term_single[n / 32] |= 1u << (n % 32);
    return true;
}
bool ult_term_unable(UltExt *x, u32 id)
{
    u32 n = tn(id);
    if (n >= ULT_TERM_WORDS * 32) return false;
    ult_term_set(x, n, false);
    x->term_off[n / 32] |= 1u << (n % 32);
    x->term_single[n / 32] &= ~(1u << (n % 32));
    x->term_masked[n / 32] &= ~(1u << (n % 32));
    return true;
}
bool ult_term_turned_off(const UltExt *x, u32 id)
{
    u32 n = tn(id);
    return n < ULT_TERM_WORDS * 32 && ((x->term_off[n / 32] >> (n % 32)) & 1);
}
void ult_term_forbid(UltExt *x, u32 id, bool on)
{
    u32 n = tn(id);
    if (n >= ULT_TERM_WORDS * 32) return;
    if (on) {
        if (ult_term_get(x, n)) x->term_masked[n / 32] |= 1u << (n % 32);
        x->term_forbid[n / 32] |= 1u << (n % 32);
        x->term_off[n / 32] &= ~(1u << (n % 32));   // (an own forbid after a group's unable_ex: the script's enable is blocked from now on, ult_term_script_blocked; the group form sets term_off again after this)
        ult_term_set(x, n, false);
    } else {
        x->term_forbid[n / 32] &= ~(1u << (n % 32));
    }
}
// The group functions: enable / unable act on the group's terms (an enable leaves a forbidden term off); the _ex forms are the forbid kind: unable_ex
// forbids the terms (off, and the group's enables skip them), enable_ex lifts the forbid and enables a group's terms. A single term id (0x1E000000 | n)
// is taken where a group id (0x1F000000 | g) is; enable_ex on one lifts its forbid and turns it on only if it is on underneath (term_masked). (Claims ult.work.term-groups, ult.damage.hitstun-cancel.)
bool ult_term_group_op(UltExt *x, u32 group, int op, bool ex)
{
    u32 base = 0, cnt = 0;
    u8 one;
    const u8 *terms;
    if ((group >> 24) == 0x1E) {
        one = (u8)tn(group);
        if (tn(group) >= ULT_TERM_WORDS * 32) return false;
        terms = &one;
        cnt = 1;
    } else {
        u32 g = tn(group);
        if (g >= 18) return false;
        for (u32 i = 0; i < g; i++) base += kGroupLen[i];
        terms = kGroupTerms + base;
        cnt = kGroupLen[g];
    }
    for (u32 i = 0; i < cnt; i++) {
        u32 t = terms[i];
        if (op == ULT_TG_ENABLE) {
            if (ex) ult_term_forbid(x, t, false);
            // enable_transition_term_group_ex on one term lifts its forbid and shows it again only if it is on underneath (on when it was forbidden, or enabled
            // since): the tumble's sub_DamageFlyChkUniq calls it for CONT_ESCAPE_AIR on every frame its reflect counter (SW_INT_RESERVE_DAMAGE_REFLECT_ESCAPE_DISABLE_FRAME)
            // is out, and the air dodge waits for the CHK_AIR_ESCAPE group it enables once STATUS_DAMAGE_WORK_INT_ESCAPE_DISABLE_FRAME (damage_fly_escape_frame, 40)
            // is out and the launch is under damage_fly_escape_speed (2.5): the game's dodge is 40 ticks after the stop, never 2 (hits_stun_tumble70_dodge 457;
            // claim ult.damage.hitstun-cancel). A term that was on (the landing's dash, edges_fox 525) comes back.
            if (ex && (group >> 24) == 0x1E) {
                const bool masked = (x->term_masked[t / 32] >> (t % 32)) & 1;
                x->term_masked[t / 32] &= ~(1u << (t % 32));
                if (!masked) continue;
            }
            term_enable_core(x, t);
        } else {
            // unable_transition_term_group_ex on one term the status enabled by itself leaves it on (sub_landing_uniq_check shuts CONT_SQUAT_WAIT, enabled the tick before, yet the game squats into
            // SQUAT_WAIT out of the landing: claim ult.pass.drop-timing)
            if (ex && (group >> 24) == 0x1E && ((x->term_single[t / 32] >> (t % 32)) & 1)) continue;
            if (ex) ult_term_forbid(x, t, true);
            else if ((group >> 24) == 0x1F && ((x->term_single[t / 32] >> (t % 32)) & 1)) continue;
            ult_term_unable(x, t);
        }
    }
    return true;
}

// Whether the term is in the groups a cancel opens: on the ground the ones sub_wait_ground_check_common_pre enables (GROUND_SPECIAL .. GROUND),
// in the air the ones sub_air_check_fall_common_pre does (AIR_LANDING, AIR_SPECIAL .. AIR_JUMP_AERIAL; not the ledge's)
bool ult_term_in_cancel_groups(u32 id, bool air)
{
    u32 n = tn(id), base = 0;
    for (u32 g = 0; g < 18; g++) {
        bool open = air ? (g == 8 || (g >= 10 && g <= 17)) : g <= 7;
        if (open)
            for (u32 i = 0; i < kGroupLen[g]; i++)
                if (kGroupTerms[base + i] == n) return true;
        base += kGroupLen[g];
    }
    return false;
}
// is_enable_transition_term_group: some term of the group is on (the code asks it of a group it enabled whole or not at all)
bool ult_term_group_is(const UltExt *x, u32 group)
{
    u32 g = tn(group);
    if (g >= 18) return false;
    u32 base = 0;
    for (u32 i = 0; i < g; i++) base += kGroupLen[i];
    for (u32 i = 0; i < kGroupLen[g]; i++)
        if (ult_term_get(x, kGroupTerms[base + i])) return true;
    return false;
}

// --- the fighter's starting values -------------------------------------------------------------------------------------------
// The game's fighter set-up gives some instance variables a value other than 0 before any status runs (FighterWorkModule's init). The ones the
// common statuses read, each checked against the traces (claim ult.work.defaults):
void ult_wk_defaults(UltExt *x)
{
    memset(x->wi, 0, sizeof x->wi);
    memset(x->wf, 0, sizeof x->wf);
    memset(x->wk_set, 0, sizeof x->wk_set);
    x->wf[0x20] = 1.0F;   // FIGHTER_INSTANCE_WORK_ID_FLOAT_WALK_SPEED_MUL
    x->wf[0x01] = -1.0F;  // FLOAT_FALL_X_ACCEL_MUL (a fall's override of the control accel: negative = none; sub_fall_uniq_process_init_param asks 0 <= it)
    x->wf[0x02] = 1.0F;   // FLOAT_FALL_X_MAX_MUL
    x->wf[0x03] = 1.0F;   // FLOAT_MUL_FALL_X_ACCEL
    // INT_FORCE_DAMAGE_MOTION_KIND (0x5f): hash40("invalid") = 0x7fb997a80 (a fighter that forces no damage motion; sub_ftStatusUniqProcessDamage_getMotionKindSub)
    memset(x->wi_hi, 0, sizeof x->wi_hi);
    x->wi[0x5f] = (s32)0xfb997a80u;
    x->wi_hi[0x5f] = 0x7u;
}
