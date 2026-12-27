// melee_tune.c — lab-mode parameter commits for Melee's fighter attributes (research/ui/modes_and_transitions.md).
//
// A fighter's attributes (ftCo_DatAttrs, 0x184 bytes in its Pl<Xx>.dat) are read through melee_attr(), one accessor at
// every use; nothing is cached at spawn. A committed value (sm_param.h: key SM_PK(SM_PK_MELEE_ATTR, byte offset), owner =
// the fighter's kind or SM_PARAM_OWNER_ALL) is applied by handing the reader a patched copy of the block instead of the
// data, so every one of those reads sees it on the tick it commits, and the game's data is never written. The copy is
// derived from the World's table alone: a rollback that restores the table restores what every read sees.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_fighters.h"
#include "melee_game.h"
#include "melee_script.h"
#include "melee_specials.h"
#include "sm_pack.h"
#include "sm_param.h"

// The tunable fields: the table the generator emits for the block (every scalar, the sub-structs flattened), less what is
// not a plain physics or timing value (the hit-spark variant, the unused word, the camera's bone index and the
// throw-mask byte), which a commit is refused for.
static const SmFieldDesc *attr_field(u32 off)
{
    for (int i = 0; i < SM_ARRAY_COUNT(kftCo_DatAttrsFields); i++)
        if (kftCo_DatAttrsFields[i].offset == off) return &kftCo_DatAttrsFields[i];
    return NULL;
}

enum { ATTR_MAX_JUMPS = 0x58, ATTR_RAPID_JAB_WINDOW = 0x98 };

// What sim safety allows, from the key alone: a float is finite and within +-1000 (the block's values run to a few
// hundred at most, a weight of 100 being among the largest); an integer is one of the two tunable counts, in a small
// range. The lab panel offers narrower ranges around the shipped value; this is only the floor under a malformed commit.
static bool attr_check(u32 off, f32 *v)
{
    const SmFieldDesc *f = attr_field(off);
    if (!f) return false;
    if (f->kind == SM_FIELD_F32) {
        if (*v > 1000.0F) *v = 1000.0F;
        if (*v < -1000.0F) *v = -1000.0F;
        return true;
    }
    if (off == ATTR_MAX_JUMPS || off == ATTR_RAPID_JAB_WINDOW) {
        f32 hi = off == ATTR_MAX_JUMPS ? 16.0F : 60.0F;
        if (*v > hi) *v = hi;
        if (*v < 0.0F) *v = 0.0F;
        *v = (f32)(s32)(*v + 0.5F);   // a whole number
        return true;
    }
    return false;
}

// Names for the pack files: "melee.attr.<field>" (the generator's field name), owner = the fighter's name.
static bool attr_name(u32 off, char *out, size_t cap)
{
    const SmFieldDesc *f = attr_field(off);   // (every field has a name, a tunable or not: the Recent list shows both; attr_index
    if (!f) return false;                      // takes back only the tunables)
    snprintf(out, cap, "melee.attr.%s", f->name);
    return true;
}

static bool attr_index(const char *name, u32 *off)
{
    if (strncmp(name, "melee.attr.", 11)) return false;
    for (int i = 0; i < SM_ARRAY_COUNT(kftCo_DatAttrsFields); i++) {
        f32 probe = 0.0F;
        if (!strcmp(kftCo_DatAttrsFields[i].name, name + 11) && attr_check(kftCo_DatAttrsFields[i].offset, &probe)) {
            *off = kftCo_DatAttrsFields[i].offset;
            return true;
        }
    }
    return false;
}

static bool owner_name(u32 kind, char *out, size_t cap)
{
    if (kind >= SM_ARRAY_COUNT(kMeleeFighters)) return false;
    snprintf(out, cap, "%s", kMeleeFighters[kind].name);
    return true;
}

static bool owner_index(const char *text, u32 *kind)
{
    for (int i = 0; i < SM_ARRAY_COUNT(kMeleeFighters); i++)
        if (!strcmp(kMeleeFighters[i].name, text)) {
            *kind = (u32)i;
            return true;
        }
    return false;
}

// --- move parameters: the numeric arguments of the hitbox commands (melee_game.h) ---

// Index = (the command's byte offset in its file >> 2) << 5 | slot. The ranges are the bit fields' (the sim's floor; the browser's
// slider ranges are narrower, around the shipped value).
static const struct { const char *name; s32 lo, hi; } kMoveSlot[MOVE_SLOTS] = {
    { "damage", 0, 1023 },      { "size", 0, 65535 },       { "z_offset", -32768, 32767 }, { "y_offset", -32768, 32767 },
    { "x_offset", -32768, 32767 }, { "angle", 0, 511 },     { "kb_growth", 0, 511 },       { "kb_weight", 0, 511 },
    { "kb_base", 0, 511 },      { "shield_damage", -128, 127 },
};

const char *melee_move_slot_name(u32 slot) { return slot < MOVE_SLOTS ? kMoveSlot[slot].name : "?"; }

static bool move_check(u32 index, f32 *v)
{
    u32 slot = index & 31u;
    if (slot >= MOVE_SLOTS) return false;
    f32 lo = (f32)kMoveSlot[slot].lo, hi = (f32)kMoveSlot[slot].hi;
    if (*v < lo) *v = lo;
    if (*v > hi) *v = hi;
    *v = (f32)(s32)(*v + (*v < 0.0F ? -0.5F : 0.5F));   // a whole number
    return true;
}

// "melee.move.<command offset, hex>.<slot>", e.g. melee.move.1c40.damage
static bool move_name(u32 index, char *out, size_t cap)
{
    if ((index & 31u) >= MOVE_SLOTS) return false;
    snprintf(out, cap, "melee.move.%x.%s", (unsigned)((index >> 5) << 2), kMoveSlot[index & 31u].name);
    return true;
}

static bool move_index(const char *name, u32 *index)
{
    if (strncmp(name, "melee.move.", 11)) return false;
    char *end;
    unsigned long off = strtoul(name + 11, &end, 16);
    if (end == name + 11 || *end != '.' || (off & 3) || off >= (1ul << 21)) return false;
    for (u32 s = 0; s < MOVE_SLOTS; s++)
        if (!strcmp(end + 1, kMoveSlot[s].name)) return *index = (u32)(off >> 2) << 5 | s, true;
    return false;
}

bool melee_move_lookup(const SmPack *pk, const ParamState *ps, u32 kind, u32 off, u32 slot, f32 *out)
{
    u32 key = SM_PK(SM_PK_MELEE_MOVE, (off >> 2) << 5 | (slot & 31u));
    if (ps && ps->n && sm_param_committed(ps, key, kind, out)) return true;
    return pk && pk->n && sm_pack_find(pk, key, kind, out);
}

// Lab mode's grouped chart (sm_param.h): the context of a read, the fighter's player and the motion state it is in.
static u32 melee_lab_ctx(const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->fighter.port >= 0 && e->fighter.port < SM_PARAM_PLAYERS ? sm_param_ctx((u32)e->fighter.port, (u32)e->sm.id)
                                                                                                    : 0;
}

bool melee_lab_state(const World *w, const Entity *e, s32 msid, const char **name, s32 *anim_id)
{
    const MeleeStateDef *d = melee_state_def_for(w, e, msid);
    if (!d || d->base.native_id != msid || !d->base.name) return false;
    *name = d->base.name, *anim_id = d->anim_id;
    return true;
}

void melee_lab_motion(const World *w, const Entity *e, const MeleeStateDef *def)
{
    if (e->kind != SM_KIND_FIGHTER || e->fighter.port < 0) return;
    sm_param_action(SM_PARAM_GAME_MELEE, (u32)e->fighter.port, (u32)melee_char(w, e)->base.kind, (u32)def->base.native_id, def->base.name,
                    (u32)w->tick);
}

// Lab mode's "recently read" list (sm_param.h): a move argument's read, labelled the first time with the action that ran it.
static void move_note(const World *w, const Entity *e, u32 kind, u32 off, u32 slot, u32 value, bool is_signed)
{
    SmParamId id = sm_param_id(SM_PARAM_GAME_MELEE, kind, SM_PK_MELEE_MOVE, (off >> 2) << 5 | (slot & 31u));
    sm_param_note_in(id, (u32)w->tick, is_signed ? (f32)(s32)value : (f32)value, melee_lab_ctx(e));
    if (sm_param_has_label(id)) return;
    char act[96], label[128];
    const char *nm = melee_move_name(w, e, (u32)melee_cext(e)->anim_id), *a = strstr(nm, "_ACTION_");
    snprintf(act, sizeof act, "%s", a ? a + 8 : nm);
    char *t = strstr(act, "_figatree");
    if (t) *t = 0;
    snprintf(label, sizeof label, "%s %s", act[0] ? act : "?", melee_move_slot_name(slot));
    sm_param_set_label(id, label);
}

u32 melee_move_arg(const World *w, const Entity *e, u32 cmd, u32 slot, u32 base, bool is_signed)
{
    const MeleeChar *c = melee_char(w, e);
    if (cmd < c->dat_base || cmd - c->dat_base >= (1u << 21)) return base;   // (not a command of this fighter's own file: Kirby's copies, a shared script)
    f32 v;
    u32 r = melee_move_lookup(sim_ofc(w)->pack, &w->params, (u32)c->base.kind, cmd - c->dat_base, slot, &v) ? (u32)(s32)v : base;
    if (sm_param_on) move_note(w, e, (u32)c->base.kind, cmd - c->dat_base, slot, r, is_signed);
    return r;
}

// A field's index in a generator table by its name, cached by the name's address (each ATTR / DA use passes its own string
// literal) and the table. -1 when the table has no such field. (Presentation only: not sim state, never read by a step.)
static s32 field_lookup(const SmFieldDesc *tab, int n, const char *field)
{
    enum { CACHE = 512 };
    static struct { const char *name; const SmFieldDesc *tab; s32 desc; } cache[CACHE];
    u32 h = (u32)((((uintptr_t)field >> 3) ^ ((uintptr_t)tab >> 4)) * 2654435761u) & (CACHE - 1);
    for (u32 i = 0; i < CACHE; i++, h = (h + 1) & (CACHE - 1)) {
        if (cache[h].name == field && cache[h].tab == tab) return cache[h].desc;
        if (!cache[h].name) {
            s32 d = -1;
            for (int k = 0; k < n; k++)
                if (!strcmp(tab[k].name, field)) d = k;
            cache[h].name = field, cache[h].tab = tab, cache[h].desc = d;
            return d;
        }
    }
    return -1;
}

static f32 field_value(const u8 *p, const SmFieldDesc *f)
{
    f32 v;
    switch (f->kind) {
    case SM_FIELD_F32: v = be_f32(p + f->offset); break;
    case SM_FIELD_S32: v = (f32)be_s32(p + f->offset); break;
    case SM_FIELD_U32: v = (f32)be_u32(p + f->offset); break;
    case SM_FIELD_S16: v = (f32)(s16)be_u16(p + f->offset); break;
    case SM_FIELD_U16: v = (f32)be_u16(p + f->offset); break;
    case SM_FIELD_S8: v = (f32)(s8)p[f->offset]; break;
    default: v = (f32)p[f->offset]; break;
    }
    return v;
}

// ATTR's noting read (melee_game.h): the value from the very block returned, so the note never reads anything the caller does not.
const u8 *melee_attr_noted(const World *w, const Entity *e, const char *field)
{
    const u8 *p = melee_attr(w, e);
    s32 d = field_lookup(kftCo_DatAttrsFields, SM_ARRAY_COUNT(kftCo_DatAttrsFields), field);
    if (d < 0) return p;
    const SmFieldDesc *f = &kftCo_DatAttrsFields[d];
    sm_param_note_in(sm_param_id(SM_PARAM_GAME_MELEE, (u32)melee_char(w, e)->base.kind, SM_PK_MELEE_ATTR, f->offset), (u32)w->tick,
                     field_value(p, f), melee_lab_ctx(e));
    return p;
}

// The special attributes' (ftData.ext_attr) field tables by fighter, for the ones that note their reads (melee_ext_noted): their
// names in the list and in the chart's groups. Fox and Falco share one layout (ftFox_DatAttrs).
static const SmFieldDesc *ext_table(u32 kind, int *n)
{
    if (kind >= SM_ARRAY_COUNT(kMeleeFighters)) return NULL;
    const char *nm = kMeleeFighters[kind].name;
    if (!strcmp(nm, "fox") || !strcmp(nm, "falco")) {
        *n = SM_ARRAY_COUNT(kftFox_DatAttrsFields);
        return kftFox_DatAttrsFields;
    }
    return NULL;
}

const u8 *melee_ext_noted(const World *w, const Entity *e, const u8 *block, const SmFieldDesc *tab, int n, const char *field)
{
    s32 d = field_lookup(tab, n, field);
    if (d < 0 || !block) return block;
    sm_param_note_in(sm_param_id(SM_PARAM_GAME_MELEE, (u32)melee_char(w, e)->base.kind, SM_PK_MELEE_EXT, tab[d].offset), (u32)w->tick,
                     field_value(block, &tab[d]), melee_lab_ctx(e));
    return block;
}

bool melee_ext_field_name(u32 kind, u32 off, char *out, size_t cap)
{
    int n = 0;
    const SmFieldDesc *t = ext_table(kind, &n);
    for (int k = 0; t && k < n; k++)
        if (t[k].offset == off) {
            snprintf(out, cap, "melee.ext.%s", t[k].name);
            return true;
        }
    return false;
}

bool melee_ext_field_offset(u32 kind, const char *name, u32 *off)
{
    int n = 0;
    const SmFieldDesc *t = ext_table(kind, &n);
    for (int k = 0; t && k < n; k++)
        if (!strcmp(t[k].name, name)) {
            *off = t[k].offset;
            return true;
        }
    return false;
}

f32 melee_ext_read(const World *w, const Entity *e, u32 off)
{
    int n = 0;
    const SmFieldDesc *t = ext_table((u32)melee_char(w, e)->base.kind, &n);
    const u8 *p = data_ptr(world_data(w, SM_GAME_MELEE), melee_char(w, e)->ext_attr);
    for (int k = 0; t && p && k < n; k++)
        if (t[k].offset == off) return field_value(p, &t[k]);
    return 0.0F;
}

u32 melee_move_count(const World *w, const Entity *e) { return (u32)melee_char(w, e)->nactions; }

const char *melee_move_name(const World *w, const Entity *e, u32 action)
{
    const MeleeChar *c = melee_char(w, e);
    if (action >= (u32)c->nactions || !c->actions[action].name) return "";
    return (const char *)data_ptr(world_data(w, SM_GAME_MELEE), c->actions[action].name);
}

u32 melee_move_boxes(const World *w, const Entity *e, u32 action, MeleeMoveBox *out, u32 cap)
{
    const MeleeChar *c = melee_char(w, e);
    if (action >= (u32)c->nactions || !c->actions[action].script) return 0;
    const Script *sc = world_script(w, c->actions[action].script);
    if (!sc) return 0;
    u32 n = 0;
    for (u32 p = 0; p < sc->nwords && n < cap;) {
        u32 hdr = sc->words[p], nargs = SM_SCRIPT_NARGS(hdr);
        if (p + 1 + nargs > sc->nwords) break;
        if (SM_SCRIPT_OP(hdr) == SOP_GAME && nargs >= 1) {
            const u32 *a = sc->words + p + 2;   // [0] is the game's op id; the arguments follow
            u32 gop = sc->words[p + 1], na = nargs - 1;
            MeleeMoveBox *b = &out[n];
            memset(b, 0, sizeof *b);
            bool ok = false;
            if (gop == MELEE_SOP_HITBOX && na >= 27) {
                static const u8 map[MOVE_SLOTS] = { 4, 5, 6, 7, 8, 9, 10, 11, 12, 14 };   // the op's argument for each slot
                for (u32 s = 0; s < MOVE_SLOTS; s++) b->base[s] = a[map[s]], b->has[s] = true;
                b->id = a[0] & 3;
                b->off = a[26] - c->dat_base;
                ok = true;
            } else if ((gop == MELEE_SOP_HITBOX_DAMAGE || gop == MELEE_SOP_HITBOX_SIZE) && na >= 3) {
                u32 slot = gop == MELEE_SOP_HITBOX_DAMAGE ? MOVE_DAMAGE : MOVE_SIZE;
                b->base[slot] = a[1], b->has[slot] = true, b->id = a[0] & 3, b->off = a[2] - c->dat_base;
                ok = true;
            }
            if (ok && b->off < (1u << 21)) b->op = gop, n++;
        }
        p += 1 + nargs;
    }
    return n;
}

u32 melee_move_effective(const World *w, const Entity *e, const MeleeMoveBox *b, u32 slot)
{
    f32 v;
    if (slot >= MOVE_SLOTS || !b->has[slot]) return 0;
    if (melee_move_lookup(sim_ofc(w)->pack, &w->params, (u32)melee_char(w, e)->base.kind, b->off, slot, &v)) return (u32)(s32)v;
    return b->base[slot];
}

void melee_tune_register(void)
{
    static const SmParamKeySpace attr = { attr_check, attr_name, attr_index, owner_name, owner_index };
    static const SmParamKeySpace move = { move_check, move_name, move_index, owner_name, owner_index };
    sm_param_keyspace_register(SM_PK_MELEE_ATTR, &attr);
    sm_param_keyspace_register(SM_PK_MELEE_MOVE, &move);
}

static void put_be32(u8 *p, u32 u) { p[0] = (u8)(u >> 24), p[1] = (u8)(u >> 16), p[2] = (u8)(u >> 8), p[3] = (u8)u; }

// Apply the entries of a sorted (key, owner) table that name this fighter's attributes onto `out` (a copy of `src` made at
// the first one): the all-owners values first, then the exact kind's, so the exact one wins.
static bool apply_entries(const ParamCommit *e, u32 n, u32 kind, const u8 *src, u8 *out, bool patched)
{
    for (int pass = 0; pass < 2; pass++) {
        u32 want = pass == 0 ? SM_PARAM_OWNER_ALL : kind;
        for (u32 i = 0; i < n; i++) {
            const ParamCommit *c = &e[i];
            if ((c->sym >> SM_PK_SHIFT) != SM_PK_MELEE_ATTR || c->owner != want) continue;
            u32 off = c->sym & 0xFFFFFFu;
            const SmFieldDesc *f = attr_field(off);
            if (!f || off + 4 > ftCo_DatAttrs_SIZE) continue;
            if (!patched) memcpy(out, src, ftCo_DatAttrs_SIZE), patched = true;
            u32 bits;
            if (f->kind == SM_FIELD_F32) memcpy(&bits, &c->value, 4);
            else bits = (u32)(s32)c->value;
            put_be32(out + off, bits);
        }
    }
    return patched;
}

bool melee_attr_patch(const ParamState *ps, u32 kind, const u8 *base, u8 *out) { return apply_entries(ps->e, ps->n, kind, base, out, false); }

// The pack's part, once per (pack, fighter kind): the match's pack is static, so the patched block is built the first time the
// kind is read and kept. The pack's entries are sorted by key and the attribute keys are one contiguous run of them.
enum { PACK_KINDS = 64 };
static struct {
    const SmPack *pack;
    const ParamCommit *entries;   // (a loaded pack is never changed in place: its address and entries name it)
    u32 n;
    u8 state[PACK_KINDS];   // 0 not built, 1 built and patched, 2 built, nothing for this kind
    u8 block[PACK_KINDS][ftCo_DatAttrs_SIZE];
} s_pk;

static const u8 *pack_block(const SmPack *pk, u32 kind, const u8 *base)
{
    if (kind >= PACK_KINDS) return base;
    if (s_pk.pack != pk || s_pk.entries != pk->e || s_pk.n != pk->n) {   // another pack (or this one reloaded): start over
        memset(s_pk.state, 0, sizeof s_pk.state);
        s_pk.pack = pk, s_pk.entries = pk->e, s_pk.n = pk->n;
    }
    if (!s_pk.state[kind]) {
        u32 lo = 0, hi = pk->n;   // the run of Melee attribute keys
        while (lo < hi) {
            u32 mid = lo + (hi - lo) / 2;
            if ((pk->e[mid].sym >> SM_PK_SHIFT) < SM_PK_MELEE_ATTR) lo = mid + 1;
            else hi = mid;
        }
        u32 end = lo;
        while (end < pk->n && (pk->e[end].sym >> SM_PK_SHIFT) == SM_PK_MELEE_ATTR) end++;
        s_pk.state[kind] = apply_entries(pk->e + lo, end - lo, kind, base, s_pk.block[kind], false) ? 1 : 2;
    }
    return s_pk.state[kind] == 1 ? s_pk.block[kind] : base;
}

// A few blocks in rotation: a caller may hold one pointer across another fighter's read (an attack's attacker and
// victim). Deterministic: the copy is a function of (pack, table, kind) only.
const u8 *melee_attr_resolve(const SmPack *pk, const ParamState *ps, u32 kind, const u8 *base)
{
    enum { RING = 8 };
    static u8 ring[RING][ftCo_DatAttrs_SIZE];
    static u32 next;
    const u8 *src = pk && pk->n ? pack_block(pk, kind, base) : base;
    if (!ps || !ps->n) return src;
    u8 *out = ring[next % RING];
    if (!apply_entries(ps->e, ps->n, kind, src, out, false)) return src;
    next++;
    return out;
}

const u8 *melee_attr_patched(const World *w, const Entity *e, const u8 *base)
{
    return melee_attr_resolve(sim_ofc(w)->pack, &w->params, (u32)melee_char(w, e)->base.kind, base);
}

// --- the attribute browser's view ---

// A field is tunable when attr_check accepts it (floats, and the two counts): the list is the generator's order, filtered.
static bool tunable_field(const SmFieldDesc *f)
{
    f32 probe = 0.0F;
    return attr_check(f->offset, &probe);
}

u32 melee_attr_tunable_count(void)
{
    u32 n = 0;
    for (int i = 0; i < SM_ARRAY_COUNT(kftCo_DatAttrsFields); i++) n += tunable_field(&kftCo_DatAttrsFields[i]);
    return n;
}

bool melee_attr_tunable(u32 i, const char **name, u32 *offset, bool *is_count)
{
    u32 k = 0;
    for (int j = 0; j < SM_ARRAY_COUNT(kftCo_DatAttrsFields); j++) {
        const SmFieldDesc *f = &kftCo_DatAttrsFields[j];
        if (!tunable_field(f)) continue;
        if (k++ != i) continue;
        *name = f->name, *offset = f->offset, *is_count = f->kind != SM_FIELD_F32;
        return true;
    }
    return false;
}

f32 melee_attr_read(const u8 *block, u32 offset, bool is_count)
{
    return is_count ? (f32)be_s32(block + offset) : be_f32(block + offset);
}

bool melee_fighter_info(const World *w, const Entity *e, u32 *kind, const char **name)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_MELEE) return false;
    u32 k = (u32)melee_char(w, e)->base.kind;
    if (k >= SM_ARRAY_COUNT(kMeleeFighters)) return false;
    *kind = k, *name = kMeleeFighters[k].name;
    return true;
}

const u8 *melee_attr_shipped(const World *w, const Entity *e) { return data_ptr(world_data(w, SM_GAME_MELEE), melee_char(w, e)->attr); }
const u8 *melee_attr_now(const World *w, const Entity *e) { return melee_attr(w, e); }
