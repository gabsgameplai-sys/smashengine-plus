// ssb64_tune.c — lab-mode parameter commits for SSB64 (ssb64_tune.h; the model is melee_tune.c).
#include "ssb64_tune.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gen/ssb64_motion_names.h"
#include "sm_pack.h"
#include "ssb64_game.h"
#include "ssb64_weapon.h"

// --- fighter attributes (FTAttributes, ref: src/ft/fttypes.h) ---------------------------------------------------------

typedef struct AttrField {
    const char *name;   // the generator's field name (gen/ssb64_data.h FTAttributes_<name>)
    u16 off;
    u8 kind;            // SSB64_AK_*
    u8 at_spawn;        // read once when the fighter is made (the body)
    f32 lo, hi;         // sim safety: what a malformed commit is clamped into
} AttrField;

// The tunable fields: the physics, timing, jump, weight, shield and item-handling values the states read. Left out: the
// cosmetic and camera values (shadow, halo, camera zoom, colours), sounds, joint ids, pointers, the move-availability
// bits, the metallic flag and the damage collision descriptors (hurtboxes, built at match start).
#define F(n, o) { #n, o, SSB64_AK_F32, 0, -1000.0F, 1000.0F }
#define FL(n, o, lo, hi) { #n, o, SSB64_AK_F32, 0, lo, hi }
#define FS(n, o) { #n, o, SSB64_AK_F32, 1, -1000.0F, 1000.0F }
static const AttrField kAttr[] = {
    FS(size, 0x00),
    FL(walkslow_anim_length, 0x04, 1.0F, 1000.0F), FL(walkmiddle_anim_length, 0x08, 1.0F, 1000.0F),   // (divisors of the walk's blend)
    FL(walkfast_anim_length, 0x0C, 1.0F, 1000.0F),
    F(throw_walkslow_anim_length, 0x10), F(throw_walkmiddle_anim_length, 0x14), F(throw_walkfast_anim_length, 0x18),
    F(rebound_anim_length, 0x1C), F(walk_speed_mul, 0x20), F(traction, 0x24), F(dash_speed, 0x28), F(dash_decel, 0x2C),
    F(run_speed, 0x30), F(kneebend_anim_length, 0x34), F(jump_vel_x, 0x38), F(jump_height_mul, 0x3C), F(jump_height_base, 0x40),
    F(jumpaerial_vel_x, 0x44), F(jumpaerial_height, 0x48), F(air_accel, 0x4C), F(air_speed_max_x, 0x50), F(air_friction, 0x54),
    F(gravity, 0x58), F(tvel_base, 0x5C), F(tvel_fast, 0x60),
    { "jumps_max", 0x64, SSB64_AK_S32, 0, 0.0F, 16.0F },
    FL(weight, 0x68, 1.0F, 1000.0F), F(attack1_followup_frames, 0x6C), F(dash_to_run, 0x70), F(shield_size, 0x74),
    F(shield_break_vel_y, 0x78), F(jostle_width, 0x80), F(jostle_x, 0x84),
    FS(map_coll_top, 0x9C), FS(map_coll_center, 0xA0), FS(map_coll_bottom, 0xA4), FS(map_coll_width, 0xA8),
    FS(cliffcatch_coll_x, 0xAC), FS(cliffcatch_coll_y, 0xB0),
    F(item_pickup_pickup_offset_light_x, 0xC4), F(item_pickup_pickup_offset_light_y, 0xC8),
    F(item_pickup_pickup_range_light_x, 0xCC), F(item_pickup_pickup_range_light_y, 0xD0),
    F(item_pickup_pickup_offset_heavy_x, 0xD4), F(item_pickup_pickup_offset_heavy_y, 0xD8),
    F(item_pickup_pickup_range_heavy_x, 0xDC), F(item_pickup_pickup_range_heavy_y, 0xE0),
    { "itemthrow_vel_scale", 0xE4, SSB64_AK_U16, 0, 0.0F, 1000.0F }, { "itemthrow_damage_scale", 0xE6, SSB64_AK_U16, 0, 0.0F, 1000.0F },
};
#undef F
#undef FL
#undef FS
#define NATTR ((int)(sizeof kAttr / sizeof kAttr[0]))

static const AttrField *attr_field(u32 off)
{
    for (int i = 0; i < NATTR; i++)
        if (kAttr[i].off == off) return &kAttr[i];
    return NULL;
}

static f32 attr_clamp(const AttrField *f, f32 v)
{
    if (v < f->lo) v = f->lo;
    if (v > f->hi) v = f->hi;
    if (f->kind != SSB64_AK_F32) v = (f32)(s32)(v + 0.5F);   // a whole number (the bounds are not negative)
    return v;
}

// What sim safety allows, from the key alone. The panel offers narrower ranges around the shipped value.
static bool attr_check(u32 off, f32 *v)
{
    const AttrField *f = attr_field(off);
    if (!f) return false;
    *v = attr_clamp(f, *v);
    return true;
}

static bool attr_name(u32 off, char *out, size_t cap)
{
    const AttrField *f = attr_field(off);
    if (!f) return false;
    snprintf(out, cap, "ssb64.attr.%s", f->name);
    return true;
}

static bool attr_index(const char *name, u32 *off)
{
    if (strncmp(name, "ssb64.attr.", 11)) return false;
    for (int i = 0; i < NATTR; i++)
        if (!strcmp(kAttr[i].name, name + 11)) return *off = kAttr[i].off, true;
    return false;
}

static bool owner_name(u32 kind, char *out, size_t cap)
{
    if (kind >= (u32)SM_ARRAY_COUNT(kSSB64Chars)) return false;
    snprintf(out, cap, "%s", kSSB64Chars[kind].name);
    return true;
}

static bool owner_index(const char *text, u32 *kind)
{
    for (int i = 0; i < SM_ARRAY_COUNT(kSSB64Chars); i++)
        if (!strcmp(kSSB64Chars[i].name, text)) return *kind = (u32)i, true;
    return false;
}

// --- move arguments ---------------------------------------------------------------------------------------------------

static const struct { const char *name; s32 lo, hi; } kSlot[SSB64_MV_SLOTS] = {
    [SSB64_MV_DAMAGE] = { "damage", 0, 255 },          [SSB64_MV_SIZE] = { "size", 0, 65535 },
    [SSB64_MV_X] = { "x_offset", -32768, 32767 },      [SSB64_MV_Y] = { "y_offset", -32768, 32767 },
    [SSB64_MV_Z] = { "z_offset", -32768, 32767 },      [SSB64_MV_ANGLE] = { "angle", -512, 511 },
    [SSB64_MV_KBG] = { "kb_growth", 0, 1023 },         [SSB64_MV_KBW] = { "kb_weight", 0, 1023 },
    [SSB64_MV_KBB] = { "kb_base", 0, 1023 },           [SSB64_MV_SHIELD] = { "shield_damage", -128, 127 },
    [SSB64_MV_X1] = { "x_offset2", -32768, 32767 },    [SSB64_MV_Y1] = { "y_offset2", -32768, 32767 },
    [SSB64_MV_Z1] = { "z_offset2", -32768, 32767 },
    [SSB64_MV_TH_DAMAGE] = { "throw_damage", 0, 999 }, [SSB64_MV_TH_ANGLE] = { "throw_angle", -512, 511 },
    [SSB64_MV_TH_KBG] = { "throw_kb_growth", 0, 1023 }, [SSB64_MV_TH_KBW] = { "throw_kb_weight", 0, 1023 },
    [SSB64_MV_TH_KBB] = { "throw_kb_base", 0, 1023 },
};

const char *ssb64_move_slot_name(u32 slot) { return slot < SSB64_MV_SLOTS && kSlot[slot].name ? kSlot[slot].name : "?"; }

// Is `index` a key of the space: a file event / throw slot, or a weapon of a kind the engine has and a slot weapons use.
static bool move_valid(u32 index)
{
    const u32 slot = index & 31u;
    if (slot >= SSB64_MV_SLOTS || !kSlot[slot].name) return false;
    if (index & SSB64_MOVE_WP_FLAG) {
        if (index & 0x7FE000u) return false;   // (bits 22..13 are unused)
        return slot <= SSB64_MV_Z1 && ssb64_weapon_desc((s32)(index >> 5 & 0xFFu)) != NULL;
    }
    return slot <= SSB64_MV_SHIELD || slot >= SSB64_MV_TH_DAMAGE;
}

static bool move_check(u32 index, f32 *v)
{
    if (!move_valid(index)) return false;
    const u32 slot = index & 31u;
    f32 lo = (f32)kSlot[slot].lo, hi = (f32)kSlot[slot].hi;
    if (*v < lo) *v = lo;
    if (*v > hi) *v = hi;
    *v = (f32)(s32)(*v + (*v < 0.0F ? -0.5F : 0.5F));   // a whole number
    return true;
}

static const char *wp_name(u32 kind)
{
    const SSB64WeaponDesc *d = ssb64_weapon_desc((s32)kind);
    return d && d->name ? d->name : NULL;
}

// "ssb64.move.<file offset, hex>.<slot>", e.g. ssb64.move.1c40.damage; "ssb64.wp.<weapon>.<slot>", e.g. ssb64.wp.fireball.damage
static bool move_name(u32 index, char *out, size_t cap)
{
    if (!move_valid(index)) return false;
    if (index & SSB64_MOVE_WP_FLAG) {
        const char *n = wp_name(index >> 5 & 0xFFu);
        if (!n) return false;
        snprintf(out, cap, "ssb64.wp.%s.%s", n, kSlot[index & 31u].name);
    } else {
        snprintf(out, cap, "ssb64.move.%x.%s", (unsigned)((index >> 5) << 2), kSlot[index & 31u].name);
    }
    return true;
}

static bool move_index(const char *name, u32 *index)
{
    if (!strncmp(name, "ssb64.wp.", 9)) {
        const char *dot = strrchr(name, '.');
        if (!dot || dot < name + 9) return false;
        char w[48];
        size_t n = (size_t)(dot - (name + 9));
        if (n == 0 || n >= sizeof w) return false;
        memcpy(w, name + 9, n), w[n] = 0;
        for (u32 k = 0; k < 64; k++) {
            const char *wn = wp_name(k);
            if (!wn || strcmp(wn, w)) continue;
            for (u32 s = 0; s <= SSB64_MV_Z1; s++)
                if (!strcmp(dot + 1, kSlot[s].name)) return *index = SSB64_MOVE_WEAPON(k, s), true;
            return false;
        }
        return false;
    }
    if (strncmp(name, "ssb64.move.", 11)) return false;
    char *end;
    unsigned long off = strtoul(name + 11, &end, 16);
    if (end == name + 11 || *end != '.' || (off & 3) || off >= (1ul << 20)) return false;
    for (u32 s = 0; s < SSB64_MV_SLOTS; s++) {
        if (!kSlot[s].name || strcmp(end + 1, kSlot[s].name)) continue;
        u32 ix = SSB64_MOVE_FILE(off, s);
        return move_valid(ix) ? (*index = ix, true) : false;
    }
    return false;
}

void ssb64_tune_register(void)
{
    static const SmParamKeySpace attr = { attr_check, attr_name, attr_index, owner_name, owner_index };
    static const SmParamKeySpace move = { move_check, move_name, move_index, owner_name, owner_index };
    sm_param_keyspace_register(SM_PK_SSB64_ATTR, &attr);
    sm_param_keyspace_register(SM_PK_SSB64_MOVE, &move);
}

// --- the value sources: the World's commit table over the match's pack ------------------------------------------------

// The value for (key, owner): a commit (exact owner, then all owners) before the pack's. False when neither names it.
static bool source(const World *w, u32 key, u32 owner, f32 *out)
{
    const ParamState *ps = &w->params;
    if (ps->n && sm_param_committed(ps, key, owner, out)) return true;
    const SmPack *pk = sim_ofc(w)->pack;
    return pk && pk->n && sm_pack_find(pk, key, owner, out);
}

static inline bool any_source(const World *w)
{
    const SmPack *pk = sim_ofc(w)->pack;
    return w->params.n || (pk && pk->n);
}

static void put_be32(u8 *p, u32 u) { p[0] = (u8)(u >> 24), p[1] = (u8)(u >> 16), p[2] = (u8)(u >> 8), p[3] = (u8)u; }

// Apply the entries of a table sorted by (key, owner) that name this fighter's attributes onto `out` (a copy of `src` made at
// the first one): the all-owners values first, then the exact kind's, so the exact one wins.
static bool apply_entries(const ParamCommit *e, u32 n, u32 kind, const u8 *src, u8 *out, bool patched)
{
    for (int pass = 0; pass < 2; pass++) {
        const u32 want = pass == 0 ? SM_PARAM_OWNER_ALL : kind;
        for (u32 i = 0; i < n; i++) {
            const ParamCommit *c = &e[i];
            if ((c->sym >> SM_PK_SHIFT) != SM_PK_SSB64_ATTR || c->owner != want) continue;
            const AttrField *f = attr_field(c->sym & 0xFFFFFFu);
            if (!f) continue;
            if (!patched) memcpy(out, src, FTAttributes_SIZE), patched = true;
            if (f->kind == SSB64_AK_F32) {
                u32 bits;
                memcpy(&bits, &c->value, 4);
                put_be32(out + f->off, bits);
            } else if (f->kind == SSB64_AK_S32) {
                put_be32(out + f->off, (u32)(s32)c->value);
            } else {
                u32 v = (u32)(s32)c->value;
                out[f->off] = (u8)(v >> 8), out[f->off + 1] = (u8)v;
            }
        }
    }
    return patched;
}

const u8 *ssb64_attr_patched(const World *w, const Entity *e, const u8 *base)
{
    static u8 blocks[16][FTAttributes_SIZE];
    const u32 kind = (u32)ssb64_char(w, e)->base.kind;
    u8 *out = blocks[(u32)entity_index(w, e) & 15u];
    bool patched = false;
    const SmPack *pk = sim_ofc(w)->pack;
    if (pk && pk->n) {   // the pack's attribute keys are one contiguous run of its sorted table
        u32 lo = 0, hi = pk->n;
        while (lo < hi) {
            u32 mid = lo + (hi - lo) / 2;
            if ((pk->e[mid].sym >> SM_PK_SHIFT) < SM_PK_SSB64_ATTR) lo = mid + 1;
            else hi = mid;
        }
        u32 end = lo;
        while (end < pk->n && (pk->e[end].sym >> SM_PK_SHIFT) == SM_PK_SSB64_ATTR) end++;
        patched = apply_entries(pk->e + lo, end - lo, kind, base, out, false);
    }
    if (w->params.n) patched = apply_entries(w->params.e, w->params.n, kind, base, out, patched);
    return patched ? out : base;
}

bool ssb64_tune_active(const World *w) { return any_source(w) || sm_param_on; }

// --- attribute reads for the recorder ---------------------------------------------------------------------------------

f32 ssb64_attr_read(const u8 *block, u32 off, u8 kind)
{
    switch (kind) {
    case SSB64_AK_S32: return (f32)be_s32(block + off);
    case SSB64_AK_U16: return (f32)be_u16(block + off);
    default: return be_f32(block + off);
    }
}

// A field's index in kAttr by its name, cached by the name's address (each ATTR use passes its own string literal). -1: not a
// tunable. (Presentation only: not sim state, never read by a step.)
static s32 field_lookup(const char *field)
{
    enum { CACHE = 256 };
    static struct { const char *name; s32 idx; } cache[CACHE];
    u32 h = (u32)(((uintptr_t)field >> 3) * 2654435761u) & (CACHE - 1);
    for (u32 i = 0; i < CACHE; i++, h = (h + 1) & (CACHE - 1)) {
        if (cache[h].name == field) return cache[h].idx;
        if (!cache[h].name) {
            s32 d = -1;
            for (int k = 0; k < NATTR; k++)
                if (!strcmp(kAttr[k].name, field)) d = k;
            cache[h].name = field, cache[h].idx = d;
            return d;
        }
    }
    return -1;
}

const u8 *ssb64_attr_noted(const World *w, const Entity *e, const char *field)
{
    const u8 *b = ssb64_attr(w, e);
    s32 d = field_lookup(field);
    if (d < 0) return b;
    const AttrField *f = &kAttr[d];
    sm_param_note(sm_param_id(SM_PARAM_GAME_SSB64, (u32)ssb64_char(w, e)->base.kind, SM_PK_SSB64_ATTR, f->off), (u32)w->tick,
                  ssb64_attr_read(b, f->off, f->kind));
    return b;
}

// --- hitbox events, throws, weapons -------------------------------------------------------------------------------------

static void note_move(const World *w, const Entity *e, u32 kind, u32 index, s32 value)
{
    const SmParamId id = sm_param_id(SM_PARAM_GAME_SSB64, kind, SM_PK_SSB64_MOVE, index);
    sm_param_note(id, (u32)w->tick, (f32)value);
    if (sm_param_has_label(id)) return;
    char label[96];
    const StateDef *sd = e && e->kind == SM_KIND_FIGHTER ? ssb64_entity_state_def(w, e) : NULL;
    if (index & SSB64_MOVE_WP_FLAG) snprintf(label, sizeof label, "%s %s", wp_name(index >> 5 & 0xFFu), kSlot[index & 31u].name);
    else snprintf(label, sizeof label, "%s %s", sd && sd->name ? sd->name : "?", kSlot[index & 31u].name);
    sm_param_set_label(id, label);
}

s32 ssb64_move_arg(const World *w, const Entity *e, u32 off, u32 slot, s32 base)
{
    if (off == SSB64_MOVE_NO_OFFSET || off >= (1u << 20)) return base;
    if (!any_source(w) && !sm_param_on) return base;
    const u32 kind = (u32)ssb64_char(w, e)->base.kind, index = SSB64_MOVE_FILE(off, slot);
    f32 v;
    s32 r = source(w, SM_PK(SM_PK_SSB64_MOVE, index), kind, &v) ? (s32)v : base;
    if (sm_param_on) note_move(w, e, kind, index, r);
    return r;
}

static void patch_throw_slot(const World *w, u32 kind, u32 off, u32 slot, u32 field, u8 *out, bool *patched, const u8 *src)
{
    f32 v;
    if (!source(w, SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(off, slot)), kind, &v)) return;
    if (!*patched) memcpy(out, src, FTThrowHitDesc_SIZE), *patched = true;
    put_be32(out + field, (u32)(s32)v);
}

const u8 *ssb64_throw_desc(const World *w, const Entity *thrower, vaddr32 desc)
{
    const u8 *d = data_ptr(world_data(w, SM_GAME_SSB64), desc);
    if (!any_source(w) && !sm_param_on) return d;
    const SSB64Char *c = ssb64_char(w, thrower);
    if (!c->motion_base || desc < c->motion_base || desc - c->motion_base >= (1u << 20)) return d;
    const u32 off = desc - c->motion_base, kind = (u32)c->base.kind;
    static u8 ring[4][FTThrowHitDesc_SIZE];
    static u32 next;
    u8 *out = ring[next & 3u];
    bool patched = false;
    static const struct { u32 slot, field; } kF[5] = { { SSB64_MV_TH_DAMAGE, 0x4 }, { SSB64_MV_TH_ANGLE, 0x8 }, { SSB64_MV_TH_KBG, 0xC },
                                                       { SSB64_MV_TH_KBW, 0x10 }, { SSB64_MV_TH_KBB, 0x14 } };
    if (any_source(w))
        for (int i = 0; i < 5; i++) patch_throw_slot(w, kind, off, kF[i].slot, kF[i].field, out, &patched, d);
    const u8 *r = patched ? out : d;
    if (patched) next++;
    if (sm_param_on)
        for (int i = 0; i < 5; i++) note_move(w, thrower, kind, SSB64_MOVE_FILE(off, kF[i].slot), be_s32(r + kF[i].field));
    return r;
}

s32 ssb64_wp_arg(const World *w, const Entity *owner, u32 wkind, u32 slot, s32 base)
{
    if (!any_source(w) && !sm_param_on) return base;
    const u32 kind = (u32)ssb64_char(w, owner)->base.kind, index = SSB64_MOVE_WEAPON(wkind, slot);
    f32 v;
    s32 r = source(w, SM_PK(SM_PK_SSB64_MOVE, index), kind, &v) ? (s32)v : base;
    if (sm_param_on) note_move(w, owner, kind, index, r);
    return r;
}

// --- the browser's view ---------------------------------------------------------------------------------------------------

u32 ssb64_attr_tunable_count(void) { return (u32)NATTR; }

bool ssb64_attr_tunable(u32 i, const char **name, u32 *off, u8 *kind, bool *at_spawn)
{
    if (i >= (u32)NATTR) return false;
    *name = kAttr[i].name, *off = kAttr[i].off, *kind = kAttr[i].kind, *at_spawn = kAttr[i].at_spawn != 0;
    return true;
}

bool ssb64_fighter_info(const World *w, const Entity *e, u32 *kind, const char **name)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SSB64) return false;
    const u32 k = (u32)ssb64_char(w, e)->base.kind;
    if (k >= (u32)SM_ARRAY_COUNT(kSSB64Chars)) return false;
    *kind = k, *name = kSSB64Chars[k].name;
    return true;
}

const u8 *ssb64_attr_shipped(const World *w, const Entity *e) { return data_ptr(world_data(w, SM_GAME_SSB64), ssb64_char(w, e)->attr); }
const u8 *ssb64_attr_now(const World *w, const Entity *e) { return ssb64_attr(w, e); }

u32 ssb64_move_count(const World *w, const Entity *e) { return (u32)ssb64_char(w, e)->nmotions; }

const char *ssb64_move_name(const World *w, const Entity *e, u32 motion)
{
    const SSB64Char *c = ssb64_char(w, e);
    const s32 k = c->base.kind;
    if (motion < SSB64_COMMON_MOTIONS) return kSSB64CommonMotionNames[motion];
    if (k >= 0 && k < 12 && (s32)motion - SSB64_COMMON_MOTIONS < kSSB64SpecialMotionNames[k].n)
        return kSSB64SpecialMotionNames[k].names[motion - SSB64_COMMON_MOTIONS];
    return "";
}

static u32 ubits(u32 v, int hi, int n) { return (v >> (hi - n + 1)) & ((1u << n) - 1u); }
static s32 sbits(u32 v, int hi, int n) { return (s32)(v << (31 - hi)) >> (32 - n); }

u32 ssb64_move_boxes(const World *w, const Entity *e, u32 motion, Ssb64MoveBox *out, u32 cap)
{
    const SSB64Char *c = ssb64_char(w, e);
    if (motion >= (u32)c->nmotions || !c->scripts[motion]) return 0;
    const Script *sc = world_script(w, c->scripts[motion]);
    if (!sc) return 0;
    u32 n = 0;
    for (u32 p = 0; p < sc->nwords && n < cap;) {
        const u32 hdr = sc->words[p], nargs = SM_SCRIPT_NARGS(hdr);
        if (p + 1 + nargs > sc->nwords) break;
        if (SM_SCRIPT_OP(hdr) == SOP_GAME && nargs >= 2 && sc->words[p + 1] == SSB64_SOP_RAW) {
            const u32 *a = sc->words + p + 2;
            const u32 na = nargs - 1, ev = a[0] >> 26;
            const u32 off = a[na - 1];   // the translator's trailing word
            Ssb64MoveBox *b = &out[n];
            bool ok = false;
            memset(b, 0, sizeof *b);
            if ((ev == 3 || ev == 4) && na == 6) {
                b->has[SSB64_MV_DAMAGE] = b->has[SSB64_MV_SIZE] = b->has[SSB64_MV_X] = b->has[SSB64_MV_Y] = b->has[SSB64_MV_Z] = true;
                b->has[SSB64_MV_ANGLE] = b->has[SSB64_MV_KBG] = b->has[SSB64_MV_KBW] = b->has[SSB64_MV_KBB] = b->has[SSB64_MV_SHIELD] = true;
                b->base[SSB64_MV_DAMAGE] = (s32)ubits(a[0], 12, 8), b->base[SSB64_MV_SIZE] = (s32)ubits(a[1], 31, 16);
                b->base[SSB64_MV_X] = sbits(a[1], 15, 16), b->base[SSB64_MV_Y] = sbits(a[2], 31, 16), b->base[SSB64_MV_Z] = sbits(a[2], 15, 16);
                b->base[SSB64_MV_ANGLE] = sbits(a[3], 31, 10), b->base[SSB64_MV_KBG] = (s32)ubits(a[3], 21, 10);
                b->base[SSB64_MV_KBW] = (s32)ubits(a[3], 11, 10), b->base[SSB64_MV_SHIELD] = sbits(a[4], 31, 8);
                b->base[SSB64_MV_KBB] = (s32)ubits(a[4], 16, 10);
                ok = true;
            } else if (ev == 7 && na == 3) {
                b->has[SSB64_MV_X] = b->has[SSB64_MV_Y] = b->has[SSB64_MV_Z] = true;
                b->base[SSB64_MV_X] = sbits(a[0], 22, 16), b->base[SSB64_MV_Y] = sbits(a[1], 31, 16), b->base[SSB64_MV_Z] = sbits(a[1], 15, 16);
                ok = true;
            } else if (ev == 8 && na == 2) {
                b->has[SSB64_MV_DAMAGE] = true, b->base[SSB64_MV_DAMAGE] = (s32)ubits(a[0], 22, 8);
                ok = true;
            } else if (ev == 9 && na == 2) {
                b->has[SSB64_MV_SIZE] = true, b->base[SSB64_MV_SIZE] = (s32)ubits(a[0], 22, 16);
                ok = true;
            } else if (ev == 12 && na == 3 && c->motion_base && off < (1u << 20)) {
                const u8 *d = data_ptr(world_data(w, SM_GAME_SSB64), c->motion_base + off);
                b->has[SSB64_MV_TH_DAMAGE] = b->has[SSB64_MV_TH_ANGLE] = b->has[SSB64_MV_TH_KBG] = b->has[SSB64_MV_TH_KBW] = true;
                b->has[SSB64_MV_TH_KBB] = true;
                b->base[SSB64_MV_TH_DAMAGE] = FTThrowHitDesc_damage(d), b->base[SSB64_MV_TH_ANGLE] = FTThrowHitDesc_angle(d);
                b->base[SSB64_MV_TH_KBG] = FTThrowHitDesc_knockback_scale(d), b->base[SSB64_MV_TH_KBW] = FTThrowHitDesc_knockback_weight(d);
                b->base[SSB64_MV_TH_KBB] = FTThrowHitDesc_knockback_base(d);
                ok = true;
            }
            if (ok && off != SSB64_MOVE_NO_OFFSET && off < (1u << 20)) b->off = off, b->op = (u8)ev, n++;
        }
        p += 1 + nargs;
    }
    return n;
}

// --- the Recent list's editor range -------------------------------------------------------------------------------------

static const Entity *fighter_of(const World *w, u32 kind)
{
    for (u32 i = 0; i < SM_MAX_ENTITIES; i++) {
        u32 k;
        const char *nm;
        if (ssb64_fighter_info(w, &w->entities[i], &k, &nm) && k == kind) return &w->entities[i];
    }
    return NULL;
}

// The slider range for a move argument around its shipped value, within the slot's own limits: an unsigned one from 0 to three
// times the shipped value (at least 20), a signed one the shipped value plus or minus twice its size (at least 128).
void ssb64_int_range(s32 shipped, u32 slot, s32 *lo, s32 *hi)
{
    const s32 fl = kSlot[slot].lo, fh = kSlot[slot].hi;
    const s32 mag = shipped < 0 ? -shipped : shipped;
    if (fl >= 0) {
        s32 top = mag * 3 < 20 ? 20 : mag * 3;
        *lo = 0, *hi = top > fh ? fh : top;
    } else {
        s32 span = mag * 2 < 128 ? 128 : mag * 2;
        *lo = shipped - span < fl ? fl : shipped - span;
        *hi = shipped + span > fh ? fh : shipped + span;
    }
    if (shipped < *lo) *lo = shipped;
    if (shipped > *hi) *hi = shipped;
}

bool ssb64_tune_range(const World *w, u32 key, u32 owner, f32 *lo, f32 *hi, f32 *ship, bool *whole)
{
    const u32 space = key >> SM_PK_SHIFT, index = key & 0xFFFFFFu;
    const Entity *e = fighter_of(w, owner);
    if (!e) return false;
    if (space == SM_PK_SSB64_ATTR) {
        const AttrField *f = attr_field(index);
        if (!f) return false;
        *ship = ssb64_attr_read(ssb64_attr_shipped(w, e), f->off, f->kind);
        *whole = f->kind != SSB64_AK_F32;
        if (*whole) {
            f32 top = *ship * 2.0F < 4.0F ? 4.0F : *ship * 2.0F;
            *lo = 0.0F, *hi = top > f->hi ? f->hi : top;
        } else {
            f32 mag = *ship < 0.0F ? -*ship : *ship;
            f32 span = mag * 3.0F < 1.0F ? 1.0F : mag * 3.0F;
            *lo = *ship < 0.0F ? *ship * 3.0F : 0.0F;
            *hi = *ship < 0.0F ? 0.0F : span;
            if (*lo < f->lo) *lo = f->lo;
            if (*hi > f->hi) *hi = f->hi;
            if (*hi - *lo < 1.0F) *hi = *lo + 1.0F;
        }
        if (*ship < *lo) *lo = *ship;
        if (*ship > *hi) *hi = *ship;
        return true;
    }
    if (space == SM_PK_SSB64_MOVE && move_valid(index)) {
        const u32 slot = index & 31u;
        s32 base = 0;
        bool found = false;
        if (index & SSB64_MOVE_WP_FLAG) {
            found = ssb64_wp_shipped(w, e, index >> 5 & 0xFFu, slot, &base);
        } else {
            const u32 off = (index >> 5) << 2;
            Ssb64MoveBox boxes[16];
            for (u32 m = 0, nm = ssb64_move_count(w, e); m < nm && !found; m++)
                for (u32 b = 0, nb = ssb64_move_boxes(w, e, m, boxes, 16); b < nb; b++)
                    if (boxes[b].off == off && boxes[b].has[slot]) {
                        base = boxes[b].base[slot], found = true;
                        break;
                    }
        }
        if (!found) return false;
        s32 l, h;
        ssb64_int_range(base, slot, &l, &h);
        *lo = (f32)l, *hi = (f32)h, *ship = (f32)base, *whole = true;
        return true;
    }
    return false;
}
