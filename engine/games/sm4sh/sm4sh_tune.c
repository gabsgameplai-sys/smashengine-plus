// sm4sh_tune.c — lab-mode parameter commits for Smash 4 (research/ui/modes_and_transitions.md "Balance config and lab mode").
//
// Three key spaces (sm_param.h): SM_PK_SM4SH_FP (a fighter's fighter_param.bin field, or a value of its fighter_param_vl groups),
// SM_PK_SM4SH_CP (fighter_param_common.bin) and SM_PK_SM4SH_MOVE (the numeric arguments of the ACMD hitbox and throw commands).
// The game's data is never written. Each kind of read goes through one accessor here, which hands back the committed value
// (the World's table: sm_param_committed) or the match pack's (sm_pack_find) in place of the loaded one, and the loaded value when
// neither names it:
//
//   sm4sh_fp / sm4sh_cp   (sm4sh_game.c)  fighter_param.bin field k, fighter_param_common.bin field k
//   sm4sh_vl              the fighter's vl groups' values (the specials' parameter rows, the weapons' groups, the reflector...)
//   sm4sh_move_arg        a hitbox / throw command's argument (sm4sh_hit.c op_hitbox, sm4sh_weapon.c weapon_hitbox,
//                         sm4sh_damage.c Throw_Specifier)
//
// Owners are the fighter's kind in the 1.1.7 table by its NAME (the loader's kind numbers differ between the 58- and 65-fighter
// builds), so a commit or pack means the same fighter on either; a weapon's boxes carry kind | (weapon def + 1) << 8. What a
// commit does not reach: a value the loader bakes into the character at match start (the hurtboxes, a weapon's flight speed and
// life, the stance flip) or reads once at spawn (the jump count); those keys are refused (fp 0, flip) or inert (the baked vl values).
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_script.h"
#include "sm4sh_tune.h"
#include "sm4sh_weapon.h"
#include "sm_pack.h"
#include "sm_param.h"

#include "gen/sm4sh_param_labels.h"

enum {
    VL_BIT = 1u << 23,   // the fp space's index: a vl value (group << 16 | flat index), else a fighter_param.bin field
    FP_MAX = 400,        // fighter_param.bin has 354 (1.1.7) / 360 (v16) fields
    CP_MAX = 1024,       // fighter_param_common.bin has 849 values
    VL_GROUP_MAX = 128,
    MOVE_COMMON = 1u << 23,
    MOVE_OFF_BITS = 18,  // a command's byte offset / 4 (the largest game.bin is 47 KB)
};

// ---- sim-safety floors ------------------------------------------------------------------------------------------------
// From the key alone (every peer reaches the same verdict without the game's data): every value is finite and within +-1e4
// (+-1e5 for a vl value); the few that are a divisor, a count or a size are bounded tighter. The panel offers narrower ranges.
typedef struct Floor { u16 index; f32 lo, hi; u8 whole; } Floor;

static const Floor kFpFloor[] = {
    { SM4SH_FP_JUMPSQUAT, 1, 120, 1 },   { SM4SH_FP_GRAVITY, 0, 20, 0 },      { SM4SH_FP_FALL_SPEED, 0, 50, 0 },
    { SM4SH_FP_FASTFALL_SPEED, 0, 50, 0 }, { SM4SH_FP_WEIGHT, 1, 10000, 0 },  { SM4SH_FP_JUMPS, 0, 15, 1 },
    { SM4SH_FP_MULTIJUMP, 0, 2, 1 },     { SM4SH_FP_SIZE, 0.01F, 20, 0 },     { SM4SH_FP_SHIELD_SIZE, 0, 100, 0 },
    { SM4SH_FP_LANDING_LIGHT, 0, 600, 0 }, { SM4SH_FP_LANDING_HEAVY, 0, 600, 0 }, { SM4SH_FP_LANDING_HEAVY_FRAME, 0, 600, 1 },
    { SM4SH_FP_LANDING_NAIR, 0, 600, 0 }, { SM4SH_FP_LANDING_FAIR, 0, 600, 0 }, { SM4SH_FP_LANDING_BAIR, 0, 600, 0 },
    { SM4SH_FP_LANDING_UAIR, 0, 600, 0 }, { SM4SH_FP_LANDING_DAIR, 0, 600, 0 }, { SM4SH_FP_JUMP_HEIGHT, 0, 500, 0 },
    { SM4SH_FP_HOP_HEIGHT, 0, 500, 0 },  { SM4SH_FP_AIRJUMP_HEIGHT, 0, 500, 0 },
    // the walk motion's rate divides by the middle walk speed (5) and by it plus the fast one (6) (sm4sh_status.c walk_motion_rate)
    { 5, 0.01F, 100, 0 },                { 6, 0, 100, 0 },
};
// fighter_param_common.bin values some rule divides by (the ledge's intangibility ramps, the damage fall's ramp)
static const Floor kCpFloor[] = { { 119, 0.01F, 10000, 0 }, { 121, 0.01F, 10000, 0 }, { 288, 0.01F, 10000, 0 } };

static void clamp_to(f32 *v, f32 lo, f32 hi, bool whole)
{
    if (*v < lo) *v = lo;
    if (*v > hi) *v = hi;
    if (whole) *v = (f32)(s32)(*v + (*v < 0.0F ? -0.5F : 0.5F));
}

static bool fp_check(u32 index, f32 *v)
{
    if (index & VL_BIT) {   // a vl value: group 1.. (group 0 is the motion table), flat index into the group
        if ((index >> 16 & 0x7F) == 0) return false;
        clamp_to(v, -1e5F, 1e5F, false);
        return true;
    }
    // 0 is the kind (the entry's own number); 289 / 296 are the stance flip, read once when the character loads
    if (index == 0 || index >= FP_MAX || index == SM4SH_FP_FLIP || index == SM4SH_FP_FLIP_V16) return false;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kFpFloor); i++)
        if (kFpFloor[i].index == index) return clamp_to(v, kFpFloor[i].lo, kFpFloor[i].hi, kFpFloor[i].whole), true;
    clamp_to(v, -1e4F, 1e4F, false);
    return true;
}

static bool cp_check(u32 index, f32 *v)
{
    if (index >= CP_MAX) return false;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kCpFloor); i++)
        if (kCpFloor[i].index == index) return clamp_to(v, kCpFloor[i].lo, kCpFloor[i].hi, kCpFloor[i].whole), true;
    clamp_to(v, -1e4F, 1e4F, false);
    return true;
}

// ---- the hitbox / throw commands' arguments ---------------------------------------------------------------------------
// Slot -> the command's argument (the words after the opcode and the marker, as sm4sh_hit.c reads them), its kind and range.
// A Hitbox's arguments are listed in sm4sh_hit.c; Throw_Specifier's damage / angle / kbg / wkb / bkb are its words 2..6, its hitlag_mul word 9.
typedef struct MoveSlot { const char *name; f32 lo, hi; u8 whole; } MoveSlot;
static const MoveSlot kSlot[SM4SH_MOVE_SLOTS] = {
    { "damage", 0, 1000, 0 },       { "angle", -32768, 32767, 1 },  { "kb_growth", 0, 1000, 1 },   { "kb_weight", 0, 1000, 1 },
    { "kb_base", 0, 1000, 1 },      { "size", 0, 200, 0 },          { "x", -1000, 1000, 0 },        { "y", -1000, 1000, 0 },
    { "z", -1000, 1000, 0 },        { "trip", -100, 100, 0 },       { "hitlag_mul", 0, 10, 0 },     { "sdi_mul", 0, 10, 0 },
    { "shield_damage", -1000, 1000, 1 }, { "x2", -1000, 1000, 0 },  { "y2", -1000, 1000, 0 },       { "z2", -1000, 1000, 0 },
};

static bool move_check(u32 index, f32 *v)
{
    u32 slot = index & 31u;
    if (slot >= SM4SH_MOVE_SLOTS) return false;
    clamp_to(v, kSlot[slot].lo, kSlot[slot].hi, kSlot[slot].whole);
    return true;
}

// ---- names ------------------------------------------------------------------------------------------------------------
// "sm4sh.fp.<field>[.label]", "sm4sh.vl.<group>.<flat index>", "sm4sh.cp.<field>[.label]", "sm4sh.move.[common.]<offset hex>.<slot>".
// The field number is the name; the label after it is a courtesy (the community's, Smash Forge's param_labels) and is not read
// back, so a relabelled field keeps its pack entries.
static const char *label_of(const Sm4shParamLabel *tab, int n, u32 index)
{
    for (int i = 0; i < n; i++)
        if (tab[i].entry == 0 && tab[i].group == 0 && tab[i].index == index) return tab[i].name;
    return NULL;
}

static void slug(const char *s, char *out, size_t cap)
{
    size_t n = 0;
    bool sep = false;
    for (; *s && n + 1 < cap && n < 40; s++) {
        if (isalnum((unsigned char)*s)) {
            if (sep && n) out[n++] = '_';
            sep = false;
            if (n + 1 < cap) out[n++] = (char)tolower((unsigned char)*s);
        } else {
            sep = true;
        }
    }
    out[n] = 0;
}

static void field_name(const char *pre, const Sm4shParamLabel *tab, int n, u32 index, char *out, size_t cap)
{
    const char *l = label_of(tab, n, index);
    char sl[48] = "";
    if (l) slug(l, sl, sizeof sl);
    if (sl[0]) snprintf(out, cap, "%s.%u.%s", pre, (unsigned)index, sl);
    else snprintf(out, cap, "%s.%u", pre, (unsigned)index);
}

static bool fp_name(u32 index, char *out, size_t cap)
{
    if (index & VL_BIT) {
        snprintf(out, cap, "sm4sh.vl.%u.%u", (unsigned)(index >> 16 & 0x7F), (unsigned)(index & 0xFFFFu));
        return true;
    }
    if (index >= FP_MAX) return false;
    field_name("sm4sh.fp", kSm4shLabels_fp, SM_ARRAY_COUNT(kSm4shLabels_fp), index, out, cap);
    return true;
}

static bool cp_name(u32 index, char *out, size_t cap)
{
    if (index >= CP_MAX) return false;
    field_name("sm4sh.cp", kSm4shLabels_fp_common, SM_ARRAY_COUNT(kSm4shLabels_fp_common), index, out, cap);
    return true;
}

static bool parse_uint(const char *s, u32 max, u32 *v, const char **end)
{
    char *e;
    unsigned long u = strtoul(s, &e, 10);
    if (e == s || u >= max) return false;
    *v = (u32)u, *end = e;
    return true;
}

static bool fp_index(const char *name, u32 *index)
{
    u32 a, b;
    const char *e;
    f32 probe = 0.0F;
    if (!strncmp(name, "sm4sh.fp.", 9)) {
        if (!parse_uint(name + 9, FP_MAX, &a, &e) || (*e && *e != '.')) return false;
        if (!fp_check(a, &probe)) return false;
        return *index = a, true;
    }
    if (!strncmp(name, "sm4sh.vl.", 9)) {
        if (!parse_uint(name + 9, VL_GROUP_MAX, &a, &e) || *e != '.' || !parse_uint(e + 1, 0x10000, &b, &e) || *e) return false;
        u32 i = VL_BIT | a << 16 | b;
        if (!fp_check(i, &probe)) return false;
        return *index = i, true;
    }
    return false;
}

static bool cp_index(const char *name, u32 *index)
{
    u32 a;
    const char *e;
    if (strncmp(name, "sm4sh.cp.", 9) || !parse_uint(name + 9, CP_MAX, &a, &e) || (*e && *e != '.')) return false;
    return *index = a, true;
}

static bool move_name(u32 index, char *out, size_t cap)
{
    if ((index & 31u) >= SM4SH_MOVE_SLOTS) return false;
    snprintf(out, cap, "sm4sh.move.%s%x.%s", index & MOVE_COMMON ? "common." : "", (unsigned)(((index >> 5) & ((1u << MOVE_OFF_BITS) - 1)) << 2),
             kSlot[index & 31u].name);
    return true;
}

static bool move_index(const char *name, u32 *index)
{
    if (strncmp(name, "sm4sh.move.", 11)) return false;
    const char *p = name + 11;
    u32 common = 0;
    if (!strncmp(p, "common.", 7)) common = MOVE_COMMON, p += 7;
    char *end;
    unsigned long off = strtoul(p, &end, 16);
    if (end == p || *end != '.' || (off & 3) || off >= (1ul << (MOVE_OFF_BITS + 2))) return false;
    for (u32 s = 0; s < SM4SH_MOVE_SLOTS; s++)
        if (!strcmp(end + 1, kSlot[s].name)) return *index = common | (u32)(off >> 2) << 5 | s, true;
    return false;
}

// An owner: the fighter's kind in the 1.1.7 table (sm4sh_fighters.h), a weapon's boxes with its def + 1 in the next byte.
static bool owner_name(u32 owner, char *out, size_t cap)
{
    const char *nm = (owner & 0xFF) < 0x100 ? sm4sh_kind_name((int)(owner & 0xFF)) : NULL;
    if (owner == SM_PARAM_COMMON || owner > 0xFFFF || !nm) return false;
    if (owner >> 8) snprintf(out, cap, "%s.w%u", nm, (unsigned)((owner >> 8) - 1));
    else snprintf(out, cap, "%s", nm);
    return true;
}

static bool owner_index(const char *text, u32 *owner)
{
    char b[48];
    snprintf(b, sizeof b, "%s", text);
    u32 w = 0;
    char *dot = strrchr(b, '.');
    if (dot && dot[1] == 'w' && dot[2]) {
        char *e;
        unsigned long u = strtoul(dot + 2, &e, 10);
        if (*e || u > 254) return false;
        w = (u32)u + 1, *dot = 0;
    }
    for (int k = 0; k <= SM4SH_KIND_TICO; k++) {
        const char *nm = sm4sh_kind_name(k);
        if (nm && !strcmp(nm, b)) return *owner = (u32)k | w << 8, true;
    }
    return false;
}

void sm4sh_tune_register(void)
{
    static const SmParamKeySpace fp = { fp_check, fp_name, fp_index, owner_name, owner_index };
    static const SmParamKeySpace cp = { cp_check, cp_name, cp_index, owner_name, owner_index };
    static const SmParamKeySpace mv = { move_check, move_name, move_index, owner_name, owner_index };
    sm_param_keyspace_register(SM_PK_SM4SH_FP, &fp);
    sm_param_keyspace_register(SM_PK_SM4SH_CP, &cp);
    sm_param_keyspace_register(SM_PK_SM4SH_MOVE, &mv);
}

u32 sm4sh_tune_owner_for(const char *name, s32 kind)
{
    for (int k = 0; k <= SM4SH_KIND_TICO; k++) {
        const char *nm = sm4sh_kind_name(k);
        if (nm && !strcmp(nm, name)) return (u32)k;
    }
    return kind >= 0 ? (u32)kind & 0xFF : 0xFF;
}

// ---- lookups ----------------------------------------------------------------------------------------------------------
// A committed value (exact owner, then every owner) over the pack's (the same), over the loaded one.
static bool lookup(const World *w, u32 key, u32 owner, f32 *out)
{
    if (w->params.n && sm_param_committed(&w->params, key, owner, out)) return true;
    const SmPack *pk = sim_ofc(w)->pack;
    return pk && pk->n && sm_pack_find(pk, key, owner, out);
}

// Lab mode's grouped chart: the player whose fighter read it and the status it was in.
static u32 lab_ctx(const World *w, const Entity *e)
{
    if (!e) return 0;
    if (e->kind == SM_KIND_ARTICLE && sm4sh_is_weapon(e)) {   // a weapon's read is its owner's
        const Entity *o = world_entity((World *)(uintptr_t)w, e->link.owner);
        return o && o != e ? lab_ctx(w, o) : 0;
    }
    return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH && e->fighter.port >= 0 && e->fighter.port < SM_PARAM_PLAYERS
               ? sm_param_ctx((u32)e->fighter.port, (u32)e->sm.id)
               : 0;
}

void sm4sh_lab_status(const World *w, const Entity *e, s32 status)
{
    if (e->kind != SM_KIND_FIGHTER || e->fighter.port < 0) return;
    const char *nm = sm4sh_status_name(status);
    char b[24];
    if (!nm) snprintf(b, sizeof b, "0x%x", (unsigned)status), nm = b;
    sm_param_action(SM_PARAM_GAME_SM4SH, (u32)e->fighter.port, sm4sh_char(w, e)->tune_owner, (u32)status, nm, (u32)w->tick);
}

// What the data held for each parameter the recorder has seen (presentation: the editor's "default" and slider range; never read by a
// step). Open addressing by the recorder's id; a full table drops new entries.
enum { SHIP_CAP = 8192 };
static struct { SmParamId id; f32 v; } s_ship[SHIP_CAP];

static void ship_note(SmParamId id, f32 v)
{
    u32 h = (u32)((id ^ id >> 29) * 0x9E3779B1u) & (SHIP_CAP - 1);
    for (u32 i = 0; i < 64; i++, h = (h + 1) & (SHIP_CAP - 1)) {
        if (s_ship[h].id == id) return;
        if (!s_ship[h].id) {
            s_ship[h].id = id, s_ship[h].v = v;
            return;
        }
    }
}

bool sm4sh_tune_shipped(u32 key, u32 owner, f32 *shipped)
{
    const SmParamId id = sm_param_id(SM_PARAM_GAME_SM4SH, owner, key >> SM_PK_SHIFT, key & 0xFFFFFFu);
    u32 h = (u32)((id ^ id >> 29) * 0x9E3779B1u) & (SHIP_CAP - 1);
    for (u32 i = 0; i < 64; i++, h = (h + 1) & (SHIP_CAP - 1)) {
        if (s_ship[h].id == id) return *shipped = s_ship[h].v, true;
        if (!s_ship[h].id) break;
    }
    return false;
}

bool sm4sh_tune_range(u32 key, f32 shipped, f32 *lo, f32 *hi, bool *whole)
{
    const u32 space = key >> SM_PK_SHIFT, index = key & 0xFFFFFFu;
    f32 floor_lo = -1e9F, floor_hi = 1e9F;
    *whole = false;
    if (space == SM_PK_SM4SH_MOVE && (index & 31u) < SM4SH_MOVE_SLOTS) *whole = kSlot[index & 31u].whole;
    // the sim's own floor (the check clamps a probe to it)
    f32 a = -1e30F, b = 1e30F;
    const SmParamKeySpace *ks = sm_param_keyspace(space);
    if (!ks || !ks->check(index, &a) || !ks->check(index, &b)) return false;
    floor_lo = a, floor_hi = b;
    if (space != SM_PK_SM4SH_MOVE) {
        for (u32 i = 0; space == SM_PK_SM4SH_FP && !(index & VL_BIT) && i < SM_ARRAY_COUNT(kFpFloor); i++)
            if (kFpFloor[i].index == index) *whole = kFpFloor[i].whole;
    }
    // around the shipped value: from 0 (or three times a negative one) to three times it, at least 1 wide (a whole one: at least 4 or 20 for a hitbox's)
    if (shipped >= 0.0F) *lo = 0.0F, *hi = shipped * 3.0F < 1.0F ? 1.0F : shipped * 3.0F;
    else *lo = shipped * 3.0F, *hi = 0.0F;
    if (*whole && *hi < 4.0F) *hi = 4.0F;
    if (*lo < floor_lo) *lo = floor_lo;
    if (*hi > floor_hi) *hi = floor_hi;
    if (shipped < *lo) *lo = shipped;   // (the shipped value is always on the slider)
    if (shipped > *hi) *hi = shipped;
    return true;
}

static bool any_commits(const World *w)
{
    const SmPack *pk = sim_ofc(w)->pack;
    return w->params.n || (pk && pk->n);
}

f32 sm4sh_tune_fp(const World *w, const Entity *e, const Sm4shChar *c, u32 field, f32 v)
{
    f32 r;
    const SmParamId id = sm_param_id(SM_PARAM_GAME_SM4SH, c->tune_owner, SM_PK_SM4SH_FP, field);
    if (sm_param_on) ship_note(id, v);
    if (any_commits(w) && lookup(w, SM_PK(SM_PK_SM4SH_FP, field), c->tune_owner, &r)) v = r;
    sm_param_note_in(id, (u32)w->tick, v, lab_ctx(w, e));
    return v;
}

f32 sm4sh_tune_cp(const World *w, const Entity *e, u32 field, f32 v)
{
    f32 r;
    const SmParamId id = sm_param_id(SM_PARAM_GAME_SM4SH, SM_PARAM_COMMON, SM_PK_SM4SH_CP, field);
    if (sm_param_on) ship_note(id, v);
    if (any_commits(w) && lookup(w, SM_PK(SM_PK_SM4SH_CP, field), SM_PARAM_COMMON, &r)) v = r;
    sm_param_note_in(id, (u32)w->tick, v, lab_ctx(w, e));
    return v;
}

// Groups whose rows (a Mii special's variants) are shorter than the file's values over its count: the game's row k starts at k x stride,
// the rest of the values follow the last row. The Brawler's down special group 15 (124 values, 4 rows): stride 29, not 31 (the Cemu systrace
// of each variant's float reads 0x08000000 | column: Feint Jump's column 10 reads 20.0, 15 and 16 9.0, 19 1.0, the flat values 39, 44, 45, 48;
// Counter Throw's column 20 reads 0.2, flat 78; claim sm4sh.mii.vl-stride). The Gunner's down special group 15 (100 values): stride 23, not
// 25 (Absorbing Vortex's int 0x18000007 reads 18, flat 53; every row's column 15 is then 1, flat 15, 38, 61, 84).
static const struct { const char *fighter; u32 group, stride; } kVlStride[] = {
    { "miifighter", 15, 29 },
    { "miigunner", 15, 23 },
};

u32 sm4sh_vl_stride(const Sm4shChar *ch, u32 g)
{
    if (!ch || g >= ch->nvl) return 0;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kVlStride); i++)
        if (kVlStride[i].group == g && !strcmp(kVlStride[i].fighter, ch->base.name)) return kVlStride[i].stride;
    return ch->vl[g].per;
}

f32 sm4sh_vl(const World *w, const Entity *e, const Sm4shChar *ch, u32 g, u32 flat)
{
    if (!ch || g == 0 || g >= ch->nvl || g >= VL_GROUP_MAX) return 0.0F;
    const Sm4shVlGroup *vg = &ch->vl[g];
    if (!vg->v || flat >= (u32)vg->count * vg->per || flat > 0xFFFFu) return 0.0F;
    f32 v = vg->v[flat], r;
    const u32 index = VL_BIT | g << 16 | flat;
    const SmParamId id = sm_param_id(SM_PARAM_GAME_SM4SH, ch->tune_owner, SM_PK_SM4SH_FP, index);
    if (sm_param_on) ship_note(id, v);
    if (any_commits(w) && lookup(w, SM_PK(SM_PK_SM4SH_FP, index), ch->tune_owner, &r)) v = vg->isint[flat] ? (f32)(s32)r : r;
    sm_param_note_in(id, (u32)w->tick, v, lab_ctx(w, e));
    return v;
}

// ---- hitbox / throw arguments -----------------------------------------------------------------------------------------
static u32 move_owner(const World *w, const Entity *e, u32 marker)
{
    if (marker >> 31) return SM_PARAM_COMMON;
    if (sm4sh_is_weapon(e)) {
        const Sm4shWeaponExt *x = sm4sh_cwext(e);
        const CharData *cd = world_char(w, x->chr);
        if (!cd || cd->game != SM_GAME_SM4SH) return 0xFF;
        return ((const Sm4shChar *)cd)->tune_owner | ((u32)x->def + 1u) << 8;
    }
    // (Olimar's Pikmin article script runs on the fighter and has a file of its own: its offsets are not the body's, so its boxes are
    // a weapon-like owner, def 254)
    return sm4sh_char(w, e)->tune_owner | (sm4sh_cext(e)->in_art_thread ? 0xFF00u : 0u);
}

// The command's label for the list: the action it ran in and the slot ("Attack11 hitbox 1 damage" is the box's own id; the id
// is not part of the identity, the command is).
static void move_label(const World *w, const Entity *e, SmParamId id, u32 slot)
{
    if (sm_param_has_label(id)) return;
    char label[96];
    const char *nm = NULL;
    if (sm4sh_is_weapon(e)) {
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        nm = d ? d->name : NULL;
    } else {
        nm = sm4sh_status_name(sm4sh_cext(e)->status);
    }
    snprintf(label, sizeof label, "%s %s", nm ? nm : "?", kSlot[slot].name);
    sm_param_set_label(id, label);
}

f32 sm4sh_move_arg(const World *w, const Entity *e, u32 marker, u32 slot, f32 base)
{
    if (marker == SM4SH_NO_TARGET || slot >= SM4SH_MOVE_SLOTS || (marker & 0x7FFFFFFFu) >= (1u << (MOVE_OFF_BITS + 2))) return base;
    const u32 owner = move_owner(w, e, marker);
    const u32 index = (marker >> 31 ? MOVE_COMMON : 0u) | ((marker & 0x7FFFFFFFu) >> 2) << 5 | slot;
    f32 r;
    const SmParamId id = sm_param_id(SM_PARAM_GAME_SM4SH, owner, SM_PK_SM4SH_MOVE, index);
    if (sm_param_on) ship_note(id, base);
    if (any_commits(w) && lookup(w, SM_PK(SM_PK_SM4SH_MOVE, index), owner, &r)) base = r;
    if (sm_param_on) {
        sm_param_note_in(id, (u32)w->tick, base, lab_ctx(w, e));
        move_label(w, e, id, slot);
    }
    return base;
}

// ---- the browser's views ----------------------------------------------------------------------------------------------
bool sm4sh_fighter_info(const World *w, const Entity *e, u32 *owner, const char **name)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const Sm4shChar *c = sm4sh_char(w, e);
    *owner = c->tune_owner, *name = c->base.name;
    return true;
}
